#include "rules/internal/match_internal.h"
#include "rules/match.h"
#include <algorithm>
#include <array>
#include <utility>

namespace manaclub::rules
{
using namespace internal;

namespace
{
	constexpr bool combat_step_participates(KeywordFlags keywords, bool dealt_first_strike,
											bool first_strike_step) noexcept
	{
		if (first_strike_step)
		{
			return keywords.has(Keyword::first_strike) || keywords.has(Keyword::double_strike);
		}
		return keywords.has(Keyword::double_strike) || !dealt_first_strike;
	}

	constexpr bool should_shield_absorb(int shield_counters, bool indestructible,
										int current_damage, int incoming_damage, bool incoming_dt,
										int toughness) noexcept
	{
		return shield_counters > 0 && !indestructible &&
			   (incoming_dt || current_damage + incoming_damage >= toughness);
	}

	template <typename BlockerPtr, typename GetStatsFn, typename OnBlockerDamage,
			  typename OnPlayerHit>
	void assign_attacker_combat_damage(int power, bool was_blocked, bool has_deathtouch,
									   bool has_trample, std::span<const BlockerPtr> live_blockers,
									   GetStatsFn&& get_stats, OnBlockerDamage&& on_blocker_damage,
									   OnPlayerHit&& on_player_hit)
	{
		if (power <= 0)
		{
			return;
		}
		if (!was_blocked)
		{
			on_player_hit(power, false);
			return;
		}
		// Blocked attacker whose blockers all left combat deals 0 damage to defender,
		// unless it has trample (assigns full power to defending player).
		if (live_blockers.empty())
		{
			if (has_trample)
			{
				on_player_hit(power, true);
			}
			return;
		}

		int remaining = power;
		for (std::size_t i = 0; i < live_blockers.size() && remaining > 0; ++i)
		{
			const BlockerPtr blk = live_blockers[i];
			const auto [toughness, damage, dt_marked] = get_stats(blk);
			const bool is_last = (i + 1 == live_blockers.size());
			const int lethal_needed =
				lethal_damage_needed(has_deathtouch, toughness, damage, dt_marked);
			const int assign =
				(has_trample || !is_last) ? std::min(remaining, lethal_needed) : remaining;
			if (assign > 0)
			{
				on_blocker_damage(blk, assign);
				remaining -= assign;
			}
		}
		if (has_trample && remaining > 0)
		{
			on_player_hit(remaining, true);
		}
	}

	struct BlockerDamageStats
	{
		int toughness = 0;
		int damage = 0;
		bool dt_marked = false;
	};
} // namespace

namespace internal
{
	// Defined in rules/match_effects.cpp; forward-declared locally while
	// match_internal.h is outside this unit's edit allowlist.
	std::array<bool, 2> snapshot_non_self_exile_instead(const MatchState& state,
														const CardCatalog& catalog) noexcept;

	bool remove_permanent_from_battlefield(MatchState& state, const CardCatalog& catalog,
										   int perm_id, LeaveReason reason,
										   std::vector<TriggerSource>& out_triggers,
										   const char* log_suffix,
										   const std::vector<TriggerSource>* precomputed_watchers,
										   const std::array<bool, 2>* precomputed_exile_instead);

	void run_state_based_actions_collect_triggers(MatchState& state, const CardCatalog& catalog,
												  std::vector<TriggerSource>& out_triggers);

	void resolve_combat_damage_step(MatchState& state, const CardCatalog& catalog,
									bool first_strike_step)
	{
		struct SourceDamage
		{
			int source_id = 0;
			int target_id = 0;
			int dealer_player = 0;
			const CardDef* source_def = nullptr;
			int damage = 0;
			bool deathtouch = false;
			bool lifelink = false;
		};

		struct AttackerPlayerHit
		{
			int attacker_id = 0;
			int controller = 0;
			std::string card_id;
			int amount = 0;
			bool lifelink = false;
			int target_ally_id = 0;
			const CardDef* source_def = nullptr;
		};

		std::vector<SourceDamage> perm_damage;
		std::vector<AttackerPlayerHit> player_hits;
		std::array<int, 2> life_gain{};
		std::array<std::vector<int>, 2> lifelink_sources{};
		std::vector<TriggerSource> combat_triggers;

		auto record_lifelink_gain = [&](int gain_player, int source_id, int gain_amount)
		{
			if (gain_amount <= 0 || gain_player < 0 || gain_player > 1)
			{
				return;
			}
			const auto idx = static_cast<std::size_t>(gain_player);
			life_gain[idx] += gain_amount;
			if (!contains_id(lifelink_sources[idx], source_id))
			{
				lifelink_sources[idx].push_back(source_id);
			}
		};

		const int defender = 1 - state.active_player;
		const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);

		auto participates_in_step = [&state, first_strike_step](const SnapshotEntry& entry) noexcept
		{
			return combat_step_participates(
				entry.keywords,
				contains_id(state.combat.dealt_first_strike, entry.perm->instance_id),
				first_strike_step);
		};

		std::vector<int> dealt_now;

		if (state.combat.prevent_combat_damage)
		{
			if (first_strike_step)
			{
				for (const int attacker_id : state.combat.attackers)
				{
					if (const SnapshotEntry* atk_entry = snap.find(attacker_id);
						atk_entry != nullptr && participates_in_step(*atk_entry))
					{
						state.combat.dealt_first_strike.push_back(attacker_id);
					}
				}
				for (const BlockAssignment& block : state.combat.blocks)
				{
					if (const SnapshotEntry* blk_entry = snap.find(block.blocker_id);
						blk_entry != nullptr && participates_in_step(*blk_entry) &&
						!contains_id(state.combat.dealt_first_strike, block.blocker_id))
					{
						state.combat.dealt_first_strike.push_back(block.blocker_id);
					}
				}
			}
			append_log(state, "Combat damage prevented");
			if (state.record_events)
			{
				MatchEvent ev;
				ev.kind = MatchEventKind::combat_step_resolved;
				ev.turn_number = state.turn_number;
				ev.phase = state.phase;
				ev.first_strike = first_strike_step;
				emit_event(state, std::move(ev));
			}
			check_state_based_actions(state, catalog);
			return;
		}

		// Attackers deal damage.
		for (const int attacker_id : state.combat.attackers)
		{
			const SnapshotEntry* atk_entry = snap.find(attacker_id);
			if (atk_entry == nullptr || !atk_entry->is_creature)
			{
				continue;
			}
			if (!participates_in_step(*atk_entry))
			{
				continue;
			}

			const Permanent* atk = atk_entry->perm;
			const int power = atk_entry->power;
			const KeywordFlags atk_kw = atk_entry->keywords;
			const bool has_deathtouch = atk_kw.has(Keyword::deathtouch);
			const bool has_trample = atk_kw.has(Keyword::trample);
			const bool has_lifelink = atk_kw.has(Keyword::lifelink);
			if (first_strike_step)
			{
				dealt_now.push_back(attacker_id);
			}
			if (power <= 0)
			{
				continue;
			}

			const bool was_blocked = contains_id(state.combat.blocked_attackers, attacker_id);
			std::vector<const SnapshotEntry*> surviving_blockers;
			if (was_blocked)
			{
				// Gather surviving blockers assigned to this attacker in declaration order.
				for (const BlockAssignment& block : state.combat.blocks)
				{
					if (block.attacker_id != attacker_id)
					{
						continue;
					}
					const SnapshotEntry* blk_entry = snap.find(block.blocker_id);
					if (blk_entry == nullptr || !blk_entry->is_creature)
					{
						continue;
					}
					surviving_blockers.push_back(blk_entry);
				}
			}

			assign_attacker_combat_damage(
				power, was_blocked, has_deathtouch, has_trample,
				std::span<const SnapshotEntry* const>(surviving_blockers),
				[](const SnapshotEntry* blk_entry) noexcept
				{
					return BlockerDamageStats{blk_entry->toughness, blk_entry->perm->damage,
											  blk_entry->perm->dealt_deathtouch_damage};
				},
				[&](const SnapshotEntry* blk_entry, int assign)
				{
					perm_damage.push_back(SourceDamage{
						atk->instance_id, blk_entry->perm->instance_id, atk->controller,
						atk_entry->def, assign, has_deathtouch, has_lifelink});
				},
				[&](int hit_amount, bool /*trample*/)
				{
					const int target_ally_id = attacker_target_ally(state.combat, atk->instance_id);
					player_hits.push_back(AttackerPlayerHit{atk->instance_id, atk->controller,
															atk->card_id, hit_amount, has_lifelink,
															target_ally_id, atk_entry->def});
				});
		}

