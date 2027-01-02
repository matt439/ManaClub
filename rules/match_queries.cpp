#include "rules/internal/match_internal.h"
#include "rules/match.h"
#include "rules/view.h"
#include <algorithm>
#include <cstdint>
#include <limits>

namespace manaclub::rules
{
using namespace internal;

namespace
{
	int clamp_ward_total(std::int64_t value) noexcept
	{
		if (value <= 0)
		{
			return 0;
		}
		constexpr std::int64_t max_int = static_cast<std::int64_t>(std::numeric_limits<int>::max());
		return static_cast<int>(std::min(value, max_int));
	}

	bool is_creature_token_card(const CardCatalog& catalog, std::string_view token_card_id) noexcept
	{
		const CardDef* tdef = catalog.find(token_card_id);
		if (tdef == nullptr)
		{
			return true;
		}
		return tdef->type != CardType::land && !is_support_card(*tdef);
	}

	enum class OpenManaCastSource : std::uint8_t
	{
		hand,
		graveyard_flashback,
		graveyard_escape,
		adventure_exile,
	};

	bool can_afford_cast_with_open_mana(const MatchState& state, const CardCatalog& catalog,
										int player, std::size_t zone_index,
										OpenManaCastSource source)
	{
		const PlayerState& current = state.players[static_cast<std::size_t>(player)];
		const bool from_gy = (source == OpenManaCastSource::graveyard_flashback ||
							  source == OpenManaCastSource::graveyard_escape);
		const bool from_adv = (source == OpenManaCastSource::adventure_exile);
		const auto& zone = from_gy ? current.graveyard : (from_adv ? current.adventure_exile
																   : current.hand);
		if (zone_index >= zone.size())
		{
			return false;
		}
		const CardDef* def = catalog.find(zone[zone_index]);
		if (def == nullptr)
		{
			return false;
		}
		const ManaCost* base_cost_ptr = &def->cost;
		if (source == OpenManaCastSource::hand)
		{
			if (diagnose_cast_block(state, catalog, player, zone_index, false) !=
				CastBlockReason::insufficient_mana)
			{
				return false;
			}
		}
		else if (source == OpenManaCastSource::graveyard_flashback)
		{
			if (diagnose_cast_block(state, catalog, player, zone_index, true) !=
				CastBlockReason::insufficient_mana)
			{
				return false;
			}
			if (!def->flashback_cost.has_value())
			{
				return false;
			}
			base_cost_ptr = &*def->flashback_cost;
		}
		else
		{
			if (def->type == CardType::land)
			{
				return false;
			}
			const bool is_instant_speed =
				def->type == CardType::instant || def->keywords.has(Keyword::flash);
			if (!is_instant_speed &&
				(state.active_player != player || !state.stack.empty() ||
				 (state.phase != Phase::main_1 && state.phase != Phase::main_2)))
			{
				return false;
			}
			if (source == OpenManaCastSource::graveyard_escape)
			{
				if (!def->escape_cost.has_value())
				{
					return false;
				}
				const std::size_t need =
					1u + static_cast<std::size_t>(std::max(0, def->escape_exile_count));
				if (current.graveyard.size() < need ||
					can_cast_escape(state, catalog, player, zone_index))
				{
					return false;
				}
				base_cost_ptr = &*def->escape_cost;
			}
			else if (can_cast_adventure_exile(state, catalog, player, zone_index))
			{
				return false;
			}
			if (def->type == CardType::creature && !has_slot_for_creature(state, catalog, player) &&
				!sacrifice_frees_creature_slot(state, catalog, player, def->additional_cost))
			{
				return false;
			}
			if (def->type == CardType::ally && !has_slot_for_ally(state, catalog, player))
			{
				return false;
			}
			if ((def->type == CardType::artifact ||
				 (def->type == CardType::enchantment && !def->is_aura)) &&
				!has_slot_for_support(state, catalog, player))
			{
				return false;
			}
			if (def->additional_cost.kind == AdditionalCostKind::sacrifice_creature &&
				count_friendly_creatures(state, catalog, player) <
					std::max(1, def->additional_cost.count))
			{
				return false;
			}
			if (def->additional_cost.kind == AdditionalCostKind::discard_card &&
				current.hand.size() < static_cast<std::size_t>(std::max(1, def->additional_cost.count)))
			{
				return false;
			}
		}

		const int req_sac = (def->additional_cost.kind == AdditionalCostKind::sacrifice_creature)
								? std::max(1, def->additional_cost.count)
								: 0;
		const int max_creature_sacs =
			(req_sac > 0) ? std::max(0, count_friendly_creatures(state, catalog, player) - req_sac)
						  : std::numeric_limits<int>::max();

		CandidateCastCostOptions opts;
		if (from_gy)
		{
			opts.excluded_gy_index = zone_index;
		}
		return for_each_candidate_cast_cost(
			state, catalog, player, *def, *base_cost_ptr, opts,
			[&](const ManaCost& total, const Target&, const Target&, bool)
			{
				return can_afford_with_open_mana(state, catalog, player, total, 0, false, false,
												 max_creature_sacs);
			});
	}
} // namespace

namespace internal
{
	const CardDef* resolve_permanent_def(const Permanent& perm, const CardCatalog& catalog,
										 std::optional<CardDef>& transformed_buf)
	{
		const CardDef* base = catalog.find(perm.card_id);
		if (base == nullptr)
		{
			return nullptr;
		}
		if (perm.transformed && base->back_face.has_value())
		{
			transformed_buf.emplace(make_face_card_def(*base, *base->back_face));
			return &*transformed_buf;
		}
		return base;
	}

	bool sacrifice_frees_creature_slot(const MatchState& state, const CardCatalog& catalog,
									   int player, const AdditionalCostDef& add_cost) noexcept
	{
		if (add_cost.kind != AdditionalCostKind::sacrifice_creature || player < 0 || player > 1)
		{
			return false;
		}
		const int req = std::max(1, add_cost.count);
		int total_creatures = 0;
		int min_slot_count = 0;
		for (std::size_t i = 0; i < state.battlefield.size(); ++i)
		{
			const Permanent& perm = state.battlefield[i];
			if (perm.controller != player)
			{
				continue;
			}
			std::optional<CardDef> pdef_buf;
			const CardDef* pdef = resolve_permanent_def(perm, catalog, pdef_buf);
			if (pdef == nullptr || pdef->type != CardType::creature)
			{
				continue;
			}
			++total_creatures;
			if (!perm.is_token)
			{
				min_slot_count = 1;
				continue;
			}
			bool already_counted = false;
			for (std::size_t j = 0; j < i; ++j)
			{
				const Permanent& prev = state.battlefield[j];
				if (prev.controller == player && prev.is_token && prev.card_id == perm.card_id)
				{
					already_counted = true;
					break;
				}
			}
			if (already_counted)
			{
				continue;
			}
			int stack_count = 0;
			for (std::size_t j = i; j < state.battlefield.size(); ++j)
			{
				const Permanent& other = state.battlefield[j];
				if (other.controller == player && other.is_token && other.card_id == perm.card_id)
				{
					++stack_count;
				}
			}
			if (min_slot_count == 0 || stack_count < min_slot_count)
			{
				min_slot_count = stack_count;
			}
		}
		return total_creatures >= req && min_slot_count > 0 && min_slot_count <= req;
	}

	bool has_slot_for_token_with_sac(const MatchState& state, const CardCatalog& catalog,
									 int player, std::string_view token_card_id,
									 const AdditionalCostDef* add_cost) noexcept
	{
		if (has_slot_for_token(state, catalog, player, token_card_id))
		{
			return true;
		}
		return add_cost != nullptr && is_creature_token_card(catalog, token_card_id) &&
			   sacrifice_frees_creature_slot(state, catalog, player, *add_cost);
	}

