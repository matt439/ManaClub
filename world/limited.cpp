#include "world/limited.h"
#include "rules/compact_sort.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace manaclub::world
{
namespace
{
	constexpr std::array<rules::AiDifficulty, limited_round_count> k_round_ai_tiers = {
		rules::AiDifficulty::rookie,
		rules::AiDifficulty::veteran,
		rules::AiDifficulty::master,
	};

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

	bool is_pack_eligible(const rules::CardDef& card) noexcept
	{
		return !card.is_token && !is_basic_land(card);
	}

	std::size_t rarity_index(rules::CardRarity rarity) noexcept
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
	}

	std::uint8_t card_color_mask(const rules::CardDef& card) noexcept
	{
		std::uint8_t mask = 0;
		if (card.type == rules::CardType::land)
		{
			for (const rules::ManaColor color : card.produces_colors)
			{
				mask = static_cast<std::uint8_t>(mask | (1U << rules::color_index(color)));
			}
			return mask;
		}
		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			if (card.cost.colored[c] > 0)
			{
				mask = static_cast<std::uint8_t>(mask | (1U << c));
			}
		}
		return mask;
	}

	int popcount_u8(std::uint8_t mask) noexcept
	{
		int count = 0;
		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			if ((mask & (1U << c)) != 0)
			{
				++count;
			}
		}
		return count;
	}

	double keyword_bonus(const rules::KeywordFlags& kw) noexcept
	{
		double score = 0.0;
		if (kw.has(rules::Keyword::flying))
			score += 0.9;
		if (kw.has(rules::Keyword::double_strike))
			score += 1.2;
		if (kw.has(rules::Keyword::deathtouch))
			score += 0.7;
		if (kw.has(rules::Keyword::lifelink))
			score += 0.6;
		if (kw.has(rules::Keyword::first_strike))
			score += 0.5;
		if (kw.has(rules::Keyword::trample))
			score += 0.5;
		if (kw.has(rules::Keyword::vigilance))
			score += 0.4;
		if (kw.has(rules::Keyword::menace))
			score += 0.5;
		if (kw.has(rules::Keyword::haste))
			score += 0.4;
		if (kw.has(rules::Keyword::hexproof))
			score += 0.7;
		if (kw.has(rules::Keyword::indestructible))
			score += 1.1;
		if (kw.has(rules::Keyword::prowess))
			score += 0.5;
		if (kw.has(rules::Keyword::flash))
			score += 0.3;
		if (kw.has(rules::Keyword::reach))
			score += 0.2;
		if (kw.has(rules::Keyword::defender))
			score -= 0.4;
		if (kw.has(rules::Keyword::cant_attack))
			score -= 0.6;
		if (kw.has(rules::Keyword::cant_block))
			score -= 0.2;
		return score;
	}

	double effect_bonus(const rules::SpellEffect& effect) noexcept
	{
		switch (effect.kind)
		{
		case rules::EffectKind::destroy_creature:
		case rules::EffectKind::exile_creature:
		case rules::EffectKind::destroy_all_creatures:
		case rules::EffectKind::opponent_sacrifices:
		case rules::EffectKind::fight:
			return 1.45;
		case rules::EffectKind::deal_damage:
		case rules::EffectKind::deal_damage_all:
		case rules::EffectKind::drain_life:
			return 1.1 + std::min(1.0, static_cast<double>(effect.amount) * 0.18);
		case rules::EffectKind::bounce_creature:
		case rules::EffectKind::counter_spell:
		case rules::EffectKind::destroy_support:
			return 0.95;
		case rules::EffectKind::draw_cards:
		case rules::EffectKind::create_tokens:
		case rules::EffectKind::create_token_copy:
		case rules::EffectKind::reanimate_creature:
		case rules::EffectKind::return_from_graveyard:
			return 0.85;
		case rules::EffectKind::add_plus_counters:
		case rules::EffectKind::buff_until_eot:
		case rules::EffectKind::tap_creature:
		case rules::EffectKind::fetch_basic_land:
		case rules::EffectKind::scry:
		case rules::EffectKind::discard_opponent:
			return 0.55;
		case rules::EffectKind::add_shield_counters:
			return 0.75 + std::min(0.8, static_cast<double>(std::max(0, effect.amount)) * 0.35);
		case rules::EffectKind::add_minus_counters:
			return 1.0 + std::min(0.8, static_cast<double>(std::max(0, effect.amount)) * 0.30);
		case rules::EffectKind::add_keyword_counter:
			return 0.65 + keyword_bonus(effect.grants_keywords) * 0.75;
		case rules::EffectKind::add_stun_counters:
			return 0.60 + std::min(0.6, static_cast<double>(std::max(0, effect.amount)) * 0.25);
		case rules::EffectKind::add_charge_counters:
			return 0.50 + std::min(0.5, static_cast<double>(std::max(0, effect.amount)) * 0.15);
		case rules::EffectKind::prevent_combat_damage:
			return 0.45;
		case rules::EffectKind::transform_permanent:
			return 0.65;
		case rules::EffectKind::gain_life:
		case rules::EffectKind::mill:
		case rules::EffectKind::add_mana:
			return 0.35;
		case rules::EffectKind::none:
			return 0.0;
		}
		return 0.0;
	}

	bool effect_is_lifegain(const rules::SpellEffect& effect) noexcept
	{
		return effect.kind == rules::EffectKind::gain_life ||
			   effect.kind == rules::EffectKind::drain_life;
	}

	bool card_gives_life(const rules::CardDef& card) noexcept
	{
		if (card.keywords.has(rules::Keyword::lifelink) ||
			card.grants_keywords.has(rules::Keyword::lifelink))
		{
			return true;
		}
		for (const rules::SpellEffect& e : card.effects)
		{
			if (effect_is_lifegain(e))
				return true;
		}
		for (const rules::TriggerDef& t : card.triggers)
		{
			for (const rules::SpellEffect& eff : t.effects)
			{
				if (effect_is_lifegain(eff))
					return true;
			}
		}
		return false;
	}

	bool card_cares_about_noncreature(const rules::CardDef& card) noexcept
	{
		if (card.keywords.has(rules::Keyword::prowess))
		{
			return true;
		}
		for (const rules::TriggerDef& t : card.triggers)
		{
			if (t.event == rules::TriggerEvent::when_cast_noncreature)
			{
				return true;
			}
		}
		return false;
	}

	bool card_cares_about_lifegain(const rules::CardDef& card) noexcept
	{
		for (const rules::TriggerDef& t : card.triggers)
		{
			if (t.event == rules::TriggerEvent::when_gains_life)
			{
				return true;
			}
		}
		return false;
	}

	bool card_adds_counters(const rules::CardDef& card) noexcept
	{
		const auto is_counter_eff = [](rules::EffectKind kind) noexcept
		{
			return kind == rules::EffectKind::add_plus_counters ||
				   kind == rules::EffectKind::add_shield_counters ||
				   kind == rules::EffectKind::add_keyword_counter ||
				   kind == rules::EffectKind::add_charge_counters;
		};
		for (const rules::SpellEffect& e : card.effects)
		{
			if (is_counter_eff(e.kind))
				return true;
		}
		for (const rules::TriggerDef& t : card.triggers)
		{
			for (const rules::SpellEffect& eff : t.effects)
			{
				if (is_counter_eff(eff.kind))
					return true;
			}
		}
		return false;
	}

	bool has_positive_keyword(rules::KeywordFlags flags) noexcept
	{
		flags.bits &= ~(rules::KeywordFlags::mask(rules::Keyword::cant_attack) |
						rules::KeywordFlags::mask(rules::Keyword::cant_block) |
						rules::KeywordFlags::mask(rules::Keyword::defender));
		return !flags.empty();
	}

	bool has_negative_keyword(rules::KeywordFlags flags) noexcept
	{
		return flags.has(rules::Keyword::cant_attack) || flags.has(rules::Keyword::cant_block) ||
			   flags.has(rules::Keyword::defender);
	}

	bool is_debuff_aura(const rules::CardDef& card) noexcept
	{
		if (!card.is_aura || card.aura_target == rules::EffectTarget::friendly_creature)
		{
			return false;
		}
		const bool has_positive_buff = card.grants_power > 0 || card.grants_toughness > 0 ||
									   has_positive_keyword(card.grants_keywords) ||
									   card.grants_ward_cost > 0 ||
									   !card.grants_protection_colors.empty();
		const bool has_debuff = card.grants_power < 0 || card.grants_toughness < 0 ||
								has_negative_keyword(card.grants_keywords);
		return !has_positive_buff && has_debuff;
	}

	double effects_bonus(const std::vector<rules::SpellEffect>& effects) noexcept
	{
		double total = 0.0;
		for (std::size_t i = 0; i < effects.size(); ++i)
		{
			total += effect_bonus(effects[i]) * (i == 0 ? 1.0 : 0.85);
		}
		return total;
	}

	double saga_chapter_weight(int chapter) noexcept
	{
		const int clamped = std::max(1, chapter);
		switch (clamped)
		{
		case 1:
			return 0.85;
		case 2:
			return 0.65;
		case 3:
			return 0.50;
		default:
			return 0.40;
		}
	}

	double cost_modifier_bonus(const rules::CostModifierDef& cm) noexcept
	{
		if (cm.generic_delta == 0)
		{
			return 0.0;
		}
		const double delta = static_cast<double>(cm.generic_delta);
		double benefit = 0.0;
		switch (cm.scope)
		{
		case rules::CostModifierScope::controller_spells:
			benefit = -delta;
			break;
		case rules::CostModifierScope::controller_abilities:
			benefit = -delta * 0.7;
			break;
		case rules::CostModifierScope::opponent_spells:
			benefit = delta;
			break;
		case rules::CostModifierScope::all_spells:
			benefit = (delta < 0.0 ? -delta : delta) * 0.35;
			break;
		}
		if (cm.scale_per_matching_permanent)
		{
			benefit *= 1.35;
		}
		if (cm.card_type.has_value() || !cm.subtype.empty() || cm.noncreature_only)
		{
			benefit *= 0.8;
		}
		return std::clamp(benefit, -1.2, 1.8);
	}

	double static_rule_bonus(const rules::StaticRuleDef& sr) noexcept
	{
		double bonus = 0.0;
		switch (sr.enters_tapped_scope)
		{
		case rules::PermanentScope::none:
			break;
		case rules::PermanentScope::opponent_permanents:
			bonus += 0.90;
			break;
		case rules::PermanentScope::opponent_creatures:
		case rules::PermanentScope::opponent_lands:
			bonus += 0.65;
			break;
		case rules::PermanentScope::opponent_artifacts:
			bonus += 0.40;
			break;
		case rules::PermanentScope::all_permanents:
		case rules::PermanentScope::all_creatures:
		case rules::PermanentScope::all_lands:
			bonus += 0.25;
			break;
		case rules::PermanentScope::all_artifacts:
			bonus += 0.15;
			break;
		}
		if (sr.prevent_opponent_lifegain)
		{
			bonus += 0.35;
		}
		return bonus;
	}

	double card_power_score(const rules::CardDef& card) noexcept
	{
		double score = 2.0;
		switch (card.rarity)
		{
		case rules::CardRarity::common:
			score = 2.0;
			break;
		case rules::CardRarity::uncommon:
			score = 3.2;
			break;
		case rules::CardRarity::rare:
			score = 4.5;
			break;
		}

		if (card.type == rules::CardType::land)
		{
			// Non-basic dual land fixing is valuable in Limited.
			return score + (card.produces_colors.size() >= 2 ? 0.6 : 0.2);
		}

		const int mv = std::max(0, card.cost.total());
		if (card.type == rules::CardType::creature)
		{
			score += 0.8;
			const int expected = std::max(1, mv) * 2;
			const double efficiency =
				static_cast<double>(card.power + card.toughness - expected) * 0.35;
			score += std::clamp(efficiency, -1.5, 2.5);
			score += keyword_bonus(card.keywords);
		}
		else if (is_debuff_aura(card))
		{
			const double neg_power = std::max(0.0, -static_cast<double>(card.grants_power));
			const double neg_toughness = std::max(0.0, -static_cast<double>(card.grants_toughness));
			const double stat_debuff = std::min(1.8, (neg_power + neg_toughness) * 0.3);
			const double kw_debuff = std::max(0.0, -keyword_bonus(card.grants_keywords)) * 0.85;
			const bool stops_attack = card.grants_keywords.has(rules::Keyword::cant_attack) ||
									  card.grants_keywords.has(rules::Keyword::defender);
			const bool stops_block = card.grants_keywords.has(rules::Keyword::cant_block);
			double removal_bonus = 0.0;
			if (stops_attack && stops_block)
			{
				removal_bonus = 0.40;
			}
			else if (stops_attack)
			{
				removal_bonus = 0.25;
			}
			score += 0.3 + stat_debuff + kw_debuff + removal_bonus;
		}
		else if (card.is_aura || card.is_equipment)
		{
			score += 0.3;
			score += static_cast<double>(card.grants_power + card.grants_toughness) * 0.3;
			score += keyword_bonus(card.grants_keywords) * 0.85;
		}

		score += effects_bonus(card.effects);
		if (!card.modal_options.empty())
		{
			double best_mode_score = effects_bonus(card.modal_options[0].effects);
			for (std::size_t i = 1; i < card.modal_options.size(); ++i)
			{
				best_mode_score =
					std::max(best_mode_score, effects_bonus(card.modal_options[i].effects));
			}
			score += best_mode_score + static_cast<double>(card.modal_options.size() - 1) * 0.25;
		}
		for (const rules::SagaChapterDef& chap : card.saga_chapters)
		{
			score += effects_bonus(chap.effects) * saga_chapter_weight(chap.chapter);
		}
		for (const rules::TriggerDef& trig : card.triggers)
		{
			score += 0.45;
			for (const rules::SpellEffect& eff : trig.effects)
			{
				score += effect_bonus(eff) * 0.65;
			}
		}
		for (const rules::ActivatedAbilityDef& ab : card.activated_abilities)
		{
			score += 0.35;
			for (std::size_t i = 0; i < ab.effects.size(); ++i)
			{
				score += effect_bonus(ab.effects[i]) * (i == 0 ? 0.45 : 0.35);
			}
		}
		score += static_cast<double>(card.static_buffs.size()) * 0.55;
		for (const rules::CostModifierDef& cm : card.cost_modifiers)
		{
			score += cost_modifier_bonus(cm);
		}
		for (const rules::StaticRuleDef& sr : card.static_rules)
		{
			score += static_rule_bonus(sr);
		}
		score += static_cast<double>(card.protection_colors.count()) * 0.45;
		score += static_cast<double>(card.grants_protection_colors.count()) * 0.40;
		score += static_cast<double>(card.replacements.size()) * 0.35;
		score += std::min(1.4, static_cast<double>(std::max(0, card.ward_cost)) * 0.35);
		score += std::min(1.2, static_cast<double>(std::max(0, card.grants_ward_cost)) * 0.30);
		if (card.flashback_cost.has_value())
		{
			const int fb_mv = std::max(0, card.flashback_cost->total());
			score +=
				std::clamp(0.65 - 0.08 * static_cast<double>(std::max(0, fb_mv - 2)), 0.30, 0.65);
		}
		if (card.cycling_cost.has_value())
		{
			const int cyc_mv = std::max(0, card.cycling_cost->total());
			score +=
				std::clamp(0.35 - 0.08 * static_cast<double>(std::max(0, cyc_mv - 1)), 0.15, 0.35);
		}

		if (mv >= 2 && mv <= 4)
		{
			score += 0.35;
		}
		else if (mv >= 6)
		{
			score -= 0.25 * static_cast<double>(mv - 5);
		}

		return score;
	}

	const rules::CardDef* pick_from_candidates(const std::vector<const rules::CardDef*>& candidates,
											   const std::set<std::string>& already_in_pack,
											   std::uint64_t& rng)
	{
		if (candidates.empty())
		{
			return nullptr;
		}
		std::vector<const rules::CardDef*> fresh;
		fresh.reserve(candidates.size());
		for (const rules::CardDef* card : candidates)
		{
			if (!already_in_pack.contains(card->id))
			{
				fresh.push_back(card);
			}
		}
		const auto& pool = fresh.empty() ? candidates : fresh;
		return pool[static_cast<std::size_t>(next_rng(rng) % pool.size())];
	}

	const rules::CardDef* pick_fresh_only(const std::vector<const rules::CardDef*>& candidates,
										  const std::set<std::string>& already_in_pack,
										  std::uint64_t& rng)
	{
		std::vector<const rules::CardDef*> fresh;
		for (const rules::CardDef* card : candidates)
		{
			if (!already_in_pack.contains(card->id))
			{
				fresh.push_back(card);
			}
		}
		if (fresh.empty())
		{
			return nullptr;
		}
		return fresh[static_cast<std::size_t>(next_rng(rng) % fresh.size())];
	}

	std::vector<DeckEntry> merge_deck_entries(const std::vector<DeckEntry>& entries)
	{
		std::vector<DeckEntry> merged;
		for (const DeckEntry& entry : entries)
		{
			if (entry.count <= 0)
			{
				continue;
			}
			bool found = false;
			for (DeckEntry& existing : merged)
			{
				if (existing.card_id == entry.card_id)
				{
					const std::int64_t sum = static_cast<std::int64_t>(existing.count) +
											 static_cast<std::int64_t>(entry.count);
					existing.count = static_cast<int>(
						std::min<std::int64_t>(sum, std::numeric_limits<int>::max()));
					found = true;
					break;
				}
			}
			if (!found)
			{
				merged.push_back(entry);
			}
		}
		return merged;
	}

	std::vector<std::string> expand_deck_entries(const std::vector<DeckEntry>& entries)
	{
		std::vector<std::string> expanded;
		constexpr std::size_t max_expanded = static_cast<std::size_t>(max_total_deck_cards_cap);
		for (const DeckEntry& entry : entries)
		{
			if (entry.count <= 0 || expanded.size() >= max_expanded)
			{
				continue;
			}
			const std::size_t remaining = max_expanded - expanded.size();
			const std::size_t to_add = std::min(static_cast<std::size_t>(entry.count), remaining);
			expanded.insert(expanded.end(), to_add, entry.card_id);
		}
		return expanded;
	}

	LimitedDeckValidationResult validate_entries_against_pool(const std::vector<DeckEntry>& entries,
															  const std::vector<std::string>& pool,
															  const PackData& pack)
	{
		LimitedDeckValidationResult result;
		const int max_cards = max_total_deck_cards(pack);
		const std::int64_t max_cards_i64 = static_cast<std::int64_t>(max_cards);
		std::map<std::string, std::int64_t> pool_counts;
		for (const std::string& id : pool)
		{
			++pool_counts[id];
		}

		std::map<std::string, std::int64_t> deck_counts;
		std::int64_t total_cards = 0;

		for (const DeckEntry& entry : entries)
		{
			if (entry.count < 1)
			{
				result.total_cards =
					static_cast<int>(std::min<std::int64_t>(total_cards, max_cards_i64));
				result.error = "Card '" + entry.card_id + "' count must be at least 1.";
				return result;
			}
			const rules::CardDef* card = find_card(pack, entry.card_id);
			if (card == nullptr)
			{
				result.total_cards =
					static_cast<int>(std::min<std::int64_t>(total_cards, max_cards_i64));
				result.error = "Unknown card '" + entry.card_id + "'.";
				return result;
			}
			if (card->is_token)
			{
				result.total_cards =
					static_cast<int>(std::min<std::int64_t>(total_cards, max_cards_i64));
				result.error = "Token card '" + card->name + "' cannot be added to a deck.";
				return result;
			}
			const std::int64_t entry_count = static_cast<std::int64_t>(entry.count);
			if (entry_count > max_cards_i64 || total_cards > max_cards_i64 - entry_count)
			{
				const std::int64_t overflowed_total = total_cards + entry_count;
				result.total_cards = static_cast<int>(
					std::min<std::int64_t>(overflowed_total, std::numeric_limits<int>::max()));
				result.error =
					"Deck exceeds maximum size of " + std::to_string(max_cards) + " cards.";
				return result;
			}
			deck_counts[entry.card_id] += entry_count;
			total_cards += entry_count;
		}

		result.total_cards = static_cast<int>(total_cards);
		for (const auto& [card_id, count] : deck_counts)
		{
			const rules::CardDef* card = find_card(pack, card_id);
			if (card == nullptr || is_basic_land(*card))
			{
				continue;
			}
			const auto found = pool_counts.find(card_id);
			const std::int64_t available = (found != pool_counts.end()) ? found->second : 0;
			if (count > available)
			{
				result.error = "Deck needs " + std::to_string(count) + " copies of '" + card->name +
							   "' (pool has " + std::to_string(available) + ").";
				return result;
			}
		}

		if (total_cards < static_cast<std::int64_t>(pack.min_deck_size))
		{
			result.error = "Deck has " + std::to_string(total_cards) + " cards (minimum " +
						   std::to_string(pack.min_deck_size) + ").";
			return result;
		}

		result.valid = true;
		return result;
	}

	std::array<const rules::CardDef*, rules::mana_color_count>
	collect_basic_lands(const PackData& pack) noexcept
	{
		std::array<const rules::CardDef*, rules::mana_color_count> basics{};
		for (const rules::CardDef& card : pack.cards)
		{
			if (!is_basic_land(card) || card.is_token)
			{
				continue;
			}
			const auto colors = rules::card_mana_colors(card);
			if (!colors.empty())
			{
				const std::size_t idx = rules::color_index(colors.front());
				if (basics[idx] == nullptr)
				{
					basics[idx] = &card;
				}
			}
		}
		return basics;
	}

	std::vector<std::string>
	build_shuffled_cube_deck(const PackData& pack, const LimitedCubeDef& cube, std::uint64_t seed)
	{
		std::vector<std::string> deck;
		deck.reserve(cube.card_ids.size());
		for (const std::string& id : cube.card_ids)
		{
			const rules::CardDef* card = find_card(pack, id);
			if (card == nullptr || card->is_token)
			{
				continue;
			}
			if (cube.singleton && std::find(deck.begin(), deck.end(), id) != deck.end())
			{
				continue;
			}
			deck.push_back(id);
		}
		std::uint64_t rng = mix_seed(seed, 0xC0BE123456789ABCULL);
		shuffle_vec(deck, rng);
		return deck;
	}

	void enforce_singleton_boundary_gap(std::vector<std::string>& cycle_deck,
										const std::vector<std::string>& prev_cycle,
										std::size_t min_distance)
	{
		const std::size_t n = cycle_deck.size();
		if (n <= 1 || prev_cycle.size() != n || min_distance <= 1)
		{
			return;
		}
		const std::size_t gap = std::min(min_distance, n);
		std::map<std::string, std::size_t> prev_pos;
		for (std::size_t i = 0; i < n; ++i)
		{
			prev_pos.emplace(prev_cycle[i], i);
		}
		// Keep every card from prev_cycle at least `gap` positions away from its
		// next occurrence so slices of length <= gap spanning a cycle boundary
		// contain no duplicate cards while preserving full-epoch uniqueness.
		for (std::size_t j = 0; j < gap - 1; ++j)
		{
			const std::size_t min_allowed_dist = gap - j;
			for (std::size_t k = j; k < n; ++k)
			{
				const auto it = prev_pos.find(cycle_deck[k]);
				const std::size_t prev_i = (it != prev_pos.end()) ? it->second : 0;
				if ((n - prev_i) >= min_allowed_dist)
				{
					if (k != j)
					{
						std::swap(cycle_deck[j], cycle_deck[k]);
					}
					break;
				}
			}
		}
	}

	std::vector<std::string> deal_cube_slice(const PackData& pack, const LimitedCubeDef& cube,
											 std::uint64_t seed, std::size_t offset,
											 std::size_t count)
	{
		std::vector<std::string> out;
		if (count == 0)
		{
			return out;
		}
		std::vector<std::string> base = build_shuffled_cube_deck(pack, cube, seed);
		if (base.empty())
		{
			return out;
		}
		const std::size_t deck_size = base.size();
		if (offset > std::numeric_limits<std::size_t>::max() - count)
		{
			return out;
		}
		const std::size_t end_index = offset + count;
		const std::size_t first_cycle = offset / deck_size;
		const std::size_t last_cycle = (end_index - 1) / deck_size;

		out.reserve(count);
		if (!cube.singleton)
		{
			for (std::size_t cycle = first_cycle; cycle <= last_cycle; ++cycle)
			{
				const std::vector<std::string> cycle_deck =
					(cycle == 0)
						? base
						: build_shuffled_cube_deck(
							  pack, cube, mix_seed(seed, static_cast<std::uint64_t>(cycle)));
				const std::size_t cycle_start = cycle * deck_size;
				const std::size_t copy_begin = (offset > cycle_start) ? (offset - cycle_start) : 0;
				const std::size_t copy_end = std::min(deck_size, end_index - cycle_start);
				for (std::size_t i = copy_begin; i < copy_end; ++i)
				{
					out.push_back(cycle_deck[i]);
				}
			}
			return out;
		}

		// Generate one continuous sequence of unique-per-epoch cycles from cycle 0 so
		// independent seat/pack slices never collide or skip cards across boundaries.
		// Separate consecutive cycles by cube.pack_size when smaller than the cube so
		// draft packs crossing a cycle boundary remain duplicate-free as well.
		const std::size_t min_distance =
			(cube.pack_size > 0 && static_cast<std::size_t>(cube.pack_size) < deck_size)
				? static_cast<std::size_t>(cube.pack_size)
				: 1;
		std::vector<std::string> prev_cycle;
		std::vector<std::string> cycle_deck;
		for (std::size_t cycle = 0; cycle <= last_cycle; ++cycle)
		{
			if (cycle == 0)
			{
				cycle_deck = std::move(base);
			}
			else
			{
				cycle_deck = build_shuffled_cube_deck(
					pack, cube, mix_seed(seed, static_cast<std::uint64_t>(cycle)));
				enforce_singleton_boundary_gap(cycle_deck, prev_cycle, min_distance);
			}
			if (cycle >= first_cycle)
			{
				const std::size_t cycle_start = cycle * deck_size;
				const std::size_t copy_begin = (offset > cycle_start) ? (offset - cycle_start) : 0;
				const std::size_t copy_end = std::min(deck_size, end_index - cycle_start);
				for (std::size_t i = copy_begin; i < copy_end; ++i)
				{
					out.push_back(cycle_deck[i]);
				}
			}
			prev_cycle = std::move(cycle_deck);
		}
		return out;
	}

	bool is_removal_card(const rules::CardDef& card) noexcept
	{
		if (is_debuff_aura(card))
		{
			return true;
		}
		const auto check_effect = [](const rules::SpellEffect& eff) noexcept
		{
			switch (eff.kind)
			{
			case rules::EffectKind::destroy_creature:
			case rules::EffectKind::exile_creature:
			case rules::EffectKind::destroy_all_creatures:
			case rules::EffectKind::opponent_sacrifices:
			case rules::EffectKind::fight:
			case rules::EffectKind::drain_life:
			case rules::EffectKind::add_minus_counters:
				return true;
			case rules::EffectKind::deal_damage:
			case rules::EffectKind::deal_damage_all:
				return eff.amount >= 2;
			default:
				return false;
			}
		};
		for (const rules::SpellEffect& eff : card.effects)
		{
			if (check_effect(eff))
				return true;
		}
		for (const rules::ModalOption& opt : card.modal_options)
		{
			for (const rules::SpellEffect& eff : opt.effects)
			{
				if (check_effect(eff))
					return true;
			}
		}
		return false;
	}

	void record_pack_signals(DraftSeatMemory& mem, const PackData& pack,
							 const std::vector<std::string>& current_pack, int pick_in_pack) noexcept
	{
		if (pick_in_pack <= 0 || current_pack.empty())
		{
			return;
		}
		// Each observation contributes at most pick_factor total mass (split across the pack's
		// cards by relative power), so signal magnitude is independent of pack size and card
		// power scale and stays comparable with picked_weights (~1 per pick).
		const float pick_factor = 0.20f + 0.12f * static_cast<float>(std::min(pick_in_pack, 7));
		const auto card_signal_power = [&pack](const std::string& id, std::uint8_t& out_mask) -> float
		{
			out_mask = 0;
			const rules::CardDef* card = find_card(pack, id);
			if (card == nullptr || card->type == rules::CardType::land)
			{
				return 0.0f;
			}
			out_mask = card_color_mask(*card);
			if (out_mask == 0)
			{
				return 0.0f;
			}
			const float power = static_cast<float>(std::max(0.5, card_power_score(*card)));
			return power * (is_removal_card(*card) ? 1.25f : 1.0f);
		};
		float total_power = 0.0f;
		for (const std::string& id : current_pack)
		{
			std::uint8_t mask = 0;
			total_power += card_signal_power(id, mask);
		}
		if (total_power <= 0.0f)
		{
			return;
		}
		for (const std::string& id : current_pack)
		{
			std::uint8_t mask = 0;
			const float card_power = card_signal_power(id, mask);
			if (mask == 0 || card_power <= 0.0f)
			{
				continue;
			}
			const float signal = pick_factor * (card_power / total_power);
			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				if ((mask & (1U << c)) != 0)
				{
					mem.signal_weights[c] += signal;
				}
			}
		}
	}

	void record_seat_pick(DraftSeatMemory& mem, const PackData& pack,
						  const std::string& card_id) noexcept
	{
		++mem.picks_made;
		const rules::CardDef* card = find_card(pack, card_id);
		if (card != nullptr && card->type != rules::CardType::land)
		{
			const float weight = 1.0f + static_cast<float>(rarity_index(card->rarity)) * 0.45f +
								 (is_removal_card(*card) ? 0.40f : 0.0f);
			const std::uint8_t mask = card_color_mask(*card);
			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				if ((mask & (1U << c)) != 0)
				{
					mem.picked_weights[c] += weight;
				}
			}
		}

		if (mem.picks_made < 3)
		{
			return;
		}
		std::array<float, rules::mana_color_count> combined{};
		// Fade the signal blend linearly from 0.20 (pick 3) to 0 (pick 8) instead of a cliff.
		const float sig_fade =
			std::clamp(static_cast<float>(8 - mem.picks_made) / 5.0f, 0.0f, 1.0f);
		const float sig_blend = 0.20f * sig_fade;
		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			combined[c] = mem.picked_weights[c] + mem.signal_weights[c] * sig_blend;
		}
		std::array<std::size_t, rules::mana_color_count> ranked = {0, 1, 2, 3, 4};
		rules::compact_stable_sort(ranked.begin(), ranked.end(),
								   [&combined](std::size_t a, std::size_t b)
								   { return combined[a] > combined[b]; });
		mem.primary_color = (combined[ranked[0]] > 0.0f) ? static_cast<int>(ranked[0]) : -1;
		mem.secondary_color = (combined[ranked[1]] > 0.0f) ? static_cast<int>(ranked[1]) : -1;
	}

	std::string limited_opponent_name(LimitedFormat format, int round_index)
	{
		if (format == LimitedFormat::draft)
		{
			return "Pod Seat " + std::to_string(round_index + 2);
		}
		return "Sealed Rival " + std::to_string(round_index + 1);
	}
} // namespace

