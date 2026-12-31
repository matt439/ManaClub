#include "game/tutorial_script.h"

#include <algorithm>
#include <array>
#include <map>
#include <optional>
#include <utility>

namespace manaclub::game
{
	namespace
	{
		constexpr std::size_t tutorial_hand_size = 7;

		bool card_uses_color(const rules::CardDef& card, rules::ManaColor color) noexcept
		{
			if (card.type == rules::CardType::land)
			{
				return card.produces.has_value() && *card.produces == color;
			}
			const std::size_t idx = rules::color_index(color);
			if (card.cost.colored[idx] > 0)
			{
				return true;
			}
			return card.color.has_value() && *card.color == color;
		}

		bool card_is_colorless_nonland(const rules::CardDef& card) noexcept
		{
			if (card.type == rules::CardType::land)
			{
				return false;
			}
			for (const int amount : card.cost.colored)
			{
				if (amount > 0)
				{
					return false;
				}
			}
			return !card.color.has_value();
		}

		bool card_creates_tokens(const rules::CardDef& card) noexcept
		{
			if (card.effect.kind == rules::EffectKind::create_tokens)
			{
				return true;
			}
			for (const rules::TriggerDef& trig : card.triggers)
			{
				if (trig.effect.kind == rules::EffectKind::create_tokens)
				{
					return true;
				}
			}
			return false;
		}

		bool card_matches_preferred(
			const rules::CardDef& card,
			const std::optional<rules::ManaColor>& primary,
			const std::optional<rules::ManaColor>& secondary) noexcept
		{
			if (primary.has_value() && card_uses_color(card, *primary))
			{
				return true;
			}
			if (secondary.has_value() && card_uses_color(card, *secondary))
			{
				return true;
			}
			return card_is_colorless_nonland(card);
		}

		std::vector<rules::ManaColor> detect_starter_colors(const world::PackData& pack)
		{
			const world::DeckDef* starter = nullptr;
			if (!pack.starter_deck_ids.empty())
			{
				starter = world::find_deck(pack, pack.starter_deck_ids.front());
			}
			if (starter == nullptr && !pack.decks.empty())
			{
				starter = &pack.decks.front();
			}

			std::array<int, rules::mana_color_count> counts{};
			if (starter != nullptr)
			{
				for (const world::DeckEntry& entry : starter->entries)
				{
					if (entry.count <= 0)
					{
						continue;
					}
					const rules::CardDef* card = world::find_card(pack, entry.card_id);
					if (card == nullptr || card->is_token)
					{
						continue;
					}
					if (card->type == rules::CardType::land && card->produces.has_value())
					{
						counts[rules::color_index(*card->produces)] += entry.count;
					}
					else
					{
						for (std::size_t i = 0; i < rules::mana_color_count; ++i)
						{
							counts[i] += card->cost.colored[i] * entry.count;
						}
					}
				}
			}

			std::vector<std::pair<int, rules::ManaColor>> ranked;
			for (std::size_t i = 0; i < rules::mana_color_count; ++i)
			{
				if (counts[i] > 0)
				{
					ranked.push_back({ counts[i], static_cast<rules::ManaColor>(i) });
				}
			}
			std::sort(ranked.begin(), ranked.end(),
				[](const auto& a, const auto& b)
				{
					if (a.first != b.first) return a.first > b.first;
					return static_cast<int>(a.second) < static_cast<int>(b.second);
				});

			std::vector<rules::ManaColor> out;
			for (const auto& [weight, color] : ranked)
			{
				(void)weight;
				out.push_back(color);
			}
			return out;
		}

		struct CardPool
		{
			std::vector<const rules::CardDef*> lands;
			std::vector<const rules::CardDef*> creatures;
			std::vector<const rules::CardDef*> token_creators;
			std::vector<const rules::CardDef*> spells;
		};

