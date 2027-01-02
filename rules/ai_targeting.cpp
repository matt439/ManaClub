#include "rules/internal/ai_internal.h"
#include "rules/ai.h"
#include <algorithm>
#include <array>
#include <utility>

namespace manaclub::rules
{
using namespace internal;

namespace internal
{
	// Defined in rules/ai_eval.cpp; forward-declared locally while
	// ai_internal.h is outside this unit's edit allowlist.
	int ally_value(const Permanent& perm, const CardDef& def, const CardCatalog& catalog) noexcept;
} // namespace internal

namespace
{
	int base_def_value(const CardDef& def, bool is_creature, const CardCatalog& catalog) noexcept
	{
		if (is_creature)
		{
			int score = def.power * 3 + def.toughness * 2;
			if (def.keywords.has(Keyword::flying))
				score += 4;
			if (def.keywords.has(Keyword::deathtouch))
				score += 5;
			if (def.keywords.has(Keyword::first_strike))
				score += 3;
			if (def.keywords.has(Keyword::double_strike))
				score += 7 + def.power * 2;
			if (def.keywords.has(Keyword::vigilance))
				score += 2;
			if (def.keywords.has(Keyword::trample))
				score += 3;
			if (def.keywords.has(Keyword::lifelink))
				score += 4;
			if (def.keywords.has(Keyword::reach))
				score += 2;
			if (def.keywords.has(Keyword::haste))
				score += 1;
			if (def.keywords.has(Keyword::menace))
				score += 4;
			if (def.keywords.has(Keyword::hexproof))
				score += 5;
			if (def.keywords.has(Keyword::indestructible))
				score += 8;
			if (def.keywords.has(Keyword::prowess))
				score += 3;
			if (def.ward_cost > 0)
				score += std::min(def.ward_cost, 4) * 2;
			score += def.protection_colors.count() * 5;
			for (const ReplacementDef& rep : def.replacements)
			{
				if (rep.kind == ReplacementKind::double_tokens)
					score += 10;
				else if (rep.kind == ReplacementKind::exile_instead_of_graveyard)
					score += 4;
				else if (rep.kind == ReplacementKind::prevent_next_damage)
					score += std::min(rep.amount, 8) * 2;
				else if (rep.kind == ReplacementKind::enters_with_plus_counters)
					score += std::max(0, rep.amount) * 4;
			}
			score += static_cast<int>(def.static_buffs.size()) * 6;
			score += static_cast<int>(def.static_rules.size()) * 4;
			score += static_cast<int>(def.cost_modifiers.size()) * 4;
			score += static_cast<int>(def.activated_abilities.size()) * 4;
			for (const TriggerDef& trig : def.triggers)
			{
				const auto& eff_list = trig.effects;
				int tsum = 0;
				for (const SpellEffect& te : eff_list)
				{
					tsum += trigger_effect_score(te, catalog);
				}
				score += (trig.event == TriggerEvent::when_enters) ? (tsum / 2 + 4) : 4;
			}
			return std::max(4, score);
		}
		if (def.type == CardType::land)
		{
			return 18;
		}
		return 14 + def.cost.total() * 4 + static_cast<int>(def.static_buffs.size()) * 10 +
			   static_cast<int>(def.static_rules.size()) * 6 +
			   static_cast<int>(def.cost_modifiers.size()) * 6 +
			   static_cast<int>(def.activated_abilities.size()) * 5 +
			   static_cast<int>(def.triggers.size()) * 5;
	}

	bool creature_has_combat_etb(const CardDef& def) noexcept
	{
		for (const TriggerDef& trig : def.triggers)
		{
			if (trig.event != TriggerEvent::when_enters)
			{
				continue;
			}
			const auto& eff_list = trig.effects;
			for (const SpellEffect& eff : eff_list)
			{
				switch (eff.kind)
				{
				case EffectKind::deal_damage:
				case EffectKind::destroy_creature:
				case EffectKind::exile_creature:
				case EffectKind::bounce_creature:
				case EffectKind::tap_creature:
				case EffectKind::buff_until_eot:
				case EffectKind::add_plus_counters:
				case EffectKind::add_shield_counters:
				case EffectKind::add_minus_counters:
				case EffectKind::add_keyword_counter:
				case EffectKind::add_stun_counters:
				case EffectKind::fight:
				case EffectKind::deal_damage_all:
				case EffectKind::destroy_all_creatures:
				case EffectKind::opponent_sacrifices:
					return true;
				case EffectKind::create_tokens:
				case EffectKind::create_token_copy:
					if (eff.haste)
						return true;
					break;
				case EffectKind::none:
				case EffectKind::draw_cards:
				case EffectKind::gain_life:
				case EffectKind::counter_spell:
				case EffectKind::destroy_support:
				case EffectKind::scry:
				case EffectKind::mill:
				case EffectKind::discard_opponent:
				case EffectKind::reanimate_creature:
				case EffectKind::return_from_graveyard:
				case EffectKind::add_mana:
				case EffectKind::drain_life:
				case EffectKind::fetch_basic_land:
				case EffectKind::prevent_combat_damage:
				case EffectKind::add_charge_counters:
				case EffectKind::transform_permanent:
					break;
				}
			}
		}
		return false;
	}

	bool stack_item_targets_perm(const MatchState& state, int ai_player, int perm_id) noexcept
	{
		for (std::size_t i = state.stack.size(); i > 0; --i)
		{
			const StackItem& item = state.stack[i - 1];
			if (item.controller == ai_player)
			{
				continue;
			}
			if ((item.target.kind == TargetKind::permanent && item.target.id == perm_id) ||
				(item.secondary_target.kind == TargetKind::permanent &&
				 item.secondary_target.id == perm_id))
			{
				return true;
			}
		}
		return false;
	}

	bool has_positive_keyword(KeywordFlags flags) noexcept
	{
		flags.bits &=
			~(KeywordFlags::mask(Keyword::cant_attack) | KeywordFlags::mask(Keyword::cant_block) |
			  KeywordFlags::mask(Keyword::defender));
		return !flags.empty();
	}

	bool has_negative_keyword(KeywordFlags flags) noexcept
	{
		return flags.has(Keyword::cant_attack) || flags.has(Keyword::cant_block) ||
			   flags.has(Keyword::defender);
	}

	bool is_debuff_buff_effect(const SpellEffect& eff) noexcept
	{
		return eff.power_delta <= 0 && eff.toughness_delta <= 0 &&
			   !has_positive_keyword(eff.grants_keywords) &&
			   (eff.power_delta < 0 || eff.toughness_delta < 0 ||
				has_negative_keyword(eff.grants_keywords));
	}

	bool is_debuff_keyword_effect(const SpellEffect& eff) noexcept
	{
		return !has_positive_keyword(eff.grants_keywords) &&
			   has_negative_keyword(eff.grants_keywords);
	}

	bool creature_already_has_negative_keywords(KeywordFlags existing,
												KeywordFlags granted) noexcept
	{
		if (granted.has(Keyword::cant_attack) && !existing.has(Keyword::cant_attack) &&
			!existing.has(Keyword::defender))
		{
			return false;
		}
		if (granted.has(Keyword::defender) && !existing.has(Keyword::defender) &&
			!existing.has(Keyword::cant_attack))
		{
			return false;
		}
		if (granted.has(Keyword::cant_block) && !existing.has(Keyword::cant_block))
		{
			return false;
		}
		return true;
	}

	int remaining_combat_hits(const MatchState& state, const SnapshotEntry& entry,
							  KeywordFlags extra_keywords = {}) noexcept
	{
		if (state.combat.prevent_combat_damage || entry.perm == nullptr)
		{
			return 0;
		}
		const bool dealt_fs =
			ai_contains_id(state.combat.dealt_first_strike, entry.perm->instance_id);
		const bool has_ds = entry.keywords.has(Keyword::double_strike) ||
							extra_keywords.has(Keyword::double_strike);
		if (dealt_fs)
		{
			return has_ds ? 1 : 0;
		}
		return has_ds ? 2 : 1;
	}

	int prevent_next_damage_amount(const Permanent& holder, int target_controller,
								   bool allow_self_only, int max_needed) noexcept
	{
		if (max_needed <= 0 || holder.replacements.empty())
		{
			return 0;
		}
		int prevented = 0;
		for (const ReplacementDef& rep : holder.replacements)
		{
			if (rep.kind != ReplacementKind::prevent_next_damage || rep.amount <= 0)
			{
				continue;
			}
			const bool scope_ok =
				allow_self_only ? true
								: (!rep.self_only && (!rep.controller_only ||
													  holder.controller == target_controller));
			if (!scope_ok)
			{
				continue;
			}
			if (rep.amount >= max_needed - prevented)
			{
				return max_needed;
			}
			prevented += rep.amount;
		}
		return prevented;
	}

	int unprevented_damage_to_player(const MatchState& state, int target_player,
									 int amount) noexcept
	{
		if (amount <= 0 || target_player < 0 || target_player > 1)
		{
			return 0;
		}
		int remaining = amount;
		for (const Permanent& holder : state.battlefield)
		{
			remaining -= prevent_next_damage_amount(holder, target_player, false, remaining);
			if (remaining <= 0)
			{
				return 0;
			}
		}
		return remaining;
	}

	int unprevented_damage_to_creature(const MatchState& state, const SnapshotEntry& target,
									   int amount) noexcept
	{
		if (amount <= 0 || target.perm == nullptr)
		{
			return 0;
		}
		int remaining = amount;
		remaining -=
			prevent_next_damage_amount(*target.perm, target.perm->controller, true, remaining);
		if (remaining > 0)
		{
			for (const Permanent& other : state.battlefield)
			{
				if (other.instance_id == target.perm->instance_id)
				{
					continue;
				}
				remaining -=
					prevent_next_damage_amount(other, target.perm->controller, false, remaining);
				if (remaining <= 0)
				{
					return 0;
				}
			}
		}
		return remaining;
	}

	struct PreventPoolEntry
	{
		int instance_id = 0;
		int controller = 0;
		int amount = 0;
		bool self_only = false;
		bool controller_only = false;
	};

	struct SweeperDamageEstimate
	{
		int ai_losses = 0;
		int opp_losses = 0;
		int ai_creatures_killed = 0;
		int opp_creatures_killed = 0;
		int ai_player_damage = 0;
		int opp_player_damage = 0;
	};

	SweeperDamageEstimate estimate_deal_damage_all(const MatchState& state,
												   const BattlefieldSnapshot& snap, int ai_player,
												   const SpellEffect& eff,
												   const CardDef* source_card,
												   bool source_has_deathtouch)
	{
		SweeperDamageEstimate est;
		if (eff.amount <= 0)
		{
			return est;
		}
		std::vector<PreventPoolEntry> pool;
		for (const Permanent& perm : state.battlefield)
		{
			for (const ReplacementDef& rep : perm.replacements)
			{
				if (rep.kind == ReplacementKind::prevent_next_damage && rep.amount > 0)
				{
					pool.push_back(PreventPoolEntry{perm.instance_id, perm.controller, rep.amount,
													rep.self_only, rep.controller_only});
				}
			}
		}
		auto consume = [&pool](int target_perm_id, int target_controller, bool allow_self_only,
							   int& remaining) noexcept
		{
			for (PreventPoolEntry& p : pool)
			{
				if (remaining <= 0)
				{
					break;
				}
				if (p.amount <= 0)
				{
					continue;
				}
				if (target_perm_id > 0)
				{
					if (allow_self_only ? (p.instance_id != target_perm_id)
										: (p.instance_id == target_perm_id))
					{
						continue;
					}
				}
				const bool scope_ok =
					allow_self_only ? true
									: (!p.self_only &&
									   (!p.controller_only || p.controller == target_controller));
				if (!scope_ok)
				{
					continue;
				}
				const int absorbed = std::min(remaining, p.amount);
				remaining -= absorbed;
				p.amount -= absorbed;
			}
		};
		auto consume_creature =
			[&consume](int target_perm_id, int target_controller, int amount) noexcept
		{
			int remaining = amount;
			consume(target_perm_id, target_controller, true, remaining);
			if (remaining > 0)
			{
				consume(target_perm_id, target_controller, false, remaining);
			}
			return remaining;
		};
		auto consume_player = [&consume](int target_player, int amount) noexcept
		{
			int remaining = amount;
			consume(0, target_player, false, remaining);
			return remaining;
		};

		for (const SnapshotEntry& entry : snap.entries())
		{
			if (!entry.is_creature || entry.perm == nullptr)
			{
				continue;
			}
			const Permanent& perm = *entry.perm;
			if (source_matches_protection(entry.protection_colors, source_card))
			{
				continue;
			}
			const int after_prev = consume_creature(perm.instance_id, perm.controller, eff.amount);
			if (after_prev <= 0 || entry.keywords.has(Keyword::indestructible) ||
				perm.shield_counters > 0)
			{
				continue;
			}
			const int needed = lethal_damage_needed(source_has_deathtouch, entry.toughness,
													perm.damage, perm.dealt_deathtouch_damage);
			if (after_prev >= needed)
			{
				const int v = creature_value(entry);
				if (perm.controller == ai_player)
				{
					est.ai_losses += v;
					++est.ai_creatures_killed;
				}
				else
				{
					est.opp_losses += v;
					++est.opp_creatures_killed;
				}
			}
		}
		if (eff.target == EffectTarget::any)
		{
			const int dmg0 = consume_player(0, eff.amount);
			const int dmg1 = consume_player(1, eff.amount);
			est.ai_player_damage = (ai_player == 0) ? dmg0 : dmg1;
			est.opp_player_damage = (ai_player == 0) ? dmg1 : dmg0;
		}
		return est;
	}

	const SnapshotEntry* find_source_ability_entry(const BattlefieldSnapshot& snap, int controller,
												   const CardDef* source_card,
												   const ActivatedAbilityDef* source_ability,
												   int source_permanent_id = 0) noexcept
	{
		if (source_card == nullptr || source_ability == nullptr)
		{
			return nullptr;
		}
		const auto& abilities = source_card->activated_abilities;
		std::size_t ab_idx = abilities.size();
		for (std::size_t i = 0; i < abilities.size(); ++i)
		{
			if (&abilities[i] == source_ability)
			{
				ab_idx = i;
				break;
			}
		}
		if (ab_idx >= abilities.size() || ab_idx >= 32)
		{
			return nullptr;
		}
		const std::uint32_t ab_bit = std::uint32_t{1} << static_cast<std::uint32_t>(ab_idx);
		auto is_usable_source = [&](const SnapshotEntry& entry) noexcept
		{
			if (entry.perm == nullptr || entry.perm->controller != controller ||
				entry.def != source_card)
			{
				return false;
			}
			if (source_ability->once_per_turn &&
				(entry.perm->activated_mask_this_turn & ab_bit) != 0)
			{
				return false;
			}
			if (source_ability->charge_cost > 0 &&
				entry.perm->charge_counters < source_ability->charge_cost)
			{
				return false;
			}
			if (source_ability->tap)
			{
				if (entry.perm->tapped)
				{
					return false;
				}
				if (entry.is_creature && entry.perm->summoning_sick &&
					!entry.keywords.has(Keyword::haste))
				{
					return false;
				}
			}
			return true;
		};
		if (source_permanent_id > 0)
		{
			const SnapshotEntry* entry = snap.find(source_permanent_id);
			return (entry != nullptr && is_usable_source(*entry)) ? entry : nullptr;
		}
		for (const SnapshotEntry& entry : snap.entries())
		{
			if (is_usable_source(entry))
			{
				return &entry;
			}
		}
		return nullptr;
	}

