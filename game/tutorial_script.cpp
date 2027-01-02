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

		bool color_allowed(
			rules::ManaColor color,
			const std::optional<rules::ManaColor>& primary,
			const std::optional<rules::ManaColor>& secondary) noexcept
		{
			return (primary.has_value() && *primary == color) ||
				(secondary.has_value() && *secondary == color);
		}

		bool land_matches_allowed_colors(
			const rules::CardDef& card,
			const std::optional<rules::ManaColor>& primary,
			const std::optional<rules::ManaColor>& secondary) noexcept
		{
			const auto colors = rules::card_mana_colors(card);
			if (colors.empty())
			{
				return false;
			}
			for (const rules::ManaColor mc : colors)
			{
				if (!color_allowed(mc, primary, secondary))
				{
					return false;
				}
			}
			return true;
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
			if (card.type == rules::CardType::land)
			{
				return land_matches_allowed_colors(card, primary, secondary);
			}
			const rules::ManaColorFlags flags = rules::card_color_flags(card);
			if (flags.empty())
			{
				return true;
			}
			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				if (flags.has(static_cast<rules::ManaColor>(c)) &&
					!color_allowed(static_cast<rules::ManaColor>(c), primary, secondary))
				{
					return false;
				}
			}
			return true;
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
					if (!restrict_colors || land_matches_allowed_colors(card, primary, secondary))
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

			auto by_preferred_land = [](const rules::CardDef* a, const rules::CardDef* b) noexcept
			{
				if (a->enters_tapped != b->enters_tapped)
				{
					return !a->enters_tapped;
				}
				const bool a_basic = world::is_basic_land(*a);
				const bool b_basic = world::is_basic_land(*b);
				if (a_basic != b_basic)
				{
					return a_basic;
				}
				const std::size_t a_cnt = rules::card_mana_colors(*a).size();
				const std::size_t b_cnt = rules::card_mana_colors(*b).size();
				if (a_cnt != b_cnt)
				{
					return a_cnt < b_cnt;
				}
				return a->name < b->name;
			};

			auto by_low_cost = [](const rules::CardDef* a, const rules::CardDef* b)
			{
				const int ca = a->cost.total();
				const int cb = b->cost.total();
				if (ca != cb) return ca < cb;
				if (a->power != b->power) return a->power < b->power;
				return a->name < b->name;
			};

			std::sort(pool.lands.begin(), pool.lands.end(), by_preferred_land);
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

		bool augment_opening_land_match(
			std::size_t pip_idx,
			const std::vector<std::size_t>& required_colors,
			const std::vector<unsigned>& multi_masks,
			std::vector<std::optional<std::size_t>>& match_land,
			std::vector<std::uint8_t>& visited)
		{
			const unsigned bit = 1u << static_cast<unsigned>(required_colors[pip_idx]);
			for (std::size_t land_idx = 0; land_idx < multi_masks.size(); ++land_idx)
			{
				if (visited[land_idx] != 0 || (multi_masks[land_idx] & bit) == 0u)
				{
					continue;
				}
				visited[land_idx] = 1;
				if (!match_land[land_idx].has_value() ||
					augment_opening_land_match(
						*match_land[land_idx], required_colors, multi_masks, match_land, visited))
				{
					match_land[land_idx] = pip_idx;
					return true;
				}
			}
			return false;
		}

		bool card_castable_with_opening_lands(
			const rules::CardDef& card,
			const std::vector<const rules::CardDef*>& opening_lands)
		{
			if (opening_lands.empty())
			{
				return card.cost.empty();
			}
			if (card.cost.total() > static_cast<int>(opening_lands.size()))
			{
				return false;
			}
			std::array<int, rules::mana_color_count> remaining = card.cost.colored;
			std::vector<unsigned> multi_masks;
			multi_masks.reserve(opening_lands.size());
			for (const rules::CardDef* land : opening_lands)
			{
				unsigned mask = 0u;
				int unique_count = 0;
				std::size_t single_idx = 0;
				for (const rules::ManaColor mc : rules::card_mana_colors(*land))
				{
					const std::size_t idx = rules::color_index(mc);
					const unsigned bit = 1u << static_cast<unsigned>(idx);
					if ((mask & bit) == 0u)
					{
						mask |= bit;
						single_idx = idx;
						++unique_count;
					}
				}
				if (unique_count == 1)
				{
					if (remaining[single_idx] > 0)
					{
						--remaining[single_idx];
					}
				}
				else if (unique_count > 1)
				{
					multi_masks.push_back(mask);
				}
			}
			std::vector<std::size_t> required_colors;
			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				for (int count = 0; count < remaining[c]; ++count)
				{
					required_colors.push_back(c);
				}
			}
			if (required_colors.empty())
			{
				return true;
			}
			if (required_colors.size() > multi_masks.size())
			{
				return false;
			}
			std::vector<std::optional<std::size_t>> match_land(multi_masks.size());
			std::vector<std::uint8_t> visited(multi_masks.size(), 0);
			for (std::size_t pip_idx = 0; pip_idx < required_colors.size(); ++pip_idx)
			{
				std::fill(visited.begin(), visited.end(), static_cast<std::uint8_t>(0));
				if (!augment_opening_land_match(
						pip_idx, required_colors, multi_masks, match_land, visited))
				{
					return false;
				}
			}
			return true;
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
				return score;
			};

			std::array<int, rules::mana_color_count> solo_scores{};
			solo_scores.fill(-1);
			for (std::size_t i = 0; i < rules::mana_color_count; ++i)
			{
				if (!has_land[i])
				{
					continue;
				}
				const auto c1 = static_cast<rules::ManaColor>(i);
				solo_scores[i] = score_pair(c1, std::nullopt);
				if (solo_scores[i] > best_score)
				{
					best_score = solo_scores[i];
					best_a = c1;
					best_b = std::nullopt;
				}
			}

			for (std::size_t i = 0; i < rules::mana_color_count; ++i)
			{
				if (!has_land[i])
				{
					continue;
				}
				const auto c1 = static_cast<rules::ManaColor>(i);
				for (std::size_t j = i + 1; j < rules::mana_color_count; ++j)
				{
					if (!has_land[j])
					{
						continue;
					}
					const auto c2 = static_cast<rules::ManaColor>(j);
					int pair_score = score_pair(c1, c2);
					// Prefer a 2-color pair only when the second color contributes beyond either solo score.
					if (pair_score >= 0 &&
						pair_score > solo_scores[i] &&
						pair_score > solo_scores[j])
					{
						pair_score += 1;
					}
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
			const std::optional<rules::ManaColor>& primary,
			const std::optional<rules::ManaColor>& secondary,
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

			const std::vector<const rules::CardDef*> opening_lands =
				select_opening_lands(lands, primary, secondary, lands.empty() ? 0 : 3);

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
				auto scan = [&](bool require_opening_lands, bool honor_avoid) -> const rules::CardDef*
				{
					for (const rules::CardDef* card : list)
					{
						if (honor_avoid && !avoid_id.empty() && card->id == avoid_id)
						{
							continue;
						}
						const bool castable = require_opening_lands
							? card_castable_with_opening_lands(*card, opening_lands)
							: card_castable_with_lands(*card, lands);
						if (!castable)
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

				if (const rules::CardDef* c = scan(true, true)) return c;
				if (const rules::CardDef* c = scan(true, false)) return c;
				if (const rules::CardDef* c = scan(false, true)) return c;
				return scan(false, false);
			};

			// Opening 7 target composition (drawn from library.back()):
			// 3 lands, 2 low-cost creatures, 1 token creator (if any), 1 spell (if any).
			for (const rules::CardDef* land : opening_lands)
			{
				try_add_to(opening, land);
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
				if (instants_only &&
					def->type != rules::CardType::instant &&
					!def->keywords.has(rules::Keyword::flash))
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

		// =====================================================================
		// Pack-agnostic helpers for the 6-Lesson Interactive Academy
		// =====================================================================

		bool has_positive_tax_modifier(const rules::CardDef& card) noexcept
		{
			for (const rules::CostModifierDef& mod : card.cost_modifiers)
			{
				if (mod.generic_delta > 0 &&
					(mod.scope == rules::CostModifierScope::controller_spells ||
					 mod.scope == rules::CostModifierScope::all_spells ||
					 mod.scope == rules::CostModifierScope::controller_abilities))
				{
					return true;
				}
			}
			return false;
		}

		bool has_bad_creature_static_buff(
			const rules::CardDef& source,
			const rules::CardDef& target) noexcept
		{
			for (const rules::StaticBuffDef& buff : source.static_buffs)
			{
				if (buff.scope != rules::StaticBuffScope::friendly_creatures &&
					buff.scope != rules::StaticBuffScope::all_creatures)
				{
					continue;
				}
				if (!rules::card_has_subtype(target, buff.subtype))
				{
					continue;
				}
				if (buff.power_delta < 0 ||
					buff.toughness_delta < 0 ||
					buff.keywords.has(rules::Keyword::defender) ||
					buff.keywords.has(rules::Keyword::cant_attack) ||
					!buff.protection_colors.empty())
				{
					return true;
				}
			}
			return false;
		}

		bool has_bad_self_static_buff(const rules::CardDef& card) noexcept
		{
			return has_bad_creature_static_buff(card, card);
		}

		rules::ManaColorFlags effective_self_protection_colors(const rules::CardDef& card) noexcept
		{
			rules::ManaColorFlags prot = card.protection_colors;
			for (const rules::StaticBuffDef& buff : card.static_buffs)
			{
				if ((buff.scope == rules::StaticBuffScope::friendly_creatures ||
					 buff.scope == rules::StaticBuffScope::all_creatures) &&
					rules::card_has_subtype(card, buff.subtype))
				{
					prot.bits = static_cast<std::uint8_t>(prot.bits | buff.protection_colors.bits);
				}
			}
			return prot;
		}

		int effective_self_toughness(const rules::CardDef& card) noexcept
		{
			int toughness = card.toughness;
			for (const rules::StaticBuffDef& buff : card.static_buffs)
			{
				if ((buff.scope == rules::StaticBuffScope::friendly_creatures ||
					 buff.scope == rules::StaticBuffScope::all_creatures) &&
					rules::card_has_subtype(card, buff.subtype))
				{
					toughness += buff.toughness_delta;
				}
			}
			return toughness;
		}

		bool is_clean_attacker(const rules::CardDef& card) noexcept
		{
			return card.type == rules::CardType::creature &&
				!card.is_token &&
				card.power >= 1 &&
				card.toughness >= 1 &&
				!card.keywords.has(rules::Keyword::defender) &&
				!card.keywords.has(rules::Keyword::cant_attack) &&
				card.protection_colors.empty() &&
				!has_positive_tax_modifier(card) &&
				!has_bad_self_static_buff(card);
		}

		bool has_simple_cast_profile(const rules::CardDef& card) noexcept
		{
			return !card.is_token &&
				!card.has_x_cost &&
				card.additional_cost.kind == rules::AdditionalCostKind::none;
		}

		const rules::CardDef* find_academy_land(
			const std::vector<rules::CardDef>& cards,
			std::optional<rules::ManaColor> preferred = std::nullopt,
			bool require_preferred = false) noexcept
		{
			const rules::CardDef* best_preferred = nullptr;
			const rules::CardDef* best_any = nullptr;

			auto better_land = [](const rules::CardDef* candidate, const rules::CardDef* current) noexcept -> bool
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
			if (best_preferred != nullptr)
			{
				return best_preferred;
			}
			if (preferred.has_value() && require_preferred)
			{
				return nullptr;
			}
			return best_any;
		}

		bool cost_payable_by_pack_lands(
			const rules::ManaCost& cost,
			const std::vector<rules::CardDef>& cards) noexcept
		{
			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				if (cost.colored[c] > 0 &&
					find_academy_land(cards, static_cast<rules::ManaColor>(c), true) == nullptr)
				{
					return false;
				}
			}
			return true;
		}

		std::optional<rules::ManaColor> first_card_color(const rules::CardDef* card) noexcept
		{
			if (card == nullptr)
			{
				return std::nullopt;
			}
			if (card->type == rules::CardType::land)
			{
				const auto colors = rules::card_mana_colors(*card);
				return colors.empty() ? std::nullopt : std::optional<rules::ManaColor>(colors.front());
			}
			const rules::ManaColorFlags flags = rules::card_color_flags(*card);
			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				const auto mc = static_cast<rules::ManaColor>(c);
				if (flags.has(mc))
				{
					return mc;
				}
			}
			return std::nullopt;
		}

		void add_lands_for_mana_cost(
			world::PuzzleSideSetup& side,
			const std::vector<rules::CardDef>& cards,
			const rules::ManaCost& cost,
			int extra_generic = 0,
			std::optional<rules::ManaColor> generic_hint = std::nullopt)
		{
			std::optional<rules::ManaColor> fallback_color = generic_hint;
			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				const auto mc = static_cast<rules::ManaColor>(c);
				if (cost.colored[c] > 0 && !fallback_color.has_value())
				{
					fallback_color = mc;
				}
				for (int i = 0; i < cost.colored[c]; ++i)
				{
					if (const rules::CardDef* land = find_academy_land(cards, mc, true))
					{
						side.battlefield.push_back(world::PuzzlePermanentSetup{ land->id });
					}
				}
			}
			const int total_generic = std::max(0, cost.generic + extra_generic);
			if (total_generic > 0)
			{
				if (const rules::CardDef* land = find_academy_land(cards, fallback_color, false))
				{
					for (int i = 0; i < total_generic; ++i)
					{
						side.battlefield.push_back(world::PuzzlePermanentSetup{ land->id });
					}
				}
			}
		}

		void pad_puzzle_libraries(
			world::PuzzleDef& def,
			const std::vector<rules::CardDef>& cards,
			std::size_t min_cards = 4)
		{
			const rules::CardDef* filler = find_academy_land(cards);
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
			while (def.player.library.size() < min_cards)
			{
				def.player.library.insert(def.player.library.begin(), filler->id);
			}
			while (def.opponent.library.size() < min_cards)
			{
				def.opponent.library.push_back(filler->id);
			}
		}

		void push_featured_unique(
			std::vector<std::string>& out,
			const rules::CardDef* card)
		{
			if (card == nullptr || card->id.empty() || card->type == rules::CardType::land)
			{
				return;
			}
			if (std::find(out.begin(), out.end(), card->id) == out.end())
			{
				out.push_back(card->id);
			}
		}

		const rules::CardDef* find_academy_attacker(
			const std::vector<rules::CardDef>& cards,
			int min_power,
			int max_mv,
			bool avoid_double_strike = false,
			std::string_view avoid_id = {},
			bool require_payable_cost = false) noexcept
		{
			const rules::CardDef* best_clean = nullptr;
			const rules::CardDef* best_relaxed = nullptr;
			const rules::CardDef* best_any = nullptr;

			auto better_creature = [](const rules::CardDef* cand, const rules::CardDef* curr) noexcept -> bool
			{
				if (curr == nullptr)
				{
					return true;
				}
				const int cmv = cand->cost.total();
				const int bmv = curr->cost.total();
				if (cmv != bmv)
				{
					return cmv < bmv;
				}
				if (cand->power != curr->power)
				{
					return cand->power < curr->power;
				}
				return cand->name < curr->name;
			};

			for (const rules::CardDef& card : cards)
			{
				if (card.type != rules::CardType::creature || card.is_token)
				{
					continue;
				}
				if (!avoid_id.empty() && card.id == avoid_id)
				{
					continue;
				}
				const bool payable = cost_payable_by_pack_lands(card.cost, cards);
				if (require_payable_cost && !payable)
				{
					continue;
				}
				if (!card.keywords.has(rules::Keyword::defender) &&
					!card.keywords.has(rules::Keyword::cant_attack) &&
					card.power >= 1 &&
					card.toughness >= 1 &&
					better_creature(&card, best_any))
				{
					best_any = &card;
				}
				if (!is_clean_attacker(card) || !payable)
				{
					continue;
				}
				if (better_creature(&card, best_relaxed))
				{
					best_relaxed = &card;
				}
				if (card.power < min_power || card.cost.total() > max_mv)
				{
					continue;
				}
				if (avoid_double_strike && card.keywords.has(rules::Keyword::double_strike))
				{
					continue;
				}
				if (better_creature(&card, best_clean))
				{
					best_clean = &card;
				}
			}

			if (best_clean != nullptr)
			{
				return best_clean;
			}
			if (best_relaxed != nullptr)
			{
				return best_relaxed;
			}
			if (best_any != nullptr)
			{
				return best_any;
			}
			for (const rules::CardDef& card : cards)
			{
				if (card.type == rules::CardType::creature && !card.is_token &&
					(avoid_id.empty() || card.id != avoid_id) &&
					(!require_payable_cost || cost_payable_by_pack_lands(card.cost, cards)))
				{
					return &card;
				}
			}
			return nullptr;
		}

		struct LessonBoardContext
		{
			bool has_friendly_creature = true;
			bool has_opponent_creature = false;
			bool has_support = false;
			bool has_spell_on_stack = false;
			bool has_graveyard_creature = false;
			bool has_graveyard_card = false;
			bool in_combat_attackers = false;
			bool in_combat_blockers = false;
			rules::ManaColorFlags friendly_creature_protection{};
		};

		bool effect_list_has_legal_targets(
			const rules::CardDef& source,
			const rules::SpellEffect& single,
			const std::vector<rules::SpellEffect>& multi,
			const LessonBoardContext& ctx) noexcept
		{
			const bool can_target_friendly =
				ctx.has_friendly_creature &&
				!rules::source_matches_protection(ctx.friendly_creature_protection, &source);
			for (const rules::SpellEffect& eff : rules::resolved_effects(single, multi))
			{
				if (!rules::effect_requires_target(eff))
				{
					continue;
				}
				switch (eff.kind)
				{
				case rules::EffectKind::counter_spell:
					if (!ctx.has_spell_on_stack)
					{
						return false;
					}
					break;
				case rules::EffectKind::reanimate_creature:
					if (!ctx.has_graveyard_creature)
					{
						return false;
					}
					break;
				case rules::EffectKind::return_from_graveyard:
					if (!ctx.has_graveyard_card)
					{
						return false;
					}
					break;
				case rules::EffectKind::destroy_support:
					if (!ctx.has_support)
					{
						return false;
					}
					break;
				case rules::EffectKind::fight:
					if (!can_target_friendly || !ctx.has_opponent_creature)
					{
						return false;
					}
					break;
				case rules::EffectKind::deal_damage:
					if (eff.target == rules::EffectTarget::attacking_creature)
					{
						if (!ctx.in_combat_attackers) return false;
					}
					else if (eff.target == rules::EffectTarget::blocking_creature)
					{
						if (!ctx.in_combat_blockers) return false;
					}
					else if (eff.target != rules::EffectTarget::default_target &&
						eff.target != rules::EffectTarget::any)
					{
						if (!can_target_friendly) return false;
					}
					break;
				case rules::EffectKind::add_charge_counters:
					if (eff.target == rules::EffectTarget::attacking_creature)
					{
						if (!ctx.in_combat_attackers) return false;
					}
					else if (eff.target == rules::EffectTarget::blocking_creature)
					{
						if (!ctx.in_combat_blockers) return false;
					}
					else if (eff.target == rules::EffectTarget::default_target)
					{
						if (!can_target_friendly && !ctx.has_support) return false;
					}
					else if (!can_target_friendly)
					{
						return false;
					}
					break;
				case rules::EffectKind::create_token_copy:
				case rules::EffectKind::destroy_creature:
				case rules::EffectKind::tap_creature:
				case rules::EffectKind::buff_until_eot:
				case rules::EffectKind::add_plus_counters:
				case rules::EffectKind::add_shield_counters:
				case rules::EffectKind::add_minus_counters:
				case rules::EffectKind::add_keyword_counter:
				case rules::EffectKind::add_stun_counters:
				case rules::EffectKind::exile_creature:
				case rules::EffectKind::bounce_creature:
					if (eff.target == rules::EffectTarget::attacking_creature)
					{
						if (!ctx.in_combat_attackers) return false;
					}
					else if (eff.target == rules::EffectTarget::blocking_creature)
					{
						if (!ctx.in_combat_blockers) return false;
					}
					else if (!can_target_friendly)
					{
						return false;
					}
					break;
				case rules::EffectKind::none:
				case rules::EffectKind::draw_cards:
				case rules::EffectKind::gain_life:
				case rules::EffectKind::create_tokens:
				case rules::EffectKind::deal_damage_all:
				case rules::EffectKind::destroy_all_creatures:
				case rules::EffectKind::scry:
				case rules::EffectKind::mill:
				case rules::EffectKind::discard_opponent:
				case rules::EffectKind::add_mana:
				case rules::EffectKind::opponent_sacrifices:
				case rules::EffectKind::drain_life:
				case rules::EffectKind::fetch_basic_land:
				case rules::EffectKind::prevent_combat_damage:
					break;
				}
			}
			return true;
		}

		bool effect_list_targets_player_damage(
			const rules::SpellEffect& single,
			const std::vector<rules::SpellEffect>& multi) noexcept
		{
			for (const rules::SpellEffect& eff : rules::resolved_effects(single, multi))
			{
				if (!eff.use_x &&
					eff.kind == rules::EffectKind::deal_damage &&
					(eff.target == rules::EffectTarget::default_target ||
					 eff.target == rules::EffectTarget::any))
				{
					return true;
				}
			}
			return false;
		}

		bool effect_list_clean_stack_burn(
			const rules::SpellEffect& single,
			const std::vector<rules::SpellEffect>& multi) noexcept
		{
			for (const rules::SpellEffect& eff : rules::resolved_effects(single, multi))
			{
				if (!rules::effect_requires_target(eff))
				{
					continue;
				}
				if (eff.kind != rules::EffectKind::deal_damage ||
					(eff.target != rules::EffectTarget::default_target &&
					 eff.target != rules::EffectTarget::any))
				{
					return false;
				}
			}
			return true;
		}

		int effect_list_direct_player_damage(
			const rules::SpellEffect& single,
			const std::vector<rules::SpellEffect>& multi) noexcept
		{
			int dmg = 0;
			for (const rules::SpellEffect& eff : rules::resolved_effects(single, multi))
			{
				if (eff.use_x)
				{
					continue;
				}
				if (eff.kind == rules::EffectKind::deal_damage &&
					(eff.target == rules::EffectTarget::default_target ||
					 eff.target == rules::EffectTarget::any))
				{
					dmg += std::max(0, eff.amount);
				}
				else if (eff.kind == rules::EffectKind::drain_life)
				{
					dmg += std::max(0, eff.amount);
				}
			}
			return dmg;
		}

		int effect_list_life_gain(
			const rules::SpellEffect& single,
			const std::vector<rules::SpellEffect>& multi) noexcept
		{
			int gain = 0;
			for (const rules::SpellEffect& eff : rules::resolved_effects(single, multi))
			{
				if (eff.use_x)
				{
					continue;
				}
				if (eff.kind == rules::EffectKind::gain_life ||
					eff.kind == rules::EffectKind::drain_life)
				{
					gain += std::max(0, eff.amount);
				}
			}
			return gain;
		}

		int effect_list_power_boost(
			const rules::SpellEffect& single,
			const std::vector<rules::SpellEffect>& multi,
			int target_toughness = 1) noexcept
		{
			if (target_toughness <= 0)
			{
				return 0;
			}
			int boost = 0;
			int toughness_delta = 0;
			for (const rules::SpellEffect& eff : rules::resolved_effects(single, multi))
			{
				const bool targets_friendly_creature =
					eff.target == rules::EffectTarget::friendly_creature ||
					eff.target == rules::EffectTarget::creature ||
					eff.target == rules::EffectTarget::default_target;
				if (eff.kind == rules::EffectKind::buff_until_eot && targets_friendly_creature)
				{
					if (eff.grants_keywords.has(rules::Keyword::defender) ||
						eff.grants_keywords.has(rules::Keyword::cant_attack))
					{
						return 0;
					}
					if (!eff.use_x)
					{
						boost += eff.power_delta;
						toughness_delta += eff.toughness_delta;
					}
				}
				else if (eff.kind == rules::EffectKind::add_plus_counters &&
					targets_friendly_creature && !eff.use_x)
				{
					boost += std::max(0, eff.amount);
					toughness_delta += std::max(0, eff.amount);
				}
				else if (eff.kind == rules::EffectKind::add_minus_counters &&
					targets_friendly_creature && !eff.use_x)
				{
					boost -= std::max(0, eff.amount);
					toughness_delta -= std::max(0, eff.amount);
				}
			}
			if (target_toughness + toughness_delta <= 0 || boost <= 0)
			{
				return 0;
			}
			return boost;
		}

		bool effect_list_has_kind(
			const rules::SpellEffect& single,
			const std::vector<rules::SpellEffect>& multi,
			rules::EffectKind kind) noexcept
		{
			for (const rules::SpellEffect& eff : rules::resolved_effects(single, multi))
			{
				if (eff.kind == kind)
				{
					return true;
				}
			}
			return false;
		}

		const rules::CardDef* find_pump_spell(
			const std::vector<rules::CardDef>& cards,
			int& out_power_boost,
			const LessonBoardContext& board_ctx,
			int target_toughness) noexcept
		{
			out_power_boost = 0;
			const rules::CardDef* best = nullptr;
			int best_boost = 0;
			for (const rules::CardDef& card : cards)
			{
				if (!has_simple_cast_profile(card) ||
					(card.type != rules::CardType::instant && card.type != rules::CardType::sorcery) ||
					!card.modal_options.empty() ||
					!cost_payable_by_pack_lands(card.cost, cards) ||
					!effect_list_has_legal_targets(card, card.effect, card.effects, board_ctx))
				{
					continue;
				}
				const int boost = effect_list_power_boost(card.effect, card.effects, target_toughness);
				if (boost <= 0)
				{
					continue;
				}
				if (best == nullptr ||
					card.cost.total() < best->cost.total() ||
					(card.cost.total() == best->cost.total() && boost > best_boost))
				{
					best = &card;
					best_boost = boost;
				}
			}
			out_power_boost = best_boost;
			return best;
		}

		const rules::CardDef* find_direct_burn_spell(
			const std::vector<rules::CardDef>& cards,
			int min_damage,
			int& out_damage,
			const LessonBoardContext& board_ctx,
			bool stack_threat_only = false,
			bool* out_targets_player = nullptr) noexcept
		{
			out_damage = 0;
			if (out_targets_player != nullptr)
			{
				*out_targets_player = false;
			}
			const rules::CardDef* best = nullptr;
			int best_dmg = 0;
			for (const rules::CardDef& card : cards)
			{
				if (!has_simple_cast_profile(card) ||
					(card.type != rules::CardType::instant && card.type != rules::CardType::sorcery) ||
					!card.modal_options.empty() ||
					!cost_payable_by_pack_lands(card.cost, cards))
				{
					continue;
				}
				if (stack_threat_only)
				{
					if (!effect_list_clean_stack_burn(card.effect, card.effects))
					{
						continue;
					}
				}
				else if (!effect_list_has_legal_targets(card, card.effect, card.effects, board_ctx))
				{
					continue;
				}
				const int dmg = effect_list_direct_player_damage(card.effect, card.effects);
				if (dmg < min_damage)
				{
					continue;
				}
				if (best == nullptr ||
					card.cost.total() < best->cost.total() ||
					(card.cost.total() == best->cost.total() && dmg < best_dmg))
				{
					best = &card;
					best_dmg = dmg;
				}
			}
			out_damage = best_dmg;
			if (out_targets_player != nullptr && best != nullptr)
			{
				*out_targets_player = effect_list_targets_player_damage(best->effect, best->effects);
			}
			return best;
		}

		std::uint64_t seed_for_academy_lesson(AcademyLessonId id) noexcept
		{
			switch (id)
			{
			case AcademyLessonId::basics_combat: return 3001;
			case AcademyLessonId::stack_instants: return 3002;
			case AcademyLessonId::equipment_auras: return 3003;
			case AcademyLessonId::modal_cycling: return 3004;
			case AcademyLessonId::graveyard_flashback: return 3005;
			case AcademyLessonId::sagas_triggers: return 3006;
			}
			return 3001;
		}

		const char* fallback_title_for_lesson(AcademyLessonId id) noexcept
		{
			switch (id)
			{
			case AcademyLessonId::basics_combat: return "Basics & Combat";
			case AcademyLessonId::stack_instants: return "Stack & Instants";
			case AcademyLessonId::equipment_auras: return "Equipment & Auras";
			case AcademyLessonId::modal_cycling: return "Modal & Cycling";
			case AcademyLessonId::graveyard_flashback: return "Graveyard & Flashback";
			case AcademyLessonId::sagas_triggers: return "Sagas & Triggers";
			}
			return "Academy Lesson";
		}

		void sync_preset_spec(const world::PackData& pack, AcademyLessonPreset& preset)
		{
			preset.puzzle_def.id = preset.lesson_id;
			preset.puzzle_def.title = preset.title;
			preset.puzzle_def.difficulty = world::PuzzleDifficulty::easy;
			preset.puzzle_def.description = preset.summary;
			preset.puzzle_def.hint = preset.coaching_steps.empty()
				? preset.summary
				: preset.coaching_steps.front();
			preset.puzzle_def.hints = preset.coaching_steps;
			preset.puzzle_def.reward_currency = preset.reward_currency;
			preset.puzzle_def.turn_limit = std::max(1, preset.turn_limit);
			preset.puzzle_def.starting_phase = rules::Phase::main_1;
			preset.puzzle_def.opponent_ai_tier = rules::AiDifficulty::rookie;
			preset.puzzle_def.goal = preset.goal;
			preset.puzzle_def.starting_active_player = 0;
			preset.puzzle_def.is_lesson = true;

			preset.puzzle_def.player.life = std::max(1, preset.puzzle_def.player.life);
			preset.puzzle_def.opponent.life = std::max(1, preset.puzzle_def.opponent.life);

			pad_puzzle_libraries(preset.puzzle_def, pack.cards);

			preset.spec = world::to_rules_puzzle_spec(preset.puzzle_def);
			preset.spec.max_creature_slots = std::max(1, pack.max_creature_slots);
			preset.spec.max_support_slots = std::max(1, pack.max_support_slots);
			preset.spec.seed = preset.seed;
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
		return npc_id == tutorial_npc_id ||
			npc_id == tutorial_lesson_2_npc_id ||
			npc_id.starts_with(academy_lesson_npc_prefix);
	}

	const std::vector<AcademyLessonId>& all_academy_lesson_ids() noexcept
	{
		static const std::vector<AcademyLessonId> ids = {
			AcademyLessonId::basics_combat,
			AcademyLessonId::stack_instants,
			AcademyLessonId::equipment_auras,
			AcademyLessonId::modal_cycling,
			AcademyLessonId::graveyard_flashback,
			AcademyLessonId::sagas_triggers,
		};
		return ids;
	}

	std::string_view to_string(AcademyLessonId id) noexcept
	{
		switch (id)
		{
		case AcademyLessonId::basics_combat: return "lesson_basics_combat";
		case AcademyLessonId::stack_instants: return "lesson_stack_instants";
		case AcademyLessonId::equipment_auras: return "lesson_equipment_auras";
		case AcademyLessonId::modal_cycling: return "lesson_modal_cycling";
		case AcademyLessonId::graveyard_flashback: return "lesson_graveyard_flashback";
		case AcademyLessonId::sagas_triggers: return "lesson_sagas_triggers";
		}
		return "lesson_basics_combat";
	}

	std::optional<AcademyLessonId> parse_academy_lesson_id(std::string_view lesson_id) noexcept
	{
		for (const AcademyLessonId id : all_academy_lesson_ids())
		{
			if (to_string(id) == lesson_id)
			{
				return id;
			}
		}
		return std::nullopt;
	}

	std::string academy_lesson_npc_id(AcademyLessonId id)
	{
		switch (id)
		{
		case AcademyLessonId::basics_combat: return "__academy_lesson_basics_combat__";
		case AcademyLessonId::stack_instants: return "__academy_lesson_stack_instants__";
		case AcademyLessonId::equipment_auras: return "__academy_lesson_equipment_auras__";
		case AcademyLessonId::modal_cycling: return "__academy_lesson_modal_cycling__";
		case AcademyLessonId::graveyard_flashback: return "__academy_lesson_graveyard_flashback__";
		case AcademyLessonId::sagas_triggers: return "__academy_lesson_sagas_triggers__";
		}
		return "__academy_lesson_basics_combat__";
	}

	AcademyLessonPreset build_academy_lesson(
		const world::PackData& pack,
		AcademyLessonId id)
	{
		AcademyLessonPreset preset;
		preset.id = id;
		preset.lesson_id = std::string(to_string(id));
		preset.seed = seed_for_academy_lesson(id);

		if (const world::LessonDef* meta = world::find_lesson(preset.lesson_id);
			meta != nullptr)
		{
			preset.title = meta->title;
			preset.summary = meta->summary;
			preset.focus_topic = meta->focus_topic;
			preset.coaching_steps = meta->coaching_steps;
			preset.reward_currency = meta->reward_currency;
			preset.turn_limit = meta->turn_limit;
			preset.goal = meta->goal;
		}
		else
		{
			preset.title = fallback_title_for_lesson(id);
			preset.summary = "Practice core duel mechanics.";
		}

		preset.puzzle_def.player.life = 10;
		preset.puzzle_def.opponent.life = 4;

		const auto& cards = pack.cards;
		const rules::CardDef* attacker = find_academy_attacker(cards, 2, 4, true);
		if (attacker == nullptr)
		{
			preset.used_fallback = true;
			preset.fallback_note = "Pack lacks a playable creature for this lesson.";
			sync_preset_spec(pack, preset);
			return preset;
		}
		const rules::ManaColorFlags attacker_prot = effective_self_protection_colors(*attacker);
		const int attacker_toughness = effective_self_toughness(*attacker);

		switch (id)
		{
		case AcademyLessonId::basics_combat:
		{
			const rules::CardDef* hand_creature =
				find_academy_attacker(cards, 1, 3, false, attacker->id, true);
			preset.puzzle_def.player.battlefield.push_back(
				world::PuzzlePermanentSetup{ attacker->id });
			push_featured_unique(preset.featured_card_ids, attacker);

			if (hand_creature != nullptr)
			{
				preset.puzzle_def.player.hand.push_back(hand_creature->id);
				push_featured_unique(preset.featured_card_ids, hand_creature);
				if (const rules::CardDef* hand_land =
					find_academy_land(cards, first_card_color(hand_creature)))
				{
					preset.puzzle_def.player.hand.push_back(hand_land->id);
				}
				add_lands_for_mana_cost(
					preset.puzzle_def.player, cards, hand_creature->cost, 0,
					first_card_color(hand_creature));
			}
			else if (cost_payable_by_pack_lands(attacker->cost, cards))
			{
				preset.puzzle_def.player.hand.push_back(attacker->id);
				add_lands_for_mana_cost(
					preset.puzzle_def.player, cards, attacker->cost, 0,
					first_card_color(attacker));
			}
			preset.puzzle_def.opponent.life = std::max(1, attacker->power);
			break;
		}

		case AcademyLessonId::stack_instants:
		{
			preset.goal = rules::PuzzleGoal::survive;
			preset.puzzle_def.opponent.life = 10;

			LessonBoardContext stack_ctx;
			stack_ctx.has_friendly_creature = true;
			stack_ctx.friendly_creature_protection = attacker_prot;

			int burn_dmg = 0;
			bool opp_burn_targets_player = false;
			const rules::CardDef* opp_burn = find_direct_burn_spell(
				cards, 2, burn_dmg, stack_ctx, true, &opp_burn_targets_player);
			if (opp_burn == nullptr)
			{
				opp_burn = find_direct_burn_spell(
					cards, 1, burn_dmg, stack_ctx, true, &opp_burn_targets_player);
			}
			stack_ctx.has_spell_on_stack = (opp_burn != nullptr);

			// Prefer gain_life instant, then counter_spell, then drain_life, then any instant.
			const rules::CardDef* gain_instant = nullptr;
			int gain_amount = 0;
			const rules::CardDef* counter_instant = nullptr;
			const rules::CardDef* drain_instant = nullptr;
			const rules::CardDef* any_instant = nullptr;

			for (const rules::CardDef& card : cards)
			{
				if (!has_simple_cast_profile(card) ||
					card.type != rules::CardType::instant ||
					!card.modal_options.empty() ||
					!cost_payable_by_pack_lands(card.cost, cards) ||
					!effect_list_has_legal_targets(card, card.effect, card.effects, stack_ctx))
				{
					continue;
				}
				if (any_instant == nullptr || card.cost.total() < any_instant->cost.total())
				{
					any_instant = &card;
				}
				if (effect_list_has_kind(card.effect, card.effects, rules::EffectKind::counter_spell))
				{
					if (counter_instant == nullptr ||
						card.cost.total() < counter_instant->cost.total())
					{
						counter_instant = &card;
					}
				}
				const int lg = effect_list_life_gain(card.effect, card.effects);
				if (lg >= 2 &&
					!effect_list_has_kind(card.effect, card.effects, rules::EffectKind::drain_life))
				{
					if (gain_instant == nullptr ||
						card.cost.total() < gain_instant->cost.total() ||
						(card.cost.total() == gain_instant->cost.total() && lg > gain_amount))
					{
						gain_instant = &card;
						gain_amount = lg;
					}
				}
				else if (lg >= 1 &&
					effect_list_has_kind(card.effect, card.effects, rules::EffectKind::drain_life))
				{
					if (drain_instant == nullptr ||
						card.cost.total() < drain_instant->cost.total())
					{
						drain_instant = &card;
					}
				}
			}

			const rules::CardDef* defense = gain_instant != nullptr
				? gain_instant
				: (counter_instant != nullptr
					? counter_instant
					: (drain_instant != nullptr ? drain_instant : any_instant));
			const bool has_stack_answer =
				(gain_instant != nullptr || counter_instant != nullptr || drain_instant != nullptr);

			preset.puzzle_def.player.battlefield.push_back(
				world::PuzzlePermanentSetup{ attacker->id });
			push_featured_unique(preset.featured_card_ids, attacker);

			if (defense != nullptr && opp_burn != nullptr && has_stack_answer)
			{
				preset.puzzle_def.player.life = std::max(1, burn_dmg);
				preset.puzzle_def.player.hand.push_back(defense->id);
				add_lands_for_mana_cost(
					preset.puzzle_def.player, cards, defense->cost, 0,
					first_card_color(defense));

				world::PuzzleStackItemSetup stack_item;
				stack_item.card_id = opp_burn->id;
				stack_item.controller = 1;
				if (opp_burn_targets_player)
				{
					stack_item.target = { rules::TargetKind::player, 0 };
				}
				preset.puzzle_def.starting_stack.push_back(std::move(stack_item));

				push_featured_unique(preset.featured_card_ids, defense);
				push_featured_unique(preset.featured_card_ids, opp_burn);
			}
			else
			{
				preset.used_fallback = true;
				preset.fallback_note = (opp_burn == nullptr)
					? "Pack lacks a direct-damage spell for the stack drill; practicing survival posture."
					: "Pack lacks a defensive instant (life gain or counter); practicing survival posture.";
				preset.puzzle_def.player.life = 4;
				if (defense != nullptr)
				{
					preset.puzzle_def.player.hand.push_back(defense->id);
					add_lands_for_mana_cost(
						preset.puzzle_def.player, cards, defense->cost, 0,
						first_card_color(defense));
					push_featured_unique(preset.featured_card_ids, defense);
				}
				else
				{
					add_lands_for_mana_cost(
						preset.puzzle_def.player, cards, attacker->cost, 0,
						first_card_color(attacker));
				}
			}
			break;
		}

		case AcademyLessonId::equipment_auras:
		{
			auto attachment_ok = [&](const rules::CardDef& card) noexcept -> bool
			{
				return !card.grants_keywords.has(rules::Keyword::defender) &&
					!card.grants_keywords.has(rules::Keyword::cant_attack) &&
					!has_positive_tax_modifier(card) &&
					!has_bad_creature_static_buff(card, *attacker) &&
					attacker_toughness + card.grants_toughness >= 1 &&
					!rules::source_matches_protection(attacker_prot, &card) &&
					!rules::source_matches_protection(card.grants_protection_colors, &card);
			};

			std::vector<const rules::CardDef*> equips;
			std::vector<const rules::CardDef*> auras;

			for (const rules::CardDef& card : cards)
			{
				if (!has_simple_cast_profile(card))
				{
					continue;
				}
				if (card.type == rules::CardType::artifact &&
					card.is_equipment && card.grants_power > 0 &&
					cost_payable_by_pack_lands(card.equip_cost, cards) &&
					attachment_ok(card))
				{
					equips.push_back(&card);
				}
				if (card.type == rules::CardType::enchantment &&
					card.is_aura && card.grants_power > 0 &&
					cost_payable_by_pack_lands(card.cost, cards) &&
					attachment_ok(card))
				{
					auras.push_back(&card);
				}
			}

			std::sort(equips.begin(), equips.end(),
				[](const rules::CardDef* a, const rules::CardDef* b) noexcept
				{
					if (a->equip_cost.total() != b->equip_cost.total())
					{
						return a->equip_cost.total() < b->equip_cost.total();
					}
					if (a->grants_power != b->grants_power)
					{
						return a->grants_power > b->grants_power;
					}
					return a->name < b->name;
				});
			std::sort(auras.begin(), auras.end(),
				[](const rules::CardDef* a, const rules::CardDef* b) noexcept
				{
					if (a->cost.total() != b->cost.total())
					{
						return a->cost.total() < b->cost.total();
					}
					if (a->grants_power != b->grants_power)
					{
						return a->grants_power > b->grants_power;
					}
					return a->name < b->name;
				});

			const rules::CardDef* equip = nullptr;
			const rules::CardDef* aura = nullptr;
			int best_pair_cost = 0;
			int best_pair_power = 0;
			for (const rules::CardDef* e : equips)
			{
				for (const rules::CardDef* a : auras)
				{
					if (rules::source_matches_protection(e->grants_protection_colors, a) ||
						rules::source_matches_protection(a->grants_protection_colors, e) ||
						attacker_toughness + e->grants_toughness + a->grants_toughness < 1)
					{
						continue;
					}
					const int pair_cost = e->equip_cost.total() + a->cost.total();
					const int pair_power = e->grants_power + a->grants_power;
					if (equip == nullptr ||
						pair_cost < best_pair_cost ||
						(pair_cost == best_pair_cost && pair_power > best_pair_power))
					{
						equip = e;
						aura = a;
						best_pair_cost = pair_cost;
						best_pair_power = pair_power;
					}
				}
			}
			if (equip == nullptr && aura == nullptr)
			{
				if (!equips.empty())
				{
					equip = equips.front();
				}
				else if (!auras.empty())
				{
					aura = auras.front();
				}
			}

			preset.puzzle_def.player.battlefield.push_back(
				world::PuzzlePermanentSetup{ attacker->id });
			push_featured_unique(preset.featured_card_ids, attacker);
			int target_life = std::max(1, attacker->power);

			if (equip != nullptr || aura != nullptr)
			{
				if (equip != nullptr)
				{
					preset.puzzle_def.player.battlefield.push_back(
						world::PuzzlePermanentSetup{ equip->id });
					add_lands_for_mana_cost(
						preset.puzzle_def.player, cards, equip->equip_cost, 0,
						first_card_color(equip));
					target_life += equip->grants_power;
					push_featured_unique(preset.featured_card_ids, equip);
				}
				if (aura != nullptr)
				{
					preset.puzzle_def.player.hand.push_back(aura->id);
					add_lands_for_mana_cost(
						preset.puzzle_def.player, cards, aura->cost, 0,
						first_card_color(aura));
					target_life += aura->grants_power;
					push_featured_unique(preset.featured_card_ids, aura);
				}
			}
			else
			{
				preset.used_fallback = true;
				LessonBoardContext equip_ctx;
				equip_ctx.has_friendly_creature = true;
				equip_ctx.friendly_creature_protection = attacker_prot;
				int pump_boost = 0;
				if (const rules::CardDef* pump = find_pump_spell(cards, pump_boost, equip_ctx, attacker_toughness);
					pump != nullptr)
				{
					preset.fallback_note =
						"Pack lacks Equipment and Aura cards; practicing stat-boost lethal instead.";
					preset.puzzle_def.player.hand.push_back(pump->id);
					add_lands_for_mana_cost(
						preset.puzzle_def.player, cards, pump->cost, 0,
						first_card_color(pump));
					target_life += pump_boost;
					push_featured_unique(preset.featured_card_ids, pump);
				}
				else
				{
					preset.fallback_note =
						"Pack lacks Equipment, Auras, and buff spells; practicing basic combat instead.";
					add_lands_for_mana_cost(
						preset.puzzle_def.player, cards, attacker->cost, 0,
						first_card_color(attacker));
				}
			}

			preset.puzzle_def.opponent.life = std::max(1, target_life);
			break;
		}

		case AcademyLessonId::modal_cycling:
		{
			LessonBoardContext modal_ctx;
			modal_ctx.has_friendly_creature = true;
			modal_ctx.friendly_creature_protection = attacker_prot;

			const rules::CardDef* modal = nullptr;
			int modal_bonus = 0;
			const rules::CardDef* cycler = nullptr;

			for (const rules::CardDef& card : cards)
			{
				if (!has_simple_cast_profile(card) ||
					!cost_payable_by_pack_lands(card.cost, cards))
				{
					continue;
				}
				if (card.modal_options.size() >= 2 &&
					(card.type == rules::CardType::instant ||
					 card.type == rules::CardType::sorcery))
				{
					bool any_legal_mode = false;
					int best_opt = 0;
					for (const rules::ModalOption& opt : card.modal_options)
					{
						if (!effect_list_has_legal_targets(card, opt.effect, opt.effects, modal_ctx))
						{
							continue;
						}
						any_legal_mode = true;
						best_opt = std::max(
							best_opt,
							effect_list_direct_player_damage(opt.effect, opt.effects));
						best_opt = std::max(
							best_opt,
							effect_list_power_boost(opt.effect, opt.effects, attacker_toughness));
					}
					if (!any_legal_mode)
					{
						continue;
					}
					const bool better =
						modal == nullptr ||
						((best_opt > 0) && (modal_bonus == 0)) ||
						(((best_opt > 0) == (modal_bonus > 0)) &&
						 card.cost.total() < modal->cost.total());
					if (better)
					{
						modal = &card;
						modal_bonus = best_opt;
					}
				}
			}

			for (const rules::CardDef& card : cards)
			{
				if (card.is_token || !card.cycling_cost.has_value() ||
					!cost_payable_by_pack_lands(*card.cycling_cost, cards))
				{
					continue;
				}
				if (modal != nullptr && card.id == modal->id)
				{
					continue;
				}
				if (cycler == nullptr ||
					card.cycling_cost->total() < cycler->cycling_cost->total())
				{
					cycler = &card;
				}
			}
			if (cycler == nullptr)
			{
				for (const rules::CardDef& card : cards)
				{
					if (!card.is_token && card.cycling_cost.has_value() &&
						cost_payable_by_pack_lands(*card.cycling_cost, cards))
					{
						cycler = &card;
						break;
					}
				}
			}

			preset.puzzle_def.player.battlefield.push_back(
				world::PuzzlePermanentSetup{ attacker->id });
			push_featured_unique(preset.featured_card_ids, attacker);
			int target_life = std::max(1, attacker->power);

			if (modal != nullptr || cycler != nullptr)
			{
				if (modal != nullptr)
				{
					preset.puzzle_def.player.hand.push_back(modal->id);
					add_lands_for_mana_cost(
						preset.puzzle_def.player, cards, modal->cost, 0,
						first_card_color(modal));
					target_life = std::max(target_life, attacker->power + modal_bonus);
					push_featured_unique(preset.featured_card_ids, modal);
				}
				if (cycler != nullptr)
				{
					preset.puzzle_def.player.hand.push_back(cycler->id);
					add_lands_for_mana_cost(
						preset.puzzle_def.player, cards, *cycler->cycling_cost, 0,
						first_card_color(cycler));
					push_featured_unique(preset.featured_card_ids, cycler);

					// Stack a rewarding top card (library.back()) for the cycling draw.
					int finisher_bonus = 0;
					const rules::CardDef* draw_reward =
						find_direct_burn_spell(cards, 1, finisher_bonus, modal_ctx);
					if (draw_reward == nullptr)
					{
						draw_reward =
							find_pump_spell(cards, finisher_bonus, modal_ctx, attacker_toughness);
					}
					if (draw_reward == nullptr && cost_payable_by_pack_lands(attacker->cost, cards))
					{
						draw_reward = attacker;
					}
					if (draw_reward != nullptr)
					{
						add_lands_for_mana_cost(
							preset.puzzle_def.player, cards, draw_reward->cost, 0,
							first_card_color(draw_reward));
						if (modal == nullptr)
						{
							target_life = std::max(target_life, attacker->power + finisher_bonus);
						}
						preset.puzzle_def.player.library.push_back(draw_reward->id);
					}
				}
			}
			else
			{
				preset.used_fallback = true;
				const rules::CardDef* draw_spell = nullptr;
				for (const rules::CardDef& card : cards)
				{
					if (has_simple_cast_profile(card) &&
						(card.type == rules::CardType::instant ||
						 card.type == rules::CardType::sorcery) &&
						card.modal_options.empty() &&
						cost_payable_by_pack_lands(card.cost, cards) &&
						effect_list_has_legal_targets(card, card.effect, card.effects, modal_ctx) &&
						effect_list_has_kind(card.effect, card.effects, rules::EffectKind::draw_cards))
					{
						if (draw_spell == nullptr || card.cost.total() < draw_spell->cost.total())
						{
							draw_spell = &card;
						}
					}
				}
				if (draw_spell != nullptr)
				{
					preset.fallback_note =
						"Pack lacks modal and cycling cards; practicing card-draw combat instead.";
					preset.puzzle_def.player.hand.push_back(draw_spell->id);
					add_lands_for_mana_cost(
						preset.puzzle_def.player, cards, draw_spell->cost, 0,
						first_card_color(draw_spell));
					push_featured_unique(preset.featured_card_ids, draw_spell);
				}
				else
				{
					preset.fallback_note =
						"Pack lacks modal, cycling, and draw spells; practicing basic combat instead.";
					add_lands_for_mana_cost(
						preset.puzzle_def.player, cards, attacker->cost, 0,
						first_card_color(attacker));
				}
			}

			preset.puzzle_def.opponent.life = std::max(1, target_life);
			break;
		}

		case AcademyLessonId::graveyard_flashback:
		{
			const rules::CardDef* fb = nullptr;
			int fb_rank = -1;
			int fb_bonus = 0;
			bool fb_seed_gy_creature = false;

			auto evaluate_fb_effects = [&](
				const rules::CardDef& card,
				const rules::SpellEffect& eff,
				const std::vector<rules::SpellEffect>& effs,
				int& out_rank,
				int& out_bonus,
				bool& out_seed_gy) noexcept -> bool
			{
				const bool reanim = effect_list_has_kind(
					eff, effs, rules::EffectKind::reanimate_creature);
				const bool ret_gy = effect_list_has_kind(
					eff, effs, rules::EffectKind::return_from_graveyard);
				const bool needs_gy = reanim || ret_gy;
				LessonBoardContext fb_ctx;
				fb_ctx.has_friendly_creature = true;
				fb_ctx.friendly_creature_protection = attacker_prot;
				fb_ctx.has_graveyard_creature = needs_gy;
				fb_ctx.has_graveyard_card = needs_gy;
				if (!effect_list_has_legal_targets(card, eff, effs, fb_ctx))
				{
					return false;
				}
				const int dmg = effect_list_direct_player_damage(eff, effs);
				const int boost = effect_list_power_boost(eff, effs, attacker_toughness);
				out_seed_gy = needs_gy;
				if (dmg > 0)
				{
					out_rank = 3;
					out_bonus = dmg;
				}
				else if (boost > 0)
				{
					out_rank = 2;
					out_bonus = boost;
				}
				else if (needs_gy)
				{
					out_rank = 1;
					out_bonus = 0;
				}
				else
				{
					out_rank = 0;
					out_bonus = 0;
				}
				return true;
			};

			for (const rules::CardDef& card : cards)
			{
				if (!has_simple_cast_profile(card) ||
					!card.flashback_cost.has_value() ||
					!cost_payable_by_pack_lands(*card.flashback_cost, cards))
				{
					continue;
				}

				bool any_legal = false;
				int rank = -1;
				int bonus = 0;
				bool seed_gy = false;
				if (card.modal_options.empty())
				{
					any_legal = evaluate_fb_effects(
						card, card.effect, card.effects, rank, bonus, seed_gy);
				}
				else
				{
					for (const rules::ModalOption& opt : card.modal_options)
					{
						int opt_rank = -1;
						int opt_bonus = 0;
						bool opt_seed_gy = false;
						if (evaluate_fb_effects(
								card, opt.effect, opt.effects, opt_rank, opt_bonus, opt_seed_gy))
						{
							if (!any_legal || opt_rank > rank ||
								(opt_rank == rank && opt_bonus > bonus))
							{
								any_legal = true;
								rank = opt_rank;
								bonus = opt_bonus;
								seed_gy = opt_seed_gy;
							}
						}
					}
				}
				if (!any_legal)
				{
					continue;
				}

				if (fb == nullptr ||
					rank > fb_rank ||
					(rank == fb_rank && card.flashback_cost->total() < fb->flashback_cost->total()))
				{
					fb = &card;
					fb_rank = rank;
					fb_bonus = bonus;
					fb_seed_gy_creature = seed_gy;
				}
			}

			preset.puzzle_def.player.battlefield.push_back(
				world::PuzzlePermanentSetup{ attacker->id });
			push_featured_unique(preset.featured_card_ids, attacker);
			int target_life = std::max(1, attacker->power);

			if (fb != nullptr)
			{
				preset.puzzle_def.player.graveyard.push_back(fb->id);
				if (fb_seed_gy_creature)
				{
					preset.puzzle_def.player.graveyard.push_back(attacker->id);
				}
				add_lands_for_mana_cost(
					preset.puzzle_def.player, cards, *fb->flashback_cost, 0,
					first_card_color(fb));
				target_life += fb_bonus;
				push_featured_unique(preset.featured_card_ids, fb);
			}
			else
			{
				preset.used_fallback = true;
				LessonBoardContext rec_ctx;
				rec_ctx.has_friendly_creature = true;
				rec_ctx.friendly_creature_protection = attacker_prot;
				rec_ctx.has_graveyard_creature = true;
				rec_ctx.has_graveyard_card = true;

				const rules::CardDef* recursion = nullptr;
				for (const rules::CardDef& card : cards)
				{
					if (has_simple_cast_profile(card) &&
						(card.type == rules::CardType::instant ||
						 card.type == rules::CardType::sorcery) &&
						card.modal_options.empty() &&
						cost_payable_by_pack_lands(card.cost, cards) &&
						effect_list_has_legal_targets(card, card.effect, card.effects, rec_ctx) &&
						(effect_list_has_kind(card.effect, card.effects, rules::EffectKind::reanimate_creature) ||
						 effect_list_has_kind(card.effect, card.effects, rules::EffectKind::return_from_graveyard)))
					{
						if (recursion == nullptr || card.cost.total() < recursion->cost.total())
						{
							recursion = &card;
						}
					}
				}
				if (recursion != nullptr)
				{
					preset.fallback_note =
						"Pack lacks Flashback cards; practicing graveyard recursion instead.";
					preset.puzzle_def.player.graveyard.push_back(attacker->id);
					preset.puzzle_def.player.hand.push_back(recursion->id);
					add_lands_for_mana_cost(
						preset.puzzle_def.player, cards, recursion->cost, 0,
						first_card_color(recursion));
					push_featured_unique(preset.featured_card_ids, recursion);
				}
				else
				{
					preset.fallback_note =
						"Pack lacks Flashback and recursion cards; practicing basic combat instead.";
					add_lands_for_mana_cost(
						preset.puzzle_def.player, cards, attacker->cost, 0,
						first_card_color(attacker));
				}
			}

			preset.puzzle_def.opponent.life = std::max(1, target_life);
			break;
		}

		case AcademyLessonId::sagas_triggers:
		{
			const rules::CardDef* saga = nullptr;
			for (const rules::CardDef& card : cards)
			{
				if (!has_simple_cast_profile(card) || !rules::is_saga(card) ||
					!cost_payable_by_pack_lands(card.cost, cards))
				{
					continue;
				}
				const bool multi_ch = card.saga_chapters.size() >= 2;
				const bool curr_multi = saga != nullptr && saga->saga_chapters.size() >= 2;
				if (saga == nullptr ||
					(multi_ch && !curr_multi) ||
					(multi_ch == curr_multi && card.cost.total() < saga->cost.total()))
				{
					saga = &card;
				}
			}

			const rules::CardDef* trig_creature = nullptr;
			for (const rules::CardDef& card : cards)
			{
				if (!is_clean_attacker(card) || card.triggers.empty() ||
					!cost_payable_by_pack_lands(card.cost, cards))
				{
					continue;
				}
				if (trig_creature == nullptr || card.cost.total() < trig_creature->cost.total())
				{
					trig_creature = &card;
				}
			}

			const rules::CardDef* body = (trig_creature != nullptr) ? trig_creature : attacker;
			preset.puzzle_def.player.battlefield.push_back(
				world::PuzzlePermanentSetup{ body->id });
			push_featured_unique(preset.featured_card_ids, body);

			if (saga != nullptr)
			{
				world::PuzzlePermanentSetup saga_perm;
				saga_perm.card_id = saga->id;
				saga_perm.saga_lore_counters = 1;
				preset.puzzle_def.player.battlefield.push_back(std::move(saga_perm));
				preset.puzzle_def.player.hand.push_back(saga->id);
				add_lands_for_mana_cost(
					preset.puzzle_def.player, cards, saga->cost, 0,
					first_card_color(saga));
				push_featured_unique(preset.featured_card_ids, saga);
			}
			else
			{
				preset.used_fallback = true;
				if (trig_creature != nullptr)
				{
					preset.fallback_note =
						"Pack lacks Saga cards; practicing triggered-ability combat instead.";
					preset.puzzle_def.player.hand.push_back(trig_creature->id);
					add_lands_for_mana_cost(
						preset.puzzle_def.player, cards, trig_creature->cost, 0,
						first_card_color(trig_creature));
				}
				else
				{
					preset.fallback_note =
						"Pack lacks Saga and triggered cards; practicing basic combat instead.";
					add_lands_for_mana_cost(
						preset.puzzle_def.player, cards, attacker->cost, 0,
						first_card_color(attacker));
				}
			}

			preset.puzzle_def.opponent.life = std::max(2, body->power);
			break;
		}
		}

		sync_preset_spec(pack, preset);
		return preset;
	}

	std::optional<AcademyLessonPreset> build_academy_lesson(
		const world::PackData& pack,
		std::string_view lesson_id)
	{
		const std::optional<AcademyLessonId> id = parse_academy_lesson_id(lesson_id);
		if (!id.has_value())
		{
			return std::nullopt;
		}
		return build_academy_lesson(pack, *id);
	}

	std::vector<AcademyLessonPreset> build_all_academy_lessons(
		const world::PackData& pack)
	{
		std::vector<AcademyLessonPreset> out;
		const auto& ids = all_academy_lesson_ids();
		out.reserve(ids.size());
		for (const AcademyLessonId id : ids)
		{
			out.push_back(build_academy_lesson(pack, id));
		}
		return out;
	}

	rules::MatchState create_academy_lesson_match(
		const world::PackData& pack,
		AcademyLessonId id,
		AcademyLessonPreset& out_preset)
	{
		out_preset = build_academy_lesson(pack, id);
		const rules::CardCatalog catalog(pack.cards);
		return rules::create_puzzle_match(out_preset.spec, catalog);
	}

	std::string academy_lesson_hint_for_state(
		AcademyLessonId id,
		const AcademyLessonPreset& preset,
		const rules::MatchState& match,
		const rules::CardCatalog& catalog,
		bool targeting,
		bool has_selected_hand)
	{
		if (rules::match_over(match) ||
			targeting ||
			match.phase == rules::Phase::mulligan ||
			match.priority_player != 0 ||
			match.has_pending_choice() ||
			rules::needs_trigger_target(match) ||
			rules::needs_scry_choice(match) ||
			rules::needs_forced_discard(match) ||
			rules::needs_forced_sacrifice(match) ||
			rules::needs_land_fetch(match) ||
			rules::needs_cleanup_discard(match) ||
			rules::needs_blocker_order(match) ||
			rules::needs_blocker_declaration(match) ||
			rules::needs_attacker_declaration(match))
		{
			return tutorial_hint_for_state(match, catalog, targeting, has_selected_hand);
		}

		const int turn_limit = std::max(1, preset.turn_limit);
		const auto& hand = match.players[0].hand;
		switch (id)
		{
		case AcademyLessonId::basics_combat:
			break;

		case AcademyLessonId::stack_instants:
			if (!match.stack.empty())
			{
				if (player_has_castable_spell(match, catalog, 0, true))
				{
					return "Cast your instant before RESOLVE!";
				}
				return "Last spell acts first - tap RESOLVE";
			}
			if (!preset.used_fallback &&
				preset.goal == rules::PuzzleGoal::survive &&
				match.turn_number <= turn_limit &&
				(match.phase == rules::Phase::main_1 ||
				 match.phase == rules::Phase::main_2 ||
				 match.phase == rules::Phase::end))
			{
				return "Spell resolved! Tap PASS to survive";
			}
			break;

		case AcademyLessonId::equipment_auras:
			for (std::size_t i = 0; i < hand.size(); ++i)
			{
				const rules::CardDef* def = catalog.find(hand[i]);
				if (def != nullptr && def->is_aura &&
					rules::can_cast_card(match, catalog, 0, i))
				{
					return "Cast your Aura onto your creature!";
				}
			}
			for (const rules::Permanent& equip : match.battlefield)
			{
				if (equip.controller != 0 || equip.attached_to != 0)
				{
					continue;
				}
				const rules::CardDef* equip_def = catalog.find(equip.card_id);
				if (equip_def == nullptr || !equip_def->is_equipment)
				{
					continue;
				}
				for (const rules::Permanent& target : match.battlefield)
				{
					if (target.controller != 0)
					{
						continue;
					}
					if (rules::can_activate_equip(
							match, catalog, 0, equip.instance_id, target.instance_id))
					{
						return "Tap Equipment to Equip your creature!";
					}
				}
			}
			break;

		case AcademyLessonId::modal_cycling:
			for (std::size_t i = 0; i < hand.size(); ++i)
			{
				const rules::CardDef* def = catalog.find(hand[i]);
				if (def != nullptr && def->modal_options.size() >= 2 &&
					rules::can_cast_card(match, catalog, 0, i))
				{
					return "Cast modal spell & pick lethal mode!";
				}
			}
			for (std::size_t i = 0; i < hand.size(); ++i)
			{
				const rules::CardDef* def = catalog.find(hand[i]);
				if (def != nullptr && def->cycling_cost.has_value() &&
					rules::can_cycle_card(match, catalog, 0, i))
				{
					return "Cycle card for a fresh draw!";
				}
			}
			break;

		case AcademyLessonId::graveyard_flashback:
			for (std::size_t i = 0; i < match.players[0].graveyard.size(); ++i)
			{
				const rules::CardDef* def = catalog.find(match.players[0].graveyard[i]);
				if (def != nullptr && def->flashback_cost.has_value() &&
					rules::can_cast_flashback(match, catalog, 0, i))
				{
					return "Open Graveyard to cast Flashback!";
				}
			}
			break;

		case AcademyLessonId::sagas_triggers:
			if (match.stack.empty() &&
				(match.phase == rules::Phase::main_1 || match.phase == rules::Phase::main_2))
			{
				for (std::size_t i = 0; i < hand.size(); ++i)
				{
					const rules::CardDef* def = catalog.find(hand[i]);
					if (def != nullptr && rules::is_saga(*def) &&
						rules::can_cast_card(match, catalog, 0, i))
					{
						return "Cast Saga to trigger chapter 1!";
					}
				}
			}
			if (!preset.used_fallback &&
				match.stack.empty() &&
				match.turn_number < turn_limit &&
				(match.phase == rules::Phase::main_1 ||
				 match.phase == rules::Phase::main_2 ||
				 match.phase == rules::Phase::end))
			{
				for (const rules::Permanent& perm : match.battlefield)
				{
					if (perm.controller != 0)
					{
						continue;
					}
					const rules::CardDef* def = catalog.find(perm.card_id);
					if (def != nullptr && rules::is_saga(*def) &&
						perm.saga_lore_counters < static_cast<int>(def->saga_chapters.size()))
					{
						return "Advance turn to trigger next chapter!";
					}
				}
			}
			break;
		}

		return tutorial_hint_for_state(match, catalog, targeting, has_selected_hand);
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

		if (lesson == TutorialLesson::basics && pack.has_tutorial)
		{
			setup.seed = pack.tutorial.seed;
			setup.tutor_npc = pack.tutorial.tutor_npc;
			setup.tutor_npc.reward_currency = 0;
			setup.player_deck = pack.tutorial.player.library;
			setup.opp_deck = pack.tutorial.opponent.library;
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
			player_pool, fallback_pool, primary, secondary, target_size, pack.max_copies_per_card);
		setup.opp_deck = build_ordered_deck(
			opp_pool, fallback_pool, opp_primary, std::nullopt, target_size, pack.max_copies_per_card);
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

		if (lesson == TutorialLesson::basics && pack.has_tutorial)
		{
			world::PuzzleDef synth_puzzle;
			synth_puzzle.id = "tutorial";
			synth_puzzle.title = out_setup.tutor_npc.name;
			synth_puzzle.starting_phase = rules::Phase::main_1;
			synth_puzzle.starting_active_player = 0;
			synth_puzzle.player = pack.tutorial.player;
			synth_puzzle.opponent = pack.tutorial.opponent;

			rules::PuzzleSpec spec = world::to_rules_puzzle_spec(synth_puzzle);
			spec.max_creature_slots = std::max(1, pack.max_creature_slots);
			spec.max_support_slots = std::max(1, pack.max_support_slots);
			spec.seed = pack.tutorial.seed;

			const rules::CardCatalog catalog(pack.cards);
			return rules::create_puzzle_match(spec, catalog);
		}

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

	std::string tutorial_hint_for_pack(
		const world::PackData& pack,
		const rules::MatchState& match,
		const rules::CardCatalog& catalog,
		bool targeting,
		bool has_selected_hand)
	{
		if (pack.has_tutorial && !rules::match_over(match))
		{
			const bool has_pending_or_special_prompt =
				match.phase == rules::Phase::mulligan ||
				match.players[0].bottom_cards_needed > 0 ||
				match.has_pending_choice() ||
				rules::needs_trigger_target(match) ||
				rules::needs_scry_choice(match) ||
				rules::needs_forced_discard(match) ||
				rules::needs_forced_sacrifice(match) ||
				rules::needs_land_fetch(match) ||
				rules::needs_cleanup_discard(match) ||
				rules::needs_blocker_order(match);

			const bool post_declaration_combat =
				(match.phase == rules::Phase::combat_attackers &&
					match.combat.attackers_declared) ||
				(match.phase == rules::Phase::combat_blockers &&
					match.combat.blockers_declared);

			const bool wrong_combat_role =
				(match.phase == rules::Phase::combat_attackers &&
					match.active_player != 0) ||
				(match.phase == rules::Phase::combat_blockers &&
					(match.active_player != 1 || !rules::needs_blocker_declaration(match)));

			const bool wrong_main_turn =
				(match.phase == rules::Phase::main_1 || match.phase == rules::Phase::main_2) &&
				match.active_player != 0;

			const bool opponent_acting =
				(rules::needs_attacker_declaration(match) && match.active_player != 0) ||
				(rules::needs_blocker_declaration(match) && match.active_player != 1) ||
				(!rules::needs_attacker_declaration(match) &&
					!rules::needs_blocker_declaration(match) &&
					!targeting &&
					match.priority_player != 0);

			if (!has_pending_or_special_prompt && !opponent_acting)
			{
				const bool allow_phase_rules =
					!post_declaration_combat && !wrong_combat_role && !wrong_main_turn;
				const bool stack_nonempty = !match.stack.empty();
				const bool has_playable_land = player_has_playable_land(match, catalog, 0);
				const bool instants_only =
					stack_nonempty ||
					match.active_player != 0 ||
					(match.phase != rules::Phase::main_1 && match.phase != rules::Phase::main_2);
				const bool has_castable_spell =
					player_has_castable_spell(match, catalog, 0, instants_only);
				const bool has_attackers =
					player_has_ready_attacker(match, catalog, 0, false);

				std::optional<std::string_view> matched;
				if (allow_phase_rules)
				{
					matched = world::match_tutorial_hint(
						pack.tutorial,
						match.phase,
						match.turn_number,
						targeting,
						has_selected_hand,
						stack_nonempty,
						has_playable_land,
						has_castable_spell,
						has_attackers);
				}
				else
				{
					for (const world::TutorialHintRule& rule : pack.tutorial.hints)
					{
						if (rule.text.empty() || rule.phase.has_value()) continue;
						if (rule.min_turn.has_value() && match.turn_number < *rule.min_turn) continue;
						if (rule.max_turn.has_value() && match.turn_number > *rule.max_turn) continue;
						if (rule.targeting.has_value() && *rule.targeting != targeting) continue;
						if (rule.has_selected_hand.has_value() && *rule.has_selected_hand != has_selected_hand) continue;
						if (rule.stack_nonempty.has_value() && *rule.stack_nonempty != stack_nonempty) continue;
						if (rule.has_playable_land.has_value() && *rule.has_playable_land != has_playable_land) continue;
						if (rule.has_castable_spell.has_value() && *rule.has_castable_spell != has_castable_spell) continue;
						if (rule.has_attackers.has_value() && *rule.has_attackers != has_attackers) continue;
						matched = rule.text;
						break;
					}
				}
				if (matched.has_value())
				{
					return std::string(*matched);
				}
			}
		}

		return tutorial_hint_for_state(match, catalog, targeting, has_selected_hand);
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
			const rules::PendingTriggerTarget* trig = match.pending_trigger_target();
			const bool player_owns = trig != nullptr
				? trig->player == 0
				: (!match.pending_triggers.empty() &&
					match.pending_triggers.front().controller == 0);
			if (player_owns)
			{
				return "Tap a glowing target to pick its effect";
			}
			return "Opponent is picking a target...";
		}

		if (rules::needs_scry_choice(match))
		{
			if (match.pending_scry() != nullptr &&
				match.pending_scry()->player == 0)
			{
				return "Keep card on top or send under deck";
			}
			return "Opponent is scrying...";
		}

		if (rules::needs_forced_discard(match))
		{
			if (match.pending_discard() != nullptr &&
				match.pending_discard()->player == 0)
			{
				return "Tap a card in hand to discard it";
			}
			return "Opponent is discarding a card...";
		}

		if (rules::needs_forced_sacrifice(match))
		{
			if (match.pending_sacrifice() != nullptr &&
				match.pending_sacrifice()->player == 0)
			{
				return "Tap one of your units to sacrifice";
			}
			return "Opponent is sacrificing a unit...";
		}

		if (rules::needs_land_fetch(match))
		{
			if (match.pending_land_fetch() != nullptr &&
				match.pending_land_fetch()->player == 0)
			{
				return "Pick a mana color to add a land";
			}
			return "Opponent is picking a land...";
		}

		if (rules::needs_cleanup_discard(match))
		{
			if (match.active_player == 0)
			{
				return "Hand full: pick extra card & DISCARD";
			}
			return "Opponent is discarding to hand size...";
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
