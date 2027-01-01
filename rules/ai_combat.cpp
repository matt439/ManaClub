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

		bool same_blocker_signature(const SnapshotEntry& a, const SnapshotEntry& b) noexcept
		{
			return a.perm->card_id == b.perm->card_id &&
				a.perm->is_token == b.perm->is_token &&
				a.power == b.power &&
				a.toughness == b.toughness &&
				a.perm->damage == b.perm->damage &&
				a.perm->dealt_deathtouch_damage == b.perm->dealt_deathtouch_damage &&
				a.perm->shield_counters == b.perm->shield_counters &&
				a.keywords == b.keywords &&
				a.protection_colors == b.protection_colors;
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
				b1.keywords != b2.keywords ||
				b1.protection_colors != b2.protection_colors ||
				creature_value(b1) != creature_value(b2);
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

			const int board_delta = s.def_loss_value - s.atk_loss_value;
			if (s.def_life_after <= 0)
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
			CombatPreviewScratch& combat_scratch)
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
				int atk_gain_so_far = 0;
				int atk_triggers_so_far = 0;
				int beam_def_score = 0;
			};

			auto compute_beam_def_score = [&](const BeamState& bs, std::size_t next_atk_idx) noexcept
			{
				const int est_def_life =
					def_life - bs.damage_so_far + bs.def_gain_so_far - suffix_damage[next_atk_idx];
				const int est_atk_life = atk_life + bs.atk_gain_so_far;
				const int board_delta_for_def = -bs.board_delta_for_atk;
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

				auto push_option = [&](
					const BeamState& base,
					std::span<const std::size_t> chosen_bi,
					std::span<const BlockAssignment> opt_blocks)
				{
					preview_combat_outcomes_with_snapshot(
						state, snap, catalog, single_atk_id, opt_blocks, preview_scratch, combat_scratch);
					if (preview_scratch.empty())
					{
						return;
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
					ns.atk_gain_so_far += p.attacker_lifelink_gain;
					ns.atk_triggers_so_far += trigs;
					ns.beam_def_score = compute_beam_def_score(ns, ai + 1);
					next_beam.push_back(std::move(ns));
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
					// deathtouch + first_strike pairs, and both blocker orderings when order matters).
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
							push_option(bs, idx_arr, pair_blocks);

							if (blocker_order_matters(*atk, *blockers[b1], *blockers[b2]))
							{
								pair_blocks[0] = BlockAssignment{
									blockers[b2]->perm->instance_id, atk->perm->instance_id };
								pair_blocks[1] = BlockAssignment{
									blockers[b1]->perm->instance_id, atk->perm->instance_id };
								push_option(bs, idx_arr, pair_blocks);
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

			auto consider_final = [&](const std::vector<BlockAssignment>& cand_blocks)
			{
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
				if (best_blocks.empty() && cand_blocks.empty())
				{
					best_def_score = def_score;
					best_blocks_size = 0;
					return;
				}
				if (def_score > best_def_score ||
					(def_score == best_def_score && cand_blocks.size() < best_blocks_size))
				{
					best_def_score = def_score;
					best_blocks_size = cand_blocks.size();
					best_blocks = cand_blocks;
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
						state, snap, catalog, opp, atk_entries, opp_blockers, combat_scratch);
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

				if (surviving_opp_power > 0 && tapped_attackers > 0)
				{
					const int tap_cost = (summary.atk_life_after <= 8) ? 4 : 2;
					score -= tapped_attackers * tap_cost;

					// Penalize dropping below lethal crackback defense when we had blockers available.
					if (surviving_opp_power >= summary.atk_life_after &&
						remaining_defenders < static_cast<int>(opp_next_turn_attackers.size()))
					{
						const int prior_defenders = static_cast<int>(all_ai_untapped_blockers.size());
						if (prior_defenders > remaining_defenders)
						{
							score -= 80 + (surviving_opp_power - summary.atk_life_after) * 12;
						}
					}
				}
				else if (summary.def_loss_value >= summary.atk_loss_value && tapped_attackers == 0)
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
				std::vector<std::uint8_t> safe_mask(eligible.size(), 0);
				std::vector<std::uint8_t> vig_or_safe_mask(eligible.size(), 0);
				std::array<int, 1> solo_id{};
				for (std::size_t i = 0; i < eligible.size(); ++i)
				{
					const SnapshotEntry* atk = eligible[i];
					solo_id[0] = atk->perm->instance_id;
					const std::array<const SnapshotEntry*, 1> solo_arr = { atk };
					const std::vector<BlockAssignment> solo_blk =
						choose_blockers_with_snapshot(
							state, snap, catalog, opp, solo_arr, opp_blockers, combat_scratch);
					preview_combat_outcomes_with_snapshot(
						state, snap, catalog, solo_id, solo_blk, eval_previews_scratch, combat_scratch);
					const CombatScoreSummary solo_sum =
						score_combat_previews(state, snap, catalog, ai_player, eval_previews_scratch);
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
				if (safe_mask != all_mask)
				{
					consider_mask(safe_mask);
				}
				if (vig_or_safe_mask != safe_mask && vig_or_safe_mask != all_mask)
				{
					consider_mask(vig_or_safe_mask);
				}
			}

			// Candidate 3: single greedy improvement pass over best mask so far.
			if (eligible.size() > 1 && best_score < 50000)
			{
				std::vector<std::uint8_t> trial = best_mask;
				for (std::size_t i = 0; i < eligible.size(); ++i)
				{
					trial[i] = (trial[i] == 0) ? 1 : 0;
					const int s = eval_attack_mask(trial);
					if (s > best_score)
					{
						best_score = s;
						best_mask = trial;
					}
					else
					{
						trial[i] = best_mask[i];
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