int limited_round_reward_currency(bool is_keeper, int round_index) noexcept
{
	if (round_index < 0 || round_index >= limited_round_count)
	{
		return 0;
	}
	const auto idx = static_cast<std::size_t>(round_index);
	return is_keeper ? keeper_round_rewards[idx] : phantom_round_rewards[idx];
}

std::string_view to_string(LimitedFormat format) noexcept
{
	switch (format)
	{
	case LimitedFormat::sealed:
		return "sealed";
	case LimitedFormat::draft:
		return "draft";
	}
	return "sealed";
}

LimitedFormat parse_limited_format(std::string_view text)
{
	if (text == "sealed")
		return LimitedFormat::sealed;
	if (text == "draft")
		return LimitedFormat::draft;
	throw std::invalid_argument("Unknown limited format '" + std::string(text) + "'.");
}

std::string_view to_string(LimitedStage stage) noexcept
{
	switch (stage)
	{
	case LimitedStage::drafting:
		return "drafting";
	case LimitedStage::deck_building:
		return "deck_building";
	case LimitedStage::gauntlet:
		return "gauntlet";
	case LimitedStage::finished:
		return "finished";
	}
	return "deck_building";
}

LimitedStage parse_limited_stage(std::string_view text)
{
	if (text == "drafting")
		return LimitedStage::drafting;
	if (text == "deck_building")
		return LimitedStage::deck_building;
	if (text == "gauntlet")
		return LimitedStage::gauntlet;
	if (text == "finished")
		return LimitedStage::finished;
	throw std::invalid_argument("Unknown limited stage '" + std::string(text) + "'.");
}

