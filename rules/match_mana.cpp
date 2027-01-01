#include "rules/internal/match_internal.h"
#include "rules/match.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <numeric>
#include <utility>

namespace manaclub::rules
{
	using namespace internal;

	namespace
	{
		struct CandidateLandScore
		{
			std::size_t index = 0;
			bool is_utility = false;
			int scarce_conflict = 0;
			int demand_conflict = 0;
			std::size_t color_count = 0;
			int instance_id = 0;
			std::uint8_t color_mask = 0;
		};

		bool match_deficit_color_dfs(
			std::size_t color_idx,
			const std::vector<MultiColorLandOption>& lands,
			std::vector<int>& matched_color_for_land,
			std::vector<bool>& visited_land) noexcept
		{
			const ManaColor target_color = static_cast<ManaColor>(color_idx);
			for (std::size_t i = 0; i < lands.size(); ++i)
			{
				if (visited_land[i])
				{
					continue;
				}
				bool produces = false;
				for (const ManaColor mc : lands[i].colors)
				{
					if (mc == target_color)
					{
						produces = true;
						break;
					}
				}
				if (!produces)
				{
					continue;
				}
				visited_land[i] = true;
				if (matched_color_for_land[i] < 0 ||
					match_deficit_color_dfs(
						static_cast<std::size_t>(matched_color_for_land[i]),
						lands,
						matched_color_for_land,
						visited_land))
				{
					matched_color_for_land[i] = static_cast<int>(color_idx);
					return true;
				}
			}
			return false;
		}

		void add_cost_demand(
			std::array<int, mana_color_count>& demand,
			const ManaCost& cost) noexcept
		{
			for (std::size_t c = 0; c < mana_color_count; ++c)
			{
				const int pips = cost.colored[c];
				if (pips > 0)
				{
					if (demand[c] <= std::numeric_limits<int>::max() - pips)
					{
						demand[c] += pips;
					}
					else
					{
						demand[c] = std::numeric_limits<int>::max();
					}
				}
			}
		}

		bool land_has_usable_utility_ability(
			const Permanent& perm,
			const CardDef& def) noexcept
		{
			for (std::size_t ab_idx = 0; ab_idx < def.activated_abilities.size() && ab_idx < 32; ++ab_idx)
			{
				const ActivatedAbilityDef& ab = def.activated_abilities[ab_idx];
				if (is_pure_mana_ability(ab))
				{
					continue;
				}
				if (ab.once_per_turn &&
					(perm.activated_mask_this_turn & (std::uint32_t{ 1 } << ab_idx)) != 0)
				{
					continue;
				}
				if (ab.charge_cost > 0 && perm.charge_counters < ab.charge_cost)
				{
					continue;
				}
				return true;
			}
			return false;
		}

		std::array<int, mana_color_count> compute_future_demand_impl(
			const MatchState& state,
			const CardCatalog& catalog,
			int player) noexcept
		{
			std::array<int, mana_color_count> demand{};
			const PlayerState& current = state.players[static_cast<std::size_t>(player)];

			for (const std::string& card_id : current.hand)
			{
				const CardDef* def = catalog.find(card_id);
				if (def == nullptr)
				{
					continue;
				}
				if (def->type != CardType::land)
				{
					add_cost_demand(demand, def->cost);
				}
				if (def->cycling_cost.has_value())
				{
					add_cost_demand(demand, *def->cycling_cost);
				}
			}

			for (const std::string& card_id : current.graveyard)
			{
				const CardDef* def = catalog.find(card_id);
				if (def == nullptr || !def->flashback_cost.has_value())
				{
					continue;
				}
				add_cost_demand(demand, *def->flashback_cost);
			}

			std::optional<BattlefieldSnapshot> snap;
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
				for (std::size_t ab_idx = 0; ab_idx < def->activated_abilities.size() && ab_idx < 32; ++ab_idx)
				{
					const ActivatedAbilityDef& ab = def->activated_abilities[ab_idx];
					if (ab.once_per_turn &&
						(perm.activated_mask_this_turn & (std::uint32_t{ 1 } << ab_idx)) != 0)
					{
						continue;
					}
					if (ab.charge_cost > 0 && perm.charge_counters < ab.charge_cost)
					{
						continue;
					}
					if (ab.tap)
					{
						if (perm.tapped)
						{
							continue;
						}
						if (def->type == CardType::creature && perm.summoning_sick)
						{
							if (!snap.has_value())
							{
								snap = BattlefieldSnapshot::build(state, catalog);
							}
							const SnapshotEntry* entry = snap->find(perm.instance_id);
							if (entry == nullptr || !entry->keywords.has(Keyword::haste))
							{
								continue;
							}
						}
					}
					add_cost_demand(demand, ab.mana_cost);
				}
			}

