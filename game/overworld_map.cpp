#include "game/overworld_map.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <queue>
#include <string_view>

namespace manaclub::game
{
	namespace
	{
		constexpr std::size_t tile_count =
			static_cast<std::size_t>(overworld_room_width * overworld_room_height);

		std::size_t cell_index(GridPos pos) noexcept
		{
			return static_cast<std::size_t>(pos.y * overworld_room_width + pos.x);
		}

		void set_tile(ClubRoom& room, GridPos pos, RoomTile tile) noexcept
		{
			if (in_room_bounds(pos))
			{
				room.tiles[cell_index(pos)] = tile;
			}
		}

		labrador::Colour mix_colour(
			const labrador::Colour& a,
			const labrador::Colour& b,
			float t) noexcept
		{
			return labrador::Colour(
				a.r + (b.r - a.r) * t,
				a.g + (b.g - a.g) * t,
				a.b + (b.b - a.b) * t,
				1.0f);
		}

		std::uint32_t fnv1a_hash(std::string_view text) noexcept
		{
			std::uint32_t hash = 2166136261u;
			for (const unsigned char ch : text)
			{
				hash ^= static_cast<std::uint32_t>(ch);
				hash *= 16777619u;
			}
			return hash;
		}

		struct CandidateSlot
		{
			GridPos pos{};
			FacingDir facing = FacingDir::down;
		};

		// Carefully ordered to keep doors (0,4)/(8,4)/(4,7), spawn (4,6),
		// plinth (4,1), tables (2,5)/(6,5), and the main carpet corridor open.
		constexpr std::array<CandidateSlot, 28> member_slots = {{
			{ { 2, 3 }, FacingDir::right },
			{ { 6, 3 }, FacingDir::left },
			{ { 2, 2 }, FacingDir::down },
			{ { 6, 2 }, FacingDir::down },
			{ { 1, 2 }, FacingDir::right },
			{ { 7, 2 }, FacingDir::left },
			{ { 3, 5 }, FacingDir::right },
			{ { 5, 5 }, FacingDir::left },
			{ { 1, 6 }, FacingDir::up },
			{ { 7, 6 }, FacingDir::up },
			{ { 2, 1 }, FacingDir::down },
			{ { 6, 1 }, FacingDir::down },
			{ { 1, 1 }, FacingDir::down },
			{ { 7, 1 }, FacingDir::down },
			{ { 3, 1 }, FacingDir::down },
			{ { 5, 1 }, FacingDir::down },
			{ { 1, 3 }, FacingDir::right },
			{ { 7, 3 }, FacingDir::left },
			{ { 3, 3 }, FacingDir::down },
			{ { 5, 3 }, FacingDir::down },
			{ { 1, 5 }, FacingDir::right },
			{ { 7, 5 }, FacingDir::left },
			{ { 2, 6 }, FacingDir::up },
			{ { 6, 6 }, FacingDir::up },
			{ { 3, 6 }, FacingDir::up },
			{ { 5, 6 }, FacingDir::up },
			{ { 3, 2 }, FacingDir::down },
			{ { 5, 2 }, FacingDir::down },
		}};

		constexpr std::array<GridPos, 4> bfs_dirs = {{
			{ 0, -1 }, // up
			{ 0, 1 },  // down
			{ -1, 0 }, // left
			{ 1, 0 },  // right
		}};

		constexpr std::array<GridPos, 4> adjacent_dirs = {{
			{ 0, 1 },  // down (prefer standing below NPC facing up)
			{ -1, 0 }, // left
			{ 1, 0 },  // right
			{ 0, -1 }, // up
		}};

		bool is_slot_reserved(const ClubRoom& room, GridPos pos) noexcept
		{
			if (pos == room.spawn || pos == room.plinth_pos ||
				pos == room.door_bottom || pos == room.door_left || pos == room.door_right)
			{
				return true;
			}
			// Keep the immediate entryways in front of doors unobstructed.
			if (pos == GridPos{ 1, 4 } || pos == GridPos{ 7, 4 })
			{
				return true;
			}
			return false;
		}
	}

