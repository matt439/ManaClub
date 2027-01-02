#include "world/puzzle.h"

#include "world/pack.h"

#include <algorithm>
#include <cstddef>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace manaclub::world
{
	namespace
	{
		bool is_aura_card(const rules::CardDef& card) noexcept
		{
			return card.type == rules::CardType::enchantment && card.is_aura;
		}

		bool is_equipment_card(const rules::CardDef& card) noexcept
		{
			return card.type == rules::CardType::artifact && card.is_equipment;
		}

		bool is_token_allowed_type(const rules::CardDef& card) noexcept
		{
			return card.type == rules::CardType::creature ||
				card.type == rules::CardType::artifact ||
				(card.type == rules::CardType::enchantment && !card.is_aura);
		}

		bool is_targeted_effect(rules::EffectKind kind) noexcept
		{
			switch (kind)
			{
			case rules::EffectKind::deal_damage:
			case rules::EffectKind::destroy_creature:
			case rules::EffectKind::tap_creature:
			case rules::EffectKind::buff_until_eot:
			case rules::EffectKind::add_plus_counters:
			case rules::EffectKind::add_shield_counters:
			case rules::EffectKind::add_minus_counters:
			case rules::EffectKind::add_keyword_counter:
			case rules::EffectKind::add_stun_counters:
			case rules::EffectKind::add_charge_counters:
			case rules::EffectKind::create_token_copy:
			case rules::EffectKind::exile_creature:
			case rules::EffectKind::counter_spell:
			case rules::EffectKind::bounce_creature:
			case rules::EffectKind::destroy_support:
			case rules::EffectKind::reanimate_creature:
			case rules::EffectKind::return_from_graveyard:
			case rules::EffectKind::fight:
				return true;
			default:
				return false;
			}
		}

		bool is_valid_puzzle_starting_phase(rules::Phase phase) noexcept
		{
			switch (phase)
			{
			case rules::Phase::upkeep:
			case rules::Phase::main_1:
			case rules::Phase::combat_attackers:
			case rules::Phase::main_2:
			case rules::Phase::end:
				return true;
			case rules::Phase::mulligan:
			case rules::Phase::untap:
			case rules::Phase::draw:
			case rules::Phase::combat_blockers:
			case rules::Phase::combat_first_strike_damage:
			case rules::Phase::combat_damage:
			case rules::Phase::cleanup:
				return false;
			}
			return false;
		}

		bool has_non_default_attachment_state(const PuzzlePermanentSetup& entry) noexcept
		{
			return entry.tapped ||
				entry.summoning_sick ||
				entry.is_token ||
				entry.plus_one_counters != 0 ||
				entry.damage != 0 ||
				entry.minus_one_counters != 0 ||
				entry.saga_lore_counters != 0 ||
				entry.shield_counters != 0 ||
				!entry.keyword_counters.empty() ||
				entry.stun_counters != 0 ||
				entry.charge_counters != 0;
		}

		void validate_stack_target(
			const std::string& puzzle_id,
			const std::string& field,
			const rules::Target& target,
			int self_stack_id,
			const std::set<int>& valid_permanent_ids,
			const std::set<int>& valid_graveyard_ids,
			const std::set<int>& valid_stack_ids)
		{
			switch (target.kind)
			{
			case rules::TargetKind::none:
				return;
			case rules::TargetKind::player:
				if (target.id != 0 && target.id != 1)
				{
					throw std::runtime_error(
						"Puzzle '" + puzzle_id + "' field '" + field +
						"' player target id must be 0 or 1 (got " +
						std::to_string(target.id) + ").");
				}
				return;
			case rules::TargetKind::permanent:
				if (!valid_permanent_ids.contains(target.id))
				{
					throw std::runtime_error(
						"Puzzle '" + puzzle_id + "' field '" + field +
						"' references nonexistent permanent target id " +
						std::to_string(target.id) + ".");
				}
				return;
			case rules::TargetKind::stack_item:
				if (target.id == self_stack_id)
				{
					throw std::runtime_error(
						"Puzzle '" + puzzle_id + "' field '" + field +
						"' cannot target its own stack item (id " +
						std::to_string(target.id) + ").");
				}
				if (!valid_stack_ids.contains(target.id))
				{
					throw std::runtime_error(
						"Puzzle '" + puzzle_id + "' field '" + field +
						"' references nonexistent stack_item target id " +
						std::to_string(target.id) + ".");
				}
				if (target.id > self_stack_id)
				{
					throw std::runtime_error(
						"Puzzle '" + puzzle_id + "' field '" + field +
						"' cannot target higher stack item id " +
						std::to_string(target.id) + " from stack item id " +
						std::to_string(self_stack_id) +
						" (starting_stack is ordered bottom-to-top, LIFO).");
				}
				return;
			case rules::TargetKind::graveyard_card:
				if (!valid_graveyard_ids.contains(target.id))
				{
					throw std::runtime_error(
						"Puzzle '" + puzzle_id + "' field '" + field +
						"' references nonexistent graveyard_card target id " +
						std::to_string(target.id) + ".");
				}
				return;
			}
			throw std::runtime_error(
				"Puzzle '" + puzzle_id + "' field '" + field +
				"' has unknown target kind.");
		}

		// Validates emblem trigger effects in parity with world/pack.cpp NPC rule_overrides.
		void validate_emblem_effect(
			const std::string& puzzle_id,
			const std::string& field,
			const rules::SpellEffect& effect,
			const std::map<std::string_view, const rules::CardDef*>& card_map)
		{
			const auto fail = [&](const std::string& sub_field, const std::string& msg)
			{
				throw std::runtime_error(
					"Puzzle '" + puzzle_id + "' field '" + sub_field + "' " + msg);
			};

			if (effect.use_x)
			{
				fail(field + ".use_x", "emblem trigger cannot set 'use_x=true'.");
			}
			if (effect.target == rules::EffectTarget::self)
			{
				fail(field + ".target", "emblem trigger cannot target 'self'.");
			}
			if (effect.kind != rules::EffectKind::create_tokens && !effect.token_card_id.empty())
			{
				fail(field + ".token_id", "cannot specify 'token_id' unless kind is 'create_tokens'.");
			}
			if (effect.kind != rules::EffectKind::add_mana && effect.mana_color.has_value())
			{
				fail(field + ".mana_color", "cannot specify 'mana_color' unless kind is 'add_mana'.");
			}
			const bool is_token_spawn =
				effect.kind == rules::EffectKind::create_tokens ||
				effect.kind == rules::EffectKind::create_token_copy;
			if (!is_token_spawn &&
				(effect.enters_tapped || effect.haste || effect.sacrifice_at_end_step))
			{
				fail(
					field,
					"cannot specify 'enters_tapped', 'haste', or 'sacrifice_at_end_step' "
						"unless kind is 'create_tokens' or 'create_token_copy'.");
			}
			if (effect.kind != rules::EffectKind::buff_until_eot &&
				effect.kind != rules::EffectKind::add_keyword_counter &&
				!effect.grants_keywords.empty())
			{
				fail(
					field + ".grants_keywords",
					"cannot specify 'grants_keywords' unless kind is 'buff_until_eot' or 'add_keyword_counter'.");
			}

			switch (effect.kind)
			{
			case rules::EffectKind::add_plus_counters:
			case rules::EffectKind::add_shield_counters:
			case rules::EffectKind::add_minus_counters:
			case rules::EffectKind::add_stun_counters:
			case rules::EffectKind::add_charge_counters:
				if (effect.amount < 1)
				{
					fail(
						field + ".amount",
						"'" + std::string(rules::to_string(effect.kind)) + "' requires amount >= 1.");
				}
				if (effect.target == rules::EffectTarget::any)
				{
					fail(
						field + ".target",
						"'" + std::string(rules::to_string(effect.kind)) + "' cannot use target 'any'.");
				}
				break;
			case rules::EffectKind::add_keyword_counter:
				if (effect.grants_keywords.empty())
				{
					fail(field + ".grants_keywords", "'add_keyword_counter' requires non-empty 'grants_keywords'.");
				}
				if (effect.target == rules::EffectTarget::any)
				{
					fail(field + ".target", "'add_keyword_counter' cannot use target 'any'.");
				}
				break;
			case rules::EffectKind::prevent_combat_damage:
			case rules::EffectKind::reanimate_creature:
			case rules::EffectKind::return_from_graveyard:
			case rules::EffectKind::counter_spell:
			case rules::EffectKind::destroy_all_creatures:
			case rules::EffectKind::fetch_basic_land:
				if (effect.target != rules::EffectTarget::default_target)
				{
					fail(
						field + ".target",
						"'" + std::string(rules::to_string(effect.kind)) + "' must use default target.");
				}
				break;
			case rules::EffectKind::deal_damage:
			case rules::EffectKind::deal_damage_all:
			case rules::EffectKind::draw_cards:
			case rules::EffectKind::gain_life:
			case rules::EffectKind::mill:
			case rules::EffectKind::discard_opponent:
			case rules::EffectKind::drain_life:
				if (effect.amount < 1)
				{
					fail(
						field + ".amount",
						"'" + std::string(rules::to_string(effect.kind)) + "' requires amount >= 1.");
				}
				break;
			case rules::EffectKind::scry:
				if (effect.amount < 1 || effect.amount > 5)
				{
					fail(field + ".amount", "'scry' requires amount in [1, 5].");
				}
				break;
			case rules::EffectKind::add_mana:
				if (effect.amount < 1)
				{
					fail(field + ".amount", "'add_mana' requires amount >= 1.");
				}
				if (!effect.mana_color.has_value())
				{
					fail(field + ".mana_color", "'add_mana' requires 'mana_color'.");
				}
				break;
			case rules::EffectKind::create_tokens:
				if (effect.amount < 1)
				{
					fail(field + ".amount", "'create_tokens' requires amount >= 1.");
				}
				if (effect.amount > max_tokens_per_effect)
				{
					fail(
						field + ".amount",
						"'create_tokens' amount " + std::to_string(effect.amount) +
							" exceeds max_tokens_per_effect (" +
							std::to_string(max_tokens_per_effect) + ").");
				}
				if (effect.target != rules::EffectTarget::default_target)
				{
					fail(field + ".target", "'create_tokens' must use default target.");
				}
				if (effect.token_card_id.empty())
				{
					fail(field + ".token_id", "'create_tokens' requires non-empty 'token_id'.");
				}
				else
				{
					const auto found = card_map.find(effect.token_card_id);
					if (found == card_map.end())
					{
						fail(
							field + ".token_id",
							"'create_tokens' references unknown token_id '" + effect.token_card_id + "'.");
					}
					else if (!found->second->is_token || !is_token_allowed_type(*found->second))
					{
						fail(
							field + ".token_id",
							"'create_tokens' token_id '" + effect.token_card_id +
								"' must reference a creature, artifact, or non-aura enchantment card with is_token=true.");
					}
				}
				break;
			case rules::EffectKind::create_token_copy:
				if (effect.amount < 1)
				{
					fail(field + ".amount", "'create_token_copy' requires amount >= 1.");
				}
				if (effect.amount > max_tokens_per_effect)
				{
					fail(
						field + ".amount",
						"'create_token_copy' amount " + std::to_string(effect.amount) +
							" exceeds max_tokens_per_effect (" +
							std::to_string(max_tokens_per_effect) + ").");
				}
				break;
			case rules::EffectKind::opponent_sacrifices:
				if (effect.amount < 0)
				{
					fail(field + ".amount", "'opponent_sacrifices' requires amount >= 0.");
				}
				if (effect.target != rules::EffectTarget::default_target)
				{
					fail(field + ".target", "'opponent_sacrifices' must use default target.");
				}
				break;
			case rules::EffectKind::bounce_creature:
			case rules::EffectKind::destroy_support:
			case rules::EffectKind::exile_creature:
			case rules::EffectKind::fight:
			case rules::EffectKind::destroy_creature:
			case rules::EffectKind::tap_creature:
				if (effect.target == rules::EffectTarget::any)
				{
					fail(
						field + ".target",
						"'" + std::string(rules::to_string(effect.kind)) + "' cannot use target 'any'.");
				}
				break;
			case rules::EffectKind::buff_until_eot:
				if (effect.target == rules::EffectTarget::any)
				{
					fail(field + ".target", "'buff_until_eot' cannot use target 'any'.");
				}
				break;
			case rules::EffectKind::none:
				break;
			}
		}

		void validate_side_emblems(
			const std::string& puzzle_id,
			const std::string& side_prefix,
			const std::vector<rules::EmblemDef>& emblems,
			const std::map<std::string_view, const rules::CardDef*>& card_map)
		{
			for (std::size_t ei = 0; ei < emblems.size(); ++ei)
			{
				const rules::EmblemDef& emb = emblems[ei];
				const std::string emb_prefix = side_prefix + ".emblems[" + std::to_string(ei) + "]";
				if (!emb.id.empty() && !is_valid_slug(emb.id))
				{
					throw std::runtime_error(
						"Puzzle '" + puzzle_id + "' field '" + emb_prefix + ".id' value '" +
						emb.id + "' must be a valid ASCII slug ([a-z0-9_-]+, 1.." +
						std::to_string(max_slug_length) + " chars).");
				}
				for (std::size_t bi = 0; bi < emb.static_buffs.size(); ++bi)
				{
					const rules::StaticBuffDef& b = emb.static_buffs[bi];
					if (b.power_delta == 0 && b.toughness_delta == 0 &&
						b.keywords.empty() && b.ward_delta == 0 &&
						b.protection_colors.empty())
					{
						throw std::runtime_error(
							"Puzzle '" + puzzle_id + "' field '" + emb_prefix + ".static_buffs[" +
							std::to_string(bi) +
							"]' must modify power, toughness, keywords, ward_delta, or protection_colors.");
					}
				}
				for (std::size_t ti = 0; ti < emb.triggers.size(); ++ti)
				{
					const rules::TriggerDef& tr = emb.triggers[ti];
					const std::string tf = emb_prefix + ".triggers[" + std::to_string(ti) + "]";
					if (!rules::is_supported_emblem_trigger_event(tr.event))
					{
						throw std::runtime_error(
							"Puzzle '" + puzzle_id + "' field '" + tf +
							".event' emblem trigger does not support event '" +
							std::string(rules::to_string(tr.event)) + "'.");
					}
					if (tr.effect.kind != rules::EffectKind::none && !tr.effects.empty())
					{
						throw std::runtime_error(
							"Puzzle '" + puzzle_id + "' field '" + tf +
							"' cannot specify both 'effect' and 'effects'.");
					}
					if (tr.effect.kind == rules::EffectKind::none && tr.effects.empty())
					{
						throw std::runtime_error(
							"Puzzle '" + puzzle_id + "' field '" + tf +
							"' must define an effect.");
					}
					validate_emblem_effect(puzzle_id, tf + ".effect", tr.effect, card_map);
					int targeted_count = 0;
					for (std::size_t efi = 0; efi < tr.effects.size(); ++efi)
					{
						const rules::SpellEffect& eff = tr.effects[efi];
						const std::string ef_field = tf + ".effects[" + std::to_string(efi) + "]";
						if (eff.kind == rules::EffectKind::none)
						{
							throw std::runtime_error(
								"Puzzle '" + puzzle_id + "' field '" + ef_field +
								".kind' cannot have kind 'none'.");
						}
						validate_emblem_effect(puzzle_id, ef_field, eff, card_map);
						if (is_targeted_effect(eff.kind))
						{
							++targeted_count;
						}
					}
					if (targeted_count > 1)
					{
						throw std::runtime_error(
							"Puzzle '" + puzzle_id + "' field '" + tf +
							"' allows at most one targeted sub-effect.");
					}
				}
			}
		}

		rules::PuzzleSideSpec to_rules_side_spec(
			const std::string& puzzle_id,
			const char* side_name,
			const PuzzleSideSetup& side)
		{
			rules::PuzzleSideSpec out;
			out.life = side.life;
			out.hand = side.hand;
			out.graveyard = side.graveyard;
			out.library = side.library;
			out.exile = side.exile;

			std::vector<std::optional<std::size_t>> host_indices(side.battlefield.size());

			for (std::size_t i = 0; i < side.battlefield.size(); ++i)
			{
				const PuzzlePermanentSetup& entry = side.battlefield[i];
				if (entry.attached_to_index < -1)
				{
					throw std::runtime_error(
						"Puzzle '" + puzzle_id + "' " + side_name + ".battlefield[" +
						std::to_string(i) + "].attached_to_index is invalid (" +
						std::to_string(entry.attached_to_index) + ") for card '" +
						entry.card_id + "'.");
				}
				if (entry.attached_to_index >= 0)
				{
					continue;
				}

				rules::PuzzlePermanentSpec spec;
				spec.card_id = entry.card_id;
				spec.tapped = entry.tapped;
				spec.summoning_sick = entry.summoning_sick;
				spec.is_token = entry.is_token;
				spec.plus_one_counters = entry.plus_one_counters;
				spec.damage = entry.damage;
				spec.minus_one_counters = entry.minus_one_counters;
				spec.saga_lore_counters = entry.saga_lore_counters;
				spec.shield_counters = entry.shield_counters;
				spec.keyword_counters = entry.keyword_counters;
				spec.stun_counters = entry.stun_counters;
				spec.charge_counters = entry.charge_counters;
				host_indices[i] = out.battlefield.size();
				out.battlefield.push_back(std::move(spec));
			}

			for (std::size_t i = 0; i < side.battlefield.size(); ++i)
			{
				const PuzzlePermanentSetup& entry = side.battlefield[i];
				if (entry.attached_to_index < 0)
				{
					continue;
				}

				const auto target_idx = static_cast<std::size_t>(entry.attached_to_index);
				if (target_idx >= side.battlefield.size() || target_idx == i)
				{
					throw std::runtime_error(
						"Puzzle '" + puzzle_id + "' " + side_name + ".battlefield[" +
						std::to_string(i) + "].attached_to_index (" +
						std::to_string(entry.attached_to_index) +
						") is out of range or references itself for card '" +
						entry.card_id + "'.");
				}
				if (!host_indices[target_idx].has_value())
				{
					throw std::runtime_error(
						"Puzzle '" + puzzle_id + "' " + side_name + ".battlefield[" +
						std::to_string(i) + "].attached_to_index (" +
						std::to_string(entry.attached_to_index) +
						") cannot attach to another attached permanent for card '" +
						entry.card_id + "'.");
				}
				out.battlefield[*host_indices[target_idx]].attached_card_ids.push_back(
					entry.card_id);
			}

			return out;
		}

		void validate_non_battlefield_zone(
			const std::string& puzzle_id,
			const char* side_name,
			const char* zone_name,
			const std::vector<std::string>& card_ids,
			const std::map<std::string_view, const rules::CardDef*>& card_map)
		{
			for (std::size_t i = 0; i < card_ids.size(); ++i)
			{
				const std::string& card_id = card_ids[i];
				const std::string field =
					std::string(side_name) + "." + zone_name + "[" + std::to_string(i) + "]";
				if (card_id.empty())
				{
					throw std::runtime_error(
						"Puzzle '" + puzzle_id + "' field '" + field + "' has empty card ID.");
				}
				const auto it = card_map.find(card_id);
				if (it == card_map.end())
				{
					throw std::runtime_error(
						"Puzzle '" + puzzle_id + "' field '" + field +
						"' references unknown card ID '" + card_id + "'.");
				}
				if (it->second->is_token)
				{
					throw std::runtime_error(
						"Puzzle '" + puzzle_id + "' field '" + field +
						"' cannot contain token card '" + card_id + "'.");
				}
			}
		}

		void check_non_negative_counter(
			const std::string& puzzle_id,
			const std::string& prefix,
			const char* field_name,
			const std::string& card_id,
			int value)
		{
			if (value < 0)
			{
				throw std::runtime_error(
					"Puzzle '" + puzzle_id + "' field '" + prefix + "." + field_name +
					"' must be >= 0 for card '" + card_id + "' (got " +
					std::to_string(value) + ").");
			}
		}

		void validate_side(
			const std::string& puzzle_id,
			const char* side_name,
			const PuzzleSideSetup& side,
			const std::map<std::string_view, const rules::CardDef*>& card_map)
		{
			if (side.life <= 0)
			{
				throw std::runtime_error(
					"Puzzle '" + puzzle_id + "' field '" + side_name +
					".life' must be > 0 (got " + std::to_string(side.life) + ").");
			}

			validate_non_battlefield_zone(puzzle_id, side_name, "hand", side.hand, card_map);
			validate_non_battlefield_zone(
				puzzle_id, side_name, "graveyard", side.graveyard, card_map);
			validate_non_battlefield_zone(
				puzzle_id, side_name, "library", side.library, card_map);
			validate_non_battlefield_zone(
				puzzle_id, side_name, "exile", side.exile, card_map);

			for (std::size_t i = 0; i < side.battlefield.size(); ++i)
			{
				const PuzzlePermanentSetup& entry = side.battlefield[i];
				const std::string prefix =
					std::string(side_name) + ".battlefield[" + std::to_string(i) + "]";
				if (entry.card_id.empty())
				{
					throw std::runtime_error(
						"Puzzle '" + puzzle_id + "' field '" + prefix +
						".card_id' must not be empty.");
				}
				const auto it = card_map.find(entry.card_id);
				if (it == card_map.end())
				{
					throw std::runtime_error(
						"Puzzle '" + puzzle_id + "' field '" + prefix +
						".card_id' references unknown card ID '" + entry.card_id + "'.");
				}
				const rules::CardDef& def = *it->second;
				if (def.type == rules::CardType::instant ||
					def.type == rules::CardType::sorcery)
				{
					throw std::runtime_error(
						"Puzzle '" + puzzle_id + "' field '" + prefix +
						".card_id' cannot place non-permanent card '" + entry.card_id +
						"' on the battlefield.");
				}
				if (def.is_token && !entry.is_token)
				{
					throw std::runtime_error(
						"Puzzle '" + puzzle_id + "' field '" + prefix +
						".is_token' must be true for token card '" + entry.card_id + "'.");
				}
				check_non_negative_counter(
					puzzle_id, prefix, "plus_one_counters", entry.card_id, entry.plus_one_counters);
				check_non_negative_counter(
					puzzle_id, prefix, "minus_one_counters", entry.card_id, entry.minus_one_counters);
				check_non_negative_counter(
					puzzle_id, prefix, "saga_lore_counters", entry.card_id, entry.saga_lore_counters);
				check_non_negative_counter(
					puzzle_id, prefix, "shield_counters", entry.card_id, entry.shield_counters);
				check_non_negative_counter(
					puzzle_id, prefix, "stun_counters", entry.card_id, entry.stun_counters);
				check_non_negative_counter(
					puzzle_id, prefix, "charge_counters", entry.card_id, entry.charge_counters);
				check_non_negative_counter(
					puzzle_id, prefix, "damage", entry.card_id, entry.damage);

				if (entry.saga_lore_counters > 0)
				{
					if (!rules::is_saga(def))
					{
						throw std::runtime_error(
							"Puzzle '" + puzzle_id + "' field '" + prefix +
							".saga_lore_counters' is set on non-saga card '" + entry.card_id + "'.");
					}
					if (entry.saga_lore_counters > static_cast<int>(def.saga_chapters.size()))
					{
						throw std::runtime_error(
							"Puzzle '" + puzzle_id + "' field '" + prefix +
							".saga_lore_counters' (" + std::to_string(entry.saga_lore_counters) +
							") exceeds chapter count (" + std::to_string(def.saga_chapters.size()) +
							") for card '" + entry.card_id + "'.");
					}
				}

				if (entry.attached_to_index < -1 ||
					entry.attached_to_index >= static_cast<int>(side.battlefield.size()))
				{
					throw std::runtime_error(
						"Puzzle '" + puzzle_id + "' field '" + prefix +
						".attached_to_index' is out of range (" +
						std::to_string(entry.attached_to_index) + ") for card '" +
						entry.card_id + "'.");
				}
				if (is_aura_card(def) && entry.attached_to_index < 0)
				{
					throw std::runtime_error(
						"Puzzle '" + puzzle_id + "' field '" + prefix +
						".attached_to_index' must attach Aura card '" + entry.card_id +
						"' to a creature on the battlefield.");
				}
				if (entry.attached_to_index >= 0)
				{
					const auto target_idx = static_cast<std::size_t>(entry.attached_to_index);
					if (target_idx == i)
					{
						throw std::runtime_error(
							"Puzzle '" + puzzle_id + "' field '" + prefix +
							".attached_to_index' cannot reference itself for card '" +
							entry.card_id + "'.");
					}
					if (!is_aura_card(def) && !is_equipment_card(def))
					{
						throw std::runtime_error(
							"Puzzle '" + puzzle_id + "' field '" + prefix +
							".attached_to_index' is set on card '" + entry.card_id +
							"', which is neither an Aura nor an Equipment.");
					}
					const PuzzlePermanentSetup& host = side.battlefield[target_idx];
					if (host.attached_to_index >= 0)
					{
						throw std::runtime_error(
							"Puzzle '" + puzzle_id + "' field '" + prefix +
							".attached_to_index' (" +
							std::to_string(entry.attached_to_index) +
							") cannot attach card '" + entry.card_id +
							"' to another attached permanent '" + host.card_id + "'.");
					}
					const auto host_it = card_map.find(host.card_id);
					if (host_it != card_map.end() &&
						host_it->second->type != rules::CardType::creature)
					{
						throw std::runtime_error(
							"Puzzle '" + puzzle_id + "' field '" + prefix +
							".attached_to_index' (" +
							std::to_string(entry.attached_to_index) +
							") must target a creature, not '" + host.card_id +
							"' (for card '" + entry.card_id + "').");
					}
					if (has_non_default_attachment_state(entry))
					{
						throw std::runtime_error(
							"Puzzle '" + puzzle_id + "' field '" + prefix +
							"' cannot set state, token, or counter fields on attached permanent '" +
							entry.card_id + "'.");
					}
				}
			}
		}

		// Helpers for pack-agnostic Academy lesson synthesis (zero hardcoded card IDs).
		rules::ManaColorFlags merge_color_flags(
			rules::ManaColorFlags a,
			rules::ManaColorFlags b) noexcept
		{
			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				const auto mc = static_cast<rules::ManaColor>(c);
				if (b.has(mc))
				{
					a.add(mc);
				}
			}
			return a;
		}

		const rules::CardDef* find_basic_land(
			const std::vector<rules::CardDef>& cards,
			std::optional<rules::ManaColor> preferred = std::nullopt) noexcept
		{
			const rules::CardDef* best_preferred = nullptr;
			const rules::CardDef* best_any = nullptr;

			const auto better_land = [](const rules::CardDef* candidate, const rules::CardDef* current) noexcept -> bool
			{
				if (current == nullptr)
				{
					return true;
				}
				if (candidate->enters_tapped != current->enters_tapped)
				{
					return !candidate->enters_tapped;
				}
				const bool cand_basic = candidate->produces_colors.size() <= 1;
				const bool curr_basic = current->produces_colors.size() <= 1;
				if (cand_basic != curr_basic)
				{
					return cand_basic;
				}
				return candidate->name < current->name;
			};

			for (const rules::CardDef& card : cards)
			{
				if (card.type != rules::CardType::land || card.is_token)
				{
					continue;
				}
				if (preferred.has_value() && rules::card_produces_color(card, *preferred))
				{
					if (better_land(&card, best_preferred))
					{
						best_preferred = &card;
					}
				}
				if (better_land(&card, best_any))
				{
					best_any = &card;
				}
			}
			return best_preferred != nullptr ? best_preferred : best_any;
		}

		bool is_eligible_attacker(const rules::CardDef& card) noexcept
		{
			return card.type == rules::CardType::creature &&
				!card.is_token &&
				card.power >= 1 &&
				!card.keywords.has(rules::Keyword::defender) &&
				!card.keywords.has(rules::Keyword::cant_attack);
		}

		bool can_target_player(const rules::SpellEffect& effect) noexcept
		{
			return effect.target == rules::EffectTarget::any ||
				effect.target == rules::EffectTarget::default_target;
		}

		bool is_direct_face_burn_spell(const rules::CardDef& card, int& out_amount) noexcept
		{
			out_amount = 0;
			if ((card.type != rules::CardType::instant && card.type != rules::CardType::sorcery) ||
				card.is_token ||
				!card.modal_options.empty() ||
				card.has_x_cost ||
				card.additional_cost.kind != rules::AdditionalCostKind::none)
			{
				return false;
			}
			const auto effs = rules::resolved_effects(card.effect, card.effects);
			if (effs.size() != 1)
			{
				return false;
			}
			const rules::SpellEffect& eff = effs.front();
			if (eff.kind != rules::EffectKind::deal_damage ||
				eff.use_x ||
				eff.amount < 1 ||
				!can_target_player(eff))
			{
				return false;
			}
			out_amount = eff.amount;
			return true;
		}

		const rules::CardDef* find_creature(
			const std::vector<rules::CardDef>& cards,
			int min_power,
			int max_mv,
			std::optional<rules::ManaColor> preferred_color = std::nullopt) noexcept
		{
			const rules::CardDef* fallback_mv = nullptr;
			const rules::CardDef* fallback_power = nullptr;
			const rules::CardDef* fallback_any = nullptr;
			for (const rules::CardDef& card : cards)
			{
				if (!is_eligible_attacker(card))
				{
					continue;
				}
				if (fallback_any == nullptr)
				{
					fallback_any = &card;
				}
				if (card.power < min_power)
				{
					continue;
				}
				if (fallback_power == nullptr)
				{
					fallback_power = &card;
				}
				if (card.cost.total() > max_mv)
				{
					continue;
				}
				if (preferred_color.has_value() &&
					rules::card_color_flags(card).has(*preferred_color))
				{
					return &card;
				}
				if (fallback_mv == nullptr)
				{
					fallback_mv = &card;
				}
			}
			if (fallback_mv != nullptr)
			{
				return fallback_mv;
			}
			if (fallback_power != nullptr)
			{
				return fallback_power;
			}
			return fallback_any;
		}

		void add_lands_for_cost(
			rules::PuzzleSideSpec& side,
			const std::vector<rules::CardDef>& cards,
			const rules::ManaCost& cost,
			int extra_generic = 0)
		{
			std::optional<rules::ManaColor> fallback_color;
			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				const auto mc = static_cast<rules::ManaColor>(c);
				if (cost.colored[c] > 0 && !fallback_color.has_value())
				{
					fallback_color = mc;
				}
				for (int i = 0; i < cost.colored[c]; ++i)
				{
					if (const rules::CardDef* land = find_basic_land(cards, mc))
					{
						side.battlefield.push_back(rules::PuzzlePermanentSpec{ land->id });
					}
				}
			}
			const int total_generic = std::max(0, cost.generic + extra_generic);
			if (total_generic > 0)
			{
				if (const rules::CardDef* generic_land = find_basic_land(cards, fallback_color))
				{
					for (int i = 0; i < total_generic; ++i)
					{
						side.battlefield.push_back(rules::PuzzlePermanentSpec{ generic_land->id });
					}
				}
			}
		}

		std::optional<rules::ManaColor> primary_color(const rules::CardDef* card) noexcept
		{
			if (card == nullptr)
			{
				return std::nullopt;
			}
			const auto colors = rules::card_mana_colors(*card);
			return colors.empty() ? std::nullopt : std::optional<rules::ManaColor>(colors.front());
		}

		void pad_libraries(
			rules::PuzzleSpec& spec,
			const std::vector<rules::CardDef>& cards,
			std::size_t count = 4)
		{
			const rules::CardDef* filler = find_basic_land(cards);
			if (filler == nullptr)
			{
				for (const rules::CardDef& card : cards)
				{
					if (!card.is_token)
					{
						filler = &card;
						break;
					}
				}
			}
			if (filler == nullptr)
			{
				return;
			}
			while (spec.player.library.size() < count)
			{
				spec.player.library.push_back(filler->id);
			}
			while (spec.opponent.library.size() < count)
			{
				spec.opponent.library.push_back(filler->id);
			}
		}
	}

	std::string_view to_string(PuzzleDifficulty difficulty) noexcept
	{
		switch (difficulty)
		{
		case PuzzleDifficulty::easy: return "easy";
		case PuzzleDifficulty::medium: return "medium";
		case PuzzleDifficulty::hard: return "hard";
		}
		return "unknown";
	}

	PuzzleDifficulty parse_puzzle_difficulty(std::string_view text)
	{
		if (text == "easy") return PuzzleDifficulty::easy;
		if (text == "medium") return PuzzleDifficulty::medium;
		if (text == "hard") return PuzzleDifficulty::hard;
		throw std::invalid_argument(
			"Unknown puzzle difficulty '" + std::string(text) + "'.");
	}

	std::vector<std::string> resolved_puzzle_hints(const PuzzleDef& puzzle)
	{
		if (!puzzle.hints.empty())
		{
			return puzzle.hints;
		}
		if (!puzzle.hint.empty())
		{
			return { puzzle.hint };
		}
		return {};
	}

	rules::PuzzleSpec to_rules_puzzle_spec(const PuzzleDef& puzzle)
	{
		rules::PuzzleSpec spec;
		spec.player = to_rules_side_spec(puzzle.id, "player", puzzle.player);
		spec.opponent = to_rules_side_spec(puzzle.id, "opponent", puzzle.opponent);
		spec.starting_phase = puzzle.starting_phase;
		spec.active_player = puzzle.starting_active_player.value_or(0);
		spec.turn_number = 1;
		spec.goal = puzzle.goal;
		spec.turn_limit = puzzle.turn_limit;
		spec.starting_active_player = puzzle.starting_active_player;
		spec.modifiers = puzzle.modifiers;
		spec.overrides = puzzle.overrides;
		spec.starting_stack.reserve(puzzle.starting_stack.size());
		for (const PuzzleStackItemSetup& item : puzzle.starting_stack)
		{
			rules::PuzzleStackItemSpec out;
			out.card_id = item.card_id;
			out.controller = item.controller;
			out.target = item.target;
			out.secondary_target = item.secondary_target;
			out.chosen_x = item.chosen_x;
			out.chosen_mode = item.chosen_mode;
			out.from_flashback = item.from_flashback;
			spec.starting_stack.push_back(std::move(out));
		}
		return spec;
	}

	void validate_puzzle(const PuzzleDef& puzzle, const std::vector<rules::CardDef>& cards)
	{
		if (puzzle.id.empty())
		{
			throw std::runtime_error("Puzzle has empty field 'id'.");
		}
		if (puzzle.title.empty())
		{
			throw std::runtime_error(
				"Puzzle '" + puzzle.id + "' has empty field 'title'.");
		}
		if (puzzle.reward_currency < 0)
		{
			throw std::runtime_error(
				"Puzzle '" + puzzle.id + "' field 'reward_currency' must be >= 0 (got " +
				std::to_string(puzzle.reward_currency) + ").");
		}
		if (puzzle.turn_limit < 1)
		{
			throw std::runtime_error(
				"Puzzle '" + puzzle.id + "' field 'turn_limit' must be >= 1 (got " +
				std::to_string(puzzle.turn_limit) + ").");
		}
		if (puzzle.par_actions < 0)
		{
			throw std::runtime_error(
				"Puzzle '" + puzzle.id + "' field 'par_actions' must be >= 0 (got " +
				std::to_string(puzzle.par_actions) + ").");
		}
		for (std::size_t i = 0; i < puzzle.hints.size(); ++i)
		{
			if (puzzle.hints[i].empty())
			{
				throw std::runtime_error(
					"Puzzle '" + puzzle.id + "' field 'hints[" +
					std::to_string(i) + "]' must not be empty.");
			}
		}
		if (!is_valid_puzzle_starting_phase(puzzle.starting_phase))
		{
			throw std::runtime_error(
				"Puzzle '" + puzzle.id +
				"' field 'starting_phase' cannot be '" +
				std::string(rules::to_string(puzzle.starting_phase)) + "'.");
		}
		if (puzzle.starting_active_player.has_value() &&
			*puzzle.starting_active_player != 0 && *puzzle.starting_active_player != 1)
		{
			throw std::runtime_error(
				"Puzzle '" + puzzle.id +
				"' field 'starting_active_player' must be 0 or 1 (got " +
				std::to_string(*puzzle.starting_active_player) + ").");
		}
		if (puzzle.modifiers.has(rules::ModifierFlag::pauper) &&
			puzzle.modifiers.has(rules::ModifierFlag::peasant))
		{
			throw std::runtime_error(
				"Puzzle '" + puzzle.id +
				"' field 'modifiers' cannot enable both 'pauper' and 'peasant'.");
		}

		std::map<std::string_view, const rules::CardDef*> card_map;
		for (const rules::CardDef& card : cards)
		{
			card_map.emplace(card.id, &card);
		}

		validate_side(puzzle.id, "player", puzzle.player, card_map);
		validate_side(puzzle.id, "opponent", puzzle.opponent, card_map);

		// Compute pre-populated IDs identically to rules::create_puzzle_match().
		const rules::PuzzleSideSpec rules_player =
			to_rules_side_spec(puzzle.id, "player", puzzle.player);
		const rules::PuzzleSideSpec rules_opponent =
			to_rules_side_spec(puzzle.id, "opponent", puzzle.opponent);
		std::set<int> valid_permanent_ids;
		std::set<int> valid_graveyard_ids;
		int next_instance_id = 1;
		const auto collect_side_ids = [&](const rules::PuzzleSideSpec& side)
		{
			for (std::size_t gi = 0; gi < side.graveyard.size(); ++gi)
			{
				valid_graveyard_ids.insert(next_instance_id++);
			}
			for (const rules::PuzzlePermanentSpec& perm : side.battlefield)
			{
				valid_permanent_ids.insert(next_instance_id++);
				for (std::size_t ai = 0; ai < perm.attached_card_ids.size(); ++ai)
				{
					valid_permanent_ids.insert(next_instance_id++);
				}
			}
		};
		collect_side_ids(rules_player);
		collect_side_ids(rules_opponent);
		std::set<int> valid_stack_ids;
		for (std::size_t si = 0; si < puzzle.starting_stack.size(); ++si)
		{
			valid_stack_ids.insert(static_cast<int>(si) + 1);
		}

		for (std::size_t i = 0; i < puzzle.starting_stack.size(); ++i)
		{
			const PuzzleStackItemSetup& item = puzzle.starting_stack[i];
			const std::string prefix = "starting_stack[" + std::to_string(i) + "]";
			if (item.card_id.empty())
			{
				throw std::runtime_error(
					"Puzzle '" + puzzle.id + "' field '" + prefix +
					".card_id' must not be empty.");
			}
			const auto it = card_map.find(item.card_id);
			if (it == card_map.end())
			{
				throw std::runtime_error(
					"Puzzle '" + puzzle.id + "' field '" + prefix +
					".card_id' references unknown card ID '" + item.card_id + "'.");
			}
			const rules::CardDef& def = *it->second;
			if (def.is_token || def.type == rules::CardType::land)
			{
				throw std::runtime_error(
					"Puzzle '" + puzzle.id + "' field '" + prefix +
					".card_id' cannot place token or land card '" + item.card_id +
					"' on the stack.");
			}
			if (item.controller != 0 && item.controller != 1)
			{
				throw std::runtime_error(
					"Puzzle '" + puzzle.id + "' field '" + prefix +
					".controller' must be 0 or 1 (got " +
					std::to_string(item.controller) + ").");
			}
			if (item.chosen_x < 0)
			{
				throw std::runtime_error(
					"Puzzle '" + puzzle.id + "' field '" + prefix +
					".chosen_x' must be >= 0 for card '" + item.card_id + "'.");
			}
			if (!def.modal_options.empty())
			{
				if (item.chosen_mode < 0 ||
					item.chosen_mode >= static_cast<int>(def.modal_options.size()))
				{
					throw std::runtime_error(
						"Puzzle '" + puzzle.id + "' field '" + prefix +
						".chosen_mode' (" + std::to_string(item.chosen_mode) +
						") must select a valid mode in [0, " +
						std::to_string(def.modal_options.size() - 1) +
						"] for modal card '" + item.card_id + "'.");
				}
			}
			else if (item.chosen_mode != -1)
			{
				throw std::runtime_error(
					"Puzzle '" + puzzle.id + "' field '" + prefix +
					".chosen_mode' (" + std::to_string(item.chosen_mode) +
					") is out of range for card '" + item.card_id + "'.");
			}
			if (item.from_flashback && !def.flashback_cost.has_value())
			{
				throw std::runtime_error(
					"Puzzle '" + puzzle.id + "' field '" + prefix +
					".from_flashback' requires flashback_cost on card '" +
					item.card_id + "'.");
			}
			const int self_stack_id = static_cast<int>(i) + 1;
			validate_stack_target(
				puzzle.id, prefix + ".target", item.target, self_stack_id,
				valid_permanent_ids, valid_graveyard_ids, valid_stack_ids);
			validate_stack_target(
				puzzle.id, prefix + ".secondary_target", item.secondary_target, self_stack_id,
				valid_permanent_ids, valid_graveyard_ids, valid_stack_ids);
		}

		for (std::size_t side = 0; side < 2; ++side)
		{
			const rules::MatchSideOverrides& ov = puzzle.overrides.sides[side];
			const std::string side_prefix = "overrides.sides[" + std::to_string(side) + "]";
			if (ov.starting_life.has_value() && *ov.starting_life < 1)
			{
				throw std::runtime_error(
					"Puzzle '" + puzzle.id + "' field '" + side_prefix +
					".starting_life' must be >= 1.");
			}
			if (ov.starting_hand_size.has_value() &&
				(*ov.starting_hand_size < 0 || *ov.starting_hand_size > 20))
			{
				throw std::runtime_error(
					"Puzzle '" + puzzle.id + "' field '" + side_prefix +
					".starting_hand_size' must be in [0, 20].");
			}
			validate_side_emblems(puzzle.id, side_prefix, ov.emblems, card_map);
		}
	}

	const std::vector<LessonDef>& all_lessons()
	{
		static const std::vector<LessonDef> lessons = {
			{
				"lesson_basics_combat",
				"Basics & Combat",
				"Play a land, cast a creature, and attack for lethal damage.",
				"Mana & Combat",
				{
					"Tap lands to pay mana costs and cast creatures in Main 1.",
					"Declare ready creatures as attackers during Combat.",
					"Unblocked creatures deal damage equal to their power.",
				},
				15,
				rules::PuzzleGoal::lethal,
				1,
			},
			{
				"lesson_stack_instants",
				"Stack & Instants",
				"Respond to a spell on the stack at instant speed to survive.",
				"Stack & Priority",
				{
					"Instants can be cast while another spell is on the stack.",
					"The last spell placed on the stack resolves first (LIFO).",
					"Remove the threat or stay above 0 life to pass this drill.",
				},
				20,
				rules::PuzzleGoal::survive,
				1,
			},
			{
				"lesson_equipment_auras",
				"Equipment & Auras",
				"Power up your creature with an Aura or Equipment and swing.",
				"Attachments",
				{
					"Auras enchant a creature directly when cast from hand.",
					"Equipment enters first; activate Equip during Main 1 or Main 2.",
					"Equipped bonuses stack with creature stats for lethal attacks.",
				},
				20,
				rules::PuzzleGoal::lethal,
				1,
			},
			{
				"lesson_modal_cycling",
				"Modal & Cycling",
				"Cycle for an answer or choose the best mode on a flexible spell.",
				"Modes & Cycling",
				{
					"Cycling discards a card for its cost to draw a fresh card.",
					"Modal spells let you pick 1 option when casting.",
					"Pick the mode that pushes through lethal damage this turn.",
				},
				20,
				rules::PuzzleGoal::lethal,
				2,
			},
			{
				"lesson_graveyard_flashback",
				"Graveyard & Flashback",
				"Recast a spell from your graveyard using Flashback.",
				"Flashback",
				{
					"Spells with Flashback can be cast directly from your graveyard.",
					"Casting via Flashback pays the flashback cost and exiles it afterward.",
					"Open your graveyard to recast your finishing spell.",
				},
				25,
				rules::PuzzleGoal::lethal,
				1,
			},
			{
				"lesson_sagas_triggers",
				"Sagas & Triggers",
				"Sequence lore counters and triggered abilities for lethal.",
				"Sagas & Triggers",
				{
					"Sagas gain a lore counter on entry and after your draw step.",
					"Each new lore counter triggers its matching chapter ability.",
					"Use triggered bonuses to push past blockers for the win.",
				},
				25,
				rules::PuzzleGoal::lethal,
				3,
			},
		};
		return lessons;
	}

	const LessonDef* find_lesson(std::string_view lesson_id) noexcept
	{
		for (const LessonDef& lesson : all_lessons())
		{
			if (lesson.id == lesson_id)
			{
				return &lesson;
			}
		}
		return nullptr;
	}

	std::optional<rules::PuzzleSpec> build_lesson_puzzle_spec(
		std::string_view lesson_id,
		const std::vector<rules::CardDef>& cards)
	{
		const LessonDef* lesson = find_lesson(lesson_id);
		if (lesson == nullptr || cards.empty())
		{
			return std::nullopt;
		}

		rules::PuzzleSpec spec;
		spec.starting_phase = rules::Phase::main_1;
		spec.active_player = 0;
		spec.turn_number = 1;
		spec.goal = lesson->goal;
		spec.turn_limit = lesson->turn_limit;
		spec.player.life = 10;
		spec.opponent.life = 4;

		const rules::CardDef* attacker = find_creature(cards, 2, 4);
		if (attacker == nullptr)
		{
			return std::nullopt;
		}

		if (lesson_id == "lesson_basics_combat")
		{
			spec.opponent.life = std::max(1, attacker->power);
			spec.player.battlefield.push_back(rules::PuzzlePermanentSpec{ attacker->id });
			if (const rules::CardDef* hand_land = find_basic_land(cards, primary_color(attacker)))
			{
				spec.player.hand.push_back(hand_land->id);
			}
			spec.player.hand.push_back(attacker->id);
			add_lands_for_cost(spec.player, cards, attacker->cost);
			pad_libraries(spec, cards);
			return spec;
		}

		if (lesson_id == "lesson_stack_instants")
		{
			spec.goal = rules::PuzzleGoal::survive;
			spec.player.life = 3;
			spec.opponent.life = 10;
			const rules::CardDef* instant = nullptr;
			int best_heal = 0;
			bool instant_saves_life = false;
			for (const rules::CardDef& card : cards)
			{
				if (card.type != rules::CardType::instant || card.is_token ||
					!card.modal_options.empty() || card.has_x_cost ||
					card.additional_cost.kind != rules::AdditionalCostKind::none)
				{
					continue;
				}
				const auto effs = rules::resolved_effects(card.effect, card.effects);
				if (effs.size() != 1)
				{
					continue;
				}
				const rules::SpellEffect& eff = effs.front();
				if (eff.kind == rules::EffectKind::gain_life && !eff.use_x &&
					eff.amount >= 1 && eff.amount > best_heal)
				{
					instant = &card;
					best_heal = eff.amount;
					instant_saves_life = true;
				}
			}
			if (instant == nullptr)
			{
				for (const rules::CardDef& card : cards)
				{
					if (card.type != rules::CardType::instant || card.is_token ||
						!card.modal_options.empty() || card.has_x_cost ||
						card.additional_cost.kind != rules::AdditionalCostKind::none)
					{
						continue;
					}
					const auto effs = rules::resolved_effects(card.effect, card.effects);
					if (effs.size() == 1 && effs.front().kind == rules::EffectKind::counter_spell)
					{
						instant = &card;
						instant_saves_life = true;
						break;
					}
				}
			}
			if (instant == nullptr)
			{
				for (const rules::CardDef& card : cards)
				{
					if (card.type == rules::CardType::instant && !card.is_token)
					{
						instant = &card;
						break;
					}
				}
			}
			const rules::CardDef* opp_burn = nullptr;
			int opp_burn_amount = 0;
			if (instant_saves_life)
			{
				for (const rules::CardDef& card : cards)
				{
					int burn_amount = 0;
					if (is_direct_face_burn_spell(card, burn_amount) && burn_amount >= 3)
					{
						opp_burn = &card;
						opp_burn_amount = burn_amount;
						break;
					}
				}
			}
			if (instant != nullptr)
			{
				spec.player.hand.push_back(instant->id);
				add_lands_for_cost(spec.player, cards, instant->cost, 1);
			}
			if (opp_burn != nullptr)
			{
				spec.player.life = opp_burn_amount;
				rules::PuzzleStackItemSpec item;
				item.card_id = opp_burn->id;
				item.controller = 1;
				item.target = { rules::TargetKind::player, 0 };
				spec.starting_stack.push_back(std::move(item));
			}
			spec.player.battlefield.push_back(rules::PuzzlePermanentSpec{ attacker->id });
			pad_libraries(spec, cards);
			return spec;
		}

		if (lesson_id == "lesson_equipment_auras")
		{
			const rules::CardDef* equip = nullptr;
			const rules::CardDef* aura = nullptr;
			for (const rules::CardDef& card : cards)
			{
				if (card.is_token || !is_equipment_card(card) || card.grants_power <= 0)
				{
					continue;
				}
				if (attacker->toughness + card.grants_toughness < 1)
				{
					continue;
				}
				const rules::ManaColorFlags prot_with_equip =
					merge_color_flags(attacker->protection_colors, card.grants_protection_colors);
				if (rules::source_matches_protection(prot_with_equip, &card))
				{
					continue;
				}
				equip = &card;
				break;
			}
			const int equip_toughness = (equip != nullptr) ? equip->grants_toughness : 0;
			const rules::ManaColorFlags prot_after_equip = (equip != nullptr)
				? merge_color_flags(attacker->protection_colors, equip->grants_protection_colors)
				: attacker->protection_colors;
			for (const rules::CardDef& card : cards)
			{
				if (card.is_token || !is_aura_card(card) || card.grants_power <= 0 ||
					card.has_x_cost || card.additional_cost.kind != rules::AdditionalCostKind::none)
				{
					continue;
				}
				if (attacker->toughness + equip_toughness + card.grants_toughness < 1)
				{
					continue;
				}
				const rules::ManaColorFlags combined_prot =
					merge_color_flags(prot_after_equip, card.grants_protection_colors);
				if (rules::source_matches_protection(combined_prot, &card) ||
					(equip != nullptr && rules::source_matches_protection(combined_prot, equip)))
				{
					continue;
				}
				aura = &card;
				break;
			}
			spec.player.battlefield.push_back(rules::PuzzlePermanentSpec{ attacker->id });
			int target_life = std::max(1, attacker->power);
			if (equip != nullptr)
			{
				spec.player.battlefield.push_back(rules::PuzzlePermanentSpec{ equip->id });
				add_lands_for_cost(spec.player, cards, equip->equip_cost);
				target_life += equip->grants_power;
			}
			if (aura != nullptr)
			{
				spec.player.hand.push_back(aura->id);
				add_lands_for_cost(spec.player, cards, aura->cost);
				target_life += aura->grants_power;
			}
			spec.opponent.life = std::max(1, target_life);
			pad_libraries(spec, cards);
			return spec;
		}

		if (lesson_id == "lesson_modal_cycling")
		{
			const rules::CardDef* modal = nullptr;
			const rules::CardDef* cycler = nullptr;
			for (const rules::CardDef& card : cards)
			{
				if (card.is_token) continue;
				if (modal == nullptr && !card.modal_options.empty())
				{
					modal = &card;
				}
				if (cycler == nullptr && card.cycling_cost.has_value())
				{
					cycler = &card;
				}
			}
			spec.player.battlefield.push_back(rules::PuzzlePermanentSpec{ attacker->id });
			if (modal != nullptr)
			{
				spec.player.hand.push_back(modal->id);
				add_lands_for_cost(spec.player, cards, modal->cost);
			}
			if (cycler != nullptr)
			{
				spec.player.hand.push_back(cycler->id);
				add_lands_for_cost(spec.player, cards, *cycler->cycling_cost);
			}
			spec.opponent.life = std::max(1, attacker->power);
			pad_libraries(spec, cards);
			return spec;
		}

		if (lesson_id == "lesson_graveyard_flashback")
		{
			const rules::CardDef* fb = nullptr;
			int fb_burn = 0;
			for (const rules::CardDef& card : cards)
			{
				if (card.is_token || !card.flashback_cost.has_value())
				{
					continue;
				}
				int card_burn = 0;
				const bool is_face_burn = is_direct_face_burn_spell(card, card_burn);
				if (fb == nullptr || (fb_burn == 0 && is_face_burn))
				{
					fb = &card;
					fb_burn = card_burn;
				}
			}
			spec.player.battlefield.push_back(rules::PuzzlePermanentSpec{ attacker->id });
			int target_life = std::max(1, attacker->power);
			if (fb != nullptr)
			{
				spec.player.graveyard.push_back(fb->id);
				add_lands_for_cost(spec.player, cards, *fb->flashback_cost);
				if (fb_burn > 0)
				{
					target_life += fb_burn;
				}
			}
			spec.opponent.life = target_life;
			pad_libraries(spec, cards);
			return spec;
		}

		if (lesson_id == "lesson_sagas_triggers")
		{
			const rules::CardDef* saga = nullptr;
			const rules::CardDef* trig = nullptr;
			for (const rules::CardDef& card : cards)
			{
				if (card.is_token) continue;
				if (saga == nullptr && rules::is_saga(card))
				{
					saga = &card;
				}
				if (trig == nullptr && is_eligible_attacker(card) &&
					!card.triggers.empty())
				{
					trig = &card;
				}
			}
			const rules::CardDef* body = (trig != nullptr) ? trig : attacker;
			spec.player.battlefield.push_back(rules::PuzzlePermanentSpec{ body->id });
			if (saga != nullptr)
			{
				rules::PuzzlePermanentSpec saga_spec;
				saga_spec.card_id = saga->id;
				saga_spec.saga_lore_counters = 1;
				spec.player.battlefield.push_back(std::move(saga_spec));
				spec.player.hand.push_back(saga->id);
				add_lands_for_cost(spec.player, cards, saga->cost);
			}
			spec.opponent.life = std::max(2, body->power);
			pad_libraries(spec, cards);
			return spec;
		}

		return std::nullopt;
	}
}
