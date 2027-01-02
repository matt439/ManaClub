#include "rules/internal/enum_table.h"
#include "rules/internal/match_internal.h"
#include "rules/match.h"
#include <algorithm>
#include <stdexcept>
#include <utility>

namespace manaclub::rules
{
	using namespace internal;

	namespace
	{
		void validate_rule_overrides(const MatchRuleOverrides& overrides)
		{
			for (std::size_t p = 0; p < 2; ++p)
			{
				if (overrides.sides[p].starting_life.has_value() &&
					*overrides.sides[p].starting_life < 1)
				{
					throw std::invalid_argument("starting_life override must be >= 1.");
				}
				if (overrides.sides[p].starting_hand_size.has_value() &&
					*overrides.sides[p].starting_hand_size < 0)
				{
					throw std::invalid_argument("starting_hand_size override must be >= 0.");
				}
			}
		}

		bool is_supported_puzzle_starting_phase(Phase phase) noexcept
		{
			switch (phase)
			{
			case Phase::upkeep:
			case Phase::main_1:
			case Phase::combat_attackers:
			case Phase::main_2:
			case Phase::end:
				return true;
			case Phase::mulligan:
			case Phase::untap:
			case Phase::draw:
			case Phase::combat_blockers:
			case Phase::combat_first_strike_damage:
			case Phase::combat_damage:
			case Phase::cleanup:
				return false;
			}
			return false;
		}
	}

	namespace internal
	{
		int max_lands_per_turn(const MatchState& state) noexcept
		{
			return state.config.has_modifier(ModifierFlag::turbo_mana) ? 2 : 1;
		}

		std::size_t effective_opening_hand_size(const MatchState& state, int player) noexcept
		{
			if (player >= 0 && player <= 1)
			{
				const auto& override_sz =
					state.config.overrides.sides[static_cast<std::size_t>(player)].starting_hand_size;
				if (override_sz.has_value())
				{
					return static_cast<std::size_t>(std::max(0, *override_sz));
				}
			}
			return opening_hand_size;
		}

		bool draw_card_no_sba(MatchState& state, int player)
		{
			validate_player_index(player);
			clear_all_undo_state(state);
			PlayerState& current = state.players[static_cast<std::size_t>(player)];
			if (current.library.empty())
			{
				current.lost_by_empty_draw = true;
				return false;
			}
			current.hand.push_back(std::move(current.library.back()));
			current.library.pop_back();
			if (state.record_events)
			{
				MatchEvent ev;
				ev.kind = MatchEventKind::card_drawn;
				ev.turn_number = state.turn_number;
				ev.phase = state.phase;
				ev.player = player;
				ev.amount = 1;
				emit_event(state, std::move(ev));
			}
			return true;
		}

		void perform_draw_step(MatchState& state, int player)
		{
			const int draws = state.config.has_modifier(ModifierFlag::emblem_draw) ? 2 : 1;
			for (int i = 0; i < draws; ++i)
			{
				if (!draw_card(state, player) || match_over(state))
				{
					break;
				}
			}
		}

		void populate_replacement_state(Permanent& perm, const CardDef* def)
		{
			perm.replacements.clear();
			if (def == nullptr)
			{
				return;
			}
			for (const ReplacementDef& rep : def->replacements)
			{
				if (rep.kind == ReplacementKind::prevent_next_damage && rep.amount > 0)
				{
					perm.replacements.push_back(rep);
				}
			}
		}

		std::string player_label(int player)
		{
			return player == 0 ? "P1" : "P2";
		}

		std::string card_label(const CardCatalog& catalog, const std::string& card_id)
		{
			if (const CardDef* def = catalog.find(card_id))
			{
				return def->name;
			}
			return card_id;
		}

		void append_log(MatchState& state, std::string entry)
		{
			if (!state.record_log)
			{
				return;
			}
			if (state.action_log.size() >= max_action_log_entries)
			{
				state.action_log.erase(state.action_log.begin());
			}
			state.action_log.push_back(std::move(entry));
		}

		void emit_event(MatchState& state, MatchEvent event)
		{
			if (!state.record_events)
			{
				return;
			}
			event.seq = state.next_event_seq++;
			if (state.events.size() >= max_match_events)
			{
				state.events.erase(state.events.begin());
			}
			state.events.push_back(std::move(event));
		}

		void emit_phase_event(MatchState& state, Phase phase)
		{
			if (!state.record_events)
			{
				return;
			}
			MatchEvent ev;
			ev.kind = MatchEventKind::phase_changed;
			ev.turn_number = state.turn_number;
			ev.phase = phase;
			ev.player = state.active_player;
			emit_event(state, std::move(ev));
		}

