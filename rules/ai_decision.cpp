#include "rules/internal/ai_internal.h"
#include "rules/compact_sort.h"
#include "rules/ai.h"
#include "rules/ai_ismcts.h"
#include "rules/view.h"
#include <algorithm>
#include <array>
#include <limits>
#include <utility>

namespace manaclub::rules
{
using namespace internal;

namespace internal
{
	// Defined in rules/ai_eval.cpp; forward-declared locally while
	// ai_internal.h is outside this unit's edit allowlist.
	bool choose_additional_cost_options(const MatchState& state, const CardCatalog& catalog,
										int ai_player, const CardDef& def, std::size_t zone_index,
										bool is_flashback, int spell_score, int& out_sac_perm_id,
										std::optional<std::size_t>& out_disc_hand_index,
										const Target& exclude_target,
										const Target& exclude_secondary_target) noexcept;
	int ally_value(const Permanent& perm, const CardDef& def, const CardCatalog& catalog) noexcept;

	// Defined in rules/ai_combat.cpp; forward-declared locally while
	// ai_internal.h is outside this unit's edit allowlist.
	std::vector<int>
	choose_attackers_with_ally_targets(const MatchState& state, const CardCatalog& catalog,
									   int ai_player, std::vector<AttackerTarget>& out_ally_targets,
									   const AiProfile* profile = nullptr,
									   AiTellKind* out_tell = nullptr);
} // namespace internal

namespace
{
	void hash_mix_u64(std::uint64_t& h, std::uint64_t v) noexcept
	{
		h ^= v;
		h *= 1099511628211ULL;
	}

	void hash_mix_int(std::uint64_t& h, int v) noexcept
	{
		hash_mix_u64(h, static_cast<std::uint64_t>(static_cast<std::uint32_t>(v)));
	}

	void hash_mix_bool(std::uint64_t& h, bool v) noexcept
	{
		hash_mix_u64(h, v ? 1ULL : 0ULL);
	}

	void hash_mix_str(std::uint64_t& h, std::string_view s) noexcept
	{
		hash_mix_u64(h, static_cast<std::uint64_t>(s.size()));
		for (const char ch : s)
		{
			hash_mix_u64(h, static_cast<unsigned char>(ch));
		}
	}

	std::uint64_t compute_ai_state_fingerprint(const MatchState& state, int ai_player) noexcept
	{
		std::uint64_t h = 14695981039346656037ULL;
		hash_mix_int(h, state.turn_number);
		hash_mix_u64(h, static_cast<std::uint64_t>(state.phase));
		hash_mix_int(h, state.active_player);
		hash_mix_int(h, state.priority_player);
		hash_mix_int(h, state.consecutive_passes);
		hash_mix_bool(h, state.winner.has_value());
		hash_mix_int(h, state.winner.value_or(-1));
		hash_mix_bool(h, state.is_draw);
		hash_mix_int(h, state.next_instance_id);
		hash_mix_int(h, state.next_stack_id);
		hash_mix_int(h, state.triggers_queued_this_turn);

		hash_mix_bool(h, state.pending_choice.has_value());
		if (state.pending_choice.has_value())
		{
			hash_mix_u64(h, static_cast<std::uint64_t>(state.pending_choice->index()));
			hash_mix_int(h, state.pending_choice_player().value_or(-1));
			if (const PendingScry* scry = state.pending_scry())
			{
				hash_mix_u64(h, static_cast<std::uint64_t>(scry->cards.size()));
				if (scry->player == ai_player)
				{
					for (const std::string& cid : scry->cards)
					{
						hash_mix_str(h, cid);
					}
				}
			}
			else if (const PendingDiscard* disc = state.pending_discard())
			{
				hash_mix_int(h, disc->remaining);
			}
			else if (const PendingSacrifice* sac = state.pending_sacrifice())
			{
				hash_mix_int(h, sac->remaining);
			}
			else if (const PendingLandFetch* fetch = state.pending_land_fetch())
			{
				hash_mix_u64(h, static_cast<std::uint64_t>(fetch->available_colors.size()));
				for (const ManaColor mc : fetch->available_colors)
				{
					hash_mix_u64(h, static_cast<std::uint64_t>(mc));
				}
			}
			else if (const PendingTriggerTarget* trig_tgt = state.pending_trigger_target())
			{
				hash_mix_u64(h, static_cast<std::uint64_t>(trig_tgt->trigger_index));
			}
		}

		hash_mix_u64(h, static_cast<std::uint64_t>(state.pending_triggers.size()));
		hash_mix_u64(h, static_cast<std::uint64_t>(state.stack.size()));
		for (const StackItem& item : state.stack)
		{
			hash_mix_int(h, item.stack_id);
			hash_mix_str(h, item.card_id);
			hash_mix_int(h, item.controller);
			hash_mix_u64(h, static_cast<std::uint64_t>(item.target.kind));
			hash_mix_int(h, item.target.id);
			hash_mix_u64(h, static_cast<std::uint64_t>(item.secondary_target.kind));
			hash_mix_int(h, item.secondary_target.id);
			hash_mix_int(h, item.chosen_x);
			hash_mix_int(h, item.chosen_mode);
			hash_mix_bool(h, item.was_kicked);
			hash_mix_bool(h, item.from_escape);
			hash_mix_bool(h, item.cast_back_face);
			hash_mix_bool(h, item.is_loyalty_ability);
			hash_mix_bool(h, item.source_transformed);
		}

		hash_mix_bool(h, state.combat.attackers_declared);
		hash_mix_bool(h, state.combat.blockers_declared);
		hash_mix_bool(h, state.combat.blocker_order_declared);
		hash_mix_bool(h, state.combat.prevent_combat_damage);
		hash_mix_u64(h, static_cast<std::uint64_t>(state.combat.attackers.size()));
		for (const int id : state.combat.attackers)
		{
			hash_mix_int(h, id);
		}
		hash_mix_u64(h, static_cast<std::uint64_t>(state.combat.attacker_ally_targets.size()));
		for (const AttackerTarget& at : state.combat.attacker_ally_targets)
		{
			hash_mix_int(h, at.attacker_id);
			hash_mix_int(h, at.ally_perm_id);
		}
		hash_mix_int(h, state.config.max_ally_slots);
		hash_mix_u64(h, static_cast<std::uint64_t>(state.combat.blocks.size()));
		for (const BlockAssignment& b : state.combat.blocks)
		{
			hash_mix_int(h, b.blocker_id);
			hash_mix_int(h, b.attacker_id);
		}
		hash_mix_u64(h, static_cast<std::uint64_t>(state.combat.unordered_attackers.size()));
		for (const int id : state.combat.unordered_attackers)
		{
			hash_mix_int(h, id);
		}

		for (std::size_t p = 0; p < 2; ++p)
		{
			const PlayerState& ps = state.players[p];
			hash_mix_int(h, ps.life);
			hash_mix_u64(h, static_cast<std::uint64_t>(ps.library.size()));
			hash_mix_u64(h, static_cast<std::uint64_t>(ps.hand.size()));
			if (static_cast<int>(p) == ai_player)
			{
				for (const std::string& cid : ps.hand)
				{
					hash_mix_str(h, cid);
				}
			}
			hash_mix_u64(h, static_cast<std::uint64_t>(ps.graveyard.size()));
			for (const std::string& cid : ps.graveyard)
			{
				hash_mix_str(h, cid);
			}
			hash_mix_u64(h, static_cast<std::uint64_t>(ps.exile.size()));
			hash_mix_u64(h, static_cast<std::uint64_t>(ps.adventure_exile.size()));
			for (const std::string& cid : ps.adventure_exile)
			{
				hash_mix_str(h, cid);
			}
			hash_mix_int(h, ps.lands_played_this_turn);
			hash_mix_bool(h, ps.lost_by_empty_draw);
			hash_mix_int(h, ps.mulligans_taken);
			hash_mix_bool(h, ps.mulligan_kept);
			hash_mix_int(h, ps.bottom_cards_needed);
			hash_mix_int(h, ps.mana_pool.colorless);
			for (const int amt : ps.mana_pool.colored)
			{
				hash_mix_int(h, amt);
			}
		}

		hash_mix_u64(h, static_cast<std::uint64_t>(state.battlefield.size()));
		for (const Permanent& perm : state.battlefield)
		{
			hash_mix_int(h, perm.instance_id);
			hash_mix_str(h, perm.card_id);
			hash_mix_int(h, perm.controller);
			hash_mix_bool(h, perm.tapped);
			hash_mix_bool(h, perm.summoning_sick);
			hash_mix_bool(h, perm.is_token);
			hash_mix_int(h, perm.damage);
			hash_mix_int(h, perm.plus_one_counters);
			hash_mix_int(h, perm.minus_one_counters);
			hash_mix_int(h, perm.shield_counters);
			hash_mix_int(h, perm.stun_counters);
			hash_mix_int(h, perm.charge_counters);
			hash_mix_int(h, perm.temp_power);
			hash_mix_int(h, perm.temp_toughness);
			hash_mix_u64(h, static_cast<std::uint64_t>(perm.temp_keywords.bits));
			hash_mix_u64(h, static_cast<std::uint64_t>(perm.keyword_counters.bits));
			hash_mix_int(h, perm.attached_to);
			hash_mix_u64(h, static_cast<std::uint64_t>(perm.activated_mask_this_turn));
			hash_mix_int(h, perm.saga_lore_counters);
			hash_mix_int(h, perm.loyalty_counters);
			hash_mix_bool(h, perm.loyalty_activated_this_turn);
			hash_mix_bool(h, perm.transformed);
			hash_mix_bool(h, perm.dealt_deathtouch_damage);
			hash_mix_bool(h, perm.sacrifice_at_end_step);
		}
		return h;
	}

	ManaCost add_mana_costs(const ManaCost& a, const ManaCost& b) noexcept;

	// Pure deterministic v5 alternative payment helpers (public zones only, zero leak).
	int graveyard_exile_priority(const CardCatalog& catalog, const std::string& cid) noexcept
	{
		const CardDef* def = catalog.find(cid);
		if (def == nullptr)
		{
			return 0;
		}
		if (def->escape_cost.has_value())
		{
			return 100;
		}
		if (def->flashback_cost.has_value())
		{
			return 80;
		}
		if (def->type == CardType::land)
		{
			return 1;
		}
		return 10 + def->cost.total() * 2;
	}

	std::vector<std::size_t>
	sorted_gy_exile_candidates(const MatchState& state, const CardCatalog& catalog, int player,
							   std::optional<std::size_t> forbidden_gy_index, const Target& target)
	{
		const PlayerState& ps = state.players[static_cast<std::size_t>(player)];
		const std::optional<std::size_t> target_gy_idx =
			(target.kind == TargetKind::graveyard_card)
				? find_graveyard_index_by_target(ps, target.id)
				: std::nullopt;
		std::vector<std::size_t> cands;
		cands.reserve(ps.graveyard.size());
		for (std::size_t i = 0; i < ps.graveyard.size(); ++i)
		{
			if (forbidden_gy_index.has_value() && i == *forbidden_gy_index)
			{
				continue;
			}
			if (target_gy_idx.has_value() && i == *target_gy_idx)
			{
				continue;
			}
			cands.push_back(i);
		}
		compact_sort(cands.begin(), cands.end(),
					 [&](std::size_t a, std::size_t b) noexcept
					 {
						 const int pa = graveyard_exile_priority(catalog, ps.graveyard[a]);
						 const int pb = graveyard_exile_priority(catalog, ps.graveyard[b]);
						 if (pa != pb)
						 {
							 return pa < pb;
						 }
						 return a < b;
					 });
		return cands;
	}

	bool populate_v5_cast_options(const MatchState& state, const CardCatalog& catalog, int player,
								  const CardDef& base_def, const CardDef& face_def,
								  std::size_t zone_index, bool is_flashback, bool is_escape,
								  bool is_adventure_exile, CastOptions& opts)
	{
		opts.escape_exile_indices.clear();
		opts.delve_exile_indices.clear();
		opts.convoke_perm_ids.clear();

		const bool from_gy = is_flashback || is_escape;
		const std::optional<std::size_t> forbidden_gy =
			from_gy ? std::optional<std::size_t>(zone_index) : std::nullopt;

		std::vector<std::size_t> gy_cands;
		if (is_escape || base_def.has_delve)
		{
			gy_cands =
				sorted_gy_exile_candidates(state, catalog, player, forbidden_gy, opts.target);
		}

		if (is_escape)
		{
			const std::size_t req =
				static_cast<std::size_t>(std::max(0, base_def.escape_exile_count));
			if (gy_cands.size() < req)
			{
				return false;
			}
			opts.escape_exile_indices.assign(gy_cands.begin(),
											 gy_cands.begin() + static_cast<std::ptrdiff_t>(req));
			gy_cands.erase(gy_cands.begin(), gy_cands.begin() + static_cast<std::ptrdiff_t>(req));
		}

		if (is_flashback && !base_def.flashback_cost.has_value())
		{
			return false;
		}
		if (is_escape && !base_def.escape_cost.has_value())
		{
			return false;
		}
		ManaCost base_cost =
			(is_flashback && base_def.flashback_cost.has_value())
				? *base_def.flashback_cost
				: ((is_escape && base_def.escape_cost.has_value()) ? *base_def.escape_cost
																   : face_def.cost);
		if (opts.kicked && base_def.kicker_cost.has_value())
		{
			base_cost = add_mana_costs(base_cost, *base_def.kicker_cost);
		}
		ManaCost total_cost =
			effective_cast_cost_with_base(state, catalog, player, base_cost, opts.target,
										  opts.secondary_target, opts.chosen_x, &face_def);

		(void)is_adventure_exile;
		if (plan_auto_tap_detailed(state, catalog, player, total_cost).has_value())
		{
			// Even if already affordable with lands, use up to 2 cheap non-flashback/non-escape
			// graveyard cards for delve or summoning-sick creatures for convoke? Only keep
			// lands untapping simple & deterministic when delve/convoke helps preserve mana.
			if (base_def.has_delve && total_cost.generic > 0 && !gy_cands.empty())
			{
				const PlayerState& ps = state.players[static_cast<std::size_t>(player)];
				std::size_t count = 0;
				for (const std::size_t gi : gy_cands)
				{
					if (static_cast<int>(count) >= total_cost.generic)
					{
						break;
					}
					if (graveyard_exile_priority(catalog, ps.graveyard[gi]) < 50)
					{
						opts.delve_exile_indices.push_back(gi);
						++count;
					}
				}
			}
			// Already affordable with lands (and optional delve): leave
			// creatures untapped instead of needlessly convoking them.
			return true;
		}

		// Not affordable with lands alone: apply delve first, then convoke.
		ManaCost remaining = total_cost;
		if (base_def.has_delve && remaining.generic > 0 && !gy_cands.empty())
		{
			const std::size_t max_delve =
				std::min<std::size_t>(gy_cands.size(), static_cast<std::size_t>(remaining.generic));
			for (std::size_t k = 1; k <= max_delve; ++k)
			{
				ManaCost trial = remaining;
				trial.generic -= static_cast<int>(k);
				if (plan_auto_tap_detailed(state, catalog, player, trial).has_value())
				{
					opts.delve_exile_indices.assign(
						gy_cands.begin(), gy_cands.begin() + static_cast<std::ptrdiff_t>(k));
					return true;
				}
			}
			// Even if delve alone wasn't enough, keep full delve and combine with convoke.
			opts.delve_exile_indices.assign(
				gy_cands.begin(), gy_cands.begin() + static_cast<std::ptrdiff_t>(max_delve));
			remaining.generic -= static_cast<int>(max_delve);
		}

		if (base_def.has_convoke)
		{
			const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
			struct ConvokeCand
			{
				int id = 0;
				int priority = 0;
			};
			std::vector<ConvokeCand> cands;
			for (const SnapshotEntry& e : snap.entries())
			{
				if (e.perm->controller != player || e.perm->tapped || !e.is_creature)
				{
					continue;
				}
				if (e.perm->instance_id == opts.additional_cost_perm_id)
				{
					continue;
				}
				int prio = 0;
				if (e.perm->summoning_sick && !e.keywords.has(Keyword::haste))
				{
					prio = 0;
				}
				else if (e.keywords.has(Keyword::defender) ||
						 e.keywords.has(Keyword::cant_attack) || e.power <= 0)
				{
					prio = 10;
				}
				else
				{
					prio = 20 + creature_value(e);
				}
				cands.push_back(ConvokeCand{e.perm->instance_id, prio});
			}
			compact_sort(cands.begin(), cands.end(),
						 [](const ConvokeCand& a, const ConvokeCand& b) noexcept
						 {
							 if (a.priority != b.priority)
							 {
								 return a.priority < b.priority;
							 }
							 return a.id < b.id;
						 });
			std::vector<int> picked;
			picked.reserve(cands.size());
			for (const ConvokeCand& c : cands)
			{
				picked.push_back(c.id);
				if (plan_auto_tap_with_convoke(state, catalog, player, remaining, picked)
						.has_value())
				{
					opts.convoke_perm_ids = std::move(picked);
					return true;
				}
			}
		}

		return false;
	}

	bool has_v5_alt_cast_potential(const MatchState& state, const CardCatalog& catalog, int player,
								   const CardDef& base_def, bool cast_back_face) noexcept
	{
		if (base_def.type == CardType::land && !cast_back_face)
		{
			return false;
		}
		if (cast_back_face)
		{
			if (!base_def.back_face.has_value() ||
				(base_def.multi_face_kind != MultiFaceKind::adventure &&
				 base_def.multi_face_kind != MultiFaceKind::modal_dfc) ||
				base_def.back_face->type == CardType::land)
			{
				return false;
			}
		}
		if (state.priority_player != player || !state.pending_triggers.empty() ||
			state.has_pending_choice() || match_over(state))
		{
			return false;
		}
		const CardType effective_type = (cast_back_face && base_def.back_face.has_value())
											? base_def.back_face->type
											: base_def.type;
		const bool is_instant_speed = (effective_type == CardType::instant) ||
									  ((cast_back_face && base_def.back_face.has_value())
										   ? base_def.back_face->keywords.has(Keyword::flash)
										   : base_def.keywords.has(Keyword::flash));
		if (!is_instant_speed && (state.active_player != player || !state.stack.empty() ||
								  (state.phase != Phase::main_1 && state.phase != Phase::main_2)))
		{
			return false;
		}
		if (effective_type == CardType::creature &&
			!has_slot_for_creature(state, catalog, player) &&
			!sacrifice_frees_creature_slot(state, catalog, player, base_def.additional_cost))
		{
			return false;
		}
		if ((effective_type == CardType::artifact ||
			 (effective_type == CardType::enchantment && !base_def.is_aura)) &&
			!has_slot_for_support(state, catalog, player))
		{
			return false;
		}
		if (effective_type == CardType::ally && !has_slot_for_ally(state, catalog, player))
		{
			return false;
		}
		if (base_def.has_delve &&
			!state.players[static_cast<std::size_t>(player)].graveyard.empty())
		{
			return true;
		}
		if (base_def.has_convoke)
		{
			for (const Permanent& perm : state.battlefield)
			{
				if (perm.controller == player && !perm.tapped)
				{
					return true;
				}
			}
		}
		return cast_back_face;
	}

	bool try_cast_from_source_v5(MatchState& sim, const CardCatalog& catalog, int player,
								 std::size_t zone_index, bool is_flashback, bool is_escape,
								 bool is_adventure_exile, const CastOptions& opts)
	{
		if (is_adventure_exile)
		{
			return cast_adventure_exile(sim, catalog, player, zone_index, opts);
		}
		if (is_escape)
		{
			return cast_escape(sim, catalog, player, zone_index, opts);
		}
		if (is_flashback)
		{
			return cast_flashback(sim, catalog, player, zone_index, opts);
		}
		return cast_spell(sim, catalog, player, zone_index, opts);
	}

