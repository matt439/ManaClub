#pragma once

#include "rules/mana.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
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
	ally,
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
	menace,
	hexproof,
	indestructible,
	defender,
	flash,
	double_strike,
	prowess,
	cant_attack,
	cant_block,
};

struct KeywordFlags
{
	std::uint32_t bits = 0;

	static constexpr std::uint32_t mask(Keyword keyword) noexcept
	{
		return std::uint32_t{1} << static_cast<std::uint32_t>(keyword);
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

struct ManaColorFlags
{
	std::uint8_t bits = 0;

	static constexpr std::uint8_t mask(ManaColor color) noexcept
	{
		return static_cast<std::uint8_t>(std::uint8_t{1} << static_cast<unsigned>(color));
	}

	constexpr void add(ManaColor color) noexcept
	{
		this->bits = static_cast<std::uint8_t>(this->bits | mask(color));
	}

	constexpr void remove(ManaColor color) noexcept
	{
		this->bits = static_cast<std::uint8_t>(this->bits & ~mask(color));
	}

	constexpr void clear() noexcept
	{
		this->bits = 0;
	}

	constexpr bool has(ManaColor color) const noexcept
	{
		return (this->bits & mask(color)) != 0;
	}

	constexpr bool empty() const noexcept
	{
		return this->bits == 0;
	}

	constexpr int count() const noexcept
	{
		int n = 0;
		std::uint8_t b = this->bits;
		while (b != 0)
		{
			n += static_cast<int>(b & std::uint8_t{1});
			b >>= 1;
		}
		return n;
	}

	bool operator==(const ManaColorFlags& other) const = default;
};

enum class ReplacementKind : std::uint8_t
{
	none,
	enters_with_plus_counters,
	exile_instead_of_graveyard,
	prevent_next_damage,
	double_tokens,
};

struct ReplacementDef
{
	ReplacementKind kind = ReplacementKind::none;
	int amount = 0;
	bool controller_only = true;
	bool self_only = true;

	bool operator==(const ReplacementDef& other) const = default;
};

enum class TriggerEvent : std::uint8_t
{
	when_enters,
	when_dies,
	when_attacks,
	when_deals_combat_damage,
	at_upkeep,
	at_end_step,
	when_cast_noncreature,
	when_gains_life,
	when_any_creature_dies,
	when_land_enters,
	when_other_creature_enters,
	when_blocks,
	when_becomes_blocked,
	when_cast_self,
	when_cast_creature,
	when_leaves_battlefield,
};

constexpr bool is_supported_emblem_trigger_event(TriggerEvent ev) noexcept
{
	switch (ev)
	{
	case TriggerEvent::at_upkeep:
	case TriggerEvent::at_end_step:
	case TriggerEvent::when_cast_noncreature:
	case TriggerEvent::when_cast_creature:
	case TriggerEvent::when_gains_life:
	case TriggerEvent::when_any_creature_dies:
	case TriggerEvent::when_land_enters:
	case TriggerEvent::when_other_creature_enters:
		return true;
	case TriggerEvent::when_enters:
	case TriggerEvent::when_dies:
	case TriggerEvent::when_attacks:
	case TriggerEvent::when_deals_combat_damage:
	case TriggerEvent::when_blocks:
	case TriggerEvent::when_becomes_blocked:
	case TriggerEvent::when_cast_self:
	case TriggerEvent::when_leaves_battlefield:
		return false;
	}
	return false;
}

enum class EffectTarget : std::uint8_t
{
	default_target,
	self,
	creature,
	friendly_creature,
	any,
	attacking_creature,
	blocking_creature,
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
	deal_damage_all,
	destroy_all_creatures,
	bounce_creature,
	destroy_support,
	scry,
	mill,
	discard_opponent,
	reanimate_creature,
	return_from_graveyard,
	add_mana,
	fight,
	opponent_sacrifices,
	drain_life,
	fetch_basic_land,
	create_token_copy,
	prevent_combat_damage,
	add_shield_counters,
	add_minus_counters,
	add_keyword_counter,
	add_stun_counters,
	add_charge_counters,
	transform_permanent,
};

enum class StaticBuffScope : std::uint8_t
{
	friendly_creatures,
	other_friendly_creatures,
	all_creatures,
	opponent_creatures,
};

enum class CostModifierScope : std::uint8_t
{
	controller_spells,
	opponent_spells,
	all_spells,
	controller_abilities,
};

enum class PermanentScope : std::uint8_t
{
	none,
	opponent_permanents,
	opponent_creatures,
	opponent_lands,
	opponent_artifacts,
	all_permanents,
	all_creatures,
	all_lands,
	all_artifacts,
};

enum class AdditionalCostKind : std::uint8_t
{
	none,
	sacrifice_creature,
	discard_card,
};

struct AdditionalCostDef
{
	AdditionalCostKind kind = AdditionalCostKind::none;
	int count = 1;
};

struct SpellEffect
{
	EffectKind kind = EffectKind::none;
	int amount = 0;
	int power_delta = 0;
	int toughness_delta = 0;
	EffectTarget target = EffectTarget::default_target;
	std::string token_card_id{};
	std::optional<ManaColor> mana_color{};
	bool use_x = false;
	bool enters_tapped = false;
	bool haste = false;
	bool sacrifice_at_end_step = false;
	KeywordFlags grants_keywords{};

	bool operator==(const SpellEffect& other) const = default;
};

struct ModalOption
{
	std::string label{};
	std::vector<SpellEffect> effects{};
};

struct SagaChapterDef
{
	int chapter = 1;
	std::string label{};
	std::vector<SpellEffect> effects{};
};

struct StaticBuffDef
{
	StaticBuffScope scope = StaticBuffScope::friendly_creatures;
	std::string subtype{};
	int power_delta = 0;
	int toughness_delta = 0;
	KeywordFlags keywords{};
	int ward_delta = 0;
	ManaColorFlags protection_colors{};

	bool operator==(const StaticBuffDef& other) const = default;
};

struct CostModifierDef
{
	CostModifierScope scope = CostModifierScope::controller_spells;
	int generic_delta = 0;
	std::optional<CardType> card_type{};
	std::string subtype{};
	bool noncreature_only = false;
	bool scale_per_matching_permanent = false;
	std::optional<CardType> scale_card_type{};
	std::string scale_subtype{};
	bool scale_controller_only = true;
};

struct StaticRuleDef
{
	PermanentScope enters_tapped_scope = PermanentScope::none;
	bool prevent_opponent_lifegain = false;
};

struct ActivatedAbilityDef
{
	std::string label{};
	ManaCost mana_cost{};
	bool tap = false;
	bool sacrifice_self = false;
	bool sorcery_speed = false;
	bool once_per_turn = false;
	std::vector<SpellEffect> effects{};
	int charge_cost = 0;
};

struct TriggerDef
{
	TriggerEvent event = TriggerEvent::when_enters;
	std::vector<SpellEffect> effects{};

	bool operator==(const TriggerDef& other) const = default;
};

struct EmblemDef
{
	std::string id{};
	std::string label{};
	std::vector<StaticBuffDef> static_buffs{};
	std::vector<TriggerDef> triggers{};

	bool operator==(const EmblemDef& other) const = default;
};

struct LoyaltyAbilityDef
{
	std::string label{};
	int loyalty_delta = 0;
	std::vector<SpellEffect> effects{};
	std::optional<EmblemDef> creates_emblem{};

	bool operator==(const LoyaltyAbilityDef& other) const = default;
};

enum class MultiFaceKind : std::uint8_t
{
	none,
	adventure,
	transform_dfc,
	modal_dfc,
};

struct ManaColorList
{
	std::array<ManaColor, mana_color_count> items{};
	std::size_t count = 0;

	constexpr ManaColorList() = default;
	constexpr ManaColorList(std::initializer_list<ManaColor> init) noexcept
	{
		for (const ManaColor color : init)
		{
			this->push_back(color);
		}
	}

	constexpr std::size_t size() const noexcept
	{
		return this->count;
	}
	constexpr bool empty() const noexcept
	{
		return this->count == 0;
	}
	constexpr void clear() noexcept
	{
		this->count = 0;
	}
	constexpr const ManaColor* data() const noexcept
	{
		return this->items.data();
	}
	constexpr const ManaColor* begin() const noexcept
	{
		return this->items.data();
	}
	constexpr const ManaColor* end() const noexcept
	{
		return this->items.data() + this->count;
	}
	constexpr const ManaColor& operator[](std::size_t index) const noexcept
	{
		return this->items[index];
	}
	constexpr const ManaColor& front() const noexcept
	{
		return this->items[0];
	}
	constexpr const ManaColor& back() const noexcept
	{
		return this->items[this->count - 1];
	}

	constexpr void push_back(ManaColor color) noexcept
	{
		if (this->count < this->items.size())
		{
			this->items[this->count++] = color;
		}
	}

	constexpr bool contains(ManaColor color) const noexcept
	{
		for (std::size_t i = 0; i < this->count; ++i)
		{
			if (this->items[i] == color)
			{
				return true;
			}
		}
		return false;
	}

	// Compatibility conversion for callers outside rules/ binding to std::vector<ManaColor>.
	operator std::vector<ManaColor>() const
	{
		return std::vector<ManaColor>(this->begin(), this->end());
	}

	bool operator==(const ManaColorList& other) const noexcept
	{
		if (this->count != other.count)
		{
			return false;
		}
		for (std::size_t i = 0; i < this->count; ++i)
		{
			if (this->items[i] != other.items[i])
			{
				return false;
			}
		}
		return true;
	}
};

struct CardFaceDef
{
	std::string name{};
	ManaCost cost{};
	CardType type = CardType::creature;
	std::vector<std::string> subtypes{};
	ManaColorList produces_colors{};
	bool enters_tapped = false;
	std::optional<ManaColor> color{};
	int power = 0;
	int toughness = 0;
	int starting_loyalty = 0;
	int ward_cost = 0;
	KeywordFlags keywords{};
	std::vector<SpellEffect> effects{};
	std::vector<ActivatedAbilityDef> activated_abilities{};
	std::vector<StaticBuffDef> static_buffs{};
	std::vector<TriggerDef> triggers{};
	std::vector<LoyaltyAbilityDef> loyalty_abilities{};
	std::string rules_text{};
	std::string flavor_text{};
	std::string art{};
	ManaColorFlags protection_colors{};
	std::vector<ReplacementDef> replacements{};
};

struct CardDef
{
	std::string id;
	std::string name;
	ManaCost cost;
	CardType type = CardType::creature;
	CardRarity rarity = CardRarity::common;
	std::vector<std::string> subtypes;
	ManaColorList produces_colors{};
	bool enters_tapped = false;
	std::optional<ManaColor> color;
	bool is_token = false;
	bool is_equipment = false;
	bool is_aura = false;
	EffectTarget aura_target = EffectTarget::creature;
	ManaCost equip_cost{};
	int grants_power = 0;
	int grants_toughness = 0;
	KeywordFlags grants_keywords{};
	int power = 0;
	int toughness = 0;
	int ward_cost = 0;
	KeywordFlags keywords;
	std::vector<SpellEffect> effects;
	bool has_x_cost = false;
	std::optional<ManaCost> cycling_cost;
	std::optional<ManaCost> flashback_cost;
	std::vector<ModalOption> modal_options;
	AdditionalCostDef additional_cost;
	std::vector<SagaChapterDef> saga_chapters;
	std::vector<ActivatedAbilityDef> activated_abilities;
	std::vector<StaticBuffDef> static_buffs;
	std::vector<TriggerDef> triggers;
	std::string rules_text;
	std::string flavor_text;
	std::string art;
	int single_price = -1;
	bool purchasable_single = true;
	int grants_ward_cost = 0;
	std::vector<CostModifierDef> cost_modifiers;
	std::vector<StaticRuleDef> static_rules;
	ManaColorFlags protection_colors{};
	ManaColorFlags grants_protection_colors{};
	std::vector<ReplacementDef> replacements;
	bool has_delve = false;
	bool has_convoke = false;
	std::optional<ManaCost> escape_cost;
	int escape_exile_count = 0;
	std::optional<ManaCost> kicker_cost;
	std::vector<SpellEffect> kicked_effects;
	int kicked_plus_counters = 0;
	int starting_loyalty = 0;
	std::vector<LoyaltyAbilityDef> loyalty_abilities;
	MultiFaceKind multi_face_kind = MultiFaceKind::none;
	std::optional<CardFaceDef> back_face;
};

CardDef make_face_card_def(const CardDef& base, const CardFaceDef& face);

bool is_pure_mana_ability(const ActivatedAbilityDef& ability) noexcept;
bool card_has_subtype(const CardDef& def, std::string_view subtype) noexcept;
bool is_saga(const CardDef& def) noexcept;

bool card_produces_color(const CardDef& def, ManaColor color) noexcept;
ManaColorList card_mana_colors(const CardDef& def) noexcept;
ManaColorFlags card_color_flags(const CardDef& def) noexcept;
bool source_matches_protection(ManaColorFlags target_protection,
							   const CardDef* source_def) noexcept;

std::string_view to_string(CardType type) noexcept;
std::string_view to_string(CardRarity rarity) noexcept;
std::string_view to_string(Keyword keyword) noexcept;
std::string_view to_string(EffectKind kind) noexcept;
std::string_view to_string(TriggerEvent event) noexcept;
std::string_view to_string(EffectTarget target) noexcept;
std::string_view to_string(StaticBuffScope scope) noexcept;
std::string_view to_string(CostModifierScope scope) noexcept;
std::string_view to_string(PermanentScope scope) noexcept;
std::string_view to_string(AdditionalCostKind kind) noexcept;
std::string_view to_string(ReplacementKind kind) noexcept;
std::string_view to_string(MultiFaceKind kind) noexcept;

CardType parse_card_type(std::string_view text);
CardRarity parse_card_rarity(std::string_view text);
Keyword parse_keyword(std::string_view text);
EffectKind parse_effect_kind(std::string_view text);
TriggerEvent parse_trigger_event(std::string_view text);
EffectTarget parse_effect_target(std::string_view text);
StaticBuffScope parse_static_buff_scope(std::string_view text);
CostModifierScope parse_cost_modifier_scope(std::string_view text);
PermanentScope parse_permanent_scope(std::string_view text);
AdditionalCostKind parse_additional_cost_kind(std::string_view text);
ReplacementKind parse_replacement_kind(std::string_view text);
MultiFaceKind parse_multi_face_kind(std::string_view text);
} // namespace manaclub::rules
