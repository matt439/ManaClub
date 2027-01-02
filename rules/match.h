#pragma once

#include "rules/card.h"
#include "rules/catalog.h"
#include "rules/events.h"
#include "rules/mana.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace manaclub::rules
{
std::string_view to_string(Phase phase) noexcept;

enum class AutoPassMode : std::uint8_t
{
	smart_auto,
	hold_priority_once,
	pass_to_end,
};

std::string_view to_string(AutoPassMode mode) noexcept;
AutoPassMode parse_auto_pass_mode(std::string_view text);

struct PhaseStopMask
{
	std::uint16_t my_turn_stops = 0;
	std::uint16_t opp_turn_stops = 0;

	static constexpr std::uint16_t bit(Phase phase) noexcept
	{
		const auto idx = static_cast<unsigned>(phase);
		return idx < 16u ? static_cast<std::uint16_t>(std::uint16_t{1} << idx) : std::uint16_t{0};
	}

	constexpr bool has_stop(Phase phase, bool own_turn) const noexcept
	{
		const std::uint16_t mask = own_turn ? this->my_turn_stops : this->opp_turn_stops;
		return (mask & bit(phase)) != 0;
	}

	constexpr void set_stop(Phase phase, bool own_turn, bool enabled) noexcept
	{
		std::uint16_t& mask = own_turn ? this->my_turn_stops : this->opp_turn_stops;
		if (enabled)
		{
			mask = static_cast<std::uint16_t>(mask | bit(phase));
		}
		else
		{
			mask = static_cast<std::uint16_t>(mask & ~bit(phase));
		}
	}

	constexpr void toggle_stop(Phase phase, bool own_turn) noexcept
	{
		std::uint16_t& mask = own_turn ? this->my_turn_stops : this->opp_turn_stops;
		mask = static_cast<std::uint16_t>(mask ^ bit(phase));
	}

	constexpr void clear() noexcept
	{
		this->my_turn_stops = 0;
		this->opp_turn_stops = 0;
	}

	bool operator==(const PhaseStopMask& other) const = default;
};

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

enum class ModifierFlag : std::uint8_t
{
	pauper = 0,
	singleton = 1,
	turbo_mana = 2,
	fast_start = 3,
	emblem_power = 4,
	emblem_draw = 5,
	peasant = 6,
	tribal = 7,
};

std::string_view to_string(ModifierFlag flag) noexcept;
ModifierFlag parse_modifier_flag(std::string_view text);

struct ModifierFlags
{
	std::uint32_t bits = 0;

	static constexpr std::uint32_t mask(ModifierFlag flag) noexcept
	{
		return std::uint32_t{1} << static_cast<std::uint32_t>(flag);
	}

	static constexpr std::uint32_t mask(DuelModifier modifier) noexcept
	{
		switch (modifier)
		{
		case DuelModifier::none:
			return 0;
		case DuelModifier::pauper:
			return mask(ModifierFlag::pauper);
		case DuelModifier::singleton:
			return mask(ModifierFlag::singleton);
		case DuelModifier::turbo_mana:
			return mask(ModifierFlag::turbo_mana);
		case DuelModifier::fast_start:
			return mask(ModifierFlag::fast_start);
		case DuelModifier::emblem_power:
			return mask(ModifierFlag::emblem_power);
		case DuelModifier::emblem_draw:
			return mask(ModifierFlag::emblem_draw);
		}
		return 0;
	}

	static constexpr ModifierFlags from_modifier(DuelModifier modifier) noexcept
	{
		return ModifierFlags{mask(modifier)};
	}

	constexpr void add(ModifierFlag flag) noexcept
	{
		this->bits |= mask(flag);
	}

	constexpr void add(DuelModifier modifier) noexcept
	{
		this->bits |= mask(modifier);
	}

	constexpr void remove(ModifierFlag flag) noexcept
	{
		this->bits &= ~mask(flag);
	}

	constexpr void toggle(ModifierFlag flag) noexcept
	{
		this->bits ^= mask(flag);
	}

	constexpr void clear() noexcept
	{
		this->bits = 0;
	}

	constexpr bool has(ModifierFlag flag) const noexcept
	{
		return (this->bits & mask(flag)) != 0;
	}

	constexpr bool has(DuelModifier modifier) const noexcept
	{
		const std::uint32_t m = mask(modifier);
		return m == 0 ? this->empty() : (this->bits & m) != 0;
	}

	constexpr bool empty() const noexcept
	{
		return this->bits == 0;
	}

	constexpr int count() const noexcept
	{
		int n = 0;
		std::uint32_t b = this->bits;
		while (b != 0)
		{
			n += static_cast<int>(b & std::uint32_t{1});
			b >>= 1;
		}
		return n;
	}

	bool operator==(const ModifierFlags& other) const = default;
};

struct MatchSideOverrides
{
	std::optional<int> starting_life{};
	std::optional<int> starting_hand_size{};
	std::vector<EmblemDef> emblems{};

	bool operator==(const MatchSideOverrides& other) const = default;
};

struct MatchRuleOverrides
{
	std::array<MatchSideOverrides, 2> sides{};

	bool operator==(const MatchRuleOverrides& other) const = default;
};

enum class PuzzleGoal : std::uint8_t
{
	lethal,
	survive,
};

std::string_view to_string(PuzzleGoal goal) noexcept;
PuzzleGoal parse_puzzle_goal(std::string_view text);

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
	std::optional<std::size_t> additional_cost_hand_index{};
	bool kicked = false;
	bool cast_back_face = false;
	std::vector<std::size_t> delve_exile_indices{};
	std::vector<std::size_t> escape_exile_indices{};
	std::vector<int> convoke_perm_ids{};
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
	KeywordFlags source_keywords{};
	bool is_emblem_source = false;
	std::string source_label{};
	bool was_kicked = false;
	bool from_escape = false;
	bool cast_back_face = false;
	bool is_loyalty_ability = false;
	bool source_transformed = false;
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
	std::string source_card_id{};
	bool is_spell = false;
	KeywordFlags source_keywords{};
	bool defer_spell_move = false;
	std::string deferred_spell_card_id{};
	int deferred_spell_controller = 0;
	bool deferred_spell_from_flashback = false;
	bool deferred_spell_cast_back_face = false;
};

