#pragma once

#include "rules/card.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace manaclub::rules
{
	inline constexpr std::size_t max_match_events = 256;

	enum class Phase : std::uint8_t
	{
		mulligan,
		untap,
		upkeep,
		draw,
		main_1,
		combat_attackers,
		combat_blockers,
		combat_first_strike_damage,
		combat_damage,
		main_2,
		end,
		cleanup,
	};

	enum class TargetKind : std::uint8_t
	{
		none,
		player,
		permanent,
		stack_item,
		graveyard_card,
	};

	enum class StackItemKind : std::uint8_t
	{
		spell,
		triggered_ability,
		activated_ability,
	};

	enum class MatchEventKind : std::uint8_t
	{
		turn_started,
		phase_changed,
		life_changed,
		damage_dealt,
		card_drawn,
		zone_changed,
		stack_pushed,
		stack_resolved,
		trigger_queued,
		combat_step_resolved,
		counter_changed,
		attachment_changed,
		replacement_applied,
		match_ended,
	};

	enum class LifeChangeCause : std::uint8_t
	{
		combat,
		spell_ability,
		lifelink,
		drain,
	};

	enum class ZoneChangeReason : std::uint8_t
	{
		play_land,
		cast,
		flashback,
		cycle,
		discard,
		mill,
		bounce,
		destroy,
		sacrifice,
		exile,
		sba,
		reanimate,
		return_from_gy,
		token_spawn,
	};

	enum class MatchZone : std::uint8_t
	{
		none,
		library,
		hand,
		battlefield,
		graveyard,
		exile,
		stack,
	};

	struct MatchEvent
	{
		std::uint64_t seq = 0;
		MatchEventKind kind = MatchEventKind::turn_started;
		int turn_number = 0;
		Phase phase = Phase::main_1;
		int player = -1;
		int delta = 0;
		int new_life = 0;
		int amount = 0;
		int perm_id = 0;
		int source_permanent_id = 0;
		int target_id = -1;
		int stack_id = 0;
		int countered_by_stack_id = 0;
		int saga_chapter = 0;
		int attachment_id = 0;
		int host_id = 0;
		int winner = -1;
		TargetKind target_kind = TargetKind::none;
		StackItemKind stack_kind = StackItemKind::spell;
		TriggerEvent trigger_event = TriggerEvent::when_enters;
		ReplacementKind replacement_kind = ReplacementKind::none;
		LifeChangeCause life_cause = LifeChangeCause::spell_ability;
		ZoneChangeReason zone_reason = ZoneChangeReason::cast;
		MatchZone from_zone = MatchZone::none;
		MatchZone to_zone = MatchZone::none;
		bool is_combat = false;
		bool is_lethal = false;
		bool prevented_by_shield = false;
		bool prevented_by_protection = false;
		bool from_flashback = false;
		bool fizzled = false;
		bool first_strike = false;
		bool attached = false;
		bool is_draw = false;
		std::string card_id{};
		std::string source_card_id{};
	};
}