	int score_loyalty_ability_candidate(const MatchState& state, const CardCatalog& catalog,
										int ai_player, const Permanent& perm,
										const CardDef& eff_def, const LoyaltyAbilityDef& lab,
										AiDifficulty difficulty, const AiProfile* profile,
										Target& out_target)
	{
		out_target = {};
		int eff_score = 0;
		if (!lab.effects.empty())
		{
			Target sec_target;
			if (!evaluate_spell_target(state, catalog, ai_player, CardType::sorcery, ManaCost{},
									   lab.effects, out_target, sec_target, eff_score, &eff_def,
									   difficulty, nullptr, perm.instance_id, std::nullopt,
									   profile))
			{
				// Allow pure +loyalty tick-up even if optional effect had low value,
				// provided no target is strictly required.
				const SpellEffect* primary = primary_targeted_effect(lab.effects);
				if (primary != nullptr && effect_requires_target(*primary))
				{
					return -1;
				}
				eff_score = 0;
			}
		}
		int score = eff_score;
		const int remaining_loyalty = perm.loyalty_counters + lab.loyalty_delta;
		if (lab.creates_emblem.has_value())
		{
			int emb_val = 140;
			for (const TriggerDef& trig : lab.creates_emblem->triggers)
			{
				if (!is_supported_emblem_trigger_event(trig.event))
				{
					continue;
				}
				for (const SpellEffect& te : trig.effects)
				{
					emb_val += trigger_effect_score(te, catalog) + 8;
				}
			}
			emb_val += static_cast<int>(lab.creates_emblem->static_buffs.size()) * 40;
			score += emb_val;
		}
		if (lab.loyalty_delta > 0)
		{
			score += 20 + lab.loyalty_delta * 8;
			// Extra priority when ticking up toward an emblem ultimate.
			for (const LoyaltyAbilityDef& other : eff_def.loyalty_abilities)
			{
				if (other.creates_emblem.has_value() && other.loyalty_delta < 0 &&
					perm.loyalty_counters < -other.loyalty_delta)
				{
					score += 18;
					break;
				}
			}
		}
		else if (lab.loyalty_delta < 0 && !lab.creates_emblem.has_value())
		{
			score -= (-lab.loyalty_delta) * 5;
			if (remaining_loyalty <= 0 && score < 120)
			{
				score -= 30;
			}
		}
		return score;
	}

	std::uint64_t ai_redaction_seed(const MatchState& state, int ai_player) noexcept
	{
		std::uint64_t h = compute_ai_state_fingerprint(state, ai_player);
		hash_mix_int(h, ai_player);
		return h;
	}

	AiProfile resolve_ai_profile(AiDifficulty difficulty, const AiProfile* profile) noexcept
	{
		AiProfile out = (profile != nullptr) ? *profile : AiProfile::from_difficulty(difficulty);
		out.clamp_to_valid_ranges();
		return out;
	}

	bool is_ai_think_job_stale(const AiThinkJob& job, const MatchState& state, int ai_player,
							   AiDifficulty difficulty, const AiProfile* profile = nullptr) noexcept
	{
		const AiProfile expected =
			(profile != nullptr) ? resolve_ai_profile(difficulty, profile) : job.profile;
		return !job.active || job.ai_player != ai_player || job.difficulty != difficulty ||
			   job.profile != expected || job.turn_number != state.turn_number ||
			   job.phase != state.phase || job.active_player != state.active_player ||
			   job.priority_player != state.priority_player ||
			   job.command_seq != state.next_command_seq || job.stack_size != state.stack.size() ||
			   job.state_fingerprint != compute_ai_state_fingerprint(state, ai_player);
	}

	bool has_effect_outside_board_eval(std::span<const SpellEffect> eff_list) noexcept
	{
		for (const SpellEffect& e : eff_list)
		{
			switch (e.kind)
			{
			case EffectKind::prevent_combat_damage:
			case EffectKind::tap_creature:
			case EffectKind::scry:
			case EffectKind::mill:
			case EffectKind::add_mana:
			case EffectKind::fetch_basic_land:
				return true;
			default:
				break;
			}
		}
		return false;
	}

	SnapshotEntry build_entry_without_equipment(const MatchState& state,
												const BattlefieldSnapshot& snap,
												const SnapshotEntry& host,
												int excluded_equip_id) noexcept
	{
		SnapshotEntry out = host;
		if (host.perm == nullptr || host.def == nullptr)
		{
			return out;
		}
		const Permanent& perm = *host.perm;
		const CardDef& def = *host.def;
		out.power = def.power + perm.plus_one_counters - perm.minus_one_counters + perm.temp_power;
		out.toughness =
			def.toughness + perm.plus_one_counters - perm.minus_one_counters + perm.temp_toughness;
		if (state.config.has_modifier(ModifierFlag::emblem_power) && out.is_creature)
		{
			out.power += 1;
			out.toughness += 1;
		}
		out.keywords = def.keywords;
		out.keywords.bits |= perm.keyword_counters.bits;
		out.keywords.bits |= perm.temp_keywords.bits;
		out.protection_colors = def.protection_colors;
		std::int64_t ward_total =
			(def.ward_cost > 0) ? static_cast<std::int64_t>(def.ward_cost) : 0;

		for (const SnapshotEntry& other : snap.entries())
		{
			if (other.perm == nullptr || other.def == nullptr)
			{
				continue;
			}
			if (other.perm->instance_id != excluded_equip_id &&
				other.perm->attached_to == perm.instance_id &&
				(other.is_equipment || other.is_aura))
			{
				out.power += other.def->grants_power;
				out.toughness += other.def->grants_toughness;
				out.keywords.bits |= other.def->grants_keywords.bits;
				out.protection_colors.bits |= other.def->grants_protection_colors.bits;
				ward_total += static_cast<std::int64_t>(other.def->grants_ward_cost);
			}
		}

		for (const SnapshotEntry& lord : snap.entries())
		{
			if (lord.perm == nullptr || lord.def == nullptr || lord.def->static_buffs.empty())
			{
				continue;
			}
			for (const StaticBuffDef& buff : lord.def->static_buffs)
			{
				if (out.is_creature && static_buff_applies(buff, lord.perm->controller,
														   lord.perm->instance_id, perm, def))
				{
					out.power += buff.power_delta;
					out.toughness += buff.toughness_delta;
					out.keywords.bits |= buff.keywords.bits;
					out.protection_colors.bits |= buff.protection_colors.bits;
					ward_total += static_cast<std::int64_t>(buff.ward_delta);
				}
			}
		}

		for (int side = 0; side < 2; ++side)
		{
			const auto& emblems =
				state.config.overrides.sides[static_cast<std::size_t>(side)].emblems;
			for (const EmblemDef& emblem : emblems)
			{
				for (const StaticBuffDef& buff : emblem.static_buffs)
				{
					if (out.is_creature && static_buff_applies(buff, side, 0, perm, def))
					{
						out.power += buff.power_delta;
						out.toughness += buff.toughness_delta;
						out.keywords.bits |= buff.keywords.bits;
						out.protection_colors.bits |= buff.protection_colors.bits;
						ward_total += static_cast<std::int64_t>(buff.ward_delta);
					}
				}
			}
		}

		out.power = std::max(0, out.power);
		out.ward_cost = static_cast<int>(std::clamp<std::int64_t>(
			ward_total, 0, static_cast<std::int64_t>(std::numeric_limits<int>::max())));
		return out;
	}

	ManaCost add_mana_costs(const ManaCost& a, const ManaCost& b) noexcept
	{
		constexpr std::int64_t max_int = std::numeric_limits<int>::max();
		ManaCost out;
		out.generic = static_cast<int>(std::clamp<std::int64_t>(
			static_cast<std::int64_t>(a.generic) + static_cast<std::int64_t>(b.generic), 0,
			max_int));
		for (std::size_t c = 0; c < mana_color_count; ++c)
		{
			out.colored[c] = static_cast<int>(std::clamp<std::int64_t>(
				static_cast<std::int64_t>(a.colored[c]) + static_cast<std::int64_t>(b.colored[c]),
				0, max_int));
		}
		return out;
	}

	std::int64_t total_damage_prevention_for_player(const MatchState& state,
													int target_player) noexcept
	{
		std::int64_t total = 0;
		for (const Permanent& holder : state.battlefield)
		{
			for (const ReplacementDef& rep : holder.replacements)
			{
				if (rep.kind == ReplacementKind::prevent_next_damage && rep.amount > 0 &&
					!rep.self_only && (!rep.controller_only || holder.controller == target_player))
				{
					total += rep.amount;
				}
			}
		}
		return total;
	}

	std::int64_t total_damage_prevention_for_permanent(const MatchState& state,
													   const Permanent& target) noexcept
	{
		std::int64_t total = 0;
		for (const Permanent& holder : state.battlefield)
		{
			const bool is_self = (holder.instance_id == target.instance_id);
			for (const ReplacementDef& rep : holder.replacements)
			{
				if (rep.kind != ReplacementKind::prevent_next_damage || rep.amount <= 0)
				{
					continue;
				}
				const bool scope_ok =
					is_self ? true
							: (!rep.self_only &&
							   (!rep.controller_only || holder.controller == target.controller));
				if (scope_ok)
				{
					total += rep.amount;
				}
			}
		}
		return total;
	}

	bool effects_have_combat_impact(std::span<const SpellEffect> eff_list,
									const CardCatalog& catalog) noexcept
	{
		for (const SpellEffect& eff : eff_list)
		{
			switch (eff.kind)
			{
			case EffectKind::deal_damage:
			case EffectKind::destroy_creature:
			case EffectKind::exile_creature:
			case EffectKind::bounce_creature:
			case EffectKind::tap_creature:
			case EffectKind::buff_until_eot:
			case EffectKind::add_plus_counters:
			case EffectKind::add_shield_counters:
			case EffectKind::add_minus_counters:
			case EffectKind::add_keyword_counter:
			case EffectKind::add_stun_counters:
			case EffectKind::fight:
			case EffectKind::deal_damage_all:
			case EffectKind::destroy_all_creatures:
			case EffectKind::opponent_sacrifices:
				return true;
			case EffectKind::create_tokens:
				if (eff.haste)
					return true;
				if (!eff.token_card_id.empty())
				{
					if (const CardDef* tok = catalog.find(eff.token_card_id);
						tok != nullptr && tok->keywords.has(Keyword::haste))
					{
						return true;
					}
				}
				break;
			case EffectKind::create_token_copy:
				if (eff.haste)
					return true;
				break;
			case EffectKind::none:
			case EffectKind::draw_cards:
			case EffectKind::gain_life:
			case EffectKind::counter_spell:
			case EffectKind::destroy_support:
			case EffectKind::scry:
			case EffectKind::mill:
			case EffectKind::discard_opponent:
			case EffectKind::reanimate_creature:
			case EffectKind::return_from_graveyard:
			case EffectKind::add_mana:
			case EffectKind::drain_life:
			case EffectKind::fetch_basic_land:
			case EffectKind::prevent_combat_damage:
			case EffectKind::add_charge_counters:
			case EffectKind::transform_permanent:
				break;
			}
		}
		return false;
	}

	bool card_has_combat_etb(const CardDef& def, const CardCatalog& catalog) noexcept
	{
		for (const TriggerDef& trig : def.triggers)
		{
			if (trig.event != TriggerEvent::when_enters &&
				trig.event != TriggerEvent::when_cast_self)
			{
				continue;
			}
			const auto& eff_list = trig.effects;
			if (effects_have_combat_impact(eff_list, catalog))
			{
				return true;
			}
		}
		return false;
	}

	bool board_has_other_creature_enters_trigger(const MatchState& state,
												 const CardCatalog& catalog, int ai_player) noexcept
	{
		if (ai_player < 0 || ai_player > 1)
		{
			return false;
		}
		auto trigger_list_matches = [&](const std::vector<TriggerDef>& triggers) noexcept
		{
			for (const TriggerDef& trig : triggers)
			{
				if (trig.event == TriggerEvent::when_other_creature_enters)
				{
					return true;
				}
				if (trig.event == TriggerEvent::when_cast_creature)
				{
					const auto& eff_list = trig.effects;
					if (effects_have_combat_impact(eff_list, catalog))
					{
						return true;
					}
				}
			}
			return false;
		};
		for (const Permanent& perm : state.battlefield)
		{
			if (perm.controller != ai_player)
				continue;
			const CardDef* pdef = catalog.find(perm.card_id);
			if (pdef == nullptr)
				continue;
			if (trigger_list_matches(pdef->triggers))
			{
				return true;
			}
		}
		const auto& emblems =
			state.config.overrides.sides[static_cast<std::size_t>(ai_player)].emblems;
		for (const EmblemDef& emblem : emblems)
		{
			if (trigger_list_matches(emblem.triggers))
			{
				return true;
			}
		}
		return false;
	}

	bool card_has_combat_static_rule(const CardDef& def) noexcept
	{
		for (const StaticRuleDef& rule : def.static_rules)
		{
			if (rule.prevent_opponent_lifegain ||
				rule.enters_tapped_scope == PermanentScope::opponent_permanents ||
				rule.enters_tapped_scope == PermanentScope::opponent_creatures ||
				rule.enters_tapped_scope == PermanentScope::all_permanents ||
				rule.enters_tapped_scope == PermanentScope::all_creatures)
			{
				return true;
			}
		}
		return false;
	}

	bool should_hold_creature_for_main_2(const MatchState& state, const CardCatalog& catalog,
										 int ai_player, const CardDef& def,
										 const BoardPosture& posture, AiDifficulty difficulty,
										 const AiProfile* profile = nullptr) noexcept
	{
		const bool allow_hold = (profile != nullptr) ? profile->hold_creatures_main2
													 : (difficulty != AiDifficulty::rookie);
		if (!allow_hold || state.active_player != ai_player || state.phase != Phase::main_1 ||
			def.type != CardType::creature || !posture.combat_non_trivial)
		{
			return false;
		}
		if (def.keywords.has(Keyword::haste) || !def.static_buffs.empty() ||
			card_has_combat_static_rule(def) || card_has_combat_etb(def, catalog) ||
			board_has_other_creature_enters_trigger(state, catalog, ai_player))
		{
			return false;
		}
		return true;
	}

	int reactive_card_reserve_priority(const CardDef& def, const BoardPosture& posture,
									   int opp_hand_size, AiDifficulty difficulty) noexcept
	{
		if (def.type == CardType::creature && def.keywords.has(Keyword::flash))
		{
			if (posture.opp_creatures > 0 || posture.opp_untapped_lands > 0 || opp_hand_size > 0)
			{
				return 85;
			}
			return 0;
		}
		if (def.type != CardType::instant)
		{
			return 0;
		}
		auto effect_priority = [&](std::span<const SpellEffect> effs) noexcept -> int
		{
			int best = 0;
			for (const SpellEffect& e : effs)
			{
				switch (e.kind)
				{
				case EffectKind::counter_spell:
					if (opp_hand_size > 0)
						best = std::max(best, 100);
					break;
				case EffectKind::destroy_creature:
				case EffectKind::exile_creature:
					if (posture.opp_creatures > 0)
						best = std::max(best, 90);
					else if (difficulty == AiDifficulty::master && opp_hand_size > 0)
						best = std::max(best, 60);
					break;
				case EffectKind::bounce_creature:
				case EffectKind::tap_creature:
				case EffectKind::deal_damage:
				case EffectKind::destroy_support:
					if (difficulty == AiDifficulty::master &&
						(posture.opp_creatures > 0 || opp_hand_size > 0))
					{
						best = std::max(best, 70);
					}
					break;
				case EffectKind::buff_until_eot:
				case EffectKind::add_plus_counters:
				case EffectKind::add_shield_counters:
				case EffectKind::add_keyword_counter:
					if (difficulty == AiDifficulty::master && posture.my_creatures > 0 &&
						posture.combat_non_trivial)
					{
						best = std::max(best, 65);
					}
					break;
				case EffectKind::prevent_combat_damage:
					if (posture.opp_creatures > 0)
					{
						best = std::max(best, 75);
					}
					break;
				default:
					break;
				}
			}
			return best;
		};

		if (!def.modal_options.empty())
		{
			int best = 0;
			for (const ModalOption& mo : def.modal_options)
			{
				best = std::max(best, effect_priority(mo.effects));
			}
			return best;
		}
		return effect_priority(def.effects);
	}

	constexpr int sorcery_lookahead_steps = 16;
	constexpr int instant_lookahead_steps = 8;

	bool is_nonlethal_single_burn_instant(const CardDef& def, int opp_life) noexcept
	{
		if (def.type != CardType::instant || !def.modal_options.empty() || def.has_x_cost)
		{
			return false;
		}
		const auto& eff_list = def.effects;
		return eff_list.size() == 1 && eff_list.front().kind == EffectKind::deal_damage &&
			   opp_life > eff_list.front().amount;
	}

	std::optional<ManaCost> compute_reactive_reserve_cost(const MatchState& state,
														  const CardCatalog& catalog,
														  const BattlefieldSnapshot& snap,
														  int ai_player, const CardDef& def,
														  bool allow_empty_board_fallback)
	{
		const int base_x = def.has_x_cost ? 1 : 0;
		if (def.type != CardType::instant || !def.modal_options.empty())
		{
			const ManaCost eff = effective_cast_cost_with_base(state, catalog, ai_player, def.cost,
															   {}, {}, base_x, &def);
			if (plan_auto_tap_detailed(state, catalog, ai_player, eff).has_value())
			{
				return eff;
			}
			return std::nullopt;
		}

		const auto& eff_list = def.effects;
		const SpellEffect* primary = nullptr;
		for (const SpellEffect& e : eff_list)
		{
			if (effect_requires_target(e))
			{
				primary = &e;
				break;
			}
		}

		if (primary == nullptr || primary->kind == EffectKind::counter_spell ||
			primary->kind == EffectKind::buff_until_eot ||
			primary->kind == EffectKind::add_plus_counters)
		{
			const ManaCost eff = effective_cast_cost_with_base(state, catalog, ai_player, def.cost,
															   {}, {}, base_x, &def);
			if (plan_auto_tap_detailed(state, catalog, ai_player, eff).has_value())
			{
				return eff;
			}
			return std::nullopt;
		}

		const int opp = 1 - ai_player;
		std::optional<ManaCost> best_cost;
		int best_total = std::numeric_limits<int>::max();
		auto consider = [&](const Target& target, int chosen_x)
		{
			const ManaCost eff = effective_cast_cost_with_base(state, catalog, ai_player, def.cost,
															   target, {}, chosen_x, &def);
			const int total = eff.total();
			if (total >= best_total)
			{
				return;
			}
			if (plan_auto_tap_detailed(state, catalog, ai_player, eff).has_value())
			{
				best_total = total;
				best_cost = eff;
			}
		};

		if (primary->kind == EffectKind::destroy_support)
		{
			for (const SnapshotEntry& entry : snap.entries())
			{
				if (entry.perm->controller != opp || entry.def == nullptr ||
					!is_support_card(*entry.def) || !snap.is_targetable_by(entry, ai_player, &def))
				{
					continue;
				}
				consider(Target{TargetKind::permanent, entry.perm->instance_id}, base_x);
			}
			if (best_cost.has_value() || !allow_empty_board_fallback)
			{
				return best_cost;
			}
		}
		else if (primary->kind == EffectKind::destroy_creature ||
				 primary->kind == EffectKind::exile_creature ||
				 primary->kind == EffectKind::bounce_creature ||
				 primary->kind == EffectKind::tap_creature ||
				 primary->kind == EffectKind::deal_damage)
		{
			for (const SnapshotEntry& entry : snap.entries())
			{
				if (entry.perm->controller != opp || !entry.is_creature ||
					!snap.is_targetable_by(entry, ai_player, &def))
				{
					continue;
				}
				int needed_x = base_x;
				if (def.has_x_cost && primary->kind == EffectKind::deal_damage && primary->use_x)
				{
					needed_x = std::max(1, entry.toughness - entry.perm->damage);
				}
				consider(Target{TargetKind::permanent, entry.perm->instance_id}, needed_x);
			}
			if (primary->kind == EffectKind::deal_damage &&
				resolve_effect_target(*primary) == EffectTarget::any)
			{
				consider(Target{TargetKind::player, opp}, base_x);
			}
			if (best_cost.has_value() || !allow_empty_board_fallback)
			{
				return best_cost;
			}
		}

		const ManaCost eff = effective_cast_cost_with_base(state, catalog, ai_player, def.cost, {},
														   {}, base_x, &def);
		if (plan_auto_tap_detailed(state, catalog, ai_player, eff).has_value())
		{
			return eff;
		}
		return std::nullopt;
	}