struct PendingDiscard
{
	int player = 0;
	int remaining = 0;
	std::vector<SpellEffect> after_effects{};
	Target after_target{};
	Target after_secondary_target{};
	int after_source_permanent_id = 0;
	std::string after_source_label{};
	std::string after_target_card_id{};
	std::string source_card_id{};
	bool is_spell = false;
	KeywordFlags source_keywords{};
	bool defer_spell_move = false;
	std::string deferred_spell_card_id{};
	int deferred_spell_controller = 0;
	bool deferred_spell_from_flashback = false;
	bool deferred_spell_cast_back_face = false;
};

struct PendingSacrifice
{
	int player = 0;
	int remaining = 0;
	std::vector<SpellEffect> after_effects{};
	Target after_target{};
	Target after_secondary_target{};
	int after_source_permanent_id = 0;
	std::string after_source_label{};
	std::string after_target_card_id{};
	std::string source_card_id{};
	bool is_spell = false;
	KeywordFlags source_keywords{};
	bool defer_spell_move = false;
	std::string deferred_spell_card_id{};
	int deferred_spell_controller = 0;
	bool deferred_spell_from_flashback = false;
	bool deferred_spell_cast_back_face = false;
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
	std::string source_card_id{};
	bool is_spell = false;
	KeywordFlags source_keywords{};
	bool defer_spell_move = false;
	std::string deferred_spell_card_id{};
	int deferred_spell_controller = 0;
	bool deferred_spell_from_flashback = false;
	bool deferred_spell_cast_back_face = false;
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
	KeywordFlags source_keywords{};
	bool is_emblem_source = false;
	std::string source_label{};
};

inline constexpr int max_triggers_per_turn = 64;
inline constexpr int max_tokens_per_effect = 20;
// Soft cap enforced when spawning tokens (non-token permanents may still
// enter open slots). Resume/invariant validation should use
// max_total_battlefield_permanents (matching k_max_battlefield_parse_items).
inline constexpr int max_battlefield_permanents = 128;
inline constexpr int max_total_battlefield_permanents = 1024;
inline constexpr int default_max_creature_slots = 4;
inline constexpr int default_max_support_slots = 4;
inline constexpr int default_max_ally_slots = 2;

struct AttackerTarget
{
	int attacker_id = 0;
	int ally_perm_id = 0;

	bool operator==(const AttackerTarget& other) const = default;
};

struct BlockAssignment
{
	int blocker_id = 0;
	int attacker_id = 0;

	bool operator==(const BlockAssignment& other) const = default;
};

enum class UndoActionKind : std::uint8_t
{
	tap_land,
	mana_ability,
	play_land,
};

std::string_view to_string(UndoActionKind kind) noexcept;

struct ManualManaTap
{
	int permanent_id = 0;
	std::vector<ManaColor> colors_added;
	int colorless_added = 0;
	bool was_land_tap = false;
	int ability_index = -1;
};

struct UndoAction
{
	UndoActionKind kind = UndoActionKind::tap_land;
	int permanent_id = 0;
	std::string card_id;
	std::size_t hand_index = 0;
	bool entered_tapped = false;
	bool prev_tapped = false;
	int ability_index = -1;
	std::uint32_t prev_activated_mask = 0;
	std::vector<int> auto_tapped_perm_ids;
	std::vector<ManaColor> colors_added;
	int colorless_added = 0;
	ManaPool prev_mana_pool{};
	int prev_consecutive_passes = 0;
	std::uint64_t rng_state_snapshot = 0;
	int turn_number = 0;
	Phase phase = Phase::main_1;
	int priority_player = 0;
};

inline constexpr std::size_t max_undo_stack_entries = 32;

