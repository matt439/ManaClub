#include "rules/internal/ai_internal.h"
#include "rules/ai.h"
#include <algorithm>
#include <array>
#include <limits>
#include <utility>

namespace manaclub::rules
{
	using namespace internal;

	namespace
	{
		bool can_pay_cost_with_pool_and_lands(
			const ManaPool& pool,
			const std::vector<MultiColorLandOption>& base_lands,
			int excluded_land_id,
			const ManaCost& cost)
		{
			if (pool.can_pay(cost))
			{
				return true;
			}
			if (cost.generic < 0)
			{
				return false;
			}
			std::array<int, mana_color_count> deficits{};
			for (std::size_t c = 0; c < mana_color_count; ++c)
			{
				if (cost.colored[c] < 0)
				{
					return false;
				}
				deficits[c] = std::max(0, cost.colored[c] - pool.colored[c]);
			}

			std::vector<MultiColorLandOption> lands = base_lands;
			if (excluded_land_id > 0)
			{
				for (MultiColorLandOption& land : lands)
				{
					if (land.instance_id == excluded_land_id)
					{
						land.used = true;
						break;
					}
				}
			}

			std::vector<PlannedLandTap> chosen;
			int nodes_remaining = 512;
			if (!assign_colored_deficits(lands, deficits, chosen, nodes_remaining))
			{
				return false;
			}

			ManaPool after_colored = pool;
			for (const PlannedLandTap& tap : chosen)
			{
				++after_colored.colored[color_index(tap.color)];
			}
			int spare_in_pool = after_colored.colorless;
			for (std::size_t c = 0; c < mana_color_count; ++c)
			{
				spare_in_pool += (after_colored.colored[c] - cost.colored[c]);
			}
			int unused_lands = 0;
			for (const MultiColorLandOption& land : lands)
			{
				if (!land.used)
				{
					++unused_lands;
				}
			}
			return spare_in_pool + unused_lands >= cost.generic;
		}

