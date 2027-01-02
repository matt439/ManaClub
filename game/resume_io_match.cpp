#include "game/json_codec.h"
#include "game/resume_io.h"
#include "game/resume_io_internal.h"
#include "rules/catalog.h"
#include "world/modifiers.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace manaclub::game::codec
{
namespace
{
	std::string_view to_string_stack_item_kind(rules::StackItemKind kind) noexcept
	{
		switch (kind)
		{
		case rules::StackItemKind::spell:
			return "spell";
		case rules::StackItemKind::triggered_ability:
			return "triggered_ability";
		case rules::StackItemKind::activated_ability:
			return "activated_ability";
		}
		return "unknown";
	}

	rules::StackItemKind parse_stack_item_kind(std::string_view text)
	{
		if (text == "spell")
			return rules::StackItemKind::spell;
		if (text == "triggered_ability")
			return rules::StackItemKind::triggered_ability;
		if (text == "activated_ability")
			return rules::StackItemKind::activated_ability;
		throw std::invalid_argument("Unknown stack item kind '" + std::string(text) + "'.");
	}

	rules::UndoActionKind parse_undo_action_kind(std::string_view text)
	{
		if (text == "tap_land")
			return rules::UndoActionKind::tap_land;
		if (text == "mana_ability")
			return rules::UndoActionKind::mana_ability;
		if (text == "play_land")
			return rules::UndoActionKind::play_land;
		throw std::invalid_argument("Unknown undo action kind '" + std::string(text) + "'.");
	}

	// Bound newly serialized command logs well under max_resume_json_bytes (1 MiB)
	// even under pretty-printed output, while retaining the recent suffix for replay.
	constexpr std::size_t k_max_resume_command_log_entries = 512u;
	constexpr std::size_t k_max_resume_command_log_budget_bytes = 256u * 1024u;

	bool is_valid_phase(rules::Phase phase) noexcept
	{
		switch (phase)
		{
		case rules::Phase::mulligan:
		case rules::Phase::untap:
		case rules::Phase::upkeep:
		case rules::Phase::draw:
		case rules::Phase::main_1:
		case rules::Phase::combat_attackers:
		case rules::Phase::combat_blockers:
		case rules::Phase::combat_first_strike_damage:
		case rules::Phase::combat_damage:
		case rules::Phase::main_2:
		case rules::Phase::end:
		case rules::Phase::cleanup:
			return true;
		}
		return false;
	}

	bool is_valid_undo_action_kind(rules::UndoActionKind kind) noexcept
	{
		switch (kind)
		{
		case rules::UndoActionKind::tap_land:
		case rules::UndoActionKind::mana_ability:
		case rules::UndoActionKind::play_land:
			return true;
		}
		return false;
	}

	bool is_valid_mana_color(rules::ManaColor color) noexcept
	{
		return rules::color_index(color) < rules::mana_color_count;
	}

	bool is_aura_card(const rules::CardDef& card) noexcept
	{
		return card.type == rules::CardType::enchantment && card.is_aura;
	}

	bool is_equipment_card(const rules::CardDef& card) noexcept
	{
		return card.type == rules::CardType::artifact && card.is_equipment;
	}

	bool is_support_card(const rules::CardDef& card) noexcept
	{
		return card.type == rules::CardType::artifact || card.type == rules::CardType::enchantment;
	}

	// Enum adapters
	void write_target_kind(labrador::JsonWriter& w, std::string_view k, const rules::TargetKind& v)
	{
		w.key(k);
		w.string(to_string_target_kind(v));
	}
	void read_target_kind(const labrador::JsonValue& n, const char* k, rules::TargetKind& out, int)
	{
		out = parse_enum_field(n, k, parse_target_kind);
	}

	void write_static_buff_scope(labrador::JsonWriter& w, std::string_view k,
								 const rules::StaticBuffScope& v)
	{
		w.key(k);
		w.string(rules::to_string(v));
	}
	void read_static_buff_scope(const labrador::JsonValue& n, const char* k,
								rules::StaticBuffScope& out, int)
	{
		out = parse_enum_field(n, k, rules::parse_static_buff_scope);
	}

	void write_replacements_field(labrador::JsonWriter& w, std::string_view k,
								  const std::vector<rules::ReplacementDef>& reps)
	{
		write_replacement_defs(w, k, reps);
	}
	void read_replacements_field(const labrador::JsonValue& n, const char* k,
								 std::vector<rules::ReplacementDef>& out, int)
	{
		out = read_replacement_defs(n.array(k), k);
	}

	void write_stack_item_kind(labrador::JsonWriter& w, std::string_view k,
							   const rules::StackItemKind& v)
	{
		w.key(k);
		w.string(to_string_stack_item_kind(v));
	}
	void read_stack_item_kind(const labrador::JsonValue& n, const char* k,
							  rules::StackItemKind& out, int)
	{
		out = parse_enum_field(n, k, parse_stack_item_kind);
	}

	void write_effect_kind(labrador::JsonWriter& w, std::string_view k, const rules::EffectKind& v)
	{
		w.key(k);
		w.string(rules::to_string(v));
	}
	void read_effect_kind(const labrador::JsonValue& n, const char* k, rules::EffectKind& out, int)
	{
		out = parse_enum_field(n, k, rules::parse_effect_kind);
	}

	void write_effect_target(labrador::JsonWriter& w, std::string_view k,
							 const rules::EffectTarget& v)
	{
		w.key(k);
		w.string(rules::to_string(v));
	}
	void read_effect_target(const labrador::JsonValue& n, const char* k, rules::EffectTarget& out,
							int)
	{
		out = parse_enum_field(n, k, rules::parse_effect_target);
	}

	void write_trigger_event(labrador::JsonWriter& w, std::string_view k,
							 const rules::TriggerEvent& v)
	{
		w.key(k);
		w.string(rules::to_string(v));
	}
	void read_trigger_event(const labrador::JsonValue& n, const char* k, rules::TriggerEvent& out,
							int)
	{
		out = parse_enum_field(n, k, rules::parse_trigger_event);
	}

	void write_opt_mana_color(labrador::JsonWriter& w, std::string_view k,
							  const std::optional<rules::ManaColor>& v)
	{
		if (v.has_value())
		{
			w.key(k);
			w.string(mana_color_string(*v));
		}
	}
	void read_opt_mana_color(const labrador::JsonValue& n, const char* k,
							 std::optional<rules::ManaColor>& out, int)
	{
		out = parse_enum_field(n, k, rules::parse_mana_color);
	}

	void write_phase_field(labrador::JsonWriter& w, std::string_view k, const rules::Phase& v)
	{
		w.key(k);
		w.string(rules::to_string(v));
	}
	void read_phase_field(const labrador::JsonValue& n, const char* k, rules::Phase& out, int)
	{
		out = parse_enum_field(n, k, parse_phase);
	}

	void write_modifier_field(labrador::JsonWriter& w, std::string_view k,
							  const rules::DuelModifier& v)
	{
		w.key(k);
		w.string(rules::to_string(v));
	}
	void read_modifier_field(const labrador::JsonValue& n, const char* k, rules::DuelModifier& out,
							 int)
	{
		out = parse_enum_field(n, k, rules::parse_duel_modifier);
	}

	void write_auto_pass_mode(labrador::JsonWriter& w, std::string_view k,
							  const rules::AutoPassMode& v)
	{
		w.key(k);
		w.string(rules::to_string(v));
	}
	void read_auto_pass_mode(const labrador::JsonValue& n, const char* k, rules::AutoPassMode& out,
							 int)
	{
		out = parse_enum_field(n, k, rules::parse_auto_pass_mode);
	}

	void write_undo_kind(labrador::JsonWriter& w, std::string_view k,
						 const rules::UndoActionKind& v)
	{
		w.key(k);
		w.string(rules::to_string(v));
	}
	void read_undo_kind(const labrador::JsonValue& n, const char* k, rules::UndoActionKind& out,
						int)
	{
		out = parse_enum_field(n, k, parse_undo_action_kind);
	}

	void write_command_kind(labrador::JsonWriter& w, std::string_view k,
							const rules::CommandKind& v)
	{
		w.key(k);
		w.string(rules::to_string(v));
	}
	void read_command_kind(const labrador::JsonValue& n, const char* k, rules::CommandKind& out,
						   int)
	{
		out = parse_enum_field(n, k, rules::parse_command_kind);
	}

	// Sub-object schemas
	struct ManaPoolSchema
	{
		static constexpr auto fields =
			std::make_tuple(Field<rules::ManaPool, &rules::ManaPool::colored, 2>{"colored"},
							Field<rules::ManaPool, &rules::ManaPool::colorless, 2>{"colorless"});
	};

	void write_mana_pool(labrador::JsonWriter& w, std::string_view k, const rules::ManaPool& pool)
	{
		w.key(k);
		w.begin_object();
		write_fields<ManaPoolSchema>(w, pool, current_resume_schema_version);
		w.end_object();
	}
	void read_mana_pool(const labrador::JsonValue& n, const char* k, rules::ManaPool& out,
						int version)
	{
		const labrador::JsonValue obj = n.object(k);
		reject_unknown_keys_for_version<2, current_resume_schema_version, ManaPoolSchema>(obj,
																						  version);
		read_fields<ManaPoolSchema>(obj, out, version);
	}

	struct TargetSchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<rules::Target, &rules::Target::kind, 2>{"kind", FieldPresence::required,
														  write_target_kind, read_target_kind},
			Field<rules::Target, &rules::Target::id, 2>{"id"});
	};

	void write_target(labrador::JsonWriter& w, std::string_view k, const rules::Target& target)
	{
		w.key(k);
		w.begin_object();
		write_fields<TargetSchema>(w, target, current_resume_schema_version);
		w.end_object();
	}
	void read_target(const labrador::JsonValue& n, const char* k, rules::Target& out, int version)
	{
		const labrador::JsonValue obj = n.object(k);
		reject_unknown_keys_for_version<2, current_resume_schema_version, TargetSchema>(obj,
																						version);
		read_fields<TargetSchema>(obj, out, version);
	}

	struct SpellEffectSchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<rules::SpellEffect, &rules::SpellEffect::kind, 2>{
				"kind", FieldPresence::required, write_effect_kind, read_effect_kind},
			Field<rules::SpellEffect, &rules::SpellEffect::amount, 2>{"amount"},
			Field<rules::SpellEffect, &rules::SpellEffect::power_delta, 2>{"power_delta"},
			Field<rules::SpellEffect, &rules::SpellEffect::toughness_delta, 2>{"toughness_delta"},
			Field<rules::SpellEffect, &rules::SpellEffect::target, 2>{
				"target", FieldPresence::required, write_effect_target, read_effect_target},
			Field<rules::SpellEffect, &rules::SpellEffect::token_card_id, 2>{"token_card_id"},
			Field<rules::SpellEffect, &rules::SpellEffect::mana_color, 2>{
				"mana_color", FieldPresence::optional_omit_default, write_opt_mana_color,
				read_opt_mana_color},
			Field<rules::SpellEffect, &rules::SpellEffect::use_x, 2>{"use_x"},
			Field<rules::SpellEffect, &rules::SpellEffect::enters_tapped, 3>{
				"enters_tapped", FieldPresence::optional_omit_default},
			Field<rules::SpellEffect, &rules::SpellEffect::haste, 3>{
				"haste", FieldPresence::optional_omit_default},
			Field<rules::SpellEffect, &rules::SpellEffect::sacrifice_at_end_step, 3>{
				"sacrifice_at_end_step", FieldPresence::optional_omit_default},
			Field<rules::SpellEffect, &rules::SpellEffect::grants_keywords, 3>{
				"grants_keywords", FieldPresence::optional_omit_default});
	};

	void write_spell_effect(labrador::JsonWriter& w, std::string_view k,
							const rules::SpellEffect& eff)
	{
		w.key(k);
		w.begin_object();
		write_fields<SpellEffectSchema>(w, eff, current_resume_schema_version);
		w.end_object();
	}
	void read_spell_effect(const labrador::JsonValue& n, const char* k, rules::SpellEffect& out,
						   int version)
	{
		const labrador::JsonValue obj = n.object(k);
		reject_unknown_keys_for_version<2, current_resume_schema_version, SpellEffectSchema>(
			obj, version);
		read_fields<SpellEffectSchema>(obj, out, version);
	}

	void write_effect_array(labrador::JsonWriter& w, std::string_view k,
							const std::vector<rules::SpellEffect>& effects)
	{
		w.key(k);
		w.begin_array();
		for (const rules::SpellEffect& eff : effects)
		{
			w.begin_object();
			write_fields<SpellEffectSchema>(w, eff, current_resume_schema_version);
			w.end_object();
		}
		w.end_array();
	}
	void read_effect_array(const labrador::JsonValue& n, const char* k,
						   std::vector<rules::SpellEffect>& out, int version)
	{
		const labrador::JsonValue arr = n.array(k);
		require_element_limit(arr, arr.size(), k_max_array_items, k);
		out.clear();
		out.reserve(arr.size());
		for (std::size_t i = 0; i < arr.size(); ++i)
		{
			const labrador::JsonValue enode = arr.at(i);
			reject_unknown_keys_for_version<2, current_resume_schema_version, SpellEffectSchema>(
				enode, version);
			rules::SpellEffect eff;
			read_fields<SpellEffectSchema>(enode, eff, version);
			out.push_back(std::move(eff));
		}
	}

	void write_size_t_array(labrador::JsonWriter& w, std::string_view k,
							const std::vector<std::size_t>& items)
	{
		w.key(k);
		w.begin_array();
		for (const std::size_t item : items)
		{
			w.uinteger(static_cast<std::uint64_t>(item));
		}
		w.end_array();
	}

	void read_size_t_array(const labrador::JsonValue& n, const char* k,
						   std::vector<std::size_t>& out, int)
	{
		const labrador::JsonValue arr = n.array(k);
		require_element_limit(arr, arr.size(), k_max_array_items, k);
		out.clear();
		out.reserve(arr.size());
		for (std::size_t i = 0; i < arr.size(); ++i)
		{
			const std::uint64_t val = arr.at(i).as_uinteger64();
			if (val > static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max()))
			{
				throw std::runtime_error(arr.at(i).where() + " (" + std::string(k) + "): value " +
										 std::to_string(val) + " exceeds size_t range.");
			}
			out.push_back(static_cast<std::size_t>(val));
		}
	}

	struct AttackerTargetSchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<rules::AttackerTarget, &rules::AttackerTarget::attacker_id, 5>{"attacker_id"},
			Field<rules::AttackerTarget, &rules::AttackerTarget::ally_perm_id, 5>{"ally_perm_id"});
	};

	void write_attacker_ally_targets(labrador::JsonWriter& w, std::string_view k,
									 const std::vector<rules::AttackerTarget>& targets)
	{
		w.key(k);
		w.begin_array();
		for (const rules::AttackerTarget& entry : targets)
		{
			w.begin_object();
			write_fields<AttackerTargetSchema>(w, entry, current_resume_schema_version);
			w.end_object();
		}
		w.end_array();
	}

	void read_attacker_ally_targets(const labrador::JsonValue& n, const char* k,
									std::vector<rules::AttackerTarget>& out, int version)
	{
		const labrador::JsonValue arr = n.array(k);
		require_element_limit(arr, arr.size(), k_max_array_items, k);
		out.clear();
		out.reserve(arr.size());
		for (std::size_t i = 0; i < arr.size(); ++i)
		{
			const labrador::JsonValue node = arr.at(i);
			reject_unknown_keys_for_version<5, current_resume_schema_version, AttackerTargetSchema>(
				node, version);
			rules::AttackerTarget entry;
			read_fields<AttackerTargetSchema>(node, entry, version);
			out.push_back(entry);
		}
	}

	struct StackItemSchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<rules::StackItem, &rules::StackItem::stack_id, 2>{"stack_id"},
			Field<rules::StackItem, &rules::StackItem::card_id, 2>{"card_id"},
			Field<rules::StackItem, &rules::StackItem::controller, 2>{"controller"},
			Field<rules::StackItem, &rules::StackItem::target, 2>{"target", FieldPresence::required,
																  write_target, read_target},
			Field<rules::StackItem, &rules::StackItem::secondary_target, 2>{
				"secondary_target", FieldPresence::required, write_target, read_target},
			Field<rules::StackItem, &rules::StackItem::kind, 2>{
				"kind", FieldPresence::required, write_stack_item_kind, read_stack_item_kind},
			Field<rules::StackItem, &rules::StackItem::trigger_event, 2>{
				"trigger_event", FieldPresence::required, write_trigger_event, read_trigger_event},
			Field<rules::StackItem, &rules::StackItem::trigger_effect, 2>{
				"trigger_effect", FieldPresence::required, write_spell_effect, read_spell_effect},
			Field<rules::StackItem, &rules::StackItem::source_permanent_id, 2>{
				"source_permanent_id"},
			Field<rules::StackItem, &rules::StackItem::ability_index, 2>{"ability_index"},
			Field<rules::StackItem, &rules::StackItem::target_card_id, 2>{"target_card_id"},
			Field<rules::StackItem, &rules::StackItem::extra_effects, 2>{
				"extra_effects", FieldPresence::required, write_effect_array, read_effect_array},
			Field<rules::StackItem, &rules::StackItem::chosen_x, 2>{"chosen_x"},
			Field<rules::StackItem, &rules::StackItem::chosen_mode, 2>{"chosen_mode"},
			Field<rules::StackItem, &rules::StackItem::from_flashback, 2>{"from_flashback"},
			Field<rules::StackItem, &rules::StackItem::saga_chapter, 2>{"saga_chapter"},
			Field<rules::StackItem, &rules::StackItem::source_keywords, 4>{
				"source_keywords", FieldPresence::optional_omit_default},
			Field<rules::StackItem, &rules::StackItem::is_emblem_source, 4>{
				"is_emblem_source", FieldPresence::optional_omit_default},
			Field<rules::StackItem, &rules::StackItem::source_label, 4>{
				"source_label", FieldPresence::optional_omit_default},
			Field<rules::StackItem, &rules::StackItem::was_kicked, 5>{
				"was_kicked", FieldPresence::optional_omit_default},
			Field<rules::StackItem, &rules::StackItem::from_escape, 5>{
				"from_escape", FieldPresence::optional_omit_default},
			Field<rules::StackItem, &rules::StackItem::cast_back_face, 5>{
				"cast_back_face", FieldPresence::optional_omit_default},
			Field<rules::StackItem, &rules::StackItem::is_loyalty_ability, 5>{
				"is_loyalty_ability", FieldPresence::optional_omit_default},
			Field<rules::StackItem, &rules::StackItem::source_transformed, 5>{
				"source_transformed", FieldPresence::optional_omit_default});
	};

	struct PendingTriggerSchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<rules::PendingTrigger, &rules::PendingTrigger::controller, 2>{"controller"},
			Field<rules::PendingTrigger, &rules::PendingTrigger::source_card_id, 2>{
				"source_card_id"},
			Field<rules::PendingTrigger, &rules::PendingTrigger::source_permanent_id, 2>{
				"source_permanent_id"},
			Field<rules::PendingTrigger, &rules::PendingTrigger::event, 2>{
				"event", FieldPresence::required, write_trigger_event, read_trigger_event},
			Field<rules::PendingTrigger, &rules::PendingTrigger::effect, 2>{
				"effect", FieldPresence::required, write_spell_effect, read_spell_effect},
			Field<rules::PendingTrigger, &rules::PendingTrigger::saga_chapter, 2>{"saga_chapter"},
			Field<rules::PendingTrigger, &rules::PendingTrigger::extra_effects, 2>{
				"extra_effects", FieldPresence::required, write_effect_array, read_effect_array},
			Field<rules::PendingTrigger, &rules::PendingTrigger::source_keywords, 4>{
				"source_keywords", FieldPresence::optional_omit_default},
			Field<rules::PendingTrigger, &rules::PendingTrigger::is_emblem_source, 4>{
				"is_emblem_source", FieldPresence::optional_omit_default},
			Field<rules::PendingTrigger, &rules::PendingTrigger::source_label, 4>{
				"source_label", FieldPresence::optional_omit_default});
	};

	struct PendingScrySchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<rules::PendingScry, &rules::PendingScry::player, 2>{"player"},
			Field<rules::PendingScry, &rules::PendingScry::cards, 2>{"cards"},
			Field<rules::PendingScry, &rules::PendingScry::after_effects, 2>{
				"after_effects", FieldPresence::required, write_effect_array, read_effect_array},
			Field<rules::PendingScry, &rules::PendingScry::after_target, 2>{
				"after_target", FieldPresence::required, write_target, read_target},
			Field<rules::PendingScry, &rules::PendingScry::after_secondary_target, 2>{
				"after_secondary_target", FieldPresence::required, write_target, read_target},
			Field<rules::PendingScry, &rules::PendingScry::after_source_permanent_id, 2>{
				"after_source_permanent_id"},
			Field<rules::PendingScry, &rules::PendingScry::after_source_label, 2>{
				"after_source_label"},
			Field<rules::PendingScry, &rules::PendingScry::after_target_card_id, 2>{
				"after_target_card_id"},
			Field<rules::PendingScry, &rules::PendingScry::source_card_id, 2>{
				"source_card_id", FieldPresence::optional},
			Field<rules::PendingScry, &rules::PendingScry::is_spell, 2>{"is_spell",
																		FieldPresence::optional},
			Field<rules::PendingScry, &rules::PendingScry::source_keywords, 4>{
				"source_keywords", FieldPresence::optional_omit_default},
			Field<rules::PendingScry, &rules::PendingScry::defer_spell_move, 4>{
				"defer_spell_move", FieldPresence::optional_omit_default},
			Field<rules::PendingScry, &rules::PendingScry::deferred_spell_card_id, 4>{
				"deferred_spell_card_id", FieldPresence::optional_omit_default},
			Field<rules::PendingScry, &rules::PendingScry::deferred_spell_controller, 4>{
				"deferred_spell_controller", FieldPresence::optional_omit_default},
			Field<rules::PendingScry, &rules::PendingScry::deferred_spell_from_flashback, 4>{
				"deferred_spell_from_flashback", FieldPresence::optional_omit_default},
			Field<rules::PendingScry, &rules::PendingScry::deferred_spell_cast_back_face, 5>{
				"deferred_spell_cast_back_face", FieldPresence::optional_omit_default});
	};

	struct PendingDiscardSchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<rules::PendingDiscard, &rules::PendingDiscard::player, 2>{"player"},
			Field<rules::PendingDiscard, &rules::PendingDiscard::remaining, 2>{"remaining"},
			Field<rules::PendingDiscard, &rules::PendingDiscard::after_effects, 2>{
				"after_effects", FieldPresence::optional, write_effect_array, read_effect_array},
			Field<rules::PendingDiscard, &rules::PendingDiscard::after_target, 2>{
				"after_target", FieldPresence::optional, write_target, read_target},
			Field<rules::PendingDiscard, &rules::PendingDiscard::after_secondary_target, 2>{
				"after_secondary_target", FieldPresence::optional, write_target, read_target},
			Field<rules::PendingDiscard, &rules::PendingDiscard::after_source_permanent_id, 2>{
				"after_source_permanent_id", FieldPresence::optional},
			Field<rules::PendingDiscard, &rules::PendingDiscard::after_source_label, 2>{
				"after_source_label", FieldPresence::optional},
			Field<rules::PendingDiscard, &rules::PendingDiscard::after_target_card_id, 2>{
				"after_target_card_id", FieldPresence::optional},
			Field<rules::PendingDiscard, &rules::PendingDiscard::source_card_id, 2>{
				"source_card_id", FieldPresence::optional},
			Field<rules::PendingDiscard, &rules::PendingDiscard::is_spell, 2>{
				"is_spell", FieldPresence::optional},
			Field<rules::PendingDiscard, &rules::PendingDiscard::source_keywords, 4>{
				"source_keywords", FieldPresence::optional_omit_default},
			Field<rules::PendingDiscard, &rules::PendingDiscard::defer_spell_move, 4>{
				"defer_spell_move", FieldPresence::optional_omit_default},
			Field<rules::PendingDiscard, &rules::PendingDiscard::deferred_spell_card_id, 4>{
				"deferred_spell_card_id", FieldPresence::optional_omit_default},
			Field<rules::PendingDiscard, &rules::PendingDiscard::deferred_spell_controller, 4>{
				"deferred_spell_controller", FieldPresence::optional_omit_default},
			Field<rules::PendingDiscard, &rules::PendingDiscard::deferred_spell_from_flashback, 4>{
				"deferred_spell_from_flashback", FieldPresence::optional_omit_default},
			Field<rules::PendingDiscard, &rules::PendingDiscard::deferred_spell_cast_back_face, 5>{
				"deferred_spell_cast_back_face", FieldPresence::optional_omit_default});
	};

	struct PendingSacrificeSchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<rules::PendingSacrifice, &rules::PendingSacrifice::player, 2>{"player"},
			Field<rules::PendingSacrifice, &rules::PendingSacrifice::remaining, 2>{"remaining"},
			Field<rules::PendingSacrifice, &rules::PendingSacrifice::after_effects, 2>{
				"after_effects", FieldPresence::optional, write_effect_array, read_effect_array},
			Field<rules::PendingSacrifice, &rules::PendingSacrifice::after_target, 2>{
				"after_target", FieldPresence::optional, write_target, read_target},
			Field<rules::PendingSacrifice, &rules::PendingSacrifice::after_secondary_target, 2>{
				"after_secondary_target", FieldPresence::optional, write_target, read_target},
			Field<rules::PendingSacrifice, &rules::PendingSacrifice::after_source_permanent_id, 2>{
				"after_source_permanent_id", FieldPresence::optional},
			Field<rules::PendingSacrifice, &rules::PendingSacrifice::after_source_label, 2>{
				"after_source_label", FieldPresence::optional},
			Field<rules::PendingSacrifice, &rules::PendingSacrifice::after_target_card_id, 2>{
				"after_target_card_id", FieldPresence::optional},
			Field<rules::PendingSacrifice, &rules::PendingSacrifice::source_card_id, 2>{
				"source_card_id", FieldPresence::optional},
			Field<rules::PendingSacrifice, &rules::PendingSacrifice::is_spell, 2>{
				"is_spell", FieldPresence::optional},
			Field<rules::PendingSacrifice, &rules::PendingSacrifice::source_keywords, 4>{
				"source_keywords", FieldPresence::optional_omit_default},
			Field<rules::PendingSacrifice, &rules::PendingSacrifice::defer_spell_move, 4>{
				"defer_spell_move", FieldPresence::optional_omit_default},
			Field<rules::PendingSacrifice, &rules::PendingSacrifice::deferred_spell_card_id, 4>{
				"deferred_spell_card_id", FieldPresence::optional_omit_default},
			Field<rules::PendingSacrifice, &rules::PendingSacrifice::deferred_spell_controller, 4>{
				"deferred_spell_controller", FieldPresence::optional_omit_default},
			Field<rules::PendingSacrifice, &rules::PendingSacrifice::deferred_spell_from_flashback,
				  4>{"deferred_spell_from_flashback", FieldPresence::optional_omit_default},
			Field<rules::PendingSacrifice, &rules::PendingSacrifice::deferred_spell_cast_back_face,
				  5>{"deferred_spell_cast_back_face", FieldPresence::optional_omit_default});
	};

	struct PendingLandFetchSchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<rules::PendingLandFetch, &rules::PendingLandFetch::player, 2>{"player"},
			Field<rules::PendingLandFetch, &rules::PendingLandFetch::available_colors, 2>{
				"available_colors"},
			Field<rules::PendingLandFetch, &rules::PendingLandFetch::after_effects, 2>{
				"after_effects", FieldPresence::optional, write_effect_array, read_effect_array},
			Field<rules::PendingLandFetch, &rules::PendingLandFetch::after_target, 2>{
				"after_target", FieldPresence::optional, write_target, read_target},
			Field<rules::PendingLandFetch, &rules::PendingLandFetch::after_secondary_target, 2>{
				"after_secondary_target", FieldPresence::optional, write_target, read_target},
			Field<rules::PendingLandFetch, &rules::PendingLandFetch::after_source_permanent_id, 2>{
				"after_source_permanent_id", FieldPresence::optional},
			Field<rules::PendingLandFetch, &rules::PendingLandFetch::after_source_label, 2>{
				"after_source_label", FieldPresence::optional},
			Field<rules::PendingLandFetch, &rules::PendingLandFetch::after_target_card_id, 2>{
				"after_target_card_id", FieldPresence::optional},
			Field<rules::PendingLandFetch, &rules::PendingLandFetch::source_card_id, 2>{
				"source_card_id", FieldPresence::optional},
			Field<rules::PendingLandFetch, &rules::PendingLandFetch::is_spell, 2>{
				"is_spell", FieldPresence::optional},
			Field<rules::PendingLandFetch, &rules::PendingLandFetch::source_keywords, 4>{
				"source_keywords", FieldPresence::optional_omit_default},
			Field<rules::PendingLandFetch, &rules::PendingLandFetch::defer_spell_move, 4>{
				"defer_spell_move", FieldPresence::optional_omit_default},
			Field<rules::PendingLandFetch, &rules::PendingLandFetch::deferred_spell_card_id, 4>{
				"deferred_spell_card_id", FieldPresence::optional_omit_default},
			Field<rules::PendingLandFetch, &rules::PendingLandFetch::deferred_spell_controller, 4>{
				"deferred_spell_controller", FieldPresence::optional_omit_default},
			Field<rules::PendingLandFetch, &rules::PendingLandFetch::deferred_spell_from_flashback,
				  4>{"deferred_spell_from_flashback", FieldPresence::optional_omit_default},
			Field<rules::PendingLandFetch, &rules::PendingLandFetch::deferred_spell_cast_back_face,
				  5>{"deferred_spell_cast_back_face", FieldPresence::optional_omit_default});
	};

	struct BlockAssignmentSchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<rules::BlockAssignment, &rules::BlockAssignment::blocker_id, 2>{"blocker_id"},
			Field<rules::BlockAssignment, &rules::BlockAssignment::attacker_id, 2>{"attacker_id"});
	};

	void write_blocks_field(labrador::JsonWriter& w, std::string_view k,
							const std::vector<rules::BlockAssignment>& blocks)
	{
		write_block_assignments(w, k, blocks);
	}
	void read_blocks_field(const labrador::JsonValue& n, const char* k,
						   std::vector<rules::BlockAssignment>& out, int version)
	{
		out = read_block_assignments(n, k, version);
	}

	struct CombatStateSchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<rules::CombatState, &rules::CombatState::attackers, 2>{"attackers"},
			Field<rules::CombatState, &rules::CombatState::blocks, 2>{
				"blocks", FieldPresence::required, write_blocks_field, read_blocks_field},
			Field<rules::CombatState, &rules::CombatState::blocked_attackers, 2>{
				"blocked_attackers"},
			Field<rules::CombatState, &rules::CombatState::dealt_first_strike, 2>{
				"dealt_first_strike"},
			Field<rules::CombatState, &rules::CombatState::attackers_declared, 2>{
				"attackers_declared"},
			Field<rules::CombatState, &rules::CombatState::blockers_declared, 2>{
				"blockers_declared"},
			Field<rules::CombatState, &rules::CombatState::blocker_order_declared, 3>{
				"blocker_order_declared", FieldPresence::optional},
			Field<rules::CombatState, &rules::CombatState::unordered_attackers, 3>{
				"unordered_attackers", FieldPresence::optional_omit_default},
			Field<rules::CombatState, &rules::CombatState::prevent_combat_damage, 4>{
				"prevent_combat_damage", FieldPresence::optional_omit_default},
			Field<rules::CombatState, &rules::CombatState::attacker_ally_targets, 5>{
				"attacker_ally_targets", FieldPresence::optional_omit_default,
				write_attacker_ally_targets, read_attacker_ally_targets});
	};

	void write_combat(labrador::JsonWriter& w, std::string_view k, const rules::CombatState& combat)
	{
		w.key(k);
		w.begin_object();
		write_fields<CombatStateSchema>(w, combat, current_resume_schema_version);
		w.end_object();
	}
	void read_combat(const labrador::JsonValue& n, const char* k, rules::CombatState& out,
					 int version)
	{
		const labrador::JsonValue obj = n.object(k);
		reject_unknown_keys_for_version<2, current_resume_schema_version, CombatStateSchema>(
			obj, version);
		read_fields<CombatStateSchema>(obj, out, version);
	}

	struct PermanentSchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<rules::Permanent, &rules::Permanent::instance_id, 2>{"instance_id"},
			Field<rules::Permanent, &rules::Permanent::card_id, 2>{"card_id"},
			Field<rules::Permanent, &rules::Permanent::controller, 2>{"controller"},
			Field<rules::Permanent, &rules::Permanent::tapped, 2>{"tapped"},
			Field<rules::Permanent, &rules::Permanent::summoning_sick, 2>{"summoning_sick"},
			Field<rules::Permanent, &rules::Permanent::is_token, 2>{"is_token"},
			Field<rules::Permanent, &rules::Permanent::damage, 2>{"damage"},
			Field<rules::Permanent, &rules::Permanent::plus_one_counters, 2>{"plus_one_counters"},
			Field<rules::Permanent, &rules::Permanent::temp_power, 2>{"temp_power"},
			Field<rules::Permanent, &rules::Permanent::temp_toughness, 2>{"temp_toughness"},
			Field<rules::Permanent, &rules::Permanent::dealt_deathtouch_damage, 2>{
				"dealt_deathtouch_damage"},
			Field<rules::Permanent, &rules::Permanent::attached_to, 2>{"attached_to"},
			Field<rules::Permanent, &rules::Permanent::activated_mask_this_turn, 2>{
				"activated_mask_this_turn"},
			Field<rules::Permanent, &rules::Permanent::saga_lore_counters, 2>{"saga_lore_counters"},
			Field<rules::Permanent, &rules::Permanent::saga_final_chapter_queued, 2>{
				"saga_final_chapter_queued"},
			Field<rules::Permanent, &rules::Permanent::temp_keywords, 3>{
				"temp_keywords", FieldPresence::optional_omit_default},
			Field<rules::Permanent, &rules::Permanent::sacrifice_at_end_step, 3>{
				"sacrifice_at_end_step", FieldPresence::optional_omit_default},
			Field<rules::Permanent, &rules::Permanent::shield_counters, 4>{
				"shield_counters", FieldPresence::optional_omit_default},
			Field<rules::Permanent, &rules::Permanent::minus_one_counters, 4>{
				"minus_one_counters", FieldPresence::optional_omit_default},
			Field<rules::Permanent, &rules::Permanent::keyword_counters, 4>{
				"keyword_counters", FieldPresence::optional_omit_default},
			Field<rules::Permanent, &rules::Permanent::stun_counters, 4>{
				"stun_counters", FieldPresence::optional_omit_default},
			Field<rules::Permanent, &rules::Permanent::charge_counters, 4>{
				"charge_counters", FieldPresence::optional_omit_default},
			Field<rules::Permanent, &rules::Permanent::loyalty_counters, 5>{
				"loyalty_counters", FieldPresence::optional_omit_default},
			Field<rules::Permanent, &rules::Permanent::loyalty_activated_this_turn, 5>{
				"loyalty_activated_this_turn", FieldPresence::optional_omit_default},
			Field<rules::Permanent, &rules::Permanent::transformed, 5>{
				"transformed", FieldPresence::optional_omit_default},
			Field<rules::Permanent, &rules::Permanent::replacements, 4>{
				"replacements", FieldPresence::optional_omit_default, write_replacements_field,
				read_replacements_field});
	};

	struct PhaseStopMaskSchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<rules::PhaseStopMask, &rules::PhaseStopMask::my_turn_stops, 3>{
				"my_turn_stops", FieldPresence::required,
				[](labrador::JsonWriter& w, std::string_view k, const std::uint16_t& v)
				{
					w.key(k);
					w.uinteger(static_cast<std::uint64_t>(v));
				},
				[](const labrador::JsonValue& n, const char* k, std::uint16_t& out, int)
				{
					const std::uint32_t raw = read_uint32(n, k);
					if (raw > 0xFFFFu)
					{
						throw std::runtime_error(n.where() + " field '" + k +
												 "': value exceeds uint16 range.");
					}
					out = static_cast<std::uint16_t>(raw);
				}},
			Field<rules::PhaseStopMask, &rules::PhaseStopMask::opp_turn_stops, 3>{
				"opp_turn_stops", FieldPresence::required,
				[](labrador::JsonWriter& w, std::string_view k, const std::uint16_t& v)
				{
					w.key(k);
					w.uinteger(static_cast<std::uint64_t>(v));
				},
				[](const labrador::JsonValue& n, const char* k, std::uint16_t& out, int)
				{
					const std::uint32_t raw = read_uint32(n, k);
					if (raw > 0xFFFFu)
					{
						throw std::runtime_error(n.where() + " field '" + k +
												 "': value exceeds uint16 range.");
					}
					out = static_cast<std::uint16_t>(raw);
				}});
	};

	void write_phase_stops(labrador::JsonWriter& w, std::string_view k,
						   const rules::PhaseStopMask& stops)
	{
		w.key(k);
		w.begin_object();
		write_fields<PhaseStopMaskSchema>(w, stops, current_resume_schema_version);
		w.end_object();
	}
	void read_phase_stops(const labrador::JsonValue& n, const char* k, rules::PhaseStopMask& out,
						  int version)
	{
		const labrador::JsonValue obj = n.object(k);
		reject_unknown_keys_for_version<3, current_resume_schema_version, PhaseStopMaskSchema>(
			obj, version);
		read_fields<PhaseStopMaskSchema>(obj, out, version);
	}

	struct ManualManaTapSchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<rules::ManualManaTap, &rules::ManualManaTap::permanent_id, 3>{"permanent_id"},
			Field<rules::ManualManaTap, &rules::ManualManaTap::colors_added, 3>{"colors_added"},
			Field<rules::ManualManaTap, &rules::ManualManaTap::colorless_added, 3>{
				"colorless_added"},
			Field<rules::ManualManaTap, &rules::ManualManaTap::was_land_tap, 3>{"was_land_tap"},
			Field<rules::ManualManaTap, &rules::ManualManaTap::ability_index, 3>{"ability_index"});
	};

	void write_manual_mana_taps(labrador::JsonWriter& w, std::string_view k,
								const std::vector<rules::ManualManaTap>& taps)
	{
		w.key(k);
		w.begin_array();
		for (const rules::ManualManaTap& tap : taps)
		{
			w.begin_object();
			write_fields<ManualManaTapSchema>(w, tap, current_resume_schema_version);
			w.end_object();
		}
		w.end_array();
	}
	void read_manual_mana_taps(const labrador::JsonValue& n, const char* k,
							   std::vector<rules::ManualManaTap>& out, int version)
	{
		const labrador::JsonValue arr = n.array(k);
		require_element_limit(arr, arr.size(), k_max_array_items, k);
		out.clear();
		out.reserve(arr.size());
		for (std::size_t i = 0; i < arr.size(); ++i)
		{
			const labrador::JsonValue node = arr.at(i);
			reject_unknown_keys_for_version<3, current_resume_schema_version, ManualManaTapSchema>(
				node, version);
			rules::ManualManaTap tap;
			read_fields<ManualManaTapSchema>(node, tap, version);
			out.push_back(std::move(tap));
		}
	}

	struct UndoActionSchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<rules::UndoAction, &rules::UndoAction::kind, 3>{"kind", FieldPresence::required,
																  write_undo_kind, read_undo_kind},
			Field<rules::UndoAction, &rules::UndoAction::permanent_id, 3>{"permanent_id"},
			Field<rules::UndoAction, &rules::UndoAction::card_id, 3>{"card_id"},
			Field<rules::UndoAction, &rules::UndoAction::hand_index, 3>{"hand_index"},
			Field<rules::UndoAction, &rules::UndoAction::entered_tapped, 3>{"entered_tapped"},
			Field<rules::UndoAction, &rules::UndoAction::prev_tapped, 3>{"prev_tapped"},
			Field<rules::UndoAction, &rules::UndoAction::ability_index, 3>{"ability_index"},
			Field<rules::UndoAction, &rules::UndoAction::prev_activated_mask, 3>{
				"prev_activated_mask"},
			Field<rules::UndoAction, &rules::UndoAction::auto_tapped_perm_ids, 3>{
				"auto_tapped_perm_ids"},
			Field<rules::UndoAction, &rules::UndoAction::colors_added, 3>{"colors_added"},
			Field<rules::UndoAction, &rules::UndoAction::colorless_added, 3>{"colorless_added"},
			Field<rules::UndoAction, &rules::UndoAction::prev_mana_pool, 3>{
				"prev_mana_pool", FieldPresence::required, write_mana_pool, read_mana_pool},
			Field<rules::UndoAction, &rules::UndoAction::prev_consecutive_passes, 3>{
				"prev_consecutive_passes"},
			Field<rules::UndoAction, &rules::UndoAction::rng_state_snapshot, 3>{
				"rng_state_snapshot"},
			Field<rules::UndoAction, &rules::UndoAction::turn_number, 3>{"turn_number"},
			Field<rules::UndoAction, &rules::UndoAction::phase, 3>{
				"phase", FieldPresence::required, write_phase_field, read_phase_field},
			Field<rules::UndoAction, &rules::UndoAction::priority_player, 3>{"priority_player"});
	};

	void write_undo_stack(labrador::JsonWriter& w, std::string_view k,
						  const std::vector<rules::UndoAction>& stack)
	{
		w.key(k);
		w.begin_array();
		for (const rules::UndoAction& act : stack)
		{
			w.begin_object();
			write_fields<UndoActionSchema>(w, act, current_resume_schema_version);
			w.end_object();
		}
		w.end_array();
	}
	void read_undo_stack(const labrador::JsonValue& n, const char* k,
						 std::vector<rules::UndoAction>& out, int version)
	{
		const labrador::JsonValue arr = n.array(k);
		require_element_limit(arr, arr.size(), rules::max_undo_stack_entries, k);
		out.clear();
		out.reserve(arr.size());
		for (std::size_t i = 0; i < arr.size(); ++i)
		{
			const labrador::JsonValue node = arr.at(i);
			reject_unknown_keys_for_version<3, current_resume_schema_version, UndoActionSchema>(
				node, version);
			rules::UndoAction act;
			read_fields<UndoActionSchema>(node, act, version);
			out.push_back(std::move(act));
		}
	}

	void write_optional_target(labrador::JsonWriter& w, std::string_view k,
							   const rules::Target& target)
	{
		if (target != rules::Target{})
		{
			write_target(w, k, target);
		}
	}

	void write_optional_chosen_mode(labrador::JsonWriter& w, std::string_view k, const int& v)
	{
		if (v != -1)
		{
			w.key(k);
			w.integer(static_cast<std::int64_t>(v));
		}
	}

	void write_optional_turn_number(labrador::JsonWriter& w, std::string_view k, const int& v)
	{
		if (v != 1)
		{
			w.key(k);
			w.integer(static_cast<std::int64_t>(v));
		}
	}

	void write_optional_phase(labrador::JsonWriter& w, std::string_view k, const rules::Phase& v)
	{
		if (v != rules::Phase::main_1)
		{
			write_phase_field(w, k, v);
		}
	}

	void write_optional_command_kind(labrador::JsonWriter& w, std::string_view k,
									 const rules::CommandKind& v)
	{
		if (v != rules::CommandKind::pass_priority)
		{
			write_command_kind(w, k, v);
		}
	}

	void write_optional_own_turn(labrador::JsonWriter& w, std::string_view k, const bool& v)
	{
		if (!v)
		{
			w.key(k);
			w.boolean(v);
		}
	}

	void write_optional_auto_pass_mode(labrador::JsonWriter& w, std::string_view k,
									   const rules::AutoPassMode& v)
	{
		if (v != rules::AutoPassMode::smart_auto)
		{
			write_auto_pass_mode(w, k, v);
		}
	}

	bool is_default_cast_options(const rules::CastOptions& opts) noexcept
	{
		return opts.target == rules::Target{} && opts.secondary_target == rules::Target{} &&
			   opts.chosen_x == 0 && opts.chosen_mode == -1 && opts.additional_cost_perm_id == 0 &&
			   !opts.additional_cost_hand_index.has_value() && !opts.kicked &&
			   !opts.cast_back_face && opts.delve_exile_indices.empty() &&
			   opts.escape_exile_indices.empty() && opts.convoke_perm_ids.empty();
	}

	struct CastOptionsSchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<rules::CastOptions, &rules::CastOptions::target, 3>{
				"target", FieldPresence::optional, write_optional_target, read_target},
			Field<rules::CastOptions, &rules::CastOptions::secondary_target, 3>{
				"secondary_target", FieldPresence::optional, write_optional_target, read_target},
			Field<rules::CastOptions, &rules::CastOptions::chosen_x, 3>{
				"chosen_x", FieldPresence::optional_omit_default},
			Field<rules::CastOptions, &rules::CastOptions::chosen_mode, 3>{
				"chosen_mode", FieldPresence::optional, write_optional_chosen_mode, nullptr},
			Field<rules::CastOptions, &rules::CastOptions::additional_cost_perm_id, 3>{
				"additional_cost_perm_id", FieldPresence::optional_omit_default},
			Field<rules::CastOptions, &rules::CastOptions::additional_cost_hand_index, 3>{
				"additional_cost_hand_index", FieldPresence::optional_omit_default},
			Field<rules::CastOptions, &rules::CastOptions::kicked, 5>{
				"kicked", FieldPresence::optional_omit_default},
			Field<rules::CastOptions, &rules::CastOptions::cast_back_face, 5>{
				"cast_back_face", FieldPresence::optional_omit_default},
			Field<rules::CastOptions, &rules::CastOptions::delve_exile_indices, 5>{
				"delve_exile_indices", FieldPresence::optional_omit_default, write_size_t_array,
				read_size_t_array},
			Field<rules::CastOptions, &rules::CastOptions::escape_exile_indices, 5>{
				"escape_exile_indices", FieldPresence::optional_omit_default, write_size_t_array,
				read_size_t_array},
			Field<rules::CastOptions, &rules::CastOptions::convoke_perm_ids, 5>{
				"convoke_perm_ids", FieldPresence::optional_omit_default});
	};

	void write_cast_options(labrador::JsonWriter& w, std::string_view k,
							const rules::CastOptions& opts)
	{
		if (is_default_cast_options(opts))
		{
			return;
		}
		w.key(k);
		w.begin_object();
		write_fields<CastOptionsSchema>(w, opts, current_resume_schema_version);
		w.end_object();
	}
	void read_cast_options(const labrador::JsonValue& n, const char* k, rules::CastOptions& out,
						   int version)
	{
		const labrador::JsonValue obj = n.object(k);
		reject_unknown_keys_for_version<3, current_resume_schema_version, CastOptionsSchema>(
			obj, version);
		read_fields<CastOptionsSchema>(obj, out, version);
	}

	struct MatchCommandSchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<rules::MatchCommand, &rules::MatchCommand::command_seq, 3>{
				"command_seq", FieldPresence::optional_omit_default},
			Field<rules::MatchCommand, &rules::MatchCommand::turn_number, 3>{
				"turn_number", FieldPresence::optional, write_optional_turn_number, nullptr},
			Field<rules::MatchCommand, &rules::MatchCommand::phase, 3>{
				"phase", FieldPresence::optional, write_optional_phase, read_phase_field},
			Field<rules::MatchCommand, &rules::MatchCommand::kind, 3>{
				"kind", FieldPresence::optional, write_optional_command_kind, read_command_kind},
			Field<rules::MatchCommand, &rules::MatchCommand::player, 3>{
				"player", FieldPresence::optional_omit_default},
			Field<rules::MatchCommand, &rules::MatchCommand::zone_index, 3>{
				"zone_index", FieldPresence::optional_omit_default},
			Field<rules::MatchCommand, &rules::MatchCommand::permanent_id, 3>{
				"permanent_id", FieldPresence::optional_omit_default},
			Field<rules::MatchCommand, &rules::MatchCommand::secondary_permanent_id, 3>{
				"secondary_permanent_id", FieldPresence::optional_omit_default},
			Field<rules::MatchCommand, &rules::MatchCommand::ability_index, 3>{
				"ability_index", FieldPresence::optional_omit_default},
			Field<rules::MatchCommand, &rules::MatchCommand::cast_options, 3>{
				"cast_options", FieldPresence::optional, write_cast_options, read_cast_options},
			Field<rules::MatchCommand, &rules::MatchCommand::target, 3>{
				"target", FieldPresence::optional, write_optional_target, read_target},
			Field<rules::MatchCommand, &rules::MatchCommand::attacker_ids, 3>{
				"attacker_ids", FieldPresence::optional_omit_default},
			Field<rules::MatchCommand, &rules::MatchCommand::attacker_ally_targets, 5>{
				"attacker_ally_targets", FieldPresence::optional_omit_default,
				write_attacker_ally_targets, read_attacker_ally_targets},
			Field<rules::MatchCommand, &rules::MatchCommand::blocks, 3>{
				"blocks", FieldPresence::optional_omit_default, write_blocks_field,
				read_blocks_field},
			Field<rules::MatchCommand, &rules::MatchCommand::ordered_blocker_ids, 3>{
				"ordered_blocker_ids", FieldPresence::optional_omit_default},
			Field<rules::MatchCommand, &rules::MatchCommand::mana_color, 3>{
				"mana_color", FieldPresence::optional_omit_default, write_opt_mana_color,
				read_opt_mana_color},
			Field<rules::MatchCommand, &rules::MatchCommand::flag, 3>{
				"flag", FieldPresence::optional_omit_default},
			Field<rules::MatchCommand, &rules::MatchCommand::target_phase, 3>{
				"target_phase", FieldPresence::optional, write_optional_phase, read_phase_field},
			Field<rules::MatchCommand, &rules::MatchCommand::own_turn, 3>{
				"own_turn", FieldPresence::optional, write_optional_own_turn, nullptr},
			Field<rules::MatchCommand, &rules::MatchCommand::auto_pass_mode, 3>{
				"auto_pass_mode", FieldPresence::optional, write_optional_auto_pass_mode,
				read_auto_pass_mode});
	};

	// Conservative upper bound for pretty-printed (4-space indent) JSON bytes.
	std::size_t estimate_command_json_bytes(const rules::MatchCommand& cmd) noexcept
	{
		std::size_t total = 32u;
		auto add_saturated = [&](std::size_t add) noexcept
		{
			if (total > k_max_resume_command_log_budget_bytes ||
				add > k_max_resume_command_log_budget_bytes - total)
			{
				total = k_max_resume_command_log_budget_bytes + 1u;
				return;
			}
			total += add;
		};
		auto add_array_cost = [&](std::size_t count, std::size_t per_item) noexcept
		{
			if (count == 0)
			{
				return;
			}
			if (count > k_max_resume_command_log_budget_bytes / per_item)
			{
				total = k_max_resume_command_log_budget_bytes + 1u;
				return;
			}
			add_saturated(48u + count * per_item);
		};

		if (cmd.command_seq != 0)
			add_saturated(52u);
		if (cmd.turn_number != 1)
			add_saturated(44u);
		if (cmd.phase != rules::Phase::main_1)
			add_saturated(64u);
		if (cmd.kind != rules::CommandKind::pass_priority)
			add_saturated(64u);
		if (cmd.player != 0)
			add_saturated(40u);
		if (cmd.zone_index != 0)
			add_saturated(48u);
		if (cmd.permanent_id != 0)
			add_saturated(48u);
		if (cmd.secondary_permanent_id != 0)
			add_saturated(56u);
		if (cmd.ability_index != 0)
			add_saturated(48u);
		if (!is_default_cast_options(cmd.cast_options))
		{
			add_saturated(56u);
			if (cmd.cast_options.target != rules::Target{})
				add_saturated(128u);
			if (cmd.cast_options.secondary_target != rules::Target{})
				add_saturated(136u);
			if (cmd.cast_options.chosen_x != 0)
				add_saturated(44u);
			if (cmd.cast_options.chosen_mode != -1)
				add_saturated(48u);
			if (cmd.cast_options.additional_cost_perm_id != 0)
				add_saturated(56u);
			if (cmd.cast_options.additional_cost_hand_index.has_value())
				add_saturated(60u);
			if (cmd.cast_options.kicked)
				add_saturated(36u);
			if (cmd.cast_options.cast_back_face)
				add_saturated(44u);
			add_array_cost(cmd.cast_options.delve_exile_indices.size(), 32u);
			add_array_cost(cmd.cast_options.escape_exile_indices.size(), 32u);
			add_array_cost(cmd.cast_options.convoke_perm_ids.size(), 32u);
		}
		if (cmd.target != rules::Target{})
			add_saturated(120u);
		add_array_cost(cmd.attacker_ids.size(), 32u);
		add_array_cost(cmd.attacker_ally_targets.size(), 128u);
		add_array_cost(cmd.blocks.size(), 128u);
		add_array_cost(cmd.ordered_blocker_ids.size(), 32u);
		if (cmd.mana_color.has_value())
			add_saturated(40u);
		if (cmd.flag)
			add_saturated(36u);
		if (cmd.target_phase != rules::Phase::main_1)
			add_saturated(68u);
		if (!cmd.own_turn)
			add_saturated(36u);
		if (cmd.auto_pass_mode != rules::AutoPassMode::smart_auto)
			add_saturated(60u);
		return total;
	}

	void write_command_log(labrador::JsonWriter& w, std::string_view k,
						   const std::vector<rules::MatchCommand>& log)
	{
		std::size_t start_index = log.size();
		std::size_t kept = 0;
		std::size_t bytes_used = 0;
		while (start_index > 0 && kept < k_max_resume_command_log_entries)
		{
			const std::size_t est = estimate_command_json_bytes(log[start_index - 1]);
			if (est > k_max_resume_command_log_budget_bytes - bytes_used)
			{
				break;
			}
			bytes_used += est;
			--start_index;
			++kept;
		}
		w.key(k);
		w.begin_array();
		for (std::size_t i = start_index; i < log.size(); ++i)
		{
			w.begin_object();
			write_fields<MatchCommandSchema>(w, log[i], current_resume_schema_version);
			w.end_object();
		}
		w.end_array();
	}
	void read_command_log(const labrador::JsonValue& n, const char* k,
						  std::vector<rules::MatchCommand>& out, int version)
	{
		const labrador::JsonValue arr = n.array(k);
		require_element_limit(arr, arr.size(), k_max_command_log_items, k);
		out.clear();
		out.reserve(arr.size());
		for (std::size_t i = 0; i < arr.size(); ++i)
		{
			const labrador::JsonValue node = arr.at(i);
			reject_unknown_keys_for_version<3, current_resume_schema_version, MatchCommandSchema>(
				node, version);
			rules::MatchCommand cmd;
			read_fields<MatchCommandSchema>(node, cmd, version);
			out.push_back(std::move(cmd));
		}
	}

	struct PlayerStateSchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<rules::PlayerState, &rules::PlayerState::life, 2>{"life"},
			Field<rules::PlayerState, &rules::PlayerState::library, 2>{"library"},
			Field<rules::PlayerState, &rules::PlayerState::hand, 2>{"hand"},
			Field<rules::PlayerState, &rules::PlayerState::graveyard, 2>{"graveyard"},
			Field<rules::PlayerState, &rules::PlayerState::graveyard_ids, 2>{
				"graveyard_ids", FieldPresence::optional_omit_default},
			Field<rules::PlayerState, &rules::PlayerState::exile, 2>{"exile"},
			Field<rules::PlayerState, &rules::PlayerState::adventure_exile, 5>{
				"adventure_exile", FieldPresence::optional_omit_default},
			Field<rules::PlayerState, &rules::PlayerState::mana_pool, 2>{
				"mana_pool", FieldPresence::required, write_mana_pool, read_mana_pool},
			Field<rules::PlayerState, &rules::PlayerState::lands_played_this_turn, 2>{
				"lands_played_this_turn"},
			Field<rules::PlayerState, &rules::PlayerState::lost_by_empty_draw, 2>{
				"lost_by_empty_draw"},
			Field<rules::PlayerState, &rules::PlayerState::mulligans_taken, 2>{"mulligans_taken"},
			Field<rules::PlayerState, &rules::PlayerState::mulligan_kept, 2>{"mulligan_kept"},
			Field<rules::PlayerState, &rules::PlayerState::bottom_cards_needed, 2>{
				"bottom_cards_needed"});
	};

	struct PlayerControlStateSchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<rules::PlayerControlState, &rules::PlayerControlState::manual_tapped_lands, 2>{
				"manual_tapped_lands"},
			Field<rules::PlayerControlState, &rules::PlayerControlState::manual_tapped_colors, 2>{
				"manual_tapped_colors"},
			Field<rules::PlayerControlState, &rules::PlayerControlState::phase_stops, 3>{
				"phase_stops", FieldPresence::optional, write_phase_stops, read_phase_stops},
			Field<rules::PlayerControlState, &rules::PlayerControlState::auto_pass_mode, 3>{
				"auto_pass_mode", FieldPresence::optional, write_auto_pass_mode,
				read_auto_pass_mode},
			Field<rules::PlayerControlState, &rules::PlayerControlState::manual_mana_taps, 3>{
				"manual_mana_taps", FieldPresence::optional_omit_default, write_manual_mana_taps,
				read_manual_mana_taps},
			Field<rules::PlayerControlState, &rules::PlayerControlState::undo_stack, 3>{
				"undo_stack", FieldPresence::optional_omit_default, write_undo_stack,
				read_undo_stack});
	};

	template <int Version> constexpr auto player_allowed_keys() noexcept
	{
		constexpr auto state_keys = allowed_keys_for_version<Version>(PlayerStateSchema::fields);
		constexpr auto ctrl_keys =
			allowed_keys_for_version<Version>(PlayerControlStateSchema::fields);
		std::array<std::string_view, state_keys.size() + ctrl_keys.size()> out{};
		std::size_t idx = 0;
		for (const std::string_view k : state_keys)
			out[idx++] = k;
		for (const std::string_view k : ctrl_keys)
			out[idx++] = k;
		return out;
	}

	void reject_unknown_player_keys(const labrador::JsonValue& node, int version)
	{
		if (version == 2)
		{
			static constexpr auto keys = player_allowed_keys<2>();
			node.reject_unknown_keys(keys);
		}
		else if (version == 3)
		{
			static constexpr auto keys = player_allowed_keys<3>();
			node.reject_unknown_keys(keys);
		}
		else if (version == 4)
		{
			static constexpr auto keys = player_allowed_keys<4>();
			node.reject_unknown_keys(keys);
		}
		else if (version == 5)
		{
			static constexpr auto keys = player_allowed_keys<5>();
			node.reject_unknown_keys(keys);
		}
		else
		{
			throw std::runtime_error(node.where() + ": unsupported schema_version " +
									 std::to_string(version) + ".");
		}
	}

	void write_players_with_controls(labrador::JsonWriter& w, std::string_view k,
									 const std::array<rules::PlayerState, 2>& players,
									 const std::array<rules::PlayerControlState, 2>& controls)
	{
		w.key(k);
		w.begin_array();
		for (std::size_t i = 0; i < players.size(); ++i)
		{
			w.begin_object();
			write_fields<PlayerStateSchema>(w, players[i], current_resume_schema_version);
			write_fields<PlayerControlStateSchema>(w, controls[i], current_resume_schema_version);
			w.end_object();
		}
		w.end_array();
	}
	void read_players_with_controls(const labrador::JsonValue& n, const char* k,
									std::array<rules::PlayerState, 2>& out_players,
									std::array<rules::PlayerControlState, 2>& out_controls,
									int version)
	{
		const labrador::JsonValue arr = n.array(k);
		if (arr.size() != out_players.size())
		{
			throw std::runtime_error(arr.where() + ": expected array of size 2, got " +
									 std::to_string(arr.size()) + ".");
		}
		for (std::size_t i = 0; i < out_players.size(); ++i)
		{
			const labrador::JsonValue pnode = arr.at(i);
			reject_unknown_player_keys(pnode, version);
			read_fields<PlayerStateSchema>(pnode, out_players[i], version);
			read_fields<PlayerControlStateSchema>(pnode, out_controls[i], version);
		}
	}

	void write_battlefield(labrador::JsonWriter& w, std::string_view k,
						   const std::vector<rules::Permanent>& battlefield)
	{
		w.key(k);
		w.begin_array();
		for (const rules::Permanent& perm : battlefield)
		{
			w.begin_object();
			write_fields<PermanentSchema>(w, perm, current_resume_schema_version);
			w.end_object();
		}
		w.end_array();
	}
	void read_battlefield(const labrador::JsonValue& n, const char* k,
						  std::vector<rules::Permanent>& out, int version)
	{
		const labrador::JsonValue arr = n.array(k);
		require_element_limit(arr, arr.size(), k_max_battlefield_parse_items, k);
		out.clear();
		out.reserve(arr.size());
		for (std::size_t i = 0; i < arr.size(); ++i)
		{
			const labrador::JsonValue node = arr.at(i);
			reject_unknown_keys_for_version<2, current_resume_schema_version, PermanentSchema>(
				node, version);
			rules::Permanent perm;
			read_fields<PermanentSchema>(node, perm, version);
			out.push_back(std::move(perm));
		}
	}

	void write_stack(labrador::JsonWriter& w, std::string_view k,
					 const std::vector<rules::StackItem>& stack)
	{
		w.key(k);
		w.begin_array();
		for (const rules::StackItem& item : stack)
		{
			w.begin_object();
			write_fields<StackItemSchema>(w, item, current_resume_schema_version);
			w.end_object();
		}
		w.end_array();
	}
	void read_stack(const labrador::JsonValue& n, const char* k, std::vector<rules::StackItem>& out,
					int version)
	{
		const labrador::JsonValue arr = n.array(k);
		require_element_limit(arr, arr.size(), k_max_array_items, k);
		out.clear();
		out.reserve(arr.size());
		for (std::size_t i = 0; i < arr.size(); ++i)
		{
			const labrador::JsonValue node = arr.at(i);
			reject_unknown_keys_for_version<2, current_resume_schema_version, StackItemSchema>(
				node, version);
			rules::StackItem item;
			read_fields<StackItemSchema>(node, item, version);
			out.push_back(std::move(item));
		}
	}

	void write_pending_triggers(labrador::JsonWriter& w, std::string_view k,
								const std::vector<rules::PendingTrigger>& triggers)
	{
		w.key(k);
		w.begin_array();
		for (const rules::PendingTrigger& trig : triggers)
		{
			w.begin_object();
			write_fields<PendingTriggerSchema>(w, trig, current_resume_schema_version);
			w.end_object();
		}
		w.end_array();
	}
	void read_pending_triggers(const labrador::JsonValue& n, const char* k,
							   std::vector<rules::PendingTrigger>& out, int version)
	{
		const labrador::JsonValue arr = n.array(k);
		require_element_limit(arr, arr.size(), k_max_array_items, k);
		out.clear();
		out.reserve(arr.size());
		for (std::size_t i = 0; i < arr.size(); ++i)
		{
			const labrador::JsonValue node = arr.at(i);
			reject_unknown_keys_for_version<2, current_resume_schema_version, PendingTriggerSchema>(
				node, version);
			rules::PendingTrigger trig;
			read_fields<PendingTriggerSchema>(node, trig, version);
			out.push_back(std::move(trig));
		}
	}

	struct PendingTriggerTargetSchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<rules::PendingTriggerTarget, &rules::PendingTriggerTarget::player, 3>{"player"},
			Field<rules::PendingTriggerTarget, &rules::PendingTriggerTarget::trigger_index, 3>{
				"trigger_index"});
	};

	struct StaticBuffDefSchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<rules::StaticBuffDef, &rules::StaticBuffDef::scope, 4>{
				"scope", FieldPresence::required, write_static_buff_scope, read_static_buff_scope},
			Field<rules::StaticBuffDef, &rules::StaticBuffDef::subtype, 4>{"subtype"},
			Field<rules::StaticBuffDef, &rules::StaticBuffDef::power_delta, 4>{"power_delta"},
			Field<rules::StaticBuffDef, &rules::StaticBuffDef::toughness_delta, 4>{
				"toughness_delta"},
			Field<rules::StaticBuffDef, &rules::StaticBuffDef::keywords, 4>{"keywords"},
			Field<rules::StaticBuffDef, &rules::StaticBuffDef::ward_delta, 4>{"ward_delta"},
			Field<rules::StaticBuffDef, &rules::StaticBuffDef::protection_colors, 4>{
				"protection_colors", FieldPresence::optional_omit_default});
	};

	void write_static_buffs(labrador::JsonWriter& w, std::string_view k,
							const std::vector<rules::StaticBuffDef>& buffs)
	{
		w.key(k);
		w.begin_array();
		for (const rules::StaticBuffDef& buff : buffs)
		{
			w.begin_object();
			write_fields<StaticBuffDefSchema>(w, buff, current_resume_schema_version);
			w.end_object();
		}
		w.end_array();
	}
	void read_static_buffs(const labrador::JsonValue& n, const char* k,
						   std::vector<rules::StaticBuffDef>& out, int version)
	{
		const labrador::JsonValue arr = n.array(k);
		require_element_limit(arr, arr.size(), k_max_array_items, k);
		out.clear();
		out.reserve(arr.size());
		for (std::size_t i = 0; i < arr.size(); ++i)
		{
			const labrador::JsonValue node = arr.at(i);
			reject_unknown_keys_for_version<4, current_resume_schema_version, StaticBuffDefSchema>(
				node, version);
			rules::StaticBuffDef buff;
			read_fields<StaticBuffDefSchema>(node, buff, version);
			out.push_back(std::move(buff));
		}
	}

	struct TriggerDefSchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<rules::TriggerDef, &rules::TriggerDef::event, 4>{
				"event", FieldPresence::required, write_trigger_event, read_trigger_event},
			Field<rules::TriggerDef, &rules::TriggerDef::effects, 4>{
				"effects", FieldPresence::required, write_effect_array, read_effect_array});
	};

	void write_triggers(labrador::JsonWriter& w, std::string_view k,
						const std::vector<rules::TriggerDef>& triggers)
	{
		w.key(k);
		w.begin_array();
		for (const rules::TriggerDef& trig : triggers)
		{
			w.begin_object();
			write_fields<TriggerDefSchema>(w, trig, current_resume_schema_version);
			w.end_object();
		}
		w.end_array();
	}
	void read_triggers(const labrador::JsonValue& n, const char* k,
					   std::vector<rules::TriggerDef>& out, int version)
	{
		const labrador::JsonValue arr = n.array(k);
		require_element_limit(arr, arr.size(), k_max_array_items, k);
		out.clear();
		out.reserve(arr.size());
		constexpr std::array<std::string_view, 3> allowed = {"event", "effect", "effects"};
		for (std::size_t i = 0; i < arr.size(); ++i)
		{
			const labrador::JsonValue node = arr.at(i);
			node.reject_unknown_keys(allowed);
			rules::TriggerDef trig;
			read_trigger_event(node, "event", trig.event, version);
			const bool has_single = node.has("effect");
			const bool has_multi = node.has("effects");
			if (!has_single && !has_multi)
			{
				throw std::runtime_error(node.where() +
										 ": trigger requires 'effects' (or legacy 'effect').");
			}
			if (has_multi)
			{
				read_effect_array(node, "effects", trig.effects, version);
			}
			if (has_single)
			{
				rules::SpellEffect legacy_eff;
				read_spell_effect(node, "effect", legacy_eff, version);
				if (trig.effects.empty() && legacy_eff.kind != rules::EffectKind::none)
				{
					trig.effects.push_back(std::move(legacy_eff));
				}
			}
			out.push_back(std::move(trig));
		}
	}

	struct EmblemDefSchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<rules::EmblemDef, &rules::EmblemDef::id, 4>{"id"},
			Field<rules::EmblemDef, &rules::EmblemDef::label, 4>{"label"},
			Field<rules::EmblemDef, &rules::EmblemDef::static_buffs, 4>{
				"static_buffs", FieldPresence::optional_omit_default, write_static_buffs,
				read_static_buffs},
			Field<rules::EmblemDef, &rules::EmblemDef::triggers, 4>{
				"triggers", FieldPresence::optional_omit_default, write_triggers, read_triggers});
	};

	void write_emblems(labrador::JsonWriter& w, std::string_view k,
					   const std::vector<rules::EmblemDef>& emblems)
	{
		w.key(k);
		w.begin_array();
		for (const rules::EmblemDef& emb : emblems)
		{
			w.begin_object();
			write_fields<EmblemDefSchema>(w, emb, current_resume_schema_version);
			w.end_object();
		}
		w.end_array();
	}
	void read_emblems(const labrador::JsonValue& n, const char* k,
					  std::vector<rules::EmblemDef>& out, int version)
	{
		const labrador::JsonValue arr = n.array(k);
		require_element_limit(arr, arr.size(), 64u, k);
		out.clear();
		out.reserve(arr.size());
		for (std::size_t i = 0; i < arr.size(); ++i)
		{
			const labrador::JsonValue node = arr.at(i);
			reject_unknown_keys_for_version<4, current_resume_schema_version, EmblemDefSchema>(
				node, version);
			rules::EmblemDef emb;
			read_fields<EmblemDefSchema>(node, emb, version);
			out.push_back(std::move(emb));
		}
	}

	struct MatchSideOverridesSchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<rules::MatchSideOverrides, &rules::MatchSideOverrides::starting_life, 4>{
				"starting_life", FieldPresence::optional_omit_default},
			Field<rules::MatchSideOverrides, &rules::MatchSideOverrides::starting_hand_size, 4>{
				"starting_hand_size", FieldPresence::optional_omit_default},
			Field<rules::MatchSideOverrides, &rules::MatchSideOverrides::emblems, 4>{
				"emblems", FieldPresence::optional_omit_default, write_emblems, read_emblems});
	};

	bool is_default_rule_overrides(const rules::MatchRuleOverrides& ov) noexcept
	{
		for (const rules::MatchSideOverrides& side : ov.sides)
		{
			if (side.starting_life.has_value() || side.starting_hand_size.has_value() ||
				!side.emblems.empty())
			{
				return false;
			}
		}
		return true;
	}

	struct MatchRulesConfigSchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<rules::MatchRulesConfig, &rules::MatchRulesConfig::max_creature_slots, 2>{
				"max_creature_slots"},
			Field<rules::MatchRulesConfig, &rules::MatchRulesConfig::max_support_slots, 2>{
				"max_support_slots"},
			Field<rules::MatchRulesConfig, &rules::MatchRulesConfig::max_ally_slots, 5>{
				"max_ally_slots", FieldPresence::optional},
			Field<rules::MatchRulesConfig, &rules::MatchRulesConfig::modifier, 2>{
				"modifier", FieldPresence::required, write_modifier_field, read_modifier_field},
			Field<rules::MatchRulesConfig, &rules::MatchRulesConfig::modifiers, 4>{
				"modifiers", FieldPresence::optional_omit_default},
			Field<rules::MatchRulesConfig, &rules::MatchRulesConfig::overrides, 4>{
				"overrides", FieldPresence::optional, write_rule_overrides, read_rule_overrides},
			Field<rules::MatchRulesConfig, &rules::MatchRulesConfig::goldfish_mode, 4>{
				"goldfish_mode", FieldPresence::optional_omit_default},
			Field<rules::MatchRulesConfig, &rules::MatchRulesConfig::survive_turn_limit, 4>{
				"survive_turn_limit", FieldPresence::optional_omit_default});
	};

	struct MatchStatsSchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<rules::MatchStats, &rules::MatchStats::total_damage_dealt, 2>{
				"total_damage_dealt"},
			Field<rules::MatchStats, &rules::MatchStats::total_spells_cast, 2>{"total_spells_cast"},
			Field<rules::MatchStats, &rules::MatchStats::total_creatures_summoned, 2>{
				"total_creatures_summoned"},
			Field<rules::MatchStats, &rules::MatchStats::total_cyclings, 2>{"total_cyclings"},
			Field<rules::MatchStats, &rules::MatchStats::total_flashbacks, 2>{"total_flashbacks"},
			Field<rules::MatchStats, &rules::MatchStats::total_saga_chapters, 2>{
				"total_saga_chapters"});
	};

	template <typename Schema, typename T>
	void write_pending_choice_object(labrador::JsonWriter& w, std::string_view k, const T& value)
	{
		w.key(k);
		w.begin_object();
		write_fields<Schema>(w, value, current_resume_schema_version);
		w.end_object();
	}

	template <typename Schema, typename T>
	void read_pending_choice_variant(const labrador::JsonValue& n, const char* k,
									 rules::MatchState& state, int version)
	{
		if (!n.has(k))
		{
			return;
		}
		if (state.has_pending_choice())
		{
			throw std::runtime_error("Resume snapshot field 'match_state." + std::string(k) +
									 "' conflicts with an already-active pending choice.");
		}
		const labrador::JsonValue obj = n.object(k);
		reject_unknown_keys_for_version<2, current_resume_schema_version, Schema>(obj, version);
		T value;
		read_fields<Schema>(obj, value, version);
		state.set_pending_choice(std::move(value));
	}

	template <typename... Arrays> constexpr auto concat_key_arrays(const Arrays&... arrays) noexcept
	{
		constexpr std::size_t total = (std::tuple_size_v<Arrays> + ... + std::size_t{0});
		std::array<std::string_view, total> out{};
		std::size_t idx = 0;
		auto copy_one = [&](const auto& arr)
		{
			for (std::string_view key : arr)
			{
				out[idx++] = key;
			}
		};
		(copy_one(arrays), ...);
		return out;
	}

	struct MatchStateSchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<rules::MatchState, &rules::MatchState::battlefield, 2>{
				"battlefield", FieldPresence::required, write_battlefield, read_battlefield},
			Field<rules::MatchState, &rules::MatchState::stack, 2>{"stack", FieldPresence::required,
																   write_stack, read_stack},
			Field<rules::MatchState, &rules::MatchState::pending_triggers, 2>{
				"pending_triggers", FieldPresence::required, write_pending_triggers,
				read_pending_triggers},
			Field<rules::MatchState, &rules::MatchState::combat, 2>{
				"combat", FieldPresence::required, write_combat, read_combat},
			Field<rules::MatchState, &rules::MatchState::active_player, 2>{"active_player"},
			Field<rules::MatchState, &rules::MatchState::priority_player, 2>{"priority_player"},
			Field<rules::MatchState, &rules::MatchState::consecutive_passes, 2>{
				"consecutive_passes"},
			Field<rules::MatchState, &rules::MatchState::starting_player, 2>{"starting_player"},
			Field<rules::MatchState, &rules::MatchState::turn_number, 2>{"turn_number"},
			Field<rules::MatchState, &rules::MatchState::phase, 2>{
				"phase", FieldPresence::required, write_phase_field, read_phase_field},
			Field<rules::MatchState, &rules::MatchState::winner, 2>{
				"winner", FieldPresence::optional_omit_default},
			Field<rules::MatchState, &rules::MatchState::is_draw, 2>{"is_draw"},
			Field<rules::MatchState, &rules::MatchState::rng_state, 2>{"rng_state"},
			Field<rules::MatchState, &rules::MatchState::next_instance_id, 2>{"next_instance_id"},
			Field<rules::MatchState, &rules::MatchState::next_stack_id, 2>{"next_stack_id"},
			Field<rules::MatchState, &rules::MatchState::triggers_queued_this_turn, 2>{
				"triggers_queued_this_turn"},
			Field<rules::MatchState, &rules::MatchState::action_log, 2>{"action_log"},
			Field<rules::MatchState, &rules::MatchState::initial_seed, 3>{"initial_seed",
																		  FieldPresence::optional},
			Field<rules::MatchState, &rules::MatchState::next_command_seq, 3>{
				"next_command_seq", FieldPresence::optional},
			Field<rules::MatchState, &rules::MatchState::record_commands, 3>{
				"record_commands", FieldPresence::optional},
			Field<rules::MatchState, &rules::MatchState::command_log, 3>{
				"command_log", FieldPresence::optional_omit_default, write_command_log,
				read_command_log},
			Field<rules::MatchState, &rules::MatchState::record_log, 4>{"record_log",
																		FieldPresence::optional});
	};

	template <int Version> constexpr auto match_state_allowed_keys() noexcept
	{
		constexpr std::array<std::string_view, 1> players_key{"players"};
		constexpr auto base = allowed_keys_for_version<Version>(MatchStateSchema::fields);
		constexpr auto cfg = allowed_keys_for_version<Version>(MatchRulesConfigSchema::fields);
		constexpr auto st = allowed_keys_for_version<Version>(MatchStatsSchema::fields);
		if constexpr (Version >= 3)
		{
			constexpr std::array<std::string_view, 5> choice_keys{
				"pending_scry",		  "pending_discard",		"pending_sacrifice",
				"pending_land_fetch", "pending_trigger_target",
			};
			return concat_key_arrays(players_key, base, cfg, st, choice_keys);
		}
		else
		{
			constexpr std::array<std::string_view, 4> choice_keys{
				"pending_scry",
				"pending_discard",
				"pending_sacrifice",
				"pending_land_fetch",
			};
			return concat_key_arrays(players_key, base, cfg, st, choice_keys);
		}
	}
} // namespace