	std::optional<std::vector<PlannedLandTap>>
	plan_auto_tap_excluding_perm_local(const MatchState& state, const CardCatalog& catalog,
									   int player, const ManaCost& cost, int exclude_perm_id)
	{
		if (exclude_perm_id <= 0 || player < 0 || player > 1)
		{
			return plan_auto_tap_detailed(state, catalog, player, cost);
		}
		const PlayerState& current = state.players[static_cast<std::size_t>(player)];
		if (current.mana_pool.can_pay(cost))
		{
			return std::vector<PlannedLandTap>{};
		}
		const Permanent* excl = find_permanent(state, exclude_perm_id);
		if (excl == nullptr || excl->controller != player || excl->tapped)
		{
			return plan_auto_tap_detailed(state, catalog, player, cost);
		}
		const CardDef* excl_def = catalog.find(excl->card_id);
		if (excl_def == nullptr || excl_def->type != CardType::land ||
			card_mana_colors(*excl_def).empty())
		{
			return plan_auto_tap_detailed(state, catalog, player, cost);
		}
		return plan_auto_tap_detailed(state, catalog, player, cost, exclude_perm_id);
	}

	int score_graveyard_card(const CardDef& gdef) noexcept
	{
		if (gdef.type == CardType::land)
		{
			return 2;
		}
		int val = gdef.cost.total() * 6;
		if (gdef.type == CardType::creature)
		{
			val += gdef.power * 3 + gdef.toughness * 2 + 12;
		}
		return val;
	}

	int score_add_mana_unlock(const MatchState& state, const CardCatalog& catalog, int ai_player,
							  const SpellEffect& eff, const CardDef* source_card,
							  const ManaCost& cast_cost,
							  const ActivatedAbilityDef* source_ability = nullptr,
							  int source_permanent_id = 0)
	{
		if (eff.amount <= 0)
		{
			return 0;
		}
		const int excluded_tap_perm_id =
			(source_ability != nullptr && source_ability->tap && source_permanent_id > 0)
				? source_permanent_id
				: 0;
		const PlayerState& me = state.players[static_cast<std::size_t>(ai_player)];
		ManaPool sim_pool = me.mana_pool;
		std::vector<MultiColorLandOption> base_lands;
		collect_base_lands(state, catalog, ai_player, base_lands);
		if (excluded_tap_perm_id > 0)
		{
			for (MultiColorLandOption& land : base_lands)
			{
				if (land.instance_id == excluded_tap_perm_id)
				{
					land.used = true;
					break;
				}
			}
		}

		const ManaCost effective_cost =
			(source_ability != nullptr)
				? effective_ability_cost(state, catalog, ai_player, *source_ability, {},
										 source_card)
				: effective_cast_cost_with_base(state, catalog, ai_player, cast_cost, {}, {}, 0,
												source_card);

		// Subtract effective_cost from pool first when already floating; otherwise approximate
		// remaining lands.
		std::vector<PlannedLandTap> spent;
		const auto plan = (excluded_tap_perm_id > 0)
							  ? plan_auto_tap_excluding_perm_local(
									state, catalog, ai_player, effective_cost, excluded_tap_perm_id)
							  : plan_auto_tap_detailed(state, catalog, ai_player, effective_cost);
		if (!plan.has_value())
		{
			return 0;
		}
		spent = *plan;
		for (const PlannedLandTap& tap : spent)
		{
			for (MultiColorLandOption& land : base_lands)
			{
				if (land.instance_id == tap.instance_id)
				{
					land.used = true;
					break;
				}
			}
		}
		// Any spare mana paid by pool is approximated conservatively by spending pool mana
		// directly.
		if (sim_pool.can_pay(effective_cost))
		{
			sim_pool.pay(effective_cost);
		}
		else
		{
			sim_pool = {};
		}
		if (eff.mana_color.has_value())
		{
			sim_pool.add(*eff.mana_color, eff.amount);
		}
		else
		{
			sim_pool.colorless += eff.amount;
		}

		const bool can_cast_sorcery_now =
			state.active_player == ai_player && state.stack.empty() &&
			(state.phase == Phase::main_1 || state.phase == Phase::main_2);
		int best_unlock = 0;
		bool skipped_self = false;
		for (std::size_t hi = 0; hi < me.hand.size(); ++hi)
		{
			const CardDef* hdef = catalog.find(me.hand[hi]);
			if (hdef == nullptr || hdef->type == CardType::land)
			{
				continue;
			}
			const bool card_is_instant_speed =
				(hdef->type == CardType::instant) || hdef->keywords.has(Keyword::flash);
			if (!can_cast_sorcery_now && !card_is_instant_speed)
			{
				continue;
			}
			if (!skipped_self && source_card != nullptr && hdef == source_card)
			{
				skipped_self = true;
				continue;
			}
			if (can_cast_card(state, catalog, ai_player, hi))
			{
				continue;
			}
			if (card_affordable_with_mana_pool(state, catalog, ai_player, *hdef, sim_pool,
											   base_lands, excluded_tap_perm_id))
			{
				const int unlock_val = 25 + hdef->cost.total() * 10;
				best_unlock = std::max(best_unlock, unlock_val);
			}
		}
		return best_unlock;
	}

	int score_token_effect_value(const MatchState& state, const CardCatalog& catalog, int ai_player,
								 const SpellEffect& eff) noexcept
	{
		const CardDef* token_def = catalog.find(eff.token_card_id);
		if (token_def == nullptr || eff.amount < 1)
		{
			return 0;
		}
		const int max_slots = available_token_slots(state, catalog, ai_player, eff.token_card_id);
		if (max_slots <= 0)
		{
			return 0;
		}
		const int count = std::min(eff.amount, max_slots);
		int unit_score = 0;
		if (token_def->type == CardType::creature)
		{
			unit_score = token_def->power * 3 + token_def->toughness * 2;
			if (token_def->keywords.has(Keyword::flying))
				unit_score += 4;
			if (token_def->keywords.has(Keyword::haste) || eff.haste)
				unit_score += 2;
			if (token_def->keywords.has(Keyword::first_strike))
				unit_score += 3;
			if (token_def->keywords.has(Keyword::deathtouch))
				unit_score += 5;
			if (token_def->keywords.has(Keyword::trample))
				unit_score += 3;
			if (token_def->keywords.has(Keyword::lifelink))
				unit_score += 4;
			if (token_def->keywords.has(Keyword::reach))
				unit_score += 2;
			unit_score = std::max(3, unit_score);
		}
		else if (token_def->type == CardType::artifact ||
				 (token_def->type == CardType::enchantment && !token_def->is_aura))
		{
			unit_score = 8 + token_def->cost.total() * 3 +
						 static_cast<int>(token_def->static_buffs.size()) * 8 +
						 static_cast<int>(token_def->activated_abilities.size()) * 5 +
						 static_cast<int>(token_def->triggers.size()) * 4;
		}
		else
		{
			return 0;
		}
		if (eff.enters_tapped)
		{
			unit_score = std::max(1, unit_score - 2);
		}
		if (eff.sacrifice_at_end_step && !eff.haste)
		{
			unit_score = std::max(1, unit_score / 2);
		}
		return count * unit_score;
	}