	bool is_valid_phase(Phase phase) noexcept
	{
		return static_cast<unsigned>(phase) <= static_cast<unsigned>(Phase::cleanup);
	}

	bool is_valid_auto_pass_mode(AutoPassMode mode) noexcept
	{
		switch (mode)
		{
		case AutoPassMode::smart_auto:
		case AutoPassMode::hold_priority_once:
		case AutoPassMode::pass_to_end:
			return true;
		}
		return false;
	}

	bool set_phase_stop_impl(MatchState& state, int player, Phase phase, bool own_turn,
							 bool enabled)
	{
		if (player < 0 || player > 1 || match_over(state) || !is_valid_phase(phase))
		{
			return false;
		}
		state.player_controls[static_cast<std::size_t>(player)].phase_stops.set_stop(
			phase, own_turn, enabled);
		MatchCommand cmd;
		cmd.turn_number = state.turn_number;
		cmd.phase = state.phase;
		cmd.kind = CommandKind::set_phase_stop;
		cmd.player = player;
		cmd.target_phase = phase;
		cmd.own_turn = own_turn;
		cmd.flag = enabled;
		record_command(state, std::move(cmd));
		return true;
	}

	bool set_auto_pass_mode_impl(MatchState& state, int player, AutoPassMode mode)
	{
		if (player < 0 || player > 1 || match_over(state) || !is_valid_auto_pass_mode(mode))
		{
			return false;
		}
		state.player_controls[static_cast<std::size_t>(player)].auto_pass_mode = mode;
		MatchCommand cmd;
		cmd.turn_number = state.turn_number;
		cmd.phase = state.phase;
		cmd.kind = CommandKind::set_auto_pass_mode;
		cmd.player = player;
		cmd.auto_pass_mode = mode;
		record_command(state, std::move(cmd));
		return true;
	}

	int saga_max_chapter(const CardDef& def) noexcept
	{
		int max_ch = 0;
		for (const SagaChapterDef& ch : def.saga_chapters)
		{
			if (ch.chapter > max_ch)
			{
				max_ch = ch.chapter;
			}
		}
		return max_ch;
	}

	const SagaChapterDef* find_saga_chapter(const CardDef& def, int chapter) noexcept
	{
		for (const SagaChapterDef& ch : def.saga_chapters)
		{
			if (ch.chapter == chapter)
			{
				return &ch;
			}
		}
		return nullptr;
	}

	bool has_pending_saga_chapter(const MatchState& state, int permanent_id) noexcept
	{
		for (const StackItem& item : state.stack)
		{
			if (item.kind == StackItemKind::triggered_ability && item.saga_chapter > 0 &&
				item.source_permanent_id == permanent_id)
			{
				return true;
			}
		}
		for (const PendingTrigger& trig : state.pending_triggers)
		{
			if (trig.saga_chapter > 0 && trig.source_permanent_id == permanent_id)
			{
				return true;
			}
		}
		if (const PendingScry* scry = state.pending_scry();
			scry != nullptr && scry->after_source_permanent_id == permanent_id)
		{
			return true;
		}
		if (const PendingDiscard* discard = state.pending_discard();
			discard != nullptr && discard->after_source_permanent_id == permanent_id)
		{
			return true;
		}
		if (const PendingSacrifice* sacrifice = state.pending_sacrifice();
			sacrifice != nullptr && sacrifice->after_source_permanent_id == permanent_id)
		{
			return true;
		}
		if (const PendingLandFetch* fetch = state.pending_land_fetch();
			fetch != nullptr && fetch->after_source_permanent_id == permanent_id)
		{
			return true;
		}
		return false;
	}

	PendingTrigger make_saga_pending_trigger(const Permanent& perm, const SagaChapterDef& ch)
	{
		PendingTrigger pending;
		pending.controller = perm.controller;
		pending.source_card_id = perm.card_id;
		pending.source_permanent_id = perm.instance_id;
		pending.event = TriggerEvent::when_enters;
		pending.saga_chapter = ch.chapter;
		if (!ch.effects.empty())
		{
			pending.effect = ch.effects.front();
			if (ch.effects.size() > 1)
			{
				pending.extra_effects.assign(ch.effects.begin() + 1, ch.effects.end());
			}
		}
		return pending;
	}

	std::vector<SpellEffect> mode_effects(const CardDef& def, int chosen_mode)
	{
		if (!def.modal_options.empty() && chosen_mode >= 0 &&
			static_cast<std::size_t>(chosen_mode) < def.modal_options.size())
		{
			const ModalOption& mode = def.modal_options[static_cast<std::size_t>(chosen_mode)];
			return mode.effects;
		}
		return def.effects;
	}

	bool effects_contain_fight(std::span<const SpellEffect> eff_list) noexcept
	{
		for (const SpellEffect& eff : eff_list)
		{
			if (eff.kind == EffectKind::fight)
			{
				return true;
			}
		}
		return false;
	}

	const SpellEffect*
	primary_targeted_effect_in_list(std::span<const SpellEffect> eff_list) noexcept
	{
		for (const SpellEffect& eff : eff_list)
		{
			if (effect_requires_target(eff))
			{
				return &eff;
			}
		}
		return eff_list.empty() ? nullptr : &eff_list.front();
	}

	int count_friendly_creatures(const MatchState& state, const CardCatalog& catalog,
								 int player) noexcept
	{
		int count = 0;
		for (const Permanent& perm : state.battlefield)
		{
			if (perm.controller != player)
			{
				continue;
			}
			std::optional<CardDef> pdef_buf;
			const CardDef* pdef = resolve_permanent_def(perm, catalog, pdef_buf);
			if (pdef != nullptr && pdef->type == CardType::creature)
			{
				++count;
			}
		}
		return count;
	}

	bool is_basic_land_card(const CardDef& def) noexcept
	{
		if (def.type != CardType::land || def.enters_tapped)
		{
			return false;
		}
		const auto colors = card_mana_colors(def);
		if (colors.size() != 1)
		{
			return false;
		}
		return !card_has_subtype(def, "Nonbasic");
	}

	bool card_effects_contain_fight(const CardDef& card) noexcept
	{
		for (const SpellEffect& eff : card.effects)
		{
			if (eff.kind == EffectKind::fight)
			{
				return true;
			}
		}
		return false;
	}

	EffectTarget resolve_effect_target(const SpellEffect& effect) noexcept
	{
		if (effect.target != EffectTarget::default_target)
		{
			return effect.target;
		}
		if (effect.kind == EffectKind::deal_damage)
		{
			return EffectTarget::any;
		}
		return EffectTarget::creature;
	}

	bool is_aura_card(const CardDef& card) noexcept
	{
		return card.type == CardType::enchantment && card.is_aura;
	}

	bool is_equipment_card(const CardDef& card) noexcept
	{
		return card.type == CardType::artifact && card.is_equipment;
	}

	bool is_support_card(const CardDef& card) noexcept
	{
		return card.type == CardType::artifact || card.type == CardType::enchantment;
	}

	bool is_targetable_permanent_by(const MatchState& state, const CardCatalog& catalog,
									int controller, const Permanent& perm,
									const CardDef* source_def) noexcept
	{
		const EffectiveStats stats = effective_stats(state, perm, catalog);
		if (source_matches_protection(stats.protection_colors, source_def))
		{
			return false;
		}
		if (perm.controller == controller)
		{
			return true;
		}
		return !stats.keywords.has(Keyword::hexproof);
	}

