#include "game/states/duel_state.h"
#include "rules/compact_sort.h"

#include "engine/core/state_context.h"
#include "engine/input/keyboard.h"
#include "engine/math/rectanglef.h"
#include "engine/render/render_resources.h"
#include "game/audio_manager.h"
#include "game/card_renderer.h"
#include "game/diagnostics_log.h"
#include "game/json_codec.h"
#include "game/replay_io.h"
#include "game/spire_io.h"
#include "game/states/replay_state.h"
#include "game/states/settings_state.h"
#include "game/tutorial_script.h"
#include "rules/ai.h"
#include "world/modifiers.h"
#include "world/spire.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace manaclub::game
{
namespace
{
	std::optional<PendingWhatIfMatch>& pending_what_if_slot()
	{
		static std::optional<PendingWhatIfMatch> slot;
		return slot;
	}

	std::optional<SpireDuelLaunchConfig>& pending_spire_duel_slot()
	{
		static std::optional<SpireDuelLaunchConfig> slot;
		return slot;
	}

	std::optional<PendingSpireResult>& pending_spire_result_slot()
	{
		static std::optional<PendingSpireResult> slot;
		return slot;
	}

	std::string& pending_replay_id_slot()
	{
		static std::string slot;
		return slot;
	}

	DuelState::ReplayLaunchCallback& replay_launch_callback_slot()
	{
		static DuelState::ReplayLaunchCallback slot;
		return slot;
	}

	struct DecBuf
	{
		std::array<char, 24> data{};
		std::size_t len = 0;
	};

	template <typename T>
	inline DecBuf to_dec(T value) noexcept
	{
		DecBuf out;
		const auto res = std::to_chars(out.data.data(), out.data.data() + out.data.size(), value);
		if (res.ec == std::errc{})
		{
			out.len = static_cast<std::size_t>(res.ptr - out.data.data());
		}
		return out;
	}

	template <typename T>
	inline void append_dec(std::string& out, T value)
	{
		const DecBuf buf = to_dec(value);
		out.append(buf.data.data(), buf.len);
	}

	template <typename T>
	inline std::string to_dec_str(T value)
	{
		const DecBuf buf = to_dec(value);
		return std::string(buf.data.data(), buf.len);
	}

	constexpr std::size_t loyalty_abilities_per_page = 4u;
	constexpr std::size_t adv_exile_items_per_page = 5u;

	bool spell_effects_require_target(std::span<const rules::SpellEffect> effects) noexcept
	{
		for (const rules::SpellEffect& eff : effects)
		{
			if (rules::effect_requires_target(eff))
			{
				return true;
			}
		}
		return false;
	}

	std::vector<std::size_t> pick_graveyard_exile_indices(const rules::PlayerState& ps,
														 std::size_t max_count,
														 std::optional<std::size_t> skip_idx)
	{
		std::vector<std::size_t> out;
		for (std::size_t i = 0; i < ps.graveyard.size() && out.size() < max_count; ++i)
		{
			if (skip_idx.has_value() && i == *skip_idx)
			{
				continue;
			}
			out.push_back(i);
		}
		return out;
	}

	std::vector<int> pick_convoke_creature_ids(const rules::MatchState& match,
											   const rules::CardCatalog& catalog, int player,
											   std::size_t max_count)
	{
		std::vector<int> out;
		for (const rules::Permanent& perm : match.battlefield)
		{
			if (out.size() >= max_count)
			{
				break;
			}
			if (perm.controller != player || perm.tapped)
			{
				continue;
			}
			const rules::CardDef* pdef = catalog.find(perm.card_id);
			if (pdef != nullptr && pdef->type == rules::CardType::creature)
			{
				out.push_back(perm.instance_id);
			}
		}
		return out;
	}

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

	rules::DuelModifier single_legacy_duel_modifier(rules::ModifierFlags flags) noexcept
	{
		if (flags.count() != 1)
		{
			return rules::DuelModifier::none;
		}
		if (flags.has(rules::ModifierFlag::pauper))
			return rules::DuelModifier::pauper;
		if (flags.has(rules::ModifierFlag::singleton))
			return rules::DuelModifier::singleton;
		if (flags.has(rules::ModifierFlag::turbo_mana))
			return rules::DuelModifier::turbo_mana;
		if (flags.has(rules::ModifierFlag::fast_start))
			return rules::DuelModifier::fast_start;
		if (flags.has(rules::ModifierFlag::emblem_power))
			return rules::DuelModifier::emblem_power;
		if (flags.has(rules::ModifierFlag::emblem_draw))
			return rules::DuelModifier::emblem_draw;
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

	SpectatorHandChipLayout compute_spectator_hand_chips(const labrador::RectangleF& banner_strip,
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
		const float raw_w = std::floor((avail_w - gap * static_cast<float>(hand_size - 1u)) /
									   static_cast<float>(hand_size));
		if (raw_w >= min_chip_w)
		{
			out.visible_count = hand_size;
			out.chip_w = std::min(max_chip_w, raw_w);
			return out;
		}
		const std::size_t max_slots = std::max<std::size_t>(
			2u, static_cast<std::size_t>(std::floor((avail_w + gap) / (min_chip_w + gap))));
		out.visible_count = std::min(hand_size, max_slots - 1u);
		out.has_overflow = (hand_size > out.visible_count);
		out.overflow_count = hand_size - out.visible_count;
		const std::size_t total_slots = out.visible_count + (out.has_overflow ? 1u : 0u);
		out.chip_w = std::max(
			1.0f,
			std::min(max_chip_w, std::floor((avail_w - gap * static_cast<float>(total_slots - 1u)) /
											static_cast<float>(total_slots))));
		return out;
	}

	void draw_duel_avatar_chip(labrador::DrawList& list, const labrador::RenderResources& resources,
							   labrador::FontHandle small_font, const PackAssets* assets,
							   std::string_view avatar_id, std::string_view fallback_name,
							   const labrador::RectangleF& rect, const PaletteColours& pal,
							   const void* ctx)
	{
		const auto* pack = static_cast<const world::PackData*>(ctx);
		draw_avatar_badge(list, resources, small_font, assets, pack, avatar_id, rect, pal,
						  pal.accent, fallback_name);
	}

	void draw_ward_shield_badge(labrador::DrawList& list,
								const labrador::RenderResources& resources,
								labrador::FontHandle small_font, const labrador::RectangleF& wbox,
								std::string_view ward_label, const PaletteColours& pal)
	{
		const labrador::Colour fill = pal.mana_colors[1];
		const labrador::Colour ink = contrasting_ink(fill);
		const labrador::Colour rim(8, 10, 14);
		if (colorblind_mode() || high_contrast_mode())
		{
			// Distinct chamfered shield silhouette (tapered bottom corners + top crest bar).
			list.draw_rect(labrador::RectangleF(wbox.x - 1.0f, wbox.y - 1.0f, wbox.width + 2.0f,
												wbox.height - 1.0f),
						   rim);
			list.draw_rect(labrador::RectangleF(wbox.x + 1.0f, wbox.y + wbox.height - 2.0f,
												std::max(4.0f, wbox.width - 2.0f), 3.0f),
						   rim);
			list.draw_rect(labrador::RectangleF(wbox.x, wbox.y, wbox.width, wbox.height - 2.0f),
						   fill);
			list.draw_rect(labrador::RectangleF(wbox.x + 2.0f, wbox.y + wbox.height - 2.0f,
												std::max(2.0f, wbox.width - 4.0f), 2.0f),
						   fill);
			// Top shield rim & side ticks distinguish Ward from rectangular pills.
			list.draw_rect(labrador::RectangleF(wbox.x + 1.0f, wbox.y,
												std::max(2.0f, wbox.width - 2.0f), 1.0f),
						   ink);
			list.draw_rect(labrador::RectangleF(wbox.x + 1.0f, wbox.y + 2.0f, 1.0f,
												std::max(2.0f, wbox.height - 5.0f)),
						   ink);
			list.draw_rect(labrador::RectangleF(wbox.x + wbox.width - 2.0f, wbox.y + 2.0f, 1.0f,
												std::max(2.0f, wbox.height - 5.0f)),
						   ink);
		}
		else
		{
			list.draw_rect(
				labrador::RectangleF(wbox.x - 1.0f, wbox.y - 1.0f, wbox.width + 2.0f, wbox.height),
				rim);
			list.draw_rect(labrador::RectangleF(wbox.x + 1.0f, wbox.y + wbox.height - 1.0f,
												std::max(4.0f, wbox.width - 2.0f), 2.0f),
						   rim);
			list.draw_rect(labrador::RectangleF(wbox.x, wbox.y, wbox.width, wbox.height - 1.0f),
						   fill);
			list.draw_rect(labrador::RectangleF(wbox.x + 2.0f, wbox.y + wbox.height - 1.0f,
												std::max(2.0f, wbox.width - 4.0f), 1.0f),
						   fill);
		}
		draw_centered_text(list, resources, small_font, wbox, ward_label, ink);
	}

	void draw_double_strike_pill(labrador::DrawList& list,
								 const labrador::RenderResources& resources,
								 labrador::FontHandle small_font, const labrador::RectangleF& bbox,
								 float min_y, const PaletteColours& pal)
	{
		const bool cb_or_hc = colorblind_mode() || high_contrast_mode();
		const float pill_w = cb_or_hc ? 20.0f : 16.0f;
		const float pill_h = 9.0f;
		const float px =
			std::clamp(bbox.x + bbox.width - pill_w, 2.0f, logical_width - pill_w - 2.0f);
		const float py = std::max(min_y, bbox.y - pill_h);
		const labrador::RectangleF ds_pill(px, py, pill_w, pill_h);
		const labrador::Colour fill = pal.accent;
		const labrador::Colour ink = contrasting_ink(fill);
		const labrador::Colour rim(8, 10, 14);
		if (cb_or_hc)
		{
			// Distinct stepped diamond/twin-strike silhouette with dark border.
			list.draw_rect(labrador::RectangleF(ds_pill.x + 1.0f, ds_pill.y - 1.0f,
												ds_pill.width - 2.0f, ds_pill.height + 2.0f),
						   rim);
			list.draw_rect(labrador::RectangleF(ds_pill.x - 1.0f, ds_pill.y + 1.0f,
												ds_pill.width + 2.0f, ds_pill.height - 2.0f),
						   rim);
			list.draw_rect(labrador::RectangleF(ds_pill.x + 1.0f, ds_pill.y, ds_pill.width - 2.0f,
												ds_pill.height),
						   fill);
			list.draw_rect(labrador::RectangleF(ds_pill.x, ds_pill.y + 1.0f, ds_pill.width,
												ds_pill.height - 2.0f),
						   fill);
			// Twin vertical strike ticks on the left edge representing Double Strike.
			list.draw_rect(labrador::RectangleF(ds_pill.x + 1.0f, ds_pill.y + 2.0f, 1.0f, 2.0f),
						   ink);
			list.draw_rect(labrador::RectangleF(ds_pill.x + 1.0f, ds_pill.y + 5.0f, 1.0f, 2.0f),
						   ink);
			draw_centered_text(list, resources, small_font,
							   labrador::RectangleF(ds_pill.x + 2.0f, ds_pill.y,
													ds_pill.width - 2.0f, ds_pill.height),
							   "2X", ink);
		}
		else
		{
			list.draw_rect(labrador::RectangleF(ds_pill.x - 1.0f, ds_pill.y - 1.0f,
												ds_pill.width + 2.0f, ds_pill.height + 2.0f),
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
			if (s.colored_short[c] <= 0)
				continue;
			if (!out.empty())
				out.push_back(' ');
			out.push_back('-');
			out += to_dec_str(s.colored_short[c]);
			out.push_back(rules::to_char(static_cast<rules::ManaColor>(c)));
		}
		if (s.generic_short > 0)
		{
			if (!out.empty())
				out.push_back(' ');
			out.push_back('-');
			out += to_dec_str(s.generic_short);
		}
		return out;
	}

	std::string format_cast_block_reason(rules::CastBlockReason reason,
										 const rules::ManaShortfall& shortfall,
										 const rules::CardDef* def, const rules::MatchState& match)
	{
		switch (reason)
		{
		case rules::CastBlockReason::none:
			return {};
		case rules::CastBlockReason::not_your_priority:
			return "Not your priority";
		case rules::CastBlockReason::pending_choice:
			return "Finish current choice";
		case rules::CastBlockReason::wrong_timing:
			return !match.stack.empty() ? "Wait for stack" : "Sorcery speed only";
		case rules::CastBlockReason::insufficient_additional_cost:
			if (def != nullptr &&
				def->additional_cost.kind == rules::AdditionalCostKind::sacrifice_creature)
			{
				return "Need creature to sac";
			}
			if (def != nullptr &&
				def->additional_cost.kind == rules::AdditionalCostKind::discard_card)
			{
				return "Need card to discard";
			}
			return "Extra cost unmet";
		case rules::CastBlockReason::no_creature_slot:
			return "Board full (" + to_dec_str(match.config.max_creature_slots) + "/" +
				   to_dec_str(match.config.max_creature_slots) + ")";
		case rules::CastBlockReason::no_support_slot:
			return "Supports full (" + to_dec_str(match.config.max_support_slots) + "/" +
				   to_dec_str(match.config.max_support_slots) + ")";
		case rules::CastBlockReason::no_token_slot:
			return "No slot for tokens";
		case rules::CastBlockReason::no_legal_target:
			if (def != nullptr)
			{
				for (const auto& e : def->effects)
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
		case rules::CastBlockReason::match_over:
			return "Match over";
		case rules::CastBlockReason::is_land:
			return "Play as land";
		case rules::CastBlockReason::no_flashback:
			return "No flashback";
		case rules::CastBlockReason::invalid_player:
		case rules::CastBlockReason::invalid_zone_index:
		case rules::CastBlockReason::unknown_card:
			return "Can't cast now";
		}
		return "Can't cast now";
	}

	std::string format_land_play_block_reason(const rules::MatchState& match, int player)
	{
		if (rules::match_over(match))
			return "Match over";
		if (match.priority_player != player)
			return "Not your priority";
		if (match.active_player != player)
			return "Your turn only";
		if (match.phase != rules::Phase::main_1 && match.phase != rules::Phase::main_2)
		{
			return "Main phase only";
		}
		if (!match.stack.empty())
			return "Wait for stack";
		if (match.players[static_cast<std::size_t>(player)].lands_played_this_turn >= 1)
		{
			return "Land already played";
		}
		return "Can't play land now";
	}

	labrador::RectangleF zone_viewer_toggle_rect(const PagedListModalLayout& layout) noexcept
	{
		return labrador::RectangleF(layout.frame.x + layout.frame.width - 54.0f,
									layout.frame.y + 6.0f, 46.0f, 22.0f);
	}

	labrador::RectangleF inspector_rem_btn_rect(float view_height) noexcept
	{
		const float frame_y =
			76.0f + std::floor(std::max(0.0f, view_height - logical_height) * 0.5f);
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
			if (!this->title.empty())
				out.title = this->title;
			if (!this->subtitle.empty())
				out.subtitle = this->subtitle;
			if (!this->tab_you.empty())
				out.tab_you_label = this->tab_you;
			if (!this->tab_opp.empty())
				out.tab_opp_label = this->tab_opp;
			return out;
		}
	};

	void hash_u64(std::uint64_t& h, std::uint64_t value) noexcept
	{
		h ^= value;
		h *= 1099511628211ULL;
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

	void collect_match_card_ids(const rules::MatchState& match, std::vector<std::string>& out)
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
			for (const std::string& cid : ps.library)
				add(cid);
			for (const std::string& cid : ps.hand)
				add(cid);
			for (const std::string& cid : ps.graveyard)
				add(cid);
			for (const std::string& cid : ps.exile)
				add(cid);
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
			for (const std::string& cid : scry->cards)
				add(cid);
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

	const rules::SpellEffect* pending_trigger_targeting_effect(const rules::MatchState& match,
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
		return eff != nullptr && (eff->kind == rules::EffectKind::reanimate_creature ||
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

	bool is_destroy_support_targeting(const DuelTargetFlow& target_flow,
									  const rules::MatchState& match,
									  const rules::CardCatalog& catalog, int human_seat,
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
					const rules::ActivatedAbilityDef& ab =
						def->activated_abilities[pc.ability_index];
					for (const rules::SpellEffect& e : ab.effects)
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

	std::string wrap_ui_text(const labrador::RenderResources& resources,
							 labrador::FontHandle base_font, std::string_view text, float max_width,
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

	bool contains_target(const std::vector<rules::Target>& targets,
						 const rules::Target& target) noexcept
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
		case rules::Phase::mulligan:
			return "Opening hand mulligan";
		case rules::Phase::untap:
			return "Untap step";
		case rules::Phase::upkeep:
			return "Upkeep step";
		case rules::Phase::draw:
			return "Draw step";
		case rules::Phase::main_1:
			return "Main phase 1";
		case rules::Phase::combat_attackers:
			return "Declare attackers";
		case rules::Phase::combat_blockers:
			return "Declare blockers";
		case rules::Phase::combat_first_strike_damage:
			return "First strike damage";
		case rules::Phase::combat_damage:
			return "Combat damage";
		case rules::Phase::main_2:
			return "Main phase 2";
		case rules::Phase::end:
			return "End step";
		case rules::Phase::cleanup:
			return "Cleanup step";
		}
		return "Phase";
	}

	const char* trigger_tag_text(rules::TriggerEvent event) noexcept
	{
		switch (event)
		{
		case rules::TriggerEvent::when_enters:
			return "[ETB]";
		case rules::TriggerEvent::when_dies:
			return "[DIES]";
		case rules::TriggerEvent::when_attacks:
			return "[ATK]";
		case rules::TriggerEvent::when_deals_combat_damage:
			return "[HIT]";
		case rules::TriggerEvent::at_upkeep:
			return "[UPK]";
		case rules::TriggerEvent::at_end_step:
			return "[END]";
		case rules::TriggerEvent::when_cast_noncreature:
			return "[CST]";
		case rules::TriggerEvent::when_gains_life:
			return "[LFE]";
		case rules::TriggerEvent::when_any_creature_dies:
			return "[MORT]";
		case rules::TriggerEvent::when_land_enters:
			return "[LND]";
		case rules::TriggerEvent::when_other_creature_enters:
			return "[ALLY]";
		case rules::TriggerEvent::when_blocks:
			return "[BLK]";
		case rules::TriggerEvent::when_becomes_blocked:
			return "[BLKD]";
		case rules::TriggerEvent::when_cast_self:
			return "[CAST]";
		case rules::TriggerEvent::when_cast_creature:
			return "[CRTR]";
		case rules::TriggerEvent::when_leaves_battlefield:
			return "[LTB]";
		}
		return "[TRG]";
	}

	std::string effect_short_summary(const rules::SpellEffect& effect)
	{
		switch (effect.kind)
		{
		case rules::EffectKind::deal_damage:
			return "Dmg " + to_dec_str(effect.amount);
		case rules::EffectKind::destroy_creature:
			return "Destroy";
		case rules::EffectKind::tap_creature:
			return "Tap";
		case rules::EffectKind::buff_until_eot:
			return "+" + to_dec_str(effect.power_delta) + "/+" +
				   to_dec_str(effect.toughness_delta) + " EOT";
		case rules::EffectKind::draw_cards:
			return "Draw " + to_dec_str(effect.amount);
		case rules::EffectKind::gain_life:
			return "Gain " + to_dec_str(effect.amount) + " life";
		case rules::EffectKind::add_plus_counters:
			return "+" + to_dec_str(effect.amount) + "/+" + to_dec_str(effect.amount) +
				   " ctr";
		case rules::EffectKind::create_tokens:
			return "Tokens x" + to_dec_str(effect.amount);
		case rules::EffectKind::create_token_copy:
			return "Copy Token";
		case rules::EffectKind::exile_creature:
			return "Exile";
		case rules::EffectKind::counter_spell:
			return "Counter";
		case rules::EffectKind::deal_damage_all:
			return "Dmg All " + to_dec_str(effect.amount);
		case rules::EffectKind::destroy_all_creatures:
			return "Wipe Board";
		case rules::EffectKind::bounce_creature:
			return "Bounce";
		case rules::EffectKind::destroy_support:
			return "Destroy Sup";
		case rules::EffectKind::scry:
			return "Scry " + to_dec_str(effect.amount);
		case rules::EffectKind::mill:
			return "Mill " + to_dec_str(effect.amount);
		case rules::EffectKind::discard_opponent:
			return "Opp Disc " + to_dec_str(effect.amount);
		case rules::EffectKind::reanimate_creature:
			return "Reanimate";
		case rules::EffectKind::return_from_graveyard:
			return "Regrow";
		case rules::EffectKind::add_mana:
			return "+Mana " + to_dec_str(effect.amount);
		case rules::EffectKind::fight:
			return "Fight";
		case rules::EffectKind::opponent_sacrifices:
			return "Opp Sac " + to_dec_str(std::max(1, effect.amount));
		case rules::EffectKind::drain_life:
			return "Drain " + to_dec_str(effect.amount);
		case rules::EffectKind::fetch_basic_land:
			return "Fetch Land";
		case rules::EffectKind::prevent_combat_damage:
			return "Prevent Combat Dmg";
		case rules::EffectKind::add_shield_counters:
			return "Shield +" + to_dec_str(std::max(1, effect.amount));
		case rules::EffectKind::add_minus_counters:
			return "-" + to_dec_str(std::max(1, effect.amount)) + "/-" +
				   to_dec_str(std::max(1, effect.amount)) + " ctr";
		case rules::EffectKind::add_keyword_counter:
			return "Keyword ctr";
		case rules::EffectKind::add_stun_counters:
			return "Stun +" + to_dec_str(std::max(1, effect.amount));
		case rules::EffectKind::add_charge_counters:
			return "Charge +" + to_dec_str(std::max(1, effect.amount));
		case rules::EffectKind::transform_permanent:
			return "Transform";
		case rules::EffectKind::none:
			return "";
		}
		return "";
	}

	const char* rarity_letter(rules::CardRarity rarity) noexcept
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

	void draw_clipped_text(labrador::DrawList& list, labrador::FontHandle font,
						   std::string_view text, const labrador::RectangleF& clip_world,
						   const labrador::Vector2F& pos, const labrador::Colour& colour)
	{
		const std::optional<labrador::RectangleI> prev_clip = list.clip_rect();
		labrador::RectangleI next_clip =
			world_rect_to_clip(clip_world, list.camera(), list.viewport());
		if (prev_clip.has_value())
		{
			const int cx0 = std::max(prev_clip->x, next_clip.x);
			const int cy0 = std::max(prev_clip->y, next_clip.y);
			const int cx1 =
				std::min(prev_clip->x + prev_clip->width, next_clip.x + next_clip.width);
			const int cy1 =
				std::min(prev_clip->y + prev_clip->height, next_clip.y + next_clip.height);
			next_clip =
				labrador::RectangleI(cx0, cy0, std::max(0, cx1 - cx0), std::max(0, cy1 - cy0));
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

	void draw_outline_rect(labrador::DrawList& list, const labrador::RectangleF& rect,
						   const labrador::Colour& colour, float thickness)
	{
		const float t = std::max(1.0f, std::floor(thickness));
		list.draw_rect(labrador::RectangleF(rect.x, rect.y, rect.width, t), colour);
		list.draw_rect(labrador::RectangleF(rect.x, rect.y + rect.height - t, rect.width, t),
					   colour);
		list.draw_rect(labrador::RectangleF(rect.x, rect.y, t, rect.height), colour);
		list.draw_rect(labrador::RectangleF(rect.x + rect.width - t, rect.y, t, rect.height),
					   colour);
	}

	void draw_drag_drop_divider(labrador::DrawList& list,
								const labrador::RenderResources& resources,
								labrador::FontHandle small_font, float y, std::string_view label,
								const labrador::Colour& line_colour,
								const labrador::Colour& bg_tint, float tint_top_y, bool show_tint,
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
		const labrador::RectangleF pill(std::floor((logical_width - label_w) * 0.5f),
										std::floor(line_y - 6.0f), label_w, 12.0f);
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
		case ChoiceOverlayKind::scry:
			return "SCRY";
		case ChoiceOverlayKind::land_fetch:
			return "FETCH BASIC LAND";
		case ChoiceOverlayKind::modal_choice:
			return "CHOOSE ONE";
		case ChoiceOverlayKind::x_stepper:
			return "CHOOSE X";
		case ChoiceOverlayKind::none:
			return "";
		}
		return "";
	}

	labrador::RectangleF choice_peek_btn_rect(ChoiceOverlayKind kind, float view_height,
											  float safe_top, float safe_bottom) noexcept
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

	OwnedPagedSpec build_stack_spec(std::size_t stack_size, bool counter_mode, float view_height,
									float safe_top, float safe_bottom, float camera_scale,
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

	OwnedPagedSpec build_picker_spec(const StackPickerModalData& picker,
									 const rules::CardCatalog& catalog, float view_height,
									 float safe_top, float safe_bottom, float camera_scale)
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

	OwnedPagedSpec build_graveyard_spec(std::size_t you_count, std::size_t opp_count, int owner,
										float view_height, float safe_top, float safe_bottom,
										float camera_scale, bool show_exile = false,
										bool targeting_gy = false, bool is_trigger = false)
	{
		OwnedPagedSpec out;
		if (show_exile && !targeting_gy)
		{
			out.tab_you = "YOU EXL (" + to_dec_str(you_count) + ")";
			out.tab_opp = "OPP EXL (" + to_dec_str(opp_count) + ")";
			out.spec.title = "EXILE ZONE";
			out.spec.empty_text = "Exile zone is empty";
			out.spec.close_label = "CLOSE";
		}
		else
		{
			out.tab_you = "YOUR GY (" + to_dec_str(you_count) + ")";
			out.tab_opp = "OPP GY (" + to_dec_str(opp_count) + ")";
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
			if (!out.empty())
				out += ", ";
			out += "Tap";
		}
		if (ab.charge_cost > 0)
		{
			if (!out.empty())
				out += ", ";
			out += to_dec_str(ab.charge_cost) + " CHG";
		}
		if (ab.sacrifice_self)
		{
			if (!out.empty())
				out += ", ";
			out += "Sac";
		}
		if (ab.sorcery_speed)
		{
			if (!out.empty())
				out += ", ";
			out += "Sorcery";
		}
		const auto& effs = ab.effects;
		if (!effs.empty())
		{
			const std::string eff = effect_short_summary(effs.front());
			if (!eff.empty())
			{
				if (!out.empty())
					out += ": ";
				out += eff;
			}
		}
		return out.empty() ? std::string("Activate ability") : out;
	}

	OwnedPagedSpec build_ability_picker_spec(std::string_view card_name, std::size_t ability_count,
											 float view_height, float safe_top, float safe_bottom,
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

	OwnedPagedSpec build_support_spec(std::size_t you_count, std::size_t opp_count, int owner,
									  float view_height, float safe_top, float safe_bottom,
									  float camera_scale, bool targeting_sup = false,
									  bool is_trigger = false, bool support_only = true,
									  bool is_destroy_sup = true)
	{
		OwnedPagedSpec out;
		out.tab_you = "YOUR (" + to_dec_str(you_count) + ")";
		out.tab_opp = "OPP (" + to_dec_str(opp_count) + ")";
		out.spec.title = targeting_sup ? (is_destroy_sup ? "DESTROY SUPPORT" : "TARGET SUPPORT")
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

	OwnedPagedSpec build_log_spec(std::size_t entry_count, float view_height, float safe_top,
								  float safe_bottom, float camera_scale)
	{
		OwnedPagedSpec out;
		out.subtitle = "Newest first (" + to_dec_str(entry_count) + " entries)";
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
} // namespace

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
	list.push_back(PermAnim{instance_id, duration, duration});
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

DuelState::DuelState(std::shared_ptr<GameSession> session, std::string club_id, world::NpcDef npc,
					 std::uint64_t initial_seed, MatchCompleteCallback on_complete,
					 bool tutorial_mode, rules::AiDifficulty ai_tier, bool boss_bgm,
					 bool rematch_mode, rules::DuelModifier modifier)
	: session_(std::move(session)), club_id_(std::move(club_id)), npc_(std::move(npc)),
	  seed_(initial_seed), on_complete_(std::move(on_complete)), tutorial_mode_(tutorial_mode),
	  modifier_(modifier), modifiers_(rules::ModifierFlags::from_modifier(modifier)),
	  ai_tier_(ai_tier), boss_bgm_(boss_bgm), rematch_mode_(rematch_mode),
	  catalog_(require_pack(this->session_).cards)
{
	this->seat_ai_tiers_ = {ai_tier, ai_tier};
	this->seat_ai_profiles_ = {rules::AiProfile::from_difficulty(ai_tier),
							   rules::AiProfile::from_difficulty(ai_tier)};
	if (this->tutorial_mode_)
	{
		this->player_deck_name_ = "Practice Deck";
	}
	else
	{
		(void)world::resolve_active_player_deck(this->session_->save, this->session_->pack,
												&this->player_deck_name_);
	}
}

std::unique_ptr<DuelState> DuelState::create_tutorial(std::shared_ptr<GameSession> session)
{
	const TutorialDuelSetup setup = build_tutorial_setup(require_pack(session));
	return std::make_unique<DuelState>(std::move(session), std::string{}, setup.tutor_npc,
									   setup.seed, MatchCompleteCallback{}, true);
}

std::unique_ptr<DuelState> DuelState::create_puzzle(std::shared_ptr<GameSession> session,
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
	auto state = std::make_unique<DuelState>(std::move(session), std::string{}, std::move(pz_npc),
											 1u, MatchCompleteCallback{}, false,
											 puzzle.opponent_ai_tier, is_hard, false);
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
	state->launch_mode_ = DuelLaunchMode::puzzle;
	return state;
}

void DuelState::set_pending_what_if_match(const rules::MatchState& state, std::string opp_name,
										  std::string deck_name, std::string return_replay_id)
{
	pending_what_if_slot() = PendingWhatIfMatch{state, std::move(opp_name), std::move(deck_name),
												std::move(return_replay_id)};
}

bool DuelState::has_pending_what_if_match() noexcept
{
	return pending_what_if_slot().has_value();
}

std::optional<PendingWhatIfMatch> DuelState::consume_pending_what_if_match()
{
	auto out = std::move(pending_what_if_slot());
	pending_what_if_slot().reset();
	return out;
}

std::unique_ptr<DuelState> DuelState::create_what_if(std::shared_ptr<GameSession> session,
													 PendingWhatIfMatch pending)
{
	(void)require_pack(session);
	world::NpcDef npc;
	npc.id = "what_if_opp";
	npc.name = pending.opp_name.empty() ? std::string("Replay Opp") : std::move(pending.opp_name);
	npc.title = "What-If Branch";
	npc.greeting = "Branching from replay snapshot.";
	npc.victory_line = "Alternate line won!";
	npc.defeat_line = "Alternate line lost.";
	auto state =
		std::make_unique<DuelState>(std::move(session), std::string{}, std::move(npc),
									pending.match_state.initial_seed, MatchCompleteCallback{},
									false, rules::AiDifficulty::veteran, false, false);
	state->launch_mode_ = DuelLaunchMode::what_if_branch;
	state->allow_rematch_ = false;
	state->skirmish_mode_ = false;
	state->player_deck_name_ =
		pending.deck_name.empty() ? std::string("Branch Deck") : std::move(pending.deck_name);
	state->what_if_return_replay_id_ = std::move(pending.return_replay_id);
	state->what_if_initial_state_ = std::move(pending.match_state);
	state->resumed_from_snapshot_ = false;
	return state;
}

void DuelState::set_pending_spire_duel(SpireDuelLaunchConfig pending)
{
	pending_spire_duel_slot() = std::move(pending);
}

bool DuelState::has_pending_spire_duel() noexcept
{
	return pending_spire_duel_slot().has_value();
}

std::optional<SpireDuelLaunchConfig> DuelState::consume_pending_spire_duel()
{
	auto out = std::move(pending_spire_duel_slot());
	pending_spire_duel_slot().reset();
	return out;
}

std::unique_ptr<DuelState> DuelState::create_spire(std::shared_ptr<GameSession> session,
												   SpireDuelLaunchConfig pending,
												   MatchCompleteCallback on_complete)
{
	(void)require_pack(session);
	const rules::DuelModifier single_mod = single_legacy_duel_modifier(pending.modifiers);
	auto state = std::make_unique<DuelState>(std::move(session), std::string{},
											 std::move(pending.npc), pending.seed,
											 std::move(on_complete), false, pending.ai_tier,
											 pending.boss_bgm, false, single_mod);
	state->launch_mode_ = DuelLaunchMode::spire;
	state->allow_rematch_ = false;
	state->spire_encounter_id_ = std::move(pending.spire_encounter_id);
	state->spire_mood_id_ = std::move(pending.spire_mood_id);
	state->modifiers_ = pending.modifiers;
	state->modifier_ = single_mod;
	state->rule_overrides_ = std::move(pending.rule_overrides);
	state->player_deck_cards_ = std::move(pending.player_deck_cards);
	state->opp_deck_cards_ = std::move(pending.opp_deck_cards);
	state->player_deck_name_ = "Spire Deck";
	const rules::AiProfile spire_profile =
		state->npc_.ai_profile.has_value() ? *state->npc_.ai_profile
										   : rules::AiProfile::from_difficulty(pending.ai_tier);
	state->set_seat_ai_profile(1, spire_profile, state->npc_.ai_tells);
	return state;
}

std::optional<PendingSpireResult> DuelState::consume_pending_spire_result()
{
	auto out = std::move(pending_spire_result_slot());
	pending_spire_result_slot().reset();
	return out;
}

void DuelState::set_pending_replay_id(std::string replay_id)
{
	pending_replay_id_slot() = std::move(replay_id);
}

std::string DuelState::consume_pending_replay_id()
{
	std::string out = std::move(pending_replay_id_slot());
	pending_replay_id_slot().clear();
	return out;
}

void DuelState::set_replay_launch_callback(ReplayLaunchCallback cb)
{
	replay_launch_callback_slot() = std::move(cb);
}

std::unique_ptr<DuelState> DuelState::create_resumed(std::shared_ptr<GameSession> session,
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
	auto state = std::make_unique<DuelState>(std::move(session), ctx.club_id, ctx.npc, ctx.seed,
											 std::move(on_complete), false, ctx.ai_tier,
											 ctx.boss_bgm, ctx.rematch_mode, resumed_legacy);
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
		cfg.opening_hand_size = static_cast<int>(
			std::min<std::size_t>(7u, snapshot.match_state->players[0].hand.size()));
		int lands0 = 0;
		int lands1 = 0;
		for (const rules::Permanent& perm : snapshot.match_state->battlefield)
		{
			const rules::CardDef* def = state->catalog_.find(perm.card_id);
			if (def != nullptr && def->type == rules::CardType::land)
			{
				if (perm.controller == 0)
					++lands0;
				else if (perm.controller == 1)
					++lands1;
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
			!sides[0].emblems.empty() || !sides[1].emblems.empty();
		state->skirmish_custom_sandbox_ =
			snapshot.match_state->config.goldfish_mode ||
			snapshot.match_state->starting_player != 0 ||
			snapshot.match_state->players[0].life != default_life ||
			snapshot.match_state->players[1].life != default_life || lands0 != 0 || lands1 != 0 ||
			snapshot.match_state->players[0].hand.size() != 7u ||
			snapshot.match_state->players[1].hand.size() != 7u || has_custom_override;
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
	std::vector<world::AiTellLine> tells = ctx.npc.ai_tells;
	std::size_t club_idx = 0u;
	if (state->session_ != nullptr && !ctx.club_id.empty())
	{
		for (std::size_t i = 0u; i < state->session_->pack.clubs.size(); ++i)
		{
			const auto& club = state->session_->pack.clubs[i];
			if (club.id != ctx.club_id)
				continue;
			club_idx = i;
			if (tells.empty())
			{
				for (const world::NpcDef& cnpc : club.npcs)
				{
					if (cnpc.id == ctx.npc.id)
					{
						tells = cnpc.ai_tells;
						break;
					}
				}
			}
			break;
		}
		if (tells.empty() && ctx.npc.role == world::NpcRole::rival)
		{
			if (const world::RivalArcDef* arc =
					world::find_rival_arc(state->session_->pack, ctx.npc.id))
			{
				for (const world::RivalStageDef& st : arc->stages)
				{
					if (st.club_id == ctx.club_id && st.deck_id == ctx.npc.deck_id)
					{
						tells = st.ai_tells;
						break;
					}
				}
			}
		}
	}
	const rules::AiProfile resumed_profile =
		ctx.ai_profile.has_value()
			? *ctx.ai_profile
			: world::effective_npc_ai_profile(
				  club_idx, ctx.npc, ctx.rematch_mode,
				  state->session_ != nullptr && state->session_->save.casual_assist,
				  state->session_ != nullptr && state->session_->save.master_league_tier > 0);
	state->set_seat_ai_profile(1, resumed_profile, tells);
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
	this->pending_attacker_ally_targets_.clear();
	this->pending_blocks_.clear();
	this->pending_blocker_order_.clear();
	this->pending_order_attacker_id_ = -1;
	this->selected_blocker_id_ = -1;
	this->selected_attacker_stack_card_id_.clear();
	this->pending_land_tap_color_.reset();
	this->loyalty_picker_perm_id_ = -1;
	this->loyalty_picker_page_ = 0;
	this->pending_loyalty_perm_id_ = -1;
	this->pending_alt_target_active_ = false;
	this->pending_adv_exile_target_active_ = false;
	this->adv_exile_picker_open_ = false;
	this->adv_exile_picker_page_ = 0;
	this->pending_escape_target_active_ = false;
	this->reset_alt_cast_for_hand(std::nullopt);
	this->clear_drag();
	this->clear_primary_confirm();
	this->clear_self_target_confirm();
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
	const std::size_t idx = static_cast<std::size_t>(seat);
	this->seat_ai_tiers_[idx] = tier;
	this->seat_ai_profiles_[idx] = rules::AiProfile::from_difficulty(tier);
	if (seat == 1)
	{
		this->ai_tier_ = tier;
	}
}

void DuelState::set_seat_ai_profile(int seat, const rules::AiProfile& profile,
									const std::vector<world::AiTellLine>& tells)
{
	if (seat < 0 || seat > 1)
	{
		return;
	}
	const std::size_t idx = static_cast<std::size_t>(seat);
	rules::AiProfile clamped = profile;
	clamped.clamp_to_valid_ranges();
	this->seat_ai_profiles_[idx] = clamped;
	this->seat_ai_tiers_[idx] = clamped.base_difficulty;
	this->seat_ai_tells_[idx] = tells;
	if (seat == 1)
	{
		this->ai_tier_ = clamped.base_difficulty;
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
		this->seat_is_ai_ = {true, true};
	}
	else
	{
		const bool has_human_backup =
			!(this->pre_spectator_seat_is_ai_[0] && this->pre_spectator_seat_is_ai_[1]);
		this->seat_is_ai_ =
			has_human_backup ? this->pre_spectator_seat_is_ai_ : std::array<bool, 2>{false, true};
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
		this->session_->announce_accessibility(paused ? "Spectator paused" : "Spectator resumed",
											   false);
	}
	this->mark_view_cache_dirty();
}

void DuelState::cycle_spectator_speed() noexcept
{
	if (this->spectator_speed_ == 1)
		this->spectator_speed_ = 2;
	else if (this->spectator_speed_ == 2)
		this->spectator_speed_ = 4;
	else
		this->spectator_speed_ = 1;
	if (this->session_)
	{
		this->session_->announce_accessibility(
			"Spectator speed " + to_dec_str(this->spectator_speed_) + "x", false);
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
	if (seat_needs_action(0))
		return 0;
	if (seat_needs_action(1))
		return 1;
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
			this->show_toast(this->spectator_paused_ ? "Spectator paused" : "Spectator resumed",
							 1.2f);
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
		this->show_toast("Speed " + to_dec_str(this->spectator_speed_) + "x", 1.2f);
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
				const labrador::RectangleF chip(x, layout.banner_strip.y + 2.0f, chips.chip_w,
												layout.banner_strip.height - 4.0f);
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
				const labrador::RectangleF ov_chip(x, layout.banner_strip.y + 2.0f, chips.chip_w,
												   layout.banner_strip.height - 4.0f);
				if (contains(ov_chip, pos))
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->show_toast("+" + to_dec_str(chips.overflow_count) +
										 " more cards in Seat 1 hand",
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
						this->match_.players[this->human_seat_idx()].hand[it->hand_index], -1,
						"Seat 0 hand", false);
					return true;
				}
			}
		}
	}
	return false;
}

void DuelState::update_foil_tilt(float dt, const PointerSnapshot& ptr, const UiInputSnapshot& ui)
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
			this->session_->app->mouse()->position(), this->camera_, this->viewport_);
		if (std::isfinite(mouse_world.x) && std::isfinite(mouse_world.y) && mouse_world.x >= 0.0f &&
			mouse_world.x <= logical_width && mouse_world.y >= 0.0f &&
			mouse_world.y <= this->view_height_)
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
				std::clamp((cy - this->view_height_ * 0.5f) / (this->view_height_ * 0.5f), -1.0f,
						   1.0f));
		}
	}
	else if (has_pointer)
	{
		if (this->modals_.top_kind() == DuelModalKind::inspector)
		{
			const float frame_y =
				76.0f + std::floor(std::max(0.0f, this->view_height_ - logical_height) * 0.5f);
			target_tilt = labrador::Vector2F(
				std::clamp((this->last_pointer_pos_.x - 144.0f) / 128.0f, -1.0f, 1.0f),
				std::clamp((this->last_pointer_pos_.y - (frame_y + 163.0f)) / 163.0f, -1.0f, 1.0f));
		}
		else
		{
			target_tilt = labrador::Vector2F(
				std::clamp((this->last_pointer_pos_.x - logical_width * 0.5f) /
							   (logical_width * 0.5f),
						   -1.0f, 1.0f),
				std::clamp((this->last_pointer_pos_.y - this->view_height_ * 0.5f) /
							   (this->view_height_ * 0.5f),
						   -1.0f, 1.0f));
		}
	}

	const float alpha = std::clamp(dt * 12.0f, 0.0f, 1.0f);
	this->foil_tilt_.x += (target_tilt.x - this->foil_tilt_.x) * alpha;
	this->foil_tilt_.y += (target_tilt.y - this->foil_tilt_.y) * alpha;
}

bool DuelState::zone_viewer_is_exile() const noexcept
{
	const GraveyardModalData* gm = this->modals_.find<GraveyardModalData>();
	return gm != nullptr && gm->show_exile;
}

int DuelState::ability_picker_perm_id() const noexcept
{
	const AbilityPickerModalData* ap = this->modals_.ability_picker();
	return ap != nullptr ? ap->perm_id : -1;
}

std::size_t DuelState::ability_picker_count() const noexcept
{
	const AbilityPickerModalData* ap = this->modals_.ability_picker();
	return ap != nullptr ? ap->indices.size() : 0u;
}

bool DuelState::show_graveyard_exile_view() const noexcept
{
	const GraveyardModalData* gm = this->modals_.find<GraveyardModalData>();
	if (gm == nullptr || !gm->show_exile)
	{
		return false;
	}
	const bool modal_gy =
		this->target_flow_.graveyard_target_mode() && this->target_flow_.awaiting_target();
	const bool trigger_gy =
		!this->is_spectator_mode() && trigger_targets_graveyard(this->match_, this->human_seat());
	return !(modal_gy || trigger_gy);
}

std::string DuelState::describe_focus_for_aria() const
{
	const DuelModalKind top_modal = this->modals_.top_kind();
	const ChoicePromptCursors& pc_cur = this->modals_.prompt_cursors();
	const ChoiceOverlayKind active_choice = this->active_choice_overlay();

	if (top_modal == DuelModalKind::menu)
	{
		const MenuModalData* menu = this->modals_.top_as<MenuModalData>();
		if (menu == nullptr)
			return {};
		if (menu->confirm_action != MenuConfirmAction::none)
		{
			return menu->confirm_cursor == 0 ? "Confirm action" : "Cancel";
		}
		switch (std::clamp(menu->cursor, 0, 3))
		{
		case 0:
			return "Menu: Resume";
		case 1:
			return "Menu: Audio and Settings";
		case 2:
			return this->puzzle_mode_ ? "Menu: Reset puzzle" : "Menu: Restart duel";
		default:
			return this->is_spectator_mode() ? "Menu: Leave spectator" : "Menu: Concede";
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
	if (top_modal == DuelModalKind::ability_picker)
	{
		if (const AbilityPickerModalData* ap = this->modals_.top_as<AbilityPickerModalData>())
		{
			const PagedListVisibleRange range = compute_paged_list_range(
				ap->indices.size(), ability_picker_items_per_page, ap->list.page);
			if (ap->list.focus == PagedListFocus::close)
			{
				return "Choose ability: Cancel";
			}
			if (ap->list.focus == PagedListFocus::prev)
			{
				return "Choose ability: Previous page";
			}
			if (ap->list.focus == PagedListFocus::next)
			{
				return "Choose ability: Next page";
			}
			if (range.count > 0)
			{
				const std::size_t idx =
					range.start +
					static_cast<std::size_t>(std::clamp(ap->list.cursor, 0, range.count - 1));
				const rules::Permanent* p = rules::find_permanent(this->match_, ap->perm_id);
				const rules::CardDef* def =
					(p != nullptr) ? this->catalog_.find(p->card_id) : nullptr;
				if (def != nullptr && idx < ap->indices.size())
				{
					const std::size_t ab_idx = ap->indices[idx];
					if (ab_idx < def->activated_abilities.size())
					{
						const auto& ab = def->activated_abilities[ab_idx];
						return "Choose ability: " +
							   (ab.label.empty() ? format_ability_picker_detail(ab) : ab.label);
					}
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
				return std::string("Rules help tab: ") +
					   labels[static_cast<std::size_t>(hm->cursor)];
			}
			if (hm->cursor == rules_help_cursor_prev)
				return "Rules help: Previous page";
			if (hm->cursor == rules_help_cursor_next)
				return "Rules help: Next page";
			return "Rules help: Close";
		}
	}
	auto describe_paged_focus = [](std::string_view prefix, const PagedListModalState& ls,
								   int per_page, std::size_t item_count,
								   auto&& describe_row) -> std::string
	{
		const PagedListVisibleRange range = compute_paged_list_range(item_count, per_page, ls.page);
		const std::string page_suffix = (range.pages > 1)
											? (", page " + to_dec_str(range.page + 1) + " of " +
											   to_dec_str(range.pages))
											: std::string{};
		switch (ls.focus)
		{
		case PagedListFocus::tab_you:
			return std::string(prefix) + ": Your tab" + page_suffix;
		case PagedListFocus::tab_opp:
			return std::string(prefix) + ": Opponent tab" + page_suffix;
		case PagedListFocus::prev:
			return std::string(prefix) + ": Previous page" + page_suffix;
		case PagedListFocus::next:
			return std::string(prefix) + ": Next page" + page_suffix;
		case PagedListFocus::close:
			return std::string(prefix) + ": Close";
		case PagedListFocus::row:
		{
			if (range.count <= 0)
			{
				return std::string(prefix) + ": Empty";
			}
			const std::size_t offset =
				range.start + static_cast<std::size_t>(std::clamp(ls.cursor, 0, range.count - 1));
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
											if (offset >= entries.size())
												return "Action log";
											return "Log: " + entries[entries.size() - 1u - offset];
										});
		}
		return "Action log";
	}
	if (top_modal == DuelModalKind::graveyard)
	{
		if (const GraveyardModalData* gm = this->modals_.top_as<GraveyardModalData>())
		{
			const bool modal_gy =
				this->target_flow_.graveyard_target_mode() && this->target_flow_.awaiting_target();
			const bool trigger_gy = !this->is_spectator_mode() &&
									trigger_targets_graveyard(this->match_, this->human_seat());
			const bool targeting_gy = modal_gy || trigger_gy;
			const bool show_exile = this->show_graveyard_exile_view();
			const int seat = modal_tab_to_seat(gm->list.owner, this->human_seat());
			const auto& ps = this->match_.players[static_cast<std::size_t>(seat)];
			const auto& zone = show_exile ? ps.exile : ps.graveyard;
			const std::string_view title = show_exile ? "Exile zone" : "Graveyard";
			return describe_paged_focus(
				title, gm->list, gy_items_per_page, zone.size(),
				[&](std::size_t offset) -> std::string
				{
					if (offset >= zone.size())
						return std::string(title);
					const std::size_t card_idx = zone.size() - 1u - offset;
					const rules::CardDef* def = this->catalog_.find(zone[card_idx]);
					std::string msg =
						std::string(title) + ": " + (def != nullptr ? def->name : zone[card_idx]);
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
			const auto& rows = (seat == this->opp_seat()) ? this->view_cache_.opp_support_rows
														  : this->view_cache_.player_support_rows;
			return describe_paged_focus(
				"Supports", sm->list, sup_items_per_page, rows.size(),
				[&](std::size_t offset) -> std::string
				{
					if (offset >= rows.size())
						return "Supports";
					const DuelCachedSupportRow& row = rows[offset];
					const rules::Permanent* p = rules::find_permanent(this->match_, row.perm_id);
					const rules::CardDef* def =
						p != nullptr ? this->catalog_.find(p->card_id) : nullptr;
					return "Support: " + (def != nullptr ? def->name : std::string("Card")) + ", " +
						   row.status;
				});
		}
		return "Supports";
	}
	if (top_modal == DuelModalKind::stack_popup)
	{
		if (const StackPopupModalData* sp = this->modals_.top_as<StackPopupModalData>())
		{
			return describe_paged_focus(
				"Stack", sp->list, stack_items_per_page, this->match_.stack.size(),
				[&](std::size_t offset) -> std::string
				{
					if (offset >= this->match_.stack.size())
						return "Stack";
					const rules::StackItem& item =
						this->match_.stack[this->match_.stack.size() - 1u - offset];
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
			return describe_paged_focus(
				"Picker", pm->list, picker_items_per_page, pm->ids.size(),
				[&](std::size_t offset) -> std::string
				{
					if (offset >= pm->ids.size())
						return "Picker";
					const int pid = pm->ids[offset];
					const rules::Permanent* p = rules::find_permanent(this->match_, pid);
					const rules::CardDef* def =
						p != nullptr ? this->catalog_.find(p->card_id) : nullptr;
					return "Pick: " + (def != nullptr ? def->name : ("#" + to_dec_str(pid)));
				});
		}
		return "Picker";
	}
	if (rules::match_over(this->match_))
	{
		if (this->skirmish_mode_)
		{
			if (pc_cur.result == 0)
				return "Result: Retry Seed";
			if (pc_cur.result == 1)
				return "Result: New Seed";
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
		return pc_cur.scry == 2 ? "Scry: Peek board"
								: (pc_cur.scry == 0 ? "Scry: Keep on top" : "Scry: Put on bottom");
	}
	if (active_choice == ChoiceOverlayKind::land_fetch)
	{
		if (const auto* fetch = this->match_.pending_land_fetch())
		{
			const int n = static_cast<int>(fetch->available_colors.size());
			if (pc_cur.fetch == n)
				return "Land fetch: Peek board";
			if (pc_cur.fetch >= 0 && pc_cur.fetch < n)
			{
				return std::string("Fetch basic land: ") +
					   rules::to_char(
						   fetch->available_colors[static_cast<std::size_t>(pc_cur.fetch)]);
			}
		}
	}
	if (active_choice == ChoiceOverlayKind::modal_choice)
	{
		if (const rules::CardDef* def = this->target_flow_.active_card_def(
				this->match_, this->catalog_, this->human_seat()))
		{
			const int count = static_cast<int>(def->modal_options.size());
			if (pc_cur.modal == count + 1)
				return "Choice: Peek board";
			if (pc_cur.modal == count)
				return "Choice: Cancel";
			if (pc_cur.modal >= 0 && pc_cur.modal < count)
			{
				return "Choice: " +
					   def->modal_options[static_cast<std::size_t>(pc_cur.modal)].label;
			}
		}
	}
	if (active_choice == ChoiceOverlayKind::x_stepper)
	{
		switch (pc_cur.x_stepper)
		{
		case DuelModalHost::x_cursor_minus:
			return "X stepper: Decrease X";
		case DuelModalHost::x_cursor_plus:
			return "X stepper: Increase X";
		case DuelModalHost::x_cursor_max:
			return "X stepper: Set X to max";
		case DuelModalHost::x_cursor_cast:
			return "X stepper: Cast X=" + to_dec_str(this->target_flow_.state().chosen_x);
		case DuelModalHost::x_cursor_cancel:
			return "X stepper: Cancel";
		case DuelModalHost::x_cursor_peek:
			return "X stepper: Peek board";
		default:
			break;
		}
	}
	if (this->match_.phase == rules::Phase::mulligan && !this->is_spectator_mode())
	{
		const auto& hand = this->match_.players[this->human_seat_idx()].hand;
		if (pc_cur.mulligan == 0)
			return "Mulligan: Keep hand";
		if (pc_cur.mulligan == 1)
			return "Mulligan: Redraw";
		const std::size_t idx = static_cast<std::size_t>(pc_cur.mulligan - 2);
		if (idx < hand.size())
		{
			const rules::CardDef* def = this->catalog_.find(hand[idx]);
			return "Hand card " + to_dec_str(idx + 1u) + ": " +
				   (def != nullptr ? def->name : hand[idx]);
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
			std::string msg =
				"Hand " + to_dec_str(idx + 1u) + " of " + to_dec_str(hand.size()) + ": ";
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
			return std::string("Mana ") + (b.is_colorless ? 'C' : rules::to_char(b.color)) + " " +
				   to_dec_str(b.untapped) + " of " + to_dec_str(b.total) + " open";
		}
	}
	else if (this->cursor_zone_ == CursorZone::player_board ||
			 this->cursor_zone_ == CursorZone::opp_board)
	{
		const int ctrl = (this->cursor_zone_ == CursorZone::player_board) ? this->human_seat()
																		  : this->opp_seat();
		const DuelLayoutRects layout = this->current_layout();
		const float row_y =
			(ctrl == this->human_seat()) ? layout.player_creature_y : layout.opp_creature_y;
		const auto slots = this->compute_board_slots(ctrl, row_y);
		const bool player_targetable =
			this->view_cache_.is_targeting &&
			((ctrl == this->human_seat()) ? this->view_cache_.plr_is_legal_target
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
				msg += " " +
					   to_dec_str(rules::effective_power(this->match_, *p, this->catalog_)) +
					   "/" +
					   to_dec_str(rules::effective_toughness(this->match_, *p, this->catalog_));
				if (p->shield_counters > 0)
					msg += ", shield " + to_dec_str(p->shield_counters);
				if (p->stun_counters > 0)
					msg += ", stun " + to_dec_str(p->stun_counters);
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
		const ControlEntry& entry =
			controls.items[std::min(this->cursor_index_, controls.count - 1u)];
		switch (entry.id)
		{
		case ControlId::primary:
			return "Control: " + this->view_cache_.primary_label;
		case ControlId::ctrl:
			return "Control: " + this->view_cache_.ctrl_label;
		case ControlId::left_action:
			return "Control: " + this->view_cache_.left_label;
		case ControlId::mid_action:
			return "Control: " + this->view_cache_.mid_label;
		case ControlId::undo_tap:
			return "Control: Undo last tap";
		case ControlId::puzzle_hint:
			return "Control: " + (this->view_cache_.puzzle_hint_label.empty()
									  ? std::string("Puzzle clue")
									  : this->view_cache_.puzzle_hint_label);
		case ControlId::puzzle_undo:
			return "Control: Undo puzzle step (" + to_dec_str(this->puzzle_undo_stack_.size()) +
				   ")";
		case ControlId::puzzle_reset:
			return "Control: Reset puzzle";
		case ControlId::stack:
			return "Control: Stack (" + to_dec_str(this->match_.stack.size()) + ")";
		case ControlId::supports:
			return "Control: Supports";
		case ControlId::graveyard:
			return "Control: Graveyard";
		case ControlId::exile:
			return "Control: Exile";
		case ControlId::help:
			return "Control: Rules help";
		case ControlId::log:
			return "Control: Action log";
		case ControlId::menu:
			return "Control: Menu";
		case ControlId::phase_pip:
		{
			const bool own_turn = (this->match_.active_player == this->human_seat());
			const rules::Phase pip_phase = duel_phase_pip_phase(entry.sub_index);
			const bool enabled =
				this->match_.player_controls[this->human_seat_idx()].phase_stops.has_stop(pip_phase,
																						  own_turn);
			return std::string("Phase stop ") + duel_phase_pip_label(entry.sub_index) +
				   (enabled ? " ON" : " OFF");
		}
		case ControlId::spectator_peek:
			return "Control: " + this->view_cache_.primary_label;
		case ControlId::spectator_speed:
			return "Control: " + this->view_cache_.ctrl_label;
		case ControlId::spectator_pause:
			return this->spectator_paused_ ? "Control: Play" : "Control: Pause";
		case ControlId::spectator_step:
			return "Control: Step";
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

	const bool show_exile_now =
		(top_modal == DuelModalKind::graveyard) && this->show_graveyard_exile_view();
	const MenuModalData* top_menu =
		(top_modal == DuelModalKind::menu) ? this->modals_.find<MenuModalData>() : nullptr;
	const MenuConfirmAction menu_confirm_now =
		(top_menu != nullptr) ? top_menu->confirm_action : MenuConfirmAction::none;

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
					std::string("Rules help opened, ") +
						labels[static_cast<std::size_t>(
							std::clamp(hm->tab, 0, rules_help_tab_count - 1))] +
						" tab",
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
		case DuelModalKind::ability_picker:
		{
			std::string msg = "Choose ability";
			if (const AbilityPickerModalData* ap = this->modals_.top_as<AbilityPickerModalData>())
			{
				if (const rules::Permanent* p = rules::find_permanent(this->match_, ap->perm_id))
				{
					if (const rules::CardDef* def = this->catalog_.find(p->card_id))
					{
						msg += " for " + def->name;
					}
				}
			}
			this->session_->announce_accessibility(msg, false);
			break;
		}
		case DuelModalKind::inspector:
			// Detailed inspector announcement is emitted by open_inspector().
			break;
		case DuelModalKind::cast_choice:
			this->session_->announce_accessibility("Cast choice dialog opened", false);
			break;
		case DuelModalKind::alt_cost_picker:
			this->session_->announce_accessibility("Alternate cost picker opened", false);
			break;
		case DuelModalKind::loyalty_picker:
			this->session_->announce_accessibility("Loyalty ability picker opened", false);
			break;
		case DuelModalKind::adventure_exile:
			this->session_->announce_accessibility("Adventure exile zone opened", false);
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
					std::string("Rules help: ") +
						labels[static_cast<std::size_t>(
							std::clamp(hm->tab, 0, rules_help_tab_count - 1))] +
						" tab, page " + to_dec_str(hm->page + 1) + " of " +
						to_dec_str(pages),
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
			this->session_->announce_accessibility("Scry choice: keep on top or put on bottom",
												   false);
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
		this->last_aria_zone_exile_ = (this->last_aria_modal_kind_ == DuelModalKind::graveyard) &&
									  this->show_graveyard_exile_view();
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
					to_dec_str(this->puzzle_.turn_limit) + " turns",
				false);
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
			const char* owner_lbl =
				this->is_spectator_mode()
					? (this->match_.active_player == 0 ? "Seat 0" : "Seat 1")
					: (this->match_.active_player == this->human_seat() ? "Your" : "Opponent");
			std::string msg;
			if (turn_changed)
			{
				msg = "Turn " + to_dec_str(this->match_.turn_number) + ", " + owner_lbl +
					  " turn, " + format_phase_aria_label(this->match_.phase);
			}
			else
			{
				msg = format_phase_aria_label(this->match_.phase);
			}
			const bool urgent_combat =
				!this->is_spectator_mode() &&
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

void DuelState::announce_inspector_card(const rules::CardDef& def, const rules::Permanent* perm,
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
		const int p = perm != nullptr ? rules::effective_power(this->match_, *perm, this->catalog_)
									  : def.power;
		const int t = perm != nullptr
						  ? rules::effective_toughness(this->match_, *perm, this->catalog_)
						  : def.toughness;
		out += " " + to_dec_str(p) + "/" + to_dec_str(t);
	}
	if (perm != nullptr)
	{
		if (perm->plus_one_counters > 0)
			out += ", plus " + to_dec_str(perm->plus_one_counters);
		if (perm->minus_one_counters > 0)
			out += ", minus " + to_dec_str(perm->minus_one_counters);
		if (perm->shield_counters > 0)
			out += ", shield " + to_dec_str(perm->shield_counters);
		if (perm->stun_counters > 0)
			out += ", stun " + to_dec_str(perm->stun_counters);
		if (perm->charge_counters > 0)
			out += ", charge " + to_dec_str(perm->charge_counters);
		if (perm->damage > 0)
			out += ", damage " + to_dec_str(perm->damage);
		if (perm->tapped)
			out += ", tapped";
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

void DuelState::set_resume_context(DuelResumeKind kind, int round_index,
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
	return this->session_ && this->session_->enable_saves && !this->tutorial_mode_ &&
		   !this->puzzle_mode_ && !this->skirmish_mode_ && !this->is_spectator_mode() &&
		   this->launch_mode_ != DuelLaunchMode::what_if_branch &&
		   this->launch_mode_ != DuelLaunchMode::spire && !this->result_recorded_ &&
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
		ctx.is_title_defense =
			(this->resume_kind_ == DuelResumeKind::campaign) && this->is_title_defense_;
		ctx.round_index = this->resume_round_index_;
		ctx.player_deck_name = this->player_deck_name_;
		ctx.player_deck_cards = this->player_deck_cards_;
		ctx.opp_deck_cards = this->opp_deck_cards_;
		ctx.ai_profile = this->seat_ai_profiles_[1];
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
		record_diagnostics_line(std::string("DuelState::checkpoint_resume_state failed: ") +
								ex.what());
		this->show_toast("Warning: checkpoint save failed", 2.4f);
	}
	catch (...)
	{
		record_diagnostics_line("DuelState::checkpoint_resume_state failed: unknown exception.");
		this->show_toast("Warning: checkpoint save failed", 2.4f);
	}
}

void DuelState::clear_duel_resume_checkpoint()
{
	if (!this->session_ || !this->session_->enable_saves || this->tutorial_mode_ ||
		this->puzzle_mode_ || this->skirmish_mode_ || this->is_spectator_mode() ||
		this->launch_mode_ == DuelLaunchMode::what_if_branch ||
		this->launch_mode_ == DuelLaunchMode::spire)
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
		record_diagnostics_line(std::string("DuelState::clear_duel_resume_checkpoint failed: ") +
								ex.what());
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
	if (apply_puzzle_turn_limit(this->match_, this->puzzle_.goal, this->puzzle_.turn_limit,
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
	if (this->launch_mode_ == DuelLaunchMode::spire && this->npc_.duel_bgm.empty())
	{
		this->session_->audio.request_bgm(BgmTrack::spire);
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
				this->session_->audio.request_music(assets.rival_stage_duel_bgm(stage), fallback,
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
				this->session_->audio.request_music(assets.npc_duel_bgm(*club, npc), fallback,
													assets.npc_duel_bgm_stem(*club, npc));
				return;
			}
		}
		this->session_->audio.request_music(assets.club_duel_bgm(*club), fallback,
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
	if (this->tutorial_mode_ && this->launch_mode_ == DuelLaunchMode::standard)
	{
		this->launch_mode_ = DuelLaunchMode::tutorial;
	}
	this->active_duel_mood_id_ = this->resolve_duel_mood_id();
	if (this->launch_mode_ == DuelLaunchMode::what_if_branch &&
		this->what_if_initial_state_.has_value())
	{
		this->match_ = std::move(*this->what_if_initial_state_);
		this->what_if_initial_state_.reset();
		this->initial_starting_player_ = this->match_.starting_player;
		this->initial_with_mulligan_ = false;
		this->initial_match_config_ = this->match_.config;
		this->ai_think_job_.reset();
		this->ai_timer_ = this->current_ai_step_delay();
		this->auto_pass_timer_ = this->current_auto_pass_delay();
		this->sync_feedback_snapshots();
		this->show_toast("What-If branch active", 2.0f);
		this->check_match_finished();
	}
	else if (this->resumed_from_snapshot_ && this->resumed_match_state_.has_value())
	{
		this->match_ = std::move(*this->resumed_match_state_);
		this->resumed_match_state_.reset();
		this->initial_starting_player_ = this->match_.starting_player;
		this->initial_with_mulligan_ = true;
		this->initial_match_config_ = this->match_.config;
		// Sanitize resumed combat selections against live phase and legality rules.
		if (!rules::needs_attacker_declaration(this->match_) ||
			this->match_.active_player != this->human_seat() || this->is_spectator_mode())
		{
			this->pending_attackers_.clear();
		}
		else
		{
			std::vector<int> clean_attackers;
			clean_attackers.reserve(this->pending_attackers_.size());
			for (const int id : this->pending_attackers_)
			{
				if (contains_id(clean_attackers, id))
					continue;
				const rules::Permanent* p = rules::find_permanent(this->match_, id);
				if (p != nullptr && p->controller == this->human_seat() &&
					rules::can_attack(this->match_, *p, this->catalog_))
				{
					clean_attackers.push_back(id);
				}
			}
			this->pending_attackers_ = std::move(clean_attackers);
		}
		if (!rules::needs_blocker_declaration(this->match_) ||
			(1 - this->match_.active_player) != this->human_seat() || this->is_spectator_mode())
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
				if (contains_id(seen_blockers, b.blocker_id))
					continue;
				if (!contains_id(this->match_.combat.attackers, b.attacker_id))
					continue;
				const rules::Permanent* blk = rules::find_permanent(this->match_, b.blocker_id);
				const rules::Permanent* atk = rules::find_permanent(this->match_, b.attacker_id);
				if (blk != nullptr && atk != nullptr && blk->controller == this->human_seat() &&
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
					   : (this->match_.phase == rules::Phase::mulligan ? "Keep or Mulligan"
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
	this->transition_.start_fade_in(this->session_->palette.bg, 0.15f,
									this->session_->save.reduce_motion);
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
				this->academy_preset_ =
					build_academy_lesson(this->session_->pack, this->puzzle_.id);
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
				if (found_npc)
					break;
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
			const bool has_back = def->multi_face_kind != rules::MultiFaceKind::none &&
								  def->back_face.has_value();
			if (!has_back)
			{
				this->inspector_show_back_face_ = false;
			}
			const rules::CardDef shown =
				(has_back && this->inspector_show_back_face_)
					? rules::make_face_card_def(*def, *def->back_face)
					: *def;
			insp->attached_summary =
				(insp->perm_id >= 0) ? this->format_attached_summary(insp->perm_id) : std::string{};
			insp->wrapped_rules =
				wrap_ui_text(*resources, route_accessible_font(this->session_->mono_font),
							 shown.rules_text, 218.0f, this->camera_.scale);
			insp->wrapped_flavor =
				wrap_ui_text(*resources, route_accessible_font(this->session_->small_font),
							 shown.flavor_text, 218.0f, this->camera_.scale);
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
	if (this->is_spectator_mode() || !this->modals_.empty() || rules::match_over(this->match_))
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
		if (atk != nullptr && rules::effective_keywords(this->match_, *atk, this->catalog_)
								  .has(rules::Keyword::menace))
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
		if (!this->active_duel_mood_id_.empty())
		{
			this->session_->set_mood_override(this->active_duel_mood_id_);
		}
		this->session_->set_focus_muted(false);
	}
}

void DuelState::on_deactivated()
{
	if (this->session_ != nullptr)
	{
		this->session_->clear_mood_override();
		this->session_->audio.set_adaptive_intensity(0.0f, 0.0f);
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
	if (this->is_spectator_mode())
		return false;
	const rules::PendingScry* scry = this->match_.pending_scry();
	return rules::needs_scry_choice(this->match_) && scry != nullptr &&
		   scry->player == this->human_seat();
}

bool DuelState::human_needs_forced_discard() const noexcept
{
	if (this->is_spectator_mode())
		return false;
	const rules::PendingDiscard* discard = this->match_.pending_discard();
	return rules::needs_forced_discard(this->match_) && discard != nullptr &&
		   discard->player == this->human_seat();
}

bool DuelState::human_needs_forced_sacrifice() const noexcept
{
	if (this->is_spectator_mode())
		return false;
	const rules::PendingSacrifice* sacrifice = this->match_.pending_sacrifice();
	return rules::needs_forced_sacrifice(this->match_, this->catalog_) && sacrifice != nullptr &&
		   sacrifice->player == this->human_seat();
}

bool DuelState::human_needs_land_fetch() const noexcept
{
	if (this->is_spectator_mode())
		return false;
	const rules::PendingLandFetch* fetch = this->match_.pending_land_fetch();
	return rules::needs_land_fetch(this->match_) && fetch != nullptr &&
		   fetch->player == this->human_seat();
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

bool DuelState::is_menu_restart_disabled() const noexcept
{
	return this->is_bracket_or_limited_mode() ||
		   this->launch_mode_ == DuelLaunchMode::what_if_branch ||
		   this->launch_mode_ == DuelLaunchMode::spire;
}

bool DuelState::is_rival_arc_duel() const noexcept
{
	return this->session_ && !this->puzzle_mode_ && !this->tutorial_mode_ &&
		   !this->skirmish_mode_ && this->resume_kind_ == DuelResumeKind::campaign &&
		   world::find_rival_arc(this->session_->pack, this->npc_.id) != nullptr;
}

bool DuelState::is_result_rematch_disabled() const noexcept
{
	return !this->allow_rematch_ || this->is_bracket_or_limited_mode() || this->is_title_defense_ ||
		   this->is_rival_arc_duel();
}

std::optional<std::size_t> DuelState::next_pack_puzzle_index() const noexcept
{
	if (!this->puzzle_mode_ || this->puzzle_.is_lesson || this->academy_preset_.has_value() ||
		!this->session_)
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
			return (i + 1u < ids.size()) ? std::optional<AcademyLessonId>(ids[i + 1u])
										 : std::nullopt;
		}
	}
	return std::nullopt;
}

bool DuelState::has_next_puzzle_result_action() const noexcept
{
	if (!this->puzzle_mode_ || this->is_spectator_mode() || !this->match_.winner.has_value() ||
		*this->match_.winner != this->human_seat())
	{
		return false;
	}
	return this->next_pack_puzzle_index().has_value() || this->next_academy_lesson_id().has_value();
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
	this->seat_ai_tiers_ = {this->ai_tier_, this->ai_tier_};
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
	return (this->is_result_rematch_disabled() || this->skirmish_mode_) ? res.solo_exit_btn
																		: res.hall_btn;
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
		if (rules::can_activate_ability(this->match_, this->catalog_, this->human_seat(), perm_id,
										i))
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
		if (rules::can_activate_ability(this->match_, this->catalog_, this->human_seat(), perm_id,
										i))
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
	this->modals_.open_ability_picker(perm_id, std::move(indices));
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->mark_view_cache_dirty();
	return true;
}

void DuelState::close_ability_picker() noexcept
{
	if (!this->modals_.has(DuelModalKind::ability_picker))
	{
		return;
	}
	this->modals_.close_kind(DuelModalKind::ability_picker);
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
	if (pc.mode == TargetingMode::forced_sacrifice || pc.mode == TargetingMode::equip_ability)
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
		const auto& effs = def->activated_abilities[pc.ability_index].effects;
		for (const rules::SpellEffect& e : effs)
		{
			if (is_harmful_effect_kind(e.kind))
			{
				return true;
			}
		}
		return false;
	}
	const rules::CardDef* def =
		this->target_flow_.active_card_def(this->match_, this->catalog_, this->human_seat());
	if (def == nullptr)
	{
		return false;
	}
	const bool picking_fight_second = pc.primary_target.kind != rules::TargetKind::none &&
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
	return compute_duel_layout_rects(this->view_height_, this->safe_top_, this->safe_bottom_,
									 this->left_handed_);
}

std::vector<BoardSlotHit> DuelState::to_slot_hits(const std::vector<BoardSlotItem>& slots) const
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
			this->modals_.close_kind(DuelModalKind::graveyard);
			this->modals_.close_kind(DuelModalKind::support);
			this->modals_.close_kind(DuelModalKind::stack_popup);
		}
		if (this->match_.command_log.size() >= codec::k_max_command_log_items)
		{
			this->command_log_overflowed_ = true;
		}
		(void)this->sync_forced_prompt_cursor();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		return;
	case TargetFlowStatus::open_stack_popup:
		this->modals_.open_stack_popup();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		return;
	case TargetFlowStatus::open_graveyard_picker:
		this->modals_.open_graveyard(0, false);
		this->session_->audio.play_sfx(SfxId::ui_tap);
		return;
	case TargetFlowStatus::open_support_picker:
		this->modals_.open_support(res.support_picker_tab);
		this->session_->audio.play_sfx(SfxId::ui_tap);
		return;
	case TargetFlowStatus::needs_stack_picker:
		this->open_stack_picker(res.stack_picker_mode, res.stack_picker_card_id,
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
	if (this->match_.command_log.size() >= codec::k_max_command_log_items)
	{
		this->command_log_overflowed_ = true;
	}
	(void)this->sync_forced_prompt_cursor();
}

void DuelState::dispatch_target_tap(const labrador::Vector2F& pos)
{
	const DuelLayoutRects layout = this->current_layout();
	const auto opp_hits =
		this->to_slot_hits(this->compute_board_slots(this->opp_seat(), layout.opp_creature_y));
	const auto plr_hits =
		this->to_slot_hits(this->compute_board_slots(this->human_seat(), layout.player_creature_y));
	const TargetingMode mode = this->target_flow_.active_mode(this->match_, this->human_seat());
	if (mode != TargetingMode::none)
	{
		const std::vector<rules::Target> legal =
			this->target_flow_.legal_targets(this->match_, this->catalog_, this->human_seat());
		const bool allow_player_targets =
			mode != TargetingMode::equip_ability && mode != TargetingMode::forced_sacrifice;
		if (allow_player_targets && contains(layout.opp_life_rect, pos))
		{
			const rules::Target cand{rules::TargetKind::player, this->opp_seat()};
			if (contains_target(legal, cand))
			{
				this->dispatch_target_choice(cand);
				return;
			}
		}
		else if (allow_player_targets && contains(layout.player_life_rect, pos))
		{
			const rules::Target cand{rules::TargetKind::player, this->human_seat()};
			if (contains_target(legal, cand))
			{
				this->dispatch_target_choice(cand);
				return;
			}
		}
		else
		{
			// Allow spells/abilities/triggers targeting EffectTarget::any to hit allies.
			for (int seat = 0; seat < 2; ++seat)
			{
				if (seat == this->human_seat() &&
					(mode == TargetingMode::equip_ability ||
					 mode == TargetingMode::forced_sacrifice))
				{
					continue;
				}
				for (const auto& [ally_id, rect] : this->compute_ally_chip_rects(seat, layout))
				{
					if (contains(rect, pos))
					{
						const rules::Target cand{rules::TargetKind::permanent, ally_id};
						if (contains_target(legal, cand))
						{
							this->dispatch_target_choice(cand);
							return;
						}
					}
				}
			}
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
					const rules::Target cand{rules::TargetKind::permanent, id};
					if (contains_target(legal, cand))
					{
						legal_ids.push_back(id);
					}
				}
				const bool needs_picker = hit_slot->is_token_stack && legal_ids.size() > 1 &&
										  DuelTargetFlow::tokens_have_mixed_state(
											  this->match_, legal_ids, this->pending_blocks_);
				if (!legal_ids.empty() && !needs_picker)
				{
					this->dispatch_target_choice(
						rules::Target{rules::TargetKind::permanent, legal_ids.front()});
					return;
				}
			}
		}
	}
	if (this->puzzle_mode_)
	{
		const rules::MatchState pre_state = this->match_;
		const TargetFlowResult res = this->target_flow_.resolve_target_tap(
			this->match_, this->catalog_, this->human_seat(), pos, layout, opp_hits, plr_hits,
			this->pending_blocks_);
		if (is_committed_target_flow_status(res.status))
		{
			this->record_puzzle_action_snapshot(pre_state);
		}
		this->apply_target_flow_result(res);
		return;
	}
	this->apply_target_flow_result(
		this->target_flow_.resolve_target_tap(this->match_, this->catalog_, this->human_seat(), pos,
											  layout, opp_hits, plr_hits, this->pending_blocks_));
}

void DuelState::dispatch_target_choice(const rules::Target& target)
{
	if (this->needs_self_target_confirm(target))
	{
		const bool already_armed = this->self_target_confirm_armed_ &&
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
	this->puzzle_wrapped_hint_ =
		this->puzzle_wrapped_hints_.empty() ? std::string{} : this->puzzle_wrapped_hints_.front();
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
	if (!this->puzzle_undo_stack_.empty() && contains(duel_puzzle_undo_rect(layout, true), pos))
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
	if (this->is_spectator_mode() || this->target_flow_.state().active ||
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
	this->last_player_saga_chapters_ =
		this->match_.stats.total_saga_chapters[this->human_seat_idx()];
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
	this->feedback_observer_.reset(this->match_, &this->catalog_);

	const DuelLayoutRects layout = this->current_layout();
	const auto human_slots =
		this->compute_board_slots(this->human_seat(), layout.player_creature_y);
	const auto opp_slots = this->compute_board_slots(this->opp_seat(), layout.opp_creature_y);
	auto slot_center_from = [&](int controller, int perm_id) noexcept -> labrador::Vector2F
	{
		const float row_y =
			(controller == this->human_seat()) ? layout.player_creature_y : layout.opp_creature_y;
		const auto& row_slots = (controller == this->human_seat()) ? human_slots : opp_slots;
		for (const BoardSlotItem& slot : row_slots)
		{
			if (contains_id(slot.instance_ids, perm_id))
			{
				return labrador::Vector2F(slot.rect.x + slot.rect.width * 0.5f,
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
		this->last_perm_damages_.push_back(PermDamageSnapshot{perm.instance_id, perm.damage});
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
	{ return labrador::Vector2F(r.x + r.width * 0.5f, r.y + r.height * 0.5f); };
	const labrador::Vector2F plr_deck_pos(layout.player_counts_rect.x + 24.0f,
										  layout.player_counts_rect.y +
											  layout.player_counts_rect.height * 0.5f);
	const labrador::Vector2F opp_deck_pos(layout.opp_counts_rect.x + 30.0f,
										  layout.opp_counts_rect.y +
											  layout.opp_counts_rect.height * 0.5f);
	const labrador::Vector2F plr_hand_pos = rect_center(layout.hand_area);
	const labrador::Vector2F plr_play_pos = this->last_played_hand_anchor_.has_value()
												? rect_center(*this->last_played_hand_anchor_)
												: plr_hand_pos;
	const labrador::Vector2F opp_hand_pos(layout.opp_counts_rect.x + 12.0f,
										  layout.opp_counts_rect.y +
											  layout.opp_counts_rect.height * 0.5f);
	const labrador::Vector2F plr_gy_pos = rect_center(layout.player_gy_btn_rect);
	const labrador::Vector2F opp_gy_pos = rect_center(layout.opp_gy_btn_rect);
	const labrador::Vector2F plr_exile_pos = rect_center(layout.player_exile_rect);
	const labrador::Vector2F opp_exile_pos = rect_center(layout.opp_exile_rect);
	const labrador::Vector2F stack_pos = rect_center(layout.stack_badge_rect);
	const float plr_life_fx_x =
		layout.left_handed ? (layout.player_life_rect.x - 18.0f)
						   : (layout.player_life_rect.x + layout.player_life_rect.width + 18.0f);
	const labrador::Vector2F plr_life_fx(std::clamp(plr_life_fx_x, 12.0f, logical_width - 12.0f),
										 layout.player_life_rect.y +
											 layout.player_life_rect.height * 0.5f);
	const labrador::Vector2F opp_life_fx(layout.opp_life_rect.x + layout.opp_life_rect.width * 0.5f,
										 layout.opp_life_rect.y +
											 layout.opp_life_rect.height * 0.5f);

	const int cur_p_life = this->match_.players[this->human_seat_idx()].life;
	const int cur_o_life = this->match_.players[this->opp_seat_idx()].life;
	const bool combat_dmg_transition =
		(this->last_seen_phase_ == rules::Phase::combat_first_strike_damage ||
		 this->last_seen_phase_ == rules::Phase::combat_damage ||
		 this->match_.phase == rules::Phase::combat_first_strike_damage ||
		 this->match_.phase == rules::Phase::combat_damage ||
		 (this->last_seen_phase_ == rules::Phase::combat_attackers &&
		  !this->last_attackers_.empty()) ||
		 (this->last_seen_phase_ == rules::Phase::combat_blockers &&
		  !this->last_attackers_.empty()));
	const DuelFeedbackSignals signals =
		this->feedback_observer_.consume(this->match_, &this->catalog_);
	const bool new_log_has_lifelink = signals.has_lifelink_gain;
	const bool new_log_has_counter = signals.has_counter_spell;
	const bool new_log_has_bounce = signals.has_bounce;
	const bool log_appended = !signals.new_events.empty();
	bool used_play_anchor = false;
	if (signals.recommended_hitstop_s > 0.0f && !reduce_motion &&
		this->session_->save.ai_speed != world::AiSpeed::fast)
	{
		this->vfx_.trigger_hitstop(signals.recommended_hitstop_s, reduce_motion);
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
		this->vfx_.spawn_floating_text(labrador::Vector2F(plr_life_fx.x, plr_life_fx.y - 6.0f),
									   (delta > 0 ? "+" : "") + to_dec_str(delta),
									   delta > 0 ? pal.success : pal.danger);
		if (delta < 0)
		{
			play_hit = true;
			any_combat_hit = true;
			this->vfx_.trigger_shake(std::min(5.0f, 1.5f + static_cast<float>(-delta) * 0.5f),
									 0.22f, reduce_motion);
			this->vfx_.spawn_burst(plr_life_fx, pal.danger, 8, 52.0f, reduce_motion);
			this->vfx_.spawn_clash_ring(plr_life_fx, pal.danger, 0.24f, 24.0f, reduce_motion);
			if (!combat_dmg_transition)
			{
				this->vfx_.spawn_damage_stream(find_damage_source_pos(), plr_life_fx, pal.danger,
											   std::clamp(-delta, 1, 4), reduce_motion);
			}
			if (this->session_)
			{
				const std::string who = this->is_spectator_mode() ? "Seat 0" : "You";
				this->session_->announce_accessibility(who + " lost " + to_dec_str(-delta) +
														   " life, " + to_dec_str(cur_p_life) +
														   " remaining",
													   !this->is_spectator_mode());
			}
		}
		else
		{
			this->vfx_.spawn_burst(plr_life_fx, pal.success, 6, 40.0f, reduce_motion);
			if (new_log_has_lifelink)
			{
				this->vfx_.spawn_lifelink_stream(find_lifelink_center(this->human_seat()),
												 plr_life_fx, pal.success, std::clamp(delta, 2, 4),
												 reduce_motion);
			}
			else
			{
				this->vfx_.spawn_projectile_stream(stack_pos, plr_life_fx, pal.success,
												   std::clamp(delta, 1, 3), 0.28f, 4.5f, 0.055f,
												   reduce_motion);
			}
			if (this->session_)
			{
				const std::string who = this->is_spectator_mode() ? "Seat 0" : "You";
				this->session_->announce_accessibility(who + " gained " + to_dec_str(delta) +
														   " life, " + to_dec_str(cur_p_life) +
														   " total",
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
		this->vfx_.spawn_floating_text(labrador::Vector2F(opp_life_fx.x, opp_life_fx.y - 2.0f),
									   (delta > 0 ? "+" : "") + to_dec_str(delta),
									   delta > 0 ? pal.success : pal.danger);
		if (delta < 0)
		{
			play_hit = true;
			any_combat_hit = true;
			this->vfx_.trigger_shake(std::min(5.0f, 1.5f + static_cast<float>(-delta) * 0.5f),
									 0.22f, reduce_motion);
			this->vfx_.spawn_burst(opp_life_fx, pal.danger, 8, 52.0f, reduce_motion);
			this->vfx_.spawn_clash_ring(opp_life_fx, pal.danger, 0.24f, 24.0f, reduce_motion);
			if (!combat_dmg_transition)
			{
				this->vfx_.spawn_damage_stream(find_damage_source_pos(), opp_life_fx, pal.danger,
											   std::clamp(-delta, 1, 4), reduce_motion);
			}
			if (this->session_)
			{
				const std::string who = this->is_spectator_mode() ? "Seat 1" : this->npc_.name;
				this->session_->announce_accessibility(who + " lost " + to_dec_str(-delta) +
														   " life, " + to_dec_str(cur_o_life) +
														   " remaining",
													   false);
			}
		}
		else
		{
			this->vfx_.spawn_burst(opp_life_fx, pal.success, 6, 40.0f, reduce_motion);
			if (new_log_has_lifelink)
			{
				this->vfx_.spawn_lifelink_stream(find_lifelink_center(this->opp_seat()),
												 opp_life_fx, pal.success, std::clamp(delta, 2, 4),
												 reduce_motion);
			}
			else
			{
				this->vfx_.spawn_projectile_stream(stack_pos, opp_life_fx, pal.success,
												   std::clamp(delta, 1, 3), 0.28f, 4.5f, 0.055f,
												   reduce_motion);
			}
			if (this->session_)
			{
				const std::string who = this->is_spectator_mode() ? "Seat 1" : this->npc_.name;
				this->session_->announce_accessibility(who + " gained " + to_dec_str(delta) +
														   " life, " + to_dec_str(cur_o_life) +
														   " total",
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
				if (!atk_pt.has_value())
					continue;
				int atk_ctrl = this->human_seat();
				for (const PermSnapshot& snap : this->last_perm_snapshots_)
				{
					if (snap.instance_id == atk_id)
					{
						atk_ctrl = snap.controller;
						break;
					}
				}
				bool had_blocker = false;
				for (const rules::BlockAssignment& b : this->last_blocks_)
				{
					if (b.attacker_id != atk_id)
						continue;
					had_blocker = true;
					if (const auto blk_pt = prev_perm_center(b.blocker_id))
					{
						this->vfx_.spawn_combat_lunge(atk_id, *atk_pt, *blk_pt, 12.0f, 0.22f,
													  reduce_motion);
						this->vfx_.spawn_combat_lunge(b.blocker_id, *blk_pt, *atk_pt, 10.0f, 0.22f,
													  reduce_motion);
					}
				}
				if (!had_blocker)
				{
					const labrador::Vector2F face_pt =
						(atk_ctrl == this->human_seat()) ? opp_life_fx : plr_life_fx;
					this->vfx_.spawn_combat_lunge(atk_id, *atk_pt, face_pt, 14.0f, 0.24f,
												  reduce_motion);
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
			const std::size_t drawn =
				std::min<std::size_t>(3, cur_hand - this->last_player_hand_size_);
			for (std::size_t i = 0; i < drawn; ++i)
			{
				const std::size_t idx = cur_hand - drawn + i;
				const std::string& cid = this->match_.players[this->human_seat_idx()].hand[idx];
				this->vfx_.spawn_card_flight(
					plr_deck_pos,
					labrador::Vector2F(plr_hand_pos.x + (static_cast<float>(i) - 0.5f) * 10.0f,
									   plr_hand_pos.y),
					this->flight_colour_for_card(cid), this->flight_label_for_card(cid), 0.22f,
					22.0f, reduce_motion);
			}
		}
		if (o_hand_grew && (!new_log_has_bounce || o_lib_shrank))
		{
			const std::size_t drawn =
				std::min<std::size_t>(3, cur_opp_hand - this->last_opp_hand_size_);
			for (std::size_t i = 0; i < drawn; ++i)
			{
				this->vfx_.spawn_card_flight(opp_deck_pos, opp_hand_pos, pal.border, "", 0.20f,
											 12.0f, reduce_motion);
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
			const labrador::Vector2F src =
				item.from_flashback
					? (item.controller == this->human_seat() ? plr_gy_pos : opp_gy_pos)
					: (item.controller == this->human_seat() ? plr_play_pos : opp_hand_pos);
			if (!item.from_flashback && item.controller == this->human_seat())
			{
				used_play_anchor = true;
			}
			this->vfx_.spawn_card_flight(
				src, stack_pos,
				item.from_flashback ? pal.accent : this->flight_colour_for_card(item.card_id),
				this->flight_label_for_card(item.card_id), 0.22f, 20.0f, reduce_motion);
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
				upsert_anim(this->trigger_pulses_, item.source_permanent_id,
							trigger_pulse_duration);
			}
		}
	}

	// Detect countered spells via action log OR disappearing spell targeted by a counter spell.
	bool counter_detected = new_log_has_counter || signals.trigger_counter_sfx;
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
					for (const rules::SpellEffect& eff : sdef->effects)
					{
						if (eff.kind == rules::EffectKind::counter_spell)
						{
							counter_detected = true;
							break;
						}
					}
				}
			}
			if (counter_detected)
				break;
		}
	}
	if (counter_detected)
	{
		this->vfx_.spawn_counter_shatter(stack_pos, reduce_motion, 0.38f);
		this->session_->audio.play_sfx(SfxId::counter_shatter);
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
	const auto human_slots =
		this->compute_board_slots(this->human_seat(), layout.player_creature_y);
	const auto opp_slots = this->compute_board_slots(this->opp_seat(), layout.opp_creature_y);
	auto slot_center_from = [&](int controller, int perm_id) noexcept -> labrador::Vector2F
	{
		const float row_y =
			(controller == this->human_seat()) ? layout.player_creature_y : layout.opp_creature_y;
		const auto& row_slots = (controller == this->human_seat()) ? human_slots : opp_slots;
		for (const BoardSlotItem& slot : row_slots)
		{
			if (contains_id(slot.instance_ids, perm_id))
			{
				return labrador::Vector2F(slot.rect.x + slot.rect.width * 0.5f,
										  slot.rect.y + slot.rect.height * 0.5f);
			}
		}
		return labrador::Vector2F(logical_width * 0.5f, row_y + 30.0f);
	};
	int etb_flights = 0;
	std::optional<std::vector<DuelLandBadge>> human_land_badges_cache;
	std::optional<std::vector<DuelLandBadge>> opp_land_badges_cache;
	auto land_anchor_for = [&](int controller, const rules::CardDef* def) -> labrador::Vector2F
	{
		const bool is_human = (controller == this->human_seat());
		auto& cache = is_human ? human_land_badges_cache : opp_land_badges_cache;
		if (!cache.has_value())
		{
			cache = this->compute_land_badges(controller, layout);
		}
		if (def != nullptr)
		{
			for (const rules::ManaColor mc : def->produces_colors)
			{
				for (const DuelLandBadge& badge : *cache)
				{
					if (badge.color == mc)
					{
						return rect_center(badge.rect);
					}
				}
			}
		}
		if (!cache->empty())
		{
			return rect_center(cache->front().rect);
		}
		return is_human ? labrador::Vector2F(90.0f, layout.player_land_y + 13.0f)
						: labrador::Vector2F(176.0f, layout.opp_land_y + 10.0f);
	};

	for (const rules::Permanent& perm : this->match_.battlefield)
	{
		cur_perm_ids.push_back(perm.instance_id);
		cur_damages.push_back(PermDamageSnapshot{perm.instance_id, perm.damage});

		const rules::CardDef* def = this->catalog_.find(perm.card_id);
		const bool is_creature = (def != nullptr && def->type == rules::CardType::creature);
		const bool is_land_card = (def != nullptr && def->type == rules::CardType::land);
		const labrador::Vector2F slot_center = slot_center_from(perm.controller, perm.instance_id);
		const bool is_new_perm = !contains_id(this->last_seen_perm_ids_, perm.instance_id);
		if (is_creature)
		{
			cur_creature_ids.push_back(perm.instance_id);
			if (is_new_perm && !reduce_motion)
			{
				upsert_anim(this->perm_pop_ins_, perm.instance_id, pop_in_duration);
			}
		}
		if (is_new_perm && !is_land_card && !reduce_motion)
		{
			const int eff_pow =
				is_creature ? rules::effective_power(this->match_, perm, this->catalog_) : 0;
			const bool heavy_slam =
				(def != nullptr && def->rarity == rules::CardRarity::rare) || eff_pow >= 4;
			this->vfx_.trigger_card_slam(perm.instance_id, slot_center, heavy_slam,
										 heavy_slam ? 0.24f : 0.18f, heavy_slam ? 1.32f : 1.20f,
										 reduce_motion);
		}
		if (is_new_perm && etb_flights < 4)
		{
			++etb_flights;
			const bool from_human = (perm.controller == this->human_seat());
			const labrador::Vector2F from = from_human ? plr_play_pos : opp_hand_pos;
			if (from_human)
			{
				used_play_anchor = true;
			}
			const labrador::Vector2F to =
				is_land_card ? land_anchor_for(perm.controller, def) : slot_center;
			this->vfx_.spawn_card_flight(from, to, this->flight_colour_for_card(perm.card_id),
										 this->flight_label_for_card(perm.card_id), 0.22f, 18.0f,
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
				const int eff_tough =
					is_creature ? rules::effective_toughness(this->match_, perm, this->catalog_)
								: 999;
				const bool lethal_hit = is_creature && (perm.damage >= eff_tough);
				if (lethal_hit)
				{
					any_lethal_hit = true;
				}
				this->vfx_.spawn_clash_ring(slot_center, lethal_hit ? pal.accent : pal.danger,
											0.24f, lethal_hit ? 30.0f : 22.0f, reduce_motion);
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
		if (is_human_ctrl)
			p_perm_exited = true;
		else
			o_perm_exited = true;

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
					snap.last_center, is_human_ctrl ? plr_hand_pos : opp_hand_pos,
					this->flight_colour_for_card(snap.card_id),
					this->flight_label_for_card(snap.card_id), 0.22f, 16.0f, reduce_motion);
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
				snap.last_center, dest,
				to_exile ? pal.accent : this->flight_colour_for_card(snap.card_id),
				this->flight_label_for_card(snap.card_id), 0.22f, 16.0f, reduce_motion);
		}
	}

	if (p_ex_grew && !p_perm_exited && !this->match_.players[this->human_seat_idx()].exile.empty())
	{
		const std::string& cid = this->match_.players[this->human_seat_idx()].exile.back();
		this->vfx_.spawn_exile_implosion(plr_exile_pos, 0.36f, reduce_motion);
		this->vfx_.spawn_card_flight(stack_shrank ? stack_pos : plr_hand_pos, plr_exile_pos,
									 pal.accent, this->flight_label_for_card(cid), 0.22f, 18.0f,
									 reduce_motion);
	}
	else if (p_gy_grew && !p_perm_exited &&
			 !this->match_.players[this->human_seat_idx()].graveyard.empty())
	{
		const std::string& cid = this->match_.players[this->human_seat_idx()].graveyard.back();
		const labrador::Vector2F src = (stack_shrank || !p_hand_shrank) ? stack_pos : plr_hand_pos;
		this->vfx_.spawn_card_flight(src, plr_gy_pos, this->flight_colour_for_card(cid),
									 this->flight_label_for_card(cid), 0.22f, 16.0f, reduce_motion);
	}
	if (o_ex_grew && !o_perm_exited && !this->match_.players[this->opp_seat_idx()].exile.empty())
	{
		const std::string& cid = this->match_.players[this->opp_seat_idx()].exile.back();
		this->vfx_.spawn_exile_implosion(opp_exile_pos, 0.36f, reduce_motion);
		this->vfx_.spawn_card_flight(stack_shrank ? stack_pos : opp_hand_pos, opp_exile_pos,
									 pal.accent, this->flight_label_for_card(cid), 0.22f, 16.0f,
									 reduce_motion);
	}
	else if (o_gy_grew && !o_perm_exited &&
			 !this->match_.players[this->opp_seat_idx()].graveyard.empty())
	{
		const std::string& cid = this->match_.players[this->opp_seat_idx()].graveyard.back();
		const labrador::Vector2F src = (stack_shrank || !o_hand_shrank) ? stack_pos : opp_hand_pos;
		this->vfx_.spawn_card_flight(src, opp_gy_pos, this->flight_colour_for_card(cid),
									 this->flight_label_for_card(cid), 0.22f, 14.0f, reduce_motion);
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

	if (this->match_.stats.total_saga_chapters[this->human_seat_idx()] >
			this->last_player_saga_chapters_ ||
		this->match_.stats.total_saga_chapters[this->opp_seat_idx()] >
			this->last_opp_saga_chapters_)
	{
		const bool player_saga = this->match_.stats.total_saga_chapters[this->human_seat_idx()] >
								 this->last_player_saga_chapters_;
		this->last_player_saga_chapters_ =
			this->match_.stats.total_saga_chapters[this->human_seat_idx()];
		this->last_opp_saga_chapters_ =
			this->match_.stats.total_saga_chapters[this->opp_seat_idx()];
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
		const std::string roman =
			(latest_chapter > 0) ? format_roman_numeral(latest_chapter) : std::string("I");
		const std::string banner = (latest_chapter > 0) ? ("SAGA CH. " + roman) : "SAGA CHAPTER";
		const float saga_dur =
			(this->session_ && this->session_->save.ai_speed == world::AiSpeed::fast)
				? saga_banner_duration_fast
				: saga_banner_duration_normal;
		const labrador::RectangleF sup_rect =
			(saga_ctrl == this->human_seat())
				? layout.player_sup_btn_rect
				: duel_opp_sup_rect(layout, !this->view_cache_.modifier_short_tag.empty());
		const labrador::Vector2F saga_center(
			std::clamp(sup_rect.x + sup_rect.width * 0.5f, 36.0f, logical_width - 36.0f),
			std::clamp(sup_rect.y + sup_rect.height * 0.5f, 32.0f, this->view_height_ - 48.0f));
		this->vfx_.spawn_saga_flip(saga_center, roman, labrador::Colour(238, 226, 192), pal.accent,
								   0.44f, reduce_motion);
		this->vfx_.show_phase_banner(banner, pal.accent, saga_dur);
		play_saga = true;
	}

	if (play_saga)
		this->session_->audio.play_sfx(SfxId::saga_chime);
	if (play_trigger)
		this->session_->audio.play_sfx(SfxId::trigger_chime);
	if (play_hit)
		this->session_->audio.play_sfx(SfxId::hit_damage);
	if (play_die)
		this->session_->audio.play_sfx(SfxId::creature_die);
	if (play_draw)
		this->session_->audio.play_sfx(SfxId::card_draw);
	if (used_play_anchor)
	{
		this->last_played_hand_anchor_.reset();
	}
	if (signals.haptic_duration_ms > 0 && signals.haptic_intensity > 0.0f)
	{
		this->session_->trigger_rumble(signals.haptic_intensity, signals.haptic_intensity * 0.65f,
									   static_cast<float>(signals.haptic_duration_ms) * 0.001f);
	}
	else if (any_lethal_hit)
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
				this->session_->save, this->session_->pack, &this->player_deck_name_);
			const world::DeckDef* npc_deck =
				world::find_deck(this->session_->pack, this->npc_.deck_id);
			const std::vector<std::string> d1 =
				npc_deck != nullptr ? world::expand_deck(*npc_deck) : d0;
			this->match_ = rules::create_match_with_mulligan(
				d0, d1, seed, this->human_seat(), this->session_->pack.max_creature_slots,
				this->session_->pack.max_support_slots);
		}
	}
	else
	{
		if (this->pack_reloaded_since_match_start_ && !this->resumed_from_snapshot_ &&
			!this->is_custom_sandbox_skirmish())
		{
			this->player_deck_cards_.clear();
			this->opp_deck_cards_.clear();
		}
		const std::vector<std::string> d0 =
			!this->player_deck_cards_.empty()
				? this->player_deck_cards_
				: world::resolve_active_player_deck(this->session_->save, this->session_->pack,
													&this->player_deck_name_);
		std::vector<std::string> d1 = this->opp_deck_cards_;
		if (d1.empty())
		{
			const world::DeckDef* npc_deck =
				world::find_deck(this->session_->pack, this->npc_.deck_id);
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
				d0, d1, seed, this->human_seat(), this->session_->pack.max_creature_slots,
				this->session_->pack.max_support_slots, this->modifiers_, this->rule_overrides_);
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
	this->saved_replay_id_.clear();
	this->command_log_overflowed_ = false;
	this->initial_starting_player_ = this->match_.starting_player;
	this->initial_with_mulligan_ =
		!(this->skirmish_mode_ && this->skirmish_has_sandbox_config_ &&
		  this->skirmish_sandbox_config_.skip_mulligan);
	this->initial_match_config_ = this->match_.config;
	this->pending_attackers_.clear();
	this->pending_attacker_ally_targets_.clear();
	this->pending_blocks_.clear();
	this->pending_blocker_order_.clear();
	this->pending_order_attacker_id_ = -1;
	this->pending_land_tap_color_.reset();
	this->loyalty_picker_perm_id_ = -1;
	this->loyalty_picker_page_ = 0;
	this->pending_loyalty_perm_id_ = -1;
	this->pending_alt_target_active_ = false;
	this->pending_adv_exile_target_active_ = false;
	this->adv_exile_picker_open_ = false;
	this->adv_exile_picker_page_ = 0;
	this->pending_escape_target_active_ = false;
	this->reset_alt_cast_for_hand(std::nullopt);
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
	this->ai_timer_ = this->current_ai_step_delay();
	this->auto_pass_timer_ = this->current_auto_pass_delay();
	this->player_life_flash_ = 0.0f;
	this->opp_life_flash_ = 0.0f;
	this->active_tell_text_.clear();
	this->active_tell_timer_ = 0.0f;
	this->tell_cooldown_timer_ = 0.0f;
	this->last_played_hand_anchor_.reset();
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
	this->feedback_observer_.reset();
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
			const std::string verb =
				(this->puzzle_.goal == rules::PuzzleGoal::survive) ? "Survive " : "Win in ";
			this->show_toast(verb + to_dec_str(this->puzzle_.turn_limit) + " turn(s)!", 2.4f);
		}
	}
	else if (this->is_spectator_mode())
	{
		this->show_toast("Spectating AI vs AI", 2.0f);
	}
	else
	{
		this->show_toast(this->match_.phase == rules::Phase::mulligan ? "Keep or Mulligan"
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
	this->session_->clear_mood_override();
	this->session_->audio.set_adaptive_intensity(0.0f, 0.0f);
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
		!sides[0].emblems.empty() || !sides[1].emblems.empty();
	return this->skirmish_custom_sandbox_ || this->goldfish_mode_ ||
		   this->match_.config.goldfish_mode || this->match_.starting_player != 0 ||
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
	if (this->session_)
	{
		this->session_->audio.set_adaptive_intensity(0.0f, 0.0f);
	}
	int outcome = 0;
	if (this->match_.winner.has_value())
	{
		outcome = (*this->match_.winner == this->human_seat()) ? 1 : -1;
	}
	const bool is_what_if = (this->launch_mode_ == DuelLaunchMode::what_if_branch);
	const bool is_spire = (this->launch_mode_ == DuelLaunchMode::spire);
	if (is_what_if)
	{
		if (this->session_)
		{
			this->session_->audio.play_sfx(outcome > 0 ? SfxId::victory_fanfare
													   : SfxId::defeat_sting);
		}
		this->target_flow_.reset();
		this->selected_hand_index_.reset();
		this->clear_drag();
		this->modals_.reset_all();
		this->clear_primary_confirm();
		this->mark_view_cache_dirty();
		return;
	}
	if (is_spire)
	{
		const int ending_hp = std::max(0, this->match_.players[this->human_seat_idx()].life);
		bool persisted = false;
		if (!this->match_.is_draw && this->session_ && this->session_->enable_saves)
		{
			try
			{
				std::optional<world::SpireRunState> loaded = load_spire_run(this->session_->pack);
				if (loaded.has_value() && !loaded->finished && loaded->active_node_index >= 0)
				{
					const auto& relics = this->session_->pack.spire_relics.empty()
											 ? world::default_spire_relics()
											 : this->session_->pack.spire_relics;
					const std::vector<world::SpireEncounterDef> fallback_encounters =
						this->session_->pack.spire_encounters.empty()
							? world::default_spire_encounters(this->session_->pack)
							: std::vector<world::SpireEncounterDef>{};
					const std::span<const world::SpireEncounterDef> encounters =
						this->session_->pack.spire_encounters.empty()
							? std::span<const world::SpireEncounterDef>(fallback_encounters)
							: std::span<const world::SpireEncounterDef>(
								  this->session_->pack.spire_encounters);
					world::SpireEncounterDef resolved_fallback{};
					const world::SpireEncounterDef* active_enc = world::resolve_spire_node_encounter(
						*loaded, loaded->active_node_index, this->session_->pack, encounters,
						resolved_fallback);
					const bool enc_matches =
						this->spire_encounter_id_.empty() ||
						(active_enc != nullptr && active_enc->id == this->spire_encounter_id_);
					if (enc_matches &&
						world::complete_spire_battle(*loaded, this->session_->pack, outcome > 0,
													 ending_hp, relics, encounters))
					{
						save_spire_run(*loaded);
						persisted = true;
					}
				}
			}
			catch (const std::exception& ex)
			{
				record_diagnostics_line(
					std::string("DuelState::check_match_finished spire persist failed: ") +
					ex.what());
			}
			catch (...)
			{
				record_diagnostics_line(
					"DuelState::check_match_finished spire persist failed: unknown exception.");
			}
		}
		pending_spire_result_slot() = PendingSpireResult{
			this->spire_encounter_id_, outcome > 0, this->match_.is_draw, ending_hp, persisted};
		if (this->on_complete_)
		{
			this->last_reward_ = this->on_complete_(outcome);
		}
	}
	this->record_completed_replay();
	const bool puzzle_was_already_solved =
		this->puzzle_mode_ && this->session_ &&
		world::is_puzzle_solved(this->session_->save, this->puzzle_.id);
	world::DuelTelemetry tel;
	if (!this->is_spectator_mode() && !this->tutorial_mode_ && this->session_)
	{
		tel.damage_dealt = this->match_.stats.total_damage_dealt[this->human_seat_idx()];
		tel.spells_cast = this->match_.stats.total_spells_cast[this->human_seat_idx()];
		tel.creatures_summoned =
			this->match_.stats.total_creatures_summoned[this->human_seat_idx()];
		tel.final_player_life = this->match_.players[this->human_seat_idx()].life;
		tel.mono_color_deck =
			!this->puzzle_mode_ &&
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
		is_spire || (this->skirmish_mode_ && (this->is_custom_sandbox_skirmish() || this->match_conceded_));
	if (this->is_spectator_mode())
	{
		if (this->session_)
		{
			const std::string outcome_msg =
				this->match_.is_draw ? "Spectator match ended in a draw"
									 : (outcome > 0 ? "Spectator match over: Seat 0 wins"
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
				const int earned = world::mark_lesson_completed(this->session_->save, lesson_id);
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
				const int earned =
					world::mark_puzzle_solved(this->session_->save, this->session_->pack,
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
										: (outcome > 0 ? ("Victory versus " + this->npc_.name)
													   : ("Defeat versus " + this->npc_.name));
		this->session_->announce_accessibility(res_msg, true);
	}
	if (this->session_ && !this->is_spectator_mode() && !this->tutorial_mode_ &&
		!this->puzzle_mode_ && !this->skirmish_mode_ && !is_spire &&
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
	const bool substantive_activity = tel.damage_dealt > 0 || tel.spells_cast > 0 ||
									  tel.creatures_summoned > 0 || tel.cyclings > 0 ||
									  tel.flashbacks > 0 || tel.saga_chapters > 0;
	const bool suppress_concede_progression = this->match_conceded_ && !substantive_activity;
	const bool suppress_puzzle_progression =
		this->puzzle_mode_ && (this->puzzle_.is_lesson || puzzle_was_already_solved ||
							   outcome <= 0 || this->match_conceded_);
	if (!this->is_spectator_mode() && !this->tutorial_mode_ && !suppress_concede_progression &&
		!suppress_skirmish_progression && !suppress_puzzle_progression &&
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
					if (std::find(report.deck_subtypes.begin(), report.deck_subtypes.end(), st) ==
						report.deck_subtypes.end())
					{
						report.deck_subtypes.push_back(st);
					}
				}
			}
		}

		this->last_progression_ = world::apply_post_duel_progression(
			this->session_->save, this->session_->pack, report, outcome > 0);
		this->session_->persist_save();

		const bool has_ach = !this->last_progression_.achievements.newly_unlocked_ids.empty();
		const bool has_bounty = (this->last_progression_.bounties.completed_count > 0);
		const bool has_quest = !this->last_progression_.quests.newly_completed_ids.empty();
		std::string prog_toast;
		if (has_ach)
		{
			const std::string& first_id =
				this->last_progression_.achievements.newly_unlocked_ids.front();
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
			if (!prog_toast.empty())
				prog_toast += " | ";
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
				prog_toast =
					"Bounty ready! Claim at Bounty Board (+" +
					to_dec_str(this->last_progression_.bounties.total_reward_currency) + ")";
			}
		}
		if (!prog_toast.empty())
		{
			this->show_toast(prog_toast, (has_ach && (has_bounty || has_quest)) ? 3.8f : 3.4f);
		}
	}
	else if (this->puzzle_mode_ && puzzle_was_already_solved && !this->puzzle_.is_lesson &&
			 outcome > 0 && !this->match_conceded_ && !this->is_spectator_mode() &&
			 !this->tutorial_mode_ && !this->telemetry_reported_ && this->session_)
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
			const bool matches_solve_puzzle =
				bounty.predicate.has_value()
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
				this->show_toast("Bounty ready! Claim at Bounty Board (+" +
									 to_dec_str(bounty_res.total_reward_currency) + ")",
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
	this->result_wrapped_quote_ =
		line.empty() ? std::string{}
					 : wrap_ui_text(*resources, quote_font, line, 218.0f, this->camera_.scale);

	this->result_bonus_pack_name_.clear();
	if (this->last_reward_.bonus_booster_id.has_value())
	{
		if (const world::BoosterDef* booster =
				world::find_booster(this->session_->pack, *this->last_reward_.bonus_booster_id))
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
		if (this->puzzle_mode_)
			this->session_->audio.play_sfx(SfxId::puzzle_clear_jingle);
		else if (unlocked_ach)
			this->session_->audio.play_sfx(SfxId::achievement_fanfare);
		else if (done_bounty)
			this->session_->audio.play_sfx(SfxId::bounty_complete);
		else if (this->last_reward_.new_badge_name.has_value())
			this->session_->audio.play_sfx(SfxId::badge_jingle);
		else
			this->session_->audio.play_sfx(SfxId::victory_fanfare);
	}
	else if (unlocked_ach)
		this->session_->audio.play_sfx(SfxId::achievement_fanfare);
	else if (done_bounty)
		this->session_->audio.play_sfx(SfxId::bounty_complete);
	else if (outcome < 0)
		this->session_->audio.play_sfx(SfxId::defeat_sting);

	this->target_flow_.reset();
	this->selected_hand_index_.reset();
	this->selected_attacker_stack_card_id_.clear();
	this->clear_drag();
	this->show_puzzle_hint_ = false;
	this->modals_.reset_all();
	this->clear_primary_confirm();
	this->mark_view_cache_dirty();
}

void DuelState::open_inspector(const std::string& card_id, int perm_id, std::string stack_summary,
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
	data.attached_summary = (perm_id >= 0) ? this->format_attached_summary(perm_id) : std::string{};
	data.wrapped_rules = wrap_ui_text(*resources, route_accessible_font(this->session_->mono_font),
									  def->rules_text, 218.0f, this->camera_.scale);
	data.wrapped_flavor =
		wrap_ui_text(*resources, route_accessible_font(this->session_->small_font),
					 def->flavor_text, 218.0f, this->camera_.scale);
	this->inspector_scroll_ = 0.0f;
	this->inspector_show_reminders_ = true;
	this->inspector_show_back_face_ = false;
	this->inspector_allow_foil_ = allow_foil;
	const rules::Permanent* insp_perm =
		(data.perm_id >= 0) ? rules::find_permanent(this->match_, data.perm_id) : nullptr;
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
	const bool has_back =
		def->multi_face_kind != rules::MultiFaceKind::none && def->back_face.has_value();
	const rules::CardDef shown =
		(has_back && this->inspector_show_back_face_)
			? rules::make_face_card_def(*def, *def->back_face)
			: *def;
	const rules::Permanent* perm =
		(insp->perm_id >= 0) ? rules::find_permanent(this->match_, insp->perm_id) : nullptr;
	const labrador::RenderResources& resources = *this->session_->app->render_resources();
	const float max_scroll = compute_inspector_rules_max_scroll(
		resources, this->session_->mono_font, this->session_->small_font, shown, perm,
		insp->wrapped_rules, insp->wrapped_flavor, &this->match_, &this->catalog_,
		this->inspector_show_reminders_, this->camera_.scale, this->view_height_);
	this->inspector_scroll_ = std::clamp(this->inspector_scroll_, 0.0f, max_scroll);
}

void DuelState::close_inspector()
{
	this->modals_.close_kind(DuelModalKind::inspector);
	this->mark_view_cache_dirty();
}

void DuelState::open_stack_picker(StackPickerMode mode, const std::string& card_id,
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
	this->modals_.open_graveyard(seat_to_modal_tab(owner, this->human_seat()), false);
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->mark_view_cache_dirty();
}

void DuelState::open_exile_modal(int owner)
{
	this->clear_primary_confirm();
	this->modals_.open_graveyard(seat_to_modal_tab(owner, this->human_seat()), true);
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
		if (rules::tap_land_for_mana(this->match_, this->catalog_, this->human_seat(), ids.front(),
									 color))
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
	const rules::AutoPassMode cur =
		this->match_.player_controls[this->human_seat_idx()].auto_pass_mode;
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
	this->auto_pass_timer_ =
		(next == rules::AutoPassMode::pass_to_end)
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
		const bool enabled =
			this->match_.player_controls[this->human_seat_idx()].phase_stops.has_stop(pip_phase,
																					  own_turn);
		this->session_->audio.play_sfx(enabled ? SfxId::ui_tap : SfxId::ui_back);
		this->show_toast(std::string(enabled ? "Stop ON: " : "Stop OFF: ") +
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
	for (const BoardSlotItem& slot :
		 this->compute_board_slots(this->opp_seat(), layout.opp_creature_y))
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
			const std::size_t idx =
				static_cast<std::size_t>(it - this->pending_blocker_order_.begin());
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
				std::swap(this->pending_blocker_order_[idx],
						  this->pending_blocker_order_[idx - 1u]);
			}
			std::string msg = "Order: ";
			for (std::size_t i = 0; i < this->pending_blocker_order_.size(); ++i)
			{
				if (i > 0u)
					msg += ", ";
				const rules::Permanent* p =
					rules::find_permanent(this->match_, this->pending_blocker_order_[i]);
				const rules::CardDef* d = p != nullptr ? this->catalog_.find(p->card_id) : nullptr;
				msg += "#" + to_dec_str(i + 1u) + " " +
					   (d != nullptr ? d->name : to_dec_str(this->pending_blocker_order_[i]));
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
	this->pending_attacker_ally_targets_.clear();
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
	this->show_toast("Undid step (" + to_dec_str(this->puzzle_undo_stack_.size()) + " left)");
	this->mark_view_cache_dirty();
	return true;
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
		this->modals_.has(DuelModalKind::stack_popup) && this->target_flow_.counter_target_mode();
	const bool gy_target_open =
		this->modals_.has(DuelModalKind::graveyard) && this->target_flow_.graveyard_target_mode();
	const bool sup_target_open =
		this->modals_.has(DuelModalKind::support) && this->target_flow_.support_target_mode();
	return !rules::match_over(this->match_) && !this->modals_.has(DuelModalKind::menu) &&
		   !this->modals_.has(DuelModalKind::inspector) && !this->human_needs_scry() &&
		   !this->human_needs_land_fetch() && !this->human_needs_forced_sacrifice() &&
		   !this->human_needs_forced_discard() && !this->target_flow_.awaits_modal_overlay() &&
		   !this->target_flow_.awaiting_sac_perm() && !this->target_flow_.awaiting_discard_hand() &&
		   !this->modals_.has(DuelModalKind::ability_picker) &&
		   !this->modals_.has(DuelModalKind::stack_picker) && !counter_stack_open &&
		   !gy_target_open && !sup_target_open;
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

struct DuelModalDispatch
{
	struct Descriptor
	{
		DuelModalKind kind = DuelModalKind::none;
		bool is_utility = false;
		bool (*is_drawable)(const DuelState&) = nullptr;
		OwnedPagedSpec (*build_spec)(const DuelState&, float) = nullptr;
		PagedListModalState* (*list_mut)(DuelModalHost&) = nullptr;
		const PagedListModalState* (*list_const)(const DuelModalHost&) = nullptr;
		void (*apply_action)(DuelState&, const PagedListAction&) = nullptr;
		void (*close)(DuelState&) = nullptr;
		bool (*handle_tap)(DuelState&, const labrador::Vector2F&) = nullptr;
		bool (*handle_wheel)(DuelState&, float) = nullptr;
		bool (*handle_nav)(DuelState&, const UiInputSnapshot&, bool) = nullptr;
		void (*draw_modal)(const DuelState&, labrador::DrawList&, const labrador::RenderResources&,
						   labrador::FontHandle, labrador::FontHandle, labrador::FontHandle,
						   labrador::FontHandle, const PaletteColours&, float) = nullptr;
		void (*draw_focus)(const DuelState&, labrador::DrawList&, const PaletteColours&,
						   float) = nullptr;
	};

	static bool handle_paged_tap_default(DuelState& s, const Descriptor& d,
										 const labrador::Vector2F& pos)
	{
		PagedListModalState* list_state = d.list_mut(s.modals_);
		if (list_state == nullptr)
			return false;
		const OwnedPagedSpec owned = d.build_spec(s, s.camera_.scale);
		const PagedListAction action = handle_paged_list_tap(owned.view_spec(), *list_state, pos);
		d.apply_action(s, action);
		return true;
	}

	static bool handle_paged_wheel_default(DuelState& s, const Descriptor& d, float wheel_delta)
	{
		PagedListModalState* list_state = d.list_mut(s.modals_);
		if (list_state == nullptr)
			return false;
		const OwnedPagedSpec owned = d.build_spec(s, s.camera_.scale);
		if (handle_paged_list_wheel(owned.view_spec(), *list_state, wheel_delta))
		{
			s.session_->audio.play_sfx(SfxId::ui_tap);
			if (d.kind == DuelModalKind::support)
				s.mark_view_cache_dirty();
		}
		return true;
	}

	static bool handle_paged_nav_default(DuelState& s, const Descriptor& d,
										 const UiInputSnapshot& ui, bool shift_held)
	{
		PagedListModalState* list_state = d.list_mut(s.modals_);
		if (list_state == nullptr)
			return false;
		const OwnedPagedSpec owned = d.build_spec(s, s.camera_.scale);
		d.apply_action(s, handle_paged_list_nav(owned.view_spec(), *list_state, ui, shift_held));
		return true;
	}

	static void draw_paged_focus_default(const DuelState& s, const Descriptor& d,
										 labrador::DrawList& list, const PaletteColours& pal,
										 float pulse)
	{
		const PagedListModalState* list_state = d.list_const(s.modals_);
		if (list_state == nullptr)
			return;
		const OwnedPagedSpec owned = d.build_spec(s, s.camera_.scale);
		draw_paged_list_focus_ring(list, owned.view_spec(), *list_state, pal, pulse);
	}

	static OwnedPagedSpec spec_stack_popup(const DuelState& s, float cam_scale)
	{
		const bool trigger_stack =
			!s.is_spectator_mode() && trigger_targets_stack(s.match_, s.human_seat());
		return build_stack_spec(s.match_.stack.size(),
								s.target_flow_.counter_target_mode() || trigger_stack,
								s.view_height_, s.safe_top_, s.safe_bottom_, cam_scale,
								trigger_stack && !s.target_flow_.counter_target_mode());
	}

	static OwnedPagedSpec spec_stack_picker(const DuelState& s, float cam_scale)
	{
		const StackPickerModalData* pm = s.modals_.find<StackPickerModalData>();
		if (pm == nullptr)
			return {};
		return build_picker_spec(*pm, s.catalog_, s.view_height_, s.safe_top_, s.safe_bottom_,
								 cam_scale);
	}

	static OwnedPagedSpec spec_ability_picker(const DuelState& s, float cam_scale)
	{
		const AbilityPickerModalData* ap = s.modals_.ability_picker();
		std::string_view card_name{};
		std::size_t count = 0u;
		if (ap != nullptr)
		{
			count = ap->indices.size();
			if (const rules::Permanent* p = rules::find_permanent(s.match_, ap->perm_id))
			{
				if (const rules::CardDef* def = s.catalog_.find(p->card_id))
					card_name = def->name;
			}
		}
		return build_ability_picker_spec(card_name, count, s.view_height_, s.safe_top_,
										 s.safe_bottom_, cam_scale);
	}

	static OwnedPagedSpec spec_graveyard(const DuelState& s, float cam_scale)
	{
		const GraveyardModalData* gm = s.modals_.find<GraveyardModalData>();
		const int owner = gm != nullptr ? gm->list.owner : 0;
		const bool modal_gy =
			s.target_flow_.graveyard_target_mode() && s.target_flow_.awaiting_target();
		const bool trigger_gy =
			!s.is_spectator_mode() && trigger_targets_graveyard(s.match_, s.human_seat());
		const bool targeting_gy = modal_gy || trigger_gy;
		const bool show_exile = s.show_graveyard_exile_view();
		const std::size_t you_n = show_exile
									  ? s.match_.players[s.human_seat_idx()].exile.size()
									  : s.match_.players[s.human_seat_idx()].graveyard.size();
		const std::size_t opp_n = show_exile ? s.match_.players[s.opp_seat_idx()].exile.size()
											 : s.match_.players[s.opp_seat_idx()].graveyard.size();
		return build_graveyard_spec(you_n, opp_n, owner, s.view_height_, s.safe_top_,
									s.safe_bottom_, cam_scale, show_exile, targeting_gy,
									trigger_gy && !modal_gy);
	}

	static OwnedPagedSpec spec_support(const DuelState& s, float cam_scale)
	{
		const SupportModalData* sm = s.modals_.find<SupportModalData>();
		const int owner = sm != nullptr ? sm->list.owner : 0;
		const bool modal_sup =
			s.target_flow_.support_target_mode() && s.target_flow_.awaiting_target();
		const bool trigger_sup =
			!s.is_spectator_mode() && trigger_targets_support(s.match_, s.human_seat());
		const bool targeting_sup = modal_sup || trigger_sup;
		const bool support_only = modal_sup
									  ? s.target_flow_.support_only_target_mode()
									  : trigger_targets_only_support(s.match_, s.human_seat());
		const bool is_destroy_sup =
			targeting_sup && is_destroy_support_targeting(s.target_flow_, s.match_, s.catalog_,
														  s.human_seat(), s.is_spectator_mode());
		const std::size_t you_n = s.support_perm_ids_for(s.human_seat()).size();
		const std::size_t opp_n = s.support_perm_ids_for(s.opp_seat()).size();
		return build_support_spec(you_n, opp_n, owner, s.view_height_, s.safe_top_, s.safe_bottom_,
								  cam_scale, targeting_sup, trigger_sup && !modal_sup, support_only,
								  is_destroy_sup);
	}

	static OwnedPagedSpec spec_log(const DuelState& s, float cam_scale)
	{
		return build_log_spec(s.match_.action_log.size(), s.view_height_, s.safe_top_,
							  s.safe_bottom_, cam_scale);
	}

	static void draw_stack_popup(const DuelState& s, labrador::DrawList& list,
								 const labrador::RenderResources& resources,
								 labrador::FontHandle /*title_font*/,
								 labrador::FontHandle mono_font, labrador::FontHandle small_font,
								 labrador::FontHandle list_small_font, const PaletteColours& pal,
								 float cam_scale)
	{
		const StackPopupModalData* sp = s.modals_.find<StackPopupModalData>();
		if (sp == nullptr || s.match_.stack.empty())
			return;
		const bool trigger_stack =
			!s.is_spectator_mode() && trigger_targets_stack(s.match_, s.human_seat());
		const bool counter_mode = s.target_flow_.counter_target_mode() || trigger_stack;
		const OwnedPagedSpec owned = spec_stack_popup(s, cam_scale);
		const DuelViewCache& vc = s.view_cache_;
		draw_paged_list_modal(
			list, resources, mono_font, small_font, pal, owned.view_spec(), sp->list,
			[&](std::size_t item_index, const labrador::RectangleF& row_rect)
			{
				const std::size_t idx = s.match_.stack.size() - 1u - item_index;
				const rules::StackItem& item = s.match_.stack[idx];
				const rules::CardDef* def = s.catalog_.find(item.card_id);
				const bool is_trigger = (item.kind == rules::StackItemKind::triggered_ability);
				const bool is_activated = (item.kind == rules::StackItemKind::activated_ability);
				const bool is_equip = is_activated && (item.ability_index < 0);
				const bool can_counter_row =
					counter_mode && item.kind == rules::StackItemKind::spell;
				const std::string kind_tag =
					is_trigger ? trigger_tag_text(item.trigger_event)
							   : (is_activated ? (is_equip ? "[EQUIP]" : "[ABIL]") : "[SPELL]");
				const std::string line1 = to_dec_str(item_index + 1u) + ". " + kind_tag + " " +
										  (def != nullptr ? def->name : item.card_id) +
										  (item.controller == s.human_seat() ? " [YOU]" : " [OPP]");
				const std::string_view line2 = (idx < vc.stack_target_lines.size())
												   ? std::string_view(vc.stack_target_lines[idx])
												   : std::string_view{};
				draw_panel(list, row_rect,
						   (can_counter_row || is_trigger) ? pal.accent : pal.border, pal.panel_alt,
						   can_counter_row ? 2.0f : 1.0f);
				draw_ui_text(list, list_small_font,
							 truncate_text(resources, list_small_font, line1,
										   can_counter_row ? 182.0f : 220.0f, cam_scale),
							 labrador::Vector2F(row_rect.x + 6.0f, row_rect.y + 6.0f),
							 (can_counter_row || is_trigger) ? pal.accent : pal.text);
				if (!line2.empty())
				{
					draw_ui_text(list, list_small_font,
								 truncate_text(resources, list_small_font, line2,
											   can_counter_row ? 182.0f : 220.0f, cam_scale),
								 labrador::Vector2F(row_rect.x + 6.0f, row_rect.y + 22.0f),
								 pal.text_muted);
				}
				if (can_counter_row)
				{
					draw_centered_text(list, resources, small_font,
									   labrador::RectangleF(row_rect.x + row_rect.width - 42.0f,
															row_rect.y, 38.0f, row_rect.height),
									   "CNTR", pal.accent);
				}
			});
	}

	static void draw_stack_picker(const DuelState& s, labrador::DrawList& list,
								  const labrador::RenderResources& resources,
								  labrador::FontHandle /*title_font*/,
								  labrador::FontHandle mono_font, labrador::FontHandle small_font,
								  labrador::FontHandle list_small_font, const PaletteColours& pal,
								  float cam_scale)
	{
		const StackPickerModalData* pm = s.modals_.find<StackPickerModalData>();
		if (pm == nullptr || pm->ids.empty())
			return;
		const rules::CardDef* tdef = s.catalog_.find(pm->card_id);
		const OwnedPagedSpec owned = spec_stack_picker(s, cam_scale);
		draw_paged_list_modal(
			list, resources, mono_font, small_font, pal, owned.view_spec(), pm->list,
			[&](std::size_t item_index, const labrador::RectangleF& r)
			{
				const int pid = pm->ids[item_index];
				const rules::Permanent* p = rules::find_permanent(s.match_, pid);
				if (p == nullptr)
					return;
				draw_panel(list, r, pal.border, pal.panel_alt, 1.0f);
				if (pm->mode == StackPickerMode::land_tap)
				{
					const rules::CardDef* ldef = s.catalog_.find(p->card_id);
					std::string cols;
					if (ldef != nullptr)
					{
						for (const rules::ManaColor mc : rules::card_mana_colors(*ldef))
							cols.push_back(rules::to_char(mc));
					}
					const bool is_dual = cols.size() >= 2u;
					draw_ui_text(list, list_small_font,
								 truncate_text(resources, list_small_font,
											   ldef != nullptr ? ldef->name : p->card_id, 158.0f,
											   cam_scale),
								 labrador::Vector2F(r.x + 8.0f, r.y + 6.0f), pal.text);
					draw_ui_text(list, list_small_font, (is_dual ? "DUAL: " : "MANA: ") + cols,
								 labrador::Vector2F(r.x + 8.0f, r.y + 20.0f),
								 is_dual ? pal.accent : pal.text_muted);
					draw_centered_text(
						list, resources, small_font,
						labrador::RectangleF(r.x + r.width - 52.0f, r.y, 46.0f, r.height), "TAP",
						pal.accent);
					return;
				}
				std::string label = "#" + to_dec_str(pid);
				if (tdef != nullptr)
				{
					label +=
						"  " + to_dec_str(rules::effective_power(s.match_, *p, s.catalog_)) +
						"/" + to_dec_str(rules::effective_toughness(s.match_, *p, s.catalog_));
				}
				std::string flags;
				if (p->plus_one_counters > 0)
					flags += "+" + to_dec_str(p->plus_one_counters) + "ctr ";
				if (p->minus_one_counters > 0)
					flags += "-" + to_dec_str(p->minus_one_counters) + "/-" +
							 to_dec_str(p->minus_one_counters) + " ";
				if (p->shield_counters > 0)
					flags += "SHD" + to_dec_str(p->shield_counters) + " ";
				if (p->stun_counters > 0)
					flags += "STN" + to_dec_str(p->stun_counters) + " ";
				if (p->charge_counters > 0)
					flags += "CHG" + to_dec_str(p->charge_counters) + " ";
				if (p->damage > 0)
					flags += "-" + to_dec_str(p->damage) + "dmg ";
				if (p->tapped)
					flags += "TAP ";
				if (p->summoning_sick &&
					!rules::effective_keywords(s.match_, *p, s.catalog_).has(rules::Keyword::haste))
					flags += "SICK ";
				if (contains_id(s.match_.combat.attackers, pid))
					flags += "ATK ";
				for (const auto& b : s.match_.combat.blocks)
				{
					if (b.blocker_id == pid)
					{
						flags += "BLK ";
						break;
					}
				}
				if (flags.empty())
					flags = "Ready";
				draw_ui_text(list, list_small_font, label,
							 labrador::Vector2F(r.x + 8.0f, r.y + 6.0f), pal.text);
				draw_ui_text(list, list_small_font,
							 truncate_text(resources, list_small_font, flags, 160.0f, cam_scale),
							 labrador::Vector2F(r.x + 8.0f, r.y + 20.0f), pal.text_muted);
				draw_centered_text(
					list, resources, small_font,
					labrador::RectangleF(r.x + r.width - 52.0f, r.y, 46.0f, r.height), "PICK",
					pal.accent);
			});
	}

	static void draw_ability_picker(const DuelState& s, labrador::DrawList& list,
									const labrador::RenderResources& resources,
									labrador::FontHandle /*title_font*/,
									labrador::FontHandle mono_font, labrador::FontHandle small_font,
									labrador::FontHandle list_small_font, const PaletteColours& pal,
									float cam_scale)
	{
		const AbilityPickerModalData* ap = s.modals_.ability_picker();
		if (ap == nullptr)
			return;
		const rules::Permanent* p = rules::find_permanent(s.match_, ap->perm_id);
		const rules::CardDef* def = (p != nullptr) ? s.catalog_.find(p->card_id) : nullptr;
		if (p == nullptr || def == nullptr)
			return;
		const OwnedPagedSpec owned = spec_ability_picker(s, cam_scale);
		draw_paged_list_modal(
			list, resources, mono_font, small_font, pal, owned.view_spec(), ap->list,
			[&](std::size_t item_index, const labrador::RectangleF& r)
			{
				if (item_index >= ap->indices.size())
					return;
				const std::size_t ab_idx = ap->indices[item_index];
				if (ab_idx >= def->activated_abilities.size())
					return;
				const rules::ActivatedAbilityDef& ab = def->activated_abilities[ab_idx];
				draw_panel(list, r, pal.accent, pal.panel_alt, 1.0f);
				const std::string title =
					"[" + to_dec_str(item_index + 1u) + "] " +
					(ab.label.empty() ? ("Ability " + to_dec_str(ab_idx + 1u)) : ab.label);
				const std::string detail = format_ability_picker_detail(ab);
				draw_ui_text(list, list_small_font,
							 truncate_text(resources, list_small_font, title, 184.0f, cam_scale),
							 labrador::Vector2F(r.x + 8.0f, r.y + 6.0f), pal.text);
				draw_ui_text(list, list_small_font,
							 truncate_text(resources, list_small_font, detail, 184.0f, cam_scale),
							 labrador::Vector2F(r.x + 8.0f, r.y + 20.0f), pal.text_muted);
				draw_centered_text(
					list, resources, small_font,
					labrador::RectangleF(r.x + r.width - 44.0f, r.y, 38.0f, r.height), "USE",
					pal.accent);
			});
	}

	static void draw_support(const DuelState& s, labrador::DrawList& list,
							 const labrador::RenderResources& resources,
							 labrador::FontHandle /*title_font*/, labrador::FontHandle mono_font,
							 labrador::FontHandle small_font, labrador::FontHandle list_small_font,
							 const PaletteColours& pal, float cam_scale)
	{
		const SupportModalData* sm = s.modals_.find<SupportModalData>();
		if (sm == nullptr)
			return;
		const bool modal_sup =
			s.target_flow_.support_target_mode() && s.target_flow_.awaiting_target();
		const bool trigger_sup =
			!s.is_spectator_mode() && trigger_targets_support(s.match_, s.human_seat());
		const bool targeting_sup = modal_sup || trigger_sup;
		const DuelViewCache& vc = s.view_cache_;
		const auto& rows = (modal_tab_to_seat(sm->list.owner, s.human_seat()) == s.opp_seat())
							   ? vc.opp_support_rows
							   : vc.player_support_rows;
		const OwnedPagedSpec owned = spec_support(s, cam_scale);
		draw_paged_list_modal(
			list, resources, mono_font, small_font, pal, owned.view_spec(), sm->list,
			[&](std::size_t item_index, const labrador::RectangleF& r)
			{
				if (item_index >= rows.size())
					return;
				const DuelCachedSupportRow& row = rows[item_index];
				const rules::Permanent* perm = rules::find_permanent(s.match_, row.perm_id);
				const rules::CardDef* def =
					perm != nullptr ? s.catalog_.find(perm->card_id) : nullptr;
				if (perm == nullptr || def == nullptr)
					return;
				const bool is_legal_tgt =
					targeting_sup &&
					contains_target(vc.legal_targets,
									rules::Target{rules::TargetKind::permanent, row.perm_id});
				const labrador::Colour accent = card_accent_colour(*def, pal);
				const bool hi =
					is_legal_tgt || (!targeting_sup && (row.can_activate || row.can_equip_any));
				draw_panel(list, r, hi ? pal.accent : pal.border, pal.panel_alt,
						   is_legal_tgt ? 2.0f : 1.0f);
				list.draw_rect(labrador::RectangleF(r.x + 2.0f, r.y + 2.0f, 5.0f, r.height - 4.0f),
							   accent);
				std::string title = "[" + row.tag + "] " + def->name;
				if (row.is_token_stack && row.instance_ids.size() > 1u)
					title += " x" + to_dec_str(row.instance_ids.size());
				draw_ui_text(list, list_small_font,
							 truncate_text(resources, list_small_font, title, 168.0f, cam_scale),
							 labrador::Vector2F(r.x + 11.0f, r.y + 5.0f), pal.text);
				draw_ui_text(
					list, list_small_font,
					truncate_text(resources, list_small_font, row.status, 168.0f, cam_scale),
					labrador::Vector2F(r.x + 11.0f, r.y + 19.0f), pal.text_muted);
				draw_centered_text(
					list, resources, small_font,
					labrador::RectangleF(r.x + r.width - 50.0f, r.y, 46.0f, r.height),
					targeting_sup ? (is_legal_tgt ? "PICK" : "--") : row.right_label,
					(is_legal_tgt ||
					 (!targeting_sup && (row.is_saga || row.can_activate || row.can_equip_any)))
						? pal.accent
						: pal.text_muted);
			});
	}

	static void draw_graveyard(const DuelState& s, labrador::DrawList& list,
							   const labrador::RenderResources& resources,
							   labrador::FontHandle /*title_font*/, labrador::FontHandle mono_font,
							   labrador::FontHandle small_font,
							   labrador::FontHandle list_small_font, const PaletteColours& pal,
							   float cam_scale)
	{
		const GraveyardModalData* gm = s.modals_.find<GraveyardModalData>();
		if (gm == nullptr)
			return;
		const bool modal_gy =
			s.target_flow_.graveyard_target_mode() && s.target_flow_.awaiting_target();
		const bool trigger_gy =
			!s.is_spectator_mode() && trigger_targets_graveyard(s.match_, s.human_seat());
		const bool targeting_gy = modal_gy || trigger_gy;
		const bool show_exile = s.show_graveyard_exile_view();
		const int owner_seat = modal_tab_to_seat(gm->list.owner, s.human_seat());
		const auto& owner_ps = s.match_.players[static_cast<std::size_t>(owner_seat)];
		const auto& zone = show_exile ? owner_ps.exile : owner_ps.graveyard;
		const DuelViewCache& vc = s.view_cache_;
		const OwnedPagedSpec owned = spec_graveyard(s, cam_scale);
		const PagedListModalSpec g_spec = owned.view_spec();
		const PagedListModalLayout g_layout = compute_paged_list_layout(g_spec);
		draw_paged_list_modal(
			list, resources, mono_font, small_font, pal, g_spec, gm->list,
			[&](std::size_t item_index, const labrador::RectangleF& r)
			{
				if (item_index >= zone.size())
					return;
				const std::size_t card_idx = zone.size() - 1u - item_index;
				const std::string& cid = zone[card_idx];
				const rules::CardDef* def = s.catalog_.find(cid);
				const bool is_legal_gy =
					targeting_gy && card_idx < owner_ps.graveyard_ids.size() &&
					contains_target(vc.legal_targets,
									rules::Target{rules::TargetKind::graveyard_card,
												  owner_ps.graveyard_ids[card_idx]});
				const bool can_fb = !show_exile && !targeting_gy && !s.is_spectator_mode() &&
									(owner_seat == s.human_seat()) &&
									card_idx < vc.player_gy_can_flashback.size() &&
									vc.player_gy_can_flashback[card_idx];
				const labrador::Colour accent =
					def != nullptr ? card_accent_colour(*def, pal) : pal.border;
				draw_panel(list, r, (is_legal_gy || can_fb) ? pal.accent : pal.border,
						   pal.panel_alt, (is_legal_gy || can_fb) ? 1.5f : 1.0f);
				list.draw_rect(labrador::RectangleF(r.x + 2.0f, r.y + 2.0f, 5.0f, r.height - 4.0f),
							   accent);
				draw_ui_text(list, list_small_font,
							 truncate_text(resources, list_small_font,
										   def != nullptr ? def->name : cid, 152.0f, cam_scale),
							 labrador::Vector2F(r.x + 12.0f, r.y + 6.0f), pal.text);
				if (def != nullptr)
				{
					std::string meta(rules::to_string(def->type));
					if (def->type == rules::CardType::creature)
					{
						meta = to_dec_str(def->power) + "/" + to_dec_str(def->toughness) +
							   " crtr";
					}
					meta += " | " + std::string(rarity_letter(def->rarity));
					draw_ui_text(list, list_small_font, meta,
								 labrador::Vector2F(r.x + 12.0f, r.y + 19.0f), pal.text_muted);
					const std::string right_lbl =
						targeting_gy
							? (is_legal_gy ? "PICK" : "--")
							: (can_fb && def->flashback_cost.has_value()
								   ? ("FB " + rules::format_mana_cost(*def->flashback_cost))
								   : "INSPECT");
					draw_centered_text(
						list, resources, small_font,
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

	static void draw_log(const DuelState& s, labrador::DrawList& list,
						 const labrador::RenderResources& resources,
						 labrador::FontHandle /*title_font*/, labrador::FontHandle mono_font,
						 labrador::FontHandle small_font, labrador::FontHandle list_small_font,
						 const PaletteColours& pal, float cam_scale)
	{
		const LogModalData* lm = s.modals_.find<LogModalData>();
		if (lm == nullptr)
			return;
		const auto& entries = s.match_.action_log;
		const DuelViewCache& vc = s.view_cache_;
		const OwnedPagedSpec owned = spec_log(s, cam_scale);
		draw_paged_list_modal(
			list, resources, mono_font, small_font, pal, owned.view_spec(), lm->list,
			[&](std::size_t item_index, const labrador::RectangleF& r)
			{
				const std::size_t src_idx = entries.size() - 1u - item_index;
				const std::string& raw = entries[src_idx];
				const std::string_view wrapped =
					(src_idx < vc.wrapped_log_lines.size())
						? std::string_view(vc.wrapped_log_lines[src_idx])
						: std::string_view(raw);
				const bool is_trig =
					s.feedback_observer_.has_trigger_event_for_log_highlight(src_idx);
				draw_panel(list, r, is_trig ? pal.accent : pal.border, pal.panel_alt, 1.0f);
				draw_clipped_text(
					list, list_small_font, wrapped,
					labrador::RectangleF(r.x + 2.0f, r.y + 2.0f, r.width - 4.0f, r.height - 4.0f),
					labrador::Vector2F(std::floor(r.x + 5.0f), std::floor(r.y + 4.0f)),
					is_trig ? pal.accent : pal.text);
			});
	}

	static void draw_rules_help(const DuelState& s, labrador::DrawList& list,
								const labrador::RenderResources& resources,
								labrador::FontHandle title_font, labrador::FontHandle mono_font,
								labrador::FontHandle small_font,
								labrador::FontHandle /*list_small_font*/, const PaletteColours& pal,
								float cam_scale)
	{
		if (const RulesHelpModalData* hm = s.modals_.find<RulesHelpModalData>())
		{
			draw_rules_help_overlay(list, resources, title_font, mono_font, small_font, pal, *hm,
									s.view_height_, s.safe_top_, s.safe_bottom_, cam_scale,
									s.active_mode_row_views());
		}
	}

	static bool tap_graveyard(DuelState& s, const labrador::Vector2F& pos)
	{
		GraveyardModalData* gm = s.modals_.top_as<GraveyardModalData>();
		if (gm == nullptr)
			return false;
		const bool modal_gy =
			s.target_flow_.graveyard_target_mode() && s.target_flow_.awaiting_target();
		const bool trigger_gy =
			!s.is_spectator_mode() && trigger_targets_graveyard(s.match_, s.human_seat());
		const bool targeting_gy = modal_gy || trigger_gy;
		const OwnedPagedSpec owned = spec_graveyard(s, s.camera_.scale);
		const PagedListModalSpec spec = owned.view_spec();
		if (!targeting_gy)
		{
			const PagedListModalLayout ll = compute_paged_list_layout(spec);
			if (contains(zone_viewer_toggle_rect(ll), pos))
			{
				gm->show_exile = !gm->show_exile;
				gm->list.page = 0;
				gm->list.cursor = 0;
				s.session_->audio.play_sfx(SfxId::ui_tap);
				s.mark_view_cache_dirty();
				return true;
			}
		}
		const PagedListAction action = handle_paged_list_tap(spec, gm->list, pos);
		s.apply_graveyard_action(action);
		return true;
	}

	static bool tap_rules_help(DuelState& s, const labrador::Vector2F& pos)
	{
		RulesHelpModalData* hm = s.modals_.top_as<RulesHelpModalData>();
		if (hm == nullptr)
			return false;
		const RulesHelpLayout hl =
			compute_rules_help_layout(s.view_height_, s.safe_top_, s.safe_bottom_);
		const RulesHelpAction act = handle_rules_help_tap(hl, *hm, pos, s.active_mode_row_count());
		if (act == RulesHelpAction::closed)
		{
			s.modals_.close_kind(DuelModalKind::rules_help);
			s.session_->audio.play_sfx(SfxId::ui_back);
			s.mark_view_cache_dirty();
		}
		else if (act != RulesHelpAction::none)
		{
			s.session_->audio.play_sfx(SfxId::ui_tap);
			s.mark_view_cache_dirty();
		}
		return true;
	}

	static bool wheel_rules_help(DuelState& s, float wheel_delta)
	{
		RulesHelpModalData* hm = s.modals_.top_as<RulesHelpModalData>();
		if (hm == nullptr)
			return false;
		if (handle_rules_help_wheel(*hm, wheel_delta, s.active_mode_row_count()))
		{
			s.session_->audio.play_sfx(SfxId::ui_tap);
			s.mark_view_cache_dirty();
		}
		return true;
	}

	static bool nav_rules_help(DuelState& s, const UiInputSnapshot& ui, bool /*shift_held*/)
	{
		RulesHelpModalData* hm = s.modals_.top_as<RulesHelpModalData>();
		if (hm == nullptr)
			return false;
		const RulesHelpAction act = handle_rules_help_nav(*hm, ui, s.active_mode_row_count());
		if (act == RulesHelpAction::closed)
		{
			s.modals_.close_kind(DuelModalKind::rules_help);
			s.session_->audio.play_sfx(SfxId::ui_back);
			s.mark_view_cache_dirty();
		}
		else if (act != RulesHelpAction::none)
		{
			s.session_->audio.play_sfx(SfxId::ui_tap);
			s.mark_view_cache_dirty();
		}
		return true;
	}

	static void focus_rules_help(const DuelState& s, labrador::DrawList& list,
								 const PaletteColours& pal, float pulse)
	{
		const RulesHelpModalData* hm = s.modals_.top_as<RulesHelpModalData>();
		if (hm == nullptr)
			return;
		const RulesHelpLayout hl =
			compute_rules_help_layout(s.view_height_, s.safe_top_, s.safe_bottom_);
		draw_rules_help_focus_ring(list, hl, *hm, pal, pulse);
	}

	static void close_menu(DuelState& s)
	{
		MenuModalData* menu = s.modals_.top_as<MenuModalData>();
		if (menu != nullptr && menu->confirm_action != MenuConfirmAction::none)
		{
			const bool was_puzzle_reset = (menu->confirm_action == MenuConfirmAction::puzzle_reset);
			menu->confirm_action = MenuConfirmAction::none;
			menu->confirm_cursor = 1;
			if (was_puzzle_reset)
				s.modals_.pop();
		}
		else
		{
			s.modals_.pop();
		}
		s.session_->audio.play_sfx(SfxId::ui_back);
		s.mark_view_cache_dirty();
	}

	static bool tap_menu(DuelState& s, const labrador::Vector2F& pos)
	{
		s.handle_menu_tap(pos);
		return true;
	}

	static void focus_menu(const DuelState& s, labrador::DrawList& list, const PaletteColours& pal,
						   float pulse)
	{
		const MenuModalData* menu = s.modals_.top_as<MenuModalData>();
		if (menu == nullptr)
			return;
		if (menu->confirm_action != MenuConfirmAction::none)
		{
			const MenuConfirmLayout cl =
				compute_menu_confirm_layout(s.view_height_, s.safe_top_, s.safe_bottom_);
			draw_focus_ring(list, menu->confirm_cursor == 0 ? cl.yes_btn : cl.cancel_btn, pal,
							pulse);
			return;
		}
		const MenuOverlayLayout ml =
			compute_menu_overlay_layout(s.view_height_, s.safe_top_, s.safe_bottom_);
		draw_focus_ring(list, ml.buttons[static_cast<std::size_t>(std::clamp(menu->cursor, 0, 3))],
						pal, pulse);
	}

	static void close_inspector_modal(DuelState& s)
	{
		s.close_inspector();
		s.session_->audio.play_sfx(SfxId::ui_back);
	}

	static bool wheel_inspector(DuelState& s, float wheel_delta)
	{
		s.inspector_scroll_ += (wheel_delta > 0.0f) ? -18.0f : 18.0f;
		s.clamp_inspector_scroll();
		return true;
	}

	static void focus_inspector(const DuelState& s, labrador::DrawList& list,
								const PaletteColours& pal, float pulse)
	{
		const InspectorModalData* insp = s.modals_.top_as<InspectorModalData>();
		if (insp != nullptr && insp->perm_id >= 0 && !s.target_flow_.state().active &&
			!s.human_needs_trigger_target() && !s.activatable_abilities(insp->perm_id).empty())
		{
			const float frame_y =
				76.0f + std::floor(std::max(0.0f, s.view_height_ - logical_height) * 0.5f);
			draw_focus_ring(list, labrador::RectangleF(24.0f, frame_y + 332.0f, 240.0f, 34.0f), pal,
							pulse);
		}
	}

	static void close_simple_modal(DuelState& s)
	{
		s.modals_.pop();
		s.session_->audio.play_sfx(SfxId::ui_back);
		s.mark_view_cache_dirty();
	}

	static void close_stack_picker_modal(DuelState& s)
	{
		s.pending_land_tap_color_.reset();
		s.modals_.pop();
		s.session_->audio.play_sfx(SfxId::ui_back);
		s.mark_view_cache_dirty();
	}

	static void close_support_modal(DuelState& s)
	{
		s.modals_.pop();
		if (s.target_flow_.support_only_target_mode())
		{
			s.apply_target_flow_result(s.target_flow_.cancel("Cast cancelled"));
		}
		else
		{
			s.session_->audio.play_sfx(SfxId::ui_back);
			s.mark_view_cache_dirty();
		}
	}

	static void close_graveyard_modal(DuelState& s)
	{
		s.modals_.pop();
		if (s.target_flow_.graveyard_target_mode())
		{
			s.apply_target_flow_result(s.target_flow_.cancel("Cast cancelled"));
		}
		else
		{
			s.session_->audio.play_sfx(SfxId::ui_back);
			s.mark_view_cache_dirty();
		}
	}

	static void close_stack_popup_modal(DuelState& s)
	{
		s.modals_.pop();
		if (s.target_flow_.counter_target_mode())
		{
			s.apply_target_flow_result(s.target_flow_.cancel("Counter cancelled"));
		}
		else
		{
			s.session_->audio.play_sfx(SfxId::ui_back);
			s.mark_view_cache_dirty();
		}
	}

	static const std::array<Descriptor, 9>& table() noexcept
	{
		static const std::array<Descriptor, 9> k_table{{
			Descriptor{
				DuelModalKind::stack_popup,
				true,
				[](const DuelState& s) { return !s.match_.stack.empty(); },
				spec_stack_popup,
				[](DuelModalHost& m) -> PagedListModalState*
				{
					auto* p = m.top_as<StackPopupModalData>();
					return p ? &p->list : nullptr;
				},
				[](const DuelModalHost& m) -> const PagedListModalState*
				{
					auto* p = m.top_as<StackPopupModalData>();
					return p ? &p->list : nullptr;
				},
				[](DuelState& s, const PagedListAction& a) { s.apply_stack_popup_action(a); },
				close_stack_popup_modal,
				nullptr,
				nullptr,
				nullptr,
				draw_stack_popup,
				nullptr,
			},
			Descriptor{
				DuelModalKind::stack_picker,
				true,
				[](const DuelState& s)
				{
					const auto* p = s.modals_.find<StackPickerModalData>();
					return p != nullptr && !p->ids.empty();
				},
				spec_stack_picker,
				[](DuelModalHost& m) -> PagedListModalState*
				{
					auto* p = m.top_as<StackPickerModalData>();
					return p ? &p->list : nullptr;
				},
				[](const DuelModalHost& m) -> const PagedListModalState*
				{
					auto* p = m.top_as<StackPickerModalData>();
					return p ? &p->list : nullptr;
				},
				[](DuelState& s, const PagedListAction& a) { s.apply_stack_picker_action(a); },
				close_stack_picker_modal,
				nullptr,
				nullptr,
				nullptr,
				draw_stack_picker,
				nullptr,
			},
			Descriptor{
				DuelModalKind::ability_picker,
				true,
				[](const DuelState& s) { return s.modals_.ability_picker() != nullptr; },
				spec_ability_picker,
				[](DuelModalHost& m) -> PagedListModalState*
				{
					auto* p = m.top_as<AbilityPickerModalData>();
					return p ? &p->list : nullptr;
				},
				[](const DuelModalHost& m) -> const PagedListModalState*
				{
					auto* p = m.top_as<AbilityPickerModalData>();
					return p ? &p->list : nullptr;
				},
				[](DuelState& s, const PagedListAction& a) { s.apply_ability_picker_action(a); },
				close_simple_modal,
				nullptr,
				nullptr,
				nullptr,
				draw_ability_picker,
				nullptr,
			},
			Descriptor{
				DuelModalKind::graveyard,
				true,
				[](const DuelState&) { return true; },
				spec_graveyard,
				[](DuelModalHost& m) -> PagedListModalState*
				{
					auto* p = m.top_as<GraveyardModalData>();
					return p ? &p->list : nullptr;
				},
				[](const DuelModalHost& m) -> const PagedListModalState*
				{
					auto* p = m.top_as<GraveyardModalData>();
					return p ? &p->list : nullptr;
				},
				[](DuelState& s, const PagedListAction& a) { s.apply_graveyard_action(a); },
				close_graveyard_modal,
				tap_graveyard,
				nullptr,
				nullptr,
				draw_graveyard,
				nullptr,
			},
			Descriptor{
				DuelModalKind::support,
				true,
				[](const DuelState&) { return true; },
				spec_support,
				[](DuelModalHost& m) -> PagedListModalState*
				{
					auto* p = m.top_as<SupportModalData>();
					return p ? &p->list : nullptr;
				},
				[](const DuelModalHost& m) -> const PagedListModalState*
				{
					auto* p = m.top_as<SupportModalData>();
					return p ? &p->list : nullptr;
				},
				[](DuelState& s, const PagedListAction& a) { s.apply_support_action(a); },
				close_support_modal,
				nullptr,
				nullptr,
				nullptr,
				draw_support,
				nullptr,
			},
			Descriptor{
				DuelModalKind::log,
				true,
				[](const DuelState&) { return true; },
				spec_log,
				[](DuelModalHost& m) -> PagedListModalState*
				{
					auto* p = m.top_as<LogModalData>();
					return p ? &p->list : nullptr;
				},
				[](const DuelModalHost& m) -> const PagedListModalState*
				{
					auto* p = m.top_as<LogModalData>();
					return p ? &p->list : nullptr;
				},
				[](DuelState& s, const PagedListAction& a) { s.apply_log_action(a); },
				close_simple_modal,
				nullptr,
				nullptr,
				nullptr,
				draw_log,
				nullptr,
			},
			Descriptor{
				DuelModalKind::rules_help,
				true,
				[](const DuelState&) { return true; },
				nullptr,
				nullptr,
				nullptr,
				nullptr,
				close_simple_modal,
				tap_rules_help,
				wheel_rules_help,
				nav_rules_help,
				draw_rules_help,
				focus_rules_help,
			},
			Descriptor{
				DuelModalKind::menu,
				false,
				nullptr,
				nullptr,
				nullptr,
				nullptr,
				nullptr,
				close_menu,
				tap_menu,
				nullptr,
				nullptr,
				nullptr,
				focus_menu,
			},
			Descriptor{
				DuelModalKind::inspector,
				false,
				nullptr,
				nullptr,
				nullptr,
				nullptr,
				nullptr,
				close_inspector_modal,
				nullptr,
				wheel_inspector,
				nullptr,
				nullptr,
				focus_inspector,
			},
		}};
		return k_table;
	}

	static const Descriptor* find(DuelModalKind kind) noexcept
	{
		for (const Descriptor& d : table())
		{
			if (d.kind == kind)
				return &d;
		}
		return nullptr;
	}

	static bool dispatch_tap(DuelState& s, const labrador::Vector2F& pos)
	{
		const Descriptor* d = find(s.modals_.top_kind());
		if (d == nullptr)
			return false;
		if (d->handle_tap != nullptr)
			return d->handle_tap(s, pos);
		if (d->build_spec != nullptr && d->list_mut != nullptr && d->apply_action != nullptr)
		{
			return handle_paged_tap_default(s, *d, pos);
		}
		return false;
	}

	static bool dispatch_wheel(DuelState& s, float wheel_delta)
	{
		const Descriptor* d = find(s.modals_.top_kind());
		if (d == nullptr)
			return false;
		if (d->handle_wheel != nullptr)
			return d->handle_wheel(s, wheel_delta);
		if (d->build_spec != nullptr && d->list_mut != nullptr)
		{
			return handle_paged_wheel_default(s, *d, wheel_delta);
		}
		return false;
	}

	static bool dispatch_nav(DuelState& s, const UiInputSnapshot& ui, bool shift_held)
	{
		const Descriptor* d = find(s.modals_.top_kind());
		if (d == nullptr)
			return false;
		if (d->handle_nav != nullptr)
			return d->handle_nav(s, ui, shift_held);
		if (d->build_spec != nullptr && d->list_mut != nullptr && d->apply_action != nullptr)
		{
			return handle_paged_nav_default(s, *d, ui, shift_held);
		}
		return false;
	}

	static void dispatch_draw_utility(const DuelState& s, labrador::DrawList& list,
									  const labrador::RenderResources& resources,
									  labrador::FontHandle title_font,
									  labrador::FontHandle mono_font,
									  labrador::FontHandle small_font,
									  labrador::FontHandle list_small_font,
									  const PaletteColours& pal, float cam_scale)
	{
		for (const Descriptor& d : table())
		{
			if (!d.is_utility || d.draw_modal == nullptr || !s.modals_.has(d.kind))
				continue;
			if (d.is_drawable != nullptr && !d.is_drawable(s))
				continue;
			d.draw_modal(s, list, resources, title_font, mono_font, small_font, list_small_font,
						 pal, cam_scale);
		}
	}

	static bool dispatch_focus_ring(const DuelState& s, labrador::DrawList& list,
									const PaletteColours& pal, float pulse)
	{
		const Descriptor* d = find(s.modals_.top_kind());
		if (d == nullptr)
			return false;
		if (d->draw_focus != nullptr)
		{
			d->draw_focus(s, list, pal, pulse);
			return true;
		}
		if (d->build_spec != nullptr && d->list_const != nullptr)
		{
			draw_paged_focus_default(s, *d, list, pal, pulse);
			return true;
		}
		return false;
	}
};

void DuelState::close_top_modal()
{
	if (const DuelModalDispatch::Descriptor* d = DuelModalDispatch::find(this->modals_.top_kind()))
	{
		d->close(*this);
		return;
	}
	if (this->modals_.peek_active())
	{
		this->modals_.set_peek(false, false);
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->mark_view_cache_dirty();
	}
	else if (this->target_flow_.state().active)
	{
		this->apply_target_flow_result(this->target_flow_.cancel("Cast cancelled"));
	}
}

bool DuelState::human_needs_trigger_target() const noexcept
{
	if (this->is_spectator_mode())
		return false;
	return this->target_flow_.active_mode(this->match_, this->human_seat()) ==
		   TargetingMode::trigger_target;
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
			(def->type != rules::CardType::artifact && def->type != rules::CardType::enchantment))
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
				groups.push_back(SupportGroup{true, perm.card_id, {perm.instance_id}});
			}
		}
		else
		{
			groups.push_back(SupportGroup{false, perm.card_id, {perm.instance_id}});
		}
	}

	const bool targeting_sup = this->is_support_targeting_active();
	const std::vector<rules::Target> legal =
		targeting_sup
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
				if (p == nullptr)
					continue;
				int score = 0;
				if (targeting_sup &&
					contains_target(legal, rules::Target{rules::TargetKind::permanent, pid}))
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
		return "On: #" + to_dec_str(self->attached_to);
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

std::vector<DuelState::CardLayoutItem> DuelState::compute_hand_layout() const
{
	std::vector<CardLayoutItem> items;
	const auto& hand = this->match_.players[this->human_seat_idx()].hand;
	const std::vector<labrador::RectangleF> rects =
		compute_duel_hand_rects(hand.size(), this->view_height_, this->selected_hand_index_,
								this->safe_top_, this->safe_bottom_);
	items.reserve(rects.size());
	for (std::size_t i = 0; i < rects.size(); ++i)
	{
		items.push_back(CardLayoutItem{i, rects[i]});
	}
	return items;
}

std::vector<labrador::RectangleF> DuelState::compute_slot_frames(float y) const
{
	return compute_duel_slot_frames(y, this->match_.config.max_creature_slots,
									this->current_layout().slot_height);
}

std::vector<DuelState::BoardSlotItem> DuelState::compute_board_slots(int controller, float y) const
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
	const auto& active_blocks =
		this->pending_blocks_.empty() ? this->match_.combat.blocks : this->pending_blocks_;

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
			const bool has_haste = rules::effective_keywords(this->match_, *perm, this->catalog_)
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
			if (b.blocker_id == id)
				is_blk = true;
			if (b.attacker_id == id)
				is_blocked = true;
		}
		if (is_blk)
			++vis.blocking_count;
		if (is_blocked)
			++vis.blocked_count;
		vis.max_plus_counters = std::max(vis.max_plus_counters, perm->plus_one_counters);
		vis.max_damage = std::max(vis.max_damage, perm->damage);
	}
	vis.has_mixed_stats = false;
	if (slot.instance_ids.size() > 1)
	{
		const rules::Permanent* first =
			rules::find_permanent(this->match_, slot.instance_ids.front());
		if (first != nullptr)
		{
			for (std::size_t i = 1; i < slot.instance_ids.size(); ++i)
			{
				const rules::Permanent* p =
					rules::find_permanent(this->match_, slot.instance_ids[i]);
				if (p == nullptr)
					continue;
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
		if (perm == nullptr)
			continue;
		const int score = perm->plus_one_counters * 10 + perm->minus_one_counters * 10 +
						  perm->shield_counters * 12 + perm->stun_counters * 8 +
						  perm->charge_counters * 6 + (perm->keyword_counters.empty() ? 0 : 10) +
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
	std::string s =
		"x" + to_dec_str(vis.total_count) + " | " + to_dec_str(vis.ready_count) + " rdy";
	if (vis.attacking_count > 0)
	{
		s += " | " + to_dec_str(vis.attacking_count) + " atk";
	}
	else if (vis.blocking_count > 0)
	{
		s += " | " + to_dec_str(vis.blocking_count) + " blk";
	}
	else if (vis.untapped_count < vis.total_count)
	{
		s += " | " + to_dec_str(vis.total_count - vis.untapped_count) + " tap";
	}
	return s;
}

std::vector<int> DuelState::eligible_stack_attackers(const std::string& card_id) const
{
	std::vector<int> eligible;
	for (const rules::Permanent& perm : this->match_.battlefield)
	{
		if (perm.controller == this->human_seat() && perm.is_token && perm.card_id == card_id &&
			rules::can_attack(this->match_, perm, this->catalog_))
		{
			eligible.push_back(perm.instance_id);
		}
	}
	rules::compact_sort(
		eligible.begin(), eligible.end(),
		[this](int a, int b) noexcept
		{
			const rules::Permanent* pa = rules::find_permanent(this->match_, a);
			const rules::Permanent* pb = rules::find_permanent(this->match_, b);
			const int pw_a =
				(pa != nullptr) ? rules::effective_power(this->match_, *pa, this->catalog_) : 0;
			const int pw_b =
				(pb != nullptr) ? rules::effective_power(this->match_, *pb, this->catalog_) : 0;
			if (pw_a != pw_b)
				return pw_a > pw_b;
			return a < b;
		});
	return eligible;
}

void DuelState::adjust_attacker_stack(const std::string& card_id, int delta, bool toggle_all)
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
		if (contains_id(this->pending_attackers_, id))
			++current;
	}

	int next = current;
	const int max_n = static_cast<int>(eligible.size());
	if (toggle_all)
		next = (current == max_n) ? 0 : max_n;
	else if (delta > 0)
		next = (current >= max_n) ? 0 : (current + delta);
	else if (delta < 0)
		next = std::max(0, current + delta);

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
	this->show_toast("Attacking: " + to_dec_str(next) + "/" + to_dec_str(max_n) + " " +
					 label);
	this->mark_view_cache_dirty();
}

std::vector<DuelLandBadge> DuelState::compute_land_badges(int controller,
														  const DuelLayoutRects& layout) const
{
	const std::vector<int> auto_preview =
		(controller == this->human_seat())
			? this->target_flow_.auto_tap_preview(this->match_, this->catalog_, this->human_seat(),
												  this->selected_hand_index_)
			: std::vector<int>{};
	return compute_duel_land_badges(this->match_, this->catalog_, controller, this->human_seat(),
									layout, auto_preview);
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
		this->match_.priority_player != this->human_seat() || !this->match_.stack.empty() ||
		(this->match_.phase != rules::Phase::main_1 && this->match_.phase != rules::Phase::main_2))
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
		this->match_.active_player == this->human_seat() || this->match_.combat.attackers.empty())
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
	if (this->match_.active_player == this->human_seat() && this->match_.stack.empty() &&
		(this->match_.phase == rules::Phase::main_1 || this->match_.phase == rules::Phase::main_2))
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
	if (rules::match_over(this->match_) || this->human_needs_trigger_target() ||
		this->target_flow_.state().active || this->match_.phase == rules::Phase::mulligan)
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
		this->match_.priority_player == this->human_seat() && this->match_.stack.empty())
	{
		const auto& p0 = this->match_.players[this->human_seat_idx()];
		if (p0.mana_pool.total() > 0)
			return true;
		if (this->primary_action_has_playable_land())
			return true;
		for (std::size_t i = 0; i < p0.hand.size(); ++i)
		{
			if (rules::can_cast_card(this->match_, this->catalog_, this->human_seat(), i))
			{
				return true;
			}
		}
		if (this->has_flashback_in_graveyard())
			return true;
	}
	else if (this->has_instant_priority_play())
	{
		return true;
	}
	return false;
}

bool DuelState::primary_confirm_active() const noexcept
{
	return this->primary_confirm_armed_ && this->primary_confirm_phase_ == this->match_.phase &&
		   this->primary_confirm_turn_ == this->match_.turn_number &&
		   this->primary_confirm_stack_size_ == this->match_.stack.size() &&
		   this->primary_confirm_pending_attackers_ == this->pending_attackers_.size() &&
		   this->primary_confirm_pending_blocks_ == this->pending_blocks_.size() &&
		   this->primary_confirm_priority_player_ == this->match_.priority_player &&
		   this->primary_action_needs_confirm();
}

bool DuelState::primary_button_enabled() const
{
	if (rules::match_over(this->match_))
		return false;
	if (this->human_needs_trigger_target())
		return false;
	if (this->target_flow_.state().active)
		return true;
	if (this->match_.phase == rules::Phase::mulligan)
		return false;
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
	const rules::CardDef* def =
		this->target_flow_.active_card_def(this->match_, this->catalog_, this->human_seat());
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
			const rules::MatchState pre_state =
				this->puzzle_mode_ ? this->match_ : rules::MatchState{};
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
		if (slot.is_token_stack && slot.instance_ids.size() > 1 &&
			DuelTargetFlow::tokens_have_mixed_state(this->match_, slot.instance_ids,
													this->pending_blocks_))
		{
			this->open_stack_picker(StackPickerMode::sacrifice_target, slot.card_id,
									slot.instance_ids);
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

std::optional<std::size_t>
DuelState::hit_test_hand_card(const std::vector<CardLayoutItem>& layout,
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
	if (!rules::resolve_forced_discard(this->match_, this->catalog_, this->human_seat(),
									   hand_index))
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
		if (hand.empty())
			this->cursor_index_ = 0u;
		else if (this->cursor_index_ >= hand.size())
			this->cursor_index_ = hand.size() - 1u;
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
	this->last_played_hand_anchor_.reset();
	for (const CardLayoutItem& item : this->compute_hand_layout())
	{
		if (item.hand_index == hand_index)
		{
			this->last_played_hand_anchor_ = item.rect;
			break;
		}
	}

	if (this->try_cast_with_alt_options(hand_index))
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

	const rules::CastBlockReason block_reason = rules::diagnose_cast_block(
		this->match_, this->catalog_, this->human_seat(), hand_index, false);
	if (block_reason != rules::CastBlockReason::none)
	{
		const rules::ManaShortfall shortfall =
			(block_reason == rules::CastBlockReason::insufficient_mana)
				? rules::compute_cast_mana_shortfall(this->match_, this->catalog_,
													 this->human_seat(), hand_index, false)
				: rules::ManaShortfall{};
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast(format_cast_block_reason(block_reason, shortfall, def, this->match_),
						 2.2f);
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
		if (mode == TargetingMode::activated_ability)
			msg = "Ability cancelled";
		else if (mode == TargetingMode::equip_ability)
			msg = "Equip cancelled";
		else if (this->target_flow_.awaiting_target())
			msg = "Targeting cancelled";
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
		this->pending_attacker_ally_targets_.erase(
			std::remove_if(this->pending_attacker_ally_targets_.begin(),
						   this->pending_attacker_ally_targets_.end(),
						   [this](const rules::AttackerTarget& t)
						   { return !contains_id(this->pending_attackers_, t.attacker_id); }),
			this->pending_attacker_ally_targets_.end());
		const bool atk_ok =
			this->pending_attacker_ally_targets_.empty()
				? rules::declare_attackers(this->match_, this->catalog_, this->human_seat(),
										   this->pending_attackers_)
				: rules::declare_attackers(this->match_, this->catalog_, this->human_seat(),
										   this->pending_attackers_,
										   this->pending_attacker_ally_targets_);
		if (atk_ok)
		{
			this->record_puzzle_action_snapshot(pre_state);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->show_toast(n == 0 ? "No attackers" : "Attacking with " + to_dec_str(n));
			this->pending_attackers_.clear();
			this->pending_attacker_ally_targets_.clear();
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
		if (rules::declare_blockers(this->match_, this->catalog_, this->human_seat(),
									this->pending_blocks_))
		{
			this->record_puzzle_action_snapshot(pre_state);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->show_toast(n == 0 ? "No blockers"
									: "Assigned " + to_dec_str(n) + " block(s)");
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
				if (atk == nullptr || !rules::effective_keywords(this->match_, *atk, this->catalog_)
										   .has(rules::Keyword::menace))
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
			this->show_toast(menace_single ? "Menace needs 2+ blockers" : "Invalid blockers", 2.2f);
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
		if (atk_id > 0 && rules::order_blockers(this->match_, this->catalog_, this->human_seat(),
												atk_id, this->pending_blocker_order_))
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
		this->match_.active_player == this->human_seat() && this->selected_hand_index_.has_value())
	{
		const rules::MatchState pre_state = this->puzzle_mode_ ? this->match_ : rules::MatchState{};
		if (rules::discard_card(this->match_, this->catalog_, this->human_seat(),
								*this->selected_hand_index_))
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
			const rules::MatchState pre_state =
				this->puzzle_mode_ ? this->match_ : rules::MatchState{};
			if (rules::tap_land_for_mana(this->match_, this->catalog_, this->human_seat(),
										 chosen_land_id, badge.color))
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
	auto resolve_producer_ability =
		[&](const rules::OpenManaProducer& prod) noexcept -> std::optional<std::size_t>
	{
		const std::optional<std::size_t> indexed =
			badge.is_colorless ? prod.colorless_ability_index
							   : prod.color_ability_indices[rules::color_index(badge.color)];
		if (indexed.has_value() &&
			rules::can_activate_ability(this->match_, this->catalog_, this->human_seat(),
										prod.permanent_id, *indexed))
		{
			return indexed;
		}
		const rules::Permanent* perm = rules::find_permanent(this->match_, prod.permanent_id);
		const rules::CardDef* def =
			(perm != nullptr) ? this->catalog_.find(perm->card_id) : nullptr;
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
			const bool yields =
				std::any_of(ab.effects.begin(), ab.effects.end(),
							[&badge](const rules::SpellEffect& eff) noexcept
							{
								if (eff.kind != rules::EffectKind::add_mana || eff.amount <= 0)
								{
									return false;
								}
								return badge.is_colorless ? !eff.mana_color.has_value()
														  : (eff.mana_color.has_value() &&
															 *eff.mana_color == badge.color);
							});
			if (yields && rules::can_activate_ability(this->match_, this->catalog_,
													  this->human_seat(), prod.permanent_id, i))
			{
				return i;
			}
		}
		return std::nullopt;
	};
	for (const rules::OpenManaProducer& prod : open.producers)
	{
		if (!prod.is_ability)
			continue;
		const bool matches = badge.is_colorless ? (prod.colorless_amount > 0)
												: (std::find(prod.colors.begin(), prod.colors.end(),
															 badge.color) != prod.colors.end());
		if (!matches)
			continue;
		const std::optional<std::size_t> ab_idx = resolve_producer_ability(prod);
		if (!ab_idx.has_value())
			continue;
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
		if (rules::activate_ability(this->match_, this->catalog_, this->human_seat(),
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
				this->show_toast(badge.is_colorless ? "No colorless mana ready"
													: "All sources of color used");
			}
			return;
		}
	}

	for (const BoardSlotItem& slot :
		 this->compute_board_slots(this->human_seat(), layout.player_creature_y))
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
					auto it = std::find(this->pending_attackers_.begin(),
										this->pending_attackers_.end(), id);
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
			const rules::Permanent* perm =
				rules::find_permanent(this->match_, slot.instance_ids.front());
			if (perm == nullptr)
				return;
			auto it = std::find(this->pending_attackers_.begin(), this->pending_attackers_.end(),
								perm->instance_id);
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
						if (b.blocker_id == id)
							return true;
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
					this->show_toast(
						"Tap attacker (" + to_dec_str(unassigned.size()) + " left)", 2.0f);
				}
				else
				{
					const std::size_t before = this->pending_blocks_.size();
					this->pending_blocks_.erase(
						std::remove_if(this->pending_blocks_.begin(), this->pending_blocks_.end(),
									   [&slot](const rules::BlockAssignment& b)
									   { return contains_id(slot.instance_ids, b.blocker_id); }),
						this->pending_blocks_.end());
					this->selected_blocker_id_ = -1;
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->show_toast(this->pending_blocks_.size() < before ? "Cleared stack blocks"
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
								   [id = perm_id](const rules::BlockAssignment& b)
								   { return b.blocker_id == id; }),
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
		this->open_inspector(slot.card_id, this->representative_perm_id(slot),
							 slot.is_token_stack ? this->format_token_stack_summary(slot)
												 : std::string{});
		return;
	}

	for (const BoardSlotItem& slot :
		 this->compute_board_slots(this->opp_seat(), layout.opp_creature_y))
	{
		if (!contains(slot.rect, pos) || slot.instance_ids.empty())
		{
			continue;
		}
		if (rules::needs_blocker_declaration(this->match_) &&
			(1 - this->match_.active_player) == this->human_seat() &&
			this->selected_blocker_id_ >= 0)
		{
			const rules::Permanent* blk =
				rules::find_permanent(this->match_, this->selected_blocker_id_);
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
				if (atk == nullptr)
					continue;
				if (contains_id(this->match_.combat.attackers, atk_id))
					++attacking_in_stack;
				if (!rules::can_block(this->match_, *blk, *atk, this->catalog_))
					continue;
				int blk_count = 0;
				for (const auto& b : this->pending_blocks_)
				{
					if (b.attacker_id == atk_id && b.blocker_id != blk->instance_id)
						++blk_count;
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
								   [id = blk->instance_id](const rules::BlockAssignment& b)
								   { return b.blocker_id == id; }),
					this->pending_blocks_.end());
				this->pending_blocks_.push_back(
					rules::BlockAssignment{blk->instance_id, chosen_atk_id});
				this->selected_blocker_id_ = -1;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				if (slot.is_token_stack && attacking_in_stack > 1)
				{
					int blocked_in_stack = 0;
					for (const int atk_id : slot.instance_ids)
					{
						for (const auto& b : this->pending_blocks_)
						{
							if (b.attacker_id == atk_id)
							{
								++blocked_in_stack;
								break;
							}
						}
					}
					const rules::CardDef* def = this->catalog_.find(slot.card_id);
					this->show_toast("Blocking " + to_dec_str(blocked_in_stack) + "/" +
									 to_dec_str(attacking_in_stack) + " " +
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
		this->open_inspector(slot.card_id, this->representative_perm_id(slot),
							 slot.is_token_stack ? this->format_token_stack_summary(slot)
												 : std::string{});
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
				if (item.hand_index == *hit_index)
					continue;
				const bool x_overlaps = item.rect.x < (hit_rect.x + hit_rect.width) &&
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
		const MulliganOverlayLayout ml = compute_mulligan_overlay_layout(
			this->view_height_, this->safe_top_, this->safe_bottom_);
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
	for (const BoardSlotItem& slot :
		 this->compute_board_slots(this->human_seat(), layout.player_creature_y))
	{
		if (contains(slot.rect, pos) && !slot.instance_ids.empty())
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->open_inspector(slot.card_id, this->representative_perm_id(slot),
								 slot.is_token_stack ? this->format_token_stack_summary(slot)
													 : std::string{});
			return true;
		}
	}
	for (const BoardSlotItem& slot :
		 this->compute_board_slots(this->opp_seat(), layout.opp_creature_y))
	{
		if (contains(slot.rect, pos) && !slot.instance_ids.empty())
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->open_inspector(slot.card_id, this->representative_perm_id(slot),
								 slot.is_token_stack ? this->format_token_stack_summary(slot)
													 : std::string{});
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
	if (this->modals_.has(DuelModalKind::menu) || rules::match_over(this->match_) ||
		this->modals_.has(DuelModalKind::rules_help) || this->modals_.has(DuelModalKind::log))
	{
		return false;
	}
	if (const GraveyardModalData* gm = this->modals_.top_as<GraveyardModalData>())
	{
		const bool show_exile = this->show_graveyard_exile_view();
		const int seat = modal_tab_to_seat(gm->list.owner, this->human_seat());
		const auto& ps = this->match_.players[static_cast<std::size_t>(seat)];
		const auto& zone = show_exile ? ps.exile : ps.graveyard;
		const PagedListVisibleRange range =
			compute_paged_list_range(zone.size(), gy_items_per_page, gm->list.page);
		if (range.count > 0)
		{
			const std::size_t offset =
				range.start +
				static_cast<std::size_t>(std::clamp(gm->list.cursor, 0, range.count - 1));
			if (offset < zone.size())
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->open_inspector(zone[zone.size() - 1u - offset], -1, {},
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
		const PagedListVisibleRange range =
			compute_paged_list_range(ids.size(), sup_items_per_page, sm->list.page);
		if (range.count > 0)
		{
			const int pid = ids[range.start + static_cast<std::size_t>(
												  std::clamp(sm->list.cursor, 0, range.count - 1))];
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
		const PagedListVisibleRange range =
			compute_paged_list_range(pm->ids.size(), picker_items_per_page, pm->list.page);
		if (range.count > 0)
		{
			const int pid =
				pm->ids[range.start +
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
		const PagedListVisibleRange range = compute_paged_list_range(
			this->match_.stack.size(), stack_items_per_page, sp->list.page);
		if (range.count > 0)
		{
			const std::size_t offset =
				range.start +
				static_cast<std::size_t>(std::clamp(sp->list.cursor, 0, range.count - 1));
			const std::size_t idx = this->match_.stack.size() - 1u - offset;
			const rules::StackItem& item = this->match_.stack[idx];
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->open_inspector(item.card_id, item.source_permanent_id, {},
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
		const int ctrl = (this->cursor_zone_ == CursorZone::player_board) ? this->human_seat()
																		  : this->opp_seat();
		const float row_y =
			(ctrl == this->human_seat()) ? layout.player_creature_y : layout.opp_creature_y;
		const auto slots = this->compute_board_slots(ctrl, row_y);
		if (this->cursor_index_ < slots.size())
		{
			const BoardSlotItem& slot = slots[this->cursor_index_];
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->open_inspector(slot.card_id, this->representative_perm_id(slot),
								 slot.is_token_stack ? this->format_token_stack_summary(slot)
													 : std::string{});
			return true;
		}
		return false;
	};

	const bool can_inspect_hand = !this->is_spectator_mode() || this->spectator_peek_hands_;
	const bool nav_focus = this->session_->last_ui_input().show_focus_ring();
	if (nav_focus && inspect_board_cursor())
		return true;
	const auto& hand = this->match_.players[this->human_seat_idx()].hand;
	if (can_inspect_hand && this->selected_hand_index_.has_value() &&
		*this->selected_hand_index_ < hand.size())
	{
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->open_inspector(hand[*this->selected_hand_index_]);
		return true;
	}
	if (inspect_board_cursor())
		return true;
	if (can_inspect_hand && this->cursor_zone_ == CursorZone::hand &&
		this->cursor_index_ < hand.size())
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
	if (this->modals_.has(DuelModalKind::inspector) || this->modals_.has(DuelModalKind::menu) ||
		rules::match_over(this->match_) || this->modals_.has(DuelModalKind::rules_help) ||
		this->modals_.has(DuelModalKind::log) || this->human_needs_scry() ||
		this->target_flow_.awaiting_x())
	{
		return false;
	}

	auto rect_center = [](const labrador::RectangleF& r) noexcept
	{ return labrador::Vector2F(r.x + r.width * 0.5f, r.y + r.height * 0.5f); };

	if (this->target_flow_.awaiting_mode() && !this->modals_.peek_active())
	{
		const rules::CardDef* def =
			this->target_flow_.active_card_def(this->match_, this->catalog_, this->human_seat());
		if (def != nullptr && idx < def->modal_options.size())
		{
			const ModalChoiceLayout ml = compute_modal_choice_layout(
				this->view_height_, this->safe_top_, this->safe_bottom_);
			this->modals_.prompt_cursors().modal = static_cast<int>(idx);
			this->handle_modal_picker_tap(rect_center(ml.option_rect(
				static_cast<int>(idx), static_cast<int>(def->modal_options.size()))));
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
		const PagedListVisibleRange range =
			compute_paged_list_range(pm->ids.size(), picker_items_per_page, pm->list.page);
		if (idx < static_cast<std::size_t>(range.count))
		{
			pm->list.cursor = static_cast<int>(idx);
			pm->list.focus = PagedListFocus::row;
			this->apply_stack_picker_action(PagedListAction{
				PagedListActionKind::row_selected,
				range.start + idx,
				0,
				pm->list.page,
			});
			return true;
		}
		return false;
	}
	if (StackPopupModalData* sp = this->modals_.top_as<StackPopupModalData>())
	{
		const PagedListVisibleRange range = compute_paged_list_range(
			this->match_.stack.size(), stack_items_per_page, sp->list.page);
		if (idx < static_cast<std::size_t>(range.count))
		{
			sp->list.cursor = static_cast<int>(idx);
			sp->list.focus = PagedListFocus::row;
			if (this->target_flow_.counter_target_mode() ||
				(!this->is_spectator_mode() &&
				 trigger_targets_stack(this->match_, this->human_seat())))
			{
				this->apply_stack_popup_action(PagedListAction{
					PagedListActionKind::row_selected,
					range.start + idx,
					0,
					sp->list.page,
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
		const bool show_exile = this->show_graveyard_exile_view();
		const int seat = modal_tab_to_seat(gm->list.owner, this->human_seat());
		const auto& ps = this->match_.players[static_cast<std::size_t>(seat)];
		const auto& zone = show_exile ? ps.exile : ps.graveyard;
		const PagedListVisibleRange range =
			compute_paged_list_range(zone.size(), gy_items_per_page, gm->list.page);
		if (idx < static_cast<std::size_t>(range.count))
		{
			gm->list.cursor = static_cast<int>(idx);
			gm->list.focus = PagedListFocus::row;
			const std::size_t offset = range.start + idx;
			if (offset >= zone.size())
				return false;
			const std::size_t card_idx = zone.size() - 1u - offset;
			// Digit hotkeys in the graveyard/exile modal inspect safely rather than
			// immediately casting flashback without an explicit click/confirm.
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->open_inspector(zone[card_idx], -1, {}, seat == this->human_seat());
			return true;
		}
		return false;
	}
	if (AbilityPickerModalData* ap = this->modals_.top_as<AbilityPickerModalData>())
	{
		const PagedListVisibleRange range = compute_paged_list_range(
			ap->indices.size(), ability_picker_items_per_page, ap->list.page);
		if (idx < static_cast<std::size_t>(range.count))
		{
			ap->list.cursor = static_cast<int>(idx);
			ap->list.focus = PagedListFocus::row;
			this->apply_ability_picker_action(PagedListAction{
				PagedListActionKind::row_selected,
				range.start + idx,
				0,
				ap->list.page,
			});
			return true;
		}
		return false;
	}
	if (SupportModalData* sm = this->modals_.top_as<SupportModalData>())
	{
		const int seat = modal_tab_to_seat(sm->list.owner, this->human_seat());
		const auto ids = this->support_perm_ids_for(seat);
		const PagedListVisibleRange range =
			compute_paged_list_range(ids.size(), sup_items_per_page, sm->list.page);
		if (idx < static_cast<std::size_t>(range.count))
		{
			sm->list.cursor = static_cast<int>(idx);
			sm->list.focus = PagedListFocus::row;
			this->apply_support_action(PagedListAction{
				PagedListActionKind::row_selected,
				range.start + idx,
				sm->list.owner,
				sm->list.page,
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
	if (rules::match_over(this->match_) || this->human_needs_scry() ||
		this->human_needs_land_fetch() || this->human_needs_forced_sacrifice() ||
		this->human_needs_forced_discard() || this->human_needs_trigger_target())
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
	if (this->drag_kind_ == DragKind::none && !this->drag_hover_target_.has_value() &&
		this->drag_hover_attacker_id_ < 0 && this->drag_card_id_.empty() &&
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
	const float row_y =
		(controller == this->human_seat()) ? layout.player_creature_y : layout.opp_creature_y;
	for (const BoardSlotItem& slot : this->compute_board_slots(controller, row_y))
	{
		if (contains_id(slot.instance_ids, perm_id))
		{
			return labrador::Vector2F(slot.rect.x + slot.rect.width * 0.5f,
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
		if (ch == ' ')
			continue;
		label.push_back((ch >= 'a' && ch <= 'z') ? static_cast<char>(ch - 'a' + 'A') : ch);
		if (label.size() >= 3)
			break;
	}
	return label;
}

bool DuelState::hand_card_needs_drag_target(std::size_t hand_index) const noexcept
{
	return this->target_flow_.hand_card_needs_drag_target(this->match_, this->catalog_,
														  this->human_seat(), hand_index);
}

std::optional<rules::Target>
DuelState::hit_test_legal_target(const labrador::Vector2F& pos,
								 const std::vector<rules::Target>& legal) const
{
	const DuelLayoutRects layout = this->current_layout();
	const auto opp_hits =
		this->to_slot_hits(this->compute_board_slots(this->opp_seat(), layout.opp_creature_y));
	const auto plr_hits =
		this->to_slot_hits(this->compute_board_slots(this->human_seat(), layout.player_creature_y));
	return DuelTargetFlow::hit_test_legal_target(pos, layout, opp_hits, plr_hits, legal,
												 this->human_seat());
}

std::optional<rules::Target>
DuelState::hit_test_legal_target_cached(const labrador::Vector2F& pos,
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
	return DuelTargetFlow::hit_test_legal_target(pos, this->view_cache_.layout, opp_hits, plr_hits,
												 legal, this->human_seat());
}

int DuelState::hit_test_blockable_attacker(const labrador::Vector2F& pos, int blocker_id) const
{
	const rules::Permanent* blk = rules::find_permanent(this->match_, blocker_id);
	if (blk == nullptr)
	{
		return -1;
	}
	auto test_slot = [&](const BoardSlotItem& slot) -> int
	{
		if (!contains(slot.rect, pos))
			return -1;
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
				if (b.attacker_id == atk_id && b.blocker_id != blocker_id)
					++blk_count;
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
			if (chosen >= 0)
				return chosen;
		}
		return -1;
	}
	const DuelLayoutRects layout = this->current_layout();
	for (const BoardSlotItem& slot :
		 this->compute_board_slots(this->opp_seat(), layout.opp_creature_y))
	{
		const int chosen = test_slot(slot);
		if (chosen >= 0)
			return chosen;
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
		const std::optional<std::size_t> hit_index =
			this->hit_test_hand_card(hand_layout, ptr.press_pos);
		if (hit_index.has_value())
		{
			for (const CardLayoutItem& item : hand_layout)
			{
				if (item.hand_index == *hit_index)
				{
					this->drag_origin_ = labrador::Vector2F(item.rect.x + item.rect.width * 0.5f,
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
		for (const BoardSlotItem& slot :
			 this->compute_board_slots(this->human_seat(), layout.player_creature_y))
		{
			if (!contains(slot.rect, ptr.press_pos) || slot.instance_ids.empty())
				continue;
			int chosen_id = -1;
			if (slot.is_token_stack)
			{
				const auto eligible = this->eligible_stack_attackers(slot.card_id);
				if (!eligible.empty())
					chosen_id = eligible.front();
			}
			else
			{
				const rules::Permanent* p =
					rules::find_permanent(this->match_, slot.instance_ids.front());
				if (p != nullptr && rules::can_attack(this->match_, *p, this->catalog_))
					chosen_id = p->instance_id;
			}
			if (chosen_id >= 0)
			{
				this->drag_kind_ = DragKind::attacker;
				this->drag_perm_id_ = chosen_id;
				this->drag_card_id_ = slot.card_id;
				this->drag_origin_ =
					labrador::Vector2F(slot.rect.x + slot.rect.width * 0.5f, slot.rect.y + 4.0f);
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
				if (b.blocker_id == id)
					return true;
			}
			return false;
		};
		for (const BoardSlotItem& slot :
			 this->compute_board_slots(this->human_seat(), layout.player_creature_y))
		{
			if (!contains(slot.rect, ptr.press_pos) || slot.instance_ids.empty())
				continue;
			int chosen_id = -1;
			if (slot.is_token_stack)
			{
				for (const int id : slot.instance_ids)
				{
					const rules::Permanent* p = rules::find_permanent(this->match_, id);
					if (p != nullptr && !p->tapped && !is_assigned(id))
					{
						chosen_id = id;
						break;
					}
				}
				if (chosen_id < 0)
				{
					for (const int id : slot.instance_ids)
					{
						const rules::Permanent* p = rules::find_permanent(this->match_, id);
						if (p != nullptr && !p->tapped)
						{
							chosen_id = id;
							break;
						}
					}
				}
			}
			else
			{
				const rules::Permanent* p =
					rules::find_permanent(this->match_, slot.instance_ids.front());
				if (p != nullptr && !p->tapped)
					chosen_id = p->instance_id;
			}
			if (chosen_id >= 0)
			{
				this->drag_kind_ = DragKind::blocker;
				this->drag_perm_id_ = chosen_id;
				this->drag_card_id_ = slot.card_id;
				this->drag_origin_ =
					labrador::Vector2F(slot.rect.x + slot.rect.width * 0.5f, slot.rect.y + 4.0f);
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
	if (this->drag_hover_target_ != prev_target || this->drag_hover_attacker_id_ != prev_attacker)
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
		if (hand_idx >= hand.size() || over_hand)
			return;
		const rules::CardDef* def = this->catalog_.find(hand[hand_idx]);
		if (def == nullptr)
			return;
		if (this->hand_card_needs_drag_target(hand_idx))
		{
			this->last_played_hand_anchor_.reset();
			for (const CardLayoutItem& item : this->compute_hand_layout())
			{
				if (item.hand_index == hand_idx)
				{
					this->last_played_hand_anchor_ = item.rect;
					break;
				}
			}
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
			this->match_.active_player != this->human_seat())
		{
			return;
		}
		for (const auto& [ally_id, rect] : this->compute_ally_chip_rects(this->opp_seat(), layout))
		{
			if (!contains(rect, ptr.pos))
			{
				continue;
			}
			const rules::Permanent* p = rules::find_permanent(this->match_, perm_id);
			if (p != nullptr && rules::can_attack(this->match_, *p, this->catalog_))
			{
				this->clear_primary_confirm();
				if (!contains_id(this->pending_attackers_, perm_id))
				{
					this->pending_attackers_.push_back(perm_id);
				}
				this->pending_attacker_ally_targets_.erase(
					std::remove_if(this->pending_attacker_ally_targets_.begin(),
								   this->pending_attacker_ally_targets_.end(),
								   [perm_id](const rules::AttackerTarget& t)
								   { return t.attacker_id == perm_id; }),
					this->pending_attacker_ally_targets_.end());
				this->pending_attacker_ally_targets_.push_back(
					rules::AttackerTarget{perm_id, ally_id});
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->show_toast("Attacker -> Ally", 1.6f);
				this->checkpoint_resume_state();
				this->mark_view_cache_dirty();
			}
			return;
		}
		if (ptr.pos.y >= layout.drag_attack_threshold_y)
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
		auto it =
			std::find(this->pending_attackers_.begin(), this->pending_attackers_.end(), perm_id);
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
		if (chosen_atk < 0)
			return;
		this->clear_primary_confirm();
		this->pending_blocks_.erase(std::remove_if(this->pending_blocks_.begin(),
												   this->pending_blocks_.end(),
												   [perm_id](const rules::BlockAssignment& b)
												   { return b.blocker_id == perm_id; }),
									this->pending_blocks_.end());
		this->pending_blocks_.push_back(rules::BlockAssignment{perm_id, chosen_atk});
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
								 ? "Bottom " + to_dec_str(p0.bottom_cards_needed) + " card(s)"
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
				this->show_toast("Mulligan #" + to_dec_str(p0.mulligans_taken));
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
					this->show_toast("Bottom " + to_dec_str(p0.bottom_cards_needed) + " more");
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
			this->open_inspector(item.card_id, item.source_permanent_id, {},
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
				const rules::Target tgt{rules::TargetKind::stack_item, item.stack_id};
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
				const rules::MatchState pre_state =
					this->puzzle_mode_ ? this->match_ : rules::MatchState{};
				if (rules::tap_land_for_mana(this->match_, this->catalog_, this->human_seat(),
											 chosen_id, *tap_color))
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
				const rules::MatchState pre_state =
					this->puzzle_mode_ ? this->match_ : rules::MatchState{};
				const TargetFlowResult res = this->target_flow_.select_additional_cost_sac(
					this->match_, this->catalog_, this->human_seat(), chosen_id);
				if (is_committed_target_flow_status(res.status))
				{
					this->record_puzzle_action_snapshot(pre_state);
				}
				this->apply_target_flow_result(res);
				return;
			}
			this->dispatch_target_choice(rules::Target{rules::TargetKind::permanent, chosen_id});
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
		if (const AbilityPickerModalData* ap = this->modals_.top_as<AbilityPickerModalData>())
		{
			if (const rules::Permanent* p = rules::find_permanent(this->match_, ap->perm_id))
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->open_inspector(p->card_id, ap->perm_id);
			}
		}
		break;
	case PagedListActionKind::row_selected:
		if (const AbilityPickerModalData* ap = this->modals_.top_as<AbilityPickerModalData>();
			ap != nullptr && action.item_index < ap->indices.size())
		{
			const int perm_id = ap->perm_id;
			const std::size_t ab_idx = ap->indices[action.item_index];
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

void DuelState::apply_graveyard_action(const PagedListAction& action)
{
	GraveyardModalData* gm = this->modals_.top_as<GraveyardModalData>();
	const bool modal_gy_target =
		this->target_flow_.graveyard_target_mode() && this->target_flow_.awaiting_target();
	const bool trigger_gy_target =
		!this->is_spectator_mode() && trigger_targets_graveyard(this->match_, this->human_seat());
	const bool targeting_gy = modal_gy_target || trigger_gy_target;
	switch (action.kind)
	{
	case PagedListActionKind::closed:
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
			const auto& zone = this->show_graveyard_exile_view() ? ps.exile : ps.graveyard;
			if (action.item_index < zone.size())
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->open_inspector(zone[zone.size() - 1u - action.item_index], -1, {},
									 seat == this->human_seat());
			}
		}
		break;
	case PagedListActionKind::row_selected:
		if (gm != nullptr)
		{
			const int seat = modal_tab_to_seat(gm->list.owner, this->human_seat());
			const auto& ps = this->match_.players[static_cast<std::size_t>(seat)];
			if (this->show_graveyard_exile_view())
			{
				if (action.item_index < ps.exile.size())
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->open_inspector(ps.exile[ps.exile.size() - 1u - action.item_index], -1, {},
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
						const rules::Target tgt{rules::TargetKind::graveyard_card,
												ps.graveyard_ids[card_idx]};
						const auto legal = this->target_flow_.legal_targets(
							this->match_, this->catalog_, this->human_seat());
						if (contains_target(legal, tgt))
						{
							this->modals_.close_kind(DuelModalKind::graveyard);
							this->dispatch_target_choice(tgt);
							return;
						}
					}
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->show_toast("Not a legal target");
					return;
				}
				if (!this->is_spectator_mode() && seat == this->human_seat() &&
					rules::can_cast_flashback(this->match_, this->catalog_, this->human_seat(),
											  card_idx))
				{
					const rules::MatchState pre_state =
						this->puzzle_mode_ ? this->match_ : rules::MatchState{};
					const TargetFlowResult res = this->target_flow_.begin_flashback_from_graveyard(
						this->match_, this->catalog_, this->human_seat(), card_idx);
					if (is_committed_target_flow_status(res.status))
					{
						this->record_puzzle_action_snapshot(pre_state);
					}
					this->apply_target_flow_result(res);
					return;
				}
				if (!this->is_spectator_mode() && seat == this->human_seat() &&
					this->try_cast_escape_from_graveyard(card_idx))
				{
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
	const bool modal_sup_target =
		this->target_flow_.support_target_mode() && this->target_flow_.awaiting_target();
	const bool trigger_sup_target =
		!this->is_spectator_mode() && trigger_targets_support(this->match_, this->human_seat());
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
						stack_summary = "x" + to_dec_str(crow.instance_ids.size()) + " | " +
										to_dec_str(crow.ready_count) + " rdy";
						if (crow.tapped_count > 0)
						{
							stack_summary += " | " + to_dec_str(crow.tapped_count) + " tap";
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
			if (action.item_index >= ids.size())
				return;
			const int perm_id = ids[action.item_index];
			if (targeting_sup && !this->is_spectator_mode())
			{
				const rules::Target tgt{rules::TargetKind::permanent, perm_id};
				const auto legal = this->target_flow_.legal_targets(this->match_, this->catalog_,
																	this->human_seat());
				if (contains_target(legal, tgt))
				{
					if (this->needs_self_target_confirm(tgt))
					{
						const bool already_armed = this->self_target_confirm_armed_ &&
												   this->self_target_confirm_timer_ > 0.0f &&
												   this->self_target_confirm_target_ == tgt;
						if (!already_armed)
						{
							this->self_target_confirm_armed_ = true;
							this->self_target_confirm_timer_ = primary_confirm_duration;
							this->self_target_confirm_debounce_timer_ =
								primary_confirm_debounce_duration;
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
			const rules::CardDef* def =
				perm != nullptr ? this->catalog_.find(perm->card_id) : nullptr;
			if (perm == nullptr || def == nullptr)
				return;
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

void DuelState::handle_modal_wheel(float wheel_delta)
{
	if (std::abs(wheel_delta) <= 0.001f)
	{
		return;
	}
	(void)DuelModalDispatch::dispatch_wheel(*this, wheel_delta);
}

void DuelState::handle_menu_tap(const labrador::Vector2F& pos)
{
	MenuModalData* menu = this->modals_.top_as<MenuModalData>();
	if (menu == nullptr)
		return;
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
				if (!this->exit_or_push_queued_ && !this->is_menu_restart_disabled())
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
		this->context()->push(
			std::make_unique<SettingsState>(this->session_, false, std::function<void()>{}, false));
		return;
	}
	if (contains(ml.buttons[2], pos))
	{
		if (this->is_menu_restart_disabled())
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}
		menu->confirm_action =
			this->puzzle_mode_ ? MenuConfirmAction::puzzle_reset : MenuConfirmAction::restart;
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
	if (this->is_review_replay_visible() && contains(this->review_replay_btn_rect(rl), pos))
	{
		this->open_saved_replay();
		return;
	}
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

bool DuelState::coach_hint_cache_dirty() noexcept
{
	if (!this->puzzle_mode_ && this->session_ && this->session_->save.casual_assist &&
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
			this->coach_hint_cache_key_ = key;
			return true;
		}
		return false;
	}
	this->coach_hint_cache_key_.valid = false;
	this->cached_coach_hint_.clear();
	return false;
}

void DuelState::record_coach_hint_cache()
{
	this->cached_coach_hint_ = this->view_cache_.coach_hint;
}

DuelViewBuildInput
DuelState::make_view_build_input(const labrador::RenderResources* resources, bool sync_wrapped_log,
								 bool compute_coach,
								 std::string_view precomputed_coach) const noexcept
{
	DuelViewBuildInput input;
	input.match = &this->match_;
	input.catalog = &this->catalog_;
	if (this->session_)
	{
		input.pack = &this->session_->pack;
		input.save = &this->session_->save;
		input.palette = &this->session_->palette;
		input.small_font = this->session_->small_font;
		input.reload_generation = this->session_->reload_generation();
	}
	input.target_flow = &this->target_flow_;
	input.modals = &this->modals_;
	input.puzzle = this->puzzle_mode_ ? &this->puzzle_ : nullptr;
	input.academy_preset = this->academy_preset_.has_value() ? &*this->academy_preset_ : nullptr;
	input.resources = resources;

	input.human_seat = this->human_seat();
	input.seat0_is_ai = this->seat_is_ai_[0];
	input.seat1_is_ai = this->seat_is_ai_[1];
	input.spectator_mode = this->is_spectator_mode();
	input.spectator_paused = this->spectator_paused_;
	input.spectator_speed = this->spectator_speed_;
	input.spectator_peek_hands = this->spectator_peek_hands_;
	input.active_ai_seat = this->active_ai_seat();
	input.puzzle_mode = this->puzzle_mode_;
	input.tutorial_mode = this->tutorial_mode_;
	input.skirmish_mode = this->skirmish_mode_;

	input.puzzle_hint_count = this->puzzle_hints_.size();
	input.puzzle_hint_level = this->puzzle_hint_level_;
	input.show_puzzle_hint = this->show_puzzle_hint_;
	input.puzzle_undo_depth = this->puzzle_undo_stack_.size();

	input.selected_hand_index = this->selected_hand_index_;
	input.pending_attackers = this->pending_attackers_;
	input.pending_blocks = this->pending_blocks_;
	input.pending_blocker_order = this->pending_blocker_order_;
	input.selected_blocker_id = this->selected_blocker_id_;
	input.selected_attacker_stack_card_id = this->selected_attacker_stack_card_id_;

	switch (this->drag_kind_)
	{
	case DragKind::none:
		input.drag_kind = DuelViewDragKind::none;
		break;
	case DragKind::hand_card:
		input.drag_kind = DuelViewDragKind::hand_card;
		break;
	case DragKind::attacker:
		input.drag_kind = DuelViewDragKind::attacker;
		break;
	case DragKind::blocker:
		input.drag_kind = DuelViewDragKind::blocker;
		break;
	}
	input.drag_hand_index = this->drag_hand_index_;
	input.drag_perm_id = this->drag_perm_id_;
	input.drag_hover_attacker_id = this->drag_hover_attacker_id_;
	input.drag_hover_target = this->drag_hover_target_;

	input.zone_viewer_show_exile = this->zone_viewer_is_exile();
	input.ability_picker_perm_id = this->ability_picker_perm_id();
	input.ability_picker_count = this->ability_picker_count();
	input.inspector_allow_foil = this->inspector_allow_foil_;
	input.primary_confirm_active = this->primary_confirm_active();
	input.toast_active = this->toast_timer_ > 0.0f;
	input.toast_text =
		input.toast_active ? std::string_view(this->toast_text_) : std::string_view{};

	input.view_height = this->view_height_;
	input.safe_top = this->safe_top_;
	input.safe_bottom = this->safe_bottom_;
	input.left_handed = this->left_handed_;
	input.camera_scale = this->camera_.scale;
	input.large_text = large_text_mode();
	input.colorblind = colorblind_mode();
	input.high_contrast = high_contrast_mode();

	input.compute_coach_hint = compute_coach;
	input.precomputed_coach_hint = precomputed_coach;
	input.sync_wrapped_log = sync_wrapped_log;
	return input;
}

std::uint64_t DuelState::compute_view_cache_hash() const noexcept
{
	return compute_duel_view_cache_hash(this->make_view_build_input(nullptr, false, false, {}));
}

void DuelState::refresh_view_cache()
{
	if (!this->session_ || !this->session_->app)
	{
		return;
	}
	const std::uint64_t next_hash = this->compute_view_cache_hash();
	if (this->view_cache_.valid && !this->view_cache_dirty_ &&
		this->view_cache_.state_hash == next_hash)
	{
		return;
	}

	const labrador::RenderResources* resources = this->session_->app->render_resources();
	if (resources != nullptr)
	{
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
			const std::string& line =
				(outcome > 0) ? this->npc_.victory_line
							  : ((outcome < 0) ? this->npc_.defeat_line : std::string{});
			this->result_quote_large_text_ = large_text_mode();
			this->result_quote_camera_scale_ = this->camera_.scale;
			this->result_wrapped_quote_ =
				line.empty()
					? std::string{}
					: wrap_ui_text(*resources, route_accessible_font(this->session_->small_font),
								   line, 218.0f, this->camera_.scale);
		}
	}

	this->sync_pending_blocker_order();
	const bool recompute_coach = this->coach_hint_cache_dirty();
	const DuelViewBuildInput input =
		this->make_view_build_input(resources, true, recompute_coach, this->cached_coach_hint_);
	build_duel_view_cache(input, this->view_cache_);
	if (recompute_coach)
	{
		this->record_coach_hint_cache();
	}
	this->view_cache_.state_hash = next_hash;
	this->view_cache_dirty_ = false;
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
	if (this->tell_cooldown_timer_ > 0.0f)
	{
		this->tell_cooldown_timer_ = std::max(0.0f, this->tell_cooldown_timer_ - dt);
	}
	if (this->active_tell_timer_ > 0.0f)
	{
		this->active_tell_timer_ = std::max(0.0f, this->active_tell_timer_ - dt);
		if (this->active_tell_timer_ <= 0.0f)
		{
			this->active_tell_text_.clear();
		}
	}
	const bool hitstop_active = !this->session_->save.reduce_motion &&
								this->session_->save.ai_speed != world::AiSpeed::fast &&
								this->vfx_.tick_hitstop(dt);
	if (this->session_->save.reduce_motion)
	{
		this->player_life_flash_ = 0.0f;
		this->opp_life_flash_ = 0.0f;
		this->perm_flashes_.clear();
		this->perm_pop_ins_.clear();
		this->trigger_pulses_.clear();
	}
	else if (!hitstop_active)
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

	if (AbilityPickerModalData* ap = this->modals_.ability_picker())
	{
		const auto ab_list = this->activatable_abilities(ap->perm_id);
		if (rules::match_over(this->match_) || ab_list.empty())
		{
			this->close_ability_picker();
		}
		else
		{
			ap->indices = ab_list;
		}
	}

	this->modals_.sync_choice_overlay(this->active_choice_overlay());

	const labrador::Keyboard& keyboard = *this->session_->app->keyboard();
	const PointerSnapshot ptr =
		this->pointer_.update(dt, *this->session_->app->mouse(), *this->session_->app->touch(),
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
	if (keyboard.pressed(labrador::Key::c) && !this->is_spectator_mode() &&
		this->match_.phase != rules::Phase::mulligan && this->can_toggle_utility_modal() &&
		!rules::match_over(this->match_))
	{
		this->cycle_auto_pass_mode();
	}
	if (keyboard.pressed(labrador::Key::z) && this->puzzle_mode_ && this->modals_.empty() &&
		!rules::match_over(this->match_))
	{
		(void)this->pop_puzzle_undo_snapshot();
		suppress_nav_action(UiNavAction::alt_x);
	}
	if (keyboard.pressed(labrador::Key::r) && this->modals_.top_kind() == DuelModalKind::inspector)
	{
		this->inspector_show_reminders_ = !this->inspector_show_reminders_;
		this->clamp_inspector_scroll();
		this->session_->audio.play_sfx(SfxId::ui_tap);
	}
	if ((keyboard.pressed(labrador::Key::tab) || keyboard.pressed(labrador::Key::x)) &&
		this->modals_.top_kind() == DuelModalKind::inspector)
	{
		this->toggle_inspector_face();
	}
	if (keyboard.pressed(labrador::Key::escape) &&
		(this->loyalty_picker_perm_id_ >= 0 || this->adv_exile_picker_open_ ||
		 this->pending_loyalty_perm_id_ >= 0 || this->pending_alt_target_active_ ||
		 this->pending_adv_exile_target_active_ || this->pending_escape_target_active_))
	{
		this->loyalty_picker_perm_id_ = -1;
		this->adv_exile_picker_open_ = false;
		this->pending_loyalty_perm_id_ = -1;
		this->pending_alt_target_active_ = false;
		this->pending_adv_exile_target_active_ = false;
		this->pending_escape_target_active_ = false;
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->mark_view_cache_dirty();
		suppress_nav_action(UiNavAction::cancel);
	}
	if (keyboard.pressed(labrador::Key::i))
	{
		(void)this->inspect_focused_target();
	}
	if (keyboard.pressed(labrador::Key::p) && this->modals_.empty() &&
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
		else if (keyboard.pressed(labrador::Key::l) && this->match_.phase != rules::Phase::mulligan)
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
		else if (keyboard.pressed(labrador::Key::g) && this->match_.phase != rules::Phase::mulligan)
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
		this->primary_confirm_debounce_timer_ =
			std::max(0.0f, this->primary_confirm_debounce_timer_ - dt);
		if (this->primary_confirm_timer_ <= 0.0f || !this->primary_confirm_active())
		{
			this->clear_primary_confirm();
			this->mark_view_cache_dirty();
		}
	}
	if (this->self_target_confirm_armed_)
	{
		this->self_target_confirm_timer_ = std::max(0.0f, this->self_target_confirm_timer_ - dt);
		this->self_target_confirm_debounce_timer_ =
			std::max(0.0f, this->self_target_confirm_debounce_timer_ - dt);
		if (this->self_target_confirm_timer_ <= 0.0f ||
			(!this->target_flow_.awaiting_target() && !this->has_active_v5_targeting()))
		{
			this->clear_self_target_confirm();
		}
	}

	if (this->sync_forced_prompt_cursor())
	{
		suppress_nav_action(UiNavAction::confirm);
	}
	const bool nav_moved =
		effective_ui.any_nav_input &&
		(effective_ui.is_pressed(UiNavAction::left) ||
		 effective_ui.is_pressed(UiNavAction::right) || effective_ui.is_pressed(UiNavAction::up) ||
		 effective_ui.is_pressed(UiNavAction::down) ||
		 effective_ui.is_pressed(UiNavAction::tab_prev) ||
		 effective_ui.is_pressed(UiNavAction::tab_next) ||
		 effective_ui.is_pressed(UiNavAction::back) ||
		 effective_ui.is_pressed(UiNavAction::confirm));
	const bool nav_handled = this->handle_ui_nav(effective_ui);
	if (this->exit_or_push_queued_)
	{
		return;
	}

	// Forward mouse wheel to any active PagedListModal.
	if (!nav_handled && !this->modals_.empty())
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
		top_modal == DuelModalKind::none && active_choice != ChoiceOverlayKind::none &&
		!this->modals_.peek_active() && ptr.long_pressed)
	{
		const labrador::RectangleF peek_btn = choice_peek_btn_rect(
			active_choice, this->view_height_, this->safe_top_, this->safe_bottom_);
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
			const float frame_y =
				76.0f + std::floor(std::max(0.0f, this->view_height_ - logical_height) * 0.5f);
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
			else if (insp != nullptr)
			{
				const rules::CardDef* raw_def = this->catalog_.find(insp->card_id);
				const bool has_back = raw_def != nullptr &&
									  raw_def->multi_face_kind != rules::MultiFaceKind::none &&
									  raw_def->back_face.has_value();
				const labrador::RectangleF flip_btn(16.0f, frame_y - 24.0f, 68.0f, 20.0f);
				if (has_back && contains(flip_btn, tap_pos))
				{
					this->toggle_inspector_face();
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
	else if (top_modal == DuelModalKind::menu)
	{
		if (tap_rel)
			(void)DuelModalDispatch::dispatch_tap(*this, tap_pos);
	}
	else if (rules::match_over(this->match_))
	{
		if (tap_rel)
			this->handle_result_tap(tap_pos);
	}
	else if (top_modal != DuelModalKind::none)
	{
		if (tap_rel)
			(void)DuelModalDispatch::dispatch_tap(*this, tap_pos);
	}
	else if (active_choice == ChoiceOverlayKind::scry)
	{
		if (tap_rel)
			this->handle_scry_tap(tap_pos);
	}
	else if (active_choice == ChoiceOverlayKind::land_fetch)
	{
		if (tap_rel)
			this->handle_land_fetch_tap(tap_pos);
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
				if (const std::optional<std::size_t> hit =
						this->hit_test_hand_card(layout, tap_pos))
				{
					(void)this->execute_forced_discard(*hit);
				}
			}
		}
	}
	else if (active_choice == ChoiceOverlayKind::modal_choice)
	{
		if (tap_rel)
			this->handle_modal_picker_tap(tap_pos);
	}
	else if (active_choice == ChoiceOverlayKind::x_stepper)
	{
		if (tap_rel)
			this->handle_x_stepper_tap(tap_pos);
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
		if (tap_rel)
			this->handle_mulligan_tap(tap_pos);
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
			else if (contains(
						 duel_opp_sup_rect(layout, !this->view_cache_.modifier_short_tag.empty()),
						 tap_pos))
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
			if (ptr.dragging)
				this->handle_drag_move(ptr);
			if (ptr.drag_released)
				this->handle_drag_released(ptr);
			else if (!ptr.held)
				this->clear_drag();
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
				this->match_.players[this->human_seat_idx()].hand.size() >
					*this->selected_hand_index_ &&
				this->catalog_.find(this->match_.players[this->human_seat_idx()]
										.hand[*this->selected_hand_index_]) != nullptr &&
				this->catalog_
					.find(this->match_.players[this->human_seat_idx()]
							  .hand[*this->selected_hand_index_])
					->cycling_cost.has_value();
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
			else if (contains(
						 duel_opp_sup_rect(layout, !this->view_cache_.modifier_short_tag.empty()),
						 tap_pos))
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
			else if (this->handle_loyalty_overlay_tap(tap_pos) ||
					 this->handle_adv_exile_overlay_tap(tap_pos) ||
					 this->handle_loyalty_target_tap(tap_pos))
			{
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
			else if (this->handle_alt_cast_tap(tap_pos) ||
					 this->handle_ally_chip_tap(tap_pos))
			{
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
		(!this->modals_.empty() || this->active_choice_overlay() != ChoiceOverlayKind::none ||
		 rules::match_over(this->match_)))
	{
		this->show_puzzle_hint_ = false;
		this->mark_view_cache_dirty();
	}

	const bool modal_open = !this->modals_.empty() || this->target_flow_.awaits_modal_overlay();

	if (!hitstop_active)
	{
		this->vfx_.update(dt, this->session_->save.reduce_motion);
	}
	this->transition_.update(dt, this->session_->save.reduce_motion);
	if (modal_open || rules::match_over(this->match_) ||
		this->match_.phase == rules::Phase::mulligan)
	{
		this->clear_drag();
	}

	// Time-sliced AI stepping using AiThinkJob (supports AI-vs-AI Spectator mode via
	// seat_is_ai_[2]).
	if (!hitstop_active && !modal_open && !rules::match_over(this->match_))
	{
		const int ai_seat = this->active_ai_seat();
		const bool spectator = this->is_spectator_mode();
		const bool spec_can_step =
			!spectator || !this->spectator_paused_ || this->spectator_step_requested_;

		if (ai_seat >= 0)
		{
			if (spec_can_step)
			{
				const std::size_t ai_idx = static_cast<std::size_t>(ai_seat);
				const rules::AiDifficulty tier = this->seat_ai_tiers_[ai_idx];
				const rules::AiProfile& profile = this->seat_ai_profiles_[ai_idx];
				const float speed_div =
					spectator ? static_cast<float>(std::max(1, this->spectator_speed_)) : 1.0f;
				const float delay = this->current_ai_step_delay() / speed_div;
				this->ai_timer_ -= dt;
				const bool job_stale =
					!this->ai_think_job_.active || this->ai_think_job_.ai_player != ai_seat ||
					this->ai_think_job_.difficulty != tier ||
					this->ai_think_job_.profile != profile ||
					this->ai_think_job_.turn_number != this->match_.turn_number ||
					this->ai_think_job_.phase != this->match_.phase ||
					this->ai_think_job_.active_player != this->match_.active_player ||
					this->ai_think_job_.priority_player != this->match_.priority_player ||
					this->ai_think_job_.command_seq != this->match_.next_command_seq ||
					this->ai_think_job_.stack_size != this->match_.stack.size();
				if (job_stale)
				{
					rules::begin_ai_think(this->ai_think_job_, this->match_, ai_seat, tier,
										  &profile);
				}
				if (!this->ai_think_job_.ready)
				{
					(void)rules::step_ai_think(
						this->ai_think_job_, this->match_, this->catalog_,
						this->spectator_step_requested_ ? 16 : ai_sims_per_tick, &profile);
				}
				if ((this->spectator_step_requested_ || this->ai_timer_ <= 0.0f) &&
					this->ai_think_job_.ready)
				{
					const rules::AiTellKind tell_kind = this->ai_think_job_.best_decision.tell_kind;
					std::string summary;
					bool complete = false;
					if (rules::step_ai_budgeted(this->match_, this->catalog_, ai_seat,
												this->ai_think_job_, ai_sims_per_tick, &summary,
												tier, &complete, &profile))
					{
						if (this->spectator_step_requested_)
						{
							this->spectator_step_requested_ = false;
						}
						if (tell_kind != rules::AiTellKind::none && !this->puzzle_mode_ &&
							!spectator && this->tell_cooldown_timer_ <= 0.0f)
						{
							for (const world::AiTellLine& line : this->seat_ai_tells_[ai_idx])
							{
								if (line.trigger == tell_kind && !line.text.empty())
								{
									this->active_tell_text_ = line.text;
									this->active_tell_timer_ = 2.8f;
									this->tell_cooldown_timer_ = 6.0f;
									if (this->session_ != nullptr)
									{
										this->session_->announce_accessibility(
											this->npc_.name + ": " + line.text, false);
									}
									break;
								}
							}
						}
						if (!summary.empty() && summary != "AI waits")
						{
							this->show_toast(spectator
												 ? ("S" + to_dec_str(ai_seat) + ": " + summary)
												 : summary,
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
			if (!spectator && !this->target_flow_.is_busy(this->match_, this->human_seat()) &&
				!this->has_active_v5_targeting() &&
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

	if (this->match_.command_log.size() >= codec::k_max_command_log_items)
	{
		this->command_log_overflowed_ = true;
	}
	(void)this->sync_forced_prompt_cursor();
	this->update_adaptive_bgm_intensity();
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
	shaken_cam.translation = labrador::Vector2F(this->camera_.translation.x + shake.x,
												this->camera_.translation.y + shake.y);
	list.set_camera(shaken_cam);
	list.set_filter(labrador::TextureFilter::point);

	const float cam_scale = this->camera_.scale;
	const DuelViewCache& vc = this->view_cache_;
	const DuelLayoutRects& layout = vc.layout;
	list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_), pal.bg);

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
			const labrador::RectangleF mat_rect(2.0f, mat_top + 1.0f, logical_width - 4.0f,
												mat_h - 2.0f);
			list.draw_rect(mat_rect, vc.playmat_secondary.premultiplied(tint));
			draw_panel(list, mat_rect, vc.playmat_accent.premultiplied(0.45f),
					   vc.playmat_primary.premultiplied(tint * 0.6f), 1.0f);
			const float inner_pad = 6.0f;
			draw_outline_rect(list,
							  labrador::RectangleF(mat_rect.x + inner_pad, mat_rect.y + inner_pad,
												   mat_rect.width - inner_pad * 2.0f,
												   mat_rect.height - inner_pad * 2.0f),
							  vc.playmat_accent.premultiplied(0.22f), 1.0f);
		}
	}

	// === Opponent Top Bar ===
	const bool show_gy_modal = this->modals_.find<GraveyardModalData>() != nullptr;
	const int gy_owner =
		show_gy_modal ? modal_tab_to_seat(this->modals_.find<GraveyardModalData>()->list.owner,
										  this->human_seat())
					  : -1;
	const bool show_exile_view = show_gy_modal && this->show_graveyard_exile_view();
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
							  modal_tab_to_seat(this->modals_.find<SupportModalData>()->list.owner,
												this->human_seat()) == this->opp_seat(),
						  show_exile_view && gy_owner == this->opp_seat(),
						  vc.projected_opp_delta,
						  vc.projected_opp_life,
						  vc.projected_opp_lethal,
						  this->focus_pulse_,
						  reduce_motion,
						  vc.opp_emblem_count,
						  this->is_spectator_mode(),
						  static_cast<int>(vc.opp_allies.size()),
					  });

	// === Opponent & Player Creature Slots (single shared deferred text flush) ===
	for (const labrador::RectangleF& frame : vc.opp_slot_frames)
	{
		draw_panel(list, frame, pal.border.premultiplied(0.32f), pal.panel_alt.premultiplied(0.38f),
				   1.0f);
	}
	for (const labrador::RectangleF& frame : vc.plr_slot_frames)
	{
		draw_panel(list, frame, pal.border.premultiplied(0.32f), pal.panel_alt.premultiplied(0.38f),
				   1.0f);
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
			const rules::Permanent* perm =
				rules::find_permanent(this->match_, data.representative_perm_id);
			const rules::CardDef* def =
				perm != nullptr ? this->catalog_.find(perm->card_id) : nullptr;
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
			if (data.is_sac_candidate)
				hl = TileHighlight::danger;
			else if (data.is_primary_fight)
				hl = TileHighlight::selected;
			else if (data.is_target)
				hl = TileHighlight::target;
			else if (data.is_selected_blocker || data.is_selected_stack)
				hl = TileHighlight::selected;
			else if (data.is_attacking)
				hl = TileHighlight::attacking;
			else if (data.is_can_attack)
				hl = TileHighlight::playable;
			else if (data.is_blocking)
				hl = TileHighlight::blocking;

			const float pop_offset_y =
				reduce_motion
					? 0.0f
					: ((controller == this->human_seat() ? 1.0f : -1.0f) * std::round(pop * 6.0f));
			const labrador::Vector2F lunge =
				this->vfx_.lunge_offset(data.representative_perm_id, reduce_motion);
			labrador::Vector2F slam_off{};
			float slam_scale = 1.0f;
			const bool has_slam = this->vfx_.card_slam_offset_and_scale(
				data.representative_perm_id, reduce_motion, slam_off, slam_scale);
			labrador::RectangleF draw_rect(slot.rect.x + lunge.x + slam_off.x,
										   slot.rect.y + pop_offset_y + lunge.y + slam_off.y,
										   slot.rect.width, slot.rect.height);
			if (has_slam && std::fabs(slam_scale - 1.0f) > 0.01f)
			{
				const float nw = std::round(draw_rect.width * slam_scale);
				const float nh = std::round(draw_rect.height * slam_scale);
				draw_rect.x -= std::round((nw - draw_rect.width) * 0.5f);
				draw_rect.y -= std::round((nh - draw_rect.height) * 0.5f);
				draw_rect.width = nw;
				draw_rect.height = nh;
			}
			const float flash_alpha = reduce_motion ? 0.0f : std::max(hit_flash, pop * 0.42f);

			if (!reduce_motion && trig_pulse > 0.02f)
			{
				const float expand = 2.0f + std::round(trig_pulse * 2.0f);
				list.draw_rect(labrador::RectangleF(draw_rect.x - expand, draw_rect.y - expand,
													draw_rect.width + expand * 2.0f,
													draw_rect.height + expand * 2.0f),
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
			this->scratch_slot_overlays_.push_back(SlotOverlayEntry{&data, draw_rect});
		}

		draw_compact_creature_tiles_batched(
			list, resources, small_font, this->scratch_slot_batch_, pal, assets, &this->match_,
			&this->catalog_, this->focus_pulse_, reduce_motion, &this->scratch_deferred_text_);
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
							 this->match_.player_controls[this->human_seat_idx()].phase_stops,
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
				const float ww = std::max(
					22.0f,
					measure_ui_text(resources, small_font, data.ward_label, cam_scale).x + 6.0f);
				const labrador::RectangleF wbox(draw_rect.x + draw_rect.width - ww - 1.0f,
												std::max(ward_min_y, draw_rect.y - 9.0f), ww,
												10.0f);
				draw_ward_shield_badge(list, resources, small_font, wbox, data.ward_label, pal);
			}

			for (const CombatTradeBadge& tb : vc.trade_badges)
			{
				if (!contains_id(slot.instance_ids, tb.perm_id))
					continue;
				const float bw = std::min(
					draw_rect.width + 6.0f,
					std::max(30.0f,
							 measure_ui_text(resources, small_font, tb.label, cam_scale).x + 6.0f));
				const float badge_y =
					(controller == this->opp_seat())
						? (draw_rect.y + draw_rect.height - 1.0f)
						: std::min(layout.player_land_bar.y - 10.5f, draw_rect.y - 9.5f);
				const labrador::RectangleF bbox(
					std::floor(draw_rect.x + (draw_rect.width - bw) * 0.5f), badge_y, bw, 9.5f);
				draw_combat_trade_badge(list, resources, small_font, bbox, tb.self_dies,
										tb.opp_dies, tb.trample_damage, pal);
				if (tb.has_double_strike)
				{
					draw_double_strike_pill(list, resources, small_font, bbox, ward_min_y, pal);
				}
				break;
			}

			for (const DuelUnblockedFaceTag& ft : vc.face_tags)
			{
				if (!contains_id(slot.instance_ids, ft.perm_id))
					continue;
				if (ft.is_trample)
					break; // Trample overflow already shown by combat trade badge.
				const std::string flbl = "FACE " + to_dec_str(ft.damage);
				const float fw = std::min(
					draw_rect.width + 8.0f,
					std::max(30.0f,
							 measure_ui_text(resources, small_font, flbl, cam_scale).x + 6.0f));
				const float fy =
					(controller == this->human_seat())
						? std::max(layout.center_bar.y + layout.center_bar.height + 1.0f,
								   draw_rect.y - 10.0f)
						: std::min(layout.center_bar.y - 10.0f,
								   draw_rect.y + draw_rect.height - 1.0f);
				const labrador::RectangleF fbox(
					std::floor(draw_rect.x + (draw_rect.width - fw) * 0.5f), fy, fw, 9.5f);
				draw_panel(list, fbox,
						   (colorblind_mode() || high_contrast_mode()) ? labrador::Colour(8, 10, 14)
																	   : pal.danger,
						   pal.danger, 1.0f);
				draw_centered_text(list, resources, small_font, fbox, flbl,
								   contrasting_ink(pal.danger));
				break;
			}

			for (const DuelBlockerOrderBadge& ob : vc.blocker_order_badges)
			{
				if (!contains_id(slot.instance_ids, ob.perm_id))
					continue;
				const labrador::RectangleF obox(draw_rect.x + 2.0f, draw_rect.y + 2.0f, 18.0f,
												13.0f);
				draw_panel(list, obox, pal.bg, pal.accent, 1.0f);
				draw_centered_text(list, resources, small_font, obox,
								   "#" + to_dec_str(ob.order_rank),
								   contrasting_ink(pal.accent));
				break;
			}
		}
	};

	draw_slot_overlays(this->opp_seat(), 0u, plr_overlay_start);
	draw_slot_overlays(this->human_seat(), plr_overlay_start, this->scratch_slot_overlays_.size());

	// === Attack / Block Arrows ===
	for (const DuelArrowGroup& g : vc.arrow_groups)
	{
		const labrador::RectangleF& br =
			g.player_blocking ? vc.plr_slots[static_cast<std::size_t>(g.src_idx)].slot.rect
							  : vc.opp_slots[static_cast<std::size_t>(g.src_idx)].slot.rect;
		const labrador::RectangleF& ar =
			g.player_blocking ? vc.opp_slots[static_cast<std::size_t>(g.dst_idx)].slot.rect
							  : vc.plr_slots[static_cast<std::size_t>(g.dst_idx)].slot.rect;
		const labrador::Vector2F from(br.x + br.width * 0.5f,
									  g.player_blocking ? br.y : (br.y + br.height));
		const labrador::Vector2F to(ar.x + ar.width * 0.5f,
									g.player_blocking ? (ar.y + ar.height) : ar.y);
		const labrador::Colour col = g.player_blocking ? pal.mana_colors[1] : pal.danger;
		draw_pixel_arrow(list, from, to, col, 2.5f);
		if (g.count > 1)
		{
			const std::string mult = "x" + to_dec_str(g.count);
			const float mw =
				std::max(16.0f, measure_ui_text(resources, small_font, mult, cam_scale).x + 6.0f);
			const labrador::RectangleF pill(std::floor((from.x + to.x - mw) * 0.5f),
											std::floor((from.y + to.y - 10.0f) * 0.5f), mw, 10.0f);
			if (colorblind_mode())
				draw_panel(list, pill, labrador::Colour(8, 10, 14), col, 1.0f);
			else
				list.draw_rect(pill, col);
			draw_centered_text(list, resources, small_font, pill, mult, contrasting_ink(col));
		}
	}

	// === Live Stack & Attachment Link Arrows ===
	for (const DuelLiveLinkArrow& lk : vc.live_links)
	{
		const float alpha = lk.is_stack ? (lk.is_top_stack ? (lk.is_secondary ? 0.65f : 0.80f)
														   : (lk.is_secondary ? 0.32f : 0.42f))
										: 0.58f;
		const labrador::Colour base_col =
			lk.is_stack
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
	draw_duel_player_bar(
		list, resources, mono_font, small_font, layout, pal,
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
				const labrador::RectangleF chip(x, layout.banner_strip.y + 2.0f, chips.chip_w,
												layout.banner_strip.height - 4.0f);
				const labrador::Colour accent =
					hdef != nullptr ? card_accent_colour(*hdef, pal) : pal.border;
				draw_panel(list, chip, accent, pal.bg, 1.0f);
				draw_centered_text(list, resources, small_font, chip,
								   truncate_text(resources, small_font,
												 hdef != nullptr ? hdef->name : p1.hand[i],
												 chip.width - 4.0f, cam_scale),
								   pal.text);
				x += chips.chip_w + chips.chip_gap;
			}
			if (chips.has_overflow)
			{
				const labrador::RectangleF ov_chip(x, layout.banner_strip.y + 2.0f, chips.chip_w,
												   layout.banner_strip.height - 4.0f);
				draw_panel(list, ov_chip, pal.accent, pal.panel_alt, 1.0f);
				draw_centered_text(list, resources, small_font, ov_chip,
								   "+" + to_dec_str(chips.overflow_count), pal.accent);
			}
		}
		else
		{
			draw_centered_text(list, resources, small_font, layout.banner_strip, "Empty hand",
							   pal.text_muted);
		}
	}
	else
	{
		draw_duel_banner_strip(
			list, resources, small_font, layout, pal,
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

	// === Focus-Spread / Anti-Crowding Hand Fan (hidden card backs in Spectator mode unless PEEK
	// HANDS) ===
	if (this->is_spectator_mode() && !this->spectator_peek_hands_)
	{
		for (const DuelCachedHandItem& item : vc.hand_items)
		{
			draw_card_back(list, resources, item.rect, pal,
						   this->session_->save.equipped_card_back_id, assets);
		}
		if (!vc.hand_items.empty())
		{
			const labrador::RectangleF pill(
				std::floor((logical_width - 112.0f) * 0.5f),
				layout.hand_area.y + std::floor((layout.hand_area.height - 16.0f) * 0.5f), 112.0f,
				16.0f);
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
			if (def == nullptr)
				continue;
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
		draw_hand_card_tiles_batched(list, resources, small_font, this->scratch_hand_batch_, pal,
									 assets, this->focus_pulse_, reduce_motion, this->foil_tilt_);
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
		const MulliganOverlayLayout ml = compute_mulligan_overlay_layout(
			this->view_height_, this->safe_top_, this->safe_bottom_);
		list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
					   labrador::Colour::black.premultiplied(0.75f));
		draw_panel(list, ml.frame, pal.accent, pal.panel, 2.0f);
		const std::string hdr =
			!p0.mulligan_kept
				? "OPENING HAND"
				: (p0.bottom_cards_needed > 0
					   ? "BOTTOM " + to_dec_str(p0.bottom_cards_needed) + " CARD(S)"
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
			if (def == nullptr)
				continue;
			this->scratch_hand_batch_.push_back(HandCardTileItem{
				ml.card_rect(i, p0.hand.size()),
				def,
				can_bottom,
				false,
				(i < vc.mulligan_hand_foiled.size()) && vc.mulligan_hand_foiled[i],
				this->foil_tilt_,
			});
		}
		draw_hand_card_tiles_batched(list, resources, small_font, this->scratch_hand_batch_, pal,
									 assets, this->focus_pulse_, reduce_motion, this->foil_tilt_);

		if (!p0.mulligan_kept)
		{
			draw_button(list, resources, mono_font, ml.keep_btn, "KEEP", pal, true, false, true);
			draw_button(list, resources, mono_font, ml.redraw_btn,
						"MULL (" + to_dec_str(p0.mulligans_taken) + ")", pal);
		}

		if (this->tutorial_mode_)
		{
			const std::string hint =
				this->session_
					? tutorial_hint_for_pack(this->session_->pack, this->match_, this->catalog_,
											 false, false)
					: tutorial_hint_for_state(this->match_, this->catalog_, false, false);
			draw_panel(list, ml.hint_rect, pal.accent, pal.bg, 1.0f);
			draw_centered_text(
				list, resources, small_font, ml.hint_rect,
				truncate_text(resources, small_font, hint, ml.hint_rect.width - 10.0f, cam_scale),
				pal.accent);
		}

		draw_button(list, resources, small_font, layout.menu_btn_rect, "MENU", pal, true,
					this->modals_.has(DuelModalKind::menu));
	}

	// === Puzzle Hint Overlay (below choice overlays and modals) ===
	if (this->puzzle_mode_ && this->show_puzzle_hint_ && !this->puzzle_wrapped_hints_.empty() &&
		this->modals_.empty() && active_choice == ChoiceOverlayKind::none &&
		!rules::match_over(this->match_))
	{
		const std::size_t idx =
			std::clamp(this->puzzle_hint_level_ > 0 ? this->puzzle_hint_level_ - 1u : 0u,
					   std::size_t{0}, this->puzzle_wrapped_hints_.size() - 1u);
		const labrador::RectangleF& ho = layout.puzzle_hint_overlay;
		draw_panel(list, ho, pal.accent, pal.panel, 2.0f);
		const std::string hdr = (this->puzzle_wrapped_hints_.size() > 1u)
									? ("CLUE " + to_dec_str(idx + 1u) + "/" +
									   to_dec_str(this->puzzle_wrapped_hints_.size()))
									: std::string("PUZZLE HINT");
		draw_centered_text(list, resources, mono_font,
						   labrador::RectangleF(ho.x, ho.y + 6.0f, ho.width, 18.0f), hdr,
						   pal.accent);
		draw_clipped_text(
			list, list_small_font, this->puzzle_wrapped_hints_[idx],
			labrador::RectangleF(ho.x + 8.0f, ho.y + 26.0f, ho.width - 16.0f, ho.height - 46.0f),
			labrador::Vector2F(std::floor(ho.x + 10.0f), std::floor(ho.y + 28.0f)), pal.text);
		const char* hint_footer = (idx + 1u < this->puzzle_wrapped_hints_.size())
									  ? "Tap CLUE: next | tap box: close"
									  : "Tap hint to close";
		draw_centered_text(list, resources, small_font,
						   labrador::RectangleF(ho.x, ho.y + ho.height - 18.0f, ho.width, 14.0f),
						   hint_footer, pal.text_muted);
	}

	// === Forced Discard / Sacrifice Banners (below all modals) ===
	if (this->modals_.empty() && active_choice == ChoiceOverlayKind::none &&
		!rules::match_over(this->match_))
	{
		if (vc.human_needs_discard)
		{
			const int rem = this->match_.pending_discard()->remaining;
			const labrador::RectangleF banner(24.0f, layout.hand_area.y + 38.0f, 240.0f, 26.0f);
			draw_panel(list, banner, pal.danger, pal.bg, 1.5f);
			draw_centered_text(list, resources, mono_font, banner,
							   "DISCARD " + to_dec_str(rem) + " CARD(S) - TAP HAND",
							   pal.danger);
		}

		if (vc.human_needs_sac)
		{
			const int rem = this->match_.pending_sacrifice()->remaining;
			const labrador::RectangleF banner(18.0f, layout.hand_area.y + 38.0f, 252.0f, 26.0f);
			draw_panel(list, banner, pal.danger, pal.bg, 1.5f);
			draw_centered_text(list, resources, mono_font, banner,
							   "SACRIFICE " + to_dec_str(rem) + " - TAP BOARD", pal.danger);
		}
	}

	// === Scry Overlay with Board-Peek ===
	if (this->modals_.empty() && !rules::match_over(this->match_) &&
		active_choice == ChoiceOverlayKind::scry)
	{
		if (peek_active)
		{
			draw_choice_peek_banner(list, resources, mono_font, small_font, pal, layout,
									choice_peek_title(active_choice), cam_scale);
		}
		else
		{
			const ScryOverlayLayout sl = compute_scry_overlay_layout(
				this->view_height_, this->safe_top_, this->safe_bottom_);
			const auto& scry = *this->match_.pending_scry();
			const std::string& cid = scry.cards.front();
			list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
						   labrador::Colour::black.premultiplied(0.70f));
			draw_panel(list, sl.frame, pal.accent, pal.panel, 2.0f);
			draw_choice_header_with_peek(
				list, resources, mono_font, small_font, pal, sl.title_rect, sl.peek_btn,
				"SCRY (" + to_dec_str(scry.cards.size()) + " LEFT)", cam_scale);
			if (const rules::CardDef* def = this->catalog_.find(cid))
			{
				draw_panel(list, sl.art_box, card_accent_colour(*def, pal), pal.bg, 1.5f);
				assets->draw_card_art(list, resources, !def->art.empty() ? def->art : def->id,
									  labrador::RectangleF(sl.art_box.x + 2.0f, sl.art_box.y + 2.0f,
														   sl.art_box.width - 4.0f,
														   sl.art_box.height - 4.0f));
				draw_centered_text(list, resources, mono_font, sl.name_rect,
								   truncate_text(resources, scry_name_font, def->name,
												 sl.name_rect.width - 8.0f, cam_scale),
								   pal.text);
				const float scry_rules_h = std::max(0.0f, (sl.keep_btn.y - 4.0f) - sl.rules_pos.y);
				const labrador::RectangleF scry_rules_clip(sl.rules_pos.x, sl.rules_pos.y,
														   std::max(0.0f, sl.frame.width - 28.0f),
														   scry_rules_h);
				draw_clipped_text(list, list_small_font, vc.scry_wrapped_rules, scry_rules_clip,
								  sl.rules_pos, pal.text_muted);
			}
			draw_button(list, resources, mono_font, sl.keep_btn, "KEEP TOP", pal, true, false,
						true);
			draw_button(list, resources, mono_font, sl.bottom_btn, "BOTTOM", pal, true, false,
						false);
			draw_button(list, resources, small_font, layout.menu_btn_rect, "MENU", pal, true,
						this->modals_.has(DuelModalKind::menu));
		}
	}

	// === Land Fetch Overlay with Board-Peek ===
	if (this->modals_.empty() && !rules::match_over(this->match_) &&
		active_choice == ChoiceOverlayKind::land_fetch)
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
			draw_choice_header_with_peek(list, resources, mono_font, small_font, pal, fl.title_rect,
										 fl.peek_btn, "FETCH BASIC LAND", cam_scale);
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
			draw_button(list, resources, small_font, layout.menu_btn_rect, "MENU", pal, true,
						this->modals_.has(DuelModalKind::menu));
		}
	}

	// === Modal ("Choose One") Overlay with Board-Peek ===
	if (this->modals_.empty() && !rules::match_over(this->match_) &&
		active_choice == ChoiceOverlayKind::modal_choice)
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
			const ModalChoiceLayout ml = compute_modal_choice_layout(
				this->view_height_, this->safe_top_, this->safe_bottom_);
			list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
						   labrador::Colour::black.premultiplied(0.76f));
			draw_panel(list, ml.frame, pal.accent, pal.panel, 2.0f);
			draw_choice_header_with_peek(list, resources, mono_font, small_font, pal, ml.title_rect,
										 ml.peek_btn, "CHOOSE ONE", cam_scale);
			draw_centered_text(list, resources, small_font, ml.subtitle_rect,
							   truncate_text(resources, small_font, def->name, 224.0f, cam_scale),
							   pal.text_muted);

			const int count = static_cast<int>(def->modal_options.size());
			for (int i = 0; i < count; ++i)
			{
				const auto& opt = def->modal_options[static_cast<std::size_t>(i)];
				const bool has_legal = (static_cast<std::size_t>(i) < vc.modal_option_legal.size())
										   ? vc.modal_option_legal[static_cast<std::size_t>(i)]
										   : true;
				const labrador::RectangleF btn = ml.option_rect(i, count);
				draw_button(
					list, resources, small_font, btn,
					truncate_text(resources, small_font, opt.label, btn.width - 14.0f, cam_scale),
					pal, has_legal, false, has_legal);
			}
			draw_button(list, resources, small_font, ml.cancel_btn, "CANCEL", pal);
		}
	}

	// === X-Cost Stepper Overlay with Board-Peek ===
	if (this->modals_.empty() && !rules::match_over(this->match_) &&
		active_choice == ChoiceOverlayKind::x_stepper)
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
			list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
						   labrador::Colour::black.premultiplied(0.72f));
			draw_panel(list, xl.frame, pal.accent, pal.panel, 2.0f);
			draw_choice_header_with_peek(list, resources, mono_font, small_font, pal, xl.title_rect,
										 xl.peek_btn, "CHOOSE X", cam_scale);
			draw_centered_text(list, resources, small_font, xl.subtitle_rect,
							   truncate_text(resources, small_font, def->name, 220.0f, cam_scale),
							   pal.text_muted);

			draw_button(list, resources, mono_font, xl.minus_btn, "-", pal, pc.chosen_x > 0);
			draw_panel(list, xl.value_box, pal.accent, pal.bg, 1.5f);
			draw_centered_text(list, resources, title_font, xl.value_box,
							   to_dec_str(pc.chosen_x), pal.accent);
			draw_button(list, resources, mono_font, xl.plus_btn, "+", pal, pc.chosen_x < pc.max_x);
			draw_button(list, resources, small_font, xl.max_btn, "MAX", pal,
						pc.chosen_x < pc.max_x);
			draw_centered_text(list, resources, small_font, xl.cost_rect, vc.x_cost_line,
							   pal.text_muted);
			draw_button(list, resources, small_font, xl.cast_btn,
						"CAST X=" + to_dec_str(pc.chosen_x), pal, true, false, true);
			draw_button(list, resources, small_font, xl.cancel_btn, "CANCEL", pal);
		}
	}

	// === Shared Utility Modal Overlays (unified descriptor table) ===
	DuelModalDispatch::dispatch_draw_utility(*this, list, resources, title_font, mono_font,
											 small_font, list_small_font, pal, cam_scale);

	// === Duel Menu & Confirmation Modal ===
	if (const MenuModalData* menu = this->modals_.find<MenuModalData>())
	{
		const MenuOverlayLayout ml =
			compute_menu_overlay_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
		const MenuConfirmLayout cl =
			compute_menu_confirm_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
		list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
					   labrador::Colour::black.premultiplied(0.72f));
		if (menu->confirm_action != MenuConfirmAction::puzzle_reset)
		{
			draw_panel(list, ml.frame, pal.accent, pal.panel, 2.0f);
			draw_centered_text(list, resources, title_font, ml.title_rect, "DUEL MENU", pal.accent);
			draw_button(list, resources, mono_font, ml.buttons[0], "RESUME", pal, true, false,
						true);
			draw_button(list, resources, small_font, ml.buttons[1], "AUDIO / SETTINGS", pal);
			draw_button(list, resources, mono_font, ml.buttons[2],
						this->puzzle_mode_ ? "RESET" : "RESTART", pal,
						!this->is_menu_restart_disabled());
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
			if (is_puzzle_reset)
				confirm_msg = "Reset this puzzle to its starting board?";
			else if (is_restart)
				confirm_msg = "Restart this duel from opening hands?";
			else if (is_limited)
				confirm_msg = "Counts as a loss in your active Limited run!";
			else if (is_cup)
				confirm_msg = "Eliminates you from your active Cup bracket!";
			else if (this->tutorial_mode_ || this->puzzle_mode_)
				confirm_msg = "End this duel as a loss?";
			else
				confirm_msg = "Forfeit this duel and record a loss?";

			list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
						   labrador::Colour::black.premultiplied(0.55f));
			draw_panel(list, cl.frame, pal.danger, pal.panel, 2.0f);
			draw_centered_text(list, resources, mono_font, cl.title_rect,
							   is_puzzle_reset ? "RESET PUZZLE?"
											   : (is_restart ? "RESTART DUEL?" : "CONCEDE DUEL?"),
							   pal.danger);
			const std::string wrapped_msg = wrap_ui_text(resources, list_small_font, confirm_msg,
														 cl.frame.width - 24.0f, cam_scale);
			draw_clipped_text(list, list_small_font, wrapped_msg, cl.body_clip,
							  labrador::Vector2F(std::floor(cl.body_clip.x + 2.0f),
												 std::floor(cl.body_clip.y + 2.0f)),
							  pal.text);
			draw_button(list, resources, mono_font, cl.yes_btn,
						is_puzzle_reset ? "RESET" : (is_restart ? "RESTART" : "CONCEDE"), pal);
			draw_outline_rect(list, cl.yes_btn, pal.danger, 1.0f);
			draw_button(list, resources, mono_font, cl.cancel_btn, "CANCEL", pal, true, false,
						true);
		}
	}

	// === Match Result Overlay ===
	if (rules::match_over(this->match_))
	{
		const ResultOverlayLayout rl =
			compute_result_overlay_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
		const float res_y = rl.frame.y;
		list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
					   labrador::Colour::black.premultiplied(0.78f));
		draw_panel(list, rl.frame, pal.accent, pal.panel, 2.5f);
		const bool won =
			this->match_.winner.has_value() && *this->match_.winner == this->human_seat();
		const std::string heading =
			this->match_.is_draw
				? "DRAW"
				: (this->is_spectator_mode() ? (won ? "SEAT 0 WINS" : "SEAT 1 WINS")
											 : (won ? "VICTORY!" : "DEFEAT"));
		draw_centered_text(list, resources, title_font, rl.title_rect, heading,
						   (this->is_spectator_mode() || this->match_.is_draw)
							   ? pal.accent
							   : (won ? pal.success : pal.danger));
		draw_centered_text(
			list, resources, small_font, rl.subtitle_rect,
			(this->rematch_mode_ ? "REMATCH * vs " : "vs ") + this->npc_.name +
				(this->skirmish_mode_ ? ("  Seed " + format_seed_hex(this->seed_)) : std::string{}),
			pal.text_muted);

		if (!this->result_wrapped_quote_.empty())
		{
			draw_panel(list, rl.quote_box, pal.border, pal.panel_alt, 1.0f);
			draw_clipped_text(list, list_small_font, this->result_wrapped_quote_,
							  labrador::RectangleF(rl.quote_box.x + 2.0f, rl.quote_box.y + 2.0f,
												   rl.quote_box.width - 4.0f,
												   rl.quote_box.height - 4.0f),
							  labrador::Vector2F(std::floor(rl.quote_box.x + 6.0f),
												 std::floor(rl.quote_box.y + 6.0f)),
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
				if (ids.size() > 1u)
					ach_line += " (+" + to_dec_str(ids.size() - 1u) + ")";
				draw_centered_text(
					list, resources, small_font, labrador::RectangleF(20.0f, row_y, 248.0f, 16.0f),
					truncate_text(resources, small_font, ach_line, 236.0f, cam_scale), pal.success);
				row_y += step_y;
			}
			if (this->last_progression_.bounties.completed_count > 0)
			{
				const int bc = this->last_progression_.bounties.completed_count;
				const int br = this->last_progression_.bounties.total_reward_currency;
				const std::string bounty_line =
					(bc > 1) ? ("Bounties (" + to_dec_str(bc) + "): +" + to_dec_str(br) +
								" - claim at Board")
							 : ("Bounty: +" + to_dec_str(br) + " - claim at Board");
				draw_centered_text(
					list, resources, small_font, labrador::RectangleF(20.0f, row_y, 248.0f, 16.0f),
					truncate_text(resources, small_font, bounty_line, 236.0f, cam_scale),
					pal.accent);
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
				draw_centered_text(
					list, resources, mono_font,
					labrador::RectangleF(20.0f, res_y + 124.0f, 248.0f, 22.0f),
					this->last_reward_.currency_earned > 0
						? ("+" + to_dec_str(this->last_reward_.currency_earned) + " " +
						   this->session_->pack.currency_name)
						: std::string(this->puzzle_.goal == rules::PuzzleGoal::survive
										  ? "Survived!"
										  : "Already solved!"),
					pal.success);
				if (this->puzzle_.par_actions > 0)
				{
					const bool met_par = (this->puzzle_action_count_ <= this->puzzle_.par_actions);
					draw_centered_text(list, resources, small_font,
									   labrador::RectangleF(20.0f, res_y + 146.0f, 248.0f, 16.0f),
									   "Steps: " + to_dec_str(this->puzzle_action_count_) +
										   " / Par " + to_dec_str(this->puzzle_.par_actions) +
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
								   "+" + to_dec_str(this->last_reward_.currency_earned) + " " +
									   this->session_->pack.currency_name,
								   pal.accent);
				float rel_y = 142.0f;
				if (this->last_reward_.new_badge_name.has_value())
				{
					draw_centered_text(list, resources, small_font,
									   labrador::RectangleF(20.0f, res_y + rel_y, 248.0f, 16.0f),
									   truncate_text(resources, small_font,
													 "Badge: " + *this->last_reward_.new_badge_name,
													 236.0f, cam_scale),
									   pal.success);
					rel_y += 17.0f;
				}
				if (!this->result_bonus_pack_name_.empty())
				{
					draw_centered_text(list, resources, small_font,
									   labrador::RectangleF(20.0f, res_y + rel_y, 248.0f, 16.0f),
									   truncate_text(resources, small_font,
													 "Bonus Pack: " + this->result_bonus_pack_name_,
													 236.0f, cam_scale),
									   pal.accent);
					rel_y += 17.0f;
				}
				draw_progression_lines(rel_y, 17.0f);
			}
		}
		else
		{
			const std::string pz_lose_line =
				(this->puzzle_.goal == rules::PuzzleGoal::survive)
					? (this->match_conceded_
						   ? std::string("Conceded. Retry!")
						   : ("Defeated before turn " + to_dec_str(this->puzzle_.turn_limit) +
							  " ended!"))
					: (this->match_conceded_
						   ? std::string("Conceded. Retry!")
						   : ((this->match_.turn_number > this->puzzle_.turn_limit)
								  ? ((this->match_.players[this->opp_seat_idx()].life > 0)
										 ? ("Turn limit! Opp had " +
											to_dec_str(
												this->match_.players[this->opp_seat_idx()].life) +
											" life left")
										 : std::string("Turn limit reached. Retry!"))
								  : (this->match_.is_draw
										 ? ("Draw! Opp had " +
											to_dec_str(
												this->match_.players[this->opp_seat_idx()].life) +
											" life left")
										 : ((this->match_.players[this->human_seat_idx()]
												 .library.empty() &&
											 this->match_.players[this->human_seat_idx()].life > 0)
												? std::string("Decked out! Try a faster line")
												: ("Defeated! Opp had " +
												   to_dec_str(
													   this->match_.players[this->opp_seat_idx()]
														   .life) +
												   " life left")))));
			const bool show_defeat_coins = !this->puzzle_mode_ && !this->tutorial_mode_ &&
										   this->last_reward_.currency_earned > 0;
			const float lose_sub_y = this->skirmish_mode_ ? (show_defeat_coins ? 120.0f : 126.0f)
														  : (show_defeat_coins ? 122.0f : 130.0f);
			const float lose_sub_h = this->skirmish_mode_ ? (show_defeat_coins ? 14.0f : 18.0f)
														  : (show_defeat_coins ? 16.0f : 22.0f);
			draw_centered_text(list, resources, small_font,
							   labrador::RectangleF(20.0f, res_y + lose_sub_y, 248.0f, lose_sub_h),
							   this->puzzle_mode_
								   ? pz_lose_line
								   : (this->match_.is_draw ? "Even match! Rematch?"
														   : "Adjust your deck and try again!"),
							   pal.text_muted);
			if (show_defeat_coins)
			{
				const float coin_y = this->skirmish_mode_ ? 135.0f : 140.0f;
				const float coin_h = this->skirmish_mode_ ? 15.0f : 18.0f;
				draw_centered_text(list, resources, mono_font,
								   labrador::RectangleF(20.0f, res_y + coin_y, 248.0f, coin_h),
								   "+" + to_dec_str(this->last_reward_.currency_earned) + " " +
									   this->session_->pack.currency_name,
								   pal.accent);
			}
			if (!this->tutorial_mode_)
			{
				if (this->skirmish_mode_)
				{
					draw_progression_lines(show_defeat_coins ? 150.0f : 148.0f,
										   show_defeat_coins ? 15.0f : 16.0f);
				}
				else
				{
					draw_progression_lines(show_defeat_coins ? 162.0f : 160.0f,
										   show_defeat_coins ? 17.0f : 18.0f);
				}
			}
		}

		const bool is_cup = (this->resume_kind_ == DuelResumeKind::tournament);
		const bool is_limited = (this->resume_kind_ == DuelResumeKind::limited);
		if (this->skirmish_mode_)
		{
			draw_button(list, resources, small_font, rl.retry_seed_btn, "RETRY SEED", pal, true,
						false, true);
			draw_button(list, resources, small_font, rl.new_seed_btn, "NEW SEED", pal, true, false,
						false);
			draw_button(list, resources, mono_font, rl.solo_exit_btn, "SKIRMISH", pal);
		}
		else
		{
			const bool has_next_puzzle = this->has_next_puzzle_result_action();
			if (has_next_puzzle)
			{
				draw_button(list, resources, mono_font, rl.next_puzzle_btn,
							this->academy_preset_.has_value() ? "NEXT LESSON" : "NEXT PUZZLE", pal,
							true, false, true);
			}
			if (!this->is_result_rematch_disabled())
			{
				draw_button(list, resources, mono_font, rl.rematch_btn,
							this->puzzle_mode_ ? "RETRY" : "REMATCH", pal, true, false,
							!has_next_puzzle);
			}
			const char* exit_lbl =
				this->puzzle_mode_
					? (this->academy_preset_.has_value() ? "ACADEMY" : "PUZZLES")
					: (this->tutorial_mode_
						   ? "TITLE"
						   : (this->launch_mode_ == DuelLaunchMode::what_if_branch
								  ? "REPLAY"
								  : (this->launch_mode_ == DuelLaunchMode::spire
										 ? "SPIRE"
										 : (is_cup ? "CUP BRACKET"
												   : (is_limited ? "LIMITED RUN" : "CLUB HALL")))));
			draw_button(list, resources, mono_font, this->result_exit_btn_rect(), exit_lbl, pal);
		}
		if (this->is_review_replay_visible())
		{
			draw_button(list, resources, small_font, this->review_replay_btn_rect(rl),
						"REVIEW REPLAY", pal, true, false, true);
		}
	}

	// === Opponent Honest Tell Pill (beside opp_portrait_rect; never touches banner_strip) ===
	if (this->active_tell_timer_ > 0.0f && !this->active_tell_text_.empty() &&
		!this->puzzle_mode_ && !this->is_spectator_mode())
	{
		const std::string tell_label =
			truncate_text(resources, small_font, this->active_tell_text_, 156.0f, cam_scale);
		const float tw = std::clamp(
			measure_ui_text(resources, small_font, tell_label, cam_scale).x + 10.0f, 36.0f, 168.0f);
		const float raw_x =
			layout.left_handed
				? (layout.opp_portrait_rect.x - tw - 4.0f)
				: (layout.opp_portrait_rect.x + layout.opp_portrait_rect.width + 4.0f);
		const labrador::RectangleF tell_rect(std::clamp(raw_x, 4.0f, logical_width - tw - 4.0f),
											 layout.opp_bar.y + layout.opp_bar.height + 1.0f, tw,
											 14.0f);
		draw_panel(list, tell_rect, pal.accent, pal.panel_alt, 1.0f);
		draw_centered_text(list, resources, small_font, tell_rect, tell_label, pal.text);
	}

	this->vfx_.draw(list, resources, small_font, mono_font, pal,
					this->session_->save.reduce_motion);

	// === Live Drag Previews ===
	if (this->drag_kind_ == DragKind::hand_card)
	{
		const bool over_hand = in_duel_hand_band(layout, this->drag_pos_.y);
		const bool above_hand = this->drag_pos_.y < layout.hand_area.y;
		const bool cast_zone_ok = vc.is_drag_targeting ? !over_hand : above_hand;
		const rules::CardDef* def = this->catalog_.find(this->drag_card_id_);
		const bool is_land_card = (def != nullptr && def->type == rules::CardType::land);
		const bool armed =
			cast_zone_ok && (!vc.is_drag_targeting || this->drag_hover_target_.has_value());
		const std::string drop_label =
			!cast_zone_ok ? (vc.is_drag_targeting
								 ? "DRAG TO TARGET"
								 : (is_land_card ? "DRAG ABOVE TO PLAY" : "DRAG ABOVE TO CAST"))
						  : (vc.is_drag_targeting
								 ? (this->drag_hover_target_.has_value() ? "RELEASE ON TARGET"
																		 : "AIM AT LEGAL TARGET")
								 : (is_land_card ? "RELEASE TO PLAY" : "RELEASE TO CAST"));
		draw_drag_drop_divider(list, resources, small_font, layout.hand_area.y, drop_label,
							   armed ? pal.accent : pal.border, pal.accent.premultiplied(0.08f),
							   layout.player_creature_y - 2.0f, cast_zone_ok, cam_scale);
		if (vc.is_drag_targeting && this->drag_hover_target_.has_value())
		{
			const rules::Target& ht = *this->drag_hover_target_;
			labrador::RectangleF ring_rect{};
			bool has_ring = false;
			if (ht.kind == rules::TargetKind::player)
			{
				ring_rect =
					(ht.id == this->opp_seat()) ? layout.opp_life_rect : layout.player_life_rect;
				has_ring = true;
			}
			else if (ht.kind == rules::TargetKind::permanent)
			{
				if (const rules::Permanent* tp = rules::find_permanent(this->match_, ht.id))
				{
					const auto& slots =
						(tp->controller == this->human_seat()) ? vc.plr_slots : vc.opp_slots;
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
		const labrador::RectangleF ghost_rect(std::floor(this->drag_pos_.x - gw * 0.5f),
											  std::floor(this->drag_pos_.y - gh * 0.5f), gw, gh);
		const bool ready_to_release = armed;
		const labrador::Colour ghost_border = ready_to_release ? pal.accent : pal.border;
		list.draw_rect(labrador::RectangleF(ghost_rect.x + 2.0f, ghost_rect.y + 4.0f, gw, gh),
					   labrador::Colour::black.premultiplied(0.38f));
		draw_panel(list, ghost_rect, ghost_border, pal.panel.premultiplied(0.94f), 2.0f);
		if (def != nullptr)
		{
			const labrador::Colour card_col = card_accent_colour(*def, pal);
			list.draw_rect(
				labrador::RectangleF(ghost_rect.x + 2.0f, ghost_rect.y + 2.0f, gw - 4.0f, 18.0f),
				card_col.premultiplied(0.85f));
			draw_centered_text(
				list, resources, small_font,
				labrador::RectangleF(ghost_rect.x + 2.0f, ghost_rect.y + 22.0f, gw - 4.0f, 16.0f),
				truncate_text(resources, small_font, def->name, gw - 6.0f, cam_scale), pal.text);
			const std::string tag =
				!cast_zone_ok ? "CANCEL"
							  : (vc.is_drag_targeting
									 ? (this->drag_hover_target_.has_value() ? "CAST" : "TARGET")
									 : (def->type == rules::CardType::land ? "PLAY" : "CAST"));
			const labrador::RectangleF pill(std::floor(ghost_rect.x + (gw - 40.0f) * 0.5f),
											ghost_rect.y - 13.0f, 40.0f, 11.0f);
			const labrador::Colour pill_bg =
				!cast_zone_ok ? pal.panel_alt : (ready_to_release ? pal.accent : pal.border);
			list.draw_rect(pill, pill_bg);
			draw_centered_text(list, resources, small_font, pill, tag, contrasting_ink(pill_bg));
		}
	}
	else if (this->drag_kind_ == DragKind::attacker)
	{
		const bool armed = (this->drag_pos_.y < layout.drag_attack_threshold_y);
		const labrador::Colour arrow_col = armed ? pal.danger : pal.text_muted;
		draw_drag_drop_divider(list, resources, small_font, layout.drag_attack_threshold_y,
							   armed ? "RELEASE TO ATTACK" : "DRAG ABOVE TO ATTACK", arrow_col,
							   pal.danger.premultiplied(0.09f), layout.opp_creature_y - 2.0f, armed,
							   cam_scale);
		draw_pixel_arrow(list, this->drag_origin_, this->drag_pos_, arrow_col, 2.5f);
		const labrador::RectangleF pill(std::floor(this->drag_pos_.x - 20.0f),
										std::floor(this->drag_pos_.y - 18.0f), 40.0f, 12.0f);
		list.draw_rect(pill, arrow_col);
		draw_centered_text(list, resources, small_font, pill, armed ? "ATK" : "HOLD",
						   contrasting_ink(arrow_col));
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
				const labrador::RectangleF& sr =
					vc.opp_slots[static_cast<std::size_t>(sidx)].slot.rect;
				end_pt = labrador::Vector2F(sr.x + sr.width * 0.5f, sr.y + sr.height);
				draw_panel(list,
						   labrador::RectangleF(sr.x - 2.0f, sr.y - 2.0f, sr.width + 4.0f,
												sr.height + 4.0f),
						   pal.accent, labrador::Colour::black.premultiplied(0.0f), 2.5f);
			}
		}
		draw_pixel_arrow(list, this->drag_origin_, end_pt,
						 valid_hover ? pal.accent : pal.mana_colors[1], 2.5f);
	}

	this->draw_v5_overlays(list, resources, mono_font, small_font, layout, pal);

	if (const InspectorModalData* insp = this->modals_.find<InspectorModalData>())
	{
		if (const rules::CardDef* raw_def = this->catalog_.find(insp->card_id))
		{
			const bool has_back = raw_def->multi_face_kind != rules::MultiFaceKind::none &&
								  raw_def->back_face.has_value();
			const rules::CardDef flipped_def =
				(has_back && this->inspector_show_back_face_)
					? rules::make_face_card_def(*raw_def, *raw_def->back_face)
					: *raw_def;
			const rules::CardDef* def = &flipped_def;
			const rules::Permanent* perm =
				(insp->perm_id >= 0) ? rules::find_permanent(this->match_, insp->perm_id) : nullptr;
			const bool insp_foiled = vc.inspector_foiled;
			draw_card_inspector_overlay(
				list, resources, title_font, mono_font, small_font, *def, perm, insp->wrapped_rules,
				insp->wrapped_flavor, pal, true,
				has_back ? "Tap/Esc | R rem | X flip" : "Tap/Esc close | R reminders", assets,
				insp->stack_summary, &this->match_, &this->catalog_, insp->attached_summary,
				this->view_height_, this->inspector_scroll_, this->inspector_show_reminders_,
				insp_foiled, this->focus_pulse_, this->session_->save.reduce_motion,
				this->foil_tilt_);
			if (has_back)
			{
				const float frame_y =
					76.0f + std::floor(std::max(0.0f, this->view_height_ - logical_height) * 0.5f);
				draw_button(list, resources, small_font,
							labrador::RectangleF(16.0f, frame_y - 24.0f, 68.0f, 20.0f),
							this->inspector_show_back_face_ ? "BACK -> FR" : "FRONT -> BK", pal,
							true, this->inspector_show_back_face_, true);
			}
			draw_button(list, resources, small_font, inspector_rem_btn_rect(this->view_height_),
						this->inspector_show_reminders_ ? "REM ON" : "REM OFF", pal, true,
						this->inspector_show_reminders_, this->inspector_show_reminders_);
			if (perm != nullptr && perm->controller == this->human_seat() &&
				!this->target_flow_.state().active && !this->human_needs_trigger_target())
			{
				const std::vector<std::size_t> ab_list =
					this->activatable_abilities(perm->instance_id);
				if (!ab_list.empty())
				{
					const float frame_y =
						76.0f +
						std::floor(std::max(0.0f, this->view_height_ - logical_height) * 0.5f);
					const labrador::RectangleF act_btn(24.0f, frame_y + 332.0f, 240.0f, 34.0f);
					const std::string btn_label =
						(ab_list.size() > 1u)
							? ("ABILITIES (" + to_dec_str(ab_list.size()) + ")")
							: ("ACTIVATE: " +
							   (def->activated_abilities[ab_list.front()].label.empty()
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

	this->transition_.draw(list, logical_width, this->view_height_,
						   this->session_->save.reduce_motion);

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
		out.push(ControlId::left_action, this->view_cache_.use_cycle_widths
											 ? layout.cycle_left_btn
											 : layout.left_action_btn);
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
			const auto elig =
				this->eligible_stack_attackers(this->selected_attacker_stack_card_id_);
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
	const std::vector<rules::Target> legal =
		targeting_player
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
		std::size_t n =
			this->compute_board_slots(this->human_seat(), layout.player_creature_y).size();
		if (targeting_player &&
			contains_target(legal, rules::Target{rules::TargetKind::player, this->human_seat()}))
			++n;
		return n;
	}
	case CursorZone::opp_board:
	{
		std::size_t n = this->compute_board_slots(this->opp_seat(), layout.opp_creature_y).size();
		if (targeting_player &&
			contains_target(legal, rules::Target{rules::TargetKind::player, this->opp_seat()}))
			++n;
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
	if (count == 0u)
		this->cursor_index_ = 0u;
	else if (this->cursor_index_ >= count)
		this->cursor_index_ = count - 1u;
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
			if (vc.hand_items.empty())
				return std::nullopt;
			return vc.hand_items[std::min(this->cursor_index_, vc.hand_items.size() - 1u)].rect;
		case CursorZone::lands:
			if (vc.plr_lands.empty())
				return std::nullopt;
			return vc.plr_lands[std::min(this->cursor_index_, vc.plr_lands.size() - 1u)].rect;
		case CursorZone::player_board:
		{
			const bool can_target_self = vc.is_targeting && vc.plr_is_legal_target;
			const std::size_t total = vc.plr_slots.size() + (can_target_self ? 1u : 0u);
			if (total == 0u)
				return std::nullopt;
			const std::size_t idx = std::min(this->cursor_index_, total - 1u);
			if (idx < vc.plr_slots.size())
				return vc.plr_slots[idx].slot.rect;
			return vc.layout.player_life_rect;
		}
		case CursorZone::opp_board:
		{
			const bool can_target_opp = vc.is_targeting && vc.opp_is_legal_target;
			const std::size_t total = vc.opp_slots.size() + (can_target_opp ? 1u : 0u);
			if (total == 0u)
				return std::nullopt;
			const std::size_t idx = std::min(this->cursor_index_, total - 1u);
			if (idx < vc.opp_slots.size())
				return vc.opp_slots[idx].slot.rect;
			return vc.layout.opp_life_rect;
		}
		case CursorZone::controls:
		{
			const ControlList controls = this->build_control_entries();
			if (controls.count == 0u)
				return std::nullopt;
			return controls.items[std::min(this->cursor_index_, controls.count - 1u)].rect;
		}
		}
		return std::nullopt;
	}

	const DuelLayoutRects layout = this->current_layout();
	const bool targeting_player = this->target_flow_.is_targeting(this->match_, this->human_seat());
	const std::vector<rules::Target> legal =
		targeting_player
			? this->target_flow_.legal_targets(this->match_, this->catalog_, this->human_seat())
			: std::vector<rules::Target>{};

	switch (this->cursor_zone_)
	{
	case CursorZone::hand:
	{
		const auto hand_layout = this->compute_hand_layout();
		if (hand_layout.empty())
			return std::nullopt;
		const std::size_t idx = std::min(this->cursor_index_, hand_layout.size() - 1u);
		return hand_layout[idx].rect;
	}
	case CursorZone::lands:
	{
		const auto land_badges = this->compute_land_badges(this->human_seat(), layout);
		if (land_badges.empty())
			return std::nullopt;
		const std::size_t idx = std::min(this->cursor_index_, land_badges.size() - 1u);
		return land_badges[idx].rect;
	}
	case CursorZone::player_board:
	{
		const auto slots = this->compute_board_slots(this->human_seat(), layout.player_creature_y);
		const bool can_target_self =
			targeting_player &&
			contains_target(legal, rules::Target{rules::TargetKind::player, this->human_seat()});
		const std::size_t total = slots.size() + (can_target_self ? 1u : 0u);
		if (total == 0u)
			return std::nullopt;
		const std::size_t idx = std::min(this->cursor_index_, total - 1u);
		if (idx < slots.size())
			return slots[idx].rect;
		return layout.player_life_rect;
	}
	case CursorZone::opp_board:
	{
		const auto slots = this->compute_board_slots(this->opp_seat(), layout.opp_creature_y);
		const bool can_target_opp =
			targeting_player &&
			contains_target(legal, rules::Target{rules::TargetKind::player, this->opp_seat()});
		const std::size_t total = slots.size() + (can_target_opp ? 1u : 0u);
		if (total == 0u)
			return std::nullopt;
		const std::size_t idx = std::min(this->cursor_index_, total - 1u);
		if (idx < slots.size())
			return slots[idx].rect;
		return layout.opp_life_rect;
	}
	case CursorZone::controls:
	{
		const ControlList controls = this->build_control_entries();
		if (controls.count == 0u)
			return std::nullopt;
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
	{ return labrador::Vector2F(r.x + r.width * 0.5f, r.y + r.height * 0.5f); };
	auto wrap_i = [](int cur, int delta, int count) noexcept
	{
		if (count <= 0)
			return 0;
		int next = (cur + delta) % count;
		return next < 0 ? next + count : next;
	};
	auto wrap_sz = [](std::size_t cur, int delta, std::size_t count) noexcept -> std::size_t
	{
		if (count == 0u)
			return 0u;
		const int n = static_cast<int>(count);
		int next = (static_cast<int>(cur) + delta) % n;
		if (next < 0)
			next += n;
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

	if (!left && !right && !up && !down && !confirm && !cancel && !alt_x && !alt_y && !tab_prev &&
		!tab_next && !back && !start)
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
			if (!ab_list.empty())
				(void)this->activate_or_pick_ability(insp_pid);
			else
				this->session_->audio.play_sfx(SfxId::ui_back);
		}
		return true;
	}

	// 2. Duel Menu overlay
	if (top_modal == DuelModalKind::menu)
	{
		MenuModalData* menu = this->modals_.top_as<MenuModalData>();
		if (menu == nullptr)
			return false;
		const MenuOverlayLayout ml =
			compute_menu_overlay_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
		const MenuConfirmLayout cl =
			compute_menu_confirm_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
		if (menu->confirm_action != MenuConfirmAction::none)
		{
			if (cancel || alt_y)
			{
				const bool was_puzzle_reset =
					(menu->confirm_action == MenuConfirmAction::puzzle_reset);
				menu->confirm_action = MenuConfirmAction::none;
				menu->confirm_cursor = 1;
				if (was_puzzle_reset)
					this->modals_.close_kind(DuelModalKind::menu);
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
				this->handle_menu_tap(
					rect_center(menu->confirm_cursor == 0 ? cl.yes_btn : cl.cancel_btn));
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
			} while (this->is_menu_restart_disabled() && menu->cursor == 2);
			this->session_->audio.play_sfx(SfxId::ui_tap);
		}
		else if (down)
		{
			do
			{
				menu->cursor = wrap_i(menu->cursor, 1, 4);
			} while (this->is_menu_restart_disabled() && menu->cursor == 2);
			this->session_->audio.play_sfx(SfxId::ui_tap);
		}
		else if (confirm || start)
		{
			const int idx = std::clamp(menu->cursor, 0, 3);
			if (!(this->is_menu_restart_disabled() && idx == 2))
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
				const labrador::RectangleF target =
					(pc_cur.result == 0)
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
				const labrador::RectangleF target =
					(pc_cur.result == 0)
						? rl.next_puzzle_btn
						: ((!no_rematch && pc_cur.result == 1) ? rl.rematch_btn
															   : this->result_exit_btn_rect());
				this->handle_result_tap(rect_center(target));
			}
			return true;
		}
		if (no_rematch)
			pc_cur.result = 1;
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
			this->handle_result_tap(rect_center((no_rematch || pc_cur.result != 0)
													? this->result_exit_btn_rect()
													: rl.rematch_btn));
		}
		return true;
	}

	// 4-9. Open utility modals (unified descriptor table keyed by top_kind()).
	if (top_modal != DuelModalKind::none && DuelModalDispatch::dispatch_nav(*this, ui, shift_held))
	{
		return true;
	}

	// If currently peeking a choice modal, cancel/confirm/alt_y restores the modal.
	const ChoiceOverlayKind active_choice = this->active_choice_overlay();
	if (top_modal == DuelModalKind::none && active_choice != ChoiceOverlayKind::none &&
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
			if (pc_cur.scry == 2)
				this->handle_scry_tap(rect_center(sl.peek_btn));
			else
				this->handle_scry_tap(rect_center(pc_cur.scry == 0 ? sl.keep_btn : sl.bottom_btn));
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
		if (n <= 0)
			return false;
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
			if (pc_cur.fetch == n)
				this->handle_land_fetch_tap(rect_center(fl.peek_btn));
			else
				this->handle_land_fetch_tap(rect_center(fl.pip_rect(pc_cur.fetch, n)));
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
		if (slots.empty())
			return true;
		if (this->cursor_index_ >= slots.size())
			this->cursor_index_ = slots.size() - 1u;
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
		if (hand.empty())
			return true;
		if (this->cursor_index_ >= hand.size())
			this->cursor_index_ = hand.size() - 1u;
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
		const rules::CardDef* def =
			this->target_flow_.active_card_def(this->match_, this->catalog_, this->human_seat());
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
			const labrador::RectangleF target =
				(pc_cur.modal == count + 1)
					? ml.peek_btn
					: ((pc_cur.modal < count) ? ml.option_rect(pc_cur.modal, count)
											  : ml.cancel_btn);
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
			if (xc == DuelModalHost::x_cursor_minus)
				xc = DuelModalHost::x_cursor_max;
			else if (xc == DuelModalHost::x_cursor_plus)
				xc = DuelModalHost::x_cursor_minus;
			else if (xc == DuelModalHost::x_cursor_max)
				xc = DuelModalHost::x_cursor_plus;
			else if (xc == DuelModalHost::x_cursor_cast)
				xc = DuelModalHost::x_cursor_cancel;
			else if (xc == DuelModalHost::x_cursor_cancel)
				xc = DuelModalHost::x_cursor_cast;
			this->session_->audio.play_sfx(SfxId::ui_tap);
		}
		else if (right)
		{
			if (xc == DuelModalHost::x_cursor_minus)
				xc = DuelModalHost::x_cursor_plus;
			else if (xc == DuelModalHost::x_cursor_plus)
				xc = DuelModalHost::x_cursor_max;
			else if (xc == DuelModalHost::x_cursor_max)
				xc = DuelModalHost::x_cursor_minus;
			else if (xc == DuelModalHost::x_cursor_cast)
				xc = DuelModalHost::x_cursor_cancel;
			else if (xc == DuelModalHost::x_cursor_cancel)
				xc = DuelModalHost::x_cursor_cast;
			this->session_->audio.play_sfx(SfxId::ui_tap);
		}
		else if (up)
		{
			if (xc == DuelModalHost::x_cursor_cast)
				xc = DuelModalHost::x_cursor_minus;
			else if (xc == DuelModalHost::x_cursor_cancel)
				xc = DuelModalHost::x_cursor_max;
			else if (xc <= DuelModalHost::x_cursor_max)
				xc = DuelModalHost::x_cursor_peek;
			else
				xc = DuelModalHost::x_cursor_cast;
			this->session_->audio.play_sfx(SfxId::ui_tap);
		}
		else if (down)
		{
			if (xc == DuelModalHost::x_cursor_peek)
				xc = DuelModalHost::x_cursor_max;
			else if (xc == DuelModalHost::x_cursor_minus || xc == DuelModalHost::x_cursor_plus)
				xc = DuelModalHost::x_cursor_cast;
			else if (xc == DuelModalHost::x_cursor_max)
				xc = DuelModalHost::x_cursor_cancel;
			else
				xc = DuelModalHost::x_cursor_peek;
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
		if (slots.empty())
			return true;
		if (this->cursor_index_ >= slots.size())
			this->cursor_index_ = slots.size() - 1u;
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
			this->handle_additional_cost_sac_tap(rect_center(slots[this->cursor_index_].rect));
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
		if (hand_layout.empty())
			return true;
		if (this->cursor_index_ >= hand_layout.size())
			this->cursor_index_ = hand_layout.size() - 1u;
		if (left)
		{
			this->cursor_index_ = wrap_sz(this->cursor_index_, -1, hand_layout.size());
			this->session_->audio.play_sfx(SfxId::ui_tap);
		}
		else if (right)
		{
			this->cursor_index_ = wrap_sz(this->cursor_index_, 1, hand_layout.size());
			this->session_->audio.play_sfx(SfxId::ui_tap);
		}
		else if (alt_x)
		{
			const std::size_t hidx = hand_layout[this->cursor_index_].hand_index;
			if (hidx < this->match_.players[this->human_seat_idx()].hand.size())
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->open_inspector(this->match_.players[this->human_seat_idx()].hand[hidx]);
			}
		}
		else if (confirm)
			this->commit_additional_cost_discard(hand_layout[this->cursor_index_].hand_index);
		return true;
	}

	// 18. Mulligan overlay
	if (this->match_.phase == rules::Phase::mulligan && !this->is_spectator_mode())
	{
		const MulliganOverlayLayout ml = compute_mulligan_overlay_layout(
			this->view_height_, this->safe_top_, this->safe_bottom_);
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
			if (p0.mulligan_kept && pc_cur.mulligan < 2 && card_count > 0)
				pc_cur.mulligan = total - 1;
			this->session_->audio.play_sfx(SfxId::ui_tap);
		}
		else if (right)
		{
			pc_cur.mulligan = wrap_i(pc_cur.mulligan, 1, total);
			if (p0.mulligan_kept && pc_cur.mulligan < 2 && card_count > 0)
				pc_cur.mulligan = 2;
			this->session_->audio.play_sfx(SfxId::ui_tap);
		}
		else if (up)
		{
			if (pc_cur.mulligan < 2)
				pc_cur.mulligan = card_count > 0 ? (total - 1) : pc_cur.mulligan;
			else if (pc_cur.mulligan - 2 >= 4)
				pc_cur.mulligan -= 4;
			else if (!p0.mulligan_kept)
				pc_cur.mulligan = 0;
			this->session_->audio.play_sfx(SfxId::ui_tap);
		}
		else if (down)
		{
			if (pc_cur.mulligan < 2)
				pc_cur.mulligan = card_count > 0 ? 2 : pc_cur.mulligan;
			else if (pc_cur.mulligan - 2 + 4 < card_count)
				pc_cur.mulligan += 4;
			else if (!p0.mulligan_kept)
				pc_cur.mulligan = 0;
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
			if (!p0.mulligan_kept && pc_cur.mulligan == 0)
				this->handle_mulligan_tap(rect_center(ml.keep_btn));
			else if (!p0.mulligan_kept && pc_cur.mulligan == 1)
				this->handle_mulligan_tap(rect_center(ml.redraw_btn));
			else if (pc_cur.mulligan >= 2)
			{
				this->handle_mulligan_tap(rect_center(
					ml.card_rect(static_cast<std::size_t>(pc_cur.mulligan - 2), p0.hand.size())));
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
								  : ((mode == TargetingMode::equip_ability) ? "Equip cancelled"
																			: "Cast cancelled");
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
			if (order[static_cast<std::size_t>(i)] == this->cursor_zone_)
			{
				cur = i;
				break;
			}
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

	if (tab_next || (back && !shift_held))
	{
		cycle_zone(1);
		return true;
	}
	if (tab_prev || (back && shift_held))
	{
		cycle_zone(-1);
		return true;
	}
	if (up)
	{
		cycle_zone(1);
		return true;
	}
	if (down)
	{
		cycle_zone(-1);
		return true;
	}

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
			const int ctrl = (this->cursor_zone_ == CursorZone::player_board) ? this->human_seat()
																			  : this->opp_seat();
			const float row_y =
				(ctrl == this->human_seat()) ? layout.player_creature_y : layout.opp_creature_y;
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
			if (controls.count == 0u)
				return false;
			const ControlEntry& entry =
				controls.items[std::min(this->cursor_index_, controls.count - 1u)];
			if (!this->is_spectator_mode() && this->human_needs_trigger_target() &&
				entry.id == ControlId::primary)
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
					this->show_toast(
						this->spectator_paused_ ? "Spectator paused" : "Spectator resumed", 1.2f);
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
				if (this->primary_button_enabled())
					this->trigger_primary_action();
				break;
			case ControlId::ctrl:
				this->cycle_auto_pass_mode();
				break;
			case ControlId::left_action:
				if (!this->target_flow_.state().active)
					this->execute_bottom_left_action();
				break;
			case ControlId::mid_action:
				if (!this->target_flow_.state().active)
					this->execute_bottom_mid_action();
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
				(void)this->handle_phase_pip_tap(
					rect_center(duel_phase_pip_hit_rects(this->current_layout())[entry.sub_index]));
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
						const std::size_t idx =
							std::min(this->cursor_index_, hand_layout.size() - 1u);
						const std::size_t hidx = hand_layout[idx].hand_index;
						if (hidx < hand.size())
						{
							this->session_->audio.play_sfx(SfxId::ui_tap);
							this->open_inspector(
								hand[hidx], -1,
								"Seat " + to_dec_str(this->human_seat()) + " hand", false);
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
			if (rect.has_value())
				this->dispatch_target_tap(rect_center(*rect));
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
			if (rect.has_value())
				this->handle_board_tap(rect_center(*rect));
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
	const ChoicePromptCursors& pc_cur = this->modals_.prompt_cursors();
	const ChoiceOverlayKind active_choice = this->active_choice_overlay();

	if (DuelModalDispatch::dispatch_focus_ring(*this, list, pal, pulse))
	{
		return;
	}
	if (rules::match_over(this->match_))
	{
		const ResultOverlayLayout rl =
			compute_result_overlay_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
		if (this->skirmish_mode_)
		{
			const int rc = std::clamp(pc_cur.result, 0, 2);
			draw_focus_ring(
				list, rc == 0 ? rl.retry_seed_btn : (rc == 1 ? rl.new_seed_btn : rl.solo_exit_btn),
				pal, pulse);
			return;
		}
		const bool no_rematch = this->is_result_rematch_disabled();
		if (this->has_next_puzzle_result_action())
		{
			const int rc = std::clamp(pc_cur.result, 0, no_rematch ? 1 : 2);
			const labrador::RectangleF target =
				(rc == 0)
					? rl.next_puzzle_btn
					: ((!no_rematch && rc == 1) ? rl.rematch_btn : this->result_exit_btn_rect());
			draw_focus_ring(list, target, pal, pulse);
			return;
		}
		const labrador::RectangleF target =
			(no_rematch || pc_cur.result != 0) ? this->result_exit_btn_rect() : rl.rematch_btn;
		draw_focus_ring(list, target, pal, pulse);
		return;
	}
	if (this->modals_.empty() && active_choice != ChoiceOverlayKind::none &&
		this->modals_.peek_active())
	{
		draw_focus_ring(list, compute_choice_peek_banner_layout(this->view_cache_.layout).show_btn,
						pal, pulse);
		return;
	}
	if (this->modals_.empty() && active_choice == ChoiceOverlayKind::scry)
	{
		const ScryOverlayLayout sl =
			compute_scry_overlay_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
		const labrador::RectangleF target =
			(pc_cur.scry == 2) ? sl.peek_btn : (pc_cur.scry == 0 ? sl.keep_btn : sl.bottom_btn);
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
			const ModalChoiceLayout ml = compute_modal_choice_layout(
				this->view_height_, this->safe_top_, this->safe_bottom_);
			const int count = static_cast<int>(def->modal_options.size());
			const int idx = std::clamp(pc_cur.modal, 0, count + 1);
			const labrador::RectangleF target =
				(idx == count + 1) ? ml.peek_btn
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
	if (this->match_.phase == rules::Phase::mulligan && !this->is_spectator_mode())
	{
		const MulliganOverlayLayout ml = compute_mulligan_overlay_layout(
			this->view_height_, this->safe_top_, this->safe_bottom_);
		const auto& p0 = this->match_.players[this->human_seat_idx()];
		if (pc_cur.mulligan == 0 && !p0.mulligan_kept)
			draw_focus_ring(list, ml.keep_btn, pal, pulse);
		else if (pc_cur.mulligan == 1 && !p0.mulligan_kept)
			draw_focus_ring(list, ml.redraw_btn, pal, pulse);
		else if (p0.mulligan_kept && pc_cur.mulligan < 2 && !p0.hand.empty())
			draw_focus_ring(list, ml.card_rect(0, p0.hand.size()), pal, pulse);
		else if (pc_cur.mulligan >= 2)
		{
			const std::size_t idx = static_cast<std::size_t>(pc_cur.mulligan - 2);
			if (idx < p0.hand.size())
				draw_focus_ring(list, ml.card_rect(idx, p0.hand.size()), pal, pulse);
		}
		return;
	}

	if (const std::optional<labrador::RectangleF> rect = this->focused_main_rect())
	{
		draw_focus_ring(list, *rect, pal, pulse);
	}
}

std::string DuelState::resolve_duel_mood_id() const
{
	if (this->launch_mode_ == DuelLaunchMode::spire && !this->spire_mood_id_.empty())
	{
		return this->spire_mood_id_;
	}
	if (this->session_)
	{
		if (const world::ClubDef* club = world::find_club(this->session_->pack, this->club_id_))
		{
			if (!club->mood_id.empty())
			{
				return club->mood_id;
			}
		}
		return this->session_->save.active_mood_id;
	}
	return {};
}

void DuelState::update_adaptive_bgm_intensity() noexcept
{
	if (!this->session_)
	{
		return;
	}
	if (rules::match_over(this->match_))
	{
		this->session_->audio.set_adaptive_intensity(0.0f, 0.0f);
		return;
	}
	const int p0_life = this->match_.players[0].life;
	const int p1_life = this->match_.players[1].life;
	const int min_life = std::min(p0_life, p1_life);
	const float low_life =
		(min_life <= 8) ? std::clamp((9.0f - static_cast<float>(min_life)) / 8.0f, 0.0f, 1.0f)
						: 0.0f;

	float tension = std::min(0.45f, static_cast<float>(this->match_.stack.size()) * 0.22f);
	const rules::Phase ph = this->match_.phase;
	if (ph == rules::Phase::combat_attackers || ph == rules::Phase::combat_blockers ||
		ph == rules::Phase::combat_first_strike_damage || ph == rules::Phase::combat_damage)
	{
		tension += 0.30f;
	}
	int board_power_0 = 0;
	int board_power_1 = 0;
	int atk_power = 0;
	for (const rules::Permanent& perm : this->match_.battlefield)
	{
		const rules::CardDef* def = this->catalog_.find(perm.card_id);
		if (def == nullptr)
		{
			continue;
		}
		const rules::CardDef eff_def =
			(perm.transformed && def->back_face.has_value())
				? rules::effective_card_def(perm, this->catalog_)
				: rules::CardDef{};
		const rules::CardDef& active_def =
			(perm.transformed && def->back_face.has_value()) ? eff_def : *def;
		if (active_def.type != rules::CardType::creature)
		{
			continue;
		}
		const int pwr = std::max(0, rules::effective_power(this->match_, perm, this->catalog_));
		if (perm.controller == 0)
		{
			board_power_0 += pwr;
		}
		else if (perm.controller == 1)
		{
			board_power_1 += pwr;
		}
		if (contains_id(this->match_.combat.attackers, perm.instance_id))
		{
			atk_power += pwr;
		}
	}
	const int def_life =
		this->match_.players[static_cast<std::size_t>(1 - this->match_.active_player)].life;
	if (atk_power >= def_life && atk_power > 0)
	{
		tension += 0.45f;
	}
	else if (board_power_0 >= p1_life || board_power_1 >= p0_life)
	{
		tension += 0.35f;
	}
	else if ((board_power_0 + board_power_1) >= 12)
	{
		tension += 0.20f;
	}
	this->session_->audio.set_adaptive_intensity(std::clamp(tension, 0.0f, 1.0f), low_life);
}

void DuelState::record_completed_replay()
{
	if (!this->session_ || !this->session_->enable_saves || this->puzzle_mode_ ||
		this->tutorial_mode_ || this->is_spectator_mode() ||
		this->launch_mode_ == DuelLaunchMode::what_if_branch ||
		this->player_deck_cards_.empty() || this->opp_deck_cards_.empty() ||
		this->match_.command_log.empty())
	{
		return;
	}
	if (this->command_log_overflowed_ ||
		this->match_.command_log.size() >= codec::k_max_command_log_items)
	{
		record_diagnostics_line(
			"DuelState::record_completed_replay skipped: command_log reached eviction cap.");
		return;
	}
	try
	{
		ReplayEnvelope env;
		env.schema_version = current_replay_schema_version;
		env.meta.schema_version = current_replay_schema_version;
		env.meta.pack_id = this->session_->pack.id;
		const auto now_sec = std::chrono::duration_cast<std::chrono::seconds>(
								 std::chrono::system_clock::now().time_since_epoch())
								 .count();
		env.meta.timestamp_utc = static_cast<std::uint64_t>(std::max<std::int64_t>(0, now_sec));
		env.meta.replay_id = "r_" + to_dec_str(env.meta.timestamp_utc) + "_" +
							 to_dec_str(this->seed_ & 0xFFFFu);
		env.meta.mode = (this->launch_mode_ == DuelLaunchMode::spire)
							? "spire"
							: (this->skirmish_mode_
								   ? "skirmish"
								   : (this->resume_kind_ == DuelResumeKind::tournament
										  ? "cup"
										  : (this->resume_kind_ == DuelResumeKind::limited
												 ? "limited"
												 : "campaign")));
		env.meta.player_deck_name = this->player_deck_name_;
		env.meta.opp_name = this->npc_.name;
		env.meta.opp_deck_name = this->npc_.deck_id;
		env.meta.winner = this->match_.winner;
		env.meta.is_draw = this->match_.is_draw;
		env.meta.turn_count = std::max(0, this->match_.turn_number);
		env.deck_0 = this->player_deck_cards_;
		env.deck_1 = this->opp_deck_cards_;
		env.seed = this->seed_;
		env.starting_player = std::clamp(this->initial_starting_player_, 0, 1);
		env.with_mulligan = this->initial_with_mulligan_;
		env.config = this->initial_match_config_;
		const std::size_t cap =
			std::min(this->match_.command_log.size(), codec::k_max_command_log_items);
		env.commands.assign(this->match_.command_log.begin(),
							this->match_.command_log.begin() + static_cast<std::ptrdiff_t>(cap));
		env.meta.command_count = env.commands.size();
		if (save_replay_envelope(env))
		{
			this->saved_replay_id_ = env.meta.replay_id;
		}
	}
	catch (const std::exception& ex)
	{
		record_diagnostics_line(std::string("DuelState::record_completed_replay failed: ") +
								ex.what());
	}
	catch (...)
	{
		record_diagnostics_line("DuelState::record_completed_replay failed: unknown exception.");
	}
}

std::vector<int> DuelState::ally_perm_ids_for(int controller) const
{
	std::vector<int> out;
	for (const rules::Permanent& perm : this->match_.battlefield)
	{
		if (perm.controller != controller)
		{
			continue;
		}
		const rules::CardDef* def = this->catalog_.find(perm.card_id);
		if (def != nullptr && def->type == rules::CardType::ally)
		{
			out.push_back(perm.instance_id);
			if (out.size() >= 2u)
			{
				break;
			}
		}
	}
	return out;
}

std::vector<std::pair<int, labrador::RectangleF>>
DuelState::compute_ally_chip_rects(int controller, const DuelLayoutRects& layout) const
{
	std::vector<std::pair<int, labrador::RectangleF>> out;
	const std::vector<int> ids = this->ally_perm_ids_for(controller);
	if (ids.empty())
	{
		return out;
	}
	const bool is_opp = (controller == this->opp_seat());
	const float chip_w = 42.0f;
	const float chip_h = 15.0f;
	const float gap = 3.0f;
	const float base_y = is_opp ? (layout.opp_bar.y + layout.opp_bar.height - 1.0f)
								: (layout.player_creature_y + layout.slot_height - 12.0f);
	for (std::size_t i = 0; i < ids.size(); ++i)
	{
		const float raw_x = logical_width - 4.0f - chip_w - static_cast<float>(i) * (chip_w + gap);
		out.emplace_back(
			ids[i], mirror_rect_x(labrador::RectangleF(raw_x, base_y, chip_w, chip_h),
								  layout.left_handed));
	}
	return out;
}

bool DuelState::handle_ally_chip_tap(const labrador::Vector2F& pos)
{
	const DuelLayoutRects layout = this->current_layout();
	// Check opponent ally chips first (retarget attacker or inspect).
	for (const auto& [ally_id, rect] : this->compute_ally_chip_rects(this->opp_seat(), layout))
	{
		if (!contains(rect, pos))
		{
			continue;
		}
		if (rules::needs_attacker_declaration(this->match_) &&
			this->match_.active_player == this->human_seat() && !this->pending_attackers_.empty())
		{
			const int atk_id = this->pending_attackers_.back();
			auto it = std::find_if(this->pending_attacker_ally_targets_.begin(),
								   this->pending_attacker_ally_targets_.end(),
								   [atk_id](const rules::AttackerTarget& t)
								   { return t.attacker_id == atk_id; });
			if (it != this->pending_attacker_ally_targets_.end() && it->ally_perm_id == ally_id)
			{
				this->pending_attacker_ally_targets_.erase(it);
				this->show_toast("Attacker -> Player", 1.5f);
			}
			else
			{
				if (it != this->pending_attacker_ally_targets_.end())
				{
					it->ally_perm_id = ally_id;
				}
				else
				{
					this->pending_attacker_ally_targets_.push_back(
						rules::AttackerTarget{atk_id, ally_id});
				}
				this->show_toast("Attacker -> Ally", 1.5f);
			}
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->mark_view_cache_dirty();
			return true;
		}
		if (const rules::Permanent* p = rules::find_permanent(this->match_, ally_id))
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->open_inspector(p->card_id, ally_id);
		}
		return true;
	}
	// Check own ally chips (open loyalty ability picker or inspect).
	for (const auto& [ally_id, rect] : this->compute_ally_chip_rects(this->human_seat(), layout))
	{
		if (!contains(rect, pos))
		{
			continue;
		}
		const rules::Permanent* p = rules::find_permanent(this->match_, ally_id);
		const rules::CardDef* def = (p != nullptr) ? this->catalog_.find(p->card_id) : nullptr;
		if (p != nullptr && def != nullptr && !def->loyalty_abilities.empty() &&
			!rules::needs_attacker_declaration(this->match_) &&
			!rules::needs_blocker_declaration(this->match_))
		{
			this->loyalty_picker_perm_id_ = ally_id;
			this->loyalty_picker_page_ = 0;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->mark_view_cache_dirty();
			return true;
		}
		if (p != nullptr)
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->open_inspector(p->card_id, ally_id);
		}
		return true;
	}
	return false;
}

bool DuelState::has_active_v5_targeting() const noexcept
{
	return this->pending_loyalty_perm_id_ >= 0 || this->pending_alt_target_active_ ||
		   this->pending_adv_exile_target_active_ || this->pending_escape_target_active_;
}

bool DuelState::handle_loyalty_overlay_tap(const labrador::Vector2F& pos)
{
	if (this->loyalty_picker_perm_id_ < 0)
	{
		return false;
	}
	const rules::Permanent* perm =
		rules::find_permanent(this->match_, this->loyalty_picker_perm_id_);
	const rules::CardDef* def = (perm != nullptr) ? this->catalog_.find(perm->card_id) : nullptr;
	if (perm == nullptr || def == nullptr || def->loyalty_abilities.empty())
	{
		this->loyalty_picker_perm_id_ = -1;
		this->loyalty_picker_page_ = 0;
		return true;
	}
	const std::size_t total = def->loyalty_abilities.size();
	const std::size_t total_pages =
		(total + loyalty_abilities_per_page - 1u) / loyalty_abilities_per_page;
	if (this->loyalty_picker_page_ >= total_pages)
	{
		this->loyalty_picker_page_ = 0;
	}
	const std::size_t start = this->loyalty_picker_page_ * loyalty_abilities_per_page;
	const std::size_t n = std::min(loyalty_abilities_per_page, total - start);
	const bool paged = total_pages > 1u;
	const float frame_h = (paged ? 78.0f : 54.0f) + static_cast<float>(n) * 32.0f;
	const labrador::RectangleF frame =
		centered_modal_rect(236.0f, frame_h, this->view_height_, this->safe_top_,
							this->safe_bottom_);
	if (paged)
	{
		const float nav_y = frame.y + frame_h - 24.0f;
		const labrador::RectangleF prev_btn(frame.x + 12.0f, nav_y, 56.0f, 18.0f);
		const labrador::RectangleF next_btn(frame.x + frame.width - 68.0f, nav_y, 56.0f, 18.0f);
		if (contains(prev_btn, pos))
		{
			this->loyalty_picker_page_ =
				(this->loyalty_picker_page_ + total_pages - 1u) % total_pages;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->mark_view_cache_dirty();
			return true;
		}
		if (contains(next_btn, pos))
		{
			this->loyalty_picker_page_ = (this->loyalty_picker_page_ + 1u) % total_pages;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->mark_view_cache_dirty();
			return true;
		}
	}
	for (std::size_t row = 0; row < n; ++row)
	{
		const std::size_t i = start + row;
		const labrador::RectangleF btn(frame.x + 12.0f,
									   frame.y + 30.0f + static_cast<float>(row) * 32.0f,
									   frame.width - 24.0f, 26.0f);
		if (!contains(btn, pos))
		{
			continue;
		}
		if (!rules::can_activate_loyalty_ability(this->match_, this->catalog_, this->human_seat(),
												 perm->instance_id, i))
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Can't activate now", 1.6f);
			return true;
		}
		const auto legal = rules::legal_targets_for_loyalty_ability(
			this->match_, this->catalog_, this->human_seat(), perm->instance_id, i);
		const bool needs_tgt = spell_effects_require_target(def->loyalty_abilities[i].effects);
		if (needs_tgt && legal.empty())
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("No legal targets", 1.6f);
			return true;
		}
		const int pid = perm->instance_id;
		this->loyalty_picker_perm_id_ = -1;
		this->loyalty_picker_page_ = 0;
		if (needs_tgt)
		{
			this->pending_loyalty_perm_id_ = pid;
			this->pending_loyalty_ability_idx_ = i;
			this->clear_self_target_confirm();
			this->show_toast("Pick loyalty target", 2.0f);
			this->session_->audio.play_sfx(SfxId::ui_tap);
		}
		else
		{
			const rules::MatchState pre_state =
				this->puzzle_mode_ ? this->match_ : rules::MatchState{};
			if (rules::activate_loyalty_ability(this->match_, this->catalog_, this->human_seat(),
												pid, i))
			{
				this->record_puzzle_action_snapshot(pre_state);
				this->session_->audio.play_sfx(SfxId::ability_activate);
				this->show_toast("Loyalty activated", 1.6f);
				this->auto_pass_timer_ = this->current_auto_pass_delay();
				this->enforce_puzzle_turn_limit();
				this->checkpoint_resume_state();
				this->check_match_finished();
			}
			else
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
			}
		}
		this->mark_view_cache_dirty();
		return true;
	}
	this->loyalty_picker_perm_id_ = -1;
	this->loyalty_picker_page_ = 0;
	this->session_->audio.play_sfx(SfxId::ui_back);
	this->mark_view_cache_dirty();
	return true;
}

bool DuelState::handle_loyalty_target_tap(const labrador::Vector2F& pos)
{
	if (!this->has_active_v5_targeting())
	{
		return false;
	}
	const DuelLayoutRects layout = this->current_layout();
	if (contains(layout.pass_btn, pos))
	{
		this->pending_loyalty_perm_id_ = -1;
		this->pending_alt_target_active_ = false;
		this->pending_adv_exile_target_active_ = false;
		this->pending_escape_target_active_ = false;
		this->clear_self_target_confirm();
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Cancelled", 1.4f);
		this->mark_view_cache_dirty();
		return true;
	}
	// Resolve tapped target (life totals, ally chips, or creature slots).
	rules::Target picked{};
	if (contains(layout.opp_life_rect, pos))
	{
		picked = {rules::TargetKind::player, this->opp_seat()};
	}
	else if (contains(layout.player_life_rect, pos))
	{
		picked = {rules::TargetKind::player, this->human_seat()};
	}
	if (picked.kind == rules::TargetKind::none)
	{
		for (int seat = 0; seat < 2; ++seat)
		{
			for (const auto& [ally_id, rect] : this->compute_ally_chip_rects(seat, layout))
			{
				if (contains(rect, pos))
				{
					picked = {rules::TargetKind::permanent, ally_id};
					break;
				}
			}
			if (picked.kind != rules::TargetKind::none)
			{
				break;
			}
		}
	}
	if (picked.kind == rules::TargetKind::none)
	{
		for (const int seat : {this->opp_seat(), this->human_seat()})
		{
			const float y = (seat == this->opp_seat()) ? layout.opp_creature_y
													   : layout.player_creature_y;
			for (const BoardSlotItem& slot : this->compute_board_slots(seat, y))
			{
				if (contains(slot.rect, pos) && !slot.instance_ids.empty())
				{
					picked = {rules::TargetKind::permanent, slot.instance_ids.front()};
					break;
				}
			}
			if (picked.kind != rules::TargetKind::none)
			{
				break;
			}
		}
	}
	if (picked.kind == rules::TargetKind::none)
	{
		return true;
	}
	const auto& ps = this->match_.players[this->human_seat_idx()];
	bool target_legal = false;
	if (this->pending_loyalty_perm_id_ >= 0)
	{
		const auto legal = rules::legal_targets_for_loyalty_ability(
			this->match_, this->catalog_, this->human_seat(), this->pending_loyalty_perm_id_,
			this->pending_loyalty_ability_idx_);
		target_legal = std::find(legal.begin(), legal.end(), picked) != legal.end();
	}
	else if (this->pending_alt_target_active_ && this->pending_alt_hand_idx_ < ps.hand.size())
	{
		if (const rules::CardDef* raw = this->catalog_.find(ps.hand[this->pending_alt_hand_idx_]))
		{
			const bool has_mfc = (raw->multi_face_kind == rules::MultiFaceKind::adventure ||
								  raw->multi_face_kind == rules::MultiFaceKind::modal_dfc) &&
								 raw->back_face.has_value();
			rules::CardDef eff = (this->pending_alt_cast_opts_.cast_back_face && has_mfc)
									 ? rules::make_face_card_def(*raw, *raw->back_face)
									 : *raw;
			if (!spell_effects_require_target(eff.effects) &&
				this->pending_alt_cast_opts_.kicked &&
				spell_effects_require_target(raw->kicked_effects))
			{
				eff.effects = raw->kicked_effects;
			}
			target_legal =
				rules::is_valid_target(this->match_, this->catalog_, this->human_seat(), eff, picked);
		}
	}
	else if (this->pending_adv_exile_target_active_ &&
			 this->pending_adv_exile_idx_ < ps.adventure_exile.size())
	{
		if (const rules::CardDef* def =
				this->catalog_.find(ps.adventure_exile[this->pending_adv_exile_idx_]))
		{
			target_legal =
				rules::is_valid_target(this->match_, this->catalog_, this->human_seat(), *def, picked);
		}
	}
	else if (this->pending_escape_target_active_ &&
			 this->pending_escape_gy_idx_ < ps.graveyard.size())
	{
		if (const rules::CardDef* def =
				this->catalog_.find(ps.graveyard[this->pending_escape_gy_idx_]))
		{
			target_legal =
				rules::is_valid_target(this->match_, this->catalog_, this->human_seat(), *def, picked);
		}
	}
	if (!target_legal)
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Illegal target", 1.5f);
		return true;
	}
	bool is_own_target = (picked.kind == rules::TargetKind::player &&
						  picked.id == this->human_seat());
	if (!is_own_target && picked.kind == rules::TargetKind::permanent)
	{
		const rules::Permanent* p = rules::find_permanent(this->match_, picked.id);
		is_own_target = (p != nullptr && p->controller == this->human_seat());
	}
	if (is_own_target)
	{
		const bool already_armed = this->self_target_confirm_armed_ &&
								   this->self_target_confirm_timer_ > 0.0f &&
								   this->self_target_confirm_target_ == picked;
		if (!already_armed)
		{
			this->self_target_confirm_armed_ = true;
			this->self_target_confirm_timer_ = primary_confirm_duration;
			this->self_target_confirm_debounce_timer_ = primary_confirm_debounce_duration;
			this->self_target_confirm_target_ = picked;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->show_toast("Tap again to target yours", 1.8f);
			return true;
		}
		if (this->self_target_confirm_debounce_timer_ > 0.0f)
		{
			return true;
		}
		this->clear_self_target_confirm();
	}
	const rules::MatchState pre_state = this->puzzle_mode_ ? this->match_ : rules::MatchState{};
	bool ok = false;
	if (this->pending_loyalty_perm_id_ >= 0)
	{
		ok = rules::activate_loyalty_ability(this->match_, this->catalog_, this->human_seat(),
											 this->pending_loyalty_perm_id_,
											 this->pending_loyalty_ability_idx_, picked);
		this->pending_loyalty_perm_id_ = -1;
	}
	else if (this->pending_alt_target_active_)
	{
		this->pending_alt_cast_opts_.target = picked;
		ok = rules::cast_spell(this->match_, this->catalog_, this->human_seat(),
							   this->pending_alt_hand_idx_, this->pending_alt_cast_opts_);
		this->pending_alt_target_active_ = false;
		if (ok)
		{
			this->selected_hand_index_.reset();
			this->reset_alt_cast_for_hand(std::nullopt);
		}
	}
	else if (this->pending_adv_exile_target_active_)
	{
		rules::CastOptions opts;
		opts.target = picked;
		ok = rules::cast_adventure_exile(this->match_, this->catalog_, this->human_seat(),
										 this->pending_adv_exile_idx_, opts);
		this->pending_adv_exile_target_active_ = false;
	}
	else if (this->pending_escape_target_active_)
	{
		this->pending_escape_opts_.target = picked;
		ok = rules::cast_escape(this->match_, this->catalog_, this->human_seat(),
								this->pending_escape_gy_idx_, this->pending_escape_opts_);
		this->pending_escape_target_active_ = false;
	}
	this->session_->audio.play_sfx(ok ? SfxId::spell_cast : SfxId::ui_back);
	this->show_toast(ok ? "Cast!" : "Illegal target", 1.5f);
	if (ok)
	{
		this->record_puzzle_action_snapshot(pre_state);
		this->auto_pass_timer_ = this->current_auto_pass_delay();
		this->enforce_puzzle_turn_limit();
		this->checkpoint_resume_state();
		this->check_match_finished();
	}
	this->mark_view_cache_dirty();
	return true;
}

void DuelState::reset_alt_cast_for_hand(std::optional<std::size_t> hand_idx) noexcept
{
	this->alt_cast_last_hand_idx_ = hand_idx;
	this->alt_cast_kicked_ = false;
	this->alt_cast_back_face_ = false;
	this->alt_cast_delve_count_ = 0u;
	this->alt_cast_convoke_count_ = 0u;
}

bool DuelState::has_alt_cast_options_for_selected() const noexcept
{
	if (!this->selected_hand_index_.has_value())
	{
		return false;
	}
	const auto& hand = this->match_.players[this->human_seat_idx()].hand;
	if (*this->selected_hand_index_ >= hand.size())
	{
		return false;
	}
	const rules::CardDef* def = this->catalog_.find(hand[*this->selected_hand_index_]);
	if (def == nullptr)
	{
		return false;
	}
	const bool has_mfc = (def->multi_face_kind == rules::MultiFaceKind::adventure ||
						  def->multi_face_kind == rules::MultiFaceKind::modal_dfc) &&
						 def->back_face.has_value();
	return def->kicker_cost.has_value() || has_mfc || def->has_delve || def->has_convoke;
}

bool DuelState::try_cast_with_alt_options(std::size_t hand_index)
{
	if (this->alt_cast_last_hand_idx_ != hand_index)
	{
		this->reset_alt_cast_for_hand(hand_index);
		return false;
	}
	const auto& ps = this->match_.players[this->human_seat_idx()];
	if (hand_index >= ps.hand.size())
	{
		return false;
	}
	const rules::CardDef* def = this->catalog_.find(ps.hand[hand_index]);
	if (def == nullptr)
	{
		return false;
	}
	const bool has_mfc = (def->multi_face_kind == rules::MultiFaceKind::adventure ||
						  def->multi_face_kind == rules::MultiFaceKind::modal_dfc) &&
						 def->back_face.has_value();
	if (this->alt_cast_back_face_ && has_mfc && def->back_face->type == rules::CardType::land)
	{
		const rules::MatchState pre_state = this->puzzle_mode_ ? this->match_ : rules::MatchState{};
		const bool ok =
			rules::can_play_land(this->match_, this->catalog_, this->human_seat(), hand_index,
								 true) &&
			rules::play_land(this->match_, this->catalog_, this->human_seat(), hand_index, *def,
							 true);
		this->session_->audio.play_sfx(ok ? SfxId::land_tap : SfxId::ui_back);
		this->show_toast(ok ? ("Played " + def->back_face->name) : "Can't play land", 1.8f);
		if (ok)
		{
			this->record_puzzle_action_snapshot(pre_state);
			this->selected_hand_index_.reset();
			this->reset_alt_cast_for_hand(std::nullopt);
			this->auto_pass_timer_ = this->current_auto_pass_delay();
			this->enforce_puzzle_turn_limit();
			this->checkpoint_resume_state();
			this->check_match_finished();
			this->mark_view_cache_dirty();
		}
		return true;
	}
	const bool any_alt = this->alt_cast_kicked_ || this->alt_cast_back_face_ ||
						 this->alt_cast_delve_count_ > 0u || this->alt_cast_convoke_count_ > 0u;
	if (!any_alt)
	{
		return false;
	}
	rules::CastOptions opts;
	opts.kicked = this->alt_cast_kicked_;
	opts.cast_back_face = this->alt_cast_back_face_;
	if (this->alt_cast_delve_count_ > 0u)
	{
		opts.delve_exile_indices =
			pick_graveyard_exile_indices(ps, this->alt_cast_delve_count_, std::nullopt);
	}
	if (this->alt_cast_convoke_count_ > 0u)
	{
		opts.convoke_perm_ids = pick_convoke_creature_ids(
			this->match_, this->catalog_, this->human_seat(), this->alt_cast_convoke_count_);
	}
	rules::CardDef eff_def =
		(opts.cast_back_face && has_mfc) ? rules::make_face_card_def(*def, *def->back_face) : *def;
	const bool needs_tgt = spell_effects_require_target(eff_def.effects) ||
						   (opts.kicked && spell_effects_require_target(def->kicked_effects));
	if (needs_tgt)
	{
		if (!spell_effects_require_target(eff_def.effects) && opts.kicked)
		{
			eff_def.effects = def->kicked_effects;
		}
		const auto legal = rules::legal_targets_for_card(this->match_, this->catalog_,
														 this->human_seat(), eff_def);
		if (legal.empty())
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("No legal targets", 1.6f);
			return true;
		}
		this->pending_alt_target_active_ = true;
		this->pending_alt_hand_idx_ = hand_index;
		this->pending_alt_cast_opts_ = std::move(opts);
		this->clear_self_target_confirm();
		this->show_toast("Pick target for spell", 2.0f);
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->mark_view_cache_dirty();
		return true;
	}
	const rules::MatchState pre_state = this->puzzle_mode_ ? this->match_ : rules::MatchState{};
	const bool ok =
		rules::cast_spell(this->match_, this->catalog_, this->human_seat(), hand_index, opts);
	this->session_->audio.play_sfx(ok ? SfxId::spell_cast : SfxId::ui_back);
	this->show_toast(ok ? ("Cast " + eff_def.name) : "Can't cast spell", 1.8f);
	if (ok)
	{
		this->record_puzzle_action_snapshot(pre_state);
		this->selected_hand_index_.reset();
		this->reset_alt_cast_for_hand(std::nullopt);
		this->auto_pass_timer_ = this->current_auto_pass_delay();
		this->enforce_puzzle_turn_limit();
		this->checkpoint_resume_state();
		this->check_match_finished();
		this->mark_view_cache_dirty();
	}
	return true;
}

bool DuelState::handle_alt_cast_tap(const labrador::Vector2F& pos)
{
	const DuelLayoutRects layout = this->current_layout();
	const auto& ps = this->match_.players[this->human_seat_idx()];
	const float strip_y = layout.hand_area.y + 1.0f;
	if (pos.y < strip_y || pos.y > strip_y + 18.0f)
	{
		return false;
	}
	// Right-edge ADV:N pill when adventure_exile is non-empty.
	if (!ps.adventure_exile.empty())
	{
		const labrador::RectangleF adv_rect(logical_width - 44.0f, strip_y, 40.0f, 16.0f);
		if (contains(adv_rect, pos))
		{
			this->adv_exile_picker_open_ = true;
			this->adv_exile_picker_page_ = 0;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->mark_view_cache_dirty();
			return true;
		}
	}
	if (!this->has_alt_cast_options_for_selected())
	{
		return false;
	}
	const std::size_t idx = *this->selected_hand_index_;
	if (this->alt_cast_last_hand_idx_ != idx)
	{
		this->reset_alt_cast_for_hand(idx);
	}
	const rules::CardDef* def = this->catalog_.find(ps.hand[idx]);
	if (def == nullptr)
	{
		return false;
	}
	float x = 4.0f;
	auto chip = [&x, strip_y](float w) -> labrador::RectangleF
	{
		const labrador::RectangleF r(x, strip_y, w, 16.0f);
		x += w + 3.0f;
		return r;
	};
	if (def->kicker_cost.has_value() && contains(chip(46.0f), pos))
	{
		this->alt_cast_kicked_ = !this->alt_cast_kicked_;
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->mark_view_cache_dirty();
		return true;
	}
	const bool has_mfc = (def->multi_face_kind == rules::MultiFaceKind::adventure ||
						  def->multi_face_kind == rules::MultiFaceKind::modal_dfc) &&
						 def->back_face.has_value();
	if (has_mfc && contains(chip(48.0f), pos))
	{
		this->alt_cast_back_face_ = !this->alt_cast_back_face_;
		this->session_->audio.play_sfx(SfxId::card_flip);
		this->mark_view_cache_dirty();
		return true;
	}
	if (def->has_delve && !ps.graveyard.empty() && contains(chip(46.0f), pos))
	{
		const std::size_t max_d = std::min<std::size_t>(ps.graveyard.size(), 6u);
		this->alt_cast_delve_count_ = (this->alt_cast_delve_count_ + 1u) % (max_d + 1u);
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->mark_view_cache_dirty();
		return true;
	}
	if (def->has_convoke)
	{
		const std::size_t max_c =
			pick_convoke_creature_ids(this->match_, this->catalog_, this->human_seat(), 6u).size();
		if (max_c > 0u && contains(chip(46.0f), pos))
		{
			this->alt_cast_convoke_count_ = (this->alt_cast_convoke_count_ + 1u) % (max_c + 1u);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->mark_view_cache_dirty();
			return true;
		}
	}
	return false;
}

bool DuelState::handle_adv_exile_overlay_tap(const labrador::Vector2F& pos)
{
	if (!this->adv_exile_picker_open_)
	{
		return false;
	}
	const auto& adv = this->match_.players[this->human_seat_idx()].adventure_exile;
	if (adv.empty())
	{
		this->adv_exile_picker_open_ = false;
		this->adv_exile_picker_page_ = 0;
		return true;
	}
	const std::size_t total = adv.size();
	const std::size_t total_pages = (total + adv_exile_items_per_page - 1u) / adv_exile_items_per_page;
	if (this->adv_exile_picker_page_ >= total_pages)
	{
		this->adv_exile_picker_page_ = 0;
	}
	const std::size_t start = this->adv_exile_picker_page_ * adv_exile_items_per_page;
	const std::size_t n = std::min(adv_exile_items_per_page, total - start);
	const bool paged = total_pages > 1u;
	const float frame_h = (paged ? 70.0f : 46.0f) + static_cast<float>(n) * 28.0f;
	const labrador::RectangleF frame =
		centered_modal_rect(224.0f, frame_h, this->view_height_, this->safe_top_,
							this->safe_bottom_);
	if (paged)
	{
		const float nav_y = frame.y + frame_h - 24.0f;
		const labrador::RectangleF prev_btn(frame.x + 12.0f, nav_y, 54.0f, 18.0f);
		const labrador::RectangleF next_btn(frame.x + frame.width - 66.0f, nav_y, 54.0f, 18.0f);
		if (contains(prev_btn, pos))
		{
			this->adv_exile_picker_page_ =
				(this->adv_exile_picker_page_ + total_pages - 1u) % total_pages;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->mark_view_cache_dirty();
			return true;
		}
		if (contains(next_btn, pos))
		{
			this->adv_exile_picker_page_ = (this->adv_exile_picker_page_ + 1u) % total_pages;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->mark_view_cache_dirty();
			return true;
		}
	}
	for (std::size_t row = 0; row < n; ++row)
	{
		const std::size_t i = start + row;
		const labrador::RectangleF btn(frame.x + 12.0f,
									   frame.y + 26.0f + static_cast<float>(row) * 28.0f,
									   frame.width - 24.0f, 24.0f);
		if (!contains(btn, pos))
		{
			continue;
		}
		this->adv_exile_picker_open_ = false;
		this->adv_exile_picker_page_ = 0;
		if (!rules::can_cast_adventure_exile(this->match_, this->catalog_, this->human_seat(), i))
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Can't cast right now", 1.6f);
			return true;
		}
		const rules::CardDef* def = this->catalog_.find(adv[i]);
		if (def != nullptr && spell_effects_require_target(def->effects))
		{
			const auto legal = rules::legal_targets_for_card(this->match_, this->catalog_,
															 this->human_seat(), *def);
			if (legal.empty())
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->show_toast("No legal targets", 1.6f);
				return true;
			}
			this->pending_adv_exile_target_active_ = true;
			this->pending_adv_exile_idx_ = i;
			this->clear_self_target_confirm();
			this->show_toast("Pick target", 1.8f);
			this->session_->audio.play_sfx(SfxId::ui_tap);
		}
		else
		{
			const rules::MatchState pre_state =
				this->puzzle_mode_ ? this->match_ : rules::MatchState{};
			const bool ok = rules::cast_adventure_exile(this->match_, this->catalog_,
														this->human_seat(), i);
			this->session_->audio.play_sfx(ok ? SfxId::spell_cast : SfxId::ui_back);
			this->show_toast(ok ? "Cast from adventure!" : "Can't cast", 1.6f);
			if (ok)
			{
				this->record_puzzle_action_snapshot(pre_state);
				this->auto_pass_timer_ = this->current_auto_pass_delay();
				this->enforce_puzzle_turn_limit();
				this->checkpoint_resume_state();
				this->check_match_finished();
			}
		}
		this->mark_view_cache_dirty();
		return true;
	}
	this->adv_exile_picker_open_ = false;
	this->adv_exile_picker_page_ = 0;
	this->session_->audio.play_sfx(SfxId::ui_back);
	this->mark_view_cache_dirty();
	return true;
}

bool DuelState::try_cast_escape_from_graveyard(std::size_t gy_idx)
{
	if (!rules::can_cast_escape(this->match_, this->catalog_, this->human_seat(), gy_idx))
	{
		return false;
	}
	const auto& ps = this->match_.players[this->human_seat_idx()];
	const rules::CardDef* def = this->catalog_.find(ps.graveyard[gy_idx]);
	if (def == nullptr)
	{
		return false;
	}
	rules::CastOptions opts;
	opts.escape_exile_indices = pick_graveyard_exile_indices(
		ps, static_cast<std::size_t>(std::max(0, def->escape_exile_count)), gy_idx);
	if (spell_effects_require_target(def->effects))
	{
		const auto legal =
			rules::legal_targets_for_card(this->match_, this->catalog_, this->human_seat(), *def);
		if (legal.empty())
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("No legal targets", 1.6f);
			return false;
		}
		this->modals_.close_kind(DuelModalKind::graveyard);
		this->pending_escape_target_active_ = true;
		this->pending_escape_gy_idx_ = gy_idx;
		this->pending_escape_opts_ = std::move(opts);
		this->clear_self_target_confirm();
		this->show_toast("Pick escape target", 2.0f);
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->mark_view_cache_dirty();
		return true;
	}
	const rules::MatchState pre_state = this->puzzle_mode_ ? this->match_ : rules::MatchState{};
	const bool ok =
		rules::cast_escape(this->match_, this->catalog_, this->human_seat(), gy_idx, opts);
	if (ok)
	{
		this->record_puzzle_action_snapshot(pre_state);
		this->modals_.close_kind(DuelModalKind::graveyard);
		this->session_->audio.play_sfx(SfxId::flashback_echo);
		this->show_toast("Escaped " + def->name, 1.8f);
		this->auto_pass_timer_ = this->current_auto_pass_delay();
		this->enforce_puzzle_turn_limit();
		this->checkpoint_resume_state();
		this->check_match_finished();
		this->mark_view_cache_dirty();
	}
	return ok;
}

void DuelState::toggle_inspector_face()
{
	InspectorModalData* insp = this->modals_.find<InspectorModalData>();
	if (insp == nullptr)
	{
		return;
	}
	const rules::CardDef* def = this->catalog_.find(insp->card_id);
	if (def == nullptr || def->multi_face_kind == rules::MultiFaceKind::none ||
		!def->back_face.has_value())
	{
		return;
	}
	this->inspector_show_back_face_ = !this->inspector_show_back_face_;
	const rules::CardDef shown =
		this->inspector_show_back_face_ ? rules::make_face_card_def(*def, *def->back_face) : *def;
	if (const labrador::RenderResources* resources =
			this->session_->app ? this->session_->app->render_resources() : nullptr)
	{
		insp->wrapped_rules = wrap_ui_text(*resources, route_accessible_font(this->session_->mono_font),
										   shown.rules_text, 218.0f, this->camera_.scale);
		insp->wrapped_flavor =
			wrap_ui_text(*resources, route_accessible_font(this->session_->small_font),
						 shown.flavor_text, 218.0f, this->camera_.scale);
	}
	this->inspector_scroll_ = 0.0f;
	this->session_->audio.play_sfx(SfxId::card_flip);
	this->mark_view_cache_dirty();
}

bool DuelState::is_review_replay_visible() const noexcept
{
	return !this->saved_replay_id_.empty() && !this->has_next_puzzle_result_action();
}

labrador::RectangleF DuelState::review_replay_btn_rect(const ResultOverlayLayout& rl) const noexcept
{
	if (this->skirmish_mode_)
	{
		return labrador::RectangleF(rl.frame.x + rl.frame.width - 86.0f, rl.frame.y - 24.0f, 86.0f,
									20.0f);
	}
	return rl.next_puzzle_btn;
}

void DuelState::open_saved_replay()
{
	if (this->saved_replay_id_.empty())
	{
		return;
	}
	this->session_->audio.play_sfx(SfxId::ui_tap);
	DuelState::set_pending_replay_id(this->saved_replay_id_);
	if (replay_launch_callback_slot())
	{
		replay_launch_callback_slot()(this->saved_replay_id_);
	}
	else if (this->context() != nullptr)
	{
		this->context()->push(
			std::make_unique<ReplayState>(this->session_, this->saved_replay_id_));
	}
	else
	{
		this->show_toast("Replay saved! View in Replays", 2.4f);
	}
}

void DuelState::draw_v5_overlays(labrador::DrawList& list,
								 const labrador::RenderResources& resources,
								 labrador::FontHandle mono_font, labrador::FontHandle small_font,
								 const DuelLayoutRects& layout, const PaletteColours& pal) const
{
	// 1. Loyalty Ally mini-chips (zero pixels drawn when neither side controls an ally).
	for (int seat = 0; seat < 2; ++seat)
	{
		for (const auto& [ally_id, rect] : this->compute_ally_chip_rects(seat, layout))
		{
			const rules::Permanent* p = rules::find_permanent(this->match_, ally_id);
			if (p == nullptr)
			{
				continue;
			}
			int attackers_here = 0;
			for (const rules::AttackerTarget& t : this->pending_attacker_ally_targets_)
			{
				if (t.ally_perm_id == ally_id)
				{
					++attackers_here;
				}
			}
			const labrador::Colour border =
				attackers_here > 0 ? pal.danger
								   : (p->loyalty_activated_this_turn ? pal.border : pal.accent);
			draw_panel(list, rect, border, pal.panel, 1.0f);
			const std::string lbl = "L:" + to_dec_str(p->loyalty_counters) +
									(attackers_here > 0 ? ("!" + to_dec_str(attackers_here))
														: std::string{});
			draw_centered_text(list, resources, small_font, rect, lbl, pal.accent);
		}
	}

	// 2. Compact Alt-Cast bar & ADV:N pill (only drawn when active).
	const auto& ps = this->match_.players[this->human_seat_idx()];
	const float strip_y = layout.hand_area.y + 1.0f;
	if (!ps.adventure_exile.empty())
	{
		const labrador::RectangleF adv_rect(logical_width - 44.0f, strip_y, 40.0f, 16.0f);
		draw_button(list, resources, small_font, adv_rect,
					"ADV:" + to_dec_str(ps.adventure_exile.size()), pal, true, false, true);
	}
	if (this->modals_.empty() && this->has_alt_cast_options_for_selected())
	{
		const std::size_t idx = *this->selected_hand_index_;
		const bool same = (this->alt_cast_last_hand_idx_ == idx);
		const rules::CardDef* def = this->catalog_.find(ps.hand[idx]);
		if (def != nullptr)
		{
			float x = 4.0f;
			auto draw_chip = [&](float w, std::string_view label, bool active)
			{
				draw_button(list, resources, small_font, labrador::RectangleF(x, strip_y, w, 16.0f),
							label, pal, true, active, active);
				x += w + 3.0f;
			};
			if (def->kicker_cost.has_value())
			{
				const bool on = same && this->alt_cast_kicked_;
				draw_chip(46.0f, on ? "KICK:ON" : "KICK:OF", on);
			}
			const bool has_mfc = (def->multi_face_kind == rules::MultiFaceKind::adventure ||
								  def->multi_face_kind == rules::MultiFaceKind::modal_dfc) &&
								 def->back_face.has_value();
			if (has_mfc)
			{
				const bool back = same && this->alt_cast_back_face_;
				draw_chip(48.0f, back ? "BACK" : "FRONT", back);
			}
			if (def->has_delve && !ps.graveyard.empty())
			{
				const std::size_t c = same ? this->alt_cast_delve_count_ : 0u;
				draw_chip(46.0f, "DLV:" + to_dec_str(c), c > 0u);
			}
			if (def->has_convoke &&
				!pick_convoke_creature_ids(this->match_, this->catalog_, this->human_seat(), 1u)
					 .empty())
			{
				const std::size_t c = same ? this->alt_cast_convoke_count_ : 0u;
				draw_chip(46.0f, "CNV:" + to_dec_str(c), c > 0u);
			}
		}
	}

	// 3. Loyalty Ability Picker overlay.
	if (this->loyalty_picker_perm_id_ >= 0)
	{
		if (const rules::Permanent* perm =
				rules::find_permanent(this->match_, this->loyalty_picker_perm_id_))
		{
			if (const rules::CardDef* def = this->catalog_.find(perm->card_id))
			{
				const std::size_t total = def->loyalty_abilities.size();
				const std::size_t total_pages =
					(total + loyalty_abilities_per_page - 1u) / loyalty_abilities_per_page;
				const std::size_t page =
					(this->loyalty_picker_page_ < total_pages) ? this->loyalty_picker_page_ : 0u;
				const std::size_t start = page * loyalty_abilities_per_page;
				const std::size_t n = std::min(loyalty_abilities_per_page, total - start);
				const bool paged = total_pages > 1u;
				const float frame_h = (paged ? 78.0f : 54.0f) + static_cast<float>(n) * 32.0f;
				const labrador::RectangleF frame = centered_modal_rect(
					236.0f, frame_h, this->view_height_, this->safe_top_, this->safe_bottom_);
				draw_panel(list, frame, pal.accent, pal.panel, 2.0f);
				std::string title = def->name;
				title += " [";
				append_dec(title, perm->loyalty_counters);
				title += ']';
				draw_centered_text(list, resources, mono_font,
								   labrador::RectangleF(frame.x + 8.0f, frame.y + 6.0f,
														frame.width - 16.0f, 18.0f),
								   title, pal.accent);
				for (std::size_t row = 0; row < n; ++row)
				{
					const std::size_t i = start + row;
					const auto& ab = def->loyalty_abilities[i];
					const bool ok = rules::can_activate_loyalty_ability(
						this->match_, this->catalog_, this->human_seat(), perm->instance_id, i);
					std::string tag;
					if (ab.loyalty_delta > 0)
					{
						tag += '+';
					}
					append_dec(tag, ab.loyalty_delta);
					tag += ": ";
					tag += ab.label.empty() ? std::string_view("Ability")
											: std::string_view(ab.label);
					draw_button(list, resources, small_font,
								labrador::RectangleF(frame.x + 12.0f,
													 frame.y + 30.0f +
														 static_cast<float>(row) * 32.0f,
													 frame.width - 24.0f, 26.0f),
								truncate_text(resources, small_font, tag, frame.width - 32.0f,
											  this->camera_.scale),
								pal, ok, false, ok);
				}
				if (paged)
				{
					const float nav_y = frame.y + frame_h - 24.0f;
					draw_button(list, resources, small_font,
								labrador::RectangleF(frame.x + 12.0f, nav_y, 56.0f, 18.0f), "PREV",
								pal, true, false, true);
					std::string pg;
					append_dec(pg, page + 1u);
					pg += '/';
					append_dec(pg, total_pages);
					draw_centered_text(list, resources, small_font,
									   labrador::RectangleF(frame.x + 72.0f, nav_y,
															frame.width - 144.0f, 18.0f),
									   pg, pal.text);
					draw_button(list, resources, small_font,
								labrador::RectangleF(frame.x + frame.width - 68.0f, nav_y, 56.0f,
													 18.0f),
								"NEXT", pal, true, false, true);
				}
			}
		}
	}

	// 4. Adventure Exile Picker overlay.
	if (this->adv_exile_picker_open_ && !ps.adventure_exile.empty())
	{
		const std::size_t total = ps.adventure_exile.size();
		const std::size_t total_pages =
			(total + adv_exile_items_per_page - 1u) / adv_exile_items_per_page;
		const std::size_t page =
			(this->adv_exile_picker_page_ < total_pages) ? this->adv_exile_picker_page_ : 0u;
		const std::size_t start = page * adv_exile_items_per_page;
		const std::size_t n = std::min(adv_exile_items_per_page, total - start);
		const bool paged = total_pages > 1u;
		const float frame_h = (paged ? 70.0f : 46.0f) + static_cast<float>(n) * 28.0f;
		const labrador::RectangleF frame = centered_modal_rect(
			224.0f, frame_h, this->view_height_, this->safe_top_, this->safe_bottom_);
		draw_panel(list, frame, pal.accent, pal.panel, 2.0f);
		draw_centered_text(
			list, resources, mono_font,
			labrador::RectangleF(frame.x + 8.0f, frame.y + 4.0f, frame.width - 16.0f, 18.0f),
			"ADVENTURE EXILE", pal.accent);
		for (std::size_t row = 0; row < n; ++row)
		{
			const std::size_t i = start + row;
			const rules::CardDef* def = this->catalog_.find(ps.adventure_exile[i]);
			const bool ok = rules::can_cast_adventure_exile(this->match_, this->catalog_,
															this->human_seat(), i);
			draw_button(
				list, resources, small_font,
				labrador::RectangleF(frame.x + 12.0f,
									 frame.y + 26.0f + static_cast<float>(row) * 28.0f,
									 frame.width - 24.0f, 24.0f),
				truncate_text(resources, small_font,
							  def != nullptr ? def->name : ps.adventure_exile[i],
							  frame.width - 32.0f, this->camera_.scale),
				pal, ok, false, ok);
		}
		if (paged)
		{
			const float nav_y = frame.y + frame_h - 24.0f;
			draw_button(list, resources, small_font,
						labrador::RectangleF(frame.x + 12.0f, nav_y, 54.0f, 18.0f), "PREV", pal,
						true, false, true);
			std::string pg;
			append_dec(pg, page + 1u);
			pg += '/';
			append_dec(pg, total_pages);
			draw_centered_text(list, resources, small_font,
							   labrador::RectangleF(frame.x + 70.0f, nav_y, frame.width - 140.0f,
													18.0f),
							   pg, pal.text);
			draw_button(list, resources, small_font,
						labrador::RectangleF(frame.x + frame.width - 66.0f, nav_y, 54.0f, 18.0f),
						"NEXT", pal, true, false, true);
		}
	}
}
} // namespace manaclub::game