	int score_secondary_effect(const MatchState& state, const CardCatalog& catalog, int ai_player,
							   const SpellEffect& eff, const CardDef* source_card,
							   const ManaCost& cast_cost, const BattlefieldSnapshot& snap,
							   const ActivatedAbilityDef* source_ability = nullptr,
							   bool source_has_deathtouch = false, int source_permanent_id = 0)
	{
		const int opp = 1 - ai_player;
		const int ai_life = state.players[static_cast<std::size_t>(ai_player)].life;
		const int opp_life = state.players[static_cast<std::size_t>(opp)].life;

		switch (eff.kind)
		{
		case EffectKind::none:
			return 0;
		case EffectKind::draw_cards:
		{
			const std::size_t draw_count = static_cast<std::size_t>(std::max(1, eff.amount));
			const std::size_t lib_size =
				state.players[static_cast<std::size_t>(ai_player)].library.size();
			if (lib_size < draw_count)
			{
				return -10000;
			}
			if (lib_size == draw_count)
			{
				return -500;
			}
			return std::max(1, eff.amount) * 14;
		}
		case EffectKind::scry:
			return std::max(1, eff.amount) * 5;
		case EffectKind::gain_life:
			if (lifegain_prevented(state, catalog, ai_player))
			{
				return 0;
			}
			return std::max(1, eff.amount) * (ai_life <= 10 ? 6 : 3);
		case EffectKind::drain_life:
		{
			int val = std::max(1, eff.amount) * 6;
			if (!lifegain_prevented(state, catalog, ai_player))
			{
				val += std::max(1, eff.amount) * (ai_life <= 10 ? 5 : 3);
			}
			if (opp_life <= eff.amount)
			{
				val += 200;
			}
			return val;
		}
		case EffectKind::mill:
			return state.players[static_cast<std::size_t>(opp)].library.empty()
					   ? 0
					   : std::max(1, eff.amount) * 4;
		case EffectKind::discard_opponent:
			return state.players[static_cast<std::size_t>(opp)].hand.empty()
					   ? 0
					   : std::max(1, eff.amount) * 11;
		case EffectKind::opponent_sacrifices:
		{
			int opp_creatures = 0;
			for (const SnapshotEntry& e : snap.entries())
			{
				if (e.perm->controller == opp && e.is_creature)
					++opp_creatures;
			}
			return opp_creatures > 0 ? std::max(1, eff.amount) * 16 : 0;
		}
		case EffectKind::create_tokens:
			return score_token_effect_value(state, catalog, ai_player, eff);
		case EffectKind::create_token_copy:
			return eff.haste ? 20 * std::max(1, eff.amount) : 14 * std::max(1, eff.amount);
		case EffectKind::fetch_basic_land:
		{
			const auto& lib = state.players[static_cast<std::size_t>(ai_player)].library;
			for (const std::string& cid : lib)
			{
				const CardDef* ldef = catalog.find(cid);
				if (ldef != nullptr && is_basic_land_card(*ldef))
				{
					return (count_total_lands(state, catalog, ai_player) <= 4) ? 26 : 14;
				}
			}
			return 0;
		}
		case EffectKind::add_mana:
			return score_add_mana_unlock(state, catalog, ai_player, eff, source_card, cast_cost,
										 source_ability, source_permanent_id);
		case EffectKind::buff_until_eot:
			return std::max(4, eff.power_delta * 3 + eff.toughness_delta * 2 +
								   keyword_grant_bonus({}, eff.grants_keywords,
													   std::max(1, eff.power_delta), true, false));
		case EffectKind::add_plus_counters:
			return std::max(1, eff.amount) * 9;
		case EffectKind::deal_damage:
			return std::max(1, eff.amount) * 5;
		case EffectKind::deal_damage_all:
		{
			const SweeperDamageEstimate est = estimate_deal_damage_all(
				state, snap, ai_player, eff, source_card, source_has_deathtouch);
			if (eff.target == EffectTarget::any)
			{
				if (est.ai_player_damage >= ai_life)
				{
					return -10000;
				}
				if (est.opp_player_damage >= opp_life)
				{
					return 1000;
				}
			}
			return (est.opp_losses - est.ai_losses) * 2;
		}
		case EffectKind::destroy_all_creatures:
		{
			int ai_losses = 0;
			int opp_losses = 0;
			for (const SnapshotEntry& e : snap.entries())
			{
				if (!e.is_creature || e.keywords.has(Keyword::indestructible) ||
					e.perm->shield_counters > 0)
					continue;
				if (e.perm->controller == ai_player)
					ai_losses += creature_value(e);
				else
					opp_losses += creature_value(e);
			}
			return (opp_losses - ai_losses) * 2;
		}
		case EffectKind::destroy_creature:
		case EffectKind::exile_creature:
			return 18;
		case EffectKind::bounce_creature:
		case EffectKind::destroy_support:
			return 12;
		case EffectKind::tap_creature:
			return 8;
		case EffectKind::reanimate_creature:
		case EffectKind::return_from_graveyard:
			return 14;
		case EffectKind::counter_spell:
		case EffectKind::fight:
			return 8;
		case EffectKind::prevent_combat_damage:
			return 12;
		case EffectKind::add_shield_counters:
		case EffectKind::add_minus_counters:
			return std::max(1, eff.amount) * 9;
		case EffectKind::add_keyword_counter:
			return std::max(4, keyword_grant_bonus({}, eff.grants_keywords, 2, false, false));
		case EffectKind::add_stun_counters:
			return std::max(1, eff.amount) * 7;
		case EffectKind::add_charge_counters:
			return std::max(1, eff.amount) * 6;
		case EffectKind::transform_permanent:
			return 12;
		}
		return 0;
	}
} // namespace

namespace internal
{
	bool evaluate_spell_target(const MatchState& state, const CardCatalog& catalog, int ai_player,
							   CardType card_type, const ManaCost& cast_cost,
							   std::span<const SpellEffect> effects, Target& out_target,
							   Target& out_secondary_target, int& out_score,
							   const CardDef* source_card, AiDifficulty difficulty,
							   const ActivatedAbilityDef* source_ability, int source_permanent_id,
							   std::optional<std::size_t> excluded_graveyard_index,
							   const AiProfile* profile)
	{
		const int opp = 1 - ai_player;
		const int opp_life = state.players[static_cast<std::size_t>(opp)].life;
		const int ai_life = state.players[static_cast<std::size_t>(ai_player)].life;
		const bool is_opp_attackers = state.active_player == opp &&
									  state.phase == Phase::combat_attackers &&
									  state.combat.attackers_declared;
		const bool is_combat_window =
			is_opp_attackers ||
			(state.active_player == ai_player && state.phase == Phase::combat_attackers &&
			 state.combat.attackers_declared) ||
			(state.phase == Phase::combat_blockers && state.combat.blockers_declared) ||
			state.phase == Phase::combat_first_strike_damage;
		const bool is_opp_end = (state.active_player == opp && state.phase == Phase::end);
		const bool is_instant_speed =
			(card_type == CardType::instant) ||
			(source_card != nullptr && source_card->keywords.has(Keyword::flash));

		out_target = {};
		out_secondary_target = {};
		out_score = -1;

		const int excluded_tap_perm_id =
			(source_ability != nullptr && source_ability->tap && source_permanent_id > 0)
				? source_permanent_id
				: 0;
		auto can_afford_targets = [&](const Target& t1, const Target& t2 = {})
		{
			const ManaCost total =
				(source_ability != nullptr)
					? effective_ability_cost(state, catalog, ai_player, *source_ability, t1,
											 source_card)
					: effective_cast_cost_with_base(state, catalog, ai_player, cast_cost, t1, t2, 0,
													source_card);
			return (excluded_tap_perm_id > 0
						? plan_auto_tap_excluding_perm_local(state, catalog, ai_player, total,
															 excluded_tap_perm_id)
						: plan_auto_tap_detailed(state, catalog, ai_player, total))
				.has_value();
		};

		if (card_type == CardType::creature)
		{
			const bool has_flash =
				(source_card != nullptr && source_card->keywords.has(Keyword::flash));
			if (has_flash && difficulty != AiDifficulty::rookie)
			{
				const bool has_haste = source_card->keywords.has(Keyword::haste);
				const bool has_lord_or_etb =
					!source_card->static_buffs.empty() || creature_has_combat_etb(*source_card);
				if (!has_haste && !has_lord_or_etb &&
					(state.active_player == ai_player || (!is_opp_attackers && !is_opp_end)))
				{
					return false;
				}
			}

			int score = 40 + cast_cost.total() * 5;
			if (source_card != nullptr)
			{
				if (source_card->keywords.has(Keyword::haste))
					score += 15;
				if (source_card->keywords.has(Keyword::trample))
					score += 4;
				if (source_card->keywords.has(Keyword::lifelink))
					score += 5;
				if (source_card->keywords.has(Keyword::reach))
					score += 3;
				if (source_card->keywords.has(Keyword::flying))
					score += 4;
				if (source_card->keywords.has(Keyword::deathtouch))
					score += 4;
				for (const TriggerDef& trig : source_card->triggers)
				{
					score += (trig.event == TriggerEvent::when_enters) ? 8 : 5;
				}
				if (has_flash && is_opp_attackers)
				{
					score += 24;
				}
				else if (has_flash && is_opp_end)
				{
					score += 14;
				}
			}
			out_score = score;
			return true;
		}

		if (card_type == CardType::artifact)
		{
			int score = 36 + cast_cost.total() * 4;
			if (source_card != nullptr && source_card->is_equipment)
			{
				score += source_card->grants_power * 4 + source_card->grants_toughness * 2;
				score += keyword_grant_bonus({}, source_card->grants_keywords,
											 source_card->grants_power, false, false);
				if (source_card->grants_ward_cost > 0)
					score += source_card->grants_ward_cost * 3;
				for (const Permanent& perm : state.battlefield)
				{
					if (perm.controller == ai_player)
					{
						const CardDef* pdef = catalog.find(perm.card_id);
						if (pdef != nullptr && pdef->type == CardType::creature)
						{
							score += 12;
							break;
						}
					}
				}
			}
			else if (source_card != nullptr)
			{
				score += static_cast<int>(source_card->cost_modifiers.size()) * 6 +
						 static_cast<int>(source_card->static_rules.size()) * 6 +
						 static_cast<int>(source_card->activated_abilities.size()) * 4;
			}
			out_score = score;
			return true;
		}

		if (card_type == CardType::enchantment)
		{
			if (source_card == nullptr || !source_card->is_aura)
			{
				int score = 35 + cast_cost.total() * 4;
				if (source_card != nullptr)
				{
					score += static_cast<int>(source_card->static_buffs.size()) * 10 +
							 static_cast<int>(source_card->cost_modifiers.size()) * 6 +
							 static_cast<int>(source_card->static_rules.size()) * 6;
				}
				out_score = score;
				return true;
			}
			const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
			const bool friendly_only =
				(source_card->aura_target == EffectTarget::friendly_creature);
			const bool is_buff =
				source_card->grants_power > 0 || source_card->grants_toughness > 0 ||
				has_positive_keyword(source_card->grants_keywords) ||
				source_card->grants_ward_cost > 0 || !source_card->grants_protection_colors.empty();
			int best_id = -1;
			int best_val = -1000000;
			for (const SnapshotEntry& entry : snap.entries())
			{
				const Permanent& perm = *entry.perm;
				if (!entry.is_creature)
				{
					continue;
				}
				const Target candidate{TargetKind::permanent, perm.instance_id};
				if (is_buff && perm.controller == ai_player &&
					snap.is_targetable_by(entry, ai_player, source_card))
				{
					const int new_toughness = entry.toughness + source_card->grants_toughness;
					if (source_card->grants_toughness < 0 &&
						(new_toughness <= 0 || (!entry.keywords.has(Keyword::indestructible) &&
												new_toughness <= perm.damage)))
					{
						continue;
					}
					if (!can_afford_targets(candidate))
					{
						continue;
					}
					const int val =
						creature_value(entry) +
						keyword_grant_bonus(entry.keywords, source_card->grants_keywords,
											entry.power + source_card->grants_power, false, false);
					if (val > best_val)
					{
						best_val = val;
						best_id = perm.instance_id;
					}
				}
				else if (!is_buff && !friendly_only && perm.controller == opp &&
						 snap.is_targetable_by(entry, ai_player, source_card))
				{
					if (source_card->grants_power >= 0 && source_card->grants_toughness >= 0 &&
						has_negative_keyword(source_card->grants_keywords) &&
						creature_already_has_negative_keywords(entry.keywords,
															   source_card->grants_keywords))
					{
						continue;
					}
					if (!can_afford_targets(candidate))
					{
						continue;
					}
					const int val = creature_value(entry);
					if (val > best_val)
					{
						best_val = val;
						best_id = perm.instance_id;
					}
				}
			}
			if (best_id >= 0)
			{
				out_target = Target{TargetKind::permanent, best_id};
				out_score = 48 + best_val;
				return true;
			}
			return false;
		}

		if (effects.empty())
		{
			return false;
		}

		std::size_t primary_idx = 0;
		bool found_targeted = false;
		std::size_t total_draw_count = 0;
		for (std::size_t i = 0; i < effects.size(); ++i)
		{
			if (effects[i].kind == EffectKind::draw_cards)
			{
				total_draw_count += static_cast<std::size_t>(std::max(1, effects[i].amount));
			}
			if (effects[i].kind == EffectKind::fight)
			{
				primary_idx = i;
				found_targeted = true;
				break;
			}
			if (!found_targeted && effect_requires_target(effects[i]))
			{
				primary_idx = i;
				found_targeted = true;
			}
		}
		// Continue summing draws past an early fight effect.
		for (std::size_t i = primary_idx + 1;
			 i < effects.size() && effects[primary_idx].kind == EffectKind::fight; ++i)
		{
			if (effects[i].kind == EffectKind::draw_cards)
			{
				total_draw_count += static_cast<std::size_t>(std::max(1, effects[i].amount));
			}
		}
		const std::size_t ai_lib_size =
			state.players[static_cast<std::size_t>(ai_player)].library.size();
		if (total_draw_count > 0 && ai_lib_size < total_draw_count)
		{
			return false;
		}
		const SpellEffect& primary_eff = effects[primary_idx];
		const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
		KeywordFlags source_keywords{};
		if (source_ability != nullptr)
		{
			if (const SnapshotEntry* src_entry = find_source_ability_entry(
					snap, ai_player, source_card, source_ability, source_permanent_id);
				src_entry != nullptr)
			{
				source_keywords = src_entry->keywords;
			}
			else if (source_card != nullptr)
			{
				source_keywords = source_card->keywords;
			}
		}
		else if (source_card != nullptr)
		{
			source_keywords = source_card->keywords;
		}
		const bool source_has_deathtouch = source_keywords.has(Keyword::deathtouch);
		const bool has_extra_effects = (effects.size() > 1);
		bool primary_ok = false;
		bool propagate_primary_penalty = false;
		int primary_score = -1;

		switch (primary_eff.kind)
		{
		case EffectKind::none:
			primary_ok = false;
			break;
		case EffectKind::draw_cards:
		{
			const std::size_t draw_count =
				static_cast<std::size_t>(std::max(1, primary_eff.amount));
			if (ai_lib_size <= draw_count)
			{
				primary_score = -500;
				propagate_primary_penalty = true;
				break;
			}
			if (state.players[static_cast<std::size_t>(ai_player)].hand.size() <= 5 || is_opp_end ||
				!is_instant_speed)
			{
				primary_score = 38 + primary_eff.amount * 8;
				primary_ok = true;
			}
			break;
		}
		case EffectKind::gain_life:
			if (!lifegain_prevented(state, catalog, ai_player) &&
				(ai_life <= 12 || is_opp_end || !is_instant_speed))
			{
				primary_score = (ai_life <= 8) ? 75 : (ai_life <= 12 ? 32 : 18);
				primary_ok = true;
			}
			break;
		case EffectKind::scry:
			primary_score = is_opp_end ? 36 : 28 + primary_eff.amount * 4;
			primary_ok = true;
			break;
		case EffectKind::mill:
			if (!state.players[static_cast<std::size_t>(opp)].library.empty())
			{
				primary_score = 26 + primary_eff.amount * 5;
				if (state.players[static_cast<std::size_t>(opp)].library.size() <=
					static_cast<std::size_t>(primary_eff.amount))
				{
					primary_score = 88;
				}
				primary_ok = true;
			}
			break;
		case EffectKind::discard_opponent:
			if (!state.players[static_cast<std::size_t>(opp)].hand.empty())
			{
				primary_score = 42 + primary_eff.amount * 10;
				primary_ok = true;
			}
			break;
		case EffectKind::deal_damage_all:
		{
			const SweeperDamageEstimate est = estimate_deal_damage_all(
				state, snap, ai_player, primary_eff, source_card, source_has_deathtouch);
			const int ai_dmg_val = est.ai_creatures_killed * 8;
			const int opp_dmg_val = est.opp_creatures_killed * 8;
			if (primary_eff.target == EffectTarget::any && est.opp_player_damage >= opp_life &&
				est.ai_player_damage < ai_life)
			{
				primary_score = 1000;
				primary_ok = true;
				break;
			}
			if (primary_eff.target == EffectTarget::any && est.ai_player_damage >= ai_life)
			{
				return false;
			}
			if (est.opp_losses + opp_dmg_val > est.ai_losses + ai_dmg_val + 4)
			{
				primary_score = 62 + (est.opp_losses - est.ai_losses) * 3;
				primary_ok = true;
			}
			else
			{
				primary_score = (est.opp_losses - est.ai_losses) * 2;
				propagate_primary_penalty = true;
			}
			break;
		}
		case EffectKind::destroy_all_creatures:
		{
			int ai_losses = 0;
			int opp_losses = 0;
			int raw_ai_losses = 0;
			int raw_opp_losses = 0;
			for (const SnapshotEntry& entry : snap.entries())
			{
				if (!entry.is_creature || entry.keywords.has(Keyword::indestructible) ||
					entry.perm->shield_counters > 0)
				{
					continue;
				}
				const int raw_v = creature_value(entry);
				if (entry.perm->controller == ai_player)
				{
					raw_ai_losses += raw_v;
					ai_losses += raw_v + 6;
				}
				else
				{
					raw_opp_losses += raw_v;
					opp_losses += raw_v + 6;
				}
			}
			if (opp_losses > ai_losses + 6)
			{
				primary_score = 70 + (opp_losses - ai_losses) * 3;
				primary_ok = true;
			}
			else
			{
				primary_score = (raw_opp_losses - raw_ai_losses) * 2;
				propagate_primary_penalty = true;
			}
			break;
		}
		case EffectKind::bounce_creature:
		{
			const bool gate_instant = is_instant_speed && difficulty != AiDifficulty::rookie &&
									  !is_combat_window && !is_opp_end;
			int best_id = -1;
			int best_val = -1;
			for (const SnapshotEntry& entry : snap.entries())
			{
				const Permanent& perm = *entry.perm;
				if (perm.controller != opp || !entry.is_creature ||
					!snap.is_targetable_by(entry, ai_player, source_card))
				{
					continue;
				}
				if (gate_instant && !is_urgent_removal_target(state, entry, ai_player))
				{
					continue;
				}
				const Target candidate{TargetKind::permanent, perm.instance_id};
				if (!is_valid_effect_target(state, catalog, ai_player, primary_eff, candidate,
											source_card) ||
					!can_afford_targets(candidate))
				{
					continue;
				}
				int val = creature_value(entry);
				if (perm.is_token)
					val += 10;
				if (is_in_combat_as_attacker_or_blocker(state, perm.instance_id))
					val += 8;
				if (val > best_val)
				{
					best_val = val;
					best_id = perm.instance_id;
				}
			}
			if (best_id >= 0)
			{
				out_target = Target{TargetKind::permanent, best_id};
				primary_score = 52 + best_val * 3;
				primary_ok = true;
			}
			break;
		}
		case EffectKind::destroy_support:
		{
			int best_id = -1;
			int best_val = -1;
			for (const SnapshotEntry& entry : snap.entries())
			{
				const Permanent& perm = *entry.perm;
				if (perm.controller != opp || entry.def == nullptr ||
					!is_support_card(*entry.def) ||
					!snap.is_targetable_by(entry, ai_player, source_card))
				{
					continue;
				}
				const Target candidate{TargetKind::permanent, perm.instance_id};
				if (!can_afford_targets(candidate))
				{
					continue;
				}
				if (entry.keywords.has(Keyword::indestructible))
				{
					continue;
				}
				const CardDef* sdef = entry.def;
				const int val = 14 + sdef->cost.total() * 5 +
								static_cast<int>(sdef->static_buffs.size()) * 10 +
								static_cast<int>(sdef->static_rules.size()) * 6 +
								static_cast<int>(sdef->cost_modifiers.size()) * 5;
				if (val > best_val)
				{
					best_val = val;
					best_id = perm.instance_id;
				}
			}
			if (best_id >= 0)
			{
				out_target = Target{TargetKind::permanent, best_id};
				primary_score = 56 + best_val;
				primary_ok = true;
			}
			break;
		}
		case EffectKind::reanimate_creature:
		case EffectKind::return_from_graveyard:
		{
			if (primary_eff.kind == EffectKind::reanimate_creature &&
				!has_slot_for_creature(state, catalog, ai_player))
			{
				break;
			}
			const auto legal = legal_targets_for_effect(state, catalog, ai_player, primary_eff);
			const PlayerState& ps = state.players[static_cast<std::size_t>(ai_player)];
			int best_gy_id = -1;
			int best_val = -1;
			for (const Target& t : legal)
			{
				if (t.kind != TargetKind::graveyard_card)
				{
					continue;
				}
				const std::optional<std::size_t> gy_idx = find_graveyard_index_by_target(ps, t.id);
				if (!gy_idx.has_value())
				{
					continue;
				}
				if (excluded_graveyard_index.has_value() && *gy_idx == *excluded_graveyard_index)
				{
					continue;
				}
				const CardDef* gdef = catalog.find(ps.graveyard[*gy_idx]);
				if (gdef == nullptr)
				{
					continue;
				}
				const int val = score_graveyard_card(*gdef);
				if (val > best_val)
				{
					best_val = val;
					best_gy_id = t.id;
				}
			}
			if (best_gy_id >= 0)
			{
				out_target = Target{TargetKind::graveyard_card, best_gy_id};
				primary_score =
					(primary_eff.kind == EffectKind::reanimate_creature ? 64 : 48) + best_val;
				primary_ok = true;
			}
			break;
		}
		case EffectKind::add_mana:
		{
			const int unlock =
				score_add_mana_unlock(state, catalog, ai_player, primary_eff, source_card,
									  cast_cost, source_ability, source_permanent_id);
			if (unlock > 0)
			{
				primary_score = unlock;
				primary_ok = true;
			}
			break;
		}
		case EffectKind::drain_life:
			if (primary_eff.amount > 0)
			{
				if (opp_life <= primary_eff.amount)
				{
					primary_score = 1000;
					primary_ok = true;
					break;
				}
				const bool prevented = lifegain_prevented(state, catalog, ai_player);
				primary_score = (prevented ? 26 : 44) + primary_eff.amount * (prevented ? 5 : 8) +
								(!prevented && ai_life <= 10 ? 18 : 0);
				primary_ok = true;
			}
			break;
		case EffectKind::opponent_sacrifices:
		{
			int opp_creatures = 0;
			int best_opp_val = 0;
			int worst_opp_val = 1000000;
			for (const SnapshotEntry& entry : snap.entries())
			{
				if (entry.perm->controller != opp || !entry.is_creature)
				{
					continue;
				}
				++opp_creatures;
				const int v = creature_value(entry);
				best_opp_val = std::max(best_opp_val, v);
				worst_opp_val = std::min(worst_opp_val, v);
			}
			if (opp_creatures > 0)
			{
				const int expected = (opp_creatures <= std::max(1, primary_eff.amount))
										 ? best_opp_val
										 : worst_opp_val;
				primary_score = 54 + expected * 3;
				primary_ok = true;
			}
			break;
		}
		case EffectKind::fetch_basic_land:
		{
			const auto& lib = state.players[static_cast<std::size_t>(ai_player)].library;
			bool has_basic = false;
			for (const std::string& cid : lib)
			{
				const CardDef* ldef = catalog.find(cid);
				if (ldef != nullptr && is_basic_land_card(*ldef))
				{
					has_basic = true;
					break;
				}
			}
			if (has_basic)
			{
				const int total_lands = count_total_lands(state, catalog, ai_player);
				primary_score = (total_lands <= 4) ? 58 : 34;
				primary_ok = true;
			}
			break;
		}
		case EffectKind::fight:
		{
			const bool is_two_target_fight_spell =
				source_ability == nullptr &&
				(card_type == CardType::instant || card_type == CardType::sorcery);
			if (is_two_target_fight_spell)
			{
				int best_fight_score = -1;
				Target best_t1;
				Target best_t2;
				for (const SnapshotEntry& mine : snap.entries())
				{
					if (mine.perm == nullptr || !mine.is_creature ||
						mine.perm->controller != ai_player ||
						!snap.is_targetable_by(mine, ai_player, source_card))
					{
						continue;
					}
					const Target t1{TargetKind::permanent, mine.perm->instance_id};
					for (const SnapshotEntry& theirs : snap.entries())
					{
						if (theirs.perm == nullptr || !theirs.is_creature ||
							theirs.perm->controller != opp ||
							theirs.perm->instance_id == mine.perm->instance_id ||
							!snap.is_targetable_by(theirs, ai_player, source_card))
						{
							continue;
						}
						const Target t2{TargetKind::permanent, theirs.perm->instance_id};
						if (!can_afford_targets(t1, t2))
						{
							continue;
						}
						const bool i_kill =
							creature_kills(state, *mine.perm, *theirs.perm, catalog);
						const bool they_kill =
							creature_kills(state, *theirs.perm, *mine.perm, catalog);
						if (!i_kill)
						{
							continue;
						}
						const int my_val = creature_value(mine);
						const int their_val = creature_value(theirs);
						int s = -1;
						if (!they_kill)
						{
							s = 68 + their_val * 4;
						}
						else if (their_val >= my_val)
						{
							s = 46 + (their_val - my_val) * 3;
						}
						if (s > best_fight_score)
						{
							best_fight_score = s;
							best_t1 = t1;
							best_t2 = t2;
						}
					}
				}
				if (best_fight_score >= 0)
				{
					out_target = best_t1;
					out_secondary_target = best_t2;
					primary_score = best_fight_score;
					primary_ok = true;
				}
				break;
			}
			const SnapshotEntry* src = find_source_ability_entry(
				snap, ai_player, source_card, source_ability, source_permanent_id);
			if (src == nullptr || src->perm == nullptr || !src->is_creature)
			{
				break;
			}
			const int my_val = creature_value(*src);
			int best_id = -1;
			int best_fight_score = -1;
			for (const SnapshotEntry& entry : snap.entries())
			{
				const Permanent& perm = *entry.perm;
				if (perm.controller != opp || !entry.is_creature ||
					perm.instance_id == src->perm->instance_id ||
					!snap.is_targetable_by(entry, ai_player, source_card))
					continue;
				const Target candidate{TargetKind::permanent, perm.instance_id};
				if (!is_valid_effect_target(state, catalog, ai_player, primary_eff, candidate,
											source_card) ||
					!can_afford_targets(candidate))
				{
					continue;
				}
				const bool i_kill = creature_kills(state, *src->perm, perm, catalog);
				const bool they_kill = creature_kills(state, perm, *src->perm, catalog);
				if (!i_kill)
				{
					continue;
				}
				const int their_val = creature_value(entry);
				int s = -1;
				if (!they_kill)
				{
					s = 68 + their_val * 4;
				}
				else if (their_val >= my_val)
				{
					s = 46 + (their_val - my_val) * 3;
				}
				if (s > best_fight_score)
				{
					best_fight_score = s;
					best_id = perm.instance_id;
				}
			}
			if (best_id >= 0)
			{
				out_target = Target{TargetKind::permanent, best_id};
				primary_score = best_fight_score;
				primary_ok = true;
			}
			break;
		}
		case EffectKind::deal_damage:
		{
			const Target opp_face{TargetKind::player, opp};
			if (unprevented_damage_to_player(state, opp, primary_eff.amount) >= opp_life &&
				is_valid_effect_target(state, catalog, ai_player, primary_eff, opp_face,
									   source_card))
			{
				out_target = opp_face;
				primary_score = 1000;
				primary_ok = true;
				break;
			}
			int best_id = -1;
			int best_val = -1;
			for (const SnapshotEntry& entry : snap.entries())
			{
				const Permanent& perm = *entry.perm;
				if (perm.controller != opp || !entry.is_creature ||
					!snap.is_targetable_by(entry, ai_player, source_card) ||
					source_matches_protection(entry.protection_colors, source_card))
				{
					continue;
				}
				const Target candidate{TargetKind::permanent, perm.instance_id};
				if (!is_valid_effect_target(state, catalog, ai_player, primary_eff, candidate,
											source_card) ||
					!can_afford_targets(candidate))
				{
					continue;
				}
				const int effective_dmg =
					unprevented_damage_to_creature(state, entry, primary_eff.amount);
				const int needed = lethal_damage_needed(source_has_deathtouch, entry.toughness,
														perm.damage, perm.dealt_deathtouch_damage);
				if (!entry.keywords.has(Keyword::indestructible) && perm.shield_counters == 0 &&
					(needed == 0 || (effective_dmg > 0 && effective_dmg >= needed)))
				{
					int val = creature_value(entry) * 5;
					if (is_in_combat_as_attacker_or_blocker(state, perm.instance_id))
					{
						val += 20;
					}
					if (val > best_val)
					{
						best_val = val;
						best_id = perm.instance_id;
					}
				}
			}
			const bool aggro_face = (profile != nullptr && profile->aggression > 1.2f);
			const int face_life_cap = aggro_face ? 14 : 8;
			const bool can_burn_face = is_valid_effect_target(state, catalog, ai_player,
															  primary_eff, opp_face, source_card);
			if (aggro_face && can_burn_face && opp_life <= 10 && best_val < 110)
			{
				out_target = opp_face;
				primary_score = 45 + (10 - opp_life) * 4;
				primary_ok = true;
				break;
			}
			if (best_id >= 0)
			{
				out_target = Target{TargetKind::permanent, best_id};
				primary_score = 55 + best_val;
				primary_ok = true;
				break;
			}
			// Check opponent Loyalty Allies for EffectTarget::any burn/damage spells.
			int best_ally_id = -1;
			int best_ally_score = -1;
			for (const SnapshotEntry& entry : snap.entries())
			{
				const Permanent& perm = *entry.perm;
				if (perm.controller != opp || !entry.is_ally || entry.def == nullptr ||
					!snap.is_targetable_by(entry, ai_player, source_card) ||
					source_matches_protection(entry.protection_colors, source_card))
				{
					continue;
				}
				const Target candidate{TargetKind::permanent, perm.instance_id};
				if (!is_valid_effect_target(state, catalog, ai_player, primary_eff, candidate,
											source_card) ||
					!can_afford_targets(candidate))
				{
					continue;
				}
				const int effective_dmg =
					unprevented_damage_to_creature(state, entry, primary_eff.amount);
				if (effective_dmg <= 0)
				{
					continue;
				}
				const int aval = ally_value(perm, *entry.def, catalog);
				int s = -1;
				if (effective_dmg >= perm.loyalty_counters)
				{
					s = 58 + aval * 2;
				}
				else if (aval >= 30 || is_opp_end ||
						 (state.active_player == ai_player && state.phase == Phase::main_2))
				{
					s = 28 + effective_dmg * 6 + aval / 2;
				}
				if (s > best_ally_score)
				{
					best_ally_score = s;
					best_ally_id = perm.instance_id;
				}
			}
			if (best_ally_id >= 0 && best_ally_score >= (aggro_face ? 45 : 28))
			{
				out_target = Target{TargetKind::permanent, best_ally_id};
				primary_score = best_ally_score;
				primary_ok = true;
				break;
			}
			if ((is_opp_end || (state.active_player == ai_player && state.phase == Phase::main_2 &&
								opp_life <= face_life_cap)) &&
				can_burn_face)
			{
				out_target = opp_face;
				primary_score = aggro_face ? 30 : 22;
				primary_ok = true;
			}
			break;
		}
		case EffectKind::destroy_creature:
		case EffectKind::exile_creature:
		{
			const bool gate_instant = is_instant_speed && difficulty != AiDifficulty::rookie &&
									  !is_combat_window && !is_opp_end;
			int best_id = -1;
			int best_val = -1;
			for (const SnapshotEntry& entry : snap.entries())
			{
				const Permanent& perm = *entry.perm;
				if (perm.controller != opp || !entry.is_creature ||
					!snap.is_targetable_by(entry, ai_player, source_card))
				{
					continue;
				}
				if (primary_eff.kind == EffectKind::destroy_creature &&
					entry.keywords.has(Keyword::indestructible))
				{
					continue;
				}
				if (gate_instant && !is_urgent_removal_target(state, entry, ai_player))
				{
					continue;
				}
				const Target candidate{TargetKind::permanent, perm.instance_id};
				if (!is_valid_effect_target(state, catalog, ai_player, primary_eff, candidate,
											source_card) ||
					!can_afford_targets(candidate))
				{
					continue;
				}
				int val = creature_value(entry);
				if (primary_eff.kind == EffectKind::destroy_creature && perm.shield_counters > 0)
				{
					val = std::max(1, val / 3);
				}
				if (primary_eff.kind == EffectKind::exile_creature)
				{
					for (const TriggerDef& trig : entry.def->triggers)
					{
						if (trig.event == TriggerEvent::when_dies)
						{
							val += 8;
						}
					}
				}
				if (val > best_val)
				{
					best_val = val;
					best_id = perm.instance_id;
				}
			}
			if (best_id >= 0)
			{
				out_target = Target{TargetKind::permanent, best_id};
				primary_score =
					(primary_eff.kind == EffectKind::exile_creature ? 64 : 60) + best_val * 4;
				primary_ok = true;
			}
			break;
		}
		case EffectKind::counter_spell:
		{
			int best_stack_id = -1;
			int best_score = -1;
			for (std::size_t i = state.stack.size(); i > 0; --i)
			{
				const StackItem& item = state.stack[i - 1];
				if (item.kind != StackItemKind::spell || item.controller == ai_player)
				{
					continue;
				}
				const Target candidate{TargetKind::stack_item, item.stack_id};
				if (!is_valid_effect_target(state, catalog, ai_player, primary_eff, candidate))
				{
					continue;
				}
				const CardDef* sdef = catalog.find(item.card_id);
				int total_cmc = item.chosen_x;
				int impact = 10;
				bool is_lethal = false;
				bool is_counter_war = false;
				if (sdef != nullptr)
				{
					total_cmc += sdef->cost.total();
					if (sdef->type == CardType::creature)
					{
						impact = base_def_value(*sdef, true, catalog);
					}
					else if (sdef->type == CardType::sorcery || sdef->type == CardType::instant)
					{
						int eff_sum = 0;
						if (!sdef->modal_options.empty() && item.chosen_mode >= 0 &&
							static_cast<std::size_t>(item.chosen_mode) < sdef->modal_options.size())
						{
							const ModalOption& mo =
								sdef->modal_options[static_cast<std::size_t>(item.chosen_mode)];
							const auto& effs = mo.effects;
							for (const SpellEffect& se : effs)
							{
								const SpellEffect applied =
									se.use_x ? apply_x_to_effect(se, item.chosen_x) : se;
								eff_sum += trigger_effect_score(applied, catalog);
								if ((applied.kind == EffectKind::deal_damage ||
									 applied.kind == EffectKind::drain_life) &&
									(applied.kind == EffectKind::drain_life ||
									 (item.target.kind == TargetKind::player &&
									  item.target.id == ai_player)) &&
									applied.amount >= ai_life)
								{
									is_lethal = true;
								}
								if (applied.kind == EffectKind::deal_damage_all &&
									applied.target == EffectTarget::any &&
									applied.amount >= ai_life)
								{
									is_lethal = true;
								}
								if (applied.kind == EffectKind::counter_spell)
								{
									is_counter_war = true;
								}
							}
						}
						else
						{
							const auto& effs = sdef->effects;
							for (const SpellEffect& se : effs)
							{
								const SpellEffect applied =
									se.use_x ? apply_x_to_effect(se, item.chosen_x) : se;
								eff_sum += trigger_effect_score(applied, catalog);
								if ((applied.kind == EffectKind::deal_damage ||
									 applied.kind == EffectKind::drain_life) &&
									(applied.kind == EffectKind::drain_life ||
									 (item.target.kind == TargetKind::player &&
									  item.target.id == ai_player)) &&
									applied.amount >= ai_life)
								{
									is_lethal = true;
								}
								if (applied.kind == EffectKind::deal_damage_all &&
									applied.target == EffectTarget::any &&
									applied.amount >= ai_life)
								{
									is_lethal = true;
								}
								if (applied.kind == EffectKind::counter_spell)
								{
									is_counter_war = true;
								}
							}
						}
						impact = std::max(6, eff_sum);
					}
					else
					{
						impact = base_def_value(*sdef, false, catalog);
					}
				}

				if (difficulty == AiDifficulty::master && !is_lethal && !is_counter_war &&
					total_cmc <= 1 && impact <= 10 && ai_life > 10)
				{
					continue;
				}

				int score =
					is_lethal ? 980 : (40 + total_cmc * 8 + impact + (is_counter_war ? 35 : 0));
				if (score > best_score)
				{
					best_score = score;
					best_stack_id = item.stack_id;
				}
			}
			if (best_stack_id >= 0)
			{
				out_target = Target{TargetKind::stack_item, best_stack_id};
				primary_score = best_score;
				primary_ok = true;
			}
			break;
		}
		case EffectKind::tap_creature:
		{
			const bool before_opp_attacks = state.active_player == opp &&
											state.phase == Phase::main_1 &&
											state.consecutive_passes == 1;
			const bool before_opp_blocks = state.active_player == ai_player &&
										   state.phase == Phase::combat_attackers &&
										   state.combat.attackers_declared;
			const bool own_main1_sorcery = !is_instant_speed && state.active_player == ai_player &&
										   state.phase == Phase::main_1 && state.stack.empty();
			if (!before_opp_attacks && !before_opp_blocks && !own_main1_sorcery)
			{
				break;
			}
			int best_id = -1;
			int best_val = -1;
			for (const SnapshotEntry& entry : snap.entries())
			{
				const Permanent& perm = *entry.perm;
				if (perm.controller != opp || perm.tapped || !entry.is_creature ||
					!snap.is_targetable_by(entry, ai_player, source_card))
				{
					continue;
				}
				const Target candidate{TargetKind::permanent, perm.instance_id};
				if (!is_valid_effect_target(state, catalog, ai_player, primary_eff, candidate,
											source_card) ||
					!can_afford_targets(candidate))
				{
					continue;
				}
				if (before_opp_attacks && !snap.can_attack(state, entry))
				{
					continue;
				}
				const int val = creature_value(entry);
				if (val > best_val)
				{
					best_val = val;
					best_id = perm.instance_id;
				}
			}
			if (best_id >= 0)
			{
				out_target = Target{TargetKind::permanent, best_id};
				primary_score = 50 + best_val * 2;
				primary_ok = true;
			}
			break;
		}
		case EffectKind::buff_until_eot:
		{
			const bool own_main1_sorcery = !is_instant_speed && state.active_player == ai_player &&
										   state.phase == Phase::main_1 && state.stack.empty();
			if (is_debuff_buff_effect(primary_eff))
			{
				if (primary_eff.target == EffectTarget::friendly_creature ||
					primary_eff.target == EffectTarget::self)
				{
					break;
				}
				const bool before_opp_attacks = state.active_player == opp &&
												state.phase == Phase::main_1 &&
												state.consecutive_passes == 1;
				const bool before_opp_blocks =
					state.active_player == ai_player &&
					(state.phase == Phase::main_1 ||
					 (state.phase == Phase::combat_attackers && state.combat.attackers_declared));
				int best_id = -1;
				int best_score = -1;
				for (const SnapshotEntry& entry : snap.entries())
				{
					const Permanent& perm = *entry.perm;
					if (perm.controller != opp || !entry.is_creature ||
						!snap.is_targetable_by(entry, ai_player, source_card))
					{
						continue;
					}
					const Target candidate{TargetKind::permanent, perm.instance_id};
					if (!is_valid_effect_target(state, catalog, ai_player, primary_eff, candidate,
												source_card) ||
						!can_afford_targets(candidate))
					{
						continue;
					}
					const int new_t = entry.toughness + primary_eff.toughness_delta;
					const bool kills =
						(new_t <= 0) ||
						(!entry.keywords.has(Keyword::indestructible) && new_t <= perm.damage);
					const bool stat_debuff =
						(primary_eff.power_delta < 0 || primary_eff.toughness_delta < 0);
					const bool kw_redundant = creature_already_has_negative_keywords(
						entry.keywords, primary_eff.grants_keywords);
					if (!stat_debuff && kw_redundant)
					{
						continue;
					}
					const int rem_hits = remaining_combat_hits(state, entry);
					const bool in_combat =
						is_combat_window && rem_hits > 0 &&
						is_in_combat_as_attacker_or_blocker(state, perm.instance_id);
					const bool blocks_attack =
						(primary_eff.grants_keywords.has(Keyword::cant_attack) ||
						 primary_eff.grants_keywords.has(Keyword::defender)) &&
						!entry.keywords.has(Keyword::cant_attack) &&
						!entry.keywords.has(Keyword::defender) && before_opp_attacks &&
						snap.can_attack(state, entry);
					const bool blocks_block =
						primary_eff.grants_keywords.has(Keyword::cant_block) &&
						!entry.keywords.has(Keyword::cant_block) && before_opp_blocks &&
						!perm.tapped;
					if (!kills && !in_combat && !blocks_attack && !blocks_block &&
						!own_main1_sorcery)
					{
						continue;
					}
					int s = kills ? (60 + creature_value(entry) * 4)
								  : (46 + creature_value(entry) + (-primary_eff.power_delta) * 3 +
									 (-primary_eff.toughness_delta) * 2);
					if (in_combat)
						s += 16;
					if (blocks_attack || blocks_block)
						s += 14;
					if (s > best_score)
					{
						best_score = s;
						best_id = perm.instance_id;
					}
				}
				if (best_id >= 0)
				{
					out_target = Target{TargetKind::permanent, best_id};
					primary_score = best_score;
					primary_ok = true;
				}
				break;
			}
			const bool want_haste_main1 = primary_eff.grants_keywords.has(Keyword::haste) &&
										  state.active_player == ai_player &&
										  state.phase == Phase::main_1;
			const bool has_protection = primary_eff.grants_keywords.has(Keyword::indestructible) ||
										primary_eff.grants_keywords.has(Keyword::hexproof) ||
										primary_eff.toughness_delta > 0;
			if (!is_combat_window && !want_haste_main1 && !own_main1_sorcery &&
				!(has_protection && !state.stack.empty()))
			{
				break;
			}
			if (primary_eff.target == EffectTarget::self)
			{
				const SnapshotEntry* self = find_source_ability_entry(
					snap, ai_player, source_card, source_ability, source_permanent_id);
				if (self != nullptr)
				{
					if (!self->is_creature)
					{
						break;
					}
					const Permanent& perm = *self->perm;
					const int rem_hits =
						remaining_combat_hits(state, *self, primary_eff.grants_keywords);
					const bool in_combat =
						is_combat_window && rem_hits > 0 &&
						is_in_combat_as_attacker_or_blocker(state, perm.instance_id);
					const bool targeted_by_opp =
						has_protection &&
						stack_item_targets_perm(state, ai_player, perm.instance_id);
					const bool sick_haste = want_haste_main1 && perm.summoning_sick &&
											!self->keywords.has(Keyword::haste);
					const bool pre_combat_buff =
						own_main1_sorcery &&
						(!perm.summoning_sick || self->keywords.has(Keyword::haste) ||
						 primary_eff.grants_keywords.has(Keyword::haste)) &&
						!self->keywords.has(Keyword::defender) &&
						!self->keywords.has(Keyword::cant_attack) && !perm.tapped;
					if (!in_combat && !targeted_by_opp && !sick_haste && !pre_combat_buff)
					{
						break;
					}
					const int kw_bonus = keyword_grant_bonus(
						self->keywords, primary_eff.grants_keywords,
						self->power + primary_eff.power_delta, in_combat, sick_haste);
					int s = 48 + self->power * 2 + primary_eff.power_delta * 3 +
							primary_eff.toughness_delta * 2 + kw_bonus;
					if (targeted_by_opp && has_protection)
					{
						s += 40 + creature_value(*self) * 2;
					}
					if (in_combat && rem_hits > 0 && state.combat.blockers_declared &&
						ai_contains_id(state.combat.attackers, perm.instance_id) &&
						!ai_contains_id(state.combat.blocked_attackers, perm.instance_id) &&
						(self->power + primary_eff.power_delta) * rem_hits >= opp_life)
					{
						s = 900;
					}
					primary_score = s;
					primary_ok = true;
				}
				else if (source_ability == nullptr)
				{
					primary_score = 48 + primary_eff.power_delta * 3 +
									primary_eff.toughness_delta * 2 +
									keyword_grant_bonus({}, primary_eff.grants_keywords,
														std::max(0, primary_eff.power_delta),
														is_combat_window, want_haste_main1);
					primary_ok = true;
				}
				break;
			}
			int best_id = -1;
			int best_score = -1;
			for (const SnapshotEntry& entry : snap.entries())
			{
				const Permanent& perm = *entry.perm;
				if (perm.controller != ai_player || !entry.is_creature)
				{
					continue;
				}
				const Target candidate{TargetKind::permanent, perm.instance_id};
				if (!is_valid_effect_target(state, catalog, ai_player, primary_eff, candidate,
											source_card))
				{
					continue;
				}
				const int rem_hits =
					remaining_combat_hits(state, entry, primary_eff.grants_keywords);
				const bool in_combat = is_combat_window && rem_hits > 0 &&
									   is_in_combat_as_attacker_or_blocker(state, perm.instance_id);
				const bool targeted_by_opp =
					has_protection && stack_item_targets_perm(state, ai_player, perm.instance_id);
				const bool sick_haste =
					want_haste_main1 && perm.summoning_sick && !entry.keywords.has(Keyword::haste);
				const bool pre_combat_buff =
					own_main1_sorcery &&
					(!perm.summoning_sick || entry.keywords.has(Keyword::haste) ||
					 primary_eff.grants_keywords.has(Keyword::haste)) &&
					!entry.keywords.has(Keyword::defender) &&
					!entry.keywords.has(Keyword::cant_attack) && !perm.tapped;
				if (!in_combat && !targeted_by_opp && !sick_haste && !pre_combat_buff)
				{
					continue;
				}
				const int kw_bonus = keyword_grant_bonus(
					entry.keywords, primary_eff.grants_keywords,
					entry.power + primary_eff.power_delta, in_combat, sick_haste);
				int s = 48 + entry.power * 2 + primary_eff.power_delta * 3 +
						primary_eff.toughness_delta * 2 + kw_bonus;
				if (targeted_by_opp && has_protection)
				{
					s += 40 + creature_value(entry) * 2;
				}
				if (in_combat && rem_hits > 0 && state.combat.blockers_declared &&
					ai_contains_id(state.combat.attackers, perm.instance_id) &&
					!ai_contains_id(state.combat.blocked_attackers, perm.instance_id) &&
					(entry.power + primary_eff.power_delta) * rem_hits >= opp_life)
				{
					s = 900;
				}
				if (s > best_score)
				{
					best_score = s;
					best_id = perm.instance_id;
				}
			}
			if (best_id >= 0)
			{
				out_target = Target{TargetKind::permanent, best_id};
				primary_score = best_score;
				primary_ok = true;
			}
			break;
		}
		case EffectKind::add_plus_counters:
		{
			if (primary_eff.target == EffectTarget::self)
			{
				const SnapshotEntry* self = find_source_ability_entry(
					snap, ai_player, source_card, source_ability, source_permanent_id);
				if (self != nullptr)
				{
					if (!self->is_creature)
					{
						break;
					}
					const Permanent& perm = *self->perm;
					int s = 50 + creature_value(*self) + primary_eff.amount * 8;
					if (self->keywords.has(Keyword::flying))
						s += 8;
					const int rem_hits = remaining_combat_hits(state, *self);
					if (is_combat_window && rem_hits > 0 &&
						is_in_combat_as_attacker_or_blocker(state, perm.instance_id))
					{
						s += 16;
						if (state.combat.blockers_declared &&
							ai_contains_id(state.combat.attackers, perm.instance_id) &&
							!ai_contains_id(state.combat.blocked_attackers, perm.instance_id) &&
							(self->power + primary_eff.amount) * rem_hits >= opp_life)
						{
							s = 900;
						}
					}
					primary_score = s;
					primary_ok = true;
				}
				else if (source_ability == nullptr)
				{
					primary_score = 50 + primary_eff.amount * 8;
					primary_ok = true;
				}
				break;
			}
			int best_id = -1;
			int best_score = -1;
			for (const SnapshotEntry& entry : snap.entries())
			{
				const Permanent& perm = *entry.perm;
				if (perm.controller != ai_player || !entry.is_creature)
				{
					continue;
				}
				const Target candidate{TargetKind::permanent, perm.instance_id};
				if (!is_valid_effect_target(state, catalog, ai_player, primary_eff, candidate,
											source_card))
				{
					continue;
				}
				int s = 50 + creature_value(entry) + primary_eff.amount * 8;
				if (entry.keywords.has(Keyword::flying))
					s += 8;
				const int rem_hits = remaining_combat_hits(state, entry);
				if (is_combat_window && rem_hits > 0 &&
					is_in_combat_as_attacker_or_blocker(state, perm.instance_id))
				{
					s += 16;
					if (state.combat.blockers_declared &&
						ai_contains_id(state.combat.attackers, perm.instance_id) &&
						!ai_contains_id(state.combat.blocked_attackers, perm.instance_id) &&
						(entry.power + primary_eff.amount) * rem_hits >= opp_life)
					{
						s = 900;
					}
				}
				if (s > best_score)
				{
					best_score = s;
					best_id = perm.instance_id;
				}
			}
			if (best_id >= 0)
			{
				out_target = Target{TargetKind::permanent, best_id};
				primary_score = best_score;
				primary_ok = true;
			}
			break;
		}
		case EffectKind::prevent_combat_damage:
		{
			if (is_combat_window && !state.combat.prevent_combat_damage &&
				state.active_player == opp && !state.combat.attackers.empty())
			{
				int incoming = 0;
				for (const int aid : state.combat.attackers)
				{
					const SnapshotEntry* ae = snap.find(aid);
					if (ae == nullptr || !ae->is_creature || ae->power <= 0)
					{
						continue;
					}
					const bool dealt_fs = ai_contains_id(state.combat.dealt_first_strike, aid);
					const bool has_ds = ae->keywords.has(Keyword::double_strike);
					const int remaining_hits = dealt_fs ? (has_ds ? 1 : 0) : (has_ds ? 2 : 1);
					if (remaining_hits <= 0)
					{
						continue;
					}
					if (state.combat.blockers_declared &&
						ai_contains_id(state.combat.blocked_attackers, aid))
					{
						if (!ae->keywords.has(Keyword::trample))
						{
							continue;
						}
						const bool has_dt = ae->keywords.has(Keyword::deathtouch);
						int total_lethal_needed = 0;
						for (const BlockAssignment& blk : state.combat.blocks)
						{
							if (blk.attacker_id != aid)
							{
								continue;
							}
							const SnapshotEntry* be = snap.find(blk.blocker_id);
							if (be == nullptr || !be->is_creature)
							{
								continue;
							}
							total_lethal_needed +=
								lethal_damage_needed(has_dt, be->toughness, be->perm->damage,
													 be->perm->dealt_deathtouch_damage);
						}
						incoming += std::max(0, ae->power * remaining_hits - total_lethal_needed);
					}
					else
					{
						incoming += ae->power * remaining_hits;
					}
				}
				if (incoming >= ai_life)
				{
					primary_score = 960;
					primary_ok = true;
				}
				else if (incoming >= 4 &&
						 (is_combat_window || state.phase == Phase::combat_blockers))
				{
					primary_score = 48 + incoming * 6;
					primary_ok = true;
				}
			}
			break;
		}
		case EffectKind::add_shield_counters:
		{
			if (primary_eff.target == EffectTarget::self)
			{
				const SnapshotEntry* self = find_source_ability_entry(
					snap, ai_player, source_card, source_ability, source_permanent_id);
				if (self != nullptr)
				{
					if (!self->is_creature)
					{
						break;
					}
					int s = 48 + creature_value(*self) + primary_eff.amount * 10;
					if (is_combat_window &&
						is_in_combat_as_attacker_or_blocker(state, self->perm->instance_id))
					{
						s += 20;
					}
					if (stack_item_targets_perm(state, ai_player, self->perm->instance_id))
					{
						s += 45;
					}
					primary_score = s;
					primary_ok = true;
				}
				else if (source_ability == nullptr)
				{
					primary_score = 48 + primary_eff.amount * 10;
					primary_ok = true;
				}
				break;
			}
			int best_id = -1;
			int best_score = -1;
			for (const SnapshotEntry& entry : snap.entries())
			{
				const Permanent& perm = *entry.perm;
				if (perm.controller != ai_player || !entry.is_creature)
				{
					continue;
				}
				const Target candidate{TargetKind::permanent, perm.instance_id};
				if (!is_valid_effect_target(state, catalog, ai_player, primary_eff, candidate,
											source_card) ||
					!can_afford_targets(candidate))
				{
					continue;
				}
				int s = 48 + creature_value(entry) + primary_eff.amount * 10;
				if (is_combat_window &&
					is_in_combat_as_attacker_or_blocker(state, perm.instance_id))
					s += 20;
				if (stack_item_targets_perm(state, ai_player, perm.instance_id))
					s += 45;
				if (s > best_score)
				{
					best_score = s;
					best_id = perm.instance_id;
				}
			}
			if (best_id >= 0)
			{
				out_target = Target{TargetKind::permanent, best_id};
				primary_score = best_score;
				primary_ok = true;
			}
			break;
		}
		case EffectKind::add_minus_counters:
		{
			int best_id = -1;
			int best_score = -1;
			for (const SnapshotEntry& entry : snap.entries())
			{
				const Permanent& perm = *entry.perm;
				if (perm.controller != opp || !entry.is_creature ||
					!snap.is_targetable_by(entry, ai_player, source_card))
				{
					continue;
				}
				const Target candidate{TargetKind::permanent, perm.instance_id};
				if (!is_valid_effect_target(state, catalog, ai_player, primary_eff, candidate,
											source_card) ||
					!can_afford_targets(candidate))
				{
					continue;
				}
				const bool kills = (entry.toughness <= primary_eff.amount);
				int s = (kills ? 62 : 42) + creature_value(entry) * (kills ? 4 : 2) +
						primary_eff.amount * 6;
				if (is_in_combat_as_attacker_or_blocker(state, perm.instance_id))
					s += 14;
				if (s > best_score)
				{
					best_score = s;
					best_id = perm.instance_id;
				}
			}
			if (best_id >= 0)
			{
				out_target = Target{TargetKind::permanent, best_id};
				primary_score = best_score;
				primary_ok = true;
			}
			break;
		}
		case EffectKind::add_keyword_counter:
		{
			if (is_debuff_keyword_effect(primary_eff))
			{
				if (primary_eff.target == EffectTarget::friendly_creature ||
					primary_eff.target == EffectTarget::self)
				{
					break;
				}
				int best_id = -1;
				int best_score = -1;
				for (const SnapshotEntry& entry : snap.entries())
				{
					const Permanent& perm = *entry.perm;
					if (perm.controller != opp || !entry.is_creature ||
						!snap.is_targetable_by(entry, ai_player, source_card))
					{
						continue;
					}
					if (creature_already_has_negative_keywords(entry.keywords,
															   primary_eff.grants_keywords))
					{
						continue;
					}
					const Target candidate{TargetKind::permanent, perm.instance_id};
					if (!is_valid_effect_target(state, catalog, ai_player, primary_eff, candidate,
												source_card) ||
						!can_afford_targets(candidate))
					{
						continue;
					}
					int s = 44 + creature_value(entry) * 2;
					if ((primary_eff.grants_keywords.has(Keyword::cant_attack) ||
						 primary_eff.grants_keywords.has(Keyword::defender)) &&
						snap.can_attack(state, entry))
					{
						s += 12;
					}
					if (primary_eff.grants_keywords.has(Keyword::cant_block) &&
						!entry.keywords.has(Keyword::cant_block))
					{
						s += 8;
					}
					if (s > best_score)
					{
						best_score = s;
						best_id = perm.instance_id;
					}
				}
				if (best_id >= 0)
				{
					out_target = Target{TargetKind::permanent, best_id};
					primary_score = best_score;
					primary_ok = true;
				}
				break;
			}
			const bool want_haste_main1 = primary_eff.grants_keywords.has(Keyword::haste) &&
										  state.active_player == ai_player &&
										  state.phase == Phase::main_1;
			if (primary_eff.target == EffectTarget::self)
			{
				const SnapshotEntry* self = find_source_ability_entry(
					snap, ai_player, source_card, source_ability, source_permanent_id);
				if (self != nullptr)
				{
					if (!self->is_creature)
					{
						break;
					}
					const bool sick_haste = want_haste_main1 && self->perm->summoning_sick &&
											!self->keywords.has(Keyword::haste);
					const int kw_gain =
						keyword_grant_bonus(self->keywords, primary_eff.grants_keywords,
											self->power, is_combat_window, sick_haste);
					if (kw_gain > 0)
					{
						primary_score = 44 + creature_value(*self) + kw_gain * 2;
						primary_ok = true;
					}
				}
				else if (source_ability == nullptr)
				{
					const int kw_gain = keyword_grant_bonus({}, primary_eff.grants_keywords, 2,
															is_combat_window, want_haste_main1);
					if (kw_gain > 0)
					{
						primary_score = 44 + kw_gain * 2;
						primary_ok = true;
					}
				}
				break;
			}
			int best_id = -1;
			int best_score = -1;
			for (const SnapshotEntry& entry : snap.entries())
			{
				const Permanent& perm = *entry.perm;
				if (perm.controller != ai_player || !entry.is_creature)
				{
					continue;
				}
				const Target candidate{TargetKind::permanent, perm.instance_id};
				if (!is_valid_effect_target(state, catalog, ai_player, primary_eff, candidate,
											source_card) ||
					!can_afford_targets(candidate))
				{
					continue;
				}
				const bool sick_haste =
					want_haste_main1 && perm.summoning_sick && !entry.keywords.has(Keyword::haste);
				const int kw_gain = keyword_grant_bonus(entry.keywords, primary_eff.grants_keywords,
														entry.power, is_combat_window, sick_haste);
				if (kw_gain <= 0)
				{
					continue;
				}
				const int s = 44 + creature_value(entry) + kw_gain * 2;
				if (s > best_score)
				{
					best_score = s;
					best_id = perm.instance_id;
				}
			}
			if (best_id >= 0)
			{
				out_target = Target{TargetKind::permanent, best_id};
				primary_score = best_score;
				primary_ok = true;
			}
			break;
		}
		case EffectKind::add_stun_counters:
		{
			int best_id = -1;
			int best_score = -1;
			for (const SnapshotEntry& entry : snap.entries())
			{
				const Permanent& perm = *entry.perm;
				if (perm.controller != opp || !entry.is_creature ||
					!snap.is_targetable_by(entry, ai_player, source_card))
				{
					continue;
				}
				const Target candidate{TargetKind::permanent, perm.instance_id};
				if (!is_valid_effect_target(state, catalog, ai_player, primary_eff, candidate,
											source_card) ||
					!can_afford_targets(candidate))
				{
					continue;
				}
				int s = 40 + creature_value(entry) * 2 + primary_eff.amount * 8 +
						(perm.tapped ? 18 : 0);
				if (s > best_score)
				{
					best_score = s;
					best_id = perm.instance_id;
				}
			}
			if (best_id >= 0)
			{
				out_target = Target{TargetKind::permanent, best_id};
				primary_score = best_score;
				primary_ok = true;
			}
			break;
		}
		case EffectKind::add_charge_counters:
		{
			if (primary_eff.target == EffectTarget::self)
			{
				primary_score = 42 + std::max(1, primary_eff.amount) * 8;
				primary_ok = true;
				break;
			}
			int best_id = -1;
			int best_score = -1;
			const std::vector<Target> legal =
				legal_targets_for_effect(state, catalog, ai_player, primary_eff, source_card);
			for (const Target& cand : legal)
			{
				if (cand.kind != TargetKind::permanent)
					continue;
				const SnapshotEntry* entry = snap.find(cand.id);
				if (entry == nullptr || entry->perm->controller != ai_player ||
					!can_afford_targets(cand))
				{
					continue;
				}
				bool uses_charge = false;
				if (entry->def != nullptr)
				{
					for (const ActivatedAbilityDef& ab : entry->def->activated_abilities)
					{
						if (ab.charge_cost > 0)
						{
							uses_charge = true;
							break;
						}
					}
				}
				const int s = (uses_charge ? 64 : 30) + std::max(1, primary_eff.amount) * 6;
				if (s > best_score)
				{
					best_score = s;
					best_id = cand.id;
				}
			}
			if (best_id >= 0)
			{
				out_target = Target{TargetKind::permanent, best_id};
				primary_score = best_score;
				primary_ok = true;
			}
			break;
		}
		case EffectKind::create_tokens:
		{
			const CardDef* token_def = catalog.find(primary_eff.token_card_id);
			const int tok_val = score_token_effect_value(state, catalog, ai_player, primary_eff);
			if (token_def == nullptr || tok_val <= 0)
			{
				break;
			}
			const int score = 45 + tok_val;
			if (card_type == CardType::sorcery || token_def->type != CardType::creature)
			{
				primary_score = score;
				primary_ok = true;
				break;
			}
			bool ai_has_creature = false;
			for (const SnapshotEntry& entry : snap.entries())
			{
				if (entry.perm->controller == ai_player && entry.is_creature)
				{
					ai_has_creature = true;
					break;
				}
			}
			const bool own_main_1_ok =
				state.active_player == ai_player && state.phase == Phase::main_1 &&
				(token_def->keywords.has(Keyword::haste) || primary_eff.haste || !ai_has_creature);
			if (is_opp_end || is_opp_attackers || own_main_1_ok)
			{
				primary_score = score + (is_opp_attackers ? 15 : 0);
				primary_ok = true;
			}
			break;
		}
		case EffectKind::create_token_copy:
		{
			const bool own_main_1 =
				state.active_player == ai_player && state.phase == Phase::main_1;
			if (primary_eff.target == EffectTarget::self)
			{
				if (source_card == nullptr)
				{
					break;
				}
				const int max_slots =
					available_token_slots(state, catalog, ai_player, source_card->id);
				if (max_slots <= 0)
				{
					break;
				}
				const int spawn = std::min(std::max(1, primary_eff.amount), max_slots);
				primary_score = 40 + spawn * 12;
				primary_ok = true;
				break;
			}
			const std::vector<Target> legal =
				legal_targets_for_effect(state, catalog, ai_player, primary_eff, source_card);
			int best_id = -1;
			int best_val = -1;
			for (const Target& cand : legal)
			{
				if (cand.kind != TargetKind::permanent)
					continue;
				const SnapshotEntry* entry = snap.find(cand.id);
				if (entry == nullptr || entry->def == nullptr || entry->is_aura)
					continue;
				if (!can_afford_targets(cand))
					continue;
				const int max_slots =
					available_token_slots(state, catalog, ai_player, entry->def->id);
				if (max_slots <= 0)
					continue;
				const bool has_etb_or_dies = [&entry]() noexcept
				{
					for (const TriggerDef& trig : entry->def->triggers)
					{
						if (trig.event == TriggerEvent::when_enters ||
							trig.event == TriggerEvent::when_dies ||
							trig.event == TriggerEvent::when_leaves_battlefield)
						{
							return true;
						}
					}
					return false;
				}();
				const bool has_combat_static = !entry->def->static_buffs.empty();
				if (primary_eff.sacrifice_at_end_step && !has_etb_or_dies && !has_combat_static)
				{
					const bool can_attack_now =
						own_main_1 && entry->is_creature &&
						(primary_eff.haste || entry->def->keywords.has(Keyword::haste)) &&
						!primary_eff.enters_tapped &&
						!entry->def->keywords.has(Keyword::defender) &&
						!entry->def->keywords.has(Keyword::cant_attack);
					const bool can_block_now = is_opp_attackers && entry->is_creature &&
											   !primary_eff.enters_tapped &&
											   !entry->def->keywords.has(Keyword::cant_block);
					if (!can_attack_now && !can_block_now && !is_opp_end)
					{
						continue;
					}
				}
				const int spawn = std::min(std::max(1, primary_eff.amount), max_slots);
				int unit = base_def_value(*entry->def, entry->is_creature, catalog);
				if (primary_eff.haste && entry->is_creature)
					unit += 8;
				if (primary_eff.enters_tapped)
					unit = std::max(2, unit - 4);
				if (primary_eff.sacrifice_at_end_step &&
					!(primary_eff.haste || entry->def->keywords.has(Keyword::haste)))
				{
					unit = std::max(2, unit / 2);
				}
				const int total_val = spawn * unit;
				if (total_val > best_val)
				{
					best_val = total_val;
					best_id = entry->perm->instance_id;
				}
			}
			if (best_id >= 0)
			{
				out_target = Target{TargetKind::permanent, best_id};
				primary_score = 42 + best_val;
				primary_ok = true;
			}
			break;
		}
		case EffectKind::transform_permanent:
		{
			const SnapshotEntry* self =
				(primary_eff.target == EffectTarget::self)
					? find_source_ability_entry(snap, ai_player, source_card, source_ability,
												source_permanent_id)
					: nullptr;
			const Permanent* perm = (self != nullptr) ? self->perm : nullptr;
			const CardDef* base_def = (perm != nullptr) ? catalog.find(perm->card_id) : source_card;
			if (base_def != nullptr && base_def->multi_face_kind == MultiFaceKind::transform_dfc &&
				base_def->back_face.has_value())
			{
				const bool currently_transformed = (perm != nullptr) ? perm->transformed : false;
				const CardDef back_def = make_face_card_def(*base_def, *base_def->back_face);
				const CardDef& from_def = currently_transformed ? back_def : *base_def;
				const CardDef& to_def = currently_transformed ? *base_def : back_def;
				auto face_score = [&](const CardDef& fdef) noexcept
				{
					if (fdef.type == CardType::ally)
					{
						return 24 + fdef.starting_loyalty * 5 +
							   static_cast<int>(fdef.loyalty_abilities.size()) * 10;
					}
					return base_def_value(fdef, fdef.type == CardType::creature, catalog);
				};
				const int delta = face_score(to_def) - face_score(from_def);
				if (delta > 0)
				{
					primary_score = 40 + delta * 2;
					primary_ok = true;
				}
				else if (delta == 0)
				{
					primary_score = 12;
					primary_ok = true;
				}
			}
			else
			{
				primary_ok = true;
				primary_score = 12;
			}
			break;
		}
		}

		if (!primary_ok && (effect_requires_target(primary_eff) || !has_extra_effects))
		{
			return false;
		}

		const int total_score = (primary_ok || propagate_primary_penalty) ? primary_score : 0;
		int secondary_sum = 0;
		for (std::size_t i = 0; i < effects.size(); ++i)
		{
			if (i == primary_idx)
			{
				continue;
			}
			secondary_sum += score_secondary_effect(state, catalog, ai_player, effects[i],
													source_card, cast_cost, snap, source_ability,
													source_has_deathtouch, source_permanent_id);
		}
		if (!primary_ok && !propagate_primary_penalty && secondary_sum <= 0)
		{
			return false;
		}
		out_score = total_score + secondary_sum;
		if (total_draw_count > 0 && ai_lib_size == total_draw_count && out_score < 500)
		{
			return false;
		}
		return out_score >= 0;
	}

