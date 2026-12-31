#include "rules/ai.h"

#include <algorithm>
#include <array>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace manaclub::rules
{
	namespace
	{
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
			const KeywordFlags kw = effective_keywords(state, perm, catalog);
			int score = effective_power(state, perm, catalog) * 3 +
				effective_toughness(state, perm, catalog) * 2;
			if (kw.has(Keyword::flying)) score += 4;
			if (kw.has(Keyword::deathtouch)) score += 5;
			if (kw.has(Keyword::first_strike)) score += 3;
			if (kw.has(Keyword::vigilance)) score += 2;
			if (kw.has(Keyword::trample)) score += 3;
			if (kw.has(Keyword::lifelink)) score += 4;
			if (kw.has(Keyword::reach)) score += 2;
			if (kw.has(Keyword::haste)) score += 1;
			for (const TriggerDef& trig : def->triggers)
			{
				if (trig.event == TriggerEvent::when_attacks)
				{
					score += 4;
				}
			}
			return score;
		}

		bool creature_kills(
			const MatchState& state,
			const Permanent& source,
			const Permanent& target,
			const CardCatalog& catalog) noexcept
		{
			const int power = effective_power(state, source, catalog);
			if (power <= 0)
			{
				return false;
			}
			if (effective_keywords(state, source, catalog).has(Keyword::deathtouch))
			{
				return true;
			}
			return power >= (effective_toughness(state, target, catalog) - target.damage);
		}

		bool contains_id(const std::vector<int>& ids, int id) noexcept
		{
			return std::find(ids.begin(), ids.end(), id) != ids.end();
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
			if (contains_id(state.combat.attackers, perm_id))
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
					const std::vector<ManaColor> colors = card_mana_colors(*def);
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

		std::vector<int> choose_attackers(
			const MatchState& state,
			const CardCatalog& catalog,
			int ai_player)
		{
			const int opp = 1 - ai_player;
			std::vector<const Permanent*> eligible;
			std::vector<const Permanent*> opp_blockers;

			for (const Permanent& perm : state.battlefield)
			{
				if (can_attack(state, perm, catalog))
				{
					eligible.push_back(&perm);
				}
				if (perm.controller == opp && !perm.tapped)
				{
					const CardDef* def = catalog.find(perm.card_id);
					if (def != nullptr && def->type == CardType::creature)
					{
						opp_blockers.push_back(&perm);
					}
				}
			}

			if (eligible.empty())
			{
				return {};
			}

			// Calculate guaranteed unblocked damage (rough lethal check).
			int total_power = 0;
			int unblocked_power = 0;
			bool opp_has_anti_air = false;
			for (const Permanent* blk : opp_blockers)
			{
				const KeywordFlags bkw = effective_keywords(state, *blk, catalog);
				if (bkw.has(Keyword::flying) || bkw.has(Keyword::reach))
				{
					opp_has_anti_air = true;
				}
			}
			for (const Permanent* atk : eligible)
			{
				const CardDef* def = catalog.find(atk->card_id);
				if (def == nullptr)
				{
					continue;
				}
				const int p = effective_power(state, *atk, catalog);
				const KeywordFlags akw = effective_keywords(state, *atk, catalog);
				total_power += p;
				if (opp_blockers.empty() || (akw.has(Keyword::flying) && !opp_has_anti_air))
				{
					unblocked_power += p;
				}
			}

			const int opp_life = state.players[static_cast<std::size_t>(opp)].life;
			const bool swing_all_lethal =
				unblocked_power >= opp_life ||
				(eligible.size() > opp_blockers.size() && total_power >= opp_life &&
					opp_blockers.size() <= 1);

			std::vector<int> chosen;
			for (const Permanent* atk : eligible)
			{
				const CardDef* atk_def = catalog.find(atk->card_id);
				if (atk_def == nullptr)
				{
					continue;
				}
				const int p = effective_power(state, *atk, catalog);
				if (p <= 0)
				{
					continue;
				}
				if (swing_all_lethal || opp_blockers.empty())
				{
					chosen.push_back(atk->instance_id);
					continue;
				}

				const KeywordFlags atk_kw = effective_keywords(state, *atk, catalog);
				const bool atk_flying = atk_kw.has(Keyword::flying);
				const bool atk_vigilance = atk_kw.has(Keyword::vigilance);
				const bool atk_fs = atk_kw.has(Keyword::first_strike);
				const bool atk_dt = atk_kw.has(Keyword::deathtouch);
				const bool atk_trample = atk_kw.has(Keyword::trample);
				const bool atk_lifelink = atk_kw.has(Keyword::lifelink);

				bool blocked_by_anything = false;
				bool eaten_for_free = false;
				bool trades_down = false;
				for (const Permanent* blk : opp_blockers)
				{
					const CardDef* blk_def = catalog.find(blk->card_id);
					if (blk_def == nullptr)
					{
						continue;
					}
					const KeywordFlags blk_kw = effective_keywords(state, *blk, catalog);
					if (atk_flying && !blk_kw.has(Keyword::flying) && !blk_kw.has(Keyword::reach))
					{
						continue;
					}
					blocked_by_anything = true;
					const bool blk_fs = blk_kw.has(Keyword::first_strike);
					const bool atk_kills_blk = creature_kills(state, *atk, *blk, catalog);
					const bool blk_kills_atk = creature_kills(state, *blk, *atk, catalog);

					const bool blk_wins_before_damage = blk_fs && !atk_fs && blk_kills_atk;
					const bool atk_wins_before_damage = atk_fs && !blk_fs && atk_kills_blk;

					if (blk_wins_before_damage || (!atk_wins_before_damage && blk_kills_atk && !atk_kills_blk))
					{
						eaten_for_free = true;
					}
					else if (!atk_wins_before_damage && blk_kills_atk && atk_kills_blk)
					{
						if (creature_value(state, *atk, catalog) > creature_value(state, *blk, catalog) + 3)
						{
							trades_down = true;
						}
					}
				}

				if (!blocked_by_anything)
				{
					chosen.push_back(atk->instance_id);
				}
				else if (!eaten_for_free &&
					(atk_vigilance || atk_dt || atk_fs || atk_trample || atk_lifelink || !trades_down))
				{
					if (!trades_down)
					{
						chosen.push_back(atk->instance_id);
					}
				}
			}
			return chosen;
		}

		std::vector<BlockAssignment> choose_blockers(
			const MatchState& state,
			const CardCatalog& catalog,
			int ai_player)
		{
			std::vector<const Permanent*> attackers;
			for (const int id : state.combat.attackers)
			{
				const Permanent* perm = find_permanent(state, id);
				if (perm != nullptr)
				{
					attackers.push_back(perm);
				}
			}
			std::sort(attackers.begin(), attackers.end(),
				[&state, &catalog](const Permanent* a, const Permanent* b)
				{
					const int pa = effective_power(state, *a, catalog);
					const int pb = effective_power(state, *b, catalog);
					if (pa != pb)
					{
						return pa > pb;
					}
					return a->instance_id < b->instance_id;
				});

			std::vector<const Permanent*> available;
			for (const Permanent& perm : state.battlefield)
			{
				if (perm.controller == ai_player && !perm.tapped)
				{
					const CardDef* def = catalog.find(perm.card_id);
					if (def != nullptr && def->type == CardType::creature)
					{
						available.push_back(&perm);
					}
				}
			}
			std::sort(available.begin(), available.end(),
				[&state, &catalog](const Permanent* a, const Permanent* b)
				{
					const int va = creature_value(state, *a, catalog);
					const int vb = creature_value(state, *b, catalog);
					if (va != vb)
					{
						return va < vb;
					}
					return a->instance_id < b->instance_id;
				});

			std::set<int> used_blockers;
			std::set<int> blocked_attackers;
			std::vector<BlockAssignment> blocks;

			int incoming_damage = 0;
			for (const Permanent* atk : attackers)
			{
				incoming_damage += effective_power(state, *atk, catalog);
			}
			const int ai_life = state.players[static_cast<std::size_t>(ai_player)].life;

			// Pass 1: clean kills (blocker survives) or favorable trades.
			for (const Permanent* atk : attackers)
			{
				const int atk_p = effective_power(state, *atk, catalog);
				if (atk_p <= 0)
				{
					continue;
				}
				const int atk_val = creature_value(state, *atk, catalog);
				const KeywordFlags atk_kw = effective_keywords(state, *atk, catalog);
				const bool atk_fs = atk_kw.has(Keyword::first_strike);

				// Best single clean kill.
				const Permanent* clean_pick = nullptr;
				for (const Permanent* blk : available)
				{
					if (used_blockers.contains(blk->instance_id) || !can_block(state, *blk, *atk, catalog))
					{
						continue;
					}
					const KeywordFlags blk_kw = effective_keywords(state, *blk, catalog);
					const bool blk_fs = blk_kw.has(Keyword::first_strike);
					const bool blk_kills = creature_kills(state, *blk, *atk, catalog);
					const bool atk_kills = creature_kills(state, *atk, *blk, catalog);
					const bool blk_lives = !atk_kills || (blk_fs && !atk_fs && blk_kills);
					if (blk_kills && blk_lives)
					{
						clean_pick = blk;
						break;
					}
				}
				if (clean_pick != nullptr)
				{
					used_blockers.insert(clean_pick->instance_id);
					blocked_attackers.insert(atk->instance_id);
					blocks.push_back(BlockAssignment{ clean_pick->instance_id, atk->instance_id });
					incoming_damage -= atk_p;
					continue;
				}

				// Equal or favorable trade.
				for (const Permanent* blk : available)
				{
					if (used_blockers.contains(blk->instance_id) || !can_block(state, *blk, *atk, catalog))
					{
						continue;
					}
					const KeywordFlags blk_kw = effective_keywords(state, *blk, catalog);
					const bool blk_kills = creature_kills(state, *blk, *atk, catalog);
					const bool atk_kills = creature_kills(state, *atk, *blk, catalog);
					const bool blk_fs = blk_kw.has(Keyword::first_strike);
					const bool atk_dies_first = atk_fs && !blk_fs && atk_kills;
					if (blk_kills && !atk_dies_first && creature_value(state, *blk, catalog) <= atk_val + 1)
					{
						used_blockers.insert(blk->instance_id);
						blocked_attackers.insert(atk->instance_id);
						blocks.push_back(BlockAssignment{ blk->instance_id, atk->instance_id });
						incoming_damage -= atk_p;
						break;
					}
				}
			}

			// Pass 2: 2-on-1 multi-block against big threats we haven't blocked yet.
			for (const Permanent* atk : attackers)
			{
				if (blocked_attackers.contains(atk->instance_id))
				{
					continue;
				}
				const int atk_p = effective_power(state, *atk, catalog);
				const int atk_t = effective_toughness(state, *atk, catalog) - atk->damage;
				const KeywordFlags atk_kw = effective_keywords(state, *atk, catalog);
				if (atk_p < 3 && !atk_kw.has(Keyword::flying) && !atk_kw.has(Keyword::trample))
				{
					continue;
				}
				if (atk_kw.has(Keyword::first_strike))
				{
					continue;
				}

				const Permanent* first = nullptr;
				const Permanent* second = nullptr;
				for (std::size_t i = 0; i < available.size() && second == nullptr; ++i)
				{
					const Permanent* b1 = available[i];
					if (used_blockers.contains(b1->instance_id) || !can_block(state, *b1, *atk, catalog))
					{
						continue;
					}
					const int p1 = effective_power(state, *b1, catalog);
					if (p1 <= 0)
					{
						continue;
					}
					for (std::size_t j = i + 1; j < available.size(); ++j)
					{
						const Permanent* b2 = available[j];
						if (used_blockers.contains(b2->instance_id) || !can_block(state, *b2, *atk, catalog))
						{
							continue;
						}
						const int p2 = effective_power(state, *b2, catalog);
						if (p2 > 0 && (p1 + p2) >= atk_t)
						{
							first = b1;
							second = b2;
							break;
						}
					}
				}
				if (first != nullptr && second != nullptr)
				{
					used_blockers.insert(first->instance_id);
					used_blockers.insert(second->instance_id);
					blocked_attackers.insert(atk->instance_id);
					blocks.push_back(BlockAssignment{ first->instance_id, atk->instance_id });
					blocks.push_back(BlockAssignment{ second->instance_id, atk->instance_id });
					incoming_damage -= atk_p;
				}
			}

			// Pass 3: chump-block to survive lethal damage.
			if (incoming_damage >= ai_life)
			{
				for (const Permanent* atk : attackers)
				{
					if (incoming_damage < ai_life)
					{
						break;
					}
					if (blocked_attackers.contains(atk->instance_id))
					{
						continue;
					}
					const int atk_p = effective_power(state, *atk, catalog);
					if (atk_p <= 0)
					{
						continue;
					}
					for (const Permanent* blk : available)
					{
						if (used_blockers.contains(blk->instance_id) || !can_block(state, *blk, *atk, catalog))
						{
							continue;
						}
						used_blockers.insert(blk->instance_id);
						blocked_attackers.insert(atk->instance_id);
						blocks.push_back(BlockAssignment{ blk->instance_id, atk->instance_id });
						incoming_damage -= atk_p;
						break;
					}
				}
			}

			return blocks;
		}

		bool evaluate_spell_target(
			const MatchState& state,
			const CardCatalog& catalog,
			int ai_player,
			const CardDef& def,
			Target& out_target,
			int& out_score)
		{
			const int opp = 1 - ai_player;
			const int opp_life = state.players[static_cast<std::size_t>(opp)].life;
			const int ai_life = state.players[static_cast<std::size_t>(ai_player)].life;
			const bool is_combat_window =
				(state.phase == Phase::combat_blockers && state.combat.blockers_declared) ||
				state.phase == Phase::combat_first_strike_damage;
			const bool is_opp_end = (state.active_player == opp && state.phase == Phase::end);

			out_target = {};
			out_score = -1;

			if (def.type == CardType::creature)
			{
				out_score = 40 + def.cost.total() * 5 + (def.keywords.has(Keyword::haste) ? 15 : 0);
				if (def.keywords.has(Keyword::trample)) out_score += 4;
				if (def.keywords.has(Keyword::lifelink)) out_score += 5;
				if (def.keywords.has(Keyword::reach)) out_score += 3;
				for (const TriggerDef& trig : def.triggers)
				{
					out_score += (trig.event == TriggerEvent::when_enters) ? 8 : 5;
				}
				return true;
			}

			if (def.type == CardType::artifact)
			{
				int score = 36 + def.cost.total() * 4;
				if (def.is_equipment)
				{
					score += def.grants_power * 4 + def.grants_toughness * 2;
					if (def.grants_keywords.has(Keyword::flying)) score += 6;
					if (def.grants_keywords.has(Keyword::trample)) score += 4;
					if (def.grants_keywords.has(Keyword::lifelink)) score += 5;
					if (def.grants_keywords.has(Keyword::deathtouch)) score += 6;
					if (def.grants_keywords.has(Keyword::first_strike)) score += 4;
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
				out_score = score;
				return true;
			}

			if (def.type == CardType::enchantment)
			{
				if (!def.is_aura)
				{
					out_score = 35 + def.cost.total() * 4;
					return true;
				}
				const bool is_buff =
					def.grants_power > 0 || def.grants_toughness > 0 || !def.grants_keywords.empty();
				int best_id = -1;
				int best_val = -1000000;
				for (const Permanent& perm : state.battlefield)
				{
					const Target candidate{ TargetKind::permanent, perm.instance_id };
					if (!is_valid_target(state, catalog, ai_player, def, candidate))
					{
						continue;
					}
					if (is_buff && perm.controller == ai_player)
					{
						const int val = creature_value(state, perm, catalog);
						if (val > best_val)
						{
							best_val = val;
							best_id = perm.instance_id;
						}
					}
					else if (!is_buff && perm.controller == opp)
					{
						const int val = creature_value(state, perm, catalog);
						if (val > best_val)
						{
							best_val = val;
							best_id = perm.instance_id;
						}
					}
				}
				if (best_id >= 0)
				{
					out_target = Target{ TargetKind::permanent, best_id };
					out_score = 48 + best_val;
					return true;
				}
				return false;
			}

			switch (def.effect.kind)
			{
			case EffectKind::none:
				return false;
			case EffectKind::draw_cards:
				if (state.players[static_cast<std::size_t>(ai_player)].hand.size() <= 5 ||
					is_opp_end)
				{
					out_score = 38 + def.effect.amount * 8;
					return true;
				}
				return false;
			case EffectKind::gain_life:
				if (ai_life <= 12 || is_opp_end)
				{
					out_score = (ai_life <= 8) ? 75 : (ai_life <= 12 ? 32 : 18);
					return true;
				}
				return false;
			case EffectKind::deal_damage:
			{
				const Target opp_face{ TargetKind::player, opp };
				if (opp_life <= def.effect.amount &&
					is_valid_effect_target(state, catalog, ai_player, def.effect, opp_face))
				{
					out_target = opp_face;
					out_score = 1000;
					return true;
				}
				int best_id = -1;
				int best_val = -1;
				for (const Permanent& perm : state.battlefield)
				{
					if (perm.controller != opp)
					{
						continue;
					}
					const Target candidate{ TargetKind::permanent, perm.instance_id };
					if (!is_valid_effect_target(state, catalog, ai_player, def.effect, candidate))
					{
						continue;
					}
					const CardDef* pdef = catalog.find(perm.card_id);
					if (pdef == nullptr || pdef->type != CardType::creature)
					{
						continue;
					}
					const int remaining_t = effective_toughness(state, perm, catalog) - perm.damage;
					if (remaining_t <= def.effect.amount)
					{
						int val = creature_value(state, perm, catalog) * 5;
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
				if (best_id >= 0)
				{
					out_target = Target{ TargetKind::permanent, best_id };
					out_score = 55 + best_val;
					return true;
				}
				// Cast burn to face on opponent's end step if nothing better to remove.
				if ((is_opp_end || (state.active_player == ai_player && state.phase == Phase::main_2 && opp_life <= 8)) &&
					is_valid_effect_target(state, catalog, ai_player, def.effect, opp_face))
				{
					out_target = opp_face;
					out_score = 22;
					return true;
				}
				return false;
			}
			case EffectKind::destroy_creature:
			case EffectKind::exile_creature:
			{
				int best_id = -1;
				int best_val = -1;
				for (const Permanent& perm : state.battlefield)
				{
					if (perm.controller != opp)
					{
						continue;
					}
					const Target candidate{ TargetKind::permanent, perm.instance_id };
					if (!is_valid_effect_target(state, catalog, ai_player, def.effect, candidate))
					{
						continue;
					}
					const CardDef* pdef = catalog.find(perm.card_id);
					if (pdef == nullptr || pdef->type != CardType::creature)
					{
						continue;
					}
					int val = creature_value(state, perm, catalog);
					if (def.effect.kind == EffectKind::exile_creature)
					{
						for (const TriggerDef& trig : pdef->triggers)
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
					out_target = Target{ TargetKind::permanent, best_id };
					out_score = (def.effect.kind == EffectKind::exile_creature ? 64 : 60) + best_val * 4;
					return true;
				}
				return false;
			}
			case EffectKind::counter_spell:
			{
				for (std::size_t i = state.stack.size(); i > 0; --i)
				{
					const StackItem& item = state.stack[i - 1];
					if (item.kind != StackItemKind::spell || item.controller == ai_player)
					{
						continue;
					}
					const Target candidate{ TargetKind::stack_item, item.stack_id };
					if (is_valid_effect_target(state, catalog, ai_player, def.effect, candidate))
					{
						const CardDef* sdef = catalog.find(item.card_id);
						out_target = candidate;
						out_score = 72 + (sdef != nullptr ? sdef->cost.total() * 8 : 0);
						return true;
					}
				}
				return false;
			}
			case EffectKind::tap_creature:
			{
				const bool before_opp_attacks =
					state.active_player == opp && state.phase == Phase::main_1 &&
					state.consecutive_passes == 1;
				const bool before_opp_blocks =
					state.active_player == ai_player &&
					state.phase == Phase::combat_attackers &&
					state.combat.attackers_declared;
				if (!before_opp_attacks && !before_opp_blocks)
				{
					return false;
				}
				int best_id = -1;
				int best_val = -1;
				for (const Permanent& perm : state.battlefield)
				{
					if (perm.controller != opp || perm.tapped)
					{
						continue;
					}
					const Target candidate{ TargetKind::permanent, perm.instance_id };
					if (!is_valid_effect_target(state, catalog, ai_player, def.effect, candidate))
					{
						continue;
					}
					const CardDef* pdef = catalog.find(perm.card_id);
					if (pdef == nullptr || pdef->type != CardType::creature)
					{
						continue;
					}
					if (before_opp_attacks && !can_attack(state, perm, catalog))
					{
						continue;
					}
					const int val = creature_value(state, perm, catalog);
					if (val > best_val)
					{
						best_val = val;
						best_id = perm.instance_id;
					}
				}
				if (best_id >= 0)
				{
					out_target = Target{ TargetKind::permanent, best_id };
					out_score = 50 + best_val * 2;
					return true;
				}
				return false;
			}
			case EffectKind::buff_until_eot:
			{
				if (!is_combat_window && !is_opp_end)
				{
					return false;
				}
				int best_id = -1;
				int best_score = -1;
				for (const Permanent& perm : state.battlefield)
				{
					if (perm.controller != ai_player)
					{
						continue;
					}
					const Target candidate{ TargetKind::permanent, perm.instance_id };
					if (!is_valid_effect_target(state, catalog, ai_player, def.effect, candidate))
					{
						continue;
					}
					const CardDef* pdef = catalog.find(perm.card_id);
					if (pdef == nullptr || pdef->type != CardType::creature)
					{
						continue;
					}
					if (is_combat_window && is_in_combat_as_attacker_or_blocker(state, perm.instance_id))
					{
						int s = 58 + effective_power(state, perm, catalog) * 2;
						if (contains_id(state.combat.attackers, perm.instance_id) &&
							!contains_id(state.combat.blocked_attackers, perm.instance_id) &&
							effective_power(state, perm, catalog) + def.effect.power_delta >= opp_life)
						{
							s = 900;
						}
						if (s > best_score)
						{
							best_score = s;
							best_id = perm.instance_id;
						}
					}
				}
				if (best_id >= 0)
				{
					out_target = Target{ TargetKind::permanent, best_id };
					out_score = best_score;
					return true;
				}
				return false;
			}
			case EffectKind::add_plus_counters:
			{
				int best_id = -1;
				int best_score = -1;
				for (const Permanent& perm : state.battlefield)
				{
					if (perm.controller != ai_player)
					{
						continue;
					}
					const Target candidate{ TargetKind::permanent, perm.instance_id };
					if (!is_valid_effect_target(state, catalog, ai_player, def.effect, candidate))
					{
						continue;
					}
					const CardDef* pdef = catalog.find(perm.card_id);
					if (pdef == nullptr || pdef->type != CardType::creature)
					{
						continue;
					}
					int s = 50 + creature_value(state, perm, catalog) + def.effect.amount * 8;
					if (effective_keywords(state, perm, catalog).has(Keyword::flying)) s += 8;
					if (is_combat_window && is_in_combat_as_attacker_or_blocker(state, perm.instance_id))
					{
						s += 16;
						if (contains_id(state.combat.attackers, perm.instance_id) &&
							!contains_id(state.combat.blocked_attackers, perm.instance_id) &&
							effective_power(state, perm, catalog) + def.effect.amount >= opp_life)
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
					out_target = Target{ TargetKind::permanent, best_id };
					out_score = best_score;
					return true;
				}
				return false;
			}
			case EffectKind::create_tokens:
			{
				const CardDef* token_def = catalog.find(def.effect.token_card_id);
				if (token_def == nullptr || def.effect.amount < 1)
				{
					return false;
				}
				int unit_score = token_def->power * 3 + token_def->toughness * 2;
				if (token_def->keywords.has(Keyword::flying)) unit_score += 4;
				if (token_def->keywords.has(Keyword::haste)) unit_score += 2;
				if (token_def->keywords.has(Keyword::first_strike)) unit_score += 3;
				if (token_def->keywords.has(Keyword::deathtouch)) unit_score += 5;
				if (token_def->keywords.has(Keyword::trample)) unit_score += 3;
				if (token_def->keywords.has(Keyword::lifelink)) unit_score += 4;
				if (token_def->keywords.has(Keyword::reach)) unit_score += 2;
				const int score = 45 + def.effect.amount * unit_score;

				if (def.type == CardType::sorcery)
				{
					out_score = score;
					return true;
				}
				const bool opp_declared_attackers =
					state.active_player == opp &&
					state.phase == Phase::combat_attackers &&
					state.combat.attackers_declared;
				bool ai_has_creature = false;
				for (const Permanent& perm : state.battlefield)
				{
					if (perm.controller == ai_player)
					{
						const CardDef* pdef = catalog.find(perm.card_id);
						if (pdef != nullptr && pdef->type == CardType::creature)
						{
							ai_has_creature = true;
							break;
						}
					}
				}
				const bool own_main_1_ok =
					state.active_player == ai_player &&
					state.phase == Phase::main_1 &&
					(token_def->keywords.has(Keyword::haste) || !ai_has_creature);
				if (is_opp_end || opp_declared_attackers || own_main_1_ok)
				{
					out_score = score + (opp_declared_attackers ? 15 : 0);
					return true;
				}
				return false;
			}
			}
			return false;
		}

		Target choose_best_trigger_target(
			const MatchState& state,
			const CardCatalog& catalog,
			int ai_player,
			const PendingTrigger& trigger)
		{
			const std::vector<Target> legal =
				legal_targets_for_pending_trigger(state, catalog, trigger);
			if (legal.empty())
			{
				return {};
			}

			const int opp = 1 - ai_player;
			const int opp_life = state.players[static_cast<std::size_t>(opp)].life;
			const SpellEffect& effect = trigger.effect;

			auto perm_score_for_buff = [&state, &catalog](const Permanent& perm) noexcept
			{
				const KeywordFlags kw = effective_keywords(state, perm, catalog);
				int score = creature_value(state, perm, catalog);
				if (kw.has(Keyword::flying)) score += 8;
				if (kw.has(Keyword::first_strike)) score += 3;
				if (kw.has(Keyword::vigilance)) score += 2;
				if (is_in_combat_as_attacker_or_blocker(state, perm.instance_id)) score += 6;
				return score;
			};

			switch (effect.kind)
			{
			case EffectKind::add_plus_counters:
			case EffectKind::buff_until_eot:
			{
				int best_idx = -1;
				int best_score = -1000000;
				// Prefer buffing own highest-value/evasive creature.
				for (std::size_t i = 0; i < legal.size(); ++i)
				{
					if (legal[i].kind != TargetKind::permanent) continue;
					const Permanent* perm = find_permanent(state, legal[i].id);
					if (perm == nullptr || perm->controller != ai_player) continue;
					const int s = perm_score_for_buff(*perm);
					if (best_idx < 0 || s > best_score)
					{
						best_score = s;
						best_idx = static_cast<int>(i);
					}
				}
				if (best_idx >= 0) return legal[static_cast<std::size_t>(best_idx)];

				// Forced to buff an opponent's creature: pick the lowest-value one.
				for (std::size_t i = 0; i < legal.size(); ++i)
				{
					if (legal[i].kind != TargetKind::permanent) continue;
					const Permanent* perm = find_permanent(state, legal[i].id);
					if (perm == nullptr) continue;
					const int s = -creature_value(state, *perm, catalog);
					if (best_idx < 0 || s > best_score)
					{
						best_score = s;
						best_idx = static_cast<int>(i);
					}
				}
				if (best_idx >= 0) return legal[static_cast<std::size_t>(best_idx)];
				break;
			}
			case EffectKind::deal_damage:
			{
				// Lethal face first.
				for (const Target& t : legal)
				{
					if (t.kind == TargetKind::player && t.id == opp && opp_life <= effect.amount)
					{
						return t;
					}
				}
				// Kill opponent's highest-value threat.
				int best_kill_idx = -1;
				int best_kill_score = -1;
				for (std::size_t i = 0; i < legal.size(); ++i)
				{
					if (legal[i].kind != TargetKind::permanent) continue;
					const Permanent* perm = find_permanent(state, legal[i].id);
					if (perm == nullptr || perm->controller != opp) continue;
					const int remaining_t = effective_toughness(state, *perm, catalog) - perm->damage;
					if (remaining_t <= effect.amount)
					{
						int s = creature_value(state, *perm, catalog) * 5;
						if (is_in_combat_as_attacker_or_blocker(state, perm->instance_id)) s += 20;
						if (s > best_kill_score)
						{
							best_kill_score = s;
							best_kill_idx = static_cast<int>(i);
						}
					}
				}
				if (best_kill_idx >= 0) return legal[static_cast<std::size_t>(best_kill_idx)];

				// Otherwise hit opponent's face if legal.
				for (const Target& t : legal)
				{
					if (t.kind == TargetKind::player && t.id == opp)
					{
						return t;
					}
				}
				// Otherwise hit opponent's highest-value creature.
				int best_idx = -1;
				int best_score = -1000000;
				for (std::size_t i = 0; i < legal.size(); ++i)
				{
					if (legal[i].kind != TargetKind::permanent) continue;
					const Permanent* perm = find_permanent(state, legal[i].id);
					if (perm == nullptr || perm->controller != opp) continue;
					const int s = creature_value(state, *perm, catalog);
					if (best_idx < 0 || s > best_score)
					{
						best_score = s;
						best_idx = static_cast<int>(i);
					}
				}
				if (best_idx >= 0) return legal[static_cast<std::size_t>(best_idx)];

				// Forced to damage own side: prefer own lowest-value creature that survives or lowest value overall.
				for (std::size_t i = 0; i < legal.size(); ++i)
				{
					if (legal[i].kind != TargetKind::permanent) continue;
					const Permanent* perm = find_permanent(state, legal[i].id);
					if (perm == nullptr) continue;
					const int remaining_t = effective_toughness(state, *perm, catalog) - perm->damage;
					const int s = (remaining_t > effect.amount ? 100 : 0) - creature_value(state, *perm, catalog);
					if (best_idx < 0 || s > best_score)
					{
						best_score = s;
						best_idx = static_cast<int>(i);
					}
				}
				if (best_idx >= 0) return legal[static_cast<std::size_t>(best_idx)];
				break;
			}
			case EffectKind::destroy_creature:
			case EffectKind::exile_creature:
			{
				int best_idx = -1;
				int best_score = -1000000;
				// Prefer opponent's highest-value creature.
				for (std::size_t i = 0; i < legal.size(); ++i)
				{
					if (legal[i].kind != TargetKind::permanent) continue;
					const Permanent* perm = find_permanent(state, legal[i].id);
					if (perm == nullptr || perm->controller != opp) continue;
					int s = creature_value(state, *perm, catalog);
					if (effect.kind == EffectKind::exile_creature)
					{
						const CardDef* pdef = catalog.find(perm->card_id);
						if (pdef != nullptr)
						{
							for (const TriggerDef& trig : pdef->triggers)
							{
								if (trig.event == TriggerEvent::when_dies) s += 8;
							}
						}
					}
					if (best_idx < 0 || s > best_score)
					{
						best_score = s;
						best_idx = static_cast<int>(i);
					}
				}
				if (best_idx >= 0) return legal[static_cast<std::size_t>(best_idx)];

				// Forced to destroy/exile own creature: pick lowest-value own creature.
				for (std::size_t i = 0; i < legal.size(); ++i)
				{
					if (legal[i].kind != TargetKind::permanent) continue;
					const Permanent* perm = find_permanent(state, legal[i].id);
					if (perm == nullptr) continue;
					const int s = -creature_value(state, *perm, catalog);
					if (best_idx < 0 || s > best_score)
					{
						best_score = s;
						best_idx = static_cast<int>(i);
					}
				}
				if (best_idx >= 0) return legal[static_cast<std::size_t>(best_idx)];
				break;
			}
			case EffectKind::counter_spell:
			{
				for (std::size_t i = legal.size(); i > 0; --i)
				{
					const Target& t = legal[i - 1];
					if (t.kind != TargetKind::stack_item) continue;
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
					if (legal[i].kind != TargetKind::permanent) continue;
					const Permanent* perm = find_permanent(state, legal[i].id);
					if (perm == nullptr || perm->controller != opp) continue;
					const int s = (perm->tapped ? 0 : 100) + creature_value(state, *perm, catalog);
					if (best_idx < 0 || s > best_score)
					{
						best_score = s;
						best_idx = static_cast<int>(i);
					}
				}
				if (best_idx >= 0) return legal[static_cast<std::size_t>(best_idx)];

				// Forced to tap own creature: prefer already tapped, then lowest value.
				for (std::size_t i = 0; i < legal.size(); ++i)
				{
					if (legal[i].kind != TargetKind::permanent) continue;
					const Permanent* perm = find_permanent(state, legal[i].id);
					if (perm == nullptr) continue;
					const int s = (perm->tapped ? 100 : 0) - creature_value(state, *perm, catalog);
					if (best_idx < 0 || s > best_score)
					{
						best_score = s;
						best_idx = static_cast<int>(i);
					}
				}
				if (best_idx >= 0) return legal[static_cast<std::size_t>(best_idx)];
				break;
			}
			case EffectKind::none:
			case EffectKind::draw_cards:
			case EffectKind::gain_life:
			case EffectKind::create_tokens:
				break;
			}

			return legal.front();
		}
	}

	AiDecision choose_ai_action(
		const MatchState& state,
		const CardCatalog& catalog,
		int ai_player)
	{
		AiDecision decision;
		if (match_over(state) || ai_player < 0 || ai_player > 1)
		{
			decision.summary = "AI waits";
			return decision;
		}

		const PlayerState& current = state.players[static_cast<std::size_t>(ai_player)];

		if (state.phase == Phase::mulligan)
		{
			if (!current.mulligan_kept)
			{
				const int lands = count_lands_in_hand(current, catalog);
				const bool good_hand =
					(lands >= 2 && lands <= 5) ||
					(current.mulligans_taken >= 2 && lands >= 1) ||
					current.mulligans_taken >= 3;
				if (good_hand)
				{
					decision.kind = AiActionKind::keep;
					decision.summary = "AI keeps hand";
				}
				else
				{
					decision.kind = AiActionKind::mulligan;
					decision.summary = "AI mulligans";
				}
				return decision;
			}
			if (current.bottom_cards_needed > 0)
			{
				decision.kind = AiActionKind::bottom_card;
				decision.hand_index = choose_discard_or_bottom_index(state, catalog, ai_player, 3);
				decision.summary = "AI bottoms a card";
				return decision;
			}
			decision.summary = "AI waits";
			return decision;
		}

		if (needs_trigger_target(state))
		{
			const PendingTrigger& trig = state.pending_triggers.front();
			if (trig.controller == ai_player)
			{
				decision.kind = AiActionKind::choose_trigger_target;
				decision.target = choose_best_trigger_target(state, catalog, ai_player, trig);
				decision.summary = "AI picks trigger target";
				return decision;
			}
			decision.summary = "AI waits";
			return decision;
		}

		if (needs_attacker_declaration(state) && state.active_player == ai_player)
		{
			decision.kind = AiActionKind::declare_attackers;
			decision.attackers = choose_attackers(state, catalog, ai_player);
			decision.summary = decision.attackers.empty()
				? "AI declares no attackers"
				: "AI attacks with " + std::to_string(decision.attackers.size());
			return decision;
		}

		if (needs_blocker_declaration(state) && (1 - state.active_player) == ai_player)
		{
			decision.kind = AiActionKind::declare_blockers;
			decision.blocks = choose_blockers(state, catalog, ai_player);
			decision.summary = decision.blocks.empty()
				? "AI declares no blockers"
				: "AI assigns " + std::to_string(decision.blocks.size()) + " block(s)";
			return decision;
		}

		if (needs_cleanup_discard(state) && state.active_player == ai_player)
		{
			decision.kind = AiActionKind::discard_card;
			decision.hand_index = choose_discard_or_bottom_index(state, catalog, ai_player, 4);
			decision.summary = "AI discards a card";
			return decision;
		}

		if (state.priority_player != ai_player)
		{
			decision.summary = "AI waits";
			return decision;
		}

		// Play a land first on our own main phase.
		const AiDecision land_play = choose_land_play(state, catalog, ai_player);
		if (land_play.kind == AiActionKind::play_land)
		{
			return land_play;
		}

		// Evaluate castable spells.
		int best_score = -1;
		std::size_t best_index = 0;
		Target best_target;
		std::string best_name;
		for (std::size_t i = 0; i < current.hand.size(); ++i)
		{
			if (!can_cast_card(state, catalog, ai_player, i))
			{
				continue;
			}
			const CardDef* def = catalog.find(current.hand[i]);
			if (def == nullptr)
			{
				continue;
			}
			Target candidate_target;
			int candidate_score = -1;
			if (evaluate_spell_target(state, catalog, ai_player, *def, candidate_target, candidate_score))
			{
				if (candidate_score > best_score)
				{
					best_score = candidate_score;
					best_index = i;
					best_target = candidate_target;
					best_name = def->name;
				}
			}
		}

		if (best_score >= 0)
		{
			decision.kind = AiActionKind::cast_spell;
			decision.hand_index = best_index;
			decision.target = best_target;
			decision.summary = "AI casts " + best_name;
			return decision;
		}

		decision.kind = AiActionKind::pass;
		decision.summary = state.stack.empty() ? "AI passes" : "AI lets stack resolve";
		return decision;
	}

	bool apply_ai_decision(
		MatchState& state,
		const CardCatalog& catalog,
		int ai_player,
		const AiDecision& decision)
	{
		switch (decision.kind)
		{
		case AiActionKind::pass:
			return pass_priority(state, catalog, ai_player);
		case AiActionKind::mulligan:
			return mulligan_hand(state, ai_player);
		case AiActionKind::keep:
			return keep_hand(state, ai_player);
		case AiActionKind::bottom_card:
			return put_hand_card_on_bottom(state, ai_player, decision.hand_index);
		case AiActionKind::play_land:
		{
			const PlayerState& current = state.players[static_cast<std::size_t>(ai_player)];
			if (decision.hand_index >= current.hand.size())
			{
				return false;
			}
			const CardDef* def = catalog.find(current.hand[decision.hand_index]);
			return def != nullptr && play_land(state, ai_player, decision.hand_index, *def);
		}
		case AiActionKind::cast_spell:
			return cast_spell(state, catalog, ai_player, decision.hand_index, decision.target);
		case AiActionKind::declare_attackers:
			return declare_attackers(state, catalog, ai_player, decision.attackers);
		case AiActionKind::declare_blockers:
			return declare_blockers(state, catalog, ai_player, decision.blocks);
		case AiActionKind::discard_card:
			return discard_card(state, catalog, ai_player, decision.hand_index);
		case AiActionKind::choose_trigger_target:
			return choose_trigger_target(state, catalog, ai_player, decision.target);
		}
		return false;
	}

	bool step_ai(
		MatchState& state,
		const CardCatalog& catalog,
		int ai_player,
		std::string* out_summary)
	{
		const AiDecision decision = choose_ai_action(state, catalog, ai_player);
		if (decision.kind == AiActionKind::pass &&
			!match_over(state) &&
			ai_player >= 0 && ai_player <= 1 &&
			state.active_player == ai_player &&
			state.priority_player == ai_player &&
			state.stack.empty() &&
			(state.phase == Phase::main_1 || state.phase == Phase::main_2))
		{
			auto base_creature_value = [&catalog](const Permanent& perm) noexcept
			{
				const CardDef* def = catalog.find(perm.card_id);
				if (def == nullptr)
				{
					return 0;
				}
				int score = effective_power(perm, *def) * 3 + effective_toughness(perm, *def) * 2;
				if (def->keywords.has(Keyword::flying)) score += 4;
				if (def->keywords.has(Keyword::deathtouch)) score += 5;
				if (def->keywords.has(Keyword::first_strike)) score += 3;
				if (def->keywords.has(Keyword::vigilance)) score += 2;
				if (def->keywords.has(Keyword::trample)) score += 3;
				if (def->keywords.has(Keyword::lifelink)) score += 4;
				if (def->keywords.has(Keyword::reach)) score += 2;
				if (def->keywords.has(Keyword::haste)) score += 1;
				return score;
			};

			int best_equip_id = -1;
			int best_target_id = -1;
			int best_gain = 0;
			std::string best_equip_name;
			for (const Permanent& equip : state.battlefield)
			{
				if (equip.controller != ai_player)
				{
					continue;
				}
				const CardDef* edef = catalog.find(equip.card_id);
				if (edef == nullptr || edef->type != CardType::artifact || !edef->is_equipment)
				{
					continue;
				}
				int current_host_val = -1000000;
				if (equip.attached_to != 0)
				{
					const Permanent* host = find_permanent(state, equip.attached_to);
					if (host != nullptr && host->controller == ai_player)
					{
						current_host_val = base_creature_value(*host);
					}
				}
				for (const Permanent& target : state.battlefield)
				{
					if (target.controller != ai_player || target.instance_id == equip.attached_to)
					{
						continue;
					}
					if (!can_activate_equip(state, catalog, ai_player, equip.instance_id, target.instance_id))
					{
						continue;
					}
					const int tval = base_creature_value(target);
					const int gain = (equip.attached_to == 0)
						? (100 + tval)
						: (tval - current_host_val - 2);
					if (gain > best_gain)
					{
						best_gain = gain;
						best_equip_id = equip.instance_id;
						best_target_id = target.instance_id;
						best_equip_name = edef->name;
					}
				}
			}
			if (best_equip_id > 0 && best_target_id > 0)
			{
				if (out_summary != nullptr)
				{
					*out_summary = "AI equips " + best_equip_name;
				}
				return activate_equip(state, catalog, ai_player, best_equip_id, best_target_id);
			}
		}
		if (out_summary != nullptr)
		{
			*out_summary = decision.summary;
		}
		return apply_ai_decision(state, catalog, ai_player, decision);
	}
}
