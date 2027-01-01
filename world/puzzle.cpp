#include "world/puzzle.h"

#include <cstddef>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>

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
				}
			}
		}

		// Helpers for pack-agnostic Academy lesson synthesis (zero hardcoded card IDs).
		const rules::CardDef* find_basic_land(
			const std::vector<rules::CardDef>& cards,
			std::optional<rules::ManaColor> preferred = std::nullopt) noexcept
		{
			const rules::CardDef* fallback = nullptr;
			for (const rules::CardDef& card : cards)
			{
				if (card.type != rules::CardType::land || card.is_token ||
					card.produces_colors.size() > 1)
				{
					continue;
				}
				if (preferred.has_value() && rules::card_produces_color(card, *preferred))
				{
					return &card;
				}
				if (fallback == nullptr)
				{
					fallback = &card;
				}
			}
			return fallback;
		}

		const rules::CardDef* find_creature(
			const std::vector<rules::CardDef>& cards,
			int min_power,
			int max_mv,
			std::optional<rules::ManaColor> preferred_color = std::nullopt) noexcept
		{
			const rules::CardDef* fallback = nullptr;
			for (const rules::CardDef& card : cards)
			{
				if (card.type != rules::CardType::creature || card.is_token)
				{
					continue;
				}
				if (card.power < min_power || card.cost.total() > max_mv)
				{
					continue;
				}
				if (preferred_color.has_value() &&
					rules::card_color_flags(card).has(*preferred_color))
				{
					return &card;
				}
				if (fallback == nullptr)
				{
					fallback = &card;
				}
			}
			if (fallback != nullptr)
			{
				return fallback;
			}
			for (const rules::CardDef& card : cards)
			{
				if (card.type == rules::CardType::creature && !card.is_token)
				{
					return &card;
				}
			}
			return nullptr;
		}

		void add_lands_for_cost(
			rules::PuzzleSideSpec& side,
			const std::vector<rules::CardDef>& cards,
			const rules::ManaCost& cost,
			int extra_generic = 0)
		{
			const int total_generic = cost.generic + extra_generic;
			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				const auto mc = static_cast<rules::ManaColor>(c);
				for (int i = 0; i < cost.colored[c]; ++i)
				{
					if (const rules::CardDef* land = find_basic_land(cards, mc))
					{
						side.battlefield.push_back(rules::PuzzlePermanentSpec{ land->id });
					}
				}
			}
			if (const rules::CardDef* generic_land = find_basic_land(cards))
			{
				for (int i = 0; i < total_generic; ++i)
				{
					side.battlefield.push_back(rules::PuzzlePermanentSpec{ generic_land->id });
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
		if (puzzle.starting_phase == rules::Phase::mulligan)
		{
			throw std::runtime_error(
				"Puzzle '" + puzzle.id +
				"' field 'starting_phase' cannot be 'mulligan'.");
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
			if (item.chosen_mode < -1 ||
				(item.chosen_mode >= 0 &&
					item.chosen_mode >= static_cast<int>(def.modal_options.size())))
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
				2,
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
		spec.player.life = 10;
		spec.opponent.life = 4;

		const rules::CardDef* attacker = find_creature(cards, 2, 4);
		if (attacker == nullptr)
		{
			return std::nullopt;
		}

		if (lesson_id == "lesson_basics_combat")
		{
			spec.opponent.life = std::max(2, attacker->power);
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
			for (const rules::CardDef& card : cards)
			{
				if (card.type == rules::CardType::instant && !card.is_token &&
					card.effect.kind == rules::EffectKind::gain_life)
				{
					instant = &card;
					break;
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
			for (const rules::CardDef& card : cards)
			{
				if ((card.type == rules::CardType::instant || card.type == rules::CardType::sorcery) &&
					!card.is_token && card.effect.kind == rules::EffectKind::deal_damage &&
					card.effect.amount >= 3)
				{
					opp_burn = &card;
					break;
				}
			}
			if (instant != nullptr)
			{
				spec.player.hand.push_back(instant->id);
				add_lands_for_cost(spec.player, cards, instant->cost, 1);
			}
			if (opp_burn != nullptr)
			{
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
				if (card.is_token) continue;
				if (equip == nullptr && card.is_equipment && card.grants_power > 0)
				{
					equip = &card;
				}
				if (aura == nullptr && card.is_aura && card.grants_power > 0)
				{
					aura = &card;
				}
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
			spec.opponent.life = target_life;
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
			spec.opponent.life = std::max(2, attacker->power);
			pad_libraries(spec, cards);
			return spec;
		}

		if (lesson_id == "lesson_graveyard_flashback")
		{
			const rules::CardDef* fb = nullptr;
			for (const rules::CardDef& card : cards)
			{
				if (card.is_token || !card.flashback_cost.has_value())
				{
					continue;
				}
				if (fb == nullptr ||
					(fb->effect.kind != rules::EffectKind::deal_damage &&
						card.effect.kind == rules::EffectKind::deal_damage))
				{
					fb = &card;
				}
			}
			spec.player.battlefield.push_back(rules::PuzzlePermanentSpec{ attacker->id });
			int target_life = std::max(1, attacker->power);
			if (fb != nullptr)
			{
				spec.player.graveyard.push_back(fb->id);
				add_lands_for_cost(spec.player, cards, *fb->flashback_cost);
				if (fb->effect.kind == rules::EffectKind::deal_damage)
				{
					target_life += std::max(1, fb->effect.amount);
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
				if (trig == nullptr && card.type == rules::CardType::creature &&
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
