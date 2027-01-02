#include "world/campaign.h"
#include "rules/compact_sort.h"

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

	bool is_valid_locale_code(std::string_view code) noexcept
	{
		if (code.empty() || code.size() > 32)
		{
			return false;
		}
		for (const char ch : code)
		{
			const bool lower = (ch >= 'a' && ch <= 'z');
			const bool upper = (ch >= 'A' && ch <= 'Z');
			const bool digit = (ch >= '0' && ch <= '9');
			if (!lower && !upper && !digit && ch != '_' && ch != '-')
			{
				return false;
			}
		}
		return true;
	}

	bool is_quest_exclusive_blocked(const CampaignSave& save, const PackData& pack,
									const QuestDef& quest) noexcept
	{
		if (quest.exclusive_group_id.empty())
		{
			return false;
		}
		for (const QuestDef& other : pack.quests)
		{
			if (other.id != quest.id && other.exclusive_group_id == quest.exclusive_group_id &&
				(contains_string(save.completed_quest_ids, other.id) ||
				 save.quest_branch_choices.contains(other.id)))
			{
				return true;
			}
		}
		return false;
	}

	bool matches_shop_deal_key(std::string_view entry, ShopDealKind kind,
							   std::string_view item_id) noexcept
	{
		const std::string_view prefix = to_string(kind);
		return entry.size() == prefix.size() + 1u + item_id.size() &&
			   entry.compare(0, prefix.size(), prefix) == 0 && entry[prefix.size()] == ':' &&
			   entry.compare(prefix.size() + 1u, item_id.size(), item_id) == 0;
	}

	constexpr int k_max_safe_counter = std::numeric_limits<int>::max() / 2;
	constexpr int k_max_master_league_tier = 999;
	constexpr int k_max_title_defense_reward_tier = 10;
	// Mirrors the save_io array/map write limit (codec::k_max_array_items) without a game/ include.
	constexpr std::size_t k_max_save_list_items = 4096u;

	int clamp_nonneg_int(int value, int upper = k_max_safe_counter) noexcept
	{
		return std::clamp(value, 0, upper);
	}

	int saturating_add_int(int a, int b) noexcept
	{
		if (b > 0)
		{
			if (a > std::numeric_limits<int>::max() - b)
			{
				return std::numeric_limits<int>::max();
			}
		}
		else if (b < 0)
		{
			if (a < std::numeric_limits<int>::min() - b)
			{
				return std::numeric_limits<int>::min();
			}
		}
		return a + b;
	}

	std::int64_t saturating_add_i64(std::int64_t a, std::int64_t b) noexcept
	{
		constexpr std::int64_t max_val = std::numeric_limits<std::int64_t>::max();
		if (b > 0 && a > max_val - b)
		{
			return max_val;
		}
		return a + b;
	}

	void add_saturated(int& target, int delta) noexcept
	{
		if (delta > 0)
		{
			target = saturating_add_int(std::max(0, target), delta);
		}
	}

	void inc_saturated(int& target) noexcept
	{
		target = saturating_add_int(std::max(0, target), 1);
	}

	int saturated_mul_int(int a, int b) noexcept
	{
		if (a <= 0 || b <= 0)
		{
			return 0;
		}
		const std::int64_t prod = static_cast<std::int64_t>(a) * static_cast<std::int64_t>(b);
		const std::int64_t max_int = static_cast<std::int64_t>(std::numeric_limits<int>::max());
		return static_cast<int>(std::clamp<std::int64_t>(prod, 0, max_int));
	}

	bool is_campaign_duel_telemetry(const DuelTelemetry& telemetry) noexcept
	{
		return !telemetry.is_puzzle && !telemetry.is_skirmish && !telemetry.is_cup &&
			   !telemetry.is_limited;
	}

	bool has_substantive_duel_activity(const DuelTelemetry& telemetry) noexcept
	{
		return telemetry.damage_dealt > 0 || telemetry.spells_cast > 0 ||
			   telemetry.creatures_summoned > 0 || telemetry.cyclings > 0 ||
			   telemetry.flashbacks > 0 || telemetry.saga_chapters > 0;
	}

	bool is_optional_gated_npc(const PackData& pack, const NpcDef& npc) noexcept
	{
		if (npc.unlock_condition.has_value() && npc.unlock_condition->has_requirements())
		{
			return true;
		}
		for (const QuestDef& quest : pack.quests)
		{
			if (!quest.unlocks_npc_id.empty() && quest.unlocks_npc_id == npc.id)
			{
				return true;
			}
		}
		return false;
	}

	bool club_badge_requirements_met(const CampaignSave& save, const PackData& pack,
									 const ClubDef& club) noexcept
	{
		if (club.npcs.empty())
		{
			return false;
		}
		bool has_champion = false;
		bool has_leader = false;
		for (const NpcDef& member : club.npcs)
		{
			if (is_optional_gated_npc(pack, member))
			{
				continue;
			}
			if (member.role == NpcRole::champion)
			{
				has_champion = true;
			}
			else if (member.role == NpcRole::leader)
			{
				has_leader = true;
			}
		}
		int required_count = 0;
		for (const NpcDef& member : club.npcs)
		{
			if (is_optional_gated_npc(pack, member))
			{
				continue;
			}
			if (has_champion)
			{
				if (member.role != NpcRole::champion)
				{
					continue;
				}
			}
			else if (has_leader)
			{
				if (member.role != NpcRole::leader)
				{
					continue;
				}
			}
			++required_count;
			if (!is_npc_defeated(save, member.id))
			{
				return false;
			}
		}
		return required_count > 0;
	}

	bool apply_foil_cosmetic_unlock(CampaignSave& save, const PackData& pack,
									const CosmeticDef& def)
	{
		if (def.kind != CosmeticKind::foil_upgrade)
		{
			return false;
		}
		if (def.target_card_id.empty())
		{
			return true;
		}
		const rules::CardDef* card = find_card(pack, def.target_card_id);
		if (card == nullptr || card->is_token || is_unlimited_land(*card))
		{
			return false;
		}
		if (!contains_string(save.foil_card_ids, card->id))
		{
			save.foil_card_ids.push_back(card->id);
		}
		return true;
	}

	void sync_unlocked_foil_cosmetics(CampaignSave& save, const PackData& pack)
	{
		for (const CosmeticDef& def : pack.cosmetics)
		{
			if (def.kind == CosmeticKind::foil_upgrade && !def.target_card_id.empty() &&
				is_cosmetic_unlocked(save, pack, def.id))
			{
				(void)apply_foil_cosmetic_unlock(save, pack, def);
			}
		}
	}

	void grant_quest_reward_cosmetic(CampaignSave& save, const PackData& pack,
									 const CosmeticDef& cos_def, QuestUpdateResult* out_result)
	{
		// Reject foil upgrades whose target card is unknown, a token, or an unlimited land:
		// they can never be applied, so they must neither unlock nor refund.
		if (cos_def.kind == CosmeticKind::foil_upgrade && !cos_def.target_card_id.empty())
		{
			const rules::CardDef* foil_card = find_card(pack, cos_def.target_card_id);
			if (foil_card == nullptr || foil_card->is_token || is_unlimited_land(*foil_card))
			{
				return;
			}
		}
		if (is_cosmetic_unlocked(save, pack, cos_def.id))
		{
			// Only duplicate *paid or earned* unlocks are refunded. Free cosmetics
			// (default_unlocked or zero-price non-quest items) and unlocks that exist
			// only through the foil shop (no explicit cosmetic unlock) are not refunded.
			const bool explicitly_unlocked =
				contains_string(save.unlocked_cosmetic_ids, cos_def.id);
			const bool free_cosmetic =
				cos_def.default_unlocked || (cos_def.price <= 0 && !cos_def.quest_only);
			if (!explicitly_unlocked || free_cosmetic)
			{
				return;
			}
			const int coin_refund = (cos_def.price > 0) ? cos_def.price : 100;
			constexpr int shard_refund = 25;
			add_saturated(save.currency, coin_refund);
			add_saturated(save.crafting_shards, shard_refund);
			if (out_result != nullptr)
			{
				add_saturated(out_result->refunded_cosmetic_currency, coin_refund);
				add_saturated(out_result->refunded_cosmetic_shards, shard_refund);
				add_saturated(out_result->total_reward_currency, coin_refund);
			}
		}
		else
		{
			save.unlocked_cosmetic_ids.push_back(cos_def.id);
			if (out_result != nullptr)
			{
				out_result->unlocked_cosmetic_ids.push_back(cos_def.id);
			}
			if (cos_def.kind == CosmeticKind::foil_upgrade)
			{
				(void)apply_foil_cosmetic_unlock(save, pack, cos_def);
			}
		}
	}

	// Grants the base rewards (currency, booster, cosmetic) for a newly completed quest.
	void grant_quest_completion_rewards(CampaignSave& save, const PackData& pack,
										const QuestDef& quest, QuestUpdateResult& out)
	{
		const int reward = std::max(0, quest.reward_currency);
		add_saturated(out.total_reward_currency, reward);
		add_saturated(save.currency, reward);
		if (!quest.reward_booster_id.empty() &&
			find_booster(pack, quest.reward_booster_id) != nullptr &&
			save.pending_bonus_boosters.size() < max_pending_bonus_boosters)
		{
			save.pending_bonus_boosters.push_back(quest.reward_booster_id);
			out.granted_booster_ids.push_back(quest.reward_booster_id);
		}
		if (!quest.reward_cosmetic_id.empty())
		{
			if (const CosmeticDef* cos_def = find_cosmetic(pack, quest.reward_cosmetic_id))
			{
				grant_quest_reward_cosmetic(save, pack, *cos_def, &out);
			}
		}
	}

	const BoosterDef* pick_highest_tier_reward_booster(const CampaignSave& save,
													   const PackData& pack) noexcept
	{
		const BoosterDef* best = nullptr;
		for (const BoosterDef& booster : pack.boosters)
		{
			if (!is_booster_unlocked(save, pack, booster))
			{
				continue;
			}
			if (best == nullptr || booster.required_badges > best->required_badges ||
				(booster.required_badges == best->required_badges && booster.price >= best->price))
			{
				best = &booster;
			}
		}
		if (best == nullptr && !pack.boosters.empty())
		{
			best = &pack.boosters.front();
		}
		return best;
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
		case rules::CardRarity::common:
			return std::max(0, pack.duplicate_refund.common);
		case rules::CardRarity::uncommon:
			return std::max(0, pack.duplicate_refund.uncommon);
		case rules::CardRarity::rare:
			return std::max(0, pack.duplicate_refund.rare);
		}
		return 0;
	}

	int shard_cost_for_rarity(const PackData& pack, rules::CardRarity rarity) noexcept
	{
		switch (rarity)
		{
		case rules::CardRarity::common:
			return std::max(0, pack.crafting_shards.cost_common);
		case rules::CardRarity::uncommon:
			return std::max(0, pack.crafting_shards.cost_uncommon);
		case rules::CardRarity::rare:
			return std::max(0, pack.crafting_shards.cost_rare);
		}
		return 0;
	}

	std::int64_t single_shard_coin_ev(const PackData& pack, std::int64_t total_shards) noexcept
	{
		if (total_shards <= 0)
		{
			return 0;
		}
		constexpr std::array<rules::CardRarity, 3> rarities = {
			rules::CardRarity::common,
			rules::CardRarity::uncommon,
			rules::CardRarity::rare,
		};
		std::int64_t best_num = 0;
		std::int64_t best_den = 1;
		for (const rules::CardRarity r : rarities)
		{
			const std::int64_t dup = duplicate_refund_amount(pack, r);
			const std::int64_t cost = shard_cost_for_rarity(pack, r);
			const std::int64_t refund = shard_refund_for_rarity(pack, r);
			if (dup <= 0 || cost <= refund)
			{
				continue;
			}
			const std::int64_t den = cost - refund;
			if (best_num == 0 || dup * best_den > best_num * den)
			{
				best_num = dup;
				best_den = den;
			}
		}
		if (best_num <= 0)
		{
			return 0;
		}
		constexpr std::int64_t max_val = std::numeric_limits<std::int64_t>::max();
		if (total_shards > (max_val - (best_den - 1)) / best_num)
		{
			return max_val;
		}
		return (total_shards * best_num + (best_den - 1)) / best_den;
	}

	std::int64_t single_card_liquidation_ev(const PackData& pack, rules::CardRarity rarity) noexcept
	{
		const std::int64_t dup = duplicate_refund_amount(pack, rarity);
		const std::int64_t shard_ev =
			single_shard_coin_ev(pack, shard_refund_for_rarity(pack, rarity));
		return saturating_add_i64(dup, shard_ev);
	}

	std::uint64_t mix_hash_u64(std::uint64_t h) noexcept
	{
		h = (h ^ (h >> 30)) * 0xbf58476d1ce4e5b9ULL;
		h = (h ^ (h >> 27)) * 0x94d049bb133111ebULL;
		return h ^ (h >> 31);
	}

	std::uint64_t rendezvous_score(std::uint64_t seed, std::string_view primary_id,
								   std::string_view secondary_id = {}) noexcept
	{
		std::uint64_t h = mix_hash_u64(seed ^ 0xcbf29ce484222325ULL);
		for (const char ch : primary_id)
		{
			h ^= static_cast<unsigned char>(ch);
			h *= 0x100000001b3ULL;
		}
		if (!secondary_id.empty())
		{
			h ^= 0xFFULL;
			h *= 0x100000001b3ULL;
			for (const char ch : secondary_id)
			{
				h ^= static_cast<unsigned char>(ch);
				h *= 0x100000001b3ULL;
			}
		}
		return mix_hash_u64(h);
	}

	std::uint64_t next_rand(std::uint64_t& state) noexcept
	{
		state += 0x9e3779b97f4a7c15ULL;
		std::uint64_t z = state;
		z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
		z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
		return z ^ (z >> 31);
	}

	int collection_entry_value(const std::map<std::string, int>& collection,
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

	const DeckDef* resolve_starter_deck(const PackData& pack,
										std::string_view starter_deck_id) noexcept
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

	void seed_collection_from_deck(std::map<std::string, int>& collection, const PackData& pack,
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

	std::vector<DeckEntry> sanitize_deck_entries_with_cap(const std::vector<DeckEntry>& entries,
														  const PackData& pack, int deck_cap)
	{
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
				result.push_back(DeckEntry{entry.card_id, bounded_count});
				total_count += bounded_count;
			}
		}
		return result;
	}

	std::vector<DeckEntry> sanitize_deck_entries(const std::vector<DeckEntry>& entries,
												 const PackData& pack)
	{
		return sanitize_deck_entries_with_cap(entries, pack, max_total_deck_cards(pack));
	}

	std::vector<DeckEntry> sanitize_sideboard_entries(const std::vector<DeckEntry>& entries,
													  const PackData& pack)
	{
		return sanitize_deck_entries_with_cap(entries, pack, static_cast<int>(max_sideboard_cards));
	}

	int heuristic_card_score(const rules::CardDef& card) noexcept
	{
		int score = 20;
		switch (card.rarity)
		{
		case rules::CardRarity::common:
			score = 20;
			break;
		case rules::CardRarity::uncommon:
			score = 34;
			break;
		case rules::CardRarity::rare:
			score = 50;
			break;
		}
		if (card.type == rules::CardType::land)
		{
			return card.produces_colors.size() >= 2 ? 40 : 10;
		}
		const int mv = std::max(0, card.cost.total());
		if (card.type == rules::CardType::creature)
		{
			score +=
				8 + std::clamp((card.power + card.toughness - std::max(1, mv) * 2) * 4, -15, 25);
		}
		if (!card.keywords.empty())
			score += 8;
		if (!card.effects.empty())
			score += 10;
		if (!card.triggers.empty() || !card.activated_abilities.empty())
			score += 9;
		if (!card.static_buffs.empty() || !card.cost_modifiers.empty() ||
			!card.static_rules.empty())
			score += 10;
		if (card.ward_cost > 0 || card.grants_ward_cost > 0)
			score += 6;
		if (mv >= 2 && mv <= 4)
			score += 4;
		return score;
	}

	std::vector<std::string> expand_entries(const std::vector<DeckEntry>& entries,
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

	bool build_booster_pools(const PackData& pack, const BoosterDef& booster,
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

	const rules::CardDef*
	pick_booster_card_with_pity(const CampaignSave& save,
								const std::vector<const rules::CardDef*>& pool,
								rules::CardRarity rarity, int max_copies, std::uint64_t& rng)
	{
		const bool pity_triggered =
			(rarity == rules::CardRarity::rare && save.pity_rare >= pity_rare_threshold) ||
			(rarity == rules::CardRarity::uncommon &&
			 save.pity_uncommon >= pity_uncommon_threshold);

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

	void open_booster_into(CampaignSave& save, const PackData& pack, const BoosterDef& booster,
						   const std::vector<std::vector<const rules::CardDef*>>& pools,
						   std::uint64_t seed, BoosterOpenResult& result)
	{
		std::uint64_t rng = seed;
		const int max_copies = std::max(1, pack.max_copies_per_card);

		for (std::size_t s = 0; s < booster.slots.size(); ++s)
		{
			const BoosterSlot& slot = booster.slots[s];
			const std::vector<const rules::CardDef*>& pool = pools[s];
			for (int i = 0; i < slot.count; ++i)
			{
				const rules::CardDef* card =
					pick_booster_card_with_pity(save, pool, slot.rarity, max_copies, rng);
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
					pull.refund_shards = shard_refund_for_rarity(pack, card->rarity);
					add_saturated(save.currency, pull.refund_currency);
					add_saturated(save.crafting_shards, pull.refund_shards);
					add_saturated(result.total_refund, pull.refund_currency);
					add_saturated(result.total_refund_shards, pull.refund_shards);
				}

				if (slot.rarity == rules::CardRarity::rare)
				{
					save.pity_rare =
						pull.is_new ? 0 : std::min(pity_rare_threshold, save.pity_rare + 1);
				}
				else if (slot.rarity == rules::CardRarity::uncommon)
				{
					save.pity_uncommon =
						pull.is_new ? 0 : std::min(pity_uncommon_threshold, save.pity_uncommon + 1);
				}

				result.pulls.push_back(std::move(pull));
			}
		}
	}
} // namespace

std::string_view to_string(DisplayFilter filter) noexcept
{
	switch (filter)
	{
	case DisplayFilter::off:
		return "off";
	case DisplayFilter::lcd:
		return "lcd";
	case DisplayFilter::crt:
		return "crt";
	}
	return "off";
}

DisplayFilter parse_display_filter(std::string_view text)
{
	if (text == "off")
		return DisplayFilter::off;
	if (text == "lcd")
		return DisplayFilter::lcd;
	if (text == "crt")
		return DisplayFilter::crt;
	throw std::invalid_argument("Unknown display filter '" + std::string(text) + "'.");
}

std::string_view to_string(AiSpeed speed) noexcept
{
	switch (speed)
	{
	case AiSpeed::normal:
		return "normal";
	case AiSpeed::fast:
		return "fast";
	}
	return "normal";
}

AiSpeed parse_ai_speed(std::string_view text)
{
	if (text == "normal")
		return AiSpeed::normal;
	if (text == "fast")
		return AiSpeed::fast;
	throw std::invalid_argument("Unknown ai speed '" + std::string(text) + "'.");
}

std::string_view to_string(ShopDealKind kind) noexcept
{
	switch (kind)
	{
	case ShopDealKind::single_card:
		return "single_card";
	case ShopDealKind::booster:
		return "booster";
	}
	return "single_card";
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
	sync_unlocked_foil_cosmetics(save, pack);
	ensure_active_bounties(save.active_bounties, save.bounty_rotation_seed, pack.pack_bounties,
						   make_bounty_roll_context(save, pack));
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

void migrate_save_fields(CampaignSave& save, int from_version) noexcept
{
	if (from_version < 8 && save.muted && !save.sfx_muted && !save.music_muted)
	{
		save.sfx_muted = true;
		save.music_muted = true;
	}
	if (from_version < 10)
	{
		save.adaptive_bgm_enabled = true;
	}
}

void sanitize_save(CampaignSave& save, const PackData& pack)
{
	const int prev_schema = save.schema_version;
	const bool needs_v1_migration =
		(save.schema_version == 1) || (save.collection.empty() && save.custom_decks.empty());

	save.schema_version = current_save_schema_version;
	save.pack_id = pack.id;
	save.currency = clamp_nonneg_int(save.currency);
	save.crafting_shards = clamp_nonneg_int(save.crafting_shards);
	save.duels_since_shop_refresh = clamp_nonneg_int(save.duels_since_shop_refresh);
	save.wins = clamp_nonneg_int(save.wins);
	save.losses = clamp_nonneg_int(save.losses);
	save.draws = clamp_nonneg_int(save.draws);
	save.sfx_volume = sanitize_volume(save.sfx_volume, 0.8f);
	save.music_volume = sanitize_volume(save.music_volume, 0.6f);
	migrate_save_fields(save, prev_schema);
	save.muted = save.sfx_muted && save.music_muted;
	save.tournaments_won = clamp_nonneg_int(save.tournaments_won);
	save.best_tournament_round = std::clamp(save.best_tournament_round, 0, 4);
	save.current_win_streak = clamp_nonneg_int(save.current_win_streak);
	save.best_win_streak =
		std::clamp(save.best_win_streak, save.current_win_streak, k_max_safe_counter);
	save.total_damage_dealt = clamp_nonneg_int(save.total_damage_dealt);
	save.total_spells_cast = clamp_nonneg_int(save.total_spells_cast);
	save.total_creatures_summoned = clamp_nonneg_int(save.total_creatures_summoned);
	save.limited_runs_completed = clamp_nonneg_int(save.limited_runs_completed);
	save.limited_trophies = clamp_nonneg_int(save.limited_trophies);
	save.best_limited_wins = clamp_nonneg_int(save.best_limited_wins);
	save.bounties_completed = clamp_nonneg_int(save.bounties_completed);
	save.skirmishes_played = clamp_nonneg_int(save.skirmishes_played);
	save.modifier_cups_won = clamp_nonneg_int(save.modifier_cups_won);
	save.bounty_streak = clamp_nonneg_int(save.bounty_streak);
	save.master_league_tier = clamp_nonneg_int(save.master_league_tier, k_max_master_league_tier);
	save.title_defenses = clamp_nonneg_int(save.title_defenses);
	save.daily_cup_best_score = clamp_nonneg_int(save.daily_cup_best_score);
	save.swiss_leagues_won = clamp_nonneg_int(save.swiss_leagues_won);
	save.pity_uncommon = std::clamp(save.pity_uncommon, 0, pity_uncommon_threshold);
	save.pity_rare = std::clamp(save.pity_rare, 0, pity_rare_threshold);

	const bool valid_selected = find_deck(pack, save.selected_deck_id) != nullptr &&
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
		save.custom_decks[i].sideboard =
			sanitize_sideboard_entries(save.custom_decks[i].sideboard, pack);
	}
	save.active_deck_slot =
		std::clamp(save.active_deck_slot, 0, static_cast<int>(max_custom_deck_slots) - 1);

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

	// Filter pending bonus boosters to IDs known by this pack (duplicates allowed),
	// capped to max_pending_bonus_boosters to match save array bounds.
	std::vector<std::string> valid_boosters;
	for (const std::string& id : save.pending_bonus_boosters)
	{
		if (valid_boosters.size() >= max_pending_bonus_boosters)
		{
			break;
		}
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
		if (!contains_string(valid_achievements, id) &&
			find_achievement(id, pack.pack_achievements) != nullptr)
		{
			valid_achievements.push_back(id);
		}
	}
	save.unlocked_achievement_ids = std::move(valid_achievements);

	// Sanitize v8 fields: quests, cosmetics, foils, rivals, puzzle best actions.
	std::vector<std::string> valid_completed_quests;
	for (const std::string& id : save.completed_quest_ids)
	{
		if (!contains_string(valid_completed_quests, id) && find_quest(pack, id) != nullptr)
		{
			valid_completed_quests.push_back(id);
		}
	}
	save.completed_quest_ids = std::move(valid_completed_quests);

	std::map<std::string, int> valid_quest_progress;
	for (const auto& [qid, progress] : save.quest_progress)
	{
		const QuestDef* quest = find_quest(pack, qid);
		if (quest == nullptr || progress <= 0)
		{
			continue;
		}
		valid_quest_progress[qid] = std::min(progress, std::max(1, quest->objective.min_value));
	}
	save.quest_progress = std::move(valid_quest_progress);

	std::vector<std::string> valid_cosmetics;
	for (const std::string& id : save.unlocked_cosmetic_ids)
	{
		if (!contains_string(valid_cosmetics, id) && find_cosmetic(pack, id) != nullptr)
		{
			valid_cosmetics.push_back(id);
		}
	}
	save.unlocked_cosmetic_ids = std::move(valid_cosmetics);

	std::vector<std::string> valid_purchased_deals;
	constexpr std::string_view single_deal_prefix = "single_card:";
	constexpr std::string_view booster_deal_prefix = "booster:";
	for (const std::string& entry : save.purchased_shop_deals)
	{
		if (contains_string(valid_purchased_deals, entry))
		{
			continue;
		}
		const std::string_view view(entry);
		if (view.starts_with(single_deal_prefix))
		{
			const std::string_view card_id = view.substr(single_deal_prefix.size());
			const rules::CardDef* card = find_card(pack, card_id);
			if (card != nullptr && !card->is_token && !is_unlimited_land(*card))
			{
				valid_purchased_deals.push_back(entry);
			}
		}
		else if (view.starts_with(booster_deal_prefix))
		{
			const std::string_view booster_id = view.substr(booster_deal_prefix.size());
			if (find_booster(pack, booster_id) != nullptr)
			{
				valid_purchased_deals.push_back(entry);
			}
		}
	}
	save.purchased_shop_deals = std::move(valid_purchased_deals);

	std::vector<std::string> valid_foils;
	for (const std::string& id : save.foil_card_ids)
	{
		const rules::CardDef* card = find_card(pack, id);
		if (card != nullptr && !card->is_token && !is_unlimited_land(*card) &&
			!contains_string(valid_foils, id))
		{
			valid_foils.push_back(id);
		}
	}
	save.foil_card_ids = std::move(valid_foils);

	sync_unlocked_foil_cosmetics(save, pack);

	const auto validate_equipped = [&](std::string& slot_id, CosmeticKind expected_kind)
	{
		if (slot_id.empty())
		{
			return;
		}
		const CosmeticDef* def = find_cosmetic(pack, slot_id);
		if (def == nullptr || def->kind != expected_kind ||
			!is_cosmetic_unlocked(save, pack, slot_id))
		{
			slot_id.clear();
		}
	};
	validate_equipped(save.equipped_playmat_id, CosmeticKind::playmat);
	validate_equipped(save.equipped_card_back_id, CosmeticKind::card_back);
	validate_equipped(save.equipped_avatar_id, CosmeticKind::avatar);

	std::map<std::string, RivalProgress> valid_rivals;
	for (const auto& [rival_id, progress] : save.rival_stage_progress)
	{
		const RivalArcDef* arc = find_rival_arc(pack, rival_id);
		if (arc == nullptr)
		{
			continue;
		}
		RivalProgress clean = progress;
		const int max_stage = static_cast<int>(arc->stages.size());
		clean.current_stage = std::clamp(clean.current_stage, 0, max_stage);
		clean.wins = clamp_nonneg_int(clean.wins);
		clean.losses = clamp_nonneg_int(clean.losses);
		clean.highest_stage_won = std::clamp(clean.highest_stage_won, -1, max_stage - 1);
		if (clean.current_stage < max_stage && clean.current_stage > clean.highest_stage_won + 1 &&
			arc->stages[static_cast<std::size_t>(clean.current_stage)].required_prev_stage_won)
		{
			clean.current_stage = std::clamp(clean.highest_stage_won + 1, 0, max_stage);
		}
		valid_rivals[rival_id] = clean;
	}
	save.rival_stage_progress = std::move(valid_rivals);

	std::map<std::string, int> valid_puzzle_best;
	for (const auto& [pid, actions] : save.puzzle_best_actions)
	{
		if (actions >= 0 && find_puzzle(pack, pid) != nullptr)
		{
			valid_puzzle_best[pid] = actions;
		}
	}
	save.puzzle_best_actions = std::move(valid_puzzle_best);

	// Sanitize v9 fields: NG+ badges, completed lessons, unlocked secret NPCs.
	std::vector<std::string> valid_ng_badges;
	for (const std::string& id : save.ng_plus_badge_club_ids)
	{
		if (!contains_string(valid_ng_badges, id) && find_club(pack, id) != nullptr)
		{
			valid_ng_badges.push_back(id);
		}
	}
	save.ng_plus_badge_club_ids = std::move(valid_ng_badges);

	std::vector<std::string> valid_lessons;
	for (const std::string& id : save.completed_lesson_ids)
	{
		if (!contains_string(valid_lessons, id) && find_lesson(id) != nullptr)
		{
			valid_lessons.push_back(id);
		}
	}
	save.completed_lesson_ids = std::move(valid_lessons);

	std::vector<std::string> valid_secret_npcs;
	for (const std::string& id : save.unlocked_secret_npc_ids)
	{
		if (contains_string(valid_secret_npcs, id))
		{
			continue;
		}
		for (const ClubDef& club : pack.clubs)
		{
			if (find_npc(club, id) != nullptr)
			{
				valid_secret_npcs.push_back(id);
				break;
			}
		}
	}
	save.unlocked_secret_npc_ids = std::move(valid_secret_npcs);

	constexpr std::uint32_t k_max_challenge_rounds_mask = 0x7u;
	save.daily_paid_rounds_mask &= k_max_challenge_rounds_mask;
	if (save.daily_paid_seed == 0)
	{
		save.daily_paid_rounds_mask = 0;
	}
	save.weekly_paid_rounds_mask &= k_max_challenge_rounds_mask;
	if (save.weekly_paid_seed == 0)
	{
		save.weekly_paid_rounds_mask = 0;
	}

	// Sanitize v10 fields: story flags, seen beats, branching quest choices,
	// Relic Spire stats, locale, and mood preset.
	std::vector<std::string> valid_story_flags;
	for (const std::string& flag : save.story_flags)
	{
		if (valid_story_flags.size() >= k_max_save_list_items)
		{
			break;
		}
		if (!flag.empty() && !contains_string(valid_story_flags, flag))
		{
			valid_story_flags.push_back(flag);
		}
	}
	save.story_flags = std::move(valid_story_flags);

	std::vector<std::string> valid_seen_beats;
	for (const std::string& beat_id : save.seen_beat_ids)
	{
		if (valid_seen_beats.size() >= k_max_save_list_items)
		{
			break;
		}
		if (!beat_id.empty() && !contains_string(valid_seen_beats, beat_id))
		{
			valid_seen_beats.push_back(beat_id);
		}
	}
	save.seen_beat_ids = std::move(valid_seen_beats);

	// Branch choices must name a real quest, a choice that quest actually defines, and a
	// valid slug; a recorded choice implies the quest is completed.
	std::map<std::string, std::string> valid_branch_choices;
	for (const auto& [qid, choice_id] : save.quest_branch_choices)
	{
		const QuestDef* quest = find_quest(pack, qid);
		if (quest == nullptr || !is_valid_slug(choice_id) ||
			valid_branch_choices.size() >= k_max_save_list_items)
		{
			continue;
		}
		// Quests that author no choices (legacy saves/packs) keep any slug-valid recorded choice.
		const bool authored = !quest->choices.empty();
		const bool defined =
			!authored || std::any_of(quest->choices.begin(), quest->choices.end(),
									 [&](const QuestChoiceDef& c) { return c.id == choice_id; });
		if (defined)
		{
			valid_branch_choices[qid] = choice_id;
			if (authored && !contains_string(save.completed_quest_ids, qid))
			{
				save.completed_quest_ids.push_back(qid);
			}
		}
	}
	save.quest_branch_choices = std::move(valid_branch_choices);

	// Quest exclusivity: within one exclusive group only the earliest completed quest
	// survives; later completions (and their branch choices/progress) are dropped.
	{
		std::vector<std::string> kept_completed;
		std::vector<std::string> taken_groups;
		for (const std::string& qid : save.completed_quest_ids)
		{
			const QuestDef* quest = find_quest(pack, qid);
			if (quest != nullptr && !quest->exclusive_group_id.empty())
			{
				if (contains_string(taken_groups, quest->exclusive_group_id))
				{
					save.quest_branch_choices.erase(qid);
					save.quest_progress.erase(qid);
					continue;
				}
				taken_groups.push_back(quest->exclusive_group_id);
			}
			kept_completed.push_back(qid);
		}
		save.completed_quest_ids = std::move(kept_completed);
	}

	save.spire_runs_completed = clamp_nonneg_int(save.spire_runs_completed);
	save.spire_highest_floor = clamp_nonneg_int(save.spire_highest_floor);
	save.spire_clears = std::min(clamp_nonneg_int(save.spire_clears), save.spire_runs_completed);

	if (!save.active_locale.empty() && !is_valid_locale_code(save.active_locale))
	{
		save.active_locale.clear();
	}
	if (!save.active_mood_id.empty() && !is_valid_slug(save.active_mood_id))
	{
		save.active_mood_id.clear();
	}

	ensure_active_bounties(save.active_bounties, save.bounty_rotation_seed, pack.pack_bounties,
						   make_bounty_roll_context(save, pack));
}

bool has_story_flag(const CampaignSave& save, std::string_view flag) noexcept
{
	if (flag.empty())
	{
		return false;
	}
	return contains_string(save.story_flags, flag);
}

void set_story_flag(CampaignSave& save, std::string_view flag, bool value)
{
	if (flag.empty())
	{
		return;
	}
	const auto it = std::find(save.story_flags.begin(), save.story_flags.end(), flag);
	if (value)
	{
		if (it == save.story_flags.end())
		{
			save.story_flags.emplace_back(flag);
		}
	}
	else if (it != save.story_flags.end())
	{
		save.story_flags.erase(it);
	}
}

bool apply_quest_branch_choice(CampaignSave& save, const PackData& pack, std::string_view quest_id,
							   std::string_view choice_id, std::string_view sets_story_flag,
							   int reward_currency, std::string_view reward_booster_id,
							   std::string_view reward_cosmetic_id)
{
	// The authored QuestChoiceDef is authoritative for rewards/flags; the caller-supplied
	// values are validated against it (and otherwise ignored) so a tampered caller cannot
	// mint currency, boosters, or cosmetics.
	(void)sets_story_flag;
	(void)reward_currency;
	(void)reward_booster_id;
	(void)reward_cosmetic_id;
	if (!is_valid_slug(quest_id) || !is_valid_slug(choice_id))
	{
		return false;
	}
	const QuestDef* quest = find_quest(pack, quest_id);
	if (quest == nullptr)
	{
		return false;
	}
	const auto choice_it = std::find_if(quest->choices.begin(), quest->choices.end(),
										[&](const QuestChoiceDef& c) { return c.id == choice_id; });
	if (choice_it == quest->choices.end())
	{
		return false;
	}
	const QuestChoiceDef& choice = *choice_it;
	if (!choice.sets_story_flag.empty() && !is_valid_slug(choice.sets_story_flag))
	{
		return false;
	}
	if (save.quest_branch_choices.contains(quest->id) ||
		contains_string(save.completed_quest_ids, quest->id))
	{
		return false;
	}
	if (earned_regular_badge_count(save, pack) < quest->required_badges)
	{
		return false;
	}
	if (!quest->prerequisite_quest_id.empty() &&
		!contains_string(save.completed_quest_ids, quest->prerequisite_quest_id))
	{
		return false;
	}
	if (!quest->requires_story_flag.empty() && !has_story_flag(save, quest->requires_story_flag))
	{
		return false;
	}
	if (is_quest_exclusive_blocked(save, pack, *quest))
	{
		return false;
	}

	save.quest_branch_choices[quest->id] = std::string(choice_id);
	if (!contains_string(save.completed_quest_ids, quest->id))
	{
		save.completed_quest_ids.push_back(quest->id);
	}
	if (!choice.sets_story_flag.empty())
	{
		set_story_flag(save, choice.sets_story_flag, true);
	}
	// Base quest rewards first, then the chosen branch's extra rewards.
	QuestUpdateResult base_rewards;
	grant_quest_completion_rewards(save, pack, *quest, base_rewards);
	add_saturated(save.currency, std::max(0, choice.reward_currency));
	if (!choice.reward_booster_id.empty() &&
		find_booster(pack, choice.reward_booster_id) != nullptr &&
		save.pending_bonus_boosters.size() < max_pending_bonus_boosters)
	{
		save.pending_bonus_boosters.emplace_back(choice.reward_booster_id);
	}
	if (!choice.reward_cosmetic_id.empty())
	{
		if (const CosmeticDef* cos_def = find_cosmetic(pack, choice.reward_cosmetic_id))
		{
			grant_quest_reward_cosmetic(save, pack, *cos_def, nullptr);
		}
	}
	return true;
}

bool is_deck_mono_color(const std::vector<std::string>& deck_cards, const PackData& pack) noexcept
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

BountyRollContext make_bounty_roll_context(const CampaignSave& save, const PackData& pack)
{
	BountyRollContext ctx;
	ctx.has_puzzles = false;
	ctx.has_unsolved_puzzles = false;
	ctx.has_cycling_or_flashback = false;
	ctx.solved_puzzle_ids = save.solved_puzzle_ids;
	for (const PuzzleDef& puzzle : pack.puzzles)
	{
		if (puzzle.is_lesson)
		{
			continue;
		}
		ctx.has_puzzles = true;
		if (!is_puzzle_solved(save, puzzle.id))
		{
			ctx.has_unsolved_puzzles = true;
			break;
		}
	}
	for (const rules::CardDef& card : pack.cards)
	{
		if (card.cycling_cost.has_value() || card.flashback_cost.has_value() ||
			!card.saga_chapters.empty())
		{
			ctx.has_cycling_or_flashback = true;
			break;
		}
	}
	return ctx;
}

PostDuelProgressionResult apply_post_duel_progression(CampaignSave& save, const PackData& pack,
													  const BountyMatchReport& report,
													  bool won_last_duel)
{
	PostDuelProgressionResult result;
	BountyMatchReport enriched_report = report;
	if (enriched_report.defeated_npc_ids.empty())
	{
		enriched_report.defeated_npc_ids = save.defeated_npc_ids;
	}
	if (enriched_report.earned_badge_club_ids.empty())
	{
		enriched_report.earned_badge_club_ids = save.earned_badge_club_ids;
	}
	if (enriched_report.solved_puzzle_ids.empty())
	{
		enriched_report.solved_puzzle_ids = save.solved_puzzle_ids;
	}
	result.bounties = evaluate_bounties_after_duel(
		save.active_bounties, save.bounty_rotation_seed, save.bounty_reroll_available,
		enriched_report, pack.pack_bounties, make_bounty_roll_context(save, pack));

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
	ctx.last_creatures_summoned = report.creatures_summoned;
	ctx.last_damage_dealt = report.damage_dealt;
	ctx.last_cyclings = report.cyclings;
	ctx.spire_clears = save.spire_clears;
	ctx.spire_highest_floor = save.spire_highest_floor;
	ctx.last_flashbacks = report.flashbacks;
	ctx.last_saga_chapters = report.saga_chapters;
	ctx.last_modifier = report.modifier;
	ctx.last_modifiers = report.effective_modifiers();
	ctx.defeated_npc_ids = save.defeated_npc_ids;
	ctx.earned_badge_club_ids = save.earned_badge_club_ids;
	ctx.solved_puzzle_ids = save.solved_puzzle_ids;
	ctx.last_club_id = report.club_id;
	ctx.last_npc_id = report.npc_id;
	ctx.last_puzzle_id = report.puzzle_id;
	ctx.last_deck_colors = report.deck_colors;
	ctx.last_deck_subtypes = report.deck_subtypes;
	ctx.last_is_puzzle = report.is_puzzle;
	ctx.last_is_skirmish = report.is_skirmish;
	ctx.last_is_cup = report.is_cup;
	ctx.last_is_limited = report.is_limited;
	ctx.last_is_rematch = report.is_rematch;

	// Evaluate pack-authored club-linked quests before achievements so unlocked
	// rewards/currency are captured accurately.
	// Strip lifetime-history lists from cumulative per-duel quest evaluation so
	// e.g. solve_puzzle with min_value >= 2 never increments on unrelated duels.
	AchievementEvalContext quest_delta_ctx = ctx;
	quest_delta_ctx.defeated_npc_ids.clear();
	quest_delta_ctx.solved_puzzle_ids.clear();
	quest_delta_ctx.earned_badge_club_ids.clear();
	for (const QuestDef& quest : pack.quests)
	{
		if (contains_string(save.completed_quest_ids, quest.id))
		{
			continue;
		}
		if (ctx.badges_earned < quest.required_badges)
		{
			continue;
		}
		if (!quest.prerequisite_quest_id.empty() &&
			!contains_string(save.completed_quest_ids, quest.prerequisite_quest_id))
		{
			continue;
		}
		if (!quest.requires_story_flag.empty() && !has_story_flag(save, quest.requires_story_flag))
		{
			continue;
		}
		if (is_quest_exclusive_blocked(save, pack, quest))
		{
			continue;
		}
		const int target = std::max(1, quest.objective.min_value);
		const bool cumulative = is_cumulative_predicate_metric(quest.objective.metric);
		const bool one_shot_puzzle_snapshot =
			quest.objective.metric == PredicateMetric::solve_puzzle &&
			!quest.objective.puzzle_id.empty() && target == 1;
		const bool needs_badge_check =
			quest.objective.metric == PredicateMetric::defeat_club_with_modifier;
		const AchievementEvalContext& eval_ctx =
			(!cumulative || one_shot_puzzle_snapshot || needs_badge_check) ? ctx : quest_delta_ctx;
		const int value = std::max(0, evaluate_predicate_value(quest.objective, eval_ctx));
		int& progress = save.quest_progress[quest.id];
		if (cumulative)
		{
			progress = std::min(target, saturating_add_int(std::max(0, progress), value));
		}
		else
		{
			progress = std::min(target, std::max(progress, value));
		}
		if (progress >= target)
		{
			save.completed_quest_ids.push_back(quest.id);
			result.quests.newly_completed_ids.push_back(quest.id);
			grant_quest_completion_rewards(save, pack, quest, result.quests);
		}
	}

	result.achievements =
		evaluate_achievements(ctx, save.unlocked_achievement_ids, pack.pack_achievements);
	// Bounty rewards are pending claim via claim_bounty() / claim_completed_bounties()
	// so achievement and quest rewards are credited immediately here.
	const int ach_reward = std::max(0, result.achievements.total_reward_currency);
	add_saturated(save.currency, ach_reward);
	result.total_bonus_currency =
		saturating_add_int(ach_reward, std::max(0, result.quests.total_reward_currency));
	return result;
}

namespace
{
	AchievementEvalContext build_achievement_context(const CampaignSave& save,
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
		ctx.defeated_npc_ids = save.defeated_npc_ids;
		ctx.earned_badge_club_ids = save.earned_badge_club_ids;
		ctx.solved_puzzle_ids = save.solved_puzzle_ids;
		ctx.spire_clears = save.spire_clears;
		ctx.spire_highest_floor = save.spire_highest_floor;
		return ctx;
	}
} // namespace

namespace
{
	// Completes pack quests whose objective is a Relic Spire metric (spire_clears /
	// spire_floor_reached) and grants their rewards.
	void evaluate_spire_quests(CampaignSave& save, const PackData& pack,
							   const AchievementEvalContext& ctx)
	{
		QuestUpdateResult ignored;
		for (const QuestDef& quest : pack.quests)
		{
			if (quest.objective.metric != PredicateMetric::spire_clears &&
				quest.objective.metric != PredicateMetric::spire_floor_reached)
			{
				continue;
			}
			if (contains_string(save.completed_quest_ids, quest.id) ||
				ctx.badges_earned < quest.required_badges)
			{
				continue;
			}
			if (!quest.prerequisite_quest_id.empty() &&
				!contains_string(save.completed_quest_ids, quest.prerequisite_quest_id))
			{
				continue;
			}
			if (!quest.requires_story_flag.empty() &&
				!has_story_flag(save, quest.requires_story_flag))
			{
				continue;
			}
			if (is_quest_exclusive_blocked(save, pack, quest))
			{
				continue;
			}
			const int target = std::max(1, quest.objective.min_value);
			const int value = std::max(0, evaluate_predicate_value(quest.objective, ctx));
			int& progress = save.quest_progress[quest.id];
			progress = std::min(target, std::max(progress, value));
			if (progress >= target)
			{
				save.completed_quest_ids.push_back(quest.id);
				grant_quest_completion_rewards(save, pack, quest, ignored);
			}
		}
	}
} // namespace

AchievementUnlockSummary record_spire_run_progress(CampaignSave& save, const PackData& pack,
												   int highest_floor_reached, bool run_finished,
												   bool run_cleared)
{
	if (highest_floor_reached > 0)
	{
		save.spire_highest_floor =
			std::max(save.spire_highest_floor, clamp_nonneg_int(highest_floor_reached));
	}
	if (run_finished)
	{
		inc_saturated(save.spire_runs_completed);
		if (run_cleared)
		{
			inc_saturated(save.spire_clears);
		}
	}
	const AchievementEvalContext ctx = build_achievement_context(save, &pack);
	evaluate_spire_quests(save, pack, ctx);
	const AchievementUnlockSummary ach =
		evaluate_achievements(ctx, save.unlocked_achievement_ids, pack.pack_achievements);
	if (ach.total_reward_currency > 0)
	{
		add_saturated(save.currency, ach.total_reward_currency);
	}
	return ach;
}

BountyClaimResult claim_bounty(CampaignSave& save, std::size_t slot_index, const PackData* pack)
{
	static const std::vector<BountyTemplateDef> k_empty_bounties;
	static const std::vector<AchievementDef> k_empty_achievements;
	BountyRollContext roll_ctx;
	if (pack != nullptr)
	{
		roll_ctx = make_bounty_roll_context(save, *pack);
	}
	else
	{
		roll_ctx.solved_puzzle_ids = save.solved_puzzle_ids;
	}
	const BountyClaimResult res =
		claim_bounty(save.active_bounties, slot_index, save.bounty_rotation_seed,
					 save.bounty_streak, pack ? pack->pack_bounties : k_empty_bounties, roll_ctx);
	if (res.claimed)
	{
		add_saturated(save.currency, res.total_reward_currency);
		add_saturated(save.bounties_completed, res.claimed_count);
		const AchievementEvalContext ctx = build_achievement_context(save, pack);
		const AchievementUnlockSummary ach =
			evaluate_achievements(ctx, save.unlocked_achievement_ids,
								  pack ? pack->pack_achievements : k_empty_achievements);
		if (ach.total_reward_currency > 0)
		{
			add_saturated(save.currency, ach.total_reward_currency);
		}
	}
	return res;
}

BountyClaimResult claim_completed_bounties(CampaignSave& save, const PackData* pack)
{
	static const std::vector<BountyTemplateDef> k_empty_bounties;
	static const std::vector<AchievementDef> k_empty_achievements;
	BountyRollContext roll_ctx;
	if (pack != nullptr)
	{
		roll_ctx = make_bounty_roll_context(save, *pack);
	}
	else
	{
		roll_ctx.solved_puzzle_ids = save.solved_puzzle_ids;
	}
	const BountyClaimResult res = claim_completed_bounties(
		save.active_bounties, save.bounty_rotation_seed, save.bounty_streak,
		pack ? pack->pack_bounties : k_empty_bounties, roll_ctx);
	if (res.claimed)
	{
		add_saturated(save.currency, res.total_reward_currency);
		add_saturated(save.bounties_completed, res.claimed_count);
		const AchievementEvalContext ctx = build_achievement_context(save, pack);
		const AchievementUnlockSummary ach =
			evaluate_achievements(ctx, save.unlocked_achievement_ids,
								  pack ? pack->pack_achievements : k_empty_achievements);
		if (ach.total_reward_currency > 0)
		{
			add_saturated(save.currency, ach.total_reward_currency);
		}
	}
	return res;
}

bool is_unlimited_land(const rules::CardDef& card) noexcept
{
	return is_basic_land(card);
}

int owned_card_count(const CampaignSave& save, const PackData& pack,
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
	case rules::CardRarity::common:
		return std::max(0, pack.singles_pricing.common);
	case rules::CardRarity::uncommon:
		return std::max(0, pack.singles_pricing.uncommon);
	case rules::CardRarity::rare:
		return std::max(0, pack.singles_pricing.rare);
	}
	return 0;
}