		// Blockers deal damage.
		for (const BlockAssignment& block : state.combat.blocks)
		{
			const SnapshotEntry* blk_entry = snap.find(block.blocker_id);
			const SnapshotEntry* atk_entry = snap.find(block.attacker_id);
			if (blk_entry == nullptr || atk_entry == nullptr || !blk_entry->is_creature)
			{
				continue;
			}
			if (!participates_in_step(*blk_entry))
			{
				continue;
			}

			const Permanent* blk = blk_entry->perm;
			const int power = blk_entry->power;
			const KeywordFlags blk_kw = blk_entry->keywords;
			if (first_strike_step)
			{
				dealt_now.push_back(blk->instance_id);
			}
			if (power > 0)
			{
				perm_damage.push_back(SourceDamage{
					blk->instance_id, atk_entry->perm->instance_id, blk->controller, blk_entry->def,
					power, blk_kw.has(Keyword::deathtouch), blk_kw.has(Keyword::lifelink)});
			}
		}

		if (first_strike_step)
		{
			for (const int id : dealt_now)
			{
				if (!contains_id(state.combat.dealt_first_strike, id))
				{
					state.combat.dealt_first_strike.push_back(id);
				}
			}
		}

		struct TargetGroup
		{
			int target_id = 0;
			int total_amount = 0;
			bool any_dt = false;
			std::vector<SourceDamage> unprevented;
		};
		std::vector<TargetGroup> groups;
		for (const SourceDamage& sd : perm_damage)
		{
			const int rem = apply_non_shield_damage_prevention(state, catalog, sd.target_id,
															   sd.damage, sd.source_def, true);
			if (rem <= 0)
			{
				continue;
			}
			TargetGroup* grp = nullptr;
			for (TargetGroup& g : groups)
			{
				if (g.target_id == sd.target_id)
				{
					grp = &g;
					break;
				}
			}
			if (grp == nullptr)
			{
				groups.push_back(TargetGroup{sd.target_id, 0, false, {}});
				grp = &groups.back();
			}
			grp->total_amount += rem;
			if (sd.deathtouch)
			{
				grp->any_dt = true;
			}
			SourceDamage copy = sd;
			copy.damage = rem;
			grp->unprevented.push_back(copy);
		}

		for (const TargetGroup& grp : groups)
		{
			Permanent* perm = find_permanent(state, grp.target_id);
			if (perm == nullptr)
			{
				continue;
			}
			std::optional<CardDef> target_def_buf;
			const CardDef* target_def = resolve_permanent_def(*perm, catalog, target_def_buf);
			if (target_def != nullptr && target_def->type == CardType::creature &&
				perm->shield_counters > 0)
			{
				const EffectiveStats target_stats = effective_stats(state, *perm, catalog);
				if (should_shield_absorb(
						perm->shield_counters, target_stats.keywords.has(Keyword::indestructible),
						perm->damage, grp.total_amount, grp.any_dt, target_stats.toughness))
				{
					--perm->shield_counters;
					append_log(state, target_def->name + " shield absorbs combat damage");
					if (state.record_events)
					{
						MatchEvent ev;
						ev.kind = MatchEventKind::damage_dealt;
						ev.turn_number = state.turn_number;
						ev.phase = state.phase;
						ev.target_kind = TargetKind::permanent;
						ev.target_id = grp.target_id;
						ev.amount = 0;
						ev.is_combat = true;
						ev.prevented_by_shield = true;
						emit_event(state, std::move(ev));
					}
					continue;
				}
			}
			perm->damage += grp.total_amount;
			if (grp.any_dt)
			{
				perm->dealt_deathtouch_damage = true;
			}
			const int target_toughness =
				(target_def != nullptr) ? effective_toughness(state, *perm, catalog) : 0;
			const bool lethal =
				grp.any_dt || (target_def != nullptr && perm->damage >= target_toughness);
			for (const SourceDamage& sd : grp.unprevented)
			{
				state.stats.total_damage_dealt[static_cast<std::size_t>(sd.dealer_player)] +=
					sd.damage;
				if (state.record_events)
				{
					MatchEvent ev;
					ev.kind = MatchEventKind::damage_dealt;
					ev.turn_number = state.turn_number;
					ev.phase = state.phase;
					ev.target_kind = TargetKind::permanent;
					ev.target_id = grp.target_id;
					ev.amount = sd.damage;
					ev.source_permanent_id = sd.source_id;
					ev.source_card_id =
						(sd.source_def != nullptr) ? sd.source_def->id : std::string{};
					ev.is_combat = true;
					ev.is_lethal = lethal;
					emit_event(state, std::move(ev));
				}
				if (sd.lifelink)
				{
					record_lifelink_gain(sd.dealer_player, sd.source_id, sd.damage);
				}
			}
		}

		int total_defender_damage = 0;
		for (const AttackerPlayerHit& hit : player_hits)
		{
			if (hit.target_ally_id != 0)
			{
				const SnapshotEntry* ally_entry = snap.find(hit.target_ally_id);
				if (ally_entry != nullptr && ally_entry->is_ally)
				{
					const DamageResult res = apply_damage_to_permanent(
						state, catalog, hit.target_ally_id, hit.controller, hit.amount,
						hit.source_def, false, true);
					if (res.dealt > 0 && hit.lifelink)
					{
						record_lifelink_gain(hit.controller, hit.attacker_id, res.dealt);
					}
				}
				continue;
			}
			const DamageResult res =
				apply_damage_to_player(state, defender, hit.controller, hit.amount, true);
			if (res.dealt > 0)
			{
				total_defender_damage += res.dealt;
				if (hit.lifelink)
				{
					record_lifelink_gain(hit.controller, hit.attacker_id, res.dealt);
				}
				combat_triggers.push_back(TriggerSource{hit.controller, hit.card_id,
														hit.attacker_id,
														TriggerEvent::when_deals_combat_damage});
			}
		}
		if (total_defender_damage > 0 && state.record_log)
		{
			append_log(state, player_label(defender) + " takes " +
								  std::to_string(total_defender_damage) + " combat damage");
		}

		for (std::size_t p = 0; p < 2; ++p)
		{
			if (life_gain[p] <= 0)
			{
				continue;
			}
			const int gain_player = static_cast<int>(p);
			if (lifegain_prevented(state, catalog, gain_player))
			{
				append_log(state, player_label(gain_player) + " lifegain prevented");
				continue;
			}
			state.players[p].life += life_gain[p];
			if (state.record_events)
			{
				MatchEvent ev;
				ev.kind = MatchEventKind::life_changed;
				ev.turn_number = state.turn_number;
				ev.phase = state.phase;
				ev.player = gain_player;
				ev.delta = life_gain[p];
				ev.new_life = state.players[p].life;
				ev.life_cause = LifeChangeCause::lifelink;
				if (!lifelink_sources[p].empty())
				{
					ev.source_permanent_id = lifelink_sources[p].front();
				}
				emit_event(state, std::move(ev));
			}
			const std::size_t event_count = std::max<std::size_t>(1, lifelink_sources[p].size());
			for (std::size_t i = 0; i < event_count; ++i)
			{
				collect_event_triggers_for_player(state, catalog, gain_player,
												  TriggerEvent::when_gains_life, combat_triggers);
			}
			if (state.record_log)
			{
				append_log(state, player_label(gain_player) + " gains " +
									  std::to_string(life_gain[p]) + " life (lifelink)");
			}
		}