	ReservedManaPlan compute_reserved_mana_plan(const MatchState& state, const CardCatalog& catalog,
												int ai_player, AiDifficulty difficulty,
												const BoardPosture& posture,
												const AiProfile* profile = nullptr)
	{
		ReservedManaPlan plan;
		if (difficulty == AiDifficulty::rookie ||
			(profile != nullptr && profile->patience <= 0.1f) || state.active_player != ai_player ||
			!state.stack.empty() || (state.phase != Phase::main_1 && state.phase != Phase::main_2))
		{
			return plan;
		}
		const int opp = 1 - ai_player;
		const int opp_hand_size =
			static_cast<int>(state.players[static_cast<std::size_t>(opp)].hand.size());
		const PlayerState& me = state.players[static_cast<std::size_t>(ai_player)];
		const bool veteran_survival_override =
			(difficulty == AiDifficulty::veteran && posture.my_creatures == 0 &&
			 posture.opp_creatures >= 1);
		std::optional<BattlefieldSnapshot> snap;

		int best_prio = 0;
		int second_prio = 0;
		for (std::size_t i = 0; i < me.hand.size(); ++i)
		{
			const CardDef* def = catalog.find(me.hand[i]);
			if (def == nullptr)
				continue;
			const int prio =
				reactive_card_reserve_priority(*def, posture, opp_hand_size, difficulty);
			if (prio <= 0)
				continue;
			if (veteran_survival_override &&
				!(def->type == CardType::creature && def->keywords.has(Keyword::flash)))
			{
				continue;
			}
			if (def->additional_cost.kind == AdditionalCostKind::sacrifice_creature)
			{
				if (count_friendly_creatures(state, catalog, ai_player) <
					std::max(1, def->additional_cost.count))
				{
					continue;
				}
			}
			else if (def->additional_cost.kind == AdditionalCostKind::discard_card)
			{
				if (me.hand.size() <=
					static_cast<std::size_t>(std::max(1, def->additional_cost.count)))
				{
					continue;
				}
			}
			if (!snap.has_value())
			{
				snap = BattlefieldSnapshot::build(state, catalog);
			}
			const bool allow_empty_board_fallback =
				(difficulty == AiDifficulty::master && opp_hand_size > 0);
			const std::optional<ManaCost> eff_cost = compute_reactive_reserve_cost(
				state, catalog, *snap, ai_player, *def, allow_empty_board_fallback);
			if (!eff_cost.has_value())
			{
				continue;
			}
			if (prio > best_prio)
			{
				second_prio = best_prio;
				plan.secondary_cost = plan.primary_cost;
				best_prio = prio;
				plan.has_primary = true;
				plan.primary_hand_index = i;
				plan.primary_cost = *eff_cost;
			}
			else if (prio > second_prio)
			{
				second_prio = prio;
				plan.secondary_cost = *eff_cost;
			}
		}
		return plan;
	}

	ManaCost reserved_mana_for_hand(const AiThinkJob& job, std::size_t hand_index) noexcept
	{
		if (!job.has_reserved_mana)
		{
			return {};
		}
		if (job.reserved_hand_index.has_value() && *job.reserved_hand_index == hand_index)
		{
			return job.secondary_reserved_mana;
		}
		return job.reserved_mana;
	}

	int equip_attach_marginal_value(const SnapshotEntry& target, const CardDef& equip_def,
									bool is_own_main_1) noexcept
	{
		int val = equip_def.grants_power * 3 + equip_def.grants_toughness * 2;
		if (equip_def.grants_ward_cost > 0)
		{
			val += std::min(equip_def.grants_ward_cost, 4) * 3;
		}
		const bool can_attack_now =
			is_own_main_1 && !target.perm->tapped && !target.keywords.has(Keyword::defender) &&
			!target.keywords.has(Keyword::cant_attack) &&
			(!target.perm->summoning_sick || target.keywords.has(Keyword::haste) ||
			 equip_def.grants_keywords.has(Keyword::haste));
		const bool sick_main1 = is_own_main_1 && target.perm->summoning_sick;
		val +=
			keyword_grant_bonus(target.keywords, equip_def.grants_keywords,
								target.power + equip_def.grants_power, can_attack_now, sick_main1);
		if (can_attack_now)
		{
			val += 10 + std::max(0, equip_def.grants_power) * 2;
		}
		if (target.keywords.has(Keyword::double_strike) && equip_def.grants_power > 0)
		{
			val += equip_def.grants_power * 3;
		}
		if (target.keywords.has(Keyword::lifelink) && equip_def.grants_power > 0)
		{
			val += equip_def.grants_power;
		}
		if (target.keywords.has(Keyword::hexproof) || target.keywords.has(Keyword::indestructible))
		{
			val += 4;
		}
		return val;
	}

	bool is_self_gy_target(const PlayerState& ps, std::size_t zone_index,
						   const Target& target) noexcept
	{
		if (target.kind != TargetKind::graveyard_card)
		{
			return false;
		}
		const std::optional<std::size_t> gy_idx = find_graveyard_index_by_target(ps, target.id);
		return gy_idx.has_value() && *gy_idx == zone_index;
	}

	bool eval_spell_target_for_cast(const MatchState& state, const CardCatalog& catalog,
									int ai_player, const CardDef& def, std::size_t zone_index,
									bool is_flashback, const ManaCost& eval_cost,
									std::span<const SpellEffect> eval_effs, AiDifficulty difficulty,
									MatchState& sim_scratch, Target& out_t, Target& out_t2,
									int& out_s, int* out_extra_sims = nullptr,
									const AiProfile* profile = nullptr)
	{
		const std::optional<std::size_t> excluded_gy =
			is_flashback ? std::optional<std::size_t>{zone_index} : std::nullopt;
		if (!evaluate_spell_target(state, catalog, ai_player, def.type, eval_cost, eval_effs, out_t,
								   out_t2, out_s, &def, difficulty, nullptr, 0, excluded_gy,
								   profile))
		{
			return false;
		}
		if (is_flashback && is_self_gy_target(state.players[static_cast<std::size_t>(ai_player)],
											  zone_index, out_t))
		{
			redact_match_for_player(state, ai_player, sim_scratch,
									ai_redaction_seed(state, ai_player), &catalog);
			if (out_extra_sims != nullptr)
			{
				++(*out_extra_sims);
			}
			auto& gy = sim_scratch.players[static_cast<std::size_t>(ai_player)].graveyard;
			if (zone_index < gy.size())
			{
				gy[zone_index].clear();
			}
			out_t = {};
			out_t2 = {};
			out_s = -1;
			if (!evaluate_spell_target(sim_scratch, catalog, ai_player, def.type, eval_cost,
									   eval_effs, out_t, out_t2, out_s, &def, difficulty, nullptr,
									   0, excluded_gy, profile))
			{
				return false;
			}
			if (is_self_gy_target(state.players[static_cast<std::size_t>(ai_player)], zone_index,
								  out_t))
			{
				return false;
			}
		}
		return true;
	}

	bool evaluate_card_mode(const MatchState& state, const CardCatalog& catalog, int ai_player,
							const CardDef& def, std::size_t zone_index, bool is_flashback,
							int mode_idx, std::span<const SpellEffect> raw_eff_list,
							AiDifficulty difficulty, int base_board_score,
							const BoardPosture& posture, const ManaCost& reserved_cost,
							bool allow_instant_sim, MatchState& sim_scratch, int& out_sims_used,
							bool& out_is_instant_sim, CastOptions& out_opts, int& out_score,
							const AiProfile* profile = nullptr,
							const CardDef* base_def_ptr = nullptr, bool kicked = false,
							bool cast_back_face = false, bool is_escape = false,
							bool is_adventure_exile = false)
	{
		const CardDef& base_def = (base_def_ptr != nullptr) ? *base_def_ptr : def;
		out_sims_used = 0;
		out_is_instant_sim = false;
		out_opts = {};
		out_opts.chosen_mode = mode_idx;
		out_opts.kicked = kicked;
		out_opts.cast_back_face = cast_back_face;
		out_score = -1;

		std::vector<SpellEffect> combined_effs;
		if (kicked && !base_def.kicked_effects.empty())
		{
			combined_effs.reserve(raw_eff_list.size() + base_def.kicked_effects.size());
			combined_effs.insert(combined_effs.end(), raw_eff_list.begin(), raw_eff_list.end());
			combined_effs.insert(combined_effs.end(), base_def.kicked_effects.begin(),
								 base_def.kicked_effects.end());
			raw_eff_list = combined_effs;
		}

		for (const SpellEffect& eff : raw_eff_list)
		{
			if (eff.kind == EffectKind::create_tokens &&
				!has_slot_for_token_with_sac(state, catalog, ai_player, eff.token_card_id,
											 &def.additional_cost))
			{
				return false;
			}
		}

		const int opp = 1 - ai_player;
		const int opp_life = state.players[static_cast<std::size_t>(opp)].life;
		const PlayerState& me = state.players[static_cast<std::size_t>(ai_player)];
		ManaCost base_cost =
			(is_flashback && base_def.flashback_cost.has_value())
				? *base_def.flashback_cost
				: ((is_escape && base_def.escape_cost.has_value()) ? *base_def.escape_cost
																   : def.cost);
		if (kicked && base_def.kicker_cost.has_value())
		{
			base_cost = add_mana_costs(base_cost, *base_def.kicker_cost);
		}
		const bool mode_uses_x = std::any_of(raw_eff_list.begin(), raw_eff_list.end(),
											 [](const SpellEffect& e) noexcept { return e.use_x; });

		if (def.has_x_cost && mode_uses_x)
		{
			int best_x_score = -1;
			CastOptions best_x_opts;
			const int max_x_no_target =
				max_affordable_x(state, catalog, ai_player, zone_index, {}, is_flashback);
			bool needs_tgt = false;
			for (const SpellEffect& e : raw_eff_list)
			{
				if (effect_requires_target(e))
				{
					needs_tgt = true;
					break;
				}
			}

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
					CastOptions trial = out_opts;
					trial.chosen_x = x;
					const bool prevented = lifegain_prevented(state, catalog, ai_player);
					const int s = (opp_life <= x)
									  ? 1000
									  : ((prevented ? 24 : 42) + x * (prevented ? 5 : 9) +
										 (!prevented && me.life <= 10 ? 16 : 0));
					best_x_score = s;
					best_x_opts = trial;
				}
				else
				{
					const Target opp_face{TargetKind::player, opp};
					const bool can_target_face = is_valid_effect_target(
						state, catalog, ai_player, raw_eff_list.front(), opp_face, &def);
					const int max_x_face =
						can_target_face ? max_affordable_x(state, catalog, ai_player, zone_index,
														   opp_face, is_flashback)
										: 0;
					const std::int64_t face_prev = total_damage_prevention_for_player(state, opp);
					const std::int64_t face_lethal =
						static_cast<std::int64_t>(opp_life) + face_prev;
					if (can_target_face && opp_life > 0 &&
						static_cast<std::int64_t>(max_x_face) >= face_lethal &&
						face_lethal <= std::numeric_limits<int>::max())
					{
						best_x_opts = out_opts;
						best_x_opts.target = opp_face;
						best_x_opts.chosen_x = static_cast<int>(face_lethal);
						best_x_score = 1000;
					}
					else
					{
						const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
						for (const SnapshotEntry& entry : snap.entries())
						{
							const Permanent& perm = *entry.perm;
							if (perm.controller != opp)
								continue;
							if (entry.keywords.has(Keyword::indestructible) ||
								perm.shield_counters > 0)
							{
								continue;
							}
							const Target cand{TargetKind::permanent, perm.instance_id};
							if (!is_valid_effect_target(state, catalog, ai_player,
														raw_eff_list.front(), cand, &def))
							{
								continue;
							}
							const int max_x_t = max_affordable_x(state, catalog, ai_player,
																 zone_index, cand, is_flashback);
							const int rem_t = entry.toughness - perm.damage;
							const std::int64_t perm_prev =
								total_damage_prevention_for_permanent(state, perm);
							const std::int64_t needed_x =
								static_cast<std::int64_t>(rem_t) + perm_prev;
							if (rem_t > 0 && static_cast<std::int64_t>(max_x_t) >= needed_x &&
								needed_x <= std::numeric_limits<int>::max())
							{
								int s = 55 + creature_value(entry) * 5;
								if (is_in_combat_as_attacker_or_blocker(state, perm.instance_id))
									s += 20;
								if (s > best_x_score)
								{
									best_x_score = s;
									best_x_opts = out_opts;
									best_x_opts.target = cand;
									best_x_opts.chosen_x = static_cast<int>(needed_x);
								}
							}
						}
						if (best_x_score < 0 && can_target_face && max_x_face >= 2 &&
							static_cast<std::int64_t>(max_x_face) > face_prev &&
							((state.active_player == opp && state.phase == Phase::end) ||
							 (state.active_player == ai_player && state.phase == Phase::main_2 &&
							  opp_life <= 8)))
						{
							const int eff_dmg =
								static_cast<int>(static_cast<std::int64_t>(max_x_face) - face_prev);
							best_x_opts = out_opts;
							best_x_opts.target = opp_face;
							best_x_opts.chosen_x = max_x_face;
							best_x_score = 22 + eff_dmg * 5;
						}
					}
				}
			}
			else
			{
				int chosen_x = max_x_no_target;
				for (const SpellEffect& eff : raw_eff_list)
				{
					if (!eff.use_x)
						continue;
					if (eff.kind == EffectKind::draw_cards)
					{
						const int safe_max = std::max(0, static_cast<int>(me.library.size()) - 2);
						chosen_x = std::min(chosen_x, safe_max);
					}
					else if (eff.kind == EffectKind::create_tokens)
					{
						const int slots =
							available_token_slots(state, catalog, ai_player, eff.token_card_id);
						chosen_x = std::min(chosen_x, slots);
					}
				}
				if (chosen_x <= 0)
				{
					return false;
				}

				auto eval_for_x = [&](int x_val, const ManaCost& eval_cost, Target& out_t,
									  Target& out_t2, int& out_s) -> bool
				{
					SpellEffect single_x_eff;
					std::vector<SpellEffect> x_eff_storage;
					std::span<const SpellEffect> eval_effs = raw_eff_list;
					if (raw_eff_list.size() == 1 && raw_eff_list.front().use_x)
					{
						single_x_eff = apply_x_to_effect(raw_eff_list.front(), x_val);
						eval_effs = std::span<const SpellEffect>(&single_x_eff, 1);
					}
					else if (!raw_eff_list.empty())
					{
						x_eff_storage.reserve(raw_eff_list.size());
						for (const SpellEffect& e : raw_eff_list)
						{
							x_eff_storage.push_back(apply_x_to_effect(e, x_val));
						}
						eval_effs = x_eff_storage;
					}
					return eval_spell_target_for_cast(state, catalog, ai_player, def, zone_index,
													  is_flashback, eval_cost, eval_effs,
													  difficulty, sim_scratch, out_t, out_t2, out_s,
													  &out_sims_used, profile);
				};

				if (needs_tgt)
				{
					std::vector<int> candidate_xs;
					auto record_x = [&](int x_val)
					{
						const int clamped = std::min(chosen_x, x_val);
						if (clamped > 0 && std::find(candidate_xs.begin(), candidate_xs.end(),
													 clamped) == candidate_xs.end())
						{
							candidate_xs.push_back(clamped);
						}
					};

					bool has_fight = false;
					const SpellEffect* primary = nullptr;
					for (const SpellEffect& e : raw_eff_list)
					{
						if (e.kind == EffectKind::fight)
						{
							has_fight = true;
						}
						if (primary == nullptr && effect_requires_target(e))
						{
							primary = &e;
						}
					}
					const bool requires_secondary =
						(mode_idx >= 0) ? mode_requires_secondary_target(def, mode_idx)
										: spell_requires_secondary_target(def);
					if (has_fight && requires_secondary)
					{
						const std::vector<Target> primaries =
							(mode_idx >= 0)
								? legal_targets_for_mode(state, catalog, ai_player, def, mode_idx)
								: legal_targets_for_card(state, catalog, ai_player, def);
						for (const Target& t1 : primaries)
						{
							const std::vector<Target> secondaries =
								(mode_idx >= 0)
									? legal_secondary_targets_for_mode(state, catalog, ai_player,
																	   def, mode_idx, t1)
									: legal_secondary_targets_for_card(state, catalog, ai_player,
																	   def, t1);
							for (const Target& t2 : secondaries)
							{
								record_x(max_affordable_x(state, catalog, ai_player, zone_index, t1,
														  is_flashback, t2));
							}
						}
					}
					else if (primary != nullptr)
					{
						const std::vector<Target> targets =
							legal_targets_for_effect(state, catalog, ai_player, *primary, &def);
						for (const Target& t : targets)
						{
							record_x(max_affordable_x(state, catalog, ai_player, zone_index, t,
													  is_flashback));
						}
					}
					else
					{
						record_x(chosen_x);
					}

					compact_sort(candidate_xs.begin(), candidate_xs.end(),
								 [](int a, int b) noexcept { return a > b; });
					for (const int cand_x : candidate_xs)
					{
						ManaCost cost_with_x = base_cost;
						const std::int64_t g =
							static_cast<std::int64_t>(cost_with_x.generic) + cand_x;
						cost_with_x.generic = static_cast<int>(
							std::min<std::int64_t>(g, std::numeric_limits<int>::max()));
						Target cand_t;
						Target cand_t2;
						int s = -1;
						if (!eval_for_x(cand_x, cost_with_x, cand_t, cand_t2, s))
						{
							continue;
						}
						const int max_x_t = max_affordable_x(state, catalog, ai_player, zone_index,
															 cand_t, is_flashback, cand_t2);
						const int x = std::min(cand_x, max_x_t);
						if (x <= 0)
						{
							continue;
						}
						const int x_score = s + x * 3;
						if (x_score > best_x_score)
						{
							best_x_score = x_score;
							best_x_opts = out_opts;
							best_x_opts.target = cand_t;
							best_x_opts.secondary_target = cand_t2;
							best_x_opts.chosen_x = x;
						}
					}
				}
				else
				{
					bool has_x_damage_all = false;
					bool x_damage_all_hits_players = false;
					for (const SpellEffect& e : raw_eff_list)
					{
						if (e.kind == EffectKind::deal_damage_all && e.use_x)
						{
							has_x_damage_all = true;
							if (e.target == EffectTarget::any)
							{
								x_damage_all_hits_players = true;
							}
						}
					}
					if (has_x_damage_all)
					{
						std::vector<int> candidate_xs;
						auto record_x_i64 = [&](std::int64_t x_val)
						{
							if (x_val <= 0)
							{
								return;
							}
							const int clamped = static_cast<int>(
								std::min<std::int64_t>(x_val, static_cast<std::int64_t>(chosen_x)));
							if (clamped > 0 && std::find(candidate_xs.begin(), candidate_xs.end(),
														 clamped) == candidate_xs.end())
							{
								candidate_xs.push_back(clamped);
							}
						};
						record_x_i64(1);
						record_x_i64(chosen_x);
						const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
						for (const SnapshotEntry& entry : snap.entries())
						{
							if (!entry.is_creature || entry.perm == nullptr)
							{
								continue;
							}
							const int rem_t = entry.toughness - entry.perm->damage;
							if (rem_t > 0)
							{
								const std::int64_t perm_prev =
									total_damage_prevention_for_permanent(state, *entry.perm);
								record_x_i64(static_cast<std::int64_t>(rem_t));
								if (perm_prev > 0)
								{
									record_x_i64(static_cast<std::int64_t>(rem_t) + perm_prev);
								}
							}
						}
						if (x_damage_all_hits_players)
						{
							const std::int64_t opp_prev =
								total_damage_prevention_for_player(state, opp);
							const std::int64_t ai_prev =
								total_damage_prevention_for_player(state, ai_player);
							if (opp_life > 0)
							{
								record_x_i64(static_cast<std::int64_t>(opp_life) + opp_prev);
							}
							if (me.life > 1)
							{
								record_x_i64(static_cast<std::int64_t>(me.life - 1) + ai_prev);
							}
						}
						// Sort ascending so strict '>' breaks ties toward smaller X.
						compact_sort(candidate_xs.begin(), candidate_xs.end());
						for (const int cand_x : candidate_xs)
						{
							ManaCost cost_with_x = base_cost;
							const std::int64_t g =
								static_cast<std::int64_t>(cost_with_x.generic) + cand_x;
							cost_with_x.generic = static_cast<int>(
								std::min<std::int64_t>(g, std::numeric_limits<int>::max()));
							Target cand_t;
							Target cand_t2;
							int s = -1;
							if (eval_for_x(cand_x, cost_with_x, cand_t, cand_t2, s) &&
								s > best_x_score)
							{
								best_x_score = s;
								best_x_opts = out_opts;
								best_x_opts.chosen_x = cand_x;
							}
						}
					}
					else
					{
						Target cand_t;
						Target cand_t2;
						int s = -1;
						if (eval_for_x(chosen_x, base_cost, cand_t, cand_t2, s))
						{
							best_x_score = s + chosen_x * 3;
							best_x_opts = out_opts;
							best_x_opts.chosen_x = chosen_x;
						}
					}
				}
			}