		void emit_turn_started_event(MatchState& state)
		{
			if (!state.record_events)
			{
				return;
			}
			MatchEvent ev;
			ev.kind = MatchEventKind::turn_started;
			ev.turn_number = state.turn_number;
			ev.phase = state.phase;
			ev.player = state.active_player;
			emit_event(state, std::move(ev));
		}

		void emit_match_ended_event(MatchState& state)
		{
			if (!state.record_events)
			{
				return;
			}
			MatchEvent ev;
			ev.kind = MatchEventKind::match_ended;
			ev.turn_number = state.turn_number;
			ev.phase = state.phase;
			ev.winner = state.winner.value_or(-1);
			ev.is_draw = state.is_draw;
			emit_event(state, std::move(ev));
		}

		void ensure_graveyard_ids(MatchState& state, int player)
		{
			PlayerState& ps = state.players[static_cast<std::size_t>(player)];
			if (ps.graveyard_ids.size() > ps.graveyard.size())
			{
				ps.graveyard_ids.resize(ps.graveyard.size());
			}
			while (ps.graveyard_ids.size() < ps.graveyard.size())
			{
				ps.graveyard_ids.push_back(state.next_instance_id++);
			}
		}

		int push_graveyard_card(MatchState& state, int player, std::string card_id)
		{
			ensure_graveyard_ids(state, player);
			PlayerState& ps = state.players[static_cast<std::size_t>(player)];
			const int gy_id = state.next_instance_id++;
			ps.graveyard.push_back(std::move(card_id));
			ps.graveyard_ids.push_back(gy_id);
			return gy_id;
		}

		std::string erase_graveyard_card(MatchState& state, int player, std::size_t index)
		{
			PlayerState& ps = state.players[static_cast<std::size_t>(player)];
			std::string removed = std::move(ps.graveyard[index]);
			ps.graveyard.erase(ps.graveyard.begin() + static_cast<std::ptrdiff_t>(index));
			if (index < ps.graveyard_ids.size())
			{
				ps.graveyard_ids.erase(
					ps.graveyard_ids.begin() + static_cast<std::ptrdiff_t>(index));
			}
			return removed;
		}

		std::optional<std::size_t> find_graveyard_index_by_target(
			const PlayerState& player,
			int target_id) noexcept
		{
			if (target_id < 0)
			{
				return std::nullopt;
			}
			if (player.graveyard_ids.size() == player.graveyard.size())
			{
				for (std::size_t i = 0; i < player.graveyard_ids.size(); ++i)
				{
					if (player.graveyard_ids[i] == target_id)
					{
						return i;
					}
				}
				return std::nullopt;
			}
			if (static_cast<std::size_t>(target_id) < player.graveyard.size())
			{
				return static_cast<std::size_t>(target_id);
			}
			return std::nullopt;
		}

		std::uint64_t next_random(std::uint64_t& state) noexcept;

		void shuffle_deck(std::vector<std::string>& library, std::uint64_t& rng);

		bool is_priority_phase(const MatchState& state) noexcept
		{
			if (state.phase == Phase::mulligan ||
				state.phase == Phase::untap ||
				state.phase == Phase::draw ||
				state.phase == Phase::cleanup)
			{
				return false;
			}
			if (needs_attacker_declaration(state) ||
				needs_blocker_declaration(state) ||
				needs_blocker_order(state))
			{
				return false;
			}
			return true;
		}

		std::uint64_t next_random(std::uint64_t& state) noexcept
		{
			state += 0x9E3779B97F4A7C15ull;
			std::uint64_t z = state;
			z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
			z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
			return z ^ (z >> 31);
		}

		void shuffle_deck(std::vector<std::string>& library, std::uint64_t& rng)
		{
			for (std::size_t i = library.size(); i > 1; --i)
			{
				const std::size_t j =
					static_cast<std::size_t>(next_random(rng) % i);
				std::swap(library[i - 1], library[j]);
			}
		}

		void validate_player_index(int player)
		{
			if (player < 0 || player > 1)
			{
				throw std::out_of_range("Player index must be 0 or 1.");
			}
		}

		void clear_manual_mana_taps(PlayerControlState& ctrl) noexcept
		{
			ctrl.manual_tapped_lands.clear();
			ctrl.manual_tapped_colors.clear();
			ctrl.manual_mana_taps.clear();
		}