		CardPool gather_pool(
			const world::PackData& pack,
			const std::optional<rules::ManaColor>& primary,
			const std::optional<rules::ManaColor>& secondary,
			bool restrict_colors)
		{
			CardPool pool;
			for (const rules::CardDef& card : pack.cards)
			{
				if (card.is_token)
				{
					continue;
				}
				if (card.type == rules::CardType::land)
				{
					if (!restrict_colors ||
						(primary.has_value() && card_uses_color(card, *primary)) ||
						(secondary.has_value() && card_uses_color(card, *secondary)))
					{
						pool.lands.push_back(&card);
					}
					continue;
				}

				if (restrict_colors && !card_matches_preferred(card, primary, secondary))
				{
					continue;
				}

				if (card_creates_tokens(card))
				{
					pool.token_creators.push_back(&card);
				}

				if (card.type == rules::CardType::creature)
				{
					pool.creatures.push_back(&card);
				}
				else if (card.type == rules::CardType::instant ||
					card.type == rules::CardType::sorcery)
				{
					pool.spells.push_back(&card);
				}
			}

			auto by_low_cost = [](const rules::CardDef* a, const rules::CardDef* b)
			{
				const int ca = a->cost.total();
				const int cb = b->cost.total();
				if (ca != cb) return ca < cb;
				if (a->power != b->power) return a->power < b->power;
				return a->name < b->name;
			};

			std::sort(pool.creatures.begin(), pool.creatures.end(), by_low_cost);
			std::sort(pool.token_creators.begin(), pool.token_creators.end(), by_low_cost);
			std::sort(pool.spells.begin(), pool.spells.end(), by_low_cost);
			return pool;
		}

		bool card_castable_with_lands(
			const rules::CardDef& card,
			const std::vector<const rules::CardDef*>& available_lands) noexcept
		{
			if (available_lands.empty())
			{
				return card.cost.empty();
			}
			std::array<bool, rules::mana_color_count> has_color{};
			for (const rules::CardDef* land : available_lands)
			{
				if (land->produces.has_value())
				{
					has_color[rules::color_index(*land->produces)] = true;
				}
			}
			for (std::size_t i = 0; i < rules::mana_color_count; ++i)
			{
				if (card.cost.colored[i] > 0 && !has_color[i])
				{
					return false;
				}
			}
			return true;
		}

