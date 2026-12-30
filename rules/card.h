#pragma once

#include "rules/mana.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::rules
{
	enum class CardType : std::uint8_t
	{
		land,
		creature,
		sorcery,
		instant,
	};

	enum class Keyword : std::uint8_t
	{
		flying,
		haste,
		first_strike,
		vigilance,
		deathtouch,
	};

	struct KeywordFlags
	{
		std::uint32_t bits = 0;

		static constexpr std::uint32_t mask(Keyword keyword) noexcept
		{
			return std::uint32_t{ 1 } << static_cast<std::uint32_t>(keyword);
		}

		constexpr void add(Keyword keyword) noexcept
		{
			this->bits |= mask(keyword);
		}

		constexpr bool has(Keyword keyword) const noexcept
		{
			return (this->bits & mask(keyword)) != 0;
		}

		constexpr bool empty() const noexcept
		{
			return this->bits == 0;
		}

		bool operator==(const KeywordFlags& other) const = default;
	};

	enum class EffectKind : std::uint8_t
	{
		none,
		deal_damage,
		destroy_creature,
		tap_creature,
		buff_until_eot,
		draw_cards,
		gain_life,
	};

	struct SpellEffect
	{
		EffectKind kind = EffectKind::none;
		int amount = 0;
		int power_delta = 0;
		int toughness_delta = 0;
	};

	struct CardDef
	{
		std::string id;
		std::string name;
		ManaCost cost;
		CardType type = CardType::creature;
		std::vector<std::string> subtypes;
		std::optional<ManaColor> produces;
		int power = 0;
		int toughness = 0;
		KeywordFlags keywords;
		SpellEffect effect;
		std::string rules_text;
		std::string flavor_text;
	};

	std::string_view to_string(CardType type) noexcept;
	std::string_view to_string(Keyword keyword) noexcept;
	std::string_view to_string(EffectKind kind) noexcept;

	CardType parse_card_type(std::string_view text);
	Keyword parse_keyword(std::string_view text);
	EffectKind parse_effect_kind(std::string_view text);
}
