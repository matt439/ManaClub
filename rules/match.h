#pragma once

#include "rules/card.h"
#include "rules/catalog.h"
#include "rules/mana.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::rules
{
	enum class Phase : std::uint8_t
	{
		mulligan,
		untap,
		upkeep,
		draw,
		main_1,
		combat_attackers,
		combat_blockers,
		combat_first_strike_damage,
		combat_damage,
		main_2,
		end,
		cleanup,
	};

	std::string_view to_string(Phase phase) noexcept;

	enum class DuelModifier : std::uint8_t
	{
		none,
		pauper,
		singleton,
		turbo_mana,
		fast_start,
		emblem_power,
		emblem_draw,
	};

	std::string_view to_string(DuelModifier modifier) noexcept;
	DuelModifier parse_duel_modifier(std::string_view text);

	enum class TargetKind : std::uint8_t
	{
		none,
		player,
		permanent,
		stack_item,
		graveyard_card,
	};

	struct Target
	{
		TargetKind kind = TargetKind::none;
		int id = -1;

		bool operator==(const Target& other) const = default;
	};

	struct CastOptions
	{
		Target target{};
		Target secondary_target{};
		int chosen_x = 0;
		int chosen_mode = -1;
		int additional_cost_perm_id = 0;
		std::optional<std::size_t> additional_cost_hand_index;
	};

	enum class StackItemKind : std::uint8_t
	{
		spell,
		triggered_ability,
		activated_ability,
	};

	struct StackItem
	{
		int stack_id = 0;
		std::string card_id;
		int controller = 0;
		Target target;
		Target secondary_target;
		StackItemKind kind = StackItemKind::spell;
		TriggerEvent trigger_event = TriggerEvent::when_enters;
		SpellEffect trigger_effect;
		int source_permanent_id = 0;
		int ability_index = -1;
		std::string target_card_id;
		std::vector<SpellEffect> extra_effects;
		int chosen_x = 0;
		int chosen_mode = -1;
		bool from_flashback = false;
		int saga_chapter = 0;
	};

	struct PendingScry
	{
		int player = 0;
		std::vector<std::string> cards;
		std::vector<SpellEffect> after_effects;
		Target after_target{};
		Target after_secondary_target{};
		int after_source_permanent_id = 0;
		std::string after_source_label;
		std::string after_target_card_id;
	};

	struct PendingDiscard
	{
		int player = 0;
		int remaining = 0;
	};

	struct PendingSacrifice
	{
		int player = 0;
		int remaining = 0;
	};

	struct PendingLandFetch
	{
		int player = 0;
		std::vector<ManaColor> available_colors;
		std::vector<SpellEffect> after_effects{};
		Target after_target{};
		Target after_secondary_target{};
		int after_source_permanent_id = 0;
		std::string after_source_label{};
		std::string after_target_card_id{};
	};

	struct PendingTrigger
	{
		int controller = 0;
		std::string source_card_id;
		int source_permanent_id = 0;
		TriggerEvent event = TriggerEvent::when_enters;
		SpellEffect effect;
		int saga_chapter = 0;
		std::vector<SpellEffect> extra_effects;
	};

	inline constexpr int max_triggers_per_turn = 64;
	inline constexpr int max_tokens_per_effect = 20;
	inline constexpr int max_battlefield_permanents = 128;
	inline constexpr int default_max_creature_slots = 4;
	inline constexpr int default_max_support_slots = 4;

	struct BlockAssignment
	{
		int blocker_id = 0;
		int attacker_id = 0;

		bool operator==(const BlockAssignment& other) const = default;
	};

	struct CombatState
	{
		std::vector<int> attackers;
		std::vector<BlockAssignment> blocks;
		std::vector<int> blocked_attackers;
		std::vector<int> dealt_first_strike;
		bool attackers_declared = false;
		bool blockers_declared = false;
	};

	struct Permanent
	{
		int instance_id = 0;
		std::string card_id;
		int controller = 0;
		bool tapped = false;
		bool summoning_sick = true;
		bool is_token = false;
		int damage = 0;
		int plus_one_counters = 0;
		int temp_power = 0;
		int temp_toughness = 0;
		bool dealt_deathtouch_damage = false;
		int attached_to = 0;
		std::uint32_t activated_mask_this_turn = 0;
		int saga_lore_counters = 0;
		bool saga_final_chapter_queued = false;
	};

	struct PlayerState
	{
		int life = 20;
		std::vector<std::string> library;
		std::vector<std::string> hand;
		std::vector<std::string> graveyard;
		std::vector<int> graveyard_ids;
		std::vector<std::string> exile;
		ManaPool mana_pool;
		int lands_played_this_turn = 0;
		bool lost_by_empty_draw = false;
		int mulligans_taken = 0;
		bool mulligan_kept = false;
		int bottom_cards_needed = 0;
		std::vector<int> manual_tapped_lands;
		std::vector<ManaColor> manual_tapped_colors;
	};

	struct MatchState
	{
		std::array<PlayerState, 2> players;
		std::vector<Permanent> battlefield;
		std::vector<StackItem> stack;
		std::vector<PendingTrigger> pending_triggers;
		std::optional<PendingScry> pending_scry;
		std::optional<PendingDiscard> pending_discard;
		std::optional<PendingSacrifice> pending_sacrifice;
		std::optional<PendingLandFetch> pending_land_fetch;
		CombatState combat;
		int active_player = 0;
		int priority_player = 0;
		int consecutive_passes = 0;
		int starting_player = 0;
		int turn_number = 1;
		Phase phase = Phase::main_1;
		std::optional<int> winner;
		bool is_draw = false;
		std::uint64_t rng_state = 0;
		int next_instance_id = 1;
		int next_stack_id = 1;
		int triggers_queued_this_turn = 0;
		int max_creature_slots = default_max_creature_slots;
		int max_support_slots = default_max_support_slots;
		DuelModifier modifier = DuelModifier::none;
		std::array<int, 2> total_damage_dealt{ 0, 0 };
		std::array<int, 2> total_spells_cast{ 0, 0 };
		std::array<int, 2> total_creatures_summoned{ 0, 0 };
		std::array<int, 2> total_cyclings{ 0, 0 };
		std::array<int, 2> total_flashbacks{ 0, 0 };
		std::array<int, 2> total_saga_chapters{ 0, 0 };
		bool record_log = true;
		std::vector<std::string> action_log;
	};

	// Copies simulation state from `src` into `dst` without copying action_log,
	// sets dst.record_log = false, and preserves vector capacities on `dst`.
	void copy_for_sim(const MatchState& src, MatchState& dst);

	// Starts a deterministic match: shuffles both decks with `seed`, deals
	// opening hands of 7 cards, and starts player 0 at turn 1 main_1 (skipping
	// mulligan and the opening draw as in authentic Magic).
	MatchState create_match(
		const std::vector<std::string>& deck_0,
		const std::vector<std::string>& deck_1,
		std::uint64_t seed,
		int max_creature_slots = default_max_creature_slots,
		int max_support_slots = default_max_support_slots,
		DuelModifier modifier = DuelModifier::none);

	// Starts a deterministic match in Phase::mulligan so both players perform
	// London Mulligan decisions before turn 1 main_1 begins.
	MatchState create_match_with_mulligan(
		const std::vector<std::string>& deck_0,
		const std::vector<std::string>& deck_1,
		std::uint64_t seed,
		int starting_player = 0,
		int max_creature_slots = default_max_creature_slots,
		int max_support_slots = default_max_support_slots,
		DuelModifier modifier = DuelModifier::none);

	struct PuzzlePermanentSpec
	{
		std::string card_id;
		bool tapped = false;
		bool summoning_sick = false;
		bool is_token = false;
		int plus_one_counters = 0;
		int damage = 0;
		std::vector<std::string> attached_card_ids;
	};

	struct PuzzleSideSpec
	{
		int life = 20;
		std::vector<std::string> hand;
		std::vector<PuzzlePermanentSpec> battlefield;
		std::vector<std::string> graveyard;
		std::vector<std::string> library;
	};

	struct PuzzleSpec
	{
		PuzzleSideSpec player;
		PuzzleSideSpec opponent;
		Phase starting_phase = Phase::main_1;
		int active_player = 0;
		int turn_number = 1;
		int max_creature_slots = default_max_creature_slots;
		int max_support_slots = default_max_support_slots;
		DuelModifier modifier = DuelModifier::none;
		std::uint64_t seed = 1;
	};

	// Constructs a deterministic fixed-board match with zero shuffling.
	MatchState create_puzzle_match(const PuzzleSpec& spec);

	struct CombatOutcomePreview
	{
		int attacker_id = 0;
		std::vector<int> blocker_ids;
		bool attacker_dies = false;
		std::vector<int> dead_blocker_ids;
		int trample_damage_to_player = 0;
		int unblocked_damage_to_player = 0;
		int attacker_lifelink_gain = 0;
		int blocker_lifelink_gain = 0;
	};

	// Deterministic combat outcome preview honoring first strike, double strike,
	// deathtouch, trample, lifelink, and indestructible.
	std::vector<CombatOutcomePreview> preview_combat_outcomes(
		const MatchState& state,
		const CardCatalog& catalog,
		std::span<const int> attackers,
		std::span<const BlockAssignment> blocks);

	// Queries
	bool match_over(const MatchState& state) noexcept;
	const Permanent* find_permanent(const MatchState& state, int instance_id) noexcept;
	Permanent* find_permanent(MatchState& state, int instance_id) noexcept;
	std::optional<std::size_t> find_graveyard_target_index(
		const MatchState& state,
		int player,
		int target_id) noexcept;
	struct EffectiveStats
	{
		int power = 0;
		int toughness = 0;
		KeywordFlags keywords{};
	};

	int effective_power(const Permanent& perm, const CardDef& def) noexcept;
	int effective_toughness(const Permanent& perm, const CardDef& def) noexcept;
	EffectiveStats effective_stats(
		const MatchState& state,
		const Permanent& perm,
		const CardCatalog& catalog) noexcept;
	int effective_power(
		const MatchState& state,
		const Permanent& perm,
		const CardCatalog& catalog) noexcept;
	int effective_toughness(
		const MatchState& state,
		const Permanent& perm,
		const CardCatalog& catalog) noexcept;
	KeywordFlags effective_keywords(
		const MatchState& state,
		const Permanent& perm,
		const CardCatalog& catalog) noexcept;
	int effective_ward_cost(
		const MatchState& state,
		const Permanent& perm,
		const CardCatalog& catalog) noexcept;
	ManaCost effective_cast_cost(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		const CardDef& card,
		const Target& target,
		const Target& secondary_target = {}) noexcept;
	ManaCost effective_ability_cost(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		const ActivatedAbilityDef& ability,
		const Target& target) noexcept;

	int occupied_creature_slots(
		const MatchState& state,
		const CardCatalog& catalog,
		int player) noexcept;
	int occupied_support_slots(
		const MatchState& state,
		const CardCatalog& catalog,
		int player) noexcept;
	bool has_token_stack(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		std::string_view token_card_id) noexcept;
	bool has_slot_for_creature(
		const MatchState& state,
		const CardCatalog& catalog,
		int player) noexcept;
	bool has_slot_for_support(
		const MatchState& state,
		const CardCatalog& catalog,
		int player) noexcept;
	bool has_slot_for_token(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		std::string_view token_card_id) noexcept;

	bool needs_attacker_declaration(const MatchState& state) noexcept;
	bool needs_blocker_declaration(const MatchState& state) noexcept;
	bool needs_cleanup_discard(const MatchState& state) noexcept;
	bool needs_trigger_target(const MatchState& state) noexcept;
	bool needs_scry_choice(const MatchState& state) noexcept;
	bool needs_forced_discard(const MatchState& state) noexcept;
	bool needs_forced_sacrifice(const MatchState& state) noexcept;
	bool needs_land_fetch(const MatchState& state) noexcept;

	bool resolve_scry_choice(
		MatchState& state,
		const CardCatalog& catalog,
		int player,
		bool put_on_bottom);
	bool resolve_forced_discard(
		MatchState& state,
		const CardCatalog& catalog,
		int player,
		std::size_t hand_index);
	bool resolve_forced_sacrifice(
		MatchState& state,
		const CardCatalog& catalog,
		int player,
		int permanent_id);
	bool resolve_land_fetch(
		MatchState& state,
		const CardCatalog& catalog,
		int player,
		ManaColor color);

	bool can_attack(
		const MatchState& state,
		const Permanent& perm,
		const CardCatalog& catalog) noexcept;
	bool can_block(
		const MatchState& state,
		const Permanent& blocker,
		const Permanent& attacker,
		const CardCatalog& catalog) noexcept;

	bool effect_requires_target(EffectKind kind) noexcept;
	bool effect_requires_target(const SpellEffect& effect) noexcept;
	bool is_valid_effect_target(
		const MatchState& state,
		const CardCatalog& catalog,
		int controller,
		const SpellEffect& effect,
		const Target& target) noexcept;
	std::vector<Target> legal_targets_for_effect(
		const MatchState& state,
		const CardCatalog& catalog,
		int controller,
		const SpellEffect& effect);
	bool is_valid_target(
		const MatchState& state,
		const CardCatalog& catalog,
		const CardDef& card,
		const Target& target) noexcept;
	bool is_valid_target(
		const MatchState& state,
		const CardCatalog& catalog,
		int controller,
		const CardDef& card,
		const Target& target) noexcept;
	std::vector<Target> legal_targets_for_card(
		const MatchState& state,
		const CardCatalog& catalog,
		const CardDef& card);
	std::vector<Target> legal_targets_for_card(
		const MatchState& state,
		const CardCatalog& catalog,
		int controller,
		const CardDef& card);
	bool spell_requires_secondary_target(const CardDef& card) noexcept;
	bool is_valid_secondary_target(
		const MatchState& state,
		const CardCatalog& catalog,
		int controller,
		const CardDef& card,
		const Target& primary_target,
		const Target& secondary_target) noexcept;
	std::vector<Target> legal_secondary_targets_for_card(
		const MatchState& state,
		const CardCatalog& catalog,
		int controller,
		const CardDef& card,
		const Target& primary_target);
	std::vector<Target> legal_targets_for_pending_trigger(
		const MatchState& state,
		const CardCatalog& catalog,
		const PendingTrigger& trigger);
	bool choose_trigger_target(
		MatchState& state,
		const CardCatalog& catalog,
		int player,
		Target target);

	// London Mulligan
	bool mulligan_hand(MatchState& state, int player);
	bool keep_hand(MatchState& state, int player);
	bool put_hand_card_on_bottom(MatchState& state, int player, std::size_t hand_index);

	// Library draw & turn untap
	bool draw_card(MatchState& state, int player);
	void untap_step(MatchState& state, int player);

	// Mana tapping, undo, and auto-tap planning
	bool tap_land_for_mana(
		MatchState& state,
		const CardCatalog& catalog,
		int player,
		int permanent_id,
		std::optional<ManaColor> chosen_color = std::nullopt);
	bool undo_last_land_tap(
		MatchState& state,
		const CardCatalog& catalog,
		int player);
	void undo_all_manual_land_taps(
		MatchState& state,
		const CardCatalog& catalog,
		int player);
	std::optional<std::vector<int>> plan_auto_tap(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		const ManaCost& cost);

	// Lands & spells
	bool can_play_land(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		std::size_t hand_index) noexcept;
	bool play_land(
		MatchState& state,
		int player,
		std::size_t hand_index,
		const CardDef& def);
	std::vector<Target> legal_targets_for_mode(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		const CardDef& def,
		int mode_index);
	int max_affordable_x(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		std::size_t hand_index,
		const Target& target = {},
		bool is_flashback = false,
		const Target& secondary_target = {}) noexcept;
	bool can_cast_card(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		std::size_t hand_index) noexcept;
	bool cast_spell(
		MatchState& state,
		const CardCatalog& catalog,
		int player,
		std::size_t hand_index,
		const CastOptions& options);
	bool cast_spell(
		MatchState& state,
		const CardCatalog& catalog,
		int player,
		std::size_t hand_index,
		Target target = {},
		Target secondary_target = {});
	bool can_cycle_card(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		std::size_t hand_index) noexcept;
	bool cycle_card(
		MatchState& state,
		const CardCatalog& catalog,
		int player,
		std::size_t hand_index);
	bool can_cast_flashback(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		std::size_t graveyard_index) noexcept;
	bool cast_flashback(
		MatchState& state,
		const CardCatalog& catalog,
		int player,
		std::size_t graveyard_index,
		const CastOptions& options = {});
	bool can_activate_equip(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		int equipment_perm_id,
		int target_perm_id) noexcept;
	bool activate_equip(
		MatchState& state,
		const CardCatalog& catalog,
		int player,
		int equipment_perm_id,
		int target_perm_id);
	bool can_activate_ability(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		int perm_id,
		std::size_t ability_index) noexcept;
	std::vector<Target> legal_targets_for_ability(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		int perm_id,
		std::size_t ability_index);
	bool activate_ability(
		MatchState& state,
		const CardCatalog& catalog,
		int player,
		int perm_id,
		std::size_t ability_index,
		Target target = {});

	// Combat
	bool declare_attackers(
		MatchState& state,
		const CardCatalog& catalog,
		int player,
		std::span<const int> attacker_ids);
	bool declare_blockers(
		MatchState& state,
		const CardCatalog& catalog,
		int player,
		std::span<const BlockAssignment> blocks);

	// Priority, phase progression & cleanup discard
	bool discard_card(
		MatchState& state,
		const CardCatalog& catalog,
		int player,
		std::size_t hand_index);
	bool pass_priority(
		MatchState& state,
		const CardCatalog& catalog,
		int player);

	// State-based actions
	void check_state_based_actions(MatchState& state);
	void check_state_based_actions(MatchState& state, const CardCatalog& catalog);

	// Smart auto-pass queries
	bool has_any_legal_priority_action(
		const MatchState& state,
		const CardCatalog& catalog,
		int player);
	bool should_auto_pass(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		bool full_control);
}