void write_rule_overrides(labrador::JsonWriter& w, std::string_view k,
						  const rules::MatchRuleOverrides& ov)
{
	if (is_default_rule_overrides(ov))
	{
		return;
	}
	w.key(k);
	w.begin_object();
	w.key("sides");
	w.begin_array();
	for (const rules::MatchSideOverrides& side : ov.sides)
	{
		w.begin_object();
		write_fields<MatchSideOverridesSchema>(w, side, current_resume_schema_version);
		w.end_object();
	}
	w.end_array();
	w.end_object();
}

void read_rule_overrides(const labrador::JsonValue& n, const char* k,
						 rules::MatchRuleOverrides& out, int version)
{
	constexpr std::array<std::string_view, 1> allowed = {"sides"};
	const labrador::JsonValue obj = n.object(k);
	obj.reject_unknown_keys(allowed);
	const labrador::JsonValue sides = obj.array("sides");
	if (sides.size() != 2u)
	{
		throw std::runtime_error(sides.where() + ": expected array of size 2, got " +
								 std::to_string(sides.size()) + ".");
	}
	for (std::size_t i = 0; i < 2u; ++i)
	{
		const labrador::JsonValue snode = sides.at(i);
		reject_unknown_keys_for_version<4, current_resume_schema_version, MatchSideOverridesSchema>(
			snode, version);
		rules::MatchSideOverrides side;
		read_fields<MatchSideOverridesSchema>(snode, side, version);
		out.sides[i] = std::move(side);
	}
}