		if (state.record_events)
		{
			MatchEvent ev;
			ev.kind = MatchEventKind::combat_step_resolved;
			ev.turn_number = state.turn_number;
			ev.phase = state.phase;
			ev.first_strike = first_strike_step;
			emit_event(state, std::move(ev));
		}

		run_state_based_actions_collect_triggers(state, catalog, combat_triggers);
		if (!match_over(state) && !combat_triggers.empty())
		{
			enqueue_triggers(state, catalog, combat_triggers);
			flush_pending_triggers(state, catalog);
		}
	}

	bool any_combat_creature_has_first_strike(const MatchState& state,
											  const CardCatalog& catalog) noexcept
	{
		const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
		for (const int id : state.combat.attackers)
		{
			const SnapshotEntry* entry = snap.find(id);
			if (entry == nullptr)
			{
				continue;
			}
			if (entry->keywords.has(Keyword::first_strike) ||
				entry->keywords.has(Keyword::double_strike))
			{
				return true;
			}
		}
		for (const BlockAssignment& block : state.combat.blocks)
		{
			const SnapshotEntry* entry = snap.find(block.blocker_id);
			if (entry == nullptr)
			{
				continue;
			}
			if (entry->keywords.has(Keyword::first_strike) ||
				entry->keywords.has(Keyword::double_strike))
			{
				return true;
			}
		}
		return false;
	}

	bool active_player_has_attacker(const MatchState& state, const CardCatalog& catalog) noexcept
	{
		const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
		for (const SnapshotEntry& entry : snap.entries())
		{
			if (snap.can_attack(state, entry))
			{
				return true;
			}
		}
		return false;
	}

	bool defender_has_legal_blocker(const MatchState& state, const CardCatalog& catalog) noexcept
	{
		const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
		const int defender = 1 - state.active_player;
		for (const int attacker_id : state.combat.attackers)
		{
			const SnapshotEntry* atk = snap.find(attacker_id);
			if (atk == nullptr)
			{
				continue;
			}
			const int needed = atk->keywords.has(Keyword::menace) ? 2 : 1;
			int legal_count = 0;
			for (const SnapshotEntry& entry : snap.entries())
			{
				if (entry.perm->controller == defender && snap.can_block_pair(entry, *atk))
				{
					++legal_count;
					if (legal_count >= needed)
					{
						return true;
					}
				}
			}
		}
		return false;
	}
} // namespace internal

