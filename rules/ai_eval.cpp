#include "rules/internal/ai_internal.h"
#include "rules/ai.h"
#include <algorithm>
#include <array>
#include <stdexcept>

namespace manaclub::rules
{
	using namespace internal;

	namespace internal
	{
		int creature_value(const SnapshotEntry& entry) noexcept
		{
			const CardDef* def = entry.def;
			if (def == nullptr)
			{
				return 0;
			}
			const KeywordFlags kw = entry.keywords;
			const int eff_p = entry.power;
			int score = eff_p * 3 + entry.toughness * 2;
			if (kw.has(Keyword::flying)) score += 4;
			if (kw.has(Keyword::deathtouch)) score += 5;
			if (kw.has(Keyword::first_strike)) score += 3;
			if (kw.has(Keyword::double_strike)) score += 7 + eff_p * 2;
			if (kw.has(Keyword::vigilance)) score += 2;
			if (kw.has(Keyword::trample)) score += 3;
			if (kw.has(Keyword::lifelink)) score += 4;
			if (kw.has(Keyword::reach)) score += 2;
			if (kw.has(Keyword::haste)) score += 1;
			if (kw.has(Keyword::menace)) score += 4;
			if (kw.has(Keyword::hexproof)) score += 5;
			if (kw.has(Keyword::indestructible)) score += 8;
			if (kw.has(Keyword::defender)) score -= 2;
			if (kw.has(Keyword::flash)) score += 2;
			if (kw.has(Keyword::prowess)) score += 3;
			if (kw.has(Keyword::cant_attack)) score -= 3;
			if (kw.has(Keyword::cant_block)) score -= 2;
			if (entry.ward_cost > 0) score += std::min(entry.ward_cost, 4) * 2;
			score += static_cast<int>(def->static_buffs.size()) * 6;
			score += static_cast<int>(def->activated_abilities.size()) * 4;
			for (const TriggerDef& trig : def->triggers)
			{
				if (trig.event == TriggerEvent::when_attacks ||
					trig.event == TriggerEvent::when_deals_combat_damage ||
					trig.event == TriggerEvent::at_upkeep ||
					trig.event == TriggerEvent::at_end_step ||
					trig.event == TriggerEvent::when_cast_noncreature ||
					trig.event == TriggerEvent::when_gains_life ||
					trig.event == TriggerEvent::when_any_creature_dies)
				{
					score += 4;
				}
			}
			return score;
		}

		int creature_value(
			const MatchState& state,
			const Permanent& perm,
			const CardCatalog& catalog) noexcept
		{
			const CardDef* def = catalog.find(perm.card_id);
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
			entry.ward_cost = (def->ward_cost > 0) ? def->ward_cost : 0;
			entry.is_creature = (def->type == CardType::creature);
			return creature_value(entry);
		}

		bool creature_kills(
			const SnapshotEntry& source,
			const SnapshotEntry& target) noexcept
		{
			if (target.keywords.has(Keyword::indestructible))
			{
				return false;
			}
			if (source.power <= 0)
			{
				return false;
			}
			const int needed = lethal_damage_needed(
				source.keywords.has(Keyword::deathtouch),
				target.toughness,
				target.perm->damage,
				target.perm->dealt_deathtouch_damage);
			return needed == 0 || source.power >= needed;
		}

		bool creature_kills(
			const MatchState& state,
			const Permanent& source,
			const Permanent& target,
			const CardCatalog& catalog) noexcept
		{
			const EffectiveStats tgt = effective_stats(state, target, catalog);
			if (tgt.keywords.has(Keyword::indestructible))
			{
				return false;
			}
			const EffectiveStats src = effective_stats(state, source, catalog);
			if (src.power <= 0)
			{
				return false;
			}
			const int needed = lethal_damage_needed(
				src.keywords.has(Keyword::deathtouch),
				tgt.toughness,
				target.damage,
				target.dealt_deathtouch_damage);
			return needed == 0 || src.power >= needed;
		}