std::vector<std::string> generate_limited_pack(const PackData& pack, std::uint64_t seed,
											   int pack_size, std::string_view cube_id)
{
	std::vector<std::string> result;
	if (pack_size <= 0)
	{
		return result;
	}

	if (!cube_id.empty())
	{
		if (const LimitedCubeDef* cube = find_limited_cube(pack, cube_id))
		{
			return deal_cube_slice(pack, *cube, seed, 0, static_cast<std::size_t>(pack_size));
		}
	}

	std::vector<const rules::CardDef*> all_eligible;
	std::array<std::vector<const rules::CardDef*>, 3> eligible_by_rarity{};
	for (const rules::CardDef& card : pack.cards)
	{
		if (!is_pack_eligible(card))
		{
			continue;
		}
		all_eligible.push_back(&card);
		eligible_by_rarity[rarity_index(card.rarity)].push_back(&card);
	}
	if (all_eligible.empty())
	{
		return result;
	}

	// Precompute eligible card pools per booster and per rarity union.
	std::vector<std::array<std::vector<const rules::CardDef*>, 3>> per_booster;
	std::array<std::vector<const rules::CardDef*>, 3> union_booster{};
	if (!pack.boosters.empty())
	{
		per_booster.resize(pack.boosters.size());
		std::array<std::set<std::string>, 3> seen_union{};
		for (std::size_t bi = 0; bi < pack.boosters.size(); ++bi)
		{
			std::array<std::set<std::string>, 3> seen_in_booster{};
			for (const BoosterSlot& slot : pack.boosters[bi].slots)
			{
				const std::size_t ri = rarity_index(slot.rarity);
				for (const rules::CardDef* card : all_eligible)
				{
					if (!card_matches_booster_slot(*card, slot))
					{
						continue;
					}
					if (seen_in_booster[ri].insert(card->id).second)
					{
						per_booster[bi][ri].push_back(card);
					}
					if (seen_union[ri].insert(card->id).second)
					{
						union_booster[ri].push_back(card);
					}
				}
			}
		}
	}

	// Scale slot rarities cleanly to `pack_size` (10 -> 1R / 3U / 6C).
	int rare_count = 0;
	int uncommon_count = 0;
	int common_count = 0;
	if (pack_size >= 3)
	{
		rare_count = std::max(1, (pack_size + 5) / 10);
		uncommon_count = (pack_size * 3) / 10;
		common_count = pack_size - rare_count - uncommon_count;
	}
	else
	{
		common_count = pack_size;
	}

	std::vector<rules::CardRarity> slot_rarities;
	slot_rarities.reserve(static_cast<std::size_t>(pack_size));
	for (int i = 0; i < rare_count; ++i)
		slot_rarities.push_back(rules::CardRarity::rare);
	for (int i = 0; i < uncommon_count; ++i)
		slot_rarities.push_back(rules::CardRarity::uncommon);
	for (int i = 0; i < common_count; ++i)
		slot_rarities.push_back(rules::CardRarity::common);

	std::uint64_t rng = seed;

	// Color-fair booster weights. A booster spreads its draws over the colors it covers, so the
	// weights are solved (iterative proportional fitting) such that every color receives the same
	// total mass. A uniform rotation over-samples colors that appear in more boosters.
	std::vector<double> booster_weights(pack.boosters.size(), 1.0);
	{
		std::vector<std::uint8_t> masks(pack.boosters.size(), 0);
		std::uint8_t covered = 0;
		for (std::size_t bi = 0; bi < pack.boosters.size(); ++bi)
		{
			for (const BoosterSlot& slot : pack.boosters[bi].slots)
			{
				for (const rules::ManaColor color : slot.colors)
				{
					masks[bi] = static_cast<std::uint8_t>(masks[bi] | (1U << rules::color_index(color)));
				}
			}
			covered = static_cast<std::uint8_t>(covered | masks[bi]);
		}
		const int covered_colors = popcount_u8(covered);
		for (int iter = 0; iter < 64 && covered_colors > 0; ++iter)
		{
			std::array<double, rules::mana_color_count> mass{};
			double total_mass = 0.0;
			for (std::size_t bi = 0; bi < masks.size(); ++bi)
			{
				const int n = popcount_u8(masks[bi]);
				if (n == 0)
				{
					continue;
				}
				for (std::size_t c = 0; c < rules::mana_color_count; ++c)
				{
					if ((masks[bi] & (1U << c)) != 0)
					{
						mass[c] += booster_weights[bi] / static_cast<double>(n);
						total_mass += booster_weights[bi] / static_cast<double>(n);
					}
				}
			}
			if (total_mass <= 0.0)
			{
				break;
			}
			const double target = total_mass / static_cast<double>(covered_colors);
			for (std::size_t bi = 0; bi < masks.size(); ++bi)
			{
				const int n = popcount_u8(masks[bi]);
				if (n == 0)
				{
					continue;
				}
				double factor = 0.0;
				for (std::size_t c = 0; c < rules::mana_color_count; ++c)
				{
					if ((masks[bi] & (1U << c)) != 0 && mass[c] > 0.0)
					{
						factor += target / mass[c];
					}
				}
				booster_weights[bi] *= factor / static_cast<double>(n);
			}
		}
	}

	const auto draw_booster = [&]() -> std::size_t
	{
		double total = 0.0;
		for (const double w : booster_weights)
		{
			total += w;
		}
		const double roll =
			(static_cast<double>(next_rng(rng) >> 11) / 9007199254740992.0) * total;
		double acc = 0.0;
		for (std::size_t bi = 0; bi < booster_weights.size(); ++bi)
		{
			acc += booster_weights[bi];
			if (roll < acc)
			{
				return bi;
			}
		}
		return booster_weights.size() - 1;
	};
	std::set<std::string> already_in_pack;
	result.reserve(static_cast<std::size_t>(pack_size));

	for (std::size_t i = 0; i < slot_rarities.size(); ++i)
	{
		const std::size_t ri = rarity_index(slot_rarities[i]);
		const rules::CardDef* picked = nullptr;

		// 1. Draw boosters color-fairly for balanced color representation.
		if (!per_booster.empty())
		{
			const std::size_t bi = draw_booster();
			picked = pick_fresh_only(per_booster[bi][ri], already_in_pack, rng);
			if (picked == nullptr)
			{
				picked = pick_fresh_only(union_booster[ri], already_in_pack, rng);
			}
		}

		// 2. Fall back to eligible pack.cards of the requested rarity.
		if (picked == nullptr)
		{
			picked = pick_fresh_only(eligible_by_rarity[ri], already_in_pack, rng);
		}

		// 3. Fall back to any fresh eligible card in pack.cards.
		if (picked == nullptr)
		{
			picked = pick_fresh_only(all_eligible, already_in_pack, rng);
		}

		// 4. Allow duplicates only when unique candidates are exhausted.
		if (picked == nullptr)
		{
			if (!eligible_by_rarity[ri].empty())
			{
				picked = pick_from_candidates(eligible_by_rarity[ri], already_in_pack, rng);
			}
			else
			{
				picked = pick_from_candidates(all_eligible, already_in_pack, rng);
			}
		}

		if (picked != nullptr)
		{
			already_in_pack.insert(picked->id);
			result.push_back(picked->id);
		}
	}

	shuffle_vec(result, rng);
	return result;
}