		void clear_undo_state(MatchState& state, int player) noexcept
		{
			if (player < 0 || player > 1)
			{
				return;
			}
			PlayerControlState& ctrl = state.player_controls[static_cast<std::size_t>(player)];
			ctrl.undo_stack.clear();
			clear_manual_mana_taps(ctrl);
		}

		void clear_all_undo_state(MatchState& state) noexcept
		{
			for (PlayerControlState& ctrl : state.player_controls)
			{
				ctrl.undo_stack.clear();
				clear_manual_mana_taps(ctrl);
			}
		}

		void push_undo_action(PlayerControlState& ctrl, UndoAction action)
		{
			while (ctrl.undo_stack.size() >= max_undo_stack_entries)
			{
				const UndoActionKind evicted_kind = ctrl.undo_stack.front().kind;
				const int evicted_permanent_id = ctrl.undo_stack.front().permanent_id;
				ctrl.undo_stack.erase(ctrl.undo_stack.begin());
				if (evicted_kind == UndoActionKind::tap_land ||
					evicted_kind == UndoActionKind::mana_ability)
				{
					const bool was_land_tap = (evicted_kind == UndoActionKind::tap_land);
					if (!ctrl.manual_mana_taps.empty() &&
						ctrl.manual_mana_taps.front().permanent_id == evicted_permanent_id &&
						ctrl.manual_mana_taps.front().was_land_tap == was_land_tap)
					{
						ctrl.manual_mana_taps.erase(ctrl.manual_mana_taps.begin());
					}
					if (was_land_tap &&
						!ctrl.manual_tapped_lands.empty() &&
						ctrl.manual_tapped_lands.front() == evicted_permanent_id)
					{
						const bool pop_color =
							(ctrl.manual_tapped_colors.size() ==
								ctrl.manual_tapped_lands.size());
						ctrl.manual_tapped_lands.erase(ctrl.manual_tapped_lands.begin());
						if (pop_color)
						{
							ctrl.manual_tapped_colors.erase(ctrl.manual_tapped_colors.begin());
						}
					}
				}
			}
			ctrl.undo_stack.push_back(std::move(action));
		}

		void clear_mana_pools(MatchState& state) noexcept
		{
			for (std::size_t p = 0; p < 2; ++p)
			{
				state.players[p].mana_pool.clear();
				clear_manual_mana_taps(state.player_controls[p]);
				state.player_controls[p].undo_stack.clear();
			}
		}

		void clear_combat(MatchState& state) noexcept
		{
			state.combat.attackers.clear();
			state.combat.blocks.clear();
			state.combat.blocked_attackers.clear();
			state.combat.dealt_first_strike.clear();
			state.combat.attackers_declared = false;
			state.combat.blockers_declared = false;
			state.combat.blocker_order_declared = true;
			state.combat.unordered_attackers.clear();
		}

		bool contains_id(const std::vector<int>& ids, int id) noexcept
		{
			return std::find(ids.begin(), ids.end(), id) != ids.end();
		}

		bool is_in_priority_window(const MatchState& state) noexcept
		{
			if (match_over(state))
			{
				return false;
			}
			if (needs_trigger_target(state) ||
				needs_scry_choice(state) ||
				needs_forced_discard(state) ||
				needs_forced_sacrifice(state) ||
				needs_land_fetch(state))
			{
				return false;
			}
			return is_priority_phase(state);
		}

		void try_finish_mulligan(MatchState& state) noexcept
		{
			const PlayerState& p0 = state.players[0];
			const PlayerState& p1 = state.players[1];
			if (p0.mulligan_kept && p0.bottom_cards_needed == 0 &&
				p1.mulligan_kept && p1.bottom_cards_needed == 0)
			{
				state.phase = Phase::main_1;
				state.active_player = state.starting_player;
				state.priority_player = state.starting_player;
				state.consecutive_passes = 0;
				state.turn_number = 1;
				emit_turn_started_event(state);
				emit_phase_event(state, state.phase);
			}
		}
	}

	std::string_view to_string(Phase phase) noexcept
	{
		switch (phase)
		{
		case Phase::mulligan: return "mulligan";
		case Phase::untap: return "untap";
		case Phase::upkeep: return "upkeep";
		case Phase::draw: return "draw";
		case Phase::main_1: return "main_1";
		case Phase::combat_attackers: return "combat_attackers";
		case Phase::combat_blockers: return "combat_blockers";
		case Phase::combat_first_strike_damage: return "combat_first_strike_damage";
		case Phase::combat_damage: return "combat_damage";
		case Phase::main_2: return "main_2";
		case Phase::end: return "end";
		case Phase::cleanup: return "cleanup";
		}
		return "unknown";
	}