enum class CommandKind : std::uint8_t
{
	mulligan_hand,
	keep_hand,
	put_hand_card_on_bottom,
	tap_land_for_mana,
	undo_last_land_tap,
	undo_all_manual_land_taps,
	undo_last_action,
	play_land,
	cast_spell,
	cycle_card,
	cast_flashback,
	cast_escape,
	cast_adventure_exile,
	activate_equip,
	activate_ability,
	activate_loyalty_ability,
	declare_attackers,
	declare_blockers,
	order_blockers,
	choose_trigger_target,
	resolve_scry_choice,
	resolve_forced_discard,
	resolve_forced_sacrifice,
	resolve_land_fetch,
	discard_card,
	pass_priority,
	set_phase_stop,
	set_auto_pass_mode,
};

std::string_view to_string(CommandKind kind) noexcept;
CommandKind parse_command_kind(std::string_view text);

struct MatchCommand
{
	std::uint64_t command_seq = 0;
	int turn_number = 1;
	Phase phase = Phase::main_1;
	CommandKind kind = CommandKind::pass_priority;
	int player = 0;
	std::size_t zone_index = 0;
	int permanent_id = 0;
	int secondary_permanent_id = 0;
	std::size_t ability_index = 0;
	CastOptions cast_options{};
	Target target{};
	std::vector<int> attacker_ids;
	std::vector<AttackerTarget> attacker_ally_targets;
	std::vector<BlockAssignment> blocks;
	std::vector<int> ordered_blocker_ids;
	std::optional<ManaColor> mana_color;
	bool flag = false;
	Phase target_phase = Phase::main_1;
	bool own_turn = true;
	AutoPassMode auto_pass_mode = AutoPassMode::smart_auto;
};

struct ReplayResult
{
	bool ok = false;
	std::size_t applied_count = 0;
	std::size_t failed_index = 0;
	std::string error;
};

struct CombatState
{
	std::vector<int> attackers;
	std::vector<AttackerTarget> attacker_ally_targets;
	std::vector<BlockAssignment> blocks;
	std::vector<int> blocked_attackers;
	std::vector<int> dealt_first_strike;
	bool attackers_declared = false;
	bool blockers_declared = false;
	bool blocker_order_declared = true;
	std::vector<int> unordered_attackers;
	bool prevent_combat_damage = false;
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
	KeywordFlags temp_keywords{};
	bool sacrifice_at_end_step = false;
	int shield_counters = 0;
	int minus_one_counters = 0;
	KeywordFlags keyword_counters{};
	int stun_counters = 0;
	int charge_counters = 0;
	int loyalty_counters = 0;
	bool loyalty_activated_this_turn = false;
	bool transformed = false;
	std::vector<ReplacementDef> replacements{};
};

struct PlayerControlState
{
	std::vector<int> manual_tapped_lands;
	std::vector<ManaColor> manual_tapped_colors;
	std::vector<ManualManaTap> manual_mana_taps;
	std::vector<UndoAction> undo_stack;
	PhaseStopMask phase_stops{};
	AutoPassMode auto_pass_mode = AutoPassMode::smart_auto;
};

struct PlayerState
{
	int life = 20;
	std::vector<std::string> library;
	std::vector<std::string> hand;
	std::vector<std::string> graveyard;
	std::vector<int> graveyard_ids;
	std::vector<std::string> exile;
	std::vector<std::string> adventure_exile;
	ManaPool mana_pool;
	int lands_played_this_turn = 0;
	bool lost_by_empty_draw = false;
	int mulligans_taken = 0;
	bool mulligan_kept = false;
	int bottom_cards_needed = 0;
};

// Active PendingChoice invariants:
// - PendingScry: !cards.empty()
// - PendingDiscard: remaining > 0 and player's hand is non-empty
// - PendingSacrifice: remaining > 0 and player controls at least one creature
// - PendingLandFetch: !available_colors.empty()
// - PendingTriggerTarget: trigger_index == 0, !pending_triggers.empty(),
//   pending_triggers[0].controller == player, and pending_triggers[0] requires a target.
struct PendingTriggerTarget
{
	int player = 0;
	std::size_t trigger_index = 0;
};

using PendingChoice = std::variant<PendingScry, PendingDiscard, PendingSacrifice, PendingLandFetch,
								   PendingTriggerTarget>;

struct MatchRulesConfig
{
	int max_creature_slots = default_max_creature_slots;
	int max_support_slots = default_max_support_slots;
	int max_ally_slots = default_max_ally_slots;
	DuelModifier modifier = DuelModifier::none;
	ModifierFlags modifiers{};
	MatchRuleOverrides overrides{};
	bool goldfish_mode = false;
	int survive_turn_limit = 0;

	ModifierFlags effective_modifiers() const noexcept
	{
		ModifierFlags out = this->modifiers;
		out.add(this->modifier);
		return out;
	}

	bool has_modifier(ModifierFlag flag) const noexcept
	{
		return this->effective_modifiers().has(flag);
	}

	bool has_modifier(DuelModifier mod) const noexcept
	{
		return this->effective_modifiers().has(mod);
	}

	bool operator==(const MatchRulesConfig& other) const = default;
};

struct MatchStats
{
	std::array<int, 2> total_damage_dealt{0, 0};
	std::array<int, 2> total_spells_cast{0, 0};
	std::array<int, 2> total_creatures_summoned{0, 0};
	std::array<int, 2> total_cyclings{0, 0};
	std::array<int, 2> total_flashbacks{0, 0};
	std::array<int, 2> total_saga_chapters{0, 0};

