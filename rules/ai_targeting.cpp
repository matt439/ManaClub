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
		bool evaluate_spell_target(
			const MatchState& state,
			const CardCatalog& catalog,
			int ai_player,
			CardType card_type,
			const ManaCost& cast_cost,
			std::span<const SpellEffect> effects,
			Target& out_target,
			Target& out_secondary_target,
			int& out_score,
			const CardDef* source_card)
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
				const ManaCost total = effective_cast_cost_with_base(
					state, catalog, ai_player, cast_cost, t1, t2, 0);
				return plan_auto_tap(state, catalog, ai_player, total).has_value();
			};

			if (card_type == CardType::creature)
			{
				out_score = 40 + cast_cost.total() * 5;
				if (source_card != nullptr)
				{
					if (source_card->keywords.has(Keyword::haste)) out_score += 15;
					if (source_card->keywords.has(Keyword::trample)) out_score += 4;
					if (source_card->keywords.has(Keyword::lifelink)) out_score += 5;
					if (source_card->keywords.has(Keyword::reach)) out_score += 3;
					for (const TriggerDef& trig : source_card->triggers)
					{
						out_score += (trig.event == TriggerEvent::when_enters) ? 8 : 5;
					}
				}
				return true;
			}

			if (card_type == CardType::artifact)
			{
				int score = 36 + cast_cost.total() * 4;
				if (source_card != nullptr && source_card->is_equipment)
				{
					score += source_card->grants_power * 4 + source_card->grants_toughness * 2;
					if (source_card->grants_keywords.has(Keyword::flying)) score += 6;
					if (source_card->grants_keywords.has(Keyword::trample)) score += 4;
					if (source_card->grants_keywords.has(Keyword::lifelink)) score += 5;
					if (source_card->grants_keywords.has(Keyword::deathtouch)) score += 6;
					if (source_card->grants_keywords.has(Keyword::first_strike)) score += 4;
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

			if (card_type == CardType::enchantment)
			{
				if (source_card == nullptr || !source_card->is_aura)
				{
					out_score = 35 + cast_cost.total() * 4;
					return true;
				}
				const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
				const bool is_buff =
					source_card->grants_power > 0 ||
					source_card->grants_toughness > 0 ||
					!source_card->grants_keywords.empty();
				int best_id = -1;
				int best_val = -1000000;
				for (const SnapshotEntry& entry : snap.entries())
				{
					const Permanent& perm = *entry.perm;
					if (!entry.is_creature)
					{
						continue;
					}
					const Target candidate{ TargetKind::permanent, perm.instance_id };
					if (is_buff && perm.controller == ai_player)
					{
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
					else if (!is_buff && perm.controller == opp &&
						snap.is_targetable_by(entry, ai_player))
					{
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
					out_target = Target{ TargetKind::permanent, best_id };
					out_score = 48 + best_val;
					return true;
				}
				return false;
			}

			if (effects.empty())
			{
				return false;
			}
			const SpellEffect& primary_eff = [effects]() noexcept -> const SpellEffect&
			{
				for (const SpellEffect& e : effects)
				{
					if (effect_requires_target(e))
					{
						return e;
					}
				}
				return effects.front();
			}();

			const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);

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
				for (const SnapshotEntry& entry : snap.entries())
				{
					if (!entry.is_creature)
					{
						continue;
					}
					const Permanent& perm = *entry.perm;
					const bool ind = entry.keywords.has(Keyword::indestructible);
					const int rem_t = entry.toughness - perm.damage;
					if (!ind && rem_t <= primary_eff.amount)
					{
						const int v = creature_value(entry);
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
				for (const SnapshotEntry& entry : snap.entries())
				{
					if (!entry.is_creature || entry.keywords.has(Keyword::indestructible))
					{
						continue;
					}
					const int v = creature_value(entry) + 6;
					if (entry.perm->controller == ai_player) ai_losses += v;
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
				for (const SnapshotEntry& entry : snap.entries())
				{
					const Permanent& perm = *entry.perm;
					if (perm.controller != opp || !entry.is_creature ||
						!snap.is_targetable_by(entry, ai_player))
					{
						continue;
					}
					const Target candidate{ TargetKind::permanent, perm.instance_id };
					if (!can_afford_targets(candidate))
					{
						continue;
					}
					int val = creature_value(entry);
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
				for (const SnapshotEntry& entry : snap.entries())
				{
					const Permanent& perm = *entry.perm;
					if (perm.controller != opp || entry.def == nullptr || !is_support_card(*entry.def) ||
						!snap.is_targetable_by(entry, ai_player))
					{
						continue;
					}
					const Target candidate{ TargetKind::permanent, perm.instance_id };
					if (!can_afford_targets(candidate))
					{
						continue;
					}
					if (entry.keywords.has(Keyword::indestructible))
					{
						continue;
					}
					const CardDef* sdef = entry.def;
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
				const PlayerState& ps = state.players[static_cast<std::size_t>(ai_player)];
				int best_gy_id = -1;
				int best_val = -1;
				for (const Target& t : legal)
				{
					if (t.kind != TargetKind::graveyard_card)
					{
						continue;
					}
					const std::optional<std::size_t> gy_idx =
						find_graveyard_index_by_target(ps, t.id);
					if (!gy_idx.has_value())
					{
						continue;
					}
					const CardDef* gdef = catalog.find(ps.graveyard[*gy_idx]);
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
						best_gy_id = t.id;
					}
				}
				if (best_gy_id >= 0)
				{
					out_target = Target{ TargetKind::graveyard_card, best_gy_id };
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
					if (ldef != nullptr && is_basic_land_card(*ldef))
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
				if (source_card != nullptr && spell_requires_secondary_target(*source_card))
				{
					int best_fight_score = -1;
					Target best_t1;
					Target best_t2;
					const std::vector<Target> primaries =
						legal_targets_for_card(state, catalog, ai_player, *source_card);
					for (const Target& t1 : primaries)
					{
						const SnapshotEntry* mine = snap.find(t1.id);
						if (mine == nullptr) continue;
						const std::vector<Target> secondaries =
							legal_secondary_targets_for_card(state, catalog, ai_player, *source_card, t1);
						for (const Target& t2 : secondaries)
						{
							if (!can_afford_targets(t1, t2)) continue;
							const SnapshotEntry* theirs = snap.find(t2.id);
							if (theirs == nullptr) continue;
							const bool i_kill = creature_kills(*mine, *theirs);
							const bool they_kill = creature_kills(*theirs, *mine);
							if (!i_kill) continue;
							const int my_val = creature_value(*mine);
							const int their_val = creature_value(*theirs);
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
				for (const SnapshotEntry& entry : snap.entries())
				{
					const Permanent& perm = *entry.perm;
					if (perm.controller != opp || !entry.is_creature ||
						!snap.is_targetable_by(entry, ai_player)) continue;
					const Target candidate{ TargetKind::permanent, perm.instance_id };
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
				if (opp_life <= primary_eff.amount &&
					is_valid_effect_target(state, catalog, ai_player, primary_eff, opp_face))
				{
					out_target = opp_face;
					out_score = 1000;
					return true;
				}
				int best_id = -1;
				int best_val = -1;
				for (const SnapshotEntry& entry : snap.entries())
				{
					const Permanent& perm = *entry.perm;
					if (perm.controller != opp || !entry.is_creature ||
						!snap.is_targetable_by(entry, ai_player))
					{
						continue;
					}
					const Target candidate{ TargetKind::permanent, perm.instance_id };
					if (!can_afford_targets(candidate))
					{
						continue;
					}
					const int remaining_t = entry.toughness - perm.damage;
					if (!entry.keywords.has(Keyword::indestructible) &&
						remaining_t <= primary_eff.amount)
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
				if (best_id >= 0)
				{
					out_target = Target{ TargetKind::permanent, best_id };
					out_score = 55 + best_val;
					return true;
				}
				// Cast burn to face on opponent's end step if nothing better to remove.
				if ((is_opp_end || (state.active_player == ai_player && state.phase == Phase::main_2 && opp_life <= 8)) &&
					is_valid_effect_target(state, catalog, ai_player, primary_eff, opp_face))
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
				for (const SnapshotEntry& entry : snap.entries())
				{
					const Permanent& perm = *entry.perm;
					if (perm.controller != opp || !entry.is_creature ||
						!snap.is_targetable_by(entry, ai_player))
					{
						continue;
					}
					const Target candidate{ TargetKind::permanent, perm.instance_id };
					if (!can_afford_targets(candidate))
					{
						continue;
					}
					int val = creature_value(entry);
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
					out_target = Target{ TargetKind::permanent, best_id };
					out_score = (primary_eff.kind == EffectKind::exile_creature ? 64 : 60) + best_val * 4;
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
					if (is_valid_effect_target(state, catalog, ai_player, primary_eff, candidate))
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
				for (const SnapshotEntry& entry : snap.entries())
				{
					const Permanent& perm = *entry.perm;
					if (perm.controller != opp || perm.tapped || !entry.is_creature ||
						!snap.is_targetable_by(entry, ai_player))
					{
						continue;
					}
					const Target candidate{ TargetKind::permanent, perm.instance_id };
					if (!can_afford_targets(candidate))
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
				for (const SnapshotEntry& entry : snap.entries())
				{
					const Permanent& perm = *entry.perm;
					if (perm.controller != ai_player || !entry.is_creature)
					{
						continue;
					}
					const Target candidate{ TargetKind::permanent, perm.instance_id };
					if (!is_valid_effect_target(state, catalog, ai_player, primary_eff, candidate))
					{
						continue;
					}
					if (is_combat_window && is_in_combat_as_attacker_or_blocker(state, perm.instance_id))
					{
						int s = 58 + entry.power * 2;
						if (ai_contains_id(state.combat.attackers, perm.instance_id) &&
							!ai_contains_id(state.combat.blocked_attackers, perm.instance_id) &&
							entry.power + primary_eff.power_delta >= opp_life)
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
				for (const SnapshotEntry& entry : snap.entries())
				{
					const Permanent& perm = *entry.perm;
					if (perm.controller != ai_player || !entry.is_creature)
					{
						continue;
					}
					const Target candidate{ TargetKind::permanent, perm.instance_id };
					if (!is_valid_effect_target(state, catalog, ai_player, primary_eff, candidate))
					{
						continue;
					}
					int s = 50 + creature_value(entry) + primary_eff.amount * 8;
					if (entry.keywords.has(Keyword::flying)) s += 8;
					if (is_combat_window && is_in_combat_as_attacker_or_blocker(state, perm.instance_id))
					{
						s += 16;
						if (ai_contains_id(state.combat.attackers, perm.instance_id) &&
							!ai_contains_id(state.combat.blocked_attackers, perm.instance_id) &&
							entry.power + primary_eff.amount >= opp_life)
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
				const CardDef* token_def = catalog.find(primary_eff.token_card_id);
				if (token_def == nullptr || primary_eff.amount < 1)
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
				const int score = 45 + primary_eff.amount * unit_score;

				if (card_type == CardType::sorcery)
				{
					out_score = score;
					return true;
				}
				const bool opp_declared_attackers =
					state.active_player == opp &&
					state.phase == Phase::combat_attackers &&
					state.combat.attackers_declared;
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
			const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);

			auto perm_score_for_buff = [&state](const SnapshotEntry& entry) noexcept
			{
				const KeywordFlags kw = entry.keywords;
				int score = creature_value(entry);
				if (kw.has(Keyword::flying)) score += 8;
				if (kw.has(Keyword::first_strike)) score += 3;
				if (kw.has(Keyword::vigilance)) score += 2;
				if (is_in_combat_as_attacker_or_blocker(state, entry.perm->instance_id)) score += 6;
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
					const SnapshotEntry* entry = snap.find(legal[i].id);
					if (entry == nullptr || entry->perm->controller != ai_player) continue;
					const int s = perm_score_for_buff(*entry);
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
					const SnapshotEntry* entry = snap.find(legal[i].id);
					if (entry == nullptr) continue;
					const int s = -creature_value(*entry);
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
					const SnapshotEntry* entry = snap.find(legal[i].id);
					if (entry == nullptr || entry->perm->controller != opp) continue;
					const int remaining_t = entry->toughness - entry->perm->damage;
					if (!entry->keywords.has(Keyword::indestructible) &&
						remaining_t <= effect.amount)
					{
						int s = creature_value(*entry) * 5;
						if (is_in_combat_as_attacker_or_blocker(state, entry->perm->instance_id)) s += 20;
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
					const SnapshotEntry* entry = snap.find(legal[i].id);
					if (entry == nullptr || entry->perm->controller != opp) continue;
					const int s = creature_value(*entry);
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
					const SnapshotEntry* entry = snap.find(legal[i].id);
					if (entry == nullptr) continue;
					const int remaining_t = entry->toughness - entry->perm->damage;
					const bool survives =
						entry->keywords.has(Keyword::indestructible) ||
						remaining_t > effect.amount;
					const int s = (survives ? 100 : 0) - creature_value(*entry);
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
					const SnapshotEntry* entry = snap.find(legal[i].id);
					if (entry == nullptr || entry->perm->controller != opp) continue;
					int s = creature_value(*entry);
					if (effect.kind == EffectKind::exile_creature)
					{
						for (const TriggerDef& trig : entry->def->triggers)
						{
							if (trig.event == TriggerEvent::when_dies) s += 8;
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
					const SnapshotEntry* entry = snap.find(legal[i].id);
					if (entry == nullptr) continue;
					const int s = -creature_value(*entry);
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
					const SnapshotEntry* entry = snap.find(legal[i].id);
					if (entry == nullptr || entry->perm->controller != opp) continue;
					const int s = (entry->perm->tapped ? 0 : 100) + creature_value(*entry);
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
					const SnapshotEntry* entry = snap.find(legal[i].id);
					if (entry == nullptr) continue;
					const int s = (entry->perm->tapped ? 100 : 0) - creature_value(*entry);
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
				const SnapshotEntry* src = snap.find(trigger.source_permanent_id);
				int best_idx = -1;
				int best_score = -1000000;
				for (std::size_t i = 0; i < legal.size(); ++i)
				{
					if (legal[i].kind != TargetKind::permanent) continue;
					const SnapshotEntry* entry = snap.find(legal[i].id);
					if (entry == nullptr || entry->perm->controller != opp) continue;
					int s = creature_value(*entry);
					if (src != nullptr && creature_kills(*src, *entry))
					{
						s += 50;
						if (!creature_kills(*entry, *src))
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
	}
}