	namespace
	{
		constexpr std::array<std::pair<AutoPassMode, std::string_view>, 3> k_auto_pass_modes = { {
			{ AutoPassMode::smart_auto, "smart_auto" },
			{ AutoPassMode::hold_priority_once, "hold_priority_once" },
			{ AutoPassMode::pass_to_end, "pass_to_end" },
		} };

		constexpr std::array<std::pair<DuelModifier, std::string_view>, 7> k_duel_modifiers = { {
			{ DuelModifier::none, "none" },
			{ DuelModifier::pauper, "pauper" },
			{ DuelModifier::singleton, "singleton" },
			{ DuelModifier::turbo_mana, "turbo_mana" },
			{ DuelModifier::fast_start, "fast_start" },
			{ DuelModifier::emblem_power, "emblem_power" },
			{ DuelModifier::emblem_draw, "emblem_draw" },
		} };

		constexpr std::array<std::pair<ModifierFlag, std::string_view>, 8> k_modifier_flags = { {
			{ ModifierFlag::pauper, "pauper" },
			{ ModifierFlag::singleton, "singleton" },
			{ ModifierFlag::turbo_mana, "turbo_mana" },
			{ ModifierFlag::fast_start, "fast_start" },
			{ ModifierFlag::emblem_power, "emblem_power" },
			{ ModifierFlag::emblem_draw, "emblem_draw" },
			{ ModifierFlag::peasant, "peasant" },
			{ ModifierFlag::tribal, "tribal" },
		} };

		constexpr std::array<std::pair<PuzzleGoal, std::string_view>, 2> k_puzzle_goals = { {
			{ PuzzleGoal::lethal, "lethal" },
			{ PuzzleGoal::survive, "survive" },
		} };
	}

	std::string_view to_string(AutoPassMode mode) noexcept
	{
		return internal::enum_to_string(k_auto_pass_modes, mode);
	}

	AutoPassMode parse_auto_pass_mode(std::string_view text)
	{
		if (text.empty()) return AutoPassMode::smart_auto;
		return internal::parse_enum(k_auto_pass_modes, text, "auto pass mode");
	}

	std::string_view to_string(UndoActionKind kind) noexcept
	{
		switch (kind)
		{
		case UndoActionKind::tap_land: return "tap_land";
		case UndoActionKind::mana_ability: return "mana_ability";
		case UndoActionKind::play_land: return "play_land";
		}
		return "unknown";
	}

	std::string_view to_string(CastBlockReason reason) noexcept
	{
		switch (reason)
		{
		case CastBlockReason::none: return "none";
		case CastBlockReason::invalid_player: return "invalid_player";
		case CastBlockReason::match_over: return "match_over";
		case CastBlockReason::pending_choice: return "pending_choice";
		case CastBlockReason::not_your_priority: return "not_your_priority";
		case CastBlockReason::invalid_zone_index: return "invalid_zone_index";
		case CastBlockReason::unknown_card: return "unknown_card";
		case CastBlockReason::is_land: return "is_land";
		case CastBlockReason::no_flashback: return "no_flashback";
		case CastBlockReason::wrong_timing: return "wrong_timing";
		case CastBlockReason::insufficient_additional_cost: return "insufficient_additional_cost";
		case CastBlockReason::no_creature_slot: return "no_creature_slot";
		case CastBlockReason::no_support_slot: return "no_support_slot";
		case CastBlockReason::no_token_slot: return "no_token_slot";
		case CastBlockReason::no_legal_target: return "no_legal_target";
		case CastBlockReason::insufficient_mana: return "insufficient_mana";
		}
		return "unknown";
	}

	std::string_view to_string(DuelModifier modifier) noexcept
	{
		return internal::enum_to_string(k_duel_modifiers, modifier);
	}

	DuelModifier parse_duel_modifier(std::string_view text)
	{
		if (text.empty()) return DuelModifier::none;
		return internal::parse_enum(k_duel_modifiers, text, "duel modifier");
	}

	std::string_view to_string(ModifierFlag flag) noexcept
	{
		return internal::enum_to_string(k_modifier_flags, flag);
	}

	ModifierFlag parse_modifier_flag(std::string_view text)
	{
		return internal::parse_enum(k_modifier_flags, text, "modifier flag");
	}

	std::string_view to_string(PuzzleGoal goal) noexcept
	{
		return internal::enum_to_string(k_puzzle_goals, goal);
	}

