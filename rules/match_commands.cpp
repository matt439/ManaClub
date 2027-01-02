#include "rules/internal/match_internal.h"
#include "rules/match.h"

#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <variant>
#include <vector>

namespace manaclub::rules
{
	using namespace internal;

	namespace
	{
		// Matches game::codec::k_max_command_log_items so recorded command logs
		// stay bounded and never exceed resume deserialization limits.
		constexpr std::size_t max_command_log_entries = 4096u;

		void set_invariant_error(std::string* out_error, std::string message) noexcept
		{
			if (out_error == nullptr)
			{
				return;
			}
			try
			{
				*out_error = std::move(message);
			}
			catch (...)
			{
			}
		}

		bool is_valid_player_id(int player) noexcept
		{
			return player == 0 || player == 1;
		}

		bool is_combat_phase(Phase phase) noexcept
		{
			return phase == Phase::combat_attackers ||
				phase == Phase::combat_blockers ||
				phase == Phase::combat_first_strike_damage ||
				phase == Phase::combat_damage;
		}

		bool is_valid_undo_action_kind(UndoActionKind kind) noexcept
		{
			switch (kind)
			{
			case UndoActionKind::tap_land:
			case UndoActionKind::mana_ability:
			case UndoActionKind::play_land:
				return true;
			}
			return false;
		}

		bool is_valid_mana_color(ManaColor color) noexcept
		{
			return color_index(color) < mana_color_count;
		}

