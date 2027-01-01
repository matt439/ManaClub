#include "rules/internal/match_internal.h"
#include "rules/match.h"
#include <algorithm>
#include <array>
#include <utility>

namespace manaclub::rules
{
	using namespace internal;

	namespace internal
	{
		void resolve_combat_damage_step(
			MatchState& state,
			const CardCatalog& catalog,
			bool first_strike_step)
		{
			struct DamageEntry
			{
				int instance_id = 0;
				int damage = 0;
				bool deathtouch = false;
			};

			std::vector<DamageEntry> perm_damage;
			std::array<int, 2> player_damage{};
			std::array<int, 2> life_gain{};
			std::vector<TriggerSource> combat_triggers;

			auto add_perm_damage = [&perm_damage](int id, int amount, bool deathtouch)
			{
				if (amount <= 0)
				{
					return;
				}
				for (DamageEntry& entry : perm_damage)
				{
					if (entry.instance_id == id)
					{
						entry.damage += amount;
						if (deathtouch)
						{
							entry.deathtouch = true;
						}
						return;
					}
				}
				perm_damage.push_back(DamageEntry{ id, amount, deathtouch });
			};

			const int defender = 1 - state.active_player;
			const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);

			auto participates_in_step = [&state, first_strike_step](
				const SnapshotEntry& entry) noexcept
			{
				if (first_strike_step)
				{
					return entry.keywords.has(Keyword::first_strike) ||
						entry.keywords.has(Keyword::double_strike);
				}
				return entry.keywords.has(Keyword::double_strike) ||
					!contains_id(state.combat.dealt_first_strike, entry.perm->instance_id);
			};

			std::vector<int> dealt_now;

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
				if (!was_blocked)
				{
					player_damage[static_cast<std::size_t>(defender)] += power;
					if (has_lifelink)
					{
						life_gain[static_cast<std::size_t>(atk->controller)] += power;
					}
					combat_triggers.push_back(TriggerSource{
						atk->controller,
						atk->card_id,
						atk->instance_id,
						TriggerEvent::when_deals_combat_damage });
					continue;
				}

				// Gather surviving blockers assigned to this attacker in declaration order.
				std::vector<const SnapshotEntry*> surviving_blockers;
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

				// Blocked attacker whose blockers all left combat deals 0 damage to defender,
				// unless it has trample (assigns full power to defending player).
				if (surviving_blockers.empty())
				{
					if (has_trample)
					{
						player_damage[static_cast<std::size_t>(defender)] += power;
						if (has_lifelink)
						{
							life_gain[static_cast<std::size_t>(atk->controller)] += power;
						}
						combat_triggers.push_back(TriggerSource{
							atk->controller,
							atk->card_id,
							atk->instance_id,
							TriggerEvent::when_deals_combat_damage });
					}
					continue;
				}

				int remaining = power;
				for (std::size_t i = 0; i < surviving_blockers.size() && remaining > 0; ++i)
				{
					const SnapshotEntry* blk_entry = surviving_blockers[i];
					const Permanent* blk = blk_entry->perm;

					const bool is_last = (i + 1 == surviving_blockers.size());
					const int lethal_needed = lethal_damage_needed(
						has_deathtouch,
						blk_entry->toughness,
						blk->damage,
						blk->dealt_deathtouch_damage);

					const int assign = (has_trample || !is_last)
						? std::min(remaining, lethal_needed)
						: remaining;
					if (assign > 0)
					{
						add_perm_damage(blk->instance_id, assign, has_deathtouch);
						if (has_lifelink)
						{
							life_gain[static_cast<std::size_t>(atk->controller)] += assign;
						}
						remaining -= assign;
					}
				}
				if (has_trample && remaining > 0)
				{
					player_damage[static_cast<std::size_t>(defender)] += remaining;
					if (has_lifelink)
					{
						life_gain[static_cast<std::size_t>(atk->controller)] += remaining;
					}
					combat_triggers.push_back(TriggerSource{
						atk->controller,
						atk->card_id,
						atk->instance_id,
						TriggerEvent::when_deals_combat_damage });
				}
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
					add_perm_damage(
						atk_entry->perm->instance_id,
						power,
						blk_kw.has(Keyword::deathtouch));
					if (blk_kw.has(Keyword::lifelink))
					{
						life_gain[static_cast<std::size_t>(blk->controller)] += power;
					}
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