	Target choose_best_trigger_target(const MatchState& state, const CardCatalog& catalog,
									  int ai_player, const PendingTrigger& trigger)
	{
		const std::vector<Target> legal =
			legal_targets_for_pending_trigger(state, catalog, trigger);
		if (legal.empty())
		{
			return {};
		}

		const int opp = 1 - ai_player;
		const int opp_life = state.players[static_cast<std::size_t>(opp)].life;
		const SpellEffect* eff_ptr = pending_trigger_target_effect(trigger);
		const SpellEffect& effect = (eff_ptr != nullptr) ? *eff_ptr : trigger.effect;
		const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);

		auto perm_score_for_buff = [&state](const SnapshotEntry& entry) noexcept
		{
			const KeywordFlags kw = entry.keywords;
			int score = creature_value(entry);
			if (kw.has(Keyword::flying))
				score += 8;
			if (kw.has(Keyword::first_strike))
				score += 3;
			if (kw.has(Keyword::vigilance))
				score += 2;
			if (is_in_combat_as_attacker_or_blocker(state, entry.perm->instance_id))
				score += 6;
			return score;
		};

		switch (effect.kind)
		{
		case EffectKind::add_plus_counters:
		case EffectKind::add_shield_counters:
		{
			int best_idx = -1;
			int best_score = -1000000;
			for (std::size_t i = 0; i < legal.size(); ++i)
			{
				if (legal[i].kind != TargetKind::permanent)
					continue;
				const SnapshotEntry* entry = snap.find(legal[i].id);
				if (entry == nullptr || entry->perm->controller != ai_player)
					continue;
				const int s = perm_score_for_buff(*entry) +
							  keyword_grant_bonus(entry->keywords, effect.grants_keywords,
												  entry->power, true, false);
				if (best_idx < 0 || s > best_score)
				{
					best_score = s;
					best_idx = static_cast<int>(i);
				}
			}
			if (best_idx >= 0)
				return legal[static_cast<std::size_t>(best_idx)];

			for (std::size_t i = 0; i < legal.size(); ++i)
			{
				if (legal[i].kind != TargetKind::permanent)
					continue;
				const SnapshotEntry* entry = snap.find(legal[i].id);
				if (entry == nullptr)
					continue;
				const int s = -creature_value(*entry);
				if (best_idx < 0 || s > best_score)
				{
					best_score = s;
					best_idx = static_cast<int>(i);
				}
			}
			if (best_idx >= 0)
				return legal[static_cast<std::size_t>(best_idx)];
			break;
		}
		case EffectKind::add_charge_counters:
		{
			auto perm_uses_charge = [](const SnapshotEntry& entry) noexcept
			{
				if (entry.def == nullptr)
				{
					return false;
				}
				for (const ActivatedAbilityDef& ab : entry.def->activated_abilities)
				{
					if (ab.charge_cost > 0)
					{
						return true;
					}
				}
				return false;
			};
			int best_idx = -1;
			int best_score = -1000000;
			for (std::size_t i = 0; i < legal.size(); ++i)
			{
				if (legal[i].kind != TargetKind::permanent)
					continue;
				const SnapshotEntry* entry = snap.find(legal[i].id);
				if (entry == nullptr || entry->perm->controller != ai_player)
					continue;
				const int s = (perm_uses_charge(*entry) ? 1000 : 0) +
							  (entry->is_creature ? creature_value(*entry) : 0);
				if (best_idx < 0 || s > best_score)
				{
					best_score = s;
					best_idx = static_cast<int>(i);
				}
			}
			if (best_idx >= 0)
				return legal[static_cast<std::size_t>(best_idx)];

			for (std::size_t i = 0; i < legal.size(); ++i)
			{
				if (legal[i].kind != TargetKind::permanent)
					continue;
				const SnapshotEntry* entry = snap.find(legal[i].id);
				if (entry == nullptr)
					continue;
				const int s = (perm_uses_charge(*entry) ? 0 : 1000) -
							  (entry->is_creature ? creature_value(*entry) : 0);
				if (best_idx < 0 || s > best_score)
				{
					best_score = s;
					best_idx = static_cast<int>(i);
				}
			}
			if (best_idx >= 0)
				return legal[static_cast<std::size_t>(best_idx)];
			break;
		}
		case EffectKind::add_keyword_counter:
		{
			if (is_debuff_keyword_effect(effect))
			{
				int best_idx = -1;
				int best_score = -1000000;
				for (std::size_t i = 0; i < legal.size(); ++i)
				{
					if (legal[i].kind != TargetKind::permanent)
						continue;
					const SnapshotEntry* entry = snap.find(legal[i].id);
					if (entry == nullptr || entry->perm->controller != opp)
						continue;
					const bool redundant = creature_already_has_negative_keywords(
						entry->keywords, effect.grants_keywords);
					const int s = (redundant ? 0 : 10000) + creature_value(*entry);
					if (best_idx < 0 || s > best_score)
					{
						best_score = s;
						best_idx = static_cast<int>(i);
					}
				}
				if (best_idx >= 0)
					return legal[static_cast<std::size_t>(best_idx)];

				for (std::size_t i = 0; i < legal.size(); ++i)
				{
					if (legal[i].kind != TargetKind::permanent)
						continue;
					const SnapshotEntry* entry = snap.find(legal[i].id);
					if (entry == nullptr)
						continue;
					const bool redundant = creature_already_has_negative_keywords(
						entry->keywords, effect.grants_keywords);
					const int s = (redundant ? 10000 : 0) - creature_value(*entry);
					if (best_idx < 0 || s > best_score)
					{
						best_score = s;
						best_idx = static_cast<int>(i);
					}
				}
				if (best_idx >= 0)
					return legal[static_cast<std::size_t>(best_idx)];
				break;
			}
			int best_idx = -1;
			int best_score = -1000000;
			for (std::size_t i = 0; i < legal.size(); ++i)
			{
				if (legal[i].kind != TargetKind::permanent)
					continue;
				const SnapshotEntry* entry = snap.find(legal[i].id);
				if (entry == nullptr || entry->perm->controller != ai_player)
					continue;
				const int kw_gain = keyword_grant_bonus(entry->keywords, effect.grants_keywords,
														entry->power, true, false);
				const int s = (kw_gain > 0 ? 10000 : 0) + perm_score_for_buff(*entry) + kw_gain * 2;
				if (best_idx < 0 || s > best_score)
				{
					best_score = s;
					best_idx = static_cast<int>(i);
				}
			}
			if (best_idx >= 0)
				return legal[static_cast<std::size_t>(best_idx)];

			for (std::size_t i = 0; i < legal.size(); ++i)
			{
				if (legal[i].kind != TargetKind::permanent)
					continue;
				const SnapshotEntry* entry = snap.find(legal[i].id);
				if (entry == nullptr)
					continue;
				const int kw_gain = keyword_grant_bonus(entry->keywords, effect.grants_keywords,
														entry->power, true, false);
				const int s = (kw_gain <= 0 ? 10000 : 0) - creature_value(*entry);
				if (best_idx < 0 || s > best_score)
				{
					best_score = s;
					best_idx = static_cast<int>(i);
				}
			}
			if (best_idx >= 0)
				return legal[static_cast<std::size_t>(best_idx)];
			break;
		}
		case EffectKind::buff_until_eot:
		{
			if (is_debuff_buff_effect(effect))
			{
				int best_idx = -1;
				int best_score = -1000000;
				for (std::size_t i = 0; i < legal.size(); ++i)
				{
					if (legal[i].kind != TargetKind::permanent)
						continue;
					const SnapshotEntry* entry = snap.find(legal[i].id);
					if (entry == nullptr || entry->perm->controller != opp)
						continue;
					const int new_t = entry->toughness + effect.toughness_delta;
					const bool kills =
						(new_t <= 0) || (!entry->keywords.has(Keyword::indestructible) &&
										 new_t <= entry->perm->damage);
					const bool stat_debuff = (effect.power_delta < 0 || effect.toughness_delta < 0);
					const bool redundant =
						!stat_debuff && creature_already_has_negative_keywords(
											entry->keywords, effect.grants_keywords);
					int s = creature_value(*entry);
					if (kills)
					{
						s = 20000 + creature_value(*entry) * 4;
					}
					else if (!redundant)
					{
						s += 10000;
					}
					if (best_idx < 0 || s > best_score)
					{
						best_score = s;
						best_idx = static_cast<int>(i);
					}
				}
				if (best_idx >= 0)
					return legal[static_cast<std::size_t>(best_idx)];

				for (std::size_t i = 0; i < legal.size(); ++i)
				{
					if (legal[i].kind != TargetKind::permanent)
						continue;
					const SnapshotEntry* entry = snap.find(legal[i].id);
					if (entry == nullptr)
						continue;
					const int new_t = entry->toughness + effect.toughness_delta;
					const bool survives =
						new_t > 0 && (entry->keywords.has(Keyword::indestructible) ||
									  new_t > entry->perm->damage);
					const int s = (survives ? 10000 : 0) - creature_value(*entry);
					if (best_idx < 0 || s > best_score)
					{
						best_score = s;
						best_idx = static_cast<int>(i);
					}
				}
				if (best_idx >= 0)
					return legal[static_cast<std::size_t>(best_idx)];
				break;
			}
			int best_idx = -1;
			int best_score = -1000000;
			for (std::size_t i = 0; i < legal.size(); ++i)
			{
				if (legal[i].kind != TargetKind::permanent)
					continue;
				const SnapshotEntry* entry = snap.find(legal[i].id);
				if (entry == nullptr || entry->perm->controller != ai_player)
					continue;
				const int s = perm_score_for_buff(*entry) +
							  keyword_grant_bonus(entry->keywords, effect.grants_keywords,
												  entry->power, true, false);
				if (best_idx < 0 || s > best_score)
				{
					best_score = s;
					best_idx = static_cast<int>(i);
				}
			}
			if (best_idx >= 0)
				return legal[static_cast<std::size_t>(best_idx)];

			for (std::size_t i = 0; i < legal.size(); ++i)
			{
				if (legal[i].kind != TargetKind::permanent)
					continue;
				const SnapshotEntry* entry = snap.find(legal[i].id);
				if (entry == nullptr)
					continue;
				const int s = -creature_value(*entry);
				if (best_idx < 0 || s > best_score)
				{
					best_score = s;
					best_idx = static_cast<int>(i);
				}
			}
			if (best_idx >= 0)
				return legal[static_cast<std::size_t>(best_idx)];
			break;
		}
		case EffectKind::deal_damage:
		{
			const CardDef* trigger_src_def = catalog.find(trigger.source_card_id);
			bool source_has_deathtouch = false;
			if (const SnapshotEntry* src_entry = snap.find(trigger.source_permanent_id);
				src_entry != nullptr)
			{
				source_has_deathtouch = src_entry->keywords.has(Keyword::deathtouch);
				if (src_entry->def != nullptr)
				{
					trigger_src_def = src_entry->def;
				}
			}
			else if (trigger_src_def != nullptr)
			{
				source_has_deathtouch = trigger_src_def->keywords.has(Keyword::deathtouch);
			}

			for (const Target& t : legal)
			{
				if (t.kind == TargetKind::player && t.id == opp &&
					unprevented_damage_to_player(state, opp, effect.amount) >= opp_life)
				{
					return t;
				}
			}
			int best_kill_idx = -1;
			int best_kill_score = -1;
			for (std::size_t i = 0; i < legal.size(); ++i)
			{
				if (legal[i].kind != TargetKind::permanent)
					continue;
				const SnapshotEntry* entry = snap.find(legal[i].id);
				if (entry == nullptr || entry->perm->controller != opp)
					continue;
				const int effective_dmg =
					unprevented_damage_to_creature(state, *entry, effect.amount);
				const int needed =
					lethal_damage_needed(source_has_deathtouch, entry->toughness,
										 entry->perm->damage, entry->perm->dealt_deathtouch_damage);
				if (!entry->keywords.has(Keyword::indestructible) &&
					entry->perm->shield_counters == 0 &&
					!source_matches_protection(entry->protection_colors, trigger_src_def) &&
					(needed == 0 || (effective_dmg > 0 && effective_dmg >= needed)))
				{
					int s = creature_value(*entry) * 5;
					if (is_in_combat_as_attacker_or_blocker(state, entry->perm->instance_id))
						s += 20;
					if (s > best_kill_score)
					{
						best_kill_score = s;
						best_kill_idx = static_cast<int>(i);
					}
				}
			}
			if (best_kill_idx >= 0)
				return legal[static_cast<std::size_t>(best_kill_idx)];

			int best_ally_kill_idx = -1;
			int best_ally_kill_score = -1;
			for (std::size_t i = 0; i < legal.size(); ++i)
			{
				if (legal[i].kind != TargetKind::permanent)
					continue;
				const SnapshotEntry* entry = snap.find(legal[i].id);
				if (entry == nullptr || !entry->is_ally || entry->def == nullptr ||
					entry->perm->controller != opp)
					continue;
				const int effective_dmg =
					unprevented_damage_to_creature(state, *entry, effect.amount);
				if (!source_matches_protection(entry->protection_colors, trigger_src_def) &&
					effective_dmg >= entry->perm->loyalty_counters && effective_dmg > 0)
				{
					const int s = ally_value(*entry->perm, *entry->def, catalog) * 3;
					if (s > best_ally_kill_score)
					{
						best_ally_kill_score = s;
						best_ally_kill_idx = static_cast<int>(i);
					}
				}
			}
			if (best_ally_kill_idx >= 0)
				return legal[static_cast<std::size_t>(best_ally_kill_idx)];

			for (const Target& t : legal)
			{
				if (t.kind == TargetKind::player && t.id == opp)
				{
					return t;
				}
			}
			int best_idx = -1;
			int best_score = -1000000;
			for (std::size_t i = 0; i < legal.size(); ++i)
			{
				if (legal[i].kind != TargetKind::permanent)
					continue;
				const SnapshotEntry* entry = snap.find(legal[i].id);
				if (entry == nullptr || entry->perm->controller != opp)
					continue;
				const int s = creature_value(*entry);
				if (best_idx < 0 || s > best_score)
				{
					best_score = s;
					best_idx = static_cast<int>(i);
				}
			}
			if (best_idx >= 0)
				return legal[static_cast<std::size_t>(best_idx)];

			for (std::size_t i = 0; i < legal.size(); ++i)
			{
				if (legal[i].kind != TargetKind::permanent)
					continue;
				const SnapshotEntry* entry = snap.find(legal[i].id);
				if (entry == nullptr)
					continue;
				const int effective_dmg =
					unprevented_damage_to_creature(state, *entry, effect.amount);
				const int remaining_t = entry->toughness - entry->perm->damage;
				const bool protected_from =
					source_matches_protection(entry->protection_colors, trigger_src_def);
				const bool survives = entry->keywords.has(Keyword::indestructible) ||
									  protected_from || effective_dmg <= 0 ||
									  entry->perm->shield_counters > 0 ||
									  (!source_has_deathtouch && remaining_t > effective_dmg);
				const int s = (survives ? 100 : 0) - creature_value(*entry);
				if (best_idx < 0 || s > best_score)
				{
					best_score = s;
					best_idx = static_cast<int>(i);
				}
			}
			if (best_idx >= 0)
				return legal[static_cast<std::size_t>(best_idx)];
			break;
		}
		case EffectKind::destroy_creature:
		case EffectKind::exile_creature:
		{
			int best_idx = -1;
			int best_score = -1000000;
			for (std::size_t i = 0; i < legal.size(); ++i)
			{
				if (legal[i].kind != TargetKind::permanent)
					continue;
				const SnapshotEntry* entry = snap.find(legal[i].id);
				if (entry == nullptr || entry->perm->controller != opp)
					continue;
				if (effect.kind == EffectKind::destroy_creature &&
					entry->keywords.has(Keyword::indestructible))
				{
					continue;
				}
				int s = creature_value(*entry);
				if (effect.kind == EffectKind::destroy_creature && entry->perm->shield_counters > 0)
				{
					s = std::max(1, s / 3);
				}
				if (effect.kind == EffectKind::exile_creature)
				{
					for (const TriggerDef& trig : entry->def->triggers)
					{
						if (trig.event == TriggerEvent::when_dies)
							s += 8;
					}
				}
				if (best_idx < 0 || s > best_score)
				{
					best_score = s;
					best_idx = static_cast<int>(i);
				}
			}
			if (best_idx >= 0)
				return legal[static_cast<std::size_t>(best_idx)];

			for (std::size_t i = 0; i < legal.size(); ++i)
			{
				if (legal[i].kind != TargetKind::permanent)
					continue;
				const SnapshotEntry* entry = snap.find(legal[i].id);
				if (entry == nullptr)
					continue;
				int s = -creature_value(*entry);
				if (effect.kind == EffectKind::destroy_creature &&
					entry->keywords.has(Keyword::indestructible))
				{
					s = 1000 + (entry->perm->controller == opp ? 1 : 0);
				}
				if (best_idx < 0 || s > best_score)
				{
					best_score = s;
					best_idx = static_cast<int>(i);
				}
			}
			if (best_idx >= 0)
				return legal[static_cast<std::size_t>(best_idx)];
			break;
		}
		case EffectKind::bounce_creature:
		{
			int best_idx = -1;
			int best_score = -1000000;
			for (std::size_t i = 0; i < legal.size(); ++i)
			{
				if (legal[i].kind != TargetKind::permanent)
					continue;
				const SnapshotEntry* entry = snap.find(legal[i].id);
				if (entry == nullptr || entry->perm->controller != opp)
					continue;
				int s = creature_value(*entry);
				if (entry->perm->is_token)
					s += 10;
				if (is_in_combat_as_attacker_or_blocker(state, entry->perm->instance_id))
					s += 8;
				if (best_idx < 0 || s > best_score)
				{
					best_score = s;
					best_idx = static_cast<int>(i);
				}
			}
			if (best_idx >= 0)
				return legal[static_cast<std::size_t>(best_idx)];

			for (std::size_t i = 0; i < legal.size(); ++i)
			{
				if (legal[i].kind != TargetKind::permanent)
					continue;
				const SnapshotEntry* entry = snap.find(legal[i].id);
				if (entry == nullptr)
					continue;
				const int s = -creature_value(*entry) - (entry->perm->is_token ? 2 : 0);
				if (best_idx < 0 || s > best_score)
				{
					best_score = s;
					best_idx = static_cast<int>(i);
				}
			}
			if (best_idx >= 0)
				return legal[static_cast<std::size_t>(best_idx)];
			break;
		}
		case EffectKind::destroy_support:
		{
			auto support_val = [](const CardDef& sdef) noexcept
			{
				return 14 + sdef.cost.total() * 5 +
					   static_cast<int>(sdef.static_buffs.size()) * 10 +
					   static_cast<int>(sdef.static_rules.size()) * 6 +
					   static_cast<int>(sdef.cost_modifiers.size()) * 5;
			};
			int best_idx = -1;
			int best_score = -1000000;
			for (std::size_t i = 0; i < legal.size(); ++i)
			{
				if (legal[i].kind != TargetKind::permanent)
					continue;
				const SnapshotEntry* entry = snap.find(legal[i].id);
				if (entry == nullptr || entry->def == nullptr || entry->perm->controller != opp ||
					entry->keywords.has(Keyword::indestructible))
				{
					continue;
				}
				const int s = support_val(*entry->def);
				if (best_idx < 0 || s > best_score)
				{
					best_score = s;
					best_idx = static_cast<int>(i);
				}
			}
			if (best_idx >= 0)
				return legal[static_cast<std::size_t>(best_idx)];

			for (std::size_t i = 0; i < legal.size(); ++i)
			{
				if (legal[i].kind != TargetKind::permanent)
					continue;
				const SnapshotEntry* entry = snap.find(legal[i].id);
				if (entry == nullptr || entry->def == nullptr)
					continue;
				const int s = entry->keywords.has(Keyword::indestructible)
								  ? (1000 + (entry->perm->controller == opp ? 1 : 0))
								  : -support_val(*entry->def);
				if (best_idx < 0 || s > best_score)
				{
					best_score = s;
					best_idx = static_cast<int>(i);
				}
			}
			if (best_idx >= 0)
				return legal[static_cast<std::size_t>(best_idx)];
			break;
		}
		case EffectKind::reanimate_creature:
		case EffectKind::return_from_graveyard:
		{
			const PlayerState& ps = state.players[static_cast<std::size_t>(ai_player)];
			int best_idx = -1;
			int best_val = -1000000;
			for (std::size_t i = 0; i < legal.size(); ++i)
			{
				if (legal[i].kind != TargetKind::graveyard_card)
					continue;
				const std::optional<std::size_t> gy_idx =
					find_graveyard_index_by_target(ps, legal[i].id);
				if (!gy_idx.has_value())
					continue;
				const CardDef* gdef = catalog.find(ps.graveyard[*gy_idx]);
				if (gdef == nullptr)
					continue;
				const int val = score_graveyard_card(*gdef);
				if (best_idx < 0 || val > best_val)
				{
					best_val = val;
					best_idx = static_cast<int>(i);
				}
			}
			if (best_idx >= 0)
				return legal[static_cast<std::size_t>(best_idx)];
			break;
		}
		case EffectKind::create_token_copy:
		{
			int best_idx = -1;
			int best_score = -1000000;
			for (std::size_t i = 0; i < legal.size(); ++i)
			{
				if (legal[i].kind != TargetKind::permanent)
					continue;
				const SnapshotEntry* entry = snap.find(legal[i].id);
				if (entry == nullptr || entry->def == nullptr)
					continue;
				const bool open_slot =
					has_slot_for_token(state, catalog, ai_player, entry->def->id);
				const int s = (open_slot ? 100 : 0) +
							  base_def_value(*entry->def, entry->is_creature, catalog);
				if (best_idx < 0 || s > best_score)
				{
					best_score = s;
					best_idx = static_cast<int>(i);
				}
			}
			if (best_idx >= 0)
				return legal[static_cast<std::size_t>(best_idx)];
			break;
		}
		case EffectKind::counter_spell:
		{
			for (std::size_t i = legal.size(); i > 0; --i)
			{
				const Target& t = legal[i - 1];
				if (t.kind != TargetKind::stack_item)
					continue;
				for (const StackItem& item : state.stack)
				{
					if (item.stack_id == t.id && item.controller == opp)
					{
						return t;
					}
				}
			}
			break;
		}
		case EffectKind::tap_creature:
		{
			int best_idx = -1;
			int best_score = -1000000;
			for (std::size_t i = 0; i < legal.size(); ++i)
			{
				if (legal[i].kind != TargetKind::permanent)
					continue;
				const SnapshotEntry* entry = snap.find(legal[i].id);
				if (entry == nullptr || entry->perm->controller != opp)
					continue;
				const int s = (entry->perm->tapped ? 0 : 100) + creature_value(*entry);
				if (best_idx < 0 || s > best_score)
				{
					best_score = s;
					best_idx = static_cast<int>(i);
				}
			}
			if (best_idx >= 0)
				return legal[static_cast<std::size_t>(best_idx)];

			for (std::size_t i = 0; i < legal.size(); ++i)
			{
				if (legal[i].kind != TargetKind::permanent)
					continue;
				const SnapshotEntry* entry = snap.find(legal[i].id);
				if (entry == nullptr)
					continue;
				const int s = (entry->perm->tapped ? 100 : 0) - creature_value(*entry);
				if (best_idx < 0 || s > best_score)
				{
					best_score = s;
					best_idx = static_cast<int>(i);
				}
			}
			if (best_idx >= 0)
				return legal[static_cast<std::size_t>(best_idx)];
			break;
		}
		case EffectKind::fight:
		{
			const SnapshotEntry* src = snap.find(trigger.source_permanent_id);
			int best_idx = -1;
			int best_score = -1000000;
			for (std::size_t i = 0; i < legal.size(); ++i)
			{
				if (legal[i].kind != TargetKind::permanent)
					continue;
				const SnapshotEntry* entry = snap.find(legal[i].id);
				if (entry == nullptr || entry->perm->controller != opp)
					continue;
				int s = creature_value(*entry);
				if (src != nullptr && src->perm != nullptr && entry->perm != nullptr)
				{
					if (creature_kills(state, *src->perm, *entry->perm, catalog))
					{
						s += 50;
					}
					if (creature_kills(state, *entry->perm, *src->perm, catalog))
					{
						s -= 50 + creature_value(*src);
					}
					else
					{
						s += 50;
					}
				}
				if (best_idx < 0 || s > best_score)
				{
					best_score = s;
					best_idx = static_cast<int>(i);
				}
			}
			if (best_idx >= 0)
				return legal[static_cast<std::size_t>(best_idx)];

			for (std::size_t i = 0; i < legal.size(); ++i)
			{
				if (legal[i].kind != TargetKind::permanent)
					continue;
				const SnapshotEntry* entry = snap.find(legal[i].id);
				if (entry == nullptr || entry->perm->instance_id == trigger.source_permanent_id)
				{
					continue;
				}
				int s = -creature_value(*entry);
				if (src != nullptr && src->perm != nullptr && entry->perm != nullptr)
				{
					if (creature_kills(state, *src->perm, *entry->perm, catalog))
					{
						s -= 100 + creature_value(*entry);
					}
					if (creature_kills(state, *entry->perm, *src->perm, catalog))
					{
						s -= 100 + creature_value(*src);
					}
				}
				if (best_idx < 0 || s > best_score)
				{
					best_score = s;
					best_idx = static_cast<int>(i);
				}
			}
			if (best_idx >= 0)
				return legal[static_cast<std::size_t>(best_idx)];
			break;
		}
		case EffectKind::add_minus_counters:
		case EffectKind::add_stun_counters:
		{
			int best_idx = -1;
			int best_score = -1000000;
			for (std::size_t i = 0; i < legal.size(); ++i)
			{
				if (legal[i].kind != TargetKind::permanent)
					continue;
				const SnapshotEntry* entry = snap.find(legal[i].id);
				if (entry == nullptr || entry->perm->controller != opp)
					continue;
				int s = creature_value(*entry);
				if (effect.kind == EffectKind::add_minus_counters &&
					entry->toughness <= effect.amount)
				{
					s += 60;
				}
				if (effect.kind == EffectKind::add_stun_counters && entry->perm->tapped)
				{
					s += 20;
				}
				if (best_idx < 0 || s > best_score)
				{
					best_score = s;
					best_idx = static_cast<int>(i);
				}
			}
			if (best_idx >= 0)
				return legal[static_cast<std::size_t>(best_idx)];

			for (std::size_t i = 0; i < legal.size(); ++i)
			{
				if (legal[i].kind != TargetKind::permanent)
					continue;
				const SnapshotEntry* entry = snap.find(legal[i].id);
				if (entry == nullptr)
					continue;
				int s = -creature_value(*entry);
				if (effect.kind == EffectKind::add_minus_counters)
				{
					const int new_t = entry->toughness - effect.amount;
					const bool survives =
						new_t > 0 && (entry->keywords.has(Keyword::indestructible) ||
									  new_t > entry->perm->damage);
					if (survives)
					{
						s += 1000;
					}
				}
				else if (!entry->perm->tapped)
				{
					s += 1000;
				}
				if (best_idx < 0 || s > best_score)
				{
					best_score = s;
					best_idx = static_cast<int>(i);
				}
			}
			if (best_idx >= 0)
				return legal[static_cast<std::size_t>(best_idx)];
			break;
		}
		case EffectKind::none:
		case EffectKind::draw_cards:
		case EffectKind::gain_life:
		case EffectKind::create_tokens:
		case EffectKind::deal_damage_all:
		case EffectKind::destroy_all_creatures:
		case EffectKind::scry:
		case EffectKind::mill:
		case EffectKind::discard_opponent:
		case EffectKind::add_mana:
		case EffectKind::opponent_sacrifices:
		case EffectKind::drain_life:
		case EffectKind::fetch_basic_land:
		case EffectKind::prevent_combat_damage:
		case EffectKind::transform_permanent:
			break;
		}

		return legal.front();
	}
} // namespace internal
} // namespace manaclub::rules