	bool operator==(const MatchStats& other) const = default;
};

struct PendingEmblem
{
	int controller = 0;
	int source_permanent_id = 0;
	EmblemDef emblem{};
};

struct MatchState
{
	std::array<PlayerState, 2> players;
	std::array<PlayerControlState, 2> player_controls{};
	std::vector<Permanent> battlefield;
	std::vector<StackItem> stack;
	std::vector<PendingTrigger> pending_triggers;
	std::optional<PendingChoice> pending_choice;
	std::optional<PendingEmblem> pending_emblem;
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
	MatchRulesConfig config{};
	MatchStats stats{};
	bool record_log = true;
	std::vector<std::string> action_log;
	std::uint64_t initial_seed = 0;
	std::uint64_t next_command_seq = 1;
	bool record_commands = true;
	std::vector<MatchCommand> command_log;
	std::vector<MatchEvent> events{};
	std::uint64_t next_event_seq = 1;
	bool record_events = true;

	bool has_pending_choice() const noexcept
	{
		return this->pending_choice.has_value();
	}

	void clear_pending_choice() noexcept
	{
		this->pending_choice.reset();
	}

	void set_pending_choice(PendingChoice choice)
	{
		this->pending_choice.emplace(std::move(choice));
	}

	std::optional<int> pending_choice_player() const noexcept
	{
		if (!this->pending_choice.has_value())
		{
			return std::nullopt;
		}
		return std::visit([](const auto& choice) noexcept { return choice.player; },
						  *this->pending_choice);
	}

	const PendingScry* pending_scry() const noexcept
	{
		return this->pending_choice.has_value() ? std::get_if<PendingScry>(&*this->pending_choice)
												: nullptr;
	}
	PendingScry* pending_scry() noexcept
	{
		return this->pending_choice.has_value() ? std::get_if<PendingScry>(&*this->pending_choice)
												: nullptr;
	}

	const PendingDiscard* pending_discard() const noexcept
	{
		return this->pending_choice.has_value()
				   ? std::get_if<PendingDiscard>(&*this->pending_choice)
				   : nullptr;
	}
	PendingDiscard* pending_discard() noexcept
	{
		return this->pending_choice.has_value()
				   ? std::get_if<PendingDiscard>(&*this->pending_choice)
				   : nullptr;
	}

	const PendingSacrifice* pending_sacrifice() const noexcept
	{
		return this->pending_choice.has_value()
				   ? std::get_if<PendingSacrifice>(&*this->pending_choice)
				   : nullptr;
	}
	PendingSacrifice* pending_sacrifice() noexcept
	{
		return this->pending_choice.has_value()
				   ? std::get_if<PendingSacrifice>(&*this->pending_choice)
				   : nullptr;
	}

	const PendingLandFetch* pending_land_fetch() const noexcept
	{
		return this->pending_choice.has_value()
				   ? std::get_if<PendingLandFetch>(&*this->pending_choice)
				   : nullptr;
	}
	PendingLandFetch* pending_land_fetch() noexcept
	{
		return this->pending_choice.has_value()
				   ? std::get_if<PendingLandFetch>(&*this->pending_choice)
				   : nullptr;
	}

	const PendingTriggerTarget* pending_trigger_target() const noexcept
	{
		return this->pending_choice.has_value()
				   ? std::get_if<PendingTriggerTarget>(&*this->pending_choice)
				   : nullptr;
	}
	PendingTriggerTarget* pending_trigger_target() noexcept
	{
		return this->pending_choice.has_value()
				   ? std::get_if<PendingTriggerTarget>(&*this->pending_choice)
				   : nullptr;
	}
};

// Copies simulation state from `src` into `dst` without copying action_log,
// sets dst.record_log = false, and preserves vector capacities on `dst`.
void copy_for_sim(const MatchState& src, MatchState& dst);

// Starts a deterministic match: shuffles both decks with `seed`, deals
// opening hands of 7 cards, and starts player 0 at turn 1 main_1 (skipping
// mulligan and the opening draw as in authentic Magic).
MatchState create_match(const std::vector<std::string>& deck_0,
						const std::vector<std::string>& deck_1, std::uint64_t seed,
						int max_creature_slots = default_max_creature_slots,
						int max_support_slots = default_max_support_slots,
						DuelModifier modifier = DuelModifier::none);

MatchState create_match(const std::vector<std::string>& deck_0,
						const std::vector<std::string>& deck_1, std::uint64_t seed,
						int max_creature_slots, int max_support_slots, ModifierFlags modifiers,
						const MatchRuleOverrides& overrides = {});

// Starts a deterministic match in Phase::mulligan so both players perform
// London Mulligan decisions before turn 1 main_1 begins.
MatchState create_match_with_mulligan(const std::vector<std::string>& deck_0,
									  const std::vector<std::string>& deck_1, std::uint64_t seed,
									  int starting_player = 0,
									  int max_creature_slots = default_max_creature_slots,
									  int max_support_slots = default_max_support_slots,
									  DuelModifier modifier = DuelModifier::none);