			for (const DamageEntry& entry : perm_damage)
			{
				Permanent* perm = find_permanent(state, entry.instance_id);
				if (perm != nullptr)
				{
					perm->damage += entry.damage;
					if (entry.deathtouch)
					{
						perm->dealt_deathtouch_damage = true;
					}
					// Damage dealt to a permanent came from the opposing player's creatures.
					const int dealer = 1 - perm->controller;
					state.total_damage_dealt[static_cast<std::size_t>(dealer)] += entry.damage;
				}
			}

			for (std::size_t p = 0; p < 2; ++p)
			{
				if (player_damage[p] > 0)
				{
					state.players[p].life -= player_damage[p];
					state.total_damage_dealt[1 - p] += player_damage[p];
					if (state.record_log)
					{
						append_log(state,
							player_label(static_cast<int>(p)) + " takes " +
							std::to_string(player_damage[p]) + " combat damage");
					}
				}
				if (life_gain[p] > 0)
				{
					const bool prevented = lifegain_prevented(state, catalog, static_cast<int>(p));
					grant_life(state, catalog, static_cast<int>(p), life_gain[p], combat_triggers);
					if (state.record_log && !prevented)
					{
						append_log(state,
							player_label(static_cast<int>(p)) + " gains " +
							std::to_string(life_gain[p]) + " life (lifelink)");
					}
				}
			}

			check_state_based_actions(state, catalog);
			if (!match_over(state) && !combat_triggers.empty())
			{
				enqueue_triggers(state, catalog, combat_triggers);
				flush_pending_triggers(state, catalog);
			}
		}

