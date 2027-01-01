#pragma once

#include "rules/ai.h"
#include "rules/match.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::world
{
	inline constexpr int room_grid_width = 9;
	inline constexpr int room_grid_height = 8;

	enum class NpcRole : std::uint8_t
	{
		member,
		leader,
		champion,
		rival,
	};

	std::string_view to_string(NpcRole role) noexcept;
	NpcRole parse_npc_role(std::string_view text);

	enum class FacingDirection : std::uint8_t
	{
		down,
		up,
		left,
		right,
	};

	std::string_view to_string(FacingDirection dir) noexcept;
	FacingDirection parse_facing_direction(std::string_view text);

	enum class DialogueTrigger : std::uint8_t
	{
		first_meet,
		after_loss,
		after_win,
		after_badge,
		after_champion,
		active_quest,
		rematch,
	};

	std::string_view to_string(DialogueTrigger trigger) noexcept;
	DialogueTrigger parse_dialogue_trigger(std::string_view text);

	struct DialogueVariant
	{
		DialogueTrigger trigger = DialogueTrigger::first_meet;
		std::string line;
	};

	struct DialogueContext
	{
		bool defeated_once = false;
		bool lost_last_match = false;
		bool club_badge_earned = false;
		bool champion_defeated = false;
		bool has_active_quest = false;
		bool rematch_mode = false;
	};

	struct RoomNpcSlotDef
	{
		int x = 0;
		int y = 0;
		FacingDirection facing = FacingDirection::down;
	};

	struct RoomLayoutDef
	{
		// Optional RRGGBB/RRGGBBAA color overrides without '#'.
		std::string theme_hex;
		std::string carpet_hex;
		std::string felt_hex;
		// Optional sprite frame keys.
		std::string floor_tile_key;
		std::string table_tile_key;
		// Optional 8 rows x 9 cols ASCII grid:
		// '.' floor, 'C' carpet, '#' wall, 'T' table, 'D' door, 'P' plinth,
		// 'S' station, 'N' NPC slot.
		std::vector<std::string> grid;
		std::vector<RoomNpcSlotDef> npc_slots;
	};

	struct DeckEntry
	{
		std::string card_id;
		int count = 0;
	};

	struct DeckDef
	{
		std::string id;
		std::string name;
		std::vector<DeckEntry> entries;
		std::string archetype_tag;
		std::string difficulty_tag;
		std::string summary;
	};

	struct NpcDef
	{
		std::string id;
		std::string name;
		std::string title;
		std::string deck_id;
		std::string greeting;
		int reward_currency = 0;
		NpcRole role = NpcRole::member;
		std::string portrait;
		std::string reward_booster_id;
		std::string victory_line;
		std::string defeat_line;
		std::string rematch_deck_id;
		std::optional<rules::AiDifficulty> ai_tier;
		std::string rematch_greeting;
		std::vector<DialogueVariant> dialogue_variants;
		std::string duel_bgm;
	};

	struct RivalStageDef
	{
		std::string id;
		int stage_index = 0;
		int min_badges = 0;
		bool required_prev_stage_won = false;
		std::string club_id;
		std::string deck_id;
		std::optional<rules::AiDifficulty> ai_tier;
		int reward_currency = 0;
		std::string reward_booster_id;
		std::string greeting;
		std::string victory_line;
		std::string defeat_line;
		std::vector<DialogueVariant> dialogue_variants;
		std::string duel_bgm;
	};

	struct RivalArcDef
	{
		std::string id;
		std::string name;
		std::string title;
		std::string portrait;
		std::vector<RivalStageDef> stages;
	};

	std::string_view resolve_npc_greeting(
		const NpcDef& npc,
		const DialogueContext& ctx) noexcept;

	std::string_view resolve_rival_stage_greeting(
		const RivalStageDef& stage,
		const DialogueContext& ctx) noexcept;

	rules::AiDifficulty effective_npc_ai_tier(
		std::size_t club_index,
		const NpcDef& npc,
		bool rematch_mode,
		bool casual_assist = false) noexcept;

	struct ClubDef
	{
		std::string id;
		std::string name;
		std::string badge_name;
		std::vector<NpcDef> npcs;
		int required_badges = 0;
		bool is_champion = false;
		std::string badge_art;
		rules::DuelModifier modifier = rules::DuelModifier::none;
		std::optional<RoomLayoutDef> room;
		std::string room_bgm;
		std::string duel_bgm;
	};
}