			if (best_x_score < 0)
			{
				return false;
			}
			out_opts = best_x_opts;
			out_score = best_x_score;
		}
		else if (def.type == CardType::ally)
		{
			out_score =
				48 + def.starting_loyalty * 6 + static_cast<int>(def.loyalty_abilities.size()) * 10;
			out_opts.target = {};
			out_opts.secondary_target = {};
		}
		else
		{
			Target cand_t;
			Target cand_t2;
			int s = -1;
			if (!eval_spell_target_for_cast(state, catalog, ai_player, def, zone_index,
											is_flashback || is_escape, base_cost, raw_eff_list,
											difficulty, sim_scratch, cand_t, cand_t2, s,
											&out_sims_used, profile))
			{
				return false;
			}
			out_opts.target = cand_t;
			out_opts.secondary_target = cand_t2;
			out_score = s;
		}

		if (def.type == CardType::enchantment && is_saga(def))
		{
			// On veteran/master, 1-ply lookahead resolves chapter 1 already; discount only
			// remaining chapters.
			const int already_seen = (difficulty != AiDifficulty::rookie) ? 1 : 0;
			out_score += remaining_saga_value(def, already_seen, catalog) / 2;
		}

		if (kicked && base_def.kicked_plus_counters > 0)
		{
			out_score += base_def.kicked_plus_counters * 9;
		}
		if (kicked && !base_def.kicked_effects.empty())
		{
			out_score += 8;
		}
		if (cast_back_face && base_def.multi_face_kind == MultiFaceKind::adventure)
		{
			// Casting the Adventure face generates virtual card advantage (creature exiled).
			out_score += 12;
		}
		if (is_adventure_exile)
		{
			out_score += 10;
		}
		if (is_flashback || is_escape)
		{
			out_score += 8;
		}

		// Curve/clock posture & sweeper-avoidance weights.
		if (difficulty != AiDifficulty::rookie)
		{
			if (def.type == CardType::creature)
			{
				bool has_when_dies = false;
				for (const TriggerDef& trig : def.triggers)
				{
					if (trig.event == TriggerEvent::when_dies ||
						trig.event == TriggerEvent::when_leaves_battlefield)
					{
						has_when_dies = true;
						break;
					}
				}
				const bool vulnerable_to_sweeper = !def.keywords.has(Keyword::haste) &&
												   !def.keywords.has(Keyword::indestructible) &&
												   !has_when_dies && def.static_buffs.empty();
				if (posture.sweeper_risk && posture.my_clock <= 3 && vulnerable_to_sweeper)
				{
					const float sweeper_caution =
						(profile != nullptr)
							? std::clamp(profile->patience * (2.0f - profile->risk_tolerance), 0.0f,
										 2.0f)
							: 1.0f;
					if (difficulty == AiDifficulty::master && sweeper_caution >= 0.75f &&
						posture.my_creatures >= 4 && posture.my_clock <= 2 &&
						posture.opp_untapped_lands >= 4)
					{
						return false;
					}
					const int base_pen = (difficulty == AiDifficulty::master) ? 35 : 20;
					out_score -= scale_ai_weight(base_pen, sweeper_caution);
				}
				if (posture.behind && !def.keywords.has(Keyword::cant_block))
				{
					out_score += 10;
				}
				if (posture.ahead && posture.my_clock <= 3 &&
					(def.keywords.has(Keyword::haste) || def.keywords.has(Keyword::flying) ||
					 def.keywords.has(Keyword::menace)))
				{
					out_score += 8;
				}
			}
			else if (posture.behind &&
					 (def.type == CardType::sorcery || def.type == CardType::instant))
			{
				for (const SpellEffect& e : raw_eff_list)
				{
					if (e.kind == EffectKind::destroy_all_creatures ||
						e.kind == EffectKind::deal_damage_all ||
						e.kind == EffectKind::destroy_creature ||
						e.kind == EffectKind::exile_creature)
					{
						out_score += 10;
						break;
					}
				}
			}
		}

		// Mana reservation check for sorcery-speed casts on veteran/master.
		const bool is_sorcery_speed =
			(def.type != CardType::instant && !def.keywords.has(Keyword::flash));
		if (difficulty != AiDifficulty::rookie && is_sorcery_speed && !reserved_cost.empty() &&
			out_score < 150)
		{
			const bool emergency_blocker =
				(me.life <= 8 && posture.my_creatures == 0 && def.type == CardType::creature);
			bool is_sweeper = false;
			for (const SpellEffect& e : raw_eff_list)
			{
				if (e.kind == EffectKind::destroy_all_creatures ||
					e.kind == EffectKind::deal_damage_all)
				{
					is_sweeper = true;
					break;
				}
			}
			if (!emergency_blocker && !is_sweeper)
			{
				const ManaCost eff_cost = effective_cast_cost_with_base(
					state, catalog, ai_player, base_cost, out_opts.target,
					out_opts.secondary_target, out_opts.chosen_x, &def);
				if (!can_afford_with_reservation(state, catalog, ai_player, eff_cost,
												 reserved_cost))
				{
					const float pat = (profile != nullptr) ? profile->patience : 1.0f;
					if (difficulty == AiDifficulty::master && pat >= 0.5f)
					{
						return false;
					}
					out_score -= scale_ai_weight(45, pat);
				}
			}
		}

		if (out_score < 0)
		{
			return false;
		}

		if (!choose_additional_cost_options(
				state, catalog, ai_player, def, zone_index, is_flashback || is_escape, out_score,
				out_opts.additional_cost_perm_id, out_opts.additional_cost_hand_index,
				out_opts.target, out_opts.secondary_target))
		{
			return false;
		}

		if (!populate_v5_cast_options(state, catalog, ai_player, base_def, def, zone_index,
									  is_flashback, is_escape, is_adventure_exile, out_opts))
		{
			return false;
		}

		const bool use_lookahead =
			(profile != nullptr) ? profile->use_lookahead : (difficulty != AiDifficulty::rookie);
		const bool run_lookahead = use_lookahead && (is_sorcery_speed || allow_instant_sim);
		if (run_lookahead)
		{
			redact_match_for_player(state, ai_player, sim_scratch,
									ai_redaction_seed(state, ai_player), &catalog);
			++out_sims_used;
			const bool ok =
				try_cast_from_source_v5(sim_scratch, catalog, ai_player, zone_index, is_flashback,
										is_escape, is_adventure_exile, out_opts);
			if (!ok)
			{
				return false;
			}
			out_is_instant_sim = !is_sorcery_speed;
			const int lookahead_steps = (is_sorcery_speed || !state.stack.empty())
											? sorcery_lookahead_steps
											: instant_lookahead_steps;
			advance_sim_after_action(sim_scratch, catalog, ai_player, lookahead_steps);
			const int delta =
				evaluate_board(sim_scratch, catalog, ai_player, profile) - base_board_score;
			const bool skip_master_veto =
				(def.type == CardType::instant || def.type == CardType::sorcery) &&
				has_effect_outside_board_eval(raw_eff_list);
			if (difficulty == AiDifficulty::master && !skip_master_veto && delta < -6 &&
				out_score < 200)
			{
				return false;
			}
			out_score += delta / 2;
		}
		else
		{
			redact_match_for_player(state, ai_player, sim_scratch,
									ai_redaction_seed(state, ai_player), &catalog);
			++out_sims_used;
			const bool ok =
				try_cast_from_source_v5(sim_scratch, catalog, ai_player, zone_index, is_flashback,
										is_escape, is_adventure_exile, out_opts);
			if (!ok)
			{
				return false;
			}
		}
		return out_score >= 0;
	}

	bool evaluate_equip_candidate(const MatchState& state, const CardCatalog& catalog,
								  const BattlefieldSnapshot& snap, int ai_player,
								  std::size_t battlefield_index, AiDifficulty difficulty,
								  const BoardPosture& posture, const ManaCost& reserved_cost,
								  AiDecision& out_decision, int& out_score)
	{
		out_score = -1;
		if (battlefield_index >= state.battlefield.size())
		{
			return false;
		}
		const Permanent& equip = state.battlefield[battlefield_index];
		if (equip.controller != ai_player)
		{
			return false;
		}
		const SnapshotEntry* equip_entry = snap.find(equip.instance_id);
		if (equip_entry == nullptr || !equip_entry->is_equipment || equip_entry->def == nullptr)
		{
			return false;
		}
		const CardDef& equip_def = *equip_entry->def;
		const ManaCost equip_cost = effective_equip_cost(state, catalog, ai_player, equip_def);
		if (!plan_auto_tap_detailed(state, catalog, ai_player, equip_cost).has_value())
		{
			return false;
		}
		if (difficulty != AiDifficulty::rookie && !reserved_cost.empty() &&
			(!posture.ahead || posture.opp_creatures > 0) &&
			!can_afford_with_reservation(state, catalog, ai_player, equip_cost, reserved_cost))
		{
			return false;
		}

		const bool is_own_main_1 =
			(state.active_player == ai_player && state.phase == Phase::main_1);
		int current_host_score = 0;
		const SnapshotEntry* current_host = nullptr;
		SnapshotEntry unequipped_host{};
		if (equip.attached_to != 0)
		{
			current_host = snap.find(equip.attached_to);
			if (current_host != nullptr && current_host->perm->controller == ai_player)
			{
				unequipped_host =
					build_entry_without_equipment(state, snap, *current_host, equip.instance_id);
				current_host_score =
					creature_value(unequipped_host) +
					equip_attach_marginal_value(unequipped_host, equip_def, is_own_main_1);
			}
		}

		int best_target_id = -1;
		int best_gain = 0;
		const int move_penalty = 4 + equip_cost.total() * 2;
		for (const SnapshotEntry& target_entry : snap.entries())
		{
			const Permanent& target = *target_entry.perm;
			if (target.controller != ai_player || !target_entry.is_creature ||
				target.instance_id == equip.attached_to)
			{
				continue;
			}
			if (!can_activate_equip(state, catalog, ai_player, equip.instance_id,
									target.instance_id))
			{
				continue;
			}
			const int marginal =
				equip_attach_marginal_value(target_entry, equip_def, is_own_main_1);
			const int target_val = creature_value(target_entry) + marginal;
			int gain = 0;
			if (equip.attached_to == 0)
			{
				gain = marginal + creature_value(target_entry) / 3;
			}
			else
			{
				gain = target_val - current_host_score - move_penalty;
				if (current_host != nullptr && current_host->perm->controller == ai_player)
				{
					const int rem_t_without_equip =
						unequipped_host.toughness - current_host->perm->damage;
					if (rem_t_without_equip <= 0)
					{
						gain -= (creature_value(unequipped_host) + 20);
					}
				}
			}
			if (gain > best_gain)
			{
				best_gain = gain;
				best_target_id = target.instance_id;
			}
		}
		if (best_target_id <= 0)
		{
			return false;
		}

		const int base = (equip.attached_to == 0) ? (is_own_main_1 ? 45 : 36) : 18;
		out_score = base + best_gain;
		out_decision = {};
		out_decision.kind = AiActionKind::activate_equip;
		out_decision.perm_id = equip.instance_id;
		out_decision.target = Target{TargetKind::permanent, best_target_id};
		out_decision.summary = "AI equips " + equip_def.name;
		return true;
	}

	bool choose_best_cycling_decision(const MatchState& state, const CardCatalog& catalog,
									  int ai_player, AiDifficulty difficulty,
									  const BoardPosture& posture,
									  std::optional<std::size_t> reserved_hand_index,
									  const ManaCost& reserved_cost, AiDecision& out_decision)
	{
		const PlayerState& current = state.players[static_cast<std::size_t>(ai_player)];
		if (current.library.size() <= 2)
		{
			return false;
		}
		const int total_lands = count_total_lands(state, catalog, ai_player);
		const int board_lands = count_lands_on_battlefield(state, catalog, ai_player);
		const int hand_lands = count_lands_in_hand(current, catalog);
		const int next_turn_lands = board_lands + (hand_lands > 0 ? 1 : 0);
		const int ai_life = current.life;
		const bool opp_end = (state.active_player != ai_player && state.phase == Phase::end);
		const bool desperate = (ai_life <= 8);
		const bool flooded = (total_lands >= 6 || (hand_lands >= 3 && board_lands >= 4));
		const bool land_screwed = (total_lands <= 2 && state.turn_number >= 2) ||
								  (board_lands <= 2 && hand_lands == 0 && state.turn_number >= 3);
		if (!opp_end && !desperate && !flooded && !land_screwed)
		{
			return false;
		}

		const std::array<int, mana_color_count> owned_colors =
			count_owned_land_colors(state, catalog, ai_player, true);
		int best_idx = -1;
		int best_score = 19; // Require minimum cycling score >= 20.
		for (std::size_t i = 0; i < current.hand.size(); ++i)
		{
			if (reserved_hand_index.has_value() && *reserved_hand_index == i)
			{
				continue;
			}
			if (!can_cycle_card(state, catalog, ai_player, i))
			{
				continue;
			}
			const CardDef* cdef = catalog.find(current.hand[i]);
			if (cdef == nullptr || !cdef->cycling_cost.has_value())
			{
				continue;
			}
			if (cdef->type == CardType::land)
			{
				if (!flooded || total_lands <= 3 || land_screwed)
				{
					continue;
				}
			}
			else
			{
				if (should_hold_creature_for_main_2(state, catalog, ai_player, *cdef, posture,
													difficulty))
				{
					continue;
				}
				if (opp_end && !desperate && !land_screwed &&
					card_colors_supported(*cdef, owned_colors) &&
					cdef->cost.total() <= next_turn_lands)
				{
					continue;
				}
			}
			const ManaCost eff_cycle_cost =
				effective_cycling_cost(state, catalog, ai_player, *cdef);
			if (difficulty != AiDifficulty::rookie && !opp_end && !reserved_cost.empty() &&
				!(ai_life <= 6 || (land_screwed && board_lands <= 1)) &&
				!can_afford_with_reservation(state, catalog, ai_player, eff_cycle_cost,
											 reserved_cost))
			{
				continue;
			}
			int score = 0;
			if (cdef->type == CardType::land)
			{
				score += 50;
			}
			else if (land_screwed)
			{
				if (cdef->cost.total() >= board_lands + 2)
					score += 35;
				if (!card_colors_supported(*cdef, owned_colors))
					score += 20;
			}
			else
			{
				if (cdef->cost.total() >= total_lands + 2)
					score += 24;
				if (!card_colors_supported(*cdef, owned_colors))
					score += 20;
				else if (desperate && cdef->type != CardType::instant &&
						 cdef->cost.total() > board_lands)
				{
					score += 20;
				}
			}
			if (score <= 0)
			{
				continue;
			}
			if (opp_end)
				score += 12;
			if (desperate)
				score += 15;
			if (score > best_score)
			{
				best_score = score;
				best_idx = static_cast<int>(i);
			}
		}
		if (best_idx < 0)
		{
			return false;
		}
		const CardDef* cdef = catalog.find(current.hand[static_cast<std::size_t>(best_idx)]);
		out_decision = {};
		out_decision.kind = AiActionKind::cycle_card;
		out_decision.hand_index = static_cast<std::size_t>(best_idx);
		out_decision.summary = "AI cycles " + (cdef != nullptr ? cdef->name : std::string("card"));
		return true;
	}

	bool card_may_benefit_from_more_mana(const MatchState& state, const CardCatalog& catalog,
										 int ai_player, const CardDef& def, const ManaPool& pool,
										 const std::vector<MultiColorLandOption>& base_lands)
	{
		if (def.has_x_cost)
		{
			auto any_use_x = [](std::span<const SpellEffect> effs) noexcept
			{
				return std::any_of(effs.begin(), effs.end(),
								   [](const SpellEffect& e) noexcept { return e.use_x; });
			};
			if (!def.modal_options.empty())
			{
				for (const ModalOption& mo : def.modal_options)
				{
					if (any_use_x(mo.effects))
					{
						return true;
					}
				}
			}
			else if (any_use_x(def.effects))
			{
				return true;
			}
		}

		CandidateCastCostOptions opts;
		opts.check_token_slots = false;
		return for_each_candidate_cast_cost(
			state, catalog, ai_player, def, def.cost, opts,
			[&](const ManaCost& total, const Target& t1, const Target& t2, bool)
			{
				const bool has_warded =
					(t1.kind == TargetKind::permanent && find_permanent(state, t1.id) != nullptr &&
					 effective_ward_cost(state, *find_permanent(state, t1.id), catalog) > 0) ||
					(t2.kind == TargetKind::permanent && find_permanent(state, t2.id) != nullptr &&
					 effective_ward_cost(state, *find_permanent(state, t2.id), catalog) > 0);
				return has_warded && !can_pay_cost_with_pool_and_lands(pool, base_lands, 0, total);
			});
	}

	struct ManaProducerChoice
	{
		std::size_t ability_index = 0;
		int amount = 0;
		std::array<int, mana_color_count> colored{};
		int colorless = 0;
		ManaColorList colors{};
	};

	struct ManaProducerSlot
	{
		int perm_id = 0;
		std::vector<ManaProducerChoice> choices;
	};

	struct PlannedProducerTap
	{
		int perm_id = 0;
		std::size_t ability_index = 0;
	};

	bool is_zero_cost_repeat_ability_capped(const MatchState& state, int ai_player, int perm_id,
											std::size_t ab_idx,
											std::span<const SpellEffect> eff_list,
											int cand_score) noexcept
	{
		int prior_acts_this_turn = 0;
		for (const MatchCommand& cmd : state.command_log)
		{
			if (cmd.kind == CommandKind::activate_ability && cmd.turn_number == state.turn_number &&
				cmd.player == ai_player && cmd.permanent_id == perm_id &&
				cmd.ability_index == ab_idx)
			{
				++prior_acts_this_turn;
			}
		}
		if (prior_acts_this_turn >= 20)
		{
			return true;
		}
		if (cand_score < 1000)
		{
			const bool scry_only =
				(eff_list.size() == 1 && eff_list.front().kind == EffectKind::scry);
			const int limit = scry_only ? 1 : 4;
			if (prior_acts_this_turn >= limit)
			{
				return true;
			}
		}
		return false;
	}

	std::vector<PlannedProducerTap>
	plan_multi_producer_for_cost(const ManaPool& initial_pool,
								 const std::vector<MultiColorLandOption>& base_lands,
								 const std::vector<ManaProducerSlot>& slots,
								 const ManaCost& target_cost, bool include_all_for_x)
	{
		std::vector<PlannedProducerTap> planned;
		if (slots.size() < 2)
		{
			return planned;
		}
		if (!include_all_for_x &&
			can_pay_cost_with_pool_and_lands(initial_pool, base_lands, 0, target_cost))
		{
			return planned;
		}

		std::array<int, mana_color_count> deficits{};
		bool any_deficit = false;
		for (std::size_t c = 0; c < mana_color_count; ++c)
		{
			deficits[c] = std::max(0, target_cost.colored[c] - initial_pool.colored[c]);
			if (deficits[c] > 0)
			{
				any_deficit = true;
			}
		}

		std::vector<bool> slot_used(slots.size(), false);
		ManaPool sim_pool = initial_pool;

		if (any_deficit)
		{
			auto is_base_land_id = [&](int id) noexcept
			{
				return std::any_of(base_lands.begin(), base_lands.end(),
								   [id](const MultiColorLandOption& l) noexcept
								   { return l.instance_id == id; });
			};
			std::vector<MultiColorLandOption> combined_opts = base_lands;
			for (std::size_t si = 0; si < slots.size(); ++si)
			{
				if (is_base_land_id(slots[si].perm_id))
				{
					continue;
				}
				ManaColorList single_colors{};
				for (const ManaProducerChoice& ch : slots[si].choices)
				{
					if (ch.amount == 1 && ch.colorless == 0 && ch.colors.size() == 1)
					{
						if (!single_colors.contains(ch.colors.front()))
						{
							single_colors.push_back(ch.colors.front());
						}
					}
				}
				if (!single_colors.empty())
				{
					combined_opts.push_back(MultiColorLandOption{
						slots[si].perm_id,
						std::vector<ManaColor>(single_colors.begin(), single_colors.end()), false});
				}
			}
			std::vector<PlannedLandTap> assigned;
			int nodes_remaining = 512;
			std::array<int, mana_color_count> rem_def = deficits;
			const std::array<int, mana_color_count> no_demand{};
			if (assign_colored_deficits_with_fallback(combined_opts, rem_def, no_demand, {},
													  assigned, nodes_remaining))
			{
				for (const PlannedLandTap& tap : assigned)
				{
					for (std::size_t si = 0; si < slots.size(); ++si)
					{
						if (slot_used[si] || slots[si].perm_id != tap.instance_id)
						{
							continue;
						}
						for (const ManaProducerChoice& ch : slots[si].choices)
						{
							if (ch.amount == 1 && ch.colorless == 0 && ch.colors.size() == 1 &&
								ch.colors.front() == tap.color)
							{
								slot_used[si] = true;
								planned.push_back(
									PlannedProducerTap{slots[si].perm_id, ch.ability_index});
								sim_pool.add(tap.color, 1);
								break;
							}
						}
						break;
					}
				}
			}
		}

		// Add remaining producers (preferring choices that fill colored deficits, then max yield).
		for (std::size_t si = 0; si < slots.size(); ++si)
		{
			if (!include_all_for_x &&
				can_pay_cost_with_pool_and_lands(sim_pool, base_lands, 0, target_cost))
			{
				break;
			}
			if (slot_used[si] || slots[si].choices.empty())
			{
				continue;
			}
			const ManaProducerChoice* best_choice = nullptr;
			int best_def_hit = -1;
			int best_yield = -1;
			for (const ManaProducerChoice& ch : slots[si].choices)
			{
				int def_hit = 0;
				for (std::size_t c = 0; c < mana_color_count; ++c)
				{
					const int rem = std::max(0, target_cost.colored[c] - sim_pool.colored[c]);
					def_hit += std::min(rem, ch.colored[c]);
				}
				if (def_hit > best_def_hit || (def_hit == best_def_hit && ch.amount > best_yield))
				{
					best_def_hit = def_hit;
					best_yield = ch.amount;
					best_choice = &ch;
				}
			}
			if (best_choice != nullptr && best_choice->amount > 0)
			{
				slot_used[si] = true;
				planned.push_back(
					PlannedProducerTap{slots[si].perm_id, best_choice->ability_index});
				for (std::size_t c = 0; c < mana_color_count; ++c)
				{
					if (best_choice->colored[c] > 0)
					{
						sim_pool.add(static_cast<ManaColor>(c), best_choice->colored[c]);
					}
				}
				if (best_choice->colorless > 0)
				{
					const std::int64_t next_cl =
						static_cast<std::int64_t>(sim_pool.colorless) + best_choice->colorless;
					sim_pool.colorless = static_cast<int>(
						std::min<std::int64_t>(next_cl, std::numeric_limits<int>::max()));
				}
			}
		}

		if (planned.size() < 2)
		{
			planned.clear();
			return planned;
		}
		if (!include_all_for_x &&
			!can_pay_cost_with_pool_and_lands(sim_pool, base_lands, 0, target_cost))
		{
			planned.clear();
		}
		return planned;
	}

	std::vector<PlannedProducerTap>
	find_multi_producer_plan_for_card(const MatchState& state, const CardCatalog& catalog,
									  int ai_player, const CardDef& def, const ManaPool& pool,
									  const std::vector<MultiColorLandOption>& base_lands,
									  const std::vector<ManaProducerSlot>& slots)
	{
		if (def.type == CardType::land || slots.size() < 2)
		{
			return {};
		}
		if (def.additional_cost.kind == AdditionalCostKind::sacrifice_creature)
		{
			if (count_friendly_creatures(state, catalog, ai_player) <
				std::max(1, def.additional_cost.count))
			{
				return {};
			}
		}
		else if (def.additional_cost.kind == AdditionalCostKind::discard_card)
		{
			const auto& hand = state.players[static_cast<std::size_t>(ai_player)].hand;
			if (hand.size() <= static_cast<std::size_t>(std::max(1, def.additional_cost.count)))
			{
				return {};
			}
		}
		if (def.type == CardType::creature && !has_slot_for_creature(state, catalog, ai_player) &&
			!sacrifice_frees_creature_slot(state, catalog, ai_player, def.additional_cost))
		{
			return {};
		}
		if ((def.type == CardType::artifact ||
			 (def.type == CardType::enchantment && !def.is_aura)) &&
			!has_slot_for_support(state, catalog, ai_player))
		{
			return {};
		}

		std::vector<PlannedProducerTap> best_plan;
		CandidateCastCostOptions opts;
		opts.check_token_slots = true;
		opts.use_min_x = true;
		opts.skip_empty_effect_list = true;
		for_each_candidate_cast_cost(
			state, catalog, ai_player, def, def.cost, opts,
			[&](const ManaCost& total, const Target&, const Target&, bool uses_x)
			{
				auto p = plan_multi_producer_for_cost(pool, base_lands, slots, total, uses_x);
				if (!p.empty())
				{
					best_plan = std::move(p);
					return true;
				}
				return false;
			});
		return best_plan;
	}

	bool unlocked_hand_spell_passes_gates(const MatchState& post_ab_state,
										  const CardCatalog& catalog, int ai_player,
										  std::size_t hand_index, const CardDef& hdef,
										  AiDifficulty difficulty, const BoardPosture& post_posture,
										  int post_base_score, const ManaCost& reserved_cost,
										  bool allow_instant_sim, MatchState& scratch,
										  int& out_sims_used, int remaining_budget,
										  std::size_t start_mode, std::size_t& out_next_mode,
										  bool& out_budget_hit, const AiProfile* profile = nullptr)
	{
		out_sims_used = 0;
		out_next_mode = 0;
		out_budget_hit = false;
		const int opp = 1 - ai_player;
		const int opp_life = post_ab_state.players[static_cast<std::size_t>(opp)].life;
		if (should_hold_creature_for_main_2(post_ab_state, catalog, ai_player, hdef, post_posture,
											difficulty, profile))
		{
			return false;
		}
		if (difficulty == AiDifficulty::master && post_ab_state.active_player == ai_player &&
			post_ab_state.phase == Phase::main_1 &&
			is_nonlethal_single_burn_instant(hdef, opp_life))
		{
			return false;
		}
		auto check_mode = [&](int mode_idx, std::span<const SpellEffect> eff_list)
		{
			int mode_sims = 0;
			bool mode_is_instant = false;
			CastOptions opts;
			int score = -1;
			const bool ok = evaluate_card_mode(
				post_ab_state, catalog, ai_player, hdef, hand_index, false, mode_idx, eff_list,
				difficulty, post_base_score, post_posture, reserved_cost, allow_instant_sim,
				scratch, mode_sims, mode_is_instant, opts, score, profile);
			out_sims_used += mode_sims;
			return ok;
		};
		if (!hdef.modal_options.empty())
		{
			for (std::size_t m = start_mode; m < hdef.modal_options.size(); ++m)
			{
				const ModalOption& mo = hdef.modal_options[m];
				if (check_mode(static_cast<int>(m), mo.effects))
				{
					return true;
				}
				if (out_sims_used >= remaining_budget && m + 1 < hdef.modal_options.size())
				{
					out_next_mode = m + 1;
					out_budget_hit = true;
					return false;
				}
			}
			return false;
		}
		return check_mode(-1, hdef.effects);
	}

	std::vector<BlockAssignment> choose_optimal_blocker_order(const MatchState& state,
															  const CardCatalog& catalog)
	{
		std::vector<BlockAssignment> result = state.combat.blocks;
		const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
		CombatPreviewScratch combat_scratch;
		std::vector<CombatOutcomePreview> previews;
		previews.reserve(1);

		auto order_key = [&](int bid, bool atk_deathtouch)
		{
			struct OrderKey
			{
				int indestructible = 0;
				int remaining_toughness = 0;
				int neg_threat = 0;
				int neg_power = 0;
				int instance_id = 0;
			};
			const SnapshotEntry* blk = snap.find(bid);
			if (blk == nullptr)
			{
				return OrderKey{1, 0, 0, 0, bid};
			}
			const bool ind =
				blk->keywords.has(Keyword::indestructible) || blk->perm->shield_counters > 0;
			const int rem_t =
				lethal_damage_needed(atk_deathtouch, blk->toughness, blk->perm->damage,
									 blk->perm->dealt_deathtouch_damage);
			int threat = creature_value(*blk);
			return OrderKey{ind ? 1 : 0, rem_t, -threat, -blk->power, bid};
		};

		auto eval_order = [&](int atk_id, const SnapshotEntry* atk_entry,
							  const std::vector<int>& ordered_ids) -> int
		{
			std::array<int, 1> single_atk{atk_id};
			std::vector<BlockAssignment> trial_blocks;
			trial_blocks.reserve(ordered_ids.size());
			for (const int bid : ordered_ids)
			{
				trial_blocks.push_back(BlockAssignment{bid, atk_id});
			}
			preview_combat_outcomes_with_snapshot(state, snap, catalog, single_atk, trial_blocks,
												  previews, combat_scratch);
			if (previews.empty())
			{
				return -1000000;
			}
			const CombatOutcomePreview& p = previews.front();
			int dead_blk_val = 0;
			for (const int dead_id : p.dead_blocker_ids)
			{
				if (const SnapshotEntry* be = snap.find(dead_id))
				{
					dead_blk_val += creature_value(*be);
				}
			}
			const int atk_loss =
				(p.attacker_dies && atk_entry != nullptr) ? creature_value(*atk_entry) : 0;
			return dead_blk_val - atk_loss + p.trample_damage_to_player * 6 +
				   p.attacker_lifelink_gain * 4 - p.blocker_lifelink_gain * 4;
		};

		for (const int atk_id : state.combat.unordered_attackers)
		{
			std::vector<std::size_t> slots;
			for (std::size_t i = 0; i < result.size(); ++i)
			{
				if (result[i].attacker_id == atk_id)
				{
					slots.push_back(i);
				}
			}
			if (slots.size() < 2)
			{
				continue;
			}
			const SnapshotEntry* atk = snap.find(atk_id);
			const bool atk_deathtouch = (atk != nullptr && atk->keywords.has(Keyword::deathtouch));
			std::vector<int> best_order;
			best_order.reserve(slots.size());
			for (const std::size_t slot : slots)
			{
				best_order.push_back(result[slot].blocker_id);
			}
			compact_stable_sort(best_order.begin(), best_order.end(),
								[&](int a, int b)
								{
									const auto ka = order_key(a, atk_deathtouch);
									const auto kb = order_key(b, atk_deathtouch);
									if (ka.indestructible != kb.indestructible)
										return ka.indestructible < kb.indestructible;
									if (ka.remaining_toughness != kb.remaining_toughness)
										return ka.remaining_toughness < kb.remaining_toughness;
									if (ka.neg_threat != kb.neg_threat)
										return ka.neg_threat < kb.neg_threat;
									if (ka.neg_power != kb.neg_power)
										return ka.neg_power < kb.neg_power;
									return ka.instance_id < kb.instance_id;
								});

			int best_score = eval_order(atk_id, atk, best_order);
			if (slots.size() <= 3)
			{
				std::vector<int> perm = best_order;
				compact_sort(perm.begin(), perm.end());
				do
				{
					const int s = eval_order(atk_id, atk, perm);
					if (s > best_score)
					{
						best_score = s;
						best_order = perm;
					}
				} while (std::next_permutation(perm.begin(), perm.end()));
			}
			else
			{
				for (std::size_t i = 0; i < best_order.size(); ++i)
				{
					for (std::size_t j = i + 1; j < best_order.size(); ++j)
					{
						std::swap(best_order[i], best_order[j]);
						const int s = eval_order(atk_id, atk, best_order);
						if (s > best_score)
						{
							best_score = s;
						}
						else
						{
							std::swap(best_order[i], best_order[j]);
						}
					}
				}
			}

			for (std::size_t i = 0; i < slots.size(); ++i)
			{
				result[slots[i]].blocker_id = best_order[i];
			}
		}
		return result;
	}
} // namespace