namespace internal
{
	void preview_combat_outcomes_with_snapshot(const MatchState& state,
											   const BattlefieldSnapshot& initial_snap,
											   const CardCatalog& catalog,
											   std::span<const int> attackers,
											   std::span<const BlockAssignment> blocks,
											   std::vector<CombatOutcomePreview>& out_results,
											   CombatPreviewScratch& scratch)
	{
		using SimCreature = CombatPreviewScratch::SimCreature;
		using AttackerGroup = CombatPreviewScratch::AttackerGroup;

		out_results.resize(attackers.size());
		scratch.reset();

		const BattlefieldSnapshot* active_snap = &initial_snap;
		std::vector<int>& dead_ids = scratch.dead_ids;

		auto is_dead_id = [&dead_ids](int id) noexcept { return contains_id(dead_ids, id); };

		auto compute_lg_prevented = [&]() noexcept
		{
			std::array<bool, 2> prevented{false, false};
			for (const SnapshotEntry& entry : active_snap->entries())
			{
				if (entry.def == nullptr || entry.perm == nullptr ||
					is_dead_id(entry.perm->instance_id))
				{
					continue;
				}
				for (const StaticRuleDef& rule : entry.def->static_rules)
				{
					if (rule.prevent_opponent_lifegain)
					{
						const int opp = 1 - entry.perm->controller;
						if (opp == 0 || opp == 1)
						{
							prevented[static_cast<std::size_t>(opp)] = true;
						}
						break;
					}
				}
			}
			return prevented;
		};

		std::array<bool, 2> lg_prevented = compute_lg_prevented();
		const bool fs_already_resolved = (state.phase == Phase::combat_first_strike_damage) ||
										 !state.combat.dealt_first_strike.empty();

		using PreviewPreventionPool = CombatPreviewScratch::PreventionPool;
		using PendingLifelink = CombatPreviewScratch::PendingLifelink;
		using PreviewPlayerHit = CombatPreviewScratch::PreviewPlayerHit;

		std::vector<PreviewPreventionPool>& prevention_pools = scratch.prevention_pools;
		for (const Permanent& perm : state.battlefield)
		{
			if (perm.replacements.empty())
			{
				continue;
			}
			int host_id = 0;
			if (perm.attached_to != 0)
			{
				const CardDef* pdef = catalog.find(perm.card_id);
				if (pdef != nullptr && is_aura_card(*pdef))
				{
					host_id = perm.attached_to;
				}
			}
			for (const ReplacementDef& rep : perm.replacements)
			{
				if (rep.kind == ReplacementKind::prevent_next_damage && rep.amount > 0)
				{
					prevention_pools.push_back(
						PreviewPreventionPool{perm.instance_id, perm.controller, host_id,
											  rep.amount, rep.self_only, rep.controller_only});
				}
			}
		}

		auto is_pool_live = [&](const PreviewPreventionPool& pool) noexcept
		{
			return !is_dead_id(pool.holder_id) &&
				   (pool.attached_host_id == 0 || !is_dead_id(pool.attached_host_id));
		};

		auto consume_preview_prevention =
			[&](int target_perm_id, int target_controller, int amount) noexcept
		{
			if (amount <= 0 || prevention_pools.empty())
			{
				return amount;
			}
			int remaining_dmg = amount;
			// Match apply_non_shield_damage_prevention(..., allow_self_only = true)
			// by consuming the target permanent's own pools first (self_only and shared),
			// then shared !self_only pools on other live battlefield permanents.
			if (target_perm_id > 0)
			{
				for (PreviewPreventionPool& pool : prevention_pools)
				{
					if (remaining_dmg <= 0)
					{
						break;
					}
					if (pool.holder_id != target_perm_id || pool.amount <= 0)
					{
						continue;
					}
					const int absorbed = std::min(remaining_dmg, pool.amount);
					remaining_dmg -= absorbed;
					pool.amount -= absorbed;
				}
			}
			if (remaining_dmg > 0)
			{
				for (PreviewPreventionPool& pool : prevention_pools)
				{
					if (remaining_dmg <= 0)
					{
						break;
					}
					if (pool.holder_id == target_perm_id || pool.amount <= 0 || pool.self_only)
					{
						continue;
					}
					if (!is_pool_live(pool))
					{
						continue;
					}
					if (pool.controller_only && pool.controller != target_controller)
					{
						continue;
					}
					const int absorbed = std::min(remaining_dmg, pool.amount);
					remaining_dmg -= absorbed;
					pool.amount -= absorbed;
				}
			}
			return remaining_dmg;
		};

		std::vector<PendingLifelink>& pending_lifelink = scratch.pending_lifelink;

		struct PreviewAllyHit
		{
			std::size_t result_index = 0;
			int ally_id = 0;
			int amount = 0;
			bool lifelink = false;
			const CardDef* source_def = nullptr;
		};
		std::vector<PreviewAllyHit> ally_hits;
		struct SimAlly
		{
			int instance_id = 0;
			int loyalty = 0;
		};
		std::vector<SimAlly> sim_allies;
		auto find_or_add_sim_ally = [&](const SnapshotEntry& entry) -> SimAlly&
		{
			for (SimAlly& sa : sim_allies)
			{
				if (sa.instance_id == entry.perm->instance_id)
				{
					return sa;
				}
			}
			sim_allies.push_back(SimAlly{entry.perm->instance_id, entry.perm->loyalty_counters});
			return sim_allies.back();
		};

		std::vector<SimCreature>& sim_creatures = scratch.sim_creatures;
		sim_creatures.reserve(attackers.size() + blocks.size());

		auto find_sim = [&sim_creatures](int id) noexcept -> SimCreature*
		{
			for (SimCreature& c : sim_creatures)
			{
				if (c.instance_id == id)
				{
					return &c;
				}
			}
			return nullptr;
		};

		auto ensure_sim = [&](const SnapshotEntry& entry) -> SimCreature*
		{
			if (SimCreature* existing = find_sim(entry.perm->instance_id))
			{
				return existing;
			}
			SimCreature s;
			s.instance_id = entry.perm->instance_id;
			s.power = entry.power;
			s.toughness = entry.toughness;
			s.damage = entry.perm->damage;
			s.dt_marked = entry.perm->dealt_deathtouch_damage;
			s.keywords = entry.keywords;
			s.dealt_fs =
				fs_already_resolved && contains_id(state.combat.dealt_first_strike, s.instance_id);
			s.shield_counters = entry.perm->shield_counters;
			s.prevent_next_damage = 0;
			sim_creatures.push_back(s);
			return &sim_creatures.back();
		};

		std::vector<AttackerGroup>& groups = scratch.groups;
		groups.reserve(attackers.size());
		bool any_fs = false;

		for (std::size_t i = 0; i < attackers.size(); ++i)
		{
			const int attacker_id = attackers[i];
			CombatOutcomePreview& preview = out_results[i];
			preview.attacker_id = attacker_id;
			preview.blocker_ids.clear();
			preview.attacker_dies = false;
			preview.dead_blocker_ids.clear();
			preview.trample_damage_to_player = 0;
			preview.unblocked_damage_to_player = 0;
			preview.attacker_lifelink_gain = 0;
			preview.blocker_lifelink_gain = 0;
			preview.first_strike_player_damage = 0;
			preview.first_strike_blocker_lifelink_gain = 0;
			preview.has_double_strike = false;
			preview.strike_count = 0;
			preview.total_player_damage = 0;

			const SnapshotEntry* atk_entry = active_snap->find(attacker_id);
			if (atk_entry == nullptr || !atk_entry->is_creature)
			{
				continue;
			}
			const SimCreature* sim_atk = ensure_sim(*atk_entry);
			preview.has_double_strike = sim_atk->keywords.has(Keyword::double_strike);
			if (!fs_already_resolved && (sim_atk->keywords.has(Keyword::first_strike) ||
										 sim_atk->keywords.has(Keyword::double_strike)))
			{
				any_fs = true;
			}

			AttackerGroup group;
			group.result_index = i;
			group.attacker_id = attacker_id;
			for (const BlockAssignment& b : blocks)
			{
				if (b.attacker_id != attacker_id)
				{
					continue;
				}
				const SnapshotEntry* blk_entry = active_snap->find(b.blocker_id);
				if (blk_entry == nullptr || !blk_entry->is_creature)
				{
					continue;
				}
				preview.blocker_ids.push_back(b.blocker_id);
				group.add_blocker(b.blocker_id);
				const SimCreature* sim_blk = ensure_sim(*blk_entry);
				if (!fs_already_resolved && (sim_blk->keywords.has(Keyword::first_strike) ||
											 sim_blk->keywords.has(Keyword::double_strike)))
				{
					any_fs = true;
				}
			}
			group.was_blocked = !group.blocker_ids().empty() ||
								((state.combat.blockers_declared || fs_already_resolved) &&
								 contains_id(state.combat.blocked_attackers, attacker_id));
			groups.push_back(std::move(group));
		}

		auto aura_buff_attached_to = [](const BattlefieldSnapshot& cur_snap, int host_id) noexcept
		{
			for (const SnapshotEntry& e : cur_snap.entries())
			{
				if (e.is_aura && e.perm->attached_to == host_id && !e.def->static_buffs.empty())
				{
					return true;
				}
			}
			return false;
		};

		auto apply_step_sba_and_refresh = [&](bool fs_step)
		{
			std::vector<int>& shield_absorbed_ids = scratch.shield_absorbed_ids;
			shield_absorbed_ids.clear();
			for (SimCreature& c : sim_creatures)
			{
				if (c.pending_damage > 0)
				{
					if (should_shield_absorb(c.shield_counters,
											 c.keywords.has(Keyword::indestructible), c.damage,
											 c.pending_damage, c.pending_dt, c.toughness))
					{
						--c.shield_counters;
						shield_absorbed_ids.push_back(c.instance_id);
					}
					else
					{
						c.damage += c.pending_damage;
						if (c.pending_dt)
						{
							c.dt_marked = true;
						}
					}
					c.pending_damage = 0;
					c.pending_dt = false;
				}
			}

			for (const PendingLifelink& pl : pending_lifelink)
			{
				if (!contains_id(shield_absorbed_ids, pl.target_id))
				{
					CombatOutcomePreview& preview = out_results[pl.result_index];
					if (pl.is_attacker)
					{
						preview.attacker_lifelink_gain += pl.amount;
					}
					else
					{
						preview.blocker_lifelink_gain += pl.amount;
						if (fs_step)
						{
							preview.first_strike_blocker_lifelink_gain += pl.amount;
						}
					}
				}
			}
			pending_lifelink.clear();

			// Loop until fixed point so lord deaths cascade into toughness-based deaths
			// and surviving combatants receive refreshed static buffs before the next step.
			bool changed = true;
			bool any_stat_refresh = false;
			while (changed)
			{
				changed = false;
				bool need_rebuild = false;
				for (const SnapshotEntry& entry : active_snap->entries())
				{
					if (!entry.is_creature)
					{
						continue;
					}
					const int id = entry.perm->instance_id;
					if (is_dead_id(id))
					{
						continue;
					}
					SimCreature* sim = find_sim(id);
					const int dmg = (sim != nullptr) ? sim->damage : entry.perm->damage;
					const bool dt =
						(sim != nullptr) ? sim->dt_marked : entry.perm->dealt_deathtouch_damage;
					const bool ind = entry.keywords.has(Keyword::indestructible);
					const bool lethal = (dmg >= entry.toughness || dt);
					if (entry.toughness <= 0)
					{
						dead_ids.push_back(id);
						if (sim != nullptr)
						{
							sim->dead = true;
						}
						if (!entry.def->static_buffs.empty() ||
							aura_buff_attached_to(*active_snap, id))
						{
							need_rebuild = true;
						}
					}
					else if (lethal && !ind)
					{
						if (sim != nullptr && sim->shield_counters > 0)
						{
							--sim->shield_counters;
							sim->damage = 0;
							sim->dt_marked = false;
						}
						else if (sim != nullptr || entry.perm->shield_counters <= 0)
						{
							dead_ids.push_back(id);
							if (sim != nullptr)
							{
								sim->dead = true;
							}
							if (!entry.def->static_buffs.empty() ||
								aura_buff_attached_to(*active_snap, id))
							{
								need_rebuild = true;
							}
						}
					}
				}
				for (const SimAlly& sa : sim_allies)
				{
					if (sa.loyalty > 0 || is_dead_id(sa.instance_id))
					{
						continue;
					}
					dead_ids.push_back(sa.instance_id);
					if (const SnapshotEntry* ally_entry = active_snap->find(sa.instance_id);
						ally_entry != nullptr && ally_entry->def != nullptr &&
						!ally_entry->def->static_buffs.empty())
					{
						need_rebuild = true;
					}
				}
				for (SimCreature& c : sim_creatures)
				{
					if (!c.dead)
					{
						c.dt_marked = false;
					}
				}
				if (need_rebuild)
				{
					scratch.rebuilt_snap =
						BattlefieldSnapshot::build_excluding(state, catalog, dead_ids);
					active_snap = &scratch.rebuilt_snap;
					any_stat_refresh = true;
					changed = true;
				}
			}

			if (any_stat_refresh)
			{
				for (SimCreature& c : sim_creatures)
				{
					if (c.dead)
					{
						continue;
					}
					const SnapshotEntry* entry = active_snap->find(c.instance_id);
					if (entry != nullptr)
					{
						c.power = entry->power;
						c.toughness = entry->toughness;
						c.keywords = entry->keywords;
					}
				}
			}

			lg_prevented = compute_lg_prevented();
		};

		std::vector<SimCreature*>& alive_blks = scratch.alive_blks;

		auto run_step = [&](bool fs_step)
		{
			auto participates = [fs_step](const SimCreature& c) noexcept
			{
				if (c.dead)
				{
					return false;
				}
				return combat_step_participates(c.keywords, c.dealt_fs, fs_step);
			};

			std::vector<PreviewPlayerHit>& player_hits = scratch.player_hits;
			player_hits.clear();
			ally_hits.clear();
			const int defender = 1 - state.active_player;

			// Attackers assign damage simultaneously across all combat groups.
			for (const AttackerGroup& group : groups)
			{
				SimCreature* sim_atk = find_sim(group.attacker_id);
				if (sim_atk == nullptr || !participates(*sim_atk))
				{
					continue;
				}
				if (fs_step)
				{
					sim_atk->dealt_fs = true;
				}
				CombatOutcomePreview& preview = out_results[group.result_index];
				++preview.strike_count;
				if (sim_atk->power <= 0)
				{
					continue;
				}
				const SnapshotEntry* atk_meta = active_snap->find(group.attacker_id);
				const int atk_ctrl =
					(atk_meta != nullptr) ? atk_meta->perm->controller : state.active_player;
				const bool has_dt = sim_atk->keywords.has(Keyword::deathtouch);
				const bool has_trample = sim_atk->keywords.has(Keyword::trample);
				const bool has_ll = sim_atk->keywords.has(Keyword::lifelink) &&
									!lg_prevented[static_cast<std::size_t>(atk_ctrl)];

				alive_blks.clear();
				if (group.was_blocked)
				{
					for (const int blk_id : group.blocker_ids())
					{
						SimCreature* sim_blk = find_sim(blk_id);
						if (sim_blk != nullptr && !sim_blk->dead)
						{
							alive_blks.push_back(sim_blk);
						}
					}
				}

				assign_attacker_combat_damage(
					sim_atk->power, group.was_blocked, has_dt, has_trample,
					std::span<SimCreature* const>(alive_blks), [](SimCreature* b) noexcept
					{ return BlockerDamageStats{b->toughness, b->damage, b->dt_marked}; },
					[&](SimCreature* b, int assign)
					{
						const SnapshotEntry* blk_meta = active_snap->find(b->instance_id);
						const bool prot =
							(blk_meta != nullptr && atk_meta != nullptr &&
							 source_matches_protection(blk_meta->protection_colors, atk_meta->def));
						int dealt = prot ? 0 : assign;
						if (dealt > 0)
						{
							const int blk_ctrl = (blk_meta != nullptr) ? blk_meta->perm->controller
																	   : (1 - state.active_player);
							dealt = consume_preview_prevention(b->instance_id, blk_ctrl, dealt);
						}
						if (dealt > 0)
						{
							b->pending_damage += dealt;
							if (has_dt)
							{
								b->pending_dt = true;
							}
							if (has_ll)
							{
								pending_lifelink.push_back(PendingLifelink{
									b->instance_id, group.result_index, true, dealt});
							}
						}
					},
					[&](int hit_amount, bool trample)
					{
						const int ally_id = attacker_target_ally(state.combat, group.attacker_id);
						if (ally_id != 0)
						{
							ally_hits.push_back(PreviewAllyHit{group.result_index, ally_id,
															   hit_amount, has_ll,
															   atk_meta ? atk_meta->def : nullptr});
							return;
						}
						player_hits.push_back(
							PreviewPlayerHit{group.result_index, hit_amount, trample, has_ll});
					});
			}

			// Blockers assign damage simultaneously in blocks declaration order,
			// matching resolve_combat_damage_step() for shared prevention pools.
			for (const BlockAssignment& block : blocks)
			{
				const AttackerGroup* group = nullptr;
				for (const AttackerGroup& candidate : groups)
				{
					if (candidate.attacker_id == block.attacker_id)
					{
						group = &candidate;
						break;
					}
				}
				if (group == nullptr)
				{
					continue;
				}
				const std::span<const int> blk_ids = group->blocker_ids();
				if (std::find(blk_ids.begin(), blk_ids.end(), block.blocker_id) == blk_ids.end())
				{
					continue;
				}
				SimCreature* sim_atk = find_sim(block.attacker_id);
				if (sim_atk == nullptr || sim_atk->dead)
				{
					continue;
				}
				SimCreature* sim_blk = find_sim(block.blocker_id);
				if (sim_blk == nullptr || !participates(*sim_blk))
				{
					continue;
				}
				if (fs_step)
				{
					sim_blk->dealt_fs = true;
				}
				if (sim_blk->power > 0)
				{
					const SnapshotEntry* blk_meta = active_snap->find(block.blocker_id);
					const SnapshotEntry* atk_meta = active_snap->find(block.attacker_id);
					const bool prot =
						(blk_meta != nullptr && atk_meta != nullptr &&
						 source_matches_protection(atk_meta->protection_colors, blk_meta->def));
					int dealt = prot ? 0 : sim_blk->power;
					if (dealt > 0)
					{
						const int atk_ctrl = (atk_meta != nullptr) ? atk_meta->perm->controller
																   : state.active_player;
						dealt = consume_preview_prevention(block.attacker_id, atk_ctrl, dealt);
					}
					if (dealt > 0)
					{
						sim_atk->pending_damage += dealt;
						if (sim_blk->keywords.has(Keyword::deathtouch))
						{
							sim_atk->pending_dt = true;
						}
						if (sim_blk->keywords.has(Keyword::lifelink))
						{
							const int blk_ctrl = (blk_meta != nullptr) ? blk_meta->perm->controller
																	   : (1 - state.active_player);
							if (!lg_prevented[static_cast<std::size_t>(blk_ctrl)])
							{
								pending_lifelink.push_back(PendingLifelink{
									block.attacker_id, group->result_index, false, dealt});
							}
						}
					}
				}
			}

			// Resolve attacker-to-ally hits after creature-to-creature prevention,
			// matching resolve_combat_damage_step() and apply_damage_to_permanent().
			for (const PreviewAllyHit& hit : ally_hits)
			{
				if (is_dead_id(hit.ally_id))
				{
					continue;
				}
				const SnapshotEntry* ally_entry = active_snap->find(hit.ally_id);
				if (ally_entry == nullptr || !ally_entry->is_ally)
				{
					continue;
				}
				const bool prot =
					source_matches_protection(ally_entry->protection_colors, hit.source_def);
				if (prot)
				{
					continue;
				}
				const int dealt =
					consume_preview_prevention(hit.ally_id, ally_entry->perm->controller, hit.amount);
				if (dealt <= 0)
				{
					continue;
				}
				SimAlly& sa = find_or_add_sim_ally(*ally_entry);
				sa.loyalty = std::max(0, sa.loyalty - dealt);
				if (hit.lifelink)
				{
					out_results[hit.result_index].attacker_lifelink_gain += dealt;
				}
			}

			// Resolve attacker-to-player hits after creature-to-creature prevention,
			// matching resolve_combat_damage_step() and apply_damage_to_player().
			for (const PreviewPlayerHit& hit : player_hits)
			{
				const int dealt = consume_preview_prevention(0, defender, hit.amount);
				if (dealt <= 0)
				{
					continue;
				}
				CombatOutcomePreview& preview = out_results[hit.result_index];
				if (hit.trample)
				{
					preview.trample_damage_to_player += dealt;
				}
				else
				{
					preview.unblocked_damage_to_player += dealt;
				}
				if (fs_step)
				{
					preview.first_strike_player_damage += dealt;
				}
				if (hit.lifelink)
				{
					preview.attacker_lifelink_gain += dealt;
				}
			}

			apply_step_sba_and_refresh(fs_step);
		};

		if (!state.combat.prevent_combat_damage)
		{
			if (any_fs)
			{
				run_step(true);
			}
			run_step(false);
		}

		for (const AttackerGroup& group : groups)
		{
			CombatOutcomePreview& preview = out_results[group.result_index];
			const SimCreature* sim_atk = find_sim(group.attacker_id);
			preview.attacker_dies = (sim_atk != nullptr && sim_atk->dead);
			preview.total_player_damage =
				preview.unblocked_damage_to_player + preview.trample_damage_to_player;
			for (const int blk_id : group.blocker_ids())
			{
				const SimCreature* sim_blk = find_sim(blk_id);
				if (sim_blk != nullptr && sim_blk->dead)
				{
					preview.dead_blocker_ids.push_back(blk_id);
				}
			}
		}
	}