std::size_t choose_ai_draft_pick(const PackData& pack, const std::vector<std::string>& current_pack,
								 const std::vector<std::string>& seat_pool, std::uint64_t seed,
								 const DraftSeatMemory* memory)
{
	if (current_pack.size() <= 1)
	{
		return 0;
	}

	// Analyze seat color commitments, curve, creature ratio, and synergies.
	std::array<double, rules::mana_color_count> color_commitment{};
	std::array<int, 6> curve_counts{}; // MV 0, 1, 2, 3, 4, 5+
	int pool_non_lands = 0;
	int pool_creatures = 0;
	int pool_prowess = 0;
	int pool_lifegain_payoffs = 0;
	int pool_counters = 0;
	std::map<std::string, int> subtype_counts;

	for (const std::string& id : seat_pool)
	{
		const rules::CardDef* card = find_card(pack, id);
		if (card == nullptr)
		{
			continue;
		}
		const double weight = 1.0 + static_cast<double>(rarity_index(card->rarity)) * 0.4;
		const std::uint8_t mask = card_color_mask(*card);
		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			if ((mask & (1U << c)) != 0)
			{
				color_commitment[c] += weight;
			}
		}
		if (card->type != rules::CardType::land)
		{
			++pool_non_lands;
			const int mv = std::clamp(card->cost.total(), 0, 5);
			++curve_counts[static_cast<std::size_t>(mv)];
			if (card->type == rules::CardType::creature)
			{
				++pool_creatures;
			}
		}
		if (card_cares_about_noncreature(*card))
			++pool_prowess;
		if (card_cares_about_lifegain(*card))
			++pool_lifegain_payoffs;
		if (card_adds_counters(*card))
			++pool_counters;
		for (const std::string& st : card->subtypes)
		{
			++subtype_counts[st];
		}
	}

	const int picks_made =
		(memory != nullptr && memory->picks_made > 0) ? memory->picks_made
													  : static_cast<int>(seat_pool.size());
	const bool stay_open_phase = picks_made < 3;
	const bool pivot_phase = picks_made >= 3 && picks_made < 7;
	const bool lane_cut_phase = picks_made >= 7;

	// Read open color signals from the pack passed to this seat plus upstream memory.
	std::array<double, rules::mana_color_count> pack_signals{};
	for (const std::string& id : current_pack)
	{
		const rules::CardDef* card = find_card(pack, id);
		if (card == nullptr)
		{
			continue;
		}
		const double signal = card_power_score(*card) * 0.25;
		const std::uint8_t mask = card_color_mask(*card);
		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			if ((mask & (1U << c)) != 0)
			{
				pack_signals[c] += signal;
			}
		}
	}

	std::array<double, rules::mana_color_count> mem_signals{};
	double max_mem_signal = 0.0;
	if (memory != nullptr)
	{
		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			mem_signals[c] = static_cast<double>(memory->signal_weights[c]);
			max_mem_signal = std::max(max_mem_signal, mem_signals[c]);
			if (memory->picked_weights[c] > 0.0f)
			{
				color_commitment[c] =
					std::max(color_commitment[c], static_cast<double>(memory->picked_weights[c]));
			}
		}
	}

	// Identify seat's top 2 committed colors (respecting memory lane in Packs 2-3).
	std::array<std::size_t, rules::mana_color_count> ranked_colors = {0, 1, 2, 3, 4};
	if (memory != nullptr && pivot_phase && max_mem_signal > 0.0)
	{
		std::array<double, rules::mana_color_count> blend{};
		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			// Signals are normalized per observation, so they share units with picked weights.
			blend[c] = color_commitment[c] + mem_signals[c];
		}
		rules::compact_stable_sort(ranked_colors.begin(), ranked_colors.end(),
								   [&blend](std::size_t a, std::size_t b)
								   { return blend[a] > blend[b]; });
	}
	else
	{
		rules::compact_stable_sort(ranked_colors.begin(), ranked_colors.end(),
								   [&color_commitment](std::size_t a, std::size_t b)
								   { return color_commitment[a] > color_commitment[b]; });
	}

	bool has_top1 = color_commitment[ranked_colors[0]] > 0.0;
	bool has_top2 = color_commitment[ranked_colors[1]] > 0.0;
	std::uint8_t top_pair_mask = static_cast<std::uint8_t>(
		(has_top1 ? (1U << ranked_colors[0]) : 0U) | (has_top2 ? (1U << ranked_colors[1]) : 0U));

	if (lane_cut_phase && memory != nullptr &&
		(memory->primary_color >= 0 || memory->secondary_color >= 0))
	{
		top_pair_mask = 0;
		if (memory->primary_color >= 0 &&
			memory->primary_color < static_cast<int>(rules::mana_color_count))
		{
			top_pair_mask =
				static_cast<std::uint8_t>(top_pair_mask | (1U << memory->primary_color));
			has_top1 = true;
		}
		if (memory->secondary_color >= 0 &&
			memory->secondary_color < static_cast<int>(rules::mana_color_count) &&
			memory->secondary_color != memory->primary_color)
		{
			top_pair_mask =
				static_cast<std::uint8_t>(top_pair_mask | (1U << memory->secondary_color));
			has_top2 = true;
		}
	}

	double total_commitment = 0.0;
	for (const double w : color_commitment)
	{
		total_commitment += w;
	}
	const double commitment_ramp =
		stay_open_phase ? 0.15
						: (lane_cut_phase ? 1.0
										  : std::clamp(static_cast<double>(picks_made - 2) / 5.0,
													   0.25, 0.85));
	constexpr std::array<int, 6> ideal_curve = {0, 2, 5, 4, 3, 2};

	std::size_t best_index = 0;
	double best_score = -1.0e9;

	for (std::size_t i = 0; i < current_pack.size(); ++i)
	{
		const rules::CardDef* card = find_card(pack, current_pack[i]);
		if (card == nullptr)
		{
			continue;
		}

		double score = card_power_score(*card);
		const std::uint8_t mask = card_color_mask(*card);
		const int color_count = popcount_u8(mask);

		if (is_removal_card(*card))
		{
			score += stay_open_phase ? 0.45 : (lane_cut_phase ? 0.35 : 0.40);
		}

		// Color commitment and fixing.
		if (card->type == rules::CardType::land)
		{
			const int matching = popcount_u8(static_cast<std::uint8_t>(mask & top_pair_mask));
			if (matching >= 2)
				score += lane_cut_phase ? 1.05 : 0.8;
			else if (matching == 1)
				score += 0.35;
		}
		else if (color_count == 0)
		{
			score += 0.6;
		}
		else if (has_top1 && !stay_open_phase)
		{
			const int matching = popcount_u8(static_cast<std::uint8_t>(mask & top_pair_mask));
			double share = 0.0;
			if (total_commitment > 0.0)
			{
				for (std::size_t c = 0; c < rules::mana_color_count; ++c)
				{
					if ((mask & (1U << c)) != 0)
					{
						share += color_commitment[c] / total_commitment;
					}
				}
			}
			if (matching == color_count)
			{
				score += (lane_cut_phase ? 2.2 : 1.5) * commitment_ramp +
						 std::min(1.5, share * 2.0);
			}
			else if (matching > 0)
			{
				score += 0.4 * commitment_ramp;
			}
			else
			{
				score -= (lane_cut_phase ? 1.8 : 0.9) * commitment_ramp;
			}
		}

		// Read open color signals early and pivot mid-Pack 1.
		if (!lane_cut_phase && color_count > 0)
		{
			double max_sig = 0.0;
			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				if ((mask & (1U << c)) != 0)
				{
					max_sig = std::max(max_sig, pack_signals[c]);
				}
			}
			score += max_sig * 0.18 * (1.0 - commitment_ramp * 0.4);

			if (pivot_phase && max_mem_signal > 0.0)
			{
				double max_mem_norm = 0.0;
				for (std::size_t c = 0; c < rules::mana_color_count; ++c)
				{
					if ((mask & (1U << c)) != 0)
					{
						max_mem_norm = std::max(max_mem_norm, mem_signals[c] / max_mem_signal);
					}
				}
				score += max_mem_norm * 2.4;
			}
		}

		// Curve and creature density balance.
		if (card->type != rules::CardType::land)
		{
			const std::size_t mv = static_cast<std::size_t>(std::clamp(card->cost.total(), 0, 5));
			if (curve_counts[mv] < ideal_curve[mv])
			{
				score += 0.25 + 0.15 * commitment_ramp;
			}
			else if (picks_made >= 10 && curve_counts[mv] > ideal_curve[mv] + 1)
			{
				score -= 0.25;
			}

			if (pool_non_lands >= 4 && card->type == rules::CardType::creature)
			{
				const double creature_ratio =
					static_cast<double>(pool_creatures) / static_cast<double>(pool_non_lands);
				if (creature_ratio < 0.60)
				{
					score += 0.45;
				}
			}
		}

		// Synergy nudges.
		int subtype_hits = 0;
		for (const std::string& st : card->subtypes)
		{
			const auto found = subtype_counts.find(st);
			if (found != subtype_counts.end())
			{
				subtype_hits += found->second;
			}
		}
		score += std::min(1.0, static_cast<double>(subtype_hits) * 0.25);

		if (pool_prowess > 0 &&
			(card->type == rules::CardType::instant || card->type == rules::CardType::sorcery ||
			 card->type == rules::CardType::artifact || card->type == rules::CardType::enchantment))
		{
			score += 0.4;
		}
		if (pool_lifegain_payoffs > 0 && card_gives_life(*card))
		{
			score += 0.4;
		}
		if (pool_counters > 0 && (card->keywords.has(rules::Keyword::flying) ||
								  card->keywords.has(rules::Keyword::trample) ||
								  card->keywords.has(rules::Keyword::double_strike)))
		{
			score += 0.25;
		}

		// Small deterministic tie-breaker.
		const double tie =
			static_cast<double>(mix_seed(seed, static_cast<std::uint64_t>(i)) & 0xFFFFU) / 65536.0 *
			0.05;
		score += tie;

		if (score > best_score)
		{
			best_score = score;
			best_index = i;
		}
	}

	return best_index;
}