	PuzzleGoal parse_puzzle_goal(std::string_view text)
	{
		if (text.empty()) return PuzzleGoal::lethal;
		return internal::parse_enum(k_puzzle_goals, text, "puzzle goal");
	}

	MatchState create_match(
		const std::vector<std::string>& deck_0,
		const std::vector<std::string>& deck_1,
		std::uint64_t seed,
		int max_creature_slots,
		int max_support_slots,
		DuelModifier modifier)
	{
		MatchState match = create_match_with_mulligan(
			deck_0, deck_1, seed, 0, max_creature_slots, max_support_slots, modifier);
		match.players[0].mulligan_kept = true;
		match.players[1].mulligan_kept = true;
		match.active_player = 0;
		match.priority_player = 0;
		match.consecutive_passes = 0;
		match.turn_number = 1;
		match.phase = Phase::main_1;
		return match;
	}

	MatchState create_match(
		const std::vector<std::string>& deck_0,
		const std::vector<std::string>& deck_1,
		std::uint64_t seed,
		int max_creature_slots,
		int max_support_slots,
		ModifierFlags modifiers,
		const MatchRuleOverrides& overrides)
	{
		MatchState match = create_match_with_mulligan(
			deck_0, deck_1, seed, 0, max_creature_slots, max_support_slots, modifiers, overrides);
		match.players[0].mulligan_kept = true;
		match.players[1].mulligan_kept = true;
		match.active_player = 0;
		match.priority_player = 0;
		match.consecutive_passes = 0;
		match.turn_number = 1;
		match.phase = Phase::main_1;
		return match;
	}

	MatchState create_match_with_mulligan(
		const std::vector<std::string>& deck_0,
		const std::vector<std::string>& deck_1,
		std::uint64_t seed,
		int starting_player,
		int max_creature_slots,
		int max_support_slots,
		DuelModifier modifier)
	{
		MatchState match = create_match_with_mulligan(
			deck_0,
			deck_1,
			seed,
			starting_player,
			max_creature_slots,
			max_support_slots,
			ModifierFlags::from_modifier(modifier),
			{});
		match.config.modifier = modifier;
		return match;
	}

	MatchState create_match_with_mulligan(
		const std::vector<std::string>& deck_0,
		const std::vector<std::string>& deck_1,
		std::uint64_t seed,
		int starting_player,
		int max_creature_slots,
		int max_support_slots,
		ModifierFlags modifiers,
		const MatchRuleOverrides& overrides)
	{
		validate_player_index(starting_player);
		if (max_creature_slots < 1)
		{
			throw std::invalid_argument("max_creature_slots must be >= 1.");
		}
		if (max_support_slots < 1)
		{
			throw std::invalid_argument("max_support_slots must be >= 1.");
		}
		validate_rule_overrides(overrides);

		MatchState match;
		match.initial_seed = seed;
		match.config.max_creature_slots = max_creature_slots;
		match.config.max_support_slots = max_support_slots;
		match.config.modifiers = modifiers;
		match.config.overrides = overrides;

		const int base_life = modifiers.has(ModifierFlag::fast_start) ? 15 : 20;
		for (std::size_t p = 0; p < 2; ++p)
		{
			match.players[p].life = overrides.sides[p].starting_life.value_or(base_life);
		}
		match.players[0].library = deck_0;
		match.players[1].library = deck_1;

		std::uint64_t rng = seed;
		shuffle_deck(match.players[0].library, rng);
		shuffle_deck(match.players[1].library, rng);
		match.rng_state = rng;

		for (int player = 0; player < 2; ++player)
		{
			const std::size_t hand_count = effective_opening_hand_size(match, player);
			for (std::size_t i = 0; i < hand_count; ++i)
			{
				if (match.players[static_cast<std::size_t>(player)].library.empty() ||
					!draw_card(match, player))
				{
					break;
				}
			}
		}

		match.starting_player = starting_player;
		match.active_player = starting_player;
		match.priority_player = starting_player;
		match.consecutive_passes = 0;
		match.turn_number = 1;
		match.phase = Phase::mulligan;
		return match;
	}