		bool check_match_invariants_impl(
			const MatchState& state,
			const CardCatalog& catalog,
			std::string* out_error)
		{
			if (state.winner.has_value() && state.is_draw)
			{
				set_invariant_error(out_error, "MatchState cannot have both winner and is_draw set.");
				return false;
			}
			if (state.winner.has_value() && !is_valid_player_id(*state.winner))
			{
				set_invariant_error(out_error, "MatchState winner must be 0 or 1.");
				return false;
			}
			if (!is_valid_player_id(state.active_player))
			{
				set_invariant_error(out_error, "active_player must be 0 or 1.");
				return false;
			}
			if (!is_valid_player_id(state.priority_player))
			{
				set_invariant_error(out_error, "priority_player must be 0 or 1.");
				return false;
			}
			if (!is_valid_player_id(state.starting_player))
			{
				set_invariant_error(out_error, "starting_player must be 0 or 1.");
				return false;
			}
			if (!is_valid_phase(state.phase))
			{
				set_invariant_error(out_error, "Invalid phase value.");
				return false;
			}
			if (state.turn_number < 1)
			{
				set_invariant_error(out_error, "turn_number must be >= 1.");
				return false;
			}
			if (state.consecutive_passes < 0 || state.consecutive_passes > 2)
			{
				set_invariant_error(out_error, "consecutive_passes must be in [0, 2].");
				return false;
			}
			if (state.config.max_creature_slots < 1 || state.config.max_support_slots < 1)
			{
				set_invariant_error(out_error, "max_creature_slots and max_support_slots must be >= 1.");
				return false;
			}
			for (std::size_t p = 0; p < 2; ++p)
			{
				const MatchSideOverrides& side = state.config.overrides.sides[p];
				if (side.starting_life.has_value() && *side.starting_life < 1)
				{
					set_invariant_error(out_error, "MatchSideOverrides starting_life must be >= 1.");
					return false;
				}
				if (side.starting_hand_size.has_value() && *side.starting_hand_size < 0)
				{
					set_invariant_error(out_error, "MatchSideOverrides starting_hand_size must be >= 0.");
					return false;
				}
			}
			if (state.triggers_queued_this_turn < 0)
			{
				set_invariant_error(out_error, "triggers_queued_this_turn must be >= 0.");
				return false;
			}
			if (state.next_instance_id < 1 || state.next_stack_id < 1 || state.next_command_seq < 1)
			{
				set_invariant_error(out_error, "next_instance_id, next_stack_id, and next_command_seq must be >= 1.");
				return false;
			}

			// Player bounds and mana pool invariants.
			std::vector<int> used_instance_ids;
			used_instance_ids.reserve(
				state.battlefield.size() +
				state.players[0].graveyard_ids.size() +
				state.players[1].graveyard_ids.size());

			for (std::size_t p = 0; p < 2; ++p)
			{
				const PlayerState& ps = state.players[p];
				if (ps.lands_played_this_turn < 0)
				{
					set_invariant_error(out_error, "lands_played_this_turn must be >= 0.");
					return false;
				}
				if (ps.mulligans_taken < 0 || ps.bottom_cards_needed < 0)
				{
					set_invariant_error(out_error, "mulligan counters must be >= 0.");
					return false;
				}
				if (ps.mana_pool.colorless < 0)
				{
					set_invariant_error(out_error, "mana_pool.colorless must be >= 0.");
					return false;
				}
				for (std::size_t c = 0; c < mana_color_count; ++c)
				{
					if (ps.mana_pool.colored[c] < 0)
					{
						set_invariant_error(out_error, "mana_pool colored count must be >= 0.");
						return false;
					}
				}
				if (!ps.graveyard_ids.empty() && ps.graveyard_ids.size() != ps.graveyard.size())
				{
					set_invariant_error(out_error, "graveyard_ids size must match graveyard size when populated.");
					return false;
				}
				if (!ps.manual_tapped_colors.empty() &&
					ps.manual_tapped_colors.size() != ps.manual_tapped_lands.size())
				{
					set_invariant_error(out_error, "manual_tapped_colors size must match manual_tapped_lands size.");
					return false;
				}
				for (const int land_id : ps.manual_tapped_lands)
				{
					if (land_id <= 0 || land_id >= state.next_instance_id)
					{
						set_invariant_error(out_error, "manual_tapped_lands permanent_id out of [1, next_instance_id) bounds.");
						return false;
					}
				}
				for (const ManaColor color : ps.manual_tapped_colors)
				{
					if (!is_valid_mana_color(color))
					{
						set_invariant_error(out_error, "manual_tapped_colors contains invalid ManaColor value.");
						return false;
					}
				}
				for (const ManualManaTap& tap : ps.manual_mana_taps)
				{
					if (tap.permanent_id <= 0 || tap.permanent_id >= state.next_instance_id)
					{
						set_invariant_error(out_error, "manual_mana_taps permanent_id out of [1, next_instance_id) bounds.");
						return false;
					}
					if (tap.colorless_added < 0)
					{
						set_invariant_error(out_error, "manual_mana_taps colorless_added must be >= 0.");
						return false;
					}
					if (tap.ability_index < -1)
					{
						set_invariant_error(out_error, "manual_mana_taps ability_index must be >= -1.");
						return false;
					}
					for (const ManaColor color : tap.colors_added)
					{
						if (!is_valid_mana_color(color))
						{
							set_invariant_error(out_error, "manual_mana_taps colors_added contains invalid ManaColor value.");
							return false;
						}
					}
				}
				if (ps.undo_stack.size() > max_undo_stack_entries)
				{
					set_invariant_error(out_error, "undo_stack exceeds max_undo_stack_entries.");
					return false;
				}
				if (!is_valid_auto_pass_mode(ps.auto_pass_mode))
				{
					set_invariant_error(out_error, "Invalid auto_pass_mode value.");
					return false;
				}
				for (const std::string& cid : ps.library)
				{
					if (catalog.find(cid) == nullptr)
					{
						set_invariant_error(out_error, "Library contains unknown catalog card_id '" + cid + "'.");
						return false;
					}
				}
				for (const std::string& cid : ps.hand)
				{
					if (catalog.find(cid) == nullptr)
					{
						set_invariant_error(out_error, "Hand contains unknown catalog card_id '" + cid + "'.");
						return false;
					}
				}
				for (const std::string& cid : ps.graveyard)
				{
					if (catalog.find(cid) == nullptr)
					{
						set_invariant_error(out_error, "Graveyard contains unknown catalog card_id '" + cid + "'.");
						return false;
					}
				}
				for (const std::string& cid : ps.exile)
				{
					if (catalog.find(cid) == nullptr)
					{
						set_invariant_error(out_error, "Exile contains unknown catalog card_id '" + cid + "'.");
						return false;
					}
				}
				for (const UndoAction& undo : ps.undo_stack)
				{
					if (!is_valid_undo_action_kind(undo.kind))
					{
						set_invariant_error(out_error, "UndoAction has invalid kind.");
						return false;
					}
					if (undo.permanent_id <= 0 || undo.permanent_id >= state.next_instance_id)
					{
						set_invariant_error(out_error, "UndoAction permanent_id out of [1, next_instance_id) bounds.");
						return false;
					}
					if (undo.turn_number < 1 || !is_valid_phase(undo.phase) ||
						!is_valid_player_id(undo.priority_player))
					{
						set_invariant_error(out_error, "UndoAction turn_number, phase, or priority_player invalid.");
						return false;
					}
					if (undo.prev_consecutive_passes < 0 || undo.prev_consecutive_passes > 2)
					{
						set_invariant_error(out_error, "UndoAction prev_consecutive_passes must be in [0, 2].");
						return false;
					}
					if (undo.colorless_added < 0 || undo.prev_mana_pool.colorless < 0)
					{
						set_invariant_error(out_error, "UndoAction colorless mana fields must be >= 0.");
						return false;
					}
					for (std::size_t c = 0; c < mana_color_count; ++c)
					{
						if (undo.prev_mana_pool.colored[c] < 0)
						{
							set_invariant_error(out_error, "UndoAction prev_mana_pool colored count must be >= 0.");
							return false;
						}
					}
					if (!undo.card_id.empty() && catalog.find(undo.card_id) == nullptr)
					{
						set_invariant_error(out_error, "UndoAction contains unknown catalog card_id '" + undo.card_id + "'.");
						return false;
					}
					for (const ManaColor color : undo.colors_added)
					{
						if (!is_valid_mana_color(color))
						{
							set_invariant_error(out_error, "UndoAction colors_added contains invalid ManaColor value.");
							return false;
						}
					}
					if (undo.kind == UndoActionKind::tap_land)
					{
						if (undo.colors_added.size() != 1 || undo.colorless_added != 0)
						{
							set_invariant_error(out_error, "UndoAction tap_land must record exactly 1 added color and 0 colorless.");
							return false;
						}
					}
					else if (undo.kind == UndoActionKind::mana_ability)
					{
						if (undo.card_id.empty() || undo.ability_index < 0)
						{
							set_invariant_error(out_error, "UndoAction mana_ability requires non-empty card_id and ability_index >= 0.");
							return false;
						}
						for (const int tid : undo.auto_tapped_perm_ids)
						{
							if (tid <= 0 || tid >= state.next_instance_id)
							{
								set_invariant_error(out_error, "UndoAction auto_tapped_perm_id out of [1, next_instance_id) bounds.");
								return false;
							}
						}
					}
					else if (undo.kind == UndoActionKind::play_land)
					{
						if (undo.card_id.empty() || undo.ability_index != -1 ||
							!undo.colors_added.empty() || undo.colorless_added != 0)
						{
							set_invariant_error(out_error, "UndoAction play_land has invalid fields.");
							return false;
						}
					}
				}
				for (const int gy_id : ps.graveyard_ids)
				{
					if (gy_id <= 0 || gy_id >= state.next_instance_id)
					{
						set_invariant_error(out_error, "graveyard_id out of [1, next_instance_id) bounds.");
						return false;
					}
					if (contains_id(used_instance_ids, gy_id))
					{
						set_invariant_error(out_error, "Duplicate graveyard_id / instance_id detected.");
						return false;
					}
					used_instance_ids.push_back(gy_id);
				}
			}

			// Battlefield instance IDs, catalog card IDs, bounds, and non-negative counters.
			for (const Permanent& perm : state.battlefield)
			{
				if (catalog.find(perm.card_id) == nullptr)
				{
					set_invariant_error(out_error, "Battlefield permanent contains unknown catalog card_id '" + perm.card_id + "'.");
					return false;
				}
				if (perm.instance_id <= 0 || perm.instance_id >= state.next_instance_id)
				{
					set_invariant_error(out_error, "Permanent instance_id out of [1, next_instance_id) bounds.");
					return false;
				}
				if (!is_valid_player_id(perm.controller))
				{
					set_invariant_error(out_error, "Permanent controller must be 0 or 1.");
					return false;
				}
				if (perm.damage < 0 || perm.plus_one_counters < 0 || perm.saga_lore_counters < 0 ||
					perm.shield_counters < 0 || perm.minus_one_counters < 0 ||
					perm.stun_counters < 0 || perm.charge_counters < 0)
				{
					set_invariant_error(out_error, "Permanent damage/counters must be >= 0.");
					return false;
				}
				for (const ReplacementDef& rep : perm.replacements)
				{
					if (rep.amount < 0)
					{
						set_invariant_error(out_error, "Permanent replacement amount must be >= 0.");
						return false;
					}
				}
				if (contains_id(used_instance_ids, perm.instance_id))
				{
					set_invariant_error(out_error, "Duplicate permanent instance_id detected.");
					return false;
				}
				used_instance_ids.push_back(perm.instance_id);
			}

			// Creature and support slot caps per player.
			for (int p = 0; p < 2; ++p)
			{
				if (occupied_creature_slots(state, catalog, p) > state.config.max_creature_slots)
				{
					set_invariant_error(out_error, "Player exceeds max_creature_slots.");
					return false;
				}
				// Detached Equipment may legally overflow max_support_slots when a
				// host dies or gains protection after the player equipped it to free
				// a slot; enforce the cap on non-equipment unattached supports.
				int non_equip_support_slots = 0;
				std::vector<std::string_view> seen_support_tokens;
				for (const Permanent& perm : state.battlefield)
				{
					if (perm.controller != p || perm.attached_to != 0)
					{
						continue;
					}
					const CardDef* def = catalog.find(perm.card_id);
					if (def == nullptr || !is_support_card(*def) || is_equipment_card(*def))
					{
						continue;
					}
					if (!perm.is_token)
					{
						++non_equip_support_slots;
						continue;
					}
					if (std::find(
						seen_support_tokens.begin(),
						seen_support_tokens.end(),
						perm.card_id) == seen_support_tokens.end())
					{
						seen_support_tokens.push_back(perm.card_id);
						++non_equip_support_slots;
					}
				}
				if (non_equip_support_slots > state.config.max_support_slots)
				{
					set_invariant_error(out_error, "Player exceeds max_support_slots.");
					return false;
				}
			}

			// Attachment host and equipment controller validity.
			for (const Permanent& perm : state.battlefield)
			{
				if (perm.attached_to == 0)
				{
					continue;
				}
				if (perm.attached_to == perm.instance_id)
				{
					set_invariant_error(out_error, "Permanent cannot be attached to itself.");
					return false;
				}
				const Permanent* host = find_permanent(state, perm.attached_to);
				if (host == nullptr)
				{
					if (match_over(state))
					{
						// check_state_based_actions() returns early once the match ends,
						// so a host removed mid-effect-sequence before a game-ending draw
						// can leave the attachment uncleaned.
						continue;
					}
					set_invariant_error(out_error, "Attached permanent references missing host instance_id.");
					return false;
				}
				const CardDef* att_def = catalog.find(perm.card_id);
				if (att_def != nullptr && !is_equipment_card(*att_def) && !is_aura_card(*att_def))
				{
					set_invariant_error(out_error, "Non-equipment/non-aura permanent has attached_to set.");
					return false;
				}
				if (att_def != nullptr && is_equipment_card(*att_def) && host->controller != perm.controller)
				{
					set_invariant_error(out_error, "Equipment must be attached to a creature controlled by the same player.");
					return false;
				}
				const CardDef* host_def = catalog.find(host->card_id);
				if (host_def != nullptr && host_def->type != CardType::creature)
				{
					set_invariant_error(out_error, "Attached permanent host must be a creature.");
					return false;
				}
			}

			// Stack ID monotonicity, catalog card IDs, and uniqueness.
			std::vector<int> used_stack_ids;
			used_stack_ids.reserve(state.stack.size());
			for (const StackItem& item : state.stack)
			{
				const bool is_emblem_stack_trigger =
					item.kind == StackItemKind::triggered_ability &&
					item.source_permanent_id == 0 &&
					find_emblem(state, item.controller, item.card_id) != nullptr;
				if (!is_emblem_stack_trigger && catalog.find(item.card_id) == nullptr)
				{
					set_invariant_error(out_error, "StackItem contains unknown catalog card_id '" + item.card_id + "'.");
					return false;
				}
				if (!item.target_card_id.empty() && catalog.find(item.target_card_id) == nullptr)
				{
					set_invariant_error(out_error, "StackItem contains unknown target_card_id '" + item.target_card_id + "'.");
					return false;
				}
				if (item.stack_id <= 0 || item.stack_id >= state.next_stack_id)
				{
					set_invariant_error(out_error, "StackItem stack_id out of [1, next_stack_id) bounds.");
					return false;
				}
				if (!is_valid_player_id(item.controller))
				{
					set_invariant_error(out_error, "StackItem controller must be 0 or 1.");
					return false;
				}
				if (item.saga_chapter < 0)
				{
					set_invariant_error(out_error, "StackItem saga_chapter must be >= 0.");
					return false;
				}
				if (contains_id(used_stack_ids, item.stack_id))
				{
					set_invariant_error(out_error, "Duplicate StackItem stack_id detected.");
					return false;
				}
				used_stack_ids.push_back(item.stack_id);
			}

			// Pending prompt controller bounds and catalog card IDs.
			for (const PendingTrigger& trig : state.pending_triggers)
			{
				const bool is_emblem_pending_trigger =
					trig.source_permanent_id == 0 &&
					find_emblem(state, trig.controller, trig.source_card_id) != nullptr;
				if (!is_emblem_pending_trigger && catalog.find(trig.source_card_id) == nullptr)
				{
					set_invariant_error(out_error, "PendingTrigger contains unknown source_card_id '" + trig.source_card_id + "'.");
					return false;
				}
				if (!is_valid_player_id(trig.controller))
				{
					set_invariant_error(out_error, "PendingTrigger controller must be 0 or 1.");
					return false;
				}
				if (trig.source_permanent_id < 0 || trig.source_permanent_id >= state.next_instance_id)
				{
					set_invariant_error(out_error, "PendingTrigger source_permanent_id out of bounds.");
					return false;
				}
			}
			if (state.pending_choice.has_value())
			{
				auto validate_continuation_choice =
					[&](const auto& cont, const char* label) -> bool
				{
					if (!is_valid_player_id(cont.player))
					{
						set_invariant_error(out_error, std::string(label) + " player must be 0 or 1.");
						return false;
					}
					if (cont.after_source_permanent_id < 0 ||
						cont.after_source_permanent_id >= state.next_instance_id)
					{
						set_invariant_error(
							out_error,
							std::string(label) + " after_source_permanent_id out of [0, next_instance_id) bounds.");
						return false;
					}
					if (!cont.source_card_id.empty())
					{
						const bool is_emblem_source =
							cont.after_source_permanent_id == 0 &&
							!cont.is_spell &&
							(find_emblem(state, 0, cont.source_card_id) != nullptr ||
								find_emblem(state, 1, cont.source_card_id) != nullptr);
						if (!is_emblem_source && catalog.find(cont.source_card_id) == nullptr)
						{
							set_invariant_error(
								out_error,
								std::string(label) + " contains unknown source_card_id '" +
									cont.source_card_id + "'.");
							return false;
						}
					}
					if (!cont.after_target_card_id.empty() &&
						catalog.find(cont.after_target_card_id) == nullptr)
					{
						set_invariant_error(
							out_error,
							std::string(label) + " contains unknown after_target_card_id.");
						return false;
					}
					for (const SpellEffect& eff : cont.after_effects)
					{
						if (!eff.token_card_id.empty() && catalog.find(eff.token_card_id) == nullptr)
						{
							set_invariant_error(
								out_error,
								std::string(label) + " after_effects contains unknown token_card_id '" +
									eff.token_card_id + "'.");
							return false;
						}
					}
					return true;
				};

				bool choice_ok = true;
				std::visit(
					[&](const auto& choice)
					{
						using T = std::decay_t<decltype(choice)>;
						if constexpr (std::is_same_v<T, PendingScry>)
						{
							if (!validate_continuation_choice(choice, "PendingScry"))
							{
								choice_ok = false;
								return;
							}
							if (choice.cards.empty())
							{
								set_invariant_error(out_error, "PendingScry cards must not be empty.");
								choice_ok = false;
								return;
							}
							for (const std::string& cid : choice.cards)
							{
								if (catalog.find(cid) == nullptr)
								{
									set_invariant_error(out_error, "PendingScry contains unknown catalog card_id '" + cid + "'.");
									choice_ok = false;
									return;
								}
							}
						}
						else if constexpr (std::is_same_v<T, PendingDiscard>)
						{
							if (!validate_continuation_choice(choice, "PendingDiscard"))
							{
								choice_ok = false;
								return;
							}
							if (choice.remaining <= 0)
							{
								set_invariant_error(out_error, "PendingDiscard remaining must be > 0.");
								choice_ok = false;
								return;
							}
							if (!match_over(state) &&
								state.players[static_cast<std::size_t>(choice.player)].hand.empty())
							{
								set_invariant_error(out_error, "PendingDiscard requires non-empty hand.");
								choice_ok = false;
							}
						}
						else if constexpr (std::is_same_v<T, PendingSacrifice>)
						{
							if (!validate_continuation_choice(choice, "PendingSacrifice"))
							{
								choice_ok = false;
								return;
							}
							if (choice.remaining <= 0)
							{
								set_invariant_error(out_error, "PendingSacrifice remaining must be > 0.");
								choice_ok = false;
								return;
							}
							if (!match_over(state) && !needs_forced_sacrifice(state, catalog))
							{
								set_invariant_error(out_error, "PendingSacrifice is unsatisfiable (no creature to sacrifice).");
								choice_ok = false;
							}
						}
						else if constexpr (std::is_same_v<T, PendingLandFetch>)
						{
							if (!validate_continuation_choice(choice, "PendingLandFetch"))
							{
								choice_ok = false;
								return;
							}
							if (choice.available_colors.empty())
							{
								set_invariant_error(out_error, "PendingLandFetch available_colors must not be empty.");
								choice_ok = false;
								return;
							}
							const std::vector<std::string>& lib =
								state.players[static_cast<std::size_t>(choice.player)].library;
							for (const ManaColor color : choice.available_colors)
							{
								if (!is_valid_mana_color(color))
								{
									set_invariant_error(out_error, "PendingLandFetch available_colors contains invalid ManaColor value.");
									choice_ok = false;
									return;
								}
								if (!match_over(state))
								{
									bool has_match = false;
									for (const std::string& cid : lib)
									{
										const CardDef* ldef = catalog.find(cid);
										if (ldef != nullptr &&
											is_basic_land_card(*ldef) &&
											card_produces_color(*ldef, color))
										{
											has_match = true;
											break;
										}
									}
									if (!has_match)
									{
										set_invariant_error(
											out_error,
											"PendingLandFetch available_colors lists color with no matching basic land in player library.");
										choice_ok = false;
										return;
									}
								}
							}
						}
						else if constexpr (std::is_same_v<T, PendingTriggerTarget>)
						{
							if (!is_valid_player_id(choice.player))
							{
								set_invariant_error(out_error, "PendingTriggerTarget player must be 0 or 1.");
								choice_ok = false;
								return;
							}
							if (choice.trigger_index != 0)
							{
								set_invariant_error(out_error, "PendingTriggerTarget trigger_index must be 0.");
								choice_ok = false;
								return;
							}
							if (state.pending_triggers.empty())
							{
								set_invariant_error(out_error, "PendingTriggerTarget requires non-empty pending_triggers.");
								choice_ok = false;
								return;
							}
							const PendingTrigger& front_trigger = state.pending_triggers[0];
							if (front_trigger.controller != choice.player)
							{
								set_invariant_error(out_error, "PendingTriggerTarget player does not match trigger controller.");
								choice_ok = false;
								return;
							}
							if (pending_trigger_target_effect(front_trigger) == nullptr)
							{
								set_invariant_error(out_error, "PendingTriggerTarget trigger must require a target.");
								choice_ok = false;
								return;
							}
							if (!match_over(state) &&
								legal_targets_for_pending_trigger(state, catalog, front_trigger).empty())
							{
								set_invariant_error(out_error, "PendingTriggerTarget trigger has no legal targets.");
								choice_ok = false;
							}
						}
					},
					*state.pending_choice);
				if (!choice_ok)
				{
					return false;
				}
			}

			// Combat/phase consistency.
			const CombatState& combat = state.combat;
			if (combat.blocker_order_declared != combat.unordered_attackers.empty())
			{
				set_invariant_error(out_error, "blocker_order_declared disagrees with unordered_attackers.empty().");
				return false;
			}
			if (!is_combat_phase(state.phase))
			{
				if (!combat.attackers.empty() ||
					!combat.blocks.empty() ||
					!combat.blocked_attackers.empty() ||
					!combat.dealt_first_strike.empty() ||
					!combat.unordered_attackers.empty() ||
					combat.attackers_declared ||
					combat.blockers_declared ||
					!combat.blocker_order_declared)
				{
					set_invariant_error(out_error, "CombatState must be empty outside combat phases.");
					return false;
				}
			}
			else
			{
				if (state.phase == Phase::combat_attackers && !combat.attackers_declared)
				{
					if (!combat.attackers.empty() ||
						!combat.blocks.empty() ||
						!combat.blocked_attackers.empty() ||
						combat.blockers_declared)
					{
						set_invariant_error(out_error, "Combat lists must be empty before attackers are declared.");
						return false;
					}
				}
				if (state.phase == Phase::combat_blockers && !combat.attackers_declared)
				{
					set_invariant_error(out_error, "combat_blockers requires attackers_declared == true.");
					return false;
				}
				if ((state.phase == Phase::combat_first_strike_damage ||
					state.phase == Phase::combat_damage) &&
					(!combat.attackers_declared || !combat.blockers_declared))
				{
					set_invariant_error(out_error, "Combat damage phases require attackers and blockers declared.");
					return false;
				}
				if (!combat.blockers_declared &&
					(!combat.blocks.empty() ||
						!combat.blocked_attackers.empty() ||
						!combat.unordered_attackers.empty() ||
						!combat.blocker_order_declared))
				{
					set_invariant_error(out_error, "Blocker lists must be empty before blockers are declared.");
					return false;
				}

				std::vector<int> seen_attackers;
				seen_attackers.reserve(combat.attackers.size());
				for (const int id : combat.attackers)
				{
					if (id <= 0 || id >= state.next_instance_id || contains_id(seen_attackers, id))
					{
						set_invariant_error(out_error, "Invalid or duplicate attacker_id in combat.attackers.");
						return false;
					}
					seen_attackers.push_back(id);
				}

				std::vector<int> seen_blocked;
				seen_blocked.reserve(combat.blocked_attackers.size());
				for (const int id : combat.blocked_attackers)
				{
					if (!contains_id(seen_attackers, id) || contains_id(seen_blocked, id))
					{
						set_invariant_error(out_error, "blocked_attackers must be unique subset of attackers.");
						return false;
					}
					seen_blocked.push_back(id);
				}

				std::vector<int> seen_blockers;
				seen_blockers.reserve(combat.blocks.size());
				for (const BlockAssignment& block : combat.blocks)
				{
					if (block.blocker_id <= 0 || block.blocker_id >= state.next_instance_id)
					{
						set_invariant_error(out_error, "BlockAssignment blocker_id out of bounds.");
						return false;
					}
					if (contains_id(seen_blockers, block.blocker_id))
					{
						set_invariant_error(out_error, "Duplicate blocker_id in combat.blocks.");
						return false;
					}
					if (!contains_id(seen_blocked, block.attacker_id))
					{
						set_invariant_error(out_error, "BlockAssignment attacker_id missing from blocked_attackers.");
						return false;
					}
					seen_blockers.push_back(block.blocker_id);
				}

				std::vector<int> seen_unordered;
				seen_unordered.reserve(combat.unordered_attackers.size());
				for (const int id : combat.unordered_attackers)
				{
					if (!contains_id(seen_blocked, id) || contains_id(seen_unordered, id))
					{
						set_invariant_error(out_error, "unordered_attackers must be unique subset of blocked_attackers.");
						return false;
					}
					seen_unordered.push_back(id);
				}
			}

			// Command log bounds and monotonicity.
			if (state.command_log.size() > max_command_log_entries)
			{
				set_invariant_error(out_error, "command_log exceeds max_command_log_entries.");
				return false;
			}
			std::uint64_t prev_seq = 0;
			for (const MatchCommand& cmd : state.command_log)
			{
				if (cmd.command_seq == 0 || cmd.command_seq >= state.next_command_seq)
				{
					set_invariant_error(out_error, "MatchCommand command_seq out of [1, next_command_seq) bounds.");
					return false;
				}
				if (cmd.command_seq <= prev_seq)
				{
					set_invariant_error(out_error, "MatchCommand command_seq must be strictly increasing.");
					return false;
				}
				if (!is_valid_player_id(cmd.player))
				{
					set_invariant_error(out_error, "MatchCommand player must be 0 or 1.");
					return false;
				}
				if (cmd.mana_color.has_value() && !is_valid_mana_color(*cmd.mana_color))
				{
					set_invariant_error(out_error, "MatchCommand mana_color contains invalid ManaColor value.");
					return false;
				}
				prev_seq = cmd.command_seq;
			}

			return true;
		}
	}