std::vector<DeckEntry> build_ai_limited_deck(const PackData& pack,
											 const std::vector<std::string>& pool)
{
	const std::array<const rules::CardDef*, rules::mana_color_count> basics =
		collect_basic_lands(pack);
	const int target_size = std::max(1, pack.min_deck_size);
	const int ideal_lands =
		std::max(1, static_cast<int>(std::lround(static_cast<double>(target_size) * 0.425)));
	const int max_non_lands = std::max(0, target_size - ideal_lands);

	struct PoolCard
	{
		const rules::CardDef* def = nullptr;
		std::uint8_t mask = 0;
		double score = 0.0;
		bool used = false;
	};

	std::vector<PoolCard> non_lands;
	std::vector<PoolCard> dual_lands;
	for (const std::string& id : pool)
	{
		const rules::CardDef* card = find_card(pack, id);
		if (card == nullptr || card->is_token || is_basic_land(*card))
		{
			continue;
		}
		PoolCard pc;
		pc.def = card;
		pc.mask = card_color_mask(*card);
		pc.score = card_power_score(*card);
		if (card->type == rules::CardType::land)
		{
			dual_lands.push_back(pc);
		}
		else
		{
			non_lands.push_back(pc);
		}
	}

	// Evaluate all 10 two-color pairs to pick the strongest core.
	std::size_t best_c1 = 0;
	std::size_t best_c2 = 1;
	double best_pair_score = -1.0e9;

	for (std::size_t c1 = 0; c1 < rules::mana_color_count; ++c1)
	{
		for (std::size_t c2 = c1 + 1; c2 < rules::mana_color_count; ++c2)
		{
			const std::uint8_t pair_mask = static_cast<std::uint8_t>((1U << c1) | (1U << c2));
			std::vector<double> playable_scores;
			int creature_count = 0;
			double fixing_bonus = 0.0;

			for (const PoolCard& pc : non_lands)
			{
				if ((pc.mask & ~pair_mask) == 0)
				{
					playable_scores.push_back(pc.score);
					if (pc.def->type == rules::CardType::creature)
					{
						++creature_count;
					}
				}
			}
			for (const PoolCard& land : dual_lands)
			{
				if ((land.mask & pair_mask) == pair_mask)
				{
					fixing_bonus += 0.8;
				}
				else if ((land.mask & pair_mask) != 0)
				{
					fixing_bonus += 0.25;
				}
			}

			rules::compact_sort(playable_scores.begin(), playable_scores.end(),
								std::greater<double>{});
			const std::size_t take =
				std::min(playable_scores.size(), static_cast<std::size_t>(max_non_lands));
			double pair_score = fixing_bonus;
			for (std::size_t i = 0; i < take; ++i)
			{
				pair_score += playable_scores[i];
			}
			pair_score += static_cast<double>(std::min(creature_count, 14)) * 0.2;

			// Prefer pairs whose basic lands actually exist in this pack.
			if (basics[c1] != nullptr)
				pair_score += 2.0;
			if (basics[c2] != nullptr)
				pair_score += 2.0;

			if (pair_score > best_pair_score)
			{
				best_pair_score = pair_score;
				best_c1 = c1;
				best_c2 = c2;
			}
		}
	}

	const std::uint8_t best_pair_mask =
		static_cast<std::uint8_t>((1U << best_c1) | (1U << best_c2));

	rules::compact_sort(non_lands.begin(), non_lands.end(),
						[](const PoolCard& a, const PoolCard& b)
						{
							if (a.score != b.score)
							{
								return a.score > b.score;
							}
							return a.def->id < b.def->id;
						});

	std::map<std::string, int> counts;
	std::array<int, rules::mana_color_count> color_pips{};
	int non_land_selected = 0;

	auto add_non_land = [&](PoolCard& pc)
	{
		pc.used = true;
		++counts[pc.def->id];
		++non_land_selected;
		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			color_pips[c] += pc.def->cost.colored[c];
		}
	};

	// First pass: take best on-color/colorless playables up to max_non_lands.
	for (PoolCard& pc : non_lands)
	{
		if (non_land_selected >= max_non_lands)
		{
			break;
		}
		if ((pc.mask & ~best_pair_mask) == 0)
		{
			add_non_land(pc);
		}
	}

	// Second pass: if pool is short on playables in those 2 colors, splash best off-color cards.
	if (non_land_selected < max_non_lands)
	{
		std::vector<std::size_t> remaining;
		for (std::size_t i = 0; i < non_lands.size(); ++i)
		{
			if (!non_lands[i].used)
			{
				remaining.push_back(i);
			}
		}
		rules::compact_sort(remaining.begin(), remaining.end(),
							[&non_lands, best_pair_mask](std::size_t a, std::size_t b)
							{
								const int off_a = popcount_u8(
									static_cast<std::uint8_t>(non_lands[a].mask & ~best_pair_mask));
								const int off_b = popcount_u8(
									static_cast<std::uint8_t>(non_lands[b].mask & ~best_pair_mask));
								if (off_a != off_b)
								{
									return off_a < off_b;
								}
								return non_lands[a].score > non_lands[b].score;
							});
		for (const std::size_t idx : remaining)
		{
			if (non_land_selected >= max_non_lands)
			{
				break;
			}
			add_non_land(non_lands[idx]);
		}
	}

	int lands_placed = 0;
	const int land_budget = std::max(0, target_size - non_land_selected);
	std::array<int, rules::mana_color_count> color_supplied{};

	// Add matching dual lands from pool first.
	for (const PoolCard& land : dual_lands)
	{
		if (lands_placed >= land_budget)
		{
			break;
		}
		bool all_active = land.mask != 0;
		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			if ((land.mask & (1U << c)) != 0 && color_pips[c] <= 0)
			{
				all_active = false;
				break;
			}
		}
		if (!all_active)
		{
			continue;
		}
		++counts[land.def->id];
		++lands_placed;
		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			if ((land.mask & (1U << c)) != 0)
			{
				++color_supplied[c];
			}
		}
	}

	// Ensure each represented color with an available basic land gets at least 1 land.
	int total_pips = 0;
	for (std::size_t c = 0; c < rules::mana_color_count; ++c)
	{
		if (basics[c] != nullptr)
		{
			total_pips += color_pips[c];
		}
	}

	for (std::size_t c = 0; c < rules::mana_color_count && lands_placed < land_budget; ++c)
	{
		if (color_pips[c] > 0 && basics[c] != nullptr && color_supplied[c] == 0)
		{
			++counts[basics[c]->id];
			++color_supplied[c];
			++lands_placed;
		}
	}

	// Distribute remaining basic lands proportionally to color pip demand.
	while (lands_placed < land_budget)
	{
		int best_col = -1;
		double best_deficit = -1.0e9;

		if (total_pips > 0)
		{
			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				if (color_pips[c] <= 0 || basics[c] == nullptr)
				{
					continue;
				}
				const double desired =
					static_cast<double>(land_budget) *
					(static_cast<double>(color_pips[c]) / static_cast<double>(total_pips));
				const double deficit = desired - static_cast<double>(color_supplied[c]);
				if (deficit > best_deficit)
				{
					best_deficit = deficit;
					best_col = static_cast<int>(c);
				}
			}
		}
		else
		{
			// Colorless fallback: pick lowest-supplied available basic land.
			int min_count = 1000000;
			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				if (basics[c] == nullptr)
				{
					continue;
				}
				if (color_supplied[c] < min_count)
				{
					min_count = color_supplied[c];
					best_col = static_cast<int>(c);
				}
			}
		}

		if (best_col < 0)
		{
			break;
		}
		++counts[basics[static_cast<std::size_t>(best_col)]->id];
		++color_supplied[static_cast<std::size_t>(best_col)];
		++lands_placed;
	}

	std::vector<DeckEntry> deck;
	deck.reserve(counts.size());
	for (const auto& [card_id, count] : counts)
	{
		if (count > 0)
		{
			deck.push_back(DeckEntry{card_id, count});
		}
	}
	return deck;
}

