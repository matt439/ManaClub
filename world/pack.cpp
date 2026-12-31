#include "world/pack.h"

#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>

namespace manaclub::world
{
	namespace
	{
		bool is_valid_hex_string(std::string_view hex) noexcept
		{
			if (hex.size() != 6 && hex.size() != 8)
			{
				return false;
			}
			for (const char ch : hex)
			{
				const bool is_digit = ch >= '0' && ch <= '9';
				const bool is_lower = ch >= 'a' && ch <= 'f';
				const bool is_upper = ch >= 'A' && ch <= 'F';
				if (!is_digit && !is_lower && !is_upper)
				{
					return false;
				}
			}
			return true;
		}

		void validate_mana_cost(
			const std::string& pack_id,
			const std::string& card_id,
			const std::string& field_name,
			const rules::ManaCost& cost)
		{
			if (cost.generic < 0)
			{
				throw std::runtime_error(
					"Pack '" + pack_id + "' card '" + card_id + "' '" + field_name +
					"' generic cost must be >= 0.");
			}
			for (const int colored_cost : cost.colored)
			{
				if (colored_cost < 0)
				{
					throw std::runtime_error(
						"Pack '" + pack_id + "' card '" + card_id + "' '" + field_name +
						"' colored costs must be >= 0.");
				}
			}
		}

		bool is_targeted_effect(rules::EffectKind kind) noexcept
		{
			switch (kind)
			{
			case rules::EffectKind::deal_damage:
			case rules::EffectKind::destroy_creature:
			case rules::EffectKind::tap_creature:
			case rules::EffectKind::buff_until_eot:
			case rules::EffectKind::add_plus_counters:
			case rules::EffectKind::exile_creature:
			case rules::EffectKind::counter_spell:
			case rules::EffectKind::bounce_creature:
			case rules::EffectKind::destroy_support:
			case rules::EffectKind::reanimate_creature:
			case rules::EffectKind::return_from_graveyard:
			case rules::EffectKind::fight:
				return true;
			default:
				return false;
			}
		}