	namespace internal
	{
		void record_command(MatchState& state, MatchCommand cmd)
		{
			if (!state.record_commands)
			{
				return;
			}
			if (state.command_log.size() >= max_command_log_entries)
			{
				const std::size_t drop_count =
					(state.command_log.size() - max_command_log_entries) + 1u;
				state.command_log.erase(
					state.command_log.begin(),
					state.command_log.begin() + static_cast<std::ptrdiff_t>(drop_count));
			}
			cmd.command_seq = state.next_command_seq++;
			state.command_log.push_back(std::move(cmd));
		}
	}

	std::string_view to_string(CommandKind kind) noexcept
	{
		switch (kind)
		{
		case CommandKind::mulligan_hand: return "mulligan_hand";
		case CommandKind::keep_hand: return "keep_hand";
		case CommandKind::put_hand_card_on_bottom: return "put_hand_card_on_bottom";
		case CommandKind::tap_land_for_mana: return "tap_land_for_mana";
		case CommandKind::undo_last_land_tap: return "undo_last_land_tap";
		case CommandKind::undo_all_manual_land_taps: return "undo_all_manual_land_taps";
		case CommandKind::undo_last_action: return "undo_last_action";
		case CommandKind::play_land: return "play_land";
		case CommandKind::cast_spell: return "cast_spell";
		case CommandKind::cycle_card: return "cycle_card";
		case CommandKind::cast_flashback: return "cast_flashback";
		case CommandKind::activate_equip: return "activate_equip";
		case CommandKind::activate_ability: return "activate_ability";
		case CommandKind::declare_attackers: return "declare_attackers";
		case CommandKind::declare_blockers: return "declare_blockers";
		case CommandKind::order_blockers: return "order_blockers";
		case CommandKind::choose_trigger_target: return "choose_trigger_target";
		case CommandKind::resolve_scry_choice: return "resolve_scry_choice";
		case CommandKind::resolve_forced_discard: return "resolve_forced_discard";
		case CommandKind::resolve_forced_sacrifice: return "resolve_forced_sacrifice";
		case CommandKind::resolve_land_fetch: return "resolve_land_fetch";
		case CommandKind::discard_card: return "discard_card";
		case CommandKind::pass_priority: return "pass_priority";
		case CommandKind::set_phase_stop: return "set_phase_stop";
		case CommandKind::set_auto_pass_mode: return "set_auto_pass_mode";
		}
		return "unknown";
	}

