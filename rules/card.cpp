#include "rules/card.h"

#include "rules/internal/enum_table.h"

#include <array>
#include <string_view>
#include <utility>

namespace manaclub::rules
{
namespace
{
	constexpr std::array<std::pair<CardType, std::string_view>, 7> k_card_types = {{
		{CardType::land, "land"},
		{CardType::creature, "creature"},
		{CardType::sorcery, "sorcery"},
		{CardType::instant, "instant"},
		{CardType::artifact, "artifact"},
		{CardType::enchantment, "enchantment"},
		{CardType::ally, "ally"},
	}};

	constexpr std::array<std::pair<CardRarity, std::string_view>, 3> k_card_rarities = {{
		{CardRarity::common, "common"},
		{CardRarity::uncommon, "uncommon"},
		{CardRarity::rare, "rare"},
	}};

	constexpr std::array<std::pair<Keyword, std::string_view>, 17> k_keywords = {{
		{Keyword::flying, "flying"},
		{Keyword::haste, "haste"},
		{Keyword::first_strike, "first_strike"},
		{Keyword::vigilance, "vigilance"},
		{Keyword::deathtouch, "deathtouch"},
		{Keyword::trample, "trample"},
		{Keyword::lifelink, "lifelink"},
		{Keyword::reach, "reach"},
		{Keyword::menace, "menace"},
		{Keyword::hexproof, "hexproof"},
		{Keyword::indestructible, "indestructible"},
		{Keyword::defender, "defender"},
		{Keyword::flash, "flash"},
		{Keyword::double_strike, "double_strike"},
		{Keyword::prowess, "prowess"},
		{Keyword::cant_attack, "cant_attack"},
		{Keyword::cant_block, "cant_block"},
	}};

	constexpr std::array<std::pair<EffectKind, std::string_view>, 33> k_effect_kinds = {{
		{EffectKind::none, "none"},
		{EffectKind::deal_damage, "deal_damage"},
		{EffectKind::destroy_creature, "destroy_creature"},
		{EffectKind::tap_creature, "tap_creature"},
		{EffectKind::buff_until_eot, "buff_until_eot"},
		{EffectKind::draw_cards, "draw_cards"},
		{EffectKind::gain_life, "gain_life"},
		{EffectKind::add_plus_counters, "add_plus_counters"},
		{EffectKind::create_tokens, "create_tokens"},
		{EffectKind::exile_creature, "exile_creature"},
		{EffectKind::counter_spell, "counter_spell"},
		{EffectKind::deal_damage_all, "deal_damage_all"},
		{EffectKind::destroy_all_creatures, "destroy_all_creatures"},
		{EffectKind::bounce_creature, "bounce_creature"},
		{EffectKind::destroy_support, "destroy_support"},
		{EffectKind::scry, "scry"},
		{EffectKind::mill, "mill"},
		{EffectKind::discard_opponent, "discard_opponent"},
		{EffectKind::reanimate_creature, "reanimate_creature"},
		{EffectKind::return_from_graveyard, "return_from_graveyard"},
		{EffectKind::add_mana, "add_mana"},
		{EffectKind::fight, "fight"},
		{EffectKind::opponent_sacrifices, "opponent_sacrifices"},
		{EffectKind::drain_life, "drain_life"},
		{EffectKind::fetch_basic_land, "fetch_basic_land"},
		{EffectKind::create_token_copy, "create_token_copy"},
		{EffectKind::prevent_combat_damage, "prevent_combat_damage"},
		{EffectKind::add_shield_counters, "add_shield_counters"},
		{EffectKind::add_minus_counters, "add_minus_counters"},
		{EffectKind::add_keyword_counter, "add_keyword_counter"},
		{EffectKind::add_stun_counters, "add_stun_counters"},
		{EffectKind::add_charge_counters, "add_charge_counters"},
		{EffectKind::transform_permanent, "transform_permanent"},
	}};

	constexpr std::array<std::pair<TriggerEvent, std::string_view>, 16> k_trigger_events = {{
		{TriggerEvent::when_enters, "when_enters"},
		{TriggerEvent::when_dies, "when_dies"},
		{TriggerEvent::when_attacks, "when_attacks"},
		{TriggerEvent::when_deals_combat_damage, "when_deals_combat_damage"},
		{TriggerEvent::at_upkeep, "at_upkeep"},
		{TriggerEvent::at_end_step, "at_end_step"},
		{TriggerEvent::when_cast_noncreature, "when_cast_noncreature"},
		{TriggerEvent::when_gains_life, "when_gains_life"},
		{TriggerEvent::when_any_creature_dies, "when_any_creature_dies"},
		{TriggerEvent::when_land_enters, "when_land_enters"},
		{TriggerEvent::when_other_creature_enters, "when_other_creature_enters"},
		{TriggerEvent::when_blocks, "when_blocks"},
		{TriggerEvent::when_becomes_blocked, "when_becomes_blocked"},
		{TriggerEvent::when_cast_self, "when_cast_self"},
		{TriggerEvent::when_cast_creature, "when_cast_creature"},
		{TriggerEvent::when_leaves_battlefield, "when_leaves_battlefield"},
	}};