			return demand;
		}
	}

	namespace internal
	{
		std::array<int, mana_color_count> compute_future_demand(
			const MatchState& state,
			const CardCatalog& catalog,
			int player) noexcept
		{
			return compute_future_demand_impl(state, catalog, player);
		}
		bool assign_colored_deficits(
			std::vector<MultiColorLandOption>& lands,
			std::array<int, mana_color_count>& deficits,
			const std::array<int, mana_color_count>& future_demand,
			std::span<const std::uint8_t> has_utility_ability,
			std::vector<PlannedLandTap>& out_chosen,
			int& nodes_remaining)
		{
			if (nodes_remaining <= 0)
			{
				return false;
			}
			--nodes_remaining;

			std::array<int, mana_color_count> avail_counts{};
			for (const MultiColorLandOption& land : lands)
			{
				if (land.used)
				{
					continue;
				}
				std::uint8_t seen_mask = 0;
				for (const ManaColor lc : land.colors)
				{
					const std::size_t c = color_index(lc);
					const std::uint8_t bit = static_cast<std::uint8_t>(std::uint8_t{ 1 } << c);
					if ((seen_mask & bit) == 0)
					{
						seen_mask |= bit;
						++avail_counts[c];
					}
				}
			}

			// Pick the color with a remaining deficit that has the fewest eligible untapped lands.
			int target_color = -1;
			int best_count = std::numeric_limits<int>::max();
			for (std::size_t c = 0; c < mana_color_count; ++c)
			{
				if (deficits[c] <= 0)
				{
					continue;
				}
				if (avail_counts[c] < deficits[c])
				{
					return false;
				}
				if (avail_counts[c] < best_count)
				{
					best_count = avail_counts[c];
					target_color = static_cast<int>(c);
				}
			}

			if (target_color < 0)
			{
				return true;
			}

			const auto tc = static_cast<std::size_t>(target_color);
			const ManaColor needed_color = static_cast<ManaColor>(target_color);

			// Build candidate lands sorted by non-utility first, fewest future-demand
			// conflicts (scarce colors then total pips), fewest colors, then instance_id.
			std::vector<CandidateLandScore> candidates;
			for (std::size_t i = 0; i < lands.size(); ++i)
			{
				if (lands[i].used)
				{
					continue;
				}
				bool produces_target = false;
				int scarce_conflict = 0;
				int demand_conflict = 0;
				std::uint8_t seen_mask = 0;
				for (const ManaColor lc : lands[i].colors)
				{
					const std::size_t c = color_index(lc);
					const std::uint8_t bit = static_cast<std::uint8_t>(std::uint8_t{ 1 } << c);
					if ((seen_mask & bit) != 0)
					{
						continue;
					}
					seen_mask |= bit;
					if (c == tc)
					{
						produces_target = true;
						continue;
					}
					const int d = future_demand[c];
					if (d > 0)
					{
						if (avail_counts[c] <= d)
						{
							++scarce_conflict;
						}
						if (demand_conflict <= std::numeric_limits<int>::max() - d)
						{
							demand_conflict += d;
						}
						else
						{
							demand_conflict = std::numeric_limits<int>::max();
						}
					}
				}
				if (!produces_target)
				{
					continue;
				}
				const bool is_utility =
					i < has_utility_ability.size() && has_utility_ability[i] != 0;
				candidates.push_back(CandidateLandScore{
					i,
					is_utility,
					scarce_conflict,
					demand_conflict,
					lands[i].colors.size(),
					lands[i].instance_id,
					seen_mask
				});
			}
			std::sort(candidates.begin(), candidates.end(),
				[](const CandidateLandScore& a, const CandidateLandScore& b) noexcept
				{
					if (a.is_utility != b.is_utility)
					{
						return !a.is_utility;
					}
					if (a.scarce_conflict != b.scarce_conflict)
					{
						return a.scarce_conflict < b.scarce_conflict;
					}
					if (a.demand_conflict != b.demand_conflict)
					{
						return a.demand_conflict < b.demand_conflict;
					}
					if (a.color_count != b.color_count)
					{
						return a.color_count < b.color_count;
					}
					return a.instance_id < b.instance_id;
				});

			static_assert(mana_color_count <= 5, "tried_masks bitset assumes <= 5 mana colors");
			std::uint32_t tried_masks = 0;
			for (const CandidateLandScore& cand : candidates)
			{
				const std::uint32_t mask_bit = std::uint32_t{ 1 } << cand.color_mask;
				if ((tried_masks & mask_bit) != 0)
				{
					continue;
				}
				tried_masks |= mask_bit;
				const std::size_t idx = cand.index;
				lands[idx].used = true;
				--deficits[tc];
				out_chosen.push_back(PlannedLandTap{ lands[idx].instance_id, needed_color });
				if (assign_colored_deficits(
					lands, deficits, future_demand, has_utility_ability, out_chosen, nodes_remaining))
				{
					return true;
				}
				out_chosen.pop_back();
				++deficits[tc];
				lands[idx].used = false;
			}
			return false;
		}

		bool assign_colored_deficits(
			std::vector<MultiColorLandOption>& lands,
			std::array<int, mana_color_count>& deficits,
			std::vector<PlannedLandTap>& out_chosen,
			int& nodes_remaining)
		{
			const std::array<int, mana_color_count> no_demand{};
			return assign_colored_deficits(
				lands, deficits, no_demand, {}, out_chosen, nodes_remaining);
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
			std::vector<std::uint8_t> has_utility_ability;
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
				const auto colors = card_mana_colors(*def);
				if (colors.empty())
				{
					continue;
				}
				lands.push_back(MultiColorLandOption{
					perm.instance_id,
					std::vector<ManaColor>(colors.begin(), colors.end()),
					false
				});
				has_utility_ability.push_back(
					land_has_usable_utility_ability(perm, *def) ? std::uint8_t{ 1 } : std::uint8_t{ 0 });
			}
			if (lands.empty())
			{
				return std::nullopt;
			}

			const std::array<int, mana_color_count> future_demand =
				compute_future_demand(state, catalog, player);

			std::array<int, mana_color_count> deficits{};
			for (std::size_t c = 0; c < mana_color_count; ++c)
			{
				const int deficit = cost.colored[c] - sim_pool.colored[c];
				deficits[c] = deficit > 0 ? deficit : 0;
			}

			std::vector<PlannedLandTap> chosen;
			int nodes_remaining = 512;
			if (!assign_colored_deficits(
				lands, deficits, future_demand, has_utility_ability, chosen, nodes_remaining))
			{
				if (nodes_remaining > 0)
				{
					return std::nullopt;
				}
				// Backtracking budget exhausted: fall back to exact bipartite matching
				// so affordability always agrees with compute_mana_shortfall().
				chosen.clear();
				for (MultiColorLandOption& land : lands)
				{
					land.used = false;
				}
				std::vector<int> matched_color_for_land(lands.size(), -1);
				std::vector<bool> visited(lands.size(), false);
				for (std::size_t c = 0; c < mana_color_count; ++c)
				{
					for (int p = 0; p < deficits[c]; ++p)
					{
						std::fill(visited.begin(), visited.end(), false);
						if (!match_deficit_color_dfs(c, lands, matched_color_for_land, visited))
						{
							return std::nullopt;
						}
					}
				}
				for (std::size_t i = 0; i < lands.size(); ++i)
				{
					if (matched_color_for_land[i] >= 0)
					{
						lands[i].used = true;
						chosen.push_back(PlannedLandTap{
							lands[i].instance_id,
							static_cast<ManaColor>(matched_color_for_land[i]) });
					}
				}
			}

			for (const PlannedLandTap& tap : chosen)
			{
				++sim_pool.colored[color_index(tap.color)];
			}
			// Compute remaining available color counts from unused lands.
			std::array<int, mana_color_count> available_color_counts{};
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

			while (generic_deficit > 0)
			{
				int best_index = -1;
				bool best_utility = true;
				int best_scarce = std::numeric_limits<int>::max();
				int best_demand = std::numeric_limits<int>::max();
				std::size_t best_flex = std::numeric_limits<std::size_t>::max();
				int best_surplus = std::numeric_limits<int>::min();
				int best_avail = -1;
				for (std::size_t i = 0; i < lands.size(); ++i)
				{
					if (lands[i].used)
					{
						continue;
					}
					const bool is_utility = has_utility_ability[i] != 0;
					const std::size_t flex = lands[i].colors.size();
					int scarce = 0;
					int demand = 0;
					int surplus = std::numeric_limits<int>::max();
					int avail = -1;
					for (const ManaColor mc : lands[i].colors)
					{
						const std::size_t c = color_index(mc);
						const int d = future_demand[c];
						if (d > 0)
						{
							if (available_color_counts[c] <= d)
							{
								++scarce;
							}
							if (demand <= std::numeric_limits<int>::max() - d)
							{
								demand += d;
							}
							else
							{
								demand = std::numeric_limits<int>::max();
							}
						}
						surplus = std::min(surplus, available_color_counts[c] - d);
						avail = std::max(avail, available_color_counts[c]);
					}
					bool better = false;
					if (best_index < 0)
					{
						better = true;
					}
					else if (is_utility != best_utility)
					{
						better = !is_utility;
					}
					else if (scarce != best_scarce)
					{
						better = scarce < best_scarce;
					}
					else if (demand != best_demand)
					{
						better = demand < best_demand;
					}
					else if (flex != best_flex)
					{
						better = flex < best_flex;
					}
					else if (surplus != best_surplus)
					{
						better = surplus > best_surplus;
					}
					else if (avail != best_avail)
					{
						better = avail > best_avail;
					}
					else if (lands[i].instance_id < lands[static_cast<std::size_t>(best_index)].instance_id)
					{
						better = true;
					}
					if (better)
					{
						best_index = static_cast<int>(i);
						best_utility = is_utility;
						best_scarce = scarce;
						best_demand = demand;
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
				ManaColor chosen_color = pick.colors.front();
				if (pick.colors.size() > 1)
				{
					int best_c_demand = std::numeric_limits<int>::max();
					int best_c_avail = -1;
					for (const ManaColor mc : pick.colors)
					{
						const std::size_t c = color_index(mc);
						const int d = future_demand[c];
						const int av = available_color_counts[c];
						if (d < best_c_demand || (d == best_c_demand && av > best_c_avail))
						{
							best_c_demand = d;
							best_c_avail = av;
							chosen_color = mc;
						}
					}
				}
				chosen.push_back(PlannedLandTap{ pick.instance_id, chosen_color });
				for (const ManaColor mc : pick.colors)
				{
					--available_color_counts[color_index(mc)];
				}
				--generic_deficit;
			}

			return chosen;
		}

		int clamp_to_nonneg_int(std::int64_t value) noexcept
		{
			if (value <= 0)
			{
				return 0;
			}
			constexpr std::int64_t max_int =
				static_cast<std::int64_t>(std::numeric_limits<int>::max());
			if (value >= max_int)
			{
				return std::numeric_limits<int>::max();
			}
			return static_cast<int>(value);
		}

		bool card_matches_cost_filter(
			const CardDef* def,
			const std::optional<CardType>& filter_type,
			const std::string& filter_subtype,
			bool noncreature_only) noexcept
		{
			if (!filter_type.has_value() && filter_subtype.empty() && !noncreature_only)
			{
				return true;
			}
			if (def == nullptr)
			{
				return false;
			}
			if (filter_type.has_value() && def->type != *filter_type)
			{
				return false;
			}
			if (noncreature_only &&
				(def->type == CardType::creature || def->type == CardType::land))
			{
				return false;
			}
			if (!filter_subtype.empty() && !card_has_subtype(*def, filter_subtype))
			{
				return false;
			}
			return true;
		}

		std::int64_t count_scaling_permanents(
			const MatchState& state,
			const CardCatalog& catalog,
			int source_controller,
			const CostModifierDef& mod) noexcept
		{
			const bool has_explicit_scale =
				mod.scale_card_type.has_value() || !mod.scale_subtype.empty();
			const std::optional<CardType>& filter_type =
				has_explicit_scale ? mod.scale_card_type : mod.card_type;
			const std::string& filter_subtype =
				has_explicit_scale ? mod.scale_subtype : mod.subtype;
			const bool noncreature_only =
				has_explicit_scale ? false : mod.noncreature_only;

			std::int64_t count = 0;
			for (const Permanent& perm : state.battlefield)
			{
				if (mod.scale_controller_only && perm.controller != source_controller)
				{
					continue;
				}
				const CardDef* pdef = catalog.find(perm.card_id);
				if (pdef != nullptr &&
					card_matches_cost_filter(pdef, filter_type, filter_subtype, noncreature_only))
				{
					++count;
				}
			}
			return count;
		}

		std::int64_t cost_modifier_delta_for_spell(
			const MatchState& state,
			const CardCatalog& catalog,
			int player,
			const CardDef* card) noexcept
		{
			std::int64_t delta = 0;
			for (const Permanent& perm : state.battlefield)
			{
				const CardDef* pdef = catalog.find(perm.card_id);
				if (pdef == nullptr)
				{
					continue;
				}
				for (const CostModifierDef& mod : pdef->cost_modifiers)
				{
					if (mod.generic_delta == 0)
					{
						continue;
					}
					bool scope_ok = false;
					switch (mod.scope)
					{
					case CostModifierScope::controller_spells:
						scope_ok = (player == perm.controller);
						break;
					case CostModifierScope::opponent_spells:
						scope_ok = (player != perm.controller);
						break;
					case CostModifierScope::all_spells:
						scope_ok = true;
						break;
					case CostModifierScope::controller_abilities:
						scope_ok = false;
						break;
					}
					if (!scope_ok ||
						!card_matches_cost_filter(card, mod.card_type, mod.subtype, mod.noncreature_only))
					{
						continue;
					}
					std::int64_t mult = 1;
					if (mod.scale_per_matching_permanent)
					{
						mult = count_scaling_permanents(state, catalog, perm.controller, mod);
					}
					delta += static_cast<std::int64_t>(mod.generic_delta) * mult;
				}
			}
			return delta;
		}

		std::int64_t cost_modifier_delta_for_ability(
			const MatchState& state,
			const CardCatalog& catalog,
			int player,
			const CardDef* source_card) noexcept
		{
			std::int64_t delta = 0;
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
				for (const CostModifierDef& mod : pdef->cost_modifiers)
				{
					if (mod.generic_delta == 0 ||
						mod.scope != CostModifierScope::controller_abilities)
					{
						continue;
					}
					if (!card_matches_cost_filter(source_card, mod.card_type, mod.subtype, mod.noncreature_only))
					{
						continue;
					}
					std::int64_t mult = 1;
					if (mod.scale_per_matching_permanent)
					{
						mult = count_scaling_permanents(state, catalog, perm.controller, mod);
					}
					delta += static_cast<std::int64_t>(mod.generic_delta) * mult;
				}
			}
			return delta;
		}

		std::int64_t spell_ward_total(
			const MatchState& state,
			const CardCatalog& catalog,
			int player,
			const Target& target,
			const Target& secondary_target) noexcept
		{
			std::int64_t ward = 0;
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
				ward += static_cast<std::int64_t>(effective_ward_cost(state, *perm, catalog));
			};
			add_ward_for(target);
			if (secondary_target != target)
			{
				add_ward_for(secondary_target);
			}
			return ward;
		}

		std::int64_t spell_raw_generic_with_modifiers(
			const MatchState& state,
			const CardCatalog& catalog,
			int player,
			const ManaCost& base_cost,
			const Target& target,
			const Target& secondary_target,
			int chosen_x,
			const CardDef* card) noexcept
		{
			std::int64_t non_ward = static_cast<std::int64_t>(base_cost.generic);
			if (chosen_x > 0)
			{
				non_ward += static_cast<std::int64_t>(chosen_x);
			}
			non_ward += cost_modifier_delta_for_spell(state, catalog, player, card);
			const std::int64_t ward =
				spell_ward_total(state, catalog, player, target, secondary_target);
			return std::max<std::int64_t>(0, non_ward) + ward;
		}

		ManaCost effective_cast_cost_with_base(
			const MatchState& state,
			const CardCatalog& catalog,
			int player,
			const ManaCost& base_cost,
			const Target& target,
			const Target& secondary_target,
			int chosen_x,
			const CardDef* card) noexcept
		{
			ManaCost total = base_cost;
			total.generic = clamp_to_nonneg_int(spell_raw_generic_with_modifiers(
				state, catalog, player, base_cost, target, secondary_target, chosen_x, card));
			return total;
		}
	}

	ManaCost effective_cast_cost(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		const CardDef& card,
		const Target& target,
		const Target& secondary_target) noexcept
	{
		return effective_cast_cost_with_base(
			state, catalog, player, card.cost, target, secondary_target, 0, &card);
	}

	ManaCost effective_ability_cost(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		const ActivatedAbilityDef& ability,
		const Target& target,
		const CardDef* source_card) noexcept
	{
		ManaCost total = ability.mana_cost;
		std::int64_t non_ward = static_cast<std::int64_t>(total.generic) +
			cost_modifier_delta_for_ability(state, catalog, player, source_card);
		std::int64_t generic = std::max<std::int64_t>(0, non_ward);
		if (target.kind == TargetKind::permanent)
		{
			const Permanent* perm = find_permanent(state, target.id);
			if (perm != nullptr && perm->controller != player)
			{
				generic += static_cast<std::int64_t>(effective_ward_cost(state, *perm, catalog));
			}
		}
		total.generic = clamp_to_nonneg_int(generic);
		return total;
	}

	ManaCost effective_equip_cost(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		const CardDef& equipment,
		const Target& target) noexcept
	{
		ManaCost total = equipment.equip_cost;
		std::int64_t non_ward = static_cast<std::int64_t>(total.generic) +
			cost_modifier_delta_for_ability(state, catalog, player, &equipment);
		std::int64_t generic = std::max<std::int64_t>(0, non_ward);
		if (target.kind == TargetKind::permanent)
		{
			const Permanent* perm = find_permanent(state, target.id);
			if (perm != nullptr && perm->controller != player)
			{
				generic += static_cast<std::int64_t>(effective_ward_cost(state, *perm, catalog));
			}
		}
		total.generic = clamp_to_nonneg_int(generic);
		return total;
	}

	ManaCost effective_cycling_cost(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		const CardDef& card) noexcept
	{
		if (!card.cycling_cost.has_value())
		{
			return {};
		}
		ManaCost total = *card.cycling_cost;
		std::int64_t generic = static_cast<std::int64_t>(total.generic);
		generic += cost_modifier_delta_for_ability(state, catalog, player, &card);
		total.generic = clamp_to_nonneg_int(generic);
		return total;
	}

	namespace
	{
		bool can_undo_action_impl(
			const MatchState& state,
			const PlayerState& ps,
			int player,
			const UndoAction& action) noexcept
		{
			if (!is_in_priority_window(state) ||
				state.phase == Phase::mulligan ||
				state.phase == Phase::cleanup ||
				state.priority_player != player)
			{
				return false;
			}
			if (action.rng_state_snapshot != state.rng_state ||
				action.turn_number != state.turn_number ||
				action.phase != state.phase ||
				action.priority_player != state.priority_player)
			{
				return false;
			}
			switch (action.kind)
			{
			case UndoActionKind::tap_land:
			{
				const Permanent* perm = find_permanent(state, action.permanent_id);
				if (perm == nullptr || perm->controller != player || !perm->tapped)
				{
					return false;
				}
				if (action.colors_added.size() != 1)
				{
					return false;
				}
				const std::size_t idx = color_index(action.colors_added.front());
				return ps.mana_pool.colored[idx] >= 1;
			}
			case UndoActionKind::mana_ability:
			{
				const Permanent* perm = find_permanent(state, action.permanent_id);
				if (perm == nullptr || perm->controller != player)
				{
					return false;
				}
				for (const int tapped_id : action.auto_tapped_perm_ids)
				{
					const Permanent* auto_perm = find_permanent(state, tapped_id);
					if (auto_perm == nullptr || auto_perm->controller != player || !auto_perm->tapped)
					{
						return false;
					}
				}
				std::array<int, mana_color_count> needed{};
				for (const ManaColor c : action.colors_added)
				{
					++needed[color_index(c)];
				}
				for (std::size_t c = 0; c < mana_color_count; ++c)
				{
					if (ps.mana_pool.colored[c] < needed[c])
					{
						return false;
					}
				}
				return ps.mana_pool.colorless >= action.colorless_added;
			}
			case UndoActionKind::play_land:
			{
				if (state.active_player != player ||
					state.priority_player != player ||
					!state.stack.empty())
				{
					return false;
				}
				if (ps.lands_played_this_turn <= 0)
				{
					return false;
				}
				const Permanent* perm = find_permanent(state, action.permanent_id);
				if (perm == nullptr ||
					perm->controller != player ||
					perm->card_id != action.card_id ||
					perm->is_token ||
					perm->tapped != action.entered_tapped ||
					perm->attached_to != 0)
				{
					return false;
				}
				for (const Permanent& other : state.battlefield)
				{
					if (other.attached_to == perm->instance_id)
					{
						return false;
					}
				}
				return true;
			}
			}
			return false;
		}

		void pop_matching_manual_tap(
			PlayerState& ps,
			int permanent_id,
			bool was_land_tap) noexcept
		{
			if (!ps.manual_mana_taps.empty() &&
				ps.manual_mana_taps.back().permanent_id == permanent_id &&
				ps.manual_mana_taps.back().was_land_tap == was_land_tap)
			{
				ps.manual_mana_taps.pop_back();
			}
			if (was_land_tap &&
				!ps.manual_tapped_lands.empty() &&
				ps.manual_tapped_lands.back() == permanent_id)
			{
				const bool pop_color =
					(ps.manual_tapped_colors.size() == ps.manual_tapped_lands.size());
				ps.manual_tapped_lands.pop_back();
				if (pop_color)
				{
					ps.manual_tapped_colors.pop_back();
				}
			}
		}

		bool execute_undo_action(
			MatchState& state,
			PlayerState& ps,
			int player,
			const UndoAction& action) noexcept
		{
			if (!can_undo_action_impl(state, ps, player, action))
			{
				return false;
			}
			switch (action.kind)
			{
			case UndoActionKind::tap_land:
			{
				Permanent* perm = find_permanent(state, action.permanent_id);
				if (perm == nullptr)
				{
					return false;
				}
				const std::size_t idx = color_index(action.colors_added.front());
				--ps.mana_pool.colored[idx];
				perm->tapped = false;
				pop_matching_manual_tap(ps, action.permanent_id, true);
				ps.undo_stack.pop_back();
				return true;
			}
			case UndoActionKind::mana_ability:
			{
				Permanent* perm = find_permanent(state, action.permanent_id);
				if (perm == nullptr)
				{
					return false;
				}
				for (const int tapped_id : action.auto_tapped_perm_ids)
				{
					if (Permanent* auto_perm = find_permanent(state, tapped_id))
					{
						auto_perm->tapped = false;
					}
				}
				perm->tapped = action.prev_tapped;
				perm->activated_mask_this_turn = action.prev_activated_mask;
				ps.mana_pool = action.prev_mana_pool;
				pop_matching_manual_tap(ps, action.permanent_id, false);
				ps.undo_stack.pop_back();
				return true;
			}
			case UndoActionKind::play_land:
			{
				auto it = std::find_if(
					state.battlefield.begin(),
					state.battlefield.end(),
					[id = action.permanent_id](const Permanent& p) noexcept
					{
						return p.instance_id == id;
					});
				if (it == state.battlefield.end())
				{
					return false;
				}
				state.battlefield.erase(it);
				--ps.lands_played_this_turn;
				const std::size_t insert_pos = std::min(action.hand_index, ps.hand.size());
				ps.hand.insert(
					ps.hand.begin() + static_cast<std::ptrdiff_t>(insert_pos),
					action.card_id);
				state.consecutive_passes = action.prev_consecutive_passes;
				ps.undo_stack.pop_back();
				return true;
			}
			}
			return false;
		}

		bool execute_undo_action_with_catalog(
			MatchState& state,
			const CardCatalog& catalog,
			PlayerState& ps,
			int player,
			const UndoAction& action) noexcept
		{
			const bool was_mana_ability = (action.kind == UndoActionKind::mana_ability);
			const int perm_id = action.permanent_id;
			const int ability_index = action.ability_index;
			if (!execute_undo_action(state, ps, player, action))
			{
				return false;
			}
			if (was_mana_ability && ability_index >= 0)
			{
				if (Permanent* perm = find_permanent(state, perm_id))
				{
					const CardDef* def = catalog.find(perm->card_id);
					if (def != nullptr &&
						static_cast<std::size_t>(ability_index) < def->activated_abilities.size())
					{
						const int charge_cost =
							def->activated_abilities[static_cast<std::size_t>(ability_index)].charge_cost;
						if (charge_cost > 0)
						{
							const std::int64_t restored =
								static_cast<std::int64_t>(perm->charge_counters) +
								static_cast<std::int64_t>(charge_cost);
							perm->charge_counters = clamp_to_nonneg_int(restored);
						}
					}
				}
			}
			return true;
		}
	}

	namespace internal
	{
		bool undo_last_land_tap_impl(
			MatchState& state,
			const CardCatalog& catalog,
			int player,
			bool record_cmd)
		{
			validate_player_index(player);
			const int pre_turn = state.turn_number;
			const Phase pre_phase = state.phase;
			PlayerState& current = state.players[static_cast<std::size_t>(player)];

			if (!current.undo_stack.empty())
			{
				const UndoAction& top = current.undo_stack.back();
				if (top.kind == UndoActionKind::tap_land ||
					top.kind == UndoActionKind::mana_ability)
				{
					if (!execute_undo_action_with_catalog(state, catalog, current, player, top))
					{
						return false;
					}
					if (record_cmd)
					{
						MatchCommand cmd;
						cmd.turn_number = pre_turn;
						cmd.phase = pre_phase;
						cmd.kind = CommandKind::undo_last_land_tap;
						cmd.player = player;
						record_command(state, std::move(cmd));
					}
					return true;
				}
				return false;
			}

			// Legacy fallback when state was constructed directly or restored from
			// a pre-undo_stack save containing only manual_tapped_lands/colors.
			if (!is_in_priority_window(state) ||
				state.phase == Phase::mulligan ||
				state.phase == Phase::cleanup ||
				state.priority_player != player)
			{
				return false;
			}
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
				return false;
			}
			const CardDef* def = catalog.find(perm->card_id);
			if (def == nullptr || def->type != CardType::land)
			{
				return false;
			}
			const auto colors = card_mana_colors(*def);
			if (colors.empty())
			{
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
			pop_matching_manual_tap(current, land_id, true);
			if (record_cmd)
			{
				MatchCommand cmd;
				cmd.turn_number = pre_turn;
				cmd.phase = pre_phase;
				cmd.kind = CommandKind::undo_last_land_tap;
				cmd.player = player;
				record_command(state, std::move(cmd));
			}
			return true;
		}
	}

	bool tap_land_for_mana(
		MatchState& state,
		const CardCatalog& catalog,
		int player,
		int permanent_id,
		std::optional<ManaColor> chosen_color)
	{
		validate_player_index(player);
		if (!is_in_priority_window(state) ||
			state.phase == Phase::mulligan ||
			state.phase == Phase::cleanup ||
			state.priority_player != player)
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
		const auto colors = card_mana_colors(*def);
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

		const int pre_turn = state.turn_number;
		const Phase pre_phase = state.phase;
		PlayerState& current = state.players[static_cast<std::size_t>(player)];
		const ManaPool prev_pool = current.mana_pool;

		perm->tapped = true;
		current.mana_pool.add(color_to_add, 1);
		current.manual_tapped_lands.push_back(permanent_id);
		current.manual_tapped_colors.push_back(color_to_add);
		current.manual_mana_taps.push_back(ManualManaTap{
			permanent_id,
			{ color_to_add },
			0,
			true,
			-1 });

		UndoAction undo;
		undo.kind = UndoActionKind::tap_land;
		undo.permanent_id = permanent_id;
		undo.prev_tapped = false;
		undo.colors_added = { color_to_add };
		undo.prev_mana_pool = prev_pool;
		undo.prev_consecutive_passes = state.consecutive_passes;
		undo.rng_state_snapshot = state.rng_state;
		undo.turn_number = pre_turn;
		undo.phase = pre_phase;
		undo.priority_player = state.priority_player;
		push_undo_action(current, std::move(undo));

		MatchCommand cmd;
		cmd.turn_number = pre_turn;
		cmd.phase = pre_phase;
		cmd.kind = CommandKind::tap_land_for_mana;
		cmd.player = player;
		cmd.permanent_id = permanent_id;
		cmd.mana_color = chosen_color;
		record_command(state, std::move(cmd));
		return true;
	}

	bool can_undo_safely(const MatchState& state, int player) noexcept
	{
		if (player < 0 || player > 1)
		{
			return false;
		}
		const PlayerState& current = state.players[static_cast<std::size_t>(player)];
		if (current.undo_stack.empty())
		{
			return false;
		}
		return can_undo_action_impl(state, current, player, current.undo_stack.back());
	}

	std::optional<UndoActionKind> next_undo_action_kind(
		const MatchState& state,
		int player) noexcept
	{
		if (!can_undo_safely(state, player))
		{
			return std::nullopt;
		}
		return state.players[static_cast<std::size_t>(player)].undo_stack.back().kind;
	}

	bool undo_last_action(
		MatchState& state,
		const CardCatalog& catalog,
		int player)
	{
		validate_player_index(player);
		const int pre_turn = state.turn_number;
		const Phase pre_phase = state.phase;
		PlayerState& current = state.players[static_cast<std::size_t>(player)];
		if (current.undo_stack.empty())
		{
			return false;
		}
		if (!execute_undo_action_with_catalog(state, catalog, current, player, current.undo_stack.back()))
		{
			return false;
		}
		MatchCommand cmd;
		cmd.turn_number = pre_turn;
		cmd.phase = pre_phase;
		cmd.kind = CommandKind::undo_last_action;
		cmd.player = player;
		record_command(state, std::move(cmd));
		return true;
	}

	bool undo_last_land_tap(
		MatchState& state,
		const CardCatalog& catalog,
		int player)
	{
		return undo_last_land_tap_impl(state, catalog, player, true);
	}

	namespace internal
	{
		bool undo_all_manual_land_taps_impl(
			MatchState& state,
			const CardCatalog& catalog,
			int player)
		{
			validate_player_index(player);
			const int pre_turn = state.turn_number;
			const Phase pre_phase = state.phase;
			bool any_undone = false;
			{
				ScopedSuppressCommands suppress(state);
				while (undo_last_land_tap_impl(state, catalog, player, false))
				{
					any_undone = true;
				}
			}
			if (any_undone)
			{
				MatchCommand cmd;
				cmd.turn_number = pre_turn;
				cmd.phase = pre_phase;
				cmd.kind = CommandKind::undo_all_manual_land_taps;
				cmd.player = player;
				record_command(state, std::move(cmd));
			}
			return any_undone;
		}
	}

	void undo_all_manual_land_taps(
		MatchState& state,
		const CardCatalog& catalog,
		int player)
	{
		(void)undo_all_manual_land_taps_impl(state, catalog, player);
	}

	OpenManaSummary compute_open_mana(
		const MatchState& state,
		const CardCatalog& catalog,
		int player) noexcept
	{
		OpenManaSummary out;
		try
		{
			if (player < 0 || player > 1)
			{
				return out;
			}
			const PlayerState& current = state.players[static_cast<std::size_t>(player)];
			out.pool_mana = current.mana_pool.total();

			const bool sorcery_window =
				is_in_priority_window(state) &&
				state.active_player == player &&
				state.priority_player == player &&
				state.stack.empty() &&
				(state.phase == Phase::main_1 || state.phase == Phase::main_2);

			std::optional<BattlefieldSnapshot> snap;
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

				const bool is_land = (def->type == CardType::land);
				bool land_has_tap_mana = false;
				if (is_land && !perm.tapped)
				{
					const ManaColorList colors = card_mana_colors(*def);
					if (!colors.empty())
					{
						land_has_tap_mana = true;
						++out.land_mana;
						for (const ManaColor mc : colors)
						{
							++out.colored_sources[color_index(mc)];
						}
						out.producers.push_back(OpenManaProducer{
							perm.instance_id,
							0,
							true,
							false,
							false,
							1,
							0,
							colors });
					}
				}

				bool has_excl = false;
				std::size_t excl_ability_index = 0;
				bool excl_selected_requires_sac = true;
				int excl_best_amount = 0;
				int excl_selected_colorless = 0;
				ManaColorList excl_colors{};
				for (std::size_t ab_idx = 0; ab_idx < def->activated_abilities.size() && ab_idx < 32; ++ab_idx)
				{
					const ActivatedAbilityDef& ab = def->activated_abilities[ab_idx];
					if (!is_pure_mana_ability(ab) || !ab.mana_cost.empty())
					{
						continue;
					}
					if (ab.once_per_turn &&
						(perm.activated_mask_this_turn & (std::uint32_t{ 1 } << ab_idx)) != 0)
					{
						continue;
					}
					if (ab.charge_cost > 0 && perm.charge_counters < ab.charge_cost)
					{
						continue;
					}
					if (ab.sorcery_speed && !sorcery_window)
					{
						continue;
					}
					if (ab.tap)
					{
						if (perm.tapped || land_has_tap_mana)
						{
							continue;
						}
						if (def->type == CardType::creature && perm.summoning_sick)
						{
							if (!snap.has_value())
							{
								snap = BattlefieldSnapshot::build(state, catalog);
							}
							const SnapshotEntry* entry = snap->find(perm.instance_id);
							if (entry == nullptr || !entry->keywords.has(Keyword::haste))
							{
								continue;
							}
						}
					}

					const auto eff_list = resolved_effects(ab.effect, ab.effects);
					int ab_amount = 0;
					int ab_colorless = 0;
					ManaColorList ab_colors{};
					for (const SpellEffect& eff : eff_list)
					{
						if (eff.kind != EffectKind::add_mana || eff.amount <= 0)
						{
							continue;
						}
						ab_amount += eff.amount;
						if (eff.mana_color.has_value())
						{
							if (!ab_colors.contains(*eff.mana_color))
							{
								ab_colors.push_back(*eff.mana_color);
							}
						}
						else
						{
							ab_colorless += eff.amount;
						}
					}
					if (ab_amount <= 0)
					{
						continue;
					}

					if (ab.tap || ab.sacrifice_self)
					{
						const bool strictly_better =
							!has_excl ||
							ab_amount > excl_best_amount ||
							(ab_amount == excl_best_amount && excl_selected_requires_sac && !ab.sacrifice_self);
						if (strictly_better)
						{
							has_excl = true;
							excl_ability_index = ab_idx;
							excl_selected_requires_sac = ab.sacrifice_self;
							excl_best_amount = ab_amount;
							excl_selected_colorless = ab_colorless;
							excl_colors = ab_colors;
						}
						else if (ab_amount == excl_best_amount && ab.sacrifice_self == excl_selected_requires_sac)
						{
							for (const ManaColor mc : ab_colors)
							{
								if (!excl_colors.contains(mc))
								{
									excl_colors.push_back(mc);
								}
							}
						}
					}
					else
					{
						if (is_land)
						{
							out.land_mana += ab_amount;
						}
						else
						{
							out.non_land_mana += ab_amount;
						}
						out.colorless_sources += ab_colorless;
						for (const ManaColor mc : ab_colors)
						{
							++out.colored_sources[color_index(mc)];
						}
						out.producers.push_back(OpenManaProducer{
							perm.instance_id,
							ab_idx,
							is_land,
							true,
							false,
							ab_amount,
							ab_colorless,
							ab_colors });
					}
				}

				if (has_excl)
				{
					if (is_land)
					{
						out.land_mana += excl_best_amount;
					}
					else
					{
						out.non_land_mana += excl_best_amount;
					}
					out.colorless_sources += excl_selected_colorless;
					for (const ManaColor mc : excl_colors)
					{
						++out.colored_sources[color_index(mc)];
					}
					out.producers.push_back(OpenManaProducer{
						perm.instance_id,
						excl_ability_index,
						is_land,
						true,
						excl_selected_requires_sac,
						excl_best_amount,
						excl_selected_colorless,
						excl_colors });
				}
			}

			out.total_mana = out.pool_mana + out.land_mana + out.non_land_mana;
			return out;
		}
		catch (...)
		{
			return {};
		}
	}

	ManaShortfall compute_mana_shortfall(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		const ManaCost& cost) noexcept
	{
		ManaShortfall result;
		try
		{
			if (player < 0 || player > 1)
			{
				result.affordable = false;
				result.generic_short = std::max(0, cost.generic);
				std::int64_t total_short_64 = static_cast<std::int64_t>(result.generic_short);
				for (std::size_t c = 0; c < mana_color_count; ++c)
				{
					result.colored_short[c] = std::max(0, cost.colored[c]);
					total_short_64 += static_cast<std::int64_t>(result.colored_short[c]);
				}
				result.total_short = clamp_to_nonneg_int(total_short_64);
				return result;
			}

			if (plan_auto_tap_detailed(state, catalog, player, cost).has_value())
			{
				result.affordable = true;
				return result;
			}

			const PlayerState& current = state.players[static_cast<std::size_t>(player)];
			const ManaPool& pool = current.mana_pool;

			std::array<int, mana_color_count> deficits{};
			std::int64_t spare_pool = static_cast<std::int64_t>(pool.colorless);
			for (std::size_t c = 0; c < mana_color_count; ++c)
			{
				const int req = std::max(0, cost.colored[c]);
				if (pool.colored[c] >= req)
				{
					spare_pool +=
						static_cast<std::int64_t>(pool.colored[c]) -
						static_cast<std::int64_t>(req);
				}
				else
				{
					deficits[c] = req - pool.colored[c];
				}
			}

			std::vector<MultiColorLandOption> lands;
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
				const auto colors = card_mana_colors(*def);
				if (colors.empty())
				{
					continue;
				}
				lands.push_back(MultiColorLandOption{
					perm.instance_id,
					std::vector<ManaColor>(colors.begin(), colors.end()),
					false
				});
			}

			std::vector<int> matched_color_for_land(lands.size(), -1);
			std::vector<bool> visited(lands.size(), false);
			int matched_colored = 0;
			std::int64_t colored_short_total = 0;

			for (std::size_t c = 0; c < mana_color_count; ++c)
			{
				for (int p = 0; p < deficits[c]; ++p)
				{
					if (static_cast<std::size_t>(matched_colored) >= lands.size())
					{
						const int rem_def = deficits[c] - p;
						result.colored_short[c] = clamp_to_nonneg_int(
							static_cast<std::int64_t>(result.colored_short[c]) +
							static_cast<std::int64_t>(rem_def));
						colored_short_total += static_cast<std::int64_t>(rem_def);
						break;
					}
					std::fill(visited.begin(), visited.end(), false);
					if (match_deficit_color_dfs(c, lands, matched_color_for_land, visited))
					{
						++matched_colored;
					}
					else
					{
						++result.colored_short[c];
						++colored_short_total;
					}
				}
			}

			const std::int64_t remaining_lands =
				std::max<std::int64_t>(0, static_cast<std::int64_t>(lands.size()) - matched_colored);
			const std::int64_t generic_req = static_cast<std::int64_t>(std::max(0, cost.generic));
			const std::int64_t generic_avail = spare_pool + remaining_lands;
			result.generic_short = clamp_to_nonneg_int(generic_req - generic_avail);
			result.total_short = clamp_to_nonneg_int(
				colored_short_total + static_cast<std::int64_t>(result.generic_short));
			result.affordable = (result.total_short == 0);
			return result;
		}
		catch (...)
		{
			result.affordable = false;
			return result;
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
		if (def.id.empty())
		{
			return false;
		}
		CardCatalog single_catalog;
		single_catalog.add(def);
		return play_land(state, single_catalog, player, hand_index, def);
	}

	bool play_land(
		MatchState& state,
		const CardCatalog& catalog,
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

		const int pre_turn = state.turn_number;
		const Phase pre_phase = state.phase;
		const int prev_passes = state.consecutive_passes;
		const std::uint64_t prev_rng = state.rng_state;
		const std::size_t prev_stack_sz = state.stack.size();
		const std::size_t prev_pending_sz = state.pending_triggers.size();
		const int prev_triggers_queued = state.triggers_queued_this_turn;

		std::vector<TriggerSource> land_triggers;
		EnterBattlefieldOptions enter_opts;
		enter_opts.summoning_sick = false;
		const Permanent* entered_land =
			enter_battlefield(state, catalog, player, def, enter_opts, land_triggers);
		const int land_id = (entered_land != nullptr) ? entered_land->instance_id : 0;
		const std::string land_card_id = def.id;
		const bool entered_tapped = (entered_land != nullptr) && entered_land->tapped;

		current.hand.erase(current.hand.begin() + static_cast<std::ptrdiff_t>(hand_index));
		++current.lands_played_this_turn;
		state.consecutive_passes = 0;
		append_log(state, player_label(player) + " plays " + def.name);

		const bool fired_trigger = !land_triggers.empty();
		if (fired_trigger)
		{
			enqueue_triggers(state, catalog, land_triggers);
			flush_pending_triggers(state, catalog);
			if (!match_over(state))
			{
				check_state_based_actions(state, catalog);
			}
		}

		if (fired_trigger ||
			state.rng_state != prev_rng ||
			state.stack.size() != prev_stack_sz ||
			state.pending_triggers.size() != prev_pending_sz ||
			state.triggers_queued_this_turn != prev_triggers_queued ||
			needs_scry_choice(state) ||
			needs_forced_discard(state) ||
			needs_forced_sacrifice(state) ||
			needs_land_fetch(state) ||
			match_over(state))
		{
			clear_all_undo_state(state);
		}
		else
		{
			UndoAction undo;
			undo.kind = UndoActionKind::play_land;
			undo.permanent_id = land_id;
			undo.card_id = land_card_id;
			undo.hand_index = hand_index;
			undo.entered_tapped = entered_tapped;
			undo.prev_consecutive_passes = prev_passes;
			undo.rng_state_snapshot = state.rng_state;
			undo.turn_number = pre_turn;
			undo.phase = pre_phase;
			undo.priority_player = state.priority_player;
			push_undo_action(current, std::move(undo));
		}

		MatchCommand cmd;
		cmd.turn_number = pre_turn;
		cmd.phase = pre_phase;
		cmd.kind = CommandKind::play_land;
		cmd.player = player;
		cmd.zone_index = hand_index;
		record_command(state, std::move(cmd));
		return true;
	}

	int max_affordable_x(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		std::size_t hand_index,
		const Target& target,
		bool is_flashback,
		const Target& secondary_target) noexcept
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

		const ManaCost& raw_base_cost = is_flashback ? *def->flashback_cost : def->cost;
		const std::int64_t non_ward_at_zero =
			static_cast<std::int64_t>(raw_base_cost.generic) +
			cost_modifier_delta_for_spell(state, catalog, player, def);
		const std::int64_t ward_total =
			spell_ward_total(state, catalog, player, target, secondary_target);
		const std::int64_t generic_at_zero =
			std::max<std::int64_t>(0, non_ward_at_zero) + ward_total;
		std::int64_t colored_total = 0;
		for (std::size_t c = 0; c < mana_color_count; ++c)
		{
			colored_total += static_cast<std::int64_t>(raw_base_cost.colored[c]);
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
		const std::int64_t avail_after_colored = static_cast<std::int64_t>(total_avail) - colored_total;
		if (avail_after_colored < 0 || avail_after_colored < generic_at_zero)
		{
			return 0;
		}
		const std::int64_t free_x = (non_ward_at_zero < 0) ? -non_ward_at_zero : 0;
		const std::int64_t upper_64 = (avail_after_colored - generic_at_zero) + free_x;
		const int upper = static_cast<int>(std::min<std::int64_t>(
			upper_64, static_cast<std::int64_t>(std::numeric_limits<int>::max())));
		for (int x = upper; x >= 0; --x)
		{
			ManaCost trial = raw_base_cost;
			trial.generic = clamp_to_nonneg_int(
				std::max<std::int64_t>(0, non_ward_at_zero + static_cast<std::int64_t>(x)) +
				ward_total);
			if (plan_auto_tap_detailed(state, catalog, player, trial).has_value())
			{
				return x;
			}
		}
		return 0;
	}
}