void validate_rule_overrides(const rules::MatchRuleOverrides& ov, const world::PackData& pack,
							 std::string_view prefix)
{
	for (std::size_t p = 0; p < 2u; ++p)
	{
		const rules::MatchSideOverrides& side = ov.sides[p];
		const std::string side_prefix = std::string(prefix) + ".sides[" + std::to_string(p) + "]";
		if (side.starting_life.has_value() && *side.starting_life < 1)
		{
			throw std::runtime_error("Resume snapshot field '" + side_prefix +
									 ".starting_life' must be >= 1.");
		}
		if (side.starting_hand_size.has_value() && *side.starting_hand_size < 0)
		{
			throw std::runtime_error("Resume snapshot field '" + side_prefix +
									 ".starting_hand_size' must be >= 0.");
		}
		for (std::size_t ei = 0; ei < side.emblems.size(); ++ei)
		{
			const rules::EmblemDef& emb = side.emblems[ei];
			const std::string emb_prefix = side_prefix + ".emblems[" + std::to_string(ei) + "]";
			for (std::size_t ti = 0; ti < emb.triggers.size(); ++ti)
			{
				const rules::TriggerDef& trig = emb.triggers[ti];
				const std::string tprefix = emb_prefix + ".triggers[" + std::to_string(ti) + "]";
				for (std::size_t ej = 0; ej < trig.effects.size(); ++ej)
				{
					require_optional_card(pack, trig.effects[ej].token_card_id,
										  tprefix + ".effects[" + std::to_string(ej) +
											  "].token_card_id");
				}
			}
		}
	}
}