	constexpr std::array<std::pair<EffectTarget, std::string_view>, 7> k_effect_targets = {{
		{EffectTarget::default_target, "default_target"},
		{EffectTarget::self, "self"},
		{EffectTarget::creature, "creature"},
		{EffectTarget::friendly_creature, "friendly_creature"},
		{EffectTarget::any, "any"},
		{EffectTarget::attacking_creature, "attacking_creature"},
		{EffectTarget::blocking_creature, "blocking_creature"},
	}};

	constexpr std::array<std::pair<StaticBuffScope, std::string_view>, 4> k_static_buff_scopes = {{
		{StaticBuffScope::friendly_creatures, "friendly_creatures"},
		{StaticBuffScope::other_friendly_creatures, "other_friendly_creatures"},
		{StaticBuffScope::all_creatures, "all_creatures"},
		{StaticBuffScope::opponent_creatures, "opponent_creatures"},
	}};

	constexpr std::array<std::pair<CostModifierScope, std::string_view>, 4> k_cost_modifier_scopes =
		{{
			{CostModifierScope::controller_spells, "controller_spells"},
			{CostModifierScope::opponent_spells, "opponent_spells"},
			{CostModifierScope::all_spells, "all_spells"},
			{CostModifierScope::controller_abilities, "controller_abilities"},
		}};

	constexpr std::array<std::pair<PermanentScope, std::string_view>, 9> k_permanent_scopes = {{
		{PermanentScope::none, "none"},
		{PermanentScope::opponent_permanents, "opponent_permanents"},
		{PermanentScope::opponent_creatures, "opponent_creatures"},
		{PermanentScope::opponent_lands, "opponent_lands"},
		{PermanentScope::opponent_artifacts, "opponent_artifacts"},
		{PermanentScope::all_permanents, "all_permanents"},
		{PermanentScope::all_creatures, "all_creatures"},
		{PermanentScope::all_lands, "all_lands"},
		{PermanentScope::all_artifacts, "all_artifacts"},
	}};

	constexpr std::array<std::pair<AdditionalCostKind, std::string_view>, 3>
		k_additional_cost_kinds = {{
			{AdditionalCostKind::none, "none"},
			{AdditionalCostKind::sacrifice_creature, "sacrifice_creature"},
			{AdditionalCostKind::discard_card, "discard_card"},
		}};

	constexpr std::array<std::pair<ReplacementKind, std::string_view>, 5> k_replacement_kinds = {{
		{ReplacementKind::none, "none"},
		{ReplacementKind::enters_with_plus_counters, "enters_with_plus_counters"},
		{ReplacementKind::exile_instead_of_graveyard, "exile_instead_of_graveyard"},
		{ReplacementKind::prevent_next_damage, "prevent_next_damage"},
		{ReplacementKind::double_tokens, "double_tokens"},
	}};

	constexpr std::array<std::pair<MultiFaceKind, std::string_view>, 4> k_multi_face_kinds = {{
		{MultiFaceKind::none, "none"},
		{MultiFaceKind::adventure, "adventure"},
		{MultiFaceKind::transform_dfc, "transform_dfc"},
		{MultiFaceKind::modal_dfc, "modal_dfc"},
	}};
} // namespace

CardDef make_face_card_def(const CardDef& base, const CardFaceDef& face)
{
	// Front-face-only mechanics (kicker_cost, kicked_effects, kicked_plus_counters,
	// has_delve, has_convoke, escape_cost, flashback_cost, back_face) are
	// intentionally omitted so back-face casts and transformed permanents never
	// inherit front-face-only modifiers.
	CardDef out;
	out.id = base.id;
	out.rarity = base.rarity;
	out.is_token = base.is_token;
	out.single_price = base.single_price;
	out.purchasable_single = base.purchasable_single;
	out.multi_face_kind = base.multi_face_kind;
	out.name = face.name;
	out.cost = face.cost;
	out.type = face.type;
	out.subtypes = face.subtypes;
	out.produces_colors = face.produces_colors;
	out.enters_tapped = face.enters_tapped;
	out.color = face.color;
	out.power = face.power;
	out.toughness = face.toughness;
	out.starting_loyalty = face.starting_loyalty;
	out.ward_cost = face.ward_cost;
	out.keywords = face.keywords;
	out.effects = face.effects;
	out.activated_abilities = face.activated_abilities;
	out.static_buffs = face.static_buffs;
	out.triggers = face.triggers;
	out.loyalty_abilities = face.loyalty_abilities;
	out.rules_text = face.rules_text;
	out.flavor_text = face.flavor_text;
	out.art = face.art;
	out.protection_colors = face.protection_colors;
	out.replacements = face.replacements;
	return out;
}

bool is_pure_mana_ability(const ActivatedAbilityDef& ability) noexcept
{
	if (ability.effects.empty())
	{
		return false;
	}
	for (const SpellEffect& eff : ability.effects)
	{
		if (eff.kind != EffectKind::add_mana)
		{
			return false;
		}
	}
	return true;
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
	return def.produces_colors.contains(color);
}

ManaColorList card_mana_colors(const CardDef& def) noexcept
{
	ManaColorList colors;
	for (const ManaColor c : def.produces_colors)
	{
		if (!colors.contains(c))
		{
			colors.push_back(c);
		}
	}
	return colors;
}

ManaColorFlags card_color_flags(const CardDef& def) noexcept
{
	ManaColorFlags mask;
	if (def.type == CardType::land)
	{
		return mask;
	}
	if (def.color.has_value())
	{
		mask.add(*def.color);
	}
	for (std::size_t c = 0; c < mana_color_count; ++c)
	{
		if (def.cost.colored[c] > 0)
		{
			mask.add(static_cast<ManaColor>(c));
		}
	}
	return mask;
}

bool source_matches_protection(ManaColorFlags target_protection, const CardDef* source_def) noexcept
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
	return internal::enum_to_string(k_card_types, type);
}

