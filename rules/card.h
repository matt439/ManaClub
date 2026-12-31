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
		artifact,
		enchantment,
	};

	enum class Keyword : std::uint8_t
	{
		flying,
		haste,
		first_strike,
		vigilance,
		deathtouch,
		trample,
		lifelink,
		reach,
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

	enum class CardRarity : std::uint8_t
	{
		common,
		uncommon,
		rare,
	};

	enum class TriggerEvent : std::uint8_t
	{
		when_enters,
		when_dies,
		when_attacks,
	};

	enum class EffectTarget : std::uint8_t
	{
		default_target,
		self,
		creature,
		friendly_creature,
		any,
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
		add_plus_counters,
		create_tokens,
		exile_creature,
		counter_spell,
	};

	struct SpellEffect
	{
		EffectKind kind = EffectKind::none;
		int amount = 0;
		int power_delta = 0;
		int toughness_delta = 0;
		EffectTarget target = EffectTarget::default_target;
		std::string token_card_id{};
	};

	struct TriggerDef
	{
		TriggerEvent event = TriggerEvent::when_enters;
		SpellEffect effect;
	};

	struct CardDef
	{
		std::string id;
		std::string name;
		ManaCost cost;
		CardType type = CardType::creature;
		CardRarity rarity = CardRarity::common;
		std::vector<std::string> subtypes;
		std::optional<ManaColor> produces;
		std::vector<ManaColor> produces_colors{};
		bool enters_tapped = false;
		std::optional<ManaColor> color;
		bool is_token = false;
		bool is_equipment = false;
		bool is_aura = false;
		ManaCost equip_cost{};
		int grants_power = 0;
		int grants_toughness = 0;
		KeywordFlags grants_keywords{};
		int power = 0;
		int toughness = 0;
		KeywordFlags keywords;
		SpellEffect effect;
		std::vector<TriggerDef> triggers;
		std::string rules_text;
		std::string flavor_text;
		std::string art;
	};

	bool card_produces_color(const CardDef& def, ManaColor color) noexcept;
	std::vector<ManaColor> card_mana_colors(const CardDef& def);

	std::string_view to_string(CardType type) noexcept;
	std::string_view to_string(CardRarity rarity) noexcept;
	std::string_view to_string(Keyword keyword) noexcept;
	std::string_view to_string(EffectKind kind) noexcept;
	std::string_view to_string(TriggerEvent event) noexcept;
	std::string_view to_string(EffectTarget target) noexcept;

	CardType parse_card_type(std::string_view text);
	CardRarity parse_card_rarity(std::string_view text);
	Keyword parse_keyword(std::string_view text);
	EffectKind parse_effect_kind(std::string_view text);
	TriggerEvent parse_trigger_event(std::string_view text);
	EffectTarget parse_effect_target(std::string_view text);
}