MatchState create_match_with_mulligan(const std::vector<std::string>& deck_0,
									  const std::vector<std::string>& deck_1, std::uint64_t seed,
									  int starting_player, int max_creature_slots,
									  int max_support_slots, ModifierFlags modifiers,
									  const MatchRuleOverrides& overrides = {});

struct SandboxConfig
{
	std::vector<std::string> deck_0;
	std::vector<std::string> deck_1;
	std::uint64_t seed = 1;
	int starting_life = 20;
	int opening_hand_size = 7;
	int starting_lands_0 = 0;
	int starting_lands_1 = 0;
	bool skip_mulligan = true;
	bool goldfish_ai = false;
	int starting_player = 0;
	int max_creature_slots = default_max_creature_slots;
	int max_support_slots = default_max_support_slots;
	ModifierFlags modifiers{};
	MatchRuleOverrides overrides{};
};

MatchState create_sandbox_match(const SandboxConfig& config, const CardCatalog& catalog);

struct PuzzleStackItemSpec
{
	std::string card_id;
	int controller = 0;
	Target target{};
	Target secondary_target{};
	int chosen_x = 0;
	int chosen_mode = -1;
	bool from_flashback = false;
};

struct PuzzlePermanentSpec
{
	std::string card_id;
	bool tapped = false;
	bool summoning_sick = false;
	bool is_token = false;
	int plus_one_counters = 0;
	int damage = 0;
	std::vector<std::string> attached_card_ids{};
	int minus_one_counters = 0;
	int saga_lore_counters = 0;
	int shield_counters = 0;
	KeywordFlags keyword_counters{};
	int stun_counters = 0;
	int charge_counters = 0;
};

struct PuzzleSideSpec
{
	int life = 20;
	std::vector<std::string> hand;
	std::vector<PuzzlePermanentSpec> battlefield;
	std::vector<std::string> graveyard;
	std::vector<std::string> library;
	std::vector<std::string> exile;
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
	PuzzleGoal goal = PuzzleGoal::lethal;
	std::optional<int> starting_active_player{};
	std::vector<PuzzleStackItemSpec> starting_stack;
	ModifierFlags modifiers{};
	MatchRuleOverrides overrides{};
	int turn_limit = 0;
};

// Constructs a deterministic fixed-board match with zero shuffling.
MatchState create_puzzle_match(const PuzzleSpec& spec);
MatchState create_puzzle_match(const PuzzleSpec& spec, const CardCatalog& catalog);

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
	int first_strike_player_damage = 0;
	int first_strike_blocker_lifelink_gain = 0;
	bool has_double_strike = false;
	int strike_count = 1;
	int total_player_damage = 0;
};

enum class CastBlockReason : std::uint8_t
{
	none,
	invalid_player,
	match_over,
	pending_choice,
	not_your_priority,
	invalid_zone_index,
	unknown_card,
	is_land,
	no_flashback,
	wrong_timing,
	insufficient_additional_cost,
	no_creature_slot,
	no_support_slot,
	no_token_slot,
	no_legal_target,
	insufficient_mana,
};

std::string_view to_string(CastBlockReason reason) noexcept;

struct ManaShortfall
{
	int generic_short = 0;
	std::array<int, mana_color_count> colored_short{};
	int total_short = 0;
	bool affordable = true;

	bool operator==(const ManaShortfall& other) const = default;
};

// Deterministic combat outcome preview honoring first strike, double strike,
// deathtouch, trample, lifelink, and indestructible.
std::vector<CombatOutcomePreview> preview_combat_outcomes(const MatchState& state,
														  const CardCatalog& catalog,
														  std::span<const int> attackers,
														  std::span<const BlockAssignment> blocks);

// Queries
CardDef effective_card_def(const Permanent& perm, const CardCatalog& catalog);
bool match_over(const MatchState& state) noexcept;
const Permanent* find_permanent(const MatchState& state, int instance_id) noexcept;
Permanent* find_permanent(MatchState& state, int instance_id) noexcept;
std::optional<std::size_t> find_graveyard_target_index(const MatchState& state, int player,
													   int target_id) noexcept;
struct EffectiveStats
{
	int power = 0;
	int toughness = 0;
	KeywordFlags keywords{};
	ManaColorFlags protection_colors{};
};

int effective_power(const Permanent& perm, const CardDef& def) noexcept;
int effective_toughness(const Permanent& perm, const CardDef& def) noexcept;
EffectiveStats effective_stats(const MatchState& state, const Permanent& perm,
							   const CardCatalog& catalog) noexcept;
int effective_power(const MatchState& state, const Permanent& perm,
					const CardCatalog& catalog) noexcept;
int effective_toughness(const MatchState& state, const Permanent& perm,
						const CardCatalog& catalog) noexcept;
KeywordFlags effective_keywords(const MatchState& state, const Permanent& perm,
								const CardCatalog& catalog) noexcept;
int effective_ward_cost(const MatchState& state, const Permanent& perm,
						const CardCatalog& catalog) noexcept;
bool permanent_enters_tapped(const MatchState& state, const CardCatalog& catalog, int controller,
							 const CardDef& def) noexcept;
bool lifegain_prevented(const MatchState& state, const CardCatalog& catalog, int player) noexcept;
ManaCost effective_cast_cost(const MatchState& state, const CardCatalog& catalog, int player,
							 const CardDef& card, const Target& target,
							 const Target& secondary_target = {}) noexcept;
