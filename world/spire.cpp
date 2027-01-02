#include "world/spire.h"

#include "world/pack.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::world
{
namespace
{
	constexpr int k_spire_lanes = 3;
	constexpr int k_spire_base_hand_size = 7;

	std::uint64_t next_rng(std::uint64_t& state) noexcept
	{
		state += 0x9e3779b97f4a7c15ULL;
		std::uint64_t z = state;
		z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
		z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
		return z ^ (z >> 31);
	}

	std::uint64_t mix_seed(std::uint64_t a, std::uint64_t b) noexcept
	{
		std::uint64_t s = a ^ ((b + 0x9e3779b97f4a7c15ULL) * 0xbf58476d1ce4e5b9ULL);
		return next_rng(s);
	}

	template <typename T> void shuffle_vec(std::vector<T>& items, std::uint64_t& rng)
	{
		for (std::size_t i = items.size(); i > 1; --i)
		{
			const std::size_t j = static_cast<std::size_t>(next_rng(rng) % i);
			std::swap(items[i - 1], items[j]);
		}
	}

	std::span<const SpireRelicDef> effective_relics(std::span<const SpireRelicDef> relics)
	{
		if (!relics.empty())
		{
			return relics;
		}
		return default_spire_relics();
	}

	bool has_relic(const SpireRunState& run, std::string_view relic_id) noexcept
	{
		for (const std::string& id : run.relic_ids)
		{
			if (id == relic_id)
			{
				return true;
			}
		}
		return false;
	}

	int find_node_index(const SpireRunState& run, int floor, int lane) noexcept
	{
		for (std::size_t i = 0; i < run.nodes.size(); ++i)
		{
			if (run.nodes[i].floor == floor && run.nodes[i].lane == lane)
			{
				return static_cast<int>(i);
			}
		}
		return -1;
	}

	bool is_battle_kind(SpireNodeKind kind) noexcept
	{
		return kind == SpireNodeKind::battle || kind == SpireNodeKind::elite ||
			   kind == SpireNodeKind::boss;
	}

	std::string_view tier_for_kind(SpireNodeKind kind) noexcept
	{
		switch (kind)
		{
		case SpireNodeKind::elite:
			return "elite";
		case SpireNodeKind::boss:
			return "boss";
		case SpireNodeKind::battle:
		case SpireNodeKind::rest_camp:
		case SpireNodeKind::relic_shrine:
		case SpireNodeKind::card_draft:
		case SpireNodeKind::merchant:
			return "standard";
		}
		return "standard";
	}

	std::string label_for_kind(SpireNodeKind kind)
	{
		switch (kind)
		{
		case SpireNodeKind::battle:
			return "Duel";
		case SpireNodeKind::elite:
			return "Elite";
		case SpireNodeKind::rest_camp:
			return "Camp";
		case SpireNodeKind::relic_shrine:
			return "Shrine";
		case SpireNodeKind::card_draft:
			return "Draft";
		case SpireNodeKind::merchant:
			return "Shop";
		case SpireNodeKind::boss:
			return "Boss";
		}
		return "Duel";
	}

	std::vector<std::string> sample_eligible_cards(const PackData& pack, std::size_t count,
												   std::uint64_t seed)
	{
		std::vector<std::string> pool;
		pool.reserve(pack.cards.size());
		for (const rules::CardDef& card : pack.cards)
		{
			if (!card.is_token && !is_basic_land(card))
			{
				pool.push_back(card.id);
			}
		}
		if (pool.empty())
		{
			return {};
		}
		std::uint64_t rng = seed;
		shuffle_vec(pool, rng);
		const std::size_t take = std::min(count, pool.size());
		pool.resize(take);
		return pool;
	}

	std::vector<std::string> sample_unowned_relics(const SpireRunState& run,
												   std::span<const SpireRelicDef> relics,
												   std::size_t count, std::uint64_t seed)
	{
		std::vector<std::string> pool;
		pool.reserve(relics.size());
		for (const SpireRelicDef& relic : relics)
		{
			if (!relic.id.empty() && !has_relic(run, relic.id))
			{
				pool.push_back(relic.id);
			}
		}
		if (pool.empty())
		{
			return {};
		}
		std::uint64_t rng = seed;
		shuffle_vec(pool, rng);
		const std::size_t take = std::min(count, pool.size());
		pool.resize(take);
		return pool;
	}

	std::string pick_encounter_id(std::span<const SpireEncounterDef> encounters, int floor,
								  SpireNodeKind kind, std::uint64_t seed)
	{
		if (encounters.empty() || !is_battle_kind(kind))
		{
			return {};
		}
		const std::string_view wanted_tier = tier_for_kind(kind);
		std::vector<const SpireEncounterDef*> exact;
		std::vector<const SpireEncounterDef*> tier_only;
		for (const SpireEncounterDef& enc : encounters)
		{
			const bool tier_ok = enc.tier == wanted_tier;
			const bool floor_ok = floor >= enc.floor_min && floor <= enc.floor_max;
			if (tier_ok && floor_ok)
			{
				exact.push_back(&enc);
			}
			else if (tier_ok)
			{
				tier_only.push_back(&enc);
			}
		}
		const auto& pool = !exact.empty() ? exact : tier_only;
		if (!pool.empty())
		{
			std::uint64_t rng = seed;
			return pool[static_cast<std::size_t>(next_rng(rng) % pool.size())]->id;
		}
		std::uint64_t rng = seed;
		return encounters[static_cast<std::size_t>(next_rng(rng) % encounters.size())].id;
	}

	void mark_active_node_cleared(SpireRunState& run) noexcept
	{
		if (run.active_node_index >= 0 &&
			static_cast<std::size_t>(run.active_node_index) < run.nodes.size())
		{
			run.nodes[static_cast<std::size_t>(run.active_node_index)].cleared = true;
		}
		run.active_node_index = -1;
	}

	void maybe_finish_reward_phase(SpireRunState& run) noexcept
	{
		if (run.reward_card_choices.empty() && run.reward_relic_choices.empty())
		{
			run.awaiting_reward = false;
			if (run.active_node_index >= 0 &&
				static_cast<std::size_t>(run.active_node_index) < run.nodes.size())
			{
				const SpireNodeKind kind =
					run.nodes[static_cast<std::size_t>(run.active_node_index)].kind;
				if (kind == SpireNodeKind::relic_shrine || kind == SpireNodeKind::card_draft)
				{
					mark_active_node_cleared(run);
				}
			}
		}
	}

	void grant_relic_bonuses(SpireRunState& run, std::string_view relic_id,
							 std::span<const SpireRelicDef> relics)
	{
		const SpireRelicDef* relic = find_spire_relic(relics, relic_id);
		if (relic == nullptr)
		{
			return;
		}
		if (relic->life_bonus != 0)
		{
			run.max_hp = std::max(1, run.max_hp + relic->life_bonus);
			run.player_hp = std::clamp(run.player_hp + relic->life_bonus, 1, run.max_hp);
		}
	}
} // namespace

std::string_view to_string(SpireNodeKind kind) noexcept
{
	switch (kind)
	{
	case SpireNodeKind::battle:
		return "battle";
	case SpireNodeKind::elite:
		return "elite";
	case SpireNodeKind::rest_camp:
		return "rest_camp";
	case SpireNodeKind::relic_shrine:
		return "relic_shrine";
	case SpireNodeKind::card_draft:
		return "card_draft";
	case SpireNodeKind::merchant:
		return "merchant";
	case SpireNodeKind::boss:
		return "boss";
	}
	return "battle";
}

SpireNodeKind parse_spire_node_kind(std::string_view text)
{
	if (text == "battle")
		return SpireNodeKind::battle;
	if (text == "elite")
		return SpireNodeKind::elite;
	if (text == "rest_camp")
		return SpireNodeKind::rest_camp;
	if (text == "relic_shrine")
		return SpireNodeKind::relic_shrine;
	if (text == "card_draft")
		return SpireNodeKind::card_draft;
	if (text == "merchant")
		return SpireNodeKind::merchant;
	if (text == "boss")
		return SpireNodeKind::boss;
	throw std::invalid_argument("Unknown spire node kind '" + std::string(text) + "'.");
}

const std::vector<SpireRelicDef>& default_spire_relics()
{
	static const std::vector<SpireRelicDef> k_relics = []
	{
		std::vector<SpireRelicDef> list;

		SpireRelicDef banner;
		banner.id = "spire_banner";
		banner.name = "Vanguard Banner";
		banner.description = "Your creatures get +1/+0.";
		banner.rarity = rules::CardRarity::uncommon;
		banner.icon_key = "relic_banner";
		banner.emblem.id = "relic_spire_banner";
		banner.emblem.label = "Vanguard Banner";
		rules::StaticBuffDef banner_buff;
		banner_buff.scope = rules::StaticBuffScope::friendly_creatures;
		banner_buff.power_delta = 1;
		banner.emblem.static_buffs.push_back(banner_buff);
		banner.shop_price = 80;
		list.push_back(banner);

		SpireRelicDef chalice;
		chalice.id = "spire_chalice";
		chalice.name = "Amber Chalice";
		chalice.description = "+6 max HP and heal 6.";
		chalice.rarity = rules::CardRarity::uncommon;
		chalice.icon_key = "relic_chalice";
		chalice.life_bonus = 6;
		chalice.shop_price = 65;
		list.push_back(chalice);

		SpireRelicDef compass;
		compass.id = "spire_compass";
		compass.name = "Scholar Compass";
		compass.description = "Draw +1 card in opening hand.";
		compass.rarity = rules::CardRarity::rare;
		compass.icon_key = "relic_compass";
		compass.starting_hand_bonus = 1;
		compass.shop_price = 95;
		list.push_back(compass);

		SpireRelicDef lantern;
		lantern.id = "spire_lantern";
		lantern.name = "Hearth Lantern";
		lantern.description = "Upkeep: gain 1 life.";
		lantern.rarity = rules::CardRarity::uncommon;
		lantern.icon_key = "relic_lantern";
		lantern.emblem.id = "relic_spire_lantern";
		lantern.emblem.label = "Hearth Lantern";
		rules::TriggerDef lantern_trig;
		lantern_trig.event = rules::TriggerEvent::at_upkeep;
		rules::SpellEffect gain;
		gain.kind = rules::EffectKind::gain_life;
		gain.amount = 1;
		lantern_trig.effects.push_back(gain);
		lantern.emblem.triggers.push_back(lantern_trig);
		lantern.shop_price = 75;
		list.push_back(lantern);

		SpireRelicDef sigil;
		sigil.id = "spire_sigil";
		sigil.name = "Iron Sigil";
		sigil.description = "Your creatures get +0/+1.";
		sigil.rarity = rules::CardRarity::common;
		sigil.icon_key = "relic_sigil";
		sigil.emblem.id = "relic_spire_sigil";
		sigil.emblem.label = "Iron Sigil";
		rules::StaticBuffDef sigil_buff;
		sigil_buff.scope = rules::StaticBuffScope::friendly_creatures;
		sigil_buff.toughness_delta = 1;
		sigil.emblem.static_buffs.push_back(sigil_buff);
		sigil.shop_price = 60;
		list.push_back(sigil);

		SpireRelicDef inkwell;
		inkwell.id = "spire_inkwell";
		inkwell.name = "Tactician Inkwell";
		inkwell.description = "Cast noncreature: deal 1 damage.";
		inkwell.rarity = rules::CardRarity::rare;
		inkwell.icon_key = "relic_inkwell";
		inkwell.emblem.id = "relic_spire_inkwell";
		inkwell.emblem.label = "Tactician Inkwell";
		rules::TriggerDef ink_trig;
		ink_trig.event = rules::TriggerEvent::when_cast_noncreature;
		rules::SpellEffect ping;
		ping.kind = rules::EffectKind::deal_damage;
		ping.amount = 1;
		ping.target = rules::EffectTarget::default_target;
		ink_trig.effects.push_back(ping);
		inkwell.emblem.triggers.push_back(ink_trig);
		inkwell.shop_price = 100;
		list.push_back(inkwell);

		return list;
	}();
	return k_relics;
}

std::vector<SpireEncounterDef> default_spire_encounters(const PackData& pack)
{
	std::vector<SpireEncounterDef> out;
	std::vector<std::string> deck_ids;
	deck_ids.reserve(pack.decks.size());
	for (const DeckDef& deck : pack.decks)
	{
		if (!deck.id.empty())
		{
			deck_ids.push_back(deck.id);
		}
	}
	if (deck_ids.empty())
	{
		return out;
	}

	auto deck_at = [&deck_ids](std::size_t idx) -> std::string
	{ return deck_ids[idx % deck_ids.size()]; };

	// Standard encounters across floors 0..7.
	for (int i = 0; i < 3; ++i)
	{
		SpireEncounterDef enc;
		enc.id = "spire_std_" + std::to_string(i + 1);
		enc.floor_min = 0;
		enc.floor_max = 7;
		enc.tier = "standard";
		enc.name = "Tower Duelist " + std::to_string(i + 1);
		enc.title = "Challenger";
		enc.deck_id = deck_at(static_cast<std::size_t>(i));
		enc.ai_tier = (i == 0) ? rules::AiDifficulty::rookie : rules::AiDifficulty::veteran;
		enc.reward_currency = 40 + i * 5;
		out.push_back(std::move(enc));
	}

	// Elite encounters with enemy emblem.
	{
		SpireEncounterDef elite;
		elite.id = "spire_elite_1";
		elite.floor_min = 2;
		elite.floor_max = 7;
		elite.tier = "elite";
		elite.name = "Warden of Ash";
		elite.title = "Elite";
		elite.deck_id = deck_at(deck_ids.size() > 3 ? 3 : 0);
		elite.ai_tier = rules::AiDifficulty::veteran;
		elite.reward_currency = 75;
		rules::EmblemDef em;
		em.id = "spire_elite_emblem";
		em.label = "Warden Aura";
		rules::StaticBuffDef buff;
		buff.scope = rules::StaticBuffScope::friendly_creatures;
		buff.power_delta = 1;
		em.static_buffs.push_back(buff);
		elite.enemy_emblems.push_back(std::move(em));
		out.push_back(std::move(elite));
	}

	// Boss encounter.
	{
		SpireEncounterDef boss;
		boss.id = "spire_boss_1";
		boss.floor_min = 4;
		boss.floor_max = 12;
		boss.tier = "boss";
		boss.name = "Spire Sovereign";
		boss.title = "Boss";
		boss.deck_id = deck_at(deck_ids.size() - 1);
		boss.ai_tier = rules::AiDifficulty::master;
		boss.reward_currency = 150;
		rules::EmblemDef em;
		em.id = "spire_boss_emblem";
		em.label = "Crown of the Spire";
		rules::StaticBuffDef buff;
		buff.scope = rules::StaticBuffScope::friendly_creatures;
		buff.power_delta = 1;
		buff.toughness_delta = 1;
		em.static_buffs.push_back(buff);
		boss.enemy_emblems.push_back(std::move(em));
		out.push_back(std::move(boss));
	}

	return out;
}

const SpireRelicDef* find_spire_relic(std::span<const SpireRelicDef> relics,
									  std::string_view relic_id) noexcept
{
	const std::span<const SpireRelicDef> list = effective_relics(relics);
	for (const SpireRelicDef& relic : list)
	{
		if (relic.id == relic_id)
		{
			return &relic;
		}
	}
	return nullptr;
}

const SpireEncounterDef* find_spire_encounter(std::span<const SpireEncounterDef> encounters,
											  std::string_view encounter_id) noexcept
{
	for (const SpireEncounterDef& enc : encounters)
	{
		if (enc.id == encounter_id)
		{
			return &enc;
		}
	}
	return nullptr;
}

const SpireEncounterDef* resolve_spire_node_encounter(const SpireRunState& run, int node_index,
													  const PackData& pack,
													  std::span<const SpireEncounterDef> encounters,
													  SpireEncounterDef& out_fallback)
{
	if (node_index < 0 || static_cast<std::size_t>(node_index) >= run.nodes.size())
	{
		return nullptr;
	}
	const SpireNodeDef& node = run.nodes[static_cast<std::size_t>(node_index)];
	if (!is_battle_kind(node.kind))
	{
		return nullptr;
	}
	if (!node.encounter_id.empty())
	{
		if (const SpireEncounterDef* found = find_spire_encounter(encounters, node.encounter_id))
		{
			return found;
		}
	}
	const std::vector<SpireEncounterDef> fallbacks = default_spire_encounters(pack);
	if (!node.encounter_id.empty())
	{
		if (const SpireEncounterDef* found = find_spire_encounter(fallbacks, node.encounter_id))
		{
			out_fallback = *found;
			return &out_fallback;
		}
	}
	if (fallbacks.empty())
	{
		return nullptr;
	}
	const std::string picked =
		pick_encounter_id(fallbacks, node.floor, node.kind,
						  mix_seed(run.seed, static_cast<std::uint64_t>(node_index + 1)));
	if (const SpireEncounterDef* found = find_spire_encounter(fallbacks, picked))
	{
		out_fallback = *found;
		return &out_fallback;
	}
	out_fallback = fallbacks.front();
	return &out_fallback;
}

int spire_card_shop_price(const PackData& pack, std::string_view card_id) noexcept
{
	const rules::CardDef* card = find_card(pack, card_id);
	if (card == nullptr)
	{
		return 50;
	}
	switch (card->rarity)
	{
	case rules::CardRarity::common:
		return 35;
	case rules::CardRarity::uncommon:
		return 65;
	case rules::CardRarity::rare:
		return 110;
	}
	return 50;
}

SpireRunState start_spire_run(const PackData& pack, std::vector<std::string> starter_deck_cards,
							  std::uint64_t seed, std::span<const SpireEncounterDef> encounters,
							  int total_floors)
{
	SpireRunState run;
	run.schema_version = 1;
	run.pack_id = pack.id;
	run.seed = seed;
	run.current_floor = 0;
	run.current_lane = 0;
	run.total_floors = std::max(2, total_floors);
	run.player_hp = 20;
	run.max_hp = 20;
	run.spire_gold = 60;
	run.deck_cards = std::move(starter_deck_cards);

	const std::vector<SpireEncounterDef> fallback_enc =
		encounters.empty() ? default_spire_encounters(pack) : std::vector<SpireEncounterDef>{};
	const std::span<const SpireEncounterDef> enc_pool =
		encounters.empty() ? std::span<const SpireEncounterDef>(fallback_enc) : encounters;

	std::uint64_t rng = mix_seed(seed, 0x51A1E12345ULL);

	for (int floor = 0; floor < run.total_floors; ++floor)
	{
		if (floor == run.total_floors - 1)
		{
			SpireNodeDef boss;
			boss.floor = floor;
			boss.lane = 1;
			boss.kind = SpireNodeKind::boss;
			boss.encounter_id = pick_encounter_id(enc_pool, floor, boss.kind, next_rng(rng));
			boss.label = label_for_kind(boss.kind);
			run.nodes.push_back(std::move(boss));
			break;
		}

		for (int lane = 0; lane < k_spire_lanes; ++lane)
		{
			SpireNodeDef node;
			node.floor = floor;
			node.lane = lane;

			if (floor == 0)
			{
				node.kind = SpireNodeKind::battle;
			}
			else if (floor == run.total_floors - 2)
			{
				node.kind = (lane == 1) ? SpireNodeKind::rest_camp : SpireNodeKind::merchant;
			}
			else if (floor == run.total_floors / 2 && lane == 1)
			{
				node.kind = SpireNodeKind::relic_shrine;
			}
			else
			{
				const std::uint64_t roll = next_rng(rng) % 100ULL;
				if (roll < 38ULL)
					node.kind = SpireNodeKind::battle;
				else if (roll < 55ULL && floor >= 2)
					node.kind = SpireNodeKind::elite;
				else if (roll < 68ULL)
					node.kind = SpireNodeKind::rest_camp;
				else if (roll < 80ULL)
					node.kind = SpireNodeKind::relic_shrine;
				else if (roll < 90ULL)
					node.kind = SpireNodeKind::card_draft;
				else
					node.kind = SpireNodeKind::merchant;
			}

			if (is_battle_kind(node.kind))
			{
				node.encounter_id = pick_encounter_id(enc_pool, floor, node.kind, next_rng(rng));
			}
			node.label = label_for_kind(node.kind);

			if (floor == run.total_floors - 2)
			{
				node.next_lanes = {1};
			}
			else
			{
				node.next_lanes.push_back(lane);
				if (lane > 0)
				{
					node.next_lanes.push_back(lane - 1);
				}
				if (lane + 1 < k_spire_lanes)
				{
					node.next_lanes.push_back(lane + 1);
				}
				std::sort(node.next_lanes.begin(), node.next_lanes.end());
			}

			run.nodes.push_back(std::move(node));
		}
	}

	return run;
}

std::vector<int> available_next_nodes(const SpireRunState& run)
{
	std::vector<int> result;
	if (run.finished || run.awaiting_reward || run.active_node_index >= 0)
	{
		return result;
	}

	bool any_cleared = false;
	for (const SpireNodeDef& node : run.nodes)
	{
		if (node.cleared)
		{
			any_cleared = true;
			break;
		}
	}

	if (!any_cleared)
	{
		for (std::size_t i = 0; i < run.nodes.size(); ++i)
		{
			if (run.nodes[i].floor == 0 && !run.nodes[i].cleared)
			{
				result.push_back(static_cast<int>(i));
			}
		}
		return result;
	}

	const int curr_idx = find_node_index(run, run.current_floor, run.current_lane);
	if (curr_idx < 0)
	{
		return result;
	}
	const SpireNodeDef& current = run.nodes[static_cast<std::size_t>(curr_idx)];
	const int next_floor = run.current_floor + 1;
	for (const int next_lane : current.next_lanes)
	{
		const int idx = find_node_index(run, next_floor, next_lane);
		if (idx >= 0 && !run.nodes[static_cast<std::size_t>(idx)].cleared)
		{
			result.push_back(idx);
		}
	}
	return result;
}

bool enter_spire_node(SpireRunState& run, const PackData& pack, int node_index,
					  std::span<const SpireRelicDef> relics)
{
	const std::vector<int> legal = available_next_nodes(run);
	if (std::find(legal.begin(), legal.end(), node_index) == legal.end())
	{
		return false;
	}

	SpireNodeDef& node = run.nodes[static_cast<std::size_t>(node_index)];
	run.current_floor = node.floor;
	run.current_lane = node.lane;
	run.active_node_index = node_index;
	run.reward_card_choices.clear();
	run.reward_relic_choices.clear();
	run.merchant_card_ids.clear();
	run.merchant_relic_ids.clear();
	run.awaiting_reward = false;

	const std::span<const SpireRelicDef> relic_pool = effective_relics(relics);
	const std::uint64_t node_seed =
		mix_seed(run.seed, static_cast<std::uint64_t>(node.floor * 100 + node.lane + 17));

	switch (node.kind)
	{
	case SpireNodeKind::battle:
	case SpireNodeKind::elite:
	case SpireNodeKind::boss:
	case SpireNodeKind::rest_camp:
		return true;
	case SpireNodeKind::relic_shrine:
		run.reward_relic_choices = sample_unowned_relics(run, relic_pool, 3, node_seed);
		if (run.reward_relic_choices.empty())
		{
			run.spire_gold += 50;
			mark_active_node_cleared(run);
		}
		else
		{
			run.awaiting_reward = true;
		}
		return true;
	case SpireNodeKind::card_draft:
		run.reward_card_choices = sample_eligible_cards(pack, 3, node_seed);
		if (run.reward_card_choices.empty())
		{
			mark_active_node_cleared(run);
		}
		else
		{
			run.awaiting_reward = true;
		}
		return true;
	case SpireNodeKind::merchant:
		run.merchant_relic_ids = sample_unowned_relics(run, relic_pool, 2, node_seed);
		run.merchant_card_ids =
			sample_eligible_cards(pack, 3, mix_seed(node_seed, 0xCAFEBABEULL));
		return true;
	}
	return false;
}

rules::MatchRuleOverrides build_spire_match_overrides(const SpireRunState& run,
													  const SpireEncounterDef* encounter,
													  std::span<const SpireRelicDef> relics)
{
	rules::MatchRuleOverrides overrides;
	overrides.sides[0].starting_life = std::max(1, run.player_hp);

	const std::span<const SpireRelicDef> relic_pool = effective_relics(relics);
	int hand_bonus = 0;
	for (const std::string& relic_id : run.relic_ids)
	{
		const SpireRelicDef* relic = find_spire_relic(relic_pool, relic_id);
		if (relic == nullptr)
		{
			continue;
		}
		hand_bonus += relic->starting_hand_bonus;
		if (!relic->emblem.id.empty() || !relic->emblem.static_buffs.empty() ||
			!relic->emblem.triggers.empty())
		{
			overrides.sides[0].emblems.push_back(relic->emblem);
		}
	}
	if (hand_bonus != 0)
	{
		overrides.sides[0].starting_hand_size =
			std::clamp(k_spire_base_hand_size + hand_bonus, 1, 10);
	}

	if (encounter != nullptr)
	{
		for (const rules::EmblemDef& em : encounter->enemy_emblems)
		{
			overrides.sides[1].emblems.push_back(em);
		}
	}
	return overrides;
}

bool complete_spire_battle(SpireRunState& run, const PackData& pack, bool won, int ending_player_hp,
						   std::span<const SpireRelicDef> relics,
						   std::span<const SpireEncounterDef> encounters)
{
	if (run.finished || run.active_node_index < 0 ||
		static_cast<std::size_t>(run.active_node_index) >= run.nodes.size())
	{
		return false;
	}
	SpireNodeDef& node = run.nodes[static_cast<std::size_t>(run.active_node_index)];
	if (!is_battle_kind(node.kind))
	{
		return false;
	}

	run.player_hp = std::clamp(ending_player_hp, 0, run.max_hp);
	if (won)
	{
		// A winning battle can never leave the player dead.
		run.player_hp = std::max(1, run.player_hp);
	}
	const SpireNodeKind kind = node.kind;
	const int node_idx = run.active_node_index;
	const std::uint64_t reward_seed =
		mix_seed(run.seed, static_cast<std::uint64_t>(node.floor * 131 + node.lane + 99));

	if (!won)
	{
		run.finished = true;
		run.won = false;
		run.awaiting_reward = false;
		run.active_node_index = -1;
		return true;
	}

	SpireEncounterDef fallback_enc;
	const SpireEncounterDef* enc =
		resolve_spire_node_encounter(run, node_idx, pack, encounters, fallback_enc);
	const int gold_reward =
		(enc != nullptr && enc->reward_currency > 0)
			? enc->reward_currency
			: ((kind == SpireNodeKind::boss) ? 150 : ((kind == SpireNodeKind::elite) ? 75 : 40));

	run.spire_gold += gold_reward;
	mark_active_node_cleared(run);

	if (kind == SpireNodeKind::boss)
	{
		run.finished = true;
		run.won = true;
		run.awaiting_reward = false;
		return true;
	}

	run.reward_card_choices = sample_eligible_cards(pack, 3, reward_seed);
	run.reward_relic_choices.clear();
	if (kind == SpireNodeKind::elite)
	{
		run.reward_relic_choices = sample_unowned_relics(
			run, effective_relics(relics), 2, mix_seed(reward_seed, 0xA5A5A5ULL));
	}
	run.awaiting_reward =
		!run.reward_card_choices.empty() || !run.reward_relic_choices.empty();
	return true;
}

bool pick_spire_card_reward(SpireRunState& run, std::size_t index)
{
	if (!run.awaiting_reward || index >= run.reward_card_choices.size())
	{
		return false;
	}
	run.deck_cards.push_back(run.reward_card_choices[index]);
	run.reward_card_choices.clear();
	maybe_finish_reward_phase(run);
	return true;
}

bool pick_spire_relic_reward(SpireRunState& run, std::size_t index,
							 std::span<const SpireRelicDef> relics)
{
	if (!run.awaiting_reward || index >= run.reward_relic_choices.size())
	{
		return false;
	}
	const std::string chosen = run.reward_relic_choices[index];
	if (!has_relic(run, chosen))
	{
		run.relic_ids.push_back(chosen);
		grant_relic_bonuses(run, chosen, effective_relics(relics));
	}
	run.reward_relic_choices.clear();
	maybe_finish_reward_phase(run);
	return true;
}

bool skip_spire_reward(SpireRunState& run)
{
	if (!run.awaiting_reward)
	{
		return false;
	}
	run.reward_card_choices.clear();
	run.reward_relic_choices.clear();
	maybe_finish_reward_phase(run);
	return true;
}

bool apply_spire_camp_heal(SpireRunState& run)
{
	if (run.finished || run.active_node_index < 0 ||
		static_cast<std::size_t>(run.active_node_index) >= run.nodes.size())
	{
		return false;
	}
	if (run.nodes[static_cast<std::size_t>(run.active_node_index)].kind != SpireNodeKind::rest_camp)
	{
		return false;
	}
	const int heal = std::max(6, (run.max_hp * 35) / 100);
	run.player_hp = std::min(run.max_hp, run.player_hp + heal);
	mark_active_node_cleared(run);
	return true;
}

bool apply_spire_camp_trim(SpireRunState& run, std::size_t card_index)
{
	if (run.finished || run.active_node_index < 0 ||
		static_cast<std::size_t>(run.active_node_index) >= run.nodes.size())
	{
		return false;
	}
	if (run.nodes[static_cast<std::size_t>(run.active_node_index)].kind != SpireNodeKind::rest_camp)
	{
		return false;
	}
	if (card_index >= run.deck_cards.size() || run.deck_cards.size() <= 1)
	{
		return false;
	}
	run.deck_cards.erase(run.deck_cards.begin() + static_cast<std::ptrdiff_t>(card_index));
	mark_active_node_cleared(run);
	return true;
}

bool buy_spire_merchant_item(SpireRunState& run, const PackData& pack, bool is_relic,
							 std::size_t index, std::span<const SpireRelicDef> relics)
{
	if (run.finished || run.active_node_index < 0 ||
		static_cast<std::size_t>(run.active_node_index) >= run.nodes.size())
	{
		return false;
	}
	if (run.nodes[static_cast<std::size_t>(run.active_node_index)].kind != SpireNodeKind::merchant)
	{
		return false;
	}

	if (is_relic)
	{
		if (index >= run.merchant_relic_ids.size())
		{
			return false;
		}
		const std::string relic_id = run.merchant_relic_ids[index];
		const std::span<const SpireRelicDef> relic_pool = effective_relics(relics);
		const SpireRelicDef* relic = find_spire_relic(relic_pool, relic_id);
		// Validate the item before charging any gold.
		if (relic == nullptr || has_relic(run, relic_id))
		{
			return false;
		}
		const int price = std::max(0, relic->shop_price);
		if (run.spire_gold < price)
		{
			return false;
		}
		run.spire_gold -= price;
		run.relic_ids.push_back(relic_id);
		grant_relic_bonuses(run, relic_id, relic_pool);
		run.merchant_relic_ids.erase(run.merchant_relic_ids.begin() +
									 static_cast<std::ptrdiff_t>(index));
		return true;
	}

	if (index >= run.merchant_card_ids.size())
	{
		return false;
	}
	const std::string card_id = run.merchant_card_ids[index];
	if (find_card(pack, card_id) == nullptr)
	{
		return false;
	}
	const int price = spire_card_shop_price(pack, card_id);
	if (run.spire_gold < price)
	{
		return false;
	}
	run.spire_gold -= price;
	run.deck_cards.push_back(card_id);
	run.merchant_card_ids.erase(run.merchant_card_ids.begin() +
								static_cast<std::ptrdiff_t>(index));
	return true;
}

bool leave_spire_merchant(SpireRunState& run)
{
	if (run.finished || run.active_node_index < 0 ||
		static_cast<std::size_t>(run.active_node_index) >= run.nodes.size())
	{
		return false;
	}
	if (run.nodes[static_cast<std::size_t>(run.active_node_index)].kind != SpireNodeKind::merchant)
	{
		return false;
	}
	run.merchant_relic_ids.clear();
	run.merchant_card_ids.clear();
	mark_active_node_cleared(run);
	return true;
}
} // namespace manaclub::world