		void validate_effect(
			const std::string& pack_id,
			const std::string& card_id,
			const rules::SpellEffect& effect,
			bool is_trigger,
			std::optional<rules::TriggerEvent> trigger_event,
			const std::map<std::string, const rules::CardDef*>& card_map,
			bool allow_use_x = false)
		{
			const std::string context = is_trigger
				? "Pack '" + pack_id + "' card '" + card_id + "' trigger '" +
					std::string(rules::to_string(*trigger_event)) + "'"
				: "Pack '" + pack_id + "' card '" + card_id + "'";

			if (effect.use_x && !allow_use_x)
			{
				throw std::runtime_error(
					context + " cannot set 'use_x=true' unless card has 'has_x_cost=true' on a cast spell effect.");
			}

			if (!is_trigger && effect.target == rules::EffectTarget::self)
			{
				throw std::runtime_error(
					context + " non-trigger spell cannot use target 'self'.");
			}
			if (is_trigger && trigger_event == rules::TriggerEvent::when_dies &&
				effect.target == rules::EffectTarget::self)
			{
				throw std::runtime_error(
					context + " cannot use target 'self'.");
			}

			if (effect.kind != rules::EffectKind::create_tokens &&
				!effect.token_card_id.empty())
			{
				throw std::runtime_error(
					context + " cannot specify 'token_id' unless kind is 'create_tokens'.");
			}

			if (effect.kind != rules::EffectKind::add_mana &&
				effect.mana_color.has_value())
			{
				throw std::runtime_error(
					context + " cannot specify 'mana_color' unless kind is 'add_mana'.");
			}

			switch (effect.kind)
			{
			case rules::EffectKind::add_plus_counters:
				if (!effect.use_x && effect.amount < 1)
				{
					throw std::runtime_error(
						context + " 'add_plus_counters' requires amount >= 1.");
				}
				if (effect.use_x && effect.amount < 0)
				{
					throw std::runtime_error(
						context + " 'add_plus_counters' requires amount >= 0.");
				}
				if (effect.target == rules::EffectTarget::any)
				{
					throw std::runtime_error(
						context + " 'add_plus_counters' cannot use target 'any'.");
				}
				break;
			case rules::EffectKind::deal_damage:
			case rules::EffectKind::deal_damage_all:
			case rules::EffectKind::draw_cards:
			case rules::EffectKind::gain_life:
			case rules::EffectKind::mill:
			case rules::EffectKind::discard_opponent:
				if (!effect.use_x && effect.amount < 1)
				{
					throw std::runtime_error(
						context + " '" + std::string(rules::to_string(effect.kind)) +
						"' requires amount >= 1.");
				}
				if (effect.use_x && effect.amount < 0)
				{
					throw std::runtime_error(
						context + " '" + std::string(rules::to_string(effect.kind)) +
						"' requires amount >= 0.");
				}
				break;
			case rules::EffectKind::scry:
				if (!effect.use_x && (effect.amount < 1 || effect.amount > 5))
				{
					throw std::runtime_error(
						context + " 'scry' requires amount in [1, 5].");
				}
				if (effect.use_x && effect.amount < 0)
				{
					throw std::runtime_error(
						context + " 'scry' requires amount >= 0.");
				}
				break;
			case rules::EffectKind::add_mana:
				if (effect.amount < 1)
				{
					throw std::runtime_error(
						context + " 'add_mana' requires amount >= 1.");
				}
				if (!effect.mana_color.has_value())
				{
					throw std::runtime_error(
						context + " 'add_mana' requires 'mana_color'.");
				}
				break;
			case rules::EffectKind::bounce_creature:
			case rules::EffectKind::destroy_support:
				if (effect.target == rules::EffectTarget::any ||
					effect.target == rules::EffectTarget::self)
				{
					throw std::runtime_error(
						context + " '" + std::string(rules::to_string(effect.kind)) +
						"' cannot use target '" +
						std::string(rules::to_string(effect.target)) + "'.");
				}
				break;
			case rules::EffectKind::reanimate_creature:
			case rules::EffectKind::return_from_graveyard:
				if (effect.target != rules::EffectTarget::default_target)
				{
					throw std::runtime_error(
						context + " '" + std::string(rules::to_string(effect.kind)) +
						"' must use default target.");
				}
				break;
			case rules::EffectKind::create_tokens:
			{
				if (!effect.use_x && effect.amount < 1)
				{
					throw std::runtime_error(
						context + " 'create_tokens' requires amount >= 1.");
				}
				if (effect.use_x && effect.amount < 0)
				{
					throw std::runtime_error(
						context + " 'create_tokens' requires amount >= 0.");
				}
				if (effect.target != rules::EffectTarget::default_target)
				{
					throw std::runtime_error(
						context + " 'create_tokens' must use default target.");
				}
				if (effect.token_card_id.empty())
				{
					throw std::runtime_error(
						context + " 'create_tokens' requires non-empty 'token_id'.");
				}
				const auto found = card_map.find(effect.token_card_id);
				if (found == card_map.end())
				{
					throw std::runtime_error(
						context + " 'create_tokens' references unknown token_id '" +
						effect.token_card_id + "'.");
				}
				if (!found->second->is_token || found->second->type != rules::CardType::creature)
				{
					throw std::runtime_error(
						context + " 'create_tokens' token_id '" +
						effect.token_card_id + "' must reference a creature card with is_token=true.");
				}
				break;
			}
			case rules::EffectKind::exile_creature:
				if (effect.target == rules::EffectTarget::any ||
					effect.target == rules::EffectTarget::self)
				{
					throw std::runtime_error(
						context + " 'exile_creature' cannot use target '" +
						std::string(rules::to_string(effect.target)) + "'.");
				}
				break;
			case rules::EffectKind::counter_spell:
			case rules::EffectKind::destroy_all_creatures:
				if (effect.target != rules::EffectTarget::default_target)
				{
					throw std::runtime_error(
						context + " '" + std::string(rules::to_string(effect.kind)) +
						"' must use default target.");
				}
				break;
			case rules::EffectKind::drain_life:
				if (!effect.use_x && effect.amount < 1)
				{
					throw std::runtime_error(
						context + " 'drain_life' requires amount >= 1.");
				}
				if (effect.use_x && effect.amount < 0)
				{
					throw std::runtime_error(
						context + " 'drain_life' requires amount >= 0.");
				}
				break;
			case rules::EffectKind::fight:
				if (effect.target == rules::EffectTarget::any ||
					effect.target == rules::EffectTarget::self)
				{
					throw std::runtime_error(
						context + " 'fight' cannot use target '" +
						std::string(rules::to_string(effect.target)) + "'.");
				}
				break;
			case rules::EffectKind::opponent_sacrifices:
				if (effect.amount < 0)
				{
					throw std::runtime_error(
						context + " 'opponent_sacrifices' requires amount >= 0.");
				}
				if (effect.target != rules::EffectTarget::default_target)
				{
					throw std::runtime_error(
						context + " 'opponent_sacrifices' must use default target.");
				}
				break;
			case rules::EffectKind::fetch_basic_land:
				if (effect.target != rules::EffectTarget::default_target)
				{
					throw std::runtime_error(
						context + " 'fetch_basic_land' must use default target.");
				}
				break;
			case rules::EffectKind::none:
			case rules::EffectKind::destroy_creature:
			case rules::EffectKind::tap_creature:
			case rules::EffectKind::buff_until_eot:
				break;
			}
		}
	}

