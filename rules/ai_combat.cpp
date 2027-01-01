#include "rules/internal/ai_internal.h"
#include "rules/ai.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>
#include <vector>

namespace manaclub::rules
{
	using namespace internal;

	namespace
	{
		constexpr std::size_t max_blocker_beam_width = 6;
		constexpr std::size_t max_distinct_blockers = 8;
		constexpr std::size_t max_attacker_search_candidates = 12;
		constexpr std::size_t max_solo_eval_attackers = 16;
		constexpr std::size_t max_attacker_preview_evals = 24000;

		int life_utility(int life) noexcept
		{
			if (life <= 0)
			{
				return -100000;
			}
			int score = life * 4;
			if (life <= 5)
			{
				score -= (6 - life) * 12;
			}
			return score;
		}

		struct PreventDamageSummary
		{
			int self_only = 0;
			int shared_controller = 0;
			int shared_any = 0;

			bool operator==(const PreventDamageSummary& other) const = default;
		};

		PreventDamageSummary summarize_prevent_next_damage(const Permanent& perm) noexcept
		{
			PreventDamageSummary summary;
			for (const ReplacementDef& rep : perm.replacements)
			{
				if (rep.kind != ReplacementKind::prevent_next_damage || rep.amount <= 0)
				{
					continue;
				}
				if (rep.self_only)
				{
					summary.self_only += rep.amount;
				}
				else if (rep.controller_only)
				{
					summary.shared_controller += rep.amount;
				}
				else
				{
					summary.shared_any += rep.amount;
				}
			}
			return summary;
		}

		bool same_blocker_signature(const SnapshotEntry& a, const SnapshotEntry& b) noexcept
		{
			return a.perm->card_id == b.perm->card_id &&
				a.perm->is_token == b.perm->is_token &&
				a.power == b.power &&
				a.toughness == b.toughness &&
				a.perm->damage == b.perm->damage &&
				a.perm->dealt_deathtouch_damage == b.perm->dealt_deathtouch_damage &&
				a.perm->shield_counters == b.perm->shield_counters &&
				a.perm->stun_counters == b.perm->stun_counters &&
				a.perm->charge_counters == b.perm->charge_counters &&
				a.ward_cost == b.ward_cost &&
				a.keywords == b.keywords &&
				a.protection_colors == b.protection_colors &&
				summarize_prevent_next_damage(*a.perm) == summarize_prevent_next_damage(*b.perm);
		}

		bool blocker_order_matters(
			const SnapshotEntry& atk,
			const SnapshotEntry& b1,
			const SnapshotEntry& b2) noexcept
		{
			if (same_blocker_signature(b1, b2))
			{
				return false;
			}
			// Ordering matters when toughness/keywords differ (e.g. deathtouch + first_strike,
			// indestructible, lifelink, trample, or saving a higher-value creature).
			if (atk.keywords.has(Keyword::first_strike) ||
				atk.keywords.has(Keyword::double_strike) ||
				atk.keywords.has(Keyword::deathtouch) ||
				atk.keywords.has(Keyword::trample))
			{
				return true;
			}
			return b1.toughness != b2.toughness ||
				b1.perm->damage != b2.perm->damage ||
				b1.perm->shield_counters != b2.perm->shield_counters ||
				summarize_prevent_next_damage(*b1.perm) != summarize_prevent_next_damage(*b2.perm) ||
				b1.keywords != b2.keywords ||
				b1.protection_colors != b2.protection_colors ||
				creature_value(b1) != creature_value(b2);
		}

		struct FirstStrikeTotals
		{
			int def_damage = 0;
			int def_lifelink = 0;
		};

		bool has_first_strike_or_double_strike(const SnapshotEntry& entry) noexcept
		{
			return entry.keywords.has(Keyword::first_strike) ||
				entry.keywords.has(Keyword::double_strike);
		}

		bool can_have_first_strike_step(const MatchState& state) noexcept
		{
			if (state.combat.prevent_combat_damage)
			{
				return false;
			}
			const bool fs_already_resolved =
				(state.phase == Phase::combat_first_strike_damage) ||
				!state.combat.dealt_first_strike.empty();
			return !fs_already_resolved;
		}

