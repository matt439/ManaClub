#include "rules/card.h"

#include <algorithm>
#include <stdexcept>
#include <string>

namespace manaclub::rules
{
	ResolvedEffectList resolved_effects(
		const SpellEffect& single,
		const std::vector<SpellEffect>& multi)
	{
		ResolvedEffectList result;
		if (!multi.empty())
		{
			result.multi_view = multi;
			return result;
		}
		if (single.kind != EffectKind::none)
		{
			result.inline_single[0] = single;
			result.inline_count = 1;
		}
		return result;
	}

	bool is_pure_mana_ability(const ActivatedAbilityDef& ability) noexcept
	{
		if (!ability.effects.empty())
		{
			for (const SpellEffect& eff : ability.effects)
			{
				if (eff.kind != EffectKind::add_mana)
				{
					return false;
				}
			}
			return true;
		}
		return ability.effect.kind == EffectKind::add_mana;
	}

	bool card_has_subtype(const CardDef& def, std::string_view subtype) noexcept
	{
		if (subtype.empty())
		{
			return true;
		}
		for (const std::string& st : def.subtypes)
		{
			if (st == subtype)
			{
				return true;
			}
		}
		return false;
	}

	bool is_saga(const CardDef& def) noexcept
	{
		return def.type == CardType::enchantment && !def.is_aura && !def.saga_chapters.empty();
	}

	bool card_produces_color(const CardDef& def, ManaColor color) noexcept
	{
		if (def.produces.has_value() && *def.produces == color)
		{
			return true;
		}
		for (const ManaColor c : def.produces_colors)
		{
			if (c == color)
			{
				return true;
			}
		}
		return false;
	}

	ManaColorList card_mana_colors(const CardDef& def) noexcept
	{
		ManaColorList colors;
		auto push_unique = [&colors](ManaColor c) noexcept
		{
			if (!colors.contains(c))
			{
				colors.push_back(c);
			}
		};
		if (def.produces.has_value())
		{
			push_unique(*def.produces);
		}
		for (const ManaColor c : def.produces_colors)
		{
			push_unique(c);
		}
		return colors;
	}

	ManaColorFlags card_color_flags(const CardDef& def) noexcept
	{
		ManaColorFlags mask;
		if (def.color.has_value())
		{
			mask.add(*def.color);
			return mask;
		}
		if (def.type != CardType::land)
		{
			for (std::size_t c = 0; c < mana_color_count; ++c)
			{
				if (def.cost.colored[c] > 0)
				{
					mask.add(static_cast<ManaColor>(c));
				}
			}
		}
		return mask;
	}

	bool source_matches_protection(
		ManaColorFlags target_protection,
		const CardDef* source_def) noexcept
	{
		if (target_protection.empty() || source_def == nullptr)
		{
			return false;
		}
		const ManaColorFlags src = card_color_flags(*source_def);
		return (target_protection.bits & src.bits) != 0;
	}

	std::string_view to_string(CardType type) noexcept
	{
		switch (type)
		{
		case CardType::land: return "land";
		case CardType::creature: return "creature";
		case CardType::sorcery: return "sorcery";
		case CardType::instant: return "instant";
		case CardType::artifact: return "artifact";
		case CardType::enchantment: return "enchantment";
		}
		return "unknown";
	}

	std::string_view to_string(CardRarity rarity) noexcept
	{
		switch (rarity)
		{
		case CardRarity::common: return "common";
		case CardRarity::uncommon: return "uncommon";
		case CardRarity::rare: return "rare";
		}
		return "unknown";
	}