		int trigger_effect_score(
			const SpellEffect& eff,
			const CardCatalog& catalog) noexcept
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
				int unit = tok->power * 3 + tok->toughness * 2;
				if (tok->keywords.has(Keyword::flying)) unit += 4;
				if (tok->keywords.has(Keyword::deathtouch)) unit += 5;
				if (tok->keywords.has(Keyword::lifelink)) unit += 4;
				if (tok->keywords.has(Keyword::trample)) unit += 3;
				return count * std::max(4, unit);
			}
			case EffectKind::add_plus_counters:
				return std::max(1, eff.amount) * 8;
			case EffectKind::buff_until_eot:
				return std::max(4, eff.power_delta * 3 + eff.toughness_delta * 2);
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
			}
			return 0;
		}

		int trigger_attack_bonus(
			const CardDef& def,
			const CardCatalog& catalog) noexcept
		{
			int bonus = 0;
			for (const TriggerDef& trig : def.triggers)
			{
				if (trig.event == TriggerEvent::when_attacks)
				{
					bonus += trigger_effect_score(trig.effect, catalog);
				}
			}
			return bonus;
		}

		int trigger_combat_damage_bonus(
			const CardDef& def,
			const CardCatalog& catalog) noexcept
		{
			int bonus = 0;
			for (const TriggerDef& trig : def.triggers)
			{
				if (trig.event == TriggerEvent::when_deals_combat_damage)
				{
					bonus += trigger_effect_score(trig.effect, catalog);
				}
			}
			return bonus;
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

		int count_total_lands(
			const MatchState& state,
			const CardCatalog& catalog,
			int player) noexcept
		{
			int count = count_lands_in_hand(state.players[static_cast<std::size_t>(player)], catalog);
			for (const Permanent& perm : state.battlefield)
			{
				if (perm.controller == player)
				{
					const CardDef* def = catalog.find(perm.card_id);
					if (def != nullptr && def->type == CardType::land)
					{
						++count;
					}
				}
			}
			return count;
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

		std::size_t choose_discard_or_bottom_index(
			const MatchState& state,
			const CardCatalog& catalog,
			int player,
			int land_keep_threshold) noexcept
		{
			const PlayerState& current = state.players[static_cast<std::size_t>(player)];
			const int total_lands = count_total_lands(state, catalog, player);
			const int hand_lands = count_lands_in_hand(current, catalog);

			if (hand_lands > 0 && (hand_lands > land_keep_threshold || total_lands > 5))
			{
				for (std::size_t i = 0; i < current.hand.size(); ++i)
				{
					const CardDef* def = catalog.find(current.hand[i]);
					if (def != nullptr && def->type == CardType::land)
					{
						return i;
					}
				}
			}

			std::size_t best = 0;
			int best_cmc = -1;
			for (std::size_t i = 0; i < current.hand.size(); ++i)
			{
				const CardDef* def = catalog.find(current.hand[i]);
				const int cmc = def != nullptr ? def->cost.total() : 0;
				if (cmc > best_cmc)
				{
					best_cmc = cmc;
					best = i;
				}
			}
			return best;
		}

		AiDecision choose_land_play(
			const MatchState& state,
			const CardCatalog& catalog,
			int ai_player)
		{
			const PlayerState& current = state.players[static_cast<std::size_t>(ai_player)];
			std::array<int, mana_color_count> owned{};
			std::array<int, mana_color_count> demand{};

			for (const Permanent& perm : state.battlefield)
			{
				if (perm.controller == ai_player)
				{
					const CardDef* def = catalog.find(perm.card_id);
					if (def != nullptr && def->type == CardType::land)
					{
						for (const ManaColor mc : card_mana_colors(*def))
						{
							++owned[color_index(mc)];
						}
					}
				}
			}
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
			int best_need = -1000000;
			for (std::size_t i = 0; i < current.hand.size(); ++i)
			{
				if (!can_play_land(state, catalog, ai_player, i))
				{
					continue;
				}
				const CardDef* def = catalog.find(current.hand[i]);
				int need = 0;
				if (def != nullptr)
				{
					const auto colors = card_mana_colors(*def);
					for (const ManaColor mc : colors)
					{
						const std::size_t c = color_index(mc);
						need += (demand[c] > owned[c]) ? (demand[c] - owned[c] + 10) : (demand[c] - owned[c]);
					}
					if (colors.size() > 1)
					{
						need += static_cast<int>(colors.size()) * 3;
					}
					if (def->enters_tapped)
					{
						need -= 2;
					}
				}
				if (best_idx < 0 || need > best_need)
				{
					best_idx = static_cast<int>(i);
					best_need = need;
				}
			}

			AiDecision decision;
			if (best_idx >= 0)
			{
				const CardDef* def = catalog.find(current.hand[static_cast<std::size_t>(best_idx)]);
				decision.kind = AiActionKind::play_land;
				decision.hand_index = static_cast<std::size_t>(best_idx);
				decision.summary = "AI plays " + (def != nullptr ? def->name : std::string("land"));
			}
			return decision;
		}

		bool choose_scry_put_on_bottom(
			const MatchState& state,
			const CardCatalog& catalog,
			int ai_player,
			const std::string& card_id)
		{
			const CardDef* def = catalog.find(card_id);
			if (def == nullptr)
			{
				return false;
			}
			const int total_lands = count_total_lands(state, catalog, ai_player);
			if (def->type == CardType::land)
			{
				return total_lands >= 5;
			}
			if (def->cost.total() >= total_lands + 2 && state.turn_number <= 4)
			{
				return true;
			}
			return false;
		}

		bool choose_additional_cost_options(
			const MatchState& state,
			const CardCatalog& catalog,
			int ai_player,
			const CardDef& def,
			std::size_t zone_index,
			bool is_flashback,
			int spell_score,
			int& out_sac_perm_id,
			std::optional<std::size_t>& out_disc_hand_index) noexcept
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
				int best_id = -1;
				int lowest_val = 1000000;
				for (const Permanent& perm : state.battlefield)
				{
					if (perm.controller != ai_player)
					{
						continue;
					}
					const CardDef* pdef = catalog.find(perm.card_id);
					if (pdef == nullptr || pdef->type != CardType::creature)
					{
						continue;
					}
					int val = creature_value(state, perm, catalog);
					if (perm.is_token)
					{
						val -= 4;
					}
					if (best_id < 0 || val < lowest_val || (val == lowest_val && perm.instance_id < best_id))
					{
						lowest_val = val;
						best_id = perm.instance_id;
					}
				}
				if (best_id <= 0)
				{
					return false;
				}
				// Avoid sacrificing a very valuable creature unless spell is lethal or high-impact.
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
	}

	std::string_view to_string(AiDifficulty difficulty) noexcept
	{
		switch (difficulty)
		{
		case AiDifficulty::rookie: return "rookie";
		case AiDifficulty::veteran: return "veteran";
		case AiDifficulty::master: return "master";
		}
		return "veteran";
	}

	AiDifficulty parse_ai_difficulty(std::string_view text)
	{
		if (text == "rookie") return AiDifficulty::rookie;
		if (text == "veteran") return AiDifficulty::veteran;
		if (text == "master") return AiDifficulty::master;
		throw std::invalid_argument("Unknown AI difficulty '" + std::string(text) + "'.");
	}

	int evaluate_board(
		const MatchState& state,
		const CardCatalog& catalog,
		int player) noexcept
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
		const PlayerState& me = state.players[static_cast<std::size_t>(player)];
		const PlayerState& op = state.players[static_cast<std::size_t>(opp)];
		int score = (me.life - op.life) * 4;
		if (me.life <= 5) score -= (6 - me.life) * 12;
		if (op.life <= 5) score += (6 - op.life) * 10;
		score += static_cast<int>(me.hand.size() - op.hand.size()) * 7;
		const std::size_t low_lib = (state.modifier == DuelModifier::emblem_draw) ? 5 : 3;
		if (me.library.size() <= low_lib) score -= 25;
		if (op.library.size() <= low_lib) score += 20;

		for (const std::string& cid : me.graveyard)
		{
			if (const CardDef* gdef = catalog.find(cid); gdef != nullptr && gdef->flashback_cost.has_value())
			{
				score += 4;
			}
		}
		for (const std::string& cid : op.graveyard)
		{
			if (const CardDef* gdef = catalog.find(cid); gdef != nullptr && gdef->flashback_cost.has_value())
			{
				score -= 4;
			}
		}

		const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
		for (const SnapshotEntry& entry : snap.entries())
		{
			const Permanent& perm = *entry.perm;
			const CardDef* def = entry.def;
			int val = 0;
			if (entry.is_creature)
			{
				val = creature_value(entry);
			}
			else if (entry.is_land)
			{
				val = 6;
			}
			else if (is_saga(*def))
			{
				int max_ch = 0;
				for (const SagaChapterDef& ch : def->saga_chapters)
				{
					max_ch = std::max(max_ch, ch.chapter);
				}
				const int remaining = std::max(0, max_ch - perm.saga_lore_counters);
				val = 6 + remaining * 7;
			}
			else
			{
				val = 10 + def->cost.total() * 2 + static_cast<int>(def->static_buffs.size()) * 8;
			}
			score += (perm.controller == player) ? val : -val;
		}
		return score;
	}
}