	MatchState create_sandbox_match(
		const SandboxConfig& config,
		const CardCatalog& catalog)
	{
		validate_player_index(config.starting_player);
		if (config.max_creature_slots < 1)
		{
			throw std::invalid_argument("max_creature_slots must be >= 1.");
		}
		if (config.max_support_slots < 1)
		{
			throw std::invalid_argument("max_support_slots must be >= 1.");
		}
		if (config.starting_life < 1)
		{
			throw std::invalid_argument("starting_life must be >= 1.");
		}
		if (config.opening_hand_size < 0 || config.opening_hand_size > 7)
		{
			throw std::invalid_argument("opening_hand_size must be in [0, 7].");
		}
		if (config.starting_lands_0 < 0 || config.starting_lands_1 < 0)
		{
			throw std::invalid_argument("starting_lands must be >= 0.");
		}
		validate_rule_overrides(config.overrides);

		MatchRuleOverrides eff_overrides = config.overrides;
		const int base_life =
			(config.modifiers.has(ModifierFlag::fast_start) && config.starting_life == 20)
				? 15
				: config.starting_life;
		for (std::size_t p = 0; p < 2; ++p)
		{
			if (!eff_overrides.sides[p].starting_life.has_value())
			{
				eff_overrides.sides[p].starting_life = base_life;
			}
			if (!eff_overrides.sides[p].starting_hand_size.has_value())
			{
				eff_overrides.sides[p].starting_hand_size = config.opening_hand_size;
			}
		}

		MatchState match;
		match.initial_seed = config.seed;
		match.config.max_creature_slots = config.max_creature_slots;
		match.config.max_support_slots = config.max_support_slots;
		match.config.modifiers = config.modifiers;
		match.config.overrides = eff_overrides;
		match.config.goldfish_mode = config.goldfish_ai;

		match.players[0].life = *eff_overrides.sides[0].starting_life;
		match.players[1].life = *eff_overrides.sides[1].starting_life;
		match.players[0].library = config.deck_0;
		match.players[1].library = config.deck_1;

		std::uint64_t rng = config.seed;
		shuffle_deck(match.players[0].library, rng);
		shuffle_deck(match.players[1].library, rng);
		match.rng_state = rng;

		const std::array<int, 2> land_targets{
			config.starting_lands_0,
			config.starting_lands_1
		};
		for (int player = 0; player < 2; ++player)
		{
			PlayerState& ps = match.players[static_cast<std::size_t>(player)];
			int placed = 0;
			const int target = land_targets[static_cast<std::size_t>(player)];
			auto pull_lands = [&](bool basics_only)
			{
				for (std::size_t i = ps.library.size(); i > 0 && placed < target; --i)
				{
					const CardDef* ldef = catalog.find(ps.library[i - 1]);
					if (ldef == nullptr || ldef->type != CardType::land)
					{
						continue;
					}
					if (basics_only && !is_basic_land_card(*ldef))
					{
						continue;
					}
					Permanent land;
					land.instance_id = match.next_instance_id++;
					land.card_id = std::move(ps.library[i - 1]);
					land.controller = player;
					land.tapped = false;
					land.summoning_sick = false;
					populate_replacement_state(land, ldef);
					ps.library.erase(ps.library.begin() + static_cast<std::ptrdiff_t>(i - 1));
					match.battlefield.push_back(std::move(land));
					++placed;
				}
			};
			if (target > 0)
			{
				pull_lands(true);
				pull_lands(false);
			}
		}

		for (int player = 0; player < 2; ++player)
		{
			const std::size_t hand_count = effective_opening_hand_size(match, player);
			for (std::size_t i = 0; i < hand_count; ++i)
			{
				if (match.players[static_cast<std::size_t>(player)].library.empty() ||
					!draw_card(match, player))
				{
					break;
				}
			}
		}

		match.starting_player = config.starting_player;
		match.active_player = config.starting_player;
		match.priority_player = config.starting_player;
		match.consecutive_passes = 0;
		match.turn_number = 1;
		if (config.skip_mulligan)
		{
			match.players[0].mulligan_kept = true;
			match.players[1].mulligan_kept = true;
			match.phase = Phase::main_1;
		}
		else
		{
			match.phase = Phase::mulligan;
		}
		return match;
	}