std::vector<std::string> generate_sealed_pool(const PackData& pack, std::uint64_t seed,
											  std::string_view cube_id)
{
	if (!cube_id.empty())
	{
		if (const LimitedCubeDef* cube = find_limited_cube(pack, cube_id))
		{
			const int size = std::max(1, cube->sealed_pool_size);
			return deal_cube_slice(pack, *cube, seed, 0, static_cast<std::size_t>(size));
		}
	}

	std::vector<std::string> pool;
	pool.reserve(static_cast<std::size_t>(sealed_pool_size));
	// 3 packs of 12 cards (3 rares, 9 uncommons, 24 commons = 36 cards).
	constexpr int sealed_subpack_count = 3;
	constexpr int sealed_subpack_size = sealed_pool_size / sealed_subpack_count;
	for (int i = 0; i < sealed_subpack_count; ++i)
	{
		std::vector<std::string> sub = generate_limited_pack(
			pack, mix_seed(seed, static_cast<std::uint64_t>(i)), sealed_subpack_size);
		pool.insert(pool.end(), sub.begin(), sub.end());
	}
	return pool;
}

LimitedRunState start_sealed_run(const PackData& pack, std::uint64_t seed, bool is_keeper,
								 std::string_view cube_id)
{
	LimitedRunState run;
	run.format = LimitedFormat::sealed;
	run.stage = LimitedStage::deck_building;
	run.seed = seed;
	run.is_keeper = is_keeper;
	if (!cube_id.empty() && find_limited_cube(pack, cube_id) != nullptr)
	{
		run.cube_id = std::string(cube_id);
	}
	run.player_pool = generate_sealed_pool(pack, seed, run.cube_id);
	return run;
}

