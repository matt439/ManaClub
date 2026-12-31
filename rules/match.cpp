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

		SpellEffect apply_x_to_effect(SpellEffect eff, int chosen_x) noexcept
		{
			if (!eff.use_x)
			{
				return eff;
			}
			const int x = std::max(0, chosen_x);
			eff.amount = x;
			if (eff.kind == EffectKind::buff_until_eot)
			{
				if (eff.power_delta == 0 && eff.toughness_delta == 0)
				{
					eff.power_delta = x;
					eff.toughness_delta = x;
				}
				else
				{
					eff.power_delta *= x;
					eff.toughness_delta *= x;
				}
			}
			return eff;
		}

		void move_spell_to_post_stack_zone(MatchState& state, const StackItem& item)
		{
			PlayerState& ps = state.players[static_cast<std::size_t>(item.controller)];
			if (item.from_flashback)
			{
				ps.exile.push_back(item.card_id);
			}
			else
			{
				ps.graveyard.push_back(item.card_id);
			}
		}

		void move_spell_to_post_stack_zone_move(MatchState& state, StackItem& item)
		{
			PlayerState& ps = state.players[static_cast<std::size_t>(item.controller)];
			if (item.from_flashback)
			{
				ps.exile.push_back(std::move(item.card_id));
			}
			else
			{
				ps.graveyard.push_back(std::move(item.card_id));
			}
		}

		int saga_max_chapter(const CardDef& def) noexcept
		{
			int max_ch = 0;
			for (const SagaChapterDef& ch : def.saga_chapters)
			{
				if (ch.chapter > max_ch)
				{
					max_ch = ch.chapter;
				}
			}
			return max_ch;
		}

		const SagaChapterDef* find_saga_chapter(const CardDef& def, int chapter) noexcept
		{
			for (const SagaChapterDef& ch : def.saga_chapters)
			{
				if (ch.chapter == chapter)
				{
					return &ch;
				}
			}
			return nullptr;
		}

		bool has_pending_saga_chapter(const MatchState& state, int permanent_id) noexcept
		{
			for (const StackItem& item : state.stack)
			{
				if (item.kind == StackItemKind::triggered_ability &&
					item.saga_chapter > 0 &&
					item.source_permanent_id == permanent_id)
				{
					return true;
				}
			}
			for (const PendingTrigger& trig : state.pending_triggers)
			{
				if (trig.saga_chapter > 0 &&
					trig.source_permanent_id == permanent_id)
				{
					return true;
				}
			}
			if (state.pending_scry.has_value() &&
				state.pending_scry->after_source_permanent_id == permanent_id &&
				!state.pending_scry->after_effects.empty())
			{
				return true;
			}
			return false;
		}

		PendingTrigger make_saga_pending_trigger(
			const Permanent& perm,
			const SagaChapterDef& ch)
		{
			PendingTrigger pending;
			pending.controller = perm.controller;
			pending.source_card_id = perm.card_id;
			pending.source_permanent_id = perm.instance_id;
			pending.event = TriggerEvent::when_enters;
			pending.saga_chapter = ch.chapter;
			const std::vector<SpellEffect> eff_list = resolved_effects(ch.effect, ch.effects);
			if (!eff_list.empty())
			{
				pending.effect = eff_list.front();
				if (eff_list.size() > 1)
				{
					pending.extra_effects.assign(eff_list.begin() + 1, eff_list.end());
				}
			}
			return pending;
		}

		std::vector<SpellEffect> mode_effects(const CardDef& def, int chosen_mode)
		{
			if (!def.modal_options.empty() &&
				chosen_mode >= 0 &&
				static_cast<std::size_t>(chosen_mode) < def.modal_options.size())
			{
				const ModalOption& mode = def.modal_options[static_cast<std::size_t>(chosen_mode)];
				return resolved_effects(mode.effect, mode.effects);
			}
			return resolved_effects(def.effect, def.effects);
		}

		bool effects_contain_fight(const std::vector<SpellEffect>& eff_list) noexcept
		{
			for (const SpellEffect& eff : eff_list)
			{
				if (eff.kind == EffectKind::fight)
				{
					return true;
				}
			}
			return false;
		}

		const SpellEffect* primary_targeted_effect_in_list(
			const std::vector<SpellEffect>& eff_list) noexcept
		{
			for (const SpellEffect& eff : eff_list)
			{
				if (effect_requires_target(eff))
				{
					return &eff;
				}
			}
			return eff_list.empty() ? nullptr : &eff_list.front();
		}

		int count_friendly_creatures(
			const MatchState& state,
			const CardCatalog& catalog,
			int player) noexcept
		{
			int count = 0;
			for (const Permanent& perm : state.battlefield)
			{
				if (perm.controller != player)
				{
					continue;
				}
				const CardDef* pdef = catalog.find(perm.card_id);
				if (pdef != nullptr && pdef->type == CardType::creature)
				{
					++count;
				}
			}
			return count;
		}

		bool can_pay_additional_cost(
			const MatchState& state,
			const CardCatalog& catalog,
			int player,
			const CardDef& def,
			bool is_flashback) noexcept
		{
			if (def.additional_cost.kind == AdditionalCostKind::none)
			{
				return true;
			}
			const int req = std::max(1, def.additional_cost.count);
			if (def.additional_cost.kind == AdditionalCostKind::sacrifice_creature)
			{
				return count_friendly_creatures(state, catalog, player) >= req;
			}
			if (def.additional_cost.kind == AdditionalCostKind::discard_card)
			{
				const std::size_t hand_sz =
					state.players[static_cast<std::size_t>(player)].hand.size();
				return is_flashback
					? (hand_sz >= static_cast<std::size_t>(req))
					: (hand_sz > static_cast<std::size_t>(req));
			}
			return false;
		}

		bool validate_additional_cost_options(
			const MatchState& state,
			const CardCatalog& catalog,
			int player,
			const CardDef& def,
			std::size_t zone_index,
			bool is_flashback,
			const CastOptions& options) noexcept
		{
			if (def.additional_cost.kind == AdditionalCostKind::none)
			{
				return true;
			}
			const int req = std::max(1, def.additional_cost.count);
			if (def.additional_cost.kind == AdditionalCostKind::sacrifice_creature)
			{
				if (options.additional_cost_perm_id <= 0)
				{
					return false;
				}
				if (count_friendly_creatures(state, catalog, player) < req)
				{
					return false;
				}
				const Permanent* perm = find_permanent(state, options.additional_cost_perm_id);
				if (perm == nullptr || perm->controller != player)
				{
					return false;
				}
				const CardDef* pdef = catalog.find(perm->card_id);
				return pdef != nullptr && pdef->type == CardType::creature;
			}
			if (def.additional_cost.kind == AdditionalCostKind::discard_card)
			{
				if (!options.additional_cost_hand_index.has_value())
				{
					return false;
				}
				const std::size_t disc_idx = *options.additional_cost_hand_index;
				const std::size_t hand_sz =
					state.players[static_cast<std::size_t>(player)].hand.size();
				if (disc_idx >= hand_sz)
				{
					return false;
				}
				if (!is_flashback && disc_idx == zone_index)
				{
					return false;
				}
				return is_flashback
					? (hand_sz >= static_cast<std::size_t>(req))
					: (hand_sz > static_cast<std::size_t>(req));
			}
			return false;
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

		std::uint64_t next_random(std::uint64_t& state) noexcept;
		void shuffle_deck(std::vector<std::string>& library, std::uint64_t& rng);

		bool is_basic_land_card(const CardDef& def) noexcept
		{
			if (def.type != CardType::land || def.enters_tapped)
			{
				return false;
			}
			const std::vector<ManaColor> colors = card_mana_colors(def);
			if (colors.size() != 1)
			{
				return false;
			}
			return !card_has_subtype(def, "Nonbasic");
		}

		void collect_event_triggers_for_player(
			const MatchState& state,
			const CardCatalog& catalog,
			int player,
			TriggerEvent event,
			std::vector<TriggerSource>& out_triggers)
		{
			for (const Permanent& perm : state.battlefield)
			{
				if (perm.controller != player)
				{
					continue;
				}
				const CardDef* def = catalog.find(perm.card_id);
				if (def == nullptr)
				{
					continue;
				}
				for (const TriggerDef& trig : def->triggers)
				{
					if (trig.event == event)
					{
						out_triggers.push_back(TriggerSource{
							perm.controller,
							perm.card_id,
							perm.instance_id,
							event });
						break;
					}
				}
			}
		}

		void collect_any_creature_dies_triggers(
			const MatchState& state,
			const CardCatalog& catalog,
			std::vector<TriggerSource>& out_triggers)
		{
			for (const Permanent& perm : state.battlefield)
			{
				const CardDef* def = catalog.find(perm.card_id);
				if (def == nullptr)
				{
					continue;
				}
				for (const TriggerDef& trig : def->triggers)
				{
					if (trig.event == TriggerEvent::when_any_creature_dies)
					{
						out_triggers.push_back(TriggerSource{
							perm.controller,
							perm.card_id,
							perm.instance_id,
							TriggerEvent::when_any_creature_dies });
						break;
					}
				}
			}
		}

		void grant_life(
			MatchState& state,
			const CardCatalog& catalog,
			int player,
			int amount,
			std::vector<TriggerSource>& out_triggers)
		{
			if (amount <= 0 || player < 0 || player > 1)
			{
				return;
			}
			state.players[static_cast<std::size_t>(player)].life += amount;
			collect_event_triggers_for_player(
				state, catalog, player, TriggerEvent::when_gains_life, out_triggers);
		}

		bool card_effects_contain_fight(const CardDef& card) noexcept
		{
			if (!card.effects.empty())
			{
				for (const SpellEffect& eff : card.effects)
				{
					if (eff.kind == EffectKind::fight)
					{
						return true;
					}
				}
				return false;
			}
			return card.effect.kind == EffectKind::fight;
		}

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

		bool is_aura_card(const CardDef& card) noexcept
		{
			return card.type == CardType::enchantment && card.is_aura;
		}

		bool is_equipment_card(const CardDef& card) noexcept
		{
			return card.type == CardType::artifact && card.is_equipment;
		}

		bool is_support_card(const CardDef& card) noexcept
		{
			return card.type == CardType::artifact || card.type == CardType::enchantment;
		}

		bool is_targetable_permanent_by(
			const MatchState& state,
			const CardCatalog& catalog,
			int controller,
			const Permanent& perm) noexcept
		{
			if (perm.controller == controller)
			{
				return true;
			}
			return !effective_keywords(state, perm, catalog).has(Keyword::hexproof);
		}

		bool static_buff_applies(
			const StaticBuffDef& buff,
			int source_controller,
			int source_instance_id,
			const Permanent& target,
			const CardDef& target_def) noexcept
		{
			if (target_def.type != CardType::creature)
			{
				return false;
			}
			if (!card_has_subtype(target_def, buff.subtype))
			{
				return false;
			}
			switch (buff.scope)
			{
			case StaticBuffScope::friendly_creatures:
				return target.controller == source_controller;
			case StaticBuffScope::other_friendly_creatures:
				return target.controller == source_controller &&
					target.instance_id != source_instance_id;
			case StaticBuffScope::all_creatures:
				return true;
			case StaticBuffScope::opponent_creatures:
				return target.controller != source_controller;
			}
			return false;
		}

		const SpellEffect* primary_targeted_effect(
			const SpellEffect& single,
			const std::vector<SpellEffect>& multi) noexcept
		{
			if (!multi.empty())
			{
				for (const SpellEffect& eff : multi)
				{
					if (effect_requires_target(eff))
					{
						return &eff;
					}
				}
				return &multi.front();
			}
			return &single;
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
			if (effect.kind == EffectKind::counter_spell)
			{
				for (const StackItem& item : state.stack)
				{
					if (item.kind == StackItemKind::spell)
					{
						return true;
					}
				}
				return false;
			}
			if (effect.kind == EffectKind::reanimate_creature)
			{
				const auto& gy = state.players[static_cast<std::size_t>(controller)].graveyard;
				for (const std::string& cid : gy)
				{
					const CardDef* def = catalog.find(cid);
					if (def != nullptr && def->type == CardType::creature)
					{
						return true;
					}
				}
				return false;
			}
			if (effect.kind == EffectKind::return_from_graveyard)
			{
				return !state.players[static_cast<std::size_t>(controller)].graveyard.empty();
			}
			if (effect.kind == EffectKind::destroy_support)
			{
				for (const Permanent& perm : state.battlefield)
				{
					const CardDef* def = catalog.find(perm.card_id);
					if (def != nullptr && is_support_card(*def) &&
						is_targetable_permanent_by(state, catalog, controller, perm))
					{
						return true;
					}
				}
				return false;
			}
			if (effect.kind == EffectKind::fight)
			{
				bool has_target = false;
				for (const Permanent& perm : state.battlefield)
				{
					if (!is_targetable_permanent_by(state, catalog, controller, perm))
					{
						continue;
					}
					const CardDef* def = catalog.find(perm.card_id);
					if (def != nullptr && def->type == CardType::creature)
					{
						has_target = true;
						break;
					}
				}
				return has_target;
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
					if (!is_targetable_permanent_by(state, catalog, controller, perm))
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

		SpellEffect aura_target_effect(const CardDef& card) noexcept
		{
			SpellEffect eff;
			eff.kind = EffectKind::buff_until_eot;
			eff.target = (card.effect.target == EffectTarget::friendly_creature)
				? EffectTarget::friendly_creature
				: EffectTarget::creature;
			return eff;
		}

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

		bool assign_colored_deficits(
			std::vector<MultiColorLandOption>& lands,
			std::array<int, mana_color_count>& deficits,
			std::vector<PlannedLandTap>& out_chosen,
			int& nodes_remaining)
		{
			if (nodes_remaining <= 0)
			{
				return false;
			}
			--nodes_remaining;

			// Pick the color with a remaining deficit that has the fewest eligible untapped lands.
			int target_color = -1;
			int best_count = 1000000;
			for (std::size_t c = 0; c < mana_color_count; ++c)
			{
				if (deficits[c] <= 0)
				{
					continue;
				}
				int count = 0;
				for (const MultiColorLandOption& land : lands)
				{
					if (land.used)
					{
						continue;
					}
					for (const ManaColor lc : land.colors)
					{
						if (color_index(lc) == c)
						{
							++count;
							break;
						}
					}
				}
				if (count < deficits[c])
				{
					return false;
				}
				if (count < best_count)
				{
					best_count = count;
					target_color = static_cast<int>(c);
				}
			}

			if (target_color < 0)
			{
				return true;
			}

			const auto tc = static_cast<std::size_t>(target_color);
			const ManaColor needed_color = static_cast<ManaColor>(target_color);

			// Build candidate land indices sorted by fewest colors first (preserve dual lands!),
			// then deterministic instance_id.
			std::vector<std::size_t> candidates;
			for (std::size_t i = 0; i < lands.size(); ++i)
			{
				if (lands[i].used)
				{
					continue;
				}
				for (const ManaColor lc : lands[i].colors)
				{
					if (color_index(lc) == tc)
					{
						candidates.push_back(i);
						break;
					}
				}
			}
			std::sort(candidates.begin(), candidates.end(),
				[&lands](std::size_t a, std::size_t b) noexcept
				{
					if (lands[a].colors.size() != lands[b].colors.size())
					{
						return lands[a].colors.size() < lands[b].colors.size();
					}
					return lands[a].instance_id < lands[b].instance_id;
				});

			for (const std::size_t idx : candidates)
			{
				lands[idx].used = true;
				--deficits[tc];
				out_chosen.push_back(PlannedLandTap{ lands[idx].instance_id, needed_color });
				if (assign_colored_deficits(lands, deficits, out_chosen, nodes_remaining))
				{
					return true;
				}
				out_chosen.pop_back();
				++deficits[tc];
				lands[idx].used = false;
			}
			return false;
		}

		std::optional<std::vector<PlannedLandTap>> plan_auto_tap_detailed(
			const MatchState& state,
			const CardCatalog& catalog,
			int player,
			const ManaCost& cost)
		{
			if (player < 0 || player > 1 || cost.generic < 0)
			{
				return std::nullopt;
			}
			for (std::size_t c = 0; c < mana_color_count; ++c)
			{
				if (cost.colored[c] < 0)
				{
					return std::nullopt;
				}
			}

			const PlayerState& current = state.players[static_cast<std::size_t>(player)];
			ManaPool sim_pool = current.mana_pool;
			if (sim_pool.can_pay(cost))
			{
				return std::vector<PlannedLandTap>{};
			}

			std::vector<MultiColorLandOption> lands;
			std::array<int, mana_color_count> available_color_counts{};
			for (const Permanent& perm : state.battlefield)
			{
				if (perm.controller != player || perm.tapped)
				{
					continue;
				}
				const CardDef* def = catalog.find(perm.card_id);
				if (def == nullptr || def->type != CardType::land)
				{
					continue;
				}
				std::vector<ManaColor> colors = card_mana_colors(*def);
				if (colors.empty())
				{
					continue;
				}
				for (const ManaColor mc : colors)
				{
					++available_color_counts[color_index(mc)];
				}
				lands.push_back(MultiColorLandOption{ perm.instance_id, std::move(colors), false });
			}

			std::array<int, mana_color_count> deficits{};
			for (std::size_t c = 0; c < mana_color_count; ++c)
			{
				const int deficit = cost.colored[c] - sim_pool.colored[c];
				deficits[c] = deficit > 0 ? deficit : 0;
			}

			std::vector<PlannedLandTap> chosen;
			int nodes_remaining = 512;
			if (!assign_colored_deficits(lands, deficits, chosen, nodes_remaining))
			{
				return std::nullopt;
			}

			for (const PlannedLandTap& tap : chosen)
			{
				++sim_pool.colored[color_index(tap.color)];
			}
			// Recompute remaining available color counts from unused lands.
			available_color_counts.fill(0);
			for (const MultiColorLandOption& land : lands)
			{
				if (land.used)
				{
					continue;
				}
				for (const ManaColor mc : land.colors)
				{
					++available_color_counts[color_index(mc)];
				}
			}

			// Compute remaining generic deficit after using spare mana already in pool.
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
				std::size_t best_flex = 999;
				int best_surplus = -1000000;
				int best_avail = -1;
				for (std::size_t i = 0; i < lands.size(); ++i)
				{
					if (lands[i].used)
					{
						continue;
					}
					const std::size_t flex = lands[i].colors.size();
					int surplus = 1000000;
					int avail = -1;
					for (const ManaColor mc : lands[i].colors)
					{
						const std::size_t c = color_index(mc);
						surplus = std::min(surplus, available_color_counts[c] - hand_demand[c]);
						avail = std::max(avail, available_color_counts[c]);
					}
					if (best_index < 0 ||
						flex < best_flex ||
						(flex == best_flex && surplus > best_surplus) ||
						(flex == best_flex && surplus == best_surplus && avail > best_avail) ||
						(flex == best_flex && surplus == best_surplus && avail == best_avail &&
							lands[i].instance_id < lands[static_cast<std::size_t>(best_index)].instance_id))
					{
						best_index = static_cast<int>(i);
						best_flex = flex;
						best_surplus = surplus;
						best_avail = avail;
					}
				}
				if (best_index < 0)
				{
					return std::nullopt;
				}
				MultiColorLandOption& pick = lands[static_cast<std::size_t>(best_index)];
				pick.used = true;
				chosen.push_back(PlannedLandTap{ pick.instance_id, pick.colors.front() });
				for (const ManaColor mc : pick.colors)
				{
					--available_color_counts[color_index(mc)];
				}
				--generic_deficit;
			}

			return chosen;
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
					item.saga_chapter = front.saga_chapter;
					item.extra_effects = front.extra_effects;
					if (item.saga_chapter > 0)
					{
						++state.total_saga_chapters[static_cast<std::size_t>(item.controller)];
					}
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
			std::vector<TriggerSource>& out_triggers,
			const std::string& target_card_id = {},
			const Target& secondary_target = {})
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
					if (effect.amount > 0)
					{
						state.total_damage_dealt[static_cast<std::size_t>(controller)] += effect.amount;
					}
					append_log(state,
						source_label + " deals " + std::to_string(effect.amount) +
						" to " + player_label(target.id));
				}
				else if (target.kind == TargetKind::permanent)
				{
					if (Permanent* perm = find_permanent(state, target.id))
					{
						perm->damage += effect.amount;
						if (effect.amount > 0)
						{
							state.total_damage_dealt[static_cast<std::size_t>(controller)] += effect.amount;
						}
						append_log(state,
							source_label + " deals " + std::to_string(effect.amount) +
							" to " + card_label(catalog, perm->card_id));
					}
				}
				break;
			case EffectKind::deal_damage_all:
				if (effect.amount > 0)
				{
					int total_hits = 0;
					for (Permanent& perm : state.battlefield)
					{
						const CardDef* pdef = catalog.find(perm.card_id);
						if (pdef != nullptr && pdef->type == CardType::creature)
						{
							perm.damage += effect.amount;
							total_hits += effect.amount;
						}
					}
					if (effect.target == EffectTarget::any)
					{
						state.players[0].life -= effect.amount;
						state.players[1].life -= effect.amount;
						total_hits += effect.amount * 2;
					}
					state.total_damage_dealt[static_cast<std::size_t>(controller)] += total_hits;
					append_log(state,
						source_label + " deals " + std::to_string(effect.amount) +
						(effect.target == EffectTarget::any ? " to all creatures & players" : " to all creatures"));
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
						if (effective_keywords(state, *it, catalog).has(Keyword::indestructible))
						{
							append_log(state, card_label(catalog, it->card_id) + " is indestructible");
							break;
						}
						TriggerSource died;
						died.controller = it->controller;
						died.card_id = it->card_id;
						died.instance_id = it->instance_id;
						died.event = TriggerEvent::when_dies;
						collect_any_creature_dies_triggers(state, catalog, out_triggers);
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
			case EffectKind::destroy_all_creatures:
			{
				std::vector<TriggerSource> watchers;
				collect_any_creature_dies_triggers(state, catalog, watchers);
				int destroyed = 0;
				for (std::size_t i = state.battlefield.size(); i > 0; --i)
				{
					Permanent& perm = state.battlefield[i - 1];
					const CardDef* pdef = catalog.find(perm.card_id);
					if (pdef == nullptr || pdef->type != CardType::creature)
					{
						continue;
					}
					if (effective_keywords(state, perm, catalog).has(Keyword::indestructible))
					{
						continue;
					}
					TriggerSource died;
					died.controller = perm.controller;
					died.card_id = perm.card_id;
					died.instance_id = perm.instance_id;
					died.event = TriggerEvent::when_dies;
					if (!perm.is_token)
					{
						state.players[static_cast<std::size_t>(perm.controller)].graveyard.push_back(
							std::move(perm.card_id));
					}
					state.battlefield.erase(
						state.battlefield.begin() + static_cast<std::ptrdiff_t>(i - 1));
					out_triggers.push_back(std::move(died));
					for (const TriggerSource& w : watchers)
					{
						out_triggers.push_back(w);
					}
					++destroyed;
				}
				append_log(state,
					source_label + " destroys " + std::to_string(destroyed) +
					(destroyed == 1 ? " creature" : " creatures"));
				break;
			}
			case EffectKind::bounce_creature:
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
						const std::string name = card_label(catalog, it->card_id);
						if (!it->is_token)
						{
							state.players[static_cast<std::size_t>(it->controller)].hand.push_back(
								std::move(it->card_id));
						}
						state.battlefield.erase(it);
						append_log(state, source_label + " bounces " + name);
					}
				}
				break;
			case EffectKind::destroy_support:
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
						const CardDef* sdef = catalog.find(it->card_id);
						if (sdef != nullptr && is_support_card(*sdef))
						{
							if (effective_keywords(state, *it, catalog).has(Keyword::indestructible))
							{
								append_log(state, sdef->name + " is indestructible");
								break;
							}
							append_log(state, source_label + " destroys " + sdef->name);
							if (!it->is_token)
							{
								state.players[static_cast<std::size_t>(it->controller)].graveyard.push_back(
									std::move(it->card_id));
							}
							state.battlefield.erase(it);
						}
					}
				}
				break;
			case EffectKind::exile_creature:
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
						append_log(state, card_label(catalog, it->card_id) + " is exiled");
						if (!it->is_token)
						{
							state.players[static_cast<std::size_t>(it->controller)].exile.push_back(
								std::move(it->card_id));
						}
						state.battlefield.erase(it);
					}
				}
				break;
			case EffectKind::counter_spell:
				if (target.kind == TargetKind::stack_item)
				{
					auto it = std::find_if(
						state.stack.begin(),
						state.stack.end(),
						[&target](const StackItem& item)
						{
							return item.stack_id == target.id && item.kind == StackItemKind::spell;
						});
					if (it != state.stack.end())
					{
						append_log(state, source_label + " counters " + card_label(catalog, it->card_id));
						move_spell_to_post_stack_zone_move(state, *it);
						state.stack.erase(it);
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
					perm->temp_power += effect.power_delta;
					perm->temp_toughness += effect.toughness_delta;
				}
				break;
			}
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
				grant_life(state, catalog, controller, effect.amount, out_triggers);
				break;
			case EffectKind::drain_life:
			{
				const int opp = 1 - controller;
				if (effect.amount > 0)
				{
					state.players[static_cast<std::size_t>(opp)].life -= effect.amount;
					grant_life(state, catalog, controller, effect.amount, out_triggers);
					append_log(state,
						source_label + " drains " + std::to_string(effect.amount) +
						" from " + player_label(opp));
				}
				break;
			}
			case EffectKind::fight:
			{
				int id_a = 0;
				int id_b = 0;
				if (secondary_target.kind == TargetKind::permanent)
				{
					if (target.kind == TargetKind::permanent)
					{
						id_a = target.id;
						id_b = secondary_target.id;
					}
				}
				else if (source_permanent_id > 0 && target.kind == TargetKind::permanent)
				{
					id_a = source_permanent_id;
					id_b = target.id;
				}
				if (id_a <= 0 || id_b <= 0 || id_a == id_b)
				{
					append_log(state, source_label + " fight fizzles");
					break;
				}
				Permanent* a = find_permanent(state, id_a);
				Permanent* b = find_permanent(state, id_b);
				const CardDef* def_a = (a != nullptr) ? catalog.find(a->card_id) : nullptr;
				const CardDef* def_b = (b != nullptr) ? catalog.find(b->card_id) : nullptr;
				if (a == nullptr || b == nullptr ||
					def_a == nullptr || def_b == nullptr ||
					def_a->type != CardType::creature || def_b->type != CardType::creature)
				{
					append_log(state, source_label + " fight fizzles");
					break;
				}
				const int pow_a = effective_power(state, *a, catalog);
				const int pow_b = effective_power(state, *b, catalog);
				const KeywordFlags kw_a = effective_keywords(state, *a, catalog);
				const KeywordFlags kw_b = effective_keywords(state, *b, catalog);
				const int ctrl_a = a->controller;
				const int ctrl_b = b->controller;
				const std::string name_a = def_a->name;
				const std::string name_b = def_b->name;
				if (pow_a > 0)
				{
					b->damage += pow_a;
					if (kw_a.has(Keyword::deathtouch))
					{
						b->dealt_deathtouch_damage = true;
					}
					state.total_damage_dealt[static_cast<std::size_t>(ctrl_a)] += pow_a;
					if (kw_a.has(Keyword::lifelink))
					{
						grant_life(state, catalog, ctrl_a, pow_a, out_triggers);
					}
				}
				if (pow_b > 0)
				{
					a->damage += pow_b;
					if (kw_b.has(Keyword::deathtouch))
					{
						a->dealt_deathtouch_damage = true;
					}
					state.total_damage_dealt[static_cast<std::size_t>(ctrl_b)] += pow_b;
					if (kw_b.has(Keyword::lifelink))
					{
						grant_life(state, catalog, ctrl_b, pow_b, out_triggers);
					}
				}
				append_log(state, name_a + " fights " + name_b);
				break;
			}
			case EffectKind::opponent_sacrifices:
			{
				if (effect.use_x && effect.amount <= 0)
				{
					break;
				}
				const int opp = 1 - controller;
				const int required = std::max(1, effect.amount);
				std::vector<int> opp_creatures;
				for (const Permanent& perm : state.battlefield)
				{
					if (perm.controller != opp)
					{
						continue;
					}
					const CardDef* pdef = catalog.find(perm.card_id);
					if (pdef != nullptr && pdef->type == CardType::creature)
					{
						opp_creatures.push_back(perm.instance_id);
					}
				}
				if (opp_creatures.empty())
				{
					append_log(state, player_label(opp) + " has no creatures to sacrifice");
					break;
				}
				if (static_cast<int>(opp_creatures.size()) <= required)
				{
					std::vector<TriggerSource> watchers;
					collect_any_creature_dies_triggers(state, catalog, watchers);
					for (const int id : opp_creatures)
					{
						auto it = std::find_if(
							state.battlefield.begin(),
							state.battlefield.end(),
							[id](const Permanent& p) { return p.instance_id == id; });
						if (it == state.battlefield.end())
						{
							continue;
						}
						TriggerSource died;
						died.controller = it->controller;
						died.card_id = it->card_id;
						died.instance_id = it->instance_id;
						died.event = TriggerEvent::when_dies;
						append_log(state, player_label(opp) + " sacrifices " + card_label(catalog, it->card_id));
						if (!it->is_token)
						{
							state.players[static_cast<std::size_t>(it->controller)].graveyard.push_back(
								std::move(it->card_id));
						}
						state.battlefield.erase(it);
						out_triggers.push_back(std::move(died));
						for (const TriggerSource& w : watchers)
						{
							out_triggers.push_back(w);
						}
					}
				}
				else
				{
					state.pending_sacrifice = PendingSacrifice{ opp, required };
					append_log(state,
						player_label(opp) + " must sacrifice " + std::to_string(required));
				}
				break;
			}
			case EffectKind::fetch_basic_land:
			{
				PlayerState& ps = state.players[static_cast<std::size_t>(controller)];
				std::array<bool, mana_color_count> has_color{};
				for (const std::string& cid : ps.library)
				{
					const CardDef* ldef = catalog.find(cid);
					if (ldef != nullptr && is_basic_land_card(*ldef))
					{
						const std::vector<ManaColor> cols = card_mana_colors(*ldef);
						if (cols.size() == 1)
						{
							has_color[color_index(cols.front())] = true;
						}
					}
				}
				std::vector<ManaColor> distinct;
				for (std::size_t c = 0; c < mana_color_count; ++c)
				{
					if (has_color[c])
					{
						distinct.push_back(static_cast<ManaColor>(c));
					}
				}
				if (distinct.empty())
				{
					shuffle_deck(ps.library, state.rng_state);
					append_log(state, player_label(controller) + " finds no basic land; shuffles");
				}
				else if (distinct.size() == 1)
				{
					const ManaColor chosen = distinct.front();
					for (std::size_t i = ps.library.size(); i > 0; --i)
					{
						const CardDef* ldef = catalog.find(ps.library[i - 1]);
						if (ldef != nullptr && is_basic_land_card(*ldef) &&
							card_produces_color(*ldef, chosen))
						{
							Permanent land;
							land.instance_id = state.next_instance_id++;
							land.card_id = std::move(ps.library[i - 1]);
							land.controller = controller;
							land.tapped = true;
							land.summoning_sick = false;
							const std::string lname = ldef->name;
							ps.library.erase(ps.library.begin() + static_cast<std::ptrdiff_t>(i - 1));
							state.battlefield.push_back(std::move(land));
							shuffle_deck(ps.library, state.rng_state);
							append_log(state,
								player_label(controller) + " fetches " + lname + " (tapped)");
							break;
						}
					}
				}
				else
				{
					state.pending_land_fetch = PendingLandFetch{ controller, std::move(distinct) };
					append_log(state, player_label(controller) + " chooses basic land color");
				}
				break;
			}
			case EffectKind::scry:
			{
				PlayerState& ps = state.players[static_cast<std::size_t>(controller)];
				const int count = std::min(effect.amount, static_cast<int>(ps.library.size()));
				if (count > 0)
				{
					PendingScry scry;
					scry.player = controller;
					for (int i = 0; i < count; ++i)
					{
						// Top of library is back().
						scry.cards.push_back(std::move(ps.library.back()));
						ps.library.pop_back();
					}
					state.pending_scry = std::move(scry);
					append_log(state,
						player_label(controller) + " scries " + std::to_string(count));
				}
				break;
			}
			case EffectKind::mill:
			{
				int mill_player = 1 - controller;
				if (target.kind == TargetKind::player && (target.id == 0 || target.id == 1))
				{
					mill_player = target.id;
				}
				PlayerState& target_ps = state.players[static_cast<std::size_t>(mill_player)];
				const int count = std::min(effect.amount, static_cast<int>(target_ps.library.size()));
				for (int i = 0; i < count; ++i)
				{
					target_ps.graveyard.push_back(std::move(target_ps.library.back()));
					target_ps.library.pop_back();
				}
				append_log(state,
					source_label + " mills " + std::to_string(count) +
					" from " + player_label(mill_player));
				break;
			}
			case EffectKind::discard_opponent:
			{
				const int opp = 1 - controller;
				const int hand_sz = static_cast<int>(state.players[static_cast<std::size_t>(opp)].hand.size());
				const int count = std::min(effect.amount, hand_sz);
				if (count > 0)
				{
					state.pending_discard = PendingDiscard{ opp, count };
					append_log(state,
						player_label(opp) + " must discard " + std::to_string(count));
				}
				break;
			}
			case EffectKind::reanimate_creature:
			case EffectKind::return_from_graveyard:
			{
				PlayerState& ps = state.players[static_cast<std::size_t>(controller)];
				int gy_index = -1;
				if (target.kind == TargetKind::graveyard_card &&
					target.id >= 0 &&
					static_cast<std::size_t>(target.id) < ps.graveyard.size() &&
					(target_card_id.empty() ||
						ps.graveyard[static_cast<std::size_t>(target.id)] == target_card_id))
				{
					gy_index = target.id;
				}
				else if (!target_card_id.empty())
				{
					for (std::size_t i = ps.graveyard.size(); i > 0; --i)
					{
						if (ps.graveyard[i - 1] == target_card_id)
						{
							gy_index = static_cast<int>(i - 1);
							break;
						}
					}
				}
				if (gy_index < 0)
				{
					break;
				}
				std::string card_id = std::move(ps.graveyard[static_cast<std::size_t>(gy_index)]);
				ps.graveyard.erase(ps.graveyard.begin() + static_cast<std::ptrdiff_t>(gy_index));
				const CardDef* rdef = catalog.find(card_id);
				if (effect.kind == EffectKind::reanimate_creature &&
					rdef != nullptr &&
					rdef->type == CardType::creature &&
					has_slot_for_creature(state, catalog, controller))
				{
					Permanent perm;
					perm.instance_id = state.next_instance_id++;
					perm.card_id = card_id;
					perm.controller = controller;
					perm.tapped = false;
					perm.summoning_sick = true;
					const int entered_id = perm.instance_id;
					state.battlefield.push_back(std::move(perm));
					++state.total_creatures_summoned[static_cast<std::size_t>(controller)];
					out_triggers.push_back(TriggerSource{
						controller,
						card_id,
						entered_id,
						TriggerEvent::when_enters });
					append_log(state, source_label + " reanimates " + rdef->name);
				}
				else
				{
					append_log(state,
						source_label + " returns " + card_label(catalog, card_id) + " to hand");
					ps.hand.push_back(std::move(card_id));
				}
				break;
			}
			case EffectKind::add_mana:
				if (effect.mana_color.has_value() && effect.amount > 0)
				{
					state.players[static_cast<std::size_t>(controller)].mana_pool.add(
						*effect.mana_color, effect.amount);
				}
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
				if (perm != nullptr && effect.amount > 0)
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
					++state.total_creatures_summoned[static_cast<std::size_t>(controller)];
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
				player.manual_tapped_colors.clear();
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
			std::array<int, 2> life_gain{};
			std::vector<TriggerSource> combat_triggers;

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

			auto participates_in_step = [&state, &catalog, first_strike_step](
				const Permanent& perm) noexcept
			{
				const KeywordFlags kw = effective_keywords(state, perm, catalog);
				if (first_strike_step)
				{
					return kw.has(Keyword::first_strike) || kw.has(Keyword::double_strike);
				}
				return kw.has(Keyword::double_strike) ||
					!contains_id(state.combat.dealt_first_strike, perm.instance_id);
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
				if (!participates_in_step(*atk))
				{
					continue;
				}

				const int power = effective_power(state, *atk, catalog);
				const KeywordFlags atk_kw = effective_keywords(state, *atk, catalog);
				const bool has_deathtouch = atk_kw.has(Keyword::deathtouch);
				const bool has_trample = atk_kw.has(Keyword::trample);
				const bool has_lifelink = atk_kw.has(Keyword::lifelink);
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
					if (has_lifelink)
					{
						life_gain[static_cast<std::size_t>(atk->controller)] += power;
					}
					combat_triggers.push_back(TriggerSource{
						atk->controller,
						atk->card_id,
						atk->instance_id,
						TriggerEvent::when_deals_combat_damage });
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

				// Blocked attacker whose blockers all left combat deals 0 damage to defender,
				// unless it has trample (assigns full power to defending player).
				if (surviving_blockers.empty())
				{
					if (has_trample)
					{
						player_damage[static_cast<std::size_t>(defender)] += power;
						if (has_lifelink)
						{
							life_gain[static_cast<std::size_t>(atk->controller)] += power;
						}
						combat_triggers.push_back(TriggerSource{
							atk->controller,
							atk->card_id,
							atk->instance_id,
							TriggerEvent::when_deals_combat_damage });
					}
					continue;
				}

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
						lethal_needed = std::max(0, effective_toughness(state, *blk, catalog) - blk->damage);
					}

					const int assign = (has_trample || !is_last)
						? std::min(remaining, lethal_needed)
						: remaining;
					if (assign > 0)
					{
						add_perm_damage(blk->instance_id, assign, has_deathtouch);
						if (has_lifelink)
						{
							life_gain[static_cast<std::size_t>(atk->controller)] += assign;
						}
						remaining -= assign;
					}
				}
				if (has_trample && remaining > 0)
				{
					player_damage[static_cast<std::size_t>(defender)] += remaining;
					if (has_lifelink)
					{
						life_gain[static_cast<std::size_t>(atk->controller)] += remaining;
					}
					combat_triggers.push_back(TriggerSource{
						atk->controller,
						atk->card_id,
						atk->instance_id,
						TriggerEvent::when_deals_combat_damage });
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
				if (!participates_in_step(*blk))
				{
					continue;
				}

				const int power = effective_power(state, *blk, catalog);
				const KeywordFlags blk_kw = effective_keywords(state, *blk, catalog);
				if (first_strike_step)
				{
					dealt_now.push_back(blk->instance_id);
				}
				if (power > 0)
				{
					add_perm_damage(
						atk->instance_id,
						power,
						blk_kw.has(Keyword::deathtouch));
					if (blk_kw.has(Keyword::lifelink))
					{
						life_gain[static_cast<std::size_t>(blk->controller)] += power;
					}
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
					// Damage dealt to a permanent came from the opposing player's creatures.
					const int dealer = 1 - perm->controller;
					state.total_damage_dealt[static_cast<std::size_t>(dealer)] += entry.damage;
				}
			}

			for (std::size_t p = 0; p < 2; ++p)
			{
				if (player_damage[p] > 0)
				{
					state.players[p].life -= player_damage[p];
					state.total_damage_dealt[1 - p] += player_damage[p];
					append_log(state,
						player_label(static_cast<int>(p)) + " takes " +
						std::to_string(player_damage[p]) + " combat damage");
				}
				if (life_gain[p] > 0)
				{
					grant_life(state, catalog, static_cast<int>(p), life_gain[p], combat_triggers);
					append_log(state,
						player_label(static_cast<int>(p)) + " gains " +
						std::to_string(life_gain[p]) + " life (lifelink)");
				}
			}

			check_state_based_actions(state, catalog);
			if (!match_over(state) && !combat_triggers.empty())
			{
				enqueue_triggers(state, catalog, combat_triggers);
				flush_pending_triggers(state, catalog);
			}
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
				const KeywordFlags kw = effective_keywords(state, *perm, catalog);
				if (kw.has(Keyword::first_strike) || kw.has(Keyword::double_strike))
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
				const KeywordFlags kw = effective_keywords(state, *perm, catalog);
				if (kw.has(Keyword::first_strike) || kw.has(Keyword::double_strike))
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
				const std::string label = item.saga_chapter > 0
					? (card_label(catalog, item.card_id) + " Ch." + std::to_string(item.saga_chapter))
					: (card_label(catalog, item.card_id) + " trigger");
				std::vector<SpellEffect> eff_list;
				if (item.trigger_effect.kind != EffectKind::none)
				{
					eff_list.push_back(item.trigger_effect);
				}
				for (const SpellEffect& extra : item.extra_effects)
				{
					eff_list.push_back(extra);
				}

				std::vector<TriggerSource> triggers;
				if (eff_list.empty())
				{
					append_log(state, player_label(item.controller) + " resolves " + label);
				}
				else
				{
					bool any_ran = false;
					for (std::size_t eidx = 0; eidx < eff_list.size(); ++eidx)
					{
						if (match_over(state))
						{
							break;
						}
						const SpellEffect& eff = eff_list[eidx];
						const bool needs_target = effect_requires_target(eff);
						const bool target_ok = !needs_target ||
							is_valid_effect_target(state, catalog, item.controller, eff, item.target);
						if (!target_ok)
						{
							if (eidx == 0 && eff_list.size() == 1)
							{
								append_log(state, label + " fizzles");
							}
							continue;
						}
						if (!any_ran)
						{
							append_log(state, player_label(item.controller) + " resolves " + label);
							any_ran = true;
						}
						execute_effect(
							state,
							catalog,
							item.controller,
							eff,
							item.target,
							item.source_permanent_id,
							label,
							triggers,
							item.target_card_id,
							item.secondary_target);
						if (needs_scry_choice(state) && eidx + 1 < eff_list.size())
						{
							state.pending_scry->after_effects.assign(
								eff_list.begin() + static_cast<std::ptrdiff_t>(eidx + 1),
								eff_list.end());
							state.pending_scry->after_target = item.target;
							state.pending_scry->after_secondary_target = item.secondary_target;
							state.pending_scry->after_source_permanent_id = item.source_permanent_id;
							state.pending_scry->after_source_label = label;
							state.pending_scry->after_target_card_id = item.target_card_id;
							break;
						}
					}
				}

				// Do NOT move triggered abilities to any graveyard.
				enqueue_triggers(state, catalog, triggers);
				check_state_based_actions(state, catalog);
				flush_pending_triggers(state, catalog);
				if (!match_over(state))
				{
					check_state_based_actions(state, catalog);
				}
				return;
			}

			if (item.kind == StackItemKind::activated_ability)
			{
				if (item.ability_index >= 0)
				{
					const CardDef* src_def = catalog.find(item.card_id);
					if (src_def == nullptr ||
						static_cast<std::size_t>(item.ability_index) >= src_def->activated_abilities.size())
					{
						return;
					}
					const ActivatedAbilityDef& ab =
						src_def->activated_abilities[static_cast<std::size_t>(item.ability_index)];
					const std::string label = src_def->name + " (" + ab.label + ")";
					const std::vector<SpellEffect> eff_list = resolved_effects(ab.effect, ab.effects);
					std::vector<TriggerSource> triggers;
					for (std::size_t eidx = 0; eidx < eff_list.size(); ++eidx)
					{
						if (match_over(state))
						{
							break;
						}
						const SpellEffect& eff = eff_list[eidx];
						const bool needs_target = effect_requires_target(eff);
						const bool target_ok = !needs_target ||
							is_valid_effect_target(state, catalog, item.controller, eff, item.target);
						if (!target_ok)
						{
							append_log(state, label + " fizzles");
							continue;
						}
						execute_effect(
							state,
							catalog,
							item.controller,
							eff,
							item.target,
							item.source_permanent_id,
							label,
							triggers,
							item.target_card_id,
							item.secondary_target);
						if ((needs_scry_choice(state) || needs_land_fetch(state)) && eidx + 1 < eff_list.size())
						{
							if (needs_scry_choice(state))
							{
								state.pending_scry->after_effects.assign(
									eff_list.begin() + static_cast<std::ptrdiff_t>(eidx + 1),
									eff_list.end());
								state.pending_scry->after_target = item.target;
								state.pending_scry->after_secondary_target = item.secondary_target;
								state.pending_scry->after_source_permanent_id = item.source_permanent_id;
								state.pending_scry->after_source_label = label;
								state.pending_scry->after_target_card_id = item.target_card_id;
							}
							break;
						}
					}
					enqueue_triggers(state, catalog, triggers);
					check_state_based_actions(state, catalog);
					flush_pending_triggers(state, catalog);
					return;
				}

				const std::string label = card_label(catalog, item.card_id) + " equip";
				Permanent* equip = find_permanent(state, item.source_permanent_id);
				Permanent* target_perm = (item.target.kind == TargetKind::permanent)
					? find_permanent(state, item.target.id)
					: nullptr;
				const CardDef* equip_def = (equip != nullptr) ? catalog.find(equip->card_id) : nullptr;
				const CardDef* target_def = (target_perm != nullptr) ? catalog.find(target_perm->card_id) : nullptr;
				const bool ok =
					equip != nullptr &&
					equip->controller == item.controller &&
					equip_def != nullptr &&
					is_equipment_card(*equip_def) &&
					target_perm != nullptr &&
					target_perm->controller == item.controller &&
					target_def != nullptr &&
					target_def->type == CardType::creature;
				if (ok)
				{
					equip->attached_to = target_perm->instance_id;
					append_log(state,
						player_label(item.controller) + " equips " + equip_def->name +
						" to " + target_def->name);
				}
				else
				{
					append_log(state, label + " fizzles");
				}
				check_state_based_actions(state, catalog);
				flush_pending_triggers(state, catalog);
				return;
			}

			const CardDef* def = catalog.find(item.card_id);
			if (def == nullptr)
			{
				move_spell_to_post_stack_zone(state, item);
				return;
			}

			if (def->type == CardType::creature)
			{
				if (!has_slot_for_creature(state, catalog, item.controller))
				{
					append_log(state, def->name + " fizzles (board full)");
					move_spell_to_post_stack_zone(state, item);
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
				++state.total_creatures_summoned[static_cast<std::size_t>(entered_controller)];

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

			if (def->type == CardType::artifact)
			{
				if (!has_slot_for_support(state, catalog, item.controller))
				{
					append_log(state, def->name + " fizzles (support slots full)");
					move_spell_to_post_stack_zone(state, item);
					return;
				}
				Permanent perm;
				perm.instance_id = state.next_instance_id++;
				perm.card_id = item.card_id;
				perm.controller = item.controller;
				perm.tapped = def->enters_tapped;
				perm.summoning_sick = false;
				perm.attached_to = 0;

				const int entered_id = perm.instance_id;
				const std::string entered_card_id = perm.card_id;
				const int entered_controller = perm.controller;
				state.battlefield.push_back(std::move(perm));
				++state.total_creatures_summoned[static_cast<std::size_t>(entered_controller)];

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

			if (def->type == CardType::enchantment)
			{
				if (def->is_aura)
				{
					const SpellEffect target_eff = aura_target_effect(*def);
					if (!is_valid_effect_target(state, catalog, item.controller, target_eff, item.target))
					{
						append_log(state, def->name + " fizzles (invalid target)");
						move_spell_to_post_stack_zone(state, item);
						return;
					}
					Permanent perm;
					perm.instance_id = state.next_instance_id++;
					perm.card_id = item.card_id;
					perm.controller = item.controller;
					perm.tapped = false;
					perm.summoning_sick = false;
					perm.attached_to = item.target.id;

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

				if (!has_slot_for_support(state, catalog, item.controller))
				{
					append_log(state, def->name + " fizzles (support slots full)");
					move_spell_to_post_stack_zone(state, item);
					return;
				}
				Permanent perm;
				perm.instance_id = state.next_instance_id++;
				perm.card_id = item.card_id;
				perm.controller = item.controller;
				perm.tapped = def->enters_tapped;
				perm.summoning_sick = false;
				perm.attached_to = 0;

				const bool entering_is_saga = is_saga(*def);
				const int entered_max_ch = entering_is_saga ? saga_max_chapter(*def) : 0;
				if (entering_is_saga)
				{
					perm.saga_lore_counters = 1;
					perm.saga_final_chapter_queued = false;
				}

				const int entered_id = perm.instance_id;
				const std::string entered_card_id = perm.card_id;
				const int entered_controller = perm.controller;
				const Permanent perm_copy = perm;
				state.battlefield.push_back(std::move(perm));
				++state.total_creatures_summoned[static_cast<std::size_t>(entered_controller)];

				std::vector<TriggerSource> entered;
				entered.push_back(TriggerSource{
					entered_controller,
					entered_card_id,
					entered_id,
					TriggerEvent::when_enters });
				enqueue_triggers(state, catalog, entered);
				if (entering_is_saga)
				{
					if (const SagaChapterDef* ch1 = find_saga_chapter(*def, 1))
					{
						if (state.triggers_queued_this_turn < max_triggers_per_turn)
						{
							++state.triggers_queued_this_turn;
							append_log(state,
								player_label(entered_controller) + " saga chapter 1: " + def->name);
							state.pending_triggers.push_back(make_saga_pending_trigger(perm_copy, *ch1));
							if (1 >= entered_max_ch)
							{
								if (Permanent* live = find_permanent(state, entered_id))
								{
									live->saga_final_chapter_queued = true;
								}
							}
						}
						else if (Permanent* live = find_permanent(state, entered_id))
						{
							live->saga_lore_counters = 0;
							live->saga_final_chapter_queued = false;
						}
					}
				}
				flush_pending_triggers(state, catalog);
				check_state_based_actions(state, catalog);
				return;
			}

			// Sorcery / Instant resolution
			const std::vector<SpellEffect> raw_eff_list = mode_effects(*def, item.chosen_mode);
			std::vector<SpellEffect> eff_list;
			eff_list.reserve(raw_eff_list.size());
			for (const SpellEffect& raw_eff : raw_eff_list)
			{
				eff_list.push_back(apply_x_to_effect(raw_eff, item.chosen_x));
			}
			std::vector<TriggerSource> triggers;
			bool any_targeted_fizzled = false;
			if (!eff_list.empty())
			{
				for (std::size_t eidx = 0; eidx < eff_list.size(); ++eidx)
				{
					if (match_over(state))
					{
						break;
					}
					const SpellEffect& eff = eff_list[eidx];
					if (eff.kind == EffectKind::fight)
					{
						const bool fight_ok =
							item.target.kind == TargetKind::permanent &&
							item.secondary_target.kind == TargetKind::permanent &&
							item.target.id != item.secondary_target.id &&
							[&]() noexcept
							{
								const Permanent* p1 = find_permanent(state, item.target.id);
								const Permanent* p2 = find_permanent(state, item.secondary_target.id);
								const CardDef* d1 = (p1 != nullptr) ? catalog.find(p1->card_id) : nullptr;
								const CardDef* d2 = (p2 != nullptr) ? catalog.find(p2->card_id) : nullptr;
								return p1 != nullptr && p2 != nullptr &&
									p1->controller == item.controller &&
									p2->controller != item.controller &&
									is_targetable_permanent_by(state, catalog, item.controller, *p2) &&
									d1 != nullptr && d1->type == CardType::creature &&
									d2 != nullptr && d2->type == CardType::creature;
							}();
						if (!fight_ok)
						{
							any_targeted_fizzled = true;
							continue;
						}
					}
					else if (effect_requires_target(eff) &&
						!is_valid_effect_target(state, catalog, item.controller, eff, item.target))
					{
						any_targeted_fizzled = true;
						continue;
					}
					execute_effect(
						state,
						catalog,
						item.controller,
						eff,
						item.target,
						0,
						def->name,
						triggers,
						item.target_card_id,
						item.secondary_target);
					if (needs_scry_choice(state) && eidx + 1 < eff_list.size())
					{
						state.pending_scry->after_effects.assign(
							eff_list.begin() + static_cast<std::ptrdiff_t>(eidx + 1),
							eff_list.end());
						state.pending_scry->after_target = item.target;
						state.pending_scry->after_secondary_target = item.secondary_target;
						state.pending_scry->after_source_permanent_id = 0;
						state.pending_scry->after_source_label = def->name;
						state.pending_scry->after_target_card_id = item.target_card_id;
						break;
					}
				}
				if (any_targeted_fizzled && eff_list.size() == 1)
				{
					append_log(state, def->name + " fizzles");
				}
			}

			move_spell_to_post_stack_zone(state, item);
			enqueue_triggers(state, catalog, triggers);
			check_state_based_actions(state, catalog);
			flush_pending_triggers(state, catalog);
		}

		void advance_active_player_sagas(MatchState& state, const CardCatalog& catalog)
		{
			if (match_over(state))
			{
				return;
			}
			std::vector<PendingTrigger> saga_triggers;
			for (Permanent& perm : state.battlefield)
			{
				if (perm.controller != state.active_player)
				{
					continue;
				}
				const CardDef* def = catalog.find(perm.card_id);
				if (def == nullptr || !is_saga(*def))
				{
					continue;
				}
				const int max_ch = saga_max_chapter(*def);
				if (perm.saga_lore_counters >= max_ch)
				{
					continue;
				}
				if (state.triggers_queued_this_turn + static_cast<int>(saga_triggers.size()) >=
					max_triggers_per_turn)
				{
					append_log(state, "Trigger cap reached for turn");
					break;
				}
				++perm.saga_lore_counters;
				if (const SagaChapterDef* ch = find_saga_chapter(*def, perm.saga_lore_counters))
				{
					saga_triggers.push_back(make_saga_pending_trigger(perm, *ch));
					if (perm.saga_lore_counters >= max_ch)
					{
						perm.saga_final_chapter_queued = true;
					}
				}
			}
			if (saga_triggers.empty())
			{
				return;
			}
			std::stable_sort(saga_triggers.begin(), saga_triggers.end(),
				[](const PendingTrigger& a, const PendingTrigger& b) noexcept
				{
					return a.source_permanent_id < b.source_permanent_id;
				});
			for (PendingTrigger& pending : saga_triggers)
			{
				++state.triggers_queued_this_turn;
				append_log(state,
					player_label(pending.controller) + " saga chapter " +
					std::to_string(pending.saga_chapter) + ": " +
					card_label(catalog, pending.source_card_id));
				state.pending_triggers.push_back(std::move(pending));
			}
			flush_pending_triggers(state, catalog, true);
			check_state_based_actions(state, catalog);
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

			std::vector<TriggerSource> upkeep_triggers;
			collect_event_triggers_for_player(
				state, catalog, state.active_player, TriggerEvent::at_upkeep, upkeep_triggers);
			if (!upkeep_triggers.empty())
			{
				state.phase = Phase::upkeep;
				state.priority_player = state.active_player;
				state.consecutive_passes = 0;
				enqueue_triggers(state, catalog, upkeep_triggers);
				flush_pending_triggers(state, catalog);
				return;
			}

			state.phase = Phase::draw;
			perform_draw_step(state, state.active_player);
			if (match_over(state))
			{
				return;
			}

			state.phase = Phase::main_1;
			state.priority_player = state.active_player;
			state.consecutive_passes = 0;
			advance_active_player_sagas(state, catalog);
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

	std::vector<CombatOutcomePreview> preview_combat_outcomes(
		const MatchState& state,
		const CardCatalog& catalog,
		std::span<const int> attackers,
		std::span<const BlockAssignment> blocks)
	{
		std::vector<CombatOutcomePreview> results;
		results.reserve(attackers.size());

		for (const int attacker_id : attackers)
		{
			CombatOutcomePreview preview;
			preview.attacker_id = attacker_id;

			const Permanent* atk = find_permanent(state, attacker_id);
			if (atk == nullptr)
			{
				results.push_back(std::move(preview));
				continue;
			}
			const CardDef* atk_def = catalog.find(atk->card_id);
			if (atk_def == nullptr || atk_def->type != CardType::creature)
			{
				results.push_back(std::move(preview));
				continue;
			}

			struct SimCreature
			{
				const Permanent* perm = nullptr;
				int power = 0;
				int toughness = 0;
				int damage = 0;
				bool dt_marked = false;
				bool first_strike = false;
				bool double_strike = false;
				bool deathtouch = false;
				bool trample = false;
				bool lifelink = false;
				bool indestructible = false;
				bool dealt_fs = false;
				bool dead = false;
			};

			auto make_sim = [&state, &catalog](const Permanent* p)
			{
				SimCreature s;
				s.perm = p;
				s.power = effective_power(state, *p, catalog);
				s.toughness = effective_toughness(state, *p, catalog);
				s.damage = p->damage;
				s.dt_marked = p->dealt_deathtouch_damage;
				const KeywordFlags kw = effective_keywords(state, *p, catalog);
				s.first_strike = kw.has(Keyword::first_strike);
				s.double_strike = kw.has(Keyword::double_strike);
				s.deathtouch = kw.has(Keyword::deathtouch);
				s.trample = kw.has(Keyword::trample);
				s.lifelink = kw.has(Keyword::lifelink);
				s.indestructible = kw.has(Keyword::indestructible);
				return s;
			};

			SimCreature sim_atk = make_sim(atk);
			std::vector<SimCreature> sim_blks;
			for (const BlockAssignment& b : blocks)
			{
				if (b.attacker_id != attacker_id)
				{
					continue;
				}
				const Permanent* blk = find_permanent(state, b.blocker_id);
				if (blk == nullptr)
				{
					continue;
				}
				const CardDef* bdef = catalog.find(blk->card_id);
				if (bdef == nullptr || bdef->type != CardType::creature)
				{
					continue;
				}
				preview.blocker_ids.push_back(blk->instance_id);
				sim_blks.push_back(make_sim(blk));
			}

			const bool was_blocked = !sim_blks.empty();
			bool any_fs = sim_atk.first_strike || sim_atk.double_strike;
			for (const SimCreature& b : sim_blks)
			{
				if (b.first_strike || b.double_strike)
				{
					any_fs = true;
					break;
				}
			}

			auto run_step = [&](bool fs_step)
			{
				auto participates = [fs_step](const SimCreature& c) noexcept
				{
					if (c.dead) return false;
					if (fs_step) return c.first_strike || c.double_strike;
					return c.double_strike || !c.dealt_fs;
				};

				if (participates(sim_atk))
				{
					if (fs_step) sim_atk.dealt_fs = true;
					if (sim_atk.power > 0)
					{
						if (!was_blocked)
						{
							preview.unblocked_damage_to_player += sim_atk.power;
							if (sim_atk.lifelink)
							{
								preview.attacker_lifelink_gain += sim_atk.power;
							}
						}
						else
						{
							std::vector<SimCreature*> alive_blks;
							for (SimCreature& b : sim_blks)
							{
								if (!b.dead) alive_blks.push_back(&b);
							}
							if (alive_blks.empty())
							{
								if (sim_atk.trample)
								{
									preview.trample_damage_to_player += sim_atk.power;
									if (sim_atk.lifelink)
									{
										preview.attacker_lifelink_gain += sim_atk.power;
									}
								}
							}
							else
							{
								int remaining = sim_atk.power;
								for (std::size_t i = 0; i < alive_blks.size() && remaining > 0; ++i)
								{
									SimCreature* b = alive_blks[i];
									const bool is_last = (i + 1 == alive_blks.size());
									const int lethal = sim_atk.deathtouch
										? 1
										: std::max(0, b->toughness - b->damage);
									const int assign = (sim_atk.trample || !is_last)
										? std::min(remaining, lethal)
										: remaining;
									if (assign > 0)
									{
										b->damage += assign;
										if (sim_atk.deathtouch) b->dt_marked = true;
										if (sim_atk.lifelink)
										{
											preview.attacker_lifelink_gain += assign;
										}
										remaining -= assign;
									}
								}
								if (sim_atk.trample && remaining > 0)
								{
									preview.trample_damage_to_player += remaining;
									if (sim_atk.lifelink)
									{
										preview.attacker_lifelink_gain += remaining;
									}
								}
							}
						}
					}
				}

				for (SimCreature& b : sim_blks)
				{
					if (!participates(b))
					{
						continue;
					}
					if (fs_step) b.dealt_fs = true;
					if (b.power > 0 && !sim_atk.dead)
					{
						sim_atk.damage += b.power;
						if (b.deathtouch) sim_atk.dt_marked = true;
						if (b.lifelink)
						{
							preview.blocker_lifelink_gain += b.power;
						}
					}
				}

				auto check_dead = [](SimCreature& c) noexcept
				{
					if (c.dead) return;
					const bool lethal = (c.damage >= c.toughness || c.dt_marked);
					if (c.toughness <= 0 || (lethal && !c.indestructible))
					{
						c.dead = true;
					}
				};
				check_dead(sim_atk);
				for (SimCreature& b : sim_blks)
				{
					check_dead(b);
				}
			};

			if (any_fs)
			{
				run_step(true);
			}
			run_step(false);

			preview.attacker_dies = sim_atk.dead;
			for (const SimCreature& b : sim_blks)
			{
				if (b.dead)
				{
					preview.dead_blocker_ids.push_back(b.perm->instance_id);
				}
			}
			results.push_back(std::move(preview));
		}

		return results;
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

	int effective_power(
		const MatchState& state,
		const Permanent& perm,
		const CardCatalog& catalog) noexcept
	{
		const CardDef* def = catalog.find(perm.card_id);
		if (def == nullptr)
		{
			return 0;
		}
		int power = def->power + perm.plus_one_counters + perm.temp_power;
		if (state.modifier == DuelModifier::emblem_power && def->type == CardType::creature)
		{
			power += 1;
		}
		for (const Permanent& other : state.battlefield)
		{
			const CardDef* odef = catalog.find(other.card_id);
			if (odef == nullptr)
			{
				continue;
			}
			if (other.attached_to == perm.instance_id &&
				(is_equipment_card(*odef) || is_aura_card(*odef)))
			{
				power += odef->grants_power;
			}
			for (const StaticBuffDef& buff : odef->static_buffs)
			{
				if (static_buff_applies(buff, other.controller, other.instance_id, perm, *def))
				{
					power += buff.power_delta;
				}
			}
		}
		return std::max(0, power);
	}

	int effective_toughness(
		const MatchState& state,
		const Permanent& perm,
		const CardCatalog& catalog) noexcept
	{
		const CardDef* def = catalog.find(perm.card_id);
		if (def == nullptr)
		{
			return 0;
		}
		int toughness = def->toughness + perm.plus_one_counters + perm.temp_toughness;
		if (state.modifier == DuelModifier::emblem_power && def->type == CardType::creature)
		{
			toughness += 1;
		}
		for (const Permanent& other : state.battlefield)
		{
			const CardDef* odef = catalog.find(other.card_id);
			if (odef == nullptr)
			{
				continue;
			}
			if (other.attached_to == perm.instance_id &&
				(is_equipment_card(*odef) || is_aura_card(*odef)))
			{
				toughness += odef->grants_toughness;
			}
			for (const StaticBuffDef& buff : odef->static_buffs)
			{
				if (static_buff_applies(buff, other.controller, other.instance_id, perm, *def))
				{
					toughness += buff.toughness_delta;
				}
			}
		}
		return toughness;
	}

	KeywordFlags effective_keywords(
		const MatchState& state,
		const Permanent& perm,
		const CardCatalog& catalog) noexcept
	{
		const CardDef* def = catalog.find(perm.card_id);
		if (def == nullptr)
		{
			return {};
		}
		KeywordFlags keywords = def->keywords;
		for (const Permanent& other : state.battlefield)
		{
			const CardDef* odef = catalog.find(other.card_id);
			if (odef == nullptr)
			{
				continue;
			}
			if (other.attached_to == perm.instance_id &&
				(is_equipment_card(*odef) || is_aura_card(*odef)))
			{
				keywords.bits |= odef->grants_keywords.bits;
			}
			for (const StaticBuffDef& buff : odef->static_buffs)
			{
				if (static_buff_applies(buff, other.controller, other.instance_id, perm, *def))
				{
					keywords.bits |= buff.keywords.bits;
				}
			}
		}
		return keywords;
	}

	int effective_ward_cost(
		const MatchState&,
		const Permanent& perm,
		const CardCatalog& catalog) noexcept
	{
		const CardDef* def = catalog.find(perm.card_id);
		if (def == nullptr || def->ward_cost <= 0)
		{
			return 0;
		}
		return def->ward_cost;
	}

	ManaCost effective_cast_cost(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		const CardDef& card,
		const Target& target,
		const Target& secondary_target) noexcept
	{
		ManaCost total = card.cost;
		auto add_ward_for = [&](const Target& t) noexcept
		{
			if (t.kind != TargetKind::permanent)
			{
				return;
			}
			const Permanent* perm = find_permanent(state, t.id);
			if (perm == nullptr || perm->controller == player)
			{
				return;
			}
			total.generic += effective_ward_cost(state, *perm, catalog);
		};
		add_ward_for(target);
		if (secondary_target != target)
		{
			add_ward_for(secondary_target);
		}
		return total;
	}

	ManaCost effective_ability_cost(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		const ActivatedAbilityDef& ability,
		const Target& target) noexcept
	{
		ManaCost total = ability.mana_cost;
		if (target.kind == TargetKind::permanent)
		{
			const Permanent* perm = find_permanent(state, target.id);
			if (perm != nullptr && perm->controller != player)
			{
				total.generic += effective_ward_cost(state, *perm, catalog);
			}
		}
		return total;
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

	int occupied_support_slots(
		const MatchState& state,
		const CardCatalog& catalog,
		int player) noexcept
	{
		if (player < 0 || player > 1)
		{
			return 0;
		}
		int slots = 0;
		for (const Permanent& perm : state.battlefield)
		{
			if (perm.controller != player || perm.attached_to != 0)
			{
				continue;
			}
			const CardDef* def = catalog.find(perm.card_id);
			if (def != nullptr && is_support_card(*def))
			{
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

	bool has_slot_for_support(
		const MatchState& state,
		const CardCatalog& catalog,
		int player) noexcept
	{
		if (player < 0 || player > 1)
		{
			return false;
		}
		return occupied_support_slots(state, catalog, player) < state.max_support_slots;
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

	bool needs_scry_choice(const MatchState& state) noexcept
	{
		return !match_over(state) &&
			state.pending_scry.has_value() &&
			!state.pending_scry->cards.empty();
	}

	bool needs_forced_discard(const MatchState& state) noexcept
	{
		if (match_over(state) || !state.pending_discard.has_value())
		{
			return false;
		}
		const int p = state.pending_discard->player;
		return state.pending_discard->remaining > 0 &&
			(p == 0 || p == 1) &&
			!state.players[static_cast<std::size_t>(p)].hand.empty();
	}

	bool needs_forced_sacrifice(const MatchState& state) noexcept
	{
		if (match_over(state) || !state.pending_sacrifice.has_value())
		{
			return false;
		}
		const int p = state.pending_sacrifice->player;
		if (state.pending_sacrifice->remaining <= 0 || (p != 0 && p != 1))
		{
			return false;
		}
		for (const Permanent& perm : state.battlefield)
		{
			if (perm.controller == p)
			{
				return true;
			}
		}
		return false;
	}

	bool needs_land_fetch(const MatchState& state) noexcept
	{
		if (match_over(state) || !state.pending_land_fetch.has_value())
		{
			return false;
		}
		const int p = state.pending_land_fetch->player;
		return (p == 0 || p == 1) && !state.pending_land_fetch->available_colors.empty();
	}

	bool resolve_scry_choice(
		MatchState& state,
		const CardCatalog& catalog,
		int player,
		bool put_on_bottom)
	{
		validate_player_index(player);
		if (!needs_scry_choice(state) || state.pending_scry->player != player)
		{
			return false;
		}
		std::string card_id = std::move(state.pending_scry->cards.front());
		state.pending_scry->cards.erase(state.pending_scry->cards.begin());
		auto& lib = state.players[static_cast<std::size_t>(player)].library;
		if (put_on_bottom)
		{
			lib.insert(lib.begin(), std::move(card_id));
		}
		else
		{
			lib.push_back(std::move(card_id));
		}
		if (state.pending_scry->cards.empty())
		{
			PendingScry completed = std::move(*state.pending_scry);
			state.pending_scry.reset();
			if (!completed.after_effects.empty())
			{
				std::vector<TriggerSource> triggers;
				for (std::size_t eidx = 0; eidx < completed.after_effects.size(); ++eidx)
				{
					if (match_over(state))
					{
						break;
					}
					const SpellEffect& eff = completed.after_effects[eidx];
					if (effect_requires_target(eff) &&
						!is_valid_effect_target(state, catalog, player, eff, completed.after_target))
					{
						continue;
					}
					execute_effect(
						state,
						catalog,
						player,
						eff,
						completed.after_target,
						completed.after_source_permanent_id,
						completed.after_source_label,
						triggers,
						completed.after_target_card_id,
						completed.after_secondary_target);
					if (needs_scry_choice(state) && eidx + 1 < completed.after_effects.size())
					{
						state.pending_scry->after_effects.assign(
							completed.after_effects.begin() + static_cast<std::ptrdiff_t>(eidx + 1),
							completed.after_effects.end());
						state.pending_scry->after_target = completed.after_target;
						state.pending_scry->after_secondary_target = completed.after_secondary_target;
						state.pending_scry->after_source_permanent_id = completed.after_source_permanent_id;
						state.pending_scry->after_source_label = completed.after_source_label;
						state.pending_scry->after_target_card_id = completed.after_target_card_id;
						break;
					}
				}
				enqueue_triggers(state, catalog, triggers);
				check_state_based_actions(state, catalog);
				flush_pending_triggers(state, catalog);
			}
		}
		return true;
	}

	bool resolve_forced_discard(
		MatchState& state,
		const CardCatalog&,
		int player,
		std::size_t hand_index)
	{
		validate_player_index(player);
		if (!needs_forced_discard(state) || state.pending_discard->player != player)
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
		--state.pending_discard->remaining;
		if (state.pending_discard->remaining <= 0 || current.hand.empty())
		{
			state.pending_discard.reset();
		}
		return true;
	}

	bool resolve_forced_sacrifice(
		MatchState& state,
		const CardCatalog& catalog,
		int player,
		int permanent_id)
	{
		validate_player_index(player);
		if (!needs_forced_sacrifice(state) || state.pending_sacrifice->player != player)
		{
			return false;
		}
		auto it = std::find_if(
			state.battlefield.begin(),
			state.battlefield.end(),
			[player, permanent_id](const Permanent& p)
			{
				return p.instance_id == permanent_id && p.controller == player;
			});
		if (it == state.battlefield.end())
		{
			return false;
		}
		const CardDef* pdef = catalog.find(it->card_id);
		if (pdef == nullptr || pdef->type != CardType::creature)
		{
			return false;
		}

		std::vector<TriggerSource> triggers;
		collect_any_creature_dies_triggers(state, catalog, triggers);
		TriggerSource died;
		died.controller = it->controller;
		died.card_id = it->card_id;
		died.instance_id = it->instance_id;
		died.event = TriggerEvent::when_dies;
		append_log(state, player_label(player) + " sacrifices " + pdef->name);
		if (!it->is_token)
		{
			state.players[static_cast<std::size_t>(player)].graveyard.push_back(
				std::move(it->card_id));
		}
		state.battlefield.erase(it);
		triggers.push_back(std::move(died));

		--state.pending_sacrifice->remaining;
		bool has_more_creatures = false;
		for (const Permanent& perm : state.battlefield)
		{
			if (perm.controller == player)
			{
				const CardDef* cdef = catalog.find(perm.card_id);
				if (cdef != nullptr && cdef->type == CardType::creature)
				{
					has_more_creatures = true;
					break;
				}
			}
		}
		if (state.pending_sacrifice->remaining <= 0 || !has_more_creatures)
		{
			state.pending_sacrifice.reset();
		}

		enqueue_triggers(state, catalog, triggers);
		check_state_based_actions(state, catalog);
		flush_pending_triggers(state, catalog);
		return true;
	}

	bool resolve_land_fetch(
		MatchState& state,
		const CardCatalog& catalog,
		int player,
		ManaColor color)
	{
		validate_player_index(player);
		if (!needs_land_fetch(state) || state.pending_land_fetch->player != player)
		{
			return false;
		}
		const auto& avail = state.pending_land_fetch->available_colors;
		if (std::find(avail.begin(), avail.end(), color) == avail.end())
		{
			return false;
		}
		PlayerState& ps = state.players[static_cast<std::size_t>(player)];
		for (std::size_t i = ps.library.size(); i > 0; --i)
		{
			const CardDef* ldef = catalog.find(ps.library[i - 1]);
			if (ldef != nullptr && is_basic_land_card(*ldef) &&
				card_produces_color(*ldef, color))
			{
				Permanent land;
				land.instance_id = state.next_instance_id++;
				land.card_id = std::move(ps.library[i - 1]);
				land.controller = player;
				land.tapped = true;
				land.summoning_sick = false;
				const std::string lname = ldef->name;
				ps.library.erase(ps.library.begin() + static_cast<std::ptrdiff_t>(i - 1));
				state.battlefield.push_back(std::move(land));
				shuffle_deck(ps.library, state.rng_state);
				state.pending_land_fetch.reset();
				append_log(state, player_label(player) + " fetches " + lname + " (tapped)");
				return true;
			}
		}
		return false;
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
		const KeywordFlags kw = effective_keywords(state, perm, catalog);
		if (kw.has(Keyword::defender) || kw.has(Keyword::cant_attack))
		{
			return false;
		}
		if (perm.summoning_sick && !kw.has(Keyword::haste))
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
		const KeywordFlags atk_kw = effective_keywords(state, attacker, catalog);
		const KeywordFlags blk_kw = effective_keywords(state, blocker, catalog);
		if (blk_kw.has(Keyword::cant_block))
		{
			return false;
		}
		if (atk_kw.has(Keyword::flying) &&
			!blk_kw.has(Keyword::flying) &&
			!blk_kw.has(Keyword::reach))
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
		case EffectKind::exile_creature:
		case EffectKind::counter_spell:
		case EffectKind::bounce_creature:
		case EffectKind::destroy_support:
		case EffectKind::reanimate_creature:
		case EffectKind::return_from_graveyard:
		case EffectKind::fight:
			return true;
		case EffectKind::none:
		case EffectKind::draw_cards:
		case EffectKind::gain_life:
		case EffectKind::create_tokens:
		case EffectKind::deal_damage_all:
		case EffectKind::destroy_all_creatures:
		case EffectKind::scry:
		case EffectKind::mill:
		case EffectKind::discard_opponent:
		case EffectKind::add_mana:
		case EffectKind::opponent_sacrifices:
		case EffectKind::drain_life:
		case EffectKind::fetch_basic_land:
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

		if (effect.kind == EffectKind::counter_spell)
		{
			if (target.kind != TargetKind::stack_item)
			{
				return false;
			}
			for (const StackItem& item : state.stack)
			{
				if (item.stack_id == target.id && item.kind == StackItemKind::spell)
				{
					return true;
				}
			}
			return false;
		}

		if (effect.kind == EffectKind::reanimate_creature ||
			effect.kind == EffectKind::return_from_graveyard)
		{
			if (target.kind != TargetKind::graveyard_card || target.id < 0)
			{
				return false;
			}
			const auto& gy = state.players[static_cast<std::size_t>(controller)].graveyard;
			if (static_cast<std::size_t>(target.id) >= gy.size())
			{
				return false;
			}
			if (effect.kind == EffectKind::reanimate_creature)
			{
				const CardDef* def = catalog.find(gy[static_cast<std::size_t>(target.id)]);
				return def != nullptr && def->type == CardType::creature;
			}
			return true;
		}

		if (effect.kind == EffectKind::destroy_support)
		{
			if (target.kind != TargetKind::permanent)
			{
				return false;
			}
			const Permanent* perm = find_permanent(state, target.id);
			if (perm == nullptr || !is_targetable_permanent_by(state, catalog, controller, *perm))
			{
				return false;
			}
			const CardDef* perm_def = catalog.find(perm->card_id);
			return perm_def != nullptr && is_support_card(*perm_def);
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
				if (perm == nullptr || !is_targetable_permanent_by(state, catalog, controller, *perm))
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
				if (perm == nullptr || !is_targetable_permanent_by(state, catalog, controller, *perm))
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

		if (effect.kind == EffectKind::counter_spell)
		{
			for (const StackItem& item : state.stack)
			{
				if (item.kind == StackItemKind::spell)
				{
					targets.push_back(Target{ TargetKind::stack_item, item.stack_id });
				}
			}
			return targets;
		}

		if (effect.kind == EffectKind::reanimate_creature ||
			effect.kind == EffectKind::return_from_graveyard)
		{
			const auto& gy = state.players[static_cast<std::size_t>(controller)].graveyard;
			for (std::size_t i = 0; i < gy.size(); ++i)
			{
				if (effect.kind == EffectKind::reanimate_creature)
				{
					const CardDef* def = catalog.find(gy[i]);
					if (def == nullptr || def->type != CardType::creature)
					{
						continue;
					}
				}
				targets.push_back(Target{ TargetKind::graveyard_card, static_cast<int>(i) });
			}
			return targets;
		}

		if (effect.kind == EffectKind::destroy_support)
		{
			for (const Permanent& perm : state.battlefield)
			{
				if (!is_targetable_permanent_by(state, catalog, controller, perm))
				{
					continue;
				}
				const CardDef* def = catalog.find(perm.card_id);
				if (def != nullptr && is_support_card(*def))
				{
					targets.push_back(Target{ TargetKind::permanent, perm.instance_id });
				}
			}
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
			if (!is_targetable_permanent_by(state, catalog, controller, perm))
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
		if (is_aura_card(card))
		{
			return is_valid_effect_target(
				state, catalog, controller, aura_target_effect(card), target);
		}
		if (spell_requires_secondary_target(card))
		{
			if (target.kind != TargetKind::permanent)
			{
				return false;
			}
			const Permanent* perm = find_permanent(state, target.id);
			if (perm == nullptr || perm->controller != controller)
			{
				return false;
			}
			const CardDef* perm_def = catalog.find(perm->card_id);
			return perm_def != nullptr && perm_def->type == CardType::creature;
		}
		const SpellEffect* primary = primary_targeted_effect(card.effect, card.effects);
		if (primary == nullptr)
		{
			return target.kind == TargetKind::none;
		}
		return is_valid_effect_target(state, catalog, controller, *primary, target);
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
		if (is_aura_card(card))
		{
			return legal_targets_for_effect(
				state, catalog, controller, aura_target_effect(card));
		}
		if (spell_requires_secondary_target(card))
		{
			std::vector<Target> targets;
			for (const Permanent& perm : state.battlefield)
			{
				if (perm.controller != controller)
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
		const SpellEffect* primary = primary_targeted_effect(card.effect, card.effects);
		if (primary == nullptr)
		{
			return {};
		}
		return legal_targets_for_effect(state, catalog, controller, *primary);
	}

	bool spell_requires_secondary_target(const CardDef& card) noexcept
	{
		return (card.type == CardType::sorcery || card.type == CardType::instant) &&
			card_effects_contain_fight(card);
	}

	bool is_valid_secondary_target(
		const MatchState& state,
		const CardCatalog& catalog,
		int controller,
		const CardDef& card,
		const Target& primary_target,
		const Target& secondary_target) noexcept
	{
		if (!spell_requires_secondary_target(card))
		{
			return secondary_target.kind == TargetKind::none;
		}
		if (!is_valid_target(state, catalog, controller, card, primary_target))
		{
			return false;
		}
		if (secondary_target.kind != TargetKind::permanent || secondary_target.id == primary_target.id)
		{
			return false;
		}
		const Permanent* perm = find_permanent(state, secondary_target.id);
		if (perm == nullptr || perm->controller == controller)
		{
			return false;
		}
		if (!is_targetable_permanent_by(state, catalog, controller, *perm))
		{
			return false;
		}
		const CardDef* perm_def = catalog.find(perm->card_id);
		return perm_def != nullptr && perm_def->type == CardType::creature;
	}

	std::vector<Target> legal_secondary_targets_for_card(
		const MatchState& state,
		const CardCatalog& catalog,
		int controller,
		const CardDef& card,
		const Target& primary_target)
	{
		std::vector<Target> targets;
		if (!spell_requires_secondary_target(card))
		{
			return targets;
		}
		if (!is_valid_target(state, catalog, controller, card, primary_target))
		{
			return targets;
		}
		for (const Permanent& perm : state.battlefield)
		{
			if (perm.controller == controller || perm.instance_id == primary_target.id)
			{
				continue;
			}
			if (!is_targetable_permanent_by(state, catalog, controller, perm))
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

	std::vector<Target> legal_targets_for_pending_trigger(
		const MatchState& state,
		const CardCatalog& catalog,
		const PendingTrigger& trigger)
	{
		std::vector<Target> targets =
			legal_targets_for_effect(state, catalog, trigger.controller, trigger.effect);
		if (trigger.effect.kind == EffectKind::fight && trigger.source_permanent_id > 0)
		{
			targets.erase(
				std::remove_if(targets.begin(), targets.end(),
					[src = trigger.source_permanent_id](const Target& t) noexcept
					{
						return t.kind == TargetKind::permanent && t.id == src;
					}),
				targets.end());
		}
		return targets;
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
		item.saga_chapter = front.saga_chapter;
		item.extra_effects = front.extra_effects;
		if (item.saga_chapter > 0)
		{
			++state.total_saga_chapters[static_cast<std::size_t>(item.controller)];
		}
		state.stack.push_back(std::move(item));
		state.pending_triggers.erase(state.pending_triggers.begin());

		flush_pending_triggers(state, catalog, true);
		if (!match_over(state))
		{
			check_state_based_actions(state, catalog);
		}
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
				permanent.activated_mask_this_turn = 0;
			}
		}
		state.players[static_cast<std::size_t>(player)].lands_played_this_turn = 0;
	}

	bool tap_land_for_mana(
		MatchState& state,
		const CardCatalog& catalog,
		int player,
		int permanent_id,
		std::optional<ManaColor> chosen_color)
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
		if (def == nullptr || def->type != CardType::land)
		{
			return false;
		}
		const std::vector<ManaColor> colors = card_mana_colors(*def);
		if (colors.empty())
		{
			return false;
		}

		ManaColor color_to_add = colors.front();
		if (chosen_color.has_value())
		{
			if (!card_produces_color(*def, *chosen_color))
			{
				return false;
			}
			color_to_add = *chosen_color;
		}

		perm->tapped = true;
		PlayerState& current = state.players[static_cast<std::size_t>(player)];
		current.mana_pool.add(color_to_add, 1);
		current.manual_tapped_lands.push_back(permanent_id);
		current.manual_tapped_colors.push_back(color_to_add);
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
		std::optional<ManaColor> recorded_color;
		if (current.manual_tapped_colors.size() == current.manual_tapped_lands.size())
		{
			recorded_color = current.manual_tapped_colors.back();
		}
		Permanent* perm = find_permanent(state, land_id);
		if (perm == nullptr || perm->controller != player || !perm->tapped)
		{
			current.manual_tapped_lands.pop_back();
			if (recorded_color.has_value())
			{
				current.manual_tapped_colors.pop_back();
			}
			return false;
		}
		const CardDef* def = catalog.find(perm->card_id);
		if (def == nullptr || def->type != CardType::land)
		{
			current.manual_tapped_lands.pop_back();
			if (recorded_color.has_value())
			{
				current.manual_tapped_colors.pop_back();
			}
			return false;
		}
		const std::vector<ManaColor> colors = card_mana_colors(*def);
		if (colors.empty())
		{
			current.manual_tapped_lands.pop_back();
			if (recorded_color.has_value())
			{
				current.manual_tapped_colors.pop_back();
			}
			return false;
		}
		ManaColor undo_color = recorded_color.value_or(colors.front());
		std::size_t idx = color_index(undo_color);
		if (current.mana_pool.colored[idx] <= 0)
		{
			return false;
		}

		--current.mana_pool.colored[idx];
		perm->tapped = false;
		current.manual_tapped_lands.pop_back();
		if (recorded_color.has_value())
		{
			current.manual_tapped_colors.pop_back();
		}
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
		const auto detailed = plan_auto_tap_detailed(state, catalog, player, cost);
		if (!detailed.has_value())
		{
			return std::nullopt;
		}
		std::vector<int> ids;
		ids.reserve(detailed->size());
		for (const PlannedLandTap& tap : *detailed)
		{
			ids.push_back(tap.instance_id);
		}
		return ids;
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
		if (current.lands_played_this_turn >= max_lands_per_turn(state) || hand_index >= current.hand.size())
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
		if (current.lands_played_this_turn >= max_lands_per_turn(state))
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
		land.tapped = def.enters_tapped;
		land.summoning_sick = false;
		state.battlefield.push_back(std::move(land));

		current.hand.erase(current.hand.begin() + static_cast<std::ptrdiff_t>(hand_index));
		++current.lands_played_this_turn;
		state.consecutive_passes = 0;
		append_log(state, player_label(player) + " plays " + def.name);
		return true;
	}

	std::vector<Target> legal_targets_for_mode(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		const CardDef& def,
		int mode_index)
	{
		if (player < 0 || player > 1 ||
			mode_index < 0 ||
			static_cast<std::size_t>(mode_index) >= def.modal_options.size())
		{
			return {};
		}
		const std::vector<SpellEffect> eff_list = mode_effects(def, mode_index);
		if (effects_contain_fight(eff_list))
		{
			std::vector<Target> targets;
			for (const Permanent& perm : state.battlefield)
			{
				if (perm.controller != player)
				{
					continue;
				}
				const CardDef* pdef = catalog.find(perm.card_id);
				if (pdef != nullptr && pdef->type == CardType::creature)
				{
					targets.push_back(Target{ TargetKind::permanent, perm.instance_id });
				}
			}
			return targets;
		}
		const SpellEffect* primary = primary_targeted_effect_in_list(eff_list);
		if (primary == nullptr)
		{
			return {};
		}
		return legal_targets_for_effect(state, catalog, player, *primary);
	}

	int max_affordable_x(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		std::size_t hand_index,
		const Target& target,
		bool is_flashback) noexcept
	{
		if (player < 0 || player > 1)
		{
			return 0;
		}
		const PlayerState& current = state.players[static_cast<std::size_t>(player)];
		const auto& zone = is_flashback ? current.graveyard : current.hand;
		if (hand_index >= zone.size())
		{
			return 0;
		}
		const CardDef* def = catalog.find(zone[hand_index]);
		if (def == nullptr || !def->has_x_cost)
		{
			return 0;
		}
		if (is_flashback && !def->flashback_cost.has_value())
		{
			return 0;
		}

		ManaCost base_cost = is_flashback ? *def->flashback_cost : def->cost;
		if (target.kind == TargetKind::permanent)
		{
			const Permanent* perm = find_permanent(state, target.id);
			if (perm != nullptr && perm->controller != player)
			{
				base_cost.generic += effective_ward_cost(state, *perm, catalog);
			}
		}

		int total_avail = current.mana_pool.total();
		for (const Permanent& perm : state.battlefield)
		{
			if (perm.controller != player || perm.tapped)
			{
				continue;
			}
			const CardDef* ldef = catalog.find(perm.card_id);
			if (ldef != nullptr && ldef->type == CardType::land && !card_mana_colors(*ldef).empty())
			{
				++total_avail;
			}
		}
		const int base_total = base_cost.total();
		if (total_avail < base_total)
		{
			return 0;
		}
		for (int x = total_avail - base_total; x >= 0; --x)
		{
			ManaCost trial = base_cost;
			trial.generic += x;
			if (plan_auto_tap_detailed(state, catalog, player, trial).has_value())
			{
				return x;
			}
		}
		return 0;
	}

	namespace
	{
		ManaCost effective_cast_cost_with_base(
			const MatchState& state,
			const CardCatalog& catalog,
			int player,
			const ManaCost& base_cost,
			const Target& target,
			const Target& secondary_target,
			int chosen_x) noexcept
		{
			ManaCost total = base_cost;
			auto add_ward_for = [&](const Target& t) noexcept
			{
				if (t.kind != TargetKind::permanent)
				{
					return;
				}
				const Permanent* perm = find_permanent(state, t.id);
				if (perm == nullptr || perm->controller == player)
				{
					return;
				}
				total.generic += effective_ward_cost(state, *perm, catalog);
			};
			add_ward_for(target);
			if (secondary_target != target)
			{
				add_ward_for(secondary_target);
			}
			if (chosen_x > 0)
			{
				total.generic += chosen_x;
			}
			return total;
		}

		bool can_cast_effect_list_with_base(
			const MatchState& state,
			const CardCatalog& catalog,
			int player,
			const ManaCost& base_cost,
			const std::vector<SpellEffect>& eff_list) noexcept
		{
			for (const SpellEffect& eff : eff_list)
			{
				if (eff.kind == EffectKind::create_tokens &&
					!has_slot_for_token(state, catalog, player, eff.token_card_id))
				{
					return false;
				}
			}

			if (effects_contain_fight(eff_list))
			{
				std::vector<Target> primaries;
				for (const Permanent& perm : state.battlefield)
				{
					if (perm.controller != player)
					{
						continue;
					}
					const CardDef* pdef = catalog.find(perm.card_id);
					if (pdef != nullptr && pdef->type == CardType::creature)
					{
						primaries.push_back(Target{ TargetKind::permanent, perm.instance_id });
					}
				}
				for (const Target& t1 : primaries)
				{
					for (const Permanent& perm : state.battlefield)
					{
						if (perm.controller == player || perm.instance_id == t1.id)
						{
							continue;
						}
						if (!is_targetable_permanent_by(state, catalog, player, perm))
						{
							continue;
						}
						const CardDef* pdef = catalog.find(perm.card_id);
						if (pdef == nullptr || pdef->type != CardType::creature)
						{
							continue;
						}
						const Target t2{ TargetKind::permanent, perm.instance_id };
						const ManaCost total =
							effective_cast_cost_with_base(state, catalog, player, base_cost, t1, t2, 0);
						if (plan_auto_tap_detailed(state, catalog, player, total).has_value())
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
				if (!has_legal_effect_target(state, catalog, player, *primary))
				{
					return false;
				}
				const std::vector<Target> targets =
					legal_targets_for_effect(state, catalog, player, *primary);
				for (const Target& t : targets)
				{
					const ManaCost total =
						effective_cast_cost_with_base(state, catalog, player, base_cost, t, {}, 0);
					if (plan_auto_tap_detailed(state, catalog, player, total).has_value())
					{
						return true;
					}
				}
				return false;
			}
			return plan_auto_tap_detailed(state, catalog, player, base_cost).has_value();
		}

		bool can_cast_card_from_zone(
			const MatchState& state,
			const CardCatalog& catalog,
			int player,
			std::size_t zone_index,
			bool is_flashback) noexcept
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
			const auto& zone = is_flashback ? current.graveyard : current.hand;
			if (zone_index >= zone.size())
			{
				return false;
			}
			const CardDef* def = catalog.find(zone[zone_index]);
			if (def == nullptr || def->type == CardType::land)
			{
				return false;
			}
			if (is_flashback && !def->flashback_cost.has_value())
			{
				return false;
			}
			const ManaCost& base_cost = is_flashback ? *def->flashback_cost : def->cost;

			const bool is_instant_speed =
				def->type == CardType::instant || def->keywords.has(Keyword::flash);
			if (!is_instant_speed)
			{
				if (state.active_player != player ||
					!state.stack.empty() ||
					(state.phase != Phase::main_1 && state.phase != Phase::main_2))
				{
					return false;
				}
			}

			if (!can_pay_additional_cost(state, catalog, player, *def, is_flashback))
			{
				return false;
			}

			if (def->type == CardType::creature && !has_slot_for_creature(state, catalog, player))
			{
				return false;
			}
			if ((def->type == CardType::artifact ||
				(def->type == CardType::enchantment && !def->is_aura)) &&
				!has_slot_for_support(state, catalog, player))
			{
				return false;
			}

			if (is_aura_card(*def))
			{
				const SpellEffect aura_eff = aura_target_effect(*def);
				if (!has_legal_effect_target(state, catalog, player, aura_eff))
				{
					return false;
				}
				const std::vector<Target> targets =
					legal_targets_for_effect(state, catalog, player, aura_eff);
				for (const Target& t : targets)
				{
					const ManaCost total =
						effective_cast_cost_with_base(state, catalog, player, base_cost, t, {}, 0);
					if (plan_auto_tap_detailed(state, catalog, player, total).has_value())
					{
						return true;
					}
				}
				return false;
			}

			if (def->type == CardType::sorcery || def->type == CardType::instant)
			{
				if (!def->modal_options.empty())
				{
					for (std::size_t m = 0; m < def->modal_options.size(); ++m)
					{
						const std::vector<SpellEffect> eff_list =
							mode_effects(*def, static_cast<int>(m));
						if (can_cast_effect_list_with_base(state, catalog, player, base_cost, eff_list))
						{
							return true;
						}
					}
					return false;
				}
				const std::vector<SpellEffect> eff_list = resolved_effects(def->effect, def->effects);
				return can_cast_effect_list_with_base(state, catalog, player, base_cost, eff_list);
			}

			return plan_auto_tap_detailed(state, catalog, player, base_cost).has_value();
		}

		bool cast_spell_from_zone(
			MatchState& state,
			const CardCatalog& catalog,
			int player,
			std::size_t zone_index,
			bool is_flashback,
			const CastOptions& options)
		{
			validate_player_index(player);
			if (!can_cast_card_from_zone(state, catalog, player, zone_index, is_flashback))
			{
				return false;
			}

			PlayerState& current = state.players[static_cast<std::size_t>(player)];
			const auto& zone = is_flashback ? current.graveyard : current.hand;
			const CardDef* def = catalog.find(zone[zone_index]);
			if (def == nullptr)
			{
				return false;
			}

			// Validate X cost choice.
			if (options.chosen_x < 0 || (options.chosen_x > 0 && !def->has_x_cost))
			{
				return false;
			}

			// Validate modal choice & targets.
			if (!def->modal_options.empty())
			{
				if (options.chosen_mode < 0 ||
					static_cast<std::size_t>(options.chosen_mode) >= def->modal_options.size())
				{
					return false;
				}
				const std::vector<SpellEffect> eff_list = mode_effects(*def, options.chosen_mode);
				for (const SpellEffect& eff : eff_list)
				{
					if (eff.kind == EffectKind::create_tokens &&
						!has_slot_for_token(state, catalog, player, eff.token_card_id))
					{
						return false;
					}
				}
				if (effects_contain_fight(eff_list))
				{
					if (options.target.kind != TargetKind::permanent ||
						options.secondary_target.kind != TargetKind::permanent ||
						options.target.id == options.secondary_target.id)
					{
						return false;
					}
					const Permanent* p1 = find_permanent(state, options.target.id);
					const Permanent* p2 = find_permanent(state, options.secondary_target.id);
					const CardDef* d1 = (p1 != nullptr) ? catalog.find(p1->card_id) : nullptr;
					const CardDef* d2 = (p2 != nullptr) ? catalog.find(p2->card_id) : nullptr;
					if (p1 == nullptr || p2 == nullptr ||
						p1->controller != player || p2->controller == player ||
						!is_targetable_permanent_by(state, catalog, player, *p2) ||
						d1 == nullptr || d1->type != CardType::creature ||
						d2 == nullptr || d2->type != CardType::creature)
					{
						return false;
					}
				}
				else
				{
					const SpellEffect* primary = primary_targeted_effect_in_list(eff_list);
					if (primary != nullptr && effect_requires_target(*primary))
					{
						if (!is_valid_effect_target(state, catalog, player, *primary, options.target) ||
							options.secondary_target.kind != TargetKind::none)
						{
							return false;
						}
					}
					else if (options.target.kind != TargetKind::none ||
						options.secondary_target.kind != TargetKind::none)
					{
						return false;
					}
				}
			}
			else
			{
				if (options.chosen_mode != -1)
				{
					return false;
				}
				if (spell_requires_secondary_target(*def))
				{
					if (!is_valid_secondary_target(
						state, catalog, player, *def, options.target, options.secondary_target))
					{
						return false;
					}
				}
				else
				{
					if (!is_valid_target(state, catalog, player, *def, options.target) ||
						options.secondary_target.kind != TargetKind::none)
					{
						return false;
					}
				}
			}

			// Validate additional cost BEFORE mutating anything.
			if (!validate_additional_cost_options(
				state, catalog, player, *def, zone_index, is_flashback, options))
			{
				return false;
			}

			// Compute total mana cost and verify auto-tap + pool payment BEFORE mutating anything.
			const ManaCost& base_cost = is_flashback ? *def->flashback_cost : def->cost;
			const ManaCost total_cost = effective_cast_cost_with_base(
				state, catalog, player, base_cost, options.target, options.secondary_target, options.chosen_x);
			const auto tap_plan = plan_auto_tap_detailed(state, catalog, player, total_cost);
			if (!tap_plan.has_value())
			{
				return false;
			}

			ManaPool sim_pool = current.mana_pool;
			for (const PlannedLandTap& tap : *tap_plan)
			{
				const Permanent* land = find_permanent(state, tap.instance_id);
				if (land != nullptr && !land->tapped)
				{
					const CardDef* land_def = catalog.find(land->card_id);
					if (land_def != nullptr && card_produces_color(*land_def, tap.color))
					{
						sim_pool.add(tap.color, 1);
					}
				}
			}
			if (!sim_pool.can_pay(total_cost))
			{
				return false;
			}

			// Capture target_card_id BEFORE moving/erasing from graveyard.
			std::string target_card_id;
			if (options.target.kind == TargetKind::graveyard_card &&
				options.target.id >= 0 &&
				static_cast<std::size_t>(options.target.id) < current.graveyard.size())
			{
				target_card_id = current.graveyard[static_cast<std::size_t>(options.target.id)];
			}

			// Capture spell card id before mutating hand/graveyard.
			std::string spell_card_id = zone[zone_index];
			const std::string spell_name = def->name;
			const CardType spell_type = def->type;
			const AdditionalCostDef add_cost = def->additional_cost;

			// Now commit mana taps and payment.
			for (const PlannedLandTap& tap : *tap_plan)
			{
				Permanent* land = find_permanent(state, tap.instance_id);
				if (land != nullptr && !land->tapped)
				{
					const CardDef* land_def = catalog.find(land->card_id);
					if (land_def != nullptr && card_produces_color(*land_def, tap.color))
					{
						land->tapped = true;
						current.mana_pool.add(tap.color, 1);
					}
				}
			}
			(void)current.mana_pool.pay(total_cost);
			current.manual_tapped_lands.clear();
			current.manual_tapped_colors.clear();

			// Remove spell from its source zone and pay additional discard cost if required.
			if (is_flashback)
			{
				current.graveyard.erase(
					current.graveyard.begin() + static_cast<std::ptrdiff_t>(zone_index));
			}
			if (add_cost.kind == AdditionalCostKind::discard_card)
			{
				const int req = std::max(1, add_cost.count);
				std::vector<std::size_t> discard_indices;
				discard_indices.push_back(*options.additional_cost_hand_index);
				for (std::size_t i = 0;
					i < current.hand.size() && static_cast<int>(discard_indices.size()) < req;
					++i)
				{
					if ((!is_flashback && i == zone_index) ||
						i == *options.additional_cost_hand_index)
					{
						continue;
					}
					discard_indices.push_back(i);
				}
				std::vector<std::size_t> to_erase = discard_indices;
				if (!is_flashback)
				{
					to_erase.push_back(zone_index);
				}
				std::sort(to_erase.begin(), to_erase.end(), std::greater<std::size_t>());
				for (const std::size_t idx : to_erase)
				{
					const bool is_discard =
						std::find(discard_indices.begin(), discard_indices.end(), idx) != discard_indices.end();
					if (is_discard)
					{
						append_log(state,
							player_label(player) + " discards " + card_label(catalog, current.hand[idx]) +
							" (cost)");
						current.graveyard.push_back(std::move(current.hand[idx]));
					}
					current.hand.erase(current.hand.begin() + static_cast<std::ptrdiff_t>(idx));
				}
			}
			else if (!is_flashback)
			{
				current.hand.erase(current.hand.begin() + static_cast<std::ptrdiff_t>(zone_index));
			}

			// Pay additional creature sacrifice cost if required.
			std::vector<TriggerSource> cost_death_triggers;
			if (add_cost.kind == AdditionalCostKind::sacrifice_creature)
			{
				const int req = std::max(1, add_cost.count);
				std::vector<int> sac_ids;
				sac_ids.push_back(options.additional_cost_perm_id);
				for (const Permanent& perm : state.battlefield)
				{
					if (static_cast<int>(sac_ids.size()) >= req)
					{
						break;
					}
					if (perm.controller != player || perm.instance_id == options.additional_cost_perm_id)
					{
						continue;
					}
					const CardDef* pdef = catalog.find(perm.card_id);
					if (pdef != nullptr && pdef->type == CardType::creature)
					{
						sac_ids.push_back(perm.instance_id);
					}
				}
				std::vector<TriggerSource> watchers;
				collect_any_creature_dies_triggers(state, catalog, watchers);
				for (const int sac_id : sac_ids)
				{
					auto it = std::find_if(
						state.battlefield.begin(),
						state.battlefield.end(),
						[sac_id](const Permanent& p) { return p.instance_id == sac_id; });
					if (it == state.battlefield.end())
					{
						continue;
					}
					TriggerSource died;
					died.controller = it->controller;
					died.card_id = it->card_id;
					died.instance_id = it->instance_id;
					died.event = TriggerEvent::when_dies;
					append_log(state,
						player_label(player) + " sacrifices " + card_label(catalog, it->card_id) +
						" (cost)");
					if (!it->is_token)
					{
						current.graveyard.push_back(std::move(it->card_id));
					}
					state.battlefield.erase(it);
					cost_death_triggers.push_back(std::move(died));
					for (const TriggerSource& w : watchers)
					{
						cost_death_triggers.push_back(w);
					}
				}
			}

			StackItem item;
			item.stack_id = state.next_stack_id++;
			item.card_id = std::move(spell_card_id);
			item.controller = player;
			item.target = options.target;
			item.secondary_target = options.secondary_target;
			item.target_card_id = std::move(target_card_id);
			item.chosen_x = options.chosen_x;
			item.chosen_mode = options.chosen_mode;
			item.from_flashback = is_flashback;

			state.stack.push_back(std::move(item));
			++state.total_spells_cast[static_cast<std::size_t>(player)];
			if (is_flashback)
			{
				++state.total_flashbacks[static_cast<std::size_t>(player)];
			}
			state.consecutive_passes = 0;
			state.priority_player = player;
			append_log(state,
				player_label(player) + (is_flashback ? " flashbacks " : " casts ") + spell_name);

			if (!cost_death_triggers.empty())
			{
				enqueue_triggers(state, catalog, cost_death_triggers);
			}

			if (spell_type != CardType::creature && spell_type != CardType::land)
			{
				std::vector<TriggerSource> cast_triggers;
				collect_event_triggers_for_player(
					state, catalog, player, TriggerEvent::when_cast_noncreature, cast_triggers);
				for (const Permanent& perm : state.battlefield)
				{
					if (perm.controller != player)
					{
						continue;
					}
					if (effective_keywords(state, perm, catalog).has(Keyword::prowess))
					{
						if (state.triggers_queued_this_turn >= max_triggers_per_turn)
						{
							append_log(state, "Trigger cap reached for turn");
							break;
						}
						++state.triggers_queued_this_turn;
						StackItem prowess_item;
						prowess_item.stack_id = state.next_stack_id++;
						prowess_item.card_id = perm.card_id;
						prowess_item.controller = player;
						prowess_item.kind = StackItemKind::triggered_ability;
						prowess_item.trigger_event = TriggerEvent::when_cast_noncreature;
						prowess_item.trigger_effect = SpellEffect{
							EffectKind::buff_until_eot, 0, 1, 1, EffectTarget::self };
						prowess_item.source_permanent_id = perm.instance_id;
						state.stack.push_back(std::move(prowess_item));
					}
				}
				if (!cast_triggers.empty())
				{
					enqueue_triggers(state, catalog, cast_triggers);
				}
			}
			if (!state.pending_triggers.empty())
			{
				flush_pending_triggers(state, catalog);
			}
			if (!cost_death_triggers.empty())
			{
				check_state_based_actions(state, catalog);
			}
			return true;
		}
	}

	bool can_cast_card(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		std::size_t hand_index) noexcept
	{
		return can_cast_card_from_zone(state, catalog, player, hand_index, false);
	}

	bool cast_spell(
		MatchState& state,
		const CardCatalog& catalog,
		int player,
		std::size_t hand_index,
		const CastOptions& options)
	{
		return cast_spell_from_zone(state, catalog, player, hand_index, false, options);
	}

	bool cast_spell(
		MatchState& state,
		const CardCatalog& catalog,
		int player,
		std::size_t hand_index,
		Target target,
		Target secondary_target)
	{
		CastOptions options;
		options.target = target;
		options.secondary_target = secondary_target;
		return cast_spell_from_zone(state, catalog, player, hand_index, false, options);
	}

	bool can_cycle_card(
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
		if (def == nullptr || !def->cycling_cost.has_value())
		{
			return false;
		}
		return plan_auto_tap_detailed(state, catalog, player, *def->cycling_cost).has_value();
	}

	bool cycle_card(
		MatchState& state,
		const CardCatalog& catalog,
		int player,
		std::size_t hand_index)
	{
		validate_player_index(player);
		if (!can_cycle_card(state, catalog, player, hand_index))
		{
			return false;
		}
		PlayerState& current = state.players[static_cast<std::size_t>(player)];
		const CardDef* def = catalog.find(current.hand[hand_index]);
		if (def == nullptr || !def->cycling_cost.has_value())
		{
			return false;
		}
		const auto tap_plan = plan_auto_tap_detailed(state, catalog, player, *def->cycling_cost);
		if (!tap_plan.has_value())
		{
			return false;
		}
		ManaPool sim_pool = current.mana_pool;
		for (const PlannedLandTap& tap : *tap_plan)
		{
			const Permanent* land = find_permanent(state, tap.instance_id);
			if (land != nullptr && !land->tapped)
			{
				const CardDef* land_def = catalog.find(land->card_id);
				if (land_def != nullptr && card_produces_color(*land_def, tap.color))
				{
					sim_pool.add(tap.color, 1);
				}
			}
		}
		if (!sim_pool.can_pay(*def->cycling_cost))
		{
			return false;
		}

		for (const PlannedLandTap& tap : *tap_plan)
		{
			Permanent* land = find_permanent(state, tap.instance_id);
			if (land != nullptr && !land->tapped)
			{
				const CardDef* land_def = catalog.find(land->card_id);
				if (land_def != nullptr && card_produces_color(*land_def, tap.color))
				{
					land->tapped = true;
					current.mana_pool.add(tap.color, 1);
				}
			}
		}
		(void)current.mana_pool.pay(*def->cycling_cost);
		current.manual_tapped_lands.clear();
		current.manual_tapped_colors.clear();

		const std::string name = def->name;
		current.graveyard.push_back(std::move(current.hand[hand_index]));
		current.hand.erase(current.hand.begin() + static_cast<std::ptrdiff_t>(hand_index));
		draw_card(state, player);
		++state.total_cyclings[static_cast<std::size_t>(player)];
		state.consecutive_passes = 0;
		append_log(state, player_label(player) + " cycles " + name);
		return true;
	}

	bool can_cast_flashback(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		std::size_t graveyard_index) noexcept
	{
		return can_cast_card_from_zone(state, catalog, player, graveyard_index, true);
	}

	bool cast_flashback(
		MatchState& state,
		const CardCatalog& catalog,
		int player,
		std::size_t graveyard_index,
		const CastOptions& options)
	{
		return cast_spell_from_zone(state, catalog, player, graveyard_index, true, options);
	}

	bool can_activate_equip(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		int equipment_perm_id,
		int target_perm_id) noexcept
	{
		if (player < 0 || player > 1)
		{
			return false;
		}
		if (!is_in_priority_window(state) ||
			state.active_player != player ||
			state.priority_player != player ||
			!state.stack.empty())
		{
			return false;
		}
		if (state.phase != Phase::main_1 && state.phase != Phase::main_2)
		{
			return false;
		}
		const Permanent* equip = find_permanent(state, equipment_perm_id);
		if (equip == nullptr || equip->controller != player)
		{
			return false;
		}
		const CardDef* equip_def = catalog.find(equip->card_id);
		if (equip_def == nullptr || !is_equipment_card(*equip_def))
		{
			return false;
		}
		const Permanent* target = find_permanent(state, target_perm_id);
		if (target == nullptr || target->controller != player)
		{
			return false;
		}
		const CardDef* target_def = catalog.find(target->card_id);
		if (target_def == nullptr || target_def->type != CardType::creature)
		{
			return false;
		}
		return plan_auto_tap_detailed(state, catalog, player, equip_def->equip_cost).has_value();
	}

	bool activate_equip(
		MatchState& state,
		const CardCatalog& catalog,
		int player,
		int equipment_perm_id,
		int target_perm_id)
	{
		validate_player_index(player);
		if (!can_activate_equip(state, catalog, player, equipment_perm_id, target_perm_id))
		{
			return false;
		}
		const Permanent* equip = find_permanent(state, equipment_perm_id);
		const CardDef* equip_def = (equip != nullptr) ? catalog.find(equip->card_id) : nullptr;
		if (equip == nullptr || equip_def == nullptr)
		{
			return false;
		}

		const auto tap_plan = plan_auto_tap_detailed(state, catalog, player, equip_def->equip_cost);
		if (!tap_plan.has_value())
		{
			return false;
		}
		PlayerState& current = state.players[static_cast<std::size_t>(player)];
		for (const PlannedLandTap& tap : *tap_plan)
		{
			Permanent* land = find_permanent(state, tap.instance_id);
			if (land != nullptr && !land->tapped)
			{
				const CardDef* land_def = catalog.find(land->card_id);
				if (land_def != nullptr && card_produces_color(*land_def, tap.color))
				{
					land->tapped = true;
					current.mana_pool.add(tap.color, 1);
				}
			}
		}
		if (!current.mana_pool.pay(equip_def->equip_cost))
		{
			return false;
		}
		current.manual_tapped_lands.clear();
		current.manual_tapped_colors.clear();

		StackItem item;
		item.stack_id = state.next_stack_id++;
		item.card_id = equip->card_id;
		item.controller = player;
		item.target = Target{ TargetKind::permanent, target_perm_id };
		item.kind = StackItemKind::activated_ability;
		item.source_permanent_id = equipment_perm_id;
		state.stack.push_back(std::move(item));
		state.consecutive_passes = 0;
		state.priority_player = player;
		append_log(state, player_label(player) + " activates Equip on " + equip_def->name);
		return true;
	}

	bool can_activate_ability(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		int perm_id,
		std::size_t ability_index) noexcept
	{
		if (player < 0 || player > 1 || ability_index >= 32)
		{
			return false;
		}
		if (!is_in_priority_window(state) || state.priority_player != player)
		{
			return false;
		}
		const Permanent* perm = find_permanent(state, perm_id);
		if (perm == nullptr || perm->controller != player)
		{
			return false;
		}
		const CardDef* def = catalog.find(perm->card_id);
		if (def == nullptr || ability_index >= def->activated_abilities.size())
		{
			return false;
		}
		const ActivatedAbilityDef& ab = def->activated_abilities[ability_index];
		if (ab.sorcery_speed)
		{
			if (state.active_player != player ||
				!state.stack.empty() ||
				(state.phase != Phase::main_1 && state.phase != Phase::main_2))
			{
				return false;
			}
		}
		if (ab.once_per_turn &&
			(perm->activated_mask_this_turn & (std::uint32_t{ 1 } << ability_index)) != 0)
		{
			return false;
		}
		if (ab.tap)
		{
			if (perm->tapped)
			{
				return false;
			}
			if (def->type == CardType::creature &&
				perm->summoning_sick &&
				!effective_keywords(state, *perm, catalog).has(Keyword::haste))
			{
				return false;
			}
		}
		const SpellEffect* primary = primary_targeted_effect(ab.effect, ab.effects);
		if (primary != nullptr && effect_requires_target(*primary))
		{
			if (!has_legal_effect_target(state, catalog, player, *primary))
			{
				return false;
			}
			const std::vector<Target> targets =
				legal_targets_for_ability(state, catalog, player, perm_id, ability_index);
			for (const Target& t : targets)
			{
				const ManaCost total = effective_ability_cost(state, catalog, player, ab, t);
				if (plan_auto_tap_detailed(state, catalog, player, total).has_value())
				{
					return true;
				}
			}
			return false;
		}
		if (!plan_auto_tap_detailed(state, catalog, player, ab.mana_cost).has_value())
		{
			return false;
		}
		return true;
	}

	std::vector<Target> legal_targets_for_ability(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		int perm_id,
		std::size_t ability_index)
	{
		if (player < 0 || player > 1)
		{
			return {};
		}
		const Permanent* perm = find_permanent(state, perm_id);
		if (perm == nullptr || perm->controller != player)
		{
			return {};
		}
		const CardDef* def = catalog.find(perm->card_id);
		if (def == nullptr || ability_index >= def->activated_abilities.size())
		{
			return {};
		}
		const ActivatedAbilityDef& ab = def->activated_abilities[ability_index];
		const SpellEffect* primary = primary_targeted_effect(ab.effect, ab.effects);
		if (primary == nullptr)
		{
			return {};
		}
		std::vector<Target> targets = legal_targets_for_effect(state, catalog, player, *primary);
		if (primary->kind == EffectKind::fight)
		{
			targets.erase(
				std::remove_if(targets.begin(), targets.end(),
					[perm_id](const Target& t) noexcept
					{
						return t.kind == TargetKind::permanent && t.id == perm_id;
					}),
				targets.end());
		}
		return targets;
	}

	bool activate_ability(
		MatchState& state,
		const CardCatalog& catalog,
		int player,
		int perm_id,
		std::size_t ability_index,
		Target target)
	{
		validate_player_index(player);
		if (!can_activate_ability(state, catalog, player, perm_id, ability_index))
		{
			return false;
		}
		Permanent* perm = find_permanent(state, perm_id);
		const CardDef* def = (perm != nullptr) ? catalog.find(perm->card_id) : nullptr;
		if (perm == nullptr || def == nullptr)
		{
			return false;
		}
		const ActivatedAbilityDef& ab = def->activated_abilities[ability_index];
		const SpellEffect* primary = primary_targeted_effect(ab.effect, ab.effects);
		if (primary != nullptr && effect_requires_target(*primary))
		{
			if (!is_valid_effect_target(state, catalog, player, *primary, target))
			{
				return false;
			}
			if (primary->kind == EffectKind::fight &&
				target.kind == TargetKind::permanent && target.id == perm_id)
			{
				return false;
			}
		}
		else if (target.kind != TargetKind::none)
		{
			return false;
		}

		const ManaCost total_cost = effective_ability_cost(state, catalog, player, ab, target);
		const auto tap_plan = plan_auto_tap_detailed(state, catalog, player, total_cost);
		if (!tap_plan.has_value())
		{
			return false;
		}
		PlayerState& current = state.players[static_cast<std::size_t>(player)];
		for (const PlannedLandTap& tap : *tap_plan)
		{
			Permanent* land = find_permanent(state, tap.instance_id);
			if (land != nullptr && !land->tapped)
			{
				const CardDef* land_def = catalog.find(land->card_id);
				if (land_def != nullptr && card_produces_color(*land_def, tap.color))
				{
					land->tapped = true;
					current.mana_pool.add(tap.color, 1);
				}
			}
		}
		if (!current.mana_pool.pay(total_cost))
		{
			return false;
		}
		current.manual_tapped_lands.clear();
		current.manual_tapped_colors.clear();

		perm = find_permanent(state, perm_id);
		if (perm == nullptr)
		{
			return false;
		}

		const std::string src_card_id = perm->card_id;
		const std::string src_name = def->name;
		if (ab.tap)
		{
			perm->tapped = true;
		}
		if (ab.once_per_turn)
		{
			perm->activated_mask_this_turn |= (std::uint32_t{ 1 } << ability_index);
		}

		std::string target_card_id;
		if (target.kind == TargetKind::graveyard_card &&
			target.id >= 0 &&
			static_cast<std::size_t>(target.id) < current.graveyard.size())
		{
			target_card_id = current.graveyard[static_cast<std::size_t>(target.id)];
		}

		std::vector<TriggerSource> death_triggers;
		if (ab.sacrifice_self)
		{
			auto it = std::find_if(
				state.battlefield.begin(),
				state.battlefield.end(),
				[perm_id](const Permanent& p)
				{
					return p.instance_id == perm_id;
				});
			if (it != state.battlefield.end())
			{
				if (def->type == CardType::creature)
				{
					death_triggers.push_back(TriggerSource{
						it->controller,
						it->card_id,
						it->instance_id,
						TriggerEvent::when_dies });
				}
				if (!it->is_token)
				{
					current.graveyard.push_back(std::move(it->card_id));
				}
				state.battlefield.erase(it);
			}
		}

		if (is_pure_mana_ability(ab))
		{
			const std::vector<SpellEffect> eff_list = resolved_effects(ab.effect, ab.effects);
			for (const SpellEffect& eff : eff_list)
			{
				if (eff.kind == EffectKind::add_mana && eff.mana_color.has_value() && eff.amount > 0)
				{
					current.mana_pool.add(*eff.mana_color, eff.amount);
				}
			}
			append_log(state, player_label(player) + " taps " + src_name + " for mana");
			if (!death_triggers.empty())
			{
				enqueue_triggers(state, catalog, death_triggers);
				check_state_based_actions(state, catalog);
				flush_pending_triggers(state, catalog);
			}
			return true;
		}

		StackItem item;
		item.stack_id = state.next_stack_id++;
		item.card_id = src_card_id;
		item.controller = player;
		item.target = target;
		item.kind = StackItemKind::activated_ability;
		item.source_permanent_id = perm_id;
		item.ability_index = static_cast<int>(ability_index);
		item.target_card_id = std::move(target_card_id);
		state.stack.push_back(std::move(item));
		state.consecutive_passes = 0;
		state.priority_player = player;
		append_log(state, player_label(player) + " activates " + src_name + " (" + ab.label + ")");
		if (!death_triggers.empty())
		{
			enqueue_triggers(state, catalog, death_triggers);
			check_state_based_actions(state, catalog);
			flush_pending_triggers(state, catalog);
		}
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
			if (perm != nullptr && !effective_keywords(state, *perm, catalog).has(Keyword::vigilance))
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
		else
		{
			std::vector<TriggerSource> attacked;
			for (const int id : state.combat.attackers)
			{
				const Permanent* perm = find_permanent(state, id);
				if (perm != nullptr)
				{
					attacked.push_back(TriggerSource{
						perm->controller,
						perm->card_id,
						perm->instance_id,
						TriggerEvent::when_attacks });
				}
			}
			enqueue_triggers(state, catalog, attacked);
			flush_pending_triggers(state, catalog);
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

		// Menace rule: any attacker with menace must be blocked by 0 or >= 2 creatures.
		for (const int attacker_id : state.combat.attackers)
		{
			const Permanent* atk = find_permanent(state, attacker_id);
			if (atk == nullptr || !effective_keywords(state, *atk, catalog).has(Keyword::menace))
			{
				continue;
			}
			int blocker_count = 0;
			for (const BlockAssignment& block : blocks)
			{
				if (block.attacker_id == attacker_id)
				{
					++blocker_count;
				}
			}
			if (blocker_count == 1)
			{
				return false;
			}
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
		case Phase::upkeep:
			state.phase = Phase::draw;
			perform_draw_step(state, state.active_player);
			if (match_over(state))
			{
				return true;
			}
			state.phase = Phase::main_1;
			state.priority_player = state.active_player;
			advance_active_player_sagas(state, catalog);
			break;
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
		{
			state.phase = Phase::end;
			state.priority_player = state.active_player;
			std::vector<TriggerSource> end_triggers;
			collect_event_triggers_for_player(
				state, catalog, state.active_player, TriggerEvent::at_end_step, end_triggers);
			if (!end_triggers.empty())
			{
				enqueue_triggers(state, catalog, end_triggers);
				flush_pending_triggers(state, catalog);
			}
			break;
		}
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

		// Loop until fixed point: dying creatures detach Equipment / send Auras
		// to owner's graveyard, and detached Auras dropping off can kill creatures
		// whose effective toughness drops to <= 0 or <= damage.
		std::vector<TriggerSource> died;
		bool changed = true;
		while (changed && !match_over(state))
		{
			changed = false;
			std::vector<TriggerSource> sweep_watchers;
			collect_any_creature_dies_triggers(state, catalog, sweep_watchers);
			int sweep_died = 0;

			for (std::size_t i = state.battlefield.size(); i > 0; --i)
			{
				Permanent& perm = state.battlefield[i - 1];
				const CardDef* def = catalog.find(perm.card_id);
				if (def == nullptr || def->type != CardType::creature)
				{
					continue;
				}
				const int tough = effective_toughness(state, perm, catalog);
				const bool is_indestructible =
					effective_keywords(state, perm, catalog).has(Keyword::indestructible);
				const bool lethal = (perm.damage >= tough || perm.dealt_deathtouch_damage);
				if (tough <= 0 || (lethal && !is_indestructible))
				{
					died.push_back(TriggerSource{
						perm.controller,
						perm.card_id,
						perm.instance_id,
						TriggerEvent::when_dies });
					++sweep_died;
					append_log(state, def->name + " dies");
					if (!perm.is_token)
					{
						state.players[static_cast<std::size_t>(perm.controller)].graveyard.push_back(
							std::move(perm.card_id));
					}
					state.battlefield.erase(
						state.battlefield.begin() + static_cast<std::ptrdiff_t>(i - 1));
					changed = true;
				}
			}
			for (int k = 0; k < sweep_died; ++k)
			{
				for (const TriggerSource& w : sweep_watchers)
				{
					died.push_back(w);
				}
			}

			for (std::size_t i = state.battlefield.size(); i > 0; --i)
			{
				Permanent& perm = state.battlefield[i - 1];
				const CardDef* def = catalog.find(perm.card_id);
				if (def == nullptr || !is_saga(*def))
				{
					continue;
				}
				const int max_ch = saga_max_chapter(*def);
				if (max_ch > 0 &&
					perm.saga_lore_counters >= max_ch &&
					perm.saga_final_chapter_queued &&
					!has_pending_saga_chapter(state, perm.instance_id))
				{
					append_log(state, def->name + " sacrificed (final chapter)");
					if (!perm.is_token)
					{
						state.players[static_cast<std::size_t>(perm.controller)].graveyard.push_back(
							std::move(perm.card_id));
					}
					state.battlefield.erase(
						state.battlefield.begin() + static_cast<std::ptrdiff_t>(i - 1));
					changed = true;
				}
			}

			for (std::size_t i = state.battlefield.size(); i > 0; --i)
			{
				Permanent& perm = state.battlefield[i - 1];
				if (perm.attached_to == 0)
				{
					continue;
				}
				const CardDef* def = catalog.find(perm.card_id);
				if (def == nullptr || (!is_equipment_card(*def) && !is_aura_card(*def)))
				{
					continue;
				}
				const Permanent* host = find_permanent(state, perm.attached_to);
				const CardDef* host_def = (host != nullptr) ? catalog.find(host->card_id) : nullptr;
				const bool host_is_creature =
					(host != nullptr && host_def != nullptr && host_def->type == CardType::creature);
				if (!host_is_creature)
				{
					if (is_equipment_card(*def))
					{
						perm.attached_to = 0;
						append_log(state, def->name + " detaches");
						changed = true;
					}
					else if (is_aura_card(*def))
					{
						append_log(state, def->name + " goes to graveyard");
						if (!perm.is_token)
						{
							state.players[static_cast<std::size_t>(perm.controller)].graveyard.push_back(
								std::move(perm.card_id));
						}
						state.battlefield.erase(
							state.battlefield.begin() + static_cast<std::ptrdiff_t>(i - 1));
						changed = true;
					}
				}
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
				can_cast_card(state, catalog, player, i) ||
				can_cycle_card(state, catalog, player, i))
			{
				return true;
			}
		}
		for (std::size_t i = 0; i < current.graveyard.size(); ++i)
		{
			if (can_cast_flashback(state, catalog, player, i))
			{
				return true;
			}
		}
		if (state.active_player == player &&
			state.stack.empty() &&
			(state.phase == Phase::main_1 || state.phase == Phase::main_2))
		{
			for (const Permanent& equip : state.battlefield)
			{
				if (equip.controller != player || equip.attached_to != 0)
				{
					continue;
				}
				const CardDef* edef = catalog.find(equip.card_id);
				if (edef == nullptr || !is_equipment_card(*edef))
				{
					continue;
				}
				for (const Permanent& target : state.battlefield)
				{
					if (can_activate_equip(state, catalog, player, equip.instance_id, target.instance_id))
					{
						return true;
					}
				}
			}
		}
		for (const Permanent& perm : state.battlefield)
		{
			if (perm.controller != player)
			{
				continue;
			}
			const CardDef* pdef = catalog.find(perm.card_id);
			if (pdef == nullptr)
			{
				continue;
			}
			for (std::size_t ab_idx = 0; ab_idx < pdef->activated_abilities.size(); ++ab_idx)
			{
				if (is_pure_mana_ability(pdef->activated_abilities[ab_idx]))
				{
					continue;
				}
				if (can_activate_ability(state, catalog, player, perm.instance_id, ab_idx))
				{
					return true;
				}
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