	std::string_view to_string(Keyword keyword) noexcept
	{
		switch (keyword)
		{
		case Keyword::flying: return "flying";
		case Keyword::haste: return "haste";
		case Keyword::first_strike: return "first_strike";
		case Keyword::vigilance: return "vigilance";
		case Keyword::deathtouch: return "deathtouch";
		case Keyword::trample: return "trample";
		case Keyword::lifelink: return "lifelink";
		case Keyword::reach: return "reach";
		case Keyword::menace: return "menace";
		case Keyword::hexproof: return "hexproof";
		case Keyword::indestructible: return "indestructible";
		case Keyword::defender: return "defender";
		case Keyword::flash: return "flash";
		case Keyword::double_strike: return "double_strike";
		case Keyword::prowess: return "prowess";
		case Keyword::cant_attack: return "cant_attack";
		case Keyword::cant_block: return "cant_block";
		}
		return "unknown";
	}

	std::string_view to_string(EffectKind kind) noexcept
	{
		switch (kind)
		{
		case EffectKind::none: return "none";
		case EffectKind::deal_damage: return "deal_damage";
		case EffectKind::destroy_creature: return "destroy_creature";
		case EffectKind::tap_creature: return "tap_creature";
		case EffectKind::buff_until_eot: return "buff_until_eot";
		case EffectKind::draw_cards: return "draw_cards";
		case EffectKind::gain_life: return "gain_life";
		case EffectKind::add_plus_counters: return "add_plus_counters";
		case EffectKind::create_tokens: return "create_tokens";
		case EffectKind::exile_creature: return "exile_creature";
		case EffectKind::counter_spell: return "counter_spell";
		case EffectKind::deal_damage_all: return "deal_damage_all";
		case EffectKind::destroy_all_creatures: return "destroy_all_creatures";
		case EffectKind::bounce_creature: return "bounce_creature";
		case EffectKind::destroy_support: return "destroy_support";
		case EffectKind::scry: return "scry";
		case EffectKind::mill: return "mill";
		case EffectKind::discard_opponent: return "discard_opponent";
		case EffectKind::reanimate_creature: return "reanimate_creature";
		case EffectKind::return_from_graveyard: return "return_from_graveyard";
		case EffectKind::add_mana: return "add_mana";
		case EffectKind::fight: return "fight";
		case EffectKind::opponent_sacrifices: return "opponent_sacrifices";
		case EffectKind::drain_life: return "drain_life";
		case EffectKind::fetch_basic_land: return "fetch_basic_land";
		case EffectKind::create_token_copy: return "create_token_copy";
		case EffectKind::prevent_combat_damage: return "prevent_combat_damage";
		case EffectKind::add_shield_counters: return "add_shield_counters";
		case EffectKind::add_minus_counters: return "add_minus_counters";
		case EffectKind::add_keyword_counter: return "add_keyword_counter";
		case EffectKind::add_stun_counters: return "add_stun_counters";
		case EffectKind::add_charge_counters: return "add_charge_counters";
		}
		return "unknown";
	}

	std::string_view to_string(TriggerEvent event) noexcept
	{
		switch (event)
		{
		case TriggerEvent::when_enters: return "when_enters";
		case TriggerEvent::when_dies: return "when_dies";
		case TriggerEvent::when_attacks: return "when_attacks";
		case TriggerEvent::when_deals_combat_damage: return "when_deals_combat_damage";
		case TriggerEvent::at_upkeep: return "at_upkeep";
		case TriggerEvent::at_end_step: return "at_end_step";
		case TriggerEvent::when_cast_noncreature: return "when_cast_noncreature";
		case TriggerEvent::when_gains_life: return "when_gains_life";
		case TriggerEvent::when_any_creature_dies: return "when_any_creature_dies";
		case TriggerEvent::when_land_enters: return "when_land_enters";
		case TriggerEvent::when_other_creature_enters: return "when_other_creature_enters";
		case TriggerEvent::when_blocks: return "when_blocks";
		case TriggerEvent::when_becomes_blocked: return "when_becomes_blocked";
		case TriggerEvent::when_cast_self: return "when_cast_self";
		case TriggerEvent::when_cast_creature: return "when_cast_creature";
		case TriggerEvent::when_leaves_battlefield: return "when_leaves_battlefield";
		}
		return "unknown";
	}

