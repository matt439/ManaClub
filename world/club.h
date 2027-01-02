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

struct AiTellLine
{
	rules::AiTellKind trigger = rules::AiTellKind::none;
	std::string text;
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

enum class ClubPropKind : std::uint8_t
{
	bookshelf,
	chalkboard,
	brazier,
	banner,
	trophy_case,
	desk,
	plant,
	sign,
};

std::string_view to_string(ClubPropKind kind) noexcept;
ClubPropKind parse_club_prop_kind(std::string_view text);

struct ClubProp
{
	std::string id;
	ClubPropKind kind = ClubPropKind::bookshelf;
	int x = 0;
	int y = 0;
	std::string label;
	std::string tip_line;
	std::string sprite_key;
	bool solid = true;
};

struct NpcUnlockCondition
{
	int min_badges = 0;
	bool require_champion = false;
	int min_tournaments_won = 0;
	int min_win_streak = 0;
	int min_collection_pct = 0;
	bool hidden_until_unlocked = false;

	bool has_requirements() const noexcept
	{
		return this->min_badges > 0 || this->require_champion || this->min_tournaments_won > 0 ||
			   this->min_win_streak > 0 || this->min_collection_pct > 0;
	}
};

enum class HubVisitorKind : std::uint8_t
{
	club_scout,
	card_trader,
};

std::string_view to_string(HubVisitorKind kind) noexcept;
HubVisitorKind parse_hub_visitor_kind(std::string_view text);

struct HubTraderOffer
{
	std::uint64_t seed = 0;
	std::string give_card_id;
	std::string receive_card_id;
	int give_count = 1;
	int receive_count = 1;
	int coin_fee = 0;
	bool available = false;
};

struct HubVisitorDef
{
	std::string id;
	HubVisitorKind kind = HubVisitorKind::club_scout;
	std::string name;
	std::string title;
	std::string portrait;
	int x = 0;
	int y = 0;
	FacingDirection facing = FacingDirection::down;
	std::string greeting;
	std::string tip_line;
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
	// Wave 2A / Milestone 11A additive fields:
	std::string post_defeat_greeting;
	std::vector<std::string> ambient_lines;
	std::optional<NpcUnlockCondition> unlock_condition;
	rules::MatchRuleOverrides rule_overrides{};
	std::optional<RoomNpcSlotDef> secret_slot;
	std::string master_deck_id;
	std::optional<rules::AiDifficulty> master_ai_tier;
	std::optional<rules::AiProfile> ai_profile;
	std::optional<rules::AiProfile> master_ai_profile;
	std::vector<AiTellLine> ai_tells;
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
	std::optional<rules::AiProfile> ai_profile;
	std::vector<AiTellLine> ai_tells;
};

struct RivalArcDef
{
	std::string id;
	std::string name;
	std::string title;
	std::string portrait;
	std::vector<RivalStageDef> stages;
};

std::string_view resolve_npc_greeting(const NpcDef& npc, const DialogueContext& ctx) noexcept;

std::string_view pick_npc_ambient_line(const NpcDef& npc, std::uint64_t seed) noexcept;

std::string_view resolve_rival_stage_greeting(const RivalStageDef& stage,
											  const DialogueContext& ctx) noexcept;

rules::AiDifficulty effective_npc_ai_tier(std::size_t club_index, const NpcDef& npc,
										  bool rematch_mode, bool casual_assist = false) noexcept;

rules::AiDifficulty effective_npc_ai_tier(std::size_t club_index, const NpcDef& npc,
										  bool rematch_mode, bool casual_assist,
										  int master_league_tier) noexcept;

rules::AiProfile effective_npc_ai_profile(std::size_t club_index, const NpcDef& npc,
										  bool rematch_mode = false, bool casual_assist = false,
										  bool master_league = false) noexcept;

std::string_view effective_npc_deck_id(const NpcDef& npc, bool rematch_mode,
									   int master_league_tier) noexcept;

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
	std::string mood_id;
	// Wave 2A / Milestone 11A additive fields:
	rules::ModifierFlags modifiers{};
	rules::DuelModifier master_modifier = rules::DuelModifier::none;
	rules::ModifierFlags master_modifiers{};
	std::vector<ClubProp> props;

	rules::ModifierFlags effective_modifiers() const noexcept
	{
		rules::ModifierFlags out = this->modifiers;
		out.add(this->modifier);
		return out;
	}

	rules::ModifierFlags effective_master_modifiers() const noexcept
	{
		rules::ModifierFlags out = this->master_modifiers;
		out.add(this->master_modifier);
		return out;
	}
};

rules::ModifierFlags effective_club_modifiers(const ClubDef& club, int master_league_tier) noexcept;
} // namespace manaclub::world