	CommandKind parse_command_kind(std::string_view text)
	{
		if (text == "mulligan_hand") return CommandKind::mulligan_hand;
		if (text == "keep_hand") return CommandKind::keep_hand;
		if (text == "put_hand_card_on_bottom") return CommandKind::put_hand_card_on_bottom;
		if (text == "tap_land_for_mana") return CommandKind::tap_land_for_mana;
		if (text == "undo_last_land_tap") return CommandKind::undo_last_land_tap;
		if (text == "undo_all_manual_land_taps") return CommandKind::undo_all_manual_land_taps;
		if (text == "undo_last_action") return CommandKind::undo_last_action;
		if (text == "play_land") return CommandKind::play_land;
		if (text == "cast_spell") return CommandKind::cast_spell;
		if (text == "cycle_card") return CommandKind::cycle_card;
		if (text == "cast_flashback") return CommandKind::cast_flashback;
		if (text == "activate_equip") return CommandKind::activate_equip;
		if (text == "activate_ability") return CommandKind::activate_ability;
		if (text == "declare_attackers") return CommandKind::declare_attackers;
		if (text == "declare_blockers") return CommandKind::declare_blockers;
		if (text == "order_blockers") return CommandKind::order_blockers;
		if (text == "choose_trigger_target") return CommandKind::choose_trigger_target;
		if (text == "resolve_scry_choice") return CommandKind::resolve_scry_choice;
		if (text == "resolve_forced_discard") return CommandKind::resolve_forced_discard;
		if (text == "resolve_forced_sacrifice") return CommandKind::resolve_forced_sacrifice;
		if (text == "resolve_land_fetch") return CommandKind::resolve_land_fetch;
		if (text == "discard_card") return CommandKind::discard_card;
		if (text == "pass_priority") return CommandKind::pass_priority;
		if (text == "set_phase_stop") return CommandKind::set_phase_stop;
		if (text == "set_auto_pass_mode") return CommandKind::set_auto_pass_mode;
		throw std::invalid_argument("Unknown command kind '" + std::string(text) + "'.");
	}