	void preview_combat_outcomes_with_snapshot(const MatchState& state,
											   const BattlefieldSnapshot& initial_snap,
											   const CardCatalog& catalog,
											   std::span<const int> attackers,
											   std::span<const BlockAssignment> blocks,
											   std::vector<CombatOutcomePreview>& out_results)
	{
		CombatPreviewScratch scratch;
		preview_combat_outcomes_with_snapshot(state, initial_snap, catalog, attackers, blocks,
											  out_results, scratch);
	}
} // namespace internal

std::vector<CombatOutcomePreview> preview_combat_outcomes(const MatchState& state,
														  const CardCatalog& catalog,
														  std::span<const int> attackers,
														  std::span<const BlockAssignment> blocks)
{
	const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
	std::vector<CombatOutcomePreview> results;
	preview_combat_outcomes_with_snapshot(state, snap, catalog, attackers, blocks, results);
	return results;
}

int attacker_target_ally(const CombatState& combat, int attacker_id) noexcept
{
	for (const AttackerTarget& t : combat.attacker_ally_targets)
	{
		if (t.attacker_id == attacker_id)
		{
			return t.ally_perm_id;
		}
	}
	return 0;
}

bool declare_attackers(MatchState& state, const CardCatalog& catalog, int player,
					   std::span<const int> attacker_ids)
{
	return declare_attackers(state, catalog, player, attacker_ids, {});
}

