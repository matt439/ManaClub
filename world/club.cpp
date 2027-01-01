#include "world/club.h"

#include <stdexcept>
#include <string>

namespace manaclub::world
{
	namespace
	{
		std::string_view find_dialogue_line(
			const std::vector<DialogueVariant>& variants,
			DialogueTrigger trigger) noexcept
		{
			for (const DialogueVariant& variant : variants)
			{
				if (variant.trigger == trigger && !variant.line.empty())
				{
					return variant.line;
				}
			}
			return {};
		}

		std::string_view resolve_variant_line(
			const std::vector<DialogueVariant>& variants,
			const DialogueContext& ctx,
			std::string_view rematch_fallback,
			std::string_view base_fallback) noexcept
		{
			if (ctx.rematch_mode)
			{
				if (const std::string_view line = find_dialogue_line(variants, DialogueTrigger::rematch);
					!line.empty())
				{
					return line;
				}
				if (!rematch_fallback.empty())
				{
					return rematch_fallback;
				}
			}
			if (ctx.has_active_quest)
			{
				if (const std::string_view line = find_dialogue_line(variants, DialogueTrigger::active_quest);
					!line.empty())
				{
					return line;
				}
			}
			if (ctx.champion_defeated)
			{
				if (const std::string_view line = find_dialogue_line(variants, DialogueTrigger::after_champion);
					!line.empty())
				{
					return line;
				}
			}
			if (ctx.club_badge_earned)
			{
				if (const std::string_view line = find_dialogue_line(variants, DialogueTrigger::after_badge);
					!line.empty())
				{
					return line;
				}
			}
			if (ctx.lost_last_match)
			{
				if (const std::string_view line = find_dialogue_line(variants, DialogueTrigger::after_loss);
					!line.empty())
				{
					return line;
				}
			}
			if (ctx.defeated_once)
			{
				if (const std::string_view line = find_dialogue_line(variants, DialogueTrigger::after_win);
					!line.empty())
				{
					return line;
				}
			}
			else
			{
				if (const std::string_view line = find_dialogue_line(variants, DialogueTrigger::first_meet);
					!line.empty())
				{
					return line;
				}
			}
			return base_fallback;
		}
	}

	std::string_view to_string(NpcRole role) noexcept
	{
		switch (role)
		{
		case NpcRole::member: return "member";
		case NpcRole::leader: return "leader";
		case NpcRole::champion: return "champion";
		case NpcRole::rival: return "rival";
		}
		return "unknown";
	}

	NpcRole parse_npc_role(std::string_view text)
	{
		if (text == "member") return NpcRole::member;
		if (text == "leader") return NpcRole::leader;
		if (text == "champion") return NpcRole::champion;
		if (text == "rival") return NpcRole::rival;
		throw std::invalid_argument(
			"Unknown NPC role '" + std::string(text) + "'.");
	}

	std::string_view to_string(FacingDirection dir) noexcept
	{
		switch (dir)
		{
		case FacingDirection::down: return "down";
		case FacingDirection::up: return "up";
		case FacingDirection::left: return "left";
		case FacingDirection::right: return "right";
		}
		return "down";
	}

	FacingDirection parse_facing_direction(std::string_view text)
	{
		if (text == "down") return FacingDirection::down;
		if (text == "up") return FacingDirection::up;
		if (text == "left") return FacingDirection::left;
		if (text == "right") return FacingDirection::right;
		throw std::invalid_argument(
			"Unknown facing direction '" + std::string(text) + "'.");
	}

	std::string_view to_string(DialogueTrigger trigger) noexcept
	{
		switch (trigger)
		{
		case DialogueTrigger::first_meet: return "first_meet";
		case DialogueTrigger::after_loss: return "after_loss";
		case DialogueTrigger::after_win: return "after_win";
		case DialogueTrigger::after_badge: return "after_badge";
		case DialogueTrigger::after_champion: return "after_champion";
		case DialogueTrigger::active_quest: return "active_quest";
		case DialogueTrigger::rematch: return "rematch";
		}
		return "first_meet";
	}

	DialogueTrigger parse_dialogue_trigger(std::string_view text)
	{
		if (text == "first_meet") return DialogueTrigger::first_meet;
		if (text == "after_loss") return DialogueTrigger::after_loss;
		if (text == "after_win") return DialogueTrigger::after_win;
		if (text == "after_badge") return DialogueTrigger::after_badge;
		if (text == "after_champion") return DialogueTrigger::after_champion;
		if (text == "active_quest") return DialogueTrigger::active_quest;
		if (text == "rematch") return DialogueTrigger::rematch;
		throw std::invalid_argument(
			"Unknown dialogue trigger '" + std::string(text) + "'.");
	}

	std::string_view resolve_npc_greeting(
		const NpcDef& npc,
		const DialogueContext& ctx) noexcept
	{
		return resolve_variant_line(
			npc.dialogue_variants,
			ctx,
			npc.rematch_greeting,
			npc.greeting);
	}

	std::string_view resolve_rival_stage_greeting(
		const RivalStageDef& stage,
		const DialogueContext& ctx) noexcept
	{
		return resolve_variant_line(
			stage.dialogue_variants,
			ctx,
			{},
			stage.greeting);
	}

	namespace
	{
		rules::AiDifficulty step_down_ai_tier(rules::AiDifficulty tier) noexcept
		{
			switch (tier)
			{
			case rules::AiDifficulty::master: return rules::AiDifficulty::veteran;
			case rules::AiDifficulty::veteran: return rules::AiDifficulty::rookie;
			case rules::AiDifficulty::rookie: return rules::AiDifficulty::rookie;
			}
			return rules::AiDifficulty::rookie;
		}
	}

	rules::AiDifficulty effective_npc_ai_tier(
		std::size_t club_index,
		const NpcDef& npc,
		bool rematch_mode,
		bool casual_assist) noexcept
	{
		rules::AiDifficulty tier = rules::AiDifficulty::veteran;
		if (rematch_mode)
		{
			tier = rules::AiDifficulty::master;
		}
		else if (npc.ai_tier.has_value())
		{
			tier = *npc.ai_tier;
		}
		else
		{
			switch (npc.role)
			{
			case NpcRole::champion:
				tier = rules::AiDifficulty::master;
				break;
			case NpcRole::leader:
				tier = rules::AiDifficulty::veteran;
				break;
			case NpcRole::rival:
				tier = (club_index < 2) ? rules::AiDifficulty::veteran : rules::AiDifficulty::master;
				break;
			case NpcRole::member:
				tier = (club_index < 2) ? rules::AiDifficulty::rookie : rules::AiDifficulty::veteran;
				break;
			}
		}
		return casual_assist ? step_down_ai_tier(tier) : tier;
	}
}