	const EmblemDef* find_emblem(const MatchState& state, int player,
								 std::string_view emblem_id) noexcept
	{
		if (player < 0 || player > 1)
		{
			return nullptr;
		}
		const auto& emblems =
			state.config.overrides.sides[static_cast<std::size_t>(player)].emblems;
		for (const EmblemDef& emblem : emblems)
		{
			if (emblem.id == emblem_id)
			{
				return &emblem;
			}
		}
		if (emblem_id == "emblem")
		{
			for (const EmblemDef& emblem : emblems)
			{
				if (emblem.id.empty())
				{
					return &emblem;
				}
			}
		}
		return nullptr;
	}

	std::string trigger_source_label(const MatchState& state, const CardCatalog& catalog,
									 int controller, const std::string& source_card_id)
	{
		// Prefer catalog cards when an emblem ID collides with a card ID;
		// emblem triggers carry is_emblem_source/source_label explicitly.
		if (const CardDef* def = catalog.find(source_card_id))
		{
			return def->name;
		}
		if (const EmblemDef* emblem = find_emblem(state, controller, source_card_id))
		{
			if (!emblem->label.empty())
			{
				return emblem->label;
			}
			if (!emblem->id.empty())
			{
				return emblem->id;
			}
			return "Emblem";
		}
		return source_card_id;
	}

	bool static_buff_applies(const StaticBuffDef& buff, int source_controller,
							 int source_instance_id, const Permanent& target,
							 const CardDef& target_def) noexcept
	{
		if (target_def.type != CardType::creature)
		{
			return false;
		}
		if (!card_has_subtype(target_def, buff.subtype))
		{
			return false;
		}
		switch (buff.scope)
		{
		case StaticBuffScope::friendly_creatures:
			return target.controller == source_controller;
		case StaticBuffScope::other_friendly_creatures:
			return target.controller == source_controller &&
				   target.instance_id != source_instance_id;
		case StaticBuffScope::all_creatures:
			return true;
		case StaticBuffScope::opponent_creatures:
			return target.controller != source_controller;
		}
		return false;
	}

	const SpellEffect* primary_targeted_effect(const std::vector<SpellEffect>& multi) noexcept
	{
		for (const SpellEffect& eff : multi)
		{
			if (effect_requires_target(eff))
			{
				return &eff;
			}
		}
		return multi.empty() ? nullptr : &multi.front();
	}