bool declare_attackers(MatchState& state, const CardCatalog& catalog, int player,
					   std::span<const int> attacker_ids,
					   std::span<const AttackerTarget> ally_targets)
{
	validate_player_index(player);
	if (!needs_attacker_declaration(state) || player != state.active_player)
	{
		return false;
	}

	const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
	std::vector<int> seen;
	seen.reserve(attacker_ids.size());
	for (const int id : attacker_ids)
	{
		if (contains_id(seen, id))
		{
			return false;
		}
		const SnapshotEntry* entry = snap.find(id);
		if (entry == nullptr || !snap.can_attack(state, *entry))
		{
			return false;
		}
		seen.push_back(id);
	}

	const int defender = 1 - player;
	std::vector<AttackerTarget> validated_targets;
	validated_targets.reserve(ally_targets.size());
	for (const AttackerTarget& target : ally_targets)
	{
		if (!contains_id(seen, target.attacker_id))
		{
			return false;
		}
		for (const AttackerTarget& prev : validated_targets)
		{
			if (prev.attacker_id == target.attacker_id)
			{
				return false;
			}
		}
		if (target.ally_perm_id != 0)
		{
			const SnapshotEntry* ally = snap.find(target.ally_perm_id);
			if (ally == nullptr || !ally->is_ally || ally->perm->controller != defender)
			{
				return false;
			}
			validated_targets.push_back(target);
		}
	}

	const int pre_turn = state.turn_number;
	const Phase pre_phase = state.phase;
	clear_all_undo_state(state);
	clear_combat(state);
	for (const int id : seen)
	{
		const SnapshotEntry* entry = snap.find(id);
		if (entry != nullptr && !entry->keywords.has(Keyword::vigilance))
		{
			if (Permanent* perm = find_permanent(state, id))
			{
				perm->tapped = true;
			}
		}
	}

	state.combat.attackers = std::move(seen);
	state.combat.attacker_ally_targets = std::move(validated_targets);
	state.combat.attackers_declared = true;
	state.consecutive_passes = 0;
	state.priority_player = state.active_player;

	if (state.combat.attackers.empty())
	{
		clear_combat(state);
		clear_mana_pools(state);
		state.phase = Phase::main_2;
	}
	else
	{
		std::vector<TriggerSource> attacked;
		for (const int id : state.combat.attackers)
		{
			const Permanent* perm = find_permanent(state, id);
			if (perm != nullptr)
			{
				attacked.push_back(TriggerSource{perm->controller, perm->card_id, perm->instance_id,
												 TriggerEvent::when_attacks});
			}
		}
		enqueue_triggers(state, catalog, attacked);
		flush_pending_triggers(state, catalog);
	}
	MatchCommand cmd;
	cmd.turn_number = pre_turn;
	cmd.phase = pre_phase;
	cmd.kind = CommandKind::declare_attackers;
	cmd.player = player;
	cmd.attacker_ids = {attacker_ids.begin(), attacker_ids.end()};
	cmd.attacker_ally_targets = state.combat.attacker_ally_targets;
	record_command(state, std::move(cmd));
	return true;
}

