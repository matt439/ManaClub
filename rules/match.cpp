#include "rules/match.h"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <utility>

namespace manaclub::rules
{
	namespace
	{
		constexpr std::size_t opening_hand_size = 7;
		constexpr std::size_t max_hand_size = 7;
		constexpr std::size_t max_action_log_entries = 64;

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
			if (state.action_log.size() >= max_action_log_entries)
			{
				state.action_log.erase(state.action_log.begin());
			}
			state.action_log.push_back(std::move(entry));
		}

		struct TriggerSource
		{
			int controller = 0;
			std::string card_id;
			int instance_id = 0;
			TriggerEvent event = TriggerEvent::when_enters;
		};

		EffectTarget resolve_effect_target(const SpellEffect& effect) noexcept
		{
			if (effect.target != EffectTarget::default_target)
			{
				return effect.target;
			}
			if (effect.kind == EffectKind::deal_damage)
			{
				return EffectTarget::any;
			}
			return EffectTarget::creature;
		}

		bool has_legal_effect_target(
			const MatchState& state,
			const CardCatalog& catalog,
			int controller,
			const SpellEffect& effect) noexcept
		{
			if (!effect_requires_target(effect))
			{
				return true;
			}
			const EffectTarget resolved = resolve_effect_target(effect);
			if (resolved == EffectTarget::any)
			{
				return true;
			}
			if (resolved == EffectTarget::creature || resolved == EffectTarget::friendly_creature)
			{
				for (const Permanent& perm : state.battlefield)
				{
					if (resolved == EffectTarget::friendly_creature && perm.controller != controller)
					{
						continue;
					}
					const CardDef* def = catalog.find(perm.card_id);
					if (def != nullptr && def->type == CardType::creature)
					{
						return true;
					}
				}
				return false;
			}
			return true;
		}

		bool is_priority_phase(const MatchState& state) noexcept
		{
			if (state.phase == Phase::mulligan ||
				state.phase == Phase::untap ||
				state.phase == Phase::draw ||
				state.phase == Phase::cleanup)
			{
				return false;
			}
			if (needs_attacker_declaration(state) || needs_blocker_declaration(state))
			{
				return false;
			}
			return true;
		}

		void enqueue_triggers(
			MatchState& state,
			const CardCatalog& catalog,
			const std::vector<TriggerSource>& sources)
		{
			if (sources.empty() || match_over(state))
			{
				return;
			}

			std::vector<PendingTrigger> collected;
			for (const TriggerSource& src : sources)
			{
				const CardDef* def = catalog.find(src.card_id);
				if (def == nullptr)
				{
					continue;
				}
				for (const TriggerDef& trig : def->triggers)
				{
					if (trig.event == src.event)
					{
						PendingTrigger pending;
						pending.controller = src.controller;
						pending.source_card_id = src.card_id;
						pending.source_permanent_id = src.instance_id;
						pending.event = trig.event;
						pending.effect = trig.effect;
						collected.push_back(std::move(pending));
					}
				}
			}

			if (collected.empty())
			{
				return;
			}

			// Sort in APNAP order: active player's triggers first, non-active
			// player's triggers second, preserving instance_id and trigger
			// declaration order within each player.
			const int active = state.active_player;
			std::stable_sort(collected.begin(), collected.end(),
				[active](const PendingTrigger& a, const PendingTrigger& b) noexcept
				{
					const int group_a = (a.controller == active) ? 0 : 1;
					const int group_b = (b.controller == active) ? 0 : 1;
					if (group_a != group_b)
					{
						return group_a < group_b;
					}
					return a.source_permanent_id < b.source_permanent_id;
				});

			for (PendingTrigger& pending : collected)
			{
				if (state.triggers_queued_this_turn >= max_triggers_per_turn)
				{
					append_log(state, "Trigger cap reached for turn");
					break;
				}
				++state.triggers_queued_this_turn;
				append_log(state,
					player_label(pending.controller) + " trigger queued: " +
					card_label(catalog, pending.source_card_id));
				state.pending_triggers.push_back(std::move(pending));
			}
		}

		void flush_pending_triggers(
			MatchState& state,
			const CardCatalog& catalog,
			bool pushed_any = false)
		{
			while (!match_over(state) && !state.pending_triggers.empty())
			{
				const PendingTrigger& front = state.pending_triggers.front();
				if (!effect_requires_target(front.effect))
				{
					StackItem item;
					item.stack_id = state.next_stack_id++;
					item.card_id = front.source_card_id;
					item.controller = front.controller;
					item.target = {};
					item.kind = StackItemKind::triggered_ability;
					item.trigger_event = front.event;
					item.trigger_effect = front.effect;
					item.source_permanent_id = front.source_permanent_id;
					state.stack.push_back(std::move(item));
					state.pending_triggers.erase(state.pending_triggers.begin());
					pushed_any = true;
					continue;
				}

				const std::vector<Target> legal =
					legal_targets_for_pending_trigger(state, catalog, front);
				if (legal.empty())
				{
					append_log(state,
						"Trigger skipped (no legal targets): " +
						card_label(catalog, front.source_card_id));
					state.pending_triggers.erase(state.pending_triggers.begin());
					continue;
				}

				// Wait for front.controller to choose a target.
				break;
			}

			if (state.pending_triggers.empty() && pushed_any && !match_over(state))
			{
				state.consecutive_passes = 0;
				if (is_priority_phase(state))
				{
					state.priority_player = state.active_player;
				}
			}
		}