	std::string_view to_string(EffectTarget target) noexcept
	{
		switch (target)
		{
		case EffectTarget::default_target: return "default_target";
		case EffectTarget::self: return "self";
		case EffectTarget::creature: return "creature";
		case EffectTarget::friendly_creature: return "friendly_creature";
		case EffectTarget::any: return "any";
		case EffectTarget::attacking_creature: return "attacking_creature";
		case EffectTarget::blocking_creature: return "blocking_creature";
		}
		return "unknown";
	}

	std::string_view to_string(StaticBuffScope scope) noexcept
	{
		switch (scope)
		{
		case StaticBuffScope::friendly_creatures: return "friendly_creatures";
		case StaticBuffScope::other_friendly_creatures: return "other_friendly_creatures";
		case StaticBuffScope::all_creatures: return "all_creatures";
		case StaticBuffScope::opponent_creatures: return "opponent_creatures";
		}
		return "unknown";
	}

	std::string_view to_string(CostModifierScope scope) noexcept
	{
		switch (scope)
		{
		case CostModifierScope::controller_spells: return "controller_spells";
		case CostModifierScope::opponent_spells: return "opponent_spells";
		case CostModifierScope::all_spells: return "all_spells";
		case CostModifierScope::controller_abilities: return "controller_abilities";
		}
		return "unknown";
	}

	std::string_view to_string(PermanentScope scope) noexcept
	{
		switch (scope)
		{
		case PermanentScope::none: return "none";
		case PermanentScope::opponent_permanents: return "opponent_permanents";
		case PermanentScope::opponent_creatures: return "opponent_creatures";
		case PermanentScope::opponent_lands: return "opponent_lands";
		case PermanentScope::opponent_artifacts: return "opponent_artifacts";
		case PermanentScope::all_permanents: return "all_permanents";
		case PermanentScope::all_creatures: return "all_creatures";
		case PermanentScope::all_lands: return "all_lands";
		case PermanentScope::all_artifacts: return "all_artifacts";
		}
		return "unknown";
	}

	std::string_view to_string(AdditionalCostKind kind) noexcept
	{
		switch (kind)
		{
		case AdditionalCostKind::none: return "none";
		case AdditionalCostKind::sacrifice_creature: return "sacrifice_creature";
		case AdditionalCostKind::discard_card: return "discard_card";
		}
		return "unknown";
	}

	std::string_view to_string(ReplacementKind kind) noexcept
	{
		switch (kind)
		{
		case ReplacementKind::none: return "none";
		case ReplacementKind::enters_with_plus_counters: return "enters_with_plus_counters";
		case ReplacementKind::exile_instead_of_graveyard: return "exile_instead_of_graveyard";
		case ReplacementKind::prevent_next_damage: return "prevent_next_damage";
		case ReplacementKind::double_tokens: return "double_tokens";
		}
		return "unknown";
	}

	CardType parse_card_type(std::string_view text)
	{
		if (text == "land") return CardType::land;
		if (text == "creature") return CardType::creature;
		if (text == "sorcery") return CardType::sorcery;
		if (text == "instant") return CardType::instant;
		if (text == "artifact") return CardType::artifact;
		if (text == "enchantment") return CardType::enchantment;
		throw std::invalid_argument(
			"Unknown card type '" + std::string(text) + "'.");
	}

	CardRarity parse_card_rarity(std::string_view text)
	{
		if (text == "common") return CardRarity::common;
		if (text == "uncommon") return CardRarity::uncommon;
		if (text == "rare") return CardRarity::rare;
		throw std::invalid_argument(
			"Unknown card rarity '" + std::string(text) + "'.");
	}