void require_card(const world::PackData& pack, std::string_view card_id,
				  const std::string& field_path)
{
	if (card_id.empty() || world::find_card(pack, card_id) == nullptr)
	{
		throw std::runtime_error("Resume snapshot field '" + field_path +
								 "' references unknown card_id '" + std::string(card_id) +
								 "' for pack '" + pack.id + "'.");
	}
}

void require_optional_card(const world::PackData& pack, std::string_view card_id,
						   const std::string& field_path)
{
	if (!card_id.empty())
	{
		require_card(pack, card_id, field_path);
	}
}

void require_player_index(int player, std::string_view field_path)
{
	if (player < 0 || player > 1)
	{
		throw std::runtime_error("Resume snapshot field '" + std::string(field_path) +
								 "' has invalid player index " + std::to_string(player) +
								 " (expected 0 or 1).");
	}
}

void validate_card_list(const world::PackData& pack, const std::vector<std::string>& cards,
						std::string_view field_prefix)
{
	for (std::size_t i = 0; i < cards.size(); ++i)
	{
		require_card(pack, cards[i], std::string(field_prefix) + "[" + std::to_string(i) + "]");
	}
}

void write_block_assignments(labrador::JsonWriter& writer, std::string_view key_name,
							 const std::vector<rules::BlockAssignment>& blocks)
{
	writer.key(key_name);
	writer.begin_array();
	for (const rules::BlockAssignment& block : blocks)
	{
		writer.begin_object();
		write_fields<BlockAssignmentSchema>(writer, block, current_resume_schema_version);
		writer.end_object();
	}
	writer.end_array();
}

