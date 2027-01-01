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
				if (entry.plus_one_counters < 0)
				{
					throw std::runtime_error(
						"Puzzle '" + puzzle_id + "' field '" + prefix +
						".plus_one_counters' must be >= 0 for card '" + entry.card_id +
						"' (got " + std::to_string(entry.plus_one_counters) + ").");
				}
				if (entry.damage < 0)
				{
					throw std::runtime_error(
						"Puzzle '" + puzzle_id + "' field '" + prefix +
						".damage' must be >= 0 for card '" + entry.card_id +
						"' (got " + std::to_string(entry.damage) + ").");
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
		spec.active_player = 0;
		spec.turn_number = 1;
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

		std::map<std::string_view, const rules::CardDef*> card_map;
		for (const rules::CardDef& card : cards)
		{
			card_map.emplace(card.id, &card);
		}

		validate_side(puzzle.id, "player", puzzle.player, card_map);
		validate_side(puzzle.id, "opponent", puzzle.opponent, card_map);
	}
}
