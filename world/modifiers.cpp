#include "world/modifiers.h"

#include <cctype>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::world
{
	namespace
	{
		inline constexpr int tribal_min_creatures = 2;

		std::string ascii_lower(std::string_view text)
		{
			std::string out;
			out.reserve(text.size());
			for (const char ch : text)
			{
				out.push_back(static_cast<char>(
					std::tolower(static_cast<unsigned char>(ch))));
			}
			return out;
		}

		void append_error(
			ModifierLegalityResult& result,
			std::string msg,
			int offending_delta)
		{
			result.legal = false;
			result.offending_count += offending_delta;
			result.errors.push_back(std::move(msg));
		}

		std::string join_errors(const std::vector<std::string>& errors)
		{
			if (errors.empty())
			{
				return {};
			}
			std::string combined = errors.front();
			for (std::size_t i = 1; i < errors.size(); ++i)
			{
				combined += " ";
				combined += errors[i];
			}
			return combined;
		}
	}

	const std::vector<ModifierInfo>& all_modifiers()
	{
		static const std::vector<ModifierInfo> modifiers = {
			{
				rules::DuelModifier::none,
				std::string(rules::to_string(rules::DuelModifier::none)),
				"Standard",
				"STD",
				"Standard duel rules with no special modifiers.",
				std::nullopt,
				0,
			},
			{
				rules::DuelModifier::pauper,
				std::string(rules::to_string(rules::DuelModifier::pauper)),
				"Pauper",
				"PAUP",
				"Only basic lands and common cards are legal.",
				rules::ModifierFlag::pauper,
				rules::ModifierFlags::mask(rules::ModifierFlag::peasant),
			},
			{
				rules::DuelModifier::singleton,
				std::string(rules::to_string(rules::DuelModifier::singleton)),
				"Singleton",
				"1X",
				"At most 1 copy of each non-basic card.",
				rules::ModifierFlag::singleton,
				0,
			},
			{
				rules::DuelModifier::turbo_mana,
				std::string(rules::to_string(rules::DuelModifier::turbo_mana)),
				"Turbo Mana",
				"2LND",
				"Players may play up to 2 lands each turn.",
				rules::ModifierFlag::turbo_mana,
				0,
			},
			{
				rules::DuelModifier::fast_start,
				std::string(rules::to_string(rules::DuelModifier::fast_start)),
				"Fast Start",
				"15HP",
				"Both players start the duel at 15 life.",
				rules::ModifierFlag::fast_start,
				0,
			},
			{
				rules::DuelModifier::emblem_power,
				std::string(rules::to_string(rules::DuelModifier::emblem_power)),
				"Power Emblem",
				"+1+1",
				"All creatures get +1/+1.",
				rules::ModifierFlag::emblem_power,
				0,
			},
			{
				rules::DuelModifier::emblem_draw,
				std::string(rules::to_string(rules::DuelModifier::emblem_draw)),
				"Draw Emblem",
				"+DRW",
				"Players draw 1 extra card on their draw step.",
				rules::ModifierFlag::emblem_draw,
				0,
			},
		};
		return modifiers;
	}

	const ModifierInfo& modifier_info(rules::DuelModifier modifier) noexcept
	{
		const std::vector<ModifierInfo>& modifiers = all_modifiers();
		for (const ModifierInfo& info : modifiers)
		{
			if (info.modifier == modifier)
			{
				return info;
			}
		}
		return modifiers.front();
	}

	const std::vector<ModifierInfo>& all_modifier_flags()
	{
		static const std::vector<ModifierInfo> flags = {
			{
				rules::DuelModifier::pauper,
				std::string(rules::to_string(rules::ModifierFlag::pauper)),
				"Pauper",
				"PAUP",
				"Only basic lands and common cards are legal.",
				rules::ModifierFlag::pauper,
				rules::ModifierFlags::mask(rules::ModifierFlag::peasant),
			},
			{
				rules::DuelModifier::none,
				std::string(rules::to_string(rules::ModifierFlag::peasant)),
				"Peasant",
				"PEAS",
				"No non-basic rares; at most 5 non-basic uncommons.",
				rules::ModifierFlag::peasant,
				rules::ModifierFlags::mask(rules::ModifierFlag::pauper),
			},
			{
				rules::DuelModifier::singleton,
				std::string(rules::to_string(rules::ModifierFlag::singleton)),
				"Singleton",
				"1X",
				"At most 1 copy of each non-basic card.",
				rules::ModifierFlag::singleton,
				0,
			},
			{
				rules::DuelModifier::none,
				std::string(rules::to_string(rules::ModifierFlag::tribal)),
				"Tribal",
				"TRIB",
				"At least 12 non-lands or 50% (2+) creatures share 1 subtype.",
				rules::ModifierFlag::tribal,
				0,
			},
			{
				rules::DuelModifier::turbo_mana,
				std::string(rules::to_string(rules::ModifierFlag::turbo_mana)),
				"Turbo Mana",
				"2LND",
				"Players may play up to 2 lands each turn.",
				rules::ModifierFlag::turbo_mana,
				0,
			},
			{
				rules::DuelModifier::fast_start,
				std::string(rules::to_string(rules::ModifierFlag::fast_start)),
				"Fast Start",
				"15HP",
				"Both players start the duel at 15 life.",
				rules::ModifierFlag::fast_start,
				0,
			},
			{
				rules::DuelModifier::emblem_power,
				std::string(rules::to_string(rules::ModifierFlag::emblem_power)),
				"Power Emblem",
				"+1+1",
				"All creatures get +1/+1.",
				rules::ModifierFlag::emblem_power,
				0,
			},
			{
				rules::DuelModifier::emblem_draw,
				std::string(rules::to_string(rules::ModifierFlag::emblem_draw)),
				"Draw Emblem",
				"+DRW",
				"Players draw 1 extra card on their draw step.",
				rules::ModifierFlag::emblem_draw,
				0,
			},
		};
		return flags;
	}

	const ModifierInfo& modifier_flag_info(rules::ModifierFlag flag) noexcept
	{
		const std::vector<ModifierInfo>& flags = all_modifier_flags();
		for (const ModifierInfo& info : flags)
		{
			if (info.flag.has_value() && *info.flag == flag)
			{
				return info;
			}
		}
		return flags.front();
	}

	std::uint32_t modifier_conflicts_mask(rules::ModifierFlag flag) noexcept
	{
		return modifier_flag_info(flag).conflicts_mask;
	}

	bool modifiers_conflict(rules::ModifierFlags flags, std::string* out_reason)
	{
		if (flags.has(rules::ModifierFlag::pauper) &&
			flags.has(rules::ModifierFlag::peasant))
		{
			if (out_reason != nullptr)
			{
				*out_reason = "Pauper and Peasant cannot be active together.";
			}
			return true;
		}
		return false;
	}

	rules::ModifierFlags toggle_modifier_flag(
		rules::ModifierFlags current,
		rules::ModifierFlag flag) noexcept
	{
		if (current.has(flag))
		{
			current.remove(flag);
			return current;
		}
		current.bits &= ~modifier_conflicts_mask(flag);
		current.add(flag);
		return current;
	}

	std::string format_modifiers_label(rules::ModifierFlags flags)
	{
		if (flags.empty())
		{
			return "Standard";
		}
		std::string out;
		for (const ModifierInfo& info : all_modifier_flags())
		{
			if (info.flag.has_value() && flags.has(*info.flag))
			{
				if (!out.empty())
				{
					out += " + ";
				}
				out += info.label;
			}
		}
		return out.empty() ? "Standard" : out;
	}

	std::string format_modifiers_short(rules::ModifierFlags flags)
	{
		if (flags.empty())
		{
			return "STD";
		}
		std::string out;
		for (const ModifierInfo& info : all_modifier_flags())
		{
			if (info.flag.has_value() && flags.has(*info.flag))
			{
				if (!out.empty())
				{
					out += "+";
				}
				out += info.short_tag;
			}
		}
		return out.empty() ? "STD" : out;
	}

	ModifierLegalityResult validate_deck_for_modifier(
		const std::vector<DeckEntry>& entries,
		const PackData& pack,
		rules::DuelModifier modifier)
	{
		return validate_deck_for_modifiers(
			entries, pack, rules::ModifierFlags::from_modifier(modifier));
	}

	ModifierLegalityResult validate_deck_for_modifiers(
		const std::vector<DeckEntry>& entries,
		const PackData& pack,
		rules::ModifierFlags modifiers)
	{
		return validate_deck_for_modifiers(entries, {}, pack, modifiers);
	}

	ModifierLegalityResult validate_deck_for_modifiers(
		const std::vector<DeckEntry>& maindeck,
		const std::vector<DeckEntry>& sideboard,
		const PackData& pack,
		rules::ModifierFlags modifiers)
	{
		ModifierLegalityResult result;
		if (modifiers.empty())
		{
			return result;
		}

		std::string conflict_reason;
		if (modifiers_conflict(modifiers, &conflict_reason))
		{
			append_error(result, std::move(conflict_reason), 1);
		}

		const bool check_pauper = modifiers.has(rules::ModifierFlag::pauper);
		const bool check_peasant = modifiers.has(rules::ModifierFlag::peasant);
		const bool check_singleton = modifiers.has(rules::ModifierFlag::singleton);
		const bool check_tribal = modifiers.has(rules::ModifierFlag::tribal);
		if (!check_pauper && !check_peasant && !check_singleton && !check_tribal)
		{
			result.error = join_errors(result.errors);
			return result;
		}

		auto accumulate_counts = [](
			std::map<std::string, int>& counts,
			const std::vector<DeckEntry>& deck_entries)
		{
			for (const DeckEntry& entry : deck_entries)
			{
				if (entry.count <= 0)
				{
					continue;
				}
				counts[entry.card_id] += entry.count;
			}
		};

		std::map<std::string, int> maindeck_counts;
		std::map<std::string, int> merged_counts;
		if (check_tribal)
		{
			accumulate_counts(maindeck_counts, maindeck);
		}
		if (check_pauper || check_peasant || check_singleton)
		{
			if (check_tribal)
			{
				merged_counts = maindeck_counts;
			}
			else
			{
				accumulate_counts(merged_counts, maindeck);
			}
			accumulate_counts(merged_counts, sideboard);
		}

		int pauper_offending = 0;
		std::string pauper_first_label;
		rules::CardRarity pauper_first_rarity = rules::CardRarity::common;

		int peasant_rares = 0;
		std::string peasant_first_rare;
		int peasant_uncommons = 0;

		int singleton_offending = 0;
		std::string singleton_first_label;
		int singleton_first_count = 0;

		for (const auto& [card_id, count] : merged_counts)
		{
			const rules::CardDef* card = find_card(pack, card_id);
			if (card == nullptr)
			{
				continue;
			}
			const std::string label = card->name.empty() ? card_id : card->name;

			if (check_pauper && !is_basic_land(*card) &&
				card->rarity != rules::CardRarity::common)
			{
				if (pauper_offending == 0)
				{
					pauper_first_label = label;
					pauper_first_rarity = card->rarity;
				}
				++pauper_offending;
			}

			if (check_peasant && !is_basic_land(*card))
			{
				if (card->rarity == rules::CardRarity::rare)
				{
					if (peasant_rares == 0)
					{
						peasant_first_rare = label;
					}
					++peasant_rares;
				}
				else if (card->rarity == rules::CardRarity::uncommon)
				{
					peasant_uncommons += count;
				}
			}

			if (check_singleton && !is_basic_land(*card) && count > 1)
			{
				if (singleton_offending == 0)
				{
					singleton_first_label = label;
					singleton_first_count = count;
				}
				++singleton_offending;
			}
		}

		int total_creatures = 0;
		std::map<std::string, int> subtype_nonlands;
		std::map<std::string, int> subtype_creatures;
		std::map<std::string, std::string> subtype_display;

		if (check_tribal)
		{
			for (const auto& [card_id, count] : maindeck_counts)
			{
				const rules::CardDef* card = find_card(pack, card_id);
				if (card == nullptr || card->type == rules::CardType::land)
				{
					continue;
				}
				if (card->type == rules::CardType::creature)
				{
					total_creatures += count;
				}
				std::set<std::string> card_subtypes;
				for (const std::string& st : card->subtypes)
				{
					if (st.empty())
					{
						continue;
					}
					std::string key = ascii_lower(st);
					if (card_subtypes.insert(key).second)
					{
						subtype_display.try_emplace(key, st);
						subtype_nonlands[key] += count;
						if (card->type == rules::CardType::creature)
						{
							subtype_creatures[key] += count;
						}
					}
				}
			}
		}

		if (pauper_offending > 0)
		{
			const std::string extra = pauper_offending > 1
				? " (+" + std::to_string(pauper_offending - 1) + " more)"
				: std::string{};
			append_error(
				result,
				"Pauper allows only basic lands and common cards: '" +
					pauper_first_label + "' is " +
					std::string(rules::to_string(pauper_first_rarity)) + extra + ".",
				pauper_offending);
		}

		if (peasant_rares > 0)
		{
			const std::string extra = peasant_rares > 1
				? " (+" + std::to_string(peasant_rares - 1) + " more)"
				: std::string{};
			append_error(
				result,
				"Peasant forbids non-basic rare cards: '" + peasant_first_rare +
					"' is rare" + extra + ".",
				peasant_rares);
		}
		if (peasant_uncommons > peasant_max_uncommons)
		{
			append_error(
				result,
				"Peasant allows at most " + std::to_string(peasant_max_uncommons) +
					" non-basic uncommon cards (found " +
					std::to_string(peasant_uncommons) + ").",
				peasant_uncommons - peasant_max_uncommons);
		}

		if (singleton_offending > 0)
		{
			const std::string extra = singleton_offending > 1
				? " (+" + std::to_string(singleton_offending - 1) + " more)"
				: std::string{};
			append_error(
				result,
				"Singleton allows at most 1 copy of non-basic cards: '" +
					singleton_first_label + "' x" + std::to_string(singleton_first_count) +
					extra + ".",
				singleton_offending);
		}

		if (check_tribal)
		{
			bool tribal_ok = false;
			std::string best_subtype;
			int best_nonlands = 0;
			int best_creatures = 0;

			for (const auto& [key, nonland_count] : subtype_nonlands)
			{
				const auto cit = subtype_creatures.find(key);
				const int creature_count = (cit != subtype_creatures.end()) ? cit->second : 0;
				const bool meets_nonland = nonland_count >= tribal_min_nonlands;
				const bool meets_creatures =
					(total_creatures > 0) &&
					(creature_count >= tribal_min_creatures) &&
					(creature_count * 2 >= total_creatures);
				if (meets_nonland || meets_creatures)
				{
					tribal_ok = true;
					break;
				}
				if (nonland_count > best_nonlands ||
					(nonland_count == best_nonlands && creature_count > best_creatures))
				{
					best_nonlands = nonland_count;
					best_creatures = creature_count;
					best_subtype = subtype_display[key];
				}
			}

			if (!tribal_ok)
			{
				if (best_subtype.empty())
				{
					append_error(
						result,
						"Tribal requires >= " + std::to_string(tribal_min_nonlands) +
							" non-land cards or >= 50% of creatures (min " +
							std::to_string(tribal_min_creatures) +
							") sharing 1 subtype (no subtypes found).",
						1);
				}
				else
				{
					append_error(
						result,
						"Tribal requires >= " + std::to_string(tribal_min_nonlands) +
							" non-land cards or >= 50% of creatures (min " +
							std::to_string(tribal_min_creatures) +
							") sharing 1 subtype (best: '" +
							best_subtype + "' with " + std::to_string(best_nonlands) +
							" non-lands, " + std::to_string(best_creatures) + "/" +
							std::to_string(total_creatures) + " creatures).",
						1);
				}
			}
		}

		result.error = join_errors(result.errors);
		return result;
	}
}