	bool in_room_bounds(GridPos pos) noexcept
	{
		return pos.x >= 0 && pos.x < overworld_room_width &&
			pos.y >= 0 && pos.y < overworld_room_height;
	}

	bool is_tile_walkable(RoomTile tile) noexcept
	{
		switch (tile)
		{
		case RoomTile::floor:
		case RoomTile::carpet:
		case RoomTile::door:
			return true;
		case RoomTile::wall:
		case RoomTile::table:
		case RoomTile::plinth:
		case RoomTile::station:
			return false;
		}
		return false;
	}

	RoomTile tile_at(const ClubRoom& room, GridPos pos) noexcept
	{
		if (!in_room_bounds(pos))
		{
			return RoomTile::wall;
		}
		return room.tiles[cell_index(pos)];
	}

	const RoomNpcPlacement* npc_at(const ClubRoom& room, GridPos pos) noexcept
	{
		for (const RoomNpcPlacement& npc : room.npcs)
		{
			if (npc.pos == pos)
			{
				return &npc;
			}
		}
		return nullptr;
	}

	const RoomStation* station_at(const ClubRoom& room, GridPos pos) noexcept
	{
		for (const RoomStation& station : room.stations)
		{
			if (station.pos == pos)
			{
				return &station;
			}
		}
		return nullptr;
	}

	bool is_walkable(const ClubRoom& room, GridPos pos) noexcept
	{
		if (!in_room_bounds(pos))
		{
			return false;
		}
		if (!is_tile_walkable(room.tiles[cell_index(pos)]))
		{
			return false;
		}
		return npc_at(room, pos) == nullptr;
	}

	GridPos step_pos(GridPos pos, FacingDir dir) noexcept
	{
		switch (dir)
		{
		case FacingDir::down: return GridPos{ pos.x, pos.y + 1 };
		case FacingDir::up: return GridPos{ pos.x, pos.y - 1 };
		case FacingDir::left: return GridPos{ pos.x - 1, pos.y };
		case FacingDir::right: return GridPos{ pos.x + 1, pos.y };
		}
		return pos;
	}

	FacingDir direction_between(GridPos from, GridPos to, FacingDir fallback) noexcept
	{
		const int dx = to.x - from.x;
		const int dy = to.y - from.y;
		if (dx == 0 && dy == 0)
		{
			return fallback;
		}
		if (dx < 0 && -dx >= (dy < 0 ? -dy : dy))
		{
			return FacingDir::left;
		}
		if (dx > 0 && dx >= (dy < 0 ? -dy : dy))
		{
			return FacingDir::right;
		}
		return dy < 0 ? FacingDir::up : FacingDir::down;
	}

	std::vector<GridPos> find_path(const ClubRoom& room, GridPos start, GridPos goal)
	{
		if (!in_room_bounds(start) || !in_room_bounds(goal))
		{
			return {};
		}
		if (start == goal || !is_walkable(room, goal))
		{
			return {};
		}

		std::array<bool, tile_count> visited{};
		std::array<int, tile_count> parent{};
		parent.fill(-1);

		std::queue<GridPos> frontier;
		const std::size_t start_idx = cell_index(start);
		const std::size_t goal_idx = cell_index(goal);
		visited[start_idx] = true;
		frontier.push(start);

		bool found = false;
		while (!frontier.empty())
		{
			const GridPos cur = frontier.front();
			frontier.pop();
			if (cur == goal)
			{
				found = true;
				break;
			}
			const int cur_idx = static_cast<int>(cell_index(cur));
			for (const GridPos delta : bfs_dirs)
			{
				const GridPos next{ cur.x + delta.x, cur.y + delta.y };
				if (!in_room_bounds(next))
				{
					continue;
				}
				const std::size_t next_idx = cell_index(next);
				if (visited[next_idx] || !is_walkable(room, next))
				{
					continue;
				}
				visited[next_idx] = true;
				parent[next_idx] = cur_idx;
				frontier.push(next);
			}
		}

		if (!found)
		{
			return {};
		}

		std::vector<GridPos> path;
		int trace = static_cast<int>(goal_idx);
		while (trace != -1 && trace != static_cast<int>(start_idx))
		{
			const int x = trace % overworld_room_width;
			const int y = trace / overworld_room_width;
			path.push_back(GridPos{ x, y });
			trace = parent[static_cast<std::size_t>(trace)];
		}
		std::reverse(path.begin(), path.end());
		return path;
	}

