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
		};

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
					lands[i].instance_id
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

			for (const CandidateLandScore& cand : candidates)
			{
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

		ManaCost effective_cast_cost_with_base(
			const MatchState& state,
			const CardCatalog& catalog,
			int player,
			const ManaCost& base_cost,
			const Target& target,
			const Target& secondary_target,
			int chosen_x) noexcept
		{
			auto sat_add = [](int a, int b) noexcept -> int
			{
				if (b <= 0)
				{
					return a;
				}
				if (a >= std::numeric_limits<int>::max() - b)
				{
					return std::numeric_limits<int>::max();
				}
				return a + b;
			};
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
				total.generic = sat_add(total.generic, effective_ward_cost(state, *perm, catalog));
			};
			add_ward_for(target);
			if (secondary_target != target)
			{
				add_ward_for(secondary_target);
			}
			if (chosen_x > 0)
			{
				total.generic = sat_add(total.generic, chosen_x);
			}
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
			state, catalog, player, card.cost, target, secondary_target, 0);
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
				const int ward = effective_ward_cost(state, *perm, catalog);
				if (ward > 0)
				{
					total.generic = (total.generic >= std::numeric_limits<int>::max() - ward)
						? std::numeric_limits<int>::max()
						: total.generic + ward;
				}
			}
		}
		return total;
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
		const auto colors = card_mana_colors(*def);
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

		const ManaCost base_cost = effective_cast_cost_with_base(
			state,
			catalog,
			player,
			is_flashback ? *def->flashback_cost : def->cost,
			target,
			secondary_target,
			0);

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
}
