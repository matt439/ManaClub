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
				return rules::card_produces_color(card, color);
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
			for (const rules::SpellEffect& eff : card.effects)
			{
				if (eff.kind == rules::EffectKind::create_tokens)
				{
					return true;
				}
			}
			for (const rules::TriggerDef& trig : card.triggers)
			{
				if (trig.effect.kind == rules::EffectKind::create_tokens)
				{
					return true;
				}
				for (const rules::SpellEffect& eff : trig.effects)
				{
					if (eff.kind == rules::EffectKind::create_tokens)
					{
						return true;
					}
				}
			}
			return false;
		}

		bool card_has_non_mana_ability(const rules::CardDef& card) noexcept
		{
			for (const rules::ActivatedAbilityDef& ability : card.activated_abilities)
			{
				if (!rules::is_pure_mana_ability(ability))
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
					if (card->type == rules::CardType::land)
					{
						for (const rules::ManaColor mc : rules::card_mana_colors(*card))
						{
							counts[rules::color_index(mc)] += entry.count;
						}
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
			std::vector<const rules::CardDef*> keyword_creatures;
			std::vector<const rules::CardDef*> evasion_or_reach;
			std::vector<const rules::CardDef*> combat_keyword_creatures;
			std::vector<const rules::CardDef*> token_creators;
			std::vector<const rules::CardDef*> instants;
			std::vector<const rules::CardDef*> spells;
			std::vector<const rules::CardDef*> ability_permanents;
		};

		bool is_combat_blocking_keyword(const rules::KeywordFlags& kw) noexcept
		{
			return kw.has(rules::Keyword::first_strike) ||
				kw.has(rules::Keyword::double_strike) ||
				kw.has(rules::Keyword::deathtouch) ||
				kw.has(rules::Keyword::vigilance) ||
				kw.has(rules::Keyword::trample) ||
				kw.has(rules::Keyword::lifelink) ||
				kw.has(rules::Keyword::flash);
		}

		bool is_evasion_or_reach(const rules::KeywordFlags& kw) noexcept
		{
			return kw.has(rules::Keyword::flying) || kw.has(rules::Keyword::reach);
		}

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
				if (card_has_non_mana_ability(card) &&
					card.type != rules::CardType::instant &&
					card.type != rules::CardType::sorcery)
				{
					pool.ability_permanents.push_back(&card);
				}

				if (card.type == rules::CardType::creature)
				{
					pool.creatures.push_back(&card);
					if (!card.keywords.empty())
					{
						pool.keyword_creatures.push_back(&card);
					}
					if (is_evasion_or_reach(card.keywords))
					{
						pool.evasion_or_reach.push_back(&card);
					}
					if (is_combat_blocking_keyword(card.keywords))
					{
						pool.combat_keyword_creatures.push_back(&card);
					}
				}
				else if (card.type == rules::CardType::instant)
				{
					pool.instants.push_back(&card);
					pool.spells.push_back(&card);
				}
				else if (card.type == rules::CardType::sorcery)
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
			std::sort(pool.keyword_creatures.begin(), pool.keyword_creatures.end(), by_low_cost);
			std::sort(pool.evasion_or_reach.begin(), pool.evasion_or_reach.end(), by_low_cost);
			std::sort(pool.combat_keyword_creatures.begin(), pool.combat_keyword_creatures.end(), by_low_cost);
			std::sort(pool.token_creators.begin(), pool.token_creators.end(), by_low_cost);
			std::sort(pool.instants.begin(), pool.instants.end(), by_low_cost);
			std::sort(pool.spells.begin(), pool.spells.end(), by_low_cost);
			std::sort(pool.ability_permanents.begin(), pool.ability_permanents.end(), by_low_cost);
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
				for (const rules::ManaColor mc : rules::card_mana_colors(*land))
				{
					has_color[rules::color_index(mc)] = true;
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

		bool card_castable_with_opening_lands(
			const rules::CardDef& card,
			const std::vector<const rules::CardDef*>& opening_lands) noexcept
		{
			if (opening_lands.empty())
			{
				return card.cost.empty();
			}
			std::array<int, rules::mana_color_count> color_supply{};
			for (const rules::CardDef* land : opening_lands)
			{
				for (const rules::ManaColor mc : rules::card_mana_colors(*land))
				{
					++color_supply[rules::color_index(mc)];
				}
			}
			for (std::size_t i = 0; i < rules::mana_color_count; ++i)
			{
				if (card.cost.colored[i] > color_supply[i])
				{
					return false;
				}
			}
			return card.cost.total() <= static_cast<int>(opening_lands.size());
		}

		std::pair<std::optional<rules::ManaColor>, std::optional<rules::ManaColor>>
			detect_lesson_2_colors(const world::PackData& pack)
		{
			std::array<bool, rules::mana_color_count> has_land{};
			for (const rules::CardDef& card : pack.cards)
			{
				if (card.is_token || card.type != rules::CardType::land)
				{
					continue;
				}
				for (const rules::ManaColor mc : rules::card_mana_colors(card))
				{
					has_land[rules::color_index(mc)] = true;
				}
			}

			int best_score = -1;
			std::optional<rules::ManaColor> best_a;
			std::optional<rules::ManaColor> best_b;

			auto score_pair = [&](rules::ManaColor a, std::optional<rules::ManaColor> b) -> int
			{
				const CardPool pool = gather_pool(pack, a, b, true);
				if (pool.lands.empty() || pool.creatures.empty())
				{
					return -1;
				}
				bool has_flying = false;
				bool has_reach = false;
				bool has_deathtouch_or_first = false;
				bool has_other_kw = false;
				for (const rules::CardDef* c : pool.keyword_creatures)
				{
					if (c->cost.total() > 4)
					{
						continue;
					}
					if (c->keywords.has(rules::Keyword::flying)) has_flying = true;
					if (c->keywords.has(rules::Keyword::reach)) has_reach = true;
					if (c->keywords.has(rules::Keyword::deathtouch) ||
						c->keywords.has(rules::Keyword::first_strike) ||
						c->keywords.has(rules::Keyword::double_strike))
					{
						has_deathtouch_or_first = true;
					}
					if (c->keywords.has(rules::Keyword::vigilance) ||
						c->keywords.has(rules::Keyword::lifelink) ||
						c->keywords.has(rules::Keyword::trample) ||
						c->keywords.has(rules::Keyword::flash))
					{
						has_other_kw = true;
					}
				}
				int low_instants = 0;
				for (const rules::CardDef* sp : pool.instants)
				{
					if (sp->cost.total() <= 3)
					{
						++low_instants;
					}
				}
				int score = 0;
				if (has_flying) score += 4;
				if (has_reach) score += 4;
				if (has_deathtouch_or_first) score += 4;
				if (has_other_kw) score += 3;
				if (low_instants >= 1) score += 4;
				if (low_instants >= 2) score += 2;
				if (!pool.ability_permanents.empty()) score += 2;
				// Slight preference for a cohesive 2-color pair when both colors contribute.
				if (b.has_value())
				{
					score += 1;
				}
				return score;
			};

			for (std::size_t i = 0; i < rules::mana_color_count; ++i)
			{
				if (!has_land[i])
				{
					continue;
				}
				const auto c1 = static_cast<rules::ManaColor>(i);
				const int solo_score = score_pair(c1, std::nullopt);
				if (solo_score > best_score)
				{
					best_score = solo_score;
					best_a = c1;
					best_b = std::nullopt;
				}
				for (std::size_t j = i + 1; j < rules::mana_color_count; ++j)
				{
					if (!has_land[j])
					{
						continue;
					}
					const auto c2 = static_cast<rules::ManaColor>(j);
					const int pair_score = score_pair(c1, c2);
					if (pair_score > best_score)
					{
						best_score = pair_score;
						best_a = c1;
						best_b = c2;
					}
				}
			}

			return { best_a, best_b };
		}

		std::vector<const rules::CardDef*> select_opening_lands(
			const std::vector<const rules::CardDef*>& lands,
			const std::optional<rules::ManaColor>& primary,
			const std::optional<rules::ManaColor>& secondary,
			std::size_t count)
		{
			std::vector<const rules::CardDef*> chosen;
			if (lands.empty() || count == 0)
			{
				return chosen;
			}
			auto find_land_for = [&](rules::ManaColor color) -> const rules::CardDef*
			{
				for (const rules::CardDef* l : lands)
				{
					if (rules::card_produces_color(*l, color))
					{
						return l;
					}
				}
				return nullptr;
			};

			const rules::CardDef* l1 = primary.has_value() ? find_land_for(*primary) : nullptr;
			const rules::CardDef* l2 = secondary.has_value() ? find_land_for(*secondary) : nullptr;
			if (l1 == nullptr) l1 = lands.front();

			for (std::size_t i = 0; i < count; ++i)
			{
				if (l2 != nullptr && (i % 2) == 1)
				{
					chosen.push_back(l2);
				}
				else
				{
					chosen.push_back(l1);
				}
			}
			return chosen;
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

		std::vector<std::string> build_lesson_2_ordered_deck(
			const CardPool& preferred,
			const CardPool& fallback,
			const std::optional<rules::ManaColor>& primary,
			const std::optional<rules::ManaColor>& secondary,
			std::size_t target_size,
			int max_copies)
		{
			const std::vector<const rules::CardDef*>& lands =
				!preferred.lands.empty() ? preferred.lands : fallback.lands;
			const std::vector<const rules::CardDef*>& evasion =
				!preferred.evasion_or_reach.empty() ? preferred.evasion_or_reach : fallback.evasion_or_reach;
			const std::vector<const rules::CardDef*>& combat_kw =
				!preferred.combat_keyword_creatures.empty()
					? preferred.combat_keyword_creatures
					: fallback.combat_keyword_creatures;
			const std::vector<const rules::CardDef*>& kw_all =
				!preferred.keyword_creatures.empty() ? preferred.keyword_creatures : fallback.keyword_creatures;
			const std::vector<const rules::CardDef*>& creatures =
				!preferred.creatures.empty() ? preferred.creatures : fallback.creatures;
			const std::vector<const rules::CardDef*>& instants =
				!preferred.instants.empty() ? preferred.instants : fallback.instants;
			const std::vector<const rules::CardDef*>& abilities =
				!preferred.ability_permanents.empty() ? preferred.ability_permanents : fallback.ability_permanents;
			const std::vector<const rules::CardDef*>& spells =
				!preferred.spells.empty() ? preferred.spells : fallback.spells;

			std::vector<std::string> opening;
			opening.reserve(tutorial_hand_size);
			std::map<std::string, int> used;
			const int copy_cap = std::max(1, max_copies);

			const std::vector<const rules::CardDef*> opening_lands =
				select_opening_lands(lands, primary, secondary, lands.empty() ? 0 : 3);
			for (const rules::CardDef* land : opening_lands)
			{
				opening.push_back(land->id);
				++used[land->id];
			}

			auto try_add = [&](std::vector<std::string>& dst, const rules::CardDef* card) -> bool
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

			auto pick_for_opening = [&](const std::vector<const rules::CardDef*>& list,
				const std::vector<std::string>& avoid_ids) -> const rules::CardDef*
			{
				auto is_avoided = [&avoid_ids](const std::string& id)
				{
					return std::find(avoid_ids.begin(), avoid_ids.end(), id) != avoid_ids.end();
				};
				for (const rules::CardDef* card : list)
				{
					if (is_avoided(card->id) ||
						!card_castable_with_opening_lands(*card, opening_lands))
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
					if (is_avoided(card->id) || !card_castable_with_lands(*card, lands))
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

			std::vector<std::string> picked_ids;
			auto add_opening_from = [&](const std::vector<const rules::CardDef*>& list)
			{
				if (opening.size() >= tutorial_hand_size)
				{
					return;
				}
				if (const rules::CardDef* c = pick_for_opening(list, picked_ids))
				{
					if (try_add(opening, c))
					{
						picked_ids.push_back(c->id);
					}
				}
			};

			// Opening 7 target for Lesson 2: 3 lands, 1 flying/reach unit, 1 combat keyword unit,
			// 1-2 low-cost instants (and 1 activated-ability permanent if available).
			add_opening_from(evasion);
			add_opening_from(combat_kw);
			add_opening_from(instants);
			add_opening_from(abilities);
			add_opening_from(instants);
			add_opening_from(kw_all);

			while (opening.size() < tutorial_hand_size)
			{
				if (const rules::CardDef* c = pick_for_opening(kw_all, picked_ids))
				{
					try_add(opening, c);
					picked_ids.push_back(c->id);
				}
				else if (const rules::CardDef* i = pick_for_opening(instants, {}))
				{
					try_add(opening, i);
				}
				else if (const rules::CardDef* c2 = pick_for_opening(creatures, {}))
				{
					try_add(opening, c2);
				}
				else if (const rules::CardDef* s = pick_for_opening(spells, {}))
				{
					try_add(opening, s);
				}
				else if (!lands.empty())
				{
					opening.push_back(lands[opening.size() % lands.size()]->id);
				}
				else
				{
					break;
				}
			}

			// Remaining library emphasizes keyword creatures, instants, and ability permanents.
			std::vector<const rules::CardDef*> nonlands;
			auto append_unique = [&nonlands](const std::vector<const rules::CardDef*>& src)
			{
				for (const rules::CardDef* c : src)
				{
					const bool exists = std::any_of(
						nonlands.begin(),
						nonlands.end(),
						[c](const rules::CardDef* existing) { return existing->id == c->id; });
					if (!exists)
					{
						nonlands.push_back(c);
					}
				}
			};
			append_unique(evasion);
			append_unique(combat_kw);
			append_unique(instants);
			append_unique(abilities);
			append_unique(creatures);
			append_unique(spells);

			std::vector<std::string> rest;
			const std::size_t remaining_needed =
				(target_size > opening.size()) ? (target_size - opening.size()) : 0;
			rest.reserve(remaining_needed);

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
						try_add(rest, candidate))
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

		bool player_has_ready_attacker(
			const rules::MatchState& match,
			const rules::CardCatalog& catalog,
			int player,
			bool flying_only = false) noexcept
		{
			for (const rules::Permanent& perm : match.battlefield)
			{
				if (perm.controller != player || !rules::can_attack(match, perm, catalog))
				{
					continue;
				}
				if (!flying_only)
				{
					return true;
				}
				if (rules::effective_keywords(match, perm, catalog).has(rules::Keyword::flying))
				{
					return true;
				}
			}
			return false;
		}

		struct BlockerSituation
		{
			bool has_legal_blocker = false;
			bool flying_attacker_present = false;
			bool deathtouch_attacker_present = false;
			bool blocked_by_flying_rule = false;
		};

		BlockerSituation inspect_blocker_situation(
			const rules::MatchState& match,
			const rules::CardCatalog& catalog,
			int defender) noexcept
		{
			BlockerSituation info;
			for (const int atk_id : match.combat.attackers)
			{
				const rules::Permanent* atk = rules::find_permanent(match, atk_id);
				if (atk == nullptr)
				{
					continue;
				}
				const rules::KeywordFlags atk_kw = rules::effective_keywords(match, *atk, catalog);
				const bool atk_flying = atk_kw.has(rules::Keyword::flying);
				if (atk_flying)
				{
					info.flying_attacker_present = true;
				}
				if (atk_kw.has(rules::Keyword::deathtouch))
				{
					info.deathtouch_attacker_present = true;
				}
				for (const rules::Permanent& perm : match.battlefield)
				{
					if (perm.controller != defender)
					{
						continue;
					}
					const rules::CardDef* def = catalog.find(perm.card_id);
					if (def == nullptr || def->type != rules::CardType::creature)
					{
						continue;
					}
					if (rules::can_block(match, perm, *atk, catalog))
					{
						info.has_legal_blocker = true;
					}
					else if (atk_flying && !perm.tapped)
					{
						const rules::KeywordFlags blk_kw = rules::effective_keywords(match, perm, catalog);
						if (!blk_kw.has(rules::Keyword::flying) && !blk_kw.has(rules::Keyword::reach))
						{
							info.blocked_by_flying_rule = true;
						}
					}
				}
			}
			return info;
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
			int player,
			bool instants_only = false) noexcept
		{
			const auto& hand = match.players[static_cast<std::size_t>(player)].hand;
			for (std::size_t i = 0; i < hand.size(); ++i)
			{
				const rules::CardDef* def = catalog.find(hand[i]);
				if (def == nullptr || def->type == rules::CardType::land)
				{
					continue;
				}
				if (instants_only && def->type != rules::CardType::instant)
				{
					continue;
				}
				if (rules::can_cast_card(match, catalog, player, i))
				{
					return true;
				}
			}
			return false;
		}

		bool player_has_activatable_ability(
			const rules::MatchState& match,
			const rules::CardCatalog& catalog,
			int player) noexcept
		{
			for (const rules::Permanent& perm : match.battlefield)
			{
				if (perm.controller != player)
				{
					continue;
				}
				const rules::CardDef* def = catalog.find(perm.card_id);
				if (def == nullptr)
				{
					continue;
				}
				for (std::size_t i = 0; i < def->activated_abilities.size(); ++i)
				{
					if (rules::is_pure_mana_ability(def->activated_abilities[i]))
					{
						continue;
					}
					if (rules::can_activate_ability(match, catalog, player, perm.instance_id, i))
					{
						return true;
					}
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

	std::string_view to_string(TutorialLesson lesson) noexcept
	{
		switch (lesson)
		{
		case TutorialLesson::basics: return "basics";
		case TutorialLesson::keywords_and_blocking: return "keywords_and_blocking";
		}
		return "basics";
	}

	bool is_tutorial_npc_id(std::string_view npc_id) noexcept
	{
		return npc_id == tutorial_npc_id || npc_id == tutorial_lesson_2_npc_id;
	}

	TutorialDuelSetup build_tutorial_setup(const world::PackData& pack)
	{
		return build_tutorial_setup(pack, TutorialLesson::basics);
	}

	TutorialDuelSetup build_tutorial_setup(
		const world::PackData& pack,
		TutorialLesson lesson)
	{
		TutorialDuelSetup setup;
		setup.lesson = lesson;

		const CardPool fallback_pool = gather_pool(pack, std::nullopt, std::nullopt, false);
		const std::size_t target_size =
			static_cast<std::size_t>(std::max(pack.min_deck_size, 20));

		if (lesson == TutorialLesson::keywords_and_blocking)
		{
			setup.seed = 2002;
			setup.tutor_npc.id = tutorial_lesson_2_npc_id;
			setup.tutor_npc.name = "Coach";
			setup.tutor_npc.title = "Tactics Tutor";
			setup.tutor_npc.greeting = "Lesson 2: Use keywords, instants, and smart blocks!";
			setup.tutor_npc.victory_line = "Sharp tactics! You mastered timing and blocking.";
			setup.tutor_npc.defeat_line = "Good duel! Save instants for combat and try again.";
			setup.tutor_npc.reward_currency = 0;
			setup.tutor_npc.role = world::NpcRole::member;

			const auto [primary, secondary] = detect_lesson_2_colors(pack);
			const CardPool player_pool = gather_pool(pack, primary, secondary, primary.has_value());

			// Pick an opposing color pair that brings flyers/deathtouch/combat creatures.
			std::optional<rules::ManaColor> opp_primary;
			std::optional<rules::ManaColor> opp_secondary;
			for (std::size_t i = 0; i < rules::mana_color_count; ++i)
			{
				const auto candidate = static_cast<rules::ManaColor>(i);
				if ((primary.has_value() && candidate == *primary) ||
					(secondary.has_value() && candidate == *secondary))
				{
					continue;
				}
				const CardPool probe = gather_pool(pack, candidate, std::nullopt, true);
				if (!probe.lands.empty() && !probe.keyword_creatures.empty())
				{
					if (!opp_primary.has_value())
					{
						opp_primary = candidate;
					}
					else if (!opp_secondary.has_value())
					{
						opp_secondary = candidate;
						break;
					}
				}
			}
			if (!opp_primary.has_value())
			{
				opp_primary = primary;
				opp_secondary = secondary;
			}
			const CardPool opp_pool = opp_primary.has_value()
				? gather_pool(pack, opp_primary, opp_secondary, true)
				: player_pool;

			setup.player_deck = build_lesson_2_ordered_deck(
				player_pool, fallback_pool, primary, secondary, target_size, pack.max_copies_per_card);
			setup.opp_deck = build_lesson_2_ordered_deck(
				opp_pool, fallback_pool, opp_primary, opp_secondary, target_size, pack.max_copies_per_card);
			return setup;
		}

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
		return create_tutorial_match(pack, TutorialLesson::basics, out_setup);
	}

	rules::MatchState create_tutorial_match(
		const world::PackData& pack,
		TutorialLesson lesson,
		TutorialDuelSetup& out_setup)
	{
		out_setup = build_tutorial_setup(pack, lesson);

		rules::MatchState match;
		match.config.max_creature_slots = std::max(1, pack.max_creature_slots);
		match.config.max_support_slots = std::max(1, pack.max_support_slots);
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
			return "Match over. Tap CONTINUE to finish.";
		}

		if (match.phase == rules::Phase::mulligan)
		{
			const int needed = match.players[0].bottom_cards_needed;
			if (needed == 1)
			{
				return "Pick 1 card to return to deck";
			}
			if (needed > 1)
			{
				return "Pick " + std::to_string(needed) + " cards to return to deck";
			}
			return "KEEP to start, or MULL to redraw hand";
		}

		if (targeting)
		{
			return "Tap a glowing target to pick its effect";
		}

		if (rules::needs_trigger_target(match))
		{
			if (!match.pending_triggers.empty() &&
				match.pending_triggers.front().controller == 0)
			{
				return "Tap a glowing target to pick its effect";
			}
			return "Opponent is picking a target...";
		}

		if (rules::needs_scry_choice(match) &&
			match.pending_scry() != nullptr &&
			match.pending_scry()->player == 0)
		{
			return "Keep card on top or send under deck";
		}

		if (rules::needs_forced_discard(match) &&
			match.pending_discard() != nullptr &&
			match.pending_discard()->player == 0)
		{
			return "Tap a card in hand to discard it";
		}

		if (rules::needs_forced_sacrifice(match) &&
			match.pending_sacrifice() != nullptr &&
			match.pending_sacrifice()->player == 0)
		{
			return "Tap one of your units to sacrifice";
		}

		if (rules::needs_land_fetch(match) &&
			match.pending_land_fetch() != nullptr &&
			match.pending_land_fetch()->player == 0)
		{
			return "Pick a mana color to add a land";
		}

		if (rules::needs_cleanup_discard(match) && match.active_player == 0)
		{
			return "Hand full: pick extra card & DISCARD";
		}

		if (rules::needs_blocker_order(match))
		{
			if (match.active_player == 0)
			{
				return "Order which blocker takes damage first";
			}
			return "Opponent is ordering blockers...";
		}

		if (rules::needs_blocker_declaration(match))
		{
			if (match.active_player == 1)
			{
				const BlockerSituation blk = inspect_blocker_situation(match, catalog, 0);
				if (!blk.has_legal_blocker)
				{
					if (blk.blocked_by_flying_rule)
					{
						return "Only flying/reach block air. Tap PASS";
					}
					return "No blockers left - tap PASS to go on";
				}
				if (blk.flying_attacker_present && blk.blocked_by_flying_rule)
				{
					return "Use flying/reach vs air, or tap PASS";
				}
				if (blk.deathtouch_attacker_present)
				{
					return "Deathtouch beats any size. Tap pair";
				}
				if (player_has_castable_spell(match, catalog, 0, true))
				{
					return "Tap blocker+attacker, or cast instant";
				}
				return "Tap your blocker, then attacker to stop";
			}
			return "Opponent is choosing blockers...";
		}

		if (rules::needs_attacker_declaration(match))
		{
			if (match.active_player == 0)
			{
				if (player_has_attacking_token_stack(match, catalog, 0))
				{
					return "Token group attacks together! Tap ATTACK";
				}
				if (player_has_ready_attacker(match, catalog, 0, true))
				{
					return "Flyers dodge ground units! Tap ATTACK";
				}
				if (!player_has_ready_attacker(match, catalog, 0, false))
				{
					return "No attackers ready - tap PASS to go on";
				}
				return "Tap attackers to deal dmg, then ATTACK";
			}
			return "Opponent is choosing attackers...";
		}

		if (match.priority_player != 0)
		{
			return "Opponent is taking their turn...";
		}

		if (!match.stack.empty())
		{
			if (player_has_castable_spell(match, catalog, 0, true))
			{
				return "Cast an instant now, or tap RESOLVE";
			}
			return "Last spell acts first - tap RESOLVE";
		}

		if (match.phase == rules::Phase::main_1 || match.phase == rules::Phase::main_2)
		{
			if (player_has_playable_land(match, catalog, 0))
			{
				return has_selected_hand
					? "Tap PLAY to place land, or CAST card"
					: "Tap a land twice: lands make mana";
			}
			if (!rules::has_slot_for_creature(match, catalog, 0) &&
				player_has_nontoken_creature_in_hand(match, catalog, 0))
			{
				const std::string cap = std::to_string(std::max(1, match.config.max_creature_slots));
				return "Board full (" + cap + "/" + cap + "): tokens can stack";
			}
			if (player_has_castable_spell(match, catalog, 0))
			{
				return has_selected_hand
					? "Tap CAST to play card using your mana"
					: "Tap glowing card to cast with mana";
			}
			if (player_has_activatable_ability(match, catalog, 0))
			{
				return "Tap your unit/relic to use its ability";
			}
		}
		else
		{
			if (player_has_castable_spell(match, catalog, 0, true))
			{
				return "Instant ready! Tap card or hit PASS";
			}
			if (player_has_activatable_ability(match, catalog, 0))
			{
				return "Ability ready! Tap unit or hit PASS";
			}
		}

		return "Tap PASS to move to the next step";
	}
}