LimitedRunState start_draft_run(const PackData& pack, std::uint64_t seed, bool is_keeper,
								std::string_view cube_id)
{
	LimitedRunState run;
	run.format = LimitedFormat::draft;
	run.stage = LimitedStage::drafting;
	run.seed = seed;
	run.pack_index = 0;
	run.pick_index = 0;
	run.is_keeper = is_keeper;

	const LimitedCubeDef* cube = cube_id.empty() ? nullptr : find_limited_cube(pack, cube_id);
	if (cube != nullptr)
	{
		run.cube_id = cube->id;
	}
	const int active_pack_size = cube ? std::max(1, cube->pack_size) : draft_pack_size;

	bool any_card = false;
	for (std::size_t s = 0; s < limited_seat_count; ++s)
	{
		if (cube != nullptr)
		{
			const std::size_t offset = s * static_cast<std::size_t>(active_pack_size);
			run.current_packs[s] = deal_cube_slice(pack, *cube, seed, offset,
												   static_cast<std::size_t>(active_pack_size));
		}
		else
		{
			run.current_packs[s] = generate_limited_pack(pack, mix_seed(seed, s), active_pack_size);
		}
		if (!run.current_packs[s].empty())
		{
			any_card = true;
		}
	}
	if (!any_card)
	{
		run.stage = LimitedStage::deck_building;
	}
	return run;
}