		bool card_affordable_with_mana_pool(
			const MatchState& state,
			const CardCatalog& catalog,
			int ai_player,
			const CardDef& def,
			const ManaPool& pool,
			const std::vector<MultiColorLandOption>& base_lands,
			int excluded_land_id)
		{
			if (def.type == CardType::land)
			{
				return false;
			}
			// Additional costs are unchanged when !ab.sacrifice_self.
			if (def.additional_cost.kind == AdditionalCostKind::sacrifice_creature)
			{
				if (count_friendly_creatures(state, catalog, ai_player) <
					std::max(1, def.additional_cost.count))
				{
					return false;
				}
			}
			else if (def.additional_cost.kind == AdditionalCostKind::discard_card)
			{
				const auto& hand = state.players[static_cast<std::size_t>(ai_player)].hand;
				if (static_cast<int>(hand.size()) < 1 + std::max(1, def.additional_cost.count))
				{
					return false;
				}
			}

			if (def.type == CardType::creature && !has_slot_for_creature(state, catalog, ai_player))
			{
				return false;
			}
			if ((def.type == CardType::artifact ||
				(def.type == CardType::enchantment && !def.is_aura)) &&
				!has_slot_for_support(state, catalog, ai_player))
			{
				return false;
			}

			if (is_aura_card(def))
			{
				const SpellEffect aura_eff = aura_target_effect(def);
				const std::vector<Target> targets =
					legal_targets_for_effect(state, catalog, ai_player, aura_eff);
				for (const Target& t : targets)
				{
					const ManaCost total =
						effective_cast_cost_with_base(state, catalog, ai_player, def.cost, t, {}, 0);
					if (can_pay_cost_with_pool_and_lands(pool, base_lands, excluded_land_id, total))
					{
						return true;
					}
				}
				return false;
			}

			auto effect_list_affordable = [&](std::span<const SpellEffect> eff_list)
			{
				if (eff_list.empty())
				{
					return false;
				}
				bool has_fight = false;
				for (const SpellEffect& e : eff_list)
				{
					if (e.kind == EffectKind::fight)
					{
						has_fight = true;
						break;
					}
				}
				if (has_fight)
				{
					const std::vector<Target> primaries =
						legal_targets_for_card(state, catalog, ai_player, def);
					for (const Target& t1 : primaries)
					{
						const std::vector<Target> secondaries =
							legal_secondary_targets_for_card(state, catalog, ai_player, def, t1);
						for (const Target& t2 : secondaries)
						{
							const ManaCost total = effective_cast_cost_with_base(
								state, catalog, ai_player, def.cost, t1, t2, 0);
							if (can_pay_cost_with_pool_and_lands(pool, base_lands, excluded_land_id, total))
							{
								return true;
							}
						}
					}
					return false;
				}

				const SpellEffect* primary = nullptr;
				for (const SpellEffect& e : eff_list)
				{
					if (effect_requires_target(e))
					{
						primary = &e;
						break;
					}
				}
				if (primary == nullptr)
				{
					return can_pay_cost_with_pool_and_lands(pool, base_lands, excluded_land_id, def.cost);
				}
				const std::vector<Target> targets =
					legal_targets_for_effect(state, catalog, ai_player, *primary);
				for (const Target& t : targets)
				{
					const ManaCost total =
						effective_cast_cost_with_base(state, catalog, ai_player, def.cost, t, {}, 0);
					if (can_pay_cost_with_pool_and_lands(pool, base_lands, excluded_land_id, total))
					{
						return true;
					}
				}
				return false;
			};

			if (def.type == CardType::sorcery || def.type == CardType::instant)
			{
				if (!def.modal_options.empty())
				{
					for (std::size_t m = 0; m < def.modal_options.size(); ++m)
					{
						const ModalOption& opt = def.modal_options[m];
						const auto eff_list = resolved_effects(opt.effect, opt.effects);
						if (effect_list_affordable(eff_list))
						{
							return true;
						}
					}
					return false;
				}
				const auto eff_list = resolved_effects(def.effect, def.effects);
				return effect_list_affordable(eff_list);
			}

			return can_pay_cost_with_pool_and_lands(pool, base_lands, excluded_land_id, def.cost);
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
			MatchState& sim_scratch,
			CastOptions& out_opts,
			int& out_score)
		{
			const int opp = 1 - ai_player;
			const int opp_life = state.players[static_cast<std::size_t>(opp)].life;
			const PlayerState& me = state.players[static_cast<std::size_t>(ai_player)];
			const ManaCost& base_cost = (is_flashback && def.flashback_cost.has_value())
				? *def.flashback_cost
				: def.cost;

			// Helper to evaluate a single (mode_index, raw_eff_list) candidate without copying CardDef.
			auto eval_mode = [&](int mode_idx, std::span<const SpellEffect> raw_eff_list,
				CastOptions& mode_opts, int& mode_score) -> bool
			{
				mode_opts = {};
				mode_opts.chosen_mode = mode_idx;
				mode_score = -1;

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
								const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
								for (const SnapshotEntry& entry : snap.entries())
								{
									const Permanent& perm = *entry.perm;
									if (perm.controller != opp) continue;
									const Target cand{ TargetKind::permanent, perm.instance_id };
									if (!is_valid_effect_target(state, catalog, ai_player, raw_eff_list.front(), cand))
									{
										continue;
									}
									const int max_x_t = max_affordable_x(
										state, catalog, ai_player, zone_index, cand, is_flashback);
									const int rem_t = entry.toughness - perm.damage;
									if (!entry.keywords.has(Keyword::indestructible) &&
										rem_t > 0 && max_x_t >= rem_t)
									{
										int s = 55 + creature_value(entry) * 5;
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
						SpellEffect single_x_eff;
						std::vector<SpellEffect> x_eff_storage;
						std::span<const SpellEffect> eval_effs = raw_eff_list;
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
							if (raw_eff_list.size() == 1)
							{
								single_x_eff = apply_x_to_effect(raw_eff_list.front(), chosen_x);
								eval_effs = std::span<const SpellEffect>(&single_x_eff, 1);
							}
							else
							{
								x_eff_storage.reserve(raw_eff_list.size());
								for (const SpellEffect& e : raw_eff_list)
								{
									x_eff_storage.push_back(apply_x_to_effect(e, chosen_x));
								}
								eval_effs = x_eff_storage;
							}
						}
						if (needs_tgt)
						{
							Target cand_t;
							Target cand_t2;
							int s = -1;
							if (evaluate_spell_target(
								state, catalog, ai_player, def.type, base_cost, eval_effs,
								cand_t, cand_t2, s, &def))
							{
								const int max_x_t = max_affordable_x(
									state, catalog, ai_player, zone_index, cand_t, is_flashback, cand_t2);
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
							if (evaluate_spell_target(
								state, catalog, ai_player, def.type, base_cost, eval_effs,
								cand_t, cand_t2, s, &def))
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
					if (!evaluate_spell_target(
						state, catalog, ai_player, def.type, base_cost, raw_eff_list,
						cand_t, cand_t2, s, &def))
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

				// Lookahead scoring on veteran / master using reusable scratch buffer without log copies.
				if (difficulty != AiDifficulty::rookie &&
					def.type != CardType::instant &&
					!def.keywords.has(Keyword::flash))
				{
					copy_for_sim(state, sim_scratch);
					const bool ok = is_flashback
						? cast_flashback(sim_scratch, catalog, ai_player, zone_index, mode_opts)
						: cast_spell(sim_scratch, catalog, ai_player, zone_index, mode_opts);
					if (!ok)
					{
						return false;
					}
					int guard = 0;
					while (!match_over(sim_scratch) && !sim_scratch.stack.empty() && guard < 12)
					{
						if (needs_scry_choice(sim_scratch) || needs_forced_discard(sim_scratch) ||
							needs_forced_sacrifice(sim_scratch) || needs_land_fetch(sim_scratch) ||
							needs_trigger_target(sim_scratch))
						{
							break;
						}
						if (!pass_priority(sim_scratch, catalog, sim_scratch.priority_player))
						{
							break;
						}
						++guard;
					}
					const int delta = evaluate_board(sim_scratch, catalog, ai_player) - base_board_score;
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
					const auto eff_list = resolved_effects(mo.effect, mo.effects);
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

			const auto eff_list = resolved_effects(def.effect, def.effects);
			return eval_mode(-1, eff_list, out_opts, out_score);
		}

		bool choose_activated_ability(
			const MatchState& state,
			const CardCatalog& catalog,
			int ai_player,
			AiDifficulty difficulty,
			MatchState& sim_scratch,
			AiDecision& out_decision)
		{
			const int base_eval = evaluate_board(state, catalog, ai_player);
			const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
			int best_score = (difficulty == AiDifficulty::rookie) ? 0 : 1;
			bool found = false;

			for (const SnapshotEntry& entry : snap.entries())
			{
				const Permanent& perm = *entry.perm;
				if (perm.controller != ai_player)
				{
					continue;
				}
				const CardDef* def = entry.def;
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
					const auto eff_list = resolved_effects(ab.effect, ab.effects);
					if (eff_list.empty())
					{
						continue;
					}
					// Avoid sacrificing a valuable creature just for a minor effect unless lethal or draw/removal.
					if (ab.sacrifice_self && entry.is_creature &&
						creature_value(entry) > 10 &&
						eff_list.front().kind != EffectKind::destroy_creature &&
						eff_list.front().kind != EffectKind::exile_creature &&
						eff_list.front().kind != EffectKind::draw_cards)
					{
						continue;
					}
					Target cand_target;
					Target cand_secondary_target;
					int cand_score = -1;
					if (!evaluate_spell_target(
						state, catalog, ai_player, CardType::instant, ab.mana_cost, eff_list,
						cand_target, cand_secondary_target, cand_score, nullptr))
					{
						continue;
					}
					// Avoid activating sorcery-only self-tap creatures before attacking if we'd miss combat damage.
					if (ab.tap && entry.is_creature &&
						state.active_player == ai_player && state.phase == Phase::main_1 &&
						entry.power >= 3 && cand_score < 80)
					{
						continue;
					}
					int final_score = cand_score;
					if (difficulty != AiDifficulty::rookie)
					{
						copy_for_sim(state, sim_scratch);
						if (activate_ability(sim_scratch, catalog, ai_player, perm.instance_id, ab_idx, cand_target))
						{
							int guard = 0;
							while (!match_over(sim_scratch) && !sim_scratch.stack.empty() && guard < 12)
							{
								if (!pass_priority(sim_scratch, catalog, sim_scratch.priority_player)) break;
								++guard;
							}
							const int delta = evaluate_board(sim_scratch, catalog, ai_player) - base_eval;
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
				const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
				int best_id = -1;
				int lowest_val = 1000000;
				for (const SnapshotEntry& entry : snap.entries())
				{
					if (entry.perm->controller != ai_player || !entry.is_creature)
					{
						continue;
					}
					const int val = creature_value(entry);
					if (best_id < 0 || val < lowest_val || (val == lowest_val && entry.perm->instance_id < best_id))
					{
						lowest_val = val;
						best_id = entry.perm->instance_id;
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
		// (with 1-ply lookahead scoring on veteran/master using a reused scratch buffer).
		const int base_board_score =
			(difficulty == AiDifficulty::rookie) ? 0 : evaluate_board(state, catalog, ai_player);
		MatchState sim_scratch;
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
				sim_scratch, cand_opts, cand_score) && cand_score > best_score)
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
				sim_scratch, cand_opts, cand_score) && cand_score > best_score)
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
		if (choose_activated_ability(state, catalog, ai_player, difficulty, sim_scratch, ab_decision))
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
		// Uses a direct ManaPool delta check when !ab.sacrifice_self and the activation cost
		// is empty or already payable from pool; falls back to sim_scratch otherwise.
		if (difficulty != AiDifficulty::rookie &&
			state.active_player == ai_player &&
			state.stack.empty() &&
			(state.phase == Phase::main_1 || state.phase == Phase::main_2))
		{
			std::vector<MultiColorLandOption> base_lands;
			bool base_lands_built = false;
			auto ensure_base_lands = [&]()
			{
				if (base_lands_built)
				{
					return;
				}
				base_lands_built = true;
				for (const Permanent& lp : state.battlefield)
				{
					if (lp.controller != ai_player || lp.tapped)
					{
						continue;
					}
					const CardDef* ldef = catalog.find(lp.card_id);
					if (ldef == nullptr || ldef->type != CardType::land)
					{
						continue;
					}
					const auto cols = card_mana_colors(*ldef);
					if (!cols.empty())
					{
						base_lands.push_back(MultiColorLandOption{
							lp.instance_id,
							std::vector<ManaColor>(cols.begin(), cols.end()),
							false });
					}
				}
			};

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
					bool unlocks_spell = false;
					if (!ab.sacrifice_self &&
						(ab.mana_cost.empty() || current.mana_pool.can_pay(ab.mana_cost)))
					{
						ensure_base_lands();
						ManaPool after_pool = current.mana_pool;
						if (!ab.mana_cost.empty())
						{
							std::array<int, mana_color_count> preserve =
								compute_future_demand(state, catalog, ai_player);
							for (std::size_t c = 0; c < mana_color_count; ++c)
							{
								const int pips = ab.mana_cost.colored[c];
								if (pips > 0)
								{
									preserve[c] = (preserve[c] > pips) ? (preserve[c] - pips) : 0;
								}
							}
							after_pool.pay(ab.mana_cost, preserve);
						}
						const auto eff_list = resolved_effects(ab.effect, ab.effects);
						for (const SpellEffect& eff : eff_list)
						{
							if (eff.kind == EffectKind::add_mana &&
								eff.mana_color.has_value() &&
								eff.amount > 0)
							{
								after_pool.add(*eff.mana_color, eff.amount);
							}
						}
						const int excluded_land =
							(ab.tap && pdef->type == CardType::land) ? perm.instance_id : 0;
						for (std::size_t hi = 0; hi < current.hand.size(); ++hi)
						{
							if (can_cast_card(state, catalog, ai_player, hi))
							{
								continue;
							}
							const CardDef* hdef = catalog.find(current.hand[hi]);
							if (hdef != nullptr &&
								card_affordable_with_mana_pool(
									state, catalog, ai_player, *hdef,
									after_pool, base_lands, excluded_land))
							{
								unlocks_spell = true;
								break;
							}
						}
					}
					else
					{
						copy_for_sim(state, sim_scratch);
						if (!activate_ability(sim_scratch, catalog, ai_player, perm.instance_id, ab_idx))
						{
							continue;
						}
						for (std::size_t hi = 0; hi < current.hand.size(); ++hi)
						{
							if (!can_cast_card(state, catalog, ai_player, hi) &&
								can_cast_card(sim_scratch, catalog, ai_player, hi))
							{
								unlocks_spell = true;
								break;
							}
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
			const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
			auto base_creature_value = [](const SnapshotEntry& entry) noexcept
			{
				const CardDef* def = entry.def;
				if (def == nullptr)
				{
					return 0;
				}
				int score = entry.power * 3 + entry.toughness * 2;
				if (entry.keywords.has(Keyword::flying)) score += 4;
				if (entry.keywords.has(Keyword::deathtouch)) score += 5;
				if (entry.keywords.has(Keyword::first_strike)) score += 3;
				if (entry.keywords.has(Keyword::vigilance)) score += 2;
				if (entry.keywords.has(Keyword::trample)) score += 3;
				if (entry.keywords.has(Keyword::lifelink)) score += 4;
				if (entry.keywords.has(Keyword::reach)) score += 2;
				if (entry.keywords.has(Keyword::haste)) score += 1;
				return score;
			};

			int best_equip_id = -1;
			int best_target_id = -1;
			int best_gain = 0;
			std::string best_equip_name;
			for (const SnapshotEntry& equip_entry : snap.entries())
			{
				const Permanent& equip = *equip_entry.perm;
				if (equip.controller != ai_player || !equip_entry.is_equipment || equip_entry.def == nullptr)
				{
					continue;
				}
				if (!plan_auto_tap_detailed(state, catalog, ai_player, equip_entry.def->equip_cost).has_value())
				{
					continue;
				}
				int current_host_val = -1000000;
				if (equip.attached_to != 0)
				{
					const SnapshotEntry* host = snap.find(equip.attached_to);
					if (host != nullptr && host->perm->controller == ai_player)
					{
						current_host_val = base_creature_value(*host);
					}
				}
				for (const SnapshotEntry& target_entry : snap.entries())
				{
					const Permanent& target = *target_entry.perm;
					if (target.controller != ai_player || !target_entry.is_creature ||
						target.instance_id == equip.attached_to)
					{
						continue;
					}
					const int tval = base_creature_value(target_entry);
					const int gain = (equip.attached_to == 0)
						? (100 + tval)
						: (tval - current_host_val - 2);
					if (gain > best_gain)
					{
						best_gain = gain;
						best_equip_id = equip.instance_id;
						best_target_id = target.instance_id;
						best_equip_name = equip_entry.def->name;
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