		std::vector<std::string> build_ordered_deck(
			const CardPool& preferred,
			const CardPool& fallback,
			std::size_t target_size,
			int max_copies)
		{
			const std::vector<const rules::CardDef*>& lands =
				!preferred.lands.empty() ? preferred.lands : fallback.lands;
			const std::vector<const rules::CardDef*>& creatures =
				!preferred.creatures.empty() ? preferred.creatures : fallback.creatures;
			const std::vector<const rules::CardDef*>& token_creators =
				!preferred.token_creators.empty() ? preferred.token_creators : fallback.token_creators;
			const std::vector<const rules::CardDef*>& spells =
				!preferred.spells.empty() ? preferred.spells : fallback.spells;

			std::vector<std::string> opening;
			opening.reserve(tutorial_hand_size);
			std::map<std::string, int> used;
			const int copy_cap = std::max(1, max_copies);

			auto try_add_to = [&](std::vector<std::string>& dst, const rules::CardDef* card) -> bool
			{
				if (card == nullptr)
				{
					return false;
				}
				if (card->type != rules::CardType::land && used[card->id] >= copy_cap)
				{
					return false;
				}
				dst.push_back(card->id);
				++used[card->id];
				return true;
			};

			auto pick_first = [&](const std::vector<const rules::CardDef*>& list,
				const std::string& avoid_id = {}) -> const rules::CardDef*
			{
				for (const rules::CardDef* card : list)
				{
					if (!avoid_id.empty() && card->id == avoid_id)
					{
						continue;
					}
					if (!card_castable_with_lands(*card, lands))
					{
						continue;
					}
					if (card->type == rules::CardType::land || used[card->id] < copy_cap)
					{
						return card;
					}
				}
				for (const rules::CardDef* card : list)
				{
					if (!card_castable_with_lands(*card, lands))
					{
						continue;
					}
					if (card->type == rules::CardType::land || used[card->id] < copy_cap)
					{
						return card;
					}
				}
				return nullptr;
			};

			// Opening 7 target composition (drawn from library.back()):
			// 3 lands, 2 low-cost creatures, 1 token creator (if any), 1 spell (if any).
			const std::size_t desired_lands = lands.empty() ? 0 : 3;
			for (std::size_t i = 0; i < desired_lands; ++i)
			{
				try_add_to(opening, lands[i % lands.size()]);
			}

			std::string first_creature_id;
			if (const rules::CardDef* c1 = pick_first(creatures))
			{
				first_creature_id = c1->id;
				try_add_to(opening, c1);
			}
			if (const rules::CardDef* c2 = pick_first(creatures, first_creature_id))
			{
				try_add_to(opening, c2);
			}

			std::string token_id;
			if (const rules::CardDef* tok = pick_first(token_creators))
			{
				token_id = tok->id;
				try_add_to(opening, tok);
			}
			if (opening.size() < tutorial_hand_size)
			{
				if (const rules::CardDef* sp = pick_first(spells, token_id))
				{
					try_add_to(opening, sp);
				}
			}

			// Fill any remaining opening slots with low-cost creatures, spells, or lands.
			while (opening.size() < tutorial_hand_size)
			{
				if (const rules::CardDef* c = pick_first(creatures))
				{
					try_add_to(opening, c);
				}
				else if (const rules::CardDef* s = pick_first(spells))
				{
					try_add_to(opening, s);
				}
				else if (!lands.empty())
				{
					try_add_to(opening, lands[opening.size() % lands.size()]);
				}
				else
				{
					break;
				}
			}

			// Build remaining deck in alternating land/action order.
			std::vector<std::string> rest;
			const std::size_t remaining_needed =
				(target_size > opening.size()) ? (target_size - opening.size()) : 0;
			rest.reserve(remaining_needed);

			std::vector<const rules::CardDef*> nonlands;
			for (const rules::CardDef* c : creatures) nonlands.push_back(c);
			for (const rules::CardDef* s : spells) nonlands.push_back(s);
			if (nonlands.empty())
			{
				for (const rules::CardDef* c : fallback.creatures) nonlands.push_back(c);
				for (const rules::CardDef* s : fallback.spells) nonlands.push_back(s);
			}

			std::size_t land_cursor = 0;
			std::size_t action_cursor = 0;
			for (std::size_t i = 0; i < remaining_needed; ++i)
			{
				const bool want_land = !lands.empty() && ((i % 3) == 1);
				if (want_land)
				{
					rest.push_back(lands[land_cursor % lands.size()]->id);
					++land_cursor;
					continue;
				}

				bool added = false;
				for (std::size_t attempt = 0; attempt < nonlands.size(); ++attempt)
				{
					const rules::CardDef* candidate =
						nonlands[(action_cursor + attempt) % nonlands.size()];
					if (card_castable_with_lands(*candidate, lands) &&
						try_add_to(rest, candidate))
					{
						action_cursor = (action_cursor + attempt + 1) % nonlands.size();
						added = true;
						break;
					}
				}
				if (!added)
				{
					if (!lands.empty())
					{
						rest.push_back(lands[land_cursor % lands.size()]->id);
						++land_cursor;
					}
					else if (!nonlands.empty())
					{
						const rules::CardDef* candidate = nonlands[action_cursor % nonlands.size()];
						rest.push_back(candidate->id);
						++action_cursor;
					}
					else
					{
						break;
					}
				}
			}

			// MatchState draws from library.back(), so place `rest` first and
			// reversed `opening` at the back.
			std::vector<std::string> library;
			library.reserve(rest.size() + opening.size());
			for (auto it = rest.rbegin(); it != rest.rend(); ++it)
			{
				library.push_back(*it);
			}
			for (auto it = opening.rbegin(); it != opening.rend(); ++it)
			{
				library.push_back(*it);
			}
			return library;
		}

