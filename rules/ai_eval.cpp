#include "rules/internal/ai_internal.h"
#include "rules/internal/enum_table.h"
#include "rules/ai.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

namespace manaclub::rules
{
using namespace internal;

namespace
{
	bool card_is_token_support(const CardDef& def) noexcept
	{
		return def.type == CardType::artifact ||
			   (def.type == CardType::enchantment && !def.is_aura);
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
	int static_replacement_value(const std::vector<ReplacementDef>& replacements) noexcept
	{
		int score = 0;
		for (const ReplacementDef& rep : replacements)
		{
			if (rep.kind == ReplacementKind::double_tokens)
			{
				score += 10;
			}
			else if (rep.kind == ReplacementKind::exile_instead_of_graveyard)
			{
				score += (!rep.self_only && !rep.controller_only) ? 4 : -1;
			}
			else if (rep.kind == ReplacementKind::enters_with_plus_counters && !rep.self_only &&
					 rep.amount > 0)
			{
				const int capped = std::min(rep.amount, 4);
				score += rep.controller_only ? (capped * 5) : capped;
			}
		}
		return score;
	}

	bool is_ongoing_trigger_event(TriggerEvent event, bool can_attack, bool can_block) noexcept
	{
		switch (event)
		{
		case TriggerEvent::when_attacks:
		case TriggerEvent::when_deals_combat_damage:
		case TriggerEvent::when_becomes_blocked:
			return can_attack;
		case TriggerEvent::when_blocks:
			return can_block;
		case TriggerEvent::at_upkeep:
		case TriggerEvent::at_end_step:
		case TriggerEvent::when_cast_noncreature:
		case TriggerEvent::when_cast_creature:
		case TriggerEvent::when_gains_life:
		case TriggerEvent::when_any_creature_dies:
		case TriggerEvent::when_land_enters:
		case TriggerEvent::when_other_creature_enters:
			return true;
		case TriggerEvent::when_enters:
		case TriggerEvent::when_dies:
		case TriggerEvent::when_cast_self:
		case TriggerEvent::when_leaves_battlefield:
			return false;
		}
		return false;
	}

	int entry_ward_bonus(int ward_cost) noexcept
	{
		return (ward_cost > 0) ? std::min(ward_cost, 4) * 2 : 0;
	}

	int ally_value_impl(const Permanent& perm, const CardDef& def,
						const CardCatalog& catalog) noexcept
	{
		int score = 18 + def.cost.total() * 3 + std::min(perm.loyalty_counters, 12) * 5;
		int best_ab = 0;
		for (const LoyaltyAbilityDef& lab : def.loyalty_abilities)
		{
			int ab_val = 0;
			for (const SpellEffect& eff : lab.effects)
			{
				ab_val += trigger_effect_score(eff, catalog);
			}
			if (lab.creates_emblem.has_value())
			{
				int emb_val = 28;
				for (const TriggerDef& trig : lab.creates_emblem->triggers)
				{
					if (!is_supported_emblem_trigger_event(trig.event))
					{
						continue;
					}
					for (const SpellEffect& te : trig.effects)
					{
						emb_val += trigger_effect_score(te, catalog) / 2 + 4;
					}
				}
				emb_val += static_cast<int>(lab.creates_emblem->static_buffs.size()) * 14;
				ab_val += emb_val;
				if (lab.loyalty_delta < 0)
				{
					const int ult_cost = -lab.loyalty_delta;
					const int gap = ult_cost - perm.loyalty_counters;
					if (gap <= 0)
					{
						score += 30;
					}
					else if (gap <= 2)
					{
						score += 16;
					}
					else if (gap <= 4)
					{
						score += 8;
					}
				}
			}
			if (lab.loyalty_delta > 0)
			{
				ab_val += lab.loyalty_delta * 3;
			}
			best_ab = std::max(best_ab, ab_val);
		}
		score += std::min(best_ab, 60);
		score += entry_ward_bonus(def.ward_cost);
		score += def.protection_colors.count() * 4;
		return std::max(4, score);
	}
} // namespace

namespace internal
{
	int keyword_grant_bonus(KeywordFlags existing, KeywordFlags granted, int power, bool in_combat,
							bool summoning_sick_own_main1) noexcept
	{
		if (granted.empty())
		{
			return 0;
		}
		int bonus = 0;
		if (granted.has(Keyword::flying) && !existing.has(Keyword::flying))
		{
			bonus += in_combat ? 8 : 5;
		}
		if (granted.has(Keyword::double_strike) && !existing.has(Keyword::double_strike))
		{
			bonus += 10 + std::max(0, power) * 3;
		}
		else if (granted.has(Keyword::first_strike) && !existing.has(Keyword::first_strike) &&
				 !existing.has(Keyword::double_strike))
		{
			bonus += in_combat ? 7 : 4;
		}
		if (granted.has(Keyword::deathtouch) && !existing.has(Keyword::deathtouch))
		{
			bonus += in_combat ? 9 : 6;
		}
		if (granted.has(Keyword::lifelink) && !existing.has(Keyword::lifelink))
		{
			bonus += 4 + std::max(0, power);
		}
		if (granted.has(Keyword::trample) && !existing.has(Keyword::trample))
		{
			bonus += (power >= 3) ? 6 : 2;
		}
		if (granted.has(Keyword::vigilance) && !existing.has(Keyword::vigilance))
		{
			bonus += 3;
		}
		if (granted.has(Keyword::reach) && !existing.has(Keyword::reach) &&
			!existing.has(Keyword::flying) && !granted.has(Keyword::flying))
		{
			bonus += in_combat ? 4 : 2;
		}
		if (granted.has(Keyword::menace) && !existing.has(Keyword::menace))
		{
			bonus += in_combat ? 6 : 4;
		}
		if (granted.has(Keyword::hexproof) && !existing.has(Keyword::hexproof))
		{
			bonus += 6;
		}
		if (granted.has(Keyword::indestructible) && !existing.has(Keyword::indestructible))
		{
			bonus += in_combat ? 14 : 9;
		}
		if (granted.has(Keyword::prowess) && !existing.has(Keyword::prowess))
		{
			bonus += 3;
		}
		const bool cannot_attack =
			existing.has(Keyword::defender) || existing.has(Keyword::cant_attack) ||
			granted.has(Keyword::defender) || granted.has(Keyword::cant_attack);
		if (granted.has(Keyword::haste) && !existing.has(Keyword::haste) &&
			summoning_sick_own_main1 && !cannot_attack)
		{
			bonus += 6 + std::max(0, power) * 2;
		}
		if (granted.has(Keyword::defender) && !existing.has(Keyword::defender))
		{
			bonus -= 2 + std::max(0, power);
		}
		if (granted.has(Keyword::cant_attack) && !existing.has(Keyword::cant_attack))
		{
			bonus -= 3 + std::max(0, power);
		}
		if (granted.has(Keyword::cant_block) && !existing.has(Keyword::cant_block))
		{
			bonus -= 2;
		}
		return bonus;
	}

