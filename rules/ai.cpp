#include "rules/ai.h"

#include <algorithm>
#include <array>
#include <set>
#include <stdexcept>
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
			const int eff_p = effective_power(state, perm, catalog);
			int score = eff_p * 3 +
				effective_toughness(state, perm, catalog) * 2;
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
			const int ward = effective_ward_cost(state, perm, catalog);
			if (ward > 0) score += std::min(ward, 4) * 2;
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

		bool creature_kills(
			const MatchState& state,
			const Permanent& source,
			const Permanent& target,
			const CardCatalog& catalog) noexcept
		{
			if (effective_keywords(state, target, catalog).has(Keyword::indestructible))
			{
				return false;
			}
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
				const int dmg = akw.has(Keyword::double_strike) ? p * 2 : p;
				total_power += dmg;
				if (opp_blockers.empty() || (akw.has(Keyword::flying) && !opp_has_anti_air))
				{
					unblocked_power += dmg;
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
				const bool atk_fs = atk_kw.has(Keyword::first_strike) || atk_kw.has(Keyword::double_strike);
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
					if (blk_kw.has(Keyword::cant_block))
					{
						continue;
					}
					if (atk_flying && !blk_kw.has(Keyword::flying) && !blk_kw.has(Keyword::reach))
					{
						continue;
					}
					blocked_by_anything = true;
					const bool blk_fs = blk_kw.has(Keyword::first_strike) || blk_kw.has(Keyword::double_strike);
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
				if (atk_kw.has(Keyword::menace))
				{
					// Menace cannot be single-blocked; handled in multi-block pass.
					continue;
				}
				const bool atk_fs = atk_kw.has(Keyword::first_strike) || atk_kw.has(Keyword::double_strike);

				// Best single clean kill.
				const Permanent* clean_pick = nullptr;
				for (const Permanent* blk : available)
				{
					if (used_blockers.contains(blk->instance_id) || !can_block(state, *blk, *atk, catalog))
					{
						continue;
					}
					const KeywordFlags blk_kw = effective_keywords(state, *blk, catalog);
					const bool blk_fs = blk_kw.has(Keyword::first_strike) || blk_kw.has(Keyword::double_strike);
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
					const bool blk_fs = blk_kw.has(Keyword::first_strike) || blk_kw.has(Keyword::double_strike);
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

			// Pass 2: 2-on-1 multi-block against big threats or menace attackers we haven't blocked yet.
			for (const Permanent* atk : attackers)
			{
				if (blocked_attackers.contains(atk->instance_id))
				{
					continue;
				}
				const int atk_p = effective_power(state, *atk, catalog);
				const int atk_t = effective_toughness(state, *atk, catalog) - atk->damage;
				const KeywordFlags atk_kw = effective_keywords(state, *atk, catalog);
				const bool atk_menace = atk_kw.has(Keyword::menace);
				if (!atk_menace && atk_p < 3 && !atk_kw.has(Keyword::flying) && !atk_kw.has(Keyword::trample))
				{
					continue;
				}
				if ((atk_kw.has(Keyword::first_strike) || atk_kw.has(Keyword::double_strike)) && !atk_menace)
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
					if (p1 <= 0 && !(atk_menace && incoming_damage >= ai_life))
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
						const bool kills_atk = (p1 + p2) >= atk_t && !atk_kw.has(Keyword::indestructible);
						const bool desperate_menace = atk_menace && incoming_damage >= ai_life;
						if ((p2 > 0 && kills_atk) || desperate_menace)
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
					const bool atk_menace = effective_keywords(state, *atk, catalog).has(Keyword::menace);
					if (atk_menace)
					{
						const Permanent* b1 = nullptr;
						const Permanent* b2 = nullptr;
						for (const Permanent* blk : available)
						{
							if (used_blockers.contains(blk->instance_id) || !can_block(state, *blk, *atk, catalog))
							{
								continue;
							}
							if (b1 == nullptr) b1 = blk;
							else { b2 = blk; break; }
						}
						if (b1 != nullptr && b2 != nullptr)
						{
							used_blockers.insert(b1->instance_id);
							used_blockers.insert(b2->instance_id);
							blocked_attackers.insert(atk->instance_id);
							blocks.push_back(BlockAssignment{ b1->instance_id, atk->instance_id });
							blocks.push_back(BlockAssignment{ b2->instance_id, atk->instance_id });
							incoming_damage -= atk_p;
						}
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
			Target& out_secondary_target,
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
			out_secondary_target = {};
			out_score = -1;

			auto can_afford_targets = [&](const Target& t1, const Target& t2 = {}) noexcept
			{
				const ManaCost total = effective_cast_cost(state, catalog, ai_player, def, t1, t2);
				return plan_auto_tap(state, catalog, ai_player, total).has_value();
			};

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
					if (!is_valid_target(state, catalog, ai_player, def, candidate) ||
						!can_afford_targets(candidate))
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

			const std::vector<SpellEffect> eff_list = resolved_effects(def.effect, def.effects);
			const SpellEffect primary_eff = [&def, &eff_list]() noexcept -> SpellEffect
			{
				for (const SpellEffect& e : eff_list)
				{
					if (effect_requires_target(e))
					{
						return e;
					}
				}
				return eff_list.empty() ? def.effect : eff_list.front();
			}();

			switch (primary_eff.kind)
			{
			case EffectKind::none:
				return false;
			case EffectKind::draw_cards:
				if (state.players[static_cast<std::size_t>(ai_player)].hand.size() <= 5 ||
					is_opp_end)
				{
					out_score = 38 + primary_eff.amount * 8;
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
			case EffectKind::scry:
				out_score = is_opp_end ? 36 : 28 + primary_eff.amount * 4;
				return true;
			case EffectKind::mill:
				if (state.players[static_cast<std::size_t>(opp)].library.size() > 0)
				{
					out_score = 26 + primary_eff.amount * 5;
					if (state.players[static_cast<std::size_t>(opp)].library.size() <= static_cast<std::size_t>(primary_eff.amount))
					{
						out_score = 88;
					}
					return true;
				}
				return false;
			case EffectKind::discard_opponent:
				if (!state.players[static_cast<std::size_t>(opp)].hand.empty())
				{
					out_score = 42 + primary_eff.amount * 10;
					return true;
				}
				return false;
			case EffectKind::deal_damage_all:
			{
				int ai_losses = 0;
				int opp_losses = 0;
				int ai_dmg_val = 0;
				int opp_dmg_val = 0;
				for (const Permanent& perm : state.battlefield)
				{
					const CardDef* pdef = catalog.find(perm.card_id);
					if (pdef == nullptr || pdef->type != CardType::creature)
					{
						continue;
					}
					const bool ind = effective_keywords(state, perm, catalog).has(Keyword::indestructible);
					const int rem_t = effective_toughness(state, perm, catalog) - perm.damage;
					if (!ind && rem_t <= primary_eff.amount)
					{
						const int v = creature_value(state, perm, catalog);
						if (perm.controller == ai_player) { ai_losses += v; ai_dmg_val += 8; }
						else { opp_losses += v; opp_dmg_val += 8; }
					}
				}
				if (primary_eff.target == EffectTarget::any && opp_life <= primary_eff.amount && ai_life > primary_eff.amount)
				{
					out_score = 1000;
					return true;
				}
				if (primary_eff.target == EffectTarget::any && ai_life <= primary_eff.amount)
				{
					return false;
				}
				if (opp_losses + opp_dmg_val > ai_losses + ai_dmg_val + 4)
				{
					out_score = 62 + (opp_losses - ai_losses) * 3;
					return true;
				}
				return false;
			}
			case EffectKind::destroy_all_creatures:
			{
				int ai_losses = 0;
				int opp_losses = 0;
				for (const Permanent& perm : state.battlefield)
				{
					const CardDef* pdef = catalog.find(perm.card_id);
					if (pdef == nullptr || pdef->type != CardType::creature)
					{
						continue;
					}
					if (effective_keywords(state, perm, catalog).has(Keyword::indestructible))
					{
						continue;
					}
					const int v = creature_value(state, perm, catalog) + 6;
					if (perm.controller == ai_player) ai_losses += v;
					else opp_losses += v;
				}
				if (opp_losses > ai_losses + 6)
				{
					out_score = 70 + (opp_losses - ai_losses) * 3;
					return true;
				}
				return false;
			}
			case EffectKind::bounce_creature:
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
					if (!is_valid_effect_target(state, catalog, ai_player, primary_eff, candidate) ||
						!can_afford_targets(candidate))
					{
						continue;
					}
					int val = creature_value(state, perm, catalog);
					if (perm.is_token) val += 10;
					if (is_in_combat_as_attacker_or_blocker(state, perm.instance_id)) val += 8;
					if (val > best_val)
					{
						best_val = val;
						best_id = perm.instance_id;
					}
				}
				if (best_id >= 0)
				{
					out_target = Target{ TargetKind::permanent, best_id };
					out_score = 52 + best_val * 3;
					return true;
				}
				return false;
			}
			case EffectKind::destroy_support:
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
					if (!is_valid_effect_target(state, catalog, ai_player, primary_eff, candidate) ||
						!can_afford_targets(candidate))
					{
						continue;
					}
					if (effective_keywords(state, perm, catalog).has(Keyword::indestructible))
					{
						continue;
					}
					const CardDef* sdef = catalog.find(perm.card_id);
					int val = sdef != nullptr ? (14 + sdef->cost.total() * 5 + static_cast<int>(sdef->static_buffs.size()) * 10) : 10;
					if (val > best_val)
					{
						best_val = val;
						best_id = perm.instance_id;
					}
				}
				if (best_id >= 0)
				{
					out_target = Target{ TargetKind::permanent, best_id };
					out_score = 56 + best_val;
					return true;
				}
				return false;
			}
			case EffectKind::reanimate_creature:
			case EffectKind::return_from_graveyard:
			{
				const auto legal = legal_targets_for_effect(state, catalog, ai_player, primary_eff);
				const auto& gy = state.players[static_cast<std::size_t>(ai_player)].graveyard;
				int best_gy_idx = -1;
				int best_val = -1;
				for (const Target& t : legal)
				{
					if (t.kind != TargetKind::graveyard_card || t.id < 0 ||
						static_cast<std::size_t>(t.id) >= gy.size())
					{
						continue;
					}
					const CardDef* gdef = catalog.find(gy[static_cast<std::size_t>(t.id)]);
					if (gdef == nullptr)
					{
						continue;
					}
					int val = gdef->cost.total() * 6;
					if (gdef->type == CardType::creature)
					{
						val += gdef->power * 3 + gdef->toughness * 2 + 12;
					}
					else if (gdef->type == CardType::land)
					{
						val = 2;
					}
					if (val > best_val)
					{
						best_val = val;
						best_gy_idx = t.id;
					}
				}
				if (best_gy_idx >= 0)
				{
					out_target = Target{ TargetKind::graveyard_card, best_gy_idx };
					out_score = (primary_eff.kind == EffectKind::reanimate_creature ? 64 : 48) + best_val;
					return true;
				}
				return false;
			}
			case EffectKind::add_mana:
				return false;
			case EffectKind::drain_life:
				if (primary_eff.amount > 0)
				{
					if (opp_life <= primary_eff.amount)
					{
						out_score = 1000;
						return true;
					}
					out_score = 44 + primary_eff.amount * 8 + (ai_life <= 10 ? 18 : 0);
					return true;
				}
				return false;
			case EffectKind::opponent_sacrifices:
			{
				int opp_creatures = 0;
				int best_opp_val = 0;
				int worst_opp_val = 1000000;
				for (const Permanent& perm : state.battlefield)
				{
					if (perm.controller != opp)
					{
						continue;
					}
					const CardDef* pdef = catalog.find(perm.card_id);
					if (pdef != nullptr && pdef->type == CardType::creature)
					{
						++opp_creatures;
						const int v = creature_value(state, perm, catalog);
						best_opp_val = std::max(best_opp_val, v);
						worst_opp_val = std::min(worst_opp_val, v);
					}
				}
				if (opp_creatures <= 0)
				{
					return false;
				}
				const int expected = (opp_creatures <= std::max(1, primary_eff.amount))
					? best_opp_val
					: worst_opp_val;
				out_score = 54 + expected * 3;
				return true;
			}
			case EffectKind::fetch_basic_land:
			{
				const auto& lib = state.players[static_cast<std::size_t>(ai_player)].library;
				bool has_basic = false;
				for (const std::string& cid : lib)
				{
					const CardDef* ldef = catalog.find(cid);
					if (ldef != nullptr && ldef->type == CardType::land &&
						!ldef->enters_tapped && card_mana_colors(*ldef).size() == 1)
					{
						has_basic = true;
						break;
					}
				}
				if (!has_basic)
				{
					return false;
				}
				const int total_lands = count_total_lands(state, catalog, ai_player);
				out_score = (total_lands <= 4) ? 58 : 34;
				return true;
			}
			case EffectKind::fight:
			{
				if (spell_requires_secondary_target(def))
				{
					int best_fight_score = -1;
					Target best_t1;
					Target best_t2;
					const std::vector<Target> primaries =
						legal_targets_for_card(state, catalog, ai_player, def);
					for (const Target& t1 : primaries)
					{
						const Permanent* mine = find_permanent(state, t1.id);
						if (mine == nullptr) continue;
						const std::vector<Target> secondaries =
							legal_secondary_targets_for_card(state, catalog, ai_player, def, t1);
						for (const Target& t2 : secondaries)
						{
							if (!can_afford_targets(t1, t2)) continue;
							const Permanent* theirs = find_permanent(state, t2.id);
							if (theirs == nullptr) continue;
							const bool i_kill = creature_kills(state, *mine, *theirs, catalog);
							const bool they_kill = creature_kills(state, *theirs, *mine, catalog);
							if (!i_kill) continue;
							const int my_val = creature_value(state, *mine, catalog);
							const int their_val = creature_value(state, *theirs, catalog);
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
						out_score = best_fight_score;
						return true;
					}
					return false;
				}
				// 1-target fight (activated ability / synthetic card)
				int best_id = -1;
				int best_val = -1;
				for (const Permanent& perm : state.battlefield)
				{
					if (perm.controller != opp) continue;
					const Target candidate{ TargetKind::permanent, perm.instance_id };
					if (!is_valid_effect_target(state, catalog, ai_player, primary_eff, candidate) ||
						!can_afford_targets(candidate))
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
					out_score = 48 + best_val * 2;
					return true;
				}
				return false;
			}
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
					if (!is_valid_effect_target(state, catalog, ai_player, def.effect, candidate) ||
						!can_afford_targets(candidate))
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
					if (!is_valid_effect_target(state, catalog, ai_player, def.effect, candidate) ||
						!can_afford_targets(candidate))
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
					if (!is_valid_effect_target(state, catalog, ai_player, def.effect, candidate) ||
						!can_afford_targets(candidate))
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
			case EffectKind::deal_damage_all:
			case EffectKind::destroy_all_creatures:
			case EffectKind::scry:
			case EffectKind::mill:
			case EffectKind::discard_opponent:
			case EffectKind::add_mana:
				break;
			case EffectKind::bounce_creature:
			case EffectKind::destroy_support:
			case EffectKind::reanimate_creature:
			case EffectKind::return_from_graveyard:
			case EffectKind::opponent_sacrifices:
			case EffectKind::drain_life:
			case EffectKind::fetch_basic_land:
				break;
			case EffectKind::fight:
			{
				const Permanent* src = find_permanent(state, trigger.source_permanent_id);
				int best_idx = -1;
				int best_score = -1000000;
				for (std::size_t i = 0; i < legal.size(); ++i)
				{
					if (legal[i].kind != TargetKind::permanent) continue;
					const Permanent* perm = find_permanent(state, legal[i].id);
					if (perm == nullptr || perm->controller != opp) continue;
					int s = creature_value(state, *perm, catalog);
					if (src != nullptr && creature_kills(state, *src, *perm, catalog))
					{
						s += 50;
						if (!creature_kills(state, *perm, *src, catalog))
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
				if (best_idx >= 0) return legal[static_cast<std::size_t>(best_idx)];
				break;
			}
			}

			return legal.front();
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

		bool evaluate_card_candidate(
			const MatchState& state,
			const CardCatalog& catalog,
			int ai_player,
			const CardDef& def,
			std::size_t zone_index,
			bool is_flashback,
			AiDifficulty difficulty,
			int base_board_score,
			CastOptions& out_opts,
			int& out_score)
		{
			const int opp = 1 - ai_player;
			const int opp_life = state.players[static_cast<std::size_t>(opp)].life;
			const PlayerState& me = state.players[static_cast<std::size_t>(ai_player)];
			const ManaCost& base_cost = (is_flashback && def.flashback_cost.has_value())
				? *def.flashback_cost
				: def.cost;

			// Helper to evaluate a single (mode_index, eff_list) candidate.
			auto eval_mode = [&](int mode_idx, const std::vector<SpellEffect>& raw_eff_list,
				CastOptions& mode_opts, int& mode_score) -> bool
			{
				mode_opts = {};
				mode_opts.chosen_mode = mode_idx;
				mode_score = -1;

				// Build a synthetic CardDef representing this mode & cost.
				CardDef synth = def;
				synth.cost = base_cost;
				synth.modal_options.clear();
				synth.additional_cost = {};
				if (!raw_eff_list.empty())
				{
					synth.effect = raw_eff_list.front();
					synth.effects = raw_eff_list;
				}

				if (def.has_x_cost)
				{
					// Pick smart X per effect.
					int best_x_score = -1;
					CastOptions best_x_opts;
					// Check affordability at X=0 first.
					const int max_x_no_target = max_affordable_x(
						state, catalog, ai_player, zone_index, {}, is_flashback);
					const bool needs_tgt = !raw_eff_list.empty() &&
						effect_requires_target(raw_eff_list.front());

					if (raw_eff_list.size() == 1 &&
						(raw_eff_list.front().kind == EffectKind::deal_damage ||
							raw_eff_list.front().kind == EffectKind::drain_life) &&
						raw_eff_list.front().use_x)
					{
						if (raw_eff_list.front().kind == EffectKind::drain_life)
						{
							const int x = std::min(max_x_no_target, std::max(0, opp_life));
							if (x <= 0)
							{
								return false;
							}
							CastOptions trial = mode_opts;
							trial.chosen_x = x;
							int s = (opp_life <= x) ? 1000 : (42 + x * 9 + (me.life <= 10 ? 16 : 0));
							best_x_score = s;
							best_x_opts = trial;
						}
						else
						{
							// Check lethal face first.
							const Target opp_face{ TargetKind::player, opp };
							const int max_x_face = max_affordable_x(
								state, catalog, ai_player, zone_index, opp_face, is_flashback);
							if (max_x_face >= opp_life && opp_life > 0)
							{
								best_x_opts = mode_opts;
								best_x_opts.target = opp_face;
								best_x_opts.chosen_x = opp_life;
								best_x_score = 1000;
							}
							else
							{
								// Try killing the highest-value opponent creature with minimal lethal X.
								for (const Permanent& perm : state.battlefield)
								{
									if (perm.controller != opp) continue;
									const Target cand{ TargetKind::permanent, perm.instance_id };
									if (!is_valid_effect_target(state, catalog, ai_player, raw_eff_list.front(), cand))
									{
										continue;
									}
									const int max_x_t = max_affordable_x(
										state, catalog, ai_player, zone_index, cand, is_flashback);
									const int rem_t = effective_toughness(state, perm, catalog) - perm.damage;
									if (rem_t > 0 && max_x_t >= rem_t)
									{
										int s = 55 + creature_value(state, perm, catalog) * 5;
										if (is_in_combat_as_attacker_or_blocker(state, perm.instance_id)) s += 20;
										if (s > best_x_score)
										{
											best_x_score = s;
											best_x_opts = mode_opts;
											best_x_opts.target = cand;
											best_x_opts.chosen_x = rem_t;
										}
									}
								}
								// Or burn face when X is decent on opp end step / late game.
								if (best_x_score < 0 && max_x_face >= 2 &&
									((state.active_player == opp && state.phase == Phase::end) ||
										(state.active_player == ai_player && state.phase == Phase::main_2 && opp_life <= 8)))
								{
									best_x_opts = mode_opts;
									best_x_opts.target = opp_face;
									best_x_opts.chosen_x = max_x_face;
									best_x_score = 22 + max_x_face * 5;
								}
							}
						}
					}
					else
					{
						int chosen_x = max_x_no_target;
						if (!raw_eff_list.empty() && raw_eff_list.front().use_x)
						{
							const EffectKind ek = raw_eff_list.front().kind;
							if (ek == EffectKind::draw_cards)
							{
								const int safe_max = std::max(0, static_cast<int>(me.library.size()) - 2);
								chosen_x = std::min(chosen_x, safe_max);
							}
							if (chosen_x <= 0)
							{
								return false;
							}
							synth.effect.amount = chosen_x;
							if (synth.effect.kind == EffectKind::buff_until_eot)
							{
								if (synth.effect.power_delta == 0 && synth.effect.toughness_delta == 0)
								{
									synth.effect.power_delta = chosen_x;
									synth.effect.toughness_delta = chosen_x;
								}
								else
								{
									synth.effect.power_delta *= chosen_x;
									synth.effect.toughness_delta *= chosen_x;
								}
							}
							synth.effects = { synth.effect };
						}
						if (needs_tgt)
						{
							Target cand_t;
							Target cand_t2;
							int s = -1;
							if (evaluate_spell_target(state, catalog, ai_player, synth, cand_t, cand_t2, s))
							{
								const int max_x_t = max_affordable_x(
									state, catalog, ai_player, zone_index, cand_t, is_flashback);
								int x = std::min(chosen_x, max_x_t);
								if (x > 0)
								{
									best_x_score = s + x * 3;
									best_x_opts = mode_opts;
									best_x_opts.target = cand_t;
									best_x_opts.secondary_target = cand_t2;
									best_x_opts.chosen_x = x;
								}
							}
						}
						else
						{
							Target cand_t;
							Target cand_t2;
							int s = -1;
							if (evaluate_spell_target(state, catalog, ai_player, synth, cand_t, cand_t2, s))
							{
								best_x_score = s + chosen_x * 3;
								best_x_opts = mode_opts;
								best_x_opts.chosen_x = chosen_x;
							}
						}
					}

					if (best_x_score < 0)
					{
						return false;
					}
					mode_opts = best_x_opts;
					mode_score = best_x_score;
				}
				else
				{
					Target cand_t;
					Target cand_t2;
					int s = -1;
					if (!evaluate_spell_target(state, catalog, ai_player, synth, cand_t, cand_t2, s))
					{
						return false;
					}
					mode_opts.target = cand_t;
					mode_opts.secondary_target = cand_t2;
					mode_score = s;
				}

				if (def.type == CardType::enchantment && is_saga(def))
				{
					mode_score += static_cast<int>(def.saga_chapters.size()) * 10;
				}

				if (is_flashback)
				{
					// Small bonus for using graveyard card advantage.
					mode_score += 8;
				}

				// Choose additional cost sacrifice/discard.
				if (!choose_additional_cost_options(
					state, catalog, ai_player, def, zone_index, is_flashback, mode_score,
					mode_opts.additional_cost_perm_id, mode_opts.additional_cost_hand_index))
				{
					return false;
				}

				// Lookahead scoring on veteran / master.
				if (difficulty != AiDifficulty::rookie &&
					def.type != CardType::instant &&
					!def.keywords.has(Keyword::flash))
				{
					MatchState sim = state;
					const bool ok = is_flashback
						? cast_flashback(sim, catalog, ai_player, zone_index, mode_opts)
						: cast_spell(sim, catalog, ai_player, zone_index, mode_opts);
					if (!ok)
					{
						return false;
					}
					int guard = 0;
					while (!match_over(sim) && !sim.stack.empty() && guard < 12)
					{
						if (needs_scry_choice(sim) || needs_forced_discard(sim) ||
							needs_forced_sacrifice(sim) || needs_land_fetch(sim) ||
							needs_trigger_target(sim))
						{
							break;
						}
						if (!pass_priority(sim, catalog, sim.priority_player))
						{
							break;
						}
						++guard;
					}
					const int delta = evaluate_board(sim, catalog, ai_player) - base_board_score;
					if (difficulty == AiDifficulty::master && delta < -6 && mode_score < 200)
					{
						return false;
					}
					mode_score += delta / 2;
				}
				return true;
			};

			// On master difficulty, hold non-lethal instant burn back during own Main 1.
			if (difficulty == AiDifficulty::master &&
				def.type == CardType::instant &&
				def.modal_options.empty() &&
				!def.has_x_cost &&
				def.effect.kind == EffectKind::deal_damage &&
				state.active_player == ai_player &&
				state.phase == Phase::main_1)
			{
				if (opp_life > def.effect.amount)
				{
					return false;
				}
			}

			out_score = -1;
			if (!def.modal_options.empty())
			{
				for (std::size_t m = 0; m < def.modal_options.size(); ++m)
				{
					const ModalOption& mo = def.modal_options[m];
					const std::vector<SpellEffect> eff_list = resolved_effects(mo.effect, mo.effects);
					CastOptions m_opts;
					int m_score = -1;
					if (eval_mode(static_cast<int>(m), eff_list, m_opts, m_score) && m_score > out_score)
					{
						out_score = m_score;
						out_opts = m_opts;
					}
				}
				return out_score >= 0;
			}

			const std::vector<SpellEffect> eff_list = resolved_effects(def.effect, def.effects);
			return eval_mode(-1, eff_list, out_opts, out_score);
		}

		bool choose_activated_ability(
			const MatchState& state,
			const CardCatalog& catalog,
			int ai_player,
			AiDifficulty difficulty,
			AiDecision& out_decision)
		{
			const int base_eval = evaluate_board(state, catalog, ai_player);
			int best_score = (difficulty == AiDifficulty::rookie) ? 0 : 1;
			bool found = false;

			for (const Permanent& perm : state.battlefield)
			{
				if (perm.controller != ai_player)
				{
					continue;
				}
				const CardDef* def = catalog.find(perm.card_id);
				if (def == nullptr)
				{
					continue;
				}
				for (std::size_t ab_idx = 0; ab_idx < def->activated_abilities.size(); ++ab_idx)
				{
					const ActivatedAbilityDef& ab = def->activated_abilities[ab_idx];
					if (is_pure_mana_ability(ab))
					{
						continue;
					}
					if (!can_activate_ability(state, catalog, ai_player, perm.instance_id, ab_idx))
					{
						continue;
					}
					const std::vector<SpellEffect> eff_list = resolved_effects(ab.effect, ab.effects);
					if (eff_list.empty())
					{
						continue;
					}
					// Avoid sacrificing a valuable creature just for a minor effect unless lethal or draw/removal.
					if (ab.sacrifice_self && def->type == CardType::creature &&
						creature_value(state, perm, catalog) > 10 &&
						eff_list.front().kind != EffectKind::destroy_creature &&
						eff_list.front().kind != EffectKind::exile_creature &&
						eff_list.front().kind != EffectKind::draw_cards)
					{
						continue;
					}
					// Synthesize a temporary card def for target evaluation.
					CardDef synth;
					synth.name = def->name;
					synth.type = CardType::instant;
					synth.cost = ab.mana_cost;
					synth.effect = eff_list.front();
					synth.effects = eff_list;
					Target cand_target;
					Target cand_secondary_target;
					int cand_score = -1;
					if (!evaluate_spell_target(state, catalog, ai_player, synth, cand_target, cand_secondary_target, cand_score))
					{
						continue;
					}
					// Avoid activating sorcery-only self-tap creatures before attacking if we'd miss combat damage.
					if (ab.tap && def->type == CardType::creature &&
						state.active_player == ai_player && state.phase == Phase::main_1 &&
						effective_power(state, perm, catalog) >= 3 && cand_score < 80)
					{
						continue;
					}
					int final_score = cand_score;
					if (difficulty != AiDifficulty::rookie)
					{
						MatchState sim = state;
						if (activate_ability(sim, catalog, ai_player, perm.instance_id, ab_idx, cand_target))
						{
							int guard = 0;
							while (!match_over(sim) && !sim.stack.empty() && guard < 12)
							{
								if (!pass_priority(sim, catalog, sim.priority_player)) break;
								++guard;
							}
							const int delta = evaluate_board(sim, catalog, ai_player) - base_eval;
							if (delta <= -3 && cand_score < 200)
							{
								continue;
							}
							final_score = cand_score + delta;
						}
					}
					if (!found || final_score > best_score)
					{
						found = true;
						best_score = final_score;
						out_decision = {};
						out_decision.kind = AiActionKind::activate_ability;
						out_decision.perm_id = perm.instance_id;
						out_decision.ability_index = ab_idx;
						out_decision.target = cand_target;
						out_decision.summary = "AI activates " + def->name;
					}
				}
			}
			return found;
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

		for (const Permanent& perm : state.battlefield)
		{
			const CardDef* def = catalog.find(perm.card_id);
			if (def == nullptr)
			{
				continue;
			}
			int val = 0;
			if (def->type == CardType::creature)
			{
				val = creature_value(state, perm, catalog);
			}
			else if (def->type == CardType::land)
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

	AiDecision choose_ai_action(
		const MatchState& state,
		const CardCatalog& catalog,
		int ai_player,
		AiDifficulty difficulty)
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

		if (needs_scry_choice(state))
		{
			if (state.pending_scry->player == ai_player)
			{
				decision.kind = AiActionKind::scry_choice;
				decision.scry_put_on_bottom = choose_scry_put_on_bottom(
					state, catalog, ai_player, state.pending_scry->cards.front());
				decision.summary = decision.scry_put_on_bottom
					? "AI scries to bottom"
					: "AI keeps card on top";
				return decision;
			}
			decision.summary = "AI waits";
			return decision;
		}

		if (needs_forced_discard(state))
		{
			if (state.pending_discard->player == ai_player)
			{
				decision.kind = AiActionKind::forced_discard;
				decision.hand_index = choose_discard_or_bottom_index(state, catalog, ai_player, 4);
				decision.summary = "AI discards a card";
				return decision;
			}
			decision.summary = "AI waits";
			return decision;
		}

		if (needs_forced_sacrifice(state))
		{
			if (state.pending_sacrifice->player == ai_player)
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
					const int val = creature_value(state, perm, catalog);
					if (best_id < 0 || val < lowest_val || (val == lowest_val && perm.instance_id < best_id))
					{
						lowest_val = val;
						best_id = perm.instance_id;
					}
				}
				if (best_id > 0)
				{
					decision.kind = AiActionKind::forced_sacrifice;
					decision.perm_id = best_id;
					decision.summary = "AI sacrifices a creature";
					return decision;
				}
			}
			decision.summary = "AI waits";
			return decision;
		}

		if (needs_land_fetch(state))
		{
			if (state.pending_land_fetch->player == ai_player)
			{
				std::array<int, mana_color_count> owned{};
				std::array<int, mana_color_count> demand{};
				for (const Permanent& perm : state.battlefield)
				{
					if (perm.controller != ai_player) continue;
					const CardDef* pdef = catalog.find(perm.card_id);
					if (pdef != nullptr && pdef->type == CardType::land)
					{
						for (const ManaColor mc : card_mana_colors(*pdef))
						{
							++owned[color_index(mc)];
						}
					}
				}
				for (const std::string& cid : current.hand)
				{
					const CardDef* cdef = catalog.find(cid);
					if (cdef == nullptr || cdef->type == CardType::land) continue;
					for (std::size_t c = 0; c < mana_color_count; ++c)
					{
						demand[c] += cdef->cost.colored[c];
					}
				}
				ManaColor best_color = state.pending_land_fetch->available_colors.front();
				int best_need = -1000000;
				for (const ManaColor mc : state.pending_land_fetch->available_colors)
				{
					const std::size_t c = color_index(mc);
					const int need = demand[c] - owned[c];
					if (need > best_need)
					{
						best_need = need;
						best_color = mc;
					}
				}
				decision.kind = AiActionKind::land_fetch;
				decision.land_fetch_color = best_color;
				decision.summary = "AI fetches basic land";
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

		// Evaluate castable spells from hand and flashback from graveyard
		// (with 1-ply lookahead scoring on veteran/master).
		const int base_board_score =
			(difficulty == AiDifficulty::rookie) ? 0 : evaluate_board(state, catalog, ai_player);
		int best_score = -1;
		bool best_is_flashback = false;
		std::size_t best_index = 0;
		CastOptions best_opts;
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
			CastOptions cand_opts;
			int cand_score = -1;
			if (evaluate_card_candidate(
				state, catalog, ai_player, *def, i, false, difficulty, base_board_score,
				cand_opts, cand_score) && cand_score > best_score)
			{
				best_score = cand_score;
				best_is_flashback = false;
				best_index = i;
				best_opts = cand_opts;
				best_name = def->name;
			}
		}

		for (std::size_t i = 0; i < current.graveyard.size(); ++i)
		{
			if (!can_cast_flashback(state, catalog, ai_player, i))
			{
				continue;
			}
			const CardDef* def = catalog.find(current.graveyard[i]);
			if (def == nullptr)
			{
				continue;
			}
			CastOptions cand_opts;
			int cand_score = -1;
			if (evaluate_card_candidate(
				state, catalog, ai_player, *def, i, true, difficulty, base_board_score,
				cand_opts, cand_score) && cand_score > best_score)
			{
				best_score = cand_score;
				best_is_flashback = true;
				best_index = i;
				best_opts = cand_opts;
				best_name = def->name;
			}
		}

		if (best_score >= 0)
		{
			decision.kind = best_is_flashback ? AiActionKind::cast_flashback : AiActionKind::cast_spell;
			if (best_is_flashback)
			{
				decision.graveyard_index = best_index;
			}
			else
			{
				decision.hand_index = best_index;
			}
			decision.target = best_opts.target;
			decision.secondary_target = best_opts.secondary_target;
			decision.chosen_x = best_opts.chosen_x;
			decision.chosen_mode = best_opts.chosen_mode;
			decision.additional_cost_perm_id = best_opts.additional_cost_perm_id;
			decision.additional_cost_hand_index = best_opts.additional_cost_hand_index;
			decision.summary = (best_is_flashback ? "AI flashbacks " : "AI casts ") + best_name;
			return decision;
		}

		// Try usable non-mana activated abilities.
		AiDecision ab_decision;
		if (choose_activated_ability(state, catalog, ai_player, difficulty, ab_decision))
		{
			return ab_decision;
		}

		// Consider cycling when flooded, on opponent's end step, or desperate for answers.
		{
			const int total_lands = count_total_lands(state, catalog, ai_player);
			const int ai_life = current.life;
			const bool opp_end = (state.active_player != ai_player && state.phase == Phase::end);
			const bool desperate = (ai_life <= 8 && current.library.size() > 2);
			const bool flooded = (total_lands >= 6 && current.library.size() > 2);
			if (opp_end || desperate || flooded)
			{
				for (std::size_t i = 0; i < current.hand.size(); ++i)
				{
					if (!can_cycle_card(state, catalog, ai_player, i))
					{
						continue;
					}
					const CardDef* cdef = catalog.find(current.hand[i]);
					if (cdef == nullptr || current.library.size() <= 2)
					{
						continue;
					}
					decision.kind = AiActionKind::cycle_card;
					decision.hand_index = i;
					decision.summary = "AI cycles " + cdef->name;
					return decision;
				}
			}
		}

		// On veteran/master, tap an available mana dork/rock if doing so unlocks a castable card.
		if (difficulty != AiDifficulty::rookie &&
			state.active_player == ai_player &&
			state.stack.empty() &&
			(state.phase == Phase::main_1 || state.phase == Phase::main_2))
		{
			for (const Permanent& perm : state.battlefield)
			{
				if (perm.controller != ai_player) continue;
				const CardDef* pdef = catalog.find(perm.card_id);
				if (pdef == nullptr) continue;
				for (std::size_t ab_idx = 0; ab_idx < pdef->activated_abilities.size(); ++ab_idx)
				{
					const ActivatedAbilityDef& ab = pdef->activated_abilities[ab_idx];
					if (!is_pure_mana_ability(ab) ||
						!can_activate_ability(state, catalog, ai_player, perm.instance_id, ab_idx))
					{
						continue;
					}
					MatchState sim = state;
					if (!activate_ability(sim, catalog, ai_player, perm.instance_id, ab_idx))
					{
						continue;
					}
					bool unlocks_spell = false;
					for (std::size_t hi = 0; hi < current.hand.size(); ++hi)
					{
						if (!can_cast_card(state, catalog, ai_player, hi) &&
							can_cast_card(sim, catalog, ai_player, hi))
						{
							unlocks_spell = true;
							break;
						}
					}
					if (unlocks_spell)
					{
						decision.kind = AiActionKind::activate_ability;
						decision.perm_id = perm.instance_id;
						decision.ability_index = ab_idx;
						decision.summary = "AI taps " + pdef->name + " for mana";
						return decision;
					}
				}
			}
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
		{
			CastOptions opts;
			opts.target = decision.target;
			opts.secondary_target = decision.secondary_target;
			opts.chosen_x = decision.chosen_x;
			opts.chosen_mode = decision.chosen_mode;
			opts.additional_cost_perm_id = decision.additional_cost_perm_id;
			opts.additional_cost_hand_index = decision.additional_cost_hand_index;
			return cast_spell(state, catalog, ai_player, decision.hand_index, opts);
		}
		case AiActionKind::cycle_card:
			return cycle_card(state, catalog, ai_player, decision.hand_index);
		case AiActionKind::cast_flashback:
		{
			CastOptions opts;
			opts.target = decision.target;
			opts.secondary_target = decision.secondary_target;
			opts.chosen_x = decision.chosen_x;
			opts.chosen_mode = decision.chosen_mode;
			opts.additional_cost_perm_id = decision.additional_cost_perm_id;
			opts.additional_cost_hand_index = decision.additional_cost_hand_index;
			return cast_flashback(state, catalog, ai_player, decision.graveyard_index, opts);
		}
		case AiActionKind::declare_attackers:
			return declare_attackers(state, catalog, ai_player, decision.attackers);
		case AiActionKind::declare_blockers:
			return declare_blockers(state, catalog, ai_player, decision.blocks);
		case AiActionKind::discard_card:
			return discard_card(state, catalog, ai_player, decision.hand_index);
		case AiActionKind::choose_trigger_target:
			return choose_trigger_target(state, catalog, ai_player, decision.target);
		case AiActionKind::activate_ability:
			return activate_ability(state, catalog, ai_player, decision.perm_id, decision.ability_index, decision.target);
		case AiActionKind::scry_choice:
			return resolve_scry_choice(state, catalog, ai_player, decision.scry_put_on_bottom);
		case AiActionKind::forced_discard:
			return resolve_forced_discard(state, catalog, ai_player, decision.hand_index);
		case AiActionKind::forced_sacrifice:
			return resolve_forced_sacrifice(state, catalog, ai_player, decision.perm_id);
		case AiActionKind::land_fetch:
			return resolve_land_fetch(state, catalog, ai_player, decision.land_fetch_color);
		}
		return false;
	}

	bool step_ai(
		MatchState& state,
		const CardCatalog& catalog,
		int ai_player,
		std::string* out_summary,
		AiDifficulty difficulty)
	{
		const AiDecision decision = choose_ai_action(state, catalog, ai_player, difficulty);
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