bool can_buy_single_card(const CampaignSave& save, const PackData& pack,
						 std::string_view card_id) noexcept
{
	const rules::CardDef* card = find_card(pack, card_id);
	if (card == nullptr || is_unlimited_land(*card) || card->is_token || !card->purchasable_single)
	{
		return false;
	}
	const int price = single_card_price(pack, *card);
	if (price <= 0)
	{
		return false;
	}
	const int max_copies = std::max(1, pack.max_copies_per_card);
	return owned_card_count(save, pack, card_id) < max_copies && save.currency >= price;
}

std::optional<int> buy_single_card(CampaignSave& save, const PackData& pack,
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

int shard_refund_for_rarity(const PackData& pack, rules::CardRarity rarity) noexcept
{
	switch (rarity)
	{
	case rules::CardRarity::common:
		return std::max(0, pack.crafting_shards.refund_common);
	case rules::CardRarity::uncommon:
		return std::max(0, pack.crafting_shards.refund_uncommon);
	case rules::CardRarity::rare:
		return std::max(0, pack.crafting_shards.refund_rare);
	}
	return 0;
}

int single_card_craft_cost(const PackData& pack, const rules::CardDef& card) noexcept
{
	if (is_unlimited_land(card) || card.is_token || !card.purchasable_single)
	{
		return 0;
	}
	switch (card.rarity)
	{
	case rules::CardRarity::common:
		return std::max(0, pack.crafting_shards.cost_common);
	case rules::CardRarity::uncommon:
		return std::max(0, pack.crafting_shards.cost_uncommon);
	case rules::CardRarity::rare:
		return std::max(0, pack.crafting_shards.cost_rare);
	}
	return 0;
}

bool can_craft_single_card(const CampaignSave& save, const PackData& pack,
						   std::string_view card_id) noexcept
{
	const rules::CardDef* card = find_card(pack, card_id);
	if (card == nullptr || is_unlimited_land(*card) || card->is_token || !card->purchasable_single)
	{
		return false;
	}
	const int cost = single_card_craft_cost(pack, *card);
	if (cost <= 0)
	{
		return false;
	}
	const int max_copies = std::max(1, pack.max_copies_per_card);
	return owned_card_count(save, pack, card_id) < max_copies && save.crafting_shards >= cost;
}

std::optional<int> craft_single_card(CampaignSave& save, const PackData& pack,
									 std::string_view card_id)
{
	if (!can_craft_single_card(save, pack, card_id))
	{
		return std::nullopt;
	}
	const rules::CardDef* card = find_card(pack, card_id);
	const int cost = single_card_craft_cost(pack, *card);
	save.crafting_shards -= cost;
	++save.collection[card->id];
	return cost;
}

bool can_salvage_card(const CampaignSave& save, const PackData& pack,
					  std::string_view card_id) noexcept
{
	const rules::CardDef* card = find_card(pack, card_id);
	if (card == nullptr || card->is_token || is_unlimited_land(*card))
	{
		return false;
	}
	return owned_card_count(save, pack, card_id) > 1;
}

SalvageResult salvage_card_copies(CampaignSave& save, const PackData& pack,
								  std::string_view card_id, int count)
{
	SalvageResult result;
	if (count <= 0)
	{
		return result;
	}
	const rules::CardDef* card = find_card(pack, card_id);
	if (card == nullptr || card->is_token || is_unlimited_land(*card))
	{
		return result;
	}
	const auto it = save.collection.find(card->id);
	if (it == save.collection.end() || it->second <= 1)
	{
		return result;
	}
	// Keep at least 1 copy of each owned card in the collection.
	const int take = std::min(count, it->second - 1);
	const int coins = saturated_mul_int(take, duplicate_refund_amount(pack, card->rarity));
	const int shards = saturated_mul_int(take, shard_refund_for_rarity(pack, card->rarity));
	it->second -= take;
	add_saturated(save.currency, coins);
	add_saturated(save.crafting_shards, shards);
	result.ok = true;
	result.cards_salvaged = take;
	result.currency_earned = coins;
	result.shards_earned = shards;
	return result;
}

SalvageResult salvage_surplus_collection(CampaignSave& save, const PackData& pack)
{
	SalvageResult total;
	const int max_copies = std::max(1, pack.max_copies_per_card);
	for (auto it = save.collection.begin(); it != save.collection.end();)
	{
		const rules::CardDef* card = find_card(pack, it->first);
		if (card == nullptr || card->is_token || is_unlimited_land(*card))
		{
			++it;
			continue;
		}
		if (it->second > max_copies)
		{
			const int surplus = it->second - max_copies;
			const int coins =
				saturated_mul_int(surplus, duplicate_refund_amount(pack, card->rarity));
			const int shards =
				saturated_mul_int(surplus, shard_refund_for_rarity(pack, card->rarity));
			it->second = max_copies;
			add_saturated(save.currency, coins);
			add_saturated(save.crafting_shards, shards);
			total.ok = true;
			add_saturated(total.cards_salvaged, surplus);
			add_saturated(total.currency_earned, coins);
			add_saturated(total.shards_earned, shards);
		}
		++it;
	}
	return total;
}

std::string shop_deal_key(ShopDealKind kind, std::string_view item_id)
{
	std::string key(to_string(kind));
	key.push_back(':');
	key.append(item_id);
	return key;
}

bool is_shop_deal_purchased(const CampaignSave& save, ShopDealKind kind,
							std::string_view item_id) noexcept
{
	for (const std::string& entry : save.purchased_shop_deals)
	{
		if (matches_shop_deal_key(entry, kind, item_id))
		{
			return true;
		}
	}
	return false;
}

bool is_shop_deal_purchased(const CampaignSave& save, const ShopDeal& deal) noexcept
{
	return is_shop_deal_purchased(save, deal.kind, deal.item_id);
}

std::vector<ShopDeal> current_shop_deals(const CampaignSave& save, const PackData& pack)
{
	std::vector<ShopDeal> deals;
	const int desired = std::clamp(pack.shop_deals.deal_count, 0, 8);
	if (desired == 0)
	{
		return deals;
	}
	const int discount = std::clamp(pack.shop_deals.discount_percent, 0, 90);
	const int max_copies = std::max(1, pack.max_copies_per_card);
	std::uint64_t booster_rng = save.shop_rotation_seed ^ 0xD1B54A32D192ED03ULL;
	std::uint64_t singles_rng = save.shop_rotation_seed ^ 0x9E3779B97F4A7C15ULL;

	const auto apply_discount = [discount](int base) noexcept -> int
	{
		if (base <= 0)
		{
			return 0;
		}
		const std::int64_t discounted =
			(static_cast<std::int64_t>(base) * static_cast<std::int64_t>(100 - discount) + 50LL) /
			100LL;
		const std::int64_t max_int = static_cast<std::int64_t>(std::numeric_limits<int>::max());
		return static_cast<int>(std::clamp<std::int64_t>(discounted, 1LL, max_int));
	};

	constexpr std::string_view k_single_prefix = "single_card:";
	constexpr std::string_view k_booster_prefix = "booster:";
	std::string_view purchased_booster_id;
	std::vector<std::string_view> purchased_single_ids;
	for (const std::string& entry : save.purchased_shop_deals)
	{
		const std::string_view view(entry);
		if (view.starts_with(k_booster_prefix) && purchased_booster_id.empty())
		{
			const std::string_view bid = view.substr(k_booster_prefix.size());
			if (find_booster(pack, bid) != nullptr)
			{
				purchased_booster_id = bid;
			}
		}
		else if (view.starts_with(k_single_prefix))
		{
			const std::string_view cid = view.substr(k_single_prefix.size());
			const rules::CardDef* card = find_card(pack, cid);
			if (card != nullptr && !card->is_token && !is_unlimited_land(*card) &&
				std::find(purchased_single_ids.begin(), purchased_single_ids.end(), cid) ==
					purchased_single_ids.end())
			{
				purchased_single_ids.push_back(cid);
			}
		}
	}

	// Reserve 1 slot for a discounted unlocked booster when desired >= 2.
	// Pin any already-purchased booster deal for this rotation so mid-rotation
	// badge unlocks cannot swap in a fresh booster purchase.
	const BoosterDef* deal_booster = nullptr;
	if (desired >= 2)
	{
		if (!purchased_booster_id.empty())
		{
			deal_booster = find_booster(pack, purchased_booster_id);
		}
		else
		{
			std::vector<const BoosterDef*> unlocked;
			for (const BoosterDef& booster : pack.boosters)
			{
				if (booster.price > 0 && is_booster_unlocked(save, pack, booster) &&
					booster_max_total_coin_ev(pack, booster) <
						static_cast<std::int64_t>(booster.price))
				{
					unlocked.push_back(&booster);
				}
			}
			if (!unlocked.empty())
			{
				deal_booster =
					unlocked[static_cast<std::size_t>(next_rand(booster_rng) % unlocked.size())];
			}
		}
	}

	const int single_slots = desired - (deal_booster != nullptr ? 1 : 0);
	std::vector<const rules::CardDef*> rare_or_unc;
	std::vector<const rules::CardDef*> all_buyable;
	for (const rules::CardDef& card : pack.cards)
	{
		if (card.is_token || is_unlimited_land(card) || !card.purchasable_single)
		{
			continue;
		}
		const int price = single_card_price(pack, card);
		if (price <= 0 ||
			static_cast<std::int64_t>(price) <= single_card_liquidation_ev(pack, card.rarity))
		{
			continue;
		}
		all_buyable.push_back(&card);
		if (card.rarity == rules::CardRarity::uncommon || card.rarity == rules::CardRarity::rare)
		{
			rare_or_unc.push_back(&card);
		}
	}
	auto& candidate_pool = rare_or_unc.empty() ? all_buyable : rare_or_unc;
	std::vector<std::size_t> order;
	order.reserve(candidate_pool.size());
	for (std::size_t i = 0; i < candidate_pool.size(); ++i)
	{
		order.push_back(i);
	}
	for (std::size_t i = order.size(); i > 1; --i)
	{
		const std::size_t j = static_cast<std::size_t>(next_rand(singles_rng) % i);
		std::swap(order[i - 1], order[j]);
	}

	// Start strictly from the seeded order so mid-rotation collection changes
	// never shift or replace slots, then ensure any already-purchased singles
	// stay pinned (replacing unpurchased slots from the back only if pack or
	// pool membership shifted mid-rotation).
	const std::size_t single_slot_cap = static_cast<std::size_t>(std::max(0, single_slots));
	std::vector<const rules::CardDef*> chosen;
	chosen.reserve(single_slot_cap);
	for (const std::size_t idx : order)
	{
		if (chosen.size() >= single_slot_cap)
		{
			break;
		}
		chosen.push_back(candidate_pool[idx]);
	}
	std::vector<const rules::CardDef*> missing_purchased;
	for (const std::size_t idx : order)
	{
		if (missing_purchased.size() >= single_slot_cap)
		{
			break;
		}
		const rules::CardDef* card = candidate_pool[idx];
		if (is_shop_deal_purchased(save, ShopDealKind::single_card, card->id) &&
			std::find(chosen.begin(), chosen.end(), card) == chosen.end())
		{
			missing_purchased.push_back(card);
		}
	}
	for (const std::string_view cid : purchased_single_ids)
	{
		if (missing_purchased.size() >= single_slot_cap)
		{
			break;
		}
		const rules::CardDef* card = find_card(pack, cid);
		if (card != nullptr && std::find(chosen.begin(), chosen.end(), card) == chosen.end() &&
			std::find(missing_purchased.begin(), missing_purchased.end(), card) ==
				missing_purchased.end())
		{
			missing_purchased.push_back(card);
		}
	}
	std::size_t missing_idx = 0;
	for (std::size_t pos = chosen.size(); pos > 0 && missing_idx < missing_purchased.size(); --pos)
	{
		const rules::CardDef* existing = chosen[pos - 1];
		if (!is_shop_deal_purchased(save, ShopDealKind::single_card, existing->id))
		{
			chosen[pos - 1] = missing_purchased[missing_idx++];
		}
	}
	while (chosen.size() < single_slot_cap && missing_idx < missing_purchased.size())
	{
		chosen.push_back(missing_purchased[missing_idx++]);
	}

	const bool single_quota_exhausted = purchased_single_ids.size() >= single_slot_cap;
	for (const rules::CardDef* card : chosen)
	{
		const int base = single_card_price(pack, *card);
		const int raw_sale = apply_discount(base);
		const std::int64_t min_safe_sale = std::min<std::int64_t>(
			static_cast<std::int64_t>(base),
			saturating_add_i64(single_card_liquidation_ev(pack, card->rarity), 1));
		const int safe_sale = std::max(raw_sale, static_cast<int>(min_safe_sale));
		const int effective_discount =
			(safe_sale > raw_sale && base > 0)
				? static_cast<int>(((static_cast<std::int64_t>(base) - safe_sale) * 100LL) /
								   static_cast<std::int64_t>(base))
				: discount;
		ShopDeal deal;
		deal.slot_index = deals.size();
		deal.kind = ShopDealKind::single_card;
		deal.item_id = card->id;
		deal.label = card->name;
		deal.base_price = base;
		deal.sale_price = safe_sale;
		deal.discount_percent = effective_discount;
		deal.sold_out = single_quota_exhausted ||
						is_shop_deal_purchased(save, ShopDealKind::single_card, card->id) ||
						(owned_card_count(save, pack, card->id) >= max_copies);
		deals.push_back(std::move(deal));
	}

	if (deal_booster != nullptr)
	{
		const int raw_sale = apply_discount(deal_booster->price);
		const std::int64_t min_safe_sale = std::min<std::int64_t>(
			static_cast<std::int64_t>(deal_booster->price),
			saturating_add_i64(booster_max_total_coin_ev(pack, *deal_booster), 1));
		const int safe_sale = std::max(raw_sale, static_cast<int>(min_safe_sale));
		const int effective_discount =
			(safe_sale > raw_sale && deal_booster->price > 0)
				? static_cast<int>(
					  ((static_cast<std::int64_t>(deal_booster->price) - safe_sale) * 100LL) /
					  static_cast<std::int64_t>(deal_booster->price))
				: discount;
		ShopDeal deal;
		deal.slot_index = deals.size();
		deal.kind = ShopDealKind::booster;
		deal.item_id = deal_booster->id;
		deal.label = deal_booster->name;
		deal.base_price = deal_booster->price;
		deal.sale_price = safe_sale;
		deal.discount_percent = effective_discount;
		deal.sold_out = !purchased_booster_id.empty() ||
						is_shop_deal_purchased(save, ShopDealKind::booster, deal_booster->id) ||
						!is_booster_unlocked(save, pack, *deal_booster);
		deals.push_back(std::move(deal));
	}

	return deals;
}

bool buy_shop_deal(CampaignSave& save, const PackData& pack, std::size_t slot_index,
				   ShopDeal* out_deal)
{
	const std::vector<ShopDeal> deals = current_shop_deals(save, pack);
	if (slot_index >= deals.size())
	{
		return false;
	}
	const ShopDeal& deal = deals[slot_index];
	if (deal.sold_out || is_shop_deal_purchased(save, deal) || deal.sale_price < 0 ||
		save.currency < deal.sale_price)
	{
		return false;
	}
	if (deal.kind == ShopDealKind::single_card)
	{
		const rules::CardDef* card = find_card(pack, deal.item_id);
		if (card == nullptr ||
			owned_card_count(save, pack, deal.item_id) >= std::max(1, pack.max_copies_per_card))
		{
			return false;
		}
		save.currency -= deal.sale_price;
		++save.collection[deal.item_id];
	}
	else
	{
		constexpr std::string_view k_booster_prefix = "booster:";
		for (const std::string& entry : save.purchased_shop_deals)
		{
			if (std::string_view(entry).starts_with(k_booster_prefix))
			{
				return false;
			}
		}
		const BoosterDef* booster = find_booster(pack, deal.item_id);
		if (booster == nullptr || !is_booster_unlocked(save, pack, *booster) ||
			save.pending_bonus_boosters.size() >= max_pending_bonus_boosters)
		{
			return false;
		}
		save.currency -= deal.sale_price;
		save.pending_bonus_boosters.push_back(booster->id);
	}
	const std::string key = shop_deal_key(deal.kind, deal.item_id);
	if (!contains_string(save.purchased_shop_deals, key))
	{
		save.purchased_shop_deals.push_back(key);
	}
	if (out_deal != nullptr)
	{
		*out_deal = deal;
		out_deal->sold_out = true;
	}
	return true;
}

bool reroll_shop_deals(CampaignSave& save, const PackData& pack, bool charge_fee)
{
	const int fee = charge_fee ? std::max(0, pack.shop_deals.reroll_cost) : 0;
	if (save.currency < fee)
	{
		return false;
	}
	save.currency -= fee;
	save.duels_since_shop_refresh = 0;
	(void)next_rand(save.shop_rotation_seed);
	save.purchased_shop_deals.clear();
	return true;
}

void advance_shop_rotation_after_duel(CampaignSave& save, const PackData& pack)
{
	const int interval = std::max(1, pack.shop_deals.refresh_interval_duels);
	inc_saturated(save.duels_since_shop_refresh);
	if (save.duels_since_shop_refresh >= interval)
	{
		save.duels_since_shop_refresh = 0;
		(void)next_rand(save.shop_rotation_seed);
		save.purchased_shop_deals.clear();
	}
}

bool is_cosmetic_unlocked(const CampaignSave& save, const PackData& pack,
						  std::string_view cosmetic_id) noexcept
{
	const CosmeticDef* def = find_cosmetic(pack, cosmetic_id);
	if (def == nullptr)
	{
		return false;
	}
	if (def->default_unlocked || contains_string(save.unlocked_cosmetic_ids, cosmetic_id))
	{
		return true;
	}
	return def->kind == CosmeticKind::foil_upgrade && !def->target_card_id.empty() &&
		   is_card_foiled(save, def->target_card_id);
}

bool buy_cosmetic(CampaignSave& save, const PackData& pack, std::string_view cosmetic_id)
{
	const CosmeticDef* def = find_cosmetic(pack, cosmetic_id);
	if (def == nullptr || def->quest_only || is_cosmetic_unlocked(save, pack, cosmetic_id))
	{
		return false;
	}
	if (earned_regular_badge_count(save, pack) < def->required_badges)
	{
		return false;
	}
	const int price = std::max(0, def->price);
	if (save.currency < price)
	{
		return false;
	}
	if (def->kind == CosmeticKind::foil_upgrade && !def->target_card_id.empty())
	{
		const rules::CardDef* target = find_card(pack, def->target_card_id);
		if (target == nullptr || target->is_token || is_unlimited_land(*target))
		{
			return false;
		}
	}
	save.currency -= price;
	save.unlocked_cosmetic_ids.push_back(def->id);
	if (def->kind == CosmeticKind::foil_upgrade)
	{
		(void)apply_foil_cosmetic_unlock(save, pack, *def);
	}
	return true;
}

bool equip_cosmetic(CampaignSave& save, const PackData& pack, std::string_view cosmetic_id)
{
	const CosmeticDef* def = find_cosmetic(pack, cosmetic_id);
	if (def == nullptr || !is_cosmetic_unlocked(save, pack, cosmetic_id))
	{
		return false;
	}
	switch (def->kind)
	{
	case CosmeticKind::playmat:
		save.equipped_playmat_id = def->id;
		return true;
	case CosmeticKind::card_back:
		save.equipped_card_back_id = def->id;
		return true;
	case CosmeticKind::avatar:
		save.equipped_avatar_id = def->id;
		return true;
	case CosmeticKind::foil_upgrade:
		return apply_foil_cosmetic_unlock(save, pack, *def);
	}
	return false;
}

void unequip_cosmetic(CampaignSave& save, CosmeticKind kind)
{
	switch (kind)
	{
	case CosmeticKind::playmat:
		save.equipped_playmat_id.clear();
		break;
	case CosmeticKind::card_back:
		save.equipped_card_back_id.clear();
		break;
	case CosmeticKind::avatar:
		save.equipped_avatar_id.clear();
		break;
	case CosmeticKind::foil_upgrade:
		break;
	}
}

int foil_upgrade_price(const PackData& pack, const rules::CardDef& card) noexcept
{
	if (card.is_token || is_unlimited_land(card))
	{
		return 0;
	}
	switch (card.rarity)
	{
	case rules::CardRarity::common:
		return std::max(0, pack.foil_pricing.common);
	case rules::CardRarity::uncommon:
		return std::max(0, pack.foil_pricing.uncommon);
	case rules::CardRarity::rare:
		return std::max(0, pack.foil_pricing.rare);
	}
	return 0;
}

bool is_card_foiled(const CampaignSave& save, std::string_view card_id) noexcept
{
	return contains_string(save.foil_card_ids, card_id);
}

bool buy_foil_upgrade(CampaignSave& save, const PackData& pack, std::string_view card_id)
{
	const rules::CardDef* card = find_card(pack, card_id);
	if (card == nullptr || card->is_token || is_unlimited_land(*card) ||
		owned_card_count(save, pack, card_id) <= 0 || is_card_foiled(save, card_id))
	{
		return false;
	}
	const int price = foil_upgrade_price(pack, *card);
	if (price <= 0 || save.currency < price)
	{
		return false;
	}
	save.currency -= price;
	save.foil_card_ids.push_back(card->id);
	return true;
}

int limited_keeper_entry_fee(const PackData& pack, LimitedFormat format) noexcept
{
	switch (format)
	{
	case LimitedFormat::draft:
		return std::max(0, pack.limited_entry_fees.keeper_draft_fee);
	case LimitedFormat::sealed:
		return std::max(0, pack.limited_entry_fees.keeper_sealed_fee);
	}
	return 0;
}

bool can_start_keeper_limited(const CampaignSave& save, const PackData& pack,
							  LimitedFormat format) noexcept
{
	return save.currency >= limited_keeper_entry_fee(pack, format);
}

std::optional<LimitedRunState>
start_limited_run_with_entry(CampaignSave& save, const PackData& pack, LimitedFormat format,
							 std::uint64_t seed, bool is_keeper, std::string_view cube_id)
{
	if (is_keeper)
	{
		const int fee = limited_keeper_entry_fee(pack, format);
		if (save.currency < fee)
		{
			return std::nullopt;
		}
		save.currency -= fee;
	}
	LimitedRunState run = (format == LimitedFormat::draft)
							  ? start_draft_run(pack, seed, is_keeper, cube_id)
							  : start_sealed_run(pack, seed, is_keeper, cube_id);
	return run;
}

KeeperPoolGrantResult grant_keeper_limited_pool(CampaignSave& save, const PackData& pack,
												LimitedRunState& run)
{
	KeeperPoolGrantResult result;
	// Defer granting until the gauntlet finishes so early abandons forfeit the ungranted pool.
	if (!run.is_keeper || run.pool_granted_to_collection || !run.finished)
	{
		return result;
	}
	run.pool_granted_to_collection = true;
	const int max_copies = std::max(1, pack.max_copies_per_card);
	for (const std::string& cid : run.player_pool)
	{
		const rules::CardDef* card = find_card(pack, cid);
		if (card == nullptr || card->is_token || is_unlimited_land(*card))
		{
			continue;
		}
		int& owned = save.collection[card->id];
		if (owned < max_copies)
		{
			++owned;
			++result.cards_added;
		}
		else
		{
			const int coins = duplicate_refund_amount(pack, card->rarity);
			const int shards = shard_refund_for_rarity(pack, card->rarity);
			add_saturated(save.currency, coins);
			add_saturated(save.crafting_shards, shards);
			result.duplicates_converted += 1;
			add_saturated(result.currency_refunded, coins);
			add_saturated(result.shards_refunded, shards);
		}
	}
	return result;
}

LimitedExportResult export_limited_deck_to_slot(CampaignSave& save, const PackData& pack,
												const LimitedRunState& run, std::size_t slot_index,
												std::string deck_name)
{
	LimitedExportResult result;
	if (slot_index >= max_custom_deck_slots)
	{
		result.error = "Invalid deck slot index.";
		return result;
	}
	if (save.custom_decks.size() < max_custom_deck_slots)
	{
		save.custom_decks.resize(max_custom_deck_slots);
	}
	CustomDeck& slot = save.custom_decks[slot_index];
	if (deck_name.empty())
	{
		deck_name =
			std::string("Limited ") + (run.format == LimitedFormat::draft ? "Draft" : "Sealed");
	}
	slot.name = std::move(deck_name);
	slot.entries = sanitize_deck_entries(run.player_deck, pack);
	slot.sideboard.clear();

	std::map<std::string, int> needed;
	int total = 0;
	for (const DeckEntry& entry : slot.entries)
	{
		total += entry.count;
		const rules::CardDef* card = find_card(pack, entry.card_id);
		if (card != nullptr && !card->is_token && !is_unlimited_land(*card))
		{
			needed[entry.card_id] += entry.count;
		}
	}
	int missing = 0;
	for (const auto& [cid, req] : needed)
	{
		const int owned = owned_card_count(save, pack, cid);
		if (req > owned)
		{
			missing += (req - owned);
		}
	}
	result.ok = true;
	result.slot_index = slot_index;
	result.total_cards = total;
	result.missing_cards = missing;
	return result;
}

std::vector<std::pair<const RivalArcDef*, const RivalStageDef*>>
active_rival_stages_in_club(const CampaignSave& save, const PackData& pack,
							std::string_view club_id)
{
	std::vector<std::pair<const RivalArcDef*, const RivalStageDef*>> active;
	const int badges = earned_regular_badge_count(save, pack);
	for (const RivalArcDef& arc : pack.rival_arcs)
	{
		int stage_idx = 0;
		int highest_won = -1;
		if (const auto it = save.rival_stage_progress.find(arc.id);
			it != save.rival_stage_progress.end())
		{
			stage_idx = it->second.current_stage;
			highest_won = it->second.highest_stage_won;
		}
		if (stage_idx < 0 || static_cast<std::size_t>(stage_idx) >= arc.stages.size())
		{
			continue;
		}
		for (int i = stage_idx; static_cast<std::size_t>(i) < arc.stages.size(); ++i)
		{
			const RivalStageDef& stage = arc.stages[static_cast<std::size_t>(i)];
			if (stage.required_prev_stage_won && i > 0 && highest_won < i - 1)
			{
				break;
			}
			if (stage.club_id == club_id && badges >= stage.min_badges)
			{
				active.emplace_back(&arc, &stage);
				break;
			}
		}
	}
	return active;
}

DuelRewardSummary apply_rival_duel_result(CampaignSave& save, const PackData& pack,
										  std::string_view rival_id, int outcome,
										  const DuelTelemetry& telemetry)
{
	DuelRewardSummary summary;
	add_saturated(save.total_damage_dealt, std::max(0, telemetry.damage_dealt));
	add_saturated(save.total_spells_cast, std::max(0, telemetry.spells_cast));
	add_saturated(save.total_creatures_summoned, std::max(0, telemetry.creatures_summoned));

	const RivalArcDef* arc = find_rival_arc(pack, rival_id);
	if (outcome == 0)
	{
		inc_saturated(save.draws);
		return summary;
	}
	const bool substantive_activity = has_substantive_duel_activity(telemetry);
	if (outcome > 0 || substantive_activity)
	{
		advance_shop_rotation_after_duel(save, pack);
	}

	if (arc == nullptr)
	{
		if (outcome < 0)
		{
			inc_saturated(save.losses);
			save.current_win_streak = 0;
		}
		else
		{
			inc_saturated(save.wins);
			inc_saturated(save.current_win_streak);
			save.best_win_streak = std::max(save.best_win_streak, save.current_win_streak);
		}
		return summary;
	}

	RivalProgress& prog = save.rival_stage_progress[arc->id];
	if (outcome < 0)
	{
		inc_saturated(save.losses);
		save.current_win_streak = 0;
		inc_saturated(prog.losses);
		prog.last_match_lost = true;
		if (save.casual_assist && is_campaign_duel_telemetry(telemetry) && substantive_activity)
		{
			summary.currency_earned = casual_assist_consolation_currency;
			add_saturated(save.currency, summary.currency_earned);
		}
		return summary;
	}

	inc_saturated(save.wins);
	inc_saturated(save.current_win_streak);
	save.best_win_streak = std::max(save.best_win_streak, save.current_win_streak);
	inc_saturated(prog.wins);
	prog.last_match_lost = false;

	int fought_idx = prog.current_stage;
	if (!telemetry.club_id.empty() && fought_idx >= 0 &&
		static_cast<std::size_t>(fought_idx) < arc->stages.size())
	{
		const int badges = earned_regular_badge_count(save, pack);
		for (int i = fought_idx; static_cast<std::size_t>(i) < arc->stages.size(); ++i)
		{
			const RivalStageDef& candidate = arc->stages[static_cast<std::size_t>(i)];
			if (candidate.required_prev_stage_won && i > 0 && prog.highest_stage_won < i - 1)
			{
				break;
			}
			if (candidate.club_id == telemetry.club_id && badges >= candidate.min_badges)
			{
				fought_idx = i;
				break;
			}
		}
	}
	if (fought_idx >= 0 && static_cast<std::size_t>(fought_idx) < arc->stages.size())
	{
		const RivalStageDef& stage = arc->stages[static_cast<std::size_t>(fought_idx)];
		summary.currency_earned = std::max(0, stage.reward_currency);
		add_saturated(save.currency, summary.currency_earned);
		if (prog.highest_stage_won < fought_idx)
		{
			summary.first_npc_win = true;
			prog.highest_stage_won = fought_idx;
			if (!stage.reward_booster_id.empty() &&
				save.pending_bonus_boosters.size() < max_pending_bonus_boosters)
			{
				save.pending_bonus_boosters.push_back(stage.reward_booster_id);
				summary.bonus_booster_id = stage.reward_booster_id;
			}
		}
		prog.current_stage = std::max(prog.current_stage, fought_idx + 1);
	}
	return summary;
}

DialogueContext build_dialogue_context(const CampaignSave& save, const PackData& pack,
									   std::string_view club_id, std::string_view npc_id,
									   bool rematch_mode, bool lost_last_match) noexcept
{
	DialogueContext ctx;
	ctx.defeated_once = is_npc_defeated(save, npc_id);
	ctx.lost_last_match = lost_last_match;
	ctx.club_badge_earned = has_club_badge(save, club_id);
	ctx.champion_defeated = save.champion_defeated;
	ctx.rematch_mode = rematch_mode;
	const int badges = earned_regular_badge_count(save, pack);
	for (const QuestDef& quest : pack.quests)
	{
		if (badges < quest.required_badges)
		{
			continue;
		}
		if (!quest.prerequisite_quest_id.empty() &&
			!contains_string(save.completed_quest_ids, quest.prerequisite_quest_id))
		{
			continue;
		}
		if (!quest.requires_story_flag.empty() && !has_story_flag(save, quest.requires_story_flag))
		{
			continue;
		}
		if (is_quest_exclusive_blocked(save, pack, quest))
		{
			continue;
		}
		if (!contains_string(save.completed_quest_ids, quest.id) &&
			((!quest.club_id.empty() && quest.club_id == club_id) ||
			 (!quest.objective.npc_id.empty() && quest.objective.npc_id == npc_id)))
		{
			ctx.has_active_quest = true;
			break;
		}
	}
	return ctx;
}

DeckValidationResult validate_custom_deck(const CustomDeck& deck, const CampaignSave& save,
										  const PackData& pack)
{
	DeckValidationResult result;
	const std::int64_t max_int = static_cast<std::int64_t>(std::numeric_limits<int>::max());
	const std::int64_t max_deck_cards =
		static_cast<std::int64_t>(std::max(0, max_total_deck_cards(pack)));
	const std::int64_t max_sb_cards = static_cast<std::int64_t>(max_sideboard_cards);
	std::map<std::string, std::int64_t> counts;
	std::int64_t total_cards = 0;
	std::int64_t sideboard_cards = 0;

	for (const DeckEntry& entry : deck.entries)
	{
		if (entry.count < 1)
		{
			result.total_cards = static_cast<int>(std::min(total_cards, max_int));
			result.error = "Card '" + entry.card_id + "' count must be at least 1.";
			return result;
		}
		const rules::CardDef* card = find_card(pack, entry.card_id);
		if (card == nullptr)
		{
			result.total_cards = static_cast<int>(std::min(total_cards, max_int));
			result.error = "Unknown card '" + entry.card_id + "'.";
			return result;
		}
		if (card->is_token)
		{
			result.total_cards = static_cast<int>(std::min(total_cards, max_int));
			result.error = "Token card '" + card->name + "' cannot be added to a deck.";
			return result;
		}
		std::int64_t& card_count = counts[entry.card_id];
		card_count = saturating_add_i64(card_count, static_cast<std::int64_t>(entry.count));
		total_cards = saturating_add_i64(total_cards, static_cast<std::int64_t>(entry.count));
	}

	for (const DeckEntry& entry : deck.sideboard)
	{
		if (entry.count < 1)
		{
			result.total_cards = static_cast<int>(std::min(total_cards, max_int));
			result.sideboard_cards = static_cast<int>(std::min(sideboard_cards, max_int));
			result.error = "Sideboard card '" + entry.card_id + "' count must be at least 1.";
			return result;
		}
		const rules::CardDef* card = find_card(pack, entry.card_id);
		if (card == nullptr)
		{
			result.total_cards = static_cast<int>(std::min(total_cards, max_int));
			result.sideboard_cards = static_cast<int>(std::min(sideboard_cards, max_int));
			result.error = "Unknown sideboard card '" + entry.card_id + "'.";
			return result;
		}
		if (card->is_token)
		{
			result.total_cards = static_cast<int>(std::min(total_cards, max_int));
			result.sideboard_cards = static_cast<int>(std::min(sideboard_cards, max_int));
			result.error = "Token card '" + card->name + "' cannot be added to a sideboard.";
			return result;
		}
		std::int64_t& card_count = counts[entry.card_id];
		card_count = saturating_add_i64(card_count, static_cast<std::int64_t>(entry.count));
		sideboard_cards =
			saturating_add_i64(sideboard_cards, static_cast<std::int64_t>(entry.count));
	}

	result.total_cards = static_cast<int>(std::min(total_cards, max_int));
	result.sideboard_cards = static_cast<int>(std::min(sideboard_cards, max_int));
	if (sideboard_cards > max_sb_cards)
	{
		result.error = "Sideboard has " + std::to_string(result.sideboard_cards) +
					   " cards (maximum " + std::to_string(max_sideboard_cards) + ").";
		return result;
	}
	if (total_cards > max_deck_cards)
	{
		result.error = "Deck has " + std::to_string(result.total_cards) + " cards (maximum " +
					   std::to_string(max_total_deck_cards(pack)) + ").";
		return result;
	}

	const std::int64_t max_copies =
		static_cast<std::int64_t>(std::max(1, pack.max_copies_per_card));
	for (const auto& [card_id, count] : counts)
	{
		const rules::CardDef* card = find_card(pack, card_id);
		if (card == nullptr || card->is_token || is_unlimited_land(*card))
		{
			continue;
		}
		if (count > max_copies)
		{
			result.error = "Deck + sideboard has " + std::to_string(count) + " copies of '" +
						   card->name + "' (max " + std::to_string(max_copies) + ").";
			return result;
		}
		const std::int64_t owned = static_cast<std::int64_t>(owned_card_count(save, pack, card_id));
		if (count > owned)
		{
			result.error = "Deck + sideboard needs " + std::to_string(count) + " copies of '" +
						   card->name + "' (own " + std::to_string(owned) + ").";
			return result;
		}
	}

	if (total_cards < static_cast<std::int64_t>(pack.min_deck_size))
	{
		result.error = "Deck has " + std::to_string(result.total_cards) + " cards (minimum " +
					   std::to_string(pack.min_deck_size) + ").";
		return result;
	}

	result.valid = true;
	return result;
}

DeckStats compute_deck_stats(const CustomDeck& deck, const PackData& pack) noexcept
{
	DeckStats stats;
	for (const DeckEntry& entry : deck.sideboard)
	{
		if (entry.count > 0 && find_card(pack, entry.card_id) != nullptr)
		{
			stats.sideboard_cards += entry.count;
		}
	}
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

int auto_fill_lands(CustomDeck& deck, const CampaignSave& save, const PackData& pack)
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
	const int min_target =
		std::max(14, static_cast<int>(std::lround(static_cast<double>(pack.min_deck_size) * 0.40)));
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
		std::map<std::string, int> sideboard_counts;
		for (const DeckEntry& sb_entry : deck.sideboard)
		{
			if (sb_entry.count > 0)
			{
				add_saturated(sideboard_counts[sb_entry.card_id], sb_entry.count);
			}
		}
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
			const int sb_used = sideboard_counts[dual->id];
			const int copy_cap = std::min(owned_card_count(save, pack, dual->id),
										  std::max(0, pack.max_copies_per_card));
			const int allowed = std::max(0, copy_cap - sb_used);
			const int take = std::min(allowed, land_budget - placed);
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

	// Fill remainder proportionally with basic lands matching color pips (or all available basics
	// if colorless).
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
			const double share = (total_pips > 0) ? static_cast<double>(stats.color_pips[c]) /
														static_cast<double>(total_pips)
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
			deck.entries.push_back(DeckEntry{cid, count});
		}
	}
	return placed;
}