bool make_draft_pick(LimitedRunState& run, const PackData& pack, std::size_t card_index)
{
	if (run.format != LimitedFormat::draft || run.stage != LimitedStage::drafting)
	{
		return false;
	}
	if (card_index >= run.current_packs[0].size())
	{
		return false;
	}

	const LimitedCubeDef* cube =
		run.cube_id.empty() ? nullptr : find_limited_cube(pack, run.cube_id);
	const int active_pack_count = cube ? std::max(1, cube->pack_count) : draft_pack_count;
	const int active_pack_size = cube ? std::max(1, cube->pack_size) : draft_pack_size;

	// Seat 0 (human player) picks.
	record_pack_signals(run.seat_memories[0], pack, run.current_packs[0], run.pick_index);
	std::string player_pick = std::move(run.current_packs[0][card_index]);
	run.current_packs[0].erase(run.current_packs[0].begin() +
							   static_cast<std::ptrdiff_t>(card_index));
	record_seat_pick(run.seat_memories[0], pack, player_pick);
	run.seat_pools[0].push_back(player_pick);
	run.player_pool.push_back(std::move(player_pick));

	// AI seats 1..3 read upstream signals and pick.
	for (std::size_t s = 1; s < limited_seat_count; ++s)
	{
		if (run.current_packs[s].empty())
		{
			continue;
		}
		record_pack_signals(run.seat_memories[s], pack, run.current_packs[s], run.pick_index);
		const std::uint64_t pick_seed = mix_seed(
			run.seed, static_cast<std::uint64_t>(run.pack_index * 1000 + run.pick_index * 16) + s);
		const std::size_t ai_idx = choose_ai_draft_pick(pack, run.current_packs[s],
														run.seat_pools[s], pick_seed,
														&run.seat_memories[s]);
		std::string ai_pick = std::move(run.current_packs[s][ai_idx]);
		run.current_packs[s].erase(run.current_packs[s].begin() +
								   static_cast<std::ptrdiff_t>(ai_idx));
		record_seat_pick(run.seat_memories[s], pack, ai_pick);
		run.seat_pools[s].push_back(std::move(ai_pick));
	}

	++run.pick_index;

	if (run.current_packs[0].empty() || run.pick_index >= active_pack_size)
	{
		++run.pack_index;
		run.pick_index = 0;
		if (run.pack_index >= active_pack_count)
		{
			for (auto& p : run.current_packs)
			{
				p.clear();
			}
			run.player_pool = run.seat_pools[0];
			run.stage = LimitedStage::deck_building;
		}
		else
		{
			for (std::size_t s = 0; s < limited_seat_count; ++s)
			{
				if (cube != nullptr)
				{
					const std::size_t offset =
						(static_cast<std::size_t>(run.pack_index) * limited_seat_count + s) *
						static_cast<std::size_t>(active_pack_size);
					run.current_packs[s] = deal_cube_slice(
						pack, *cube, run.seed, offset, static_cast<std::size_t>(active_pack_size));
				}
				else
				{
					const std::uint64_t pack_seed =
						mix_seed(run.seed, static_cast<std::uint64_t>(run.pack_index * 16) + s);
					run.current_packs[s] = generate_limited_pack(pack, pack_seed, active_pack_size);
				}
			}
		}
	}
	else
	{
		// Pass packs L / R / L (pack 0 left, pack 1 right, pack 2 left).
		const bool pass_left = (run.pack_index % 2) == 0;
		std::array<std::vector<std::string>, limited_seat_count> passed{};
		for (std::size_t s = 0; s < limited_seat_count; ++s)
		{
			const std::size_t dest = pass_left
										 ? ((s + 1) % limited_seat_count)
										 : ((s + limited_seat_count - 1) % limited_seat_count);
			passed[dest] = std::move(run.current_packs[s]);
		}
		run.current_packs = std::move(passed);
	}

	return true;
}

std::vector<DeckEntry> auto_build_limited_deck(const LimitedRunState& run, const PackData& pack)
{
	return build_ai_limited_deck(pack, run.player_pool);
}

LimitedDeckValidationResult validate_limited_deck(const LimitedRunState& run, const PackData& pack)
{
	return validate_entries_against_pool(run.player_deck, run.player_pool, pack);
}

bool confirm_limited_deck(LimitedRunState& run, const PackData& pack,
						  std::vector<DeckEntry> entries, std::string* out_error)
{
	if (run.stage != LimitedStage::deck_building)
	{
		if (out_error != nullptr)
		{
			*out_error = "Cannot confirm limited deck outside deck_building stage.";
		}
		return false;
	}

	const LimitedDeckValidationResult validation =
		validate_entries_against_pool(entries, run.player_pool, pack);
	if (!validation.valid)
	{
		if (out_error != nullptr)
		{
			*out_error = validation.error;
		}
		return false;
	}

	run.player_deck = merge_deck_entries(entries);
	run.rounds.clear();
	run.rounds.reserve(static_cast<std::size_t>(limited_round_count));

	for (int r = 0; r < limited_round_count; ++r)
	{
		std::vector<std::string> opp_pool;
		if (run.format == LimitedFormat::draft)
		{
			opp_pool = run.seat_pools[static_cast<std::size_t>(r + 1)];
		}
		else
		{
			opp_pool = generate_sealed_pool(
				pack, mix_seed(run.seed, static_cast<std::uint64_t>(1000 + r)), run.cube_id);
		}

		const std::vector<DeckEntry> opp_entries = build_ai_limited_deck(pack, opp_pool);
		LimitedMatchup matchup;
		matchup.round_index = r;
		matchup.opponent_name = limited_opponent_name(run.format, r);
		matchup.deck = expand_deck_entries(opp_entries);
		matchup.ai_tier = k_round_ai_tiers[static_cast<std::size_t>(r)];
		matchup.reward_currency = limited_round_reward_currency(run.is_keeper, r);
		matchup.completed = false;
		matchup.won = false;
		run.rounds.push_back(std::move(matchup));
	}

	run.current_round = 0;
	run.wins = 0;
	run.losses = 0;
	run.finished = false;
	run.won = false;
	run.stage = LimitedStage::gauntlet;
	return true;
}

void advance_limited_round(LimitedRunState& run, int outcome)
{
	if (run.finished || run.stage != LimitedStage::gauntlet || run.current_round < 0 ||
		static_cast<std::size_t>(run.current_round) >= run.rounds.size())
	{
		return;
	}

	// Draws replay the current round without advancing.
	if (outcome == 0)
	{
		return;
	}

	LimitedMatchup& matchup = run.rounds[static_cast<std::size_t>(run.current_round)];
	matchup.completed = true;
	if (outcome > 0)
	{
		matchup.won = true;
		++run.wins;
	}
	else
	{
		matchup.won = false;
		++run.losses;
	}

	++run.current_round;
	if (static_cast<std::size_t>(run.current_round) >= run.rounds.size())
	{
		run.finished = true;
		run.won = (run.wins == static_cast<int>(run.rounds.size()));
		run.stage = LimitedStage::finished;
	}
}
} // namespace manaclub::world