ManaCost effective_ability_cost(const MatchState& state, const CardCatalog& catalog, int player,
								const ActivatedAbilityDef& ability, const Target& target,
								const CardDef* source_card = nullptr) noexcept;
ManaCost effective_equip_cost(const MatchState& state, const CardCatalog& catalog, int player,
							  const CardDef& equipment, const Target& target = {}) noexcept;
ManaCost effective_cycling_cost(const MatchState& state, const CardCatalog& catalog, int player,
								const CardDef& card) noexcept;

int occupied_creature_slots(const MatchState& state, const CardCatalog& catalog,
							int player) noexcept;
int occupied_support_slots(const MatchState& state, const CardCatalog& catalog,
						   int player) noexcept;
int occupied_ally_slots(const MatchState& state, const CardCatalog& catalog, int player) noexcept;
bool has_token_stack(const MatchState& state, const CardCatalog& catalog, int player,
					 std::string_view token_card_id) noexcept;
bool has_slot_for_creature(const MatchState& state, const CardCatalog& catalog,
						   int player) noexcept;
bool has_slot_for_support(const MatchState& state, const CardCatalog& catalog, int player) noexcept;
bool has_slot_for_ally(const MatchState& state, const CardCatalog& catalog, int player) noexcept;
bool has_slot_for_token(const MatchState& state, const CardCatalog& catalog, int player,
						std::string_view token_card_id) noexcept;

bool needs_attacker_declaration(const MatchState& state) noexcept;
bool needs_blocker_declaration(const MatchState& state) noexcept;
bool needs_blocker_order(const MatchState& state) noexcept;
bool needs_cleanup_discard(const MatchState& state) noexcept;
bool needs_trigger_target(const MatchState& state) noexcept;
bool needs_scry_choice(const MatchState& state) noexcept;
bool needs_forced_discard(const MatchState& state) noexcept;
// Catalog-less fallback checks whether the player controls any permanent;
// callers with a CardCatalog must prefer the 2-arg creature-only overload.
bool needs_forced_sacrifice(const MatchState& state) noexcept;
bool needs_forced_sacrifice(const MatchState& state, const CardCatalog& catalog) noexcept;
bool needs_land_fetch(const MatchState& state) noexcept;

bool resolve_scry_choice(MatchState& state, const CardCatalog& catalog, int player,
						 bool put_on_bottom);
bool resolve_forced_discard(MatchState& state, const CardCatalog& catalog, int player,
							std::size_t hand_index);
bool resolve_forced_sacrifice(MatchState& state, const CardCatalog& catalog, int player,
							  int permanent_id);
bool resolve_land_fetch(MatchState& state, const CardCatalog& catalog, int player, ManaColor color);

bool can_attack(const MatchState& state, const Permanent& perm,
				const CardCatalog& catalog) noexcept;
bool can_block(const MatchState& state, const Permanent& blocker, const Permanent& attacker,
			   const CardCatalog& catalog) noexcept;

bool effect_requires_target(EffectKind kind) noexcept;
bool effect_requires_target(const SpellEffect& effect) noexcept;
bool is_valid_effect_target(const MatchState& state, const CardCatalog& catalog, int controller,
							const SpellEffect& effect, const Target& target,
							const CardDef* source_def = nullptr) noexcept;
std::vector<Target> legal_targets_for_effect(const MatchState& state, const CardCatalog& catalog,
											 int controller, const SpellEffect& effect,
											 const CardDef* source_def = nullptr);
bool is_valid_target(const MatchState& state, const CardCatalog& catalog, const CardDef& card,
					 const Target& target) noexcept;
bool is_valid_target(const MatchState& state, const CardCatalog& catalog, int controller,
					 const CardDef& card, const Target& target) noexcept;
std::vector<Target> legal_targets_for_card(const MatchState& state, const CardCatalog& catalog,
										   const CardDef& card);
std::vector<Target> legal_targets_for_card(const MatchState& state, const CardCatalog& catalog,
										   int controller, const CardDef& card);
bool spell_requires_secondary_target(const CardDef& card) noexcept;
bool mode_requires_secondary_target(const CardDef& card, int mode_index) noexcept;
bool is_valid_target_for_mode(const MatchState& state, const CardCatalog& catalog, int controller,
							  const CardDef& card, int mode_index, const Target& target) noexcept;
bool is_valid_secondary_target(const MatchState& state, const CardCatalog& catalog, int controller,
							   const CardDef& card, const Target& primary_target,
							   const Target& secondary_target) noexcept;
bool is_valid_secondary_target_for_mode(const MatchState& state, const CardCatalog& catalog,
										int controller, const CardDef& card, int mode_index,
										const Target& primary_target,
										const Target& secondary_target) noexcept;
std::vector<Target> legal_secondary_targets_for_card(const MatchState& state,
													 const CardCatalog& catalog, int controller,
													 const CardDef& card,
													 const Target& primary_target);
std::vector<Target> legal_secondary_targets_for_mode(const MatchState& state,
													 const CardCatalog& catalog, int controller,
													 const CardDef& card, int mode_index,
													 const Target& primary_target);
