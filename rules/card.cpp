#include "rules/card.h"

#include <stdexcept>
#include <string>

namespace manaclub::rules
{
	std::string_view to_string(CardType type) noexcept
	{
		switch (type)
		{
		case CardType::land: return "land";
		case CardType::creature: return "creature";
		case CardType::sorcery: return "sorcery";
		case CardType::instant: return "instant";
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
		}
		return "unknown";
	}

	std::string_view to_string(TriggerEvent event) noexcept
	{
		switch (event)
		{
		case TriggerEvent::when_enters: return "when_enters";
		case TriggerEvent::when_dies: return "when_dies";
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
		}
		return "unknown";
	}

	CardType parse_card_type(std::string_view text)
	{
		if (text == "land") return CardType::land;
		if (text == "creature") return CardType::creature;
		if (text == "sorcery") return CardType::sorcery;
		if (text == "instant") return CardType::instant;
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
		throw std::invalid_argument(
			"Unknown effect kind '" + std::string(text) + "'.");
	}

	TriggerEvent parse_trigger_event(std::string_view text)
	{
		if (text == "when_enters") return TriggerEvent::when_enters;
		if (text == "when_dies") return TriggerEvent::when_dies;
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
		throw std::invalid_argument(
			"Unknown effect target '" + std::string(text) + "'.");
	}
}