bool declare_blockers(MatchState& state, const CardCatalog& catalog, int player,
					  std::span<const BlockAssignment> blocks)
{
	validate_player_index(player);
	if (!needs_blocker_declaration(state) || player != (1 - state.active_player))
	{
		return false;
	}

	const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
	const int defender = 1 - state.active_player;
	std::vector<int> used_blockers;
	used_blockers.reserve(blocks.size());
	for (const BlockAssignment& block : blocks)
	{
		if (contains_id(used_blockers, block.blocker_id) ||
			!contains_id(state.combat.attackers, block.attacker_id))
		{
			return false;
		}
		const SnapshotEntry* blocker = snap.find(block.blocker_id);
		const SnapshotEntry* attacker = snap.find(block.attacker_id);
		if (blocker == nullptr || attacker == nullptr || blocker->perm->controller != defender ||
			!snap.can_block_pair(*blocker, *attacker))
		{
			return false;
		}
		used_blockers.push_back(block.blocker_id);
	}

	// Menace rule: any attacker with menace must be blocked by 0 or >= 2 creatures.
	for (const int attacker_id : state.combat.attackers)
	{
		const SnapshotEntry* atk = snap.find(attacker_id);
		if (atk == nullptr || !atk->keywords.has(Keyword::menace))
		{
			continue;
		}
		int blocker_count = 0;
		for (const BlockAssignment& block : blocks)
		{
			if (block.attacker_id == attacker_id)
			{
				++blocker_count;
			}
		}
		if (blocker_count == 1)
		{
			return false;
		}
	}

	const int pre_turn = state.turn_number;
	const Phase pre_phase = state.phase;
	clear_all_undo_state(state);
	state.combat.blocks.assign(blocks.begin(), blocks.end());
	state.combat.blocked_attackers.clear();
	for (const BlockAssignment& block : state.combat.blocks)
	{
		if (!contains_id(state.combat.blocked_attackers, block.attacker_id))
		{
			state.combat.blocked_attackers.push_back(block.attacker_id);
		}
	}
	state.combat.blockers_declared = true;
	state.combat.unordered_attackers.clear();
	for (const int attacker_id : state.combat.blocked_attackers)
	{
		int blocker_count = 0;
		for (const BlockAssignment& block : state.combat.blocks)
		{
			if (block.attacker_id == attacker_id)
			{
				++blocker_count;
			}
		}
		if (blocker_count >= 2)
		{
			state.combat.unordered_attackers.push_back(attacker_id);
		}
	}
	state.combat.blocker_order_declared = state.combat.unordered_attackers.empty();
	state.consecutive_passes = 0;
	state.priority_player = state.active_player;
	if (state.combat.blocker_order_declared)
	{
		emit_post_blocker_triggers(state, catalog);
	}
	MatchCommand cmd;
	cmd.turn_number = pre_turn;
	cmd.phase = pre_phase;
	cmd.kind = CommandKind::declare_blockers;
	cmd.player = player;
	cmd.blocks = {blocks.begin(), blocks.end()};
	record_command(state, std::move(cmd));
	return true;
}

bool order_blockers(MatchState& state, const CardCatalog& catalog, int player, int attacker_id,
					std::span<const int> ordered_blocker_ids)
{
	validate_player_index(player);
	if (!needs_blocker_order(state) || player != state.active_player)
	{
		return false;
	}
	if (!contains_id(state.combat.blocked_attackers, attacker_id))
	{
		return false;
	}

	std::vector<std::size_t> slot_indices;
	std::vector<int> existing_blockers;
	for (std::size_t i = 0; i < state.combat.blocks.size(); ++i)
	{
		if (state.combat.blocks[i].attacker_id == attacker_id)
		{
			slot_indices.push_back(i);
			existing_blockers.push_back(state.combat.blocks[i].blocker_id);
		}
	}
	if (slot_indices.size() < 2 || ordered_blocker_ids.size() != existing_blockers.size())
	{
		return false;
	}

	// Ensure ordered_blocker_ids is an exact permutation of existing_blockers.
	std::vector<int> seen;
	seen.reserve(ordered_blocker_ids.size());
	for (const int bid : ordered_blocker_ids)
	{
		if (contains_id(seen, bid) || !contains_id(existing_blockers, bid))
		{
			return false;
		}
		seen.push_back(bid);
	}

	const int pre_turn = state.turn_number;
	const Phase pre_phase = state.phase;
	clear_all_undo_state(state);
	for (std::size_t i = 0; i < slot_indices.size(); ++i)
	{
		state.combat.blocks[slot_indices[i]].blocker_id = ordered_blocker_ids[i];
	}
	state.combat.unordered_attackers.erase(std::remove(state.combat.unordered_attackers.begin(),
													   state.combat.unordered_attackers.end(),
													   attacker_id),
										   state.combat.unordered_attackers.end());
	if (state.combat.unordered_attackers.empty())
	{
		state.combat.blocker_order_declared = true;
		state.consecutive_passes = 0;
		state.priority_player = state.active_player;
		emit_post_blocker_triggers(state, catalog);
	}
	MatchCommand cmd;
	cmd.turn_number = pre_turn;
	cmd.phase = pre_phase;
	cmd.kind = CommandKind::order_blockers;
	cmd.player = player;
	cmd.permanent_id = attacker_id;
	cmd.ordered_blocker_ids = {ordered_blocker_ids.begin(), ordered_blocker_ids.end()};
	record_command(state, std::move(cmd));
	return true;
}

bool order_blockers(MatchState& state, const CardCatalog& catalog, int player,
					std::span<const BlockAssignment> ordered_blocks)
{
	validate_player_index(player);
	if (!needs_blocker_order(state) || player != state.active_player)
	{
		return false;
	}
	if (ordered_blocks.size() != state.combat.blocks.size())
	{
		return false;
	}

	std::vector<bool> matched(state.combat.blocks.size(), false);
	for (const BlockAssignment& candidate : ordered_blocks)
	{
		bool found = false;
		for (std::size_t i = 0; i < state.combat.blocks.size(); ++i)
		{
			if (!matched[i] && state.combat.blocks[i] == candidate)
			{
				matched[i] = true;
				found = true;
				break;
			}
		}
		if (!found)
		{
			return false;
		}
	}

	const int pre_turn = state.turn_number;
	const Phase pre_phase = state.phase;
	clear_all_undo_state(state);
	state.combat.blocks.assign(ordered_blocks.begin(), ordered_blocks.end());
	state.combat.unordered_attackers.clear();
	state.combat.blocker_order_declared = true;
	state.consecutive_passes = 0;
	state.priority_player = state.active_player;
	emit_post_blocker_triggers(state, catalog);
	MatchCommand cmd;
	cmd.turn_number = pre_turn;
	cmd.phase = pre_phase;
	cmd.kind = CommandKind::order_blockers;
	cmd.player = player;
	cmd.blocks = {ordered_blocks.begin(), ordered_blocks.end()};
	record_command(state, std::move(cmd));
	return true;
}

void check_state_based_actions(MatchState& state)
{
	if (match_over(state))
	{
		return;
	}

	const bool p0_lost = state.players[0].life <= 0 || state.players[0].lost_by_empty_draw;
	const bool p1_lost = state.players[1].life <= 0 || state.players[1].lost_by_empty_draw;

	if (p0_lost && p1_lost)
	{
		state.is_draw = true;
		clear_all_undo_state(state);
		emit_match_ended_event(state);
	}
	else if (p0_lost)
	{
		state.winner = 1;
		clear_all_undo_state(state);
		emit_match_ended_event(state);
	}
	else if (p1_lost)
	{
		state.winner = 0;
		clear_all_undo_state(state);
		emit_match_ended_event(state);
	}
}

namespace internal
{
	// Defined in rules/match_effects.cpp; forward-declared locally while
	// match_internal.h is outside this unit's edit allowlist.
	std::array<bool, 2> snapshot_non_self_exile_instead(const MatchState& state,
														const CardCatalog& catalog) noexcept;

	bool remove_permanent_from_battlefield(MatchState& state, const CardCatalog& catalog,
										   int perm_id, LeaveReason reason,
										   std::vector<TriggerSource>& out_triggers,
										   const char* log_suffix,
										   const std::vector<TriggerSource>* precomputed_watchers,
										   const std::array<bool, 2>* precomputed_exile_instead);