	std::optional<GridPos> find_adjacent_walkable(
		const ClubRoom& room,
		GridPos target,
		GridPos from)
	{
		if (!in_room_bounds(target))
		{
			return std::nullopt;
		}
		// Already orthogonally adjacent?
		const int manhattan =
			(target.x > from.x ? target.x - from.x : from.x - target.x) +
			(target.y > from.y ? target.y - from.y : from.y - target.y);
		if (manhattan == 1)
		{
			return from;
		}

		std::optional<GridPos> best_pos;
		std::size_t best_len = tile_count + 1;

		for (const GridPos delta : adjacent_dirs)
		{
			const GridPos candidate{ target.x + delta.x, target.y + delta.y };
			if (!is_walkable(room, candidate))
			{
				continue;
			}
			const std::vector<GridPos> path = find_path(room, from, candidate);
			if (path.empty())
			{
				continue;
			}
			if (path.size() < best_len)
			{
				best_len = path.size();
				best_pos = candidate;
			}
		}
		return best_pos;
	}

	ClubRoom build_club_room(
		const world::PackData& pack,
		const world::CampaignSave& save,
		std::size_t club_index)
	{
		ClubRoom room;
		room.club_index = club_index;
		room.tiles.fill(RoomTile::floor);

		// Outer walls.
		for (int x = 0; x < overworld_room_width; ++x)
		{
			set_tile(room, GridPos{ x, 0 }, RoomTile::wall);
			set_tile(room, GridPos{ x, overworld_room_height - 1 }, RoomTile::wall);
		}
		for (int y = 0; y < overworld_room_height; ++y)
		{
			set_tile(room, GridPos{ 0, y }, RoomTile::wall);
			set_tile(room, GridPos{ overworld_room_width - 1, y }, RoomTile::wall);
		}

		// Central carpet runner and horizontal cross-aisle to side doors.
		for (int y = 2; y <= 6; ++y)
		{
			set_tile(room, GridPos{ 4, y }, RoomTile::carpet);
		}
		for (int x = 1; x <= 7; ++x)
		{
			set_tile(room, GridPos{ x, 4 }, RoomTile::carpet);
		}

		// Trophy / badge plinth and duel tables.
		room.plinth_pos = GridPos{ 4, 1 };
		set_tile(room, room.plinth_pos, RoomTile::plinth);
		set_tile(room, GridPos{ 2, 5 }, RoomTile::table);
		set_tile(room, GridPos{ 6, 5 }, RoomTile::table);

		// Archway doors (left = prev club, right = next club, bottom = club list).
		room.door_left = GridPos{ 0, 4 };
		room.door_right = GridPos{ 8, 4 };
		room.door_bottom = GridPos{ 4, 7 };
		set_tile(room, room.door_left, RoomTile::door);
		set_tile(room, room.door_right, RoomTile::door);
		set_tile(room, room.door_bottom, RoomTile::door);

		room.spawn = GridPos{ 4, 6 };

		if (club_index >= pack.clubs.size())
		{
			return room;
		}

		const world::ClubDef& club = pack.clubs[club_index];
		room.club_unlocked = world::is_club_unlocked(save, pack, club.id);
		room.badge_earned = world::has_club_badge(save, club.id);
		room.is_champion = club.is_champion;

		if (club.npcs.empty())
		{
			return room;
		}

		// Identify the featured leader/champion NPC for the plinth dais (4,2).
		std::optional<std::size_t> boss_index;
		for (std::size_t i = 0; i < club.npcs.size(); ++i)
		{
			if (club.npcs[i].role == world::NpcRole::champion)
			{
				boss_index = i;
				break;
			}
		}
		if (!boss_index.has_value())
		{
			for (std::size_t i = 0; i < club.npcs.size(); ++i)
			{
				if (club.npcs[i].role == world::NpcRole::leader)
				{
					boss_index = i;
					break;
				}
			}
		}

		auto make_placement = [&](std::size_t idx, GridPos pos, FacingDir facing) -> RoomNpcPlacement
		{
			const world::NpcDef& npc = club.npcs[idx];
			RoomNpcPlacement p;
			p.npc_index = idx;
			p.pos = pos;
			p.facing = facing;
			p.role = npc.role;
			p.unlocked = room.club_unlocked &&
				world::is_npc_unlocked(save, pack, club.id, npc.id);
			p.defeated = world::is_npc_defeated(save, npc.id);
			return p;
		};

		if (boss_index.has_value())
		{
			room.npcs.push_back(make_placement(*boss_index, GridPos{ 4, 2 }, FacingDir::down));
		}

		std::size_t slot_cursor = 0;
		for (std::size_t i = 0; i < club.npcs.size(); ++i)
		{
			if (boss_index.has_value() && i == *boss_index)
			{
				continue;
			}

			bool placed = false;
			while (slot_cursor < member_slots.size())
			{
				const CandidateSlot slot = member_slots[slot_cursor++];
				if (!is_slot_reserved(room, slot.pos) && is_walkable(room, slot.pos))
				{
					room.npcs.push_back(make_placement(i, slot.pos, slot.facing));
					placed = true;
					break;
				}
			}

			if (!placed)
			{
				for (int y = 1; y < overworld_room_height - 1 && !placed; ++y)
				{
					for (int x = 1; x < overworld_room_width - 1 && !placed; ++x)
					{
						const GridPos pos{ x, y };
						if (!is_slot_reserved(room, pos) && is_walkable(room, pos))
						{
							room.npcs.push_back(make_placement(i, pos, FacingDir::down));
							placed = true;
						}
					}
				}
			}
		}

		return room;
	}