std::vector<rules::BlockAssignment> read_block_assignments(const labrador::JsonValue& node,
														   const char* key_name, int version)
{
	const labrador::JsonValue arr = node.array(key_name);
	require_element_limit(arr, arr.size(), k_max_array_items, key_name);
	std::vector<rules::BlockAssignment> blocks;
	blocks.reserve(arr.size());
	for (std::size_t i = 0; i < arr.size(); ++i)
	{
		const labrador::JsonValue bnode = arr.at(i);
		reject_unknown_keys_for_version<2, current_resume_schema_version, BlockAssignmentSchema>(
			bnode, version);
		rules::BlockAssignment block;
		read_fields<BlockAssignmentSchema>(bnode, block, version);
		blocks.push_back(block);
	}
	return blocks;
}

void write_match_state(labrador::JsonWriter& writer, const rules::MatchState& state)
{
	writer.begin_object();
	write_players_with_controls(writer, "players", state.players, state.player_controls);
	write_fields<MatchStateSchema>(writer, state, current_resume_schema_version);
	if (state.pending_choice.has_value())
	{
		std::visit(
			[&](const auto& choice)
			{
				using T = std::decay_t<decltype(choice)>;
				if constexpr (std::is_same_v<T, rules::PendingScry>)
				{
					write_pending_choice_object<PendingScrySchema>(writer, "pending_scry", choice);
				}
				else if constexpr (std::is_same_v<T, rules::PendingDiscard>)
				{
					write_pending_choice_object<PendingDiscardSchema>(writer, "pending_discard",
																	  choice);
				}
				else if constexpr (std::is_same_v<T, rules::PendingSacrifice>)
				{
					write_pending_choice_object<PendingSacrificeSchema>(writer, "pending_sacrifice",
																		choice);
				}
				else if constexpr (std::is_same_v<T, rules::PendingLandFetch>)
				{
					write_pending_choice_object<PendingLandFetchSchema>(
						writer, "pending_land_fetch", choice);
				}
				else if constexpr (std::is_same_v<T, rules::PendingTriggerTarget>)
				{
					write_pending_choice_object<PendingTriggerTargetSchema>(
						writer, "pending_trigger_target", choice);
				}
			},
			*state.pending_choice);
	}
	write_fields<MatchRulesConfigSchema>(writer, state.config, current_resume_schema_version);
	write_fields<MatchStatsSchema>(writer, state.stats, current_resume_schema_version);
	writer.end_object();
}