	int creature_value(const SnapshotEntry& entry) noexcept
	{
		const CardDef* def = entry.def;
		if (def == nullptr)
		{
			return 0;
		}
		const KeywordFlags kw = entry.keywords;
		const int eff_p = entry.power;
		const bool pacified = (kw.has(Keyword::cant_attack) || kw.has(Keyword::defender)) &&
							  kw.has(Keyword::cant_block);
		int score = 1;
		if (!pacified)
		{
			score = eff_p * 3 + entry.toughness * 2;
			if (kw.has(Keyword::flying))
				score += 4;
			if (kw.has(Keyword::deathtouch))
				score += 5;
			if (kw.has(Keyword::first_strike))
				score += 3;
			if (kw.has(Keyword::double_strike))
				score += 7 + eff_p * 2;
			if (kw.has(Keyword::vigilance))
				score += 2;
			if (kw.has(Keyword::trample))
				score += 3;
			if (kw.has(Keyword::lifelink))
				score += 4;
			if (kw.has(Keyword::reach))
				score += 2;
			if (kw.has(Keyword::haste))
				score += 1;
			if (kw.has(Keyword::menace))
				score += 4;
			if (kw.has(Keyword::flash))
				score += 2;
			if (kw.has(Keyword::prowess))
				score += 3;
			if (kw.has(Keyword::defender))
				score -= 2;
			if (kw.has(Keyword::cant_attack))
				score -= 3;
			if (kw.has(Keyword::cant_block))
				score -= 2;
		}
		if (kw.has(Keyword::hexproof))
			score += 5;
		if (kw.has(Keyword::indestructible))
			score += 8;
		if (entry.ward_cost > 0)
			score += std::min(entry.ward_cost, 4) * 2;
		if (entry.perm != nullptr)
		{
			score += std::min(entry.perm->shield_counters, 4) * 7;
			score -= std::min(entry.perm->stun_counters, 4) * 4;
			bool uses_charge = false;
			for (const ActivatedAbilityDef& ab : def->activated_abilities)
			{
				if (ab.charge_cost > 0)
				{
					uses_charge = true;
					break;
				}
			}
			if (entry.perm->charge_counters > 0)
			{
				score += std::min(entry.perm->charge_counters, 8) * (uses_charge ? 2 : 1);
			}
			for (const ReplacementDef& rep : entry.perm->replacements)
			{
				if (rep.kind == ReplacementKind::prevent_next_damage && rep.amount > 0)
				{
					score += std::min(rep.amount, 10) * 2;
				}
			}
		}
		score += entry.protection_colors.count() * 5;
		score += static_replacement_value(def->replacements);
		score += static_cast<int>(def->static_buffs.size()) * 6;
		score += static_cast<int>(def->static_rules.size()) * 4;
		score += static_cast<int>(def->cost_modifiers.size()) * 4;
		score += static_cast<int>(def->activated_abilities.size()) * 4;
		for (const TriggerDef& trig : def->triggers)
		{
			if (trig.event == TriggerEvent::when_attacks ||
				trig.event == TriggerEvent::when_deals_combat_damage ||
				trig.event == TriggerEvent::at_upkeep || trig.event == TriggerEvent::at_end_step ||
				trig.event == TriggerEvent::when_cast_noncreature ||
				trig.event == TriggerEvent::when_cast_creature ||
				trig.event == TriggerEvent::when_leaves_battlefield ||
				trig.event == TriggerEvent::when_gains_life ||
				trig.event == TriggerEvent::when_any_creature_dies ||
				trig.event == TriggerEvent::when_land_enters ||
				trig.event == TriggerEvent::when_other_creature_enters ||
				trig.event == TriggerEvent::when_blocks ||
				trig.event == TriggerEvent::when_becomes_blocked)
			{
				score += 4;
			}
		}
		return score;
	}

	int creature_value(const MatchState& state, const Permanent& perm,
					   const CardCatalog& catalog) noexcept
	{
		std::optional<CardDef> def_buf;
		const CardDef* def = resolve_permanent_def(perm, catalog, def_buf);
		if (def == nullptr)
		{
			return 0;
		}
		const EffectiveStats stats = effective_stats(state, perm, catalog);
		SnapshotEntry entry;
		entry.perm = &perm;
		entry.def = def;
		entry.power = stats.power;
		entry.toughness = stats.toughness;
		entry.keywords = stats.keywords;
		entry.protection_colors = stats.protection_colors;
		entry.ward_cost = effective_ward_cost(state, perm, catalog);
		entry.is_creature = (def->type == CardType::creature);
		entry.is_ally = (def->type == CardType::ally);
		return creature_value(entry);
	}

	int ally_value(const Permanent& perm, const CardDef& def, const CardCatalog& catalog) noexcept
	{
		return ally_value_impl(perm, def, catalog);
	}

	bool creature_kills(const SnapshotEntry& source, const SnapshotEntry& target) noexcept
	{
		if (target.keywords.has(Keyword::indestructible) ||
			(target.perm != nullptr && target.perm->shield_counters > 0) ||
			source_matches_protection(target.protection_colors, source.def))
		{
			return false;
		}
		if (source.power <= 0)
		{
			return false;
		}
		const int existing_damage = (target.perm != nullptr) ? target.perm->damage : 0;
		const bool dealt_dt =
			(target.perm != nullptr) ? target.perm->dealt_deathtouch_damage : false;
		const int needed = lethal_damage_needed(source.keywords.has(Keyword::deathtouch),
												target.toughness, existing_damage, dealt_dt);
		if (needed == 0)
		{
			return true;
		}
		const int prevented = (target.perm != nullptr)
								  ? prevent_next_damage_amount(
										*target.perm, target.perm->controller, true, source.power)
								  : 0;
		const int effective_damage = source.power - prevented;
		return effective_damage > 0 && effective_damage >= needed;
	}

	bool creature_kills(const MatchState& state, const Permanent& source, const Permanent& target,
						const CardCatalog& catalog) noexcept
	{
		const EffectiveStats tgt = effective_stats(state, target, catalog);
		const CardDef* src_def = catalog.find(source.card_id);
		if (tgt.keywords.has(Keyword::indestructible) || target.shield_counters > 0 ||
			source_matches_protection(tgt.protection_colors, src_def))
		{
			return false;
		}
		const EffectiveStats src = effective_stats(state, source, catalog);
		if (src.power <= 0)
		{
			return false;
		}
		const int needed =
			lethal_damage_needed(src.keywords.has(Keyword::deathtouch), tgt.toughness,
								 target.damage, target.dealt_deathtouch_damage);
		if (needed == 0)
		{
			return true;
		}
		int prevented = prevent_next_damage_amount(target, target.controller, true, src.power);
		if (prevented < src.power)
		{
			for (const Permanent& other : state.battlefield)
			{
				if (other.instance_id == target.instance_id)
				{
					continue;
				}
				prevented += prevent_next_damage_amount(other, target.controller, false,
														src.power - prevented);
				if (prevented >= src.power)
				{
					break;
				}
			}
		}
		const int effective_damage = src.power - prevented;
		return effective_damage > 0 && effective_damage >= needed;
	}