CustomDeck auto_build_constructed_deck(const CampaignSave& save, const PackData& pack,
									   const std::vector<rules::ManaColor>& preferred_colors,
									   std::string deck_name)
{
	CustomDeck deck;
	deck.name = deck_name.empty() ? "Auto Deck" : std::move(deck_name);
	const int max_copies = std::max(1, pack.max_copies_per_card);

	std::array<bool, rules::mana_color_count> allow_color{};
	for (const rules::ManaColor mc : preferred_colors)
	{
		allow_color[rules::color_index(mc)] = true;
	}

	std::vector<std::string> filtered_pool;
	std::vector<std::string> full_pool;
	std::size_t filtered_non_land_count = 0;
	std::size_t full_non_land_count = 0;
	for (const rules::CardDef& card : pack.cards)
	{
		if (card.is_token || is_unlimited_land(card))
		{
			continue;
		}
		const int copies = std::min(max_copies, owned_card_count(save, pack, card.id));
		if (copies <= 0)
		{
			continue;
		}
		full_pool.insert(full_pool.end(), static_cast<std::size_t>(copies), card.id);
		if (card.type != rules::CardType::land)
		{
			full_non_land_count += static_cast<std::size_t>(copies);
		}
		if (!preferred_colors.empty())
		{
			bool match = true;
			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				if (card.cost.colored[c] > 0 && !allow_color[c])
				{
					match = false;
					break;
				}
			}
			if (card.type == rules::CardType::land)
			{
				const auto colors = rules::card_mana_colors(card);
				match = !colors.empty();
				for (const rules::ManaColor mc : colors)
				{
					if (!allow_color[rules::color_index(mc)])
					{
						match = false;
						break;
					}
				}
			}
			if (match)
			{
				filtered_pool.insert(filtered_pool.end(), static_cast<std::size_t>(copies),
									 card.id);
				if (card.type != rules::CardType::land)
				{
					filtered_non_land_count += static_cast<std::size_t>(copies);
				}
			}
		}
	}

	const std::size_t min_non_land_target =
		static_cast<std::size_t>(std::max(1, pack.min_deck_size / 2));
	const bool use_filtered =
		!preferred_colors.empty() && filtered_non_land_count >= min_non_land_target;
	const std::size_t chosen_non_land_count =
		use_filtered ? filtered_non_land_count : full_non_land_count;
	if (chosen_non_land_count == 0)
	{
		return deck;
	}
	const std::vector<std::string>& chosen_pool = use_filtered ? filtered_pool : full_pool;
	deck.entries = build_ai_limited_deck(pack, chosen_pool);
	return deck;
}