namespace internal
{
	void collect_base_lands(const MatchState& state, const CardCatalog& catalog, int ai_player,
							std::vector<MultiColorLandOption>& out_lands)
	{
		out_lands.clear();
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
				out_lands.push_back(MultiColorLandOption{
					lp.instance_id, std::vector<ManaColor>(cols.begin(), cols.end()), false});
			}
		}
	}

	bool can_afford_with_reservation(const MatchState& state, const CardCatalog& catalog,
									 int ai_player, const ManaCost& action_cost,
									 const ManaCost& reserved_cost)
	{
		if (reserved_cost.empty())
		{
			return true;
		}
		const ManaCost combined = add_mana_costs(action_cost, reserved_cost);
		return plan_auto_tap_detailed(state, catalog, ai_player, combined).has_value();
	}

	void advance_sim_after_action(MatchState& sim_scratch, const CardCatalog& catalog,
								  int ai_player, int max_steps)
	{
		int steps = 0;
		while (!match_over(sim_scratch) && steps < max_steps)
		{
			if (needs_scry_choice(sim_scratch))
			{
				const PendingScry* scry = sim_scratch.pending_scry();
				if (scry == nullptr || scry->cards.empty())
				{
					break;
				}
				const int scry_player = scry->player;
				if (scry_player < 0 || scry_player > 1)
				{
					break;
				}
				const bool put_bottom =
					(scry_player == ai_player)
						? choose_scry_put_on_bottom(sim_scratch, catalog, scry_player,
													scry->cards.front())
						: false;
				if (!resolve_scry_choice(sim_scratch, catalog, scry_player, put_bottom))
				{
					break;
				}
				++steps;
				continue;
			}
			if (needs_forced_discard(sim_scratch))
			{
				const PendingDiscard* discard = sim_scratch.pending_discard();
				if (discard == nullptr)
				{
					break;
				}
				const int dp = discard->player;
				if (sim_scratch.players[static_cast<std::size_t>(dp)].hand.empty())
				{
					break;
				}
				const std::size_t idx = choose_discard_or_bottom_index(sim_scratch, catalog, dp, 4);
				if (!resolve_forced_discard(sim_scratch, catalog, dp, idx))
				{
					break;
				}
				++steps;
				continue;
			}
			if (needs_forced_sacrifice(sim_scratch, catalog))
			{
				const PendingSacrifice* sacrifice = sim_scratch.pending_sacrifice();
				if (sacrifice == nullptr)
				{
					break;
				}
				const int sp = sacrifice->player;
				const BattlefieldSnapshot snap = BattlefieldSnapshot::build(sim_scratch, catalog);
				int best_id = -1;
				int lowest_val = 1000000;
				for (const SnapshotEntry& entry : snap.entries())
				{
					if (entry.perm->controller != sp || !entry.is_creature)
						continue;
					const int val = creature_value(entry);
					if (best_id < 0 || val < lowest_val ||
						(val == lowest_val && entry.perm->instance_id < best_id))
					{
						lowest_val = val;
						best_id = entry.perm->instance_id;
					}
				}
				if (best_id <= 0 || !resolve_forced_sacrifice(sim_scratch, catalog, sp, best_id))
				{
					break;
				}
				++steps;
				continue;
			}
			if (needs_land_fetch(sim_scratch))
			{
				const PendingLandFetch* fetch = sim_scratch.pending_land_fetch();
				if (fetch == nullptr || fetch->available_colors.empty())
				{
					break;
				}
				const int fp = fetch->player;
				if (fp < 0 || fp > 1)
				{
					break;
				}
				const ManaColor mc =
					(fp == ai_player)
						? choose_land_fetch_color(sim_scratch, catalog, fp, fetch->available_colors)
						: fetch->available_colors.front();
				if (!resolve_land_fetch(sim_scratch, catalog, fp, mc))
				{
					break;
				}
				++steps;
				continue;
			}
			if (needs_trigger_target(sim_scratch))
			{
				if (sim_scratch.pending_triggers.empty())
				{
					break;
				}
				const PendingTrigger& trig = sim_scratch.pending_triggers.front();
				const int tp = trig.controller;
				if (tp < 0 || tp > 1)
				{
					break;
				}
				const Target tgt = choose_best_trigger_target(sim_scratch, catalog, tp, trig);
				if (!choose_trigger_target(sim_scratch, catalog, tp, tgt))
				{
					break;
				}
				++steps;
				continue;
			}
			if (!sim_scratch.stack.empty())
			{
				if (!pass_priority(sim_scratch, catalog, sim_scratch.priority_player))
				{
					break;
				}
				++steps;
				continue;
			}
			break;
		}
	}

	bool card_affordable_with_mana_pool(const MatchState& state, const CardCatalog& catalog,
										int ai_player, const CardDef& def, const ManaPool& pool,
										const std::vector<MultiColorLandOption>& base_lands,
										int excluded_land_id)
	{
		if (def.type == CardType::land)
		{
			return false;
		}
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

		if (def.type == CardType::creature && !has_slot_for_creature(state, catalog, ai_player) &&
			!sacrifice_frees_creature_slot(state, catalog, ai_player, def.additional_cost))
		{
			return false;
		}
		if ((def.type == CardType::artifact ||
			 (def.type == CardType::enchantment && !def.is_aura)) &&
			!has_slot_for_support(state, catalog, ai_player))
		{
			return false;
		}

		CandidateCastCostOptions opts;
		opts.check_token_slots = true;
		opts.use_min_x = true;
		opts.skip_empty_effect_list = true;
		opts.non_spell_min_x = true;
		return for_each_candidate_cast_cost(
			state, catalog, ai_player, def, def.cost, opts,
			[&](const ManaCost& total, const Target&, const Target&, bool)
			{
				return can_pay_cost_with_pool_and_lands(pool, base_lands, excluded_land_id, total);
			});
	}
} // namespace internal

void begin_ai_think(AiThinkJob& job, const MatchState& state, int ai_player,
					AiDifficulty difficulty, const AiProfile* profile) noexcept
{
	job.reset();
	job.active = true;
	job.ai_player = ai_player;
	job.difficulty = difficulty;
	job.profile = resolve_ai_profile(difficulty, profile);
	job.stage = AiThinkStage::init;
	job.turn_number = state.turn_number;
	job.phase = state.phase;
	job.active_player = state.active_player;
	job.priority_player = state.priority_player;
	job.command_seq = state.next_command_seq;
	job.stack_size = state.stack.size();
	job.state_fingerprint = compute_ai_state_fingerprint(state, ai_player);
}

