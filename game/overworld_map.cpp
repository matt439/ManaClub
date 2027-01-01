#include "game/overworld_map.h"

#include "world/modifiers.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <queue>
#include <string>
#include <string_view>
#include <vector>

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

		FacingDir to_game_facing(world::FacingDirection dir) noexcept
		{
			switch (dir)
			{
			case world::FacingDirection::down: return FacingDir::down;
			case world::FacingDirection::up: return FacingDir::up;
			case world::FacingDirection::left: return FacingDir::left;
			case world::FacingDirection::right: return FacingDir::right;
			}
			return FacingDir::down;
		}

		int manhattan_dist(GridPos a, GridPos b) noexcept
		{
			const int dx = a.x > b.x ? a.x - b.x : b.x - a.x;
			const int dy = a.y > b.y ? a.y - b.y : b.y - a.y;
			return dx + dy;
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

		constexpr std::array<GridPos, 10> rule_board_slots = {{
			{ 3, 5 },
			{ 5, 5 },
			{ 3, 6 },
			{ 5, 6 },
			{ 3, 3 },
			{ 5, 3 },
			{ 1, 5 },
			{ 7, 5 },
			{ 2, 2 },
			{ 6, 2 },
		}};

		constexpr std::array<GridPos, 2> signpost_slots = {{
			{ 3, 6 },
			{ 5, 6 },
		}};

		constexpr std::array<GridPos, 2> bookshelf_slots = {{
			{ 1, 1 },
			{ 7, 1 },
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

		bool is_core_reserved(const ClubRoom& room, GridPos pos) noexcept
		{
			if (pos == room.spawn || pos == room.plinth_pos ||
				pos == room.door_bottom || pos == room.door_left || pos == room.door_right)
			{
				return true;
			}
			return in_room_bounds(pos) && room.tiles[cell_index(pos)] == RoomTile::door;
		}

		bool is_slot_reserved(const ClubRoom& room, GridPos pos) noexcept
		{
			if (is_core_reserved(room, pos))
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

		void init_default_room_tiles(ClubRoom& room) noexcept
		{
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
		}

		struct ParsedCustomGrid
		{
			std::array<RoomTile, tile_count> tiles{};
			GridPos plinth_pos{ -1, -1 };
			GridPos door_left{ -1, -1 };
			GridPos door_right{ -1, -1 };
			GridPos door_bottom{ -1, -1 };
			GridPos spawn{ 4, 6 };
			std::vector<GridPos> npc_markers;
			std::vector<GridPos> station_markers;
			std::vector<GridPos> doors;
		};

		std::optional<ParsedCustomGrid> parse_custom_grid(const world::RoomLayoutDef& layout)
		{
			if (static_cast<int>(layout.grid.size()) != overworld_room_height)
			{
				return std::nullopt;
			}
			for (int y = 0; y < overworld_room_height; ++y)
			{
				if (static_cast<int>(layout.grid[static_cast<std::size_t>(y)].size()) != overworld_room_width)
				{
					return std::nullopt;
				}
			}

			ParsedCustomGrid parsed;
			parsed.tiles.fill(RoomTile::floor);

			for (int y = 0; y < overworld_room_height; ++y)
			{
				const std::string& row = layout.grid[static_cast<std::size_t>(y)];
				for (int x = 0; x < overworld_room_width; ++x)
				{
					const GridPos pos{ x, y };
					const char ch = row[static_cast<std::size_t>(x)];
					RoomTile tile = RoomTile::floor;
					switch (ch)
					{
					case '.':
						tile = RoomTile::floor;
						break;
					case 'C':
						tile = RoomTile::carpet;
						break;
					case '#':
						tile = RoomTile::wall;
						break;
					case 'T':
						tile = RoomTile::table;
						break;
					case 'D':
						tile = RoomTile::door;
						parsed.doors.push_back(pos);
						break;
					case 'P':
						tile = RoomTile::plinth;
						if (parsed.plinth_pos.x < 0)
						{
							parsed.plinth_pos = pos;
						}
						break;
					case 'S':
						// Club rooms treat 'S' as walkable marker floor overlaid with a signpost prop.
						tile = RoomTile::floor;
						parsed.station_markers.push_back(pos);
						break;
					case 'N':
						tile = RoomTile::floor;
						parsed.npc_markers.push_back(pos);
						break;
					default:
						return std::nullopt;
					}
					parsed.tiles[cell_index(pos)] = tile;
				}
			}

			if (parsed.doors.empty())
			{
				return std::nullopt;
			}

			int best_left_dist = 999;
			int best_right_dist = 999;
			int best_bottom_dist = 999;
			for (const GridPos d : parsed.doors)
			{
				if (d.x == 0)
				{
					const int dist = std::abs(d.y - 4);
					if (dist < best_left_dist)
					{
						best_left_dist = dist;
						parsed.door_left = d;
					}
				}
				if (d.x == overworld_room_width - 1)
				{
					const int dist = std::abs(d.y - 4);
					if (dist < best_right_dist)
					{
						best_right_dist = dist;
						parsed.door_right = d;
					}
				}
				if (d.y == overworld_room_height - 1)
				{
					const int dist = std::abs(d.x - 4);
					if (dist < best_bottom_dist)
					{
						best_bottom_dist = dist;
						parsed.door_bottom = d;
					}
				}
			}
			if (parsed.door_left.x < 0 && parsed.door_right.x < 0 && parsed.door_bottom.x < 0)
			{
				GridPos closest = parsed.doors.front();
				int best = manhattan_dist(closest, GridPos{ 4, overworld_room_height - 1 });
				for (const GridPos d : parsed.doors)
				{
					const int dist = manhattan_dist(d, GridPos{ 4, overworld_room_height - 1 });
					if (dist < best)
					{
						best = dist;
						closest = d;
					}
				}
				parsed.door_bottom = closest;
			}

			auto tile_open = [&parsed](GridPos p) noexcept -> bool
			{
				return in_room_bounds(p) && is_tile_walkable(parsed.tiles[cell_index(p)]);
			};
			auto tile_open_nondoor = [&parsed](GridPos p) noexcept -> bool
			{
				if (!in_room_bounds(p))
				{
					return false;
				}
				const RoomTile t = parsed.tiles[cell_index(p)];
				return t == RoomTile::floor || t == RoomTile::carpet;
			};

			bool spawn_set = false;
			if (parsed.door_bottom.x >= 0)
			{
				const GridPos above{ parsed.door_bottom.x, parsed.door_bottom.y - 1 };
				if (tile_open_nondoor(above))
				{
					parsed.spawn = above;
					spawn_set = true;
				}
			}
			if (!spawn_set && tile_open_nondoor(GridPos{ 4, 6 }))
			{
				parsed.spawn = GridPos{ 4, 6 };
				spawn_set = true;
			}
			if (!spawn_set)
			{
				const std::array<GridPos, 3> door_order = {{
					parsed.door_bottom,
					parsed.door_left,
					parsed.door_right,
				}};
				for (const GridPos d : door_order)
				{
					if (!in_room_bounds(d))
					{
						continue;
					}
					for (const GridPos delta : bfs_dirs)
					{
						const GridPos adj{ d.x + delta.x, d.y + delta.y };
						if (tile_open_nondoor(adj))
						{
							parsed.spawn = adj;
							spawn_set = true;
							break;
						}
					}
					if (spawn_set)
					{
						break;
					}
				}
			}
			if (!spawn_set)
			{
				for (const GridPos d : parsed.doors)
				{
					for (const GridPos delta : bfs_dirs)
					{
						const GridPos adj{ d.x + delta.x, d.y + delta.y };
						if (tile_open_nondoor(adj))
						{
							parsed.spawn = adj;
							spawn_set = true;
							break;
						}
					}
					if (spawn_set)
					{
						break;
					}
				}
			}
			if (!spawn_set)
			{
				for (int y = 0; y < overworld_room_height && !spawn_set; ++y)
				{
					for (int x = 0; x < overworld_room_width && !spawn_set; ++x)
					{
						const GridPos p{ x, y };
						if (parsed.tiles[cell_index(p)] == RoomTile::carpet)
						{
							parsed.spawn = p;
							spawn_set = true;
						}
					}
				}
			}
			if (!spawn_set)
			{
				for (int y = 0; y < overworld_room_height && !spawn_set; ++y)
				{
					for (int x = 0; x < overworld_room_width && !spawn_set; ++x)
					{
						const GridPos p{ x, y };
						if (tile_open(p))
						{
							parsed.spawn = p;
							spawn_set = true;
						}
					}
				}
			}
			if (!spawn_set)
			{
				parsed.spawn = parsed.doors.front();
			}

			return parsed;
		}

		bool has_visited_neighbor(
			const std::array<bool, tile_count>& visited,
			GridPos pos) noexcept
		{
			for (const GridPos delta : bfs_dirs)
			{
				const GridPos adj{ pos.x + delta.x, pos.y + delta.y };
				if (in_room_bounds(adj) && visited[cell_index(adj)])
				{
					return true;
				}
			}
			return false;
		}

		bool can_place_blocking_prop(const ClubRoom& room, GridPos pos) noexcept
		{
			if (!in_room_bounds(pos) || is_slot_reserved(room, pos))
			{
				return false;
			}
			if (!is_walkable(room, pos) || prop_at(room, pos) != nullptr)
			{
				return false;
			}

			// Verify via BFS from spawn that placing a blocker at `pos` keeps
			// all NPCs, doors, plinth, and the prop itself reachable.
			std::array<bool, tile_count> visited{};
			std::queue<GridPos> frontier;
			if (!in_room_bounds(room.spawn) || room.spawn == pos)
			{
				return false;
			}
			visited[cell_index(room.spawn)] = true;
			frontier.push(room.spawn);

			while (!frontier.empty())
			{
				const GridPos cur = frontier.front();
				frontier.pop();
				for (const GridPos delta : bfs_dirs)
				{
					const GridPos next{ cur.x + delta.x, cur.y + delta.y };
					if (!in_room_bounds(next) || next == pos)
					{
						continue;
					}
					const std::size_t idx = cell_index(next);
					if (visited[idx] || !is_walkable(room, next))
					{
						continue;
					}
					visited[idx] = true;
					frontier.push(next);
				}
			}

			if (!has_visited_neighbor(visited, pos))
			{
				return false;
			}
			for (const RoomNpcPlacement& npc : room.npcs)
			{
				if (!has_visited_neighbor(visited, npc.pos))
				{
					return false;
				}
			}
			if (in_room_bounds(room.plinth_pos) &&
				!has_visited_neighbor(visited, room.plinth_pos))
			{
				return false;
			}
			for (int y = 0; y < overworld_room_height; ++y)
			{
				for (int x = 0; x < overworld_room_width; ++x)
				{
					const GridPos p{ x, y };
					if (room.tiles[cell_index(p)] == RoomTile::door &&
						!visited[cell_index(p)] &&
						!has_visited_neighbor(visited, p))
					{
						return false;
					}
				}
			}
			return true;
		}

		bool has_prop_at(const ClubRoom& room, GridPos pos) noexcept
		{
			return prop_at(room, pos) != nullptr;
		}

		std::optional<GridPos> pick_blocking_prop_spot(
			const ClubRoom& room,
			const GridPos* preferred,
			std::size_t preferred_count) noexcept
		{
			for (std::size_t i = 0; i < preferred_count; ++i)
			{
				if (can_place_blocking_prop(room, preferred[i]))
				{
					return preferred[i];
				}
			}
			for (int y = 1; y < overworld_room_height - 1; ++y)
			{
				for (int x = 1; x < overworld_room_width - 1; ++x)
				{
					const GridPos p{ x, y };
					if (can_place_blocking_prop(room, p))
					{
						return p;
					}
				}
			}
			return std::nullopt;
		}

		void add_duel_table_props(ClubRoom& room)
		{
			for (int y = 0; y < overworld_room_height; ++y)
			{
				for (int x = 0; x < overworld_room_width; ++x)
				{
					const GridPos pos{ x, y };
					if (room.tiles[cell_index(pos)] == RoomTile::table)
					{
						room.props.push_back(RoomProp{
							RoomPropKind::duel_table,
							pos,
							"Duel Table",
							"A tabletop set for club matches.",
							true,
							true,
						});
					}
				}
			}
		}

		void add_wall_banner_props(
			ClubRoom& room,
			const std::string& title,
			const std::string& text)
		{
			const int center_x = in_room_bounds(room.plinth_pos) ? room.plinth_pos.x : 4;
			const std::array<GridPos, 2> spots = {{
				{ center_x - 1, 0 },
				{ center_x + 1, 0 },
			}};
			for (const GridPos pos : spots)
			{
				if (in_room_bounds(pos) &&
					room.tiles[cell_index(pos)] == RoomTile::wall &&
					!has_prop_at(room, pos))
				{
					room.props.push_back(RoomProp{
						RoomPropKind::banner,
						pos,
						title,
						text,
						false,
						true,
					});
				}
			}
		}

		std::string build_club_signpost_text(const world::ClubDef& club)
		{
			std::string text = club.name;
			if (!club.badge_name.empty())
			{
				text += " - Prize: " + club.badge_name;
			}
			if (club.required_badges > 0)
			{
				text += " (" + std::to_string(club.required_badges) + " badges req.)";
			}
			if (club.modifier != rules::DuelModifier::none)
			{
				const world::ModifierInfo& mod = world::modifier_info(club.modifier);
				text += " | Rules: " + mod.label;
			}
			return text;
		}
	}

	std::string_view to_string(RoomPropKind kind) noexcept
	{
		switch (kind)
		{
		case RoomPropKind::signpost: return "signpost";
		case RoomPropKind::rule_board: return "rule_board";
		case RoomPropKind::duel_table: return "duel_table";
		case RoomPropKind::bookshelf: return "bookshelf";
		case RoomPropKind::banner: return "banner";
		}
		return "signpost";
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

	const RoomProp* blocking_prop_at(const ClubRoom& room, GridPos pos) noexcept
	{
		for (const RoomProp& prop : room.props)
		{
			if (prop.pos == pos && prop.blocks_movement)
			{
				return &prop;
			}
		}
		return nullptr;
	}

	const RoomProp* prop_at(const ClubRoom& room, GridPos pos) noexcept
	{
		const RoomProp* fallback = nullptr;
		for (const RoomProp& prop : room.props)
		{
			if (prop.pos != pos)
			{
				continue;
			}
			if (prop.blocks_movement)
			{
				return &prop;
			}
			if (fallback == nullptr || (!fallback->inspectable && prop.inspectable))
			{
				fallback = &prop;
			}
		}
		return fallback;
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
		if (blocking_prop_at(room, pos) != nullptr)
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
		if (manhattan_dist(target, from) == 1)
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
		init_default_room_tiles(room);

		if (club_index >= pack.clubs.size())
		{
			add_duel_table_props(room);
			return room;
		}

		const world::ClubDef& club = pack.clubs[club_index];
		std::vector<GridPos> custom_station_markers;
		std::vector<CandidateSlot> explicit_slots;

		if (club.room.has_value())
		{
			room.floor_tile_key = club.room->floor_tile_key;
			room.table_tile_key = club.room->table_tile_key;

			std::vector<GridPos> grid_npc_markers;
			if (!club.room->grid.empty())
			{
				if (std::optional<ParsedCustomGrid> custom = parse_custom_grid(*club.room);
					custom.has_value())
				{
					room.has_custom_layout = true;
					room.tiles = custom->tiles;
					room.plinth_pos = custom->plinth_pos;
					room.door_left = custom->door_left;
					room.door_right = custom->door_right;
					room.door_bottom = custom->door_bottom;
					room.spawn = custom->spawn;
					grid_npc_markers = std::move(custom->npc_markers);
					custom_station_markers = std::move(custom->station_markers);
				}
			}

			for (const world::RoomNpcSlotDef& slot : club.room->npc_slots)
			{
				const GridPos pos{ slot.x, slot.y };
				if (in_room_bounds(pos))
				{
					explicit_slots.push_back(CandidateSlot{ pos, to_game_facing(slot.facing) });
				}
			}
			for (const GridPos marker : grid_npc_markers)
			{
				const bool duplicate = std::any_of(
					explicit_slots.begin(),
					explicit_slots.end(),
					[marker](const CandidateSlot& existing) { return existing.pos == marker; });
				if (!duplicate)
				{
					const FacingDir facing = direction_between(marker, room.spawn, FacingDir::down);
					explicit_slots.push_back(CandidateSlot{ marker, facing });
				}
			}
		}

		room.club_unlocked = world::is_club_unlocked(save, pack, club.id);
		room.badge_earned = world::has_club_badge(save, club.id);
		room.is_champion = club.is_champion;

		// Identify the featured leader/champion NPC for the plinth dais (or first custom slot).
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

		std::size_t explicit_cursor = 0;
		std::size_t member_cursor = 0;

		auto claim_next_slot = [&](bool prefer_dais) -> std::optional<CandidateSlot>
		{
			while (explicit_cursor < explicit_slots.size())
			{
				const CandidateSlot slot = explicit_slots[explicit_cursor++];
				if (!is_core_reserved(room, slot.pos) && is_walkable(room, slot.pos))
				{
					return slot;
				}
			}
			if (prefer_dais && !room.has_custom_layout)
			{
				const GridPos dais{ 4, 2 };
				if (!is_core_reserved(room, dais) && is_walkable(room, dais))
				{
					return CandidateSlot{ dais, FacingDir::down };
				}
			}
			while (member_cursor < member_slots.size())
			{
				const CandidateSlot slot = member_slots[member_cursor++];
				if (!is_slot_reserved(room, slot.pos) && is_walkable(room, slot.pos))
				{
					return slot;
				}
			}
			for (int y = 1; y < overworld_room_height - 1; ++y)
			{
				for (int x = 1; x < overworld_room_width - 1; ++x)
				{
					const GridPos pos{ x, y };
					if (!is_slot_reserved(room, pos) && is_walkable(room, pos))
					{
						return CandidateSlot{ pos, FacingDir::down };
					}
				}
			}
			for (int y = 0; y < overworld_room_height; ++y)
			{
				for (int x = 0; x < overworld_room_width; ++x)
				{
					const GridPos pos{ x, y };
					if (!is_core_reserved(room, pos) && is_walkable(room, pos))
					{
						return CandidateSlot{ pos, FacingDir::down };
					}
				}
			}
			return std::nullopt;
		};

		if (boss_index.has_value())
		{
			if (const std::optional<CandidateSlot> slot = claim_next_slot(true);
				slot.has_value())
			{
				room.npcs.push_back(make_placement(*boss_index, slot->pos, slot->facing));
			}
		}

		for (std::size_t i = 0; i < club.npcs.size(); ++i)
		{
			if (boss_index.has_value() && i == *boss_index)
			{
				continue;
			}
			if (const std::optional<CandidateSlot> slot = claim_next_slot(false);
				slot.has_value())
			{
				room.npcs.push_back(make_placement(i, slot->pos, slot->facing));
			}
		}

		// Dynamically place active recurring rival stages for this club.
		const auto active_rivals = world::active_rival_stages_in_club(save, pack, club.id);
		for (std::size_t ri = 0; ri < active_rivals.size(); ++ri)
		{
			const auto& [arc, stage] = active_rivals[ri];
			if (arc == nullptr || stage == nullptr)
			{
				continue;
			}
			const std::optional<CandidateSlot> slot = claim_next_slot(false);
			if (!slot.has_value())
			{
				break;
			}
			RoomNpcPlacement rival;
			rival.npc_index = club.npcs.size() + ri;
			rival.pos = slot->pos;
			rival.facing = slot->facing;
			rival.role = world::NpcRole::rival;
			rival.unlocked = room.club_unlocked;
			rival.is_rival = true;
			rival.rival_id = arc->id;
			rival.rival_stage_index = stage->stage_index;
			if (const auto it = save.rival_stage_progress.find(arc->id);
				it != save.rival_stage_progress.end())
			{
				rival.defeated = it->second.highest_stage_won >= stage->stage_index;
			}
			room.npcs.push_back(std::move(rival));
		}

		// 1. Regulation duel tables overlay every RoomTile::table cell.
		add_duel_table_props(room);

		// 2. Wall-mounted club banners flanking the badge plinth.
		const std::string banner_title = club.badge_name.empty() ? club.name : club.badge_name;
		add_wall_banner_props(room, banner_title, club.name + " banner.");

		// 3. Auto-place inspectable rule board in modifier clubs.
		if (club.modifier != rules::DuelModifier::none)
		{
			const world::ModifierInfo& mod = world::modifier_info(club.modifier);
			const std::string title = mod.label + " Rules";
			const std::string text = "[" + mod.short_tag + "] " + mod.description;

			if (const std::optional<GridPos> pos =
				pick_blocking_prop_spot(room, rule_board_slots.data(), rule_board_slots.size());
				pos.has_value())
			{
				room.props.push_back(RoomProp{
					RoomPropKind::rule_board,
					*pos,
					title,
					text,
					true,
					true,
				});
			}
			else
			{
				// Ultra-cramped custom grid fallback: keep rule board inspectable without blocking paths.
				bool placed = false;
				for (int y = 0; y < overworld_room_height && !placed; ++y)
				{
					for (int x = 0; x < overworld_room_width && !placed; ++x)
					{
						const GridPos p{ x, y };
						if (!is_core_reserved(room, p) &&
							is_tile_walkable(room.tiles[cell_index(p)]) &&
							npc_at(room, p) == nullptr &&
							!has_prop_at(room, p))
						{
							room.props.push_back(RoomProp{
								RoomPropKind::rule_board,
								p,
								title,
								text,
								false,
								true,
							});
							placed = true;
						}
					}
				}
			}
		}

		// 4. Signpost props on custom 'S' tiles, or a single entrance signpost.
		const std::string sign_text = build_club_signpost_text(club);
		if (!custom_station_markers.empty())
		{
			for (const GridPos marker : custom_station_markers)
			{
				if (npc_at(room, marker) != nullptr || has_prop_at(room, marker))
				{
					continue;
				}
				const bool blocks = can_place_blocking_prop(room, marker);
				room.props.push_back(RoomProp{
					RoomPropKind::signpost,
					marker,
					club.name,
					sign_text,
					blocks,
					true,
				});
			}
		}
		else
		{
			for (const GridPos pos : signpost_slots)
			{
				if (can_place_blocking_prop(room, pos))
				{
					room.props.push_back(RoomProp{
						RoomPropKind::signpost,
						pos,
						club.name,
						sign_text,
						true,
						true,
					});
					break;
				}
			}
		}

		// 5. Bookshelf prop on a spare back corner (or wall-recessed fallback).
		bool shelf_placed = false;
		for (const GridPos pos : bookshelf_slots)
		{
			if (tile_at(room, pos) == RoomTile::floor && can_place_blocking_prop(room, pos))
			{
				room.props.push_back(RoomProp{
					RoomPropKind::bookshelf,
					pos,
					"Club Archive",
					"Rulebooks, strategy notes, and match logs.",
					true,
					true,
				});
				shelf_placed = true;
				break;
			}
		}
		if (!shelf_placed)
		{
			const std::array<GridPos, 2> wall_shelves = {{ { 1, 0 }, { 7, 0 } }};
			for (const GridPos pos : wall_shelves)
			{
				if (tile_at(room, pos) == RoomTile::wall && !has_prop_at(room, pos))
				{
					room.props.push_back(RoomProp{
						RoomPropKind::bookshelf,
						pos,
						"Club Archive",
						"Rulebooks, strategy notes, and match logs.",
						false,
						true,
					});
					break;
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

		// Wall-recessed decorative props keep all 9 hub stations and BFS lanes clear.
		add_wall_banner_props(room, "Club Hub", "Central lounge for duelists.");
		room.props.push_back(RoomProp{
			RoomPropKind::bookshelf,
			GridPos{ 1, 0 },
			"Strategy Shelf",
			"Guides on curve, blocking, and deckbuilding.",
			false,
			true,
		});
		room.props.push_back(RoomProp{
			RoomPropKind::bookshelf,
			GridPos{ 7, 0 },
			"Club Records",
			"Past cup brackets and puzzle solutions.",
			false,
			true,
		});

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
		}
		else
		{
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
		}

		// Optional pack-authored RoomLayoutDef color overrides (RRGGBB/RRGGBBAA without '#').
		if (club.room.has_value())
		{
			if (!club.room->theme_hex.empty())
			{
				if (const auto custom_theme = labrador::colour_from_hex(club.room->theme_hex);
					custom_theme.has_value())
				{
					theme.accent = *custom_theme;
					theme.wall_base = mix_colour(palette.panel, *custom_theme, 0.18f);
					theme.wall_trim = mix_colour(palette.border, *custom_theme, 0.30f);
					theme.floor_light = mix_colour(theme.floor_light, *custom_theme, 0.16f);
					theme.floor_dark = mix_colour(theme.floor_dark, *custom_theme, 0.14f);
					theme.carpet_main = mix_colour(*custom_theme, palette.bg, 0.40f);
					theme.carpet_trim = mix_colour(palette.accent, *custom_theme, 0.25f);
				}
			}
			if (!club.room->carpet_hex.empty())
			{
				if (const auto custom_carpet = labrador::colour_from_hex(club.room->carpet_hex);
					custom_carpet.has_value())
				{
					theme.carpet_main = *custom_carpet;
					theme.carpet_trim = mix_colour(palette.accent, *custom_carpet, 0.30f);
				}
			}
			if (!club.room->felt_hex.empty())
			{
				if (const auto custom_felt = labrador::colour_from_hex(club.room->felt_hex);
					custom_felt.has_value())
				{
					theme.table_felt = *custom_felt;
				}
			}
		}

		return theme;
	}
}