std::vector<Target> legal_targets_for_pending_trigger(const MatchState& state,
													  const CardCatalog& catalog,
													  const PendingTrigger& trigger);
bool choose_trigger_target(MatchState& state, const CardCatalog& catalog, int player,
						   Target target);

// London Mulligan
bool can_mulligan(const MatchState& state, int player) noexcept;
bool mulligan_hand(MatchState& state, int player);
bool keep_hand(MatchState& state, int player);
bool put_hand_card_on_bottom(MatchState& state, int player, std::size_t hand_index);

// Library draw & turn untap
bool draw_card(MatchState& state, int player);
void untap_step(MatchState& state, int player);

// Mana tapping, undo, and auto-tap planning
bool tap_land_for_mana(MatchState& state, const CardCatalog& catalog, int player, int permanent_id,
					   std::optional<ManaColor> chosen_color = std::nullopt);
bool can_undo_safely(const MatchState& state, int player) noexcept;
std::optional<UndoActionKind> next_undo_action_kind(const MatchState& state, int player) noexcept;
bool undo_last_action(MatchState& state, const CardCatalog& catalog, int player);
bool undo_last_land_tap(MatchState& state, const CardCatalog& catalog, int player);
void undo_all_manual_land_taps(MatchState& state, const CardCatalog& catalog, int player);
struct OpenManaProducer
{
	int permanent_id = 0;
	// Representative ability index retained for backwards compatibility.
	std::size_t ability_index = 0;
	bool is_land = false;
	bool is_ability = false;
	bool requires_sacrifice = false;
	int amount = 0;
	int colorless_amount = 0;
	ManaColorList colors{};
	// Per-color and colorless ability indices when mutually-exclusive mana
	// abilities on a single permanent are merged into one producer entry.
	std::array<std::optional<std::size_t>, mana_color_count> color_ability_indices{};
	std::optional<std::size_t> colorless_ability_index{};
};

struct OpenManaSummary
{
	int pool_mana = 0;
	int land_mana = 0;
	int non_land_mana = 0;
	int total_mana = 0;
	std::array<int, mana_color_count> colored_sources{};
	int colorless_sources = 0;
	std::vector<OpenManaProducer> producers;
};

struct ManaSourceTotals
{
	std::array<int, mana_color_count> total_colored{};
	std::array<int, mana_color_count> open_colored{};
	std::array<bool, mana_color_count> has_dual{};
	std::array<bool, mana_color_count> has_non_land{};
	int total_colorless = 0;
	int open_colorless = 0;
	bool colorless_has_dual = false;
	bool colorless_has_non_land = false;
	int total_sources = 0;
	int open_sources = 0;
	int non_land_total = 0;
	int non_land_open = 0;
	bool has_any_dual = false;
};

// Summarizes currently usable mana from the player's mana pool, untapped
// lands, and non-land pure mana producers (mana dorks/rocks/Treasure tokens,
// respecting tapped state, summoning sickness for tap abilities, once-per-turn
// flags, and sorcery-speed timing). Mutually exclusive tap/sacrifice abilities
// on a single permanent are not double-counted in non_land_mana/total_mana or
// colored_sources.
OpenManaSummary compute_open_mana(const MatchState& state, const CardCatalog& catalog,
								  int player) noexcept;
// Summarizes total vs currently open mana sources per color and colorless,
// tracking dual/multi-option and non-land sources without double-counting
// mutually exclusive tap/sacrifice/charge abilities on a single permanent.
ManaSourceTotals compute_mana_source_totals(const MatchState& state, const CardCatalog& catalog,
											int player) noexcept;
ManaShortfall compute_mana_shortfall(const MatchState& state, const CardCatalog& catalog,
									 int player, const ManaCost& cost) noexcept;
ManaShortfall compute_cast_mana_shortfall(const MatchState& state, const CardCatalog& catalog,
										  int player, std::size_t zone_index,
										  bool is_flashback = false) noexcept;
std::optional<std::vector<int>> plan_auto_tap(const MatchState& state, const CardCatalog& catalog,
											  int player, const ManaCost& cost);

// Lands & spells
bool can_play_land(const MatchState& state, const CardCatalog& catalog, int player,
				   std::size_t hand_index, bool back_face = false) noexcept;
// Convenience overload for single-card callers without a full CardCatalog;
// callers with a catalog should prefer the 5-arg overload so battlefield
// landfall triggers and enters_tapped_scope static rules are evaluated.
bool play_land(MatchState& state, int player, std::size_t hand_index, const CardDef& def);
bool play_land(MatchState& state, const CardCatalog& catalog, int player, std::size_t hand_index,
			   const CardDef& def, bool back_face = false);
std::vector<Target> legal_targets_for_mode(const MatchState& state, const CardCatalog& catalog,
										   int player, const CardDef& def, int mode_index);
int max_affordable_x(const MatchState& state, const CardCatalog& catalog, int player,
					 std::size_t hand_index, const Target& target = {}, bool is_flashback = false,
					 const Target& secondary_target = {}) noexcept;