		bool any_combat_creature_has_first_strike(
			const MatchState& state,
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

		bool active_player_has_attacker(
			const MatchState& state,
			const CardCatalog& catalog) noexcept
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

		bool defender_has_legal_blocker(
			const MatchState& state,
			const CardCatalog& catalog) noexcept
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
				for (const SnapshotEntry& entry : snap.entries())
				{
					if (entry.perm->controller == defender &&
						snap.can_block_pair(entry, *atk))
					{
						return true;
					}
				}
			}
			return false;
		}
	}

	namespace internal
	{
		void preview_combat_outcomes_with_snapshot(
			const MatchState& state,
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
			const std::array<bool, 2> lg_prevented{
				lifegain_prevented(state, catalog, 0),
				lifegain_prevented(state, catalog, 1)
			};
			const bool fs_already_resolved =
				(state.phase == Phase::combat_first_strike_damage) ||
				!state.combat.dealt_first_strike.empty();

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
				s.dealt_fs = fs_already_resolved &&
					contains_id(state.combat.dealt_first_strike, s.instance_id);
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
				if (!fs_already_resolved &&
					(sim_atk->keywords.has(Keyword::first_strike) ||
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
					if (!fs_already_resolved &&
						(sim_blk->keywords.has(Keyword::first_strike) ||
							sim_blk->keywords.has(Keyword::double_strike)))
					{
						any_fs = true;
					}
				}
				group.was_blocked = !group.blocker_ids().empty() ||
					(fs_already_resolved && contains_id(state.combat.blocked_attackers, attacker_id));
				groups.push_back(std::move(group));
			}

			std::vector<int>& dead_ids = scratch.dead_ids;

			auto is_dead_id = [&dead_ids](int id) noexcept
			{
				return contains_id(dead_ids, id);
			};

			auto aura_buff_attached_to = [](
				const BattlefieldSnapshot& cur_snap,
				int host_id) noexcept
			{
				for (const SnapshotEntry& e : cur_snap.entries())
				{
					if (e.is_aura &&
						e.perm->attached_to == host_id &&
						!e.def->static_buffs.empty())
					{
						return true;
					}
				}
				return false;
			};

			auto apply_step_sba_and_refresh = [&]()
			{
				for (SimCreature& c : sim_creatures)
				{
					if (c.pending_damage > 0)
					{
						c.damage += c.pending_damage;
						if (c.pending_dt)
						{
							c.dt_marked = true;
						}
						c.pending_damage = 0;
						c.pending_dt = false;
					}
				}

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
						const bool dt = (sim != nullptr) ? sim->dt_marked : entry.perm->dealt_deathtouch_damage;
						const bool ind = entry.keywords.has(Keyword::indestructible);
						const bool lethal = (dmg >= entry.toughness || dt);
						if (entry.toughness <= 0 || (lethal && !ind))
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
					if (need_rebuild)
					{
						scratch.rebuilt_snap = BattlefieldSnapshot::build_excluding(state, catalog, dead_ids);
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
					if (fs_step)
					{
						return c.keywords.has(Keyword::first_strike) ||
							c.keywords.has(Keyword::double_strike);
					}
					return c.keywords.has(Keyword::double_strike) || !c.dealt_fs;
				};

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
					const int atk_ctrl = (atk_meta != nullptr) ? atk_meta->perm->controller : state.active_player;
					const bool has_dt = sim_atk->keywords.has(Keyword::deathtouch);
					const bool has_trample = sim_atk->keywords.has(Keyword::trample);
					const bool has_ll = sim_atk->keywords.has(Keyword::lifelink) &&
						!lg_prevented[static_cast<std::size_t>(atk_ctrl)];

					if (!group.was_blocked)
					{
						preview.unblocked_damage_to_player += sim_atk->power;
						if (has_ll)
						{
							preview.attacker_lifelink_gain += sim_atk->power;
						}
						continue;
					}

					alive_blks.clear();
					for (const int blk_id : group.blocker_ids())
					{
						SimCreature* sim_blk = find_sim(blk_id);
						if (sim_blk != nullptr && !sim_blk->dead)
						{
							alive_blks.push_back(sim_blk);
						}
					}
					if (alive_blks.empty())
					{
						if (has_trample)
						{
							preview.trample_damage_to_player += sim_atk->power;
							if (has_ll)
							{
								preview.attacker_lifelink_gain += sim_atk->power;
							}
						}
						continue;
					}

					int remaining = sim_atk->power;
					for (std::size_t i = 0; i < alive_blks.size() && remaining > 0; ++i)
					{
						SimCreature* b = alive_blks[i];
						const bool is_last = (i + 1 == alive_blks.size());
						const int lethal = lethal_damage_needed(
							has_dt,
							b->toughness,
							b->damage,
							b->dt_marked);
						const int assign = (has_trample || !is_last)
							? std::min(remaining, lethal)
							: remaining;
						if (assign > 0)
						{
							b->pending_damage += assign;
							if (has_dt)
							{
								b->pending_dt = true;
							}
							if (has_ll)
							{
								preview.attacker_lifelink_gain += assign;
							}
							remaining -= assign;
						}
					}
					if (has_trample && remaining > 0)
					{
						preview.trample_damage_to_player += remaining;
						if (has_ll)
						{
							preview.attacker_lifelink_gain += remaining;
						}
					}
				}

				// Blockers assign damage simultaneously.
				for (const AttackerGroup& group : groups)
				{
					SimCreature* sim_atk = find_sim(group.attacker_id);
					if (sim_atk == nullptr || sim_atk->dead)
					{
						continue;
					}
					CombatOutcomePreview& preview = out_results[group.result_index];
					for (const int blk_id : group.blocker_ids())
					{
						SimCreature* sim_blk = find_sim(blk_id);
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
							sim_atk->pending_damage += sim_blk->power;
							if (sim_blk->keywords.has(Keyword::deathtouch))
							{
								sim_atk->pending_dt = true;
							}
							if (sim_blk->keywords.has(Keyword::lifelink))
							{
								const SnapshotEntry* blk_meta = active_snap->find(blk_id);
								const int blk_ctrl = (blk_meta != nullptr)
									? blk_meta->perm->controller
									: (1 - state.active_player);
								if (!lg_prevented[static_cast<std::size_t>(blk_ctrl)])
								{
									preview.blocker_lifelink_gain += sim_blk->power;
								}
							}
						}
					}
				}

				apply_step_sba_and_refresh();
			};

			if (any_fs)
			{
				run_step(true);
			}
			run_step(false);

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

		void preview_combat_outcomes_with_snapshot(
			const MatchState& state,
			const BattlefieldSnapshot& initial_snap,
			const CardCatalog& catalog,
			std::span<const int> attackers,
			std::span<const BlockAssignment> blocks,
			std::vector<CombatOutcomePreview>& out_results)
		{
			CombatPreviewScratch scratch;
			preview_combat_outcomes_with_snapshot(
				state, initial_snap, catalog, attackers, blocks, out_results, scratch);
		}
	}

	std::vector<CombatOutcomePreview> preview_combat_outcomes(
		const MatchState& state,
		const CardCatalog& catalog,
		std::span<const int> attackers,
		std::span<const BlockAssignment> blocks)
	{
		const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
		std::vector<CombatOutcomePreview> results;
		preview_combat_outcomes_with_snapshot(state, snap, catalog, attackers, blocks, results);
		return results;
	}

	bool declare_attackers(
		MatchState& state,
		const CardCatalog& catalog,
		int player,
		std::span<const int> attacker_ids)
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
					attacked.push_back(TriggerSource{
						perm->controller,
						perm->card_id,
						perm->instance_id,
						TriggerEvent::when_attacks });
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
		cmd.attacker_ids = { attacker_ids.begin(), attacker_ids.end() };
		record_command(state, std::move(cmd));
		return true;
	}

	bool declare_blockers(
		MatchState& state,
		const CardCatalog& catalog,
		int player,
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
			if (blocker == nullptr || attacker == nullptr ||
				blocker->perm->controller != defender ||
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
		cmd.blocks = { blocks.begin(), blocks.end() };
		record_command(state, std::move(cmd));
		return true;
	}

	bool order_blockers(
		MatchState& state,
		const CardCatalog& catalog,
		int player,
		int attacker_id,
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
		state.combat.unordered_attackers.erase(
			std::remove(
				state.combat.unordered_attackers.begin(),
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
		cmd.ordered_blocker_ids = { ordered_blocker_ids.begin(), ordered_blocker_ids.end() };
		record_command(state, std::move(cmd));
		return true;
	}

	bool order_blockers(
		MatchState& state,
		const CardCatalog& catalog,
		int player,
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
		cmd.blocks = { ordered_blocks.begin(), ordered_blocks.end() };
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
		}
		else if (p0_lost)
		{
			state.winner = 1;
			clear_all_undo_state(state);
		}
		else if (p1_lost)
		{
			state.winner = 0;
			clear_all_undo_state(state);
		}
	}

	void check_state_based_actions(MatchState& state, const CardCatalog& catalog)
	{
		if (match_over(state))
		{
			return;
		}

		// Loop until fixed point: dying creatures detach Equipment / send Auras
		// to owner's graveyard, and detached Auras dropping off can kill creatures
		// whose effective toughness drops to <= 0 or <= damage.
		std::vector<TriggerSource> died;
		bool changed = true;
		bool any_changed = false;
		while (changed && !match_over(state))
		{
			changed = false;
			std::vector<TriggerSource> sweep_watchers;
			collect_any_creature_dies_triggers(state, catalog, sweep_watchers);
			int sweep_died = 0;

			{
				const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
				std::vector<int> dead_indices;
				for (std::size_t i = state.battlefield.size(); i > 0; --i)
				{
					const Permanent& perm = state.battlefield[i - 1];
					const SnapshotEntry* entry = snap.find(perm.instance_id);
					if (entry == nullptr || !entry->is_creature)
					{
						continue;
					}
					const bool is_indestructible = entry->keywords.has(Keyword::indestructible);
					const bool lethal = (perm.damage >= entry->toughness || perm.dealt_deathtouch_damage);
					if (entry->toughness <= 0 || (lethal && !is_indestructible))
					{
						dead_indices.push_back(static_cast<int>(i - 1));
					}
				}
				// dead_indices is already in strictly descending order.
				for (const int idx : dead_indices)
				{
					Permanent& perm = state.battlefield[static_cast<std::size_t>(idx)];
					const CardDef* def = catalog.find(perm.card_id);
					died.push_back(TriggerSource{
						perm.controller,
						perm.card_id,
						perm.instance_id,
						TriggerEvent::when_dies });
					++sweep_died;
					if (state.record_log && def != nullptr)
					{
						append_log(state, def->name + " dies");
					}
					if (!perm.is_token)
					{
						push_graveyard_card(state, perm.controller, std::move(perm.card_id));
					}
					state.battlefield.erase(state.battlefield.begin() + idx);
					changed = true;
					any_changed = true;
				}
			}
			for (int k = 0; k < sweep_died; ++k)
			{
				for (const TriggerSource& w : sweep_watchers)
				{
					died.push_back(w);
				}
			}

			for (std::size_t i = state.battlefield.size(); i > 0; --i)
			{
				Permanent& perm = state.battlefield[i - 1];
				const CardDef* def = catalog.find(perm.card_id);
				if (def == nullptr || !is_saga(*def))
				{
					continue;
				}
				const int max_ch = saga_max_chapter(*def);
				if (max_ch > 0 &&
					perm.saga_lore_counters >= max_ch &&
					perm.saga_final_chapter_queued &&
					!has_pending_saga_chapter(state, perm.instance_id))
				{
					if (state.record_log)
					{
						append_log(state, def->name + " sacrificed (final chapter)");
					}
					if (!perm.is_token)
					{
						push_graveyard_card(state, perm.controller, std::move(perm.card_id));
					}
					state.battlefield.erase(
						state.battlefield.begin() + static_cast<std::ptrdiff_t>(i - 1));
					changed = true;
					any_changed = true;
				}
			}

			for (std::size_t i = state.battlefield.size(); i > 0; --i)
			{
				Permanent& perm = state.battlefield[i - 1];
				if (perm.attached_to == 0)
				{
					continue;
				}
				const CardDef* def = catalog.find(perm.card_id);
				if (def == nullptr || (!is_equipment_card(*def) && !is_aura_card(*def)))
				{
					continue;
				}
				const Permanent* host = find_permanent(state, perm.attached_to);
				const CardDef* host_def = (host != nullptr) ? catalog.find(host->card_id) : nullptr;
				const bool host_is_creature =
					(host != nullptr && host_def != nullptr && host_def->type == CardType::creature);
				if (!host_is_creature)
				{
					if (is_equipment_card(*def))
					{
						perm.attached_to = 0;
						if (state.record_log)
						{
							append_log(state, def->name + " detaches");
						}
						changed = true;
						any_changed = true;
					}
					else if (is_aura_card(*def))
					{
						if (state.record_log)
						{
							append_log(state, def->name + " goes to graveyard");
						}
						if (!perm.is_token)
						{
							push_graveyard_card(state, perm.controller, std::move(perm.card_id));
						}
						state.battlefield.erase(
							state.battlefield.begin() + static_cast<std::ptrdiff_t>(i - 1));
						changed = true;
						any_changed = true;
					}
				}
			}
		}

		if (any_changed)
		{
			clear_all_undo_state(state);
		}
		check_state_based_actions(state);
		if (!match_over(state) && !died.empty())
		{
			enqueue_triggers(state, catalog, died);
			flush_pending_triggers(state, catalog);
		}
	}
}