std::vector<DeckUpgradeSuggestion> suggest_deck_upgrades(const CustomDeck& deck,
														 const CampaignSave& save,
														 const PackData& pack,
														 std::size_t max_suggestions)
{
	std::vector<DeckUpgradeSuggestion> suggestions;
	if (max_suggestions == 0)
	{
		return suggestions;
	}
	const DeckStats stats = compute_deck_stats(deck, pack);
	const int max_copies = std::max(1, pack.max_copies_per_card);

	std::map<std::string, int> used;
	std::vector<std::pair<const rules::CardDef*, int>> weak_non_lands;
	const rules::CardDef* replaceable_basic = nullptr;
	for (const DeckEntry& entry : deck.entries)
	{
		if (entry.count <= 0)
		{
			continue;
		}
		used[entry.card_id] += entry.count;
		const rules::CardDef* card = find_card(pack, entry.card_id);
		if (card == nullptr)
		{
			continue;
		}
		if (is_unlimited_land(*card) && replaceable_basic == nullptr)
		{
			replaceable_basic = card;
		}
		else if (card->type != rules::CardType::land)
		{
			weak_non_lands.emplace_back(card, heuristic_card_score(*card));
		}
	}
	for (const DeckEntry& entry : deck.sideboard)
	{
		if (entry.count > 0)
		{
			used[entry.card_id] += entry.count;
		}
	}
	rules::compact_sort(weak_non_lands.begin(), weak_non_lands.end(),
						[](const auto& a, const auto& b)
						{
							if (a.second != b.second)
								return a.second < b.second;
							return a.first->id < b.first->id;
						});

	std::vector<std::pair<const rules::CardDef*, int>> upgrade_candidates;
	for (const rules::CardDef& card : pack.cards)
	{
		if (card.is_token || is_unlimited_land(card))
		{
			continue;
		}
		const int owned = owned_card_count(save, pack, card.id);
		const int in_deck = used[card.id];
		if (in_deck >= std::min(owned, max_copies))
		{
			continue;
		}

		if (card.type == rules::CardType::land)
		{
			const auto produced = rules::card_mana_colors(card);
			if (produced.size() >= 2 && replaceable_basic != nullptr)
			{
				bool colors_match = true;
				for (const rules::ManaColor mc : produced)
				{
					if (stats.color_pips[rules::color_index(mc)] <= 0)
					{
						colors_match = false;
						break;
					}
				}
				if (colors_match)
				{
					DeckUpgradeSuggestion s;
					s.add_card_id = card.id;
					s.remove_card_id = replaceable_basic->id;
					s.score_delta = 30;
					s.reason = "Dual land improves mana fixing";
					suggestions.push_back(std::move(s));
				}
			}
			continue;
		}

		bool on_color = true;
		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			if (card.cost.colored[c] > 0 && stats.color_pips[c] <= 0)
			{
				on_color = false;
				break;
			}
		}
		if (!on_color)
		{
			continue;
		}

		const int add_score = heuristic_card_score(card);
		if (stats.total_cards < pack.min_deck_size)
		{
			DeckUpgradeSuggestion s;
			s.add_card_id = card.id;
			s.score_delta = add_score;
			s.reason = "Owned on-color card helps reach minimum deck size";
			suggestions.push_back(std::move(s));
		}
		else
		{
			upgrade_candidates.emplace_back(&card, add_score);
		}
	}

	rules::compact_sort(upgrade_candidates.begin(), upgrade_candidates.end(),
						[](const auto& a, const auto& b)
						{
							if (a.second != b.second)
								return a.second > b.second;
							return a.first->id < b.first->id;
						});
	std::size_t weak_idx = 0;
	for (const auto& [cand, add_score] : upgrade_candidates)
	{
		if (weak_idx >= weak_non_lands.size() || add_score <= weak_non_lands[weak_idx].second)
		{
			break;
		}
		DeckUpgradeSuggestion s;
		s.add_card_id = cand->id;
		s.remove_card_id = weak_non_lands[weak_idx].first->id;
		s.score_delta = add_score - weak_non_lands[weak_idx].second;
		s.reason = "Stronger owned on-color upgrade";
		suggestions.push_back(std::move(s));
		++weak_idx;
	}

	rules::compact_sort(suggestions.begin(), suggestions.end(),
						[](const DeckUpgradeSuggestion& a, const DeckUpgradeSuggestion& b)
						{
							if (a.score_delta != b.score_delta)
								return a.score_delta > b.score_delta;
							return a.add_card_id < b.add_card_id;
						});
	if (suggestions.size() > max_suggestions)
	{
		suggestions.resize(max_suggestions);
	}
	return suggestions;
}