CastBlockReason diagnose_cast_block(const MatchState& state, const CardCatalog& catalog, int player,
									std::size_t zone_index, bool is_flashback = false) noexcept;
bool can_cast_card(const MatchState& state, const CardCatalog& catalog, int player,
				   std::size_t hand_index) noexcept;
bool cast_spell(MatchState& state, const CardCatalog& catalog, int player, std::size_t hand_index,
				const CastOptions& options);
bool cast_spell(MatchState& state, const CardCatalog& catalog, int player, std::size_t hand_index,
				Target target = {}, Target secondary_target = {});
bool can_cycle_card(const MatchState& state, const CardCatalog& catalog, int player,
					std::size_t hand_index) noexcept;
bool cycle_card(MatchState& state, const CardCatalog& catalog, int player, std::size_t hand_index);
bool can_cast_flashback(const MatchState& state, const CardCatalog& catalog, int player,
						std::size_t graveyard_index) noexcept;
bool cast_flashback(MatchState& state, const CardCatalog& catalog, int player,
					std::size_t graveyard_index, const CastOptions& options = {});
bool can_cast_escape(const MatchState& state, const CardCatalog& catalog, int player,
					 std::size_t graveyard_index) noexcept;
bool cast_escape(MatchState& state, const CardCatalog& catalog, int player,
				 std::size_t graveyard_index, const CastOptions& options = {});
bool can_cast_adventure_exile(const MatchState& state, const CardCatalog& catalog, int player,
							  std::size_t exile_index) noexcept;
bool cast_adventure_exile(MatchState& state, const CardCatalog& catalog, int player,
						  std::size_t exile_index, const CastOptions& options = {});
bool can_activate_equip(const MatchState& state, const CardCatalog& catalog, int player,
						int equipment_perm_id, int target_perm_id) noexcept;
bool activate_equip(MatchState& state, const CardCatalog& catalog, int player,
					int equipment_perm_id, int target_perm_id);
bool can_activate_ability(const MatchState& state, const CardCatalog& catalog, int player,
						  int perm_id, std::size_t ability_index) noexcept;
std::vector<Target> legal_targets_for_ability(const MatchState& state, const CardCatalog& catalog,
											  int player, int perm_id, std::size_t ability_index);
bool activate_ability(MatchState& state, const CardCatalog& catalog, int player, int perm_id,
					  std::size_t ability_index, Target target = {});
bool can_activate_loyalty_ability(const MatchState& state, const CardCatalog& catalog, int player,
								  int perm_id, std::size_t ability_index) noexcept;
std::vector<Target> legal_targets_for_loyalty_ability(const MatchState& state,
													  const CardCatalog& catalog, int player,
													  int perm_id, std::size_t ability_index);
bool activate_loyalty_ability(MatchState& state, const CardCatalog& catalog, int player,
							  int perm_id, std::size_t ability_index, Target target = {});

// Combat
int attacker_target_ally(const CombatState& combat, int attacker_id) noexcept;
bool declare_attackers(MatchState& state, const CardCatalog& catalog, int player,
					   std::span<const int> attacker_ids);
bool declare_attackers(MatchState& state, const CardCatalog& catalog, int player,
					   std::span<const int> attacker_ids,
					   std::span<const AttackerTarget> ally_targets);
bool declare_blockers(MatchState& state, const CardCatalog& catalog, int player,
					  std::span<const BlockAssignment> blocks);
bool order_blockers(MatchState& state, const CardCatalog& catalog, int player, int attacker_id,
					std::span<const int> ordered_blocker_ids);
bool order_blockers(MatchState& state, const CardCatalog& catalog, int player,
					std::span<const BlockAssignment> ordered_blocks);

// Priority, phase progression & cleanup discard
bool discard_card(MatchState& state, const CardCatalog& catalog, int player,
				  std::size_t hand_index);
bool pass_priority(MatchState& state, const CardCatalog& catalog, int player);

// State-based actions
void check_state_based_actions(MatchState& state);
void check_state_based_actions(MatchState& state, const CardCatalog& catalog);

// Phase stops, hold-priority & smart auto-pass queries
bool has_phase_stop(const MatchState& state, int player, Phase phase) noexcept;
bool any_phase_stop_armed(const MatchState& state, Phase phase) noexcept;
void set_phase_stop(MatchState& state, int player, Phase phase, bool own_turn, bool enabled);
void toggle_phase_stop(MatchState& state, int player, Phase phase, bool own_turn);
void set_auto_pass_mode(MatchState& state, int player, AutoPassMode mode);
bool has_any_legal_priority_action(const MatchState& state, const CardCatalog& catalog, int player);
bool should_auto_pass(const MatchState& state, const CardCatalog& catalog, int player,
					  bool full_control);

// Command stream, deterministic replay & structural invariants
bool apply_command(MatchState& state, const CardCatalog& catalog, const MatchCommand& cmd);
ReplayResult replay_commands(const MatchState& initial_state, const CardCatalog& catalog,
							 std::span<const MatchCommand> commands, MatchState& out_state,
							 bool verify_invariants = true);
bool check_match_invariants(const MatchState& state, const CardCatalog& catalog,
							std::string* out_error = nullptr) noexcept;
} // namespace manaclub::rules