		void execute_effect(
			MatchState& state,
			const CardCatalog& catalog,
			int controller,
			const SpellEffect& effect,
			const Target& target,
			int source_permanent_id,
			const std::string& source_label,
			std::vector<TriggerSource>& out_triggers)
		{
			switch (effect.kind)
			{
			case EffectKind::none:
				break;
			case EffectKind::deal_damage:
				if (target.kind == TargetKind::player &&
					(target.id == 0 || target.id == 1))
				{
					state.players[static_cast<std::size_t>(target.id)].life -= effect.amount;
					append_log(state,
						source_label + " deals " + std::to_string(effect.amount) +
						" to " + player_label(target.id));
				}
				else if (target.kind == TargetKind::permanent)
				{
					if (Permanent* perm = find_permanent(state, target.id))
					{
						perm->damage += effect.amount;
						append_log(state,
							source_label + " deals " + std::to_string(effect.amount) +
							" to " + card_label(catalog, perm->card_id));
					}
				}
				break;
			case EffectKind::destroy_creature:
				if (target.kind == TargetKind::permanent)
				{
					auto it = std::find_if(
						state.battlefield.begin(),
						state.battlefield.end(),
						[&target](const Permanent& perm)
						{
							return perm.instance_id == target.id;
						});
					if (it != state.battlefield.end())
					{
						TriggerSource died;
						died.controller = it->controller;
						died.card_id = it->card_id;
						died.instance_id = it->instance_id;
						died.event = TriggerEvent::when_dies;
						append_log(state, card_label(catalog, it->card_id) + " dies");
						if (!it->is_token)
						{
							state.players[static_cast<std::size_t>(it->controller)].graveyard.push_back(
								std::move(it->card_id));
						}
						state.battlefield.erase(it);
						out_triggers.push_back(std::move(died));
					}
				}
				break;
			case EffectKind::tap_creature:
				if (target.kind == TargetKind::permanent)
				{
					if (Permanent* perm = find_permanent(state, target.id))
					{
						perm->tapped = true;
					}
				}
				break;
			case EffectKind::buff_until_eot:
				if (target.kind == TargetKind::permanent)
				{
					if (Permanent* perm = find_permanent(state, target.id))
					{
						perm->temp_power += effect.power_delta;
						perm->temp_toughness += effect.toughness_delta;
					}
				}
				break;
			case EffectKind::draw_cards:
				for (int i = 0; i < effect.amount; ++i)
				{
					if (!draw_card(state, controller))
					{
						break;
					}
				}
				break;
			case EffectKind::gain_life:
				state.players[static_cast<std::size_t>(controller)].life += effect.amount;
				break;
			case EffectKind::add_plus_counters:
			{
				Permanent* perm = nullptr;
				if (effect.target == EffectTarget::self)
				{
					perm = find_permanent(state, source_permanent_id);
				}
				else if (target.kind == TargetKind::permanent)
				{
					perm = find_permanent(state, target.id);
				}
				if (perm != nullptr)
				{
					perm->plus_one_counters += effect.amount;
					append_log(state,
						source_label + ": +" + std::to_string(effect.amount) +
						"/+" + std::to_string(effect.amount) + " counter on " +
						card_label(catalog, perm->card_id));
				}
				break;
			}
			case EffectKind::create_tokens:
			{
				const CardDef* token_def = catalog.find(effect.token_card_id);
				if (token_def == nullptr || !token_def->is_token ||
					token_def->type != CardType::creature || effect.amount < 1)
				{
					break;
				}
				if (!has_slot_for_token(state, catalog, controller, effect.token_card_id))
				{
					append_log(state, source_label + ": no open slot for tokens");
					break;
				}
				for (int i = 0; i < effect.amount; ++i)
				{
					Permanent token;
					token.instance_id = state.next_instance_id++;
					token.card_id = token_def->id;
					token.controller = controller;
					token.tapped = false;
					token.summoning_sick = true;
					token.is_token = true;
					const int entered_id = token.instance_id;
					state.battlefield.push_back(std::move(token));
					out_triggers.push_back(TriggerSource{
						controller,
						token_def->id,
						entered_id,
						TriggerEvent::when_enters });
				}
				append_log(state,
					source_label + " creates " + std::to_string(effect.amount) + " " +
					token_def->name + (effect.amount == 1 ? " token" : " tokens"));
				break;
			}
			}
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

		void clear_mana_pools(MatchState& state) noexcept
		{
			for (PlayerState& player : state.players)
			{
				player.mana_pool.clear();
				player.manual_tapped_lands.clear();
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
			if (needs_trigger_target(state))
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

		void resolve_combat_damage_step(
			MatchState& state,
			const CardCatalog& catalog,
			bool first_strike_step)
		{
			struct DamageEntry
			{
				int instance_id = 0;
				int damage = 0;
				bool deathtouch = false;
			};

			std::vector<DamageEntry> perm_damage;
			std::array<int, 2> player_damage{};

			auto add_perm_damage = [&perm_damage](int id, int amount, bool deathtouch)
			{
				if (amount <= 0)
				{
					return;
				}
				for (DamageEntry& entry : perm_damage)
				{
					if (entry.instance_id == id)
					{
						entry.damage += amount;
						if (deathtouch)
						{
							entry.deathtouch = true;
						}
						return;
					}
				}
				perm_damage.push_back(DamageEntry{ id, amount, deathtouch });
			};

			const int defender = 1 - state.active_player;

			auto participates_in_step = [&state, first_strike_step](
				const Permanent& perm,
				const CardDef& def) noexcept
			{
				if (first_strike_step)
				{
					return def.keywords.has(Keyword::first_strike);
				}
				return !contains_id(state.combat.dealt_first_strike, perm.instance_id);
			};

			std::vector<int> dealt_now;

			// Attackers deal damage.
			for (const int attacker_id : state.combat.attackers)
			{
				const Permanent* atk = find_permanent(state, attacker_id);
				if (atk == nullptr)
				{
					continue;
				}
				const CardDef* atk_def = catalog.find(atk->card_id);
				if (atk_def == nullptr || atk_def->type != CardType::creature)
				{
					continue;
				}
				if (!participates_in_step(*atk, *atk_def))
				{
					continue;
				}

				const int power = effective_power(*atk, *atk_def);
				if (first_strike_step)
				{
					dealt_now.push_back(attacker_id);
				}
				if (power <= 0)
				{
					continue;
				}

				const bool was_blocked = contains_id(state.combat.blocked_attackers, attacker_id);
				if (!was_blocked)
				{
					player_damage[static_cast<std::size_t>(defender)] += power;
					continue;
				}

				// Gather surviving blockers assigned to this attacker in declaration order.
				std::vector<const Permanent*> surviving_blockers;
				for (const BlockAssignment& block : state.combat.blocks)
				{
					if (block.attacker_id != attacker_id)
					{
						continue;
					}
					const Permanent* blk = find_permanent(state, block.blocker_id);
					if (blk == nullptr)
					{
						continue;
					}
					const CardDef* blk_def = catalog.find(blk->card_id);
					if (blk_def == nullptr || blk_def->type != CardType::creature)
					{
						continue;
					}
					surviving_blockers.push_back(blk);
				}

				// Blocked attacker whose blockers all left combat deals 0 damage to defender.
				if (surviving_blockers.empty())
				{
					continue;
				}

				const bool has_deathtouch = atk_def->keywords.has(Keyword::deathtouch);
				int remaining = power;
				for (std::size_t i = 0; i < surviving_blockers.size() && remaining > 0; ++i)
				{
					const Permanent* blk = surviving_blockers[i];
					const CardDef* blk_def = catalog.find(blk->card_id);
					if (blk_def == nullptr)
					{
						continue;
					}

					const bool is_last = (i + 1 == surviving_blockers.size());
					int lethal_needed = 0;
					if (has_deathtouch)
					{
						lethal_needed = 1;
					}
					else
					{
						lethal_needed = std::max(0, effective_toughness(*blk, *blk_def) - blk->damage);
					}

					const int assign = is_last ? remaining : std::min(remaining, lethal_needed);
					if (assign > 0)
					{
						add_perm_damage(blk->instance_id, assign, has_deathtouch);
						remaining -= assign;
					}
				}
			}

			// Blockers deal damage.
			for (const BlockAssignment& block : state.combat.blocks)
			{
				const Permanent* blk = find_permanent(state, block.blocker_id);
				const Permanent* atk = find_permanent(state, block.attacker_id);
				if (blk == nullptr || atk == nullptr)
				{
					continue;
				}
				const CardDef* blk_def = catalog.find(blk->card_id);
				if (blk_def == nullptr || blk_def->type != CardType::creature)
				{
					continue;
				}
				if (!participates_in_step(*blk, *blk_def))
				{
					continue;
				}

				const int power = effective_power(*blk, *blk_def);
				if (first_strike_step)
				{
					dealt_now.push_back(blk->instance_id);
				}
				if (power > 0)
				{
					add_perm_damage(
						atk->instance_id,
						power,
						blk_def->keywords.has(Keyword::deathtouch));
				}
			}

			if (first_strike_step)
			{
				for (const int id : dealt_now)
				{
					if (!contains_id(state.combat.dealt_first_strike, id))
					{
						state.combat.dealt_first_strike.push_back(id);
					}
				}
			}

			for (const DamageEntry& entry : perm_damage)
			{
				Permanent* perm = find_permanent(state, entry.instance_id);
				if (perm != nullptr)
				{
					perm->damage += entry.damage;
					if (entry.deathtouch)
					{
						perm->dealt_deathtouch_damage = true;
					}
				}
			}

			for (std::size_t p = 0; p < 2; ++p)
			{
				if (player_damage[p] > 0)
				{
					state.players[p].life -= player_damage[p];
					append_log(state,
						player_label(static_cast<int>(p)) + " takes " +
						std::to_string(player_damage[p]) + " combat damage");
				}
			}

			check_state_based_actions(state, catalog);
		}

		bool any_combat_creature_has_first_strike(
			const MatchState& state,
			const CardCatalog& catalog) noexcept
		{
			for (const int id : state.combat.attackers)
			{
				const Permanent* perm = find_permanent(state, id);
				if (perm == nullptr)
				{
					continue;
				}
				const CardDef* def = catalog.find(perm->card_id);
				if (def != nullptr && def->keywords.has(Keyword::first_strike))
				{
					return true;
				}
			}
			for (const BlockAssignment& block : state.combat.blocks)
			{
				const Permanent* perm = find_permanent(state, block.blocker_id);
				if (perm == nullptr)
				{
					continue;
				}
				const CardDef* def = catalog.find(perm->card_id);
				if (def != nullptr && def->keywords.has(Keyword::first_strike))
				{
					return true;
				}
			}
			return false;
		}

		bool active_player_has_attacker(
			const MatchState& state,
			const CardCatalog& catalog) noexcept
		{
			for (const Permanent& perm : state.battlefield)
			{
				if (can_attack(state, perm, catalog))
				{
					return true;
				}
			}
			return false;
		}

		bool defender_has_legal_blocker(
			const MatchState& state,
			const CardCatalog& catalog) noexcept
		{
			for (const int attacker_id : state.combat.attackers)
			{
				const Permanent* atk = find_permanent(state, attacker_id);
				if (atk == nullptr)
				{
					continue;
				}
				for (const Permanent& perm : state.battlefield)
				{
					if (can_block(state, perm, *atk, catalog))
					{
						return true;
					}
				}
			}
			return false;
		}

		void resolve_top_stack_item(MatchState& state, const CardCatalog& catalog)
		{
			if (state.stack.empty())
			{
				return;
			}

			const StackItem item = std::move(state.stack.back());
			state.stack.pop_back();

			if (item.kind == StackItemKind::triggered_ability)
			{
				const std::string label = card_label(catalog, item.card_id) + " trigger";
				const bool needs_target = effect_requires_target(item.trigger_effect);
				const bool target_ok = !needs_target ||
					is_valid_effect_target(
						state, catalog, item.controller, item.trigger_effect, item.target);

				std::vector<TriggerSource> triggers;
				if (target_ok)
				{
					append_log(state, player_label(item.controller) + " resolves " + label);
					execute_effect(
						state,
						catalog,
						item.controller,
						item.trigger_effect,
						item.target,
						item.source_permanent_id,
						label,
						triggers);
				}
				else
				{
					append_log(state, label + " fizzles");
				}

				// Do NOT move triggered abilities to any graveyard.
				enqueue_triggers(state, catalog, triggers);
				check_state_based_actions(state, catalog);
				flush_pending_triggers(state, catalog);
				return;
			}

			const CardDef* def = catalog.find(item.card_id);
			if (def == nullptr)
			{
				state.players[static_cast<std::size_t>(item.controller)].graveyard.push_back(item.card_id);
				return;
			}

			if (def->type == CardType::creature)
			{
				if (!has_slot_for_creature(state, catalog, item.controller))
				{
					append_log(state, def->name + " fizzles (board full)");
					state.players[static_cast<std::size_t>(item.controller)].graveyard.push_back(
						item.card_id);
					return;
				}
				Permanent perm;
				perm.instance_id = state.next_instance_id++;
				perm.card_id = item.card_id;
				perm.controller = item.controller;
				perm.tapped = false;
				perm.summoning_sick = true;

				const int entered_id = perm.instance_id;
				const std::string entered_card_id = perm.card_id;
				const int entered_controller = perm.controller;
				state.battlefield.push_back(std::move(perm));

				std::vector<TriggerSource> entered;
				entered.push_back(TriggerSource{
					entered_controller,
					entered_card_id,
					entered_id,
					TriggerEvent::when_enters });
				enqueue_triggers(state, catalog, entered);
				check_state_based_actions(state, catalog);
				flush_pending_triggers(state, catalog);
				return;
			}

			// Sorcery / Instant resolution
			const bool needs_target = effect_requires_target(def->effect);
			const bool target_ok = !needs_target ||
				is_valid_effect_target(state, catalog, item.controller, def->effect, item.target);

			std::vector<TriggerSource> triggers;
			if (target_ok)
			{
				execute_effect(
					state,
					catalog,
					item.controller,
					def->effect,
					item.target,
					0,
					def->name,
					triggers);
			}
			else
			{
				append_log(state, def->name + " fizzles");
			}

			state.players[static_cast<std::size_t>(item.controller)].graveyard.push_back(item.card_id);
			enqueue_triggers(state, catalog, triggers);
			check_state_based_actions(state, catalog);
			flush_pending_triggers(state, catalog);
		}

		void finish_cleanup_and_start_next_turn(MatchState& state, const CardCatalog& catalog)
		{
			for (Permanent& perm : state.battlefield)
			{
				perm.damage = 0;
				perm.temp_power = 0;
				perm.temp_toughness = 0;
				perm.dealt_deathtouch_damage = false;
			}
			clear_combat(state);
			clear_mana_pools(state);

			// Check SBAs in case losing a toughness buff kills a creature? Usually damage clears
			// simultaneously with EOT buffs, so damage is already 0, but keep consistent for
			// negative temp buffs if any existed.
			check_state_based_actions(state, catalog);
			if (match_over(state))
			{
				return;
			}

			state.active_player = 1 - state.active_player;
			++state.turn_number;
			state.triggers_queued_this_turn = 0;
			append_log(state,
				"Turn " + std::to_string(state.turn_number) + ": " +
				player_label(state.active_player));
			state.phase = Phase::untap;
			untap_step(state, state.active_player);

			state.phase = Phase::draw;
			draw_card(state, state.active_player);
			if (match_over(state))
			{
				return;
			}

			state.phase = Phase::main_1;
			state.priority_player = state.active_player;
			state.consecutive_passes = 0;
		}
	}

	std::string_view to_string(Phase phase) noexcept
	{
		switch (phase)
		{
		case Phase::mulligan: return "mulligan";
		case Phase::untap: return "untap";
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

	MatchState create_match(
		const std::vector<std::string>& deck_0,
		const std::vector<std::string>& deck_1,
		std::uint64_t seed,
		int max_creature_slots)
	{
		MatchState match = create_match_with_mulligan(deck_0, deck_1, seed, 0, max_creature_slots);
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
		int max_creature_slots)
	{
		validate_player_index(starting_player);
		if (max_creature_slots < 1)
		{
			throw std::invalid_argument("max_creature_slots must be >= 1.");
		}

		MatchState match;
		match.max_creature_slots = max_creature_slots;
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

	bool match_over(const MatchState& state) noexcept
	{
		return state.winner.has_value() || state.is_draw;
	}

	const Permanent* find_permanent(const MatchState& state, int instance_id) noexcept
	{
		for (const Permanent& perm : state.battlefield)
		{
			if (perm.instance_id == instance_id)
			{
				return &perm;
			}
		}
		return nullptr;
	}

	Permanent* find_permanent(MatchState& state, int instance_id) noexcept
	{
		for (Permanent& perm : state.battlefield)
		{
			if (perm.instance_id == instance_id)
			{
				return &perm;
			}
		}
		return nullptr;
	}

	int effective_power(const Permanent& perm, const CardDef& def) noexcept
	{
		return std::max(0, def.power + perm.plus_one_counters + perm.temp_power);
	}

	int effective_toughness(const Permanent& perm, const CardDef& def) noexcept
	{
		return def.toughness + perm.plus_one_counters + perm.temp_toughness;
	}

	int occupied_creature_slots(
		const MatchState& state,
		const CardCatalog& catalog,
		int player) noexcept
	{
		if (player < 0 || player > 1)
		{
			return 0;
		}
		int slots = 0;
		std::vector<std::string_view> seen_tokens;
		for (const Permanent& perm : state.battlefield)
		{
			if (perm.controller != player)
			{
				continue;
			}
			const CardDef* def = catalog.find(perm.card_id);
			if (def == nullptr || def->type != CardType::creature)
			{
				continue;
			}
			if (!perm.is_token)
			{
				++slots;
				continue;
			}
			if (std::find(seen_tokens.begin(), seen_tokens.end(), perm.card_id) == seen_tokens.end())
			{
				seen_tokens.push_back(perm.card_id);
				++slots;
			}
		}
		return slots;
	}

	bool has_token_stack(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		std::string_view token_card_id) noexcept
	{
		if (player < 0 || player > 1 || token_card_id.empty())
		{
			return false;
		}
		for (const Permanent& perm : state.battlefield)
		{
			if (perm.controller == player && perm.is_token && perm.card_id == token_card_id)
			{
				const CardDef* def = catalog.find(perm.card_id);
				if (def != nullptr && def->type == CardType::creature)
				{
					return true;
				}
			}
		}
		return false;
	}

	bool has_slot_for_creature(
		const MatchState& state,
		const CardCatalog& catalog,
		int player) noexcept
	{
		if (player < 0 || player > 1)
		{
			return false;
		}
		return occupied_creature_slots(state, catalog, player) < state.max_creature_slots;
	}

	bool has_slot_for_token(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		std::string_view token_card_id) noexcept
	{
		if (player < 0 || player > 1)
		{
			return false;
		}
		return has_token_stack(state, catalog, player, token_card_id) ||
			occupied_creature_slots(state, catalog, player) < state.max_creature_slots;
	}

	bool needs_attacker_declaration(const MatchState& state) noexcept
	{
		return !match_over(state) &&
			state.phase == Phase::combat_attackers &&
			!state.combat.attackers_declared;
	}

	bool needs_blocker_declaration(const MatchState& state) noexcept
	{
		return !match_over(state) &&
			state.phase == Phase::combat_blockers &&
			!state.combat.blockers_declared;
	}

	bool needs_cleanup_discard(const MatchState& state) noexcept
	{
		return !match_over(state) &&
			state.phase == Phase::cleanup &&
			state.players[static_cast<std::size_t>(state.active_player)].hand.size() > max_hand_size;
	}

	bool needs_trigger_target(const MatchState& state) noexcept
	{
		return !match_over(state) && !state.pending_triggers.empty();
	}

	bool can_attack(
		const MatchState& state,
		const Permanent& perm,
		const CardCatalog& catalog) noexcept
	{
		if (perm.controller != state.active_player || perm.tapped)
		{
			return false;
		}
		const CardDef* def = catalog.find(perm.card_id);
		if (def == nullptr || def->type != CardType::creature)
		{
			return false;
		}
		if (perm.summoning_sick && !def->keywords.has(Keyword::haste))
		{
			return false;
		}
		return true;
	}

	bool can_block(
		const MatchState& state,
		const Permanent& blocker,
		const Permanent& attacker,
		const CardCatalog& catalog) noexcept
	{
		if (blocker.controller != (1 - state.active_player) || blocker.tapped)
		{
			return false;
		}
		if (!contains_id(state.combat.attackers, attacker.instance_id))
		{
			return false;
		}
		const CardDef* blocker_def = catalog.find(blocker.card_id);
		const CardDef* attacker_def = catalog.find(attacker.card_id);
		if (blocker_def == nullptr || attacker_def == nullptr ||
			blocker_def->type != CardType::creature ||
			attacker_def->type != CardType::creature)
		{
			return false;
		}
		if (attacker_def->keywords.has(Keyword::flying) &&
			!blocker_def->keywords.has(Keyword::flying))
		{
			return false;
		}
		return true;
	}

	bool effect_requires_target(EffectKind kind) noexcept
	{
		switch (kind)
		{
		case EffectKind::deal_damage:
		case EffectKind::destroy_creature:
		case EffectKind::tap_creature:
		case EffectKind::buff_until_eot:
		case EffectKind::add_plus_counters:
			return true;
		case EffectKind::none:
		case EffectKind::draw_cards:
		case EffectKind::gain_life:
		case EffectKind::create_tokens:
			return false;
		}
		return false;
	}

	bool effect_requires_target(const SpellEffect& effect) noexcept
	{
		if (effect.target == EffectTarget::self)
		{
			return false;
		}
		return effect_requires_target(effect.kind);
	}

	bool is_valid_effect_target(
		const MatchState& state,
		const CardCatalog& catalog,
		int controller,
		const SpellEffect& effect,
		const Target& target) noexcept
	{
		if (!effect_requires_target(effect))
		{
			return target.kind == TargetKind::none;
		}

		const EffectTarget resolved = resolve_effect_target(effect);
		switch (resolved)
		{
		case EffectTarget::any:
			if (target.kind == TargetKind::player)
			{
				return target.id == 0 || target.id == 1;
			}
			if (target.kind == TargetKind::permanent)
			{
				const Permanent* perm = find_permanent(state, target.id);
				if (perm == nullptr)
				{
					return false;
				}
				const CardDef* perm_def = catalog.find(perm->card_id);
				return perm_def != nullptr && perm_def->type == CardType::creature;
			}
			return false;
		case EffectTarget::creature:
			if (target.kind != TargetKind::permanent)
			{
				return false;
			}
			{
				const Permanent* perm = find_permanent(state, target.id);
				if (perm == nullptr)
				{
					return false;
				}
				const CardDef* perm_def = catalog.find(perm->card_id);
				return perm_def != nullptr && perm_def->type == CardType::creature;
			}
		case EffectTarget::friendly_creature:
			if (target.kind != TargetKind::permanent)
			{
				return false;
			}
			{
				const Permanent* perm = find_permanent(state, target.id);
				if (perm == nullptr || perm->controller != controller)
				{
					return false;
				}
				const CardDef* perm_def = catalog.find(perm->card_id);
				return perm_def != nullptr && perm_def->type == CardType::creature;
			}
		case EffectTarget::self:
		case EffectTarget::default_target:
			return false;
		}
		return false;
	}

	std::vector<Target> legal_targets_for_effect(
		const MatchState& state,
		const CardCatalog& catalog,
		int controller,
		const SpellEffect& effect)
	{
		std::vector<Target> targets;
		if (!effect_requires_target(effect))
		{
			return targets;
		}

		const EffectTarget resolved = resolve_effect_target(effect);
		if (resolved == EffectTarget::any)
		{
			targets.push_back(Target{ TargetKind::player, 0 });
			targets.push_back(Target{ TargetKind::player, 1 });
		}
		for (const Permanent& perm : state.battlefield)
		{
			if (resolved == EffectTarget::friendly_creature && perm.controller != controller)
			{
				continue;
			}
			const CardDef* def = catalog.find(perm.card_id);
			if (def != nullptr && def->type == CardType::creature)
			{
				targets.push_back(Target{ TargetKind::permanent, perm.instance_id });
			}
		}
		return targets;
	}

	bool is_valid_target(
		const MatchState& state,
		const CardCatalog& catalog,
		const CardDef& card,
		const Target& target) noexcept
	{
		return is_valid_target(state, catalog, state.priority_player, card, target);
	}

	bool is_valid_target(
		const MatchState& state,
		const CardCatalog& catalog,
		int controller,
		const CardDef& card,
		const Target& target) noexcept
	{
		return is_valid_effect_target(state, catalog, controller, card.effect, target);
	}

	std::vector<Target> legal_targets_for_card(
		const MatchState& state,
		const CardCatalog& catalog,
		const CardDef& card)
	{
		return legal_targets_for_card(state, catalog, state.priority_player, card);
	}

	std::vector<Target> legal_targets_for_card(
		const MatchState& state,
		const CardCatalog& catalog,
		int controller,
		const CardDef& card)
	{
		return legal_targets_for_effect(state, catalog, controller, card.effect);
	}

	std::vector<Target> legal_targets_for_pending_trigger(
		const MatchState& state,
		const CardCatalog& catalog,
		const PendingTrigger& trigger)
	{
		return legal_targets_for_effect(state, catalog, trigger.controller, trigger.effect);
	}

	bool choose_trigger_target(
		MatchState& state,
		const CardCatalog& catalog,
		int player,
		Target target)
	{
		validate_player_index(player);
		if (!needs_trigger_target(state))
		{
			return false;
		}
		const PendingTrigger front = state.pending_triggers.front();
		if (front.controller != player)
		{
			return false;
		}
		if (!is_valid_effect_target(state, catalog, front.controller, front.effect, target))
		{
			return false;
		}

		StackItem item;
		item.stack_id = state.next_stack_id++;
		item.card_id = front.source_card_id;
		item.controller = front.controller;
		item.target = target;
		item.kind = StackItemKind::triggered_ability;
		item.trigger_event = front.event;
		item.trigger_effect = front.effect;
		item.source_permanent_id = front.source_permanent_id;
		state.stack.push_back(std::move(item));
		state.pending_triggers.erase(state.pending_triggers.begin());

		flush_pending_triggers(state, catalog, true);
		return true;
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

		for (std::string& card_id : current.hand)
		{
			current.library.push_back(std::move(card_id));
		}
		current.hand.clear();
		shuffle_deck(current.library, state.rng_state);
		++current.mulligans_taken;

		for (std::size_t i = 0; i < opening_hand_size; ++i)
		{
			if (!draw_card(state, player))
			{
				break;
			}
		}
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
		current.mulligan_kept = true;
		current.bottom_cards_needed = std::min(
			current.mulligans_taken,
			static_cast<int>(current.hand.size()));
		try_finish_mulligan(state);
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

		// Library top is back(), so bottom is begin().
		current.library.insert(current.library.begin(), std::move(current.hand[hand_index]));
		current.hand.erase(current.hand.begin() + static_cast<std::ptrdiff_t>(hand_index));
		--current.bottom_cards_needed;
		try_finish_mulligan(state);
		return true;
	}

	bool draw_card(MatchState& state, int player)
	{
		validate_player_index(player);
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
			}
		}
		state.players[static_cast<std::size_t>(player)].lands_played_this_turn = 0;
	}

	bool tap_land_for_mana(
		MatchState& state,
		const CardCatalog& catalog,
		int player,
		int permanent_id)
	{
		validate_player_index(player);
		if (match_over(state) || state.phase == Phase::mulligan || state.phase == Phase::cleanup)
		{
			return false;
		}
		Permanent* perm = find_permanent(state, permanent_id);
		if (perm == nullptr || perm->controller != player || perm->tapped)
		{
			return false;
		}
		const CardDef* def = catalog.find(perm->card_id);
		if (def == nullptr || def->type != CardType::land || !def->produces.has_value())
		{
			return false;
		}

		perm->tapped = true;
		PlayerState& current = state.players[static_cast<std::size_t>(player)];
		current.mana_pool.add(*def->produces, 1);
		current.manual_tapped_lands.push_back(permanent_id);
		return true;
	}

	bool undo_last_land_tap(
		MatchState& state,
		const CardCatalog& catalog,
		int player)
	{
		validate_player_index(player);
		PlayerState& current = state.players[static_cast<std::size_t>(player)];
		if (current.manual_tapped_lands.empty())
		{
			return false;
		}
		const int land_id = current.manual_tapped_lands.back();
		Permanent* perm = find_permanent(state, land_id);
		if (perm == nullptr || perm->controller != player || !perm->tapped)
		{
			current.manual_tapped_lands.pop_back();
			return false;
		}
		const CardDef* def = catalog.find(perm->card_id);
		if (def == nullptr || def->type != CardType::land || !def->produces.has_value())
		{
			current.manual_tapped_lands.pop_back();
			return false;
		}
		const std::size_t idx = color_index(*def->produces);
		if (current.mana_pool.colored[idx] <= 0)
		{
			return false;
		}

		--current.mana_pool.colored[idx];
		perm->tapped = false;
		current.manual_tapped_lands.pop_back();
		return true;
	}

	void undo_all_manual_land_taps(
		MatchState& state,
		const CardCatalog& catalog,
		int player)
	{
		validate_player_index(player);
		while (undo_last_land_tap(state, catalog, player))
		{
		}
	}

	std::optional<std::vector<int>> plan_auto_tap(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		const ManaCost& cost)
	{
		validate_player_index(player);
		if (cost.generic < 0)
		{
			return std::nullopt;
		}

		const PlayerState& current = state.players[static_cast<std::size_t>(player)];
		ManaPool sim_pool = current.mana_pool;
		if (sim_pool.can_pay(cost))
		{
			return std::vector<int>{};
		}

		struct LandOption
		{
			int instance_id = 0;
			ManaColor color = ManaColor::white;
			bool used = false;
		};

		std::vector<LandOption> lands;
		std::array<int, mana_color_count> available_color_counts{};
		for (const Permanent& perm : state.battlefield)
		{
			if (perm.controller != player || perm.tapped)
			{
				continue;
			}
			const CardDef* def = catalog.find(perm.card_id);
			if (def != nullptr && def->type == CardType::land && def->produces.has_value())
			{
				lands.push_back(LandOption{ perm.instance_id, *def->produces, false });
				++available_color_counts[color_index(*def->produces)];
			}
		}

		std::vector<int> chosen;
		// 1. Pay colored deficits deterministically in instance_id order.
		for (std::size_t c = 0; c < mana_color_count; ++c)
		{
			const int required = cost.colored[c];
			if (required < 0)
			{
				return std::nullopt;
			}
			int deficit = required - sim_pool.colored[c];
			if (deficit <= 0)
			{
				continue;
			}
			for (LandOption& land : lands)
			{
				if (deficit <= 0)
				{
					break;
				}
				if (!land.used && color_index(land.color) == c)
				{
					land.used = true;
					chosen.push_back(land.instance_id);
					++sim_pool.colored[c];
					--available_color_counts[c];
					--deficit;
				}
			}
			if (deficit > 0)
			{
				return std::nullopt;
			}
		}

		// 2. Compute remaining generic deficit after using spare mana already in pool.
		int spare_in_pool = sim_pool.colorless;
		for (std::size_t c = 0; c < mana_color_count; ++c)
		{
			spare_in_pool += (sim_pool.colored[c] - cost.colored[c]);
		}
		int generic_deficit = cost.generic - spare_in_pool;
		if (generic_deficit <= 0)
		{
			return chosen;
		}

		// Estimate color demand from cards currently in hand so we keep needed colors untapped.
		std::array<int, mana_color_count> hand_demand{};
		for (const std::string& card_id : current.hand)
		{
			const CardDef* def = catalog.find(card_id);
			if (def == nullptr || def->type == CardType::land)
			{
				continue;
			}
			for (std::size_t c = 0; c < mana_color_count; ++c)
			{
				hand_demand[c] += def->cost.colored[c];
			}
		}

		while (generic_deficit > 0)
		{
			int best_index = -1;
			int best_surplus = -1000000;
			int best_avail = -1;
			for (std::size_t i = 0; i < lands.size(); ++i)
			{
				if (lands[i].used)
				{
					continue;
				}
				const std::size_t c = color_index(lands[i].color);
				const int surplus = available_color_counts[c] - hand_demand[c];
				const int avail = available_color_counts[c];
				if (best_index < 0 ||
					surplus > best_surplus ||
					(surplus == best_surplus && avail > best_avail) ||
					(surplus == best_surplus && avail == best_avail &&
						lands[i].instance_id < lands[static_cast<std::size_t>(best_index)].instance_id))
				{
					best_index = static_cast<int>(i);
					best_surplus = surplus;
					best_avail = avail;
				}
			}
			if (best_index < 0)
			{
				return std::nullopt;
			}
			LandOption& pick = lands[static_cast<std::size_t>(best_index)];
			pick.used = true;
			chosen.push_back(pick.instance_id);
			--available_color_counts[color_index(pick.color)];
			--generic_deficit;
		}

		return chosen;
	}

	bool can_play_land(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		std::size_t hand_index) noexcept
	{
		if (player < 0 || player > 1)
		{
			return false;
		}
		if (!is_in_priority_window(state))
		{
			return false;
		}
		if (state.active_player != player || state.priority_player != player || !state.stack.empty())
		{
			return false;
		}
		if (state.phase != Phase::main_1 && state.phase != Phase::main_2)
		{
			return false;
		}
		const PlayerState& current = state.players[static_cast<std::size_t>(player)];
		if (current.lands_played_this_turn >= 1 || hand_index >= current.hand.size())
		{
			return false;
		}
		const CardDef* def = catalog.find(current.hand[hand_index]);
		return def != nullptr && def->type == CardType::land;
	}

	bool play_land(
		MatchState& state,
		int player,
		std::size_t hand_index,
		const CardDef& def)
	{
		validate_player_index(player);
		if (!is_in_priority_window(state))
		{
			return false;
		}
		if (state.active_player != player || state.priority_player != player || !state.stack.empty())
		{
			return false;
		}
		if (state.phase != Phase::main_1 && state.phase != Phase::main_2)
		{
			return false;
		}
		if (def.type != CardType::land)
		{
			return false;
		}

		PlayerState& current = state.players[static_cast<std::size_t>(player)];
		if (current.lands_played_this_turn >= 1)
		{
			return false;
		}
		if (hand_index >= current.hand.size())
		{
			return false;
		}
		if (current.hand[hand_index] != def.id)
		{
			return false;
		}

		Permanent land;
		land.instance_id = state.next_instance_id++;
		land.card_id = current.hand[hand_index];
		land.controller = player;
		land.tapped = false;
		land.summoning_sick = false;
		state.battlefield.push_back(std::move(land));

		current.hand.erase(current.hand.begin() + static_cast<std::ptrdiff_t>(hand_index));
		++current.lands_played_this_turn;
		state.consecutive_passes = 0;
		append_log(state, player_label(player) + " plays " + def.name);
		return true;
	}

	bool can_cast_card(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		std::size_t hand_index) noexcept
	{
		if (player < 0 || player > 1)
		{
			return false;
		}
		if (!is_in_priority_window(state) || state.priority_player != player)
		{
			return false;
		}
		const PlayerState& current = state.players[static_cast<std::size_t>(player)];
		if (hand_index >= current.hand.size())
		{
			return false;
		}
		const CardDef* def = catalog.find(current.hand[hand_index]);
		if (def == nullptr || def->type == CardType::land)
		{
			return false;
		}

		if (def->type == CardType::creature || def->type == CardType::sorcery)
		{
			if (state.active_player != player ||
				!state.stack.empty() ||
				(state.phase != Phase::main_1 && state.phase != Phase::main_2))
			{
				return false;
			}
		}

		if (def->type == CardType::creature && !has_slot_for_creature(state, catalog, player))
		{
			return false;
		}
		if (def->type != CardType::creature &&
			def->effect.kind == EffectKind::create_tokens &&
			!has_slot_for_token(state, catalog, player, def->effect.token_card_id))
		{
			return false;
		}

		if (!plan_auto_tap(state, catalog, player, def->cost).has_value())
		{
			return false;
		}

		return has_legal_effect_target(state, catalog, player, def->effect);
	}

	bool cast_spell(
		MatchState& state,
		const CardCatalog& catalog,
		int player,
		std::size_t hand_index,
		Target target)
	{
		validate_player_index(player);
		if (!can_cast_card(state, catalog, player, hand_index))
		{
			return false;
		}

		PlayerState& current = state.players[static_cast<std::size_t>(player)];
		const CardDef* def = catalog.find(current.hand[hand_index]);
		if (def == nullptr)
		{
			return false;
		}
		if (!is_valid_target(state, catalog, player, *def, target))
		{
			return false;
		}

		const auto tap_plan = plan_auto_tap(state, catalog, player, def->cost);
		if (!tap_plan.has_value())
		{
			return false;
		}

		for (const int land_id : *tap_plan)
		{
			Permanent* land = find_permanent(state, land_id);
			if (land != nullptr && !land->tapped)
			{
				const CardDef* land_def = catalog.find(land->card_id);
				if (land_def != nullptr && land_def->produces.has_value())
				{
					land->tapped = true;
					current.mana_pool.add(*land_def->produces, 1);
				}
			}
		}

		if (!current.mana_pool.pay(def->cost))
		{
			return false;
		}
		current.manual_tapped_lands.clear();

		StackItem item;
		item.stack_id = state.next_stack_id++;
		item.card_id = std::move(current.hand[hand_index]);
		item.controller = player;
		item.target = target;
		current.hand.erase(current.hand.begin() + static_cast<std::ptrdiff_t>(hand_index));

		state.stack.push_back(std::move(item));
		state.consecutive_passes = 0;
		state.priority_player = player;
		append_log(state, player_label(player) + " casts " + def->name);
		return true;
	}

	bool declare_attackers(
		MatchState& state,
		const CardCatalog& catalog,
		int player,
		std::span<const int> attacker_ids)
	{
		validate_player_index(player);
		if (!needs_attacker_declaration(state) || player != state.active_player)
		{
			return false;
		}

		std::vector<int> seen;
		seen.reserve(attacker_ids.size());
		for (const int id : attacker_ids)
		{
			if (contains_id(seen, id))
			{
				return false;
			}
			const Permanent* perm = find_permanent(state, id);
			if (perm == nullptr || !can_attack(state, *perm, catalog))
			{
				return false;
			}
			seen.push_back(id);
		}

		clear_combat(state);
		for (const int id : seen)
		{
			Permanent* perm = find_permanent(state, id);
			const CardDef* def = perm != nullptr ? catalog.find(perm->card_id) : nullptr;
			if (perm != nullptr && def != nullptr && !def->keywords.has(Keyword::vigilance))
			{
				perm->tapped = true;
			}
		}

		state.combat.attackers = std::move(seen);
		state.combat.attackers_declared = true;
		state.consecutive_passes = 0;
		state.priority_player = state.active_player;

		if (state.combat.attackers.empty())
		{
			clear_combat(state);
			clear_mana_pools(state);
			state.phase = Phase::main_2;
		}
		return true;
	}

	bool declare_blockers(
		MatchState& state,
		const CardCatalog& catalog,
		int player,
		std::span<const BlockAssignment> blocks)
	{
		validate_player_index(player);
		if (!needs_blocker_declaration(state) || player != (1 - state.active_player))
		{
			return false;
		}

		std::vector<int> used_blockers;
		used_blockers.reserve(blocks.size());
		for (const BlockAssignment& block : blocks)
		{
			if (contains_id(used_blockers, block.blocker_id))
			{
				return false;
			}
			const Permanent* blocker = find_permanent(state, block.blocker_id);
			const Permanent* attacker = find_permanent(state, block.attacker_id);
			if (blocker == nullptr || attacker == nullptr ||
				!can_block(state, *blocker, *attacker, catalog))
			{
				return false;
			}
			used_blockers.push_back(block.blocker_id);
		}

		state.combat.blocks.assign(blocks.begin(), blocks.end());
		state.combat.blocked_attackers.clear();
		for (const BlockAssignment& block : state.combat.blocks)
		{
			if (!contains_id(state.combat.blocked_attackers, block.attacker_id))
			{
				state.combat.blocked_attackers.push_back(block.attacker_id);
			}
		}
		state.combat.blockers_declared = true;
		state.consecutive_passes = 0;
		state.priority_player = state.active_player;
		return true;
	}

	bool discard_card(
		MatchState& state,
		const CardCatalog& catalog,
		int player,
		std::size_t hand_index)
	{
		validate_player_index(player);
		if (!needs_cleanup_discard(state) || player != state.active_player)
		{
			return false;
		}
		PlayerState& current = state.players[static_cast<std::size_t>(player)];
		if (hand_index >= current.hand.size())
		{
			return false;
		}

		current.graveyard.push_back(std::move(current.hand[hand_index]));
		current.hand.erase(current.hand.begin() + static_cast<std::ptrdiff_t>(hand_index));

		if (current.hand.size() <= max_hand_size)
		{
			finish_cleanup_and_start_next_turn(state, catalog);
		}
		return true;
	}

	bool pass_priority(
		MatchState& state,
		const CardCatalog& catalog,
		int player)
	{
		validate_player_index(player);
		if (!is_in_priority_window(state) || state.priority_player != player)
		{
			return false;
		}

		++state.consecutive_passes;
		if (state.consecutive_passes < 2)
		{
			state.priority_player = 1 - player;
			return true;
		}

		state.consecutive_passes = 0;
		if (!state.stack.empty())
		{
			resolve_top_stack_item(state, catalog);
			if (!match_over(state) && !needs_trigger_target(state))
			{
				state.priority_player = state.active_player;
			}
			return true;
		}

		// Stack is empty and both players passed: advance the phase.
		clear_mana_pools(state);
		switch (state.phase)
		{
		case Phase::main_1:
			if (active_player_has_attacker(state, catalog))
			{
				clear_combat(state);
				state.phase = Phase::combat_attackers;
			}
			else
			{
				clear_combat(state);
				state.phase = Phase::main_2;
			}
			state.priority_player = state.active_player;
			break;
		case Phase::combat_attackers:
			if (defender_has_legal_blocker(state, catalog))
			{
				state.phase = Phase::combat_blockers;
				state.combat.blockers_declared = false;
				state.priority_player = 1 - state.active_player;
			}
			else
			{
				state.combat.blockers_declared = true;
				if (any_combat_creature_has_first_strike(state, catalog))
				{
					state.phase = Phase::combat_first_strike_damage;
					resolve_combat_damage_step(state, catalog, true);
				}
				else
				{
					state.phase = Phase::combat_damage;
					resolve_combat_damage_step(state, catalog, false);
				}
				state.priority_player = state.active_player;
			}
			break;
		case Phase::combat_blockers:
			if (any_combat_creature_has_first_strike(state, catalog))
			{
				state.phase = Phase::combat_first_strike_damage;
				resolve_combat_damage_step(state, catalog, true);
			}
			else
			{
				state.phase = Phase::combat_damage;
				resolve_combat_damage_step(state, catalog, false);
			}
			state.priority_player = state.active_player;
			break;
		case Phase::combat_first_strike_damage:
			state.phase = Phase::combat_damage;
			resolve_combat_damage_step(state, catalog, false);
			state.priority_player = state.active_player;
			break;
		case Phase::combat_damage:
			clear_combat(state);
			state.phase = Phase::main_2;
			state.priority_player = state.active_player;
			break;
		case Phase::main_2:
			state.phase = Phase::end;
			state.priority_player = state.active_player;
			break;
		case Phase::end:
			state.phase = Phase::cleanup;
			if (!needs_cleanup_discard(state))
			{
				finish_cleanup_and_start_next_turn(state, catalog);
			}
			else
			{
				state.priority_player = state.active_player;
			}
			break;
		case Phase::mulligan:
		case Phase::untap:
		case Phase::draw:
		case Phase::cleanup:
			return false;
		}
		return true;
	}

	void check_state_based_actions(MatchState& state)
	{
		if (match_over(state))
		{
			return;
		}

		const bool p0_lost = state.players[0].life <= 0 || state.players[0].lost_by_empty_draw;
		const bool p1_lost = state.players[1].life <= 0 || state.players[1].lost_by_empty_draw;

		if (p0_lost && p1_lost)
		{
			state.is_draw = true;
		}
		else if (p0_lost)
		{
			state.winner = 1;
		}
		else if (p1_lost)
		{
			state.winner = 0;
		}
	}

	void check_state_based_actions(MatchState& state, const CardCatalog& catalog)
	{
		if (match_over(state))
		{
			return;
		}

		// Collect ALL creatures dying simultaneously in this SBA pass before
		// erasing or enqueueing when_dies triggers in APNAP order.
		std::vector<TriggerSource> died;
		for (std::size_t i = state.battlefield.size(); i > 0; --i)
		{
			Permanent& perm = state.battlefield[i - 1];
			const CardDef* def = catalog.find(perm.card_id);
			if (def == nullptr || def->type != CardType::creature)
			{
				continue;
			}
			const int tough = effective_toughness(perm, *def);
			if (tough <= 0 || perm.damage >= tough || perm.dealt_deathtouch_damage)
			{
				died.push_back(TriggerSource{
					perm.controller,
					perm.card_id,
					perm.instance_id,
					TriggerEvent::when_dies });
				append_log(state, def->name + " dies");
				if (!perm.is_token)
				{
					state.players[static_cast<std::size_t>(perm.controller)].graveyard.push_back(
						std::move(perm.card_id));
				}
				state.battlefield.erase(
					state.battlefield.begin() + static_cast<std::ptrdiff_t>(i - 1));
			}
		}

		check_state_based_actions(state);
		if (!match_over(state) && !died.empty())
		{
			enqueue_triggers(state, catalog, died);
			flush_pending_triggers(state, catalog);
		}
	}

	bool has_any_legal_priority_action(
		const MatchState& state,
		const CardCatalog& catalog,
		int player)
	{
		if (!is_in_priority_window(state) || state.priority_player != player)
		{
			return false;
		}
		const PlayerState& current = state.players[static_cast<std::size_t>(player)];
		for (std::size_t i = 0; i < current.hand.size(); ++i)
		{
			if (can_play_land(state, catalog, player, i) ||
				can_cast_card(state, catalog, player, i))
			{
				return true;
			}
		}
		return false;
	}

	bool should_auto_pass(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		bool full_control)
	{
		if (full_control || !is_in_priority_window(state) || state.priority_player != player)
		{
			return false;
		}
		if (!has_any_legal_priority_action(state, catalog, player))
		{
			return true;
		}
		if (!state.stack.empty() &&
			state.stack.back().controller == player &&
			state.consecutive_passes == 0)
		{
			return true;
		}
		return false;
	}
}