	int trigger_effect_score(const SpellEffect& eff, const CardCatalog& catalog) noexcept
	{
		switch (eff.kind)
		{
		case EffectKind::none:
			return 0;
		case EffectKind::draw_cards:
			return std::max(1, eff.amount) * 14;
		case EffectKind::deal_damage:
			return std::max(1, eff.amount) * 6;
		case EffectKind::drain_life:
			return std::max(1, eff.amount) * 10;
		case EffectKind::gain_life:
			return std::max(1, eff.amount) * 4;
		case EffectKind::create_tokens:
		{
			const int count = std::max(1, eff.amount);
			const CardDef* tok = catalog.find(eff.token_card_id);
			if (tok == nullptr)
			{
				return count * 6;
			}
			int unit = 0;
			if (tok->type == CardType::creature)
			{
				unit = tok->power * 3 + tok->toughness * 2;
				if (tok->keywords.has(Keyword::flying))
					unit += 4;
				if (tok->keywords.has(Keyword::deathtouch))
					unit += 5;
				if (tok->keywords.has(Keyword::lifelink))
					unit += 4;
				if (tok->keywords.has(Keyword::trample))
					unit += 3;
				if (tok->keywords.has(Keyword::first_strike))
					unit += 3;
				if (tok->keywords.has(Keyword::haste) || eff.haste)
					unit += 2;
				unit = std::max(4, unit);
			}
			else if (card_is_token_support(*tok))
			{
				unit = 8 + tok->cost.total() * 2 + static_cast<int>(tok->static_buffs.size()) * 8 +
					   static_cast<int>(tok->activated_abilities.size()) * 5 +
					   static_cast<int>(tok->triggers.size()) * 4;
			}
			else
			{
				unit = 6;
			}
			if (eff.enters_tapped)
				unit = std::max(2, unit - 2);
			if (eff.sacrifice_at_end_step && !eff.haste)
				unit = std::max(2, unit / 2);
			return count * unit;
		}
		case EffectKind::create_token_copy:
		{
			const int count = std::max(1, eff.amount);
			int unit = eff.haste ? 20 : 16;
			if (eff.enters_tapped)
				unit -= 3;
			if (eff.sacrifice_at_end_step && !eff.haste)
				unit = 6;
			return count * std::max(4, unit);
		}
		case EffectKind::add_plus_counters:
			return std::max(1, eff.amount) * 8;
		case EffectKind::buff_until_eot:
		{
			int s = eff.power_delta * 3 + eff.toughness_delta * 2 +
					keyword_grant_bonus({}, eff.grants_keywords, std::max(1, eff.power_delta), true,
										false);
			return std::max(4, s);
		}
		case EffectKind::scry:
			return std::max(1, eff.amount) * 5;
		case EffectKind::mill:
			return std::max(1, eff.amount) * 3;
		case EffectKind::discard_opponent:
			return std::max(1, eff.amount) * 11;
		case EffectKind::opponent_sacrifices:
			return std::max(1, eff.amount) * 14;
		case EffectKind::destroy_creature:
		case EffectKind::exile_creature:
			return 18;
		case EffectKind::bounce_creature:
		case EffectKind::destroy_support:
			return 12;
		case EffectKind::fetch_basic_land:
			return 10;
		case EffectKind::reanimate_creature:
		case EffectKind::return_from_graveyard:
			return 14;
		case EffectKind::tap_creature:
			return 8;
		case EffectKind::deal_damage_all:
			return std::max(1, eff.amount) * 8;
		case EffectKind::destroy_all_creatures:
			return 16;
		case EffectKind::counter_spell:
		case EffectKind::add_mana:
		case EffectKind::fight:
			return 6;
		case EffectKind::prevent_combat_damage:
			return 14;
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

	int remaining_saga_value(const CardDef& def, int current_lore,
							 const CardCatalog& catalog) noexcept
	{
		if (!is_saga(def))
		{
			return 0;
		}
		int total = 0;
		for (const SagaChapterDef& ch : def.saga_chapters)
		{
			if (ch.chapter <= current_lore)
			{
				continue;
			}
			const auto& eff_list = ch.effects;
			int ch_val = 0;
			for (const SpellEffect& eff : eff_list)
			{
				ch_val += trigger_effect_score(eff, catalog);
			}
			const int turns_away = ch.chapter - current_lore - 1;
			const int pct = (turns_away <= 0)	? 100
							: (turns_away == 1) ? 70
							: (turns_away == 2) ? 50
												: 35;
			total += (ch_val * pct) / 100;
		}
		return total;
	}

	int trigger_attack_bonus(const CardDef& def, const CardCatalog& catalog) noexcept
	{
		int bonus = 0;
		for (const TriggerDef& trig : def.triggers)
		{
			if (trig.event == TriggerEvent::when_attacks)
			{
				const auto& eff_list = trig.effects;
				for (const SpellEffect& eff : eff_list)
				{
					bonus += trigger_effect_score(eff, catalog);
				}
			}
		}
		return bonus;
	}

	int trigger_combat_damage_bonus(const CardDef& def, const CardCatalog& catalog) noexcept
	{
		int bonus = 0;
		for (const TriggerDef& trig : def.triggers)
		{
			if (trig.event == TriggerEvent::when_deals_combat_damage)
			{
				const auto& eff_list = trig.effects;
				for (const SpellEffect& eff : eff_list)
				{
					bonus += trigger_effect_score(eff, catalog);
				}
			}
		}
		return bonus;
	}

	int available_token_slots(const MatchState& state, const CardCatalog& catalog, int player,
							  std::string_view token_card_id) noexcept
	{
		if (!has_slot_for_token(state, catalog, player, token_card_id))
		{
			return 0;
		}
		const int remaining_board =
			std::max(0, max_battlefield_permanents - static_cast<int>(state.battlefield.size()));
		return std::min(max_tokens_per_effect, remaining_board);
	}

	int count_lands_in_hand(const PlayerState& player, const CardCatalog& catalog) noexcept
	{
		int count = 0;
		for (const std::string& card_id : player.hand)
		{
			const CardDef* def = catalog.find(card_id);
			if (def != nullptr && def->type == CardType::land)
			{
				++count;
			}
		}
		return count;
	}

	int count_lands_on_battlefield(const MatchState& state, const CardCatalog& catalog,
								   int player) noexcept
	{
		int count = 0;
		for (const Permanent& perm : state.battlefield)
		{
			if (perm.controller != player)
			{
				continue;
			}
			std::optional<CardDef> def_buf;
			const CardDef* def = resolve_permanent_def(perm, catalog, def_buf);
			if (def != nullptr && def->type == CardType::land)
			{
				++count;
			}
		}
		return count;
	}

	int count_total_lands(const MatchState& state, const CardCatalog& catalog, int player) noexcept
	{
		return count_lands_in_hand(state.players[static_cast<std::size_t>(player)], catalog) +
			   count_lands_on_battlefield(state, catalog, player);
	}

	std::array<int, mana_color_count> count_owned_land_colors(const MatchState& state,
															  const CardCatalog& catalog,
															  int player,
															  bool include_hand) noexcept
	{
		std::array<int, mana_color_count> owned{};
		for (const Permanent& perm : state.battlefield)
		{
			if (perm.controller != player)
			{
				continue;
			}
			std::optional<CardDef> def_buf;
			const CardDef* def = resolve_permanent_def(perm, catalog, def_buf);
			if (def != nullptr && def->type == CardType::land)
			{
				for (const ManaColor mc : card_mana_colors(*def))
				{
					++owned[color_index(mc)];
				}
			}
		}
		if (include_hand)
		{
			for (const std::string& card_id : state.players[static_cast<std::size_t>(player)].hand)
			{
				const CardDef* def = catalog.find(card_id);
				if (def != nullptr && def->type == CardType::land)
				{
					for (const ManaColor mc : card_mana_colors(*def))
					{
						++owned[color_index(mc)];
					}
				}
			}
		}
		return owned;
	}

	bool card_colors_supported(const CardDef& def,
							   const std::array<int, mana_color_count>& owned_colors) noexcept
	{
		for (std::size_t c = 0; c < mana_color_count; ++c)
		{
			if (def.cost.colored[c] > 0 && owned_colors[c] <= 0)
			{
				return false;
			}
		}
		return true;
	}

	BoardPosture compute_board_posture(const MatchState& state, const CardCatalog& catalog,
									   int ai_player) noexcept
	{
		BoardPosture p;
		if (ai_player < 0 || ai_player > 1)
		{
			return p;
		}
		const int opp = 1 - ai_player;
		const int my_life = state.players[static_cast<std::size_t>(ai_player)].life;
		const int opp_life = state.players[static_cast<std::size_t>(opp)].life;
		const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
		int my_board_val = 0;
		int opp_board_val = 0;
		int opp_lands = 0;
		bool has_ready_attacker = false;
		bool has_opp_blocker = false;

		for (const SnapshotEntry& entry : snap.entries())
		{
			if (entry.is_land && entry.perm->controller == opp)
			{
				if (!entry.perm->tapped)
				{
					++p.opp_untapped_lands;
				}
				if (!entry.perm->tapped || entry.perm->stun_counters <= 0)
				{
					++opp_lands;
				}
				if (!entry.is_creature)
				{
					continue;
				}
			}
			if (!entry.is_creature)
			{
				continue;
			}
			const bool can_attack =
				!entry.keywords.has(Keyword::defender) && !entry.keywords.has(Keyword::cant_attack);
			const bool pacified = !can_attack && entry.keywords.has(Keyword::cant_block);
			const int hits = entry.keywords.has(Keyword::double_strike) ? 2 : 1;
			const int effective_atk = can_attack ? std::max(0, entry.power * hits) : 0;
			const int val = creature_value(entry);
			if (entry.perm->controller == ai_player)
			{
				if (!pacified)
				{
					++p.my_creatures;
				}
				p.my_power += effective_atk;
				my_board_val += val;
				if (snap.can_attack(state, entry) &&
					(entry.power > 0 || trigger_attack_bonus(*entry.def, catalog) > 0))
				{
					has_ready_attacker = true;
				}
			}
			else if (entry.perm->controller == opp)
			{
				if (!pacified)
				{
					++p.opp_creatures;
				}
				p.opp_power += effective_atk;
				opp_board_val += val;
				if (!entry.perm->tapped && !entry.keywords.has(Keyword::cant_block))
				{
					has_opp_blocker = true;
				}
			}
		}

		if (p.my_power > 0)
		{
			p.my_clock = std::min(99, (std::max(1, opp_life) + p.my_power - 1) / p.my_power);
		}
		if (p.opp_power > 0)
		{
			p.opp_clock = std::min(99, (std::max(1, my_life) + p.opp_power - 1) / p.opp_power);
		}
		p.ahead = (p.my_creatures >= 3 && p.my_creatures >= p.opp_creatures + 2) ||
				  (my_board_val > opp_board_val + 25 && p.my_clock <= p.opp_clock);
		p.behind =
			(p.opp_creatures > p.my_creatures) || (p.opp_clock < p.my_clock && p.opp_clock <= 4);
		p.sweeper_risk = (p.my_creatures >= 3 && opp_lands >= 3 &&
						  state.players[static_cast<std::size_t>(opp)].hand.size() >= 2);
		p.combat_non_trivial = has_ready_attacker && (has_opp_blocker || p.opp_untapped_lands > 0);
		return p;
	}

	bool is_in_combat_as_attacker_or_blocker(const MatchState& state, int perm_id) noexcept
	{
		if (ai_contains_id(state.combat.attackers, perm_id))
		{
			return true;
		}
		for (const BlockAssignment& block : state.combat.blocks)
		{
			if (block.blocker_id == perm_id)
			{
				return true;
			}
		}
		return false;
	}

	bool is_urgent_removal_target(const MatchState& state, const SnapshotEntry& entry,
								  int ai_player) noexcept
	{
		if (entry.def == nullptr || !entry.is_creature)
		{
			return false;
		}
		if (is_in_combat_as_attacker_or_blocker(state, entry.perm->instance_id))
		{
			return true;
		}
		const bool can_attack =
			!entry.keywords.has(Keyword::defender) && !entry.keywords.has(Keyword::cant_attack);
		const bool can_block = !entry.keywords.has(Keyword::cant_block);
		const bool pacified = !can_attack && !can_block;
		const int ai_life = state.players[static_cast<std::size_t>(ai_player)].life;
		const int hits = entry.keywords.has(Keyword::double_strike) ? 2 : 1;
		if (can_attack && entry.power * hits >= ai_life)
		{
			return true;
		}
		if (!pacified && creature_value(entry) >= 22)
		{
			return true;
		}
		if (!entry.def->static_buffs.empty() || !entry.def->static_rules.empty() ||
			!entry.def->cost_modifiers.empty() || !entry.def->activated_abilities.empty())
		{
			return true;
		}
		for (const ReplacementDef& rep : entry.def->replacements)
		{
			if (rep.kind == ReplacementKind::double_tokens ||
				(rep.kind == ReplacementKind::exile_instead_of_graveyard && !rep.self_only &&
				 !rep.controller_only))
			{
				return true;
			}
		}
		for (const TriggerDef& trig : entry.def->triggers)
		{
			if (is_ongoing_trigger_event(trig.event, can_attack, can_block))
			{
				return true;
			}
		}
		if (can_attack && entry.power >= 4)
		{
			return true;
		}
		if (!pacified && entry.keywords.has(Keyword::deathtouch))
		{
			return true;
		}
		if (can_attack &&
			(entry.keywords.has(Keyword::flying) || entry.keywords.has(Keyword::menace) ||
			 entry.keywords.has(Keyword::trample)) &&
			entry.power >= 3)
		{
			return true;
		}
		return false;
	}

	bool should_keep_mulligan_hand(const MatchState& state, const CardCatalog& catalog,
								   int ai_player, AiDifficulty difficulty,
								   const AiProfile* profile) noexcept
	{
		const PlayerState& current = state.players[static_cast<std::size_t>(ai_player)];
		const std::size_t opening_size = effective_opening_hand_size(state, ai_player);
		if (current.hand.empty() || current.mulligans_taken < 0 ||
			static_cast<std::size_t>(current.mulligans_taken) >= opening_size)
		{
			return true;
		}
		AiProfile resolved{};
		if (profile != nullptr)
		{
			resolved = *profile;
			resolved.clamp_to_valid_ranges();
		}
		const int max_mulls = (profile != nullptr) ? resolved.max_mulligans : 3;
		if (current.mulligans_taken >= max_mulls)
		{
			return true;
		}
		const int hand_lands = count_lands_in_hand(current, catalog);
		const int board_lands = count_lands_on_battlefield(state, catalog, ai_player);
		const int total_lands = hand_lands + board_lands;
		const int hand_size = static_cast<int>(std::min(opening_size, current.hand.size()));
		const int base_min_lands = (profile != nullptr)
									   ? std::clamp(resolved.mulligan_min_lands, 0, hand_size)
									   : std::max(1, (hand_size * 2 + 4) / 7);
		const int base_max_lands =
			(profile != nullptr)
				? std::clamp(resolved.mulligan_max_lands, base_min_lands, hand_size)
				: std::max(base_min_lands, hand_size - std::max(1, (hand_size * 2 + 3) / 7));
		const int last_chance_at = (profile != nullptr) ? std::max(0, max_mulls - 1) : 2;
		const bool last_chance =
			current.mulligans_taken >= last_chance_at ||
			static_cast<std::size_t>(current.mulligans_taken + 1) >= opening_size;
		if (last_chance)
		{
			const int min_lands = std::max(1, base_min_lands - 1);
			const int max_lands = std::min(hand_size, base_max_lands + 1);
			return total_lands >= min_lands && hand_lands <= max_lands;
		}
		if (total_lands < base_min_lands || hand_lands > base_max_lands)
		{
			return false;
		}
		if (difficulty == AiDifficulty::rookie)
		{
			return true;
		}

		// Factor colored-mana castability and early curve for veteran/master.
		const std::array<int, mana_color_count> owned_colors =
			count_owned_land_colors(state, catalog, ai_player, true);
		int nonland_count = 0;
		int color_castable = 0;
		int early_castable = 0;
		int curve_cap_hits = 0;
		const int curve_cap = (profile != nullptr) ? resolved.mulligan_curve_cap : 0;
		for (const std::string& cid : current.hand)
		{
			const CardDef* def = catalog.find(cid);
			if (def == nullptr || def->type == CardType::land)
			{
				continue;
			}
			++nonland_count;
			if (card_colors_supported(*def, owned_colors))
			{
				++color_castable;
				if (def->cost.total() <= total_lands + 1)
				{
					++early_castable;
				}
				if (curve_cap > 0 && def->cost.total() <= curve_cap)
				{
					++curve_cap_hits;
				}
			}
		}
		if (nonland_count > 0 && color_castable == 0)
		{
			return false;
		}
		if (curve_cap > 0 && nonland_count > 0 && curve_cap_hits == 0)
		{
			return false;
		}
		if (current.mulligans_taken == 0 && total_lands == 2 && early_castable == 0 &&
			nonland_count >= 3)
		{
			return false;
		}
		return true;
	}

	std::size_t choose_discard_or_bottom_index(const MatchState& state, const CardCatalog& catalog,
											   int player, int land_keep_threshold) noexcept
	{
		const PlayerState& current = state.players[static_cast<std::size_t>(player)];
		const int total_lands = count_total_lands(state, catalog, player);
		const int hand_lands = count_lands_in_hand(current, catalog);
		const std::array<int, mana_color_count> owned_colors =
			count_owned_land_colors(state, catalog, player, true);

		std::array<int, mana_color_count> demand{};
		for (const std::string& cid : current.hand)
		{
			const CardDef* def = catalog.find(cid);
			if (def == nullptr || def->type == CardType::land)
			{
				continue;
			}
			for (std::size_t c = 0; c < mana_color_count; ++c)
			{
				demand[c] += def->cost.colored[c];
			}
		}

		if (hand_lands > 0 && (hand_lands > land_keep_threshold || total_lands > 5))
		{
			// Prefer discarding a redundant land that does not leave us off a needed color.
			std::size_t best_land = current.hand.size();
			int best_redundancy = -1000000;
			for (std::size_t i = 0; i < current.hand.size(); ++i)
			{
				const CardDef* def = catalog.find(current.hand[i]);
				if (def == nullptr || def->type != CardType::land)
				{
					continue;
				}
				const auto cols = card_mana_colors(*def);
				int redundancy = 0;
				if (def->enters_tapped)
					redundancy += 4;
				if (cols.size() > 1)
					redundancy -= 8;
				for (const ManaColor mc : cols)
				{
					const std::size_t c = color_index(mc);
					if (demand[c] > 0 && owned_colors[c] <= 1)
					{
						redundancy -= 25;
					}
					else
					{
						redundancy += owned_colors[c] - demand[c];
					}
				}
				if (best_land >= current.hand.size() || redundancy > best_redundancy)
				{
					best_redundancy = redundancy;
					best_land = i;
				}
			}
			if (best_land < current.hand.size())
			{
				return best_land;
			}
		}

		const bool flashback_to_graveyard =
			(state.phase != Phase::mulligan) &&
			!should_exile_instead_of_graveyard(state, catalog, player);
		std::size_t best = 0;
		int best_drop_score = -1000000;
		for (std::size_t i = 0; i < current.hand.size(); ++i)
		{
			const CardDef* def = catalog.find(current.hand[i]);
			if (def == nullptr)
			{
				continue;
			}
			int drop_score = 0;
			if (def->type == CardType::land)
			{
				drop_score = -20;
			}
			else
			{
				drop_score = def->cost.total() * 4;
				if (!card_colors_supported(*def, owned_colors))
				{
					drop_score += 20;
				}
				if (flashback_to_graveyard &&
					(def->flashback_cost.has_value() || def->escape_cost.has_value()))
				{
					drop_score += def->flashback_cost.has_value() ? 14 : 10;
				}
				if (def->cost.total() >= total_lands + 2)
				{
					drop_score += 10;
				}
			}
			if (drop_score > best_drop_score)
			{
				best_drop_score = drop_score;
				best = i;
			}
		}
		return best;
	}

	ManaColor choose_land_fetch_color(const MatchState& state, const CardCatalog& catalog,
									  int ai_player,
									  std::span<const ManaColor> available_colors) noexcept
	{
		if (available_colors.empty())
		{
			return ManaColor::white;
		}
		const PlayerState& current = state.players[static_cast<std::size_t>(ai_player)];
		const std::array<int, mana_color_count> owned =
			count_owned_land_colors(state, catalog, ai_player, true);
		std::array<int, mana_color_count> demand{};
		for (const std::string& cid : current.hand)
		{
			const CardDef* cdef = catalog.find(cid);
			if (cdef == nullptr || cdef->type == CardType::land)
				continue;
			for (std::size_t c = 0; c < mana_color_count; ++c)
			{
				demand[c] += cdef->cost.colored[c];
			}
		}
		ManaColor best_color = available_colors.front();
		int best_need = -1000000;
		for (const ManaColor mc : available_colors)
		{
			const std::size_t c = color_index(mc);
			const int need = demand[c] - owned[c] + (demand[c] > 0 && owned[c] == 0 ? 12 : 0);
			if (need > best_need)
			{
				best_need = need;
				best_color = mc;
			}
		}
		return best_color;
	}

	AiDecision choose_land_play(const MatchState& state, const CardCatalog& catalog, int ai_player)
	{
		const PlayerState& current = state.players[static_cast<std::size_t>(ai_player)];
		const std::array<int, mana_color_count> owned =
			count_owned_land_colors(state, catalog, ai_player, false);
		std::array<int, mana_color_count> demand{};

		for (const std::string& card_id : current.hand)
		{
			const CardDef* def = catalog.find(card_id);
			if (def != nullptr && def->type != CardType::land)
			{
				for (std::size_t c = 0; c < mana_color_count; ++c)
				{
					demand[c] += def->cost.colored[c];
				}
			}
		}

		int best_idx = -1;
		bool best_back_face = false;
		int best_need = -1000000;
		const int board_lands = count_lands_on_battlefield(state, catalog, ai_player);
		const int hand_reg_lands = count_lands_in_hand(current, catalog);
		auto score_land_candidate = [&](const CardDef& ldef, bool is_back_face) noexcept
		{
			const auto colors = card_mana_colors(ldef);
			int need = 0;
			bool fixes_missing = false;
			for (const ManaColor mc : colors)
			{
				const std::size_t c = color_index(mc);
				if (demand[c] > 0 && owned[c] == 0)
				{
					fixes_missing = true;
				}
				need +=
					(demand[c] > owned[c]) ? (demand[c] - owned[c] + 10) : (demand[c] - owned[c]);
			}
			if (colors.size() > 1)
			{
				need += static_cast<int>(colors.size()) * 3;
			}
			if (ldef.enters_tapped || permanent_enters_tapped(state, catalog, ai_player, ldef))
			{
				need -= 2;
			}
			if (is_back_face)
			{
				// Prefer playing regular lands first; use modal DFC land back face
				// when land-light, out of regular lands, or fixing a missing color.
				if (!fixes_missing && hand_reg_lands > 0 && board_lands >= 3)
				{
					return -1000000;
				}
				if (!fixes_missing && board_lands >= 5)
				{
					return -1000000;
				}
				need -= fixes_missing ? 3 : 6;
			}
			return need;
		};
		for (std::size_t i = 0; i < current.hand.size(); ++i)
		{
			const CardDef* base_def = catalog.find(current.hand[i]);
			if (base_def == nullptr)
			{
				continue;
			}
			if (can_play_land(state, catalog, ai_player, i, false))
			{
				const int need = score_land_candidate(*base_def, false);
				if (best_idx < 0 || need > best_need)
				{
					best_idx = static_cast<int>(i);
					best_back_face = false;
					best_need = need;
				}
			}
			if (can_play_land(state, catalog, ai_player, i, true) &&
				base_def->back_face.has_value())
			{
				const CardDef back_def = make_face_card_def(*base_def, *base_def->back_face);
				const int need = score_land_candidate(back_def, true);
				if (need > -1000000 && (best_idx < 0 || need > best_need))
				{
					best_idx = static_cast<int>(i);
					best_back_face = true;
					best_need = need;
				}
			}
		}

		AiDecision decision;
		if (best_idx >= 0)
		{
			const CardDef* def = catalog.find(current.hand[static_cast<std::size_t>(best_idx)]);
			decision.kind = AiActionKind::play_land;
			decision.hand_index = static_cast<std::size_t>(best_idx);
			decision.scry_put_on_bottom = best_back_face;
			decision.summary = "AI plays " + (def != nullptr ? def->name : std::string("land")) +
							   (best_back_face ? " (land face)" : "");
		}
		return decision;
	}

	bool choose_scry_put_on_bottom(const MatchState& state, const CardCatalog& catalog,
								   int ai_player, const std::string& card_id)
	{
		const CardDef* def = catalog.find(card_id);
		if (def == nullptr)
		{
			return false;
		}
		const PlayerState& current = state.players[static_cast<std::size_t>(ai_player)];
		const int total_lands = count_total_lands(state, catalog, ai_player);
		const int board_lands = count_lands_on_battlefield(state, catalog, ai_player);
		const int hand_lands = count_lands_in_hand(current, catalog);
		const std::array<int, mana_color_count> owned_colors =
			count_owned_land_colors(state, catalog, ai_player, true);

		if (def->type == CardType::land)
		{
			// Keep a land if it fixes a color needed by a spell currently in hand.
			const auto land_cols = card_mana_colors(*def);
			bool fixes_missing_color = false;
			for (const std::string& hid : current.hand)
			{
				const CardDef* hdef = catalog.find(hid);
				if (hdef == nullptr || hdef->type == CardType::land)
				{
					continue;
				}
				for (const ManaColor mc : land_cols)
				{
					const std::size_t c = color_index(mc);
					if (hdef->cost.colored[c] > 0 && owned_colors[c] == 0)
					{
						fixes_missing_color = true;
						break;
					}
				}
				if (fixes_missing_color)
				{
					break;
				}
			}
			if (fixes_missing_color && total_lands <= 6)
			{
				return false;
			}
			return total_lands >= 5;
		}

		// Non-land card: factor colored-mana castability and land screw.
		const bool color_ok = card_colors_supported(*def, owned_colors);
		if (!color_ok && (total_lands >= 3 || state.turn_number >= 3))
		{
			return true;
		}
		if (def->cost.total() >= total_lands + 2 && state.turn_number <= 4)
		{
			return true;
		}
		if (board_lands <= 2 && hand_lands == 0 && state.turn_number >= 2 &&
			def->cost.total() > board_lands)
		{
			return true;
		}
		return false;
	}

	bool choose_additional_cost_options(const MatchState& state, const CardCatalog& catalog,
										int ai_player, const CardDef& def, std::size_t zone_index,
										bool is_flashback, int spell_score, int& out_sac_perm_id,
										std::optional<std::size_t>& out_disc_hand_index,
										const Target& exclude_target,
										const Target& exclude_secondary_target) noexcept
	{
		out_sac_perm_id = 0;
		out_disc_hand_index.reset();
		if (def.additional_cost.kind == AdditionalCostKind::none)
		{
			return true;
		}
		const PlayerState& current = state.players[static_cast<std::size_t>(ai_player)];
		if (def.additional_cost.kind == AdditionalCostKind::sacrifice_creature)
		{
			const int exclude_perm_id_1 =
				(exclude_target.kind == TargetKind::permanent) ? exclude_target.id : 0;
			const int exclude_perm_id_2 = (exclude_secondary_target.kind == TargetKind::permanent)
											  ? exclude_secondary_target.id
											  : 0;
			const int req = std::max(1, def.additional_cost.count);
			const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
			int non_excluded_count = 0;
			int best_id = -1;
			int lowest_val = 1000000;
			for (const SnapshotEntry& entry : snap.entries())
			{
				if (entry.perm->controller != ai_player || !entry.is_creature)
				{
					continue;
				}
				if ((exclude_perm_id_1 > 0 && entry.perm->instance_id == exclude_perm_id_1) ||
					(exclude_perm_id_2 > 0 && entry.perm->instance_id == exclude_perm_id_2))
				{
					continue;
				}
				++non_excluded_count;
				int val = creature_value(entry);
				if (entry.perm->is_token)
				{
					val -= 4;
				}
				if (best_id < 0 || val < lowest_val ||
					(val == lowest_val && entry.perm->instance_id < best_id))
				{
					lowest_val = val;
					best_id = entry.perm->instance_id;
				}
			}
			if (best_id <= 0 || non_excluded_count < req)
			{
				return false;
			}
			if (spell_score < 200 && lowest_val > 14 && spell_score < 60 + lowest_val * 2)
			{
				return false;
			}
			out_sac_perm_id = best_id;
			return true;
		}
		if (def.additional_cost.kind == AdditionalCostKind::discard_card)
		{
			const int total_lands = count_total_lands(state, catalog, ai_player);
			const int hand_lands = count_lands_in_hand(current, catalog);
			const std::array<int, mana_color_count> owned_colors =
				count_owned_land_colors(state, catalog, ai_player, true);
			int best_idx = -1;
			int best_discard_score = -1000000;
			for (std::size_t i = 0; i < current.hand.size(); ++i)
			{
				if (!is_flashback && i == zone_index)
				{
					continue;
				}
				const CardDef* hdef = catalog.find(current.hand[i]);
				int dscore = 0;
				if (hdef == nullptr)
				{
					dscore = 10;
				}
				else if (hdef->type == CardType::land)
				{
					dscore = (hand_lands >= 2 || total_lands >= 5) ? 100 : -20;
				}
				else
				{
					dscore = 30 - hdef->cost.total() * 2;
					if (!card_colors_supported(*hdef, owned_colors))
					{
						dscore += 18;
					}
					if (hdef->flashback_cost.has_value())
					{
						dscore += 25;
					}
					if (hdef->cost.total() >= total_lands + 2)
					{
						dscore += 20;
					}
				}
				if (best_idx < 0 || dscore > best_discard_score)
				{
					best_discard_score = dscore;
					best_idx = static_cast<int>(i);
				}
			}
			if (best_idx < 0)
			{
				return false;
			}
			out_disc_hand_index = static_cast<std::size_t>(best_idx);
			return true;
		}
		return false;
	}

	bool choose_additional_cost_options(const MatchState& state, const CardCatalog& catalog,
										int ai_player, const CardDef& def, std::size_t zone_index,
										bool is_flashback, int spell_score, int& out_sac_perm_id,
										std::optional<std::size_t>& out_disc_hand_index) noexcept
	{
		return choose_additional_cost_options(state, catalog, ai_player, def, zone_index,
											  is_flashback, spell_score, out_sac_perm_id,
											  out_disc_hand_index, Target{}, Target{});
	}
} // namespace internal

namespace
{
	constexpr std::array<std::pair<AiDifficulty, std::string_view>, 3> k_ai_difficulties = {{
		{AiDifficulty::rookie, "rookie"},
		{AiDifficulty::veteran, "veteran"},
		{AiDifficulty::master, "master"},
	}};

	constexpr std::array<std::pair<AiTellKind, std::string_view>, 7> k_ai_tell_kinds = {{
		{AiTellKind::none, "none"},
		{AiTellKind::holding_mana, "holding_mana"},
		{AiTellKind::all_in_attack, "all_in_attack"},
		{AiTellKind::mulligan_aggro, "mulligan_aggro"},
		{AiTellKind::mulligan_keep, "mulligan_keep"},
		{AiTellKind::low_life_defend, "low_life_defend"},
		{AiTellKind::big_spell, "big_spell"},
	}};
} // namespace

std::string_view to_string(AiDifficulty difficulty) noexcept
{
	return internal::enum_to_string(k_ai_difficulties, difficulty, "veteran");
}

AiDifficulty parse_ai_difficulty(std::string_view text)
{
	return internal::parse_enum(k_ai_difficulties, text, "AI difficulty");
}

std::string_view to_string(AiTellKind kind) noexcept
{
	return internal::enum_to_string(k_ai_tell_kinds, kind, "none");
}

AiTellKind parse_ai_tell_kind(std::string_view text)
{
	return internal::parse_enum(k_ai_tell_kinds, text, "AI tell kind");
}

AiProfile AiProfile::from_difficulty(AiDifficulty tier) noexcept
{
	AiProfile p;
	p.base_difficulty = tier;
	if (tier == AiDifficulty::rookie)
	{
		p.use_lookahead = false;
		p.hold_creatures_main2 = false;
		p.max_instant_lookahead_sims = 0;
		p.search_beam_width = 0;
		p.ismcts_determinizations = 0;
	}
	else if (tier == AiDifficulty::veteran)
	{
		p.search_beam_width = 3;
		p.ismcts_determinizations = 1;
	}
	else
	{
		p.search_beam_width = 5;
		p.ismcts_determinizations = 3;
	}
	return p;
}

void AiProfile::clamp_to_valid_ranges() noexcept
{
	auto clamp_w = [](float v) noexcept -> float
	{ return std::isfinite(v) ? std::clamp(v, 0.0f, 2.0f) : 1.0f; };
	this->aggression = clamp_w(this->aggression);
	this->card_advantage = clamp_w(this->card_advantage);
	this->tempo = clamp_w(this->tempo);
	this->patience = clamp_w(this->patience);
	this->risk_tolerance = clamp_w(this->risk_tolerance);
	this->mulligan_min_lands = std::clamp(this->mulligan_min_lands, 0, 7);
	this->mulligan_max_lands = std::clamp(this->mulligan_max_lands, this->mulligan_min_lands, 7);
	this->mulligan_curve_cap = std::clamp(this->mulligan_curve_cap, 0, 12);
	this->max_mulligans = std::clamp(this->max_mulligans, 0, 4);
	this->max_instant_lookahead_sims = std::clamp(this->max_instant_lookahead_sims, 0, 16);
	this->search_beam_width = std::clamp(this->search_beam_width, 0, 12);
	this->ismcts_determinizations = std::clamp(this->ismcts_determinizations, 0, 8);
}

int evaluate_board(const MatchState& state, const CardCatalog& catalog, int player,
				   const AiProfile* profile) noexcept
{
	if (player < 0 || player > 1)
	{
		return 0;
	}
	const int opp = 1 - player;
	if (state.winner.has_value())
	{
		return (*state.winner == player) ? 100000 : -100000;
	}
	if (state.is_draw)
	{
		return 0;
	}
	AiProfile prof{};
	if (profile != nullptr)
	{
		prof = *profile;
		prof.clamp_to_valid_ranges();
	}
	const PlayerState& me = state.players[static_cast<std::size_t>(player)];
	const PlayerState& op = state.players[static_cast<std::size_t>(opp)];
	int life_score = (me.life - op.life) * 4;
	if (me.life <= 5)
		life_score -= (6 - me.life) * 12;
	if (op.life <= 5)
		life_score += (6 - op.life) * 10;
	int score = scale_ai_weight(life_score, prof.aggression);
	int hand_score = static_cast<int>(me.hand.size() - op.hand.size()) * 7;
	const std::size_t draws_per_turn = state.config.has_modifier(ModifierFlag::emblem_draw) ? 2 : 1;
	const std::size_t low_lib = state.config.has_modifier(ModifierFlag::emblem_draw) ? 5 : 3;
	auto library_danger = [draws_per_turn, low_lib](std::size_t lib_size) noexcept -> int
	{
		if (lib_size < draws_per_turn)
		{
			return 500 - static_cast<int>(lib_size) * 50;
		}
		if (lib_size <= low_lib)
		{
			return static_cast<int>(low_lib + 1 - lib_size) * 18;
		}
		return 0;
	};
	score -= library_danger(me.library.size());
	score += (library_danger(op.library.size()) * 9) / 10;

	int fb_score = 0;
	bool me_has_escape_in_gy = false;
	bool op_has_escape_in_gy = false;
	for (const std::string& cid : me.graveyard)
	{
		if (const CardDef* gdef = catalog.find(cid))
		{
			if (gdef->flashback_cost.has_value())
			{
				fb_score += 4;
			}
			if (gdef->escape_cost.has_value())
			{
				me_has_escape_in_gy = true;
				const int need = std::max(0, gdef->escape_exile_count);
				fb_score += (static_cast<int>(me.graveyard.size()) > need) ? 5 : 2;
			}
		}
	}
	for (const std::string& cid : op.graveyard)
	{
		if (const CardDef* gdef = catalog.find(cid))
		{
			if (gdef->flashback_cost.has_value())
			{
				fb_score -= 4;
			}
			if (gdef->escape_cost.has_value())
			{
				op_has_escape_in_gy = true;
				const int need = std::max(0, gdef->escape_exile_count);
				fb_score -= (static_cast<int>(op.graveyard.size()) > need) ? 5 : 2;
			}
		}
	}
	if (me_has_escape_in_gy)
	{
		fb_score += std::min(static_cast<int>(me.graveyard.size()), 6);
	}
	if (op_has_escape_in_gy)
	{
		fb_score -= std::min(static_cast<int>(op.graveyard.size()), 6);
	}
	// Public adventure exile cards act as virtual card advantage.
	const int adv_score = (static_cast<int>(me.adventure_exile.size()) -
						   static_cast<int>(op.adventure_exile.size())) *
						  10;
	// Evaluate delve fuel & kicker flexibility strictly on viewer's own hand
	// (never inspect op.hand to guarantee zero hidden-state leaks).
	int hand_v5_bonus = 0;
	for (const std::string& cid : me.hand)
	{
		if (const CardDef* hdef = catalog.find(cid))
		{
			if (hdef->has_delve && hdef->cost.generic > 0)
			{
				hand_v5_bonus +=
					std::min(static_cast<int>(me.graveyard.size()), hdef->cost.generic) * 2;
			}
			if (hdef->kicker_cost.has_value())
			{
				hand_v5_bonus += 4;
			}
		}
	}
	score +=
		scale_ai_weight(hand_score + fb_score + adv_score + hand_v5_bonus, prof.card_advantage);

	const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
	for (const SnapshotEntry& entry : snap.entries())
	{
		const Permanent& perm = *entry.perm;
		const CardDef* def = entry.def;
		int val = 0;
		if (entry.is_creature)
		{
			val = scale_ai_weight(creature_value(entry), prof.tempo);
		}
		else if (entry.is_ally)
		{
			val = scale_ai_weight(ally_value(perm, *def, catalog), prof.card_advantage);
		}
		else if (entry.is_land)
		{
			val = 6;
		}
		else if (is_saga(*def))
		{
			val = 4 + remaining_saga_value(*def, perm.saga_lore_counters, catalog) / 2;
		}
		else
		{
			val = 10 + def->cost.total() * 2 + static_cast<int>(def->static_buffs.size()) * 8 +
				  static_cast<int>(def->cost_modifiers.size()) * 4 +
				  static_cast<int>(def->static_rules.size()) * 5 + entry.ward_cost * 2 +
				  std::min(perm.shield_counters, 4) * 6 - std::min(perm.stun_counters, 4) * 3 +
				  std::min(perm.charge_counters, 8) * 2 + entry.protection_colors.count() * 4;
			for (const ReplacementDef& rep : perm.replacements)
			{
				if (rep.kind == ReplacementKind::prevent_next_damage && rep.amount > 0)
				{
					val += std::min(rep.amount, 10) * 2;
				}
			}
			val += static_replacement_value(def->replacements);
		}
		score += (perm.controller == player) ? val : -val;
	}
	for (int side = 0; side < 2; ++side)
	{
		const int sign = (side == player) ? 1 : -1;
		for (const EmblemDef& emblem :
			 state.config.overrides.sides[static_cast<std::size_t>(side)].emblems)
		{
			int ev = 0;
			for (const StaticBuffDef& sb : emblem.static_buffs)
			{
				if (sb.scope == StaticBuffScope::friendly_creatures ||
					sb.scope == StaticBuffScope::other_friendly_creatures)
				{
					int kw_count = 0;
					for (std::uint32_t bits = sb.keywords.bits; bits != 0; bits >>= 1)
					{
						kw_count += static_cast<int>(bits & std::uint32_t{1});
					}
					ev +=
						80 + std::max(0, sb.power_delta + sb.toughness_delta) * 15 + kw_count * 12;
				}
				else if (sb.scope == StaticBuffScope::opponent_creatures)
				{
					ev += 50 + std::max(0, -(sb.power_delta + sb.toughness_delta)) * 12;
				}
				else
				{
					ev += 40;
				}
			}
			for (const TriggerDef& trig : emblem.triggers)
			{
				if (!is_supported_emblem_trigger_event(trig.event))
				{
					continue;
				}
				const auto& effs = trig.effects;
				for (const SpellEffect& te : effs)
				{
					ev += trigger_effect_score(te, catalog) / 2 + 4;
				}
			}
			score += sign * ev;
		}
	}
	return score;
}
} // namespace manaclub::rules