rules::MatchState read_match_state(const labrador::JsonValue& node, int version)
{
	if (version == 2)
	{
		static constexpr auto keys = match_state_allowed_keys<2>();
		node.reject_unknown_keys(keys);
	}
	else if (version == 3)
	{
		static constexpr auto keys = match_state_allowed_keys<3>();
		node.reject_unknown_keys(keys);
	}
	else if (version == 4)
	{
		static constexpr auto keys = match_state_allowed_keys<4>();
		node.reject_unknown_keys(keys);
	}
	else if (version == 5)
	{
		static constexpr auto keys = match_state_allowed_keys<5>();
		node.reject_unknown_keys(keys);
	}
	else
	{
		throw std::runtime_error(node.where() + ": unsupported schema_version " +
								 std::to_string(version) + ".");
	}
	rules::MatchState state;
	read_players_with_controls(node, "players", state.players, state.player_controls, version);
	read_fields<MatchStateSchema>(node, state, version);
	read_fields<MatchRulesConfigSchema>(node, state.config, version);
	read_fields<MatchStatsSchema>(node, state.stats, version);
	read_pending_choice_variant<PendingScrySchema, rules::PendingScry>(node, "pending_scry", state,
																	   version);
	read_pending_choice_variant<PendingDiscardSchema, rules::PendingDiscard>(
		node, "pending_discard", state, version);
	read_pending_choice_variant<PendingSacrificeSchema, rules::PendingSacrifice>(
		node, "pending_sacrifice", state, version);
	read_pending_choice_variant<PendingLandFetchSchema, rules::PendingLandFetch>(
		node, "pending_land_fetch", state, version);
	if (version >= 3)
	{
		read_pending_choice_variant<PendingTriggerTargetSchema, rules::PendingTriggerTarget>(
			node, "pending_trigger_target", state, version);
	}
	return state;
}