bool step_ai_think(AiThinkJob& job, const MatchState& state, const CardCatalog& catalog,
				   int max_sims_per_tick, const AiProfile* profile)
{
	if (is_ai_think_job_stale(job, state, job.ai_player, job.difficulty, profile))
	{
		begin_ai_think(job, state, job.ai_player, job.difficulty, profile);
	}
	if (job.ready)
	{
		return true;
	}
	const int budget = std::max(1, max_sims_per_tick);
	int sims_this_tick = 0;
	const int ai_player = job.ai_player;
	const AiDifficulty difficulty = job.difficulty;
	const AiProfile& active_profile = job.profile;
	const int instant_sim_cap = active_profile.max_instant_lookahead_sims;

	auto finish_with = [&](AiDecision d) noexcept
	{
		job.best_decision = std::move(d);
		job.has_best_decision = true;
		job.stage = AiThinkStage::done;
		job.ready = true;
		return true;
	};

	if (job.stage == AiThinkStage::init)
	{
		if (match_over(state) || ai_player < 0 || ai_player > 1)
		{
			AiDecision d;
			d.summary = "AI waits";
			return finish_with(std::move(d));
		}

		const PlayerState& current = state.players[static_cast<std::size_t>(ai_player)];

		if (state.config.goldfish_mode && ai_player == 1)
		{
			AiDecision d;
			if (state.phase == Phase::mulligan)
			{
				if (!current.mulligan_kept)
				{
					d.kind = AiActionKind::keep;
					d.summary = "Goldfish keeps hand";
				}
				else if (current.bottom_cards_needed > 0 && !current.hand.empty())
				{
					d.kind = AiActionKind::bottom_card;
					d.hand_index = 0;
					d.summary = "Goldfish bottoms a card";
				}
				else
				{
					d.summary = "Goldfish waits";
				}
				return finish_with(std::move(d));
			}
			if (needs_scry_choice(state))
			{
				if (const PendingScry* scry = state.pending_scry();
					scry != nullptr && scry->player == ai_player)
				{
					d.kind = AiActionKind::scry_choice;
					d.scry_put_on_bottom = false;
					d.summary = "Goldfish keeps top card";
				}
				return finish_with(std::move(d));
			}
			if (needs_forced_discard(state))
			{
				if (const PendingDiscard* discard = state.pending_discard();
					discard != nullptr && discard->player == ai_player && !current.hand.empty())
				{
					d.kind = AiActionKind::forced_discard;
					d.hand_index = 0;
					d.summary = "Goldfish discards a card";
				}
				return finish_with(std::move(d));
			}
			if (needs_forced_sacrifice(state, catalog))
			{
				if (const PendingSacrifice* sacrifice = state.pending_sacrifice();
					sacrifice != nullptr && sacrifice->player == ai_player)
				{
					for (const Permanent& perm : state.battlefield)
					{
						if (perm.controller != ai_player)
							continue;
						const CardDef* pdef = catalog.find(perm.card_id);
						if (pdef != nullptr && pdef->type == CardType::creature)
						{
							d.kind = AiActionKind::forced_sacrifice;
							d.perm_id = perm.instance_id;
							d.summary = "Goldfish sacrifices a creature";
							break;
						}
					}
				}
				return finish_with(std::move(d));
			}
			if (needs_land_fetch(state))
			{
				if (const PendingLandFetch* fetch = state.pending_land_fetch();
					fetch != nullptr && fetch->player == ai_player &&
					!fetch->available_colors.empty())
				{
					d.kind = AiActionKind::land_fetch;
					d.land_fetch_color = fetch->available_colors.front();
					d.summary = "Goldfish fetches a land";
				}
				return finish_with(std::move(d));
			}
			if (needs_trigger_target(state))
			{
				const PendingTrigger& trig = state.pending_triggers.front();
				if (trig.controller == ai_player)
				{
					const auto legal = legal_targets_for_pending_trigger(state, catalog, trig);
					if (!legal.empty())
					{
						d.kind = AiActionKind::choose_trigger_target;
						d.target = legal.front();
						d.summary = "Goldfish picks trigger target";
					}
				}
				return finish_with(std::move(d));
			}
			if (needs_attacker_declaration(state) && state.active_player == ai_player)
			{
				d.kind = AiActionKind::declare_attackers;
				d.summary = "Goldfish declares no attackers";
				return finish_with(std::move(d));
			}
			if (needs_blocker_declaration(state) && (1 - state.active_player) == ai_player)
			{
				d.kind = AiActionKind::declare_blockers;
				d.summary = "Goldfish declares no blockers";
				return finish_with(std::move(d));
			}
			if (needs_blocker_order(state) && state.active_player == ai_player)
			{
				d.kind = AiActionKind::order_blockers;
				d.blocks = state.combat.blocks;
				d.summary = "Goldfish keeps blocker order";
				return finish_with(std::move(d));
			}
			if (needs_cleanup_discard(state) && state.active_player == ai_player &&
				!current.hand.empty())
			{
				d.kind = AiActionKind::discard_card;
				d.hand_index = 0;
				d.summary = "Goldfish discards a card";
				return finish_with(std::move(d));
			}
			d.kind = AiActionKind::pass;
			d.summary = "Goldfish passes";
			return finish_with(std::move(d));
		}

		if (state.phase == Phase::mulligan)
		{
			AiDecision d;
			if (!current.mulligan_kept)
			{
				const bool keep = !can_mulligan(state, ai_player) ||
								  should_keep_mulligan_hand(state, catalog, ai_player, difficulty,
															&active_profile);
				d.kind = keep ? AiActionKind::keep : AiActionKind::mulligan;
				d.tell_kind = keep ? AiTellKind::mulligan_keep : AiTellKind::mulligan_aggro;
				d.summary = keep ? "AI keeps hand" : "AI mulligans";
				return finish_with(std::move(d));
			}
			if (current.bottom_cards_needed > 0)
			{
				d.kind = AiActionKind::bottom_card;
				d.hand_index = choose_discard_or_bottom_index(state, catalog, ai_player, 3);
				d.summary = "AI bottoms a card";
				return finish_with(std::move(d));
			}
			d.summary = "AI waits";
			return finish_with(std::move(d));
		}

		if (needs_scry_choice(state))
		{
			AiDecision d;
			const PendingScry* scry = state.pending_scry();
			if (scry != nullptr && scry->player == ai_player)
			{
				d.kind = AiActionKind::scry_choice;
				d.scry_put_on_bottom =
					choose_scry_put_on_bottom(state, catalog, ai_player, scry->cards.front());
				d.summary = d.scry_put_on_bottom ? "AI scries to bottom" : "AI keeps card on top";
			}
			else
			{
				d.summary = "AI waits";
			}
			return finish_with(std::move(d));
		}

		if (needs_forced_discard(state))
		{
			AiDecision d;
			const PendingDiscard* discard = state.pending_discard();
			if (discard != nullptr && discard->player == ai_player)
			{
				d.kind = AiActionKind::forced_discard;
				d.hand_index = choose_discard_or_bottom_index(state, catalog, ai_player, 4);
				d.summary = "AI discards a card";
			}
			else
			{
				d.summary = "AI waits";
			}
			return finish_with(std::move(d));
		}

		if (needs_forced_sacrifice(state, catalog))
		{
			AiDecision d;
			const PendingSacrifice* sacrifice = state.pending_sacrifice();
			if (sacrifice != nullptr && sacrifice->player == ai_player)
			{
				const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
				int best_id = -1;
				int lowest_val = 1000000;
				for (const SnapshotEntry& entry : snap.entries())
				{
					if (entry.perm->controller != ai_player || !entry.is_creature)
						continue;
					const int val = creature_value(entry);
					if (best_id < 0 || val < lowest_val ||
						(val == lowest_val && entry.perm->instance_id < best_id))
					{
						lowest_val = val;
						best_id = entry.perm->instance_id;
					}
				}
				if (best_id > 0)
				{
					d.kind = AiActionKind::forced_sacrifice;
					d.perm_id = best_id;
					d.summary = "AI sacrifices a creature";
					return finish_with(std::move(d));
				}
			}
			d.summary = "AI waits";
			return finish_with(std::move(d));
		}

		if (needs_land_fetch(state))
		{
			AiDecision d;
			const PendingLandFetch* fetch = state.pending_land_fetch();
			if (fetch != nullptr && fetch->player == ai_player)
			{
				d.kind = AiActionKind::land_fetch;
				d.land_fetch_color =
					choose_land_fetch_color(state, catalog, ai_player, fetch->available_colors);
				d.summary = "AI fetches basic land";
			}
			else
			{
				d.summary = "AI waits";
			}
			return finish_with(std::move(d));
		}

		if (needs_trigger_target(state))
		{
			AiDecision d;
			const PendingTrigger& trig = state.pending_triggers.front();
			if (trig.controller == ai_player)
			{
				d.kind = AiActionKind::choose_trigger_target;
				d.target = choose_best_trigger_target(state, catalog, ai_player, trig);
				d.summary = "AI picks trigger target";
			}
			else
			{
				d.summary = "AI waits";
			}
			return finish_with(std::move(d));
		}

		if (needs_attacker_declaration(state) && state.active_player == ai_player)
		{
			AiDecision d;
			d.kind = AiActionKind::declare_attackers;
			std::vector<AttackerTarget> ally_targets;
			d.attackers = choose_attackers_with_ally_targets(
				state, catalog, ai_player, ally_targets, &active_profile, &d.tell_kind);
			d.blocks.reserve(ally_targets.size());
			for (const AttackerTarget& at : ally_targets)
			{
				d.blocks.push_back(BlockAssignment{at.ally_perm_id, at.attacker_id});
			}
			d.summary = d.attackers.empty()
							? "AI declares no attackers"
							: "AI attacks with " + std::to_string(d.attackers.size());
			return finish_with(std::move(d));
		}

		if (needs_blocker_declaration(state) && (1 - state.active_player) == ai_player)
		{
			AiDecision d;
			d.kind = AiActionKind::declare_blockers;
			d.blocks = choose_blockers(state, catalog, ai_player, &active_profile, &d.tell_kind);
			d.summary = d.blocks.empty()
							? "AI declares no blockers"
							: "AI assigns " + std::to_string(d.blocks.size()) + " block(s)";
			return finish_with(std::move(d));
		}

		if (needs_blocker_order(state))
		{
			AiDecision d;
			if (state.active_player == ai_player)
			{
				d.kind = AiActionKind::order_blockers;
				d.blocks = choose_optimal_blocker_order(state, catalog);
				d.summary = "AI orders blockers";
			}
			else
			{
				d.summary = "AI waits";
			}
			return finish_with(std::move(d));
		}

		if (needs_cleanup_discard(state) && state.active_player == ai_player)
		{
			AiDecision d;
			d.kind = AiActionKind::discard_card;
			d.hand_index = choose_discard_or_bottom_index(state, catalog, ai_player, 4);
			d.summary = "AI discards a card";
			return finish_with(std::move(d));
		}

		if (state.priority_player != ai_player)
		{
			AiDecision d;
			d.summary = "AI waits";
			return finish_with(std::move(d));
		}

		const AiDecision land_play = choose_land_play(state, catalog, ai_player);
		if (land_play.kind == AiActionKind::play_land)
		{
			return finish_with(land_play);
		}

		const BoardPosture posture = compute_board_posture(state, catalog, ai_player);
		job.my_creatures = posture.my_creatures;
		job.opp_creatures = posture.opp_creatures;
		job.my_power = posture.my_power;
		job.opp_power = posture.opp_power;
		job.my_clock = posture.my_clock;
		job.opp_clock = posture.opp_clock;
		job.opp_untapped_lands = posture.opp_untapped_lands;
		job.posture_ahead = posture.ahead;
		job.posture_behind = posture.behind;
		job.posture_sweeper_risk = posture.sweeper_risk;
		job.combat_non_trivial = posture.combat_non_trivial;

		const ReservedManaPlan res = compute_reserved_mana_plan(
			state, catalog, ai_player, difficulty, posture, &active_profile);
		job.has_reserved_mana = res.has_primary;
		if (res.has_primary)
		{
			job.reserved_hand_index = res.primary_hand_index;
			job.reserved_mana = res.primary_cost;
			job.secondary_reserved_mana = res.secondary_cost;
		}
		else
		{
			job.reserved_hand_index.reset();
			job.reserved_mana = {};
			job.secondary_reserved_mana = {};
		}

		job.sim_scratch.record_log = false;
		job.sim_scratch.record_commands = false;
		job.sim_scratch.record_events = false;
		if (!active_profile.use_lookahead)
		{
			job.base_board_score = 0;
		}
		else if (!state.stack.empty())
		{
			redact_match_for_player(state, ai_player, job.sim_scratch,
									ai_redaction_seed(state, ai_player), &catalog);
			advance_sim_after_action(job.sim_scratch, catalog, ai_player, sorcery_lookahead_steps);
			job.base_board_score =
				evaluate_board(job.sim_scratch, catalog, ai_player, &active_profile);
			++sims_this_tick;
			++job.sims_executed;
		}
		else
		{
			job.base_board_score = evaluate_board(state, catalog, ai_player, &active_profile);
		}
		job.stage = AiThinkStage::hand_spells;
		job.cursor = 0;
		job.sub_cursor = 0;
		job.aux_cursor = 0;
		job.mode_cursor = 0;
		if (sims_this_tick >= budget)
		{
			return false;
		}
	}

	const BoardPosture posture{
		job.my_creatures,		job.opp_creatures,
		job.my_power,			job.opp_power,
		job.my_clock,			job.opp_clock,
		job.opp_untapped_lands, job.posture_ahead,
		job.posture_behind,		job.posture_sweeper_risk,
		job.combat_non_trivial,
	};
	const PlayerState& current = state.players[static_cast<std::size_t>(ai_player)];
	const int opp = 1 - ai_player;
	const int opp_life = state.players[static_cast<std::size_t>(opp)].life;

	if (job.stage == AiThinkStage::hand_spells)
	{
		while (job.cursor < current.hand.size())
		{
			const std::size_t hi = job.cursor;
			const CardDef* base_def = catalog.find(current.hand[hi]);
			if (base_def == nullptr)
			{
				++job.cursor;
				job.sub_cursor = 0;
				job.aux_cursor = 0;
				continue;
			}
			const bool can_cast_front =
				can_cast_card(state, catalog, ai_player, hi) ||
				has_v5_alt_cast_potential(state, catalog, ai_player, *base_def, false);
			const bool has_spell_back_face =
				base_def->back_face.has_value() &&
				(base_def->multi_face_kind == MultiFaceKind::adventure ||
				 base_def->multi_face_kind == MultiFaceKind::modal_dfc) &&
				base_def->back_face->type != CardType::land;
			const bool can_cast_back =
				has_spell_back_face &&
				has_v5_alt_cast_potential(state, catalog, ai_player, *base_def, true);
			if (!can_cast_front && !can_cast_back)
			{
				++job.cursor;
				job.sub_cursor = 0;
				job.aux_cursor = 0;
				continue;
			}

			// aux_cursor: 0 = front unkicked, 1 = front kicked, 2 = back face unkicked
			while (job.aux_cursor <= 2)
			{
				const std::size_t variant = job.aux_cursor;
				const bool is_kicked = (variant == 1);
				const bool is_back = (variant == 2);
				if ((variant == 0 && !can_cast_front) ||
					(variant == 1 && (!can_cast_front || !base_def->kicker_cost.has_value())) ||
					(variant == 2 && !can_cast_back))
				{
					++job.aux_cursor;
					job.sub_cursor = 0;
					continue;
				}
				std::optional<CardDef> back_buf;
				const CardDef* def = base_def;
				if (is_back)
				{
					back_buf.emplace(make_face_card_def(*base_def, *base_def->back_face));
					def = &*back_buf;
				}
				if (should_hold_creature_for_main_2(state, catalog, ai_player, *def, posture,
													difficulty, &active_profile))
				{
					++job.aux_cursor;
					job.sub_cursor = 0;
					continue;
				}
				// On master difficulty, hold non-lethal instant burn back during own Main 1.
				if (difficulty == AiDifficulty::master && state.active_player == ai_player &&
					state.phase == Phase::main_1 &&
					is_nonlethal_single_burn_instant(*def, opp_life))
				{
					++job.aux_cursor;
					job.sub_cursor = 0;
					continue;
				}

				const ManaCost reserved = reserved_mana_for_hand(job, hi);
				if (!def->modal_options.empty())
				{
					while (job.sub_cursor < def->modal_options.size())
					{
						if (sims_this_tick >= budget)
						{
							return false;
						}
						const std::size_t m = job.sub_cursor++;
						const ModalOption& mo = def->modal_options[m];
						const auto& eff_list = mo.effects;
						int sims_used = 0;
						bool is_instant_sim = false;
						CastOptions m_opts;
						int m_score = -1;
						++job.candidate_count;
						if (evaluate_card_mode(
								state, catalog, ai_player, *def, hi, false, static_cast<int>(m),
								eff_list, difficulty, job.base_board_score, posture, reserved,
								job.instant_sims_executed < instant_sim_cap, job.sim_scratch,
								sims_used, is_instant_sim, m_opts, m_score, &active_profile,
								base_def, is_kicked, is_back, false, false))
						{
							AiDecision cand_dec;
							cand_dec.kind = AiActionKind::cast_spell;
							cand_dec.hand_index = hi;
							cand_dec.perm_id = is_back ? 1 : 0;
							cand_dec.scry_put_on_bottom = is_kicked;
							cand_dec.target = m_opts.target;
							cand_dec.secondary_target = m_opts.secondary_target;
							cand_dec.chosen_x = m_opts.chosen_x;
							cand_dec.chosen_mode = m_opts.chosen_mode;
							cand_dec.additional_cost_perm_id = m_opts.additional_cost_perm_id;
							cand_dec.additional_cost_hand_index = m_opts.additional_cost_hand_index;
							cand_dec.tell_kind = (def->cost.total() + m_opts.chosen_x >= 5)
													 ? AiTellKind::big_spell
													 : AiTellKind::none;
							cand_dec.summary =
								"AI casts " + def->name + (is_kicked ? " (kicked)" : "");
							record_beam_candidate(job, cand_dec, m_score);
							if (m_score > job.best_score)
							{
								job.best_score = m_score;
								job.has_best_decision = true;
								job.best_decision = std::move(cand_dec);
							}
						}
						if (sims_used > 0)
						{
							sims_this_tick += sims_used;
							job.sims_executed += sims_used;
							if (is_instant_sim)
							{
								++job.instant_sims_executed;
							}
							if (sims_this_tick >= budget)
							{
								if (job.sub_cursor >= def->modal_options.size())
								{
									++job.aux_cursor;
									job.sub_cursor = 0;
									if (job.aux_cursor > 2)
									{
										++job.cursor;
										job.aux_cursor = 0;
									}
								}
								return false;
							}
						}
					}
					++job.aux_cursor;
					job.sub_cursor = 0;
				}
				else
				{
					if (sims_this_tick >= budget)
					{
						return false;
					}
					const auto& eff_list = def->effects;
					int sims_used = 0;
					bool is_instant_sim = false;
					CastOptions c_opts;
					int c_score = -1;
					++job.candidate_count;
					if (evaluate_card_mode(state, catalog, ai_player, *def, hi, false, -1, eff_list,
										   difficulty, job.base_board_score, posture, reserved,
										   job.instant_sims_executed < instant_sim_cap,
										   job.sim_scratch, sims_used, is_instant_sim, c_opts,
										   c_score, &active_profile, base_def, is_kicked, is_back,
										   false, false))
					{
						AiDecision cand_dec;
						cand_dec.kind = AiActionKind::cast_spell;
						cand_dec.hand_index = hi;
						cand_dec.perm_id = is_back ? 1 : 0;
						cand_dec.scry_put_on_bottom = is_kicked;
						cand_dec.target = c_opts.target;
						cand_dec.secondary_target = c_opts.secondary_target;
						cand_dec.chosen_x = c_opts.chosen_x;
						cand_dec.chosen_mode = c_opts.chosen_mode;
						cand_dec.additional_cost_perm_id = c_opts.additional_cost_perm_id;
						cand_dec.additional_cost_hand_index = c_opts.additional_cost_hand_index;
						cand_dec.tell_kind = (def->cost.total() + c_opts.chosen_x >= 5)
												 ? AiTellKind::big_spell
												 : AiTellKind::none;
						cand_dec.summary = "AI casts " + def->name + (is_kicked ? " (kicked)" : "");
						record_beam_candidate(job, cand_dec, c_score);
						if (c_score > job.best_score)
						{
							job.best_score = c_score;
							job.has_best_decision = true;
							job.best_decision = std::move(cand_dec);
						}
					}
					++job.aux_cursor;
					job.sub_cursor = 0;
					if (sims_used > 0)
					{
						sims_this_tick += sims_used;
						job.sims_executed += sims_used;
						if (is_instant_sim)
						{
							++job.instant_sims_executed;
						}
						if (sims_this_tick >= budget)
						{
							if (job.aux_cursor > 2)
							{
								++job.cursor;
								job.aux_cursor = 0;
							}
							return false;
						}
					}
				}
			}
			++job.cursor;
			job.sub_cursor = 0;
			job.aux_cursor = 0;
		}
		job.stage = AiThinkStage::graveyard_flashback;
		job.cursor = 0;
		job.sub_cursor = 0;
		job.aux_cursor = 0;
	}

	if (job.stage == AiThinkStage::graveyard_flashback)
	{
		const std::size_t gy_count = current.graveyard.size();
		const std::size_t adv_count = current.adventure_exile.size();
		while (job.cursor < gy_count + adv_count)
		{
			const bool is_adv_slot = (job.cursor >= gy_count);
			const std::size_t zone_idx = is_adv_slot ? (job.cursor - gy_count) : job.cursor;
			const CardDef* base_def = catalog.find(is_adv_slot ? current.adventure_exile[zone_idx]
															   : current.graveyard[zone_idx]);
			if (base_def == nullptr)
			{
				++job.cursor;
				job.sub_cursor = 0;
				job.aux_cursor = 0;
				continue;
			}
			const bool can_fb =
				!is_adv_slot && can_cast_flashback(state, catalog, ai_player, zone_idx);
			const bool can_esc =
				!is_adv_slot && can_cast_escape(state, catalog, ai_player, zone_idx);
			const bool can_adv =
				is_adv_slot && can_cast_adventure_exile(state, catalog, ai_player, zone_idx);
			if (!can_fb && !can_esc && !can_adv)
			{
				++job.cursor;
				job.sub_cursor = 0;
				job.aux_cursor = 0;
				continue;
			}
			// aux_cursor: 0 = flashback / adventure_exile, 1 = escape
			while (job.aux_cursor <= (is_adv_slot ? 0u : 1u))
			{
				const bool is_escape = (!is_adv_slot && job.aux_cursor == 1);
				const bool is_fb = (!is_adv_slot && job.aux_cursor == 0);
				if ((is_fb && !can_fb) || (is_escape && !can_esc) || (is_adv_slot && !can_adv))
				{
					++job.aux_cursor;
					job.sub_cursor = 0;
					continue;
				}
				if (difficulty == AiDifficulty::master && state.active_player == ai_player &&
					state.phase == Phase::main_1 &&
					is_nonlethal_single_burn_instant(*base_def, opp_life))
				{
					++job.aux_cursor;
					job.sub_cursor = 0;
					continue;
				}
				const ManaCost reserved = job.has_reserved_mana ? job.reserved_mana : ManaCost{};
				if (!base_def->modal_options.empty())
				{
					while (job.sub_cursor < base_def->modal_options.size())
					{
						if (sims_this_tick >= budget)
						{
							return false;
						}
						const std::size_t m = job.sub_cursor++;
						const ModalOption& mo = base_def->modal_options[m];
						const auto& eff_list = mo.effects;
						int sims_used = 0;
						bool is_instant_sim = false;
						CastOptions m_opts;
						int m_score = -1;
						++job.candidate_count;
						if (evaluate_card_mode(
								state, catalog, ai_player, *base_def, zone_idx, is_fb,
								static_cast<int>(m), eff_list, difficulty, job.base_board_score,
								posture, reserved, job.instant_sims_executed < instant_sim_cap,
								job.sim_scratch, sims_used, is_instant_sim, m_opts, m_score,
								&active_profile, base_def, false, false, is_escape, is_adv_slot))
						{
							AiDecision cand_dec;
							if (is_adv_slot)
							{
								cand_dec.kind = AiActionKind::cast_spell;
								cand_dec.perm_id = -1;
								cand_dec.graveyard_index = zone_idx;
								cand_dec.summary = "AI casts " + base_def->name + " from exile";
							}
							else
							{
								cand_dec.kind = AiActionKind::cast_flashback;
								cand_dec.perm_id = is_escape ? 2 : 0;
								cand_dec.graveyard_index = zone_idx;
								cand_dec.summary =
									(is_escape ? "AI escapes " : "AI flashbacks ") + base_def->name;
							}
							cand_dec.target = m_opts.target;
							cand_dec.secondary_target = m_opts.secondary_target;
							cand_dec.chosen_x = m_opts.chosen_x;
							cand_dec.chosen_mode = m_opts.chosen_mode;
							cand_dec.additional_cost_perm_id = m_opts.additional_cost_perm_id;
							cand_dec.additional_cost_hand_index = m_opts.additional_cost_hand_index;
							const int mv = (is_fb && base_def->flashback_cost
												? base_def->flashback_cost->total()
												: (is_escape && base_def->escape_cost
													   ? base_def->escape_cost->total()
													   : base_def->cost.total())) +
										   m_opts.chosen_x;
							cand_dec.tell_kind =
								(mv >= 5) ? AiTellKind::big_spell : AiTellKind::none;
							record_beam_candidate(job, cand_dec, m_score);
							if (m_score > job.best_score)
							{
								job.best_score = m_score;
								job.has_best_decision = true;
								job.best_decision = std::move(cand_dec);
							}
						}
						if (sims_used > 0)
						{
							sims_this_tick += sims_used;
							job.sims_executed += sims_used;
							if (is_instant_sim)
							{
								++job.instant_sims_executed;
							}
							if (sims_this_tick >= budget)
							{
								if (job.sub_cursor >= base_def->modal_options.size())
								{
									++job.aux_cursor;
									job.sub_cursor = 0;
									if (job.aux_cursor > (is_adv_slot ? 0u : 1u))
									{
										++job.cursor;
										job.aux_cursor = 0;
									}
								}
								return false;
							}
						}
					}
					++job.aux_cursor;
					job.sub_cursor = 0;
				}
				else
				{
					if (sims_this_tick >= budget)
					{
						return false;
					}
					const auto& eff_list = base_def->effects;
					int sims_used = 0;
					bool is_instant_sim = false;
					CastOptions c_opts;
					int c_score = -1;
					++job.candidate_count;
					if (evaluate_card_mode(state, catalog, ai_player, *base_def, zone_idx, is_fb,
										   -1, eff_list, difficulty, job.base_board_score, posture,
										   reserved, job.instant_sims_executed < instant_sim_cap,
										   job.sim_scratch, sims_used, is_instant_sim, c_opts,
										   c_score, &active_profile, base_def, false, false,
										   is_escape, is_adv_slot))
					{
						AiDecision cand_dec;
						if (is_adv_slot)
						{
							cand_dec.kind = AiActionKind::cast_spell;
							cand_dec.perm_id = -1;
							cand_dec.graveyard_index = zone_idx;
							cand_dec.summary = "AI casts " + base_def->name + " from exile";
						}
						else
						{
							cand_dec.kind = AiActionKind::cast_flashback;
							cand_dec.perm_id = is_escape ? 2 : 0;
							cand_dec.graveyard_index = zone_idx;
							cand_dec.summary =
								(is_escape ? "AI escapes " : "AI flashbacks ") + base_def->name;
						}
						cand_dec.target = c_opts.target;
						cand_dec.secondary_target = c_opts.secondary_target;
						cand_dec.chosen_x = c_opts.chosen_x;
						cand_dec.chosen_mode = c_opts.chosen_mode;
						cand_dec.additional_cost_perm_id = c_opts.additional_cost_perm_id;
						cand_dec.additional_cost_hand_index = c_opts.additional_cost_hand_index;
						const int mv = (is_fb && base_def->flashback_cost
											? base_def->flashback_cost->total()
											: (is_escape && base_def->escape_cost
												   ? base_def->escape_cost->total()
												   : base_def->cost.total())) +
									   c_opts.chosen_x;
						cand_dec.tell_kind = (mv >= 5) ? AiTellKind::big_spell : AiTellKind::none;
						record_beam_candidate(job, cand_dec, c_score);
						if (c_score > job.best_score)
						{
							job.best_score = c_score;
							job.has_best_decision = true;
							job.best_decision = std::move(cand_dec);
						}
					}
					++job.aux_cursor;
					job.sub_cursor = 0;
					if (sims_used > 0)
					{
						sims_this_tick += sims_used;
						job.sims_executed += sims_used;
						if (is_instant_sim)
						{
							++job.instant_sims_executed;
						}
						if (sims_this_tick >= budget)
						{
							if (job.aux_cursor > (is_adv_slot ? 0u : 1u))
							{
								++job.cursor;
								job.aux_cursor = 0;
							}
							return false;
						}
					}
				}
			}
			++job.cursor;
			job.sub_cursor = 0;
			job.aux_cursor = 0;
		}
		job.stage = AiThinkStage::equip;
		job.cursor = 0;
		job.sub_cursor = 0;
		job.aux_cursor = 0;
	}

	if (job.stage == AiThinkStage::equip)
	{
		if (state.active_player == ai_player && state.stack.empty() &&
			(state.phase == Phase::main_1 || state.phase == Phase::main_2))
		{
			const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
			const ManaCost reserved = job.has_reserved_mana ? job.reserved_mana : ManaCost{};
			while (job.cursor < state.battlefield.size())
			{
				const std::size_t bi = job.cursor++;
				AiDecision eq_dec;
				int eq_score = -1;
				if (evaluate_equip_candidate(state, catalog, snap, ai_player, bi, difficulty,
											 posture, reserved, eq_dec, eq_score))
				{
					record_beam_candidate(job, eq_dec, eq_score);
					if (eq_score > job.best_score)
					{
						job.best_score = eq_score;
						job.has_best_decision = true;
						job.best_decision = std::move(eq_dec);
					}
				}
			}
		}
		job.stage = AiThinkStage::activated_abilities;
		job.cursor = 0;
		job.sub_cursor = 0;
	}

	if (job.stage == AiThinkStage::activated_abilities)
	{
		const int min_ab_score = (difficulty == AiDifficulty::rookie) ? 0 : 1;
		while (job.cursor < state.battlefield.size())
		{
			const std::size_t bi = job.cursor;
			const Permanent& perm = state.battlefield[bi];
			if (perm.controller != ai_player)
			{
				++job.cursor;
				job.sub_cursor = 0;
				continue;
			}
			std::optional<CardDef> def_buf;
			const CardDef* def = resolve_permanent_def(perm, catalog, def_buf);
			if (def == nullptr)
			{
				++job.cursor;
				job.sub_cursor = 0;
				job.aux_cursor = 0;
				continue;
			}
			if (job.aux_cursor == 0)
			{
				while (job.sub_cursor < def->activated_abilities.size())
				{
					const std::size_t ab_idx = job.sub_cursor++;
					const ActivatedAbilityDef& ab = def->activated_abilities[ab_idx];
					if (is_pure_mana_ability(ab) ||
						!can_activate_ability(state, catalog, ai_player, perm.instance_id, ab_idx))
					{
						continue;
					}
					const auto& eff_list = ab.effects;
					if (eff_list.empty())
					{
						continue;
					}
					const ManaCost eff_ab_cost_base =
						effective_ability_cost(state, catalog, ai_player, ab, {}, def);
					const bool zero_resource_base = eff_ab_cost_base.empty() && !ab.tap &&
													!ab.sacrifice_self && !ab.once_per_turn &&
													ab.charge_cost == 0;
					if (zero_resource_base)
					{
						bool already_on_stack = false;
						for (const StackItem& item : state.stack)
						{
							if (item.kind == StackItemKind::activated_ability &&
								item.source_permanent_id == perm.instance_id &&
								item.ability_index == static_cast<int>(ab_idx))
							{
								already_on_stack = true;
								break;
							}
						}
						if (already_on_stack)
						{
							continue;
						}
					}
					const int self_val = creature_value(state, perm, catalog);
					const EffectiveStats self_stats = effective_stats(state, perm, catalog);
					const bool self_is_creature = (def->type == CardType::creature);
					if (ab.sacrifice_self && self_is_creature && self_val > 10 &&
						eff_list.front().kind != EffectKind::destroy_creature &&
						eff_list.front().kind != EffectKind::exile_creature &&
						eff_list.front().kind != EffectKind::draw_cards)
					{
						continue;
					}

					Target cand_target;
					Target cand_secondary_target;
					int cand_score = -1;
					const CardType timing_type =
						ab.sorcery_speed ? CardType::sorcery : CardType::instant;
					if (!evaluate_spell_target(state, catalog, ai_player, timing_type, ab.mana_cost,
											   eff_list, cand_target, cand_secondary_target,
											   cand_score, def, difficulty, &ab, perm.instance_id,
											   std::nullopt, &active_profile))
					{
						continue;
					}
					if (zero_resource_base &&
						effective_ability_cost(state, catalog, ai_player, ab, cand_target, def)
							.empty() &&
						is_zero_cost_repeat_ability_capped(state, ai_player, perm.instance_id,
														   ab_idx, eff_list, cand_score))
					{
						continue;
					}
					if (ab.tap && self_is_creature && state.active_player == ai_player &&
						state.phase == Phase::main_1 && self_stats.power >= 3 && cand_score < 80)
					{
						continue;
					}

					if (sims_this_tick >= budget)
					{
						return false;
					}
					int final_score = cand_score;
					bool did_sim = false;
					bool sim_rejected = false;
					if (active_profile.use_lookahead)
					{
						redact_match_for_player(state, ai_player, job.sim_scratch,
												ai_redaction_seed(state, ai_player), &catalog);
						did_sim = true;
						if (!activate_ability(job.sim_scratch, catalog, ai_player, perm.instance_id,
											  ab_idx, cand_target))
						{
							sim_rejected = true;
						}
						else
						{
							advance_sim_after_action(job.sim_scratch, catalog, ai_player, 16);
							const int delta = evaluate_board(job.sim_scratch, catalog, ai_player,
															 &active_profile) -
											  job.base_board_score;
							if (delta <= -3 && cand_score < 200)
							{
								sim_rejected = true;
							}
							else
							{
								final_score = cand_score + delta;
							}
						}
					}
					else
					{
						redact_match_for_player(state, ai_player, job.sim_scratch,
												ai_redaction_seed(state, ai_player), &catalog);
						did_sim = true;
						if (!activate_ability(job.sim_scratch, catalog, ai_player, perm.instance_id,
											  ab_idx, cand_target))
						{
							sim_rejected = true;
						}
					}
					if (!sim_rejected && final_score >= min_ab_score)
					{
						AiDecision ab_dec;
						ab_dec.kind = AiActionKind::activate_ability;
						ab_dec.perm_id = perm.instance_id;
						ab_dec.ability_index = ab_idx;
						ab_dec.target = cand_target;
						ab_dec.summary = "AI activates " + def->name;
						record_beam_candidate(job, ab_dec, final_score);
						if (final_score > job.best_score)
						{
							job.best_score = final_score;
							job.has_best_decision = true;
							job.best_decision = std::move(ab_dec);
						}
					}
					if (did_sim)
					{
						++sims_this_tick;
						++job.sims_executed;
						if (sims_this_tick >= budget)
						{
							if (job.sub_cursor >= def->activated_abilities.size())
							{
								job.aux_cursor = 1;
								job.sub_cursor = 0;
							}
							return false;
						}
					}
				}
				job.aux_cursor = 1;
				job.sub_cursor = 0;
			}
			if (def->type == CardType::ally && !def->loyalty_abilities.empty())
			{
				while (job.sub_cursor < def->loyalty_abilities.size())
				{
					const std::size_t lab_idx = job.sub_cursor++;
					if (!can_activate_loyalty_ability(state, catalog, ai_player, perm.instance_id,
													  lab_idx))
					{
						continue;
					}
					const LoyaltyAbilityDef& lab = def->loyalty_abilities[lab_idx];
					Target cand_target;
					const int cand_score =
						score_loyalty_ability_candidate(state, catalog, ai_player, perm, *def, lab,
														difficulty, &active_profile, cand_target);
					if (cand_score < min_ab_score)
					{
						continue;
					}
					if (sims_this_tick >= budget)
					{
						return false;
					}
					int final_score = cand_score;
					bool did_sim = false;
					bool sim_rejected = false;
					redact_match_for_player(state, ai_player, job.sim_scratch,
											ai_redaction_seed(state, ai_player), &catalog);
					did_sim = true;
					if (!activate_loyalty_ability(job.sim_scratch, catalog, ai_player,
												  perm.instance_id, lab_idx, cand_target))
					{
						sim_rejected = true;
					}
					else if (active_profile.use_lookahead)
					{
						advance_sim_after_action(job.sim_scratch, catalog, ai_player, 16);
						const int delta =
							evaluate_board(job.sim_scratch, catalog, ai_player, &active_profile) -
							job.base_board_score;
						final_score = cand_score + delta;
					}
					if (!sim_rejected && final_score >= min_ab_score)
					{
						AiDecision ab_dec;
						ab_dec.kind = AiActionKind::activate_ability;
						ab_dec.perm_id = perm.instance_id;
						ab_dec.ability_index = lab_idx;
						ab_dec.target = cand_target;
						ab_dec.scry_put_on_bottom = true;
						ab_dec.summary = "AI activates loyalty ability of " + def->name;
						record_beam_candidate(job, ab_dec, final_score);
						if (final_score > job.best_score)
						{
							job.best_score = final_score;
							job.has_best_decision = true;
							job.best_decision = std::move(ab_dec);
						}
					}
					if (did_sim)
					{
						++sims_this_tick;
						++job.sims_executed;
						if (sims_this_tick >= budget)
						{
							if (job.sub_cursor >= def->loyalty_abilities.size())
							{
								++job.cursor;
								job.sub_cursor = 0;
								job.aux_cursor = 0;
							}
							return false;
						}
					}
				}
			}
			++job.cursor;
			job.sub_cursor = 0;
			job.aux_cursor = 0;
		}
		if (active_profile.use_lookahead && active_profile.search_beam_width >= 2 &&
			active_profile.ismcts_determinizations >= 1 && job.top_candidates.size() >= 2 &&
			!match_over(state))
		{
			job.stage = AiThinkStage::ismcts_beam;
			job.beam_cursor = 0;
			job.beam_det_cursor = 0;
			job.beam_score_sums.assign(job.top_candidates.size(), 0);
			job.beam_eval_counts.assign(job.top_candidates.size(), 0);
			job.beam_win_counts.assign(job.top_candidates.size(), 0);
		}
		else
		{
			job.stage = AiThinkStage::cycling;
		}
		job.cursor = 0;
		job.sub_cursor = 0;
	}

	if (job.stage == AiThinkStage::ismcts_beam)
	{
		if (!step_ismcts_beam(job, state, catalog, active_profile, budget, sims_this_tick))
		{
			return false;
		}
		job.stage = AiThinkStage::cycling;
		job.cursor = 0;
		job.sub_cursor = 0;
	}

	if (job.stage == AiThinkStage::cycling)
	{
		if (!job.has_best_decision)
		{
			const ManaCost reserved = job.has_reserved_mana ? job.reserved_mana : ManaCost{};
			AiDecision cyc_dec;
			if (choose_best_cycling_decision(state, catalog, ai_player, difficulty, posture,
											 job.reserved_hand_index, reserved, cyc_dec))
			{
				return finish_with(std::move(cyc_dec));
			}
		}
		job.stage = AiThinkStage::mana_abilities;
		job.cursor = 0;
		job.sub_cursor = 0;
	}

	auto reserved_for_plan = [](const ReservedManaPlan& plan, std::size_t hi) noexcept -> ManaCost
	{
		if (!plan.has_primary)
		{
			return {};
		}
		return (plan.primary_hand_index == hi) ? plan.secondary_cost : plan.primary_cost;
	};

	if (job.stage == AiThinkStage::mana_abilities)
	{
		if (!job.has_best_decision && difficulty != AiDifficulty::rookie &&
			state.active_player == ai_player && state.stack.empty() &&
			(state.phase == Phase::main_1 || state.phase == Phase::main_2))
		{
			std::vector<MultiColorLandOption> base_lands;
			bool base_lands_built = false;
			auto ensure_base_lands = [&]()
			{
				if (!base_lands_built)
				{
					base_lands_built = true;
					collect_base_lands(state, catalog, ai_player, base_lands);
				}
			};

			while (job.cursor < state.battlefield.size())
			{
				const std::size_t bi = job.cursor;
				const Permanent& perm = state.battlefield[bi];
				if (perm.controller != ai_player)
				{
					++job.cursor;
					job.sub_cursor = 0;
					job.aux_cursor = 0;
					job.mode_cursor = 0;
					continue;
				}
				const CardDef* pdef = catalog.find(perm.card_id);
				if (pdef == nullptr)
				{
					++job.cursor;
					job.sub_cursor = 0;
					job.aux_cursor = 0;
					job.mode_cursor = 0;
					continue;
				}
				while (job.sub_cursor < pdef->activated_abilities.size())
				{
					const std::size_t ab_idx = job.sub_cursor;
					const ActivatedAbilityDef& ab = pdef->activated_abilities[ab_idx];
					if (!is_pure_mana_ability(ab) ||
						!can_activate_ability(state, catalog, ai_player, perm.instance_id, ab_idx))
					{
						++job.sub_cursor;
						job.aux_cursor = 0;
						job.mode_cursor = 0;
						continue;
					}
					const ManaCost eff_ab_cost =
						effective_ability_cost(state, catalog, ai_player, ab, {}, pdef);
					bool unlocks_spell = false;
					bool did_sim = false;
					bool verify_post_ab = true;
					if (job.aux_cursor == 0 && job.mode_cursor == 0 && !ab.sacrifice_self &&
						(eff_ab_cost.empty() || current.mana_pool.can_pay(eff_ab_cost)))
					{
						verify_post_ab = false;
						ensure_base_lands();
						ManaPool after_pool = current.mana_pool;
						if (!eff_ab_cost.empty())
						{
							std::array<int, mana_color_count> preserve =
								compute_future_demand(state, catalog, ai_player);
							for (std::size_t c = 0; c < mana_color_count; ++c)
							{
								const int pips = eff_ab_cost.colored[c];
								if (pips > 0)
								{
									preserve[c] = (preserve[c] > pips) ? (preserve[c] - pips) : 0;
								}
							}
							after_pool.pay(eff_ab_cost, preserve);
						}
						const auto& eff_list = ab.effects;
						std::int64_t added_mana = 0;
						for (const SpellEffect& eff : eff_list)
						{
							if (eff.kind == EffectKind::add_mana && eff.mana_color.has_value() &&
								eff.amount > 0)
							{
								after_pool.add(*eff.mana_color, eff.amount);
								added_mana += eff.amount;
							}
							else if (eff.kind == EffectKind::add_mana && eff.amount > 0)
							{
								// Matches activate_ability() for pure mana abilities
								// (match_stack.cpp).
								const std::int64_t next_cl =
									static_cast<std::int64_t>(after_pool.colorless) + eff.amount;
								after_pool.colorless = static_cast<int>(std::min<std::int64_t>(
									next_cl, std::numeric_limits<int>::max()));
								added_mana += eff.amount;
							}
						}
						const int excluded_land =
							(ab.tap && pdef->type == CardType::land) ? perm.instance_id : 0;
						const bool net_gain_or_fix =
							(added_mana > static_cast<std::int64_t>(eff_ab_cost.total())) ||
							(added_mana > 0 && !eff_ab_cost.empty());
						for (std::size_t hi = 0; hi < current.hand.size(); ++hi)
						{
							const CardDef* hdef = catalog.find(current.hand[hi]);
							if (hdef == nullptr)
								continue;
							if (should_hold_creature_for_main_2(state, catalog, ai_player, *hdef,
																posture, difficulty,
																&active_profile))
							{
								continue;
							}
							if (difficulty == AiDifficulty::master &&
								state.active_player == ai_player && state.phase == Phase::main_1 &&
								is_nonlethal_single_burn_instant(*hdef, opp_life))
							{
								continue;
							}
							if (can_cast_card(state, catalog, ai_player, hi))
							{
								if (net_gain_or_fix && card_may_benefit_from_more_mana(
														   state, catalog, ai_player, *hdef,
														   current.mana_pool, base_lands))
								{
									verify_post_ab = true;
									break;
								}
								continue;
							}
							if (card_affordable_with_mana_pool(state, catalog, ai_player, *hdef,
															   after_pool, base_lands,
															   excluded_land))
							{
								verify_post_ab = true;
								break;
							}
						}
					}
					if (verify_post_ab)
					{
						if (sims_this_tick >= budget)
						{
							return false;
						}
						ensure_base_lands();
						MatchState post_ab_state;
						redact_match_for_player(state, ai_player, post_ab_state,
												ai_redaction_seed(state, ai_player), &catalog);
						did_sim = true;
						int total_inner_sims = 0;
						if (activate_ability(post_ab_state, catalog, ai_player, perm.instance_id,
											 ab_idx))
						{
							const PlayerState& post_me =
								post_ab_state.players[static_cast<std::size_t>(ai_player)];
							const BoardPosture post_posture =
								compute_board_posture(post_ab_state, catalog, ai_player);
							const int post_base_score =
								evaluate_board(post_ab_state, catalog, ai_player, &active_profile);
							const ReservedManaPlan post_res = compute_reserved_mana_plan(
								post_ab_state, catalog, ai_player, difficulty, post_posture,
								&active_profile);
							for (std::size_t hi = job.aux_cursor; hi < post_me.hand.size(); ++hi)
							{
								if (!can_cast_card(post_ab_state, catalog, ai_player, hi))
								{
									job.mode_cursor = 0;
									continue;
								}
								const CardDef* hdef = catalog.find(post_me.hand[hi]);
								if (hdef == nullptr)
								{
									job.mode_cursor = 0;
									continue;
								}
								if (can_cast_card(state, catalog, ai_player, hi) &&
									!card_may_benefit_from_more_mana(state, catalog, ai_player,
																	 *hdef, current.mana_pool,
																	 base_lands))
								{
									job.mode_cursor = 0;
									continue;
								}
								const ManaCost reserved = reserved_for_plan(post_res, hi);
								const std::size_t start_mode =
									(hi == job.aux_cursor) ? job.mode_cursor : 0;
								int inner_sims = 0;
								std::size_t next_mode = 0;
								bool budget_hit = false;
								const bool passed = unlocked_hand_spell_passes_gates(
									post_ab_state, catalog, ai_player, hi, *hdef, difficulty,
									post_posture, post_base_score, reserved, true, job.sim_scratch,
									inner_sims, budget - sims_this_tick, start_mode, next_mode,
									budget_hit, &active_profile);
								total_inner_sims += inner_sims;
								sims_this_tick += inner_sims;
								job.sims_executed += inner_sims;
								if (passed)
								{
									unlocks_spell = true;
									break;
								}
								if (budget_hit)
								{
									job.aux_cursor = hi;
									job.mode_cursor = next_mode;
									return false;
								}
								job.mode_cursor = 0;
								if (sims_this_tick >= budget)
								{
									job.aux_cursor = hi + 1;
									if (job.aux_cursor >= post_me.hand.size())
									{
										job.aux_cursor = 0;
										++job.sub_cursor;
										if (job.sub_cursor >= pdef->activated_abilities.size())
										{
											++job.cursor;
											job.sub_cursor = 0;
										}
									}
									return false;
								}
							}
						}
						if (total_inner_sims == 0)
						{
							++sims_this_tick;
							++job.sims_executed;
						}
					}
					if (unlocks_spell)
					{
						AiDecision d;
						d.kind = AiActionKind::activate_ability;
						d.perm_id = perm.instance_id;
						d.ability_index = ab_idx;
						d.summary = "AI taps " + pdef->name + " for mana";
						return finish_with(std::move(d));
					}
					++job.sub_cursor;
					job.aux_cursor = 0;
					job.mode_cursor = 0;
					if (did_sim && sims_this_tick >= budget)
					{
						if (job.sub_cursor >= pdef->activated_abilities.size())
						{
							++job.cursor;
							job.sub_cursor = 0;
						}
						return false;
					}
				}
				++job.cursor;
				job.sub_cursor = 0;
				job.aux_cursor = 0;
				job.mode_cursor = 0;
			}
		}
		job.stage = AiThinkStage::mana_multi_producer;
		job.cursor = 0;
		job.sub_cursor = 0;
		job.aux_cursor = 0;
		job.mode_cursor = 0;
	}

	if (job.stage == AiThinkStage::mana_multi_producer)
	{
		if (!job.has_best_decision && difficulty != AiDifficulty::rookie &&
			state.active_player == ai_player && state.stack.empty() &&
			(state.phase == Phase::main_1 || state.phase == Phase::main_2) &&
			job.cursor < current.hand.size())
		{
			std::vector<MultiColorLandOption> base_lands;
			std::vector<ManaProducerSlot> producer_slots;
			for (const Permanent& perm : state.battlefield)
			{
				if (perm.controller != ai_player)
				{
					continue;
				}
				const CardDef* pdef = catalog.find(perm.card_id);
				if (pdef == nullptr)
				{
					continue;
				}
				ManaProducerSlot slot;
				slot.perm_id = perm.instance_id;
				for (std::size_t ab_idx = 0;
					 ab_idx < pdef->activated_abilities.size() && ab_idx < 32; ++ab_idx)
				{
					const ActivatedAbilityDef& ab = pdef->activated_abilities[ab_idx];
					if (!is_pure_mana_ability(ab) || ab.sacrifice_self || !ab.tap ||
						ab.charge_cost > 0 || pdef->type == CardType::land ||
						!can_activate_ability(state, catalog, ai_player, perm.instance_id, ab_idx))
					{
						continue;
					}
					if (!effective_ability_cost(state, catalog, ai_player, ab, {}, pdef).empty())
					{
						continue;
					}
					ManaProducerChoice ch;
					ch.ability_index = ab_idx;
					const auto& eff_list = ab.effects;
					std::int64_t total_amt = 0;
					for (const SpellEffect& eff : eff_list)
					{
						if (eff.kind != EffectKind::add_mana || eff.amount <= 0)
						{
							continue;
						}
						total_amt += eff.amount;
						if (eff.mana_color.has_value())
						{
							const std::size_t ci = color_index(*eff.mana_color);
							const std::int64_t next_c =
								static_cast<std::int64_t>(ch.colored[ci]) + eff.amount;
							ch.colored[ci] = static_cast<int>(
								std::min<std::int64_t>(next_c, std::numeric_limits<int>::max()));
							if (!ch.colors.contains(*eff.mana_color))
							{
								ch.colors.push_back(*eff.mana_color);
							}
						}
						else
						{
							const std::int64_t next_cl =
								static_cast<std::int64_t>(ch.colorless) + eff.amount;
							ch.colorless = static_cast<int>(
								std::min<std::int64_t>(next_cl, std::numeric_limits<int>::max()));
						}
					}
					ch.amount = static_cast<int>(
						std::min<std::int64_t>(total_amt, std::numeric_limits<int>::max()));
					if (ch.amount > 0)
					{
						slot.choices.push_back(std::move(ch));
					}
				}
				if (!slot.choices.empty())
				{
					producer_slots.push_back(std::move(slot));
				}
			}
			if (producer_slots.size() >= 2)
			{
				collect_base_lands(state, catalog, ai_player, base_lands);
				// MRV ordering: assign single-color producers before flexible multi-color rocks.
				compact_sort(producer_slots.begin(), producer_slots.end(),
							 [](const ManaProducerSlot& a, const ManaProducerSlot& b) noexcept
							 {
								 if (a.choices.size() != b.choices.size())
								 {
									 return a.choices.size() < b.choices.size();
								 }
								 return a.perm_id < b.perm_id;
							 });
				while (job.cursor < current.hand.size())
				{
					const std::size_t hi = job.cursor;
					const CardDef* hdef = catalog.find(current.hand[hi]);
					if (hdef == nullptr || hdef->type == CardType::land)
					{
						++job.cursor;
						job.mode_cursor = 0;
						continue;
					}
					if (should_hold_creature_for_main_2(state, catalog, ai_player, *hdef, posture,
														difficulty, &active_profile))
					{
						++job.cursor;
						job.mode_cursor = 0;
						continue;
					}
					if (difficulty == AiDifficulty::master && state.active_player == ai_player &&
						state.phase == Phase::main_1 &&
						is_nonlethal_single_burn_instant(*hdef, opp_life))
					{
						++job.cursor;
						job.mode_cursor = 0;
						continue;
					}
					if (can_cast_card(state, catalog, ai_player, hi) &&
						!card_may_benefit_from_more_mana(state, catalog, ai_player, *hdef,
														 current.mana_pool, base_lands))
					{
						++job.cursor;
						job.mode_cursor = 0;
						continue;
					}
					const std::vector<PlannedProducerTap> plan = find_multi_producer_plan_for_card(
						state, catalog, ai_player, *hdef, current.mana_pool, base_lands,
						producer_slots);
					if (plan.size() < 2)
					{
						++job.cursor;
						job.mode_cursor = 0;
						continue;
					}
					if (sims_this_tick >= budget)
					{
						return false;
					}
					MatchState combo_state;
					redact_match_for_player(state, ai_player, combo_state,
											ai_redaction_seed(state, ai_player), &catalog);
					bool all_ok = true;
					for (const PlannedProducerTap& tap : plan)
					{
						if (!activate_ability(combo_state, catalog, ai_player, tap.perm_id,
											  tap.ability_index))
						{
							all_ok = false;
							break;
						}
					}
					if (!all_ok || !can_cast_card(combo_state, catalog, ai_player, hi))
					{
						++sims_this_tick;
						++job.sims_executed;
						++job.cursor;
						job.mode_cursor = 0;
						if (sims_this_tick >= budget)
						{
							return false;
						}
						continue;
					}
					const BoardPosture combo_posture =
						compute_board_posture(combo_state, catalog, ai_player);
					const int combo_base_score =
						evaluate_board(combo_state, catalog, ai_player, &active_profile);
					const ReservedManaPlan combo_res =
						compute_reserved_mana_plan(combo_state, catalog, ai_player, difficulty,
												   combo_posture, &active_profile);
					const ManaCost combo_reserved = reserved_for_plan(combo_res, hi);
					int combo_sims = 0;
					std::size_t next_mode = 0;
					bool budget_hit = false;
					const bool passed = unlocked_hand_spell_passes_gates(
						combo_state, catalog, ai_player, hi, *hdef, difficulty, combo_posture,
						combo_base_score, combo_reserved, true, job.sim_scratch, combo_sims,
						budget - sims_this_tick, job.mode_cursor, next_mode, budget_hit,
						&active_profile);
					if (combo_sims == 0)
					{
						combo_sims = 1;
					}
					sims_this_tick += combo_sims;
					job.sims_executed += combo_sims;
					if (passed)
					{
						const PlannedProducerTap& first = plan.front();
						const Permanent* first_perm = find_permanent(state, first.perm_id);
						const CardDef* first_def =
							(first_perm != nullptr) ? catalog.find(first_perm->card_id) : nullptr;
						AiDecision d;
						d.kind = AiActionKind::activate_ability;
						d.perm_id = first.perm_id;
						d.ability_index = first.ability_index;
						d.summary =
							"AI taps " +
							(first_def != nullptr ? first_def->name : std::string("permanent")) +
							" for mana";
						return finish_with(std::move(d));
					}
					if (budget_hit)
					{
						job.mode_cursor = next_mode;
						return false;
					}
					job.mode_cursor = 0;
					++job.cursor;
					if (sims_this_tick >= budget)
					{
						return false;
					}
				}
			}
		}
		job.stage = AiThinkStage::done;
	}

	if (!job.has_best_decision)
	{
		job.best_decision = {};
		job.best_decision.kind = AiActionKind::pass;
		job.best_decision.tell_kind = (job.has_reserved_mana && state.stack.empty())
										  ? AiTellKind::holding_mana
										  : AiTellKind::none;
		job.best_decision.summary = state.stack.empty() ? "AI passes" : "AI lets stack resolve";
		job.has_best_decision = true;
	}
	job.ready = true;
	return true;
}