		bool player_has_attacking_token_stack(
			const rules::MatchState& match,
			const rules::CardCatalog& catalog,
			int player)
		{
			std::map<std::string, int> ready_token_counts;
			for (const rules::Permanent& perm : match.battlefield)
			{
				if (perm.controller != player || !perm.is_token)
				{
					continue;
				}
				if (rules::can_attack(match, perm, catalog))
				{
					++ready_token_counts[perm.card_id];
				}
			}
			for (const auto& [id, count] : ready_token_counts)
			{
				(void)id;
				if (count >= 2)
				{
					return true;
				}
			}
			return false;
		}

		bool player_has_playable_land(
			const rules::MatchState& match,
			const rules::CardCatalog& catalog,
			int player) noexcept
		{
			const auto& hand = match.players[static_cast<std::size_t>(player)].hand;
			for (std::size_t i = 0; i < hand.size(); ++i)
			{
				if (rules::can_play_land(match, catalog, player, i))
				{
					return true;
				}
			}
			return false;
		}

		bool player_has_castable_spell(
			const rules::MatchState& match,
			const rules::CardCatalog& catalog,
			int player) noexcept
		{
			const auto& hand = match.players[static_cast<std::size_t>(player)].hand;
			for (std::size_t i = 0; i < hand.size(); ++i)
			{
				const rules::CardDef* def = catalog.find(hand[i]);
				if (def != nullptr &&
					def->type != rules::CardType::land &&
					rules::can_cast_card(match, catalog, player, i))
				{
					return true;
				}
			}
			return false;
		}

		bool player_has_nontoken_creature_in_hand(
			const rules::MatchState& match,
			const rules::CardCatalog& catalog,
			int player) noexcept
		{
			const auto& hand = match.players[static_cast<std::size_t>(player)].hand;
			for (const std::string& id : hand)
			{
				const rules::CardDef* def = catalog.find(id);
				if (def != nullptr && !def->is_token && def->type == rules::CardType::creature)
				{
					return true;
				}
			}
			return false;
		}
	}

	TutorialDuelSetup build_tutorial_setup(const world::PackData& pack)
	{
		TutorialDuelSetup setup;
		setup.seed = 1001;

		setup.tutor_npc.id = tutorial_npc_id;
		setup.tutor_npc.name = "Coach";
		setup.tutor_npc.title = "Club Tutor";
		setup.tutor_npc.greeting = "Let's practice the basics in a quick duel!";
		setup.tutor_npc.victory_line = "Nice win! You're ready for the Club Hall.";
		setup.tutor_npc.defeat_line = "Good practice! Challenge Coach anytime.";
		setup.tutor_npc.reward_currency = 0;
		setup.tutor_npc.role = world::NpcRole::member;

		const std::vector<rules::ManaColor> starter_colors = detect_starter_colors(pack);
		std::optional<rules::ManaColor> primary;
		std::optional<rules::ManaColor> secondary;
		if (!starter_colors.empty())
		{
			primary = starter_colors[0];
		}
		if (starter_colors.size() >= 2)
		{
			secondary = starter_colors[1];
		}

		const CardPool fallback_pool = gather_pool(pack, std::nullopt, std::nullopt, false);
		const CardPool player_pool = gather_pool(pack, primary, secondary, primary.has_value());

		std::optional<rules::ManaColor> opp_primary;
		if (starter_colors.size() >= 2)
		{
			opp_primary = starter_colors[1];
		}
		else if (primary.has_value())
		{
			for (std::size_t i = 0; i < rules::mana_color_count; ++i)
			{
				const auto candidate = static_cast<rules::ManaColor>(i);
				if (candidate == *primary)
				{
					continue;
				}
				const CardPool probe = gather_pool(pack, candidate, std::nullopt, true);
				if (!probe.lands.empty() && !probe.creatures.empty())
				{
					opp_primary = candidate;
					break;
				}
			}
		}
		const CardPool opp_pool = opp_primary.has_value()
			? gather_pool(pack, opp_primary, std::nullopt, true)
			: player_pool;

		const std::size_t target_size =
			static_cast<std::size_t>(std::max(pack.min_deck_size, 20));
		setup.player_deck = build_ordered_deck(
			player_pool, fallback_pool, target_size, pack.max_copies_per_card);
		setup.opp_deck = build_ordered_deck(
			opp_pool, fallback_pool, target_size, pack.max_copies_per_card);
		return setup;
	}