	const rules::CardDef* find_card(const PackData& pack, std::string_view card_id) noexcept
	{
		for (const rules::CardDef& card : pack.cards)
		{
			if (card.id == card_id)
			{
				return &card;
			}
		}
		return nullptr;
	}

	const DeckDef* find_deck(const PackData& pack, std::string_view deck_id) noexcept
	{
		for (const DeckDef& deck : pack.decks)
		{
			if (deck.id == deck_id)
			{
				return &deck;
			}
		}
		return nullptr;
	}

	const ClubDef* find_club(const PackData& pack, std::string_view club_id) noexcept
	{
		for (const ClubDef& club : pack.clubs)
		{
			if (club.id == club_id)
			{
				return &club;
			}
		}
		return nullptr;
	}

	const BoosterDef* find_booster(const PackData& pack, std::string_view booster_id) noexcept
	{
		for (const BoosterDef& booster : pack.boosters)
		{
			if (booster.id == booster_id)
			{
				return &booster;
			}
		}
		return nullptr;
	}

	const PuzzleDef* find_puzzle(const PackData& pack, std::string_view puzzle_id) noexcept
	{
		for (const PuzzleDef& puzzle : pack.puzzles)
		{
			if (puzzle.id == puzzle_id)
			{
				return &puzzle;
			}
		}
		return nullptr;
	}

	bool card_matches_booster_slot(const rules::CardDef& card, const BoosterSlot& slot) noexcept
	{
		if (card.type == rules::CardType::land || card.is_token)
		{
			return false;
		}
		if (card.rarity != slot.rarity)
		{
			return false;
		}
		if (slot.colors.empty())
		{
			return true;
		}
		for (const rules::ManaColor color : slot.colors)
		{
			if (card.cost.colored[rules::color_index(color)] > 0)
			{
				return true;
			}
		}
		return false;
	}

	std::vector<std::string> expand_deck(const DeckDef& deck)
	{
		std::vector<std::string> expanded;
		for (const DeckEntry& entry : deck.entries)
		{
			if (entry.count > 0)
			{
				expanded.insert(expanded.end(), static_cast<std::size_t>(entry.count), entry.card_id);
			}
		}
		return expanded;
	}

	void synthesize_default_boosters(PackData& pack)
	{
		if (!pack.boosters.empty())
		{
			return;
		}

		bool has_common = false;
		bool has_uncommon = false;
		bool has_rare = false;
		for (const rules::CardDef& card : pack.cards)
		{
			if (card.type == rules::CardType::land || card.is_token)
			{
				continue;
			}
			switch (card.rarity)
			{
			case rules::CardRarity::common: has_common = true; break;
			case rules::CardRarity::uncommon: has_uncommon = true; break;
			case rules::CardRarity::rare: has_rare = true; break;
			}
		}

		if (!has_common && !has_uncommon && !has_rare)
		{
			return;
		}

		BoosterDef booster;
		booster.id = "core_booster";
		booster.name = "Core Booster";
		booster.price = 100;
		booster.required_badges = 0;
		if (has_common)
		{
			const int common_count = (has_uncommon || has_rare) ? 3 : 5;
			booster.slots.push_back({ rules::CardRarity::common, common_count, {} });
		}
		if (has_uncommon)
		{
			booster.slots.push_back({ rules::CardRarity::uncommon, 1, {} });
		}
		if (has_rare)
		{
			booster.slots.push_back({ rules::CardRarity::rare, 1, {} });
		}
		pack.boosters.push_back(std::move(booster));
	}