std::string_view to_string(CardRarity rarity) noexcept
{
	return internal::enum_to_string(k_card_rarities, rarity);
}

std::string_view to_string(Keyword keyword) noexcept
{
	return internal::enum_to_string(k_keywords, keyword);
}

std::string_view to_string(EffectKind kind) noexcept
{
	return internal::enum_to_string(k_effect_kinds, kind);
}

std::string_view to_string(TriggerEvent event) noexcept
{
	return internal::enum_to_string(k_trigger_events, event);
}

std::string_view to_string(EffectTarget target) noexcept
{
	return internal::enum_to_string(k_effect_targets, target);
}

std::string_view to_string(StaticBuffScope scope) noexcept
{
	return internal::enum_to_string(k_static_buff_scopes, scope);
}

std::string_view to_string(CostModifierScope scope) noexcept
{
	return internal::enum_to_string(k_cost_modifier_scopes, scope);
}

std::string_view to_string(PermanentScope scope) noexcept
{
	return internal::enum_to_string(k_permanent_scopes, scope);
}

std::string_view to_string(AdditionalCostKind kind) noexcept
{
	return internal::enum_to_string(k_additional_cost_kinds, kind);
}

std::string_view to_string(ReplacementKind kind) noexcept
{
	return internal::enum_to_string(k_replacement_kinds, kind);
}

std::string_view to_string(MultiFaceKind kind) noexcept
{
	return internal::enum_to_string(k_multi_face_kinds, kind);
}

CardType parse_card_type(std::string_view text)
{
	return internal::parse_enum(k_card_types, text, "card type");
}

CardRarity parse_card_rarity(std::string_view text)
{
	return internal::parse_enum(k_card_rarities, text, "card rarity");
}

Keyword parse_keyword(std::string_view text)
{
	return internal::parse_enum(k_keywords, text, "keyword");
}

EffectKind parse_effect_kind(std::string_view text)
{
	return internal::parse_enum(k_effect_kinds, text, "effect kind");
}

TriggerEvent parse_trigger_event(std::string_view text)
{
	return internal::parse_enum(k_trigger_events, text, "trigger event");
}

EffectTarget parse_effect_target(std::string_view text)
{
	return internal::parse_enum(k_effect_targets, text, "effect target");
}

StaticBuffScope parse_static_buff_scope(std::string_view text)
{
	return internal::parse_enum(k_static_buff_scopes, text, "static buff scope");
}

CostModifierScope parse_cost_modifier_scope(std::string_view text)
{
	return internal::parse_enum(k_cost_modifier_scopes, text, "cost modifier scope");
}

PermanentScope parse_permanent_scope(std::string_view text)
{
	return internal::parse_enum(k_permanent_scopes, text, "permanent scope");
}

AdditionalCostKind parse_additional_cost_kind(std::string_view text)
{
	return internal::parse_enum(k_additional_cost_kinds, text, "additional cost kind");
}

ReplacementKind parse_replacement_kind(std::string_view text)
{
	return internal::parse_enum(k_replacement_kinds, text, "replacement kind");
}

MultiFaceKind parse_multi_face_kind(std::string_view text)
{
	if (text.empty())
	{
		return MultiFaceKind::none;
	}
	return internal::parse_enum(k_multi_face_kinds, text, "multi face kind");
}
} // namespace manaclub::rules