	MatchState create_puzzle_match(const PuzzleSpec& spec)
	{
		const int active = spec.starting_active_player.value_or(spec.active_player);
		validate_player_index(active);
		if (spec.max_creature_slots < 1)
		{
			throw std::invalid_argument("max_creature_slots must be >= 1.");
		}
		if (spec.max_support_slots < 1)
		{
			throw std::invalid_argument("max_support_slots must be >= 1.");
		}
		if (!is_supported_puzzle_starting_phase(spec.starting_phase))
		{
			throw std::invalid_argument(
				"Unsupported puzzle starting_phase '" +
				std::string(to_string(spec.starting_phase)) + "'.");
		}
		if (spec.starting_phase == Phase::combat_attackers && !spec.starting_stack.empty())
		{
			throw std::invalid_argument(
				"Puzzle starting_stack must be empty when starting_phase is combat_attackers.");
		}
		validate_rule_overrides(spec.overrides);

		MatchState match;
		match.initial_seed = spec.seed;
		match.config.max_creature_slots = spec.max_creature_slots;
		match.config.max_support_slots = spec.max_support_slots;
		match.config.modifier = spec.modifier;
		match.config.modifiers = spec.modifiers;
		match.config.modifiers.add(spec.modifier);
		match.config.overrides = spec.overrides;
		if (spec.goal == PuzzleGoal::survive && spec.turn_limit > 0)
		{
			match.config.survive_turn_limit = spec.turn_limit;
		}
		match.rng_state = spec.seed;
		match.starting_player = active;
		match.active_player = active;
		match.priority_player = active;
		match.turn_number = std::max(1, spec.turn_number);
		match.phase = spec.starting_phase;

		auto populate_side = [&match](int controller, const PuzzleSideSpec& side)
		{
			PlayerState& ps = match.players[static_cast<std::size_t>(controller)];
			const auto& side_ov =
				match.config.overrides.sides[static_cast<std::size_t>(controller)];
			if (side_ov.starting_life.has_value() && side.life == 20)
			{
				ps.life = *side_ov.starting_life;
			}
			else if (match.config.has_modifier(ModifierFlag::fast_start) && side.life == 20)
			{
				ps.life = 15;
			}
			else
			{
				ps.life = side.life;
			}
			ps.hand = side.hand;
			ps.graveyard = side.graveyard;
			ps.graveyard_ids.clear();
			ps.graveyard_ids.reserve(side.graveyard.size());
			for (std::size_t i = 0; i < side.graveyard.size(); ++i)
			{
				ps.graveyard_ids.push_back(match.next_instance_id++);
			}
			ps.library = side.library;
			if (side_ov.starting_hand_size.has_value())
			{
				const std::size_t target_hand =
					static_cast<std::size_t>(std::max(0, *side_ov.starting_hand_size));
				while (ps.hand.size() < target_hand && !ps.library.empty())
				{
					ps.hand.push_back(std::move(ps.library.back()));
					ps.library.pop_back();
				}
			}
			ps.exile = side.exile;
			ps.mulligan_kept = true;
			ps.bottom_cards_needed = 0;
			ps.lands_played_this_turn = 0;

			for (const PuzzlePermanentSpec& pspec : side.battlefield)
			{
				Permanent perm;
				perm.instance_id = match.next_instance_id++;
				perm.card_id = pspec.card_id;
				perm.controller = controller;
				perm.tapped = pspec.tapped;
				perm.summoning_sick = pspec.summoning_sick;
				perm.is_token = pspec.is_token;
				perm.plus_one_counters = pspec.plus_one_counters;
				perm.damage = pspec.damage;
				perm.minus_one_counters = pspec.minus_one_counters;
				perm.saga_lore_counters = pspec.saga_lore_counters;
				perm.shield_counters = pspec.shield_counters;
				perm.keyword_counters = pspec.keyword_counters;
				perm.stun_counters = pspec.stun_counters;
				perm.charge_counters = pspec.charge_counters;
				const int host_id = perm.instance_id;
				match.battlefield.push_back(std::move(perm));

				for (const std::string& attach_id : pspec.attached_card_ids)
				{
					Permanent att;
					att.instance_id = match.next_instance_id++;
					att.card_id = attach_id;
					att.controller = controller;
					att.tapped = false;
					att.summoning_sick = false;
					att.attached_to = host_id;
					match.battlefield.push_back(std::move(att));
				}
			}
		};

		populate_side(0, spec.player);
		populate_side(1, spec.opponent);

		for (const PuzzleStackItemSpec& sspec : spec.starting_stack)
		{
			validate_player_index(sspec.controller);
			StackItem item;
			item.stack_id = match.next_stack_id++;
			item.card_id = sspec.card_id;
			item.controller = sspec.controller;
			item.target = sspec.target;
			item.secondary_target = sspec.secondary_target;
			item.kind = StackItemKind::spell;
			item.chosen_x = sspec.chosen_x;
			item.chosen_mode = sspec.chosen_mode;
			item.from_flashback = sspec.from_flashback;
			match.stack.push_back(std::move(item));
		}

		if (spec.starting_phase == Phase::combat_attackers)
		{
			match.combat.attackers_declared = false;
		}
		return match;
	}