	SpellEffect aura_target_effect(const CardDef& card) noexcept
	{
		SpellEffect eff;
		eff.kind = EffectKind::buff_until_eot;
		eff.target = (card.aura_target == EffectTarget::friendly_creature)
						 ? EffectTarget::friendly_creature
						 : EffectTarget::creature;
		return eff;
	}
} // namespace internal

CardDef effective_card_def(const Permanent& perm, const CardCatalog& catalog)
{
	const CardDef* base = catalog.find(perm.card_id);
	if (base == nullptr)
	{
		return {};
	}
	if (perm.transformed && base->back_face.has_value())
	{
		return make_face_card_def(*base, *base->back_face);
	}
	return *base;
}

bool match_over(const MatchState& state) noexcept
{
	return state.winner.has_value() || state.is_draw;
}

const Permanent* find_permanent(const MatchState& state, int instance_id) noexcept
{
	for (const Permanent& perm : state.battlefield)
	{
		if (perm.instance_id == instance_id)
		{
			return &perm;
		}
	}
	return nullptr;
}

Permanent* find_permanent(MatchState& state, int instance_id) noexcept
{
	for (Permanent& perm : state.battlefield)
	{
		if (perm.instance_id == instance_id)
		{
			return &perm;
		}
	}
	return nullptr;
}

std::optional<std::size_t> find_graveyard_target_index(const MatchState& state, int player,
													   int target_id) noexcept
{
	if (player < 0 || player > 1)
	{
		return std::nullopt;
	}
	return find_graveyard_index_by_target(state.players[static_cast<std::size_t>(player)],
										  target_id);
}

int effective_power(const Permanent& perm, const CardDef& def) noexcept
{
	return std::max(0,
					def.power + perm.plus_one_counters - perm.minus_one_counters + perm.temp_power);
}

int effective_toughness(const Permanent& perm, const CardDef& def) noexcept
{
	return def.toughness + perm.plus_one_counters - perm.minus_one_counters + perm.temp_toughness;
}

BattlefieldSnapshot BattlefieldSnapshot::build_excluding(const MatchState& state,
														 const CardCatalog& catalog,
														 std::span<const int> excluded_ids)
{
	BattlefieldSnapshot snap;
	auto is_excluded = [excluded_ids](int id) noexcept
	{
		for (const int ex : excluded_ids)
		{
			if (ex == id)
			{
				return true;
			}
		}
		return false;
	};

	const std::size_t bf_size = state.battlefield.size();
	const bool use_overflow = (bf_size > inline_capacity);
	if (use_overflow)
	{
		snap.overflow_entries.reserve(bf_size);
	}

	// Record indices of attachments and static-buff sources so passes 2 and 3
	// touch only active modifiers instead of scanning all B^2 pairs.
	// Accumulate ward_cost in int64_t across all modifiers and clamp once at the end.
	std::array<std::int64_t, inline_capacity> inline_ward{};
	std::vector<std::int64_t> overflow_ward;
	if (use_overflow)
	{
		overflow_ward.reserve(bf_size);
	}
	std::array<std::size_t, inline_capacity> inline_attachments{};
	std::array<std::size_t, inline_capacity> inline_lords{};
	std::size_t attachment_count = 0;
	std::size_t lord_count = 0;
	std::vector<std::size_t> overflow_attachments;
	std::vector<std::size_t> overflow_lords;

	for (const Permanent& perm : state.battlefield)
	{
		if (!excluded_ids.empty() && is_excluded(perm.instance_id))
		{
			continue;
		}
		const CardDef* base_def = catalog.find(perm.card_id);
		if (base_def == nullptr)
		{
			continue;
		}
		const CardDef* def = base_def;
		if (perm.transformed && base_def->back_face.has_value())
		{
			auto projected =
				std::make_unique<CardDef>(make_face_card_def(*base_def, *base_def->back_face));
			def = projected.get();
			snap.transformed_defs.push_back(std::move(projected));
		}
		const bool aura = is_aura_card(*def);
		// Attached auras whose host left combat/battlefield drop off in SBA.
		if (!excluded_ids.empty() && aura && perm.attached_to != 0 && is_excluded(perm.attached_to))
		{
			continue;
		}

		SnapshotEntry entry;
		entry.perm = &perm;
		entry.def = def;
		entry.is_creature = (def->type == CardType::creature);
		entry.is_land = (def->type == CardType::land);
		entry.is_equipment = is_equipment_card(*def);
		entry.is_aura = aura;
		entry.is_ally = (def->type == CardType::ally);
		entry.power =
			def->power + perm.plus_one_counters - perm.minus_one_counters + perm.temp_power;
		entry.toughness =
			def->toughness + perm.plus_one_counters - perm.minus_one_counters + perm.temp_toughness;
		if (state.config.has_modifier(ModifierFlag::emblem_power) && entry.is_creature)
		{
			entry.power += 1;
			entry.toughness += 1;
		}
		entry.keywords = def->keywords;
		entry.keywords.bits |= perm.keyword_counters.bits;
		entry.keywords.bits |= perm.temp_keywords.bits;
		entry.protection_colors = def->protection_colors;
		const std::int64_t base_ward =
			(def->ward_cost > 0) ? static_cast<std::int64_t>(def->ward_cost) : 0;
		entry.ward_cost = 0;

		std::size_t idx = 0;
		if (use_overflow)
		{
			idx = snap.overflow_entries.size();
			snap.overflow_entries.push_back(entry);
			overflow_ward.push_back(base_ward);
		}
		else
		{
			idx = snap.entry_count++;
			snap.inline_entries[idx] = entry;
			inline_ward[idx] = base_ward;
		}

		if (perm.attached_to != 0 && (entry.is_equipment || entry.is_aura))
		{
			if (attachment_count < inline_capacity)
			{
				inline_attachments[attachment_count++] = idx;
			}
			else
			{
				overflow_attachments.push_back(idx);
			}
		}
		if (!def->static_buffs.empty())
		{
			if (lord_count < inline_capacity)
			{
				inline_lords[lord_count++] = idx;
			}
			else
			{
				overflow_lords.push_back(idx);
			}
		}
	}

	std::span<SnapshotEntry> entries = snap.mutable_entries();
	std::span<std::int64_t> ward_totals =
		use_overflow ? std::span<std::int64_t>(overflow_ward)
					 : std::span<std::int64_t>(inline_ward.data(), snap.entry_count);

	auto apply_attachment = [&entries, &ward_totals](std::size_t att_idx) noexcept
	{
		const SnapshotEntry& att = entries[att_idx];
		const int host_id = att.perm->attached_to;
		for (std::size_t ti = 0; ti < entries.size(); ++ti)
		{
			SnapshotEntry& target = entries[ti];
			if (target.perm->instance_id == host_id)
			{
				target.power += att.def->grants_power;
				target.toughness += att.def->grants_toughness;
				target.keywords.bits |= att.def->grants_keywords.bits;
				target.protection_colors.bits |= att.def->grants_protection_colors.bits;
				ward_totals[ti] += static_cast<std::int64_t>(att.def->grants_ward_cost);
				break;
			}
		}
	};

	for (std::size_t i = 0; i < attachment_count; ++i)
	{
		apply_attachment(inline_attachments[i]);
	}
	for (const std::size_t idx : overflow_attachments)
	{
		apply_attachment(idx);
	}

	auto apply_lord = [&entries, &ward_totals](std::size_t lord_idx) noexcept
	{
		const SnapshotEntry& lord = entries[lord_idx];
		for (const StaticBuffDef& buff : lord.def->static_buffs)
		{
			for (std::size_t ti = 0; ti < entries.size(); ++ti)
			{
				SnapshotEntry& target = entries[ti];
				if (!target.is_creature)
				{
					continue;
				}
				if (static_buff_applies(buff, lord.perm->controller, lord.perm->instance_id,
										*target.perm, *target.def))
				{
					target.power += buff.power_delta;
					target.toughness += buff.toughness_delta;
					target.keywords.bits |= buff.keywords.bits;
					target.protection_colors.bits |= buff.protection_colors.bits;
					ward_totals[ti] += static_cast<std::int64_t>(buff.ward_delta);
				}
			}
		}
	};

	for (std::size_t i = 0; i < lord_count; ++i)
	{
		apply_lord(inline_lords[i]);
	}
	for (const std::size_t idx : overflow_lords)
	{
		apply_lord(idx);
	}

	for (int side = 0; side < 2; ++side)
	{
		const auto& emblems = state.config.overrides.sides[static_cast<std::size_t>(side)].emblems;
		for (const EmblemDef& emblem : emblems)
		{
			for (const StaticBuffDef& buff : emblem.static_buffs)
			{
				for (std::size_t ti = 0; ti < entries.size(); ++ti)
				{
					SnapshotEntry& target = entries[ti];
					if (!target.is_creature)
					{
						continue;
					}
					if (static_buff_applies(buff, side, 0, *target.perm, *target.def))
					{
						target.power += buff.power_delta;
						target.toughness += buff.toughness_delta;
						target.keywords.bits |= buff.keywords.bits;
						target.protection_colors.bits |= buff.protection_colors.bits;
						ward_totals[ti] += static_cast<std::int64_t>(buff.ward_delta);
					}
				}
			}
		}
	}

	for (std::size_t i = 0; i < entries.size(); ++i)
	{
		entries[i].power = std::max(0, entries[i].power);
		entries[i].ward_cost = clamp_ward_total(ward_totals[i]);
	}

	return snap;
}

void copy_for_sim(const MatchState& src, MatchState& dst)
{
	if (&src == &dst)
	{
		dst.record_log = false;
		dst.action_log.clear();
		dst.record_commands = false;
		dst.command_log.clear();
		dst.record_events = false;
		dst.events.clear();
		for (PlayerControlState& dc : dst.player_controls)
		{
			dc.manual_tapped_lands.clear();
			dc.manual_tapped_colors.clear();
			dc.manual_mana_taps.clear();
			dc.undo_stack.clear();
			dc.phase_stops.clear();
			dc.auto_pass_mode = AutoPassMode::smart_auto;
		}
		return;
	}
	for (std::size_t p = 0; p < 2; ++p)
	{
		const PlayerState& sp = src.players[p];
		PlayerState& dp = dst.players[p];
		dp.life = sp.life;
		dp.library = sp.library;
		dp.hand = sp.hand;
		dp.graveyard = sp.graveyard;
		dp.graveyard_ids = sp.graveyard_ids;
		dp.exile = sp.exile;
		dp.adventure_exile = sp.adventure_exile;
		dp.mana_pool = sp.mana_pool;
		dp.lands_played_this_turn = sp.lands_played_this_turn;
		dp.lost_by_empty_draw = sp.lost_by_empty_draw;
		dp.mulligans_taken = sp.mulligans_taken;
		dp.mulligan_kept = sp.mulligan_kept;
		dp.bottom_cards_needed = sp.bottom_cards_needed;
		PlayerControlState& dc = dst.player_controls[p];
		dc.manual_tapped_lands.clear();
		dc.manual_tapped_colors.clear();
		dc.manual_mana_taps.clear();
		dc.undo_stack.clear();
		dc.phase_stops.clear();
		dc.auto_pass_mode = AutoPassMode::smart_auto;
	}
	dst.battlefield = src.battlefield;
	dst.stack = src.stack;
	dst.pending_triggers = src.pending_triggers;
	dst.pending_choice = src.pending_choice;
	dst.pending_emblem = src.pending_emblem;
	dst.combat.attackers = src.combat.attackers;
	dst.combat.attacker_ally_targets = src.combat.attacker_ally_targets;
	dst.combat.blocks = src.combat.blocks;
	dst.combat.blocked_attackers = src.combat.blocked_attackers;
	dst.combat.dealt_first_strike = src.combat.dealt_first_strike;
	dst.combat.attackers_declared = src.combat.attackers_declared;
	dst.combat.blockers_declared = src.combat.blockers_declared;
	dst.combat.blocker_order_declared = src.combat.blocker_order_declared;
	dst.combat.unordered_attackers = src.combat.unordered_attackers;
	dst.combat.prevent_combat_damage = src.combat.prevent_combat_damage;
	dst.active_player = src.active_player;
	dst.priority_player = src.priority_player;
	dst.consecutive_passes = src.consecutive_passes;
	dst.starting_player = src.starting_player;
	dst.turn_number = src.turn_number;
	dst.phase = src.phase;
	dst.winner = src.winner;
	dst.is_draw = src.is_draw;
	dst.rng_state = src.rng_state;
	dst.next_instance_id = src.next_instance_id;
	dst.next_stack_id = src.next_stack_id;
	dst.triggers_queued_this_turn = src.triggers_queued_this_turn;
	dst.config = src.config;
	dst.stats = src.stats;
	dst.record_log = false;
	dst.action_log.clear();
	dst.initial_seed = src.initial_seed;
	dst.next_command_seq = src.next_command_seq;
	dst.record_commands = false;
	dst.command_log.clear();
	dst.record_events = false;
	dst.events.clear();
	dst.next_event_seq = src.next_event_seq;
}

PlayerMatchView make_player_view(const MatchState& state, int viewer, const CardCatalog* catalog)
{
	validate_player_index(viewer);
	const int opp = 1 - viewer;
	const PlayerState& me = state.players[static_cast<std::size_t>(viewer)];
	const PlayerState& them = state.players[static_cast<std::size_t>(opp)];

	PlayerMatchView view;
	view.viewer = viewer;
	view.active_player = state.active_player;
	view.priority_player = state.priority_player;
	view.starting_player = state.starting_player;
	view.turn_number = state.turn_number;
	view.phase = state.phase;
	view.winner = state.winner;
	view.is_draw = state.is_draw;
	view.own_hand = me.hand;
	view.own_library_size = me.library.size();
	view.opponent_hand_size = them.hand.size();
	view.opponent_library_size = them.library.size();
	if (catalog != nullptr)
	{
		for (const std::string& cid : me.library)
		{
			const CardDef* def = catalog->find(cid);
			if (def != nullptr && is_basic_land_card(*def))
			{
				view.own_library_has_basic_land = true;
				break;
			}
		}
	}
	for (std::size_t p = 0; p < 2; ++p)
	{
		const PlayerState& ps = state.players[p];
		view.life[p] = ps.life;
		view.graveyards[p] = ps.graveyard;
		view.graveyard_ids[p] = ps.graveyard_ids;
		view.exiles[p] = ps.exile;
		view.adventure_exiles[p] = ps.adventure_exile;
		view.mana_pools[p] = ps.mana_pool;
		view.lands_played_this_turn[p] = ps.lands_played_this_turn;
	}
	view.battlefield = state.battlefield;
	view.stack = state.stack;
	view.pending_triggers = state.pending_triggers;
	view.combat = state.combat;
	view.pending_choice = state.pending_choice;
	if (view.pending_choice.has_value())
	{
		if (PendingScry* scry = std::get_if<PendingScry>(&*view.pending_choice);
			scry != nullptr && scry->player != viewer)
		{
			scry->cards.clear();
		}
	}
	view.consecutive_passes = state.consecutive_passes;
	view.stats = state.stats;
	view.config = state.config;
	return view;
}

void redact_match_for_player(const MatchState& src, int viewer, MatchState& dst,
							 std::uint64_t det_seed, const CardCatalog* /*catalog*/)
{
	validate_player_index(viewer);
	const int opp = 1 - viewer;
	if (&src != &dst)
	{
		const PlayerControlState viewer_controls =
			src.player_controls[static_cast<std::size_t>(viewer)];
		copy_for_sim(src, dst);
		dst.player_controls[static_cast<std::size_t>(viewer)] = viewer_controls;
		dst.player_controls[static_cast<std::size_t>(opp)] = {};
	}
	else
	{
		dst.record_log = false;
		dst.action_log.clear();
		dst.record_commands = false;
		dst.command_log.clear();
		dst.record_events = false;
		dst.events.clear();
		dst.player_controls[static_cast<std::size_t>(opp)] = {};
	}

	dst.initial_seed = det_seed;
	dst.rng_state = det_seed;
	dst.next_command_seq = 1;
	dst.next_event_seq = 1;

	for (std::string& cid : dst.players[static_cast<std::size_t>(opp)].hand)
	{
		cid = std::string(unknown_card_id);
	}
	for (std::size_t p = 0; p < 2; ++p)
	{
		for (std::string& cid : dst.players[p].library)
		{
			cid = std::string(unknown_card_id);
		}
	}
	if (PendingScry* scry = dst.pending_scry(); scry != nullptr && scry->player != viewer)
	{
		scry->cards.clear();
	}
}

EffectiveStats effective_stats(const MatchState& state, const Permanent& perm,
							   const CardCatalog& catalog) noexcept
{
	EffectiveStats stats;
	std::optional<CardDef> def_buf;
	const CardDef* def = resolve_permanent_def(perm, catalog, def_buf);
	if (def == nullptr)
	{
		return stats;
	}
	int power = def->power + perm.plus_one_counters - perm.minus_one_counters + perm.temp_power;
	int toughness =
		def->toughness + perm.plus_one_counters - perm.minus_one_counters + perm.temp_toughness;
	if (state.config.has_modifier(ModifierFlag::emblem_power) && def->type == CardType::creature)
	{
		power += 1;
		toughness += 1;
	}
	KeywordFlags keywords = def->keywords;
	keywords.bits |= perm.keyword_counters.bits;
	keywords.bits |= perm.temp_keywords.bits;
	ManaColorFlags protection = def->protection_colors;
	for (const Permanent& other : state.battlefield)
	{
		std::optional<CardDef> odef_buf;
		const CardDef* odef = resolve_permanent_def(other, catalog, odef_buf);
		if (odef == nullptr)
		{
			continue;
		}
		if (other.attached_to == perm.instance_id &&
			(is_equipment_card(*odef) || is_aura_card(*odef)))
		{
			power += odef->grants_power;
			toughness += odef->grants_toughness;
			keywords.bits |= odef->grants_keywords.bits;
			protection.bits |= odef->grants_protection_colors.bits;
		}
		for (const StaticBuffDef& buff : odef->static_buffs)
		{
			if (static_buff_applies(buff, other.controller, other.instance_id, perm, *def))
			{
				power += buff.power_delta;
				toughness += buff.toughness_delta;
				keywords.bits |= buff.keywords.bits;
				protection.bits |= buff.protection_colors.bits;
			}
		}
	}
	for (int side = 0; side < 2; ++side)
	{
		const auto& emblems = state.config.overrides.sides[static_cast<std::size_t>(side)].emblems;
		for (const EmblemDef& emblem : emblems)
		{
			for (const StaticBuffDef& buff : emblem.static_buffs)
			{
				if (static_buff_applies(buff, side, 0, perm, *def))
				{
					power += buff.power_delta;
					toughness += buff.toughness_delta;
					keywords.bits |= buff.keywords.bits;
					protection.bits |= buff.protection_colors.bits;
				}
			}
		}
	}
	stats.power = std::max(0, power);
	stats.toughness = toughness;
	stats.keywords = keywords;
	stats.protection_colors = protection;
	return stats;
}

int effective_power(const MatchState& state, const Permanent& perm,
					const CardCatalog& catalog) noexcept
{
	return effective_stats(state, perm, catalog).power;
}

int effective_toughness(const MatchState& state, const Permanent& perm,
						const CardCatalog& catalog) noexcept
{
	return effective_stats(state, perm, catalog).toughness;
}

KeywordFlags effective_keywords(const MatchState& state, const Permanent& perm,
								const CardCatalog& catalog) noexcept
{
	return effective_stats(state, perm, catalog).keywords;
}

int effective_ward_cost(const MatchState& state, const Permanent& perm,
						const CardCatalog& catalog) noexcept
{
	std::optional<CardDef> def_buf;
	const CardDef* def = resolve_permanent_def(perm, catalog, def_buf);
	if (def == nullptr)
	{
		return 0;
	}
	std::int64_t ward = (def->ward_cost > 0) ? static_cast<std::int64_t>(def->ward_cost) : 0;
	for (const Permanent& other : state.battlefield)
	{
		std::optional<CardDef> odef_buf;
		const CardDef* odef = resolve_permanent_def(other, catalog, odef_buf);
		if (odef == nullptr)
		{
			continue;
		}
		if (other.attached_to == perm.instance_id &&
			(is_equipment_card(*odef) || is_aura_card(*odef)))
		{
			ward += static_cast<std::int64_t>(odef->grants_ward_cost);
		}
		for (const StaticBuffDef& buff : odef->static_buffs)
		{
			if (buff.ward_delta != 0 &&
				static_buff_applies(buff, other.controller, other.instance_id, perm, *def))
			{
				ward += static_cast<std::int64_t>(buff.ward_delta);
			}
		}
	}
	for (int side = 0; side < 2; ++side)
	{
		const auto& emblems = state.config.overrides.sides[static_cast<std::size_t>(side)].emblems;
		for (const EmblemDef& emblem : emblems)
		{
			for (const StaticBuffDef& buff : emblem.static_buffs)
			{
				if (buff.ward_delta != 0 && static_buff_applies(buff, side, 0, perm, *def))
				{
					ward += static_cast<std::int64_t>(buff.ward_delta);
				}
			}
		}
	}
	return clamp_ward_total(ward);
}

bool permanent_enters_tapped(const MatchState& state, const CardCatalog& catalog, int controller,
							 const CardDef& def) noexcept
{
	if (def.enters_tapped)
	{
		return true;
	}
	for (const Permanent& perm : state.battlefield)
	{
		std::optional<CardDef> pdef_buf;
		const CardDef* pdef = resolve_permanent_def(perm, catalog, pdef_buf);
		if (pdef == nullptr)
		{
			continue;
		}
		for (const StaticRuleDef& rule : pdef->static_rules)
		{
			const bool is_opp = (controller != perm.controller);
			switch (rule.enters_tapped_scope)
			{
			case PermanentScope::none:
				break;
			case PermanentScope::opponent_permanents:
				if (is_opp)
					return true;
				break;
			case PermanentScope::opponent_creatures:
				if (is_opp && def.type == CardType::creature)
					return true;
				break;
			case PermanentScope::opponent_lands:
				if (is_opp && def.type == CardType::land)
					return true;
				break;
			case PermanentScope::opponent_artifacts:
				if (is_opp && def.type == CardType::artifact)
					return true;
				break;
			case PermanentScope::all_permanents:
				return true;
			case PermanentScope::all_creatures:
				if (def.type == CardType::creature)
					return true;
				break;
			case PermanentScope::all_lands:
				if (def.type == CardType::land)
					return true;
				break;
			case PermanentScope::all_artifacts:
				if (def.type == CardType::artifact)
					return true;
				break;
			}
		}
	}
	return false;
}

bool lifegain_prevented(const MatchState& state, const CardCatalog& catalog, int player) noexcept
{
	if (player < 0 || player > 1)
	{
		return false;
	}
	for (const Permanent& perm : state.battlefield)
	{
		if (perm.controller == player)
		{
			continue;
		}
		std::optional<CardDef> pdef_buf;
		const CardDef* pdef = resolve_permanent_def(perm, catalog, pdef_buf);
		if (pdef == nullptr)
		{
			continue;
		}
		for (const StaticRuleDef& rule : pdef->static_rules)
		{
			if (rule.prevent_opponent_lifegain)
			{
				return true;
			}
		}
	}
	return false;
}

int occupied_creature_slots(const MatchState& state, const CardCatalog& catalog,
							int player) noexcept
{
	if (player < 0 || player > 1)
	{
		return 0;
	}
	int slots = 0;
	std::vector<std::string_view> seen_tokens;
	for (const Permanent& perm : state.battlefield)
	{
		if (perm.controller != player)
		{
			continue;
		}
		std::optional<CardDef> def_buf;
		const CardDef* def = resolve_permanent_def(perm, catalog, def_buf);
		if (def == nullptr || def->type != CardType::creature)
		{
			continue;
		}
		if (!perm.is_token)
		{
			++slots;
			continue;
		}
		if (std::find(seen_tokens.begin(), seen_tokens.end(), perm.card_id) == seen_tokens.end())
		{
			seen_tokens.push_back(perm.card_id);
			++slots;
		}
	}
	return slots;
}

int occupied_support_slots(const MatchState& state, const CardCatalog& catalog, int player) noexcept
{
	if (player < 0 || player > 1)
	{
		return 0;
	}
	int slots = 0;
	for (std::size_t i = 0; i < state.battlefield.size(); ++i)
	{
		const Permanent& perm = state.battlefield[i];
		if (perm.controller != player || perm.attached_to != 0)
		{
			continue;
		}
		std::optional<CardDef> def_buf;
		const CardDef* def = resolve_permanent_def(perm, catalog, def_buf);
		if (def == nullptr || !is_support_card(*def))
		{
			continue;
		}
		if (!perm.is_token)
		{
			++slots;
			continue;
		}
		bool seen = false;
		for (std::size_t j = 0; j < i; ++j)
		{
			const Permanent& prev = state.battlefield[j];
			if (prev.controller == player && prev.attached_to == 0 && prev.is_token &&
				prev.card_id == perm.card_id)
			{
				seen = true;
				break;
			}
		}
		if (!seen)
		{
			++slots;
		}
	}
	return slots;
}

int occupied_ally_slots(const MatchState& state, const CardCatalog& catalog, int player) noexcept
{
	if (player < 0 || player > 1)
	{
		return 0;
	}
	int slots = 0;
	for (const Permanent& perm : state.battlefield)
	{
		if (perm.controller != player)
		{
			continue;
		}
		std::optional<CardDef> def_buf;
		const CardDef* def = resolve_permanent_def(perm, catalog, def_buf);
		if (def != nullptr && def->type == CardType::ally)
		{
			++slots;
		}
	}
	return slots;
}

bool has_token_stack(const MatchState& state, const CardCatalog& catalog, int player,
					 std::string_view token_card_id) noexcept
{
	if (player < 0 || player > 1 || token_card_id.empty())
	{
		return false;
	}
	for (const Permanent& perm : state.battlefield)
	{
		if (perm.controller == player && perm.is_token && perm.card_id == token_card_id)
		{
			std::optional<CardDef> def_buf;
			const CardDef* def = resolve_permanent_def(perm, catalog, def_buf);
			if (def == nullptr)
			{
				continue;
			}
			if (def->type == CardType::creature)
			{
				return true;
			}
			if (is_support_card(*def) && perm.attached_to == 0)
			{
				return true;
			}
		}
	}
	return false;
}

bool has_slot_for_creature(const MatchState& state, const CardCatalog& catalog, int player) noexcept
{
	if (player < 0 || player > 1)
	{
		return false;
	}
	return occupied_creature_slots(state, catalog, player) < state.config.max_creature_slots;
}

bool has_slot_for_support(const MatchState& state, const CardCatalog& catalog, int player) noexcept
{
	if (player < 0 || player > 1)
	{
		return false;
	}
	return occupied_support_slots(state, catalog, player) < state.config.max_support_slots;
}

bool has_slot_for_ally(const MatchState& state, const CardCatalog& catalog, int player) noexcept
{
	if (player < 0 || player > 1)
	{
		return false;
	}
	return occupied_ally_slots(state, catalog, player) < state.config.max_ally_slots;
}

bool has_slot_for_token(const MatchState& state, const CardCatalog& catalog, int player,
						std::string_view token_card_id) noexcept
{
	if (player < 0 || player > 1)
	{
		return false;
	}
	const CardDef* def = catalog.find(token_card_id);
	if (def != nullptr && def->type == CardType::land)
	{
		return true;
	}
	if (def != nullptr && def->type == CardType::ally)
	{
		return has_slot_for_ally(state, catalog, player);
	}
	if (def != nullptr && is_support_card(*def))
	{
		return has_token_stack(state, catalog, player, token_card_id) ||
			   occupied_support_slots(state, catalog, player) < state.config.max_support_slots;
	}
	return has_token_stack(state, catalog, player, token_card_id) ||
		   occupied_creature_slots(state, catalog, player) < state.config.max_creature_slots;
}

bool needs_attacker_declaration(const MatchState& state) noexcept
{
	return !match_over(state) && state.phase == Phase::combat_attackers &&
		   !state.combat.attackers_declared;
}

bool needs_blocker_declaration(const MatchState& state) noexcept
{
	return !match_over(state) && state.phase == Phase::combat_blockers &&
		   !state.combat.blockers_declared;
}

bool needs_blocker_order(const MatchState& state) noexcept
{
	return !match_over(state) && state.phase == Phase::combat_blockers &&
		   state.combat.blockers_declared && !state.combat.blocker_order_declared;
}

bool needs_cleanup_discard(const MatchState& state) noexcept
{
	return !match_over(state) && state.phase == Phase::cleanup &&
		   state.players[static_cast<std::size_t>(state.active_player)].hand.size() > max_hand_size;
}

bool needs_trigger_target(const MatchState& state) noexcept
{
	if (match_over(state) || state.pending_triggers.empty())
	{
		return false;
	}
	return !state.has_pending_choice() || state.pending_trigger_target() != nullptr;
}

bool needs_scry_choice(const MatchState& state) noexcept
{
	const PendingScry* scry = state.pending_scry();
	return !match_over(state) && scry != nullptr && !scry->cards.empty();
}

bool needs_forced_discard(const MatchState& state) noexcept
{
	const PendingDiscard* discard = state.pending_discard();
	if (match_over(state) || discard == nullptr)
	{
		return false;
	}
	const int p = discard->player;
	return discard->remaining > 0 && (p == 0 || p == 1) &&
		   !state.players[static_cast<std::size_t>(p)].hand.empty();
}

bool needs_forced_sacrifice(const MatchState& state) noexcept
{
	const PendingSacrifice* sacrifice = state.pending_sacrifice();
	if (match_over(state) || sacrifice == nullptr)
	{
		return false;
	}
	const int p = sacrifice->player;
	if (sacrifice->remaining <= 0 || (p != 0 && p != 1))
	{
		return false;
	}
	for (const Permanent& perm : state.battlefield)
	{
		if (perm.controller == p)
		{
			return true;
		}
	}
	return false;
}

bool needs_forced_sacrifice(const MatchState& state, const CardCatalog& catalog) noexcept
{
	const PendingSacrifice* sacrifice = state.pending_sacrifice();
	if (match_over(state) || sacrifice == nullptr)
	{
		return false;
	}
	const int p = sacrifice->player;
	if (sacrifice->remaining <= 0 || (p != 0 && p != 1))
	{
		return false;
	}
	for (const Permanent& perm : state.battlefield)
	{
		if (perm.controller != p)
		{
			continue;
		}
		std::optional<CardDef> def_buf;
		const CardDef* def = resolve_permanent_def(perm, catalog, def_buf);
		if (def != nullptr && def->type == CardType::creature)
		{
			return true;
		}
	}
	return false;
}

bool needs_land_fetch(const MatchState& state) noexcept
{
	const PendingLandFetch* fetch = state.pending_land_fetch();
	if (match_over(state) || fetch == nullptr)
	{
		return false;
	}
	const int p = fetch->player;
	return (p == 0 || p == 1) && !fetch->available_colors.empty();
}

bool can_attack(const MatchState& state, const Permanent& perm, const CardCatalog& catalog) noexcept
{
	if (perm.controller != state.active_player || perm.tapped)
	{
		return false;
	}
	std::optional<CardDef> def_buf;
	const CardDef* def = resolve_permanent_def(perm, catalog, def_buf);
	if (def == nullptr || def->type != CardType::creature)
	{
		return false;
	}
	const KeywordFlags kw = effective_keywords(state, perm, catalog);
	if (kw.has(Keyword::defender) || kw.has(Keyword::cant_attack))
	{
		return false;
	}
	if (perm.summoning_sick && !kw.has(Keyword::haste))
	{
		return false;
	}
	return true;
}

bool can_block(const MatchState& state, const Permanent& blocker, const Permanent& attacker,
			   const CardCatalog& catalog) noexcept
{
	if (blocker.controller != (1 - state.active_player) || blocker.tapped)
	{
		return false;
	}
	if (!contains_id(state.combat.attackers, attacker.instance_id))
	{
		return false;
	}
	std::optional<CardDef> bdef_buf;
	std::optional<CardDef> adef_buf;
	const CardDef* blocker_def = resolve_permanent_def(blocker, catalog, bdef_buf);
	const CardDef* attacker_def = resolve_permanent_def(attacker, catalog, adef_buf);
	if (blocker_def == nullptr || attacker_def == nullptr ||
		blocker_def->type != CardType::creature || attacker_def->type != CardType::creature)
	{
		return false;
	}
	const EffectiveStats atk_stats = effective_stats(state, attacker, catalog);
	const EffectiveStats blk_stats = effective_stats(state, blocker, catalog);
	if (blk_stats.keywords.has(Keyword::cant_block))
	{
		return false;
	}
	if (source_matches_protection(atk_stats.protection_colors, blocker_def))
	{
		return false;
	}
	if (atk_stats.keywords.has(Keyword::flying) && !blk_stats.keywords.has(Keyword::flying) &&
		!blk_stats.keywords.has(Keyword::reach))
	{
		return false;
	}
	return true;
}

bool can_mulligan(const MatchState& state, int player) noexcept
{
	if (player < 0 || player > 1 || match_over(state) || state.phase != Phase::mulligan)
	{
		return false;
	}
	const PlayerState& current = state.players[static_cast<std::size_t>(player)];
	return !current.mulligan_kept && current.mulligans_taken >= 0 &&
		   static_cast<std::size_t>(current.mulligans_taken) <
			   effective_opening_hand_size(state, player);
}

bool has_any_legal_priority_action(const MatchState& state, const CardCatalog& catalog, int player)
{
	if (!is_in_priority_window(state) || state.priority_player != player)
	{
		return false;
	}
	const PlayerState& current = state.players[static_cast<std::size_t>(player)];
	for (std::size_t i = 0; i < current.hand.size(); ++i)
	{
		if (can_play_land(state, catalog, player, i) ||
			can_play_land(state, catalog, player, i, true) ||
			can_cast_card(state, catalog, player, i) || can_cycle_card(state, catalog, player, i))
		{
			return true;
		}
	}
	for (std::size_t i = 0; i < current.graveyard.size(); ++i)
	{
		if (can_cast_flashback(state, catalog, player, i) ||
			can_cast_escape(state, catalog, player, i))
		{
			return true;
		}
	}
	for (std::size_t i = 0; i < current.adventure_exile.size(); ++i)
	{
		if (can_cast_adventure_exile(state, catalog, player, i))
		{
			return true;
		}
	}
	if (state.active_player == player && state.stack.empty() &&
		(state.phase == Phase::main_1 || state.phase == Phase::main_2))
	{
		for (const Permanent& equip : state.battlefield)
		{
			if (equip.controller != player)
			{
				continue;
			}
			std::optional<CardDef> edef_buf;
			const CardDef* edef = resolve_permanent_def(equip, catalog, edef_buf);
			if (edef == nullptr || !is_equipment_card(*edef))
			{
				continue;
			}
			for (const Permanent& target : state.battlefield)
			{
				if (target.instance_id == equip.attached_to)
				{
					continue;
				}
				if (can_activate_equip(state, catalog, player, equip.instance_id,
									   target.instance_id))
				{
					return true;
				}
			}
		}
	}
	for (const Permanent& perm : state.battlefield)
	{
		if (perm.controller != player)
		{
			continue;
		}
		std::optional<CardDef> pdef_buf;
		const CardDef* pdef = resolve_permanent_def(perm, catalog, pdef_buf);
		if (pdef == nullptr)
		{
			continue;
		}
		for (std::size_t ab_idx = 0; ab_idx < pdef->activated_abilities.size(); ++ab_idx)
		{
			if (is_pure_mana_ability(pdef->activated_abilities[ab_idx]))
			{
				continue;
			}
			if (can_activate_ability(state, catalog, player, perm.instance_id, ab_idx))
			{
				return true;
			}
		}
		for (std::size_t l_idx = 0; l_idx < pdef->loyalty_abilities.size(); ++l_idx)
		{
			if (can_activate_loyalty_ability(state, catalog, player, perm.instance_id, l_idx))
			{
				return true;
			}
		}
	}

	// Account for non-land pure mana producers (mana creatures/rocks/Treasures)
	// unlocking casts, cycling, flashback, equip, or non-mana abilities.
	const OpenManaSummary open = compute_open_mana(state, catalog, player);
	if (open.non_land_mana <= 0)
	{
		return false;
	}
	for (std::size_t i = 0; i < current.hand.size(); ++i)
	{
		if (can_afford_cast_with_open_mana(state, catalog, player, i, OpenManaCastSource::hand))
		{
			return true;
		}
		const CardDef* def = catalog.find(current.hand[i]);
		if (def != nullptr && def->cycling_cost.has_value())
		{
			const ManaCost cyc_cost = effective_cycling_cost(state, catalog, player, *def);
			if (can_afford_with_open_mana(state, catalog, player, cyc_cost))
			{
				return true;
			}
		}
	}
	for (std::size_t i = 0; i < current.graveyard.size(); ++i)
	{
		if (can_afford_cast_with_open_mana(state, catalog, player, i,
										   OpenManaCastSource::graveyard_flashback) ||
			can_afford_cast_with_open_mana(state, catalog, player, i,
										   OpenManaCastSource::graveyard_escape))
		{
			return true;
		}
	}
	for (std::size_t i = 0; i < current.adventure_exile.size(); ++i)
	{
		if (can_afford_cast_with_open_mana(state, catalog, player, i,
										   OpenManaCastSource::adventure_exile))
		{
			return true;
		}
	}
	const bool sorcery_window = state.active_player == player && state.stack.empty() &&
								(state.phase == Phase::main_1 || state.phase == Phase::main_2);
	if (sorcery_window)
	{
		for (const Permanent& equip : state.battlefield)
		{
			if (equip.controller != player)
			{
				continue;
			}
			std::optional<CardDef> edef_buf;
			const CardDef* edef = resolve_permanent_def(equip, catalog, edef_buf);
			if (edef == nullptr || !is_equipment_card(*edef))
			{
				continue;
			}
			for (const Permanent& target : state.battlefield)
			{
				if (target.controller != player || target.instance_id == equip.attached_to)
				{
					continue;
				}
				std::optional<CardDef> tdef_buf;
				const CardDef* tdef = resolve_permanent_def(target, catalog, tdef_buf);
				if (tdef == nullptr || tdef->type != CardType::creature ||
					source_matches_protection(
						effective_stats(state, target, catalog).protection_colors, edef))
				{
					continue;
				}
				const ManaCost eq_cost =
					effective_equip_cost(state, catalog, player, *edef,
										 Target{TargetKind::permanent, target.instance_id});
				if (can_afford_with_open_mana(state, catalog, player, eq_cost, equip.instance_id,
											  false, true))
				{
					return true;
				}
			}
		}
	}
	for (const Permanent& perm : state.battlefield)
	{
		if (perm.controller != player)
		{
			continue;
		}
		std::optional<CardDef> pdef_buf;
		const CardDef* pdef = resolve_permanent_def(perm, catalog, pdef_buf);
		if (pdef == nullptr)
		{
			continue;
		}
		for (std::size_t ab_idx = 0; ab_idx < pdef->activated_abilities.size() && ab_idx < 32;
			 ++ab_idx)
		{
			const ActivatedAbilityDef& ab = pdef->activated_abilities[ab_idx];
			if (is_pure_mana_ability(ab))
			{
				continue;
			}
			if (ab.sorcery_speed && !sorcery_window)
			{
				continue;
			}
			if (ab.once_per_turn &&
				(perm.activated_mask_this_turn & (std::uint32_t{1} << ab_idx)) != 0)
			{
				continue;
			}
			if (ab.charge_cost > 0 && perm.charge_counters < ab.charge_cost)
			{
				continue;
			}
			if (ab.tap &&
				(perm.tapped || (pdef->type == CardType::creature && perm.summoning_sick &&
								 !effective_keywords(state, perm, catalog).has(Keyword::haste))))
			{
				continue;
			}
			const SpellEffect* primary = primary_targeted_effect(ab.effects);
			if (primary != nullptr && effect_requires_target(*primary))
			{
				const std::vector<Target> targets =
					legal_targets_for_ability(state, catalog, player, perm.instance_id, ab_idx);
				for (const Target& t : targets)
				{
					const ManaCost ab_cost =
						effective_ability_cost(state, catalog, player, ab, t, pdef);
					if (can_afford_with_open_mana(state, catalog, player, ab_cost, perm.instance_id,
												  ab.tap, true))
					{
						return true;
					}
				}
			}
			else
			{
				const ManaCost ab_cost =
					effective_ability_cost(state, catalog, player, ab, {}, pdef);
				if (can_afford_with_open_mana(state, catalog, player, ab_cost, perm.instance_id,
											  ab.tap, true))
				{
					return true;
				}
			}
		}
	}
	return false;
}

bool has_phase_stop(const MatchState& state, int player, Phase phase) noexcept
{
	if (player < 0 || player > 1)
	{
		return false;
	}
	const bool own_turn = (state.active_player == player);
	return state.player_controls[static_cast<std::size_t>(player)].phase_stops.has_stop(phase,
																						own_turn);
}

bool any_phase_stop_armed(const MatchState& state, Phase phase) noexcept
{
	return has_phase_stop(state, 0, phase) || has_phase_stop(state, 1, phase);
}

void set_phase_stop(MatchState& state, int player, Phase phase, bool own_turn, bool enabled)
{
	validate_player_index(player);
	(void)set_phase_stop_impl(state, player, phase, own_turn, enabled);
}

void toggle_phase_stop(MatchState& state, int player, Phase phase, bool own_turn)
{
	validate_player_index(player);
	const bool current =
		state.player_controls[static_cast<std::size_t>(player)].phase_stops.has_stop(phase,
																					 own_turn);
	set_phase_stop(state, player, phase, own_turn, !current);
}

void set_auto_pass_mode(MatchState& state, int player, AutoPassMode mode)
{
	validate_player_index(player);
	(void)set_auto_pass_mode_impl(state, player, mode);
}

bool should_auto_pass(const MatchState& state, const CardCatalog& catalog, int player,
					  bool full_control)
{
	if (full_control || !is_in_priority_window(state) || state.priority_player != player)
	{
		return false;
	}
	const AutoPassMode mode =
		state.player_controls[static_cast<std::size_t>(player)].auto_pass_mode;
	if (mode == AutoPassMode::hold_priority_once)
	{
		return false;
	}
	const bool own_top_of_stack = !state.stack.empty() && state.stack.back().controller == player &&
								  state.consecutive_passes == 0;
	if (own_top_of_stack)
	{
		return true;
	}
	const bool stop_armed = has_phase_stop(state, player, state.phase);
	if (stop_armed)
	{
		return false;
	}
	if (mode == AutoPassMode::pass_to_end && state.phase != Phase::end)
	{
		if (!state.stack.empty() && state.stack.back().controller != player &&
			has_any_legal_priority_action(state, catalog, player))
		{
			return false;
		}
		return true;
	}
	if (!has_any_legal_priority_action(state, catalog, player))
	{
		return true;
	}
	return false;
}
} // namespace manaclub::rules