		FirstStrikeTotals compute_first_strike_totals(
			const MatchState& state,
			const BattlefieldSnapshot& snap,
			int attacking_player,
			std::span<const CombatOutcomePreview> previews)
		{
			FirstStrikeTotals totals;
			if (!can_have_first_strike_step(state))
			{
				return totals;
			}

			bool any_fs = false;
			bool any_fs_blk_ll = false;
			for (const CombatOutcomePreview& preview : previews)
			{
				const SnapshotEntry* atk_entry = snap.find(preview.attacker_id);
				if (atk_entry == nullptr || !atk_entry->is_creature)
				{
					continue;
				}
				if (has_first_strike_or_double_strike(*atk_entry))
				{
					any_fs = true;
				}
				for (const int blk_id : preview.blocker_ids)
				{
					const SnapshotEntry* blk_entry = snap.find(blk_id);
					if (blk_entry != nullptr && blk_entry->is_creature &&
						has_first_strike_or_double_strike(*blk_entry))
					{
						any_fs = true;
						if (blk_entry->power > 0 &&
							blk_entry->keywords.has(Keyword::lifelink) &&
							blk_entry->perm->controller == 1 - attacking_player)
						{
							any_fs_blk_ll = true;
						}
					}
				}
			}
			if (!any_fs)
			{
				return totals;
			}

			const int defending_player = 1 - attacking_player;
			bool def_lg_prevented = false;
			if (any_fs_blk_ll)
			{
				for (const SnapshotEntry& entry : snap.entries())
				{
					if (entry.def == nullptr || entry.perm == nullptr ||
						entry.perm->controller != attacking_player)
					{
						continue;
					}
					for (const StaticRuleDef& rule : entry.def->static_rules)
					{
						if (rule.prevent_opponent_lifegain)
						{
							def_lg_prevented = true;
							break;
						}
					}
					if (def_lg_prevented)
					{
						break;
					}
				}
			}

			const bool need_fs_lifelink = any_fs_blk_ll && !def_lg_prevented;

			struct FsPreventionPool
			{
				int holder_id = 0;
				int controller = 0;
				int amount = 0;
				bool self_only = false;
				bool controller_only = false;
			};
			std::vector<FsPreventionPool> prevention_pools;
			if (need_fs_lifelink)
			{
				for (const Permanent& perm : state.battlefield)
				{
					for (const ReplacementDef& rep : perm.replacements)
					{
						if (rep.kind == ReplacementKind::prevent_next_damage && rep.amount > 0)
						{
							prevention_pools.push_back(FsPreventionPool{
								perm.instance_id,
								perm.controller,
								rep.amount,
								rep.self_only,
								rep.controller_only });
						}
					}
				}
			}

			auto consume_prevention = [&prevention_pools](
				int target_perm_id,
				int target_controller,
				int amount) noexcept
			{
				if (amount <= 0 || prevention_pools.empty())
				{
					return amount;
				}
				int remaining_dmg = amount;
				for (FsPreventionPool& pool : prevention_pools)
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
				if (remaining_dmg > 0)
				{
					for (FsPreventionPool& pool : prevention_pools)
					{
						if (remaining_dmg <= 0)
						{
							break;
						}
						if (pool.holder_id == target_perm_id || pool.amount <= 0 || pool.self_only)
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

			// Attacker first-strike damage pass (mirrors match_combat_sba.cpp run_step(true)).
			for (const CombatOutcomePreview& preview : previews)
			{
				const SnapshotEntry* atk_entry = snap.find(preview.attacker_id);
				if (atk_entry == nullptr || !atk_entry->is_creature ||
					!has_first_strike_or_double_strike(*atk_entry) ||
					atk_entry->power <= 0)
				{
					continue;
				}

				std::vector<const SnapshotEntry*> live_blockers;
				live_blockers.reserve(preview.blocker_ids.size());
				for (const int blk_id : preview.blocker_ids)
				{
					const SnapshotEntry* blk_entry = snap.find(blk_id);
					if (blk_entry != nullptr && blk_entry->is_creature)
					{
						live_blockers.push_back(blk_entry);
					}
				}
				if (live_blockers.empty())
				{
					totals.def_damage += atk_entry->power;
					continue;
				}

				const bool has_dt = atk_entry->keywords.has(Keyword::deathtouch);
				const bool has_trample = atk_entry->keywords.has(Keyword::trample);
				int remaining = atk_entry->power;
				for (std::size_t bi = 0; bi < live_blockers.size() && remaining > 0; ++bi)
				{
					const SnapshotEntry* blk_entry = live_blockers[bi];
					const bool is_last = (bi + 1 == live_blockers.size());
					const int lethal = lethal_damage_needed(
						has_dt,
						blk_entry->toughness,
						blk_entry->perm->damage,
						blk_entry->perm->dealt_deathtouch_damage);
					const int assign = (has_trample || !is_last)
						? std::min(remaining, lethal)
						: remaining;
					if (assign > 0 && !prevention_pools.empty())
					{
						const bool prot = source_matches_protection(
							blk_entry->protection_colors, atk_entry->def);
						if (!prot)
						{
							(void)consume_prevention(
								blk_entry->perm->instance_id,
								blk_entry->perm->controller,
								assign);
						}
					}
					remaining -= assign;
				}
				if (has_trample && remaining > 0)
				{
					totals.def_damage += remaining;
				}
			}

			if (!need_fs_lifelink)
			{
				return totals;
			}

			// Blocker first-strike lifelink pass so first-strike lifelink can offset
			// first-strike lethal while regular-step lifelink cannot.
			struct PendingAtkDamage
			{
				int instance_id = 0;
				int toughness = 0;
				int damage = 0;
				int shield_counters = 0;
				int pending_damage = 0;
				bool pending_dt = false;
			};
			struct PendingBlkLifelink
			{
				int target_id = 0;
				int amount = 0;
			};
			std::vector<PendingAtkDamage> atk_damages;
			std::vector<PendingBlkLifelink> pending_ll;

			auto ensure_atk_damage = [&atk_damages](const SnapshotEntry& entry) -> PendingAtkDamage&
			{
				for (PendingAtkDamage& rec : atk_damages)
				{
					if (rec.instance_id == entry.perm->instance_id)
					{
						return rec;
					}
				}
				atk_damages.push_back(PendingAtkDamage{
					entry.perm->instance_id,
					entry.toughness,
					entry.perm->damage,
					entry.perm->shield_counters,
					0,
					false });
				return atk_damages.back();
			};

			for (const CombatOutcomePreview& preview : previews)
			{
				const SnapshotEntry* atk_entry = snap.find(preview.attacker_id);
				if (atk_entry == nullptr || !atk_entry->is_creature)
				{
					continue;
				}
				for (const int blk_id : preview.blocker_ids)
				{
					const SnapshotEntry* blk_entry = snap.find(blk_id);
					if (blk_entry == nullptr || !blk_entry->is_creature ||
						!has_first_strike_or_double_strike(*blk_entry) ||
						blk_entry->power <= 0)
					{
						continue;
					}
					const bool prot = source_matches_protection(
						atk_entry->protection_colors, blk_entry->def);
					int dealt = prot ? 0 : blk_entry->power;
					if (dealt > 0 && !prevention_pools.empty())
					{
						dealt = consume_prevention(
							atk_entry->perm->instance_id,
							atk_entry->perm->controller,
							dealt);
					}
					if (dealt > 0)
					{
						PendingAtkDamage& rec = ensure_atk_damage(*atk_entry);
						rec.pending_damage += dealt;
						if (blk_entry->keywords.has(Keyword::deathtouch))
						{
							rec.pending_dt = true;
						}
						if (blk_entry->keywords.has(Keyword::lifelink) &&
							blk_entry->perm->controller == defending_player)
						{
							pending_ll.push_back(PendingBlkLifelink{
								atk_entry->perm->instance_id,
								dealt });
						}
					}
				}
			}

			for (const PendingBlkLifelink& pl : pending_ll)
			{
				bool absorbed = false;
				for (const PendingAtkDamage& rec : atk_damages)
				{
					if (rec.instance_id == pl.target_id)
					{
						const bool would_be_lethal = rec.pending_dt ||
							(rec.damage + rec.pending_damage >= rec.toughness);
						absorbed = (rec.shield_counters > 0 && would_be_lethal);
						break;
					}
				}
				if (!absorbed)
				{
					totals.def_lifelink += pl.amount;
				}
			}

			return totals;
		}

		struct CombatScoreSummary
		{
			int attacker_score = 0;
			int atk_life_after = 0;
			int def_life_after = 0;
			int atk_loss_value = 0;
			int def_loss_value = 0;
			int def_damage_taken = 0;
			int atk_lifelink = 0;
			int def_lifelink = 0;
			int atk_triggers = 0;
		};

		CombatScoreSummary score_combat_previews(
			const MatchState& state,
			const BattlefieldSnapshot& snap,
			const CardCatalog& catalog,
			int attacking_player,
			std::span<const CombatOutcomePreview> previews) noexcept
		{
			const int defending_player = 1 - attacking_player;
			const int atk_life = state.players[static_cast<std::size_t>(attacking_player)].life;
			const int def_life = state.players[static_cast<std::size_t>(defending_player)].life;

			CombatScoreSummary s;
			for (const CombatOutcomePreview& preview : previews)
			{
				const SnapshotEntry* atk_entry = snap.find(preview.attacker_id);
				if (atk_entry == nullptr)
				{
					continue;
				}
				const int face_dmg = preview.unblocked_damage_to_player + preview.trample_damage_to_player;
				s.def_damage_taken += face_dmg;
				s.atk_lifelink += preview.attacker_lifelink_gain;
				s.def_lifelink += preview.blocker_lifelink_gain;
				if (preview.attacker_dies)
				{
					s.atk_loss_value += creature_value(*atk_entry);
				}
				for (const int dead_blk_id : preview.dead_blocker_ids)
				{
					if (const SnapshotEntry* blk_entry = snap.find(dead_blk_id))
					{
						s.def_loss_value += creature_value(*blk_entry);
					}
				}
				s.atk_triggers += trigger_attack_bonus(*atk_entry->def, catalog);
				if (face_dmg > 0)
				{
					s.atk_triggers += trigger_combat_damage_bonus(*atk_entry->def, catalog);
				}
			}

			s.atk_life_after = atk_life + s.atk_lifelink;
			s.def_life_after = def_life - s.def_damage_taken + s.def_lifelink;

			bool def_dies_in_first_strike = false;
			if (s.def_life_after > 0 && def_life - s.def_damage_taken <= 0 && s.def_lifelink > 0)
			{
				const FirstStrikeTotals fs =
					compute_first_strike_totals(state, snap, attacking_player, previews);
				const int fs_def_life = def_life - fs.def_damage + fs.def_lifelink;
				if (fs_def_life <= 0)
				{
					def_dies_in_first_strike = true;
					s.def_life_after = fs_def_life;
				}
			}

			const int board_delta = s.def_loss_value - s.atk_loss_value;
			if (s.def_life_after <= 0 || def_dies_in_first_strike)
			{
				// Lethal attack: strongly dominates non-lethal lines while breaking ties cleanly.
				s.attacker_score = 100000 + board_delta + (s.atk_life_after - s.def_life_after);
				return s;
			}

			const int life_delta =
				(life_utility(s.atk_life_after) - life_utility(atk_life)) -
				(life_utility(s.def_life_after) - life_utility(def_life));
			s.attacker_score = board_delta + life_delta + s.atk_triggers;
			return s;
		}

		int estimated_attacker_threat(
			const SnapshotEntry& atk,
			const CardCatalog& catalog) noexcept
		{
			const int hits = atk.keywords.has(Keyword::double_strike) ? 2 : 1;
			int threat = atk.power * hits * 4;
			if (atk.keywords.has(Keyword::trample)) threat += 6;
			if (atk.keywords.has(Keyword::lifelink)) threat += atk.power * hits * 2;
			if (atk.keywords.has(Keyword::menace)) threat += 3;
			if (atk.keywords.has(Keyword::deathtouch)) threat += 4;
			threat += trigger_combat_damage_bonus(*atk.def, catalog);
			return threat;
		}

		int blocker_diversity_priority(const SnapshotEntry& blk) noexcept
		{
			int score = 0;
			if (blk.keywords.has(Keyword::deathtouch)) score += 30;
			if (blk.keywords.has(Keyword::first_strike)) score += 25;
			if (blk.keywords.has(Keyword::double_strike)) score += 28;
			if (blk.keywords.has(Keyword::indestructible)) score += 24;
			if (blk.perm->shield_counters > 0) score += 16;
			if (!blk.protection_colors.empty()) score += 14;
			if (blk.keywords.has(Keyword::lifelink)) score += 18;
			score += blk.power * 2 + blk.toughness;
			return score;
		}

		struct BlockerCandidate
		{
			std::size_t primary_idx = 0;
			std::optional<std::size_t> duplicate_idx{};
		};

		std::vector<BlockerCandidate> select_distinct_blocker_candidates(
			const std::vector<const SnapshotEntry*>& blockers,
			const std::vector<std::size_t>& unused_indices)
		{
			std::vector<BlockerCandidate> distinct;
			distinct.reserve(unused_indices.size());
			for (const std::size_t idx : unused_indices)
			{
				bool matched = false;
				for (BlockerCandidate& existing : distinct)
				{
					if (same_blocker_signature(*blockers[idx], *blockers[existing.primary_idx]))
					{
						if (!existing.duplicate_idx.has_value())
						{
							existing.duplicate_idx = idx;
						}
						matched = true;
						break;
					}
				}
				if (!matched)
				{
					distinct.push_back(BlockerCandidate{ idx, std::nullopt });
				}
			}

			if (distinct.size() <= max_distinct_blockers)
			{
				return distinct;
			}

			// Always preserve cheapest chump plus highest keyword/stat diversity blockers.
			BlockerCandidate cheapest = distinct.front();
			int cheapest_val = creature_value(*blockers[cheapest.primary_idx]);
			for (const BlockerCandidate& cand : distinct)
			{
				const int v = creature_value(*blockers[cand.primary_idx]);
				if (v < cheapest_val)
				{
					cheapest_val = v;
					cheapest = cand;
				}
			}

			std::sort(distinct.begin(), distinct.end(),
				[&blockers](const BlockerCandidate& a, const BlockerCandidate& b) noexcept
				{
					const int pa = blocker_diversity_priority(*blockers[a.primary_idx]);
					const int pb = blocker_diversity_priority(*blockers[b.primary_idx]);
					if (pa != pb)
					{
						return pa > pb;
					}
					return blockers[a.primary_idx]->perm->instance_id <
						blockers[b.primary_idx]->perm->instance_id;
				});

			distinct.resize(max_distinct_blockers);
			const auto found = std::find_if(distinct.begin(), distinct.end(),
				[&cheapest](const BlockerCandidate& cand) noexcept
				{
					return cand.primary_idx == cheapest.primary_idx;
				});
			if (found == distinct.end())
			{
				distinct.back() = cheapest;
			}
			return distinct;
		}

		std::vector<BlockAssignment> choose_blockers_with_snapshot(
			const MatchState& state,
			const BattlefieldSnapshot& snap,
			const CardCatalog& catalog,
			int defending_player,
			std::span<const SnapshotEntry* const> attackers_in,
			std::span<const SnapshotEntry* const> available_blockers,
			CombatPreviewScratch& combat_scratch,
			std::size_t* preview_eval_count = nullptr)
		{
			if (attackers_in.empty() || available_blockers.empty())
			{
				return {};
			}

			const int attacking_player = 1 - defending_player;
			const int def_life = state.players[static_cast<std::size_t>(defending_player)].life;
			const int atk_life = state.players[static_cast<std::size_t>(attacking_player)].life;

			std::vector<const SnapshotEntry*> attackers(attackers_in.begin(), attackers_in.end());
			std::sort(attackers.begin(), attackers.end(),
				[&catalog](const SnapshotEntry* a, const SnapshotEntry* b) noexcept
				{
					const int ta = estimated_attacker_threat(*a, catalog);
					const int tb = estimated_attacker_threat(*b, catalog);
					if (ta != tb)
					{
						return ta > tb;
					}
					return a->perm->instance_id < b->perm->instance_id;
				});

			std::vector<const SnapshotEntry*> blockers(available_blockers.begin(), available_blockers.end());
			std::sort(blockers.begin(), blockers.end(),
				[](const SnapshotEntry* a, const SnapshotEntry* b) noexcept
				{
					const int va = creature_value(*a);
					const int vb = creature_value(*b);
					if (va != vb)
					{
						return va < vb;
					}
					return a->perm->instance_id < b->perm->instance_id;
				});

			std::vector<int> all_attacker_ids;
			all_attacker_ids.reserve(attackers.size());
			std::vector<int> suffix_damage(attackers.size() + 1, 0);
			for (std::size_t i = attackers.size(); i > 0; --i)
			{
				const SnapshotEntry* atk = attackers[i - 1];
				const int hits = atk->keywords.has(Keyword::double_strike) ? 2 : 1;
				suffix_damage[i - 1] = suffix_damage[i] + atk->power * hits;
			}
			for (const SnapshotEntry* atk : attackers)
			{
				all_attacker_ids.push_back(atk->perm->instance_id);
			}

			struct BeamState
			{
				std::vector<BlockAssignment> blocks;
				std::vector<std::uint8_t> used;
				int board_delta_for_atk = 0; // def_loss - atk_loss
				int damage_so_far = 0;
				int def_gain_so_far = 0;
				int fs_damage_so_far = 0;
				int fs_def_gain_so_far = 0;
				int atk_gain_so_far = 0;
				int atk_triggers_so_far = 0;
				int beam_def_score = 0;
			};

			auto count_preview_eval = [preview_eval_count]() noexcept
			{
				if (preview_eval_count != nullptr)
				{
					++(*preview_eval_count);
				}
			};
			const bool has_fs_step = can_have_first_strike_step(state);

			auto compute_beam_def_score = [&](const BeamState& bs, std::size_t next_atk_idx) noexcept
			{
				const int board_delta_for_def = -bs.board_delta_for_atk;
				const int fs_est_def_life =
					def_life - bs.fs_damage_so_far + bs.fs_def_gain_so_far;
				if (fs_est_def_life <= 0)
				{
					// Strictly worse than surviving first strike while minimizing overkill
					// so later first-strike lifelink blockers in the beam can save us.
					return -200000 + fs_est_def_life * 100 + board_delta_for_def;
				}
				const int est_def_life =
					def_life - bs.damage_so_far + bs.def_gain_so_far - suffix_damage[next_atk_idx];
				const int est_atk_life = atk_life + bs.atk_gain_so_far;
				if (est_def_life <= 0)
				{
					// Prefer minimizing overkill so lifelink blockers later in the beam can save us.
					return -100000 + est_def_life * 100 + board_delta_for_def;
				}
				const int life_delta_for_def =
					(life_utility(est_def_life) - life_utility(def_life)) -
					(life_utility(est_atk_life) - life_utility(atk_life));
				return board_delta_for_def + life_delta_for_def - bs.atk_triggers_so_far;
			};

			std::vector<BeamState> beam;
			BeamState root;
			root.used.assign(blockers.size(), 0);
			root.beam_def_score = compute_beam_def_score(root, 0);
			beam.push_back(std::move(root));

			std::array<int, 1> single_atk_id{};
			std::array<BlockAssignment, 2> pair_blocks{};
			std::vector<CombatOutcomePreview> preview_scratch;
			preview_scratch.reserve(attackers.size());

			for (std::size_t ai = 0; ai < attackers.size(); ++ai)
			{
				const SnapshotEntry* atk = attackers[ai];
				const bool has_menace = atk->keywords.has(Keyword::menace);
				single_atk_id[0] = atk->perm->instance_id;

				std::vector<std::size_t> legal_indices;
				for (std::size_t bi = 0; bi < blockers.size(); ++bi)
				{
					if (snap.can_block_pair(*blockers[bi], *atk))
					{
						legal_indices.push_back(bi);
					}
				}

				std::vector<BeamState> next_beam;
				next_beam.reserve(beam.size() * 8);

				auto make_option = [&](
					const BeamState& base,
					std::span<const std::size_t> chosen_bi,
					std::span<const BlockAssignment> opt_blocks) -> std::optional<BeamState>
				{
					count_preview_eval();
					preview_combat_outcomes_with_snapshot(
						state, snap, catalog, single_atk_id, opt_blocks, preview_scratch, combat_scratch);
					if (preview_scratch.empty())
					{
						return std::nullopt;
					}
					const CombatOutcomePreview& p = preview_scratch.front();
					const int face_dmg = p.unblocked_damage_to_player + p.trample_damage_to_player;
					int atk_loss = p.attacker_dies ? creature_value(*atk) : 0;
					int def_loss = 0;
					for (const int dead_id : p.dead_blocker_ids)
					{
						if (const SnapshotEntry* dead_e = snap.find(dead_id))
						{
							def_loss += creature_value(*dead_e);
						}
					}
					int trigs = trigger_attack_bonus(*atk->def, catalog);
					if (face_dmg > 0)
					{
						trigs += trigger_combat_damage_bonus(*atk->def, catalog);
					}

					FirstStrikeTotals fs{};
					if (has_fs_step)
					{
						bool check_fs = has_first_strike_or_double_strike(*atk);
						if (!check_fs && p.blocker_lifelink_gain > 0)
						{
							for (const std::size_t bi : chosen_bi)
							{
								if (has_first_strike_or_double_strike(*blockers[bi]))
								{
									check_fs = true;
									break;
								}
							}
						}
						if (check_fs)
						{
							fs = compute_first_strike_totals(
								state, snap, attacking_player, preview_scratch);
						}
					}

					BeamState ns = base;
					for (const std::size_t bi : chosen_bi)
					{
						ns.used[bi] = 1;
					}
					for (const BlockAssignment& ba : opt_blocks)
					{
						ns.blocks.push_back(ba);
					}
					ns.board_delta_for_atk += (def_loss - atk_loss);
					ns.damage_so_far += face_dmg;
					ns.def_gain_so_far += p.blocker_lifelink_gain;
					ns.fs_damage_so_far += fs.def_damage;
					ns.fs_def_gain_so_far += fs.def_lifelink;
					ns.atk_gain_so_far += p.attacker_lifelink_gain;
					ns.atk_triggers_so_far += trigs;
					ns.beam_def_score = compute_beam_def_score(ns, ai + 1);
					return ns;
				};

				auto push_option = [&](
					const BeamState& base,
					std::span<const std::size_t> chosen_bi,
					std::span<const BlockAssignment> opt_blocks)
				{
					if (std::optional<BeamState> ns = make_option(base, chosen_bi, opt_blocks))
					{
						next_beam.push_back(std::move(*ns));
					}
				};

				for (const BeamState& bs : beam)
				{
					// Option 0: no block.
					push_option(bs, {}, {});

					if (legal_indices.empty())
					{
						continue;
					}

					std::vector<std::size_t> unused_legal;
					unused_legal.reserve(legal_indices.size());
					for (const std::size_t bi : legal_indices)
					{
						if (bs.used[bi] == 0)
						{
							unused_legal.push_back(bi);
						}
					}
					if (unused_legal.empty())
					{
						continue;
					}

					const std::vector<BlockerCandidate> candidates =
						select_distinct_blocker_candidates(blockers, unused_legal);

					// Option 1: 1-blocker assignments (illegal for menace).
					if (!has_menace)
					{
						for (const BlockerCandidate& cand : candidates)
						{
							const std::size_t bi = cand.primary_idx;
							const std::array<std::size_t, 1> idx_arr = { bi };
							const std::array<BlockAssignment, 1> blk_arr = {
								BlockAssignment{ blockers[bi]->perm->instance_id, atk->perm->instance_id }
							};
							push_option(bs, idx_arr, blk_arr);
						}
					}

					// Option 2: 2-blocker assignments (including identical-signature pairs,
					// deathtouch + first_strike pairs, and attacker-favorable blocker order
					// when order matters since the attacking player declares blocker order).
					for (std::size_t i = 0; i < candidates.size(); ++i)
					{
						const std::size_t b1 = candidates[i].primary_idx;
						if (candidates[i].duplicate_idx.has_value())
						{
							const std::size_t b_dup = *candidates[i].duplicate_idx;
							const std::array<std::size_t, 2> idx_arr = { b1, b_dup };
							pair_blocks[0] = BlockAssignment{
								blockers[b1]->perm->instance_id, atk->perm->instance_id };
							pair_blocks[1] = BlockAssignment{
								blockers[b_dup]->perm->instance_id, atk->perm->instance_id };
							push_option(bs, idx_arr, pair_blocks);
						}
						for (std::size_t j = i + 1; j < candidates.size(); ++j)
						{
							const std::size_t b2 = candidates[j].primary_idx;
							const std::array<std::size_t, 2> idx_arr = { b1, b2 };
							pair_blocks[0] = BlockAssignment{
								blockers[b1]->perm->instance_id, atk->perm->instance_id };
							pair_blocks[1] = BlockAssignment{
								blockers[b2]->perm->instance_id, atk->perm->instance_id };
							std::optional<BeamState> chosen_opt =
								make_option(bs, idx_arr, pair_blocks);

							if (blocker_order_matters(*atk, *blockers[b1], *blockers[b2]))
							{
								pair_blocks[0] = BlockAssignment{
									blockers[b2]->perm->instance_id, atk->perm->instance_id };
								pair_blocks[1] = BlockAssignment{
									blockers[b1]->perm->instance_id, atk->perm->instance_id };
								std::optional<BeamState> rev_opt =
									make_option(bs, idx_arr, pair_blocks);
								if (rev_opt.has_value() &&
									(!chosen_opt.has_value() ||
										rev_opt->beam_def_score < chosen_opt->beam_def_score))
								{
									chosen_opt = std::move(rev_opt);
								}
							}
							if (chosen_opt.has_value())
							{
								next_beam.push_back(std::move(*chosen_opt));
							}
						}
					}
				}

				std::sort(next_beam.begin(), next_beam.end(),
					[](const BeamState& a, const BeamState& b) noexcept
					{
						if (a.beam_def_score != b.beam_def_score)
						{
							return a.beam_def_score > b.beam_def_score;
						}
						return a.blocks.size() < b.blocks.size();
					});
				if (next_beam.size() > max_blocker_beam_width)
				{
					next_beam.resize(max_blocker_beam_width);
				}
				beam = std::move(next_beam);
			}

			// Re-evaluate final candidates simultaneously via preview_combat_outcomes()
			// to account for cross-attacker lord deaths and lifelink-saves-from-lethal.
			int best_def_score = -10000000;
			std::size_t best_blocks_size = 0;
			std::vector<BlockAssignment> best_blocks;

			auto eval_final_def_score = [&](const std::vector<BlockAssignment>& cand_blocks)
			{
				count_preview_eval();
				preview_combat_outcomes_with_snapshot(
					state, snap, catalog, all_attacker_ids, cand_blocks, preview_scratch, combat_scratch);
				const CombatScoreSummary summary =
					score_combat_previews(state, snap, catalog, attacking_player, preview_scratch);
				int def_score = -summary.attacker_score;
				if (summary.def_life_after <= 0)
				{
					def_score = -100000 + summary.def_life_after * 100 +
						(summary.atk_loss_value - summary.def_loss_value);
				}
				return def_score;
			};

			auto consider_final = [&](const std::vector<BlockAssignment>& cand_blocks)
			{
				std::vector<BlockAssignment> effective_blocks = cand_blocks;
				int def_score = eval_final_def_score(effective_blocks);
				if (!effective_blocks.empty())
				{
					// Verify no attacker-favorable reorder improves the attacker's outcome
					// once cross-attacker effects (lord deaths, lifelink) are resolved together.
					for (const SnapshotEntry* atk_entry : attackers)
					{
						std::size_t first_slot = effective_blocks.size();
						std::size_t second_slot = effective_blocks.size();
						std::size_t count = 0;
						for (std::size_t bi = 0; bi < effective_blocks.size(); ++bi)
						{
							if (effective_blocks[bi].attacker_id == atk_entry->perm->instance_id)
							{
								if (count == 0)
								{
									first_slot = bi;
								}
								else if (count == 1)
								{
									second_slot = bi;
								}
								++count;
							}
						}
						if (count != 2)
						{
							continue;
						}
						const SnapshotEntry* b1_entry =
							snap.find(effective_blocks[first_slot].blocker_id);
						const SnapshotEntry* b2_entry =
							snap.find(effective_blocks[second_slot].blocker_id);
						if (b1_entry == nullptr || b2_entry == nullptr ||
							!blocker_order_matters(*atk_entry, *b1_entry, *b2_entry))
						{
							continue;
						}
						std::swap(effective_blocks[first_slot], effective_blocks[second_slot]);
						const int swapped_score = eval_final_def_score(effective_blocks);
						if (swapped_score < def_score)
						{
							def_score = swapped_score;
						}
						else
						{
							std::swap(effective_blocks[first_slot], effective_blocks[second_slot]);
						}
					}
				}
				if (best_blocks.empty() && effective_blocks.empty())
				{
					best_def_score = def_score;
					best_blocks_size = 0;
					return;
				}
				if (def_score > best_def_score ||
					(def_score == best_def_score && effective_blocks.size() < best_blocks_size))
				{
					best_def_score = def_score;
					best_blocks_size = effective_blocks.size();
					best_blocks = std::move(effective_blocks);
				}
			};

			consider_final({});
			for (const BeamState& bs : beam)
			{
				if (!bs.blocks.empty())
				{
					consider_final(bs.blocks);
				}
			}

			return best_blocks;
		}
	}

	namespace internal
	{
		std::vector<int> choose_attackers(
			const MatchState& state,
			const CardCatalog& catalog,
			int ai_player)
		{
			const int opp = 1 - ai_player;
			const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
			std::vector<const SnapshotEntry*> eligible;
			std::vector<const SnapshotEntry*> opp_blockers;
			std::vector<const SnapshotEntry*> all_ai_untapped_blockers;
			std::vector<const SnapshotEntry*> opp_next_turn_attackers;

			for (const SnapshotEntry& entry : snap.entries())
			{
				if (!entry.is_creature)
				{
					continue;
				}
				if (entry.perm->controller == ai_player)
				{
					if (snap.can_attack(state, entry) &&
						(entry.power > 0 || trigger_attack_bonus(*entry.def, catalog) > 0))
					{
						eligible.push_back(&entry);
					}
					if (!entry.perm->tapped && !entry.keywords.has(Keyword::cant_block))
					{
						all_ai_untapped_blockers.push_back(&entry);
					}
				}
				else if (entry.perm->controller == opp)
				{
					if (!entry.perm->tapped && !entry.keywords.has(Keyword::cant_block))
					{
						opp_blockers.push_back(&entry);
					}
					if (!entry.keywords.has(Keyword::defender) &&
						!entry.keywords.has(Keyword::cant_attack))
					{
						opp_next_turn_attackers.push_back(&entry);
					}
				}
			}

			if (eligible.empty())
			{
				return {};
			}

			std::sort(eligible.begin(), eligible.end(),
				[&catalog](const SnapshotEntry* a, const SnapshotEntry* b) noexcept
				{
					const int ta = estimated_attacker_threat(*a, catalog);
					const int tb = estimated_attacker_threat(*b, catalog);
					if (ta != tb)
					{
						return ta > tb;
					}
					return a->perm->instance_id < b->perm->instance_id;
				});

			auto is_dead_in_previews = [](
				const std::vector<CombatOutcomePreview>& previews,
				int perm_id) noexcept
			{
				for (const CombatOutcomePreview& p : previews)
				{
					if (p.attacker_id == perm_id && p.attacker_dies)
					{
						return true;
					}
					if (ai_contains_id(p.dead_blocker_ids, perm_id))
					{
						return true;
					}
				}
				return false;
			};

			std::vector<CombatOutcomePreview> eval_previews_scratch;
			CombatPreviewScratch combat_scratch;
			std::size_t preview_eval_count = 0;
			auto eval_attack_mask = [&](const std::vector<std::uint8_t>& mask) -> int
			{
				std::vector<const SnapshotEntry*> atk_entries;
				std::vector<int> atk_ids;
				for (std::size_t i = 0; i < eligible.size(); ++i)
				{
					if (mask[i] != 0)
					{
						atk_entries.push_back(eligible[i]);
						atk_ids.push_back(eligible[i]->perm->instance_id);
					}
				}
				if (atk_entries.empty())
				{
					return 0;
				}

				const std::vector<BlockAssignment> best_opp_blocks =
					choose_blockers_with_snapshot(
						state,
						snap,
						catalog,
						opp,
						atk_entries,
						opp_blockers,
						combat_scratch,
						&preview_eval_count);
				++preview_eval_count;
				preview_combat_outcomes_with_snapshot(
					state, snap, catalog, atk_ids, best_opp_blocks, eval_previews_scratch, combat_scratch);
				const CombatScoreSummary summary =
					score_combat_previews(state, snap, catalog, ai_player, eval_previews_scratch);

				if (summary.def_life_after <= 0)
				{
					return summary.attacker_score;
				}

				int score = summary.attacker_score;

				// Account for tapping non-vigilance attackers and leaving crackback openings.
				int tapped_attackers = 0;
				int remaining_defenders = 0;
				int surviving_opp_power = 0;
				for (const SnapshotEntry* def_e : all_ai_untapped_blockers)
				{
					const int id = def_e->perm->instance_id;
					if (is_dead_in_previews(eval_previews_scratch, id))
					{
						continue;
					}
					bool tapped_by_attack = false;
					if (ai_contains_id(atk_ids, id) && !def_e->keywords.has(Keyword::vigilance))
					{
						tapped_by_attack = true;
						++tapped_attackers;
					}
					if (!tapped_by_attack)
					{
						++remaining_defenders;
					}
				}
				for (const SnapshotEntry* opp_e : opp_next_turn_attackers)
				{
					if (is_dead_in_previews(eval_previews_scratch, opp_e->perm->instance_id))
					{
						continue;
					}
					const int hits = opp_e->keywords.has(Keyword::double_strike) ? 2 : 1;
					surviving_opp_power += opp_e->power * hits;
				}

				const int prior_defenders = static_cast<int>(all_ai_untapped_blockers.size());
				const bool lost_or_tapped_blocker =
					tapped_attackers > 0 || prior_defenders > remaining_defenders;

				if (surviving_opp_power > 0 && lost_or_tapped_blocker)
				{
					if (tapped_attackers > 0)
					{
						const int tap_cost = (summary.atk_life_after <= 8) ? 4 : 2;
						score -= tapped_attackers * tap_cost;
					}

					// Penalize dropping below lethal crackback defense when we had blockers available.
					if (surviving_opp_power >= summary.atk_life_after &&
						remaining_defenders < static_cast<int>(opp_next_turn_attackers.size()) &&
						prior_defenders > remaining_defenders)
					{
						score -= 80 + (surviving_opp_power - summary.atk_life_after) * 12;
					}
				}
				else if (summary.def_loss_value >= summary.atk_loss_value &&
					tapped_attackers == 0 &&
					prior_defenders == remaining_defenders)
				{
					// Mild tie-breaker favoring vigilance/free attacks when board stays favorable.
					score += 1;
				}

				return score;
			};

			// Candidate 0: hold everything back (score 0).
			std::vector<std::uint8_t> best_mask(eligible.size(), 0);
			int best_score = 0;

			auto consider_mask = [&](const std::vector<std::uint8_t>& cand)
			{
				const int s = eval_attack_mask(cand);
				if (s > best_score)
				{
					best_score = s;
					best_mask = cand;
				}
			};

			// Candidate 1: swing all eligible (catches lethal, alpha strikes, menace, cant_block).
			std::vector<std::uint8_t> all_mask(eligible.size(), 1);
			consider_mask(all_mask);

			// Candidate 2: attackers that are solo non-negative against worst-case single/double block.
			if (eligible.size() > 1)
			{
				struct SoloCacheEntry
				{
					const SnapshotEntry* entry = nullptr;
					CombatScoreSummary summary{};
				};
				std::vector<SoloCacheEntry> solo_cache;
				std::size_t distinct_solo_evals = 0;
				std::vector<std::uint8_t> safe_mask(eligible.size(), 0);
				std::vector<std::uint8_t> vig_or_safe_mask(eligible.size(), 0);
				std::array<int, 1> solo_id{};
				for (std::size_t i = 0; i < eligible.size(); ++i)
				{
					const SnapshotEntry* atk = eligible[i];
					const CombatScoreSummary* cached_sum = nullptr;
					for (const SoloCacheEntry& cached : solo_cache)
					{
						if (same_blocker_signature(*atk, *cached.entry))
						{
							cached_sum = &cached.summary;
							break;
						}
					}

					CombatScoreSummary solo_sum{};
					if (cached_sum != nullptr)
					{
						solo_sum = *cached_sum;
					}
					else
					{
						if (!opp_blockers.empty() &&
							(distinct_solo_evals >= max_solo_eval_attackers ||
								preview_eval_count >= max_attacker_preview_evals))
						{
							continue;
						}
						solo_id[0] = atk->perm->instance_id;
						const std::array<const SnapshotEntry*, 1> solo_arr = { atk };
						const std::vector<BlockAssignment> solo_blk =
							choose_blockers_with_snapshot(
								state,
								snap,
								catalog,
								opp,
								solo_arr,
								opp_blockers,
								combat_scratch,
								&preview_eval_count);
						++preview_eval_count;
						preview_combat_outcomes_with_snapshot(
							state, snap, catalog, solo_id, solo_blk, eval_previews_scratch, combat_scratch);
						solo_sum =
							score_combat_previews(state, snap, catalog, ai_player, eval_previews_scratch);
						solo_cache.push_back(SoloCacheEntry{ atk, solo_sum });
						++distinct_solo_evals;
					}

					if (solo_sum.attacker_score >= 0)
					{
						safe_mask[i] = 1;
						vig_or_safe_mask[i] = 1;
					}
					else if (atk->keywords.has(Keyword::vigilance) && solo_sum.atk_loss_value == 0)
					{
						vig_or_safe_mask[i] = 1;
					}
				}
				if (safe_mask != all_mask && preview_eval_count < max_attacker_preview_evals)
				{
					consider_mask(safe_mask);
				}
				if (vig_or_safe_mask != safe_mask &&
					vig_or_safe_mask != all_mask &&
					preview_eval_count < max_attacker_preview_evals)
				{
					consider_mask(vig_or_safe_mask);
				}
			}

			// Candidate 3: single greedy improvement pass over best mask so far.
			if (eligible.size() > 1 &&
				best_score < 50000 &&
				preview_eval_count < max_attacker_preview_evals)
			{
				struct FailedToggle
				{
					const SnapshotEntry* entry = nullptr;
					std::uint8_t old_bit = 0;
				};
				std::vector<FailedToggle> failed_toggles;
				std::size_t toggles_evaluated = 0;
				std::vector<std::uint8_t> trial = best_mask;
				for (std::size_t i = 0; i < eligible.size(); ++i)
				{
					if (preview_eval_count >= max_attacker_preview_evals)
					{
						break;
					}
					if (!opp_blockers.empty() &&
						toggles_evaluated >= max_attacker_search_candidates)
					{
						break;
					}
					const std::uint8_t old_bit = trial[i];
					bool skip_redundant = false;
					for (const FailedToggle& ft : failed_toggles)
					{
						if (ft.old_bit == old_bit &&
							same_blocker_signature(*eligible[i], *ft.entry))
						{
							skip_redundant = true;
							break;
						}
					}
					if (skip_redundant)
					{
						continue;
					}
					trial[i] = (old_bit == 0) ? 1 : 0;
					++toggles_evaluated;
					const int s = eval_attack_mask(trial);
					if (s > best_score)
					{
						best_score = s;
						best_mask = trial;
						failed_toggles.clear();
					}
					else
					{
						trial[i] = old_bit;
						failed_toggles.push_back(FailedToggle{ eligible[i], old_bit });
					}
				}
			}

			std::vector<int> chosen;
			for (std::size_t i = 0; i < eligible.size(); ++i)
			{
				if (best_mask[i] != 0)
				{
					chosen.push_back(eligible[i]->perm->instance_id);
				}
			}
			return chosen;
		}

		std::vector<BlockAssignment> choose_blockers(
			const MatchState& state,
			const CardCatalog& catalog,
			int ai_player)
		{
			const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
			std::vector<const SnapshotEntry*> attackers;
			for (const int id : state.combat.attackers)
			{
				if (const SnapshotEntry* entry = snap.find(id); entry != nullptr && entry->is_creature)
				{
					attackers.push_back(entry);
				}
			}
			std::vector<const SnapshotEntry*> available_blockers;
			for (const SnapshotEntry& entry : snap.entries())
			{
				if (entry.is_creature &&
					entry.perm->controller == ai_player &&
					!entry.perm->tapped &&
					!entry.keywords.has(Keyword::cant_block))
				{
					available_blockers.push_back(&entry);
				}
			}
			CombatPreviewScratch combat_scratch;
			return choose_blockers_with_snapshot(
				state, snap, catalog, ai_player, attackers, available_blockers, combat_scratch);
		}
	}
}
