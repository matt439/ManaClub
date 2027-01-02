#include "world/club.h"

#include <stdexcept>
#include <string>

namespace manaclub::world
{
namespace
{
	std::string_view find_dialogue_line(const std::vector<DialogueVariant>& variants,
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

	std::string_view resolve_variant_line(const std::vector<DialogueVariant>& variants,
										  const DialogueContext& ctx,
										  std::string_view rematch_fallback,
										  std::string_view base_fallback) noexcept
	{
		if (ctx.rematch_mode)
		{
			if (const std::string_view line =
					find_dialogue_line(variants, DialogueTrigger::rematch);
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
			if (const std::string_view line =
					find_dialogue_line(variants, DialogueTrigger::active_quest);
				!line.empty())
			{
				return line;
			}
		}
		if (ctx.champion_defeated)
		{
			if (const std::string_view line =
					find_dialogue_line(variants, DialogueTrigger::after_champion);
				!line.empty())
			{
				return line;
			}
		}
		if (ctx.club_badge_earned)
		{
			if (const std::string_view line =
					find_dialogue_line(variants, DialogueTrigger::after_badge);
				!line.empty())
			{
				return line;
			}
		}
		if (ctx.lost_last_match)
		{
			if (const std::string_view line =
					find_dialogue_line(variants, DialogueTrigger::after_loss);
				!line.empty())
			{
				return line;
			}
		}
		if (ctx.defeated_once)
		{
			if (const std::string_view line =
					find_dialogue_line(variants, DialogueTrigger::after_win);
				!line.empty())
			{
				return line;
			}
		}
		else
		{
			if (const std::string_view line =
					find_dialogue_line(variants, DialogueTrigger::first_meet);
				!line.empty())
			{
				return line;
			}
		}
		return base_fallback;
	}
} // namespace

std::string_view to_string(NpcRole role) noexcept
{
	switch (role)
	{
	case NpcRole::member:
		return "member";
	case NpcRole::leader:
		return "leader";
	case NpcRole::champion:
		return "champion";
	case NpcRole::rival:
		return "rival";
	}
	return "unknown";
}

NpcRole parse_npc_role(std::string_view text)
{
	if (text == "member")
		return NpcRole::member;
	if (text == "leader")
		return NpcRole::leader;
	if (text == "champion")
		return NpcRole::champion;
	if (text == "rival")
		return NpcRole::rival;
	throw std::invalid_argument("Unknown NPC role '" + std::string(text) + "'.");
}

std::string_view to_string(FacingDirection dir) noexcept
{
	switch (dir)
	{
	case FacingDirection::down:
		return "down";
	case FacingDirection::up:
		return "up";
	case FacingDirection::left:
		return "left";
	case FacingDirection::right:
		return "right";
	}
	return "down";
}

FacingDirection parse_facing_direction(std::string_view text)
{
	if (text == "down")
		return FacingDirection::down;
	if (text == "up")
		return FacingDirection::up;
	if (text == "left")
		return FacingDirection::left;
	if (text == "right")
		return FacingDirection::right;
	throw std::invalid_argument("Unknown facing direction '" + std::string(text) + "'.");
}

std::string_view to_string(DialogueTrigger trigger) noexcept
{
	switch (trigger)
	{
	case DialogueTrigger::first_meet:
		return "first_meet";
	case DialogueTrigger::after_loss:
		return "after_loss";
	case DialogueTrigger::after_win:
		return "after_win";
	case DialogueTrigger::after_badge:
		return "after_badge";
	case DialogueTrigger::after_champion:
		return "after_champion";
	case DialogueTrigger::active_quest:
		return "active_quest";
	case DialogueTrigger::rematch:
		return "rematch";
	}
	return "first_meet";
}

DialogueTrigger parse_dialogue_trigger(std::string_view text)
{
	if (text == "first_meet")
		return DialogueTrigger::first_meet;
	if (text == "after_loss")
		return DialogueTrigger::after_loss;
	if (text == "after_win")
		return DialogueTrigger::after_win;
	if (text == "after_badge")
		return DialogueTrigger::after_badge;
	if (text == "after_champion")
		return DialogueTrigger::after_champion;
	if (text == "active_quest")
		return DialogueTrigger::active_quest;
	if (text == "rematch")
		return DialogueTrigger::rematch;
	throw std::invalid_argument("Unknown dialogue trigger '" + std::string(text) + "'.");
}

std::string_view to_string(ClubPropKind kind) noexcept
{
	switch (kind)
	{
	case ClubPropKind::bookshelf:
		return "bookshelf";
	case ClubPropKind::chalkboard:
		return "chalkboard";
	case ClubPropKind::brazier:
		return "brazier";
	case ClubPropKind::banner:
		return "banner";
	case ClubPropKind::trophy_case:
		return "trophy_case";
	case ClubPropKind::desk:
		return "desk";
	case ClubPropKind::plant:
		return "plant";
	case ClubPropKind::sign:
		return "sign";
	}
	return "bookshelf";
}

ClubPropKind parse_club_prop_kind(std::string_view text)
{
	if (text == "bookshelf")
		return ClubPropKind::bookshelf;
	if (text == "chalkboard")
		return ClubPropKind::chalkboard;
	if (text == "brazier")
		return ClubPropKind::brazier;
	if (text == "banner")
		return ClubPropKind::banner;
	if (text == "trophy_case")
		return ClubPropKind::trophy_case;
	if (text == "desk")
		return ClubPropKind::desk;
	if (text == "plant")
		return ClubPropKind::plant;
	if (text == "sign")
		return ClubPropKind::sign;
	throw std::invalid_argument("Unknown club prop kind '" + std::string(text) + "'.");
}

std::string_view to_string(HubVisitorKind kind) noexcept
{
	switch (kind)
	{
	case HubVisitorKind::club_scout:
		return "club_scout";
	case HubVisitorKind::card_trader:
		return "card_trader";
	}
	return "club_scout";
}

HubVisitorKind parse_hub_visitor_kind(std::string_view text)
{
	if (text == "club_scout")
		return HubVisitorKind::club_scout;
	if (text == "card_trader")
		return HubVisitorKind::card_trader;
	throw std::invalid_argument("Unknown hub visitor kind '" + std::string(text) + "'.");
}

std::string_view resolve_npc_greeting(const NpcDef& npc, const DialogueContext& ctx) noexcept
{
	const std::string_view base =
		(ctx.defeated_once && !ctx.rematch_mode && !npc.post_defeat_greeting.empty())
			? std::string_view(npc.post_defeat_greeting)
			: std::string_view(npc.greeting);
	return resolve_variant_line(npc.dialogue_variants, ctx, npc.rematch_greeting, base);
}

std::string_view pick_npc_ambient_line(const NpcDef& npc, std::uint64_t seed) noexcept
{
	if (!npc.ambient_lines.empty())
	{
		const std::size_t idx = static_cast<std::size_t>(seed % npc.ambient_lines.size());
		if (!npc.ambient_lines[idx].empty())
		{
			return npc.ambient_lines[idx];
		}
	}
	if (!npc.post_defeat_greeting.empty())
	{
		return npc.post_defeat_greeting;
	}
	return npc.greeting;
}

std::string_view resolve_rival_stage_greeting(const RivalStageDef& stage,
											  const DialogueContext& ctx) noexcept
{
	return resolve_variant_line(stage.dialogue_variants, ctx, {}, stage.greeting);
}

namespace
{
	rules::AiDifficulty step_down_ai_tier(rules::AiDifficulty tier) noexcept
	{
		switch (tier)
		{
		case rules::AiDifficulty::master:
			return rules::AiDifficulty::veteran;
		case rules::AiDifficulty::veteran:
			return rules::AiDifficulty::rookie;
		case rules::AiDifficulty::rookie:
			return rules::AiDifficulty::rookie;
		}
		return rules::AiDifficulty::rookie;
	}
} // namespace

rules::AiDifficulty effective_npc_ai_tier(std::size_t club_index, const NpcDef& npc,
										  bool rematch_mode, bool casual_assist) noexcept
{
	return effective_npc_ai_tier(club_index, npc, rematch_mode, casual_assist, 0);
}

rules::AiDifficulty effective_npc_ai_tier(std::size_t club_index, const NpcDef& npc,
										  bool rematch_mode, bool casual_assist,
										  int master_league_tier) noexcept
{
	rules::AiDifficulty tier = rules::AiDifficulty::veteran;
	if (master_league_tier > 0)
	{
		tier = npc.master_ai_tier.has_value() ? *npc.master_ai_tier : rules::AiDifficulty::master;
	}
	else if (rematch_mode)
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

rules::AiProfile effective_npc_ai_profile(std::size_t club_index, const NpcDef& npc,
										  bool rematch_mode, bool casual_assist,
										  bool master_league) noexcept
{
	const rules::AiDifficulty tier =
		effective_npc_ai_tier(club_index, npc, rematch_mode, casual_assist, master_league ? 1 : 0);
	rules::AiProfile profile = rules::AiProfile::from_difficulty(tier);
	const std::optional<rules::AiProfile>& authored =
		(master_league && npc.master_ai_profile.has_value()) ? npc.master_ai_profile
															 : npc.ai_profile;
	if (authored.has_value())
	{
		profile.aggression = authored->aggression;
		profile.card_advantage = authored->card_advantage;
		profile.tempo = authored->tempo;
		profile.patience = authored->patience;
		profile.risk_tolerance = authored->risk_tolerance;
		profile.mulligan_min_lands = authored->mulligan_min_lands;
		profile.mulligan_max_lands = authored->mulligan_max_lands;
		profile.mulligan_curve_cap = authored->mulligan_curve_cap;
		profile.max_mulligans = authored->max_mulligans;
		profile.search_beam_width = authored->search_beam_width;
		profile.ismcts_determinizations = authored->ismcts_determinizations;
		if (!casual_assist)
		{
			profile.use_lookahead = authored->use_lookahead;
			profile.hold_creatures_main2 = authored->hold_creatures_main2;
			profile.max_instant_lookahead_sims = authored->max_instant_lookahead_sims;
		}
	}
	profile.base_difficulty = tier;
	profile.clamp_to_valid_ranges();
	return profile;
}

std::string_view effective_npc_deck_id(const NpcDef& npc, bool rematch_mode,
									   int master_league_tier) noexcept
{
	if (master_league_tier > 0 && !npc.master_deck_id.empty())
	{
		return npc.master_deck_id;
	}
	if ((rematch_mode || master_league_tier > 0) && !npc.rematch_deck_id.empty())
	{
		return npc.rematch_deck_id;
	}
	return npc.deck_id;
}

rules::ModifierFlags effective_club_modifiers(const ClubDef& club, int master_league_tier) noexcept
{
	if (master_league_tier > 0)
	{
		const rules::ModifierFlags master = club.effective_master_modifiers();
		if (!master.empty())
		{
			return master;
		}
	}
	return club.effective_modifiers();
}
} // namespace manaclub::world
