#pragma once

#include "rules/internal/effect_helpers.h"
#include "rules/match.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::rules::internal
{
inline constexpr std::size_t opening_hand_size = 7;
inline constexpr std::size_t max_hand_size = 7;
inline constexpr std::size_t max_action_log_entries = 64;

struct TriggerSource
{
	int controller = 0;
	std::string card_id;
	int instance_id = 0;
	TriggerEvent event = TriggerEvent::when_enters;
	std::optional<SpellEffect> synthetic_effect{};
	std::vector<SpellEffect> synthetic_extra_effects{};
	std::string synthetic_label{};
	KeywordFlags source_keywords{};
	bool is_emblem_source = false;
	std::string source_label{};
};

enum class LeaveReason : std::uint8_t
{
	destroy,
	sacrifice,
	bounce,
	exile,
	sba_toughness,
	sba_saga,
	sba_aura,
	sba_loyalty,
};

struct EnterBattlefieldOptions
{
	bool tapped = false;
	bool summoning_sick = false;
	bool is_token = false;
	int attached_to = 0;
	bool sacrifice_at_end_step = false;
	bool grant_haste = false;
	bool is_saga_entry = false;
	bool count_summon = false;
	bool emit_triggers = true;
	int bonus_plus_counters = 0;
	bool transformed = false;
};

struct DamageResult
{
	int dealt = 0;
	bool prevented = false;
	bool shield_consumed = false;
};

struct PlannedLandTap
{
	int instance_id = 0;
	ManaColor color = ManaColor::white;
};

struct MultiColorLandOption
{
	int instance_id = 0;
	std::vector<ManaColor> colors;
	bool used = false;
};

struct EffectResolutionContext
{
	int controller = 0;
	Target target{};
	Target secondary_target{};
	int source_permanent_id = 0;
	std::string source_label;
	std::string target_card_id;
	bool is_spell = false;
	bool log_resolve = false;
	bool skip_initial_target_check = false;
	const CardDef* source_def = nullptr;
	KeywordFlags source_keywords{};
	bool is_emblem_source = false;
	int resolving_stack_id = 0;
};

struct EffectSequenceResult
{
	bool fizzled = false;
	bool any_ran = false;
};

// Shared combat/damage lethal-assignment helper: returns 0 if the surviving
// blocker already has damage >= toughness. Prior deathtouch damage is not
// treated as permanently lethal on surviving (e.g., indestructible) blockers
// per MTG CR 704.5h / 702.2c / 702.19b.
constexpr int lethal_damage_needed(bool attacker_has_deathtouch, int blocker_toughness,
								   int blocker_damage, bool /*blocker_dt_marked*/) noexcept
{
	if (blocker_damage >= blocker_toughness)
	{
		return 0;
	}
	if (attacker_has_deathtouch)
	{
		return 1;
	}
	return std::max(0, blocker_toughness - blocker_damage);
}

struct SnapshotEntry
{
	const Permanent* perm = nullptr;
	const CardDef* def = nullptr;
	int power = 0;
	int toughness = 0;
	KeywordFlags keywords{};
	int ward_cost = 0;
	bool is_creature = false;
	bool is_land = false;
	bool is_equipment = false;
	bool is_aura = false;
	bool is_ally = false;
	ManaColorFlags protection_colors{};
};

// Stack-scoped battlefield cache eliminating O(B^2 log C) catalog lookups
// and repeated static/attachment scans during SBA, combat, and AI evaluation.
struct BattlefieldSnapshot
{
	static constexpr std::size_t inline_capacity = 32;

	std::array<SnapshotEntry, inline_capacity> inline_entries{};
	std::vector<SnapshotEntry> overflow_entries{};
	std::vector<std::unique_ptr<CardDef>> transformed_defs{};
	std::size_t entry_count = 0;

	static BattlefieldSnapshot build(const MatchState& state, const CardCatalog& catalog)
	{
		return build_excluding(state, catalog, {});
	}

	static BattlefieldSnapshot build_excluding(const MatchState& state, const CardCatalog& catalog,
											   std::span<const int> excluded_ids);

	std::span<const SnapshotEntry> entries() const noexcept
	{
		if (!this->overflow_entries.empty())
		{
			return this->overflow_entries;
		}
		return {this->inline_entries.data(), this->entry_count};
	}

	std::span<SnapshotEntry> mutable_entries() noexcept
	{
		if (!this->overflow_entries.empty())
		{
			return this->overflow_entries;
		}
		return {this->inline_entries.data(), this->entry_count};
	}

	const SnapshotEntry* find(int instance_id) const noexcept
	{
		for (const SnapshotEntry& entry : this->entries())
		{
			if (entry.perm->instance_id == instance_id)
			{
				return &entry;
			}
		}
		return nullptr;
	}

	bool is_targetable_by(const SnapshotEntry& entry, int controller,
						  const CardDef* source_def = nullptr) const noexcept
	{
		if (source_matches_protection(entry.protection_colors, source_def))
		{
			return false;
		}
		if (entry.perm->controller == controller)
		{
			return true;
		}
		return !entry.keywords.has(Keyword::hexproof);
	}

	bool can_attack(const MatchState& state, const SnapshotEntry& entry) const noexcept
	{
		if (entry.perm->controller != state.active_player || entry.perm->tapped ||
			!entry.is_creature)
		{
			return false;
		}
		if (entry.keywords.has(Keyword::defender) || entry.keywords.has(Keyword::cant_attack))
		{
			return false;
		}
		if (entry.perm->summoning_sick && !entry.keywords.has(Keyword::haste))
		{
			return false;
		}
		return true;
	}

	bool can_block_pair(const SnapshotEntry& blocker, const SnapshotEntry& attacker) const noexcept
	{
		if (blocker.perm->controller == attacker.perm->controller || blocker.perm->tapped ||
			!blocker.is_creature || !attacker.is_creature)
		{
			return false;
		}
		if (blocker.keywords.has(Keyword::cant_block))
		{
			return false;
		}
		if (source_matches_protection(attacker.protection_colors, blocker.def))
		{
			return false;
		}
		if (attacker.keywords.has(Keyword::flying) && !blocker.keywords.has(Keyword::flying) &&
			!blocker.keywords.has(Keyword::reach))
		{
			return false;
		}
		return true;
	}
};

// match_setup.cpp
int max_lands_per_turn(const MatchState& state) noexcept;
std::size_t effective_opening_hand_size(const MatchState& state, int player) noexcept;
bool draw_card_no_sba(MatchState& state, int player);
void perform_draw_step(MatchState& state, int player);
void populate_replacement_state(Permanent& perm, const CardDef* def);
std::uint64_t next_random(std::uint64_t& state) noexcept;
void shuffle_deck(std::vector<std::string>& library, std::uint64_t& rng);
void validate_player_index(int player);
std::string player_label(int player);
std::string card_label(const CardCatalog& catalog, const std::string& card_id);
void append_log(MatchState& state, std::string entry);
void emit_event(MatchState& state, MatchEvent event);
void emit_phase_event(MatchState& state, Phase phase);
void emit_turn_started_event(MatchState& state);
void emit_match_ended_event(MatchState& state);
void ensure_graveyard_ids(MatchState& state, int player);
int push_graveyard_card(MatchState& state, int player, std::string card_id);
std::string erase_graveyard_card(MatchState& state, int player, std::size_t index);
std::optional<std::size_t> find_graveyard_index_by_target(const PlayerState& player,
														  int target_id) noexcept;
void clear_mana_pools(MatchState& state) noexcept;
void clear_manual_mana_taps(PlayerControlState& ctrl) noexcept;
void clear_undo_state(MatchState& state, int player) noexcept;
void clear_all_undo_state(MatchState& state) noexcept;
void push_undo_action(PlayerControlState& ctrl, UndoAction action);
void clear_combat(MatchState& state) noexcept;

struct ScopedSuppressCommands
{
	MatchState& state;
	bool prev = false;

	explicit ScopedSuppressCommands(MatchState& s) noexcept : state(s), prev(s.record_commands)
	{
		this->state.record_commands = false;
	}

	~ScopedSuppressCommands() noexcept
	{
		this->state.record_commands = this->prev;
	}

	ScopedSuppressCommands(const ScopedSuppressCommands&) = delete;
	ScopedSuppressCommands& operator=(const ScopedSuppressCommands&) = delete;
};

// match_commands.cpp
void record_command(MatchState& state, MatchCommand cmd);
bool contains_id(const std::vector<int>& ids, int id) noexcept;
bool is_priority_phase(const MatchState& state) noexcept;
bool is_in_priority_window(const MatchState& state) noexcept;
void try_finish_mulligan(MatchState& state) noexcept;

// match_queries.cpp
const CardDef* resolve_permanent_def(const Permanent& perm, const CardCatalog& catalog,
									 std::optional<CardDef>& transformed_buf);
bool is_valid_phase(Phase phase) noexcept;
bool is_valid_auto_pass_mode(AutoPassMode mode) noexcept;
bool set_phase_stop_impl(MatchState& state, int player, Phase phase, bool own_turn, bool enabled);
bool set_auto_pass_mode_impl(MatchState& state, int player, AutoPassMode mode);
int saga_max_chapter(const CardDef& def) noexcept;
const SagaChapterDef* find_saga_chapter(const CardDef& def, int chapter) noexcept;
bool has_pending_saga_chapter(const MatchState& state, int permanent_id) noexcept;
PendingTrigger make_saga_pending_trigger(const Permanent& perm, const SagaChapterDef& ch);
std::vector<SpellEffect> mode_effects(const CardDef& def, int chosen_mode);
bool effects_contain_fight(std::span<const SpellEffect> eff_list) noexcept;
const SpellEffect* primary_targeted_effect_in_list(std::span<const SpellEffect> eff_list) noexcept;
bool has_slot_for_token_with_sac(const MatchState& state, const CardCatalog& catalog, int player,
								 std::string_view token_card_id,
								 const AdditionalCostDef* add_cost) noexcept;
bool sacrifice_frees_creature_slot(const MatchState& state, const CardCatalog& catalog, int player,
								   const AdditionalCostDef& add_cost) noexcept;
int count_friendly_creatures(const MatchState& state, const CardCatalog& catalog,
							 int player) noexcept;
bool is_basic_land_card(const CardDef& def) noexcept;
bool card_effects_contain_fight(const CardDef& card) noexcept;
EffectTarget resolve_effect_target(const SpellEffect& effect) noexcept;
bool is_aura_card(const CardDef& card) noexcept;
bool is_equipment_card(const CardDef& card) noexcept;
bool is_support_card(const CardDef& card) noexcept;
bool is_targetable_permanent_by(const MatchState& state, const CardCatalog& catalog, int controller,
								const Permanent& perm,
								const CardDef* source_def = nullptr) noexcept;
const EmblemDef* find_emblem(const MatchState& state, int player,
							 std::string_view emblem_id) noexcept;
std::string trigger_source_label(const MatchState& state, const CardCatalog& catalog,
								 int controller, const std::string& source_card_id);
bool static_buff_applies(const StaticBuffDef& buff, int source_controller, int source_instance_id,
						 const Permanent& target, const CardDef& target_def) noexcept;
const SpellEffect* primary_targeted_effect(const std::vector<SpellEffect>& multi) noexcept;
SpellEffect aura_target_effect(const CardDef& card) noexcept;

// match_mana.cpp
bool undo_last_land_tap_impl(MatchState& state, const CardCatalog& catalog, int player,
							 bool record_cmd);
bool undo_all_manual_land_taps_impl(MatchState& state, const CardCatalog& catalog, int player);
std::array<int, mana_color_count>
compute_future_demand(const MatchState& state, const CardCatalog& catalog, int player) noexcept;
bool assign_colored_deficits(std::vector<MultiColorLandOption>& lands,
							 std::array<int, mana_color_count>& deficits,
							 std::vector<PlannedLandTap>& out_chosen, int& nodes_remaining);
bool assign_colored_deficits_with_fallback(std::vector<MultiColorLandOption>& lands,
										   std::array<int, mana_color_count>& deficits,
										   const std::array<int, mana_color_count>& future_demand,
										   std::span<const std::uint8_t> has_utility_ability,
										   std::vector<PlannedLandTap>& out_chosen,
										   int& nodes_remaining);
bool can_pay_cost_with_pool_and_lands(const ManaPool& pool,
									  const std::vector<MultiColorLandOption>& base_lands,
									  int excluded_land_id, const ManaCost& cost);
bool can_afford_with_open_mana(const MatchState& state, const CardCatalog& catalog, int player,
							   const ManaCost& cost, int exclude_perm_id = 0,
							   bool exclude_tap = false, bool exclude_sac = false,
							   int max_creature_sacs = std::numeric_limits<int>::max());
std::optional<std::vector<PlannedLandTap>> plan_auto_tap_detailed(const MatchState& state,
																  const CardCatalog& catalog,
																  int player, const ManaCost& cost,
																  int exclude_land_id = 0);
struct ConvokePlan
{
	std::vector<PlannedLandTap> lands{};
	std::vector<int> convoked_perm_ids{};
	std::array<int, mana_color_count> convoke_colored_paid{};
	int convoke_generic_paid = 0;
};
std::optional<ConvokePlan> plan_auto_tap_with_convoke(const MatchState& state,
													  const CardCatalog& catalog, int player,
													  const ManaCost& cost,
													  std::span<const int> convoke_perm_ids,
													  int exclude_land_id = 0);
ManaCost effective_cast_cost_with_base(const MatchState& state, const CardCatalog& catalog,
									   int player, const ManaCost& base_cost, const Target& target,
									   const Target& secondary_target, int chosen_x,
									   const CardDef* card = nullptr) noexcept;

struct CandidateCastCostOptions
{
	std::optional<std::size_t> excluded_gy_index{};
	bool check_token_slots = true;
	bool use_min_x = false;
	bool skip_empty_effect_list = false;
	bool non_spell_min_x = false;
};

template <typename Callback>
bool for_each_candidate_cast_cost(const MatchState& state, const CardCatalog& catalog, int player,
								  const CardDef& def, const ManaCost& base_cost,
								  const CandidateCastCostOptions& opts, Callback&& callback)
{
	if (is_aura_card(def))
	{
		const SpellEffect aura_eff = aura_target_effect(def);
		const std::vector<Target> targets =
			legal_targets_for_effect(state, catalog, player, aura_eff, &def);
		for (const Target& t : targets)
		{
			const ManaCost total =
				effective_cast_cost_with_base(state, catalog, player, base_cost, t, {}, 0, &def);
			if (callback(total, t, Target{}, false))
			{
				return true;
			}
		}
		return false;
	}

	auto visit_effect_list = [&](std::span<const SpellEffect> eff_list, int mode_idx) -> bool
	{
		if (opts.skip_empty_effect_list && eff_list.empty())
		{
			return false;
		}
		if (opts.check_token_slots)
		{
			for (const SpellEffect& eff : eff_list)
			{
				if (eff.kind == EffectKind::create_tokens &&
					!has_slot_for_token_with_sac(state, catalog, player, eff.token_card_id,
												 &def.additional_cost))
				{
					return false;
				}
			}
		}
		const bool eff_uses_x =
			def.has_x_cost && std::any_of(eff_list.begin(), eff_list.end(),
										  [](const SpellEffect& e) noexcept { return e.use_x; });
		const int eff_min_x = (opts.use_min_x && eff_uses_x) ? 1 : 0;

		if (effects_contain_fight(eff_list))
		{
			const std::vector<Target> primaries =
				(mode_idx >= 0) ? legal_targets_for_mode(state, catalog, player, def, mode_idx)
								: legal_targets_for_card(state, catalog, player, def);
			for (const Target& t1 : primaries)
			{
				const std::vector<Target> secondaries =
					(mode_idx >= 0)
						? legal_secondary_targets_for_mode(state, catalog, player, def, mode_idx,
														   t1)
						: legal_secondary_targets_for_card(state, catalog, player, def, t1);
				for (const Target& t2 : secondaries)
				{
					const ManaCost total = effective_cast_cost_with_base(
						state, catalog, player, base_cost, t1, t2, eff_min_x, &def);
					if (callback(total, t1, t2, eff_uses_x))
					{
						return true;
					}
				}
			}
			return false;
		}

		const SpellEffect* primary = primary_targeted_effect_in_list(eff_list);
		if (primary != nullptr && effect_requires_target(*primary))
		{
			const PlayerState& ps = state.players[static_cast<std::size_t>(player)];
			const std::vector<Target> targets =
				legal_targets_for_effect(state, catalog, player, *primary, &def);
			for (const Target& t : targets)
			{
				if (opts.excluded_gy_index.has_value() && t.kind == TargetKind::graveyard_card &&
					find_graveyard_index_by_target(ps, t.id) == opts.excluded_gy_index)
				{
					continue;
				}
				const ManaCost total = effective_cast_cost_with_base(
					state, catalog, player, base_cost, t, {}, eff_min_x, &def);
				if (callback(total, t, Target{}, eff_uses_x))
				{
					return true;
				}
			}
			return false;
		}

		const ManaCost total = effective_cast_cost_with_base(state, catalog, player, base_cost, {},
															 {}, eff_min_x, &def);
		return callback(total, Target{}, Target{}, eff_uses_x);
	};

	if (def.type == CardType::sorcery || def.type == CardType::instant)
	{
		if (!def.modal_options.empty())
		{
			for (std::size_t m = 0; m < def.modal_options.size(); ++m)
			{
				if (visit_effect_list(def.modal_options[m].effects, static_cast<int>(m)))
				{
					return true;
				}
			}
			return false;
		}
		return visit_effect_list(def.effects, -1);
	}

	const int min_x = (opts.non_spell_min_x && def.has_x_cost) ? 1 : 0;
	const ManaCost total =
		effective_cast_cost_with_base(state, catalog, player, base_cost, {}, {}, min_x, &def);
	return callback(total, Target{}, Target{}, false);
}

// match_targeting.cpp
bool is_valid_effect_target_for_resolution(const MatchState& state, const CardCatalog& catalog,
										   int controller, const SpellEffect& effect,
										   const Target& target,
										   std::string_view expected_target_card_id,
										   const CardDef* source_def = nullptr) noexcept;
bool has_legal_effect_target(const MatchState& state, const CardCatalog& catalog, int controller,
							 const SpellEffect& effect,
							 const CardDef* source_def = nullptr) noexcept;

// match_effects.cpp
void collect_emblem_triggers_for_player(const MatchState& state, int player, TriggerEvent event,
										std::vector<TriggerSource>& out_triggers);
void collect_emblem_triggers_any_creature_dies(const MatchState& state,
											   std::vector<TriggerSource>& out_triggers);
bool should_exile_instead_of_graveyard(const MatchState& state, const CardCatalog& catalog,
									   int owner, int departing_perm_id = 0) noexcept;
bool move_card_to_graveyard(MatchState& state, const CardCatalog& catalog, int owner,
							std::string card_id, int departing_perm_id = 0);
int apply_token_replacements(const MatchState& state, const CardCatalog& catalog, int controller,
							 int base_amount) noexcept;
Permanent* enter_battlefield(MatchState& state, const CardCatalog& catalog, int controller,
							 const CardDef& def, const EnterBattlefieldOptions& opts,
							 std::vector<TriggerSource>& out_triggers);
int apply_non_shield_damage_prevention(MatchState& state, const CardCatalog& catalog,
									   int target_perm_id, int amount, const CardDef* source_def,
									   bool is_combat_damage);
DamageResult apply_damage_to_player(MatchState& state, int target_player, int dealer_player,
									int amount, bool is_combat_damage);
DamageResult apply_damage_to_permanent(MatchState& state, const CardCatalog& catalog,
									   int target_perm_id, int dealer_player, int amount,
									   const CardDef* source_def, bool is_deathtouch,
									   bool is_combat_damage);
bool remove_permanent_from_battlefield(
	MatchState& state, const CardCatalog& catalog, int perm_id, LeaveReason reason,
	std::vector<TriggerSource>& out_triggers, const char* log_suffix = nullptr,
	const std::vector<TriggerSource>* precomputed_watchers = nullptr);
void collect_event_triggers_for_player(const MatchState& state, const CardCatalog& catalog,
									   int player, TriggerEvent event,
									   std::vector<TriggerSource>& out_triggers);
void collect_any_creature_dies_triggers(const MatchState& state, const CardCatalog& catalog,
										std::vector<TriggerSource>& out_triggers);
void collect_other_creature_enters_triggers(const MatchState& state, const CardCatalog& catalog,
											int controller, int entered_instance_id,
											std::vector<TriggerSource>& out_triggers);
void collect_land_enters_triggers(const MatchState& state, const CardCatalog& catalog,
								  int controller, const std::string& land_card_id,
								  int land_instance_id, std::vector<TriggerSource>& out_triggers);
const SpellEffect* pending_trigger_target_effect(const PendingTrigger& trigger) noexcept;
void emit_post_blocker_triggers(MatchState& state, const CardCatalog& catalog);
void grant_life(MatchState& state, const CardCatalog& catalog, int player, int amount,
				std::vector<TriggerSource>& out_triggers);
void enqueue_triggers(MatchState& state, const CardCatalog& catalog,
					  const std::vector<TriggerSource>& sources);
void flush_pending_triggers(MatchState& state, const CardCatalog& catalog, bool pushed_any = false);
bool has_mid_resolution_choice(const MatchState& state) noexcept;
void reconcile_pending_sacrifice_after_sba(MatchState& state, const CardCatalog& catalog);
void execute_effect(MatchState& state, const CardCatalog& catalog, int controller,
					const SpellEffect& effect, const Target& target, int source_permanent_id,
					const std::string& source_label, std::vector<TriggerSource>& out_triggers,
					const std::string& target_card_id = {}, const Target& secondary_target = {},
					const CardDef* source_def = nullptr);
EffectSequenceResult resolve_effect_sequence(MatchState& state, const CardCatalog& catalog,
											 const std::vector<SpellEffect>& eff_list,
											 const EffectResolutionContext& ctx,
											 std::vector<TriggerSource>& out_triggers);

// match_stack.cpp
void move_spell_to_post_stack_zone(MatchState& state, const CardCatalog& catalog,
								   const StackItem& item, bool resolved_adventure = false);
void move_spell_to_post_stack_zone_move(MatchState& state, const CardCatalog& catalog,
										StackItem& item, bool resolved_adventure = false);
void resolve_top_stack_item(MatchState& state, const CardCatalog& catalog);
void advance_active_player_sagas(MatchState& state, const CardCatalog& catalog);
void finish_cleanup_and_start_next_turn(MatchState& state, const CardCatalog& catalog);

// Reusable scratch storage for preview_combat_outcomes_with_snapshot() to avoid
// per-candidate heap allocations during AI combat search.
struct CombatPreviewScratch
{
	struct SimCreature
	{
		int instance_id = 0;
		int power = 0;
		int toughness = 0;
		int damage = 0;
		bool dt_marked = false;
		KeywordFlags keywords{};
		bool dealt_fs = false;
		bool dead = false;
		int pending_damage = 0;
		bool pending_dt = false;
		int shield_counters = 0;
		int prevent_next_damage = 0;
	};

	struct AttackerGroup
	{
		std::size_t result_index = 0;
		int attacker_id = 0;
		bool was_blocked = false;
		std::array<int, 2> inline_blockers{};
		std::size_t inline_blocker_count = 0;
		std::vector<int> overflow_blockers{};

		void add_blocker(int id)
		{
			if (!this->overflow_blockers.empty())
			{
				this->overflow_blockers.push_back(id);
				return;
			}
			if (this->inline_blocker_count < this->inline_blockers.size())
			{
				this->inline_blockers[this->inline_blocker_count++] = id;
				return;
			}
			this->overflow_blockers.assign(this->inline_blockers.begin(),
										   this->inline_blockers.end());
			this->overflow_blockers.push_back(id);
		}

		std::span<const int> blocker_ids() const noexcept
		{
			if (!this->overflow_blockers.empty())
			{
				return this->overflow_blockers;
			}
			return {this->inline_blockers.data(), this->inline_blocker_count};
		}
	};

	struct PreventionPool
	{
		int holder_id = 0;
		int controller = 0;
		int attached_host_id = 0;
		int amount = 0;
		bool self_only = false;
		bool controller_only = false;
	};

	struct PendingLifelink
	{
		int target_id = 0;
		std::size_t result_index = 0;
		bool is_attacker = false;
		int amount = 0;
	};

	struct PreviewPlayerHit
	{
		std::size_t result_index = 0;
		int amount = 0;
		bool trample = false;
		bool lifelink = false;
	};

	std::vector<SimCreature> sim_creatures;
	std::vector<AttackerGroup> groups;
	std::vector<int> dead_ids;
	std::vector<SimCreature*> alive_blks;
	std::vector<PreventionPool> prevention_pools;
	std::vector<PendingLifelink> pending_lifelink;
	std::vector<int> shield_absorbed_ids;
	std::vector<PreviewPlayerHit> player_hits;
	BattlefieldSnapshot rebuilt_snap;

	void reset() noexcept
	{
		this->sim_creatures.clear();
		this->groups.clear();
		this->dead_ids.clear();
		this->alive_blks.clear();
		this->prevention_pools.clear();
		this->pending_lifelink.clear();
		this->shield_absorbed_ids.clear();
		this->player_hits.clear();
		this->rebuilt_snap.overflow_entries.clear();
		this->rebuilt_snap.transformed_defs.clear();
		this->rebuilt_snap.entry_count = 0;
	}
};

// match_combat_sba.cpp
void run_state_based_actions_collect_triggers(MatchState& state, const CardCatalog& catalog,
											  std::vector<TriggerSource>& out_triggers);
void preview_combat_outcomes_with_snapshot(
	const MatchState& state, const BattlefieldSnapshot& initial_snap, const CardCatalog& catalog,
	std::span<const int> attackers, std::span<const BlockAssignment> blocks,
	std::vector<CombatOutcomePreview>& out_results, CombatPreviewScratch& scratch);
void preview_combat_outcomes_with_snapshot(const MatchState& state,
										   const BattlefieldSnapshot& initial_snap,
										   const CardCatalog& catalog,
										   std::span<const int> attackers,
										   std::span<const BlockAssignment> blocks,
										   std::vector<CombatOutcomePreview>& out_results);
void resolve_combat_damage_step(MatchState& state, const CardCatalog& catalog,
								bool first_strike_step);
bool any_combat_creature_has_first_strike(const MatchState& state,
										  const CardCatalog& catalog) noexcept;
bool active_player_has_attacker(const MatchState& state, const CardCatalog& catalog) noexcept;
bool defender_has_legal_blocker(const MatchState& state, const CardCatalog& catalog) noexcept;
} // namespace manaclub::rules::internal