	Keyword parse_keyword(std::string_view text)
	{
		if (text == "flying") return Keyword::flying;
		if (text == "haste") return Keyword::haste;
		if (text == "first_strike") return Keyword::first_strike;
		if (text == "vigilance") return Keyword::vigilance;
		if (text == "deathtouch") return Keyword::deathtouch;
		if (text == "trample") return Keyword::trample;
		if (text == "lifelink") return Keyword::lifelink;
		if (text == "reach") return Keyword::reach;
		if (text == "menace") return Keyword::menace;
		if (text == "hexproof") return Keyword::hexproof;
		if (text == "indestructible") return Keyword::indestructible;
		if (text == "defender") return Keyword::defender;
		if (text == "flash") return Keyword::flash;
		if (text == "double_strike") return Keyword::double_strike;
		if (text == "prowess") return Keyword::prowess;
		if (text == "cant_attack") return Keyword::cant_attack;
		if (text == "cant_block") return Keyword::cant_block;
		throw std::invalid_argument(
			"Unknown keyword '" + std::string(text) + "'.");
	}

	EffectKind parse_effect_kind(std::string_view text)
	{
		if (text == "none") return EffectKind::none;
		if (text == "deal_damage") return EffectKind::deal_damage;
		if (text == "destroy_creature") return EffectKind::destroy_creature;
		if (text == "tap_creature") return EffectKind::tap_creature;
		if (text == "buff_until_eot") return EffectKind::buff_until_eot;
		if (text == "draw_cards") return EffectKind::draw_cards;
		if (text == "gain_life") return EffectKind::gain_life;
		if (text == "add_plus_counters") return EffectKind::add_plus_counters;
		if (text == "create_tokens") return EffectKind::create_tokens;
		if (text == "exile_creature") return EffectKind::exile_creature;
		if (text == "counter_spell") return EffectKind::counter_spell;
		if (text == "deal_damage_all") return EffectKind::deal_damage_all;
		if (text == "destroy_all_creatures") return EffectKind::destroy_all_creatures;
		if (text == "bounce_creature") return EffectKind::bounce_creature;
		if (text == "destroy_support") return EffectKind::destroy_support;
		if (text == "scry") return EffectKind::scry;
		if (text == "mill") return EffectKind::mill;
		if (text == "discard_opponent") return EffectKind::discard_opponent;
		if (text == "reanimate_creature") return EffectKind::reanimate_creature;
		if (text == "return_from_graveyard") return EffectKind::return_from_graveyard;
		if (text == "add_mana") return EffectKind::add_mana;
		if (text == "fight") return EffectKind::fight;
		if (text == "opponent_sacrifices") return EffectKind::opponent_sacrifices;
		if (text == "drain_life") return EffectKind::drain_life;
		if (text == "fetch_basic_land") return EffectKind::fetch_basic_land;
		if (text == "create_token_copy") return EffectKind::create_token_copy;
		if (text == "prevent_combat_damage") return EffectKind::prevent_combat_damage;
		if (text == "add_shield_counters") return EffectKind::add_shield_counters;
		if (text == "add_minus_counters") return EffectKind::add_minus_counters;
		if (text == "add_keyword_counter") return EffectKind::add_keyword_counter;
		if (text == "add_stun_counters") return EffectKind::add_stun_counters;
		if (text == "add_charge_counters") return EffectKind::add_charge_counters;
		throw std::invalid_argument(
			"Unknown effect kind '" + std::string(text) + "'.");
	}

	TriggerEvent parse_trigger_event(std::string_view text)
	{
		if (text == "when_enters") return TriggerEvent::when_enters;
		if (text == "when_dies") return TriggerEvent::when_dies;
		if (text == "when_attacks") return TriggerEvent::when_attacks;
		if (text == "when_deals_combat_damage") return TriggerEvent::when_deals_combat_damage;
		if (text == "at_upkeep") return TriggerEvent::at_upkeep;
		if (text == "at_end_step") return TriggerEvent::at_end_step;
		if (text == "when_cast_noncreature") return TriggerEvent::when_cast_noncreature;
		if (text == "when_gains_life") return TriggerEvent::when_gains_life;
		if (text == "when_any_creature_dies") return TriggerEvent::when_any_creature_dies;
		if (text == "when_land_enters") return TriggerEvent::when_land_enters;
		if (text == "when_other_creature_enters") return TriggerEvent::when_other_creature_enters;
		if (text == "when_blocks") return TriggerEvent::when_blocks;
		if (text == "when_becomes_blocked") return TriggerEvent::when_becomes_blocked;
		if (text == "when_cast_self") return TriggerEvent::when_cast_self;
		if (text == "when_cast_creature") return TriggerEvent::when_cast_creature;
		if (text == "when_leaves_battlefield") return TriggerEvent::when_leaves_battlefield;
		throw std::invalid_argument(
			"Unknown trigger event '" + std::string(text) + "'.");
	}