AiDecision choose_ai_action(const MatchState& state, const CardCatalog& catalog, int ai_player,
							AiDifficulty difficulty, const AiProfile* profile)
{
	AiThinkJob job;
	begin_ai_think(job, state, ai_player, difficulty, profile);
	step_ai_think(job, state, catalog, std::numeric_limits<int>::max(), profile);
	return std::move(job.best_decision);
}

bool apply_ai_decision(MatchState& state, const CardCatalog& catalog, int ai_player,
					   const AiDecision& decision)
{
	if (ai_player < 0 || ai_player > 1)
	{
		return false;
	}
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
		return def != nullptr && play_land(state, catalog, ai_player, decision.hand_index, *def,
										   decision.scry_put_on_bottom);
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
		opts.kicked = decision.scry_put_on_bottom;
		const PlayerState& current = state.players[static_cast<std::size_t>(ai_player)];
		if (decision.perm_id == -1)
		{
			if (decision.graveyard_index >= current.adventure_exile.size())
			{
				return false;
			}
			const CardDef* base_def =
				catalog.find(current.adventure_exile[decision.graveyard_index]);
			if (base_def == nullptr)
			{
				return false;
			}
			(void)populate_v5_cast_options(state, catalog, ai_player, *base_def, *base_def,
										   decision.graveyard_index, false, false, true, opts);
			return cast_adventure_exile(state, catalog, ai_player, decision.graveyard_index, opts);
		}
		opts.cast_back_face = (decision.perm_id == 1);
		if (decision.hand_index < current.hand.size())
		{
			if (const CardDef* base_def = catalog.find(current.hand[decision.hand_index]))
			{
				std::optional<CardDef> face_buf;
				const CardDef* face_def = base_def;
				if (opts.cast_back_face && base_def->back_face.has_value())
				{
					face_buf.emplace(make_face_card_def(*base_def, *base_def->back_face));
					face_def = &*face_buf;
				}
				(void)populate_v5_cast_options(state, catalog, ai_player, *base_def, *face_def,
											   decision.hand_index, false, false, false, opts);
			}
		}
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
		opts.kicked = decision.scry_put_on_bottom;
		const PlayerState& current = state.players[static_cast<std::size_t>(ai_player)];
		if (decision.graveyard_index >= current.graveyard.size())
		{
			return false;
		}
		const CardDef* base_def = catalog.find(current.graveyard[decision.graveyard_index]);
		if (base_def == nullptr)
		{
			return false;
		}
		const bool is_escape = (decision.perm_id == 2);
		if (!populate_v5_cast_options(state, catalog, ai_player, *base_def, *base_def,
									  decision.graveyard_index, !is_escape, is_escape, false, opts))
		{
			return false;
		}
		if (is_escape)
		{
			return cast_escape(state, catalog, ai_player, decision.graveyard_index, opts);
		}
		return cast_flashback(state, catalog, ai_player, decision.graveyard_index, opts);
	}
	case AiActionKind::declare_attackers:
	{
		if (!decision.blocks.empty())
		{
			std::vector<AttackerTarget> ally_targets;
			ally_targets.reserve(decision.blocks.size());
			for (const BlockAssignment& ba : decision.blocks)
			{
				if (ba.attacker_id > 0 && ba.blocker_id > 0)
				{
					ally_targets.push_back(AttackerTarget{ba.attacker_id, ba.blocker_id});
				}
			}
			return declare_attackers(state, catalog, ai_player, decision.attackers, ally_targets);
		}
		return declare_attackers(state, catalog, ai_player, decision.attackers);
	}
	case AiActionKind::declare_blockers:
		return declare_blockers(state, catalog, ai_player, decision.blocks);
	case AiActionKind::order_blockers:
		return order_blockers(state, catalog, ai_player, decision.blocks);
	case AiActionKind::discard_card:
		return discard_card(state, catalog, ai_player, decision.hand_index);
	case AiActionKind::choose_trigger_target:
		return choose_trigger_target(state, catalog, ai_player, decision.target);
	case AiActionKind::activate_ability:
	{
		if (const Permanent* perm = find_permanent(state, decision.perm_id))
		{
			std::optional<CardDef> def_buf;
			const CardDef* eff_def = resolve_permanent_def(*perm, catalog, def_buf);
			if (eff_def != nullptr && eff_def->type == CardType::ally &&
				decision.scry_put_on_bottom)
			{
				return activate_loyalty_ability(state, catalog, ai_player, decision.perm_id,
												decision.ability_index, decision.target);
			}
			if (eff_def != nullptr && eff_def->type == CardType::ally &&
				!decision.scry_put_on_bottom && eff_def->activated_abilities.empty() &&
				can_activate_loyalty_ability(state, catalog, ai_player, decision.perm_id,
											 decision.ability_index))
			{
				return activate_loyalty_ability(state, catalog, ai_player, decision.perm_id,
												decision.ability_index, decision.target);
			}
		}
		return activate_ability(state, catalog, ai_player, decision.perm_id, decision.ability_index,
								decision.target);
	}
	case AiActionKind::activate_equip:
		return decision.target.kind == TargetKind::permanent && decision.target.id > 0 &&
			   activate_equip(state, catalog, ai_player, decision.perm_id, decision.target.id);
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

