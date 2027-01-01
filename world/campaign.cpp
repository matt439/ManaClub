#include "world/campaign.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace manaclub::world
{
	namespace
	{
		bool contains_string(const std::vector<std::string>& list, std::string_view value) noexcept
		{
			return std::find(list.begin(), list.end(), value) != list.end();
		}

		const NpcDef* find_npc(const ClubDef& club, std::string_view npc_id) noexcept
		{
			for (const NpcDef& npc : club.npcs)
			{
				if (npc.id == npc_id)
				{
					return &npc;
				}
			}
			return nullptr;
		}

		float sanitize_volume(float value, float fallback) noexcept
		{
			if (std::isnan(value))
			{
				return fallback;
			}
			return std::clamp(value, 0.0f, 1.0f);
		}

		std::string default_deck_slot_name(std::size_t index)
		{
			return "Deck " + std::to_string(index + 1);
		}

		int duplicate_refund_amount(const PackData& pack, rules::CardRarity rarity) noexcept
		{
			switch (rarity)
			{
			case rules::CardRarity::common: return std::max(0, pack.duplicate_refund.common);
			case rules::CardRarity::uncommon: return std::max(0, pack.duplicate_refund.uncommon);
			case rules::CardRarity::rare: return std::max(0, pack.duplicate_refund.rare);
			}
			return 0;
		}

		std::uint64_t next_rand(std::uint64_t& state) noexcept
		{
			state += 0x9e3779b97f4a7c15ULL;
			std::uint64_t z = state;
			z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
			z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
			return z ^ (z >> 31);
		}

		int collection_entry_value(
			const std::map<std::string, int>& collection,
			std::string_view card_id) noexcept
		{
			for (const auto& [id, count] : collection)
			{
				if (id == card_id)
				{
					return std::max(0, count);
				}
			}
			return 0;
		}

		const DeckDef* resolve_starter_deck(const PackData& pack, std::string_view starter_deck_id) noexcept
		{
			if (!starter_deck_id.empty())
			{
				if (const DeckDef* found = find_deck(pack, starter_deck_id))
				{
					return found;
				}
			}
			if (!pack.starter_deck_ids.empty())
			{
				if (const DeckDef* found = find_deck(pack, pack.starter_deck_ids.front()))
				{
					return found;
				}
			}
			if (!pack.decks.empty())
			{
				return &pack.decks.front();
			}
			return nullptr;
		}

		void seed_collection_from_deck(
			std::map<std::string, int>& collection,
			const PackData& pack,
			const DeckDef& deck)
		{
			std::map<std::string, int> totals;
			for (const DeckEntry& entry : deck.entries)
			{
				if (entry.count <= 0)
				{
					continue;
				}
				const rules::CardDef* card = find_card(pack, entry.card_id);
				if (card == nullptr || card->is_token || is_unlimited_land(*card))
				{
					continue;
				}
				totals[entry.card_id] += entry.count;
			}
			const int max_copies = std::max(1, pack.max_copies_per_card);
			for (const auto& [card_id, count] : totals)
			{
				const int clamped = std::min(count, max_copies);
				int& existing = collection[card_id];
				existing = std::max(existing, clamped);
			}
		}

		std::vector<DeckEntry> sanitize_deck_entries(
			const std::vector<DeckEntry>& entries,
			const PackData& pack)
		{
			const int deck_cap = max_total_deck_cards(pack);
			int total_count = 0;
			std::vector<DeckEntry> result;
			for (const DeckEntry& entry : entries)
			{
				if (entry.count <= 0 || total_count >= deck_cap)
				{
					continue;
				}
				const rules::CardDef* card = find_card(pack, entry.card_id);
				if (card == nullptr || card->is_token)
				{
					continue;
				}
				const int remaining = deck_cap - total_count;
				const int bounded_count = std::min(entry.count, remaining);
				if (bounded_count <= 0)
				{
					continue;
				}
				bool merged = false;
				for (DeckEntry& existing : result)
				{
					if (existing.card_id == entry.card_id)
					{
						const int can_add = std::min(bounded_count, deck_cap - existing.count);
						existing.count += std::max(0, can_add);
						total_count += std::max(0, can_add);
						merged = true;
						break;
					}
				}
				if (!merged)
				{
					result.push_back(DeckEntry{ entry.card_id, bounded_count });
					total_count += bounded_count;
				}
			}
			return result;
		}

		std::vector<std::string> expand_entries(
			const std::vector<DeckEntry>& entries,
			std::size_t max_total)
		{
			std::vector<std::string> expanded;
			for (const DeckEntry& entry : entries)
			{
				if (entry.count <= 0 || expanded.size() >= max_total)
				{
					continue;
				}
				const std::size_t remaining = max_total - expanded.size();
				const std::size_t take = std::min(static_cast<std::size_t>(entry.count), remaining);
				expanded.insert(expanded.end(), take, entry.card_id);
			}
			return expanded;
		}

		constexpr int k_max_bulk_open_count = 100;

		bool build_booster_pools(
			const PackData& pack,
			const BoosterDef& booster,
			std::vector<std::vector<const rules::CardDef*>>& out_pools)
		{
			out_pools.clear();
			out_pools.reserve(booster.slots.size());
			for (const BoosterSlot& slot : booster.slots)
			{
				if (slot.count < 1)
				{
					return false;
				}
				std::vector<const rules::CardDef*> pool;
				for (const rules::CardDef& card : pack.cards)
				{
					if (card_matches_booster_slot(card, slot))
					{
						pool.push_back(&card);
					}
				}
				if (pool.empty())
				{
					return false;
				}
				out_pools.push_back(std::move(pool));
			}
			return true;
		}

		const rules::CardDef* pick_booster_card_with_pity(
			const CampaignSave& save,
			const std::vector<const rules::CardDef*>& pool,
			rules::CardRarity rarity,
			int max_copies,
			std::uint64_t& rng)
		{
			const bool pity_triggered =
				(rarity == rules::CardRarity::rare && save.pity_rare >= pity_rare_threshold) ||
				(rarity == rules::CardRarity::uncommon && save.pity_uncommon >= pity_uncommon_threshold);

			if (pity_triggered)
			{
				std::vector<const rules::CardDef*> unowned;
				std::vector<const rules::CardDef*> under_max;
				for (const rules::CardDef* card : pool)
				{
					const int owned = collection_entry_value(save.collection, card->id);
					if (owned == 0)
					{
						unowned.push_back(card);
					}
					if (owned < max_copies)
					{
						under_max.push_back(card);
					}
				}
				if (!unowned.empty())
				{
					return unowned[static_cast<std::size_t>(next_rand(rng) % unowned.size())];
				}
				if (!under_max.empty())
				{
					return under_max[static_cast<std::size_t>(next_rand(rng) % under_max.size())];
				}
			}

			// Duplicate-aware weighting: unowned (3x), under playset max (2x), full playset (1x).
			std::uint64_t total_weight = 0;
			for (const rules::CardDef* card : pool)
			{
				const int owned = collection_entry_value(save.collection, card->id);
				total_weight += (owned == 0) ? 3ULL : ((owned < max_copies) ? 2ULL : 1ULL);
			}
			if (total_weight == 0)
			{
				return pool[static_cast<std::size_t>(next_rand(rng) % pool.size())];
			}
			std::uint64_t pick = next_rand(rng) % total_weight;
			for (const rules::CardDef* card : pool)
			{
				const int owned = collection_entry_value(save.collection, card->id);
				const std::uint64_t weight = (owned == 0) ? 3ULL : ((owned < max_copies) ? 2ULL : 1ULL);
				if (pick < weight)
				{
					return card;
				}
				pick -= weight;
			}
			return pool.back();
		}

		void open_booster_into(
			CampaignSave& save,
			const PackData& pack,
			const BoosterDef& booster,
			const std::vector<std::vector<const rules::CardDef*>>& pools,
			std::uint64_t seed,
			BoosterOpenResult& result)
		{
			std::uint64_t rng = seed;
			const int max_copies = std::max(1, pack.max_copies_per_card);

			for (std::size_t s = 0; s < booster.slots.size(); ++s)
			{
				const BoosterSlot& slot = booster.slots[s];
				const std::vector<const rules::CardDef*>& pool = pools[s];
				for (int i = 0; i < slot.count; ++i)
				{
					const rules::CardDef* card = pick_booster_card_with_pity(
						save, pool, slot.rarity, max_copies, rng);
					BoosterPull pull;
					pull.card_id = card->id;
					pull.rarity = card->rarity;

					const int owned = collection_entry_value(save.collection, card->id);
					if (owned == 0)
					{
						pull.is_new = true;
						save.collection[card->id] = 1;
					}
					else if (owned < max_copies)
					{
						save.collection[card->id] = owned + 1;
					}
					else
					{
						pull.converted_to_currency = true;
						pull.refund_currency = duplicate_refund_amount(pack, card->rarity);
						save.currency += pull.refund_currency;
						result.total_refund += pull.refund_currency;
					}

					if (slot.rarity == rules::CardRarity::rare)
					{
						save.pity_rare = pull.is_new
							? 0
							: std::min(pity_rare_threshold, save.pity_rare + 1);
					}
					else if (slot.rarity == rules::CardRarity::uncommon)
					{
						save.pity_uncommon = pull.is_new
							? 0
							: std::min(pity_uncommon_threshold, save.pity_uncommon + 1);
					}

					result.pulls.push_back(std::move(pull));
				}
			}
		}
	}

	std::string_view to_string(DisplayFilter filter) noexcept
	{
		switch (filter)
		{
		case DisplayFilter::off: return "off";
		case DisplayFilter::lcd: return "lcd";
		case DisplayFilter::crt: return "crt";
		}
		return "off";
	}

	DisplayFilter parse_display_filter(std::string_view text)
	{
		if (text == "off") return DisplayFilter::off;
		if (text == "lcd") return DisplayFilter::lcd;
		if (text == "crt") return DisplayFilter::crt;
		throw std::invalid_argument("Unknown display filter '" + std::string(text) + "'.");
	}

	std::string_view to_string(AiSpeed speed) noexcept
	{
		switch (speed)
		{
		case AiSpeed::normal: return "normal";
		case AiSpeed::fast: return "fast";
		}
		return "normal";
	}

	AiSpeed parse_ai_speed(std::string_view text)
	{
		if (text == "normal") return AiSpeed::normal;
		if (text == "fast") return AiSpeed::fast;
		throw std::invalid_argument("Unknown ai speed '" + std::string(text) + "'.");
	}

	CampaignSave make_new_game_save(const PackData& pack, std::string_view starter_deck_id)
	{
		CampaignSave save;
		save.schema_version = current_save_schema_version;
		save.pack_id = pack.id;
		save.custom_decks.resize(max_custom_deck_slots);
		for (std::size_t i = 0; i < max_custom_deck_slots; ++i)
		{
			save.custom_decks[i].name = default_deck_slot_name(i);
		}
		save.active_deck_slot = 0;

		if (const DeckDef* deck = resolve_starter_deck(pack, starter_deck_id))
		{
			save.selected_deck_id = deck->id;
			seed_collection_from_deck(save.collection, pack, *deck);
			save.custom_decks[0].name = deck->name;
			save.custom_decks[0].entries = sanitize_deck_entries(deck->entries, pack);
		}
		ensure_active_bounties(save.active_bounties, save.bounty_rotation_seed);
		return save;
	}

	CampaignSave make_default_save(const PackData& pack)
	{
		if (!pack.starter_deck_ids.empty())
		{
			return make_new_game_save(pack, pack.starter_deck_ids.front());
		}
		if (!pack.decks.empty())
		{
			return make_new_game_save(pack, pack.decks.front().id);
		}
		return make_new_game_save(pack, {});
	}

	void sanitize_save(CampaignSave& save, const PackData& pack)
	{
		const bool needs_v1_migration =
			(save.schema_version == 1) || (save.collection.empty() && save.custom_decks.empty());

		save.schema_version = current_save_schema_version;
		save.pack_id = pack.id;
		if (save.currency < 0) save.currency = 0;
		if (save.wins < 0) save.wins = 0;
		if (save.losses < 0) save.losses = 0;
		if (save.draws < 0) save.draws = 0;
		save.sfx_volume = sanitize_volume(save.sfx_volume, 0.8f);
		save.music_volume = sanitize_volume(save.music_volume, 0.6f);
		if (save.tournaments_won < 0) save.tournaments_won = 0;
		save.best_tournament_round = std::clamp(save.best_tournament_round, 0, 4);
		if (save.current_win_streak < 0) save.current_win_streak = 0;
		if (save.best_win_streak < save.current_win_streak) save.best_win_streak = save.current_win_streak;
		if (save.total_damage_dealt < 0) save.total_damage_dealt = 0;
		if (save.total_spells_cast < 0) save.total_spells_cast = 0;
		if (save.total_creatures_summoned < 0) save.total_creatures_summoned = 0;
		if (save.limited_runs_completed < 0) save.limited_runs_completed = 0;
		if (save.limited_trophies < 0) save.limited_trophies = 0;
		if (save.best_limited_wins < 0) save.best_limited_wins = 0;
		if (save.bounties_completed < 0) save.bounties_completed = 0;
		if (save.skirmishes_played < 0) save.skirmishes_played = 0;
		if (save.modifier_cups_won < 0) save.modifier_cups_won = 0;
		if (save.bounty_streak < 0) save.bounty_streak = 0;
		save.pity_uncommon = std::clamp(save.pity_uncommon, 0, pity_uncommon_threshold);
		save.pity_rare = std::clamp(save.pity_rare, 0, pity_rare_threshold);

		const bool valid_selected =
			find_deck(pack, save.selected_deck_id) != nullptr &&
			(pack.starter_deck_ids.empty() ||
				contains_string(pack.starter_deck_ids, save.selected_deck_id));
		if (!valid_selected)
		{
			if (!pack.starter_deck_ids.empty())
			{
				save.selected_deck_id = pack.starter_deck_ids.front();
			}
			else if (!pack.decks.empty())
			{
				save.selected_deck_id = pack.decks.front().id;
			}
		}

		if (needs_v1_migration)
		{
			if (const DeckDef* starter = resolve_starter_deck(pack, save.selected_deck_id))
			{
				seed_collection_from_deck(save.collection, pack, *starter);
				if (save.custom_decks.empty())
				{
					save.custom_decks.resize(max_custom_deck_slots);
					save.custom_decks[0].name = starter->name;
					save.custom_decks[0].entries = sanitize_deck_entries(starter->entries, pack);
					for (std::size_t i = 1; i < max_custom_deck_slots; ++i)
					{
						save.custom_decks[i].name = default_deck_slot_name(i);
					}
					save.active_deck_slot = 0;
				}
			}
		}

		// Normalize custom deck slots to exact capacity and sanitize entries.
		if (save.custom_decks.size() < max_custom_deck_slots)
		{
			const std::size_t start = save.custom_decks.size();
			save.custom_decks.resize(max_custom_deck_slots);
			for (std::size_t i = start; i < max_custom_deck_slots; ++i)
			{
				save.custom_decks[i].name = default_deck_slot_name(i);
			}
		}
		else if (save.custom_decks.size() > max_custom_deck_slots)
		{
			save.custom_decks.resize(max_custom_deck_slots);
		}
		for (std::size_t i = 0; i < save.custom_decks.size(); ++i)
		{
			if (save.custom_decks[i].name.empty())
			{
				save.custom_decks[i].name = default_deck_slot_name(i);
			}
			save.custom_decks[i].entries = sanitize_deck_entries(save.custom_decks[i].entries, pack);
		}
		save.active_deck_slot = std::clamp(
			save.active_deck_slot,
			0,
			static_cast<int>(max_custom_deck_slots) - 1);

		// Sanitize collection: strip unknown cards, lands, and non-positive counts,
		// and clamp owned copies to max_copies_per_card.
		const int max_copies = std::max(1, pack.max_copies_per_card);
		std::map<std::string, int> valid_collection;
		for (const auto& [card_id, count] : save.collection)
		{
			if (count <= 0)
			{
				continue;
			}
			const rules::CardDef* card = find_card(pack, card_id);
			if (card == nullptr || card->is_token || is_unlimited_land(*card))
			{
				continue;
			}
			valid_collection[card_id] = std::min(count, max_copies);
		}
		save.collection = std::move(valid_collection);

		// Filter defeated NPCs and earned badges to entries present in this pack, deduplicating.
		std::vector<std::string> valid_npcs;
		for (const std::string& id : save.defeated_npc_ids)
		{
			if (contains_string(valid_npcs, id))
			{
				continue;
			}
			bool found = false;
			for (const ClubDef& club : pack.clubs)
			{
				if (const NpcDef* npc = find_npc(club, id))
				{
					found = true;
					if (npc->role == NpcRole::champion)
					{
						save.champion_defeated = true;
					}
					break;
				}
			}
			if (found)
			{
				valid_npcs.push_back(id);
			}
		}
		save.defeated_npc_ids = std::move(valid_npcs);

		std::vector<std::string> valid_badges;
		for (const std::string& id : save.earned_badge_club_ids)
		{
			if (!contains_string(valid_badges, id) && find_club(pack, id) != nullptr)
			{
				valid_badges.push_back(id);
			}
		}
		save.earned_badge_club_ids = std::move(valid_badges);

		// Filter pending bonus boosters to IDs known by this pack (duplicates allowed).
		std::vector<std::string> valid_boosters;
		for (const std::string& id : save.pending_bonus_boosters)
		{
			if (find_booster(pack, id) != nullptr)
			{
				valid_boosters.push_back(id);
			}
		}
		save.pending_bonus_boosters = std::move(valid_boosters);

		std::vector<std::string> valid_rematches;
		for (const std::string& id : save.rematch_defeated_npc_ids)
		{
			if (contains_string(valid_rematches, id))
			{
				continue;
			}
			for (const ClubDef& club : pack.clubs)
			{
				if (find_npc(club, id) != nullptr)
				{
					valid_rematches.push_back(id);
					break;
				}
			}
		}
		save.rematch_defeated_npc_ids = std::move(valid_rematches);

		std::vector<std::string> valid_puzzles;
		for (const std::string& id : save.solved_puzzle_ids)
		{
			if (!contains_string(valid_puzzles, id) && find_puzzle(pack, id) != nullptr)
			{
				valid_puzzles.push_back(id);
			}
		}
		save.solved_puzzle_ids = std::move(valid_puzzles);

		std::vector<std::string> valid_achievements;
		for (const std::string& id : save.unlocked_achievement_ids)
		{
			if (!contains_string(valid_achievements, id) && find_achievement(id) != nullptr)
			{
				valid_achievements.push_back(id);
			}
		}
		save.unlocked_achievement_ids = std::move(valid_achievements);

		ensure_active_bounties(save.active_bounties, save.bounty_rotation_seed);
	}

	bool is_deck_mono_color(
		const std::vector<std::string>& deck_cards,
		const PackData& pack) noexcept
	{
		std::array<bool, rules::mana_color_count> seen_colors{};
		for (const std::string& card_id : deck_cards)
		{
			const rules::CardDef* card = find_card(pack, card_id);
			if (card == nullptr || card->type == rules::CardType::land || card->is_token)
			{
				continue;
			}
			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				if (card->cost.colored[c] > 0)
				{
					seen_colors[c] = true;
				}
			}
			if (card->color.has_value())
			{
				seen_colors[rules::color_index(*card->color)] = true;
			}
		}

		int color_count = 0;
		for (const bool present : seen_colors)
		{
			if (present)
			{
				++color_count;
			}
		}
		return color_count == 1;
	}

	PostDuelProgressionResult apply_post_duel_progression(
		CampaignSave& save,
		const PackData& pack,
		const BountyMatchReport& report,
		bool won_last_duel)
	{
		PostDuelProgressionResult result;
		result.bounties = evaluate_bounties_after_duel(
			save.active_bounties,
			save.bounty_rotation_seed,
			save.bounty_reroll_available,
			report);

		int total_regular_badges = 0;
		for (const ClubDef& club : pack.clubs)
		{
			if (!club.is_champion)
			{
				++total_regular_badges;
			}
		}

		AchievementEvalContext ctx;
		ctx.wins = save.wins;
		ctx.losses = save.losses;
		ctx.draws = save.draws;
		ctx.badges_earned = earned_regular_badge_count(save, pack);
		ctx.total_badges = total_regular_badges;
		ctx.champion_defeated = save.champion_defeated;
		ctx.rematch_wins = static_cast<int>(save.rematch_defeated_npc_ids.size());
		ctx.current_win_streak = save.current_win_streak;
		ctx.best_win_streak = save.best_win_streak;
		ctx.collection_owned = collection_unique_owned(save, pack);
		ctx.collection_total = collection_total_unique(pack);
		ctx.tournaments_won = save.tournaments_won;
		ctx.modifier_cups_won = save.modifier_cups_won;
		ctx.limited_runs_completed = save.limited_runs_completed;
		ctx.limited_trophies = save.limited_trophies;
		ctx.puzzles_solved = static_cast<int>(save.solved_puzzle_ids.size());
		ctx.total_puzzles = static_cast<int>(pack.puzzles.size());
		ctx.bounties_completed = save.bounties_completed;
		ctx.skirmishes_played = save.skirmishes_played;
		ctx.total_damage_dealt = save.total_damage_dealt;
		ctx.total_spells_cast = save.total_spells_cast;
		ctx.total_creatures_summoned = save.total_creatures_summoned;
		ctx.has_duel_report = true;
		ctx.won_last_duel = won_last_duel;
		ctx.last_final_life = report.final_player_life;
		ctx.last_mono_color = report.mono_color_deck;
		ctx.last_spells_cast = report.spells_cast;
		ctx.last_cyclings = report.cyclings;
		ctx.last_flashbacks = report.flashbacks;
		ctx.last_saga_chapters = report.saga_chapters;
		ctx.last_modifier = report.modifier;

		result.achievements = evaluate_achievements(ctx, save.unlocked_achievement_ids);
		// Bounty rewards are pending claim via claim_bounty() / claim_completed_bounties()
		// so only achievement rewards are credited immediately here.
		result.total_bonus_currency = std::max(0, result.achievements.total_reward_currency);
		save.currency += result.total_bonus_currency;
		return result;
	}

	namespace
	{
		AchievementEvalContext build_achievement_context(
			const CampaignSave& save,
			const PackData* pack) noexcept
		{
			AchievementEvalContext ctx;
			ctx.wins = save.wins;
			ctx.losses = save.losses;
			ctx.draws = save.draws;
			if (pack != nullptr)
			{
				int total_regular_badges = 0;
				for (const ClubDef& club : pack->clubs)
				{
					if (!club.is_champion)
					{
						++total_regular_badges;
					}
				}
				ctx.badges_earned = earned_regular_badge_count(save, *pack);
				ctx.total_badges = total_regular_badges;
				ctx.collection_owned = collection_unique_owned(save, *pack);
				ctx.collection_total = collection_total_unique(*pack);
				ctx.total_puzzles = static_cast<int>(pack->puzzles.size());
			}
			ctx.champion_defeated = save.champion_defeated;
			ctx.rematch_wins = static_cast<int>(save.rematch_defeated_npc_ids.size());
			ctx.current_win_streak = save.current_win_streak;
			ctx.best_win_streak = save.best_win_streak;
			ctx.tournaments_won = save.tournaments_won;
			ctx.modifier_cups_won = save.modifier_cups_won;
			ctx.limited_runs_completed = save.limited_runs_completed;
			ctx.limited_trophies = save.limited_trophies;
			ctx.puzzles_solved = static_cast<int>(save.solved_puzzle_ids.size());
			ctx.bounties_completed = save.bounties_completed;
			ctx.skirmishes_played = save.skirmishes_played;
			ctx.total_damage_dealt = save.total_damage_dealt;
			ctx.total_spells_cast = save.total_spells_cast;
			ctx.total_creatures_summoned = save.total_creatures_summoned;
			return ctx;
		}
	}

	BountyClaimResult claim_bounty(
		CampaignSave& save,
		std::size_t slot_index,
		const PackData* pack)
	{
		const BountyClaimResult res = claim_bounty(
			save.active_bounties,
			slot_index,
			save.bounty_rotation_seed,
			save.bounty_streak);
		if (res.claimed)
		{
			save.currency += std::max(0, res.total_reward_currency);
			save.bounties_completed += res.claimed_count;
			const AchievementEvalContext ctx = build_achievement_context(save, pack);
			const AchievementUnlockSummary ach =
				evaluate_achievements(ctx, save.unlocked_achievement_ids);
			if (ach.total_reward_currency > 0)
			{
				save.currency += ach.total_reward_currency;
			}
		}
		return res;
	}

	BountyClaimResult claim_completed_bounties(
		CampaignSave& save,
		const PackData* pack)
	{
		const BountyClaimResult res = claim_completed_bounties(
			save.active_bounties,
			save.bounty_rotation_seed,
			save.bounty_streak);
		if (res.claimed)
		{
			save.currency += std::max(0, res.total_reward_currency);
			save.bounties_completed += res.claimed_count;
			const AchievementEvalContext ctx = build_achievement_context(save, pack);
			const AchievementUnlockSummary ach =
				evaluate_achievements(ctx, save.unlocked_achievement_ids);
			if (ach.total_reward_currency > 0)
			{
				save.currency += ach.total_reward_currency;
			}
		}
		return res;
	}

	bool is_unlimited_land(const rules::CardDef& card) noexcept
	{
		return card.type == rules::CardType::land && card.produces_colors.size() <= 1;
	}

	int owned_card_count(
		const CampaignSave& save,
		const PackData& pack,
		std::string_view card_id) noexcept
	{
		const rules::CardDef* card = find_card(pack, card_id);
		if (card == nullptr || card->is_token)
		{
			return 0;
		}
		if (is_unlimited_land(*card))
		{
			return 99;
		}
		return collection_entry_value(save.collection, card_id);
	}

	int collection_unique_owned(const CampaignSave& save, const PackData& pack) noexcept
	{
		int owned = 0;
		for (const rules::CardDef& card : pack.cards)
		{
			if (!card.is_token && !is_unlimited_land(card) &&
				collection_entry_value(save.collection, card.id) > 0)
			{
				++owned;
			}
		}
		return owned;
	}

	int collection_total_unique(const PackData& pack) noexcept
	{
		int total = 0;
		for (const rules::CardDef& card : pack.cards)
		{
			if (!card.is_token && !is_unlimited_land(card))
			{
				++total;
			}
		}
		return total;
	}

	int single_card_price(const PackData& pack, const rules::CardDef& card) noexcept
	{
		if (is_unlimited_land(card) || card.is_token || !card.purchasable_single)
		{
			return 0;
		}
		if (card.single_price >= 0)
		{
			return card.single_price;
		}
		switch (card.rarity)
		{
		case rules::CardRarity::common: return std::max(0, pack.singles_pricing.common);
		case rules::CardRarity::uncommon: return std::max(0, pack.singles_pricing.uncommon);
		case rules::CardRarity::rare: return std::max(0, pack.singles_pricing.rare);
		}
		return 0;
	}

	bool can_buy_single_card(
		const CampaignSave& save,
		const PackData& pack,
		std::string_view card_id) noexcept
	{
		const rules::CardDef* card = find_card(pack, card_id);
		if (card == nullptr || is_unlimited_land(*card) || card->is_token ||
			!card->purchasable_single)
		{
			return false;
		}
		const int price = single_card_price(pack, *card);
		if (price <= 0)
		{
			return false;
		}
		const int max_copies = std::max(1, pack.max_copies_per_card);
		return owned_card_count(save, pack, card_id) < max_copies &&
			save.currency >= price;
	}

	std::optional<int> buy_single_card(
		CampaignSave& save,
		const PackData& pack,
		std::string_view card_id)
	{
		if (!can_buy_single_card(save, pack, card_id))
		{
			return std::nullopt;
		}
		const rules::CardDef* card = find_card(pack, card_id);
		const int price = single_card_price(pack, *card);
		save.currency -= price;
		++save.collection[card->id];
		return price;
	}

	DeckValidationResult validate_custom_deck(
		const CustomDeck& deck,
		const CampaignSave& save,
		const PackData& pack)
	{
		DeckValidationResult result;
		std::map<std::string, int> counts;
		int total_cards = 0;

		for (const DeckEntry& entry : deck.entries)
		{
			if (entry.count < 1)
			{
				result.total_cards = total_cards;
				result.error = "Card '" + entry.card_id + "' count must be at least 1.";
				return result;
			}
			const rules::CardDef* card = find_card(pack, entry.card_id);
			if (card == nullptr)
			{
				result.total_cards = total_cards;
				result.error = "Unknown card '" + entry.card_id + "'.";
				return result;
			}
			if (card->is_token)
			{
				result.total_cards = total_cards;
				result.error = "Token card '" + card->name + "' cannot be added to a deck.";
				return result;
			}
			counts[entry.card_id] += entry.count;
			total_cards += entry.count;
		}

		result.total_cards = total_cards;
		const int max_copies = std::max(1, pack.max_copies_per_card);
		for (const auto& [card_id, count] : counts)
		{
			const rules::CardDef* card = find_card(pack, card_id);
			if (card == nullptr || card->is_token || is_unlimited_land(*card))
			{
				continue;
			}
			if (count > max_copies)
			{
				result.error = "Deck has " + std::to_string(count) + " copies of '" +
					card->name + "' (max " + std::to_string(max_copies) + ").";
				return result;
			}
			const int owned = owned_card_count(save, pack, card_id);
			if (count > owned)
			{
				result.error = "Deck needs " + std::to_string(count) + " copies of '" +
					card->name + "' (own " + std::to_string(owned) + ").";
				return result;
			}
		}

		if (total_cards < pack.min_deck_size)
		{
			result.error = "Deck has " + std::to_string(total_cards) + " cards (minimum " +
				std::to_string(pack.min_deck_size) + ").";
			return result;
		}

		result.valid = true;
		return result;
	}

	DeckStats compute_deck_stats(
		const CustomDeck& deck,
		const PackData& pack) noexcept
	{
		DeckStats stats;
		for (const DeckEntry& entry : deck.entries)
		{
			if (entry.count <= 0)
			{
				continue;
			}
			const rules::CardDef* card = find_card(pack, entry.card_id);
			if (card == nullptr)
			{
				continue;
			}
			stats.total_cards += entry.count;
			if (card->type == rules::CardType::land)
			{
				stats.lands += entry.count;
				continue;
			}
			if (card->type == rules::CardType::creature)
			{
				stats.creatures += entry.count;
			}
			else if (card->type == rules::CardType::instant || card->type == rules::CardType::sorcery)
			{
				stats.spells += entry.count;
			}
			else
			{
				stats.supports += entry.count;
			}
			const int mv = std::clamp(card->cost.total(), 0, 6);
			stats.mana_curve[static_cast<std::size_t>(mv)] += entry.count;
			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				stats.color_pips[c] += card->cost.colored[c] * entry.count;
			}
		}
		return stats;
	}

	int auto_fill_lands(
		CustomDeck& deck,
		const CampaignSave& save,
		const PackData& pack)
	{
		// Remove existing lands first so re-running AUTO-LANDS stays balanced and idempotent.
		std::vector<DeckEntry> non_lands;
		for (const DeckEntry& entry : deck.entries)
		{
			if (entry.count <= 0)
			{
				continue;
			}
			const rules::CardDef* card = find_card(pack, entry.card_id);
			if (card != nullptr && card->type != rules::CardType::land)
			{
				non_lands.push_back(entry);
			}
		}

		deck.entries = std::move(non_lands);
		const DeckStats stats = compute_deck_stats(deck, pack);
		const int min_target = std::max(14, static_cast<int>(std::lround(static_cast<double>(pack.min_deck_size) * 0.40)));
		const int needed_for_min = std::max(0, pack.min_deck_size - stats.total_cards);
		const int land_budget = std::max(min_target, needed_for_min);
		if (land_budget <= 0)
		{
			return 0;
		}

		// Collect available basic lands (1 per color) and owned dual lands.
		std::array<const rules::CardDef*, rules::mana_color_count> basic_by_color{};
		std::vector<const rules::CardDef*> owned_duals;
		for (const rules::CardDef& card : pack.cards)
		{
			if (card.type != rules::CardType::land || card.is_token)
			{
				continue;
			}
			if (is_unlimited_land(card))
			{
				const auto colors = rules::card_mana_colors(card);
				if (!colors.empty())
				{
					const std::size_t idx = rules::color_index(colors.front());
					if (basic_by_color[idx] == nullptr)
					{
						basic_by_color[idx] = &card;
					}
				}
			}
			else if (owned_card_count(save, pack, card.id) > 0)
			{
				owned_duals.push_back(&card);
			}
		}

		int total_pips = 0;
		for (const int p : stats.color_pips)
		{
			total_pips += p;
		}

		int placed = 0;
		std::map<std::string, int> land_counts;
		std::array<int, rules::mana_color_count> color_supplied{};

		// First include matching owned dual lands when playing 2+ colors.
		int active_colors = 0;
		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			if (stats.color_pips[c] > 0 && basic_by_color[c] != nullptr)
			{
				++active_colors;
			}
		}
		if (active_colors >= 2)
		{
			for (const rules::CardDef* dual : owned_duals)
			{
				if (placed >= land_budget)
				{
					break;
				}
				const auto cols = rules::card_mana_colors(*dual);
				bool all_match = !cols.empty();
				for (const rules::ManaColor mc : cols)
				{
					if (stats.color_pips[rules::color_index(mc)] <= 0)
					{
						all_match = false;
						break;
					}
				}
				if (!all_match)
				{
					continue;
				}
				const int take = std::min(
					owned_card_count(save, pack, dual->id),
					std::min(pack.max_copies_per_card, land_budget - placed));
				if (take > 0)
				{
					land_counts[dual->id] += take;
					placed += take;
					for (const rules::ManaColor mc : cols)
					{
						color_supplied[rules::color_index(mc)] += take;
					}
				}
			}
		}

		// Fill remainder proportionally with basic lands matching color pips (or all available basics if colorless).
		while (placed < land_budget)
		{
			int best_color = -1;
			double best_deficit = -1e9;
			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				if (basic_by_color[c] == nullptr)
				{
					continue;
				}
				if (total_pips > 0 && stats.color_pips[c] <= 0)
				{
					continue;
				}
				const double share = (total_pips > 0)
					? static_cast<double>(stats.color_pips[c]) / static_cast<double>(total_pips)
					: 1.0;
				const double target = share * static_cast<double>(land_budget);
				const double deficit = target - static_cast<double>(color_supplied[c]);
				if (deficit > best_deficit)
				{
					best_deficit = deficit;
					best_color = static_cast<int>(c);
				}
			}
			if (best_color < 0)
			{
				break;
			}
			const auto bc = static_cast<std::size_t>(best_color);
			++land_counts[basic_by_color[bc]->id];
			++color_supplied[bc];
			++placed;
		}

		for (const auto& [cid, count] : land_counts)
		{
			if (count > 0)
			{
				deck.entries.push_back(DeckEntry{ cid, count });
			}
		}
		return placed;
	}

	std::vector<std::string> resolve_active_player_deck(
		const CampaignSave& save,
		const PackData& pack,
		std::string* out_name)
	{
		if (save.active_deck_slot >= 0 &&
			static_cast<std::size_t>(save.active_deck_slot) < save.custom_decks.size())
		{
			const CustomDeck& custom = save.custom_decks[static_cast<std::size_t>(save.active_deck_slot)];
			const DeckValidationResult check = validate_custom_deck(custom, save, pack);
			if (check.valid)
			{
				if (out_name != nullptr)
				{
					*out_name = custom.name;
				}
				return expand_entries(
					custom.entries,
					static_cast<std::size_t>(max_total_deck_cards(pack)));
			}
		}

		if (const DeckDef* fallback = resolve_starter_deck(pack, save.selected_deck_id))
		{
			if (out_name != nullptr)
			{
				*out_name = fallback->name;
			}
			return expand_deck(*fallback);
		}

		if (out_name != nullptr)
		{
			out_name->clear();
		}
		return {};
	}

	bool is_npc_defeated(const CampaignSave& save, std::string_view npc_id) noexcept
	{
		return contains_string(save.defeated_npc_ids, npc_id);
	}

	bool has_club_badge(const CampaignSave& save, std::string_view club_id) noexcept
	{
		return contains_string(save.earned_badge_club_ids, club_id);
	}

	bool is_puzzle_solved(const CampaignSave& save, std::string_view puzzle_id) noexcept
	{
		return contains_string(save.solved_puzzle_ids, puzzle_id);
	}

	int mark_puzzle_solved(
		CampaignSave& save,
		const PackData& pack,
		std::string_view puzzle_id)
	{
		const PuzzleDef* puzzle = find_puzzle(pack, puzzle_id);
		if (puzzle == nullptr || is_puzzle_solved(save, puzzle_id))
		{
			return 0;
		}
		save.solved_puzzle_ids.emplace_back(puzzle_id);
		const int reward = std::max(0, puzzle->reward_currency);
		save.currency += reward;
		return reward;
	}

	int earned_regular_badge_count(const CampaignSave& save, const PackData& pack) noexcept
	{
		int count = 0;
		for (const ClubDef& club : pack.clubs)
		{
			if (!club.is_champion && has_club_badge(save, club.id))
			{
				++count;
			}
		}
		return count;
	}

	bool is_club_unlocked(
		const CampaignSave& save,
		const PackData& pack,
		std::string_view club_id) noexcept
	{
		const ClubDef* club = find_club(pack, club_id);
		if (club == nullptr)
		{
			return false;
		}
		return earned_regular_badge_count(save, pack) >= club->required_badges;
	}

	bool is_npc_unlocked(
		const CampaignSave& save,
		const PackData& pack,
		std::string_view club_id,
		std::string_view npc_id) noexcept
	{
		const ClubDef* club = find_club(pack, club_id);
		if (club == nullptr || !is_club_unlocked(save, pack, club_id))
		{
			return false;
		}
		const NpcDef* npc = find_npc(*club, npc_id);
		if (npc == nullptr)
		{
			return false;
		}

		switch (npc->role)
		{
		case NpcRole::member:
			return true;
		case NpcRole::leader:
			for (const NpcDef& other : club->npcs)
			{
				if (other.role == NpcRole::member && !is_npc_defeated(save, other.id))
				{
					return false;
				}
			}
			return true;
		case NpcRole::champion:
			for (const NpcDef& other : club->npcs)
			{
				if (other.role != NpcRole::champion && !is_npc_defeated(save, other.id))
				{
					return false;
				}
			}
			return true;
		}
		return false;
	}

	bool is_champion_unlocked(const CampaignSave& save, const PackData& pack) noexcept
	{
		for (const ClubDef& club : pack.clubs)
		{
			if (club.is_champion)
			{
				return is_club_unlocked(save, pack, club.id);
			}
		}
		return false;
	}

	bool is_booster_unlocked(
		const CampaignSave& save,
		const PackData& pack,
		const BoosterDef& booster) noexcept
	{
		return earned_regular_badge_count(save, pack) >= booster.required_badges;
	}

	int booster_bulk_price(const BoosterDef& booster, int count) noexcept
	{
		if (count <= 0 || booster.price <= 0)
		{
			return 0;
		}
		std::int64_t total = static_cast<std::int64_t>(booster.price) * static_cast<std::int64_t>(count);
		if (count >= bulk_booster_discount_count)
		{
			total = (total * static_cast<std::int64_t>(100 - bulk_booster_discount_percent) + 50) / 100;
		}
		const std::int64_t max_int = static_cast<std::int64_t>(std::numeric_limits<int>::max());
		return static_cast<int>(std::clamp<std::int64_t>(total, 0, max_int));
	}

	std::optional<BoosterOpenResult> open_booster(
		CampaignSave& save,
		const PackData& pack,
		std::string_view booster_id,
		std::uint64_t seed,
		bool spend_currency)
	{
		const BoosterDef* booster = find_booster(pack, booster_id);
		if (booster == nullptr || booster->slots.empty())
		{
			return std::nullopt;
		}
		if (spend_currency)
		{
			if (!is_booster_unlocked(save, pack, *booster) || save.currency < booster->price)
			{
				return std::nullopt;
			}
		}

		// Precompute pools for all slots before mutating save.
		std::vector<std::vector<const rules::CardDef*>> pools;
		if (!build_booster_pools(pack, *booster, pools))
		{
			return std::nullopt;
		}

		if (spend_currency)
		{
			save.currency -= booster->price;
		}

		BoosterOpenResult result;
		result.booster_id = booster->id;
		result.booster_name = booster->name;
		open_booster_into(save, pack, *booster, pools, seed, result);
		return result;
	}

	std::optional<BoosterOpenResult> open_boosters_bulk(
		CampaignSave& save,
		const PackData& pack,
		std::string_view booster_id,
		int count,
		std::uint64_t seed,
		bool spend_currency)
	{
		if (count < 1 || count > k_max_bulk_open_count)
		{
			return std::nullopt;
		}
		const BoosterDef* booster = find_booster(pack, booster_id);
		if (booster == nullptr || booster->slots.empty())
		{
			return std::nullopt;
		}

		const int total_cost = spend_currency ? booster_bulk_price(*booster, count) : 0;
		if (spend_currency)
		{
			if (!is_booster_unlocked(save, pack, *booster) || save.currency < total_cost)
			{
				return std::nullopt;
			}
		}

		std::vector<std::vector<const rules::CardDef*>> pools;
		if (!build_booster_pools(pack, *booster, pools))
		{
			return std::nullopt;
		}

		if (spend_currency)
		{
			save.currency -= total_cost;
		}

		BoosterOpenResult combined;
		combined.booster_id = booster->id;
		combined.booster_name = (count == 1)
			? booster->name
			: (booster->name + " x" + std::to_string(count));

		std::uint64_t seed_state = seed;
		for (int i = 0; i < count; ++i)
		{
			const std::uint64_t pack_seed = (i == 0 && count == 1) ? seed : next_rand(seed_state);
			open_booster_into(save, pack, *booster, pools, pack_seed, combined);
		}
		return combined;
	}

	DuelRewardSummary apply_duel_result(
		CampaignSave& save,
		const PackData& pack,
		std::string_view club_id,
		std::string_view npc_id,
		int outcome)
	{
		return apply_duel_result(save, pack, club_id, npc_id, outcome, false, DuelTelemetry{});
	}

	DuelRewardSummary apply_duel_result(
		CampaignSave& save,
		const PackData& pack,
		std::string_view club_id,
		std::string_view npc_id,
		int outcome,
		bool rematch_mode,
		const DuelTelemetry& telemetry)
	{
		DuelRewardSummary summary;
		save.total_damage_dealt += std::max(0, telemetry.damage_dealt);
		save.total_spells_cast += std::max(0, telemetry.spells_cast);
		save.total_creatures_summoned += std::max(0, telemetry.creatures_summoned);

		if (outcome < 0)
		{
			++save.losses;
			save.current_win_streak = 0;
			return summary;
		}
		if (outcome == 0)
		{
			++save.draws;
			return summary;
		}

		++save.wins;
		++save.current_win_streak;
		save.best_win_streak = std::max(save.best_win_streak, save.current_win_streak);

		const ClubDef* club = find_club(pack, club_id);
		if (club == nullptr)
		{
			return summary;
		}
		const NpcDef* npc = find_npc(*club, npc_id);
		if (npc == nullptr)
		{
			return summary;
		}

		const int base_reward = std::max(0, npc->reward_currency);
		summary.currency_earned = rematch_mode ? ((base_reward * 5) / 4) : base_reward;
		save.currency += summary.currency_earned;

		if (rematch_mode && !contains_string(save.rematch_defeated_npc_ids, npc_id))
		{
			save.rematch_defeated_npc_ids.emplace_back(npc_id);
		}

		if (!is_npc_defeated(save, npc_id))
		{
			save.defeated_npc_ids.emplace_back(npc_id);
			summary.first_npc_win = true;
			if (!npc->reward_booster_id.empty())
			{
				save.pending_bonus_boosters.push_back(npc->reward_booster_id);
				summary.bonus_booster_id = npc->reward_booster_id;
			}
		}

		if (npc->role == NpcRole::champion)
		{
			if (!save.champion_defeated)
			{
				save.champion_defeated = true;
				summary.champion_defeated_now = true;
			}
			if (!has_club_badge(save, club->id))
			{
				save.earned_badge_club_ids.push_back(club->id);
				summary.new_badge_name = club->badge_name;
			}
		}

		if (!club->npcs.empty() && !has_club_badge(save, club->id))
		{
			bool has_leader = false;
			for (const NpcDef& member : club->npcs)
			{
				if (member.role == NpcRole::leader)
				{
					has_leader = true;
					break;
				}
			}

			bool grant_badge = true;
			for (const NpcDef& member : club->npcs)
			{
				if (has_leader && member.role != NpcRole::leader)
				{
					continue;
				}
				if (!is_npc_defeated(save, member.id))
				{
					grant_badge = false;
					break;
				}
			}
			if (grant_badge)
			{
				save.earned_badge_club_ids.push_back(club->id);
				summary.new_badge_name = club->badge_name;
			}
		}

		return summary;
	}

	LimitedRoundSummary apply_limited_round_result(
		CampaignSave& save,
		const PackData& pack,
		LimitedRunState& run,
		int outcome,
		const DuelTelemetry& telemetry)
	{
		LimitedRoundSummary summary;
		if (run.finished || run.stage != LimitedStage::gauntlet ||
			run.current_round < 0 ||
			static_cast<std::size_t>(run.current_round) >= run.rounds.size())
		{
			return summary;
		}

		save.total_damage_dealt += std::max(0, telemetry.damage_dealt);
		save.total_spells_cast += std::max(0, telemetry.spells_cast);
		save.total_creatures_summoned += std::max(0, telemetry.creatures_summoned);

		if (outcome == 0)
		{
			++save.draws;
			return summary;
		}

		if (outcome < 0)
		{
			++save.losses;
			save.current_win_streak = 0;
		}
		else
		{
			++save.wins;
			++save.current_win_streak;
			save.best_win_streak = std::max(save.best_win_streak, save.current_win_streak);

			const LimitedMatchup& matchup =
				run.rounds[static_cast<std::size_t>(run.current_round)];
			summary.currency_earned = std::max(0, matchup.reward_currency);
			save.currency += summary.currency_earned;
		}

		advance_limited_round(run, outcome);
		save.best_limited_wins = std::max(save.best_limited_wins, run.wins);

		if (run.finished)
		{
			summary.run_finished = true;
			++save.limited_runs_completed;
			if (run.won)
			{
				++save.limited_trophies;
				summary.run_won_now = true;

				const BoosterDef* reward_booster = nullptr;
				for (const BoosterDef& booster : pack.boosters)
				{
					if (is_booster_unlocked(save, pack, booster))
					{
						reward_booster = &booster;
					}
				}
				if (reward_booster == nullptr && !pack.boosters.empty())
				{
					reward_booster = &pack.boosters.front();
				}
				if (reward_booster != nullptr)
				{
					save.pending_bonus_boosters.push_back(reward_booster->id);
					summary.bonus_booster_id = reward_booster->id;
				}
			}
		}

		return summary;
	}
}