std::vector<std::string> resolve_active_player_deck(const CampaignSave& save, const PackData& pack,
													std::string* out_name)
{
	if (save.active_deck_slot >= 0 &&
		static_cast<std::size_t>(save.active_deck_slot) < save.custom_decks.size())
	{
		const CustomDeck& custom =
			save.custom_decks[static_cast<std::size_t>(save.active_deck_slot)];
		const DeckValidationResult check = validate_custom_deck(custom, save, pack);
		if (check.valid)
		{
			if (out_name != nullptr)
			{
				*out_name = custom.name;
			}
			return expand_entries(custom.entries,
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

int mark_puzzle_solved(CampaignSave& save, const PackData& pack, std::string_view puzzle_id)
{
	return mark_puzzle_solved(save, pack, puzzle_id, -1);
}

int mark_puzzle_solved(CampaignSave& save, const PackData& pack, std::string_view puzzle_id,
					   int action_count)
{
	const PuzzleDef* puzzle = find_puzzle(pack, puzzle_id);
	if (puzzle == nullptr)
	{
		return 0;
	}
	if (action_count >= 0)
	{
		auto it = save.puzzle_best_actions.find(puzzle->id);
		if (it == save.puzzle_best_actions.end() || action_count < it->second)
		{
			save.puzzle_best_actions[puzzle->id] = action_count;
		}
	}
	if (is_puzzle_solved(save, puzzle_id))
	{
		return 0;
	}
	save.solved_puzzle_ids.emplace_back(puzzle_id);
	const int reward = std::max(0, puzzle->reward_currency);
	add_saturated(save.currency, reward);
	return reward;
}

bool is_puzzle_par_achieved(const CampaignSave& save, const PackData& pack,
							std::string_view puzzle_id) noexcept
{
	const PuzzleDef* puzzle = find_puzzle(pack, puzzle_id);
	if (puzzle == nullptr || puzzle->par_actions <= 0)
	{
		return false;
	}
	const auto it = save.puzzle_best_actions.find(puzzle->id);
	return it != save.puzzle_best_actions.end() && it->second >= 0 &&
		   it->second <= puzzle->par_actions;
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

bool is_club_unlocked(const CampaignSave& save, const PackData& pack,
					  std::string_view club_id) noexcept
{
	const ClubDef* club = find_club(pack, club_id);
	if (club == nullptr)
	{
		return false;
	}
	return earned_regular_badge_count(save, pack) >= club->required_badges;
}

bool is_npc_unlocked(const CampaignSave& save, const PackData& pack, std::string_view club_id,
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
	// Secret duel gate: if any pack quest unlocks this NPC, require completion.
	for (const QuestDef& quest : pack.quests)
	{
		if (!quest.unlocks_npc_id.empty() && quest.unlocks_npc_id == npc_id &&
			!contains_string(save.completed_quest_ids, quest.id))
		{
			return false;
		}
	}

	// Additional unlock_condition gate for secret rivals/challengers.
	if (npc->unlock_condition.has_value() && npc->unlock_condition->has_requirements() &&
		!check_npc_unlock_condition(save, pack, *npc->unlock_condition))
	{
		return false;
	}

	switch (npc->role)
	{
	case NpcRole::member:
	case NpcRole::rival:
		return true;
	case NpcRole::leader:
		for (const NpcDef& other : club->npcs)
		{
			if (is_optional_gated_npc(pack, other))
			{
				continue;
			}
			if (other.role == NpcRole::member && !is_npc_defeated(save, other.id))
			{
				return false;
			}
		}
		return true;
	case NpcRole::champion:
		for (const NpcDef& other : club->npcs)
		{
			if (is_optional_gated_npc(pack, other))
			{
				continue;
			}
			if (other.role != NpcRole::champion && !is_npc_defeated(save, other.id))
			{
				return false;
			}
		}
		return true;
	}
	return false;
}

bool is_npc_visible(const CampaignSave& save, const PackData& pack, std::string_view club_id,
					std::string_view npc_id) noexcept
{
	const ClubDef* club = find_club(pack, club_id);
	if (club == nullptr)
	{
		return false;
	}
	const NpcDef* npc = find_npc(*club, npc_id);
	if (npc == nullptr)
	{
		return false;
	}
	if (npc->unlock_condition.has_value() && npc->unlock_condition->hidden_until_unlocked &&
		!is_npc_unlocked(save, pack, club_id, npc_id))
	{
		return false;
	}
	return true;
}

bool check_npc_unlock_condition(const CampaignSave& save, const PackData& pack,
								const NpcUnlockCondition& cond) noexcept
{
	if (earned_regular_badge_count(save, pack) < cond.min_badges)
	{
		return false;
	}
	if (cond.require_champion && !save.champion_defeated)
	{
		return false;
	}
	if (save.tournaments_won < cond.min_tournaments_won)
	{
		return false;
	}
	if (save.best_win_streak < cond.min_win_streak)
	{
		return false;
	}
	if (cond.min_collection_pct > 0)
	{
		const int total = collection_total_unique(pack);
		const int pct = (total > 0) ? (collection_unique_owned(save, pack) * 100) / total : 0;
		if (pct < cond.min_collection_pct)
		{
			return false;
		}
	}
	return true;
}

std::vector<std::string> refresh_unlocked_secret_npcs(CampaignSave& save, const PackData& pack)
{
	std::vector<std::string> newly_unlocked;
	for (const ClubDef& club : pack.clubs)
	{
		for (const NpcDef& npc : club.npcs)
		{
			if (!is_optional_gated_npc(pack, npc))
			{
				continue;
			}
			if (contains_string(save.unlocked_secret_npc_ids, npc.id))
			{
				continue;
			}
			if (is_npc_unlocked(save, pack, club.id, npc.id))
			{
				save.unlocked_secret_npc_ids.push_back(npc.id);
				newly_unlocked.push_back(npc.id);
			}
		}
	}
	return newly_unlocked;
}

bool can_enter_master_league(const CampaignSave& save) noexcept
{
	return save.champion_defeated && save.master_league_tier < k_max_master_league_tier;
}

bool can_advance_master_league(const CampaignSave& save, const PackData& pack) noexcept
{
	if (!can_enter_master_league(save))
	{
		return false;
	}
	if (save.master_league_tier > 0)
	{
		int eligible_clubs = 0;
		for (const ClubDef& club : pack.clubs)
		{
			if (club.npcs.empty())
			{
				continue;
			}
			++eligible_clubs;
			if (!has_ng_plus_badge(save, club.id))
			{
				return false;
			}
		}
		if (eligible_clubs == 0)
		{
			return false;
		}
	}
	return true;
}

bool enter_master_league(CampaignSave& save, const PackData& pack)
{
	if (!can_advance_master_league(save, pack))
	{
		return false;
	}
	++save.master_league_tier;
	save.ng_plus_badge_club_ids.clear();
	return true;
}

bool has_ng_plus_badge(const CampaignSave& save, std::string_view club_id) noexcept
{
	return contains_string(save.ng_plus_badge_club_ids, club_id);
}

TitleDefenseChallenger current_title_defense_challenger(const CampaignSave& save,
														const PackData& pack)
{
	TitleDefenseChallenger challenger;
	std::vector<std::pair<const ClubDef*, const NpcDef*>> pool;
	for (const ClubDef& club : pack.clubs)
	{
		for (const NpcDef& npc : club.npcs)
		{
			if ((npc.role == NpcRole::leader || npc.role == NpcRole::champion ||
				 npc.role == NpcRole::rival) &&
				is_npc_unlocked(save, pack, club.id, npc.id))
			{
				pool.emplace_back(&club, &npc);
			}
		}
	}
	if (pool.empty())
	{
		for (const ClubDef& club : pack.clubs)
		{
			for (const NpcDef& npc : club.npcs)
			{
				if (is_npc_unlocked(save, pack, club.id, npc.id))
				{
					pool.emplace_back(&club, &npc);
				}
			}
		}
	}
	if (pool.empty())
	{
		for (const ClubDef& club : pack.clubs)
		{
			for (const NpcDef& npc : club.npcs)
			{
				if (!is_optional_gated_npc(pack, npc))
				{
					pool.emplace_back(&club, &npc);
				}
			}
		}
	}
	if (pool.empty())
	{
		return challenger;
	}

	constexpr std::uint64_t k_title_defense_base_seed = 0xD1B54A32D192ED03ULL;
	std::uint64_t seed =
		k_title_defense_base_seed ^
		(static_cast<std::uint64_t>(std::max(0, save.title_defenses)) * 0x9e3779b97f4a7c15ULL) ^
		(static_cast<std::uint64_t>(std::max(0, save.master_league_tier)) * 0xbf58476d1ce4e5b9ULL);
	const std::size_t idx = static_cast<std::size_t>(next_rand(seed) % pool.size());
	const auto [club, npc] = pool[idx];
	const int tier = std::clamp(save.master_league_tier, 1, k_max_master_league_tier);
	const int reward_tier = std::min(tier, k_max_title_defense_reward_tier);
	const std::int64_t raw_reward = 250LL + static_cast<std::int64_t>(reward_tier) * 50LL;

	challenger.club_id = club->id;
	challenger.npc_id = npc->id;
	challenger.name = npc->name;
	challenger.title = "Title Challenger";
	challenger.portrait = npc->portrait;
	challenger.deck_id = std::string(effective_npc_deck_id(*npc, true, tier));
	challenger.ai_tier = effective_npc_ai_tier(0, *npc, true, save.casual_assist, tier);
	challenger.modifiers = effective_club_modifiers(*club, tier);
	challenger.reward_currency = static_cast<int>(std::clamp<std::int64_t>(
		raw_reward, 0LL, static_cast<std::int64_t>(std::numeric_limits<int>::max())));

	const BoosterDef* reward_booster = pick_highest_tier_reward_booster(save, pack);
	if (reward_booster != nullptr)
	{
		challenger.reward_booster_id = reward_booster->id;
	}
	return challenger;
}

DuelRewardSummary apply_title_defense_result(CampaignSave& save, const PackData& pack, int outcome,
											 const DuelTelemetry& telemetry)
{
	DuelRewardSummary summary;
	add_saturated(save.total_damage_dealt, std::max(0, telemetry.damage_dealt));
	add_saturated(save.total_spells_cast, std::max(0, telemetry.spells_cast));
	add_saturated(save.total_creatures_summoned, std::max(0, telemetry.creatures_summoned));

	if (outcome == 0)
	{
		inc_saturated(save.draws);
		return summary;
	}
	if (outcome > 0 || has_substantive_duel_activity(telemetry))
	{
		advance_shop_rotation_after_duel(save, pack);
	}

	if (outcome < 0)
	{
		inc_saturated(save.losses);
		save.current_win_streak = 0;
		return summary;
	}

	const TitleDefenseChallenger challenger = current_title_defense_challenger(save, pack);
	inc_saturated(save.wins);
	inc_saturated(save.current_win_streak);
	save.best_win_streak = std::max(save.best_win_streak, save.current_win_streak);
	inc_saturated(save.title_defenses);

	summary.currency_earned = std::max(0, challenger.reward_currency);
	add_saturated(save.currency, summary.currency_earned);
	if (!challenger.reward_booster_id.empty() &&
		save.pending_bonus_boosters.size() < max_pending_bonus_boosters)
	{
		save.pending_bonus_boosters.push_back(challenger.reward_booster_id);
		summary.bonus_booster_id = challenger.reward_booster_id;
	}
	return summary;
}

bool is_lesson_completed(const CampaignSave& save, std::string_view lesson_id) noexcept
{
	return contains_string(save.completed_lesson_ids, lesson_id);
}

int mark_lesson_completed(CampaignSave& save, std::string_view lesson_id)
{
	const LessonDef* lesson = find_lesson(lesson_id);
	if (lesson == nullptr || is_lesson_completed(save, lesson_id))
	{
		return 0;
	}
	save.completed_lesson_ids.push_back(lesson->id);
	const int reward = std::max(0, lesson->reward_currency);
	add_saturated(save.currency, reward);
	return reward;
}

std::uint64_t current_trader_rotation_seed(const CampaignSave& save) noexcept
{
	// Rotate only on wins so Turn-1 concedes cannot cycle Trader Vex offers.
	const std::uint64_t total_wins = static_cast<std::uint64_t>(std::max(0, save.wins));
	const std::uint64_t cycle = total_wins / 2ULL;
	constexpr std::uint64_t k_trader_base_seed = 0x94D049BB133111EBULL;
	std::uint64_t s = k_trader_base_seed ^ (cycle * 0x9e3779b97f4a7c15ULL);
	return next_rand(s);
}

HubTraderOffer current_hub_trader_offer(const CampaignSave& save, const PackData& pack)
{
	HubTraderOffer offer;
	offer.seed = current_trader_rotation_seed(save);
	if (save.trader_last_swap_seed == offer.seed)
	{
		return offer;
	}

	const int max_copies = std::max(1, pack.max_copies_per_card);
	const auto rarity_idx = [](rules::CardRarity rarity) noexcept -> std::size_t
	{
		switch (rarity)
		{
		case rules::CardRarity::common:
			return 0;
		case rules::CardRarity::uncommon:
			return 1;
		case rules::CardRarity::rare:
			return 2;
		}
		return 0;
	};
	std::array<int, 3> needed_count_by_rarity{};
	std::array<std::string_view, 3> sole_needed_id_by_rarity{};
	for (const rules::CardDef& card : pack.cards)
	{
		if (card.is_token || is_unlimited_land(card))
		{
			continue;
		}
		if (owned_card_count(save, pack, card.id) < max_copies)
		{
			const std::size_t idx = rarity_idx(card.rarity);
			if (needed_count_by_rarity[idx] == 0)
			{
				sole_needed_id_by_rarity[idx] = card.id;
			}
			++needed_count_by_rarity[idx];
		}
	}

	std::vector<const rules::CardDef*> duplicates;
	for (const auto& [cid, count] : save.collection)
	{
		if (count < 2)
		{
			continue;
		}
		const rules::CardDef* card = find_card(pack, cid);
		if (card == nullptr || card->is_token || is_unlimited_land(*card))
		{
			continue;
		}
		const std::size_t r_idx = rarity_idx(card->rarity);
		const bool has_target =
			needed_count_by_rarity[r_idx] > 1 ||
			(needed_count_by_rarity[r_idx] == 1 && sole_needed_id_by_rarity[r_idx] != card->id);
		if (has_target)
		{
			duplicates.push_back(card);
		}
	}
	if (duplicates.empty())
	{
		return offer;
	}

	const rules::CardDef* give = nullptr;
	std::uint64_t best_give_score = 0;
	for (const rules::CardDef* card : duplicates)
	{
		const std::uint64_t score = rendezvous_score(offer.seed, card->id);
		if (give == nullptr || score > best_give_score ||
			(score == best_give_score && card->id < give->id))
		{
			give = card;
			best_give_score = score;
		}
	}

	std::vector<const rules::CardDef*> unowned_same_rarity;
	std::vector<const rules::CardDef*> needed_same_rarity;
	for (const rules::CardDef& card : pack.cards)
	{
		if (card.is_token || is_unlimited_land(card) || card.id == give->id ||
			card.rarity != give->rarity)
		{
			continue;
		}
		const int owned = owned_card_count(save, pack, card.id);
		if (owned == 0)
		{
			unowned_same_rarity.push_back(&card);
		}
		if (owned < max_copies)
		{
			needed_same_rarity.push_back(&card);
		}
	}

	const auto& targets = unowned_same_rarity.empty() ? needed_same_rarity : unowned_same_rarity;
	if (targets.empty())
	{
		return offer;
	}

	const rules::CardDef* receive = nullptr;
	std::uint64_t best_recv_score = 0;
	for (const rules::CardDef* card : targets)
	{
		const std::uint64_t score = rendezvous_score(offer.seed, give->id, card->id);
		if (receive == nullptr || score > best_recv_score ||
			(score == best_recv_score && card->id < receive->id))
		{
			receive = card;
			best_recv_score = score;
		}
	}
	offer.give_card_id = give->id;
	offer.receive_card_id = receive->id;
	offer.give_count = 1;
	offer.receive_count = 1;
	switch (give->rarity)
	{
	case rules::CardRarity::common:
		offer.coin_fee = 10;
		break;
	case rules::CardRarity::uncommon:
		offer.coin_fee = 25;
		break;
	case rules::CardRarity::rare:
		offer.coin_fee = 50;
		break;
	}
	offer.available = (save.currency >= offer.coin_fee);
	return offer;
}

bool execute_hub_trader_swap(CampaignSave& save, const PackData& pack)
{
	const HubTraderOffer offer = current_hub_trader_offer(save, pack);
	if (!offer.available || offer.give_card_id.empty() || offer.receive_card_id.empty())
	{
		return false;
	}
	const auto it = save.collection.find(offer.give_card_id);
	if (it == save.collection.end() || it->second < offer.give_count + 1)
	{
		return false;
	}
	if (save.currency < offer.coin_fee)
	{
		return false;
	}
	save.currency -= offer.coin_fee;
	it->second -= offer.give_count;
	save.collection[offer.receive_card_id] =
		std::min(std::max(1, pack.max_copies_per_card),
				 save.collection[offer.receive_card_id] + offer.receive_count);
	save.trader_last_swap_seed = offer.seed;
	return true;
}

std::vector<HubVisitorDef> build_hub_visitors(const CampaignSave& save, const PackData& pack)
{
	std::vector<HubVisitorDef> visitors;

	// Visitor 1: Club Scout — dynamic next-goal hint based on campaign progress.
	HubVisitorDef scout;
	scout.id = "hub_scout";
	scout.kind = HubVisitorKind::club_scout;
	scout.name = "Scout Mina";
	scout.title = "Club Scout";
	scout.x = 1;
	scout.y = 6;
	scout.facing = FacingDirection::right;
	scout.greeting = "Need a lead on your next challenge?";

	const int claimable = claimable_bounty_count(save.active_bounties);
	const ClubDef* next_club = nullptr;
	for (const ClubDef& club : pack.clubs)
	{
		if (!club.is_champion && !has_club_badge(save, club.id) &&
			is_club_unlocked(save, pack, club.id))
		{
			next_club = &club;
			break;
		}
	}

	const ClubDef* champion_club = nullptr;
	for (const ClubDef& club : pack.clubs)
	{
		if (club.is_champion)
		{
			champion_club = &club;
			break;
		}
	}
	const std::string champ_name = (champion_club != nullptr && !champion_club->name.empty())
									   ? champion_club->name
									   : "the Champion Hall";

	if (claimable > 0)
	{
		scout.tip_line = "You have " + std::to_string(claimable) +
						 " completed bounties ready to claim at the board!";
	}
	else if (save.champion_defeated && save.master_league_tier == 0)
	{
		scout.tip_line =
			"The Champion fell! Master League is open at the " + champ_name + " plinth.";
	}
	else if (next_club != nullptr)
	{
		scout.tip_line = "Try challenging " + next_club->name + " next to earn the " +
						 next_club->badge_name + ".";
	}
	else if (!save.champion_defeated && is_champion_unlocked(save, pack))
	{
		scout.tip_line = "All club badges earned! Step into " + champ_name + ".";
	}
	else if (save.completed_lesson_ids.size() < all_lessons().size())
	{
		scout.tip_line = "Check the Lesson Academy on the title screen to sharpen skills.";
	}
	else
	{
		scout.tip_line = "Defend your title or climb a Daily Cup for rare packs!";
	}
	visitors.push_back(std::move(scout));

	// Visitor 2: Rotating Card Trader — duplicate swap offer driven by rotation seed.
	HubVisitorDef trader;
	trader.id = "hub_trader";
	trader.kind = HubVisitorKind::card_trader;
	trader.name = "Trader Vex";
	trader.title = "Card Trader";
	trader.x = 7;
	trader.y = 6;
	trader.facing = FacingDirection::left;
	trader.greeting = "Got spare duplicates? I trade fresh pulls every two wins.";

	const HubTraderOffer offer = current_hub_trader_offer(save, pack);
	if (!offer.give_card_id.empty() && !offer.receive_card_id.empty())
	{
		const rules::CardDef* give_card = find_card(pack, offer.give_card_id);
		const rules::CardDef* recv_card = find_card(pack, offer.receive_card_id);
		const std::string give_name = give_card ? give_card->name : offer.give_card_id;
		const std::string recv_name = recv_card ? recv_card->name : offer.receive_card_id;
		const std::string currency_label =
			pack.currency_name.empty() ? "Coins" : pack.currency_name;
		trader.tip_line = "Swap 1 " + give_name + " + " + std::to_string(offer.coin_fee) + " " +
						  currency_label + " for " + recv_name + ".";
	}
	else if (save.trader_last_swap_seed == offer.seed)
	{
		const int wins_needed = 2 - (std::max(0, save.wins) % 2);
		trader.tip_line = (wins_needed == 1)
							  ? "We already traded this rotation. Win 1 more duel for a new deal!"
							  : "We already traded this rotation. Win 2 duels for a new deal!";
	}
	else
	{
		trader.tip_line = "Bring duplicate non-land cards when you want to trade up.";
	}
	visitors.push_back(std::move(trader));

	return visitors;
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

bool is_booster_unlocked(const CampaignSave& save, const PackData& pack,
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
	std::int64_t total =
		static_cast<std::int64_t>(booster.price) * static_cast<std::int64_t>(count);
	if (count >= bulk_booster_discount_count)
	{
		total = (total * static_cast<std::int64_t>(100 - bulk_booster_discount_percent) + 50) / 100;
	}
	const std::int64_t max_int = static_cast<std::int64_t>(std::numeric_limits<int>::max());
	return static_cast<int>(std::clamp<std::int64_t>(total, 0, max_int));
}

std::optional<BoosterOpenResult> open_booster(CampaignSave& save, const PackData& pack,
											  std::string_view booster_id, std::uint64_t seed,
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

std::optional<BoosterOpenResult> open_boosters_bulk(CampaignSave& save, const PackData& pack,
													std::string_view booster_id, int count,
													std::uint64_t seed, bool spend_currency)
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
	combined.booster_name =
		(count == 1) ? booster->name : (booster->name + " x" + std::to_string(count));

	std::uint64_t seed_state = seed;
	for (int i = 0; i < count; ++i)
	{
		const std::uint64_t pack_seed = (i == 0 && count == 1) ? seed : next_rand(seed_state);
		open_booster_into(save, pack, *booster, pools, pack_seed, combined);
	}
	return combined;
}

int effective_npc_reward(int base_reward, bool rematch_mode, int master_league_tier) noexcept
{
	const std::int64_t base = static_cast<std::int64_t>(std::max(0, base_reward));
	const std::int64_t scaled =
		(master_league_tier > 0) ? (base * 3LL) / 2LL : (rematch_mode ? (base * 5LL) / 4LL : base);
	return static_cast<int>(std::clamp<std::int64_t>(
		scaled, 0LL, static_cast<std::int64_t>(std::numeric_limits<int>::max())));
}

DuelRewardSummary apply_duel_result(CampaignSave& save, const PackData& pack,
									std::string_view club_id, std::string_view npc_id, int outcome)
{
	return apply_duel_result(save, pack, club_id, npc_id, outcome, false, DuelTelemetry{});
}

DuelRewardSummary apply_duel_result(CampaignSave& save, const PackData& pack,
									std::string_view club_id, std::string_view npc_id, int outcome,
									bool rematch_mode, const DuelTelemetry& telemetry)
{
	DuelRewardSummary summary;
	add_saturated(save.total_damage_dealt, std::max(0, telemetry.damage_dealt));
	add_saturated(save.total_spells_cast, std::max(0, telemetry.spells_cast));
	add_saturated(save.total_creatures_summoned, std::max(0, telemetry.creatures_summoned));

	if (outcome < 0)
	{
		inc_saturated(save.losses);
		save.current_win_streak = 0;
		const bool substantive_activity = has_substantive_duel_activity(telemetry);
		if (substantive_activity)
		{
			advance_shop_rotation_after_duel(save, pack);
		}
		if (save.casual_assist && is_campaign_duel_telemetry(telemetry) && substantive_activity)
		{
			const ClubDef* club = find_club(pack, club_id);
			if (club != nullptr && find_npc(*club, npc_id) != nullptr)
			{
				summary.currency_earned = casual_assist_consolation_currency;
				add_saturated(save.currency, summary.currency_earned);
			}
		}
		return summary;
	}
	if (outcome == 0)
	{
		inc_saturated(save.draws);
		return summary;
	}

	advance_shop_rotation_after_duel(save, pack);
	inc_saturated(save.wins);
	inc_saturated(save.current_win_streak);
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

	summary.currency_earned =
		effective_npc_reward(npc->reward_currency, rematch_mode, save.master_league_tier);
	add_saturated(save.currency, summary.currency_earned);

	if (rematch_mode && !contains_string(save.rematch_defeated_npc_ids, npc_id))
	{
		save.rematch_defeated_npc_ids.emplace_back(npc_id);
	}

	if (!is_npc_defeated(save, npc_id))
	{
		save.defeated_npc_ids.emplace_back(npc_id);
		summary.first_npc_win = true;
		if (!npc->reward_booster_id.empty() &&
			save.pending_bonus_boosters.size() < max_pending_bonus_boosters)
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

	if (!club->npcs.empty() && !has_club_badge(save, club->id) &&
		club_badge_requirements_met(save, pack, *club))
	{
		save.earned_badge_club_ids.push_back(club->id);
		summary.new_badge_name = club->badge_name;
	}

	if (save.master_league_tier > 0 && !has_ng_plus_badge(save, club->id))
	{
		bool has_champion = false;
		bool has_leader = false;
		for (const NpcDef& member : club->npcs)
		{
			if (is_optional_gated_npc(pack, member))
			{
				continue;
			}
			if (member.role == NpcRole::champion)
			{
				has_champion = true;
			}
			else if (member.role == NpcRole::leader)
			{
				has_leader = true;
			}
		}
		bool earns_ng_badge = false;
		if (has_champion)
		{
			earns_ng_badge = !is_optional_gated_npc(pack, *npc) && npc->role == NpcRole::champion;
		}
		else if (has_leader)
		{
			earns_ng_badge = !is_optional_gated_npc(pack, *npc) && npc->role == NpcRole::leader;
		}
		else
		{
			earns_ng_badge = !is_optional_gated_npc(pack, *npc) &&
							 club_badge_requirements_met(save, pack, *club);
		}
		if (earns_ng_badge)
		{
			save.ng_plus_badge_club_ids.push_back(club->id);
		}
	}

	return summary;
}

LimitedRoundSummary apply_limited_round_result(CampaignSave& save, const PackData& pack,
											   LimitedRunState& run, int outcome,
											   const DuelTelemetry& telemetry)
{
	LimitedRoundSummary summary;
	if (run.finished || run.stage != LimitedStage::gauntlet || run.current_round < 0 ||
		static_cast<std::size_t>(run.current_round) >= run.rounds.size())
	{
		return summary;
	}

	add_saturated(save.total_damage_dealt, std::max(0, telemetry.damage_dealt));
	add_saturated(save.total_spells_cast, std::max(0, telemetry.spells_cast));
	add_saturated(save.total_creatures_summoned, std::max(0, telemetry.creatures_summoned));

	if (outcome == 0)
	{
		inc_saturated(save.draws);
		return summary;
	}

	if (outcome > 0 || has_substantive_duel_activity(telemetry))
	{
		advance_shop_rotation_after_duel(save, pack);
	}

	if (outcome < 0)
	{
		inc_saturated(save.losses);
		save.current_win_streak = 0;
	}
	else
	{
		inc_saturated(save.wins);
		inc_saturated(save.current_win_streak);
		save.best_win_streak = std::max(save.best_win_streak, save.current_win_streak);

		const LimitedMatchup& matchup = run.rounds[static_cast<std::size_t>(run.current_round)];
		const int base_reward = std::max(0, matchup.reward_currency);
		const int expected_reward = limited_round_reward_currency(run.is_keeper, run.current_round);
		summary.currency_earned =
			run.is_keeper ? std::max(base_reward, expected_reward) : base_reward;
		add_saturated(save.currency, summary.currency_earned);
	}

	advance_limited_round(run, outcome);
	save.best_limited_wins = std::max(save.best_limited_wins, run.wins);

	if (run.finished)
	{
		summary.run_finished = true;
		inc_saturated(save.limited_runs_completed);
		if (run.is_keeper && !run.pool_granted_to_collection)
		{
			(void)grant_keeper_limited_pool(save, pack, run);
		}
		if (run.won)
		{
			inc_saturated(save.limited_trophies);
			summary.run_won_now = true;

			const BoosterDef* reward_booster = pick_highest_tier_reward_booster(save, pack);
			if (reward_booster != nullptr)
			{
				const int prize_count = run.is_keeper ? 2 : 1;
				int pushed = 0;
				for (int i = 0; i < prize_count; ++i)
				{
					if (save.pending_bonus_boosters.size() >= max_pending_bonus_boosters)
					{
						break;
					}
					save.pending_bonus_boosters.push_back(reward_booster->id);
					++pushed;
				}
				if (pushed > 0)
				{
					summary.bonus_booster_id = reward_booster->id;
					summary.bonus_booster_count = pushed;
				}
			}
		}
	}

	return summary;
}
} // namespace manaclub::world