void validate_match_state(const rules::MatchState& state, const world::PackData& pack)
{
	require_player_index(state.active_player, "match_state.active_player");
	require_player_index(state.priority_player, "match_state.priority_player");
	require_player_index(state.starting_player, "match_state.starting_player");
	if (state.winner.has_value() && state.is_draw)
	{
		throw std::runtime_error(
			"Resume snapshot field 'match_state' cannot have both winner and is_draw set.");
	}
	if (state.winner.has_value())
	{
		require_player_index(*state.winner, "match_state.winner");
	}
	if (state.consecutive_passes < 0 || state.consecutive_passes > 2)
	{
		throw std::runtime_error(
			"Resume snapshot field 'match_state.consecutive_passes' must be in [0, 2] (got " +
			std::to_string(state.consecutive_passes) + ").");
	}
	if (state.triggers_queued_this_turn < 0)
	{
		throw std::runtime_error(
			"Resume snapshot field 'match_state.triggers_queued_this_turn' must be >= 0 (got " +
			std::to_string(state.triggers_queued_this_turn) + ").");
	}
	if (state.turn_number < 1)
	{
		throw std::runtime_error(
			"Resume snapshot field 'match_state.turn_number' must be >= 1 (got " +
			std::to_string(state.turn_number) + ").");
	}
	if (state.config.max_creature_slots < 1)
	{
		throw std::runtime_error(
			"Resume snapshot field 'match_state.max_creature_slots' must be >= 1 (got " +
			std::to_string(state.config.max_creature_slots) + ").");
	}
	if (state.config.max_support_slots < 1)
	{
		throw std::runtime_error(
			"Resume snapshot field 'match_state.max_support_slots' must be >= 1 (got " +
			std::to_string(state.config.max_support_slots) + ").");
	}
	if (state.config.max_ally_slots < 1)
	{
		throw std::runtime_error(
			"Resume snapshot field 'match_state.max_ally_slots' must be >= 1 (got " +
			std::to_string(state.config.max_ally_slots) + ").");
	}
	if (state.config.survive_turn_limit < 0)
	{
		throw std::runtime_error(
			"Resume snapshot field 'match_state.survive_turn_limit' must be >= 0 (got " +
			std::to_string(state.config.survive_turn_limit) + ").");
	}
	if (static_cast<int>(state.battlefield.size()) > rules::max_total_battlefield_permanents)
	{
		throw std::runtime_error("Resume snapshot field 'match_state.battlefield' size " +
								 std::to_string(state.battlefield.size()) + " exceeds limit of " +
								 std::to_string(rules::max_total_battlefield_permanents) + ".");
	}
	if (!is_valid_duel_modifier(state.config.modifier))
	{
		throw std::runtime_error(
			"Resume snapshot field 'match_state.modifier' has invalid modifier value.");
	}
	if (!is_valid_modifier_flags(state.config.modifiers))
	{
		throw std::runtime_error(
			"Resume snapshot field 'match_state.modifiers' contains unsupported flag bits.");
	}
	{
		std::string conflict_reason;
		if (world::modifiers_conflict(state.config.effective_modifiers(), &conflict_reason))
		{
			throw std::runtime_error("Resume snapshot field 'match_state.modifiers' conflicts: " +
									 conflict_reason);
		}
	}
	validate_rule_overrides(state.config.overrides, pack, "match_state.overrides");
	if (state.next_instance_id < 1)
	{
		throw std::runtime_error(
			"Resume snapshot field 'match_state.next_instance_id' must be >= 1.");
	}
	if (state.next_command_seq < 1)
	{
		throw std::runtime_error(
			"Resume snapshot field 'match_state.next_command_seq' must be >= 1.");
	}

	int max_instance_id_used = 0;
	int max_stack_id_used = 0;
	auto validate_target_shape = [](const rules::Target& t, const std::string& field)
	{
		switch (t.kind)
		{
		case rules::TargetKind::none:
			break;
		case rules::TargetKind::player:
			if (t.id != 0 && t.id != 1)
			{
				throw std::runtime_error("Resume snapshot field '" + field +
										 "' player id must be 0 or 1 (got " + std::to_string(t.id) +
										 ").");
			}
			break;
		case rules::TargetKind::permanent:
		case rules::TargetKind::stack_item:
			if (t.id <= 0)
			{
				throw std::runtime_error("Resume snapshot field '" + field +
										 "' id must be > 0 (got " + std::to_string(t.id) + ").");
			}
			break;
		case rules::TargetKind::graveyard_card:
			if (t.id < 0)
			{
				throw std::runtime_error("Resume snapshot field '" + field +
										 "' graveyard id must be >= 0 (got " +
										 std::to_string(t.id) + ").");
			}
			break;
		}
	};

	auto validate_target = [&state, &validate_target_shape](const rules::Target& t,
																	const std::string& field)
	{
		validate_target_shape(t, field);
		if (t.kind == rules::TargetKind::permanent && t.id >= state.next_instance_id)
		{
			throw std::runtime_error("Resume snapshot field '" + field + "' permanent id " +
									 std::to_string(t.id) + " is >= next_instance_id.");
		}
		if (t.kind == rules::TargetKind::stack_item && t.id >= state.next_stack_id)
		{
			throw std::runtime_error("Resume snapshot field '" + field + "' stack id " +
									 std::to_string(t.id) + " is >= next_stack_id.");
		}
	};

	std::set<int> used_instance_ids;
	for (std::size_t p = 0; p < state.players.size(); ++p)
	{
		const std::string prefix = "match_state.players[" + std::to_string(p) + "]";
		const rules::PlayerState& player = state.players[p];
		if (player.life < -10000 || player.life > 10000)
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".life' is out of valid range (got " +
									 std::to_string(player.life) + ").");
		}
		if (player.lands_played_this_turn < 0 || player.mulligans_taken < 0 ||
			player.bottom_cards_needed < 0)
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 "' has negative turn/mulligan counter.");
		}
		if (player.mana_pool.colorless < 0)
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".mana_pool.colorless' must be >= 0.");
		}
		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			if (player.mana_pool.colored[c] < 0)
			{
				throw std::runtime_error("Resume snapshot field '" + prefix +
										 ".mana_pool.colored[" + std::to_string(c) +
										 "]' must be >= 0.");
			}
		}
		validate_card_list(pack, player.library, prefix + ".library");
		validate_card_list(pack, player.hand, prefix + ".hand");
		validate_card_list(pack, player.graveyard, prefix + ".graveyard");
		validate_card_list(pack, player.exile, prefix + ".exile");
		validate_card_list(pack, player.adventure_exile, prefix + ".adventure_exile");
		if (!player.graveyard_ids.empty())
		{
			if (player.graveyard_ids.size() != player.graveyard.size())
			{
				throw std::runtime_error("Resume snapshot field '" + prefix +
										 ".graveyard_ids' length does not match graveyard length.");
			}
			for (std::size_t gi = 0; gi < player.graveyard_ids.size(); ++gi)
			{
				const int gid = player.graveyard_ids[gi];
				if (gid <= 0)
				{
					throw std::runtime_error("Resume snapshot field '" + prefix +
											 ".graveyard_ids[" + std::to_string(gi) +
											 "]' must be > 0.");
				}
				if (!used_instance_ids.insert(gid).second)
				{
					throw std::runtime_error("Resume snapshot field '" + prefix +
											 ".graveyard_ids[" + std::to_string(gi) +
											 "]' duplicates id " + std::to_string(gid) + ".");
				}
				max_instance_id_used = std::max(max_instance_id_used, gid);
			}
		}
		const rules::PlayerControlState& ctrl = state.player_controls[p];
		if (ctrl.undo_stack.size() > rules::max_undo_stack_entries)
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".undo_stack' exceeds max_undo_stack_entries.");
		}
		for (std::size_t ui = 0; ui < ctrl.undo_stack.size(); ++ui)
		{
			const rules::UndoAction& act = ctrl.undo_stack[ui];
			const std::string uprefix = prefix + ".undo_stack[" + std::to_string(ui) + "]";
			if (!is_valid_undo_action_kind(act.kind))
			{
				throw std::runtime_error("Resume snapshot field '" + uprefix +
										 ".kind' has invalid undo action kind.");
			}
			if (act.permanent_id <= 0 || act.permanent_id >= state.next_instance_id)
			{
				throw std::runtime_error(
					"Resume snapshot field '" + uprefix +
					".permanent_id' out of [1, next_instance_id) bounds (got " +
					std::to_string(act.permanent_id) + ").");
			}
			if (act.turn_number < 1)
			{
				throw std::runtime_error("Resume snapshot field '" + uprefix +
										 ".turn_number' must be >= 1 (got " +
										 std::to_string(act.turn_number) + ").");
			}
			if (!is_valid_phase(act.phase))
			{
				throw std::runtime_error("Resume snapshot field '" + uprefix +
										 ".phase' has invalid phase value.");
			}
			require_player_index(act.priority_player, uprefix + ".priority_player");
			if (act.prev_consecutive_passes < 0 || act.prev_consecutive_passes > 2)
			{
				throw std::runtime_error("Resume snapshot field '" + uprefix +
										 ".prev_consecutive_passes' must be in [0, 2] (got " +
										 std::to_string(act.prev_consecutive_passes) + ").");
			}
			if (act.colorless_added < 0 || act.prev_mana_pool.colorless < 0)
			{
				throw std::runtime_error("Resume snapshot field '" + uprefix +
										 "' has negative colorless mana value.");
			}
			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				if (act.prev_mana_pool.colored[c] < 0)
				{
					throw std::runtime_error("Resume snapshot field '" + uprefix +
											 ".prev_mana_pool.colored[" + std::to_string(c) +
											 "]' must be >= 0.");
				}
			}
			require_optional_card(pack, act.card_id, uprefix + ".card_id");
			for (std::size_t ci = 0; ci < act.colors_added.size(); ++ci)
			{
				if (!is_valid_mana_color(act.colors_added[ci]))
				{
					throw std::runtime_error("Resume snapshot field '" + uprefix +
											 ".colors_added[" + std::to_string(ci) +
											 "]' has invalid ManaColor value.");
				}
			}
			if (act.kind == rules::UndoActionKind::tap_land)
			{
				if (act.colors_added.size() != 1 || act.colorless_added != 0)
				{
					throw std::runtime_error(
						"Resume snapshot field '" + uprefix +
						"' tap_land must record exactly 1 added color and 0 colorless.");
				}
			}
			else if (act.kind == rules::UndoActionKind::mana_ability)
			{
				if (act.card_id.empty() || act.ability_index < 0)
				{
					throw std::runtime_error(
						"Resume snapshot field '" + uprefix +
						"' mana_ability requires non-empty card_id and ability_index >= 0.");
				}
				for (std::size_t ti = 0; ti < act.auto_tapped_perm_ids.size(); ++ti)
				{
					const int tid = act.auto_tapped_perm_ids[ti];
					if (tid <= 0 || tid >= state.next_instance_id)
					{
						throw std::runtime_error("Resume snapshot field '" + uprefix +
												 ".auto_tapped_perm_ids[" + std::to_string(ti) +
												 "]' out of [1, next_instance_id) bounds.");
					}
				}
			}
			else if (act.kind == rules::UndoActionKind::play_land)
			{
				if (act.card_id.empty() || act.ability_index != -1 || !act.colors_added.empty() ||
					act.colorless_added != 0)
				{
					throw std::runtime_error("Resume snapshot field '" + uprefix +
											 "' play_land has invalid fields.");
				}
			}
		}
		for (std::size_t ti = 0; ti < ctrl.manual_mana_taps.size(); ++ti)
		{
			if (ctrl.manual_mana_taps[ti].permanent_id < 0)
			{
				throw std::runtime_error("Resume snapshot field '" + prefix + ".manual_mana_taps[" +
										 std::to_string(ti) + "].permanent_id' must be >= 0.");
			}
		}
	}

	std::set<int> perm_ids;
	for (std::size_t i = 0; i < state.battlefield.size(); ++i)
	{
		const std::string prefix = "match_state.battlefield[" + std::to_string(i) + "]";
		const rules::Permanent& perm = state.battlefield[i];
		require_player_index(perm.controller, prefix + ".controller");
		require_card(pack, perm.card_id, prefix + ".card_id");
		if (perm.instance_id <= 0)
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".instance_id' must be > 0 (got " +
									 std::to_string(perm.instance_id) + ").");
		}
		if (perm.damage < 0 || perm.plus_one_counters < 0 || perm.saga_lore_counters < 0 ||
			perm.shield_counters < 0 || perm.minus_one_counters < 0 || perm.stun_counters < 0 ||
			perm.charge_counters < 0 || perm.loyalty_counters < 0)
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 "' has negative damage or counter value.");
		}
		for (std::size_t ri = 0; ri < perm.replacements.size(); ++ri)
		{
			if (perm.replacements[ri].amount < 0)
			{
				throw std::runtime_error("Resume snapshot field '" + prefix + ".replacements[" +
										 std::to_string(ri) + "].amount' must be >= 0.");
			}
		}
		if (!used_instance_ids.insert(perm.instance_id).second)
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".instance_id' duplicates instance_id " +
									 std::to_string(perm.instance_id) + ".");
		}
		if (perm.transformed)
		{
			const rules::CardDef* base_def = world::find_card(pack, perm.card_id);
			if (base_def == nullptr || !base_def->back_face.has_value() ||
				base_def->multi_face_kind == rules::MultiFaceKind::adventure)
			{
				throw std::runtime_error("Resume snapshot field '" + prefix +
										 ".transformed' is set on permanent '" + perm.card_id +
										 "' which has no transformable back face.");
			}
		}
		perm_ids.insert(perm.instance_id);
		max_instance_id_used = std::max(max_instance_id_used, perm.instance_id);
	}
	if (state.next_instance_id <= max_instance_id_used)
	{
		throw std::runtime_error("Resume snapshot field 'match_state.next_instance_id' (" +
								 std::to_string(state.next_instance_id) +
								 ") must be > max used id (" +
								 std::to_string(max_instance_id_used) + ").");
	}

	const rules::CardCatalog catalog(pack.cards);
	for (std::size_t i = 0; i < state.battlefield.size(); ++i)
	{
		const rules::Permanent& perm = state.battlefield[i];
		if (perm.attached_to == 0)
		{
			continue;
		}
		const std::string prefix = "match_state.battlefield[" + std::to_string(i) + "]";
		if (perm.attached_to == perm.instance_id || !perm_ids.contains(perm.attached_to))
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".attached_to' references invalid permanent id " +
									 std::to_string(perm.attached_to) + ".");
		}
		const rules::CardDef* att_def = catalog.find(perm.card_id);
		if (att_def == nullptr || (!is_equipment_card(*att_def) && !is_aura_card(*att_def)))
		{
			throw std::runtime_error(
				"Resume snapshot field '" + prefix +
				".attached_to' cannot be set on non-equipment/non-aura permanent '" + perm.card_id +
				"'.");
		}
		const rules::Permanent* host = rules::find_permanent(state, perm.attached_to);
		if (host == nullptr)
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".attached_to' references missing host permanent id " +
									 std::to_string(perm.attached_to) + ".");
		}
		if (is_equipment_card(*att_def) && host->controller != perm.controller)
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".attached_to' equipment must be attached to a creature "
									 "controlled by the same player.");
		}
		const rules::CardDef* host_def = catalog.find(host->card_id);
		if (host_def == nullptr || host_def->type != rules::CardType::creature)
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".attached_to' host permanent must be a creature.");
		}
	}

	for (int p = 0; p < 2; ++p)
	{
		const int creature_slots = rules::occupied_creature_slots(state, catalog, p);
		if (creature_slots > state.config.max_creature_slots)
		{
			throw std::runtime_error("Resume snapshot player " + std::to_string(p) + " occupies " +
									 std::to_string(creature_slots) + " creature slots (limit " +
									 std::to_string(state.config.max_creature_slots) + ").");
		}
		// Detached Equipment may legally overflow max_support_slots when a host
		// dies or gains protection after equipping freed a slot; enforce the cap
		// on non-equipment unattached supports (matching check_match_invariants).
		int non_equip_support_slots = 0;
		std::vector<std::string_view> seen_support_tokens;
		for (const rules::Permanent& perm : state.battlefield)
		{
			if (perm.controller != p || perm.attached_to != 0)
			{
				continue;
			}
			const rules::CardDef* def = catalog.find(perm.card_id);
			if (def == nullptr || !is_support_card(*def) || is_equipment_card(*def))
			{
				continue;
			}
			if (!perm.is_token)
			{
				++non_equip_support_slots;
				continue;
			}
			if (std::find(seen_support_tokens.begin(), seen_support_tokens.end(), perm.card_id) ==
				seen_support_tokens.end())
			{
				seen_support_tokens.push_back(perm.card_id);
				++non_equip_support_slots;
			}
		}
		if (non_equip_support_slots > state.config.max_support_slots)
		{
			throw std::runtime_error("Resume snapshot player " + std::to_string(p) + " occupies " +
									 std::to_string(non_equip_support_slots) +
									 " support slots (limit " +
									 std::to_string(state.config.max_support_slots) + ").");
		}
		const int ally_slots = rules::occupied_ally_slots(state, catalog, p);
		if (ally_slots > state.config.max_ally_slots)
		{
			throw std::runtime_error("Resume snapshot player " + std::to_string(p) + " occupies " +
									 std::to_string(ally_slots) + " ally slots (limit " +
									 std::to_string(state.config.max_ally_slots) + ").");
		}
	}

	std::set<int> attacker_ids;
	for (std::size_t i = 0; i < state.combat.attackers.size(); ++i)
	{
		const int id = state.combat.attackers[i];
		if (id <= 0 || id >= state.next_instance_id)
		{
			throw std::runtime_error("Resume snapshot field 'match_state.combat.attackers[" +
									 std::to_string(i) + "]' has out-of-bounds permanent id " +
									 std::to_string(id) + ".");
		}
		const rules::Permanent* atk = rules::find_permanent(state, id);
		if (atk != nullptr && atk->controller != state.active_player)
		{
			throw std::runtime_error("Resume snapshot field 'match_state.combat.attackers[" +
									 std::to_string(i) +
									 "]' references permanent not controlled by active player.");
		}
		if (!attacker_ids.insert(id).second)
		{
			throw std::runtime_error("Resume snapshot field 'match_state.combat.attackers[" +
									 std::to_string(i) + "]' duplicates permanent id " +
									 std::to_string(id) + ".");
		}
	}
	if (!state.combat.attacker_ally_targets.empty() && state.phase != rules::Phase::combat_attackers &&
		state.phase != rules::Phase::combat_blockers &&
		state.phase != rules::Phase::combat_first_strike_damage &&
		state.phase != rules::Phase::combat_damage)
	{
		throw std::runtime_error(
			"Resume snapshot field 'match_state.combat.attacker_ally_targets' is only valid during a "
			"combat phase.");
	}
	std::set<int> ally_target_attackers;
	for (std::size_t i = 0; i < state.combat.attacker_ally_targets.size(); ++i)
	{
		const rules::AttackerTarget& target = state.combat.attacker_ally_targets[i];
		const std::string prefix = "match_state.combat.attacker_ally_targets[" +
								   std::to_string(i) + "]";
		if (!attacker_ids.contains(target.attacker_id))
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".attacker_id' references non-attacker permanent id " +
									 std::to_string(target.attacker_id) + ".");
		}
		if (!ally_target_attackers.insert(target.attacker_id).second)
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".attacker_id' duplicates permanent id " +
									 std::to_string(target.attacker_id) + ".");
		}
		if (target.ally_perm_id <= 0 || target.ally_perm_id >= state.next_instance_id)
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".ally_perm_id' has out-of-bounds permanent id " +
									 std::to_string(target.ally_perm_id) + ".");
		}
		const rules::Permanent* ally = rules::find_permanent(state, target.ally_perm_id);
		if (ally != nullptr && ally->controller != 1 - state.active_player)
		{
			throw std::runtime_error(
				"Resume snapshot field '" + prefix +
				".ally_perm_id' references permanent not controlled by defending player.");
		}
		if (ally != nullptr)
		{
			const rules::CardDef* ally_def = world::find_card(pack, ally->card_id);
			const rules::CardType ally_type =
				(ally_def != nullptr && ally->transformed && ally_def->back_face.has_value())
					? ally_def->back_face->type
					: (ally_def != nullptr ? ally_def->type : rules::CardType::creature);
			if (ally_def == nullptr || ally_type != rules::CardType::ally)
			{
				throw std::runtime_error("Resume snapshot field '" + prefix +
										 ".ally_perm_id' references permanent that is not an Ally.");
			}
		}
	}
	std::set<int> blocked_ids;
	for (std::size_t i = 0; i < state.combat.blocked_attackers.size(); ++i)
	{
		const int id = state.combat.blocked_attackers[i];
		if (!attacker_ids.contains(id))
		{
			throw std::runtime_error(
				"Resume snapshot field 'match_state.combat.blocked_attackers[" + std::to_string(i) +
				"]' references non-attacker permanent id " + std::to_string(id) + ".");
		}
		if (!blocked_ids.insert(id).second)
		{
			throw std::runtime_error(
				"Resume snapshot field 'match_state.combat.blocked_attackers[" + std::to_string(i) +
				"]' duplicates permanent id " + std::to_string(id) + ".");
		}
	}
	std::set<int> unordered_ids;
	for (std::size_t i = 0; i < state.combat.unordered_attackers.size(); ++i)
	{
		const int id = state.combat.unordered_attackers[i];
		if (!blocked_ids.contains(id))
		{
			throw std::runtime_error(
				"Resume snapshot field 'match_state.combat.unordered_attackers[" +
				std::to_string(i) + "]' references non-blocked attacker permanent id " +
				std::to_string(id) + ".");
		}
		if (!unordered_ids.insert(id).second)
		{
			throw std::runtime_error(
				"Resume snapshot field 'match_state.combat.unordered_attackers[" +
				std::to_string(i) + "]' duplicates permanent id " + std::to_string(id) + ".");
		}
	}
	for (std::size_t i = 0; i < state.combat.dealt_first_strike.size(); ++i)
	{
		const int id = state.combat.dealt_first_strike[i];
		if (id <= 0 || id >= state.next_instance_id)
		{
			throw std::runtime_error(
				"Resume snapshot field 'match_state.combat.dealt_first_strike[" +
				std::to_string(i) + "]' has out-of-bounds permanent id " + std::to_string(id) +
				".");
		}
	}
	if (state.combat.blocker_order_declared != state.combat.unordered_attackers.empty())
	{
		throw std::runtime_error(
			"Resume snapshot field 'match_state.combat.blocker_order_declared' disagrees with "
			"unordered_attackers.empty().");
	}
	std::set<int> blocker_ids;
	std::map<int, int> blocker_counts;
	for (std::size_t i = 0; i < state.combat.blocks.size(); ++i)
	{
		const rules::BlockAssignment& block = state.combat.blocks[i];
		const std::string prefix = "match_state.combat.blocks[" + std::to_string(i) + "]";
		if (block.blocker_id <= 0 || block.blocker_id >= state.next_instance_id)
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".blocker_id' has out-of-bounds permanent id " +
									 std::to_string(block.blocker_id) + ".");
		}
		const rules::Permanent* blk = rules::find_permanent(state, block.blocker_id);
		if (blk != nullptr && blk->controller != 1 - state.active_player)
		{
			throw std::runtime_error(
				"Resume snapshot field '" + prefix +
				".blocker_id' references permanent not controlled by defending player.");
		}
		if (!blocker_ids.insert(block.blocker_id).second)
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".blocker_id' duplicates blocker id " +
									 std::to_string(block.blocker_id) + ".");
		}
		if (!blocked_ids.contains(block.attacker_id))
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".attacker_id' references attacker permanent id " +
									 std::to_string(block.attacker_id) +
									 " missing from blocked_attackers.");
		}
		if (block.blocker_id == block.attacker_id)
		{
			throw std::runtime_error(
				"Resume snapshot field '" + prefix + "' references the same permanent " +
				std::to_string(block.blocker_id) + " as blocker and attacker.");
		}
		++blocker_counts[block.attacker_id];
	}
	for (const int id : state.combat.unordered_attackers)
	{
		const auto it = blocker_counts.find(id);
		if (it == blocker_counts.end() || it->second < 2)
		{
			throw std::runtime_error(
				"Resume snapshot field 'match_state.combat.unordered_attackers' references "
				"attacker permanent id " +
				std::to_string(id) + " with fewer than 2 blockers in combat.blocks.");
		}
	}

	auto has_emblem_id = [&state](int controller, std::string_view emblem_id) noexcept
	{
		if (emblem_id.empty() || controller < 0 || controller > 1)
		{
			return false;
		}
		const auto& emblems =
			state.config.overrides.sides[static_cast<std::size_t>(controller)].emblems;
		for (const rules::EmblemDef& emblem : emblems)
		{
			if (emblem.id == emblem_id || (emblem.id.empty() && emblem_id == "emblem"))
			{
				return true;
			}
		}
		return false;
	};

	std::set<int> stack_ids;
	for (std::size_t i = 0; i < state.stack.size(); ++i)
	{
		const std::string prefix = "match_state.stack[" + std::to_string(i) + "]";
		const rules::StackItem& item = state.stack[i];
		require_player_index(item.controller, prefix + ".controller");
		if (item.stack_id <= 0)
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".stack_id' must be > 0 (got " +
									 std::to_string(item.stack_id) + ").");
		}
		if (item.source_permanent_id < 0 || item.source_permanent_id >= state.next_instance_id)
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".source_permanent_id' out of [0, next_instance_id) bounds.");
		}
		if (item.saga_chapter < 0)
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".saga_chapter' must be >= 0.");
		}
		if (!stack_ids.insert(item.stack_id).second)
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".stack_id' duplicates stack_id " +
									 std::to_string(item.stack_id) + ".");
		}
		max_stack_id_used = std::max(max_stack_id_used, item.stack_id);
		validate_target(item.target, prefix + ".target");
		validate_target(item.secondary_target, prefix + ".secondary_target");
		if (item.is_emblem_source &&
			(item.kind != rules::StackItemKind::triggered_ability ||
			 item.source_permanent_id != 0 || !has_emblem_id(item.controller, item.card_id)))
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".is_emblem_source' requires triggered_ability with "
									 "source_permanent_id == 0 and a matching emblem id '" +
									 item.card_id + "'.");
		}
		const bool is_emblem_stack_trigger = item.kind == rules::StackItemKind::triggered_ability &&
											 item.source_permanent_id == 0 &&
											 has_emblem_id(item.controller, item.card_id);
		if (!is_emblem_stack_trigger)
		{
			require_card(pack, item.card_id, prefix + ".card_id");
		}
		require_optional_card(pack, item.target_card_id, prefix + ".target_card_id");
		require_optional_card(pack, item.trigger_effect.token_card_id,
							  prefix + ".trigger_effect.token_card_id");
		for (std::size_t j = 0; j < item.extra_effects.size(); ++j)
		{
			require_optional_card(pack, item.extra_effects[j].token_card_id,
								  prefix + ".extra_effects[" + std::to_string(j) +
									  "].token_card_id");
		}
	}
	if (state.next_stack_id <= max_stack_id_used)
	{
		throw std::runtime_error("Resume snapshot field 'match_state.next_stack_id' (" +
								 std::to_string(state.next_stack_id) +
								 ") must be > max used stack_id (" +
								 std::to_string(max_stack_id_used) + ").");
	}

	for (std::size_t i = 0; i < state.pending_triggers.size(); ++i)
	{
		const std::string prefix = "match_state.pending_triggers[" + std::to_string(i) + "]";
		const rules::PendingTrigger& trig = state.pending_triggers[i];
		require_player_index(trig.controller, prefix + ".controller");
		if (trig.source_permanent_id < 0 || trig.source_permanent_id >= state.next_instance_id)
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".source_permanent_id' out of [0, next_instance_id) bounds.");
		}
		if (trig.saga_chapter < 0)
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".saga_chapter' must be >= 0.");
		}
		if (trig.is_emblem_source &&
			(trig.source_permanent_id != 0 || !has_emblem_id(trig.controller, trig.source_card_id)))
		{
			throw std::runtime_error(
				"Resume snapshot field '" + prefix +
				".is_emblem_source' requires source_permanent_id == 0 and a matching emblem id '" +
				trig.source_card_id + "'.");
		}
		const bool is_emblem_pending_trigger =
			trig.source_permanent_id == 0 && has_emblem_id(trig.controller, trig.source_card_id);
		if (!is_emblem_pending_trigger)
		{
			require_card(pack, trig.source_card_id, prefix + ".source_card_id");
		}
		require_optional_card(pack, trig.effect.token_card_id, prefix + ".effect.token_card_id");
		for (std::size_t j = 0; j < trig.extra_effects.size(); ++j)
		{
			require_optional_card(pack, trig.extra_effects[j].token_card_id,
								  prefix + ".extra_effects[" + std::to_string(j) +
									  "].token_card_id");
		}
	}

	auto validate_pending_choice_source = [&](const std::string& source_card_id,
											  int after_source_permanent_id, bool is_spell,
											  const std::string& field_prefix)
	{
		if (source_card_id.empty())
		{
			return;
		}
		const bool is_emblem_source =
			after_source_permanent_id == 0 && !is_spell &&
			(has_emblem_id(0, source_card_id) || has_emblem_id(1, source_card_id));
		if (!is_emblem_source)
		{
			require_optional_card(pack, source_card_id, field_prefix + ".source_card_id");
		}
	};

	auto validate_deferred_spell =
		[&](bool defer_spell_move, const std::string& deferred_spell_card_id,
			int deferred_spell_controller, const std::string& field_prefix)
	{
		require_player_index(deferred_spell_controller,
							 field_prefix + ".deferred_spell_controller");
		if (defer_spell_move)
		{
			require_card(pack, deferred_spell_card_id, field_prefix + ".deferred_spell_card_id");
		}
		else
		{
			require_optional_card(pack, deferred_spell_card_id,
								  field_prefix + ".deferred_spell_card_id");
		}
	};

	if (const rules::PendingScry* scry_ptr = state.pending_scry())
	{
		const rules::PendingScry& scry = *scry_ptr;
		require_player_index(scry.player, "match_state.pending_scry.player");
		if (scry.cards.empty())
		{
			throw std::runtime_error(
				"Resume snapshot field 'match_state.pending_scry.cards' must not be empty.");
		}
		if (scry.after_source_permanent_id < 0 ||
			scry.after_source_permanent_id >= state.next_instance_id)
		{
			throw std::runtime_error(
				"Resume snapshot field 'match_state.pending_scry.after_source_permanent_id' must "
				"be >= 0.");
		}
		validate_pending_choice_source(scry.source_card_id, scry.after_source_permanent_id,
									   scry.is_spell, "match_state.pending_scry");
		validate_deferred_spell(scry.defer_spell_move, scry.deferred_spell_card_id,
								scry.deferred_spell_controller, "match_state.pending_scry");
		validate_target(scry.after_target, "match_state.pending_scry.after_target");
		validate_target(scry.after_secondary_target,
						"match_state.pending_scry.after_secondary_target");
		validate_card_list(pack, scry.cards, "match_state.pending_scry.cards");
		require_optional_card(pack, scry.after_target_card_id,
							  "match_state.pending_scry.after_target_card_id");
		for (std::size_t j = 0; j < scry.after_effects.size(); ++j)
		{
			require_optional_card(pack, scry.after_effects[j].token_card_id,
								  "match_state.pending_scry.after_effects[" + std::to_string(j) +
									  "].token_card_id");
		}
	}
	else if (const rules::PendingDiscard* discard_ptr = state.pending_discard())
	{
		const rules::PendingDiscard& discard = *discard_ptr;
		require_player_index(discard.player, "match_state.pending_discard.player");
		if (discard.remaining <= 0)
		{
			throw std::runtime_error(
				"Resume snapshot field 'match_state.pending_discard.remaining' must be > 0 (got " +
				std::to_string(discard.remaining) + ").");
		}
		if (!rules::match_over(state) &&
			state.players[static_cast<std::size_t>(discard.player)].hand.empty())
		{
			throw std::runtime_error("Resume snapshot field 'match_state.pending_discard' requires "
									 "a non-empty hand for player " +
									 std::to_string(discard.player) + ".");
		}
		if (discard.after_source_permanent_id < 0 ||
			discard.after_source_permanent_id >= state.next_instance_id)
		{
			throw std::runtime_error(
				"Resume snapshot field 'match_state.pending_discard.after_source_permanent_id' "
				"must be >= 0.");
		}
		validate_pending_choice_source(discard.source_card_id, discard.after_source_permanent_id,
									   discard.is_spell, "match_state.pending_discard");
		validate_deferred_spell(discard.defer_spell_move, discard.deferred_spell_card_id,
								discard.deferred_spell_controller, "match_state.pending_discard");
		validate_target(discard.after_target, "match_state.pending_discard.after_target");
		validate_target(discard.after_secondary_target,
						"match_state.pending_discard.after_secondary_target");
		require_optional_card(pack, discard.after_target_card_id,
							  "match_state.pending_discard.after_target_card_id");
		for (std::size_t j = 0; j < discard.after_effects.size(); ++j)
		{
			require_optional_card(pack, discard.after_effects[j].token_card_id,
								  "match_state.pending_discard.after_effects[" + std::to_string(j) +
									  "].token_card_id");
		}
	}
	else if (const rules::PendingSacrifice* sacrifice_ptr = state.pending_sacrifice())
	{
		const rules::PendingSacrifice& sacrifice = *sacrifice_ptr;
		require_player_index(sacrifice.player, "match_state.pending_sacrifice.player");
		if (sacrifice.remaining <= 0)
		{
			throw std::runtime_error("Resume snapshot field "
									 "'match_state.pending_sacrifice.remaining' must be > 0 (got " +
									 std::to_string(sacrifice.remaining) + ").");
		}
		if (!rules::match_over(state) && !rules::needs_forced_sacrifice(state, catalog))
		{
			throw std::runtime_error(
				"Resume snapshot field 'match_state.pending_sacrifice' is unsatisfiable: player " +
				std::to_string(sacrifice.player) + " controls no creature to sacrifice.");
		}
		if (sacrifice.after_source_permanent_id < 0 ||
			sacrifice.after_source_permanent_id >= state.next_instance_id)
		{
			throw std::runtime_error(
				"Resume snapshot field 'match_state.pending_sacrifice.after_source_permanent_id' "
				"must be >= 0.");
		}
		validate_pending_choice_source(sacrifice.source_card_id,
									   sacrifice.after_source_permanent_id, sacrifice.is_spell,
									   "match_state.pending_sacrifice");
		validate_deferred_spell(sacrifice.defer_spell_move, sacrifice.deferred_spell_card_id,
								sacrifice.deferred_spell_controller,
								"match_state.pending_sacrifice");
		validate_target(sacrifice.after_target, "match_state.pending_sacrifice.after_target");
		validate_target(sacrifice.after_secondary_target,
						"match_state.pending_sacrifice.after_secondary_target");
		require_optional_card(pack, sacrifice.after_target_card_id,
							  "match_state.pending_sacrifice.after_target_card_id");
		for (std::size_t j = 0; j < sacrifice.after_effects.size(); ++j)
		{
			require_optional_card(pack, sacrifice.after_effects[j].token_card_id,
								  "match_state.pending_sacrifice.after_effects[" +
									  std::to_string(j) + "].token_card_id");
		}
	}
	else if (const rules::PendingLandFetch* fetch_ptr = state.pending_land_fetch())
	{
		const rules::PendingLandFetch& fetch = *fetch_ptr;
		require_player_index(fetch.player, "match_state.pending_land_fetch.player");
		if (fetch.after_source_permanent_id < 0 ||
			fetch.after_source_permanent_id >= state.next_instance_id)
		{
			throw std::runtime_error(
				"Resume snapshot field 'match_state.pending_land_fetch.after_source_permanent_id' "
				"must be >= 0.");
		}
		validate_pending_choice_source(fetch.source_card_id, fetch.after_source_permanent_id,
									   fetch.is_spell, "match_state.pending_land_fetch");
		validate_deferred_spell(fetch.defer_spell_move, fetch.deferred_spell_card_id,
								fetch.deferred_spell_controller, "match_state.pending_land_fetch");
		validate_target(fetch.after_target, "match_state.pending_land_fetch.after_target");
		validate_target(fetch.after_secondary_target,
						"match_state.pending_land_fetch.after_secondary_target");
		require_optional_card(pack, fetch.after_target_card_id,
							  "match_state.pending_land_fetch.after_target_card_id");
		for (std::size_t j = 0; j < fetch.after_effects.size(); ++j)
		{
			require_optional_card(pack, fetch.after_effects[j].token_card_id,
								  "match_state.pending_land_fetch.after_effects[" +
									  std::to_string(j) + "].token_card_id");
		}
		if (fetch.available_colors.empty())
		{
			throw std::runtime_error(
				"Resume snapshot field 'match_state.pending_land_fetch.available_colors' must not "
				"be empty.");
		}
		const auto& lib = state.players[static_cast<std::size_t>(fetch.player)].library;
		for (const rules::ManaColor color : fetch.available_colors)
		{
			bool has_match = false;
			for (const std::string& cid : lib)
			{
				const rules::CardDef* def = world::find_card(pack, cid);
				if (def != nullptr && def->type == rules::CardType::land && !def->enters_tapped &&
					!rules::card_has_subtype(*def, "Nonbasic") &&
					rules::card_mana_colors(*def).size() == 1 &&
					rules::card_produces_color(*def, color))
				{
					has_match = true;
					break;
				}
			}
			if (!has_match)
			{
				throw std::runtime_error(
					"Resume snapshot field 'match_state.pending_land_fetch.available_colors' lists "
					"color '" +
					std::string(1, rules::to_char(color)) +
					"' with no matching basic land in player library.");
			}
		}
	}
	else if (const rules::PendingTriggerTarget* trig_ptr = state.pending_trigger_target())
	{
		require_player_index(trig_ptr->player, "match_state.pending_trigger_target.player");
		if (trig_ptr->trigger_index >= state.pending_triggers.size())
		{
			throw std::runtime_error(
				"Resume snapshot field 'match_state.pending_trigger_target.trigger_index' out of "
				"bounds.");
		}
		if (state.pending_triggers[trig_ptr->trigger_index].controller != trig_ptr->player)
		{
			throw std::runtime_error(
				"Resume snapshot field 'match_state.pending_trigger_target.player' does not match "
				"trigger controller.");
		}
	}

	for (std::size_t ci = 0; ci < state.command_log.size(); ++ci)
	{
		const rules::MatchCommand& cmd = state.command_log[ci];
		const std::string cprefix = "match_state.command_log[" + std::to_string(ci) + "]";
		validate_match_command(cmd, cprefix);
		if (cmd.command_seq >= state.next_command_seq)
		{
			throw std::runtime_error("Resume snapshot field '" + cprefix +
									 ".command_seq' must be < match_state.next_command_seq.");
		}
		for (const int aid : cmd.attacker_ids)
		{
			if (aid <= 0 || aid >= state.next_instance_id)
			{
				throw std::runtime_error("Resume snapshot field '" + cprefix +
										 ".attacker_ids' has out-of-bounds permanent id.");
			}
		}
		for (const int bid : cmd.ordered_blocker_ids)
		{
			if (bid <= 0 || bid >= state.next_instance_id)
			{
				throw std::runtime_error("Resume snapshot field '" + cprefix +
										 ".ordered_blocker_ids' has out-of-bounds permanent id.");
			}
		}
		if (cmd.permanent_id < 0 || cmd.permanent_id >= state.next_instance_id ||
			cmd.secondary_permanent_id < 0 || cmd.secondary_permanent_id >= state.next_instance_id)
		{
			throw std::runtime_error("Resume snapshot field '" + cprefix +
									 "' has out-of-bounds permanent id.");
		}
		for (const rules::AttackerTarget& at : cmd.attacker_ally_targets)
		{
			if (at.attacker_id <= 0 || at.attacker_id >= state.next_instance_id ||
				at.ally_perm_id < 0 || at.ally_perm_id >= state.next_instance_id)
			{
				throw std::runtime_error("Resume snapshot field '" + cprefix +
										 ".attacker_ally_targets' has out-of-bounds permanent id.");
			}
		}
		for (const rules::BlockAssignment& blk : cmd.blocks)
		{
			if (blk.attacker_id <= 0 || blk.attacker_id >= state.next_instance_id ||
				blk.blocker_id <= 0 || blk.blocker_id >= state.next_instance_id)
			{
				throw std::runtime_error("Resume snapshot field '" + cprefix +
										 ".blocks' has out-of-bounds permanent id.");
			}
		}
		validate_target(cmd.target, cprefix + ".target");
		validate_target(cmd.cast_options.target, cprefix + ".cast_options.target");
		validate_target(cmd.cast_options.secondary_target,
						cprefix + ".cast_options.secondary_target");
	}
}