	void run_state_based_actions_collect_triggers(MatchState& state, const CardCatalog& catalog,
												  std::vector<TriggerSource>& out_triggers)
	{
		if (match_over(state))
		{
			return;
		}

		// Loop until fixed point: dying creatures detach Equipment / send Auras
		// to owner's graveyard, and detached Auras dropping off can kill creatures
		// whose effective toughness drops to <= 0 or <= damage.
		bool changed = true;
		bool any_changed = false;
		while (changed && !match_over(state))
		{
			changed = false;

			// Rule 704.5q: +1/+1 and -1/-1 counters annihilate before toughness checks.
			for (Permanent& perm : state.battlefield)
			{
				const int cancel = std::min(perm.plus_one_counters, perm.minus_one_counters);
				if (cancel > 0)
				{
					perm.plus_one_counters -= cancel;
					perm.minus_one_counters -= cancel;
					if (state.record_events)
					{
						MatchEvent ev;
						ev.kind = MatchEventKind::counter_changed;
						ev.turn_number = state.turn_number;
						ev.phase = state.phase;
						ev.perm_id = perm.instance_id;
						ev.delta = -cancel;
						emit_event(state, std::move(ev));
					}
					changed = true;
					any_changed = true;
				}
			}

			std::vector<TriggerSource> sweep_watchers;
			collect_any_creature_dies_triggers(state, catalog, sweep_watchers);
			const std::array<bool, 2> exile_snapshot =
				snapshot_non_self_exile_instead(state, catalog);

			// Evaluate all SBAs for this pass simultaneously against a single
			// pre-removal snapshot and exile_snapshot (CR 704.3). Newly-orphaned
			// Auras/Equipment are handled on the next loop pass with fresh snapshots.
			{
				const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
				std::vector<int> dead_ids;
				std::vector<int> dead_ally_ids;
				std::vector<int> shield_save_ids;
				std::vector<int> sacrifice_saga_ids;
				std::vector<int> detach_equip_ids;
				std::vector<int> drop_aura_ids;

				for (std::size_t i = state.battlefield.size(); i > 0; --i)
				{
					const Permanent& perm = state.battlefield[i - 1];
					const SnapshotEntry* entry = snap.find(perm.instance_id);
					if (entry == nullptr)
					{
						continue;
					}
					if (entry->is_ally)
					{
						if (perm.loyalty_counters <= 0)
						{
							dead_ally_ids.push_back(perm.instance_id);
						}
						continue;
					}
					if (!entry->is_creature)
					{
						continue;
					}
					const bool is_indestructible = entry->keywords.has(Keyword::indestructible);
					const bool lethal =
						(perm.damage >= entry->toughness || perm.dealt_deathtouch_damage);
					if (entry->toughness <= 0)
					{
						dead_ids.push_back(perm.instance_id);
					}
					else if (lethal && !is_indestructible)
					{
						if (perm.shield_counters > 0)
						{
							shield_save_ids.push_back(perm.instance_id);
						}
						else
						{
							dead_ids.push_back(perm.instance_id);
						}
					}
				}

				for (std::size_t i = state.battlefield.size(); i > 0; --i)
				{
					const Permanent& perm = state.battlefield[i - 1];
					const SnapshotEntry* entry = snap.find(perm.instance_id);
					const CardDef* def = (entry != nullptr) ? entry->def : nullptr;
					if (def == nullptr || !is_saga(*def))
					{
						continue;
					}
					const int max_ch = saga_max_chapter(*def);
					if (max_ch > 0 && perm.saga_lore_counters >= max_ch &&
						perm.saga_final_chapter_queued &&
						!has_pending_saga_chapter(state, perm.instance_id))
					{
						sacrifice_saga_ids.push_back(perm.instance_id);
					}
				}

				for (const Permanent& perm : state.battlefield)
				{
					if (perm.attached_to == 0)
					{
						continue;
					}
					const SnapshotEntry* att_entry = snap.find(perm.instance_id);
					if (att_entry == nullptr || att_entry->def == nullptr ||
						(!att_entry->is_equipment && !att_entry->is_aura))
					{
						continue;
					}
					const SnapshotEntry* host_entry = snap.find(perm.attached_to);
					const bool host_is_creature =
						(host_entry != nullptr && host_entry->is_creature);
					const bool protected_from_att =
						host_is_creature &&
						source_matches_protection(host_entry->protection_colors, att_entry->def);
					if (!host_is_creature || protected_from_att)
					{
						if (att_entry->is_equipment)
						{
							detach_equip_ids.push_back(perm.instance_id);
						}
						else if (att_entry->is_aura)
						{
							drop_aura_ids.push_back(perm.instance_id);
						}
					}
				}

				for (const int sid : shield_save_ids)
				{
					if (Permanent* perm = find_permanent(state, sid))
					{
						--perm->shield_counters;
						perm->damage = 0;
						perm->dealt_deathtouch_damage = false;
						if (state.record_log)
						{
							append_log(state, card_label(catalog, perm->card_id) +
												  " shield absorbs lethal damage");
						}
						if (state.record_events)
						{
							MatchEvent ev;
							ev.kind = MatchEventKind::damage_dealt;
							ev.turn_number = state.turn_number;
							ev.phase = state.phase;
							ev.target_kind = TargetKind::permanent;
							ev.target_id = sid;
							ev.amount = 0;
							ev.prevented_by_shield = true;
							emit_event(state, std::move(ev));
						}
						changed = true;
						any_changed = true;
					}
				}
				for (const int did : dead_ids)
				{
					if (remove_permanent_from_battlefield(state, catalog, did,
														  LeaveReason::sba_toughness, out_triggers,
														  "dies", &sweep_watchers, &exile_snapshot))
					{
						changed = true;
						any_changed = true;
					}
				}
				for (const int aid : dead_ally_ids)
				{
					if (remove_permanent_from_battlefield(state, catalog, aid,
														  LeaveReason::sba_loyalty, out_triggers,
														  "loyalty depleted", nullptr,
														  &exile_snapshot))
					{
						changed = true;
						any_changed = true;
					}
				}
				for (const int saga_id : sacrifice_saga_ids)
				{
					if (remove_permanent_from_battlefield(
							state, catalog, saga_id, LeaveReason::sba_saga, out_triggers,
							"sacrificed (final chapter)", nullptr, &exile_snapshot))
					{
						changed = true;
						any_changed = true;
					}
				}
				for (const int eid : detach_equip_ids)
				{
					if (Permanent* perm = find_permanent(state, eid))
					{
						const int prev_host = perm->attached_to;
						perm->attached_to = 0;
						if (state.record_log)
						{
							append_log(state, card_label(catalog, perm->card_id) + " detaches");
						}
						if (state.record_events)
						{
							MatchEvent ev;
							ev.kind = MatchEventKind::attachment_changed;
							ev.turn_number = state.turn_number;
							ev.phase = state.phase;
							ev.attachment_id = eid;
							ev.host_id = prev_host;
							ev.attached = false;
							emit_event(state, std::move(ev));
						}
						changed = true;
						any_changed = true;
					}
				}
				for (const int aid : drop_aura_ids)
				{
					if (remove_permanent_from_battlefield(
							state, catalog, aid, LeaveReason::sba_aura, out_triggers,
							"goes to graveyard", nullptr, &exile_snapshot))
					{
						changed = true;
						any_changed = true;
					}
				}
			}
			// CR 704.5h: deathtouch damage is lethal only once per SBA check;
			// surviving permanents clear the flag before the next check.
			for (Permanent& perm : state.battlefield)
			{
				perm.dealt_deathtouch_damage = false;
			}
		}

		if (any_changed)
		{
			clear_all_undo_state(state);
		}
		check_state_based_actions(state);
	}
} // namespace internal

void check_state_based_actions(MatchState& state, const CardCatalog& catalog)
{
	if (match_over(state))
	{
		return;
	}
	const bool had_pending_sac = (state.pending_sacrifice() != nullptr);
	std::vector<TriggerSource> died;
	run_state_based_actions_collect_triggers(state, catalog, died);
	if (!match_over(state) && !died.empty())
	{
		enqueue_triggers(state, catalog, died);
	}
	reconcile_pending_sacrifice_after_sba(state, catalog);
	if (!match_over(state) && !has_mid_resolution_choice(state) &&
		(!died.empty() || had_pending_sac) && !state.pending_triggers.empty())
	{
		flush_pending_triggers(state, catalog);
	}
}
} // namespace manaclub::rules
