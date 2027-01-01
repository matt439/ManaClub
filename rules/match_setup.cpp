#include "rules/internal/match_internal.h"
#include "rules/match.h"
#include <algorithm>
#include <stdexcept>
#include <utility>

namespace manaclub::rules
{
	using namespace internal;

	namespace internal
	{
		int max_lands_per_turn(const MatchState& state) noexcept
		{
			return state.modifier == DuelModifier::turbo_mana ? 2 : 1;
		}

		void perform_draw_step(MatchState& state, int player)
		{
			const int draws = (state.modifier == DuelModifier::emblem_draw) ? 2 : 1;
			for (int i = 0; i < draws; ++i)
			{
				if (!draw_card(state, player) || match_over(state))
				{
					break;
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

		void clear_manual_mana_taps(PlayerState& player) noexcept
		{
			player.manual_tapped_lands.clear();
			player.manual_tapped_colors.clear();
			player.manual_mana_taps.clear();
		}

		void clear_undo_state(MatchState& state, int player) noexcept
		{
			if (player < 0 || player > 1)
			{
				return;
			}
			PlayerState& ps = state.players[static_cast<std::size_t>(player)];
			ps.undo_stack.clear();
		}

		void clear_all_undo_state(MatchState& state) noexcept
		{
			for (PlayerState& player : state.players)
			{
				player.undo_stack.clear();
			}
		}

		void push_undo_action(PlayerState& player, UndoAction action)
		{
			if (player.undo_stack.size() >= max_undo_stack_entries)
			{
				player.undo_stack.erase(player.undo_stack.begin());
			}
			player.undo_stack.push_back(std::move(action));
		}

		void clear_mana_pools(MatchState& state) noexcept
		{
			for (PlayerState& player : state.players)
			{
				player.mana_pool.clear();
				clear_manual_mana_taps(player);
				player.undo_stack.clear();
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

	std::string_view to_string(AutoPassMode mode) noexcept
	{
		switch (mode)
		{
		case AutoPassMode::smart_auto: return "smart_auto";
		case AutoPassMode::hold_priority_once: return "hold_priority_once";
		case AutoPassMode::pass_to_end: return "pass_to_end";
		}
		return "unknown";
	}

	AutoPassMode parse_auto_pass_mode(std::string_view text)
	{
		if (text == "smart_auto" || text.empty()) return AutoPassMode::smart_auto;
		if (text == "hold_priority_once") return AutoPassMode::hold_priority_once;
		if (text == "pass_to_end") return AutoPassMode::pass_to_end;
		throw std::invalid_argument("Unknown auto pass mode '" + std::string(text) + "'.");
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
		switch (modifier)
		{
		case DuelModifier::none: return "none";
		case DuelModifier::pauper: return "pauper";
		case DuelModifier::singleton: return "singleton";
		case DuelModifier::turbo_mana: return "turbo_mana";
		case DuelModifier::fast_start: return "fast_start";
		case DuelModifier::emblem_power: return "emblem_power";
		case DuelModifier::emblem_draw: return "emblem_draw";
		}
		return "unknown";
	}

	DuelModifier parse_duel_modifier(std::string_view text)
	{
		if (text == "none" || text.empty()) return DuelModifier::none;
		if (text == "pauper") return DuelModifier::pauper;
		if (text == "singleton") return DuelModifier::singleton;
		if (text == "turbo_mana") return DuelModifier::turbo_mana;
		if (text == "fast_start") return DuelModifier::fast_start;
		if (text == "emblem_power") return DuelModifier::emblem_power;
		if (text == "emblem_draw") return DuelModifier::emblem_draw;
		throw std::invalid_argument("Unknown duel modifier '" + std::string(text) + "'.");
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

	MatchState create_match_with_mulligan(
		const std::vector<std::string>& deck_0,
		const std::vector<std::string>& deck_1,
		std::uint64_t seed,
		int starting_player,
		int max_creature_slots,
		int max_support_slots,
		DuelModifier modifier)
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

		MatchState match;
		match.initial_seed = seed;
		match.max_creature_slots = max_creature_slots;
		match.max_support_slots = max_support_slots;
		match.modifier = modifier;
		if (modifier == DuelModifier::fast_start)
		{
			match.players[0].life = 15;
			match.players[1].life = 15;
		}
		match.players[0].library = deck_0;
		match.players[1].library = deck_1;

		std::uint64_t rng = seed;
		shuffle_deck(match.players[0].library, rng);
		shuffle_deck(match.players[1].library, rng);
		match.rng_state = rng;

		for (int player = 0; player < 2; ++player)
		{
			for (std::size_t i = 0; i < opening_hand_size; ++i)
			{
				if (!draw_card(match, player))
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

	MatchState create_puzzle_match(const PuzzleSpec& spec)
	{
		validate_player_index(spec.active_player);
		if (spec.max_creature_slots < 1)
		{
			throw std::invalid_argument("max_creature_slots must be >= 1.");
		}
		if (spec.max_support_slots < 1)
		{
			throw std::invalid_argument("max_support_slots must be >= 1.");
		}

		MatchState match;
		match.initial_seed = spec.seed;
		match.max_creature_slots = spec.max_creature_slots;
		match.max_support_slots = spec.max_support_slots;
		match.modifier = spec.modifier;
		match.rng_state = spec.seed;
		match.starting_player = spec.active_player;
		match.active_player = spec.active_player;
		match.priority_player = spec.active_player;
		match.turn_number = std::max(1, spec.turn_number);
		match.phase = spec.starting_phase;

		auto populate_side = [&match](int controller, const PuzzleSideSpec& side)
		{
			PlayerState& ps = match.players[static_cast<std::size_t>(controller)];
			ps.life = side.life;
			ps.hand = side.hand;
			ps.graveyard = side.graveyard;
			ps.graveyard_ids.clear();
			ps.graveyard_ids.reserve(side.graveyard.size());
			for (std::size_t i = 0; i < side.graveyard.size(); ++i)
			{
				ps.graveyard_ids.push_back(match.next_instance_id++);
			}
			ps.library = side.library;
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

		if (spec.starting_phase == Phase::combat_attackers)
		{
			match.combat.attackers_declared = false;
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
		if (current.mulligan_kept || current.mulligans_taken >= static_cast<int>(opening_hand_size))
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

		for (std::size_t i = 0; i < opening_hand_size; ++i)
		{
			if (!draw_card(state, player))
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
		validate_player_index(player);
		clear_all_undo_state(state);
		PlayerState& current = state.players[static_cast<std::size_t>(player)];
		if (current.library.empty())
		{
			current.lost_by_empty_draw = true;
			check_state_based_actions(state);
			return false;
		}
		current.hand.push_back(std::move(current.library.back()));
		current.library.pop_back();
		return true;
	}

	void untap_step(MatchState& state, int player)
	{
		validate_player_index(player);
		for (Permanent& permanent : state.battlefield)
		{
			if (permanent.controller == player)
			{
				permanent.tapped = false;
				permanent.summoning_sick = false;
				permanent.activated_mask_this_turn = 0;
			}
		}
		state.players[static_cast<std::size_t>(player)].lands_played_this_turn = 0;
	}
}