	ClubRoom build_hub_room(
		const world::PackData& pack,
		const world::CampaignSave& save)
	{
		ClubRoom room;
		room.is_hub = true;
		room.club_unlocked = true;
		room.badge_earned = save.champion_defeated;
		room.spawn = GridPos{ 4, 6 };
		room.plinth_pos = GridPos{ 4, 1 };
		room.door_bottom = GridPos{ 4, 7 };
		room.door_left = GridPos{ 0, 4 };
		room.door_right = GridPos{ 8, 4 };

		room.tiles.fill(RoomTile::floor);
		for (int x = 0; x < overworld_room_width; ++x)
		{
			set_tile(room, GridPos{ x, 0 }, RoomTile::wall);
			set_tile(room, GridPos{ x, overworld_room_height - 1 }, RoomTile::wall);
		}
		for (int y = 0; y < overworld_room_height; ++y)
		{
			set_tile(room, GridPos{ 0, y }, RoomTile::wall);
			set_tile(room, GridPos{ overworld_room_width - 1, y }, RoomTile::wall);
		}

		// Central red/gold cross carpet connecting all doors & hub stations.
		for (int y = 2; y <= 6; ++y)
		{
			set_tile(room, GridPos{ 4, y }, RoomTile::carpet);
		}
		for (int x = 1; x <= 7; ++x)
		{
			set_tile(room, GridPos{ x, 4 }, RoomTile::carpet);
		}

		set_tile(room, room.door_bottom, RoomTile::door);
		set_tile(room, room.door_left, RoomTile::door);
		set_tile(room, room.door_right, RoomTile::door);

		// Place 9 symmetrically arranged, orthogonally reachable Hub stations
		// around the central cross carpet.
		const auto add_station = [&](RoomStationKind kind, GridPos pos, const char* label, const char* subtitle)
		{
			set_tile(room, pos, RoomTile::station);
			room.stations.push_back(RoomStation{ kind, pos, label, subtitle });
		};

		add_station(RoomStationKind::trophy_plinth, GridPos{ 4, 1 }, "TROPHIES", "Profile & Badges");
		add_station(RoomStationKind::shop, GridPos{ 2, 1 }, "SHOP", "Boosters & Singles");
		add_station(RoomStationKind::deck_pc, GridPos{ 6, 1 }, "DECK PC", "Edit Decks & Stats");
		add_station(RoomStationKind::limited, GridPos{ 1, 3 }, "LIMITED", "Sealed & Draft");
		add_station(RoomStationKind::puzzles, GridPos{ 7, 3 }, "PUZZLES", "Lethal Puzzles");
		add_station(RoomStationKind::tournament, GridPos{ 2, 5 }, "CUP DESK", "4-Round Knockout");
		add_station(RoomStationKind::club_directory, GridPos{ 6, 5 }, "CLUB MAP", "Browse All Clubs");
		add_station(RoomStationKind::bounties, GridPos{ 1, 6 }, "BOUNTIES", "Club Bounties");
		add_station(RoomStationKind::skirmish, GridPos{ 7, 6 }, "SKIRMISH", "Custom Playtest");

		(void)pack;
		return room;
	}