	bool apply_command(
		MatchState& state,
		const CardCatalog& catalog,
		const MatchCommand& cmd)
	{
		if (!is_valid_player_id(cmd.player))
		{
			return false;
		}
		if (cmd.mana_color.has_value() && !is_valid_mana_color(*cmd.mana_color))
		{
			return false;
		}
		switch (cmd.kind)
		{
		case CommandKind::mulligan_hand:
			return mulligan_hand(state, cmd.player);
		case CommandKind::keep_hand:
			return keep_hand(state, cmd.player);
		case CommandKind::put_hand_card_on_bottom:
			return put_hand_card_on_bottom(state, cmd.player, cmd.zone_index);
		case CommandKind::tap_land_for_mana:
			return tap_land_for_mana(state, catalog, cmd.player, cmd.permanent_id, cmd.mana_color);
		case CommandKind::undo_last_land_tap:
			return undo_last_land_tap(state, catalog, cmd.player);
		case CommandKind::undo_all_manual_land_taps:
			return undo_all_manual_land_taps_impl(state, catalog, cmd.player);
		case CommandKind::undo_last_action:
			return undo_last_action(state, catalog, cmd.player);
		case CommandKind::play_land:
		{
			const PlayerState& ps = state.players[static_cast<std::size_t>(cmd.player)];
			if (cmd.zone_index >= ps.hand.size())
			{
				return false;
			}
			const CardDef* def = catalog.find(ps.hand[cmd.zone_index]);
			if (def == nullptr)
			{
				return false;
			}
			return play_land(state, catalog, cmd.player, cmd.zone_index, *def);
		}
		case CommandKind::cast_spell:
			return cast_spell(state, catalog, cmd.player, cmd.zone_index, cmd.cast_options);
		case CommandKind::cycle_card:
			return cycle_card(state, catalog, cmd.player, cmd.zone_index);
		case CommandKind::cast_flashback:
			return cast_flashback(state, catalog, cmd.player, cmd.zone_index, cmd.cast_options);
		case CommandKind::activate_equip:
			return activate_equip(
				state, catalog, cmd.player, cmd.permanent_id, cmd.secondary_permanent_id);
		case CommandKind::activate_ability:
			return activate_ability(
				state, catalog, cmd.player, cmd.permanent_id, cmd.ability_index, cmd.target);
		case CommandKind::declare_attackers:
			return declare_attackers(state, catalog, cmd.player, cmd.attacker_ids);
		case CommandKind::declare_blockers:
			return declare_blockers(state, catalog, cmd.player, cmd.blocks);
		case CommandKind::order_blockers:
			if (!cmd.blocks.empty())
			{
				return order_blockers(state, catalog, cmd.player, cmd.blocks);
			}
			return order_blockers(
				state, catalog, cmd.player, cmd.permanent_id, cmd.ordered_blocker_ids);
		case CommandKind::choose_trigger_target:
			return choose_trigger_target(state, catalog, cmd.player, cmd.target);
		case CommandKind::resolve_scry_choice:
			return resolve_scry_choice(state, catalog, cmd.player, cmd.flag);
		case CommandKind::resolve_forced_discard:
			return resolve_forced_discard(state, catalog, cmd.player, cmd.zone_index);
		case CommandKind::resolve_forced_sacrifice:
			return resolve_forced_sacrifice(state, catalog, cmd.player, cmd.permanent_id);
		case CommandKind::resolve_land_fetch:
			if (!cmd.mana_color.has_value())
			{
				return false;
			}
			return resolve_land_fetch(state, catalog, cmd.player, *cmd.mana_color);
		case CommandKind::discard_card:
			return discard_card(state, catalog, cmd.player, cmd.zone_index);
		case CommandKind::pass_priority:
			return pass_priority(state, catalog, cmd.player);
		case CommandKind::set_phase_stop:
			return set_phase_stop_impl(state, cmd.player, cmd.target_phase, cmd.own_turn, cmd.flag);
		case CommandKind::set_auto_pass_mode:
			return set_auto_pass_mode_impl(state, cmd.player, cmd.auto_pass_mode);
		}
		return false;
	}