bool step_ai(MatchState& state, const CardCatalog& catalog, int ai_player, std::string* out_summary,
			 AiDifficulty difficulty, const AiProfile* profile)
{
	const AiDecision decision = choose_ai_action(state, catalog, ai_player, difficulty, profile);
	if (out_summary != nullptr)
	{
		*out_summary = decision.summary;
	}
	return apply_ai_decision(state, catalog, ai_player, decision);
}

bool step_ai_budgeted(MatchState& state, const CardCatalog& catalog, int ai_player, AiThinkJob& job,
					  int max_sims_per_tick, std::string* out_summary, AiDifficulty difficulty,
					  bool* out_complete, const AiProfile* profile)
{
	if (out_complete != nullptr)
	{
		*out_complete = false;
	}
	if (is_ai_think_job_stale(job, state, ai_player, difficulty, profile))
	{
		begin_ai_think(job, state, ai_player, difficulty, profile);
	}
	if (!step_ai_think(job, state, catalog, max_sims_per_tick, profile))
	{
		return false;
	}
	if (out_complete != nullptr)
	{
		*out_complete = true;
	}
	if (out_summary != nullptr)
	{
		*out_summary = job.best_decision.summary;
	}
	const AiDecision chosen = std::move(job.best_decision);
	job.reset();
	return apply_ai_decision(state, catalog, ai_player, chosen);
}
} // namespace manaclub::rules
