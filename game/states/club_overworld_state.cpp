#include "game/states/club_overworld_state.h"

#include "engine/core/state_context.h"
#include "engine/math/rectanglef.h"
#include "engine/render/render_resources.h"
#include "game/states/booster_open_state.h"
#include "game/states/bounty_board_state.h"
#include "game/states/card_gallery_state.h"
#include "game/states/club_hall_state.h"
#include "game/states/deck_builder_state.h"
#include "game/states/duel_state.h"
#include "game/states/limited_state.h"
#include "game/states/puzzle_state.h"
#include "game/states/settings_state.h"
#include "game/states/shop_state.h"
#include "game/states/skirmish_state.h"
#include "game/states/title_state.h"
#include "game/states/tournament_state.h"
#include "game/states/profile_state.h"
#include "game/states/victory_state.h"
#include "world/campaign.h"
#include "world/club.h"
#include "world/modifiers.h"
#include "world/pack.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace manaclub::game
{
	namespace
	{
		constexpr float step_duration_sec = 0.14f;
		constexpr float room_height_px =
			static_cast<float>(overworld_room_height) * overworld_tile_px; // 256px

		// Top HUD bar sits neatly over row 0 (top wall, y=0..32).
		const labrador::RectangleF hud_bar_rect(0.0f, 0.0f, logical_width, 32.0f);
		const labrador::RectangleF hud_prev_btn(0.0f, 0.0f, 32.0f, 32.0f);
		const labrador::RectangleF hud_next_btn(256.0f, 0.0f, 32.0f, 32.0f);
		const labrador::RectangleF hud_badge_rect(35.0f, 5.0f, 22.0f, 22.0f);

		// Bottom half (y=256..512): deck strip + handheld controls + 5-button nav dock.
		const labrador::RectangleF deck_strip_full_rect(8.0f, 260.0f, 272.0f, 36.0f);
		const labrador::RectangleF deck_strip_short_rect(8.0f, 260.0f, 178.0f, 36.0f);
		const labrador::RectangleF free_pack_btn(192.0f, 260.0f, 88.0f, 36.0f);

		const labrador::RectangleF controls_panel_rect(8.0f, 302.0f, 272.0f, 150.0f);

		// Virtual D-pad (each directional button is 40x40px).
		const labrador::RectangleF dpad_up_btn(54.0f, 315.0f, 40.0f, 40.0f);
		const labrador::RectangleF dpad_left_btn(14.0f, 355.0f, 40.0f, 40.0f);
		const labrador::RectangleF dpad_center_rect(54.0f, 355.0f, 40.0f, 40.0f);
		const labrador::RectangleF dpad_right_btn(94.0f, 355.0f, 40.0f, 40.0f);
		const labrador::RectangleF dpad_down_btn(54.0f, 395.0f, 40.0f, 40.0f);

		// Action buttons (A/B diagonal Game Boy layout).
		const labrador::RectangleF btn_a_rect(212.0f, 342.0f, 56.0f, 56.0f);
		const labrador::RectangleF btn_b_rect(152.0f, 376.0f, 52.0f, 48.0f);

		// Hub quick-access pills positioned cleanly above A/B.
		const labrador::RectangleF hub_limited_pill(140.0f, 306.0f, 64.0f, 16.0f);
		const labrador::RectangleF hub_puzzles_pill(208.0f, 306.0f, 64.0f, 16.0f);
		const labrador::RectangleF hub_bounties_pill(140.0f, 324.0f, 64.0f, 16.0f);
		const labrador::RectangleF hub_skirmish_pill(208.0f, 324.0f, 64.0f, 16.0f);

		// Bottom 5-button nav dock (matches ClubHallState).
		const labrador::RectangleF nav_list_btn(8.0f, 458.0f, 52.0f, 48.0f);
		const labrador::RectangleF nav_decks_btn(63.0f, 458.0f, 52.0f, 48.0f);
		const labrador::RectangleF nav_shop_btn(118.0f, 458.0f, 52.0f, 48.0f);
		const labrador::RectangleF nav_cards_btn(173.0f, 458.0f, 52.0f, 48.0f);
		const labrador::RectangleF nav_menu_btn(228.0f, 458.0f, 52.0f, 48.0f);

		// Dialogue Mode layout (replaces bottom half y=256..512).
		const labrador::RectangleF dlg_panel_rect(8.0f, 262.0f, 272.0f, 242.0f);
		const labrador::RectangleF dlg_portrait_rect(16.0f, 270.0f, 64.0f, 64.0f);
		const labrador::RectangleF dlg_speech_rect(16.0f, 340.0f, 256.0f, 78.0f);
		const labrador::RectangleF dlg_duel_btn(16.0f, 454.0f, 124.0f, 42.0f);
		const labrador::RectangleF dlg_rematch_btn(16.0f, 422.0f, 124.0f, 26.0f);
		const labrador::RectangleF dlg_close_btn(148.0f, 454.0f, 124.0f, 42.0f);

		const char* facing_key_name(FacingDir dir) noexcept
		{
			switch (dir)
			{
			case FacingDir::down: return "down";
			case FacingDir::up: return "up";
			case FacingDir::left: return "left";
			case FacingDir::right: return "right";
			}
			return "down";
		}

		const char* station_sprite_key(RoomStationKind kind) noexcept
		{
			switch (kind)
			{
			case RoomStationKind::shop: return "station_shop";
			case RoomStationKind::deck_pc: return "station_deck";
			case RoomStationKind::tournament: return "station_tournament";
			case RoomStationKind::trophy_plinth: return "station_trophy";
			case RoomStationKind::club_directory: return "station_directory";
			case RoomStationKind::limited: return "station_limited";
			case RoomStationKind::puzzles: return "station_puzzles";
			case RoomStationKind::bounties: return "station_bounties";
			case RoomStationKind::skirmish: return "station_skirmish";
			}
			return "station_shop";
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

		const char* role_label(world::NpcRole role) noexcept
		{
			switch (role)
			{
			case world::NpcRole::member: return "MEMBER";
			case world::NpcRole::leader: return "LEADER";
			case world::NpcRole::champion: return "CHAMPION";
			}
			return "MEMBER";
		}

		void draw_role_pill(
			labrador::DrawList& list,
			const labrador::RenderResources& resources,
			labrador::FontHandle small_font,
			const labrador::RectangleF& rect,
			world::NpcRole role,
			const PaletteColours& palette,
			bool dimmed)
		{
			labrador::Colour border = palette.border;
			labrador::Colour fill = palette.panel_alt;
			labrador::Colour ink = palette.text_muted;

			if (!dimmed)
			{
				if (role == world::NpcRole::champion)
				{
					border = palette.text;
					fill = palette.accent;
					ink = contrasting_ink(fill);
				}
				else if (role == world::NpcRole::leader)
				{
					border = palette.accent;
					fill = palette.danger;
					ink = contrasting_ink(fill);
				}
			}

			draw_panel(list, rect, border, fill, 1.0f);
			draw_centered_text(list, resources, small_font, rect, role_label(role), ink);
		}

		std::string badge_unlock_message(int required_badges)
		{
			return "Earn " + std::to_string(required_badges) +
				(required_badges == 1 ? " badge" : " badges") + " to unlock";
		}

		std::vector<world::DeckEntry> active_deck_entries(
			const world::CampaignSave& save,
			const world::PackData& pack)
		{
			if (save.active_deck_slot >= 0 &&
				static_cast<std::size_t>(save.active_deck_slot) < save.custom_decks.size())
			{
				return save.custom_decks[static_cast<std::size_t>(save.active_deck_slot)].entries;
			}
			std::map<std::string, int> counts;
			const std::vector<std::string> cards = world::resolve_active_player_deck(save, pack);
			for (const std::string& cid : cards)
			{
				++counts[cid];
			}
			std::vector<world::DeckEntry> entries;
			entries.reserve(counts.size());
			for (const auto& [cid, count] : counts)
			{
				entries.push_back(world::DeckEntry{ cid, count });
			}
			return entries;
		}

		labrador::RectangleF tile_rect(int tx, int ty) noexcept
		{
			return labrador::RectangleF(
				static_cast<float>(tx) * overworld_tile_px,
				static_cast<float>(ty) * overworld_tile_px,
				overworld_tile_px,
				overworld_tile_px);
		}

		void draw_corner_brackets(
			labrador::DrawList& list,
			const labrador::RectangleF& rect,
			const labrador::Colour& colour,
			float arm = 6.0f,
			float thick = 2.0f)
		{
			const float x0 = rect.x;
			const float y0 = rect.y;
			const float x1 = rect.x + rect.width;
			const float y1 = rect.y + rect.height;

			list.draw_rect(labrador::RectangleF(x0, y0, arm, thick), colour);
			list.draw_rect(labrador::RectangleF(x0, y0, thick, arm), colour);

			list.draw_rect(labrador::RectangleF(x1 - arm, y0, arm, thick), colour);
			list.draw_rect(labrador::RectangleF(x1 - thick, y0, thick, arm), colour);

			list.draw_rect(labrador::RectangleF(x0, y1 - thick, arm, thick), colour);
			list.draw_rect(labrador::RectangleF(x0, y1 - arm, thick, arm), colour);

			list.draw_rect(labrador::RectangleF(x1 - arm, y1 - thick, arm, thick), colour);
			list.draw_rect(labrador::RectangleF(x1 - thick, y1 - arm, thick, arm), colour);
		}

		void draw_wall_tile(
			labrador::DrawList& list,
			const labrador::RectangleF& r,
			int tx,
			int ty,
			const ClubRoomTheme& theme,
			const ClubRoom& room)
		{
			const labrador::Colour dark_mortar = mix_colour(theme.wall_base, labrador::Colour::black, 0.35f);
			const labrador::Colour brick_alt = mix_colour(theme.wall_base, labrador::Colour::white, 0.06f);
			list.draw_rect(r, dark_mortar);

			// Crisp 2x brick courses (16x8 logical bricks).
			for (int row = 0; row < 4; ++row)
			{
				const float by = r.y + static_cast<float>(row) * 8.0f;
				const float offset = (row % 2 == 0) ? 0.0f : 8.0f;
				for (int bx_i = -1; bx_i < 3; ++bx_i)
				{
					const float raw_x = r.x + offset + static_cast<float>(bx_i) * 16.0f + 1.0f;
					const float x0 = std::max(r.x + 1.0f, raw_x);
					const float x1 = std::min(r.x + r.width - 1.0f, raw_x + 14.0f);
					if (x1 > x0)
					{
						const bool alt = ((tx + ty + row + bx_i) & 1) == 0;
						list.draw_rect(
							labrador::RectangleF(x0, by + 1.0f, x1 - x0, 6.0f),
							alt ? theme.wall_base : brick_alt);
					}
				}
			}

			// Inner baseboard / trim where wall borders floor.
			if (ty == 0)
			{
				list.draw_rect(labrador::RectangleF(r.x, r.y + 28.0f, r.width, 4.0f), theme.wall_trim);
			}
			else if (ty == overworld_room_height - 1)
			{
				list.draw_rect(labrador::RectangleF(r.x, r.y, r.width, 4.0f), theme.wall_trim);
			}
			if (tx == 0 && ty > 0 && ty < overworld_room_height - 1)
			{
				list.draw_rect(labrador::RectangleF(r.x + 28.0f, r.y, 4.0f, r.height), theme.wall_trim);
			}
			if (tx == overworld_room_width - 1 && ty > 0 && ty < overworld_room_height - 1)
			{
				list.draw_rect(labrador::RectangleF(r.x, r.y, 4.0f, r.height), theme.wall_trim);
			}
			(void)room;
		}

		void draw_floor_tile(
			labrador::DrawList& list,
			const labrador::RectangleF& r,
			int tx,
			int ty,
			const ClubRoomTheme& theme)
		{
			const bool light_tile = ((tx + ty) & 1) == 0;
			const labrador::Colour base = light_tile ? theme.floor_light : theme.floor_dark;
			const labrador::Colour speck = mix_colour(base, labrador::Colour::black, 0.14f);
			const labrador::Colour sheen = mix_colour(base, labrador::Colour::white, 0.08f);

			list.draw_rect(r, base);
			// 2x pixel bevel + subtle checkered 16x16 sub-tiles.
			list.draw_rect(labrador::RectangleF(r.x, r.y, 32.0f, 2.0f), sheen);
			list.draw_rect(labrador::RectangleF(r.x, r.y + 16.0f, 32.0f, 2.0f), speck);
			list.draw_rect(labrador::RectangleF(r.x + 16.0f, r.y, 2.0f, 32.0f), speck);
			list.draw_rect(labrador::RectangleF(r.x + 4.0f, r.y + 6.0f, 4.0f, 2.0f), speck);
			list.draw_rect(labrador::RectangleF(r.x + 22.0f, r.y + 22.0f, 4.0f, 2.0f), sheen);
		}

		void draw_carpet_tile(
			labrador::DrawList& list,
			const labrador::RectangleF& r,
			int tx,
			int ty,
			const ClubRoom& room,
			const ClubRoomTheme& theme)
		{
			list.draw_rect(r, theme.carpet_main);
			const labrador::Colour inner = mix_colour(theme.carpet_main, labrador::Colour::white, 0.12f);
			list.draw_rect(labrador::RectangleF(r.x + 4.0f, r.y + 4.0f, 24.0f, 24.0f), inner);

			// Gold/accent woven diamond motif.
			const std::array<labrador::Vector2F, 4> diamond = {{
				labrador::Vector2F(r.x + 16.0f, r.y + 10.0f),
				labrador::Vector2F(r.x + 22.0f, r.y + 16.0f),
				labrador::Vector2F(r.x + 16.0f, r.y + 22.0f),
				labrador::Vector2F(r.x + 10.0f, r.y + 16.0f),
			}};
			list.draw_polygon(diamond, theme.carpet_trim.premultiplied(0.55f));
			list.draw_rect(labrador::RectangleF(r.x + 14.0f, r.y + 14.0f, 4.0f, 4.0f), theme.carpet_main);

			// Draw border trim only on outer carpet edges.
			const auto is_carpet_like = [&](int nx, int ny) noexcept
			{
				const RoomTile t = tile_at(room, GridPos{ nx, ny });
				return t == RoomTile::carpet || t == RoomTile::door || t == RoomTile::plinth;
			};
			if (!is_carpet_like(tx, ty - 1))
			{
				list.draw_rect(labrador::RectangleF(r.x, r.y, 32.0f, 3.0f), theme.carpet_trim);
			}
			if (!is_carpet_like(tx, ty + 1))
			{
				list.draw_rect(labrador::RectangleF(r.x, r.y + 29.0f, 32.0f, 3.0f), theme.carpet_trim);
			}
			if (!is_carpet_like(tx - 1, ty))
			{
				list.draw_rect(labrador::RectangleF(r.x, r.y, 3.0f, 32.0f), theme.carpet_trim);
			}
			if (!is_carpet_like(tx + 1, ty))
			{
				list.draw_rect(labrador::RectangleF(r.x + 29.0f, r.y, 3.0f, 32.0f), theme.carpet_trim);
			}
		}

		void draw_table_tile(
			labrador::DrawList& list,
			const labrador::RectangleF& r,
			int tx,
			int ty,
			const ClubRoomTheme& theme)
		{
			draw_floor_tile(list, r, tx, ty, theme);

			// Ground shadow under duel table.
			list.draw_rect(labrador::RectangleF(r.x + 2.0f, r.y + 24.0f, 28.0f, 6.0f),
				labrador::Colour::black.premultiplied(0.38f));

			// Wooden legs.
			const labrador::Colour wood_dark = mix_colour(theme.table_wood, labrador::Colour::black, 0.35f);
			list.draw_rect(labrador::RectangleF(r.x + 4.0f, r.y + 20.0f, 4.0f, 8.0f), wood_dark);
			list.draw_rect(labrador::RectangleF(r.x + 24.0f, r.y + 20.0f, 4.0f, 8.0f), wood_dark);

			// Tabletop frame & felt playmat.
			list.draw_rect(labrador::RectangleF(r.x + 2.0f, r.y + 4.0f, 28.0f, 18.0f), wood_dark);
			list.draw_rect(labrador::RectangleF(r.x + 4.0f, r.y + 6.0f, 24.0f, 14.0f), theme.table_wood);
			list.draw_rect(labrador::RectangleF(r.x + 6.0f, r.y + 8.0f, 20.0f, 10.0f), theme.table_felt);

			// Tiny deck boxes / duel zone divider line on felt.
			list.draw_rect(labrador::RectangleF(r.x + 15.0f, r.y + 8.0f, 2.0f, 10.0f),
				labrador::Colour(236, 232, 218).premultiplied(0.45f));
			list.draw_rect(labrador::RectangleF(r.x + 8.0f, r.y + 10.0f, 4.0f, 6.0f),
				labrador::Colour(236, 224, 188));
			list.draw_rect(labrador::RectangleF(r.x + 20.0f, r.y + 10.0f, 4.0f, 6.0f),
				labrador::Colour(214, 184, 118));
		}

		void draw_plinth_tile(
			labrador::DrawList& list,
			const labrador::RenderResources& resources,
			labrador::FontHandle small_font,
			const PackAssets* assets,
			std::string_view badge_key,
			const labrador::RectangleF& r,
			int tx,
			int ty,
			const ClubRoom& room,
			const ClubRoomTheme& theme,
			const PaletteColours& palette,
			float anim_time)
		{
			draw_floor_tile(list, r, tx, ty, theme);

			// Pedestal shadow & stepped stone column.
			list.draw_rect(labrador::RectangleF(r.x + 4.0f, r.y + 24.0f, 24.0f, 6.0f),
				labrador::Colour::black.premultiplied(0.42f));
			const labrador::Colour stone_dark = mix_colour(palette.border, labrador::Colour::black, 0.35f);
			const labrador::Colour stone_top = mix_colour(palette.border, labrador::Colour::white, 0.25f);
			list.draw_rect(labrador::RectangleF(r.x + 4.0f, r.y + 20.0f, 24.0f, 8.0f), stone_dark);
			list.draw_rect(labrador::RectangleF(r.x + 6.0f, r.y + 14.0f, 20.0f, 8.0f), palette.border);
			list.draw_rect(labrador::RectangleF(r.x + 4.0f, r.y + 10.0f, 24.0f, 6.0f), stone_top);

			// Earned aura pulse behind badge.
			if (room.badge_earned && room.club_unlocked)
			{
				const float pulse = 0.5f + 0.5f * std::sin(anim_time * 3.8f);
				list.draw_rect(labrador::RectangleF(r.x + 6.0f, r.y - 2.0f, 20.0f, 20.0f),
					palette.accent.premultiplied(0.18f + 0.22f * pulse));
			}

			draw_badge_box(
				list,
				resources,
				small_font,
				assets,
				badge_key,
				labrador::RectangleF(r.x + 7.0f, r.y - 1.0f, 18.0f, 18.0f),
				palette,
				room.badge_earned,
				!room.club_unlocked);
		}

		void draw_door_tile(
			labrador::DrawList& list,
			const labrador::RenderResources& resources,
			labrador::FontHandle small_font,
			const labrador::RectangleF& r,
			GridPos pos,
			const ClubRoom& room,
			const ClubRoomTheme& theme,
			const PaletteColours& palette,
			bool has_multiple_clubs,
			float anim_time)
		{
			// Dark archway recess with trim pillars and threshold carpet mat.
			list.draw_rect(r, labrador::Colour(14, 16, 24));
			const labrador::Colour frame = theme.wall_trim;
			const float pulse = 0.5f + 0.5f * std::sin(anim_time * 3.0f);
			const labrador::Colour chevron_col = palette.accent.premultiplied(0.65f + 0.35f * pulse);

			if (pos == room.door_left)
			{
				list.draw_rect(labrador::RectangleF(r.x, r.y, 32.0f, 4.0f), frame);
				list.draw_rect(labrador::RectangleF(r.x, r.y + 28.0f, 32.0f, 4.0f), frame);
				list.draw_rect(labrador::RectangleF(r.x + 22.0f, r.y + 4.0f, 10.0f, 24.0f),
					theme.carpet_main.premultiplied(0.85f));
				if (has_multiple_clubs)
				{
					draw_centered_text(list, resources, small_font, r, "<", chevron_col);
				}
			}
			else if (pos == room.door_right)
			{
				list.draw_rect(labrador::RectangleF(r.x, r.y, 32.0f, 4.0f), frame);
				list.draw_rect(labrador::RectangleF(r.x, r.y + 28.0f, 32.0f, 4.0f), frame);
				list.draw_rect(labrador::RectangleF(r.x, r.y + 4.0f, 10.0f, 24.0f),
					theme.carpet_main.premultiplied(0.85f));
				if (has_multiple_clubs)
				{
					draw_centered_text(list, resources, small_font, r, ">", chevron_col);
				}
			}
			else
			{
				// Bottom club-list exit archway.
				list.draw_rect(labrador::RectangleF(r.x, r.y, 4.0f, 32.0f), frame);
				list.draw_rect(labrador::RectangleF(r.x + 28.0f, r.y, 4.0f, 32.0f), frame);
				list.draw_rect(labrador::RectangleF(r.x + 4.0f, r.y, 24.0f, 10.0f),
					theme.carpet_main.premultiplied(0.85f));
				draw_centered_text(list, resources, small_font, r, "v", chevron_col);
			}
		}

		// Draws a crisp 2x-pixel RPG character sprite (2px logical blocks) centered in tile.
		void draw_character_sprite(
			labrador::DrawList& list,
			float tile_x,
			float tile_y,
			FacingDir facing,
			const labrador::Colour& hair_colour,
			const labrador::Colour& skin_colour,
			const labrador::Colour& coat_colour,
			const labrador::Colour& trim_colour,
			bool has_cape,
			bool has_crown,
			bool dimmed,
			bool walking,
			float anim_time)
		{
			const float bob = walking
				? -std::fabs(std::sin(anim_time * 18.0f)) * 2.0f
				: (std::sin(anim_time * 3.0f) > 0.35f ? -1.0f : 0.0f);
			const float stride = walking ? std::sin(anim_time * 18.0f) * 2.0f : 0.0f;

			const float ox = std::floor(tile_x + 4.0f);
			const float oy = std::floor(tile_y + 2.0f + bob);
			const float sx = tile_x + 6.0f;
			const float sy = tile_y + 25.0f;

			const labrador::Colour outline = labrador::Colour(14, 14, 22);
			const labrador::Colour boot_col = dimmed
				? labrador::Colour(42, 46, 56)
				: labrador::Colour(46, 36, 34);
			const labrador::Colour hair = dimmed ? mix_colour(hair_colour, outline, 0.55f) : hair_colour;
			const labrador::Colour skin = dimmed ? mix_colour(skin_colour, outline, 0.45f) : skin_colour;
			const labrador::Colour coat = dimmed ? mix_colour(coat_colour, outline, 0.55f) : coat_colour;
			const labrador::Colour trim = dimmed ? mix_colour(trim_colour, outline, 0.55f) : trim_colour;

			// Ground contact shadow.
			list.draw_rect(labrador::RectangleF(sx, sy, 20.0f, 5.0f),
				labrador::Colour::black.premultiplied(0.42f));

			// Optional flowing cape behind torso (leader / champion).
			if (has_cape)
			{
				const float cape_sway = walking ? stride * 0.5f : 0.0f;
				list.draw_rect(labrador::RectangleF(ox + 2.0f + cape_sway, oy + 14.0f, 20.0f, 12.0f),
					mix_colour(trim, outline, 0.25f));
			}

			// Feet / stride boots.
			const float left_foot_y = oy + 24.0f + (stride > 0.0f ? -1.0f : 1.0f) * (walking ? 1.0f : 0.0f);
			const float right_foot_y = oy + 24.0f + (stride < 0.0f ? -1.0f : 1.0f) * (walking ? 1.0f : 0.0f);
			list.draw_rect(labrador::RectangleF(ox + 6.0f, left_foot_y, 5.0f, 4.0f), boot_col);
			list.draw_rect(labrador::RectangleF(ox + 13.0f, right_foot_y, 5.0f, 4.0f), boot_col);

			// Torso / coat outline + body.
			list.draw_rect(labrador::RectangleF(ox + 4.0f, oy + 13.0f, 16.0f, 12.0f), outline);
			list.draw_rect(labrador::RectangleF(ox + 6.0f, oy + 15.0f, 12.0f, 9.0f), coat);
			// Collar / trim stripe.
			list.draw_rect(labrador::RectangleF(ox + 6.0f, oy + 15.0f, 12.0f, 2.0f), trim);
			if (facing != FacingDir::up)
			{
				list.draw_rect(labrador::RectangleF(ox + 10.0f, oy + 17.0f, 4.0f, 7.0f), trim);
			}

			// Arms.
			list.draw_rect(labrador::RectangleF(ox + 2.0f, oy + 15.0f, 4.0f, 7.0f), coat);
			list.draw_rect(labrador::RectangleF(ox + 18.0f, oy + 15.0f, 4.0f, 7.0f), coat);
			list.draw_rect(labrador::RectangleF(ox + 2.0f, oy + 21.0f, 4.0f, 2.0f), skin);
			list.draw_rect(labrador::RectangleF(ox + 18.0f, oy + 21.0f, 4.0f, 2.0f), skin);

			// Head outline & base.
			list.draw_rect(labrador::RectangleF(ox + 4.0f, oy + 2.0f, 16.0f, 13.0f), outline);
			list.draw_rect(labrador::RectangleF(ox + 6.0f, oy + 4.0f, 12.0f, 9.0f), skin);

			// Hair & facing-specific features.
			if (facing == FacingDir::up)
			{
				list.draw_rect(labrador::RectangleF(ox + 5.0f, oy + 3.0f, 14.0f, 10.0f), hair);
				list.draw_rect(labrador::RectangleF(ox + 7.0f, oy + 5.0f, 10.0f, 2.0f),
					mix_colour(hair, labrador::Colour::white, 0.2f));
			}
			else if (facing == FacingDir::left)
			{
				list.draw_rect(labrador::RectangleF(ox + 5.0f, oy + 2.0f, 14.0f, 5.0f), hair);
				list.draw_rect(labrador::RectangleF(ox + 13.0f, oy + 5.0f, 6.0f, 8.0f), hair);
				list.draw_rect(labrador::RectangleF(ox + 7.0f, oy + 8.0f, 2.0f, 3.0f), outline);
			}
			else if (facing == FacingDir::right)
			{
				list.draw_rect(labrador::RectangleF(ox + 5.0f, oy + 2.0f, 14.0f, 5.0f), hair);
				list.draw_rect(labrador::RectangleF(ox + 5.0f, oy + 5.0f, 6.0f, 8.0f), hair);
				list.draw_rect(labrador::RectangleF(ox + 15.0f, oy + 8.0f, 2.0f, 3.0f), outline);
			}
			else
			{
				list.draw_rect(labrador::RectangleF(ox + 5.0f, oy + 2.0f, 14.0f, 5.0f), hair);
				list.draw_rect(labrador::RectangleF(ox + 5.0f, oy + 5.0f, 2.0f, 6.0f), hair);
				list.draw_rect(labrador::RectangleF(ox + 17.0f, oy + 5.0f, 2.0f, 6.0f), hair);
				list.draw_rect(labrador::RectangleF(ox + 8.0f, oy + 8.0f, 2.0f, 3.0f), outline);
				list.draw_rect(labrador::RectangleF(ox + 14.0f, oy + 8.0f, 2.0f, 3.0f), outline);
			}

			// Optional Champion crown with gentle glint.
			if (has_crown)
			{
				const labrador::Colour gold = dimmed
					? labrador::Colour(112, 96, 52)
					: labrador::Colour(248, 208, 72);
				list.draw_rect(labrador::RectangleF(ox + 6.0f, oy, 12.0f, 3.0f), gold);
				list.draw_rect(labrador::RectangleF(ox + 6.0f, oy - 2.0f, 2.0f, 2.0f), gold);
				list.draw_rect(labrador::RectangleF(ox + 11.0f, oy - 3.0f, 2.0f, 3.0f), gold);
				list.draw_rect(labrador::RectangleF(ox + 16.0f, oy - 2.0f, 2.0f, 2.0f), gold);
			}
		}

		void draw_npc_status_pip(
			labrador::DrawList& list,
			const labrador::RenderResources& resources,
			labrador::FontHandle small_font,
			float tile_x,
			float tile_y,
			bool unlocked,
			bool defeated,
			const PaletteColours& palette,
			float anim_time)
		{
			const float bob = std::sin(anim_time * 4.5f) * 1.5f;
			const float px = tile_x + 19.0f;
			const float py = std::floor(tile_y - 3.0f + bob);

			if (!unlocked)
			{
				// Padlock pixel icon.
				list.draw_rect(labrador::RectangleF(px + 2.0f, py, 6.0f, 5.0f), palette.border);
				list.draw_rect(labrador::RectangleF(px + 4.0f, py + 2.0f, 2.0f, 3.0f), palette.bg);
				list.draw_rect(labrador::RectangleF(px, py + 4.0f, 10.0f, 7.0f), palette.panel);
				list.draw_rect(labrador::RectangleF(px + 1.0f, py + 5.0f, 8.0f, 5.0f), palette.text_muted);
				list.draw_rect(labrador::RectangleF(px + 4.0f, py + 6.0f, 2.0f, 3.0f), palette.bg);
				return;
			}

			if (defeated)
			{
				// Crisp green checkmark badge.
				const labrador::RectangleF pip(px - 1.0f, py, 12.0f, 11.0f);
				draw_panel(list, pip, labrador::Colour(14, 18, 26), palette.success, 1.0f);
				const labrador::Colour ink = contrasting_ink(palette.success);
				list.draw_rect(labrador::RectangleF(px + 2.0f, py + 5.0f, 2.0f, 2.0f), ink);
				list.draw_rect(labrador::RectangleF(px + 4.0f, py + 7.0f, 2.0f, 2.0f), ink);
				list.draw_rect(labrador::RectangleF(px + 6.0f, py + 5.0f, 2.0f, 2.0f), ink);
				list.draw_rect(labrador::RectangleF(px + 8.0f, py + 3.0f, 2.0f, 2.0f), ink);
				return;
			}

			// Unlocked & undefeated: attention `!` pip.
			const labrador::RectangleF pip(px - 1.0f, py, 12.0f, 11.0f);
			draw_panel(list, pip, labrador::Colour(14, 18, 26), palette.accent, 1.0f);
			draw_centered_text(list, resources, small_font, pip, "!",
				contrasting_ink(palette.accent));
		}

		void draw_dpad_button(
			labrador::DrawList& list,
			const labrador::RenderResources& resources,
			labrador::FontHandle mono_font,
			const labrador::RectangleF& rect,
			const char* glyph,
			bool pressed,
			const PaletteColours& palette)
		{
			const labrador::Colour fill = pressed ? palette.accent : palette.panel;
			const labrador::Colour border = pressed ? palette.text : palette.border;
			const labrador::Colour ink = pressed ? contrasting_ink(palette.accent) : palette.text;
			draw_panel(list, rect, border, fill, 2.0f);
			draw_centered_text(list, resources, mono_font, rect, glyph, ink);
		}
	}

	ClubOverworldState::ClubOverworldState(std::shared_ptr<GameSession> session)
		: session_(std::move(session))
	{
	}

	void ClubOverworldState::init()
	{
		this->club_index_ = 0;
		this->dialogue_npc_index_.reset();
		this->pending_talk_npc_index_.reset();
		this->path_.clear();
		this->moving_ = false;
		this->move_progress_ = 0.0f;
		this->toast_text_.clear();
		this->toast_timer_ = 0.0f;
		this->pending_toast_text_.clear();
		this->pending_victory_screen_ = false;
		this->pending_return_to_title_ = false;
		this->hub_mode_ = true;
		this->dialogue_rematch_mode_ = false;
		this->dialogue_focus_ = 0;
		this->pending_station_kind_.reset();
		this->session_->stop_rumble();
		this->refresh_view();
		this->rebuild_room();
		this->player_pos_ = this->room_.spawn;
		this->move_from_ = this->room_.spawn;
		this->move_to_ = this->room_.spawn;
		this->player_facing_ = FacingDir::up;
		this->session_->audio.request_bgm(BgmTrack::club);
		this->transition_.start_fade_in(
			this->session_->palette.bg, 0.15f, this->session_->save.reduce_motion);
	}

	void ClubOverworldState::on_resume()
	{
		this->session_->stop_rumble();
		this->refresh_view();
		this->rebuild_room();
		if (this->handle_pending_transitions())
		{
			return;
		}
		if (!this->pending_toast_text_.empty())
		{
			this->show_toast(this->pending_toast_text_, 2.4f);
			this->pending_toast_text_.clear();
		}
		this->session_->audio.request_bgm(BgmTrack::club);
		this->transition_.start_fade_in(
			this->session_->palette.bg, 0.15f, this->session_->save.reduce_motion);
	}

	void ClubOverworldState::refresh_view()
	{
		const labrador::Vector2F resolution =
			this->session_->app->resolution_manager()->resolution_vec();
		const PortraitView view = compute_portrait_view(resolution);
		this->viewport_ = view.viewport;
		this->camera_ = view.camera;
		this->view_height_ = view.logical_h;
	}

	void ClubOverworldState::rebuild_room()
	{
		if (this->hub_mode_)
		{
			this->room_ = build_hub_room(this->session_->pack, this->session_->save);
			const PaletteColours& palette = this->session_->palette;
			this->room_theme_.accent = palette.accent;
			this->room_theme_.wall_base = mix_colour(palette.panel, palette.bg, 0.25f);
			this->room_theme_.wall_trim = palette.accent;
			this->room_theme_.floor_light = mix_colour(palette.panel, labrador::Colour(210, 198, 174), 0.30f);
			this->room_theme_.floor_dark = mix_colour(palette.panel_alt, labrador::Colour(152, 140, 118), 0.24f);
			this->room_theme_.carpet_main = mix_colour(palette.mana_colors[3], palette.bg, 0.40f);
			this->room_theme_.carpet_trim = palette.accent;
			this->room_theme_.table_felt = mix_colour(palette.mana_colors[1], palette.bg, 0.40f);
			this->room_theme_.table_wood = labrador::Colour(116, 78, 48);
			if (!is_walkable(this->room_, this->player_pos_))
			{
				this->player_pos_ = this->room_.spawn;
				this->move_from_ = this->room_.spawn;
				this->move_to_ = this->room_.spawn;
				this->moving_ = false;
				this->path_.clear();
			}
			return;
		}
		if (this->session_->pack.clubs.empty())
		{
			this->club_index_ = 0;
			this->room_ = ClubRoom{};
			return;
		}
		if (this->club_index_ >= this->session_->pack.clubs.size())
		{
			this->club_index_ = 0;
		}
		this->room_ = build_club_room(
			this->session_->pack,
			this->session_->save,
			this->club_index_);
		this->room_theme_ = club_room_theme(
			this->session_->pack.clubs[this->club_index_],
			this->club_index_,
			this->session_->palette);

		// Safety clamp in case layout changed under player.
		if (!is_walkable(this->room_, this->player_pos_))
		{
			this->player_pos_ = this->room_.spawn;
			this->move_from_ = this->room_.spawn;
			this->move_to_ = this->room_.spawn;
			this->moving_ = false;
			this->path_.clear();
		}
	}

	bool ClubOverworldState::handle_pending_transitions()
	{
		if (this->pending_return_to_title_)
		{
			this->pending_return_to_title_ = false;
			this->close_dialogue();
			this->session_->stop_rumble();
			this->context()->transition_to(std::make_unique<TitleState>(this->session_));
			return true;
		}
		if (this->pending_victory_screen_)
		{
			this->pending_victory_screen_ = false;
			if (!this->session_->victory_shown_this_session)
			{
				this->session_->victory_shown_this_session = true;
				this->close_dialogue();
				this->session_->stop_rumble();
				this->context()->push(std::make_unique<VictoryState>(this->session_));
				return true;
			}
		}
		return false;
	}

	ClubOverworldState::ActiveDeckStatus ClubOverworldState::active_deck_status() const
	{
		ActiveDeckStatus status;
		const auto& save = this->session_->save;
		if (save.active_deck_slot < 0 ||
			static_cast<std::size_t>(save.active_deck_slot) >= save.custom_decks.size())
		{
			status.name = "No Active Deck";
			status.error = "No active deck selected.";
			return status;
		}
		const world::CustomDeck& deck =
			save.custom_decks[static_cast<std::size_t>(save.active_deck_slot)];
		status.name = deck.name.empty()
			? ("Deck " + std::to_string(save.active_deck_slot + 1))
			: deck.name;
		const world::DeckValidationResult result =
			world::validate_custom_deck(deck, save, this->session_->pack);
		status.card_count = result.total_cards;
		status.valid = result.valid;
		status.error = result.error;
		return status;
	}

	void ClubOverworldState::show_toast(const std::string& text, float duration)
	{
		this->toast_text_ = text;
		this->toast_timer_ = duration;
	}

	void ClubOverworldState::cycle_club(
		int delta,
		std::optional<GridPos> spawn_override,
		FacingDir facing_override)
	{
		const auto& clubs = this->session_->pack.clubs;
		const int total_rooms = 1 + static_cast<int>(clubs.size()); // index 0 = Hub, 1..N = Clubs
		if (total_rooms <= 1)
		{
			this->show_toast("Only the Hub is available");
			return;
		}
		const int cur_idx = this->hub_mode_ ? 0 : (1 + static_cast<int>(this->club_index_));
		int next = (cur_idx + delta) % total_rooms;
		if (next < 0)
		{
			next += total_rooms;
		}
		if (next == 0)
		{
			this->hub_mode_ = true;
		}
		else
		{
			this->hub_mode_ = false;
			this->club_index_ = static_cast<std::size_t>(next - 1);
		}
		this->dialogue_npc_index_.reset();
		this->dialogue_rematch_mode_ = false;
		this->pending_talk_npc_index_.reset();
		this->pending_station_kind_.reset();
		this->path_.clear();
		this->moving_ = false;
		this->move_progress_ = 0.0f;
		this->rebuild_room();

		const GridPos desired = spawn_override.value_or(this->room_.spawn);
		this->player_pos_ = is_walkable(this->room_, desired) ? desired : this->room_.spawn;
		this->move_from_ = this->player_pos_;
		this->move_to_ = this->player_pos_;
		this->player_facing_ = facing_override;

		this->session_->audio.play_sfx(SfxId::door_step, 0.7f);
		this->transition_.start_fade_in(
			this->session_->palette.bg, 0.15f, this->session_->save.reduce_motion);
		if (this->hub_mode_)
		{
			this->show_toast("ManaClub Central Hub", 1.3f);
			return;
		}
		const auto& club = clubs[this->club_index_];
		if (!this->room_.club_unlocked)
		{
			this->show_toast(club.name + " (" + badge_unlock_message(club.required_badges) + ")");
		}
		else if (club.modifier != rules::DuelModifier::none)
		{
			const world::ModifierInfo& minfo = world::modifier_info(club.modifier);
			this->show_toast(club.name + " [" + minfo.short_tag + "]", 1.6f);
		}
		else
		{
			this->show_toast(club.name, 1.3f);
		}
	}

	void ClubOverworldState::try_start_step(FacingDir dir)
	{
		if (this->moving_)
		{
			return;
		}
		this->player_facing_ = dir;
		const GridPos next = step_pos(this->player_pos_, dir);
		if (!is_walkable(this->room_, next))
		{
			return;
		}
		this->moving_ = true;
		this->move_from_ = this->player_pos_;
		this->move_to_ = next;
		this->move_progress_ = 0.0f;
		this->session_->audio.play_sfx(SfxId::ui_tap, 0.16f, -0.25f);
	}

	void ClubOverworldState::finish_step()
	{
		this->player_pos_ = this->move_to_;
		this->move_from_ = this->player_pos_;
		this->moving_ = false;
		this->move_progress_ = 0.0f;

		if (tile_at(this->room_, this->player_pos_) == RoomTile::door)
		{
			this->path_.clear();
			this->pending_talk_npc_index_.reset();
			this->handle_door_arrival(this->player_pos_);
			return;
		}

		if (!this->path_.empty() && this->path_.front() == this->player_pos_)
		{
			this->path_.erase(this->path_.begin());
		}

		if (this->path_.empty() && this->pending_station_kind_.has_value())
		{
			const RoomStationKind kind = *this->pending_station_kind_;
			this->pending_station_kind_.reset();
			this->activate_station(kind);
			return;
		}

		if (this->path_.empty() && this->pending_talk_npc_index_.has_value())
		{
			const std::size_t npc_idx = *this->pending_talk_npc_index_;
			this->pending_talk_npc_index_.reset();
			for (const RoomNpcPlacement& placement : this->room_.npcs)
			{
				if (placement.npc_index == npc_idx)
				{
					this->player_facing_ = direction_between(
						this->player_pos_, placement.pos, this->player_facing_);
					break;
				}
			}
			this->open_npc_dialogue(npc_idx);
		}
	}

	void ClubOverworldState::handle_door_arrival(GridPos door_pos)
	{
		if (door_pos == this->room_.door_left)
		{
			if (!this->session_->pack.clubs.empty())
			{
				this->cycle_club(-1, GridPos{ 7, 4 }, FacingDir::left);
			}
			else
			{
				this->player_pos_ = GridPos{ 1, 4 };
				this->move_from_ = this->player_pos_;
				this->move_to_ = this->player_pos_;
				this->player_facing_ = FacingDir::right;
			}
		}
		else if (door_pos == this->room_.door_right)
		{
			if (!this->session_->pack.clubs.empty())
			{
				this->cycle_club(1, GridPos{ 1, 4 }, FacingDir::right);
			}
			else
			{
				this->player_pos_ = GridPos{ 7, 4 };
				this->move_from_ = this->player_pos_;
				this->move_to_ = this->player_pos_;
				this->player_facing_ = FacingDir::left;
			}
		}
		else if (door_pos == this->room_.door_bottom)
		{
			this->player_pos_ = this->room_.spawn;
			this->move_from_ = this->room_.spawn;
			this->move_to_ = this->room_.spawn;
			this->player_facing_ = FacingDir::up;
			this->open_club_hall_list();
		}
	}

	std::optional<std::size_t> ClubOverworldState::faced_npc_index() const noexcept
	{
		const GridPos ahead = step_pos(this->player_pos_, this->player_facing_);
		if (const RoomNpcPlacement* npc = npc_at(this->room_, ahead); npc != nullptr)
		{
			return npc->npc_index;
		}
		return std::nullopt;
	}

	std::string ClubOverworldState::interact_prompt_label() const
	{
		const GridPos ahead = step_pos(this->player_pos_, this->player_facing_);
		if (this->hub_mode_)
		{
			if (const RoomStation* st = station_at(this->room_, ahead); st != nullptr)
			{
				return "A: " + st->label;
			}
			if (ahead == this->room_.door_left && !this->session_->pack.clubs.empty())
			{
				return "A: Prev Club";
			}
			if (ahead == this->room_.door_right && !this->session_->pack.clubs.empty())
			{
				return "A: Next Club";
			}
			if (ahead == this->room_.door_bottom)
			{
				return "A: Club List";
			}
			return "Tap station or D-pad";
		}
		if (this->club_index_ >= this->session_->pack.clubs.size())
		{
			return "Tap floor to walk";
		}
		const auto& club = this->session_->pack.clubs[this->club_index_];
		if (const RoomNpcPlacement* npc = npc_at(this->room_, ahead); npc != nullptr)
		{
			if (npc->npc_index < club.npcs.size())
			{
				return "A: " + club.npcs[npc->npc_index].name;
			}
		}
		if (ahead == this->room_.plinth_pos)
		{
			return "A: " + club.badge_name;
		}
		if (ahead == this->room_.door_left && !this->session_->pack.clubs.empty())
		{
			return "A: Prev Club";
		}
		if (ahead == this->room_.door_right && !this->session_->pack.clubs.empty())
		{
			return "A: Next Club";
		}
		if (ahead == this->room_.door_bottom)
		{
			return "A: Club List";
		}
		return "Tap floor or D-pad";
	}

	void ClubOverworldState::activate_station(RoomStationKind kind)
	{
		this->session_->stop_rumble();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		switch (kind)
		{
		case RoomStationKind::shop:
			this->context()->push(std::make_unique<ShopState>(this->session_));
			break;
		case RoomStationKind::deck_pc:
			this->context()->push(std::make_unique<DeckBuilderState>(this->session_));
			break;
		case RoomStationKind::club_directory:
			this->open_club_hall_list();
			break;
		case RoomStationKind::tournament:
			this->context()->push(std::make_unique<TournamentState>(this->session_));
			break;
		case RoomStationKind::trophy_plinth:
			this->context()->push(std::make_unique<ProfileState>(this->session_));
			break;
		case RoomStationKind::limited:
			this->context()->push(std::make_unique<LimitedState>(this->session_));
			break;
		case RoomStationKind::puzzles:
			this->context()->push(std::make_unique<PuzzleState>(this->session_));
			break;
		case RoomStationKind::bounties:
			this->context()->push(std::make_unique<BountyBoardState>(this->session_));
			break;
		case RoomStationKind::skirmish:
			this->context()->push(std::make_unique<SkirmishState>(this->session_));
			break;
		}
	}

	void ClubOverworldState::handle_interact()
	{
		if (this->dialogue_npc_index_.has_value())
		{
			if (this->dialogue_npc_unlocked_)
			{
				this->launch_selected_duel();
			}
			else
			{
				this->close_dialogue();
			}
			return;
		}

		if (this->moving_)
		{
			return;
		}

		if (const std::optional<std::size_t> npc_idx = this->faced_npc_index();
			npc_idx.has_value())
		{
			this->open_npc_dialogue(*npc_idx);
			return;
		}

		const GridPos ahead = step_pos(this->player_pos_, this->player_facing_);
		if (const RoomStation* st = station_at(this->room_, ahead); st != nullptr)
		{
			this->activate_station(st->kind);
			return;
		}
		if (ahead == this->room_.plinth_pos &&
			this->club_index_ < this->session_->pack.clubs.size())
		{
			const auto& club = this->session_->pack.clubs[this->club_index_];
			this->session_->audio.play_sfx(SfxId::trigger_chime, 0.7f);
			if (!this->room_.club_unlocked)
			{
				this->show_toast(club.badge_name + " — " + badge_unlock_message(club.required_badges));
			}
			else if (this->room_.badge_earned)
			{
				this->show_toast(club.badge_name + " earned!");
			}
			else
			{
				this->show_toast("Beat the leader for " + club.badge_name);
			}
			return;
		}

		if (ahead == this->room_.door_left ||
			ahead == this->room_.door_right ||
			ahead == this->room_.door_bottom)
		{
			this->handle_door_arrival(ahead);
			return;
		}

		this->session_->audio.play_sfx(SfxId::ui_back, 0.5f);
	}

	void ClubOverworldState::handle_cancel()
	{
		if (this->dialogue_npc_index_.has_value())
		{
			this->close_dialogue();
			return;
		}
		if (!this->path_.empty() ||
			this->pending_talk_npc_index_.has_value() ||
			this->pending_station_kind_.has_value())
		{
			this->path_.clear();
			this->pending_talk_npc_index_.reset();
			this->pending_station_kind_.reset();
			this->session_->audio.play_sfx(SfxId::ui_back, 0.6f);
			return;
		}
		this->session_->stop_rumble();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->context()->push(std::make_unique<SettingsState>(
			this->session_,
			true,
			[this]() { this->pending_return_to_title_ = true; }));
	}

	void ClubOverworldState::open_npc_dialogue(std::size_t npc_index)
	{
		if (this->club_index_ >= this->session_->pack.clubs.size())
		{
			return;
		}
		const auto& club = this->session_->pack.clubs[this->club_index_];
		if (npc_index >= club.npcs.size())
		{
			return;
		}
		const auto& npc = club.npcs[npc_index];
		const bool unlocked = this->room_.club_unlocked &&
			world::is_npc_unlocked(this->session_->save, this->session_->pack, club.id, npc.id);

		std::string body_text;
		if (!this->room_.club_unlocked)
		{
			body_text = badge_unlock_message(club.required_badges) +
				" to challenge " + club.name + ".";
		}
		else if (!unlocked)
		{
			body_text = "Defeat the club regulars first to challenge " + npc.name + ".";
		}
		else
		{
			body_text = npc.greeting;
		}

		const labrador::RenderResources* resources = this->session_->app->render_resources();
		this->dialogue_npc_index_ = npc_index;
		this->dialogue_npc_unlocked_ = unlocked;
		this->dialogue_focus_ = unlocked ? 0 : 1;
		this->dialogue_wrapped_text_ = resources->wrap_text(
			this->session_->mono_font, body_text, 238.0f);
		this->path_.clear();
		this->pending_talk_npc_index_.reset();
		this->session_->audio.play_sfx(unlocked ? SfxId::ui_tap : SfxId::ui_back);
	}

	void ClubOverworldState::close_dialogue()
	{
		if (this->dialogue_npc_index_.has_value())
		{
			this->dialogue_npc_index_.reset();
			this->dialogue_npc_unlocked_ = false;
			this->dialogue_wrapped_text_.clear();
			this->session_->audio.play_sfx(SfxId::ui_back);
		}
	}

	void ClubOverworldState::launch_selected_duel()
	{
		if (!this->dialogue_npc_index_.has_value() || !this->dialogue_npc_unlocked_ ||
			this->club_index_ >= this->session_->pack.clubs.size())
		{
			return;
		}
		const ActiveDeckStatus deck_status = this->active_deck_status();
		if (!deck_status.valid)
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Fix active deck first!");
			return;
		}

		const auto& club = this->session_->pack.clubs[this->club_index_];
		if (club.modifier == rules::DuelModifier::pauper ||
			club.modifier == rules::DuelModifier::singleton)
		{
			const world::ModifierLegalityResult mod_check = world::validate_deck_for_modifier(
				active_deck_entries(this->session_->save, this->session_->pack),
				this->session_->pack,
				club.modifier);
			if (!mod_check.legal)
			{
				const world::ModifierInfo& minfo = world::modifier_info(club.modifier);
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->show_toast("Deck illegal for " + minfo.label + "!", 2.4f);
				return;
			}
		}

		world::NpcDef npc = club.npcs[*this->dialogue_npc_index_];
		const bool rematch_mode = this->dialogue_rematch_mode_ &&
			world::is_npc_defeated(this->session_->save, npc.id) &&
			(npc.role == world::NpcRole::leader || npc.role == world::NpcRole::champion);
		if (rematch_mode && !npc.rematch_deck_id.empty())
		{
			npc.deck_id = npc.rematch_deck_id;
		}
		const rules::AiDifficulty ai_tier =
			world::effective_npc_ai_tier(this->club_index_, npc, rematch_mode);
		const bool boss_bgm = rematch_mode || npc.role == world::NpcRole::champion;
		const std::string club_id = club.id;
		const std::string npc_id = npc.id;
		const rules::DuelModifier club_mod = club.modifier;
		this->dialogue_npc_index_.reset();
		this->dialogue_npc_unlocked_ = false;
		this->dialogue_rematch_mode_ = false;

		const std::uint64_t seed = this->session_->next_rng_seed();
		this->session_->stop_rumble();
		this->session_->audio.play_sfx(SfxId::ui_tap);

		auto duel = std::make_unique<DuelState>(
			this->session_,
			club_id,
			npc,
			seed,
			[this, club_id, npc_id, rematch_mode](int outcome) -> world::DuelRewardSummary
			{
				const world::DuelRewardSummary reward = world::apply_duel_result(
					this->session_->save,
					this->session_->pack,
					club_id,
					npc_id,
					outcome,
					rematch_mode,
					world::DuelTelemetry{});
				this->session_->persist_save();
				if (reward.champion_defeated_now &&
					!this->session_->victory_shown_this_session)
				{
					this->pending_victory_screen_ = true;
				}
				else if (reward.first_npc_win && reward.bonus_booster_id.has_value())
				{
					this->pending_toast_text_ = "Bonus pack unlocked! Tap FREE PACK";
				}
				else if (reward.new_badge_name.has_value())
				{
					this->pending_toast_text_ = "Earned badge: " + *reward.new_badge_name + "!";
				}
				return reward;
			},
			false,
			ai_tier,
			boss_bgm,
			rematch_mode,
			club_mod);
		duel->set_telemetry_callback([this](const world::DuelTelemetry& tel)
		{
			this->session_->save.total_damage_dealt += std::max(0, tel.damage_dealt);
			this->session_->save.total_spells_cast += std::max(0, tel.spells_cast);
			this->session_->save.total_creatures_summoned += std::max(0, tel.creatures_summoned);
			this->session_->persist_save();
		});
		this->context()->push(std::move(duel));
	}

	void ClubOverworldState::open_bonus_booster()
	{
		auto& pending = this->session_->save.pending_bonus_boosters;
		if (pending.empty())
		{
			return;
		}
		const std::string booster_id = pending.front();
		std::optional<world::BoosterOpenResult> result = world::open_booster(
			this->session_->save,
			this->session_->pack,
			booster_id,
			this->session_->next_rng_seed(),
			false);
		if (!result.has_value())
		{
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->context()->push(std::make_unique<ShopState>(this->session_));
			return;
		}
		pending.erase(pending.begin());
		this->session_->persist_save();
		this->session_->stop_rumble();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->context()->push(
			std::make_unique<BoosterOpenState>(this->session_, std::move(*result)));
	}

	void ClubOverworldState::open_club_hall_list()
	{
		this->session_->stop_rumble();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->context()->push(std::make_unique<ClubHallState>(this->session_));
	}

	void ClubOverworldState::handle_room_tap(const labrador::Vector2F& pos)
	{
		const int tx = static_cast<int>(std::floor(pos.x / overworld_tile_px));
		const int ty = static_cast<int>(std::floor(pos.y / overworld_tile_px));
		const GridPos goal{ tx, ty };
		if (!in_room_bounds(goal))
		{
			return;
		}

		// Tapped an NPC: walk adjacent (or immediately open dialogue if already adjacent).
		if (const RoomNpcPlacement* npc = npc_at(this->room_, goal); npc != nullptr)
		{
			const GridPos origin = this->moving_ ? this->move_to_ : this->player_pos_;
			const int manhattan =
				(goal.x > origin.x ? goal.x - origin.x : origin.x - goal.x) +
				(goal.y > origin.y ? goal.y - origin.y : origin.y - goal.y);
			if (manhattan == 1 && !this->moving_)
			{
				this->player_facing_ = direction_between(this->player_pos_, goal, this->player_facing_);
				this->open_npc_dialogue(npc->npc_index);
				return;
			}
			const std::optional<GridPos> stand_pos =
				find_adjacent_walkable(this->room_, goal, origin);
			if (!stand_pos.has_value())
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->show_toast("Path blocked");
				return;
			}
			if (*stand_pos == origin)
			{
				this->path_.clear();
				this->pending_talk_npc_index_ = npc->npc_index;
				if (!this->moving_)
				{
					this->player_facing_ = direction_between(this->player_pos_, goal, this->player_facing_);
					this->pending_talk_npc_index_.reset();
					this->open_npc_dialogue(npc->npc_index);
				}
				return;
			}
			this->path_ = find_path(this->room_, origin, *stand_pos);
			this->pending_talk_npc_index_ = npc->npc_index;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.55f);
			return;
		}

		// Tapped an interactive Hub station.
		if (const RoomStation* st = station_at(this->room_, goal); st != nullptr)
		{
			const GridPos origin = this->moving_ ? this->move_to_ : this->player_pos_;
			const int manhattan =
				(goal.x > origin.x ? goal.x - origin.x : origin.x - goal.x) +
				(goal.y > origin.y ? goal.y - origin.y : origin.y - goal.y);
			if (manhattan == 1 && !this->moving_)
			{
				this->player_facing_ = direction_between(this->player_pos_, goal, this->player_facing_);
				this->activate_station(st->kind);
				return;
			}
			const std::optional<GridPos> stand_pos =
				find_adjacent_walkable(this->room_, goal, origin);
			if (!stand_pos.has_value())
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				return;
			}
			this->path_ = find_path(this->room_, origin, *stand_pos);
			this->pending_talk_npc_index_.reset();
			this->pending_station_kind_ = st->kind;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.55f);
			return;
		}

		// Tapped the trophy plinth.
		if (goal == this->room_.plinth_pos &&
			this->club_index_ < this->session_->pack.clubs.size())
		{
			const auto& club = this->session_->pack.clubs[this->club_index_];
			this->session_->audio.play_sfx(SfxId::trigger_chime, 0.7f);
			if (!this->room_.club_unlocked)
			{
				this->show_toast(club.badge_name + " — " + badge_unlock_message(club.required_badges));
			}
			else if (this->room_.badge_earned)
			{
				this->show_toast(club.badge_name + " earned!");
			}
			else
			{
				this->show_toast("Beat the leader for " + club.badge_name);
			}
			return;
		}

		// Walkable floor / carpet / door tile: BFS shortest path.
		if (!is_walkable(this->room_, goal))
		{
			return;
		}
		const GridPos origin = this->moving_ ? this->move_to_ : this->player_pos_;
		if (goal == origin)
		{
			return;
		}
		std::vector<GridPos> next_path = find_path(this->room_, origin, goal);
		if (next_path.empty())
		{
			this->session_->audio.play_sfx(SfxId::ui_back, 0.5f);
			return;
		}
		this->path_ = std::move(next_path);
		this->pending_talk_npc_index_.reset();
		this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
	}

	std::optional<FacingDir> ClubOverworldState::read_held_direction(
		const PointerSnapshot& ptr,
		bool has_pointer_hold) const noexcept
	{
		const UiInputSnapshot& ui = this->session_->last_ui_input();
		if (ui.is_held(UiNavAction::up))
		{
			return FacingDir::up;
		}
		if (ui.is_held(UiNavAction::down))
		{
			return FacingDir::down;
		}
		if (ui.is_held(UiNavAction::left))
		{
			return FacingDir::left;
		}
		if (ui.is_held(UiNavAction::right))
		{
			return FacingDir::right;
		}

		if (has_pointer_hold)
		{
			const float eh = std::max(0.0f, this->view_height_ - logical_height);
			const float ctrl_eh = std::floor(eh * 0.5f);
			if (contains(offset_rect_y(dpad_up_btn, ctrl_eh), ptr.pos)) return FacingDir::up;
			if (contains(offset_rect_y(dpad_down_btn, ctrl_eh), ptr.pos)) return FacingDir::down;
			if (contains(offset_rect_y(dpad_left_btn, ctrl_eh), ptr.pos)) return FacingDir::left;
			if (contains(offset_rect_y(dpad_right_btn, ctrl_eh), ptr.pos)) return FacingDir::right;
		}
		return std::nullopt;
	}

	void ClubOverworldState::update(float dt)
	{
		this->session_->poll_audio(dt);
		this->anim_time_ += dt;
		this->transition_.update(dt, this->session_->save.reduce_motion);
		if (this->toast_timer_ > 0.0f)
		{
			this->toast_timer_ = std::max(0.0f, this->toast_timer_ - dt);
		}

		if (this->handle_pending_transitions())
		{
			return;
		}

		const PointerSnapshot ptr = this->pointer_.update(
			dt,
			*this->session_->app->mouse(),
			*this->session_->app->touch(),
			this->camera_,
			this->viewport_);
		const bool pointer_active =
			ptr.pressed || ptr.held || ptr.released || ptr.right_pressed;
		const UiInputSnapshot ui = this->session_->poll_ui_input(dt, pointer_active);

		// Advance current tile-to-tile interpolation.
		if (this->moving_)
		{
			this->move_progress_ += dt / step_duration_sec;
			if (this->move_progress_ >= 1.0f)
			{
				this->finish_step();
				if (this->handle_pending_transitions())
				{
					return;
				}
			}
		}

		// Unified keyboard / gamepad navigation.
		if (ui.is_pressed(UiNavAction::cancel))
		{
			this->handle_cancel();
			return;
		}
		// Quick right-click cancel closes dialogue or cancels a queued walk/action
		// without unexpectedly opening Settings when idle in the room.
		if (ptr.right_pressed)
		{
			if (this->dialogue_npc_index_.has_value())
			{
				this->close_dialogue();
				return;
			}
			if (!this->path_.empty() ||
				this->pending_talk_npc_index_.has_value() ||
				this->pending_station_kind_.has_value())
			{
				this->path_.clear();
				this->pending_talk_npc_index_.reset();
				this->pending_station_kind_.reset();
				this->session_->audio.play_sfx(SfxId::ui_back, 0.6f);
				return;
			}
		}
		if (this->dialogue_npc_index_.has_value())
		{
			const bool can_rematch = !this->hub_mode_ &&
				this->club_index_ < this->session_->pack.clubs.size() &&
				this->dialogue_npc_unlocked_ &&
				world::is_npc_defeated(this->session_->save,
					this->session_->pack.clubs[this->club_index_].npcs[*this->dialogue_npc_index_].id) &&
				(this->session_->pack.clubs[this->club_index_].npcs[*this->dialogue_npc_index_].role == world::NpcRole::leader ||
				 this->session_->pack.clubs[this->club_index_].npcs[*this->dialogue_npc_index_].role == world::NpcRole::champion);

			if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right))
			{
				if (this->dialogue_npc_unlocked_)
				{
					this->dialogue_focus_ = (this->dialogue_focus_ == 0) ? 1 : 0;
					this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				}
				return;
			}
			if (ui.is_pressed(UiNavAction::up) || ui.is_pressed(UiNavAction::down))
			{
				if (can_rematch)
				{
					this->dialogue_focus_ = (this->dialogue_focus_ == 2) ? 0 : 2;
					this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				}
				return;
			}
			if (ui.is_pressed(UiNavAction::alt_x) && can_rematch)
			{
				const auto& npc = this->session_->pack.clubs[this->club_index_].npcs[*this->dialogue_npc_index_];
				this->dialogue_rematch_mode_ = !this->dialogue_rematch_mode_;
				const std::string text = (this->dialogue_rematch_mode_ && !npc.rematch_greeting.empty())
					? npc.rematch_greeting
					: npc.greeting;
				this->dialogue_wrapped_text_ = this->session_->app->render_resources()->wrap_text(
					this->session_->mono_font, text, 238.0f);
				this->session_->audio.play_sfx(SfxId::ui_tap);
				return;
			}
			if (ui.is_pressed(UiNavAction::confirm))
			{
				if (this->dialogue_focus_ == 2 && can_rematch)
				{
					const auto& npc = this->session_->pack.clubs[this->club_index_].npcs[*this->dialogue_npc_index_];
					this->dialogue_rematch_mode_ = !this->dialogue_rematch_mode_;
					const std::string text = (this->dialogue_rematch_mode_ && !npc.rematch_greeting.empty())
						? npc.rematch_greeting
						: npc.greeting;
					this->dialogue_wrapped_text_ = this->session_->app->render_resources()->wrap_text(
						this->session_->mono_font, text, 238.0f);
					this->session_->audio.play_sfx(SfxId::ui_tap);
				}
				else if (this->dialogue_focus_ == 0 && this->dialogue_npc_unlocked_)
				{
					this->launch_selected_duel();
				}
				else
				{
					this->close_dialogue();
				}
				return;
			}
		}
		else
		{
			if (ui.is_pressed(UiNavAction::confirm))
			{
				this->handle_interact();
				return;
			}
			if (ui.is_pressed(UiNavAction::tab_prev))
			{
				this->cycle_club(-1);
				return;
			}
			else if (ui.is_pressed(UiNavAction::tab_next))
			{
				this->cycle_club(1);
				return;
			}
			if (ui.is_pressed(UiNavAction::alt_x))
			{
				this->activate_station(RoomStationKind::shop);
				return;
			}
			if (ui.is_pressed(UiNavAction::alt_y))
			{
				this->activate_station(RoomStationKind::deck_pc);
				return;
			}
			if (ui.is_pressed(UiNavAction::back))
			{
				this->open_club_hall_list();
				return;
			}
		}

		// Track held D-pad / WASD / Arrow movement when not in dialogue mode.
		this->active_dpad_dir_.reset();
		if (!this->dialogue_npc_index_.has_value())
		{
			const std::optional<FacingDir> held_dir =
				this->read_held_direction(ptr, ptr.held || ptr.pressed);
			if (held_dir.has_value())
			{
				this->active_dpad_dir_ = held_dir;
				this->path_.clear();
				this->pending_talk_npc_index_.reset();
				if (!this->moving_)
				{
					this->try_start_step(*held_dir);
				}
			}
			else if (!this->moving_ && !this->path_.empty())
			{
				const GridPos next = this->path_.front();
				const FacingDir dir = direction_between(this->player_pos_, next, this->player_facing_);
				if (is_walkable(this->room_, next))
				{
					this->try_start_step(dir);
				}
				else
				{
					this->path_.clear();
					this->pending_talk_npc_index_.reset();
				}
			}
		}

		if (!ptr.tap_released)
		{
			return;
		}

		// Top HUD arrows remain accessible even outside dialogue (and harmless in room).
		if (contains(hud_prev_btn, ptr.pos))
		{
			this->cycle_club(-1);
			return;
		}
		if (contains(hud_next_btn, ptr.pos))
		{
			this->cycle_club(1);
			return;
		}

		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const float ctrl_eh = std::floor(eh * 0.5f);

		// Dialogue Mode taps.
		if (this->dialogue_npc_index_.has_value())
		{
			if (!this->hub_mode_ && this->club_index_ < this->session_->pack.clubs.size())
			{
				const auto& club = this->session_->pack.clubs[this->club_index_];
				const auto& npc = club.npcs[*this->dialogue_npc_index_];
				const bool can_rematch =
					this->dialogue_npc_unlocked_ &&
					world::is_npc_defeated(this->session_->save, npc.id) &&
					(npc.role == world::NpcRole::leader || npc.role == world::NpcRole::champion);
				if (can_rematch && contains(offset_rect_y(dlg_rematch_btn, eh), ptr.pos))
				{
					this->dialogue_rematch_mode_ = !this->dialogue_rematch_mode_;
					const std::string text = (this->dialogue_rematch_mode_ && !npc.rematch_greeting.empty())
						? npc.rematch_greeting
						: npc.greeting;
					this->dialogue_wrapped_text_ = this->session_->app->render_resources()->wrap_text(
						this->session_->mono_font, text, 238.0f);
					this->session_->audio.play_sfx(SfxId::ui_tap);
					return;
				}
			}
			if (contains(offset_rect_y(dlg_duel_btn, eh), ptr.pos) && this->dialogue_npc_unlocked_)
			{
				this->launch_selected_duel();
			}
			else if (contains(offset_rect_y(dlg_close_btn, eh), ptr.pos))
			{
				this->close_dialogue();
			}
			else if (ptr.pos.y < room_height_px && ptr.pos.y >= 32.0f)
			{
				// Tapping the room closes dialogue cleanly.
				this->close_dialogue();
			}
			return;
		}

		// Room tap-to-walk / tap-NPC.
		if (ptr.pos.y >= 32.0f && ptr.pos.y < room_height_px)
		{
			this->handle_room_tap(ptr.pos);
			return;
		}

		// Deck strip & bonus booster button.
		const bool has_free_pack = !this->session_->save.pending_bonus_boosters.empty();
		const labrador::RectangleF deck_rect =
			has_free_pack ? deck_strip_short_rect : deck_strip_full_rect;
		if (contains(deck_rect, ptr.pos))
		{
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->context()->push(std::make_unique<DeckBuilderState>(this->session_));
			return;
		}
		if (has_free_pack && contains(free_pack_btn, ptr.pos))
		{
			this->open_bonus_booster();
			return;
		}

		// Hub quick-access pills for Limited, Puzzles, Bounties, and Skirmish.
		if (this->hub_mode_)
		{
			if (contains(offset_rect_y(hub_limited_pill, ctrl_eh), ptr.pos))
			{
				this->activate_station(RoomStationKind::limited);
				return;
			}
			if (contains(offset_rect_y(hub_puzzles_pill, ctrl_eh), ptr.pos))
			{
				this->activate_station(RoomStationKind::puzzles);
				return;
			}
			if (contains(offset_rect_y(hub_bounties_pill, ctrl_eh), ptr.pos))
			{
				this->activate_station(RoomStationKind::bounties);
				return;
			}
			if (contains(offset_rect_y(hub_skirmish_pill, ctrl_eh), ptr.pos))
			{
				this->activate_station(RoomStationKind::skirmish);
				return;
			}
		}

		// A / B handheld buttons (D-pad already handled smoothly via held state + tap fallback).
		if (contains(offset_rect_y(btn_a_rect, ctrl_eh), ptr.pos))
		{
			this->handle_interact();
			return;
		}
		if (contains(offset_rect_y(btn_b_rect, ctrl_eh), ptr.pos))
		{
			this->handle_cancel();
			return;
		}

		// Bottom 5-button nav dock.
		if (contains(offset_rect_y(nav_list_btn, eh), ptr.pos))
		{
			this->open_club_hall_list();
			return;
		}
		if (contains(offset_rect_y(nav_decks_btn, eh), ptr.pos))
		{
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->context()->push(std::make_unique<DeckBuilderState>(this->session_));
			return;
		}
		if (contains(offset_rect_y(nav_shop_btn, eh), ptr.pos))
		{
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->context()->push(std::make_unique<ShopState>(this->session_));
			return;
		}
		if (contains(offset_rect_y(nav_cards_btn, eh), ptr.pos))
		{
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->context()->push(std::make_unique<CardGalleryState>(this->session_));
			return;
		}
		if (contains(offset_rect_y(nav_menu_btn, eh), ptr.pos))
		{
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->context()->push(std::make_unique<SettingsState>(
				this->session_,
				true,
				[this]() { this->pending_return_to_title_ = true; }));
			return;
		}
	}

	void ClubOverworldState::on_window_size_changed(int, int)
	{
		this->refresh_view();
	}

	void ClubOverworldState::draw_room(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours& palette = this->session_->palette;
		const world::PackData& pack = this->session_->pack;
		const labrador::FontHandle small_font = this->session_->small_font;
		const bool has_multiple_clubs = pack.clubs.size() > 1;
		const std::string_view badge_key = (this->club_index_ < pack.clubs.size())
			? std::string_view(pack.clubs[this->club_index_].badge_art)
			: std::string_view{};

		// 1. Tile layer.
		for (int ty = 0; ty < overworld_room_height; ++ty)
		{
			for (int tx = 0; tx < overworld_room_width; ++tx)
			{
				const GridPos pos{ tx, ty };
				const labrador::RectangleF r = tile_rect(tx, ty);
				switch (tile_at(this->room_, pos))
				{
				case RoomTile::wall:
					draw_wall_tile(list, r, tx, ty, this->room_theme_, this->room_);
					break;
				case RoomTile::floor:
					draw_floor_tile(list, r, tx, ty, this->room_theme_);
					break;
				case RoomTile::carpet:
					draw_carpet_tile(list, r, tx, ty, this->room_, this->room_theme_);
					break;
				case RoomTile::table:
					draw_table_tile(list, r, tx, ty, this->room_theme_);
					break;
				case RoomTile::plinth:
					draw_plinth_tile(list, resources, small_font, &this->session_->assets,
						badge_key, r, tx, ty, this->room_, this->room_theme_, palette,
						this->anim_time_);
					break;
				case RoomTile::door:
					draw_door_tile(list, resources, small_font, r, pos, this->room_,
						this->room_theme_, palette, has_multiple_clubs, this->anim_time_);
					break;
				case RoomTile::station:
					draw_floor_tile(list, r, tx, ty, this->room_theme_);
					if (const RoomStation* st = station_at(this->room_, pos); st != nullptr)
					{
						if (!this->session_->assets.draw_overworld_sprite(
								list, resources, station_sprite_key(st->kind),
								labrador::RectangleF(r.x + 2.0f, r.y + 2.0f, 28.0f, 28.0f)))
						{
							labrador::Colour fill = palette.panel;
							const char* glyph = "*";
							switch (st->kind)
							{
							case RoomStationKind::limited:
								fill = mix_colour(palette.mana_colors[4], palette.panel, 0.35f);
								glyph = "L";
								break;
							case RoomStationKind::puzzles:
								fill = mix_colour(palette.mana_colors[1], palette.panel, 0.35f);
								glyph = "?";
								break;
							case RoomStationKind::bounties:
								fill = mix_colour(palette.accent, palette.panel, 0.45f);
								glyph = "B";
								break;
							case RoomStationKind::skirmish:
								fill = mix_colour(palette.danger, palette.panel, 0.40f);
								glyph = "S";
								break;
							default:
								break;
							}
							draw_panel(list,
								labrador::RectangleF(r.x + 4.0f, r.y + 6.0f, 24.0f, 22.0f),
								palette.accent, fill, 1.5f);
							draw_centered_text(list, resources, small_font,
								labrador::RectangleF(r.x + 4.0f, r.y + 6.0f, 24.0f, 22.0f),
								glyph, palette.accent);
						}
						// Keep row-1 station labels below the top HUD bar (y=0..32).
						const float lbl_y = (r.y < 42.0f) ? (r.y + 22.0f) : (r.y - 8.0f);
						const labrador::RectangleF lbl_rect(r.x - 6.0f, lbl_y, 44.0f, 11.0f);
						list.draw_rect(lbl_rect, palette.bg.premultiplied(0.88f));
						draw_centered_text(list, resources, small_font, lbl_rect,
							truncate_text(resources, small_font, st->label, 42.0f),
							palette.accent);
					}
					break;
				}
			}
		}

		// 2. Subtle locked room vignette overlay if club is not yet unlocked.
		if (!this->room_.club_unlocked)
		{
			list.draw_rect(
				labrador::RectangleF(0.0f, 32.0f, logical_width, room_height_px - 32.0f),
				labrador::Colour::black.premultiplied(0.26f));
		}

		// 3. Path destination highlight cursor.
		if (!this->path_.empty())
		{
			const GridPos dest = this->path_.back();
			const float pulse = 0.5f + 0.5f * std::sin(this->anim_time_ * 7.0f);
			draw_corner_brackets(
				list,
				labrador::RectangleF(
					static_cast<float>(dest.x) * overworld_tile_px + 2.0f,
					static_cast<float>(dest.y) * overworld_tile_px + 2.0f,
					overworld_tile_px - 4.0f,
					overworld_tile_px - 4.0f),
				palette.accent.premultiplied(0.55f + 0.45f * pulse),
				7.0f,
				2.0f);
		}

		// 4. Compute interpolated player screen position.
		float px = static_cast<float>(this->player_pos_.x) * overworld_tile_px;
		float py = static_cast<float>(this->player_pos_.y) * overworld_tile_px;
		if (this->moving_)
		{
			const float t = std::clamp(this->move_progress_, 0.0f, 1.0f);
			px = (static_cast<float>(this->move_from_.x) +
				static_cast<float>(this->move_to_.x - this->move_from_.x) * t) * overworld_tile_px;
			py = (static_cast<float>(this->move_from_.y) +
				static_cast<float>(this->move_to_.y - this->move_from_.y) * t) * overworld_tile_px;
		}

		// 5. Depth-sorted characters (NPCs + player).
		struct DrawActor
		{
			float sort_y = 0.0f;
			bool is_player = false;
			const RoomNpcPlacement* npc = nullptr;
		};
		std::vector<DrawActor> actors;
		actors.reserve(this->room_.npcs.size() + 1);
		actors.push_back(DrawActor{ py, true, nullptr });
		for (const RoomNpcPlacement& npc : this->room_.npcs)
		{
			actors.push_back(DrawActor{
				static_cast<float>(npc.pos.y) * overworld_tile_px,
				false,
				&npc
			});
		}
		std::sort(actors.begin(), actors.end(),
			[](const DrawActor& a, const DrawActor& b)
			{
				return a.sort_y < b.sort_y;
			});

		const std::optional<std::size_t> highlight_npc = this->dialogue_npc_index_.has_value()
			? this->dialogue_npc_index_
			: (this->pending_talk_npc_index_.has_value()
				? this->pending_talk_npc_index_
				: this->faced_npc_index());

		constexpr std::array<labrador::Colour, 4> hair_swatches = {{
			labrador::Colour(92, 62, 42),
			labrador::Colour(52, 66, 98),
			labrador::Colour(138, 72, 54),
			labrador::Colour(198, 172, 114),
		}};

		for (const DrawActor& actor : actors)
		{
			if (actor.is_player)
			{
				const int step_frame = this->moving_
					? (static_cast<int>(this->anim_time_ * 10.0f) & 1)
					: 0;
				const std::string pkey =
					std::string("player_") + facing_key_name(this->player_facing_) + "_" + std::to_string(step_frame);
				if (!this->session_->assets.draw_overworld_sprite(
						list, resources, pkey,
						labrador::RectangleF(px + 1.0f, py - 1.0f, 30.0f, 30.0f)))
				{
					draw_character_sprite(
						list,
						px,
						py,
						this->player_facing_,
						labrador::Colour(62, 46, 38),
						labrador::Colour(238, 198, 162),
						palette.mana_colors[1],
						palette.accent,
						false,
						false,
						false,
						this->moving_,
						this->anim_time_);
				}
				continue;
			}

			const RoomNpcPlacement& npc = *actor.npc;
			const float nx = static_cast<float>(npc.pos.x) * overworld_tile_px;
			const float ny = static_cast<float>(npc.pos.y) * overworld_tile_px;

			if (highlight_npc.has_value() && *highlight_npc == npc.npc_index)
			{
				const float pulse = 0.5f + 0.5f * std::sin(this->anim_time_ * 6.0f);
				draw_corner_brackets(
					list,
					labrador::RectangleF(nx + 1.0f, ny + 1.0f, 30.0f, 30.0f),
					npc.unlocked
						? palette.accent.premultiplied(0.65f + 0.35f * pulse)
						: palette.border.premultiplied(0.6f),
					6.0f,
					2.0f);
			}

			labrador::Colour coat = mix_colour(this->room_theme_.accent, palette.panel, 0.32f);
			labrador::Colour trim = palette.text;
			bool has_cape = false;
			bool has_crown = false;
			if (npc.role == world::NpcRole::champion)
			{
				coat = labrador::Colour(46, 40, 62);
				trim = palette.accent;
				has_cape = true;
				has_crown = true;
			}
			else if (npc.role == world::NpcRole::leader)
			{
				coat = mix_colour(palette.danger, labrador::Colour(74, 24, 34), 0.25f);
				trim = palette.accent;
				has_cape = true;
			}
			else if (npc.defeated)
			{
				trim = palette.success;
			}

			const labrador::Colour hair = hair_swatches[npc.npc_index % hair_swatches.size()];
			const FacingDir npc_facing =
				(highlight_npc.has_value() && *highlight_npc == npc.npc_index &&
				 this->dialogue_npc_index_.has_value())
					? direction_between(npc.pos, this->player_pos_, npc.facing)
					: npc.facing;

			draw_character_sprite(
				list,
				nx,
				ny,
				npc_facing,
				hair,
				labrador::Colour(236, 194, 158),
				coat,
				trim,
				has_cape,
				has_crown,
				!npc.unlocked,
				false,
				this->anim_time_ + static_cast<float>(npc.npc_index) * 0.9f);

			draw_npc_status_pip(
				list,
				resources,
				small_font,
				nx,
				ny,
				npc.unlocked,
				npc.defeated,
				palette,
				this->anim_time_ + static_cast<float>(npc.npc_index) * 0.7f);
		}
	}

	void ClubOverworldState::draw_top_hud(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours& palette = this->session_->palette;
		const world::PackData& pack = this->session_->pack;
		const world::CampaignSave& save = this->session_->save;
		const labrador::FontHandle mono_font = this->session_->mono_font;
		const labrador::FontHandle small_font = this->session_->small_font;

		list.draw_rect(hud_bar_rect, palette.bg.premultiplied(0.92f));
		list.draw_rect(labrador::RectangleF(0.0f, 30.0f, logical_width, 2.0f),
			this->room_.club_unlocked ? palette.border : palette.panel_alt);

		const bool has_multi = pack.clubs.size() > 1;
		draw_button(list, resources, mono_font, hud_prev_btn, "<", palette, has_multi);
		draw_button(list, resources, mono_font, hud_next_btn, ">", palette, has_multi);

		if (this->hub_mode_)
		{
			draw_badge_box(list, resources, small_font, &this->session_->assets,
				"", hud_badge_rect, palette, save.champion_defeated, false);
			draw_ui_text(list, mono_font, "Central Hub",
				labrador::Vector2F(61.0f, 2.0f), palette.accent);
			const std::string currency_str =
				std::to_string(save.currency) + " " + pack.currency_name;
			draw_ui_text(list, small_font,
				truncate_text(resources, small_font, currency_str, 118.0f),
				labrador::Vector2F(61.0f, 17.0f), palette.success);
			const std::string cup_str =
				"CUPS:" + std::to_string(save.tournaments_won);
			const labrador::Vector2F cup_sz = resources.measure_text(small_font, cup_str);
			draw_ui_text(list, small_font, cup_str,
				labrador::Vector2F(std::floor(250.0f - cup_sz.x), 17.0f), palette.accent);
			return;
		}
		if (this->club_index_ >= pack.clubs.size())
		{
			draw_centered_text(list, resources, mono_font,
				labrador::RectangleF(36.0f, 0.0f, 216.0f, 30.0f), "No Clubs", palette.text_muted);
			return;
		}

		const auto& club = pack.clubs[this->club_index_];
		draw_badge_box(list, resources, small_font, &this->session_->assets,
			club.badge_art, hud_badge_rect, palette,
			this->room_.badge_earned, !this->room_.club_unlocked);

		const labrador::Colour title_col = !this->room_.club_unlocked
			? palette.text_muted
			: (club.is_champion
				? palette.accent
				: (this->room_.badge_earned ? palette.success : palette.text));
		const bool has_club_mod = (club.modifier != rules::DuelModifier::none);
		const float club_name_max_w = has_club_mod ? 146.0f : 190.0f;
		draw_ui_text(list, mono_font,
			truncate_text(resources, mono_font, club.name, club_name_max_w),
			labrador::Vector2F(61.0f, 2.0f), title_col);
		if (has_club_mod)
		{
			const world::ModifierInfo& minfo = world::modifier_info(club.modifier);
			const labrador::RectangleF mod_pill(211.0f, 3.0f, 41.0f, 13.0f);
			draw_panel(list, mod_pill,
				this->room_.club_unlocked ? palette.accent : palette.border,
				palette.bg, 1.0f);
			draw_centered_text(list, resources, small_font, mod_pill,
				truncate_text(resources, small_font, minfo.short_tag, mod_pill.width - 4.0f),
				this->room_.club_unlocked ? palette.accent : palette.text_muted);
		}

		const std::string currency_str =
			std::to_string(save.currency) + " " + pack.currency_name;
		draw_ui_text(list, small_font,
			truncate_text(resources, small_font, currency_str, 118.0f),
			labrador::Vector2F(61.0f, 17.0f), palette.success);

		int regular_total = 0;
		for (const auto& c : pack.clubs)
		{
			if (!c.is_champion)
			{
				++regular_total;
			}
		}
		const int regular_earned = world::earned_regular_badge_count(save, pack);
		const std::string badge_str = save.champion_defeated
			? "CROWNED"
			: (std::to_string(regular_earned) + "/" + std::to_string(regular_total) + " BDG");
		const labrador::Vector2F badge_sz = resources.measure_text(small_font, badge_str);
		draw_ui_text(list, small_font, badge_str,
			labrador::Vector2F(std::floor(250.0f - badge_sz.x), 17.0f),
			save.champion_defeated ? palette.accent : palette.text_muted);
	}

	void ClubOverworldState::draw_controls_panel(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours& palette = this->session_->palette;
		const world::CampaignSave& save = this->session_->save;
		const labrador::FontHandle mono_font = this->session_->mono_font;
		const labrador::FontHandle small_font = this->session_->small_font;

		// Active Deck & Bonus Booster strip (y=260..296, height 36px).
		const bool has_free_pack = !save.pending_bonus_boosters.empty();
		const labrador::RectangleF deck_rect =
			has_free_pack ? deck_strip_short_rect : deck_strip_full_rect;
		const ActiveDeckStatus deck_status = this->active_deck_status();
		draw_panel(list, deck_rect,
			deck_status.valid ? palette.border : palette.danger,
			palette.panel, 1.5f);

		draw_ui_text(list, mono_font,
			truncate_text(resources, mono_font, "Deck: " + deck_status.name, deck_rect.width - 26.0f),
			labrador::Vector2F(deck_rect.x + 8.0f, deck_rect.y + 4.0f),
			palette.text);
		const labrador::Colour dot_col = deck_status.valid ? palette.success : palette.danger;
		list.draw_rect(labrador::RectangleF(deck_rect.x + 8.0f, deck_rect.y + 23.0f, 6.0f, 6.0f), dot_col);
		const std::string status_line = deck_status.valid
			? ("READY (" + std::to_string(deck_status.card_count) + " cards)")
			: ("ILLEGAL (" + std::to_string(deck_status.card_count) + ") - FIX");
		draw_ui_text(list, small_font,
			truncate_text(resources, small_font, status_line, deck_rect.width - 36.0f),
			labrador::Vector2F(deck_rect.x + 18.0f, deck_rect.y + 20.0f),
			dot_col);
		draw_centered_text(list, resources, mono_font,
			labrador::RectangleF(deck_rect.x + deck_rect.width - 16.0f, deck_rect.y, 14.0f, deck_rect.height),
			">", deck_status.valid ? palette.text_muted : palette.danger);

		if (has_free_pack)
		{
			const float pulse = 0.5f + 0.5f * std::sin(this->anim_time_ * 5.0f);
			list.draw_rect(
				labrador::RectangleF(
					free_pack_btn.x - 2.0f,
					free_pack_btn.y - 2.0f,
					free_pack_btn.width + 4.0f,
					free_pack_btn.height + 4.0f),
				palette.accent.premultiplied(0.28f + 0.44f * pulse));
			const std::string label = save.pending_bonus_boosters.size() > 1
				? ("FREE x" + std::to_string(save.pending_bonus_boosters.size()))
				: "FREE PACK!";
			draw_button(list, resources, small_font, free_pack_btn,
				label, palette, true, false, true);
		}

		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const float ctrl_eh = std::floor(eh * 0.5f);

		// Handheld console controls panel (y=302..452+eh).
		draw_panel(list, expand_rect_h(controls_panel_rect, eh), palette.border, palette.panel_alt, 1.5f);

		// Virtual D-pad.
		const bool up_active = this->active_dpad_dir_ == FacingDir::up;
		const bool down_active = this->active_dpad_dir_ == FacingDir::down;
		const bool left_active = this->active_dpad_dir_ == FacingDir::left;
		const bool right_active = this->active_dpad_dir_ == FacingDir::right;

		const labrador::RectangleF dpad_c = offset_rect_y(dpad_center_rect, ctrl_eh);
		draw_panel(list, dpad_c, palette.border, palette.panel, 2.0f);
		list.draw_rect(labrador::RectangleF(dpad_c.x + 12.0f, dpad_c.y + 12.0f, 16.0f, 16.0f),
			palette.bg);
		draw_dpad_button(list, resources, mono_font, offset_rect_y(dpad_up_btn, ctrl_eh), "^", up_active, palette);
		draw_dpad_button(list, resources, mono_font, offset_rect_y(dpad_down_btn, ctrl_eh), "v", down_active, palette);
		draw_dpad_button(list, resources, mono_font, offset_rect_y(dpad_left_btn, ctrl_eh), "<", left_active, palette);
		draw_dpad_button(list, resources, mono_font, offset_rect_y(dpad_right_btn, ctrl_eh), ">", right_active, palette);

		// Hub quick-access pills & context action hint above A / B.
		const std::string prompt = this->interact_prompt_label();
		if (this->hub_mode_)
		{
			draw_button(list, resources, small_font,
				offset_rect_y(hub_limited_pill, ctrl_eh), "LIMITED",
				palette, true, false, false);
			draw_button(list, resources, small_font,
				offset_rect_y(hub_puzzles_pill, ctrl_eh), "PUZZLES",
				palette, true, false, false);
			bool has_claimable_bounty = false;
			for (const world::ActiveBounty& slot : save.active_bounties)
			{
				if (slot.completed)
				{
					has_claimable_bounty = true;
					break;
				}
			}
			draw_button(list, resources, small_font,
				offset_rect_y(hub_bounties_pill, ctrl_eh),
				has_claimable_bounty ? "BOUNTIES!" : "BOUNTIES",
				palette, true, has_claimable_bounty, has_claimable_bounty);
			draw_button(list, resources, small_font,
				offset_rect_y(hub_skirmish_pill, ctrl_eh), "SKIRMISH",
				palette, true, false, false);
			draw_centered_text(list, resources, small_font,
				labrador::RectangleF(140.0f, 344.0f + ctrl_eh, 68.0f, 28.0f),
				truncate_text(resources, small_font, prompt, 66.0f),
				this->faced_npc_index().has_value() ? palette.accent : palette.text_muted);
		}
		else
		{
			draw_centered_text(list, resources, small_font,
				labrador::RectangleF(140.0f, 310.0f + ctrl_eh, 134.0f, 22.0f),
				truncate_text(resources, small_font, prompt, 130.0f),
				this->faced_npc_index().has_value() ? palette.accent : palette.text_muted);
		}

		// A button (Interact / Talk) — highlighted accent.
		const labrador::RectangleF a_rect = offset_rect_y(btn_a_rect, ctrl_eh);
		draw_button(list, resources, mono_font, a_rect, "A", palette, true, false, true);
		draw_centered_text(list, resources, small_font,
			labrador::RectangleF(a_rect.x, a_rect.y + a_rect.height + 2.0f, a_rect.width, 14.0f),
			"TALK", palette.accent);

		// B button (Back / Cancel).
		const labrador::RectangleF b_rect = offset_rect_y(btn_b_rect, ctrl_eh);
		draw_button(list, resources, mono_font, b_rect, "B", palette, true, false, false);
		draw_centered_text(list, resources, small_font,
			labrador::RectangleF(b_rect.x, b_rect.y + b_rect.height + 2.0f, b_rect.width, 14.0f),
			"BACK", palette.text_muted);

		// Subtle decorative handheld speaker grille.
		for (int i = 0; i < 4; ++i)
		{
			list.draw_rect(
				labrador::RectangleF(118.0f + static_cast<float>(i) * 7.0f, 439.0f + eh, 3.0f, 6.0f),
				palette.bg);
		}

		// Bottom 5-button nav dock (y=458+eh..506+eh, height 48px).
		draw_button(list, resources, small_font, offset_rect_y(nav_list_btn, eh), "LIST", palette);
		draw_button(list, resources, small_font, offset_rect_y(nav_decks_btn, eh), "DECKS", palette);
		draw_button(list, resources, small_font, offset_rect_y(nav_shop_btn, eh), "SHOP", palette);
		draw_button(list, resources, small_font, offset_rect_y(nav_cards_btn, eh), "CARDS", palette);
		draw_button(list, resources, small_font, offset_rect_y(nav_menu_btn, eh), "MENU", palette);
	}

	void ClubOverworldState::draw_dialogue_panel(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		if (!this->dialogue_npc_index_.has_value() ||
			this->club_index_ >= this->session_->pack.clubs.size())
		{
			return;
		}
		const PaletteColours& palette = this->session_->palette;
		const world::PackData& pack = this->session_->pack;
		const world::CampaignSave& save = this->session_->save;
		const labrador::FontHandle mono_font = this->session_->mono_font;
		const labrador::FontHandle small_font = this->session_->small_font;

		const auto& club = pack.clubs[this->club_index_];
		const auto& npc = club.npcs[*this->dialogue_npc_index_];
		const bool beaten = world::is_npc_defeated(save, npc.id);
		const bool unlocked = this->dialogue_npc_unlocked_;

		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const labrador::RectangleF panel_rect = expand_rect_h(dlg_panel_rect, eh);
		const labrador::RectangleF speech_rect = expand_rect_h(dlg_speech_rect, eh);

		draw_panel(list, panel_rect,
			unlocked ? palette.accent : palette.border,
			palette.panel, 2.5f);
		draw_corner_brackets(list, panel_rect, palette.text.premultiplied(0.35f), 8.0f, 2.0f);

		draw_portrait_box(list, resources, small_font, &this->session_->assets,
			npc.portrait, npc.name, dlg_portrait_rect, palette,
			unlocked ? (beaten ? palette.success : palette.accent) : palette.border);
		if (!unlocked)
		{
			list.draw_rect(
				labrador::RectangleF(
					dlg_portrait_rect.x + 2.0f,
					dlg_portrait_rect.y + 2.0f,
					dlg_portrait_rect.width - 4.0f,
					dlg_portrait_rect.height - 4.0f),
				labrador::Colour::black.premultiplied(0.45f));
		}

		draw_role_pill(list, resources, small_font,
			labrador::RectangleF(88.0f, 272.0f, 68.0f, 16.0f),
			npc.role, palette, !unlocked);
		if (club.modifier != rules::DuelModifier::none)
		{
			const world::ModifierInfo& minfo = world::modifier_info(club.modifier);
			const labrador::RectangleF mod_pill(160.0f, 272.0f, 44.0f, 16.0f);
			draw_panel(list, mod_pill, unlocked ? palette.accent : palette.border,
				palette.bg, 1.0f);
			draw_centered_text(list, resources, small_font, mod_pill,
				truncate_text(resources, small_font, minfo.short_tag, mod_pill.width - 4.0f),
				unlocked ? palette.accent : palette.text_muted);
		}

		const char* status_text = beaten ? "BEATEN" : (unlocked ? "READY" : "LOCKED");
		const labrador::Colour status_col = beaten
			? palette.success
			: (unlocked ? palette.accent : palette.text_muted);
		const labrador::Vector2F status_sz = resources.measure_text(small_font, status_text);
		draw_ui_text(list, small_font, status_text,
			labrador::Vector2F(std::floor(270.0f - status_sz.x), 273.0f), status_col);

		draw_ui_text(list, mono_font,
			truncate_text(resources, mono_font, npc.name, 182.0f),
			labrador::Vector2F(88.0f, 293.0f),
			unlocked ? (beaten ? palette.success : palette.accent) : palette.text_muted);
		draw_ui_text(list, small_font,
			truncate_text(resources, small_font, npc.title, 182.0f),
			labrador::Vector2F(88.0f, 313.0f), palette.text_muted);

		// Recessed RPG speech box.
		draw_panel(list, speech_rect, palette.border, palette.panel_alt, 1.5f);
		draw_ui_text(list, mono_font, this->dialogue_wrapped_text_,
			labrador::Vector2F(speech_rect.x + 8.0f, speech_rect.y + 8.0f),
			unlocked ? palette.text : palette.text_muted);

		// Reward & deck legality preview strip.
		const ActiveDeckStatus deck_status = this->active_deck_status();
		if (unlocked)
		{
			std::string reward_line =
				"+" + std::to_string(npc.reward_currency) + " " + pack.currency_name;
			if (!npc.reward_booster_id.empty())
			{
				if (!beaten)
				{
					const world::BoosterDef* booster =
						world::find_booster(pack, npc.reward_booster_id);
					const std::string booster_name =
						booster != nullptr ? booster->name : npc.reward_booster_id;
					reward_line += "  + " + booster_name;
				}
				else
				{
					reward_line += "  (pack claimed)";
				}
			}
			draw_centered_text(list, resources, small_font,
				labrador::RectangleF(16.0f, 422.0f + eh, 256.0f, 15.0f),
				truncate_text(resources, small_font, reward_line, 250.0f),
				palette.success);

			if (!deck_status.valid)
			{
				draw_centered_text(list, resources, small_font,
					labrador::RectangleF(16.0f, 437.0f + eh, 256.0f, 14.0f),
					"Active deck invalid - fix in DECKS",
					palette.danger);
			}
			else if (club.modifier == rules::DuelModifier::pauper ||
				club.modifier == rules::DuelModifier::singleton)
			{
				const world::ModifierLegalityResult mod_check = world::validate_deck_for_modifier(
					active_deck_entries(save, pack), pack, club.modifier);
				if (!mod_check.legal)
				{
					const world::ModifierInfo& minfo = world::modifier_info(club.modifier);
					draw_centered_text(list, resources, small_font,
						labrador::RectangleF(16.0f, 437.0f + eh, 256.0f, 14.0f),
						truncate_text(resources, small_font,
							"Illegal for " + minfo.label + " - fix in DECKS", 250.0f),
						palette.danger);
				}
			}
		}
		else
		{
			draw_centered_text(list, resources, small_font,
				labrador::RectangleF(16.0f, 425.0f + eh, 256.0f, 20.0f),
				this->room_.club_unlocked
					? "Beat club regulars to unlock this duel"
					: badge_unlock_message(club.required_badges),
				palette.accent);
		}

		if (unlocked)
		{
			const bool can_rematch = beaten &&
				(npc.role == world::NpcRole::leader || npc.role == world::NpcRole::champion);
			if (can_rematch)
			{
				draw_button(list, resources, small_font, offset_rect_y(dlg_rematch_btn, eh),
					this->dialogue_rematch_mode_ ? "REMATCH * ON" : "REMATCH *",
					palette, true, this->dialogue_rematch_mode_, this->dialogue_rematch_mode_);
			}
			draw_button(list, resources, mono_font, offset_rect_y(dlg_duel_btn, eh),
				(can_rematch && this->dialogue_rematch_mode_) ? "REMATCH!" : "DUEL!",
				palette, true, false, true);
		}
		else
		{
			draw_button(list, resources, mono_font, offset_rect_y(dlg_duel_btn, eh), "LOCKED",
				palette, false, false, false);
		}
		draw_button(list, resources, mono_font, offset_rect_y(dlg_close_btn, eh), "CLOSE", palette);
		if (this->session_->last_ui_input().show_focus_ring())
		{
			const bool can_rematch = unlocked && beaten &&
				(npc.role == world::NpcRole::leader || npc.role == world::NpcRole::champion);
			labrador::RectangleF target = offset_rect_y(dlg_close_btn, eh);
			if (this->dialogue_focus_ == 2 && can_rematch)
			{
				target = offset_rect_y(dlg_rematch_btn, eh);
			}
			else if (this->dialogue_focus_ == 0 && unlocked)
			{
				target = offset_rect_y(dlg_duel_btn, eh);
			}
			draw_focus_ring(list, target, palette, this->anim_time_);
		}
	}

	void ClubOverworldState::draw(labrador::Renderer& renderer) const
	{
		renderer.set_view_count(1);
		labrador::DrawList list = renderer.view(0);
		if (!list.valid())
		{
			return;
		}

		const labrador::RenderResources& resources = *this->session_->app->render_resources();
		const PaletteColours& palette = this->session_->palette;
		const labrador::FontHandle small_font = this->session_->small_font;

		list.set_viewport(this->viewport_);
		list.set_camera(this->camera_);
		list.set_filter(labrador::TextureFilter::point);

		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
			palette.bg);

		// Top half (y=0..256): 2x zoomed walkable 9x8 pixel room + HUD bar.
		this->draw_room(list, resources);
		if (this->session_->last_ui_input().show_focus_ring() &&
			!this->dialogue_npc_index_.has_value())
		{
			const GridPos ahead = step_pos(this->player_pos_, this->player_facing_);
			const bool facing_interactable =
				npc_at(this->room_, ahead) != nullptr ||
				station_at(this->room_, ahead) != nullptr ||
				ahead == this->room_.plinth_pos ||
				ahead == this->room_.door_left ||
				ahead == this->room_.door_right ||
				ahead == this->room_.door_bottom;
			const GridPos ring_pos = facing_interactable ? ahead : this->player_pos_;
			draw_focus_ring(
				list,
				labrador::RectangleF(
					static_cast<float>(ring_pos.x) * overworld_tile_px + 1.0f,
					static_cast<float>(ring_pos.y) * overworld_tile_px + 1.0f,
					overworld_tile_px - 2.0f,
					overworld_tile_px - 2.0f),
				palette,
				this->anim_time_);
		}
		this->draw_top_hud(list, resources);

		// Crisp horizontal handheld bezel divider.
		list.draw_rect(labrador::RectangleF(0.0f, room_height_px - 1.0f, logical_width, 3.0f),
			palette.border);

		// Bottom half (y=256..512): Dialogue box OR handheld controls + nav dock.
		if (this->dialogue_npc_index_.has_value())
		{
			this->draw_dialogue_panel(list, resources);
		}
		else
		{
			this->draw_controls_panel(list, resources);
		}

		// Toast overlay sits cleanly below top HUD bar over wall/top margin.
		if (this->toast_timer_ > 0.0f && !this->toast_text_.empty())
		{
			const labrador::RectangleF toast_rect(16.0f, 36.0f, 256.0f, 26.0f);
			draw_panel(list, toast_rect, palette.accent, palette.bg, 1.5f);
			draw_centered_text(list, resources, small_font, toast_rect,
				truncate_text(resources, small_font, this->toast_text_, 244.0f),
				palette.accent);
		}

		this->transition_.draw(
			list, logical_width, this->view_height_, this->session_->save.reduce_motion);
	}
}