	ReplayResult replay_commands(
		const MatchState& initial_state,
		const CardCatalog& catalog,
		std::span<const MatchCommand> commands,
		MatchState& out_state,
		bool verify_invariants)
	{
		ReplayResult result;
		out_state = initial_state;
		out_state.record_commands = true;

		if (verify_invariants)
		{
			std::string inv_err;
			if (!check_match_invariants(out_state, catalog, &inv_err))
			{
				result.ok = false;
				result.applied_count = 0;
				result.failed_index = 0;
				result.error = "Initial state invariant violation: " + inv_err;
				return result;
			}
		}

		for (std::size_t i = 0; i < commands.size(); ++i)
		{
			const MatchCommand& cmd = commands[i];
			if (!apply_command(out_state, catalog, cmd))
			{
				result.ok = false;
				result.applied_count = i;
				result.failed_index = i;
				result.error = "Command " + std::to_string(i) + " (" +
					std::string(to_string(cmd.kind)) + ") failed.";
				return result;
			}
			if (verify_invariants)
			{
				std::string inv_err;
				if (!check_match_invariants(out_state, catalog, &inv_err))
				{
					result.ok = false;
					result.applied_count = i + 1;
					result.failed_index = i;
					result.error = "Invariant violation after command " + std::to_string(i) +
						" (" + std::string(to_string(cmd.kind)) + "): " + inv_err;
					return result;
				}
			}
		}

		result.ok = true;
		result.applied_count = commands.size();
		return result;
	}

	bool check_match_invariants(
		const MatchState& state,
		const CardCatalog& catalog,
		std::string* out_error) noexcept
	{
		try
		{
			return check_match_invariants_impl(state, catalog, out_error);
		}
		catch (...)
		{
			set_invariant_error(out_error, "Exception while checking match invariants.");
			return false;
		}
	}
}