	rules::MatchState create_tutorial_match(
		const world::PackData& pack,
		TutorialDuelSetup& out_setup)
	{
		out_setup = build_tutorial_setup(pack);

		rules::MatchState match;
		match.max_creature_slots = std::max(1, pack.max_creature_slots);
		match.players[0].library = out_setup.player_deck;
		match.players[1].library = out_setup.opp_deck;
		match.rng_state = out_setup.seed;

		for (int player = 0; player < 2; ++player)
		{
			for (std::size_t i = 0; i < tutorial_hand_size; ++i)
			{
				if (!rules::draw_card(match, player))
				{
					break;
				}
			}
		}

		match.starting_player = 0;
		match.active_player = 0;
		match.priority_player = 0;
		match.consecutive_passes = 0;
		match.turn_number = 1;
		match.phase = rules::Phase::mulligan;
		return match;
	}

	std::string tutorial_hint_for_state(
		const rules::MatchState& match,
		const rules::CardCatalog& catalog,
		bool targeting,
		bool has_selected_hand)
	{
		if (rules::match_over(match))
		{
			if (match.winner.has_value() && *match.winner == 0)
			{
				return "You won! Tap CONTINUE to return.";
			}
			return "Duel complete! Tap CONTINUE.";
		}

		if (match.phase == rules::Phase::mulligan)
		{
			if (match.players[0].bottom_cards_needed > 0)
			{
				return "Tap cards to bottom, then confirm";
			}
			return "Tap KEEP to start with this 7-card hand";
		}

		if (targeting)
		{
			return "Tap a highlighted target to resolve";
		}

		if (rules::needs_trigger_target(match))
		{
			if (!match.pending_triggers.empty() &&
				match.pending_triggers.front().controller == 0)
			{
				return "Tap a highlighted target to resolve";
			}
			return "Opponent is taking their turn...";
		}

		if (rules::needs_cleanup_discard(match) && match.active_player == 0)
		{
			return "Select an extra card & tap DISCARD";
		}

		if (rules::needs_blocker_declaration(match))
		{
			if (match.active_player == 1)
			{
				return "Tap your blocker, then an attacker";
			}
			return "Opponent is taking their turn...";
		}

		if (rules::needs_attacker_declaration(match))
		{
			if (match.active_player == 0)
			{
				if (player_has_attacking_token_stack(match, catalog, 0))
				{
					return "Token stack attacks together! Tap ATTACK";
				}
				return "Tap creatures to attack, then ATTACK";
			}
			return "Opponent is taking their turn...";
		}

		if (match.priority_player != 0)
		{
			return "Opponent is taking their turn...";
		}

		if (!match.stack.empty())
		{
			return "Stack resolves top-down - tap RESOLVE";
		}

		if (match.phase == rules::Phase::main_1 || match.phase == rules::Phase::main_2)
		{
			if (player_has_playable_land(match, catalog, 0))
			{
				return has_selected_hand
					? "Tap PLAY to add mana"
					: "Tap a land card twice to play mana";
			}
			if (!rules::has_slot_for_creature(match, catalog, 0) &&
				player_has_nontoken_creature_in_hand(match, catalog, 0))
			{
				const std::string cap = std::to_string(std::max(1, match.max_creature_slots));
				return "Board full (" + cap + "/" + cap + ") - tokens still stack!";
			}
			if (player_has_castable_spell(match, catalog, 0))
			{
				return has_selected_hand
					? "Tap CAST to play selected card"
					: "Tap a green-bordered card to cast it";
			}
		}

		return "Tap PASS when ready to advance";
	}
}
