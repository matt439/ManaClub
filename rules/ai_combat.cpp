#include "rules/internal/ai_internal.h"
#include "rules/compact_sort.h"
#include "rules/ai.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>
#include <vector>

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
	constexpr std::size_t max_blocker_beam_width = 6;
	constexpr std::size_t max_distinct_blockers = 8;
	constexpr std::size_t max_gang_blockers = 8;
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
		return a.perm->card_id == b.perm->card_id && a.perm->is_token == b.perm->is_token &&
			   a.power == b.power && a.toughness == b.toughness &&
			   a.perm->damage == b.perm->damage &&
			   a.perm->dealt_deathtouch_damage == b.perm->dealt_deathtouch_damage &&
			   a.perm->shield_counters == b.perm->shield_counters &&
			   a.perm->stun_counters == b.perm->stun_counters &&
			   a.perm->charge_counters == b.perm->charge_counters && a.ward_cost == b.ward_cost &&
			   a.keywords == b.keywords && a.protection_colors == b.protection_colors &&
			   summarize_prevent_next_damage(*a.perm) == summarize_prevent_next_damage(*b.perm);
	}

	bool has_attached_buff_aura(const BattlefieldSnapshot& snap, int host_id) noexcept
	{
		for (const SnapshotEntry& e : snap.entries())
		{
			if (e.is_aura && e.perm != nullptr && e.perm->attached_to == host_id &&
				e.def != nullptr && !e.def->static_buffs.empty())
			{
				return true;
			}
		}
		return false;
	}

	bool blocks_lex_less(const std::vector<BlockAssignment>& a,
						 const std::vector<BlockAssignment>& b) noexcept
	{
		const std::size_t n = std::min(a.size(), b.size());
		for (std::size_t i = 0; i < n; ++i)
		{
			if (a[i].attacker_id != b[i].attacker_id)
			{
				return a[i].attacker_id < b[i].attacker_id;
			}
			if (a[i].blocker_id != b[i].blocker_id)
			{
				return a[i].blocker_id < b[i].blocker_id;
			}
		}
		return a.size() < b.size();
	}

	bool blocker_order_matters(const BattlefieldSnapshot& snap, const SnapshotEntry& atk,
							   const SnapshotEntry& b1, const SnapshotEntry& b2) noexcept
	{
		const bool b1_aura_lord = has_attached_buff_aura(snap, b1.perm->instance_id);
		const bool b2_aura_lord = has_attached_buff_aura(snap, b2.perm->instance_id);
		if (same_blocker_signature(b1, b2) && b1_aura_lord == b2_aura_lord)
		{
			return false;
		}
		// Ordering matters when toughness/keywords/lords differ (e.g. deathtouch + first_strike,
		// indestructible, lifelink, trample, lord-death cascades, or saving a higher-value
		// creature).
		if (atk.keywords.has(Keyword::first_strike) || atk.keywords.has(Keyword::double_strike) ||
			atk.keywords.has(Keyword::deathtouch) || atk.keywords.has(Keyword::trample))
		{
			return true;
		}
		const bool b1_lord = (b1.def != nullptr && !b1.def->static_buffs.empty()) || b1_aura_lord;
		const bool b2_lord = (b2.def != nullptr && !b2.def->static_buffs.empty()) || b2_aura_lord;
		return b1.toughness != b2.toughness || b1.perm->damage != b2.perm->damage ||
			   b1.perm->shield_counters != b2.perm->shield_counters ||
			   summarize_prevent_next_damage(*b1.perm) != summarize_prevent_next_damage(*b2.perm) ||
			   b1.keywords != b2.keywords || b1.protection_colors != b2.protection_colors ||
			   b1_lord || b2_lord || creature_value(b1) != creature_value(b2);
	}

	struct BlockerOrderKey
	{
		int indestructible = 0;
		int remaining_toughness = 0;
		int neg_threat = 0;
		int neg_power = 0;
		int instance_id = 0;
	};

	BlockerOrderKey make_blocker_order_key(const SnapshotEntry& blk, bool atk_deathtouch) noexcept
	{
		const bool ind = blk.keywords.has(Keyword::indestructible) || blk.perm->shield_counters > 0;
		const int rem_t = lethal_damage_needed(atk_deathtouch, blk.toughness, blk.perm->damage,
											   blk.perm->dealt_deathtouch_damage);
		const int threat = creature_value(blk);
		return BlockerOrderKey{ind ? 1 : 0, rem_t, -threat, -blk.power, blk.perm->instance_id};
	}

	bool blocker_order_key_less(const BlockerOrderKey& a, const BlockerOrderKey& b) noexcept
	{
		if (a.indestructible != b.indestructible)
			return a.indestructible < b.indestructible;
		if (a.remaining_toughness != b.remaining_toughness)
			return a.remaining_toughness < b.remaining_toughness;
		if (a.neg_threat != b.neg_threat)
			return a.neg_threat < b.neg_threat;
		if (a.neg_power != b.neg_power)
			return a.neg_power < b.neg_power;
		return a.instance_id < b.instance_id;
	}

	bool has_first_strike_or_double_strike(const SnapshotEntry& entry) noexcept
	{
		return entry.keywords.has(Keyword::first_strike) ||
			   entry.keywords.has(Keyword::double_strike);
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
		int ally_value_delta = 0;
	};

	int lookup_ally_target_id(const MatchState& state,
							  std::span<const AttackerTarget> override_targets,
							  int attacker_id) noexcept
	{
		if (!override_targets.empty())
		{
			for (const AttackerTarget& t : override_targets)
			{
				if (t.attacker_id == attacker_id)
				{
					return t.ally_perm_id;
				}
			}
			return 0;
		}
		return attacker_target_ally(state.combat, attacker_id);
	}

	int compute_non_mutating_prevention(const MatchState& state, int target_perm_id,
										int target_controller, int amount) noexcept
	{
		int remaining = amount;
		auto consume_from = [&](const Permanent& holder, bool allow_self_only) noexcept
		{
			for (const ReplacementDef& rep : holder.replacements)
			{
				if (remaining <= 0)
				{
					break;
				}
				if (rep.kind != ReplacementKind::prevent_next_damage || rep.amount <= 0)
				{
					continue;
				}
				const bool scope_ok =
					allow_self_only
						? true
						: (!rep.self_only &&
						   (!rep.controller_only || holder.controller == target_controller));
				if (!scope_ok)
				{
					continue;
				}
				remaining -= std::min(remaining, rep.amount);
			}
		};
		for (const Permanent& holder : state.battlefield)
		{
			if (holder.instance_id == target_perm_id)
			{
				consume_from(holder, true);
				break;
			}
		}
		if (remaining > 0)
		{
			for (const Permanent& other : state.battlefield)
			{
				if (other.instance_id == target_perm_id)
				{
					continue;
				}
				consume_from(other, false);
				if (remaining <= 0)
				{
					break;
				}
			}
		}
		return std::max(0, remaining);
	}

	int estimate_ally_damage_from_preview(const MatchState& state, const BattlefieldSnapshot& snap,
										  const SnapshotEntry& atk_entry,
										  const CombatOutcomePreview& preview,
										  int target_ally_id) noexcept
	{
		if (state.combat.prevent_combat_damage || atk_entry.perm == nullptr || atk_entry.power <= 0)
		{
			return 0;
		}
		const SnapshotEntry* ally_entry =
			(target_ally_id != 0) ? snap.find(target_ally_id) : nullptr;
		if (ally_entry != nullptr && ally_entry->perm != nullptr &&
			source_matches_protection(ally_entry->protection_colors, atk_entry.def))
		{
			return 0;
		}

		// preview_combat_outcomes_with_snapshot suppresses player damage when
		// state.combat.attacker_ally_targets redirects this attacker to an ally.
		const bool atk_ds = atk_entry.keywords.has(Keyword::double_strike);
		const bool atk_has_fs = has_first_strike_or_double_strike(atk_entry);
		const bool atk_dt = atk_entry.keywords.has(Keyword::deathtouch);
		const bool atk_trample = atk_entry.keywords.has(Keyword::trample);

		int raw_ally_dmg = 0;
		if (preview.blocker_ids.empty())
		{
			raw_ally_dmg = atk_entry.power * (atk_ds ? 2 : 1);
		}
		else if (!atk_trample)
		{
			return 0;
		}
		else
		{
			struct SimBlk
			{
				const SnapshotEntry* entry = nullptr;
				int damage = 0;
				int shield = 0;
				bool dealt_dt = false;
				bool alive = true;
			};
			std::vector<SimBlk> sim_blks;
			sim_blks.reserve(preview.blocker_ids.size());
			bool any_blk_fs = false;
			for (const int bid : preview.blocker_ids)
			{
				const SnapshotEntry* blk = snap.find(bid);
				if (blk == nullptr || blk->perm == nullptr)
				{
					continue;
				}
				if (has_first_strike_or_double_strike(*blk))
				{
					any_blk_fs = true;
				}
				sim_blks.push_back(SimBlk{blk, blk->perm->damage, blk->perm->shield_counters,
										  blk->perm->dealt_deathtouch_damage, true});
			}

			int atk_damage = atk_entry.perm->damage;
			int atk_shield = atk_entry.perm->shield_counters;
			bool atk_dealt_dt = atk_entry.perm->dealt_deathtouch_damage;
			bool atk_alive = true;

			auto run_step = [&](bool fs_step) noexcept
			{
				if (!atk_alive)
				{
					return;
				}
				const bool atk_strikes = fs_step ? atk_has_fs : (!atk_has_fs || atk_ds);
				if (atk_strikes)
				{
					int rem_dmg = atk_entry.power;
					for (SimBlk& sb : sim_blks)
					{
						if (!sb.alive || rem_dmg <= 0)
						{
							continue;
						}
						const int need = lethal_damage_needed(atk_dt, sb.entry->toughness,
															  sb.damage, sb.dealt_dt);
						const int assigned = std::min(rem_dmg, need);
						rem_dmg -= assigned;
						if (assigned <= 0)
						{
							continue;
						}
						const bool prot =
							source_matches_protection(sb.entry->protection_colors, atk_entry.def);
						if (!prot)
						{
							const bool ind = sb.entry->keywords.has(Keyword::indestructible);
							if (sb.shield > 0 && !ind &&
								(atk_dt || sb.damage + assigned >= sb.entry->toughness))
							{
								--sb.shield;
							}
							else
							{
								sb.damage += assigned;
								if (atk_dt)
								{
									sb.dealt_dt = true;
								}
							}
						}
					}
					if (rem_dmg > 0)
					{
						raw_ally_dmg += rem_dmg;
					}
				}

				int incoming_atk_dmg = 0;
				bool incoming_atk_dt = false;
				for (const SimBlk& sb : sim_blks)
				{
					if (!sb.alive || sb.entry->power <= 0)
					{
						continue;
					}
					const bool blk_has_fs = has_first_strike_or_double_strike(*sb.entry);
					const bool blk_ds = sb.entry->keywords.has(Keyword::double_strike);
					const bool blk_strikes = fs_step ? blk_has_fs : (!blk_has_fs || blk_ds);
					if (!blk_strikes)
					{
						continue;
					}
					if (source_matches_protection(atk_entry.protection_colors, sb.entry->def))
					{
						continue;
					}
					incoming_atk_dmg += sb.entry->power;
					if (sb.entry->keywords.has(Keyword::deathtouch))
					{
						incoming_atk_dt = true;
					}
				}
				if (incoming_atk_dmg > 0)
				{
					const bool atk_ind = atk_entry.keywords.has(Keyword::indestructible);
					if (atk_shield > 0 && !atk_ind &&
						(incoming_atk_dt || atk_damage + incoming_atk_dmg >= atk_entry.toughness))
					{
						--atk_shield;
					}
					else
					{
						atk_damage += incoming_atk_dmg;
						if (incoming_atk_dt)
						{
							atk_dealt_dt = true;
						}
					}
				}

				for (SimBlk& sb : sim_blks)
				{
					if (sb.alive && !sb.entry->keywords.has(Keyword::indestructible) &&
						(sb.dealt_dt || sb.damage >= sb.entry->toughness))
					{
						sb.alive = false;
					}
				}
				if (!atk_entry.keywords.has(Keyword::indestructible) &&
					(atk_dealt_dt || atk_damage >= atk_entry.toughness))
				{
					atk_alive = false;
				}
			};

			if (atk_has_fs || any_blk_fs)
			{
				run_step(true);
			}
			run_step(false);
		}

		if (raw_ally_dmg <= 0)
		{
			return 0;
		}
		if (ally_entry != nullptr && ally_entry->perm != nullptr)
		{
			return compute_non_mutating_prevention(state, target_ally_id,
												   ally_entry->perm->controller, raw_ally_dmg);
		}
		return raw_ally_dmg;
	}

	int score_ally_loyalty_damage(const SnapshotEntry& ally_entry, int damage,
								  const CardCatalog& catalog) noexcept
	{
		if (damage <= 0 || ally_entry.perm == nullptr || ally_entry.def == nullptr ||
			!ally_entry.is_ally)
		{
			return 0;
		}
		const int loyalty = std::max(0, ally_entry.perm->loyalty_counters);
		if (loyalty <= 0)
		{
			return 0;
		}
		const int aval = ally_value(*ally_entry.perm, *ally_entry.def, catalog);
		if (damage >= loyalty)
		{
			return aval;
		}
		return std::max(damage * 5, (aval * damage) / std::max(1, loyalty));
	}

	CombatScoreSummary
	score_combat_previews(const MatchState& state, const BattlefieldSnapshot& snap,
						  const CardCatalog& catalog, int attacking_player,
						  std::span<const CombatOutcomePreview> previews,
						  std::span<const AttackerTarget> override_ally_targets = {}) noexcept
	{
		const int defending_player = 1 - attacking_player;
		const int atk_life = state.players[static_cast<std::size_t>(attacking_player)].life;
		const int def_life = state.players[static_cast<std::size_t>(defending_player)].life;

		struct AllyDmgAccum
		{
			int ally_id = 0;
			int damage = 0;
		};
		std::array<AllyDmgAccum, 8> ally_dmg{};
		std::size_t ally_dmg_count = 0;
		auto add_ally_dmg = [&](int ally_id, int dmg) noexcept
		{
			if (ally_id <= 0 || dmg <= 0)
			{
				return;
			}
			for (std::size_t i = 0; i < ally_dmg_count; ++i)
			{
				if (ally_dmg[i].ally_id == ally_id)
				{
					ally_dmg[i].damage += dmg;
					return;
				}
			}
			if (ally_dmg_count < ally_dmg.size())
			{
				ally_dmg[ally_dmg_count++] = AllyDmgAccum{ally_id, dmg};
			}
		};

		CombatScoreSummary s;
		for (const CombatOutcomePreview& preview : previews)
		{
			const SnapshotEntry* atk_entry = snap.find(preview.attacker_id);
			if (atk_entry == nullptr)
			{
				continue;
			}
			const int target_ally_id =
				lookup_ally_target_id(state, override_ally_targets, preview.attacker_id);
			if (target_ally_id != 0)
			{
				const int dmg = estimate_ally_damage_from_preview(state, snap, *atk_entry, preview,
																  target_ally_id);
				add_ally_dmg(target_ally_id, dmg);
			}
			else
			{
				const int face_dmg =
					preview.unblocked_damage_to_player + preview.trample_damage_to_player;
				s.def_damage_taken += face_dmg;
				if (face_dmg > 0)
				{
					s.atk_triggers += trigger_combat_damage_bonus(*atk_entry->def, catalog);
				}
			}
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
		}

		for (std::size_t i = 0; i < ally_dmg_count; ++i)
		{
			if (const SnapshotEntry* ally_entry = snap.find(ally_dmg[i].ally_id))
			{
				s.ally_value_delta +=
					score_ally_loyalty_damage(*ally_entry, ally_dmg[i].damage, catalog);
			}
		}

		s.atk_life_after = atk_life + s.atk_lifelink;
		s.def_life_after = def_life - s.def_damage_taken + s.def_lifelink;

		bool def_dies_in_first_strike = false;
		if (s.def_life_after > 0 && def_life - s.def_damage_taken <= 0 && s.def_lifelink > 0)
		{
			int fs_damage = 0;
			int fs_def_lifelink = 0;
			for (const CombatOutcomePreview& preview : previews)
			{
				if (lookup_ally_target_id(state, override_ally_targets, preview.attacker_id) == 0)
				{
					fs_damage += preview.first_strike_player_damage;
				}
				fs_def_lifelink += preview.first_strike_blocker_lifelink_gain;
			}
			const int fs_def_life = def_life - fs_damage + fs_def_lifelink;
			if (fs_def_life <= 0)
			{
				def_dies_in_first_strike = true;
				s.def_life_after = fs_def_life;
			}
		}

		const int board_delta = s.def_loss_value - s.atk_loss_value + s.ally_value_delta;
		if (s.def_life_after <= 0 || def_dies_in_first_strike)
		{
			// Lethal attack: strongly dominates non-lethal lines while breaking ties cleanly.
			s.attacker_score = 100000 + board_delta + (s.atk_life_after - s.def_life_after);
			return s;
		}

		const int life_delta = (life_utility(s.atk_life_after) - life_utility(atk_life)) -
							   (life_utility(s.def_life_after) - life_utility(def_life));
		s.attacker_score = board_delta + life_delta + s.atk_triggers;
		return s;
	}

	int estimated_attacker_threat(const SnapshotEntry& atk, const CardCatalog& catalog) noexcept
	{
		const int hits = atk.keywords.has(Keyword::double_strike) ? 2 : 1;
		int threat = atk.power * hits * 4;
		if (atk.keywords.has(Keyword::trample))
			threat += 6;
		if (atk.keywords.has(Keyword::lifelink))
			threat += atk.power * hits * 2;
		if (atk.keywords.has(Keyword::menace))
			threat += 3;
		if (atk.keywords.has(Keyword::deathtouch))
			threat += 4;
		threat += trigger_combat_damage_bonus(*atk.def, catalog);
		return threat;
	}

	int blocker_diversity_priority(const SnapshotEntry& blk) noexcept
	{
		int score = 0;
		if (blk.keywords.has(Keyword::deathtouch))
			score += 30;
		if (blk.keywords.has(Keyword::first_strike))
			score += 25;
		if (blk.keywords.has(Keyword::double_strike))
			score += 28;
		if (blk.keywords.has(Keyword::indestructible))
			score += 24;
		if (blk.perm->shield_counters > 0)
			score += 16;
		if (!blk.protection_colors.empty())
			score += 14;
		if (blk.keywords.has(Keyword::lifelink))
			score += 18;
		score += blk.power * 2 + blk.toughness;
		return score;
	}

	struct BlockerCandidate
	{
		std::size_t primary_idx = 0;
		std::optional<std::size_t> duplicate_idx{};
	};

	std::vector<BlockerCandidate>
	select_distinct_blocker_candidates(const std::vector<const SnapshotEntry*>& blockers,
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
				distinct.push_back(BlockerCandidate{idx, std::nullopt});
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

		compact_sort(distinct.begin(), distinct.end(),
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
										{ return cand.primary_idx == cheapest.primary_idx; });
		if (found == distinct.end())
		{
			distinct.back() = cheapest;
		}
		return distinct;
	}

	std::vector<BlockAssignment> choose_blockers_with_snapshot(
		const MatchState& state, const BattlefieldSnapshot& snap, const CardCatalog& catalog,
		int defending_player, std::span<const SnapshotEntry* const> attackers_in,
		std::span<const SnapshotEntry* const> available_blockers,
		CombatPreviewScratch& combat_scratch, std::size_t* preview_eval_count = nullptr,
		std::span<const AttackerTarget> override_ally_targets = {})
	{
		if (attackers_in.empty() || available_blockers.empty())
		{
			return {};
		}

		const int attacking_player = 1 - defending_player;
		const int def_life = state.players[static_cast<std::size_t>(defending_player)].life;
		const int atk_life = state.players[static_cast<std::size_t>(attacking_player)].life;

		std::vector<const SnapshotEntry*> attackers(attackers_in.begin(), attackers_in.end());
		compact_sort(attackers.begin(), attackers.end(),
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

		std::vector<const SnapshotEntry*> blockers(available_blockers.begin(),
												   available_blockers.end());
		compact_sort(blockers.begin(), blockers.end(),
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
		std::vector<std::vector<std::size_t>> attacker_legal_blockers(attackers.size());
		for (std::size_t i = attackers.size(); i > 0; --i)
		{
			const SnapshotEntry* atk = attackers[i - 1];
			const int target_ally =
				lookup_ally_target_id(state, override_ally_targets, atk->perm->instance_id);
			const int hits = atk->keywords.has(Keyword::double_strike) ? 2 : 1;
			const int dmg = (target_ally == 0) ? (atk->power * hits) : 0;
			suffix_damage[i - 1] = suffix_damage[i] + dmg;
		}
		for (std::size_t ai = 0; ai < attackers.size(); ++ai)
		{
			const SnapshotEntry* atk = attackers[ai];
			all_attacker_ids.push_back(atk->perm->instance_id);
			std::vector<std::size_t>& legal = attacker_legal_blockers[ai];
			for (std::size_t bi = 0; bi < blockers.size(); ++bi)
			{
				if (snap.can_block_pair(*blockers[bi], *atk))
				{
					legal.push_back(bi);
				}
			}
		}

		auto blocker_trample_absorb =
			[](const SnapshotEntry& atk, const SnapshotEntry& blk, int total_dmg) noexcept
		{
			if (total_dmg <= 0)
			{
				return 0;
			}
			if (blk.keywords.has(Keyword::indestructible))
			{
				return total_dmg;
			}
			if (!has_first_strike_or_double_strike(atk) && has_first_strike_or_double_strike(blk) &&
				blk.power > 0 && !atk.keywords.has(Keyword::indestructible) &&
				atk.perm->shield_counters <= 0 &&
				!source_matches_protection(atk.protection_colors, blk.def))
			{
				if (blk.keywords.has(Keyword::deathtouch) ||
					blk.power >= atk.toughness - atk.perm->damage)
				{
					return total_dmg;
				}
			}
			const int per_hit =
				lethal_damage_needed(atk.keywords.has(Keyword::deathtouch), blk.toughness,
									 blk.perm->damage, blk.perm->dealt_deathtouch_damage);
			const int strikes =
				(atk.keywords.has(Keyword::double_strike) && blk.perm->shield_counters > 0) ? 2 : 1;
			return std::min(total_dmg, per_hit * strikes);
		};

		struct BeamAllyDmg
		{
			int ally_id = 0;
			int damage = 0;
		};
		struct BeamState
		{
			std::vector<BlockAssignment> blocks;
			std::vector<std::uint8_t> used;
			std::array<BeamAllyDmg, 8> ally_dmg{};
			std::size_t ally_dmg_count = 0;
			int board_delta_for_atk = 0; // def_loss - atk_loss
			int damage_so_far = 0;
			int def_gain_so_far = 0;
			int fs_damage_so_far = 0;
			int fs_def_gain_so_far = 0;
			int atk_gain_so_far = 0;
			int atk_triggers_so_far = 0;
			int beam_def_score = 0;
			bool blocked_current = false;
		};

		// Scratch buffers reused by estimate_remaining_unblocked_damage().
		std::vector<std::uint8_t> est_used;
		std::vector<std::size_t> est_rem_atks;
		std::vector<int> est_rem_unstopped;
		std::vector<std::size_t> est_cand_blks;
		std::vector<std::size_t> est_pick_blks;
		est_used.reserve(blockers.size());
		est_rem_atks.reserve(attackers.size());
		est_rem_unstopped.reserve(attackers.size());
		est_cand_blks.reserve(blockers.size());
		est_pick_blks.reserve(blockers.size());

		auto estimate_remaining_unblocked_damage = [&](const BeamState& bs,
													   std::size_t next_atk_idx) -> int
		{
			if (next_atk_idx >= attackers.size() || suffix_damage[next_atk_idx] <= 0)
			{
				return 0;
			}
			bool any_unused = false;
			for (const std::uint8_t u : bs.used)
			{
				if (u == 0)
				{
					any_unused = true;
					break;
				}
			}
			if (!any_unused)
			{
				return suffix_damage[next_atk_idx];
			}

			est_used = bs.used;
			est_rem_atks.clear();
			est_rem_unstopped.assign(attackers.size(), 0);
			bool any_rem_flying = false;
			for (std::size_t k = next_atk_idx; k < attackers.size(); ++k)
			{
				const SnapshotEntry* ra = attackers[k];
				if (lookup_ally_target_id(state, override_ally_targets, ra->perm->instance_id) !=
					0)
				{
					continue;
				}
				const int hits = ra->keywords.has(Keyword::double_strike) ? 2 : 1;
				const int dmg = ra->power * hits;
				if (dmg <= 0)
				{
					continue;
				}
				est_rem_atks.push_back(k);
				est_rem_unstopped[k] = dmg;
				if (ra->keywords.has(Keyword::flying))
				{
					any_rem_flying = true;
				}
			}

			// Greedily assign remaining unused blockers to the attacker yielding the
			// largest damage prevented per required blocker so conservation lines
			// do not suffer false lethal cliffs from raw suffix_damage.
			while (!est_rem_atks.empty())
			{
				std::size_t best_pos = est_rem_atks.size();
				int best_gain = 0;
				int best_req = 1;
				std::vector<std::size_t> best_assign;

				for (std::size_t rp = 0; rp < est_rem_atks.size(); ++rp)
				{
					const std::size_t k = est_rem_atks[rp];
					const SnapshotEntry* ra = attackers[k];
					const int rem_dmg = est_rem_unstopped[k];
					const int req = ra->keywords.has(Keyword::menace) ? 2 : 1;
					const bool ra_trample = ra->keywords.has(Keyword::trample);
					const bool ra_flying = ra->keywords.has(Keyword::flying);

					est_cand_blks.clear();
					for (const std::size_t bi : attacker_legal_blockers[k])
					{
						if (est_used[bi] == 0)
						{
							est_cand_blks.push_back(bi);
						}
					}
					if (static_cast<int>(est_cand_blks.size()) < req)
					{
						continue;
					}

					int gain = 0;
					est_pick_blks.clear();
					if (ra_trample)
					{
						compact_sort(
							est_cand_blks.begin(), est_cand_blks.end(),
							[&](std::size_t a, std::size_t b) noexcept
							{
								const int aa = blocker_trample_absorb(*ra, *blockers[a], rem_dmg);
								const int ab = blocker_trample_absorb(*ra, *blockers[b], rem_dmg);
								if (aa != ab)
								{
									return aa > ab;
								}
								if (any_rem_flying && !ra_flying)
								{
									const bool af = blockers[a]->keywords.has(Keyword::flying) ||
													blockers[a]->keywords.has(Keyword::reach);
									const bool bf = blockers[b]->keywords.has(Keyword::flying) ||
													blockers[b]->keywords.has(Keyword::reach);
									if (af != bf)
									{
										return !af;
									}
								}
								return a < b;
							});
						int absorbed = 0;
						for (int p = 0; p < req; ++p)
						{
							const std::size_t bi = est_cand_blks[static_cast<std::size_t>(p)];
							est_pick_blks.push_back(bi);
							absorbed += blocker_trample_absorb(*ra, *blockers[bi], rem_dmg);
						}
						gain = std::min(rem_dmg, absorbed);
					}
					else
					{
						compact_sort(
							est_cand_blks.begin(), est_cand_blks.end(),
							[&](std::size_t a, std::size_t b) noexcept
							{
								if (any_rem_flying && !ra_flying)
								{
									const bool af = blockers[a]->keywords.has(Keyword::flying) ||
													blockers[a]->keywords.has(Keyword::reach);
									const bool bf = blockers[b]->keywords.has(Keyword::flying) ||
													blockers[b]->keywords.has(Keyword::reach);
									if (af != bf)
									{
										return !af;
									}
								}
								const int ta = blockers[a]->toughness - blockers[a]->perm->damage;
								const int tb = blockers[b]->toughness - blockers[b]->perm->damage;
								if (ta != tb)
								{
									return ta < tb;
								}
								return a < b;
							});
						for (int p = 0; p < req; ++p)
						{
							est_pick_blks.push_back(est_cand_blks[static_cast<std::size_t>(p)]);
						}
						gain = rem_dmg;
					}

					if (gain <= 0)
					{
						continue;
					}
					const bool better = (best_pos == est_rem_atks.size()) ||
										(gain * best_req > best_gain * req) ||
										(gain * best_req == best_gain * req && gain > best_gain);
					if (better)
					{
						best_pos = rp;
						best_gain = gain;
						best_req = req;
						best_assign = est_pick_blks;
					}
				}

				if (best_pos == est_rem_atks.size())
				{
					break;
				}
				const std::size_t chosen_k = est_rem_atks[best_pos];
				est_rem_unstopped[chosen_k] = std::max(0, est_rem_unstopped[chosen_k] - best_gain);
				for (const std::size_t bi : best_assign)
				{
					est_used[bi] = 1;
				}
				est_rem_atks.erase(est_rem_atks.begin() + static_cast<std::ptrdiff_t>(best_pos));
			}

			// Any remaining unused blockers can still pile onto already-blocked trample attackers.
			for (std::size_t k = next_atk_idx; k < attackers.size(); ++k)
			{
				if (est_rem_unstopped[k] <= 0 || !attackers[k]->keywords.has(Keyword::trample))
				{
					continue;
				}
				const SnapshotEntry* ra = attackers[k];
				const int ra_total_dmg =
					ra->power * (ra->keywords.has(Keyword::double_strike) ? 2 : 1);
				if (est_rem_unstopped[k] >= ra_total_dmg)
				{
					// Never received its required blocker(s) in the main pass.
					continue;
				}
				est_cand_blks.clear();
				for (const std::size_t bi : attacker_legal_blockers[k])
				{
					if (est_used[bi] == 0)
					{
						est_cand_blks.push_back(bi);
					}
				}
				if (!est_cand_blks.empty())
				{
					compact_sort(est_cand_blks.begin(), est_cand_blks.end(),
								 [&](std::size_t a, std::size_t b) noexcept
								 {
									 const int aa = blocker_trample_absorb(*ra, *blockers[a],
																		   est_rem_unstopped[k]);
									 const int ab = blocker_trample_absorb(*ra, *blockers[b],
																		   est_rem_unstopped[k]);
									 if (aa != ab)
									 {
										 return aa > ab;
									 }
									 return a < b;
								 });
					for (const std::size_t bi : est_cand_blks)
					{
						if (est_rem_unstopped[k] <= 0)
						{
							break;
						}
						const int absorb =
							blocker_trample_absorb(*ra, *blockers[bi], est_rem_unstopped[k]);
						if (absorb <= 0)
						{
							continue;
						}
						est_rem_unstopped[k] = std::max(0, est_rem_unstopped[k] - absorb);
						est_used[bi] = 1;
					}
				}
			}

			int unblocked_dmg = 0;
			for (std::size_t k = next_atk_idx; k < attackers.size(); ++k)
			{
				unblocked_dmg += est_rem_unstopped[k];
			}
			return unblocked_dmg;
		};

		auto count_preview_eval = [preview_eval_count]() noexcept
		{
			if (preview_eval_count != nullptr)
			{
				++(*preview_eval_count);
			}
		};

		auto compute_beam_def_score = [&](const BeamState& bs, std::size_t next_atk_idx)
		{
			const int board_delta_for_def = -bs.board_delta_for_atk;
			const int fs_est_def_life = def_life - bs.fs_damage_so_far + bs.fs_def_gain_so_far;
			if (fs_est_def_life <= 0)
			{
				// Strictly worse than surviving first strike while minimizing overkill
				// so later first-strike lifelink blockers in the beam can save us.
				return -200000 + fs_est_def_life * 100 + board_delta_for_def;
			}
			const int rem_unblocked = estimate_remaining_unblocked_damage(bs, next_atk_idx);
			const int est_def_life =
				def_life - bs.damage_so_far + bs.def_gain_so_far - rem_unblocked;
			const int est_atk_life = atk_life + bs.atk_gain_so_far;
			if (est_def_life <= 0)
			{
				// Prefer minimizing overkill so lifelink blockers later in the beam can save us.
				return -100000 + est_def_life * 100 + board_delta_for_def;
			}
			const int life_delta_for_def = (life_utility(est_def_life) - life_utility(def_life)) -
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
		std::vector<BlockAssignment> gang_blocks;
		std::vector<CombatOutcomePreview> preview_scratch;
		preview_scratch.reserve(attackers.size());

		for (std::size_t ai = 0; ai < attackers.size(); ++ai)
		{
			const SnapshotEntry* atk = attackers[ai];
			const bool has_menace = atk->keywords.has(Keyword::menace);
			const bool atk_has_trample = atk->keywords.has(Keyword::trample);
			const bool atk_has_fs = has_first_strike_or_double_strike(*atk);
			const int atk_hits = atk->keywords.has(Keyword::double_strike) ? 2 : 1;
			const int atk_total_dmg = atk->power * atk_hits;
			const int atk_needed = std::max(0, atk->toughness - atk->perm->damage);
			single_atk_id[0] = atk->perm->instance_id;

			const std::vector<std::size_t>& legal_indices = attacker_legal_blockers[ai];

			std::vector<BeamState> next_beam;
			next_beam.reserve(beam.size() * 12);

			auto make_option =
				[&](const BeamState& base, std::span<const std::size_t> chosen_bi,
					std::span<const BlockAssignment> opt_blocks) -> std::optional<BeamState>
			{
				count_preview_eval();
				preview_combat_outcomes_with_snapshot(state, snap, catalog, single_atk_id,
													  opt_blocks, preview_scratch, combat_scratch);
				if (preview_scratch.empty())
				{
					return std::nullopt;
				}
				const CombatOutcomePreview& p = preview_scratch.front();
				const int target_ally_id =
					lookup_ally_target_id(state, override_ally_targets, atk->perm->instance_id);
				int face_dmg = 0;
				int ally_loss_val = 0;
				int ally_dmg_dealt = 0;
				int trigs = trigger_attack_bonus(*atk->def, catalog);
				if (target_ally_id != 0)
				{
					ally_dmg_dealt =
						estimate_ally_damage_from_preview(state, snap, *atk, p, target_ally_id);
					if (const SnapshotEntry* ally_e = snap.find(target_ally_id))
					{
						int prev_dmg = 0;
						for (std::size_t k = 0; k < base.ally_dmg_count; ++k)
						{
							if (base.ally_dmg[k].ally_id == target_ally_id)
							{
								prev_dmg = base.ally_dmg[k].damage;
								break;
							}
						}
						const int prev_score =
							score_ally_loyalty_damage(*ally_e, prev_dmg, catalog);
						const int new_score = score_ally_loyalty_damage(
							*ally_e, prev_dmg + ally_dmg_dealt, catalog);
						ally_loss_val = std::max(0, new_score - prev_score);
					}
				}
				else
				{
					face_dmg = p.unblocked_damage_to_player + p.trample_damage_to_player;
					if (face_dmg > 0)
					{
						trigs += trigger_combat_damage_bonus(*atk->def, catalog);
					}
				}
				int atk_loss = p.attacker_dies ? creature_value(*atk) : 0;
				int def_loss = ally_loss_val;
				for (const int dead_id : p.dead_blocker_ids)
				{
					if (const SnapshotEntry* dead_e = snap.find(dead_id))
					{
						def_loss += creature_value(*dead_e);
					}
				}

				BeamState ns = base;
				ns.blocked_current = !opt_blocks.empty();
				if (target_ally_id != 0 && ally_dmg_dealt > 0)
				{
					bool found_ally = false;
					for (std::size_t k = 0; k < ns.ally_dmg_count; ++k)
					{
						if (ns.ally_dmg[k].ally_id == target_ally_id)
						{
							ns.ally_dmg[k].damage += ally_dmg_dealt;
							found_ally = true;
							break;
						}
					}
					if (!found_ally && ns.ally_dmg_count < ns.ally_dmg.size())
					{
						ns.ally_dmg[ns.ally_dmg_count++] =
							BeamAllyDmg{target_ally_id, ally_dmg_dealt};
					}
				}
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
				ns.fs_damage_so_far += (target_ally_id == 0) ? p.first_strike_player_damage : 0;
				ns.fs_def_gain_so_far += p.first_strike_blocker_lifelink_gain;
				ns.atk_gain_so_far += p.attacker_lifelink_gain;
				ns.atk_triggers_so_far += trigs;
				ns.beam_def_score = compute_beam_def_score(ns, ai + 1);
				return ns;
			};

			auto push_option = [&](const BeamState& base, std::span<const std::size_t> chosen_bi,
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
						const std::array<std::size_t, 1> idx_arr = {bi};
						const std::array<BlockAssignment, 1> blk_arr = {BlockAssignment{
							blockers[bi]->perm->instance_id, atk->perm->instance_id}};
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
						const std::array<std::size_t, 2> idx_arr = {b1, b_dup};
						pair_blocks[0] = BlockAssignment{blockers[b1]->perm->instance_id,
														 atk->perm->instance_id};
						pair_blocks[1] = BlockAssignment{blockers[b_dup]->perm->instance_id,
														 atk->perm->instance_id};
						push_option(bs, idx_arr, pair_blocks);
					}
					for (std::size_t j = i + 1; j < candidates.size(); ++j)
					{
						const std::size_t b2 = candidates[j].primary_idx;
						const std::array<std::size_t, 2> idx_arr = {b1, b2};
						pair_blocks[0] = BlockAssignment{blockers[b1]->perm->instance_id,
														 atk->perm->instance_id};
						pair_blocks[1] = BlockAssignment{blockers[b2]->perm->instance_id,
														 atk->perm->instance_id};
						std::optional<BeamState> chosen_opt = make_option(bs, idx_arr, pair_blocks);

						if (blocker_order_matters(snap, *atk, *blockers[b1], *blockers[b2]))
						{
							pair_blocks[0] = BlockAssignment{blockers[b2]->perm->instance_id,
															 atk->perm->instance_id};
							pair_blocks[1] = BlockAssignment{blockers[b1]->perm->instance_id,
															 atk->perm->instance_id};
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

				// Option 3: bounded 3+ blocker gang-blocks when trample, first/double strike,
				// or high toughness makes 2 blockers insufficient.
				if (unused_legal.size() >= 3)
				{
					std::vector<std::vector<std::size_t>> gang_sets;
					auto add_gang_set = [&](std::vector<std::size_t> indices)
					{
						if (indices.size() < 3)
						{
							return;
						}
						if (indices.size() > max_gang_blockers)
						{
							indices.resize(max_gang_blockers);
						}
						compact_sort(indices.begin(), indices.end());
						indices.erase(std::unique(indices.begin(), indices.end()), indices.end());
						if (indices.size() < 3)
						{
							return;
						}
						if (std::find(gang_sets.begin(), gang_sets.end(), indices) ==
							gang_sets.end())
						{
							gang_sets.push_back(std::move(indices));
						}
					};

					const bool can_kill_atk =
						atk_needed > 0 && !atk->keywords.has(Keyword::indestructible);
					bool any_fs_blk = false;
					for (const std::size_t bi : unused_legal)
					{
						if (has_first_strike_or_double_strike(*blockers[bi]))
						{
							any_fs_blk = true;
							break;
						}
					}
					if (can_kill_atk && (atk->perm->shield_counters == 0 || any_fs_blk))
					{
						const bool atk_dt = atk->keywords.has(Keyword::deathtouch);
						auto build_kill_gang = [&](const std::vector<std::size_t>& ordered_pool)
						{
							std::vector<std::size_t> chosen;
							chosen.reserve(max_gang_blockers);
							int fs_soak = 0;
							int kill_dmg = 0;
							bool kill_dt = false;
							for (const std::size_t bi : ordered_pool)
							{
								if (chosen.size() >= max_gang_blockers)
								{
									break;
								}
								const SnapshotEntry* be = blockers[bi];
								if (be->power <= 0 && !atk_has_fs)
								{
									continue;
								}
								const bool blk_fs = has_first_strike_or_double_strike(*be);
								const bool blk_prot_atk =
									source_matches_protection(atk->protection_colors, be->def);
								if (!atk_has_fs)
								{
									if (be->power <= 0 || blk_prot_atk)
									{
										continue;
									}
									chosen.push_back(bi);
									kill_dmg += be->power;
									if (be->keywords.has(Keyword::deathtouch))
									{
										kill_dt = true;
									}
									if (kill_dt || kill_dmg >= atk_needed)
									{
										break;
									}
								}
								else
								{
									// First-strike/double-strike attackers can kill blockers before
									// regular-step blockers deal damage.
									const bool survives_fs =
										(fs_soak >= atk->power) ||
										be->keywords.has(Keyword::indestructible) ||
										be->perm->shield_counters > 0;
									if (!survives_fs && !blk_fs)
									{
										const int soak =
											atk_dt ? 1
												   : lethal_damage_needed(
														 false, be->toughness, be->perm->damage,
														 be->perm->dealt_deathtouch_damage);
										chosen.push_back(bi);
										fs_soak += std::max(0, soak);
										continue;
									}
									if (be->power <= 0 || blk_prot_atk)
									{
										continue;
									}
									chosen.push_back(bi);
									kill_dmg += be->power;
									if (be->keywords.has(Keyword::deathtouch))
									{
										kill_dt = true;
									}
									if (kill_dt || kill_dmg >= atk_needed)
									{
										break;
									}
								}
							}
							if ((kill_dt || kill_dmg >= atk_needed) && chosen.size() >= 3)
							{
								add_gang_set(std::move(chosen));
							}
						};

						// Strategy K1: cheapest-first (unused_legal is sorted by ascending
						// creature_value).
						build_kill_gang(unused_legal);

						// Strategy K2: highest power-to-value ratio first.
						std::vector<std::size_t> eff_pool = unused_legal;
						compact_sort(eff_pool.begin(), eff_pool.end(),
									 [&blockers](std::size_t a, std::size_t b) noexcept
									 {
										 const int pa = std::max(0, blockers[a]->power);
										 const int pb = std::max(0, blockers[b]->power);
										 const int va = std::max(1, creature_value(*blockers[a]));
										 const int vb = std::max(1, creature_value(*blockers[b]));
										 const int lhs = pa * vb;
										 const int rhs = pb * va;
										 if (lhs != rhs)
										 {
											 return lhs > rhs;
										 }
										 if (va != vb)
										 {
											 return va < vb;
										 }
										 return a < b;
									 });
						build_kill_gang(eff_pool);
					}

					if (atk_has_trample && atk_total_dmg > 0)
					{
						const int avail_life = def_life - bs.damage_so_far + bs.def_gain_so_far;
						auto build_soak_gang = [&](const std::vector<std::size_t>& ordered_pool)
						{
							std::vector<std::size_t> chosen;
							chosen.reserve(max_gang_blockers);
							int absorbed = 0;
							bool emitted_survive = false;
							for (const std::size_t bi : ordered_pool)
							{
								if (chosen.size() >= max_gang_blockers)
								{
									break;
								}
								const int a =
									blocker_trample_absorb(*atk, *blockers[bi], atk_total_dmg);
								if (a <= 0)
								{
									continue;
								}
								chosen.push_back(bi);
								absorbed += a;
								if (!emitted_survive && chosen.size() >= 3 && avail_life > 0 &&
									atk_total_dmg >= avail_life &&
									atk_total_dmg - absorbed < avail_life)
								{
									add_gang_set(chosen);
									emitted_survive = true;
								}
								if (absorbed >= atk_total_dmg)
								{
									break;
								}
							}
							if (absorbed > 0 && chosen.size() >= 3)
							{
								add_gang_set(std::move(chosen));
							}
						};

						// Strategy T1: cheapest-first soak.
						build_soak_gang(unused_legal);

						// Strategy T2: largest-absorb-first soak.
						std::vector<std::size_t> absorb_pool = unused_legal;
						compact_sort(absorb_pool.begin(), absorb_pool.end(),
									 [&](std::size_t a, std::size_t b) noexcept
									 {
										 const int aa = blocker_trample_absorb(*atk, *blockers[a],
																			   atk_total_dmg);
										 const int ab = blocker_trample_absorb(*atk, *blockers[b],
																			   atk_total_dmg);
										 if (aa != ab)
										 {
											 return aa > ab;
										 }
										 return a < b;
									 });
						build_soak_gang(absorb_pool);
					}

					const bool atk_dt = atk->keywords.has(Keyword::deathtouch);
					for (const std::vector<std::size_t>& gang : gang_sets)
					{
						bool all_same_sig = true;
						const bool first_aura =
							has_attached_buff_aura(snap, blockers[gang[0]]->perm->instance_id);
						for (std::size_t gi = 1; gi < gang.size(); ++gi)
						{
							const bool gi_aura =
								has_attached_buff_aura(snap, blockers[gang[gi]]->perm->instance_id);
							if (!same_blocker_signature(*blockers[gang[0]], *blockers[gang[gi]]) ||
								first_aura != gi_aura)
							{
								all_same_sig = false;
								break;
							}
						}

						std::vector<std::size_t> order1 = gang;
						if (!all_same_sig)
						{
							compact_stable_sort(
								order1.begin(), order1.end(),
								[&](std::size_t a, std::size_t b) noexcept
								{
									return blocker_order_key_less(
										make_blocker_order_key(*blockers[a], atk_dt),
										make_blocker_order_key(*blockers[b], atk_dt));
								});
						}
						gang_blocks.clear();
						gang_blocks.reserve(order1.size());
						for (const std::size_t bi : order1)
						{
							gang_blocks.push_back(BlockAssignment{blockers[bi]->perm->instance_id,
																  atk->perm->instance_id});
						}
						std::optional<BeamState> chosen_opt = make_option(bs, order1, gang_blocks);

						if (!all_same_sig)
						{
							std::vector<std::size_t> order2 = order1;
							std::reverse(order2.begin(), order2.end());
							if (order2 != order1)
							{
								gang_blocks.clear();
								for (const std::size_t bi : order2)
								{
									gang_blocks.push_back(BlockAssignment{
										blockers[bi]->perm->instance_id, atk->perm->instance_id});
								}
								std::optional<BeamState> rev_opt =
									make_option(bs, order2, gang_blocks);
								if (rev_opt.has_value() &&
									(!chosen_opt.has_value() ||
									 rev_opt->beam_def_score < chosen_opt->beam_def_score))
								{
									chosen_opt = std::move(rev_opt);
								}
							}
						}
						if (chosen_opt.has_value())
						{
							next_beam.push_back(std::move(*chosen_opt));
						}
					}
				}
			}

			compact_stable_sort(next_beam.begin(), next_beam.end(),
								[](const BeamState& a, const BeamState& b) noexcept
								{
									if (a.beam_def_score != b.beam_def_score)
									{
										return a.beam_def_score > b.beam_def_score;
									}
									if (a.blocks.size() != b.blocks.size())
									{
										return a.blocks.size() < b.blocks.size();
									}
									return blocks_lex_less(a.blocks, b.blocks);
								});
			if (next_beam.size() > max_blocker_beam_width)
			{
				// Reserve at least one slot for the best blocker-conserving continuation
				// and one for the best no-block-on-current-attacker continuation so greedy
				// blocking on early attackers cannot evict survival or value lines.
				std::size_t best_min_blocks_idx = 0;
				std::size_t best_no_block_idx = next_beam.size();
				for (std::size_t i = 0; i < next_beam.size(); ++i)
				{
					if (next_beam[i].blocks.size() < next_beam[best_min_blocks_idx].blocks.size())
					{
						best_min_blocks_idx = i;
					}
					if (best_no_block_idx == next_beam.size() && !next_beam[i].blocked_current)
					{
						best_no_block_idx = i;
					}
				}

				std::vector<std::size_t> keep;
				keep.reserve(max_blocker_beam_width);
				for (std::size_t i = 0; i < max_blocker_beam_width; ++i)
				{
					keep.push_back(i);
				}
				auto ensure_kept = [&](std::size_t target_idx)
				{
					if (target_idx >= next_beam.size() ||
						std::find(keep.begin(), keep.end(), target_idx) != keep.end())
					{
						return;
					}
					for (std::size_t k = keep.size(); k > 0; --k)
					{
						const std::size_t slot = keep[k - 1];
						if (slot != best_min_blocks_idx && slot != best_no_block_idx)
						{
							keep[k - 1] = target_idx;
							return;
						}
					}
				};
				ensure_kept(best_min_blocks_idx);
				ensure_kept(best_no_block_idx);
				compact_sort(keep.begin(), keep.end());

				std::vector<BeamState> pruned;
				pruned.reserve(max_blocker_beam_width);
				for (const std::size_t idx : keep)
				{
					pruned.push_back(std::move(next_beam[idx]));
				}
				next_beam = std::move(pruned);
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
			preview_combat_outcomes_with_snapshot(state, snap, catalog, all_attacker_ids,
												  cand_blocks, preview_scratch, combat_scratch);
			const CombatScoreSummary summary =
				score_combat_previews(state, snap, catalog, attacking_player, preview_scratch,
									  override_ally_targets);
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
					std::vector<std::size_t> slots;
					for (std::size_t bi = 0; bi < effective_blocks.size(); ++bi)
					{
						if (effective_blocks[bi].attacker_id == atk_entry->perm->instance_id)
						{
							slots.push_back(bi);
						}
					}
					if (slots.size() < 2)
					{
						continue;
					}
					if (slots.size() == 2)
					{
						const SnapshotEntry* b1_entry =
							snap.find(effective_blocks[slots[0]].blocker_id);
						const SnapshotEntry* b2_entry =
							snap.find(effective_blocks[slots[1]].blocker_id);
						if (b1_entry == nullptr || b2_entry == nullptr ||
							!blocker_order_matters(snap, *atk_entry, *b1_entry, *b2_entry))
						{
							continue;
						}
						std::swap(effective_blocks[slots[0]], effective_blocks[slots[1]]);
						const int swapped_score = eval_final_def_score(effective_blocks);
						if (swapped_score < def_score)
						{
							def_score = swapped_score;
						}
						else
						{
							std::swap(effective_blocks[slots[0]], effective_blocks[slots[1]]);
						}
						continue;
					}

					// 3+ blockers: align with choose_optimal_blocker_order's reordering check.
					bool all_same_sig = true;
					const SnapshotEntry* first_b = snap.find(effective_blocks[slots[0]].blocker_id);
					if (first_b != nullptr)
					{
						const bool first_aura =
							has_attached_buff_aura(snap, first_b->perm->instance_id);
						for (std::size_t si = 1; si < slots.size(); ++si)
						{
							const SnapshotEntry* cur_b =
								snap.find(effective_blocks[slots[si]].blocker_id);
							if (cur_b == nullptr)
							{
								all_same_sig = false;
								break;
							}
							const bool cur_aura =
								has_attached_buff_aura(snap, cur_b->perm->instance_id);
							if (!same_blocker_signature(*first_b, *cur_b) || first_aura != cur_aura)
							{
								all_same_sig = false;
								break;
							}
						}
					}
					else
					{
						all_same_sig = false;
					}
					if (all_same_sig)
					{
						continue;
					}

					std::vector<int> best_order;
					best_order.reserve(slots.size());
					for (const std::size_t slot : slots)
					{
						best_order.push_back(effective_blocks[slot].blocker_id);
					}
					const bool atk_dt = atk_entry->keywords.has(Keyword::deathtouch);
					auto apply_order = [&](const std::vector<int>& ord)
					{
						for (std::size_t oi = 0; oi < slots.size(); ++oi)
						{
							effective_blocks[slots[oi]].blocker_id = ord[oi];
						}
					};

					if (slots.size() == 3)
					{
						std::vector<int> perm = best_order;
						compact_sort(perm.begin(), perm.end());
						do
						{
							apply_order(perm);
							const int s = eval_final_def_score(effective_blocks);
							if (s < def_score)
							{
								def_score = s;
								best_order = perm;
							}
						} while (std::next_permutation(perm.begin(), perm.end()));
					}
					else
					{
						std::vector<int> heur_order = best_order;
						compact_stable_sort(heur_order.begin(), heur_order.end(),
											[&](int a, int b) noexcept
											{
												const SnapshotEntry* ea = snap.find(a);
												const SnapshotEntry* eb = snap.find(b);
												if (ea == nullptr || eb == nullptr)
												{
													return a < b;
												}
												return blocker_order_key_less(
													make_blocker_order_key(*ea, atk_dt),
													make_blocker_order_key(*eb, atk_dt));
											});
						if (heur_order != best_order)
						{
							apply_order(heur_order);
							const int s = eval_final_def_score(effective_blocks);
							if (s < def_score)
							{
								def_score = s;
								best_order = std::move(heur_order);
							}
						}
						for (std::size_t i = 0; i < best_order.size(); ++i)
						{
							for (std::size_t j = i + 1; j < best_order.size(); ++j)
							{
								std::swap(best_order[i], best_order[j]);
								apply_order(best_order);
								const int s = eval_final_def_score(effective_blocks);
								if (s < def_score)
								{
									def_score = s;
								}
								else
								{
									std::swap(best_order[i], best_order[j]);
								}
							}
						}
					}
					apply_order(best_order);
				}
			}
			if (best_blocks.empty() && effective_blocks.empty())
			{
				best_def_score = def_score;
				best_blocks_size = 0;
				return;
			}
			if (def_score > best_def_score ||
				(def_score == best_def_score && effective_blocks.size() < best_blocks_size) ||
				(def_score == best_def_score && effective_blocks.size() == best_blocks_size &&
				 blocks_lex_less(effective_blocks, best_blocks)))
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
} // namespace

namespace internal
{
	std::vector<int> choose_attackers_with_ally_targets(
		const MatchState& state, const CardCatalog& catalog, int ai_player,
		std::vector<AttackerTarget>& out_ally_targets, const AiProfile* profile = nullptr,
		AiTellKind* out_tell = nullptr)
	{
		out_ally_targets.clear();
		if (out_tell != nullptr)
		{
			*out_tell = AiTellKind::none;
		}
		AiProfile prof{};
		if (profile != nullptr)
		{
			prof = *profile;
			prof.clamp_to_valid_ranges();
		}
		const float risk_scale = std::clamp(2.0f - prof.risk_tolerance, 0.1f, 2.0f);
		const float agg_scale = std::clamp(1.5f - prof.aggression * 0.5f, 0.5f, 1.5f);
		const float crackback_scale = std::clamp(risk_scale * agg_scale, 0.0f, 2.0f);
		const int opp = 1 - ai_player;
		const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
		std::vector<const SnapshotEntry*> eligible;
		std::vector<const SnapshotEntry*> opp_blockers;
		std::vector<const SnapshotEntry*> opp_allies;
		std::vector<const SnapshotEntry*> all_ai_untapped_blockers;
		std::vector<const SnapshotEntry*> opp_next_turn_attackers;

		for (const SnapshotEntry& entry : snap.entries())
		{
			if (entry.is_ally && entry.perm->controller == opp && entry.perm->loyalty_counters > 0)
			{
				opp_allies.push_back(&entry);
				continue;
			}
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
				if (!entry.perm->tapped && !entry.keywords.has(Keyword::cant_block) &&
					!entry.perm->sacrifice_at_end_step)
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
					!entry.keywords.has(Keyword::cant_attack) && entry.power > 0 &&
					!(entry.perm->tapped && entry.perm->stun_counters > 0) &&
					!entry.perm->sacrifice_at_end_step)
				{
					opp_next_turn_attackers.push_back(&entry);
				}
			}
		}

		if (eligible.empty())
		{
			return {};
		}

		compact_sort(eligible.begin(), eligible.end(),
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

		auto is_dead_in_previews =
			[](const std::vector<CombatOutcomePreview>& previews, int perm_id) noexcept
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
		auto eval_attack_mask = [&](const std::vector<std::uint8_t>& mask,
									std::span<const AttackerTarget> ally_targets = {}) -> int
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
				choose_blockers_with_snapshot(state, snap, catalog, opp, atk_entries, opp_blockers,
											  combat_scratch, &preview_eval_count, ally_targets);
			++preview_eval_count;
			preview_combat_outcomes_with_snapshot(state, snap, catalog, atk_ids, best_opp_blocks,
												  eval_previews_scratch, combat_scratch);
			const CombatScoreSummary summary =
				score_combat_previews(state, snap, catalog, ai_player, eval_previews_scratch,
									  ally_targets);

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
			int surviving_opp_attackers = 0;
			for (const SnapshotEntry* opp_e : opp_next_turn_attackers)
			{
				if (is_dead_in_previews(eval_previews_scratch, opp_e->perm->instance_id))
				{
					continue;
				}
				const int hits = opp_e->keywords.has(Keyword::double_strike) ? 2 : 1;
				surviving_opp_power += opp_e->power * hits;
				++surviving_opp_attackers;
			}

			const int prior_defenders = static_cast<int>(all_ai_untapped_blockers.size());
			const bool lost_or_tapped_blocker =
				tapped_attackers > 0 || prior_defenders > remaining_defenders;

			if (surviving_opp_power > 0 && lost_or_tapped_blocker)
			{
				if (tapped_attackers > 0)
				{
					const int tap_cost = (summary.atk_life_after <= 8) ? 4 : 2;
					score -= scale_ai_weight(tapped_attackers * tap_cost, crackback_scale);
				}

				// Penalize dropping below lethal crackback defense when we had blockers available.
				if (surviving_opp_power >= summary.atk_life_after &&
					remaining_defenders < surviving_opp_attackers &&
					prior_defenders > remaining_defenders)
				{
					const int pen = 80 + (surviving_opp_power - summary.atk_life_after) * 12;
					score -= scale_ai_weight(pen, crackback_scale);
				}
			}
			else if (summary.def_loss_value >= summary.atk_loss_value && tapped_attackers == 0 &&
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
					if (!opp_blockers.empty() && (distinct_solo_evals >= max_solo_eval_attackers ||
												  preview_eval_count >= max_attacker_preview_evals))
					{
						continue;
					}
					solo_id[0] = atk->perm->instance_id;
					const std::array<const SnapshotEntry*, 1> solo_arr = {atk};
					const std::vector<BlockAssignment> solo_blk = choose_blockers_with_snapshot(
						state, snap, catalog, opp, solo_arr, opp_blockers, combat_scratch,
						&preview_eval_count);
					++preview_eval_count;
					preview_combat_outcomes_with_snapshot(state, snap, catalog, solo_id, solo_blk,
														  eval_previews_scratch, combat_scratch);
					solo_sum = score_combat_previews(state, snap, catalog, ai_player,
													 eval_previews_scratch);
					solo_cache.push_back(SoloCacheEntry{atk, solo_sum});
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
			if (vig_or_safe_mask != safe_mask && vig_or_safe_mask != all_mask &&
				preview_eval_count < max_attacker_preview_evals)
			{
				consider_mask(vig_or_safe_mask);
			}
		}

		// Candidate 3: single greedy improvement pass over best mask so far.
		if (eligible.size() > 1 && best_score < 50000 &&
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
				if (!opp_blockers.empty() && toggles_evaluated >= max_attacker_search_candidates)
				{
					break;
				}
				const std::uint8_t old_bit = trial[i];
				bool skip_redundant = false;
				for (const FailedToggle& ft : failed_toggles)
				{
					if (ft.old_bit == old_bit && same_blocker_signature(*eligible[i], *ft.entry))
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
					failed_toggles.push_back(FailedToggle{eligible[i], old_bit});
				}
			}
		}

		std::vector<AttackerTarget> best_ally_targets;
		// When the attack is not lethal to the defending player and the opponent
		// controls Loyalty Allies, evaluate sending attackers to kill/pressure
		// high-threat or low-loyalty allies.
		if (!opp_allies.empty() && best_score < 50000 &&
			preview_eval_count < max_attacker_preview_evals)
		{
			compact_sort(opp_allies.begin(), opp_allies.end(),
						 [&catalog](const SnapshotEntry* a, const SnapshotEntry* b) noexcept
						 {
							 const int va = ally_value(*a->perm, *a->def, catalog);
							 const int vb = ally_value(*b->perm, *b->def, catalog);
							 if (va != vb)
							 {
								 return va > vb;
							 }
							 if (a->perm->loyalty_counters != b->perm->loyalty_counters)
							 {
								 return a->perm->loyalty_counters < b->perm->loyalty_counters;
							 }
							 return a->perm->instance_id < b->perm->instance_id;
						 });
			for (const SnapshotEntry* priority_ally : opp_allies)
			{
				if (preview_eval_count >= max_attacker_preview_evals)
				{
					break;
				}
				const int ally_id = priority_ally->perm->instance_id;
				const int ally_loyalty = std::max(1, priority_ally->perm->loyalty_counters);

				// Trial A: assign just enough non-protected attackers from best_mask
				// (or all_mask) to threaten lethal against this ally; send the rest face.
				auto try_ally_mask = [&](const std::vector<std::uint8_t>& mask)
				{
					std::vector<AttackerTarget> trial_targets;
					int assigned_dmg = 0;
					// Prefer assigning smallest sufficient attackers (evasive if blocked)
					// so bigger beaters keep pressuring face when not needed.
					std::vector<std::size_t> atk_indices;
					for (std::size_t i = 0; i < eligible.size(); ++i)
					{
						if (mask[i] != 0 &&
							!source_matches_protection(priority_ally->protection_colors,
													   eligible[i]->def))
						{
							atk_indices.push_back(i);
						}
					}
					compact_sort(atk_indices.begin(), atk_indices.end(),
								 [&](std::size_t a, std::size_t b) noexcept
								 {
									 const bool af = eligible[a]->keywords.has(Keyword::flying);
									 const bool bf = eligible[b]->keywords.has(Keyword::flying);
									 if (af != bf)
									 {
										 return af;
									 }
									 const int pa =
										 eligible[a]->power *
										 (eligible[a]->keywords.has(Keyword::double_strike) ? 2 : 1);
									 const int pb =
										 eligible[b]->power *
										 (eligible[b]->keywords.has(Keyword::double_strike) ? 2 : 1);
									 return pa < pb;
								 });
					for (const std::size_t idx : atk_indices)
					{
						if (assigned_dmg >= ally_loyalty)
						{
							break;
						}
						const int dmg =
							eligible[idx]->power *
							(eligible[idx]->keywords.has(Keyword::double_strike) ? 2 : 1);
						if (dmg > 0)
						{
							trial_targets.push_back(
								AttackerTarget{eligible[idx]->perm->instance_id, ally_id});
							assigned_dmg += dmg;
						}
					}
					if (trial_targets.empty())
					{
						return;
					}
					const int s = eval_attack_mask(mask, trial_targets);
					if (s > best_score)
					{
						best_score = s;
						best_mask = mask;
						best_ally_targets = std::move(trial_targets);
					}
				};

				if (std::find(best_mask.begin(), best_mask.end(), std::uint8_t{1}) !=
					best_mask.end())
				{
					try_ally_mask(best_mask);
				}
				if (best_mask != all_mask && preview_eval_count < max_attacker_preview_evals)
				{
					try_ally_mask(all_mask);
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
		out_ally_targets = std::move(best_ally_targets);
		if (out_tell != nullptr && chosen.size() >= 2 && chosen.size() == eligible.size())
		{
			*out_tell = AiTellKind::all_in_attack;
		}
		return chosen;
	}

	std::vector<int> choose_attackers(const MatchState& state, const CardCatalog& catalog,
									  int ai_player, const AiProfile* profile, AiTellKind* out_tell)
	{
		std::vector<AttackerTarget> unused_ally_targets;
		return choose_attackers_with_ally_targets(state, catalog, ai_player, unused_ally_targets,
												  profile, out_tell);
	}

	std::vector<BlockAssignment> choose_blockers(const MatchState& state,
												 const CardCatalog& catalog, int ai_player,
												 const AiProfile* profile, AiTellKind* out_tell)
	{
		(void)profile;
		if (out_tell != nullptr)
		{
			*out_tell = AiTellKind::none;
		}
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
			if (entry.is_creature && entry.perm->controller == ai_player && !entry.perm->tapped &&
				!entry.keywords.has(Keyword::cant_block))
			{
				available_blockers.push_back(&entry);
			}
		}
		CombatPreviewScratch combat_scratch;
		std::vector<BlockAssignment> blocks = choose_blockers_with_snapshot(
			state, snap, catalog, ai_player, attackers, available_blockers, combat_scratch);
		if (out_tell != nullptr && !blocks.empty() && ai_player >= 0 && ai_player <= 1 &&
			state.players[static_cast<std::size_t>(ai_player)].life <= 6)
		{
			*out_tell = AiTellKind::low_life_defend;
		}
		return blocks;
	}
} // namespace internal
} // namespace manaclub::rules