void write_match_rules_config(labrador::JsonWriter& writer, std::string_view key_name,
							  const rules::MatchRulesConfig& config)
{
	writer.key(key_name);
	writer.begin_object();
	write_fields<MatchRulesConfigSchema>(writer, config, current_resume_schema_version);
	writer.end_object();
}

rules::MatchRulesConfig read_match_rules_config(const labrador::JsonValue& node,
												const char* key_name, int version)
{
	const labrador::JsonValue obj = node.object(key_name);
	reject_unknown_keys_for_version<2, current_resume_schema_version, MatchRulesConfigSchema>(
		obj, version);
	rules::MatchRulesConfig cfg;
	read_fields<MatchRulesConfigSchema>(obj, cfg, version);
	return cfg;
}

void validate_match_rules_config(const rules::MatchRulesConfig& config, const world::PackData& pack,
								 std::string_view prefix)
{
	const std::string pfx(prefix);
	if (config.max_creature_slots < 1)
	{
		throw std::runtime_error("Field '" + pfx + ".max_creature_slots' must be >= 1 (got " +
								 std::to_string(config.max_creature_slots) + ").");
	}
	if (config.max_support_slots < 1)
	{
		throw std::runtime_error("Field '" + pfx + ".max_support_slots' must be >= 1 (got " +
								 std::to_string(config.max_support_slots) + ").");
	}
	if (config.max_ally_slots < 1)
	{
		throw std::runtime_error("Field '" + pfx + ".max_ally_slots' must be >= 1 (got " +
								 std::to_string(config.max_ally_slots) + ").");
	}
	if (config.survive_turn_limit < 0)
	{
		throw std::runtime_error("Field '" + pfx + ".survive_turn_limit' must be >= 0 (got " +
								 std::to_string(config.survive_turn_limit) + ").");
	}
	if (!is_valid_duel_modifier(config.modifier))
	{
		throw std::runtime_error("Field '" + pfx + ".modifier' has invalid modifier value.");
	}
	if (!is_valid_modifier_flags(config.modifiers))
	{
		throw std::runtime_error("Field '" + pfx + ".modifiers' contains unsupported flag bits.");
	}
	std::string conflict_reason;
	if (world::modifiers_conflict(config.effective_modifiers(), &conflict_reason))
	{
		throw std::runtime_error("Field '" + pfx + ".modifiers' conflicts: " + conflict_reason);
	}
	validate_rule_overrides(config.overrides, pack, pfx + ".overrides");
}

void write_match_command(labrador::JsonWriter& writer, const rules::MatchCommand& cmd)
{
	writer.begin_object();
	write_fields<MatchCommandSchema>(writer, cmd, current_resume_schema_version);
	writer.end_object();
}

rules::MatchCommand read_match_command(const labrador::JsonValue& node, int version)
{
	reject_unknown_keys_for_version<3, current_resume_schema_version, MatchCommandSchema>(node,
																						  version);
	rules::MatchCommand cmd;
	read_fields<MatchCommandSchema>(node, cmd, version);
	return cmd;
}

void validate_match_command(const rules::MatchCommand& cmd, std::string_view prefix)
{
	const std::string pfx(prefix);
	auto validate_cmd_target = [](const rules::Target& t, const std::string& field)
	{
		switch (t.kind)
		{
		case rules::TargetKind::none:
			break;
		case rules::TargetKind::player:
			if (t.id != 0 && t.id != 1)
			{
				throw std::runtime_error("Field '" + field + "' player id must be 0 or 1 (got " +
										 std::to_string(t.id) + ").");
			}
			break;
		case rules::TargetKind::permanent:
		case rules::TargetKind::stack_item:
			if (t.id <= 0)
			{
				throw std::runtime_error("Field '" + field + "' id must be > 0 (got " +
										 std::to_string(t.id) + ").");
			}
			break;
		case rules::TargetKind::graveyard_card:
			if (t.id < 0)
			{
				throw std::runtime_error("Field '" + field + "' graveyard id must be >= 0 (got " +
										 std::to_string(t.id) + ").");
			}
			break;
		}
	};
	require_player_index(cmd.player, pfx + ".player");
	validate_cmd_target(cmd.target, pfx + ".target");
	validate_cmd_target(cmd.cast_options.target, pfx + ".cast_options.target");
	validate_cmd_target(cmd.cast_options.secondary_target, pfx + ".cast_options.secondary_target");
	if (cmd.turn_number < 1)
	{
		throw std::runtime_error("Field '" + pfx + ".turn_number' must be >= 1 (got " +
								 std::to_string(cmd.turn_number) + ").");
	}
	if (!is_valid_phase(cmd.phase))
	{
		throw std::runtime_error("Field '" + pfx + ".phase' has invalid phase value.");
	}
	if (!is_valid_phase(cmd.target_phase))
	{
		throw std::runtime_error("Field '" + pfx + ".target_phase' has invalid phase value.");
	}
}
} // namespace manaclub::game::codec