	MatchState create_puzzle_match(const PuzzleSpec& spec, const CardCatalog& catalog)
	{
		MatchState match = create_puzzle_match(spec);
		for (Permanent& perm : match.battlefield)
		{
			populate_replacement_state(perm, catalog.find(perm.card_id));
		}
		return match;
	}

	bool mulligan_hand(MatchState& state, int player)
	{
		validate_player_index(player);
		if (match_over(state) || state.phase != Phase::mulligan)
		{
			return false;
		}
		PlayerState& current = state.players[static_cast<std::size_t>(player)];
		if (current.mulligan_kept ||
			current.mulligans_taken < 0 ||
			static_cast<std::size_t>(current.mulligans_taken) >= effective_opening_hand_size(state, player))
		{
			return false;
		}

		const int pre_turn = state.turn_number;
		const Phase pre_phase = state.phase;
		for (std::string& card_id : current.hand)
		{
			current.library.push_back(std::move(card_id));
		}
		current.hand.clear();
		shuffle_deck(current.library, state.rng_state);
		clear_all_undo_state(state);
		++current.mulligans_taken;

		const std::size_t redraw_count = effective_opening_hand_size(state, player);
		for (std::size_t i = 0; i < redraw_count; ++i)
		{
			if (current.library.empty() || !draw_card(state, player))
			{
				break;
			}
		}
		MatchCommand cmd;
		cmd.turn_number = pre_turn;
		cmd.phase = pre_phase;
		cmd.kind = CommandKind::mulligan_hand;
		cmd.player = player;
		record_command(state, std::move(cmd));
		return true;
	}

	bool keep_hand(MatchState& state, int player)
	{
		validate_player_index(player);
		if (match_over(state) || state.phase != Phase::mulligan)
		{
			return false;
		}
		PlayerState& current = state.players[static_cast<std::size_t>(player)];
		if (current.mulligan_kept)
		{
			return false;
		}
		const int pre_turn = state.turn_number;
		const Phase pre_phase = state.phase;
		clear_all_undo_state(state);
		current.mulligan_kept = true;
		current.bottom_cards_needed = std::min(
			current.mulligans_taken,
			static_cast<int>(current.hand.size()));
		try_finish_mulligan(state);
		MatchCommand cmd;
		cmd.turn_number = pre_turn;
		cmd.phase = pre_phase;
		cmd.kind = CommandKind::keep_hand;
		cmd.player = player;
		record_command(state, std::move(cmd));
		return true;
	}

	bool put_hand_card_on_bottom(MatchState& state, int player, std::size_t hand_index)
	{
		validate_player_index(player);
		if (match_over(state) || state.phase != Phase::mulligan)
		{
			return false;
		}
		PlayerState& current = state.players[static_cast<std::size_t>(player)];
		if (!current.mulligan_kept || current.bottom_cards_needed <= 0)
		{
			return false;
		}
		if (hand_index >= current.hand.size())
		{
			return false;
		}

		const int pre_turn = state.turn_number;
		const Phase pre_phase = state.phase;
		clear_all_undo_state(state);
		// Library top is back(), so bottom is begin().
		current.library.insert(current.library.begin(), std::move(current.hand[hand_index]));
		current.hand.erase(current.hand.begin() + static_cast<std::ptrdiff_t>(hand_index));
		--current.bottom_cards_needed;
		try_finish_mulligan(state);
		MatchCommand cmd;
		cmd.turn_number = pre_turn;
		cmd.phase = pre_phase;
		cmd.kind = CommandKind::put_hand_card_on_bottom;
		cmd.player = player;
		cmd.zone_index = hand_index;
		record_command(state, std::move(cmd));
		return true;
	}

	bool draw_card(MatchState& state, int player)
	{
		if (!draw_card_no_sba(state, player))
		{
			check_state_based_actions(state);
			return false;
		}
		return true;
	}

	void untap_step(MatchState& state, int player)
	{
		validate_player_index(player);
		for (Permanent& permanent : state.battlefield)
		{
			permanent.activated_mask_this_turn = 0;
			if (permanent.controller == player)
			{
				if (permanent.tapped && permanent.stun_counters > 0)
				{
					--permanent.stun_counters;
				}
				else
				{
					permanent.tapped = false;
				}
				permanent.summoning_sick = false;
			}
		}
		state.players[static_cast<std::size_t>(player)].lands_played_this_turn = 0;
	}
}
