#pragma once

#include "engine/render/colour.h"
#include "game/ui_theme.h"
#include "world/campaign.h"
#include "world/club.h"
#include "world/pack.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::game
{
	inline constexpr int overworld_room_width = 9;
	inline constexpr int overworld_room_height = 8;
	inline constexpr float overworld_tile_px = 32.0f;

	enum class RoomTile : std::uint8_t
	{
		wall,
		floor,
		carpet,
		table,
		plinth,
		door,
		station,
	};

	enum class FacingDir : std::uint8_t
	{
		down,
		up,
		left,
		right,
	};

	struct GridPos
	{
		int x = 0;
		int y = 0;

		bool operator==(const GridPos& other) const noexcept = default;
		bool operator!=(const GridPos& other) const noexcept = default;
	};

	enum class RoomPropKind : std::uint8_t
	{
		signpost,
		rule_board,
		duel_table,
		bookshelf,
		banner,
	};

	std::string_view to_string(RoomPropKind kind) noexcept;

	struct RoomProp
	{
		RoomPropKind kind = RoomPropKind::signpost;
		GridPos pos{};
		std::string title;
		std::string text;
		bool blocks_movement = true;
		bool inspectable = true;
		// Additive pack-authored ClubProp metadata (Wave 3C / Milestone 11A):
		std::string id{};
		std::string sprite_key{};
		std::optional<world::ClubPropKind> club_prop_kind{};
	};

	RoomPropKind map_club_prop_kind(world::ClubPropKind kind) noexcept;

	enum class RoomStationKind : std::uint8_t
	{
		shop,
		deck_pc,
		tournament,
		trophy_plinth,
		club_directory,
		limited,
		puzzles,
		bounties,
		skirmish,
	};

	struct RoomStation
	{
		RoomStationKind kind = RoomStationKind::shop;
		GridPos pos{};
		std::string label;
		std::string subtitle;
	};

	struct RoomNpcPlacement
	{
		std::size_t npc_index = 0;
		GridPos pos{};
		FacingDir facing = FacingDir::down;
		world::NpcRole role = world::NpcRole::member;
		bool unlocked = false;
		bool defeated = false;
		bool is_rival = false;
		std::string rival_id;
		int rival_stage_index = -1;
		// Additive secret-challenger & living-hub metadata (Wave 3C / Milestone 11A):
		bool is_secret = false;
		bool pulse_alert = false;
		std::string ambient_line;
	};

	struct RoomVisitorPlacement
	{
		std::string id;
		world::HubVisitorKind kind = world::HubVisitorKind::club_scout;
		std::string name;
		std::string title;
		std::string portrait;
		GridPos pos{};
		FacingDir facing = FacingDir::down;
		std::string greeting;
		std::string tip_line;
		bool pulse_alert = false;
		std::optional<world::HubTraderOffer> trader_offer{};
	};

	struct ClubRoomTheme
	{
		labrador::Colour wall_base;
		labrador::Colour wall_trim;
		labrador::Colour floor_light;
		labrador::Colour floor_dark;
		labrador::Colour carpet_main;
		labrador::Colour carpet_trim;
		labrador::Colour table_felt;
		labrador::Colour table_wood;
		labrador::Colour accent;
	};

	struct ClubRoom
	{
		std::size_t club_index = 0;
		bool is_hub = false;
		bool club_unlocked = false;
		bool badge_earned = false;
		bool is_champion = false;
		GridPos spawn{ 4, 6 };
		GridPos plinth_pos{ 4, 1 };
		GridPos door_bottom{ 4, 7 };
		GridPos door_left{ 0, 4 };
		GridPos door_right{ 8, 4 };
		std::array<RoomTile, static_cast<std::size_t>(overworld_room_width * overworld_room_height)> tiles{};
		std::vector<RoomNpcPlacement> npcs;
		std::vector<RoomVisitorPlacement> visitors;
		std::vector<RoomStation> stations;
		std::vector<RoomProp> props;
		std::string floor_tile_key;
		std::string table_tile_key;
		bool has_custom_layout = false;
	};

	bool in_room_bounds(GridPos pos) noexcept;
	bool is_tile_walkable(RoomTile tile) noexcept;
	RoomTile tile_at(const ClubRoom& room, GridPos pos) noexcept;
	const RoomNpcPlacement* npc_at(const ClubRoom& room, GridPos pos) noexcept;
	const RoomVisitorPlacement* visitor_at(const ClubRoom& room, GridPos pos) noexcept;
	const RoomStation* station_at(const ClubRoom& room, GridPos pos) noexcept;
	const RoomProp* prop_at(const ClubRoom& room, GridPos pos) noexcept;
	const RoomProp* blocking_prop_at(const ClubRoom& room, GridPos pos) noexcept;
	bool is_walkable(const ClubRoom& room, GridPos pos) noexcept;

	GridPos step_pos(GridPos pos, FacingDir dir) noexcept;
	FacingDir direction_between(GridPos from, GridPos to, FacingDir fallback) noexcept;

	// Deterministic 4-directional BFS shortest path excluding `start` and including `goal`.
	// Returns empty if `start == goal`, `goal` is unwalkable, or unreachable.
	std::vector<GridPos> find_path(const ClubRoom& room, GridPos start, GridPos goal);

	// Finds the best walkable tile adjacent to `target` reachable from `from`.
	// Returns `from` if already orthogonally adjacent to `target`.
	std::optional<GridPos> find_adjacent_walkable(
		const ClubRoom& room,
		GridPos target,
		GridPos from);

	// Builds the central interactive Club Hub lobby with 9 symmetrically placed
	// reachable stations (Trophies, Shop, Deck PC, Limited, Puzzles, Cup Desk,
	// Club Directory, Bounties, Skirmish) plus deterministic Hub visitors
	// (Club Scout & Rotating Card Trader).
	ClubRoom build_hub_room(
		const world::PackData& pack,
		const world::CampaignSave& save);

	// Builds a deterministic, pack-agnostic 9x8 tile club room with every NPC placed
	// on a clean reachable tile and status flags derived from campaign save state.
	ClubRoom build_club_room(
		const world::PackData& pack,
		const world::CampaignSave& save,
		std::size_t club_index);

	// Deterministic club-themed floor, wall, carpet, and table felt tints derived
	// from the pack palette so each club hall feels distinct yet cohesive.
	ClubRoomTheme club_room_theme(
		const world::ClubDef& club,
		std::size_t club_index,
		const PaletteColours& palette) noexcept;
}
