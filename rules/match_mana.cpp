#include "rules/internal/match_internal.h"
#include "rules/compact_sort.h"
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

	bool match_deficit_color_dfs(std::size_t color_idx,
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
				match_deficit_color_dfs(static_cast<std::size_t>(matched_color_for_land[i]), lands,
										matched_color_for_land, visited_land))
			{
				matched_color_for_land[i] = static_cast<int>(color_idx);
				return true;
			}
		}
		return false;
	}

	void add_cost_demand(std::array<int, mana_color_count>& demand, const ManaCost& cost) noexcept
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

	bool land_has_usable_utility_ability(const Permanent& perm, const CardDef& def) noexcept
	{
		for (std::size_t ab_idx = 0; ab_idx < def.activated_abilities.size() && ab_idx < 32;
			 ++ab_idx)
		{
			const ActivatedAbilityDef& ab = def.activated_abilities[ab_idx];
			if (is_pure_mana_ability(ab))
			{
				continue;
			}
			if (ab.once_per_turn &&
				(perm.activated_mask_this_turn & (std::uint32_t{1} << ab_idx)) != 0)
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

	std::array<int, mana_color_count> compute_future_demand_impl(const MatchState& state,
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
			std::optional<CardDef> def_buf;
			const CardDef* def = resolve_permanent_def(perm, catalog, def_buf);
			if (def == nullptr)
			{
				continue;
			}
			for (std::size_t ab_idx = 0; ab_idx < def->activated_abilities.size() && ab_idx < 32;
				 ++ab_idx)
			{
				const ActivatedAbilityDef& ab = def->activated_abilities[ab_idx];
				if (ab.once_per_turn &&
					(perm.activated_mask_this_turn & (std::uint32_t{1} << ab_idx)) != 0)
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
} // namespace

namespace internal
{
	std::array<int, mana_color_count>
	compute_future_demand(const MatchState& state, const CardCatalog& catalog, int player) noexcept
	{
		return compute_future_demand_impl(state, catalog, player);
	}
	bool assign_colored_deficits(std::vector<MultiColorLandOption>& lands,
								 std::array<int, mana_color_count>& deficits,
								 const std::array<int, mana_color_count>& future_demand,
								 std::span<const std::uint8_t> has_utility_ability,
								 std::vector<PlannedLandTap>& out_chosen, int& nodes_remaining)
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
				const std::uint8_t bit = static_cast<std::uint8_t>(std::uint8_t{1} << c);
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
				const std::uint8_t bit = static_cast<std::uint8_t>(std::uint8_t{1} << c);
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
				const int base_d = future_demand[c] > 0 ? future_demand[c] : 0;
				const int rem_def = deficits[c] > 0 ? deficits[c] : 0;
				const int d = (base_d <= std::numeric_limits<int>::max() - rem_def)
								  ? (base_d + rem_def)
								  : std::numeric_limits<int>::max();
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
			const bool is_utility = i < has_utility_ability.size() && has_utility_ability[i] != 0;
			candidates.push_back(CandidateLandScore{i, is_utility, scarce_conflict, demand_conflict,
													lands[i].colors.size(), lands[i].instance_id,
													seen_mask});
		}
		compact_sort(candidates.begin(), candidates.end(),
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
			const std::uint32_t mask_bit = std::uint32_t{1} << cand.color_mask;
			if ((tried_masks & mask_bit) != 0)
			{
				continue;
			}
			tried_masks |= mask_bit;
			const std::size_t idx = cand.index;
			lands[idx].used = true;
			--deficits[tc];
			out_chosen.push_back(PlannedLandTap{lands[idx].instance_id, needed_color});
			if (assign_colored_deficits(lands, deficits, future_demand, has_utility_ability,
										out_chosen, nodes_remaining))
			{
				return true;
			}
			out_chosen.pop_back();
			++deficits[tc];
			lands[idx].used = false;
		}
		return false;
	}

	bool assign_colored_deficits(std::vector<MultiColorLandOption>& lands,
								 std::array<int, mana_color_count>& deficits,
								 std::vector<PlannedLandTap>& out_chosen, int& nodes_remaining)
	{
		const std::array<int, mana_color_count> no_demand{};
		return assign_colored_deficits(lands, deficits, no_demand, {}, out_chosen, nodes_remaining);
	}

	bool assign_colored_deficits_with_fallback(
		std::vector<MultiColorLandOption>& lands, std::array<int, mana_color_count>& deficits,
		const std::array<int, mana_color_count>& future_demand,
		std::span<const std::uint8_t> has_utility_ability, std::vector<PlannedLandTap>& out_chosen,
		int& nodes_remaining)
	{
		if (assign_colored_deficits(lands, deficits, future_demand, has_utility_ability, out_chosen,
									nodes_remaining))
		{
			return true;
		}
		if (nodes_remaining > 0)
		{
			return false;
		}
		// Backtracking budget exhausted: fall back to exact bipartite matching
		// so affordability agrees across all mana solvers.
		out_chosen.clear();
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
					return false;
				}
			}
		}
		for (std::size_t i = 0; i < lands.size(); ++i)
		{
			if (matched_color_for_land[i] >= 0)
			{
				lands[i].used = true;
				out_chosen.push_back(PlannedLandTap{
					lands[i].instance_id, static_cast<ManaColor>(matched_color_for_land[i])});
			}
		}
		return true;
	}

	bool can_pay_cost_with_pool_and_lands(const ManaPool& pool,
										  const std::vector<MultiColorLandOption>& base_lands,
										  int excluded_land_id, const ManaCost& cost)
	{
		if (pool.can_pay(cost))
		{
			return true;
		}
		if (cost.generic < 0)
		{
			return false;
		}
		std::array<int, mana_color_count> deficits{};
		for (std::size_t c = 0; c < mana_color_count; ++c)
		{
			if (cost.colored[c] < 0)
			{
				return false;
			}
			deficits[c] = std::max(0, cost.colored[c] - pool.colored[c]);
		}

		std::vector<MultiColorLandOption> lands = base_lands;
		if (excluded_land_id > 0)
		{
			for (MultiColorLandOption& land : lands)
			{
				if (land.instance_id == excluded_land_id)
				{
					land.used = true;
					break;
				}
			}
		}

		std::vector<PlannedLandTap> chosen;
		int nodes_remaining = 512;
		const std::array<int, mana_color_count> no_demand{};
		if (!assign_colored_deficits_with_fallback(lands, deficits, no_demand, {}, chosen,
												   nodes_remaining))
		{
			return false;
		}

		ManaPool after_colored = pool;
		for (const PlannedLandTap& tap : chosen)
		{
			++after_colored.colored[color_index(tap.color)];
		}
		std::int64_t spare_in_pool = after_colored.colorless;
		for (std::size_t c = 0; c < mana_color_count; ++c)
		{
			spare_in_pool += static_cast<std::int64_t>(after_colored.colored[c]) -
							 static_cast<std::int64_t>(cost.colored[c]);
		}
		std::int64_t unused_lands = 0;
		for (const MultiColorLandOption& land : lands)
		{
			if (!land.used)
			{
				++unused_lands;
			}
		}
		return spare_in_pool + unused_lands >= static_cast<std::int64_t>(cost.generic);
	}

	std::optional<std::vector<PlannedLandTap>>
	plan_auto_tap_detailed(const MatchState& state, const CardCatalog& catalog, int player,
						   const ManaCost& cost, int exclude_land_id)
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
			if (perm.controller != player || perm.tapped ||
				(exclude_land_id > 0 && perm.instance_id == exclude_land_id))
			{
				continue;
			}
			std::optional<CardDef> def_buf;
			const CardDef* def = resolve_permanent_def(perm, catalog, def_buf);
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
				perm.instance_id, std::vector<ManaColor>(colors.begin(), colors.end()), false});
			has_utility_ability.push_back(
				land_has_usable_utility_ability(perm, *def) ? std::uint8_t{1} : std::uint8_t{0});
		}
		if (lands.empty())
		{
			return std::nullopt;
		}

		std::array<int, mana_color_count> post_demand =
			compute_future_demand(state, catalog, player);
		for (std::size_t c = 0; c < mana_color_count; ++c)
		{
			const int pips = cost.colored[c];
			if (pips > 0)
			{
				post_demand[c] = (post_demand[c] > pips) ? (post_demand[c] - pips) : 0;
			}
		}

		std::array<int, mana_color_count> deficits{};
		for (std::size_t c = 0; c < mana_color_count; ++c)
		{
			const int deficit = cost.colored[c] - sim_pool.colored[c];
			deficits[c] = deficit > 0 ? deficit : 0;
		}

		std::vector<PlannedLandTap> chosen;
		int nodes_remaining = 512;
		if (!assign_colored_deficits_with_fallback(lands, deficits, post_demand,
												   has_utility_ability, chosen, nodes_remaining))
		{
			return std::nullopt;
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
					const int d = post_demand[c];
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
				else if (lands[i].instance_id <
						 lands[static_cast<std::size_t>(best_index)].instance_id)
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
					const int d = post_demand[c];
					const int av = available_color_counts[c];
					if (d < best_c_demand || (d == best_c_demand && av > best_c_avail))
					{
						best_c_demand = d;
						best_c_avail = av;
						chosen_color = mc;
					}
				}
			}
			chosen.push_back(PlannedLandTap{pick.instance_id, chosen_color});
			for (const ManaColor mc : pick.colors)
			{
				--available_color_counts[color_index(mc)];
			}
			--generic_deficit;
		}

		return chosen;
	}

	std::optional<ConvokePlan> plan_auto_tap_with_convoke(const MatchState& state,
														  const CardCatalog& catalog, int player,
														  const ManaCost& cost,
														  std::span<const int> convoke_perm_ids,
														  int exclude_land_id)
	{
		if (convoke_perm_ids.empty())
		{
			auto lands_plan =
				plan_auto_tap_detailed(state, catalog, player, cost, exclude_land_id);
			if (!lands_plan.has_value())
			{
				return std::nullopt;
			}
			return ConvokePlan{std::move(*lands_plan), {}};
		}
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

		// Validate all convoke creatures are unique, controlled, untapped creatures.
		// Summoning-sick creatures CAN convoke.
		std::vector<MultiColorLandOption> sources;
		std::vector<std::uint8_t> has_utility_ability;
		std::vector<int> validated_convoke;
		validated_convoke.reserve(convoke_perm_ids.size());
		for (const int pid : convoke_perm_ids)
		{
			if (contains_id(validated_convoke, pid))
			{
				return std::nullopt;
			}
			const Permanent* perm = find_permanent(state, pid);
			if (perm == nullptr || perm->controller != player || perm->tapped)
			{
				return std::nullopt;
			}
			std::optional<CardDef> cdef_buf;
			const CardDef* cdef = resolve_permanent_def(*perm, catalog, cdef_buf);
			if (cdef == nullptr || cdef->type != CardType::creature)
			{
				return std::nullopt;
			}
			const ManaColorFlags cflags = card_color_flags(*cdef);
			std::vector<ManaColor> colors;
			for (std::size_t c = 0; c < mana_color_count; ++c)
			{
				const auto mc = static_cast<ManaColor>(c);
				if (cflags.has(mc))
				{
					colors.push_back(mc);
				}
			}
			validated_convoke.push_back(pid);
			sources.push_back(MultiColorLandOption{pid, std::move(colors), false});
			has_utility_ability.push_back(std::uint8_t{0});
		}

		const std::size_t convoke_count = sources.size();
		for (const Permanent& perm : state.battlefield)
		{
			if (perm.controller != player || perm.tapped ||
				(exclude_land_id > 0 && perm.instance_id == exclude_land_id) ||
				contains_id(validated_convoke, perm.instance_id))
			{
				continue;
			}
			std::optional<CardDef> def_buf;
			const CardDef* def = resolve_permanent_def(perm, catalog, def_buf);
			if (def == nullptr || def->type != CardType::land)
			{
				continue;
			}
			const auto colors = card_mana_colors(*def);
			if (colors.empty())
			{
				continue;
			}
			sources.push_back(MultiColorLandOption{
				perm.instance_id, std::vector<ManaColor>(colors.begin(), colors.end()), false});
			// Mark lands as utility=1 relative to convoke creatures so convoke pays colored
			// deficits first before tapping any land.
			has_utility_ability.push_back(std::uint8_t{1});
		}

		const PlayerState& current = state.players[static_cast<std::size_t>(player)];
		ManaPool sim_pool = current.mana_pool;
		std::array<int, mana_color_count> deficits{};
		for (std::size_t c = 0; c < mana_color_count; ++c)
		{
			const int deficit = cost.colored[c] - sim_pool.colored[c];
			deficits[c] = deficit > 0 ? deficit : 0;
		}

		std::array<int, mana_color_count> post_demand =
			compute_future_demand(state, catalog, player);
		for (std::size_t c = 0; c < mana_color_count; ++c)
		{
			const int pips = cost.colored[c];
			if (pips > 0)
			{
				post_demand[c] = (post_demand[c] > pips) ? (post_demand[c] - pips) : 0;
			}
		}

		std::vector<PlannedLandTap> chosen_colored;
		int nodes_remaining = 512;
		if (!assign_colored_deficits_with_fallback(sources, deficits, post_demand,
												   has_utility_ability, chosen_colored,
												   nodes_remaining))
		{
			return std::nullopt;
		}

		ConvokePlan plan;
		plan.convoked_perm_ids = validated_convoke;
		int convoke_used_for_colored = 0;
		std::array<int, mana_color_count> need_from_pool = cost.colored;
		for (const PlannedLandTap& tap : chosen_colored)
		{
			bool matched_convoke = false;
			for (std::size_t i = 0; i < convoke_count; ++i)
			{
				if (sources[i].instance_id == tap.instance_id && sources[i].used)
				{
					matched_convoke = true;
					break;
				}
			}
			if (matched_convoke)
			{
				++convoke_used_for_colored;
				const std::size_t ci = color_index(tap.color);
				if (need_from_pool[ci] > 0)
				{
					--need_from_pool[ci];
					++plan.convoke_colored_paid[ci];
				}
			}
			else
			{
				plan.lands.push_back(tap);
				++sim_pool.colored[color_index(tap.color)];
			}
		}

		int spare_in_pool = current.mana_pool.colorless;
		for (std::size_t c = 0; c < mana_color_count; ++c)
		{
			spare_in_pool += (sim_pool.colored[c] - need_from_pool[c]);
		}

		const int unused_convoke = static_cast<int>(convoke_count) - convoke_used_for_colored;
		const int generic_after_pool = std::max(0, cost.generic - spare_in_pool);
		if (unused_convoke > generic_after_pool)
		{
			return std::nullopt;
		}
		plan.convoke_generic_paid = unused_convoke;
		int generic_deficit = cost.generic - spare_in_pool - plan.convoke_generic_paid;
		if (generic_deficit <= 0)
		{
			return plan;
		}

		// Tap unused lands to cover remaining generic mana.
		while (generic_deficit > 0)
		{
			int best_index = -1;
			std::int64_t best_demand = std::numeric_limits<std::int64_t>::max();
			std::size_t best_flex = std::numeric_limits<std::size_t>::max();
			for (std::size_t i = convoke_count; i < sources.size(); ++i)
			{
				if (sources[i].used)
				{
					continue;
				}
				std::int64_t demand = 0;
				for (const ManaColor mc : sources[i].colors)
				{
					demand += static_cast<std::int64_t>(post_demand[color_index(mc)]);
				}
				const std::size_t flex = sources[i].colors.size();
				if (best_index < 0 || demand < best_demand ||
					(demand == best_demand && flex < best_flex) ||
					(demand == best_demand && flex == best_flex &&
					 sources[i].instance_id <
						 sources[static_cast<std::size_t>(best_index)].instance_id))
				{
					best_index = static_cast<int>(i);
					best_demand = demand;
					best_flex = flex;
				}
			}
			if (best_index < 0)
			{
				return std::nullopt;
			}
			MultiColorLandOption& pick = sources[static_cast<std::size_t>(best_index)];
			pick.used = true;
			plan.lands.push_back(PlannedLandTap{pick.instance_id, pick.colors.front()});
			--generic_deficit;
		}
		return plan;
	}

	int clamp_to_nonneg_int(std::int64_t value) noexcept
	{
		if (value <= 0)
		{
			return 0;
		}
		constexpr std::int64_t max_int = static_cast<std::int64_t>(std::numeric_limits<int>::max());
		if (value >= max_int)
		{
			return std::numeric_limits<int>::max();
		}
		return static_cast<int>(value);
	}

	bool card_matches_cost_filter(const CardDef* def, const std::optional<CardType>& filter_type,
								  const std::string& filter_subtype, bool noncreature_only) noexcept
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
		if (noncreature_only && (def->type == CardType::creature || def->type == CardType::land))
		{
			return false;
		}
		if (!filter_subtype.empty() && !card_has_subtype(*def, filter_subtype))
		{
			return false;
		}
		return true;
	}

	std::int64_t count_scaling_permanents(const MatchState& state, const CardCatalog& catalog,
										  int source_controller,
										  const CostModifierDef& mod) noexcept
	{
		const bool has_explicit_scale =
			mod.scale_card_type.has_value() || !mod.scale_subtype.empty();
		const std::optional<CardType>& filter_type =
			has_explicit_scale ? mod.scale_card_type : mod.card_type;
		const std::string& filter_subtype = has_explicit_scale ? mod.scale_subtype : mod.subtype;
		const bool noncreature_only = has_explicit_scale ? false : mod.noncreature_only;

		std::int64_t count = 0;
		for (const Permanent& perm : state.battlefield)
		{
			if (mod.scale_controller_only && perm.controller != source_controller)
			{
				continue;
			}
			std::optional<CardDef> pdef_buf;
			const CardDef* pdef = resolve_permanent_def(perm, catalog, pdef_buf);
			if (pdef != nullptr &&
				card_matches_cost_filter(pdef, filter_type, filter_subtype, noncreature_only))
			{
				++count;
			}
		}
		return count;
	}

	std::int64_t cost_modifier_delta_for_spell(const MatchState& state, const CardCatalog& catalog,
											   int player, const CardDef* card) noexcept
	{
		std::int64_t delta = 0;
		for (const Permanent& perm : state.battlefield)
		{
			std::optional<CardDef> pdef_buf;
			const CardDef* pdef = resolve_permanent_def(perm, catalog, pdef_buf);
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
				if (!scope_ok || !card_matches_cost_filter(card, mod.card_type, mod.subtype,
														   mod.noncreature_only))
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

	std::int64_t cost_modifier_delta_for_ability(const MatchState& state,
												 const CardCatalog& catalog, int player,
												 const CardDef* source_card) noexcept
	{
		std::int64_t delta = 0;
		for (const Permanent& perm : state.battlefield)
		{
			if (perm.controller != player)
			{
				continue;
			}
			std::optional<CardDef> pdef_buf;
			const CardDef* pdef = resolve_permanent_def(perm, catalog, pdef_buf);
			if (pdef == nullptr)
			{
				continue;
			}
			for (const CostModifierDef& mod : pdef->cost_modifiers)
			{
				if (mod.generic_delta == 0 || mod.scope != CostModifierScope::controller_abilities)
				{
					continue;
				}
				if (!card_matches_cost_filter(source_card, mod.card_type, mod.subtype,
											  mod.noncreature_only))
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

	std::int64_t spell_ward_total(const MatchState& state, const CardCatalog& catalog, int player,
								  const Target& target, const Target& secondary_target) noexcept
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

	std::int64_t spell_raw_generic_with_modifiers(const MatchState& state,
												  const CardCatalog& catalog, int player,
												  const ManaCost& base_cost, const Target& target,
												  const Target& secondary_target, int chosen_x,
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

	ManaCost effective_cast_cost_with_base(const MatchState& state, const CardCatalog& catalog,
										   int player, const ManaCost& base_cost,
										   const Target& target, const Target& secondary_target,
										   int chosen_x, const CardDef* card) noexcept
	{
		ManaCost total = base_cost;
		total.generic = clamp_to_nonneg_int(spell_raw_generic_with_modifiers(
			state, catalog, player, base_cost, target, secondary_target, chosen_x, card));
		return total;
	}
} // namespace internal

ManaCost effective_cast_cost(const MatchState& state, const CardCatalog& catalog, int player,
							 const CardDef& card, const Target& target,
							 const Target& secondary_target) noexcept
{
	return effective_cast_cost_with_base(state, catalog, player, card.cost, target,
										 secondary_target, 0, &card);
}

ManaCost effective_ability_cost(const MatchState& state, const CardCatalog& catalog, int player,
								const ActivatedAbilityDef& ability, const Target& target,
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

ManaCost effective_equip_cost(const MatchState& state, const CardCatalog& catalog, int player,
							  const CardDef& equipment, const Target& target) noexcept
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

ManaCost effective_cycling_cost(const MatchState& state, const CardCatalog& catalog, int player,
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
	bool can_undo_action_impl(const MatchState& state, const PlayerState& ps, int player,
							  const UndoAction& action) noexcept
	{
		if (!is_in_priority_window(state) || state.phase == Phase::mulligan ||
			state.phase == Phase::cleanup || state.priority_player != player)
		{
			return false;
		}
		if (action.rng_state_snapshot != state.rng_state ||
			action.turn_number != state.turn_number || action.phase != state.phase ||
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
			if (state.active_player != player || state.priority_player != player ||
				!state.stack.empty())
			{
				return false;
			}
			if (ps.lands_played_this_turn <= 0)
			{
				return false;
			}
			const Permanent* perm = find_permanent(state, action.permanent_id);
			if (perm == nullptr || perm->controller != player || perm->card_id != action.card_id ||
				perm->is_token || perm->tapped != action.entered_tapped || perm->attached_to != 0)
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

	void pop_matching_manual_tap(PlayerControlState& ctrl, int permanent_id,
								 bool was_land_tap) noexcept
	{
		if (!ctrl.manual_mana_taps.empty() &&
			ctrl.manual_mana_taps.back().permanent_id == permanent_id &&
			ctrl.manual_mana_taps.back().was_land_tap == was_land_tap)
		{
			ctrl.manual_mana_taps.pop_back();
		}
		if (was_land_tap && !ctrl.manual_tapped_lands.empty() &&
			ctrl.manual_tapped_lands.back() == permanent_id)
		{
			const bool pop_color =
				(ctrl.manual_tapped_colors.size() == ctrl.manual_tapped_lands.size());
			ctrl.manual_tapped_lands.pop_back();
			if (pop_color)
			{
				ctrl.manual_tapped_colors.pop_back();
			}
		}
	}

	bool execute_undo_action(MatchState& state, PlayerState& ps, PlayerControlState& ctrl,
							 int player, const UndoAction& action) noexcept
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
			pop_matching_manual_tap(ctrl, action.permanent_id, true);
			ctrl.undo_stack.pop_back();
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
			pop_matching_manual_tap(ctrl, action.permanent_id, false);
			ctrl.undo_stack.pop_back();
			return true;
		}
		case UndoActionKind::play_land:
		{
			auto it = std::find_if(state.battlefield.begin(), state.battlefield.end(),
								   [id = action.permanent_id](const Permanent& p) noexcept
								   { return p.instance_id == id; });
			if (it == state.battlefield.end())
			{
				return false;
			}
			state.battlefield.erase(it);
			--ps.lands_played_this_turn;
			const std::size_t insert_pos = std::min(action.hand_index, ps.hand.size());
			ps.hand.insert(ps.hand.begin() + static_cast<std::ptrdiff_t>(insert_pos),
						   action.card_id);
			state.consecutive_passes = action.prev_consecutive_passes;
			ctrl.undo_stack.pop_back();
			return true;
		}
		}
		return false;
	}

	bool execute_undo_action_with_catalog(MatchState& state, const CardCatalog& catalog,
										  PlayerState& ps, PlayerControlState& ctrl, int player,
										  const UndoAction& action) noexcept
	{
		const bool was_mana_ability = (action.kind == UndoActionKind::mana_ability);
		const int perm_id = action.permanent_id;
		const int ability_index = action.ability_index;
		if (!execute_undo_action(state, ps, ctrl, player, action))
		{
			return false;
		}
		if (was_mana_ability && ability_index >= 0)
		{
			if (Permanent* perm = find_permanent(state, perm_id))
			{
				std::optional<CardDef> def_buf;
				const CardDef* def = resolve_permanent_def(*perm, catalog, def_buf);
				if (def != nullptr &&
					static_cast<std::size_t>(ability_index) < def->activated_abilities.size())
				{
					const int charge_cost =
						def->activated_abilities[static_cast<std::size_t>(ability_index)]
							.charge_cost;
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
} // namespace

namespace internal
{
	bool undo_last_land_tap_impl(MatchState& state, const CardCatalog& catalog, int player,
								 bool record_cmd)
	{
		validate_player_index(player);
		const int pre_turn = state.turn_number;
		const Phase pre_phase = state.phase;
		PlayerState& current = state.players[static_cast<std::size_t>(player)];
		PlayerControlState& ctrl = state.player_controls[static_cast<std::size_t>(player)];

		if (!ctrl.undo_stack.empty())
		{
			const UndoAction& top = ctrl.undo_stack.back();
			if (top.kind == UndoActionKind::tap_land || top.kind == UndoActionKind::mana_ability)
			{
				if (!execute_undo_action_with_catalog(state, catalog, current, ctrl, player, top))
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
		if (!is_in_priority_window(state) || state.phase == Phase::mulligan ||
			state.phase == Phase::cleanup || state.priority_player != player)
		{
			return false;
		}
		if (ctrl.manual_tapped_lands.empty())
		{
			return false;
		}
		const int land_id = ctrl.manual_tapped_lands.back();
		std::optional<ManaColor> recorded_color;
		if (ctrl.manual_tapped_colors.size() == ctrl.manual_tapped_lands.size())
		{
			recorded_color = ctrl.manual_tapped_colors.back();
		}
		Permanent* perm = find_permanent(state, land_id);
		if (perm == nullptr || perm->controller != player || !perm->tapped)
		{
			return false;
		}
		std::optional<CardDef> def_buf;
		const CardDef* def = resolve_permanent_def(*perm, catalog, def_buf);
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
		pop_matching_manual_tap(ctrl, land_id, true);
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
} // namespace internal

bool tap_land_for_mana(MatchState& state, const CardCatalog& catalog, int player, int permanent_id,
					   std::optional<ManaColor> chosen_color)
{
	validate_player_index(player);
	if (!is_in_priority_window(state) || state.phase == Phase::mulligan ||
		state.phase == Phase::cleanup || state.priority_player != player)
	{
		return false;
	}
	Permanent* perm = find_permanent(state, permanent_id);
	if (perm == nullptr || perm->controller != player || perm->tapped)
	{
		return false;
	}
	std::optional<CardDef> def_buf;
	const CardDef* def = resolve_permanent_def(*perm, catalog, def_buf);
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
	PlayerControlState& ctrl = state.player_controls[static_cast<std::size_t>(player)];
	ctrl.manual_tapped_lands.push_back(permanent_id);
	ctrl.manual_tapped_colors.push_back(color_to_add);
	ctrl.manual_mana_taps.push_back(ManualManaTap{permanent_id, {color_to_add}, 0, true, -1});

	UndoAction undo;
	undo.kind = UndoActionKind::tap_land;
	undo.permanent_id = permanent_id;
	undo.prev_tapped = false;
	undo.colors_added = {color_to_add};
	undo.prev_mana_pool = prev_pool;
	undo.prev_consecutive_passes = state.consecutive_passes;
	undo.rng_state_snapshot = state.rng_state;
	undo.turn_number = pre_turn;
	undo.phase = pre_phase;
	undo.priority_player = state.priority_player;
	push_undo_action(ctrl, std::move(undo));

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
	const PlayerControlState& ctrl = state.player_controls[static_cast<std::size_t>(player)];
	if (ctrl.undo_stack.empty())
	{
		return false;
	}
	return can_undo_action_impl(state, current, player, ctrl.undo_stack.back());
}

std::optional<UndoActionKind> next_undo_action_kind(const MatchState& state, int player) noexcept
{
	if (!can_undo_safely(state, player))
	{
		return std::nullopt;
	}
	return state.player_controls[static_cast<std::size_t>(player)].undo_stack.back().kind;
}

bool undo_last_action(MatchState& state, const CardCatalog& catalog, int player)
{
	validate_player_index(player);
	const int pre_turn = state.turn_number;
	const Phase pre_phase = state.phase;
	PlayerState& current = state.players[static_cast<std::size_t>(player)];
	PlayerControlState& ctrl = state.player_controls[static_cast<std::size_t>(player)];
	if (ctrl.undo_stack.empty())
	{
		return false;
	}
	if (!execute_undo_action_with_catalog(state, catalog, current, ctrl, player,
										  ctrl.undo_stack.back()))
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

bool undo_last_land_tap(MatchState& state, const CardCatalog& catalog, int player)
{
	return undo_last_land_tap_impl(state, catalog, player, true);
}

namespace internal
{
	bool undo_all_manual_land_taps_impl(MatchState& state, const CardCatalog& catalog, int player)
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
} // namespace internal

void undo_all_manual_land_taps(MatchState& state, const CardCatalog& catalog, int player)
{
	(void)undo_all_manual_land_taps_impl(state, catalog, player);
}

namespace
{
	int saturating_add_nonneg(int a, int b) noexcept
	{
		const int lhs = a > 0 ? a : 0;
		const int rhs = b > 0 ? b : 0;
		return (lhs <= std::numeric_limits<int>::max() - rhs) ? (lhs + rhs)
															  : std::numeric_limits<int>::max();
	}

	int saturating_mul_nonneg(int a, int b) noexcept
	{
		if (a <= 0 || b <= 0)
		{
			return 0;
		}
		if (a > std::numeric_limits<int>::max() / b)
		{
			return std::numeric_limits<int>::max();
		}
		return a * b;
	}

	struct OpenAbilityOption
	{
		std::size_t ability_index = 0;
		bool tap = false;
		bool sacrifice_self = false;
		bool once_per_turn = false;
		int charge_cost = 0;
		int amount = 0;
		int colorless = 0;
		ManaColorList colors{};
	};

	struct ExclusiveManaBucket
	{
		bool has = false;
		int charge_cost = 0;
		std::size_t ability_index = 0;
		bool requires_sacrifice = false;
		int amount = 0;
		int colorless = 0;
		ManaColorList colors{};
		std::array<std::optional<std::size_t>, mana_color_count> color_ability_indices{};
		std::optional<std::size_t> colorless_ability_index{};
	};

	void merge_option_into_bucket(ExclusiveManaBucket& bucket,
								  const OpenAbilityOption& opt) noexcept
	{
		if (!bucket.has || opt.amount > bucket.amount)
		{
			bucket.has = true;
			bucket.charge_cost = opt.charge_cost;
			bucket.ability_index = opt.ability_index;
			bucket.requires_sacrifice = opt.sacrifice_self;
			bucket.amount = opt.amount;
			bucket.colorless = opt.colorless;
			bucket.colors = opt.colors;
			bucket.color_ability_indices.fill(std::nullopt);
			for (const ManaColor mc : opt.colors)
			{
				bucket.color_ability_indices[color_index(mc)] = opt.ability_index;
			}
			bucket.colorless_ability_index =
				(opt.colorless > 0) ? std::optional<std::size_t>(opt.ability_index) : std::nullopt;
			return;
		}
		if (opt.amount == bucket.amount)
		{
			for (const ManaColor mc : opt.colors)
			{
				const std::size_t c = color_index(mc);
				if (!bucket.colors.contains(mc))
				{
					bucket.colors.push_back(mc);
				}
				if (!bucket.color_ability_indices[c].has_value())
				{
					bucket.color_ability_indices[c] = opt.ability_index;
				}
			}
			if (opt.colorless > 0 &&
				(!bucket.colorless_ability_index.has_value() || opt.colorless > bucket.colorless))
			{
				bucket.colorless = opt.colorless;
				bucket.colorless_ability_index = opt.ability_index;
			}
		}
	}

	void add_bucket_by_charge(std::vector<ExclusiveManaBucket>& buckets,
							  const OpenAbilityOption& opt)
	{
		for (ExclusiveManaBucket& bucket : buckets)
		{
			if (bucket.charge_cost == opt.charge_cost)
			{
				merge_option_into_bucket(bucket, opt);
				return;
			}
		}
		ExclusiveManaBucket bucket;
		merge_option_into_bucket(bucket, opt);
		buckets.push_back(std::move(bucket));
	}

	struct ChargeDpCell
	{
		int mana = 0;
		int colorless = 0;
	};

	bool better_charge_dp_cell(const ChargeDpCell& cand, const ChargeDpCell& cur) noexcept
	{
		if (cand.mana != cur.mana)
		{
			return cand.mana > cur.mana;
		}
		return cand.colorless > cur.colorless;
	}

	std::vector<ChargeDpCell> run_charge_dp(const std::vector<OpenAbilityOption>& opts, int budget,
											std::size_t skip_index)
	{
		std::vector<ChargeDpCell> dp(static_cast<std::size_t>(budget) + 1);
		for (std::size_t i = 0; i < opts.size(); ++i)
		{
			if (i == skip_index)
			{
				continue;
			}
			const OpenAbilityOption& opt = opts[i];
			if (opt.charge_cost <= 0 || opt.charge_cost > budget)
			{
				continue;
			}
			const int max_copies = opt.once_per_turn ? 1 : (budget / opt.charge_cost);
			int remaining = max_copies;
			int chunk = 1;
			while (remaining > 0)
			{
				const int take = std::min(chunk, remaining);
				remaining -= take;
				chunk = (chunk <= remaining / 2) ? (chunk * 2) : remaining;
				const std::int64_t weight64 =
					static_cast<std::int64_t>(take) * static_cast<std::int64_t>(opt.charge_cost);
				if (weight64 > static_cast<std::int64_t>(budget))
				{
					break;
				}
				const int weight = static_cast<int>(weight64);
				const int val_mana = saturating_mul_nonneg(take, opt.amount);
				const int val_colorless = saturating_mul_nonneg(take, opt.colorless);
				for (int c = budget; c >= weight; --c)
				{
					const ChargeDpCell prev = dp[static_cast<std::size_t>(c - weight)];
					const ChargeDpCell cand{saturating_add_nonneg(prev.mana, val_mana),
											saturating_add_nonneg(prev.colorless, val_colorless)};
					ChargeDpCell& dst = dp[static_cast<std::size_t>(c)];
					if (better_charge_dp_cell(cand, dst))
					{
						dst = cand;
					}
				}
			}
		}
		return dp;
	}

	ExclusiveManaBucket
	solve_charge_only_bucket(const std::vector<OpenAbilityOption>& charge_only_opts, int budget)
	{
		ExclusiveManaBucket out_bucket;
		if (budget <= 0 || charge_only_opts.empty())
		{
			return out_bucket;
		}
		std::vector<OpenAbilityOption> eligible;
		eligible.reserve(charge_only_opts.size());
		for (const OpenAbilityOption& opt : charge_only_opts)
		{
			if (opt.charge_cost > 0 && opt.charge_cost <= budget)
			{
				eligible.push_back(opt);
			}
		}
		if (eligible.empty())
		{
			return out_bucket;
		}

		bool uniform = true;
		const int unit_cost = eligible[0].charge_cost;
		const int unit_amount = eligible[0].amount;
		for (std::size_t i = 1; i < eligible.size(); ++i)
		{
			if (eligible[i].charge_cost != unit_cost || eligible[i].amount != unit_amount)
			{
				uniform = false;
				break;
			}
		}

		if (uniform)
		{
			const int cap_by_counters = budget / unit_cost;
			int sum_max_acts = 0;
			struct ColorlessEntry
			{
				int colorless = 0;
				int max_acts = 0;
				std::size_t ability_index = 0;
			};
			std::vector<ColorlessEntry> cl_entries;
			for (const OpenAbilityOption& opt : eligible)
			{
				const int opt_acts = opt.once_per_turn ? 1 : cap_by_counters;
				sum_max_acts = saturating_add_nonneg(sum_max_acts, opt_acts);
				if (opt.colorless > 0)
				{
					cl_entries.push_back(
						ColorlessEntry{opt.colorless, opt_acts, opt.ability_index});
				}
			}
			const int total_acts = std::min(cap_by_counters, sum_max_acts);
			if (total_acts <= 0 || unit_amount <= 0)
			{
				return out_bucket;
			}
			out_bucket.has = true;
			out_bucket.ability_index = eligible[0].ability_index;
			out_bucket.amount = saturating_mul_nonneg(total_acts, unit_amount);
			for (const OpenAbilityOption& opt : eligible)
			{
				for (const ManaColor mc : opt.colors)
				{
					const std::size_t c = color_index(mc);
					if (!out_bucket.colors.contains(mc))
					{
						out_bucket.colors.push_back(mc);
					}
					if (!out_bucket.color_ability_indices[c].has_value())
					{
						out_bucket.color_ability_indices[c] = opt.ability_index;
					}
				}
			}
			compact_sort(cl_entries.begin(), cl_entries.end(),
						 [](const ColorlessEntry& a, const ColorlessEntry& b) noexcept
						 {
							 if (a.colorless != b.colorless)
							 {
								 return a.colorless > b.colorless;
							 }
							 return a.ability_index < b.ability_index;
						 });
			int acts_left = total_acts;
			for (const ColorlessEntry& entry : cl_entries)
			{
				if (acts_left <= 0)
				{
					break;
				}
				const int take = std::min(acts_left, entry.max_acts);
				if (take <= 0)
				{
					continue;
				}
				out_bucket.colorless = saturating_add_nonneg(
					out_bucket.colorless, saturating_mul_nonneg(take, entry.colorless));
				if (!out_bucket.colorless_ability_index.has_value())
				{
					out_bucket.colorless_ability_index = entry.ability_index;
				}
				acts_left -= take;
			}
			return out_bucket;
		}

		constexpr int max_charge_dp_budget = 256;
		if (budget <= max_charge_dp_budget)
		{
			const std::vector<ChargeDpCell> dp = run_charge_dp(eligible, budget, eligible.size());
			const ChargeDpCell best = dp[static_cast<std::size_t>(budget)];
			if (best.mana <= 0)
			{
				return out_bucket;
			}
			out_bucket.has = true;
			out_bucket.amount = best.mana;
			out_bucket.colorless = best.colorless;
			bool set_rep = false;
			for (std::size_t i = 0; i < eligible.size(); ++i)
			{
				const OpenAbilityOption& opt = eligible[i];
				const int rem_budget = budget - opt.charge_cost;
				const ChargeDpCell rem =
					opt.once_per_turn
						? run_charge_dp(eligible, budget, i)[static_cast<std::size_t>(rem_budget)]
						: dp[static_cast<std::size_t>(rem_budget)];
				const int with_mana = saturating_add_nonneg(rem.mana, opt.amount);
				if (with_mana != best.mana)
				{
					continue;
				}
				if (!set_rep)
				{
					out_bucket.ability_index = opt.ability_index;
					set_rep = true;
				}
				for (const ManaColor mc : opt.colors)
				{
					const std::size_t c = color_index(mc);
					if (!out_bucket.colors.contains(mc))
					{
						out_bucket.colors.push_back(mc);
					}
					if (!out_bucket.color_ability_indices[c].has_value())
					{
						out_bucket.color_ability_indices[c] = opt.ability_index;
					}
				}
				if (opt.colorless > 0 && !out_bucket.colorless_ability_index.has_value() &&
					saturating_add_nonneg(rem.colorless, opt.colorless) == best.colorless)
				{
					out_bucket.colorless_ability_index = opt.ability_index;
				}
			}
			return out_bucket;
		}

		// Bounded fallback for very large heterogeneous charge budgets.
		std::vector<std::size_t> order(eligible.size());
		std::iota(order.begin(), order.end(), std::size_t{0});
		compact_sort(order.begin(), order.end(),
					 [&eligible](std::size_t a, std::size_t b) noexcept
					 {
						 const double ratio_a = static_cast<double>(eligible[a].amount) /
												static_cast<double>(eligible[a].charge_cost);
						 const double ratio_b = static_cast<double>(eligible[b].amount) /
												static_cast<double>(eligible[b].charge_cost);
						 if (ratio_a != ratio_b)
						 {
							 return ratio_a > ratio_b;
						 }
						 return eligible[a].ability_index < eligible[b].ability_index;
					 });
		int greedy_mana = 0;
		int greedy_cl = 0;
		int rem_budget = budget;
		ExclusiveManaBucket greedy_bucket;
		for (const std::size_t idx : order)
		{
			const OpenAbilityOption& opt = eligible[idx];
			const int max_acts = opt.once_per_turn ? 1 : (rem_budget / opt.charge_cost);
			const int take = std::min(max_acts, rem_budget / opt.charge_cost);
			if (take <= 0)
			{
				continue;
			}
			rem_budget -= take * opt.charge_cost;
			greedy_mana =
				saturating_add_nonneg(greedy_mana, saturating_mul_nonneg(take, opt.amount));
			greedy_cl =
				saturating_add_nonneg(greedy_cl, saturating_mul_nonneg(take, opt.colorless));
			if (!greedy_bucket.has)
			{
				greedy_bucket.has = true;
				greedy_bucket.ability_index = opt.ability_index;
			}
			for (const ManaColor mc : opt.colors)
			{
				const std::size_t c = color_index(mc);
				if (!greedy_bucket.colors.contains(mc))
				{
					greedy_bucket.colors.push_back(mc);
				}
				if (!greedy_bucket.color_ability_indices[c].has_value())
				{
					greedy_bucket.color_ability_indices[c] = opt.ability_index;
				}
			}
			if (opt.colorless > 0 && !greedy_bucket.colorless_ability_index.has_value())
			{
				greedy_bucket.colorless_ability_index = opt.ability_index;
			}
		}
		greedy_bucket.amount = greedy_mana;
		greedy_bucket.colorless = greedy_cl;

		ExclusiveManaBucket single_bucket;
		for (const OpenAbilityOption& opt : eligible)
		{
			const int cap = budget / opt.charge_cost;
			const int acts = opt.once_per_turn ? 1 : cap;
			const int mana = saturating_mul_nonneg(acts, opt.amount);
			if (mana > single_bucket.amount)
			{
				single_bucket = ExclusiveManaBucket{};
				single_bucket.has = true;
				single_bucket.ability_index = opt.ability_index;
				single_bucket.amount = mana;
				single_bucket.colorless = saturating_mul_nonneg(acts, opt.colorless);
				single_bucket.colors = opt.colors;
				for (const ManaColor mc : opt.colors)
				{
					single_bucket.color_ability_indices[color_index(mc)] = opt.ability_index;
				}
				if (opt.colorless > 0)
				{
					single_bucket.colorless_ability_index = opt.ability_index;
				}
			}
		}
		return (single_bucket.amount > greedy_bucket.amount) ? single_bucket : greedy_bucket;
	}

	struct PermManaPlan
	{
		bool valid = false;
		int total_mana = 0;
		int remaining_charges = 0;
		int total_colorless = 0;
		bool uses_tap_sac = false;
		bool uses_sac = false;
		ExclusiveManaBucket tap_only{};
		ExclusiveManaBucket sac_only{};
		ExclusiveManaBucket tap_sac{};
		ExclusiveManaBucket charge_only{};
	};

	bool is_better_perm_plan(const PermManaPlan& cand, const PermManaPlan& best) noexcept
	{
		if (!best.valid)
		{
			return true;
		}
		if (cand.total_mana != best.total_mana)
		{
			return cand.total_mana > best.total_mana;
		}
		if (cand.uses_tap_sac != best.uses_tap_sac)
		{
			return !cand.uses_tap_sac;
		}
		if (cand.uses_sac != best.uses_sac)
		{
			return !cand.uses_sac;
		}
		if (cand.remaining_charges != best.remaining_charges)
		{
			return cand.remaining_charges > best.remaining_charges;
		}
		return cand.total_colorless > best.total_colorless;
	}

	void emit_open_mana_bucket(OpenManaSummary& out, int permanent_id, bool is_land,
							   const ExclusiveManaBucket& bucket)
	{
		if (!bucket.has || bucket.amount <= 0)
		{
			return;
		}
		if (is_land)
		{
			out.land_mana = saturating_add_nonneg(out.land_mana, bucket.amount);
		}
		else
		{
			out.non_land_mana = saturating_add_nonneg(out.non_land_mana, bucket.amount);
		}
		out.colorless_sources = saturating_add_nonneg(out.colorless_sources, bucket.colorless);
		for (const ManaColor mc : bucket.colors)
		{
			++out.colored_sources[color_index(mc)];
		}
		out.producers.push_back(OpenManaProducer{
			permanent_id, bucket.ability_index, is_land, true, bucket.requires_sacrifice,
			bucket.amount, bucket.colorless, bucket.colors, bucket.color_ability_indices,
			bucket.colorless_ability_index});
	}
} // namespace

OpenManaSummary compute_open_mana(const MatchState& state, const CardCatalog& catalog,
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

		const bool sorcery_window = is_in_priority_window(state) && state.active_player == player &&
									state.priority_player == player && state.stack.empty() &&
									(state.phase == Phase::main_1 || state.phase == Phase::main_2);

		std::optional<BattlefieldSnapshot> snap;
		for (const Permanent& perm : state.battlefield)
		{
			if (perm.controller != player)
			{
				continue;
			}
			std::optional<CardDef> def_buf;
			const CardDef* def = resolve_permanent_def(perm, catalog, def_buf);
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
					out.land_mana = saturating_add_nonneg(out.land_mana, 1);
					for (const ManaColor mc : colors)
					{
						++out.colored_sources[color_index(mc)];
					}
					out.producers.push_back(
						OpenManaProducer{perm.instance_id, 0, true, false, false, 1, 0, colors});
				}
			}

			const int initial_charges = perm.charge_counters > 0 ? perm.charge_counters : 0;
			std::vector<ExclusiveManaBucket> tap_only_buckets;
			std::vector<ExclusiveManaBucket> sac_only_buckets;
			std::vector<ExclusiveManaBucket> tap_sac_buckets;
			std::vector<OpenAbilityOption> charge_only_opts;

			for (std::size_t ab_idx = 0; ab_idx < def->activated_abilities.size() && ab_idx < 32;
				 ++ab_idx)
			{
				const ActivatedAbilityDef& ab = def->activated_abilities[ab_idx];
				if (!is_pure_mana_ability(ab) ||
					!effective_ability_cost(state, catalog, player, ab, {}, def).empty())
				{
					continue;
				}
				if (ab.once_per_turn &&
					(perm.activated_mask_this_turn & (std::uint32_t{1} << ab_idx)) != 0)
				{
					continue;
				}
				if (ab.charge_cost > 0 && initial_charges < ab.charge_cost)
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

				int ab_amount = 0;
				int ab_colorless = 0;
				ManaColorList ab_colors{};
				for (const SpellEffect& eff : ab.effects)
				{
					if (eff.kind != EffectKind::add_mana || eff.amount <= 0)
					{
						continue;
					}
					ab_amount = saturating_add_nonneg(ab_amount, eff.amount);
					if (eff.mana_color.has_value())
					{
						if (!ab_colors.contains(*eff.mana_color))
						{
							ab_colors.push_back(*eff.mana_color);
						}
					}
					else
					{
						ab_colorless = saturating_add_nonneg(ab_colorless, eff.amount);
					}
				}
				if (ab_amount <= 0)
				{
					continue;
				}

				OpenAbilityOption opt;
				opt.ability_index = ab_idx;
				opt.tap = ab.tap;
				opt.sacrifice_self = ab.sacrifice_self;
				opt.once_per_turn = ab.once_per_turn;
				opt.charge_cost = ab.charge_cost > 0 ? ab.charge_cost : 0;
				opt.amount = ab_amount;
				opt.colorless = ab_colorless;
				opt.colors = ab_colors;

				if (opt.tap && opt.sacrifice_self)
				{
					add_bucket_by_charge(tap_sac_buckets, opt);
				}
				else if (opt.tap)
				{
					add_bucket_by_charge(tap_only_buckets, opt);
				}
				else if (opt.sacrifice_self)
				{
					add_bucket_by_charge(sac_only_buckets, opt);
				}
				else if (opt.charge_cost > 0)
				{
					charge_only_opts.push_back(std::move(opt));
				}
				else
				{
					ExclusiveManaBucket free_bucket;
					merge_option_into_bucket(free_bucket, opt);
					emit_open_mana_bucket(out, perm.instance_id, is_land, free_bucket);
				}
			}

			if (tap_only_buckets.empty() && sac_only_buckets.empty() && tap_sac_buckets.empty() &&
				charge_only_opts.empty())
			{
				continue;
			}

			PermManaPlan best_plan;

			// Mode A: combined tap+sacrifice ability plus remaining charge counters.
			for (const ExclusiveManaBucket& ts : tap_sac_buckets)
			{
				if (ts.charge_cost > initial_charges)
				{
					continue;
				}
				const int rem = initial_charges - ts.charge_cost;
				ExclusiveManaBucket charge_b = solve_charge_only_bucket(charge_only_opts, rem);
				PermManaPlan cand;
				cand.valid = true;
				cand.tap_sac = ts;
				cand.charge_only = std::move(charge_b);
				cand.uses_tap_sac = true;
				cand.uses_sac = true;
				cand.remaining_charges = rem;
				cand.total_mana =
					saturating_add_nonneg(cand.tap_sac.amount, cand.charge_only.amount);
				cand.total_colorless =
					saturating_add_nonneg(cand.tap_sac.colorless, cand.charge_only.colorless);
				if (is_better_perm_plan(cand, best_plan))
				{
					best_plan = std::move(cand);
				}
			}

			// Mode B: combinable tap-only and tapless-sacrifice abilities plus remaining charge
			// counters.
			for (std::size_t ti = 0; ti <= tap_only_buckets.size(); ++ti)
			{
				const bool has_t = ti < tap_only_buckets.size();
				const int t_cost = has_t ? tap_only_buckets[ti].charge_cost : 0;
				if (t_cost > initial_charges)
				{
					continue;
				}
				for (std::size_t si = 0; si <= sac_only_buckets.size(); ++si)
				{
					const bool has_s = si < sac_only_buckets.size();
					const int s_cost = has_s ? sac_only_buckets[si].charge_cost : 0;
					if (s_cost > initial_charges - t_cost)
					{
						continue;
					}
					const int rem = initial_charges - t_cost - s_cost;
					ExclusiveManaBucket charge_b = solve_charge_only_bucket(charge_only_opts, rem);
					if (!has_t && !has_s && !charge_b.has)
					{
						continue;
					}
					PermManaPlan cand;
					cand.valid = true;
					if (has_t)
					{
						cand.tap_only = tap_only_buckets[ti];
					}
					if (has_s)
					{
						cand.sac_only = sac_only_buckets[si];
					}
					cand.charge_only = std::move(charge_b);
					cand.uses_tap_sac = false;
					cand.uses_sac = has_s;
					cand.remaining_charges = rem;
					cand.total_mana = saturating_add_nonneg(
						saturating_add_nonneg(cand.tap_only.amount, cand.sac_only.amount),
						cand.charge_only.amount);
					cand.total_colorless = saturating_add_nonneg(
						saturating_add_nonneg(cand.tap_only.colorless, cand.sac_only.colorless),
						cand.charge_only.colorless);
					if (is_better_perm_plan(cand, best_plan))
					{
						best_plan = std::move(cand);
					}
				}
			}

			if (best_plan.valid)
			{
				emit_open_mana_bucket(out, perm.instance_id, is_land, best_plan.tap_only);
				emit_open_mana_bucket(out, perm.instance_id, is_land, best_plan.sac_only);
				emit_open_mana_bucket(out, perm.instance_id, is_land, best_plan.tap_sac);
				emit_open_mana_bucket(out, perm.instance_id, is_land, best_plan.charge_only);
			}
		}

		out.total_mana = saturating_add_nonneg(saturating_add_nonneg(out.pool_mana, out.land_mana),
											   out.non_land_mana);
		return out;
	}
	catch (...)
	{
		return {};
	}
}

namespace
{
	struct ManaAbilityYield
	{
		int amount = 0;
		int colorless = 0;
		std::array<int, mana_color_count> colored{};
		ManaColorList colors{};
		std::vector<ManaColorList> colored_slots{};
	};

	ManaAbilityYield collect_ability_mana_yield(const ActivatedAbilityDef& ab, bool include_slots)
	{
		ManaAbilityYield yield;
		for (const SpellEffect& eff : ab.effects)
		{
			if (eff.kind != EffectKind::add_mana || eff.amount <= 0)
			{
				continue;
			}
			yield.amount = saturating_add_nonneg(yield.amount, eff.amount);
			if (eff.mana_color.has_value())
			{
				const ManaColor mc = *eff.mana_color;
				yield.colored[color_index(mc)] =
					saturating_add_nonneg(yield.colored[color_index(mc)], eff.amount);
				if (!yield.colors.contains(mc))
				{
					yield.colors.push_back(mc);
				}
				if (include_slots)
				{
					for (int k = 0; k < eff.amount; ++k)
					{
						ManaColorList single{};
						single.push_back(mc);
						yield.colored_slots.push_back(single);
					}
				}
			}
			else
			{
				yield.colorless = saturating_add_nonneg(yield.colorless, eff.amount);
			}
		}
		return yield;
	}

	bool is_sorcery_mana_window(const MatchState& state, int player) noexcept
	{
		return is_in_priority_window(state) && state.active_player == player &&
			   state.priority_player == player && state.stack.empty() &&
			   (state.phase == Phase::main_1 || state.phase == Phase::main_2);
	}

	bool is_mana_ability_usable(const MatchState& state, const CardCatalog& catalog, int player,
								const Permanent& perm, const CardDef* def, std::size_t ab_idx,
								const ActivatedAbilityDef& ab, bool sorcery_window,
								bool land_has_tap_mana, std::optional<BattlefieldSnapshot>& snap,
								bool exclude_tap = false, bool exclude_sac = false) noexcept
	{
		if (!is_pure_mana_ability(ab) ||
			!effective_ability_cost(state, catalog, player, ab, {}, def).empty())
		{
			return false;
		}
		if (ab.once_per_turn && (perm.activated_mask_this_turn & (std::uint32_t{1} << ab_idx)) != 0)
		{
			return false;
		}
		if (ab.charge_cost > 0 && perm.charge_counters < ab.charge_cost)
		{
			return false;
		}
		if (ab.sorcery_speed && !sorcery_window)
		{
			return false;
		}
		if ((exclude_tap && ab.tap) || (exclude_sac && ab.sacrifice_self))
		{
			return false;
		}
		if (ab.tap)
		{
			if (perm.tapped || land_has_tap_mana)
			{
				return false;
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
					return false;
				}
			}
		}
		return true;
	}

	struct SolverManaOption
	{
		int permanent_id = 0;
		int amount = 0;
		int charge_cost = 0;
		std::vector<ManaColorList> colored_slots{};
		bool is_sac = false;
		bool is_creature = false;
	};

	struct SolverProducerOptions
	{
		std::vector<SolverManaOption> exclusive_options{};
	};

	bool match_mana_options_dfs(const std::vector<SolverProducerOptions>& producers,
								std::size_t prod_idx, std::int64_t current_total,
								std::int64_t cost_total, int creature_sacs_used,
								int max_creature_sacs,
								const std::array<int, mana_color_count>& deficits,
								bool has_deficits, std::vector<MultiColorLandOption>& slots,
								int& nodes_remaining)
	{
		if (nodes_remaining <= 0)
		{
			return false;
		}
		if (current_total >= cost_total && !has_deficits)
		{
			return true;
		}
		if (prod_idx >= producers.size())
		{
			--nodes_remaining;
			if (current_total < cost_total)
			{
				return false;
			}
			if (!has_deficits)
			{
				return true;
			}
			std::array<int, mana_color_count> deficits_copy = deficits;
			std::vector<PlannedLandTap> chosen;
			int match_nodes = 128;
			for (MultiColorLandOption& slot : slots)
			{
				slot.used = false;
			}
			const std::array<int, mana_color_count> no_demand{};
			return assign_colored_deficits_with_fallback(slots, deficits_copy, no_demand, {},
														 chosen, match_nodes);
		}

		const SolverProducerOptions& prod = producers[prod_idx];
		if (prod.exclusive_options.empty())
		{
			return match_mana_options_dfs(producers, prod_idx + 1, current_total, cost_total,
										  creature_sacs_used, max_creature_sacs, deficits,
										  has_deficits, slots, nodes_remaining);
		}

		bool any_allowed = false;
		for (const SolverManaOption& opt : prod.exclusive_options)
		{
			const int next_sacs = creature_sacs_used + ((opt.is_sac && opt.is_creature) ? 1 : 0);
			if (next_sacs > max_creature_sacs)
			{
				continue;
			}
			any_allowed = true;
			const std::size_t prev_slot_count = slots.size();
			for (const ManaColorList& mc_list : opt.colored_slots)
			{
				slots.push_back(MultiColorLandOption{
					opt.permanent_id, std::vector<ManaColor>(mc_list.begin(), mc_list.end()),
					false});
			}
			const bool ok = match_mana_options_dfs(
				producers, prod_idx + 1, current_total + static_cast<std::int64_t>(opt.amount),
				cost_total, next_sacs, max_creature_sacs, deficits, has_deficits, slots,
				nodes_remaining);
			slots.resize(prev_slot_count);
			if (ok)
			{
				return true;
			}
		}
		if (!any_allowed)
		{
			return match_mana_options_dfs(producers, prod_idx + 1, current_total, cost_total,
										  creature_sacs_used, max_creature_sacs, deficits,
										  has_deficits, slots, nodes_remaining);
		}
		return false;
	}
} // namespace

namespace internal
{
	bool can_afford_with_open_mana(const MatchState& state, const CardCatalog& catalog, int player,
								   const ManaCost& cost, int exclude_perm_id, bool exclude_tap,
								   bool exclude_sac, int max_creature_sacs)
	{
		const PlayerState& current = state.players[static_cast<std::size_t>(player)];
		const ManaPool& pool = current.mana_pool;

		std::array<int, mana_color_count> deficits{};
		bool has_deficits = false;
		std::int64_t cost_total = static_cast<std::int64_t>(std::max(0, cost.generic));
		std::int64_t pool_total = static_cast<std::int64_t>(std::max(0, pool.colorless));
		for (std::size_t c = 0; c < mana_color_count; ++c)
		{
			const int req = std::max(0, cost.colored[c]);
			const int avail = std::max(0, pool.colored[c]);
			cost_total += static_cast<std::int64_t>(req);
			pool_total += static_cast<std::int64_t>(avail);
			if (avail < req)
			{
				deficits[c] = req - avail;
				has_deficits = true;
			}
		}

		const bool sorcery_window = is_sorcery_mana_window(state, player);
		std::int64_t base_total = pool_total;
		std::vector<MultiColorLandOption> base_slots;
		std::vector<SolverProducerOptions> producers;
		std::optional<BattlefieldSnapshot> snap;

		auto merge_unit_option = [](std::vector<SolverManaOption>& bucket, int perm_id,
									int charge_cost, bool opt_is_sac, bool is_creature,
									const ManaColorList& ab_colors)
		{
			for (SolverManaOption& existing : bucket)
			{
				if (existing.amount == 1 && existing.charge_cost == charge_cost &&
					existing.is_sac == opt_is_sac)
				{
					if (!ab_colors.empty())
					{
						if (existing.colored_slots.empty())
						{
							existing.colored_slots.push_back(ab_colors);
						}
						else
						{
							for (const ManaColor mc : ab_colors)
							{
								if (!existing.colored_slots.front().contains(mc))
								{
									existing.colored_slots.front().push_back(mc);
								}
							}
						}
					}
					return;
				}
			}
			SolverManaOption opt;
			opt.permanent_id = perm_id;
			opt.amount = 1;
			opt.charge_cost = charge_cost;
			opt.is_sac = opt_is_sac;
			opt.is_creature = is_creature;
			if (!ab_colors.empty())
			{
				opt.colored_slots.push_back(ab_colors);
			}
			bucket.push_back(std::move(opt));
		};

		auto append_charge_bucket = [](SolverManaOption& dst,
									   const std::vector<OpenAbilityOption>& charge_only_opts,
									   int rem_charges)
		{
			if (rem_charges <= 0 || charge_only_opts.empty())
			{
				return;
			}
			const ExclusiveManaBucket cb = solve_charge_only_bucket(charge_only_opts, rem_charges);
			if (!cb.has || cb.amount <= 0)
			{
				return;
			}
			dst.amount = saturating_add_nonneg(dst.amount, cb.amount);
			if (!cb.colors.empty())
			{
				const int colored_acts = cb.amount - cb.colorless;
				for (int k = 0; k < colored_acts; ++k)
				{
					dst.colored_slots.push_back(cb.colors);
				}
			}
		};

		for (const Permanent& perm : state.battlefield)
		{
			if (perm.controller != player)
			{
				continue;
			}
			std::optional<CardDef> def_buf;
			const CardDef* def = resolve_permanent_def(perm, catalog, def_buf);
			if (def == nullptr)
			{
				continue;
			}
			const bool is_land = (def->type == CardType::land);
			const bool is_creature = (def->type == CardType::creature);
			const bool track_sac =
				is_creature && max_creature_sacs < std::numeric_limits<int>::max();
			const int initial_charges = perm.charge_counters > 0 ? perm.charge_counters : 0;
			bool land_has_tap_mana = false;

			std::vector<SolverManaOption> tap_only_opts;
			std::vector<SolverManaOption> sac_only_opts;
			std::vector<SolverManaOption> tap_sac_opts;
			std::vector<OpenAbilityOption> charge_only_opts;

			if (is_land && !perm.tapped && !(exclude_perm_id == perm.instance_id && exclude_tap))
			{
				const ManaColorList colors = card_mana_colors(*def);
				if (!colors.empty())
				{
					land_has_tap_mana = true;
					SolverManaOption opt;
					opt.permanent_id = perm.instance_id;
					opt.amount = 1;
					opt.colored_slots.push_back(colors);
					tap_only_opts.push_back(std::move(opt));
				}
			}

			for (std::size_t ab_idx = 0; ab_idx < def->activated_abilities.size() && ab_idx < 32;
				 ++ab_idx)
			{
				const ActivatedAbilityDef& ab = def->activated_abilities[ab_idx];
				const bool ex_tap = (exclude_perm_id == perm.instance_id) && exclude_tap;
				const bool ex_sac = (exclude_perm_id == perm.instance_id) && exclude_sac;
				if (!is_mana_ability_usable(state, catalog, player, perm, def, ab_idx, ab,
											sorcery_window, land_has_tap_mana, snap, ex_tap,
											ex_sac))
				{
					continue;
				}
				const ManaAbilityYield yield = collect_ability_mana_yield(ab, true);
				if (yield.amount <= 0)
				{
					continue;
				}
				const int c_cost = ab.charge_cost > 0 ? ab.charge_cost : 0;
				const bool opt_is_sac = track_sac && ab.sacrifice_self;

				auto add_to_bucket = [&](std::vector<SolverManaOption>& bucket)
				{
					if (yield.amount == 1)
					{
						merge_unit_option(bucket, perm.instance_id, c_cost, opt_is_sac, is_creature,
										  yield.colors);
					}
					else
					{
						SolverManaOption opt;
						opt.permanent_id = perm.instance_id;
						opt.amount = yield.amount;
						opt.charge_cost = c_cost;
						opt.colored_slots = yield.colored_slots;
						opt.is_sac = opt_is_sac;
						opt.is_creature = is_creature;
						bucket.push_back(std::move(opt));
					}
				};

				if (ab.tap && ab.sacrifice_self)
				{
					add_to_bucket(tap_sac_opts);
				}
				else if (ab.tap)
				{
					add_to_bucket(tap_only_opts);
				}
				else if (ab.sacrifice_self)
				{
					add_to_bucket(sac_only_opts);
				}
				else if (c_cost > 0)
				{
					charge_only_opts.push_back(
						OpenAbilityOption{ab_idx, false, false, ab.once_per_turn, c_cost,
										  yield.amount, yield.colorless, yield.colors});
				}
				else
				{
					base_total += static_cast<std::int64_t>(yield.amount);
					for (const ManaColorList& mc_list : yield.colored_slots)
					{
						base_slots.push_back(MultiColorLandOption{
							perm.instance_id,
							std::vector<ManaColor>(mc_list.begin(), mc_list.end()), false});
					}
				}
			}

			if (tap_only_opts.empty() && sac_only_opts.empty() && tap_sac_opts.empty() &&
				charge_only_opts.empty())
			{
				continue;
			}

			SolverProducerOptions prod_opts;
			// Mode A: tap+sacrifice combined with remaining charge counters.
			for (const SolverManaOption& ts : tap_sac_opts)
			{
				if (ts.charge_cost > initial_charges)
				{
					continue;
				}
				SolverManaOption combined = ts;
				append_charge_bucket(combined, charge_only_opts, initial_charges - ts.charge_cost);
				prod_opts.exclusive_options.push_back(std::move(combined));
			}
			// Mode B: combinable tap-only and tapless-sacrifice with remaining charge counters.
			for (std::size_t ti = 0; ti <= tap_only_opts.size(); ++ti)
			{
				const bool has_t = ti < tap_only_opts.size();
				const int t_cost = has_t ? tap_only_opts[ti].charge_cost : 0;
				if (t_cost > initial_charges)
				{
					continue;
				}
				for (std::size_t si = 0; si <= sac_only_opts.size(); ++si)
				{
					const bool has_s = si < sac_only_opts.size();
					const int s_cost = has_s ? sac_only_opts[si].charge_cost : 0;
					if (s_cost > initial_charges - t_cost)
					{
						continue;
					}
					SolverManaOption combined;
					combined.permanent_id = perm.instance_id;
					combined.is_creature = is_creature;
					if (has_t)
					{
						combined.amount =
							saturating_add_nonneg(combined.amount, tap_only_opts[ti].amount);
						combined.colored_slots.insert(combined.colored_slots.end(),
													  tap_only_opts[ti].colored_slots.begin(),
													  tap_only_opts[ti].colored_slots.end());
					}
					if (has_s)
					{
						combined.amount =
							saturating_add_nonneg(combined.amount, sac_only_opts[si].amount);
						combined.is_sac = sac_only_opts[si].is_sac;
						combined.colored_slots.insert(combined.colored_slots.end(),
													  sac_only_opts[si].colored_slots.begin(),
													  sac_only_opts[si].colored_slots.end());
					}
					append_charge_bucket(combined, charge_only_opts,
										 initial_charges - t_cost - s_cost);
					if (combined.amount > 0)
					{
						prod_opts.exclusive_options.push_back(std::move(combined));
					}
				}
			}

			if (prod_opts.exclusive_options.size() == 1 &&
				!prod_opts.exclusive_options.front().is_sac)
			{
				const SolverManaOption& only = prod_opts.exclusive_options.front();
				base_total += static_cast<std::int64_t>(only.amount);
				for (const ManaColorList& mc_list : only.colored_slots)
				{
					base_slots.push_back(MultiColorLandOption{
						only.permanent_id, std::vector<ManaColor>(mc_list.begin(), mc_list.end()),
						false});
				}
			}
			else if (!prod_opts.exclusive_options.empty())
			{
				producers.push_back(std::move(prod_opts));
			}
		}

		int nodes_remaining = 128;
		return match_mana_options_dfs(producers, 0, base_total, cost_total, 0, max_creature_sacs,
									  deficits, has_deficits, base_slots, nodes_remaining);
	}
} // namespace internal

ManaSourceTotals compute_mana_source_totals(const MatchState& state, const CardCatalog& catalog,
											int player) noexcept
{
	ManaSourceTotals out;
	try
	{
		if (player < 0 || player > 1)
		{
			return out;
		}
		const OpenManaSummary open = compute_open_mana(state, catalog, player);
		out.open_sources = saturating_add_nonneg(open.land_mana, open.non_land_mana);
		out.non_land_open = open.non_land_mana;
		const bool sorcery_window = is_sorcery_mana_window(state, player);
		std::optional<BattlefieldSnapshot> snap;

		for (const Permanent& perm : state.battlefield)
		{
			if (perm.controller != player)
			{
				continue;
			}
			std::optional<CardDef> def_buf;
			const CardDef* def = resolve_permanent_def(perm, catalog, def_buf);
			if (def == nullptr)
			{
				continue;
			}

			const bool is_land = (def->type == CardType::land);
			bool land_has_tap_mana = false;
			if (is_land)
			{
				const ManaColorList colors = card_mana_colors(*def);
				if (!colors.empty())
				{
					land_has_tap_mana = true;
					++out.total_sources;
					const bool is_dual = (colors.size() >= 2u);
					if (is_dual)
					{
						out.has_any_dual = true;
					}
					for (const ManaColor mc : colors)
					{
						const std::size_t idx = color_index(mc);
						++out.total_colored[idx];
						if (!perm.tapped)
						{
							++out.open_colored[idx];
						}
						if (is_dual)
						{
							out.has_dual[idx] = true;
						}
					}
				}
			}

			bool has_excl = false;
			int excl_best_amount = 0;
			int excl_colorless_cap = 0;
			int excl_open_colorless_cap = 0;
			std::array<int, mana_color_count> excl_colored_cap{};
			std::array<int, mana_color_count> excl_open_colored_cap{};

			for (std::size_t ab_idx = 0; ab_idx < def->activated_abilities.size() && ab_idx < 32u;
				 ++ab_idx)
			{
				const ActivatedAbilityDef& ab = def->activated_abilities[ab_idx];
				if (!is_pure_mana_ability(ab) || !ab.mana_cost.empty())
				{
					continue;
				}
				if (ab.tap && land_has_tap_mana)
				{
					continue;
				}
				const ManaAbilityYield yield = collect_ability_mana_yield(ab, false);
				if (yield.amount <= 0)
				{
					continue;
				}

				if (ab.tap || ab.sacrifice_self)
				{
					has_excl = true;
					excl_best_amount = std::max(excl_best_amount, yield.amount);
					excl_colorless_cap = std::max(excl_colorless_cap, yield.colorless);
					for (std::size_t c = 0; c < mana_color_count; ++c)
					{
						excl_colored_cap[c] = std::max(excl_colored_cap[c], yield.colored[c]);
					}
					if (is_mana_ability_usable(state, catalog, player, perm, def, ab_idx, ab,
											   sorcery_window, land_has_tap_mana, snap))
					{
						excl_open_colorless_cap =
							std::max(excl_open_colorless_cap, yield.colorless);
						for (std::size_t c = 0; c < mana_color_count; ++c)
						{
							excl_open_colored_cap[c] =
								std::max(excl_open_colored_cap[c], yield.colored[c]);
						}
					}
				}
				else
				{
					out.total_sources = saturating_add_nonneg(out.total_sources, yield.amount);
					if (!is_land)
					{
						out.non_land_total =
							saturating_add_nonneg(out.non_land_total, yield.amount);
					}
					if (yield.colorless > 0)
					{
						out.total_colorless =
							saturating_add_nonneg(out.total_colorless, yield.colorless);
						if (!is_land)
						{
							out.colorless_has_non_land = true;
						}
					}
					for (std::size_t c = 0; c < mana_color_count; ++c)
					{
						if (yield.colored[c] <= 0)
						{
							continue;
						}
						out.total_colored[c] =
							saturating_add_nonneg(out.total_colored[c], yield.colored[c]);
						if (!is_land)
						{
							out.has_non_land[c] = true;
						}
					}
					for (const OpenManaProducer& p : open.producers)
					{
						if (p.permanent_id == perm.instance_id && p.is_ability &&
							p.ability_index == ab_idx)
						{
							out.open_colorless =
								saturating_add_nonneg(out.open_colorless, yield.colorless);
							for (std::size_t c = 0; c < mana_color_count; ++c)
							{
								out.open_colored[c] =
									saturating_add_nonneg(out.open_colored[c], yield.colored[c]);
							}
							break;
						}
					}
				}
			}

			if (has_excl)
			{
				out.total_sources = saturating_add_nonneg(out.total_sources, excl_best_amount);
				if (!is_land)
				{
					out.non_land_total =
						saturating_add_nonneg(out.non_land_total, excl_best_amount);
				}
				int cap_sum = excl_colorless_cap;
				for (std::size_t c = 0; c < mana_color_count; ++c)
				{
					cap_sum = saturating_add_nonneg(cap_sum, excl_colored_cap[c]);
				}
				const bool excl_is_dual = (cap_sum > excl_best_amount);
				if (excl_is_dual)
				{
					out.has_any_dual = true;
				}
				if (excl_colorless_cap > 0)
				{
					out.total_colorless =
						saturating_add_nonneg(out.total_colorless, excl_colorless_cap);
					if (excl_is_dual)
					{
						out.colorless_has_dual = true;
					}
					if (!is_land)
					{
						out.colorless_has_non_land = true;
					}
				}
				for (std::size_t c = 0; c < mana_color_count; ++c)
				{
					if (excl_colored_cap[c] <= 0)
					{
						continue;
					}
					out.total_colored[c] =
						saturating_add_nonneg(out.total_colored[c], excl_colored_cap[c]);
					if (excl_is_dual)
					{
						out.has_dual[c] = true;
					}
					if (!is_land)
					{
						out.has_non_land[c] = true;
					}
				}
				out.open_colorless =
					saturating_add_nonneg(out.open_colorless, excl_open_colorless_cap);
				for (std::size_t c = 0; c < mana_color_count; ++c)
				{
					out.open_colored[c] =
						saturating_add_nonneg(out.open_colored[c], excl_open_colored_cap[c]);
				}
			}
		}

		out.open_sources = std::min(out.open_sources, out.total_sources);
		out.non_land_open = std::min(out.non_land_open, out.non_land_total);
		out.open_colorless = std::min(out.open_colorless, out.total_colorless);
		for (std::size_t c = 0; c < mana_color_count; ++c)
		{
			out.open_colored[c] = std::min(out.open_colored[c], out.total_colored[c]);
		}
		return out;
	}
	catch (...)
	{
		return {};
	}
}

ManaShortfall compute_mana_shortfall(const MatchState& state, const CardCatalog& catalog,
									 int player, const ManaCost& cost) noexcept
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
					static_cast<std::int64_t>(pool.colored[c]) - static_cast<std::int64_t>(req);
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
			std::optional<CardDef> def_buf;
			const CardDef* def = resolve_permanent_def(perm, catalog, def_buf);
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
				perm.instance_id, std::vector<ManaColor>(colors.begin(), colors.end()), false});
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
					result.colored_short[c] =
						clamp_to_nonneg_int(static_cast<std::int64_t>(result.colored_short[c]) +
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
		result.total_short = clamp_to_nonneg_int(colored_short_total +
												 static_cast<std::int64_t>(result.generic_short));
		result.affordable = (result.total_short == 0);
		return result;
	}
	catch (...)
	{
		result.affordable = false;
		return result;
	}
}

namespace
{
	void update_min_generic_cost(std::optional<ManaCost>& best, const ManaCost& candidate) noexcept
	{
		if (!best.has_value() || candidate.generic < best->generic)
		{
			best = candidate;
		}
	}
} // namespace

ManaShortfall compute_cast_mana_shortfall(const MatchState& state, const CardCatalog& catalog,
										  int player, std::size_t zone_index,
										  bool is_flashback) noexcept
{
	ManaShortfall result;
	try
	{
		if (player < 0 || player > 1)
		{
			result.affordable = false;
			return result;
		}
		const PlayerState& current = state.players[static_cast<std::size_t>(player)];
		const auto& zone = is_flashback ? current.graveyard : current.hand;
		if (zone_index >= zone.size())
		{
			result.affordable = false;
			return result;
		}
		const CardDef* def = catalog.find(zone[zone_index]);
		if (def == nullptr || def->type == CardType::land)
		{
			result.affordable = false;
			return result;
		}
		if (is_flashback && !def->flashback_cost.has_value())
		{
			result.affordable = false;
			return result;
		}
		const ManaCost& base_cost = is_flashback ? *def->flashback_cost : def->cost;

		std::optional<ManaCost> best_cost;
		CandidateCastCostOptions opts;
		if (is_flashback)
		{
			opts.excluded_gy_index = zone_index;
		}
		for_each_candidate_cast_cost(
			state, catalog, player, *def, base_cost, opts,
			[&](const ManaCost& total, const Target&, const Target&, bool) noexcept
			{
				update_min_generic_cost(best_cost, total);
				return false;
			});

		if (!best_cost.has_value())
		{
			best_cost =
				effective_cast_cost_with_base(state, catalog, player, base_cost, {}, {}, 0, def);
		}
		return compute_mana_shortfall(state, catalog, player, *best_cost);
	}
	catch (...)
	{
		result.affordable = false;
		return result;
	}
}

std::optional<std::vector<int>> plan_auto_tap(const MatchState& state, const CardCatalog& catalog,
											  int player, const ManaCost& cost)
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

bool can_play_land(const MatchState& state, const CardCatalog& catalog, int player,
				   std::size_t hand_index, bool back_face) noexcept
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
	if (current.lands_played_this_turn >= max_lands_per_turn(state) ||
		hand_index >= current.hand.size())
	{
		return false;
	}
	const CardDef* def = catalog.find(current.hand[hand_index]);
	if (def == nullptr)
	{
		return false;
	}
	if (back_face)
	{
		return def->multi_face_kind == MultiFaceKind::modal_dfc && def->back_face.has_value() &&
			   def->back_face->type == CardType::land;
	}
	return def->type == CardType::land;
}

bool play_land(MatchState& state, int player, std::size_t hand_index, const CardDef& def)
{
	if (def.id.empty())
	{
		return false;
	}
	CardCatalog single_catalog;
	single_catalog.add(def);
	return play_land(state, single_catalog, player, hand_index, def, false);
}

bool play_land(MatchState& state, const CardCatalog& catalog, int player, std::size_t hand_index,
			   const CardDef& def, bool back_face)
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
	std::optional<CardDef> face_buf;
	const CardDef* land_def = &def;
	if (back_face)
	{
		if (def.multi_face_kind != MultiFaceKind::modal_dfc || !def.back_face.has_value() ||
			def.back_face->type != CardType::land)
		{
			return false;
		}
		face_buf.emplace(make_face_card_def(def, *def.back_face));
		land_def = &*face_buf;
	}
	else if (def.type != CardType::land)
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
	enter_opts.transformed = back_face;
	const Permanent* entered_land =
		enter_battlefield(state, catalog, player, *land_def, enter_opts, land_triggers);
	const int land_id = (entered_land != nullptr) ? entered_land->instance_id : 0;
	const std::string land_card_id = def.id;
	const bool entered_tapped = (entered_land != nullptr) && entered_land->tapped;

	current.hand.erase(current.hand.begin() + static_cast<std::ptrdiff_t>(hand_index));
	++current.lands_played_this_turn;
	state.consecutive_passes = 0;
	append_log(state, player_label(player) + " plays " + land_def->name);
	if (state.record_events)
	{
		MatchEvent ev;
		ev.kind = MatchEventKind::zone_changed;
		ev.turn_number = state.turn_number;
		ev.phase = state.phase;
		ev.player = player;
		ev.card_id = land_card_id;
		ev.perm_id = land_id;
		ev.from_zone = MatchZone::hand;
		ev.to_zone = MatchZone::battlefield;
		ev.zone_reason = ZoneChangeReason::play_land;
		emit_event(state, std::move(ev));
	}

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

	if (fired_trigger || state.rng_state != prev_rng || state.stack.size() != prev_stack_sz ||
		state.pending_triggers.size() != prev_pending_sz ||
		state.triggers_queued_this_turn != prev_triggers_queued || needs_scry_choice(state) ||
		needs_forced_discard(state) || needs_forced_sacrifice(state, catalog) ||
		needs_land_fetch(state) || match_over(state))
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
		push_undo_action(state.player_controls[static_cast<std::size_t>(player)], std::move(undo));
	}

	MatchCommand cmd;
	cmd.turn_number = pre_turn;
	cmd.phase = pre_phase;
	cmd.kind = CommandKind::play_land;
	cmd.player = player;
	cmd.zone_index = hand_index;
	cmd.flag = back_face;
	record_command(state, std::move(cmd));
	return true;
}

int max_affordable_x(const MatchState& state, const CardCatalog& catalog, int player,
					 std::size_t hand_index, const Target& target, bool is_flashback,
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
	const std::int64_t generic_at_zero = std::max<std::int64_t>(0, non_ward_at_zero) + ward_total;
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
		std::optional<CardDef> ldef_buf;
		const CardDef* ldef = resolve_permanent_def(perm, catalog, ldef_buf);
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
} // namespace manaclub::rules