	void validate_pack(const PackData& pack)
	{
		if (pack.schema_version != 1)
		{
			throw std::runtime_error(
				"Pack '" + pack.id + "' has unsupported schema_version " +
				std::to_string(pack.schema_version) + " (expected 1).");
		}
		if (pack.id.empty())
		{
			throw std::runtime_error("Pack 'id' must not be empty.");
		}
		if (pack.display_name.empty())
		{
			throw std::runtime_error("Pack '" + pack.id + "' 'display_name' must not be empty.");
		}
		if (pack.currency_name.empty())
		{
			throw std::runtime_error("Pack '" + pack.id + "' 'currency_name' must not be empty.");
		}
		if (pack.min_deck_size < 1)
		{
			throw std::runtime_error("Pack '" + pack.id + "' 'min_deck_size' must be >= 1.");
		}
		if (pack.max_copies_per_card < 1)
		{
			throw std::runtime_error("Pack '" + pack.id + "' 'max_copies_per_card' must be >= 1.");
		}
		if (pack.max_creature_slots < 1)
		{
			throw std::runtime_error("Pack '" + pack.id + "' 'max_creature_slots' must be >= 1.");
		}
		if (pack.max_support_slots < 1)
		{
			throw std::runtime_error("Pack '" + pack.id + "' 'max_support_slots' must be >= 1.");
		}
		if (pack.duplicate_refund.common < 0 ||
			pack.duplicate_refund.uncommon < 0 ||
			pack.duplicate_refund.rare < 0)
		{
			throw std::runtime_error(
				"Pack '" + pack.id + "' 'duplicate_refund' values must be >= 0.");
		}

		if (pack.palette.name.empty())
		{
			throw std::runtime_error("Pack '" + pack.id + "' palette 'name' must not be empty.");
		}
		if (pack.palette.max_colors < 2 || pack.palette.max_colors > 256)
		{
			throw std::runtime_error(
				"Pack '" + pack.id + "' palette 'max_colors' must be in [2, 256].");
		}
		const std::pair<const char*, std::string_view> palette_colors[] = {
			{ "bg_hex", pack.palette.bg_hex },
			{ "panel_hex", pack.palette.panel_hex },
			{ "border_hex", pack.palette.border_hex },
			{ "accent_hex", pack.palette.accent_hex },
			{ "text_hex", pack.palette.text_hex },
		};
		for (const auto& [field, value] : palette_colors)
		{
			if (!is_valid_hex_string(value))
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' palette '" + field + "' value '" +
					std::string(value) + "' must be RRGGBB or RRGGBBAA without '#'.");
			}
		}

		std::map<std::string, const rules::CardDef*> card_map;
		for (const rules::CardDef& card : pack.cards)
		{
			if (card.id.empty())
			{
				throw std::runtime_error("Pack '" + pack.id + "' contains a card with empty id.");
			}
			if (card.name.empty())
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' card '" + card.id + "' has empty name.");
			}
			if (!card_map.emplace(card.id, &card).second)
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' has duplicate card id '" + card.id + "'.");
			}
			if (card.is_token && card.type != rules::CardType::creature)
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' token card '" + card.id +
					"' must have type 'creature'.");
			}
			if (card.type == rules::CardType::land)
			{
				if (!card.produces.has_value() && card.produces_colors.empty())
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' land card '" + card.id +
						"' must define 'produces' or non-empty 'produces_colors'.");
				}
			}
			else if (card.produces.has_value() || !card.produces_colors.empty())
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' non-land card '" + card.id +
					"' cannot define 'produces' or 'produces_colors'.");
			}
			if (card.is_equipment && card.type != rules::CardType::artifact)
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' card '" + card.id +
					"' sets 'is_equipment=true' but type is not 'artifact'.");
			}
			if (card.is_aura && card.type != rules::CardType::enchantment)
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' card '" + card.id +
					"' sets 'is_aura=true' but type is not 'enchantment'.");
			}
			if (card.equip_cost.generic < 0)
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' card '" + card.id +
					"' 'equip_cost' generic cost must be >= 0.");
			}
			for (const int colored_cost : card.equip_cost.colored)
			{
				if (colored_cost < 0)
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' card '" + card.id +
						"' 'equip_cost' colored costs must be >= 0.");
				}
			}
			if (!card.equip_cost.empty() && !card.is_equipment)
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' card '" + card.id +
					"' cannot specify 'equip_cost' unless 'is_equipment=true'.");
			}
			if ((card.grants_power != 0 || card.grants_toughness != 0 || !card.grants_keywords.empty()) &&
				!card.is_equipment && !card.is_aura)
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' card '" + card.id +
					"' cannot specify 'grants_power', 'grants_toughness', or 'grants_keywords' unless 'is_equipment=true' or 'is_aura=true'.");
			}
			if (card.cycling_cost.has_value())
			{
				validate_mana_cost(pack.id, card.id, "cycling_cost", *card.cycling_cost);
			}
			if (card.flashback_cost.has_value())
			{
				validate_mana_cost(pack.id, card.id, "flashback_cost", *card.flashback_cost);
				if (card.type != rules::CardType::instant &&
					card.type != rules::CardType::sorcery)
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' card '" + card.id +
						"' cannot specify 'flashback_cost' unless type is 'instant' or 'sorcery'.");
				}
			}
			if (card.additional_cost.kind != rules::AdditionalCostKind::none &&
				card.additional_cost.count < 1)
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' card '" + card.id +
					"' 'additional_cost.count' must be >= 1.");
			}
			if (card.ward_cost < 0)
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' card '" + card.id +
					"' 'ward_cost' must be >= 0.");
			}
			if (card.type == rules::CardType::creature)
			{
				if (card.power < 0 || card.toughness < 1)
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' creature card '" + card.id +
						"' must have power >= 0 and toughness >= 1.");
				}
			}
		}

		for (const rules::CardDef& card : pack.cards)
		{
			if (card.effect.kind != rules::EffectKind::none && !card.effects.empty())
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' card '" + card.id +
					"' cannot specify both 'effect' and 'effects'.");
			}
			validate_effect(pack.id, card.id, card.effect, false, std::nullopt, card_map, card.has_x_cost);
			int targeted_count = 0;
			for (const rules::SpellEffect& eff : card.effects)
			{
				validate_effect(pack.id, card.id, eff, false, std::nullopt, card_map, card.has_x_cost);
				if (is_targeted_effect(eff.kind))
				{
					++targeted_count;
				}
			}
			if (targeted_count > 1)
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' card '" + card.id +
					"' 'effects' allows at most one targeted sub-effect.");
			}
			if (!card.modal_options.empty())
			{
				if (card.modal_options.size() < 2 || card.modal_options.size() > 4)
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' card '" + card.id +
						"' 'modal_options' must contain 0 or 2..4 entries.");
				}
				if (card.effect.kind != rules::EffectKind::none || !card.effects.empty())
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' card '" + card.id +
						"' cannot specify 'modal_options' together with top-level 'effect' or 'effects'.");
				}
				for (std::size_t mi = 0; mi < card.modal_options.size(); ++mi)
				{
					const rules::ModalOption& opt = card.modal_options[mi];
					if (opt.label.empty())
					{
						throw std::runtime_error(
							"Pack '" + pack.id + "' card '" + card.id +
							"' modal_options[" + std::to_string(mi) + "] requires non-empty 'label'.");
					}
					if (opt.effect.kind != rules::EffectKind::none && !opt.effects.empty())
					{
						throw std::runtime_error(
							"Pack '" + pack.id + "' card '" + card.id +
							"' modal_options[" + std::to_string(mi) + "] cannot specify both 'effect' and 'effects'.");
					}
					if (opt.effect.kind == rules::EffectKind::none && opt.effects.empty())
					{
						throw std::runtime_error(
							"Pack '" + pack.id + "' card '" + card.id +
							"' modal_options[" + std::to_string(mi) + "] must define an effect.");
					}
					validate_effect(pack.id, card.id, opt.effect, false, std::nullopt, card_map, card.has_x_cost);
					int mode_targeted = 0;
					for (const rules::SpellEffect& eff : opt.effects)
					{
						validate_effect(pack.id, card.id, eff, false, std::nullopt, card_map, card.has_x_cost);
						if (is_targeted_effect(eff.kind))
						{
							++mode_targeted;
						}
					}
					if (mode_targeted > 1)
					{
						throw std::runtime_error(
							"Pack '" + pack.id + "' card '" + card.id +
							"' modal_options[" + std::to_string(mi) + "] allows at most one targeted sub-effect.");
					}
				}
			}
			if (!card.saga_chapters.empty())
			{
				if (card.type != rules::CardType::enchantment || card.is_aura)
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' card '" + card.id +
						"' 'saga_chapters' is only allowed on non-aura enchantments.");
				}
				for (std::size_t ci = 0; ci < card.saga_chapters.size(); ++ci)
				{
					const rules::SagaChapterDef& ch = card.saga_chapters[ci];
					const int expected_chapter = static_cast<int>(ci) + 1;
					if (ch.chapter != expected_chapter)
					{
						throw std::runtime_error(
							"Pack '" + pack.id + "' card '" + card.id +
							"' saga_chapters[" + std::to_string(ci) + "] must have contiguous chapter " +
							std::to_string(expected_chapter) + " (got " + std::to_string(ch.chapter) + ").");
					}
					if (ch.label.empty())
					{
						throw std::runtime_error(
							"Pack '" + pack.id + "' card '" + card.id +
							"' saga_chapters[" + std::to_string(ci) + "] requires non-empty 'label'.");
					}
					if (ch.effect.kind != rules::EffectKind::none && !ch.effects.empty())
					{
						throw std::runtime_error(
							"Pack '" + pack.id + "' card '" + card.id +
							"' saga_chapters[" + std::to_string(ci) + "] cannot specify both 'effect' and 'effects'.");
					}
					if (ch.effect.kind == rules::EffectKind::none && ch.effects.empty())
					{
						throw std::runtime_error(
							"Pack '" + pack.id + "' card '" + card.id +
							"' saga_chapters[" + std::to_string(ci) + "] must define an effect.");
					}
					validate_effect(pack.id, card.id, ch.effect, false, std::nullopt, card_map, false);
					int ch_targeted = 0;
					for (const rules::SpellEffect& eff : ch.effects)
					{
						validate_effect(pack.id, card.id, eff, false, std::nullopt, card_map, false);
						if (is_targeted_effect(eff.kind))
						{
							++ch_targeted;
						}
					}
					if (ch_targeted > 1)
					{
						throw std::runtime_error(
							"Pack '" + pack.id + "' card '" + card.id +
							"' saga_chapters[" + std::to_string(ci) + "] allows at most one targeted sub-effect.");
					}
				}
			}
			if (!card.activated_abilities.empty() && card.type == rules::CardType::land)
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' land card '" + card.id +
					"' cannot define 'activated_abilities'.");
			}
			for (std::size_t ai = 0; ai < card.activated_abilities.size(); ++ai)
			{
				const rules::ActivatedAbilityDef& ab = card.activated_abilities[ai];
				if (ab.label.empty())
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' card '" + card.id +
						"' activated_abilities[" + std::to_string(ai) + "] requires non-empty 'label'.");
				}
				if (ab.mana_cost.generic < 0)
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' card '" + card.id +
						"' activated_abilities[" + std::to_string(ai) + "] generic mana_cost must be >= 0.");
				}
				for (const int col : ab.mana_cost.colored)
				{
					if (col < 0)
					{
						throw std::runtime_error(
							"Pack '" + pack.id + "' card '" + card.id +
							"' activated_abilities[" + std::to_string(ai) + "] colored mana_cost must be >= 0.");
					}
				}
				if (ab.effect.kind != rules::EffectKind::none && !ab.effects.empty())
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' card '" + card.id +
						"' activated_abilities[" + std::to_string(ai) + "] cannot specify both 'effect' and 'effects'.");
				}
				if (ab.effect.kind == rules::EffectKind::none && ab.effects.empty())
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' card '" + card.id +
						"' activated_abilities[" + std::to_string(ai) + "] must define an effect.");
				}
				validate_effect(pack.id, card.id, ab.effect, false, std::nullopt, card_map);
				int ab_targeted = 0;
				for (const rules::SpellEffect& eff : ab.effects)
				{
					validate_effect(pack.id, card.id, eff, false, std::nullopt, card_map);
					if (eff.kind == rules::EffectKind::deal_damage ||
						eff.kind == rules::EffectKind::destroy_creature ||
						eff.kind == rules::EffectKind::tap_creature ||
						eff.kind == rules::EffectKind::buff_until_eot ||
						eff.kind == rules::EffectKind::add_plus_counters ||
						eff.kind == rules::EffectKind::exile_creature ||
						eff.kind == rules::EffectKind::counter_spell ||
						eff.kind == rules::EffectKind::bounce_creature ||
						eff.kind == rules::EffectKind::destroy_support ||
						eff.kind == rules::EffectKind::reanimate_creature ||
						eff.kind == rules::EffectKind::return_from_graveyard)
					{
						++ab_targeted;
					}
				}
				if (ab_targeted > 1)
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' card '" + card.id +
						"' activated_abilities[" + std::to_string(ai) + "] allows at most one targeted sub-effect.");
				}
			}
			if (!card.static_buffs.empty())
			{
				const bool can_have_static =
					card.type == rules::CardType::creature ||
					card.type == rules::CardType::artifact ||
					card.type == rules::CardType::enchantment;
				if (!can_have_static || card.is_equipment || card.is_aura)
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' card '" + card.id +
						"' 'static_buffs' is only valid on creatures or non-aura/non-equipment supports.");
				}
				for (std::size_t bi = 0; bi < card.static_buffs.size(); ++bi)
				{
					const rules::StaticBuffDef& buff = card.static_buffs[bi];
					if (buff.power_delta == 0 && buff.toughness_delta == 0 && buff.keywords.empty())
					{
						throw std::runtime_error(
							"Pack '" + pack.id + "' card '" + card.id +
							"' static_buffs[" + std::to_string(bi) + "] must modify power, toughness, or keywords.");
					}
				}
			}
			for (const rules::TriggerDef& trigger : card.triggers)
			{
				validate_effect(pack.id, card.id, trigger.effect, true, trigger.event, card_map);
			}
		}

		std::set<std::string> deck_ids;
		for (const DeckDef& deck : pack.decks)
		{
			if (deck.id.empty())
			{
				throw std::runtime_error("Pack '" + pack.id + "' contains a deck with empty id.");
			}
			if (deck.name.empty())
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' deck '" + deck.id + "' has empty name.");
			}
			if (!deck_ids.insert(deck.id).second)
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' has duplicate deck id '" + deck.id + "'.");
			}

			std::map<std::string, int> counts;
			int total_cards = 0;
			for (const DeckEntry& entry : deck.entries)
			{
				if (entry.count < 1)
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' deck '" + deck.id + "' card '" +
						entry.card_id + "' count must be >= 1.");
				}
				const auto found = card_map.find(entry.card_id);
				if (found == card_map.end())
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' deck '" + deck.id +
						"' references unknown card '" + entry.card_id + "'.");
				}
				if (found->second->is_token)
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' deck '" + deck.id +
						"' cannot contain token card '" + entry.card_id + "'.");
				}
				const bool is_basic_land =
					found->second->type == rules::CardType::land &&
					found->second->produces_colors.size() <= 1;
				const int new_count = (counts[entry.card_id] += entry.count);
				if (!is_basic_land &&
					new_count > pack.max_copies_per_card)
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' deck '" + deck.id + "' has " +
						std::to_string(new_count) + " copies of '" + entry.card_id +
						"' (max " + std::to_string(pack.max_copies_per_card) + ").");
				}
				total_cards += entry.count;
			}
			if (total_cards < pack.min_deck_size)
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' deck '" + deck.id + "' has " +
					std::to_string(total_cards) + " cards (minimum " +
					std::to_string(pack.min_deck_size) + ").");
			}
		}

		if (pack.starter_deck_ids.empty())
		{
			throw std::runtime_error(
				"Pack '" + pack.id + "' 'starter_decks' must not be empty.");
		}
		for (const std::string& starter_id : pack.starter_deck_ids)
		{
			if (!deck_ids.contains(starter_id))
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' starter_decks references unknown deck '" +
					starter_id + "'.");
			}
		}

		std::set<std::string> booster_ids;
		for (const BoosterDef& booster : pack.boosters)
		{
			if (booster.id.empty())
			{
				throw std::runtime_error("Pack '" + pack.id + "' contains a booster with empty id.");
			}
			if (booster.name.empty())
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' booster '" + booster.id + "' has empty name.");
			}
			if (booster.price < 0)
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' booster '" + booster.id + "' price must be >= 0.");
			}
			if (booster.required_badges < 0)
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' booster '" + booster.id +
					"' required_badges must be >= 0.");
			}
			if (booster.slots.empty())
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' booster '" + booster.id +
					"' must define at least one slot.");
			}
			if (!booster_ids.insert(booster.id).second)
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' has duplicate booster id '" + booster.id + "'.");
			}

			for (std::size_t i = 0; i < booster.slots.size(); ++i)
			{
				const BoosterSlot& slot = booster.slots[i];
				if (slot.count < 1)
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' booster '" + booster.id + "' slot " +
						std::to_string(i) + " count must be >= 1.");
				}
				int match_count = 0;
				for (const rules::CardDef& card : pack.cards)
				{
					if (card_matches_booster_slot(card, slot))
					{
						++match_count;
					}
				}
				if (match_count < 1)
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' booster '" + booster.id + "' slot " +
						std::to_string(i) + " rarity '" +
						std::string(rules::to_string(slot.rarity)) +
						"' matches no non-land cards.");
				}
			}
		}

		std::set<std::string> club_ids;
		std::set<std::string> npc_ids;
		for (const ClubDef& club : pack.clubs)
		{
			if (club.id.empty())
			{
				throw std::runtime_error("Pack '" + pack.id + "' contains a club with empty id.");
			}
			if (club.name.empty())
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' club '" + club.id + "' has empty name.");
			}
			if (club.badge_name.empty())
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' club '" + club.id + "' has empty badge_name.");
			}
			if (club.required_badges < 0)
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' club '" + club.id +
					"' required_badges must be >= 0.");
			}
			if (!club_ids.insert(club.id).second)
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' has duplicate club id '" + club.id + "'.");
			}
			for (const NpcDef& npc : club.npcs)
			{
				if (npc.id.empty())
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' club '" + club.id +
						"' contains an NPC with empty id.");
				}
				if (npc.name.empty())
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' NPC '" + npc.id + "' has empty name.");
				}
				if (npc.title.empty())
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' NPC '" + npc.id + "' has empty title.");
				}
				if (npc.greeting.empty())
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' NPC '" + npc.id + "' has empty greeting.");
				}
				if (npc.reward_currency < 0)
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' NPC '" + npc.id +
						"' reward_currency must be >= 0.");
				}
				if (!npc_ids.insert(npc.id).second)
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' has duplicate NPC id '" + npc.id + "'.");
				}
				if (!deck_ids.contains(npc.deck_id))
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' NPC '" + npc.id +
						"' references unknown deck '" + npc.deck_id + "'.");
				}
				if (!npc.reward_booster_id.empty() && !booster_ids.contains(npc.reward_booster_id))
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' NPC '" + npc.id +
						"' references unknown reward_booster_id '" +
						npc.reward_booster_id + "'.");
				}
				if (!npc.rematch_deck_id.empty() && !deck_ids.contains(npc.rematch_deck_id))
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' NPC '" + npc.id +
						"' references unknown rematch_deck_id '" +
						npc.rematch_deck_id + "'.");
				}
			}
		}

		std::set<std::string> puzzle_ids;
		for (const PuzzleDef& puzzle : pack.puzzles)
		{
			validate_puzzle(puzzle, pack.cards);
			if (!puzzle_ids.insert(puzzle.id).second)
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' has duplicate puzzle id '" + puzzle.id + "'.");
			}
		}
	}
}