	EffectTarget parse_effect_target(std::string_view text)
	{
		if (text == "default_target") return EffectTarget::default_target;
		if (text == "self") return EffectTarget::self;
		if (text == "creature") return EffectTarget::creature;
		if (text == "friendly_creature") return EffectTarget::friendly_creature;
		if (text == "any") return EffectTarget::any;
		if (text == "attacking_creature") return EffectTarget::attacking_creature;
		if (text == "blocking_creature") return EffectTarget::blocking_creature;
		throw std::invalid_argument(
			"Unknown effect target '" + std::string(text) + "'.");
	}

	StaticBuffScope parse_static_buff_scope(std::string_view text)
	{
		if (text == "friendly_creatures") return StaticBuffScope::friendly_creatures;
		if (text == "other_friendly_creatures") return StaticBuffScope::other_friendly_creatures;
		if (text == "all_creatures") return StaticBuffScope::all_creatures;
		if (text == "opponent_creatures") return StaticBuffScope::opponent_creatures;
		throw std::invalid_argument(
			"Unknown static buff scope '" + std::string(text) + "'.");
	}

	CostModifierScope parse_cost_modifier_scope(std::string_view text)
	{
		if (text == "controller_spells") return CostModifierScope::controller_spells;
		if (text == "opponent_spells") return CostModifierScope::opponent_spells;
		if (text == "all_spells") return CostModifierScope::all_spells;
		if (text == "controller_abilities") return CostModifierScope::controller_abilities;
		throw std::invalid_argument(
			"Unknown cost modifier scope '" + std::string(text) + "'.");
	}

	PermanentScope parse_permanent_scope(std::string_view text)
	{
		if (text == "none") return PermanentScope::none;
		if (text == "opponent_permanents") return PermanentScope::opponent_permanents;
		if (text == "opponent_creatures") return PermanentScope::opponent_creatures;
		if (text == "opponent_lands") return PermanentScope::opponent_lands;
		if (text == "opponent_artifacts") return PermanentScope::opponent_artifacts;
		if (text == "all_permanents") return PermanentScope::all_permanents;
		if (text == "all_creatures") return PermanentScope::all_creatures;
		if (text == "all_lands") return PermanentScope::all_lands;
		if (text == "all_artifacts") return PermanentScope::all_artifacts;
		throw std::invalid_argument(
			"Unknown permanent scope '" + std::string(text) + "'.");
	}

	AdditionalCostKind parse_additional_cost_kind(std::string_view text)
	{
		if (text == "none") return AdditionalCostKind::none;
		if (text == "sacrifice_creature") return AdditionalCostKind::sacrifice_creature;
		if (text == "discard_card") return AdditionalCostKind::discard_card;
		throw std::invalid_argument(
			"Unknown additional cost kind '" + std::string(text) + "'.");
	}

	ReplacementKind parse_replacement_kind(std::string_view text)
	{
		if (text == "none") return ReplacementKind::none;
		if (text == "enters_with_plus_counters") return ReplacementKind::enters_with_plus_counters;
		if (text == "exile_instead_of_graveyard") return ReplacementKind::exile_instead_of_graveyard;
		if (text == "prevent_next_damage") return ReplacementKind::prevent_next_damage;
		if (text == "double_tokens") return ReplacementKind::double_tokens;
		throw std::invalid_argument(
			"Unknown replacement kind '" + std::string(text) + "'.");
	}
}