	ClubRoomTheme club_room_theme(
		const world::ClubDef& club,
		std::size_t club_index,
		const PaletteColours& palette) noexcept
	{
		ClubRoomTheme theme;
		if (club.is_champion)
		{
			theme.accent = palette.accent;
			theme.wall_base = mix_colour(palette.panel, palette.bg, 0.35f);
			theme.wall_trim = mix_colour(palette.accent, palette.border, 0.45f);
			theme.floor_light = mix_colour(palette.panel, labrador::Colour(216, 200, 168), 0.36f);
			theme.floor_dark = mix_colour(palette.panel_alt, labrador::Colour(156, 138, 108), 0.28f);
			theme.carpet_main = mix_colour(palette.danger, labrador::Colour(118, 28, 42), 0.42f);
			theme.carpet_trim = palette.accent;
			theme.table_felt = mix_colour(palette.danger, labrador::Colour(90, 26, 36), 0.38f);
			theme.table_wood = labrador::Colour(116, 76, 46);
			return theme;
		}

		// Deterministic color accent pulled from palette mana colors using club id + index.
		const std::uint32_t seed = fnv1a_hash(club.id) + static_cast<std::uint32_t>(club_index * 3u);
		constexpr std::array<std::size_t, 5> color_order = { 1, 4, 3, 2, 0 };
		const std::size_t mana_idx = color_order[seed % color_order.size()];
		const labrador::Colour accent = palette.mana_colors[mana_idx];

		theme.accent = accent;
		theme.wall_base = mix_colour(palette.panel, accent, 0.14f);
		theme.wall_trim = mix_colour(palette.border, accent, 0.24f);
		theme.floor_light = mix_colour(palette.panel, labrador::Colour(188, 182, 168), 0.28f);
		theme.floor_dark = mix_colour(palette.panel_alt, labrador::Colour(126, 122, 114), 0.22f);
		theme.carpet_main = mix_colour(accent, palette.bg, 0.42f);
		theme.carpet_trim = mix_colour(palette.accent, accent, 0.25f);
		theme.table_felt = (club_index % 2 == 0)
			? mix_colour(palette.success, labrador::Colour(24, 72, 42), 0.42f)
			: mix_colour(palette.danger, labrador::Colour(88, 28, 34), 0.44f);
		theme.table_wood = mix_colour(labrador::Colour(114, 78, 50), palette.bg, 0.18f);
		return theme;
	}
}
