#include "game/states/club_overworld_state.h"
#include "rules/compact_sort.h"

#include "engine/core/state_context.h"
#include "engine/math/rectanglef.h"
#include "engine/render/render_resources.h"
#include "game/post_duel_routing.h"
#include "game/spire_io.h"
#include "game/states/booster_open_state.h"
#include "game/states/bounty_board_state.h"
#include "game/states/card_gallery_state.h"
#include "game/states/club_hall_state.h"
#include "game/states/deck_builder_state.h"
#include "game/states/duel_state.h"
#include "game/states/limited_state.h"
#include "game/states/profile_state.h"
#include "game/states/puzzle_state.h"
#include "game/states/settings_state.h"
#include "game/states/shop_state.h"
#include "game/states/skirmish_state.h"
#include "game/states/spire_state.h"
#include "game/states/title_state.h"
#include "game/states/tournament_state.h"
#include "game/states/victory_state.h"
#include "world/campaign.h"
#include "world/club.h"
#include "world/modifiers.h"
#include "world/narrative.h"
#include "world/pack.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace manaclub::game
{
namespace
{
	template <std::size_t Cap> struct FixedBuf
	{
		char data[Cap]{};
		std::size_t len = 0;

		void push(std::string_view s) noexcept
		{
			const std::size_t n = std::min(s.size(), Cap - this->len);
			if (n > 0u)
			{
				std::memcpy(this->data + this->len, s.data(), n);
				this->len += n;
			}
		}

		template <typename Int> void push_int(Int v) noexcept
		{
			const auto res = std::to_chars(this->data + this->len, this->data + Cap, v);
			if (res.ec == std::errc{})
			{
				this->len = static_cast<std::size_t>(res.ptr - this->data);
			}
		}

		std::string_view view() const noexcept
		{
			return std::string_view(this->data, this->len);
		}
	};

	constexpr float step_duration_sec = 0.14f;
	constexpr float room_height_px =
		static_cast<float>(overworld_room_height) * overworld_tile_px; // 256px
	constexpr std::size_t map_clubs_per_page = 4;

	// Top HUD bar sits neatly over row 0 (top wall, y=0..32).
	const labrador::RectangleF hud_bar_rect(0.0f, 0.0f, logical_width, 32.0f);
	const labrador::RectangleF hud_prev_btn(0.0f, 0.0f, 32.0f, 32.0f);
	const labrador::RectangleF hud_title_btn(32.0f, 0.0f, 224.0f, 32.0f);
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

	// Hub quick-access MODES button positioned cleanly above A/B.
	const labrador::RectangleF hub_modes_btn(140.0f, 306.0f, 132.0f, 34.0f);

	// Hub Modes Drawer overlay (rows >= 40px tall).
	constexpr std::size_t modes_item_count = 8; // 0..6 = modes, 7 = CLOSE
	const labrador::RectangleF modes_panel_rect(12.0f, 20.0f, 264.0f, 472.0f);
	const labrador::RectangleF modes_close_btn(24.0f, 434.0f, 240.0f, 44.0f);

	labrador::RectangleF modes_row_rect(std::size_t index) noexcept
	{
		return labrador::RectangleF(24.0f, 58.0f + static_cast<float>(index) * 48.0f, 240.0f,
									42.0f);
	}

	// Clubhouse Beat Sheet overlay rects (bottom dialogue panel y=262..504).
	const labrador::RectangleF beat_skip_btn(214.0f, 270.0f, 58.0f, 24.0f);
	const labrador::RectangleF beat_choice_0_btn(16.0f, 414.0f, 256.0f, 38.0f);
	const labrador::RectangleF beat_choice_1_btn(16.0f, 456.0f, 256.0f, 38.0f);
	const labrador::RectangleF beat_next_btn(16.0f, 454.0f, 256.0f, 42.0f);

	// Bottom 5-button nav dock (matches ClubHallState).
	const labrador::RectangleF nav_list_btn(8.0f, 458.0f, 52.0f, 48.0f);
	const labrador::RectangleF nav_decks_btn(63.0f, 458.0f, 52.0f, 48.0f);
	const labrador::RectangleF nav_shop_btn(118.0f, 458.0f, 52.0f, 48.0f);
	const labrador::RectangleF nav_cards_btn(173.0f, 458.0f, 52.0f, 48.0f);
	const labrador::RectangleF nav_menu_btn(228.0f, 458.0f, 52.0f, 48.0f);

	// Dialogue & Prop Inspection Mode layout (replaces bottom half y=256..512).
	const labrador::RectangleF dlg_panel_rect(8.0f, 262.0f, 272.0f, 242.0f);
	const labrador::RectangleF dlg_portrait_rect(16.0f, 270.0f, 64.0f, 64.0f);
	const labrador::RectangleF dlg_speech_rect(16.0f, 340.0f, 256.0f, 78.0f);
	const labrador::RectangleF dlg_duel_btn(16.0f, 454.0f, 124.0f, 42.0f);
	const labrador::RectangleF dlg_rematch_btn(16.0f, 422.0f, 124.0f, 26.0f);
	const labrador::RectangleF dlg_close_btn(148.0f, 454.0f, 124.0f, 42.0f);
	const labrador::RectangleF prop_body_rect(16.0f, 304.0f, 256.0f, 140.0f);
	const labrador::RectangleF prop_close_btn(16.0f, 454.0f, 256.0f, 42.0f);

	// Portrait Node Fast-Travel Map Overlay (full screen 288x512+eh).
	const labrador::RectangleF map_panel_rect(8.0f, 14.0f, 272.0f, 484.0f);
	const labrador::RectangleF map_hub_rect(18.0f, 48.0f, 252.0f, 48.0f);
	const labrador::RectangleF map_page_prev_btn(76.0f, 420.0f, 32.0f, 24.0f);
	const labrador::RectangleF map_page_label_rect(112.0f, 420.0f, 64.0f, 24.0f);
	const labrador::RectangleF map_page_next_btn(180.0f, 420.0f, 32.0f, 24.0f);
	const labrador::RectangleF map_list_btn(18.0f, 450.0f, 122.0f, 38.0f);
	const labrador::RectangleF map_close_btn(148.0f, 450.0f, 122.0f, 38.0f);

	labrador::RectangleF map_club_node_rect(std::size_t slot) noexcept
	{
		return labrador::RectangleF(38.0f, 110.0f + static_cast<float>(slot) * 76.0f, 232.0f,
									68.0f);
	}

	const char* facing_key_name(FacingDir dir) noexcept
	{
		switch (dir)
		{
		case FacingDir::down:
			return "down";
		case FacingDir::up:
			return "up";
		case FacingDir::left:
			return "left";
		case FacingDir::right:
			return "right";
		}
		return "down";
	}

	const char* station_sprite_key(RoomStationKind kind) noexcept
	{
		switch (kind)
		{
		case RoomStationKind::shop:
			return "station_shop";
		case RoomStationKind::deck_pc:
			return "station_deck";
		case RoomStationKind::tournament:
			return "station_tournament";
		case RoomStationKind::trophy_plinth:
			return "station_trophy";
		case RoomStationKind::club_directory:
			return "station_directory";
		case RoomStationKind::limited:
			return "station_limited";
		case RoomStationKind::puzzles:
			return "station_puzzles";
		case RoomStationKind::bounties:
			return "station_bounties";
		case RoomStationKind::skirmish:
			return "station_skirmish";
		case RoomStationKind::spire:
			return "station_spire";
		}
		return "station_shop";
	}

	const char* prop_prompt_label(const RoomProp& prop) noexcept
	{
		if (prop.club_prop_kind.has_value())
		{
			switch (*prop.club_prop_kind)
			{
			case world::ClubPropKind::bookshelf:
				return "A: Books";
			case world::ClubPropKind::chalkboard:
				return "A: Board";
			case world::ClubPropKind::brazier:
				return "A: Brazier";
			case world::ClubPropKind::banner:
				return "A: Banner";
			case world::ClubPropKind::trophy_case:
				return "A: Trophy";
			case world::ClubPropKind::desk:
				return "A: Desk";
			case world::ClubPropKind::plant:
				return "A: Plant";
			case world::ClubPropKind::sign:
				return "A: Sign";
			}
		}
		switch (prop.kind)
		{
		case RoomPropKind::signpost:
			return "A: Sign";
		case RoomPropKind::rule_board:
			return "A: Rules";
		case RoomPropKind::duel_table:
			return "A: Table";
		case RoomPropKind::bookshelf:
			return "A: Archive";
		case RoomPropKind::banner:
			return "A: Banner";
		}
		return "A: Inspect";
	}

	const char*
	prop_kind_badge(RoomPropKind kind,
					std::optional<world::ClubPropKind> club_kind = std::nullopt) noexcept
	{
		if (club_kind.has_value())
		{
			switch (*club_kind)
			{
			case world::ClubPropKind::bookshelf:
				return "BOOKS";
			case world::ClubPropKind::chalkboard:
				return "BOARD";
			case world::ClubPropKind::brazier:
				return "BRAZIER";
			case world::ClubPropKind::banner:
				return "BANNER";
			case world::ClubPropKind::trophy_case:
				return "TROPHY";
			case world::ClubPropKind::desk:
				return "DESK";
			case world::ClubPropKind::plant:
				return "PLANT";
			case world::ClubPropKind::sign:
				return "SIGN";
			}
		}
		switch (kind)
		{
		case RoomPropKind::signpost:
			return "SIGN";
		case RoomPropKind::rule_board:
			return "RULES";
		case RoomPropKind::duel_table:
			return "TABLE";
		case RoomPropKind::bookshelf:
			return "ARCHIVE";
		case RoomPropKind::banner:
			return "BANNER";
		}
		return "INFO";
	}

	bool npc_has_secret_gate(const world::NpcDef& npc) noexcept
	{
		return npc.unlock_condition.has_value() && (npc.unlock_condition->has_requirements() ||
													npc.unlock_condition->hidden_until_unlocked);
	}

	bool can_npc_rematch(const world::CampaignSave& save, const world::NpcDef& npc) noexcept
	{
		return world::is_npc_defeated(save, npc.id) &&
			   (npc.role == world::NpcRole::leader || npc.role == world::NpcRole::champion ||
				!npc.rematch_deck_id.empty());
	}

	bool club_has_secret_alert(const world::CampaignSave& save, const world::PackData& pack,
							   const world::ClubDef& club) noexcept
	{
		if (!world::is_club_unlocked(save, pack, club.id))
		{
			return false;
		}
		for (const world::NpcDef& npc : club.npcs)
		{
			if (!npc_has_secret_gate(npc))
			{
				continue;
			}
			if (world::is_npc_visible(save, pack, club.id, npc.id) &&
				world::is_npc_unlocked(save, pack, club.id, npc.id) &&
				!world::is_npc_defeated(save, npc.id))
			{
				return true;
			}
		}
		return false;
	}

	const char* visitor_sprite_key(world::HubVisitorKind kind) noexcept
	{
		switch (kind)
		{
		case world::HubVisitorKind::club_scout:
			return "visitor_club_scout";
		case world::HubVisitorKind::card_trader:
			return "visitor_card_trader";
		}
		return "visitor_club_scout";
	}

	void draw_alert_badge_pip(labrador::DrawList& list, const labrador::RenderResources& resources,
							  labrador::FontHandle small_font, float tile_x, float tile_y,
							  const PaletteColours& palette, float anim_time, bool reduce_motion,
							  std::vector<DeferredUiText>* deferred_text = nullptr)
	{
		const float bob = reduce_motion ? 0.0f : (std::sin(anim_time * 6.0f) * 1.5f);
		const bool flash = !reduce_motion && (std::sin(anim_time * 8.0f) > 0.0f);
		const labrador::Colour fill = flash ? palette.danger : palette.accent;
		const labrador::Colour border = flash ? palette.accent : palette.danger;
		const labrador::RectangleF pip(tile_x + 18.0f, std::floor(tile_y - 4.0f + bob), 12.0f,
									   12.0f);
		draw_panel(list, pip, border, fill, 1.0f);
		const labrador::Colour ink = contrasting_ink(fill);
		if (deferred_text != nullptr)
		{
			deferred_text->push_back(
				DeferredUiText{small_font, "!", labrador::Vector2F::zero, pip, ink, true});
		}
		else
		{
			draw_centered_text(list, resources, small_font, pip, "!", ink);
		}
	}

	labrador::Colour mix_colour(const labrador::Colour& a, const labrador::Colour& b,
								float t) noexcept
	{
		return labrador::Colour(a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t,
								1.0f);
	}

	const char* role_label(world::NpcRole role) noexcept
	{
		switch (role)
		{
		case world::NpcRole::member:
			return "MEMBER";
		case world::NpcRole::leader:
			return "LEADER";
		case world::NpcRole::champion:
			return "CHAMPION";
		case world::NpcRole::rival:
			return "RIVAL";
		}
		return "MEMBER";
	}

	void draw_role_pill(labrador::DrawList& list, const labrador::RenderResources& resources,
						labrador::FontHandle small_font, const labrador::RectangleF& rect,
						world::NpcRole role, const PaletteColours& palette, bool dimmed)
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
			else if (role == world::NpcRole::rival)
			{
				border = palette.accent;
				fill = palette.mana_colors[2];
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

	std::string npc_lock_reason(const world::CampaignSave& save, const world::PackData& pack,
								const world::ClubDef& club, const world::NpcDef& npc,
								bool club_unlocked, bool short_label)
	{
		if (!club_unlocked)
		{
			if (short_label)
			{
				return badge_unlock_message(club.required_badges);
			}
			return badge_unlock_message(club.required_badges) + " to challenge " + club.name + ".";
		}

		for (const world::QuestDef& quest : pack.quests)
		{
			if (quest.unlocks_npc_id.empty() || quest.unlocks_npc_id != npc.id)
			{
				continue;
			}
			const bool done =
				std::find(save.completed_quest_ids.begin(), save.completed_quest_ids.end(),
						  quest.id) != save.completed_quest_ids.end();
			if (!done)
			{
				const std::string& qname = quest.title.empty() ? quest.id : quest.title;
				return short_label
						   ? ("Quest: " + qname)
						   : ("Complete quest \"" + qname + "\" to challenge " + npc.name + ".");
			}
		}

		if (npc.unlock_condition.has_value() && npc.unlock_condition->has_requirements() &&
			!world::check_npc_unlock_condition(save, pack, *npc.unlock_condition))
		{
			const world::NpcUnlockCondition& cond = *npc.unlock_condition;
			std::string req;
			auto append_req = [&req](const std::string& part)
			{
				if (!req.empty())
				{
					req += ", ";
				}
				req += part;
			};
			if (world::earned_regular_badge_count(save, pack) < cond.min_badges)
			{
				append_req(std::to_string(cond.min_badges) +
						   (cond.min_badges == 1 ? " badge" : " badges"));
			}
			if (cond.require_champion && !save.champion_defeated)
			{
				append_req("Champion");
			}
			if (save.tournaments_won < cond.min_tournaments_won)
			{
				append_req(std::to_string(cond.min_tournaments_won) +
						   (cond.min_tournaments_won == 1 ? " cup" : " cups"));
			}
			if (save.best_win_streak < cond.min_win_streak)
			{
				append_req(std::to_string(cond.min_win_streak) + "-win streak");
			}
			if (cond.min_collection_pct > 0)
			{
				const int total = world::collection_total_unique(pack);
				const int pct =
					(total > 0) ? (world::collection_unique_owned(save, pack) * 100) / total : 0;
				if (pct < cond.min_collection_pct)
				{
					append_req(std::to_string(cond.min_collection_pct) + "% cards");
				}
			}
			if (!req.empty())
			{
				return short_label ? ("Req: " + req)
								   : ("Unlock req: " + req + " to challenge " + npc.name + ".");
			}
		}

		return short_label ? "Beat club regulars to unlock this duel"
						   : ("Defeat the club regulars first to challenge " + npc.name + ".");
	}

	int count_claimable_bounties(const world::CampaignSave& save) noexcept
	{
		int count = 0;
		for (const world::ActiveBounty& b : save.active_bounties)
		{
			const int target = std::max(1, b.target_value);
			if (b.completed || b.progress >= target)
			{
				++count;
			}
		}
		return count;
	}

	int count_unsolved_puzzles(const world::CampaignSave& save,
							   const world::PackData& pack) noexcept
	{
		int unsolved = 0;
		for (const world::PuzzleDef& p : pack.puzzles)
		{
			if (!world::is_puzzle_solved(save, p.id))
			{
				++unsolved;
			}
		}
		return unsolved;
	}

	int count_regular_clubs(const world::PackData& pack) noexcept
	{
		int count = 0;
		for (const world::ClubDef& c : pack.clubs)
		{
			if (!c.is_champion)
			{
				++count;
			}
		}
		return count;
	}

	struct VisibleNpcCounts
	{
		int defeated = 0;
		int total = 0;
	};

	VisibleNpcCounts count_visible_club_npcs(const world::CampaignSave& save,
											 const world::PackData& pack,
											 const world::ClubDef& club) noexcept
	{
		VisibleNpcCounts counts;
		for (const world::NpcDef& npc : club.npcs)
		{
			if (!world::is_npc_visible(save, pack, club.id, npc.id))
			{
				continue;
			}
			++counts.total;
			if (world::is_npc_defeated(save, npc.id))
			{
				++counts.defeated;
			}
		}
		return counts;
	}

	std::vector<world::DeckEntry> active_deck_entries(const world::CampaignSave& save,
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
			entries.push_back(world::DeckEntry{cid, count});
		}
		return entries;
	}

	const std::vector<world::DeckEntry>&
	active_deck_sideboard(const world::CampaignSave& save) noexcept
	{
		if (save.active_deck_slot >= 0 &&
			static_cast<std::size_t>(save.active_deck_slot) < save.custom_decks.size())
		{
			return save.custom_decks[static_cast<std::size_t>(save.active_deck_slot)].sideboard;
		}
		static const std::vector<world::DeckEntry> empty;
		return empty;
	}

	labrador::RectangleF tile_rect(int tx, int ty) noexcept
	{
		return labrador::RectangleF(static_cast<float>(tx) * overworld_tile_px,
									static_cast<float>(ty) * overworld_tile_px, overworld_tile_px,
									overworld_tile_px);
	}

	void draw_corner_brackets(labrador::DrawList& list, const labrador::RectangleF& rect,
							  const labrador::Colour& colour, float arm = 6.0f, float thick = 2.0f)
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

	void draw_wall_tile(labrador::DrawList& list, const labrador::RectangleF& r, int tx, int ty,
						const ClubRoomTheme& theme, const ClubRoom& room)
	{
		const labrador::Colour dark_mortar =
			mix_colour(theme.wall_base, labrador::Colour::black, 0.35f);
		const labrador::Colour brick_alt =
			mix_colour(theme.wall_base, labrador::Colour::white, 0.06f);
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
					list.draw_rect(labrador::RectangleF(x0, by + 1.0f, x1 - x0, 6.0f),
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

	void draw_floor_tile(labrador::DrawList& list, const labrador::RectangleF& r, int tx, int ty,
						 const ClubRoomTheme& theme)
	{
		const bool light_tile = ((tx + ty) & 1) == 0;
		const labrador::Colour base = light_tile ? theme.floor_light : theme.floor_dark;
		const labrador::Colour speck = mix_colour(base, labrador::Colour::black, 0.14f);
		const labrador::Colour sheen = mix_colour(base, labrador::Colour::white, 0.08f);

		list.draw_rect(r, base);
		list.draw_rect(labrador::RectangleF(r.x, r.y, 32.0f, 2.0f), sheen);
		list.draw_rect(labrador::RectangleF(r.x, r.y + 16.0f, 32.0f, 2.0f), speck);
		list.draw_rect(labrador::RectangleF(r.x + 16.0f, r.y, 2.0f, 32.0f), speck);
		list.draw_rect(labrador::RectangleF(r.x + 4.0f, r.y + 6.0f, 4.0f, 2.0f), speck);
		list.draw_rect(labrador::RectangleF(r.x + 22.0f, r.y + 22.0f, 4.0f, 2.0f), sheen);
	}

	void draw_carpet_tile_base(labrador::DrawList& list, const labrador::RectangleF& r, int tx,
							   int ty, const ClubRoom& room, const ClubRoomTheme& theme)
	{
		list.draw_rect(r, theme.carpet_main);
		const labrador::Colour inner =
			mix_colour(theme.carpet_main, labrador::Colour::white, 0.12f);
		list.draw_rect(labrador::RectangleF(r.x + 4.0f, r.y + 4.0f, 24.0f, 24.0f), inner);

		const auto is_carpet_like = [&](int nx, int ny) noexcept
		{
			const RoomTile t = tile_at(room, GridPos{nx, ny});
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

	void draw_carpet_diamond_polygon(labrador::DrawList& list, const labrador::RectangleF& r,
									 const ClubRoomTheme& theme)
	{
		const std::array<labrador::Vector2F, 4> diamond = {{
			labrador::Vector2F(r.x + 16.0f, r.y + 10.0f),
			labrador::Vector2F(r.x + 22.0f, r.y + 16.0f),
			labrador::Vector2F(r.x + 16.0f, r.y + 22.0f),
			labrador::Vector2F(r.x + 10.0f, r.y + 16.0f),
		}};
		list.draw_polygon(diamond, theme.carpet_trim.premultiplied(0.55f));
	}

	void draw_table_tile_fallback(labrador::DrawList& list, const labrador::RectangleF& r,
								  const ClubRoomTheme& theme)
	{
		// Ground shadow under duel table.
		list.draw_rect(labrador::RectangleF(r.x + 2.0f, r.y + 24.0f, 28.0f, 6.0f),
					   labrador::Colour::black.premultiplied(0.38f));

		const labrador::Colour wood_dark =
			mix_colour(theme.table_wood, labrador::Colour::black, 0.35f);
		list.draw_rect(labrador::RectangleF(r.x + 4.0f, r.y + 20.0f, 4.0f, 8.0f), wood_dark);
		list.draw_rect(labrador::RectangleF(r.x + 24.0f, r.y + 20.0f, 4.0f, 8.0f), wood_dark);

		list.draw_rect(labrador::RectangleF(r.x + 2.0f, r.y + 4.0f, 28.0f, 18.0f), wood_dark);
		list.draw_rect(labrador::RectangleF(r.x + 4.0f, r.y + 6.0f, 24.0f, 14.0f),
					   theme.table_wood);
		list.draw_rect(labrador::RectangleF(r.x + 6.0f, r.y + 8.0f, 20.0f, 10.0f),
					   theme.table_felt);

		list.draw_rect(labrador::RectangleF(r.x + 15.0f, r.y + 8.0f, 2.0f, 10.0f),
					   labrador::Colour(236, 232, 218).premultiplied(0.45f));
		list.draw_rect(labrador::RectangleF(r.x + 8.0f, r.y + 10.0f, 4.0f, 6.0f),
					   labrador::Colour(236, 224, 188));
		list.draw_rect(labrador::RectangleF(r.x + 20.0f, r.y + 10.0f, 4.0f, 6.0f),
					   labrador::Colour(214, 184, 118));
	}

	void draw_prop_fallback_quads(labrador::DrawList& list, labrador::FontHandle small_font,
								  const RoomProp& prop, const ClubRoomTheme& theme,
								  const PaletteColours& palette, float anim_time,
								  bool reduce_motion, std::vector<DeferredUiText>& deferred_text)
	{
		if (prop.kind == RoomPropKind::duel_table && !prop.club_prop_kind.has_value())
		{
			// Overlaid cleanly by RoomTile::table rendering.
			return;
		}
		const labrador::RectangleF r = tile_rect(prop.pos.x, prop.pos.y);
		const labrador::Colour wood_dark =
			mix_colour(theme.table_wood, labrador::Colour::black, 0.38f);
		const labrador::Colour paper(236, 230, 212);

		if (prop.club_prop_kind.has_value())
		{
			switch (*prop.club_prop_kind)
			{
			case world::ClubPropKind::bookshelf:
			{
				const float sy = (prop.pos.y == 0) ? (r.y + 32.0f) : (r.y + 2.0f);
				const float sh = (prop.pos.y == 0) ? 18.0f : 26.0f;
				list.draw_rect(labrador::RectangleF(r.x + 3.0f, sy, 26.0f, sh), wood_dark);
				list.draw_rect(labrador::RectangleF(r.x + 4.0f, sy, 24.0f, 2.0f), theme.table_wood);
				list.draw_rect(labrador::RectangleF(r.x + 5.0f, sy + 2.0f, 22.0f, 6.0f),
							   palette.bg);
				list.draw_rect(labrador::RectangleF(r.x + 5.0f, sy + 10.0f, 22.0f, 6.0f),
							   palette.bg);
				list.draw_rect(labrador::RectangleF(r.x + 6.0f, sy + 3.0f, 3.0f, 5.0f),
							   palette.danger);
				list.draw_rect(labrador::RectangleF(r.x + 10.0f, sy + 2.0f, 3.0f, 6.0f),
							   palette.mana_colors[1]);
				list.draw_rect(labrador::RectangleF(r.x + 14.0f, sy + 3.0f, 3.0f, 5.0f),
							   palette.accent);
				list.draw_rect(labrador::RectangleF(r.x + 19.0f, sy + 2.0f, 3.0f, 6.0f),
							   palette.success);
				list.draw_rect(labrador::RectangleF(r.x + 23.0f, sy + 3.0f, 3.0f, 5.0f), paper);
				list.draw_rect(labrador::RectangleF(r.x + 6.0f, sy + 11.0f, 4.0f, 5.0f),
							   palette.mana_colors[2]);
				list.draw_rect(labrador::RectangleF(r.x + 11.0f, sy + 10.0f, 3.0f, 6.0f),
							   palette.accent);
				list.draw_rect(labrador::RectangleF(r.x + 16.0f, sy + 11.0f, 3.0f, 5.0f),
							   palette.danger);
				list.draw_rect(labrador::RectangleF(r.x + 20.0f, sy + 10.0f, 4.0f, 6.0f),
							   palette.mana_colors[1]);
				return;
			}
			case world::ClubPropKind::chalkboard:
			{
				list.draw_rect(labrador::RectangleF(r.x + 4.0f, r.y + 24.0f, 24.0f, 6.0f),
							   labrador::Colour::black.premultiplied(0.40f));
				list.draw_rect(labrador::RectangleF(r.x + 7.0f, r.y + 20.0f, 3.0f, 8.0f),
							   wood_dark);
				list.draw_rect(labrador::RectangleF(r.x + 22.0f, r.y + 20.0f, 3.0f, 8.0f),
							   wood_dark);
				list.draw_rect(labrador::RectangleF(r.x + 2.0f, r.y + 4.0f, 28.0f, 18.0f),
							   wood_dark);
				list.draw_rect(labrador::RectangleF(r.x + 4.0f, r.y + 6.0f, 24.0f, 14.0f),
							   labrador::Colour(28, 56, 46));
				list.draw_rect(labrador::RectangleF(r.x + 6.0f, r.y + 8.0f, 14.0f, 2.0f), paper);
				list.draw_rect(labrador::RectangleF(r.x + 6.0f, r.y + 12.0f, 18.0f, 1.5f),
							   paper.premultiplied(0.75f));
				list.draw_rect(labrador::RectangleF(r.x + 6.0f, r.y + 15.0f, 10.0f, 1.5f),
							   palette.accent.premultiplied(0.85f));
				list.draw_rect(labrador::RectangleF(r.x + 4.0f, r.y + 20.0f, 24.0f, 2.0f),
							   theme.table_wood);
				return;
			}
			case world::ClubPropKind::brazier:
			{
				list.draw_rect(labrador::RectangleF(r.x + 6.0f, r.y + 24.0f, 20.0f, 5.0f),
							   labrador::Colour::black.premultiplied(0.42f));
				const labrador::Colour iron(54, 58, 70);
				const labrador::Colour iron_hi(104, 112, 128);
				list.draw_rect(labrador::RectangleF(r.x + 12.0f, r.y + 18.0f, 8.0f, 9.0f), iron);
				list.draw_rect(labrador::RectangleF(r.x + 8.0f, r.y + 25.0f, 16.0f, 3.0f), iron);
				list.draw_rect(labrador::RectangleF(r.x + 6.0f, r.y + 12.0f, 20.0f, 7.0f), iron);
				list.draw_rect(labrador::RectangleF(r.x + 8.0f, r.y + 12.0f, 16.0f, 2.0f), iron_hi);
				const float flicker = reduce_motion ? 0.0f : (std::sin(anim_time * 9.0f) * 1.5f);
				const float flame_h = std::max(5.0f, 7.0f + flicker);
				list.draw_rect(
					labrador::RectangleF(r.x + 9.0f, r.y + 12.0f - flame_h, 14.0f, flame_h),
					palette.danger);
				list.draw_rect(labrador::RectangleF(r.x + 11.0f, r.y + 11.0f - flame_h * 0.7f,
													10.0f, flame_h * 0.7f),
							   palette.accent);
				list.draw_rect(labrador::RectangleF(r.x + 13.0f, r.y + 9.0f, 6.0f, 4.0f),
							   labrador::Colour(254, 244, 198));
				return;
			}
			case world::ClubPropKind::banner:
			{
				const float by = (prop.pos.y == 0) ? (r.y + 28.0f) : (r.y + 4.0f);
				list.draw_rect(labrador::RectangleF(r.x + 7.0f, by, 18.0f, 2.0f),
							   theme.carpet_trim);
				list.draw_rect(labrador::RectangleF(r.x + 9.0f, by + 2.0f, 14.0f, 12.0f),
							   theme.carpet_main);
				list.draw_rect(labrador::RectangleF(r.x + 11.0f, by + 14.0f, 10.0f, 3.0f),
							   theme.carpet_main);
				list.draw_rect(labrador::RectangleF(r.x + 13.0f, by + 17.0f, 6.0f, 2.0f),
							   theme.carpet_main);
				list.draw_rect(labrador::RectangleF(r.x + 14.0f, by + 5.0f, 4.0f, 6.0f),
							   theme.carpet_trim);
				return;
			}
			case world::ClubPropKind::trophy_case:
			{
				list.draw_rect(labrador::RectangleF(r.x + 4.0f, r.y + 24.0f, 24.0f, 6.0f),
							   labrador::Colour::black.premultiplied(0.42f));
				list.draw_rect(labrador::RectangleF(r.x + 4.0f, r.y + 3.0f, 24.0f, 24.0f),
							   wood_dark);
				list.draw_rect(labrador::RectangleF(r.x + 6.0f, r.y + 5.0f, 20.0f, 14.0f),
							   labrador::Colour(52, 82, 108));
				list.draw_rect(labrador::RectangleF(r.x + 8.0f, r.y + 6.0f, 3.0f, 10.0f),
							   labrador::Colour(188, 224, 242).premultiplied(0.45f));
				// Golden trophy cup inside display case.
				list.draw_rect(labrador::RectangleF(r.x + 12.0f, r.y + 8.0f, 8.0f, 5.0f),
							   palette.accent);
				list.draw_rect(labrador::RectangleF(r.x + 14.0f, r.y + 13.0f, 4.0f, 3.0f),
							   palette.accent);
				list.draw_rect(labrador::RectangleF(r.x + 11.0f, r.y + 16.0f, 10.0f, 2.0f),
							   palette.accent);
				list.draw_rect(labrador::RectangleF(r.x + 5.0f, r.y + 19.0f, 22.0f, 6.0f),
							   theme.table_wood);
				return;
			}
			case world::ClubPropKind::desk:
			{
				list.draw_rect(labrador::RectangleF(r.x + 2.0f, r.y + 24.0f, 28.0f, 6.0f),
							   labrador::Colour::black.premultiplied(0.38f));
				list.draw_rect(labrador::RectangleF(r.x + 4.0f, r.y + 19.0f, 4.0f, 9.0f),
							   wood_dark);
				list.draw_rect(labrador::RectangleF(r.x + 24.0f, r.y + 19.0f, 4.0f, 9.0f),
							   wood_dark);
				list.draw_rect(labrador::RectangleF(r.x + 2.0f, r.y + 6.0f, 28.0f, 14.0f),
							   wood_dark);
				list.draw_rect(labrador::RectangleF(r.x + 4.0f, r.y + 8.0f, 24.0f, 10.0f),
							   theme.table_wood);
				// Open ledger & inkwell.
				list.draw_rect(labrador::RectangleF(r.x + 7.0f, r.y + 9.0f, 11.0f, 7.0f), paper);
				list.draw_rect(labrador::RectangleF(r.x + 12.0f, r.y + 9.0f, 1.0f, 7.0f),
							   wood_dark);
				list.draw_rect(labrador::RectangleF(r.x + 21.0f, r.y + 10.0f, 4.0f, 4.0f),
							   palette.mana_colors[1]);
				return;
			}
			case world::ClubPropKind::plant:
			{
				list.draw_rect(labrador::RectangleF(r.x + 7.0f, r.y + 24.0f, 18.0f, 5.0f),
							   labrador::Colour::black.premultiplied(0.36f));
				const labrador::Colour pot(158, 86, 56);
				const labrador::Colour pot_dark(108, 56, 36);
				const labrador::Colour leaf_hi(108, 206, 112);
				const labrador::Colour leaf_lo(48, 128, 68);
				list.draw_rect(labrador::RectangleF(r.x + 10.0f, r.y + 18.0f, 12.0f, 9.0f), pot);
				list.draw_rect(labrador::RectangleF(r.x + 8.0f, r.y + 16.0f, 16.0f, 3.0f),
							   pot_dark);
				list.draw_rect(labrador::RectangleF(r.x + 7.0f, r.y + 8.0f, 18.0f, 8.0f), leaf_lo);
				list.draw_rect(labrador::RectangleF(r.x + 10.0f, r.y + 4.0f, 12.0f, 9.0f), leaf_hi);
				list.draw_rect(labrador::RectangleF(r.x + 6.0f, r.y + 10.0f, 6.0f, 4.0f), leaf_hi);
				list.draw_rect(labrador::RectangleF(r.x + 20.0f, r.y + 10.0f, 6.0f, 4.0f), leaf_hi);
				return;
			}
			case world::ClubPropKind::sign:
			{
				list.draw_rect(labrador::RectangleF(r.x + 8.0f, r.y + 24.0f, 16.0f, 5.0f),
							   labrador::Colour::black.premultiplied(0.38f));
				list.draw_rect(labrador::RectangleF(r.x + 14.0f, r.y + 16.0f, 4.0f, 12.0f),
							   wood_dark);
				list.draw_rect(labrador::RectangleF(r.x + 4.0f, r.y + 5.0f, 24.0f, 14.0f),
							   wood_dark);
				list.draw_rect(labrador::RectangleF(r.x + 6.0f, r.y + 7.0f, 20.0f, 10.0f),
							   theme.table_wood);
				list.draw_rect(labrador::RectangleF(r.x + 8.0f, r.y + 9.0f, 16.0f, 2.0f), paper);
				list.draw_rect(labrador::RectangleF(r.x + 8.0f, r.y + 13.0f, 11.0f, 1.5f),
							   paper.premultiplied(0.8f));
				return;
			}
			}
		}

		switch (prop.kind)
		{
		case RoomPropKind::rule_board:
		{
			// Ground shadow + easel legs.
			list.draw_rect(labrador::RectangleF(r.x + 4.0f, r.y + 24.0f, 24.0f, 6.0f),
						   labrador::Colour::black.premultiplied(0.40f));
			list.draw_rect(labrador::RectangleF(r.x + 7.0f, r.y + 20.0f, 3.0f, 8.0f), wood_dark);
			list.draw_rect(labrador::RectangleF(r.x + 22.0f, r.y + 20.0f, 3.0f, 8.0f), wood_dark);
			// Framed noticeboard.
			draw_panel(list, labrador::RectangleF(r.x + 3.0f, r.y + 3.0f, 26.0f, 19.0f),
					   palette.accent, wood_dark, 1.5f);
			list.draw_rect(labrador::RectangleF(r.x + 5.0f, r.y + 5.0f, 22.0f, 15.0f),
						   palette.panel_alt);
			list.draw_rect(labrador::RectangleF(r.x + 7.0f, r.y + 7.0f, 18.0f, 3.0f),
						   palette.accent);
			list.draw_rect(labrador::RectangleF(r.x + 7.0f, r.y + 12.0f, 14.0f, 2.0f), paper);
			list.draw_rect(labrador::RectangleF(r.x + 7.0f, r.y + 16.0f, 10.0f, 2.0f),
						   palette.text_muted);
			// Subtle pulsing inspect pip (gated on reduce_motion).
			const float pulse = reduce_motion ? 1.0f : (0.5f + 0.5f * std::sin(anim_time * 4.5f));
			const labrador::RectangleF pip(r.x + 20.0f, r.y - 2.0f, 11.0f, 11.0f);
			draw_panel(list, pip, labrador::Colour(14, 18, 26),
					   palette.accent.premultiplied(0.8f + 0.2f * pulse), 1.0f);
			deferred_text.push_back(DeferredUiText{small_font, "?", labrador::Vector2F::zero, pip,
												   contrasting_ink(palette.accent), true});
			break;
		}
		case RoomPropKind::signpost:
		{
			list.draw_rect(labrador::RectangleF(r.x + 8.0f, r.y + 24.0f, 16.0f, 5.0f),
						   labrador::Colour::black.premultiplied(0.38f));
			list.draw_rect(labrador::RectangleF(r.x + 14.0f, r.y + 16.0f, 4.0f, 12.0f), wood_dark);
			list.draw_rect(labrador::RectangleF(r.x + 5.0f, r.y + 6.0f, 22.0f, 13.0f), wood_dark);
			list.draw_rect(labrador::RectangleF(r.x + 7.0f, r.y + 8.0f, 18.0f, 9.0f),
						   theme.table_wood);
			list.draw_rect(labrador::RectangleF(r.x + 9.0f, r.y + 10.0f, 14.0f, 2.0f), paper);
			list.draw_rect(labrador::RectangleF(r.x + 9.0f, r.y + 14.0f, 10.0f, 1.5f),
						   paper.premultiplied(0.75f));
			break;
		}
		case RoomPropKind::bookshelf:
		{
			const float sy = (prop.pos.y == 0) ? (r.y + 32.0f) : (r.y + 2.0f);
			const float sh = (prop.pos.y == 0) ? 18.0f : 26.0f;
			list.draw_rect(labrador::RectangleF(r.x + 3.0f, sy, 26.0f, sh), wood_dark);
			list.draw_rect(labrador::RectangleF(r.x + 5.0f, sy + 2.0f, 22.0f, 6.0f), palette.bg);
			list.draw_rect(labrador::RectangleF(r.x + 5.0f, sy + 10.0f, 22.0f, 6.0f), palette.bg);
			// Colorful pixel book spines.
			list.draw_rect(labrador::RectangleF(r.x + 6.0f, sy + 3.0f, 3.0f, 5.0f), palette.danger);
			list.draw_rect(labrador::RectangleF(r.x + 10.0f, sy + 2.0f, 3.0f, 6.0f),
						   palette.mana_colors[1]);
			list.draw_rect(labrador::RectangleF(r.x + 14.0f, sy + 3.0f, 3.0f, 5.0f),
						   palette.accent);
			list.draw_rect(labrador::RectangleF(r.x + 19.0f, sy + 2.0f, 3.0f, 6.0f),
						   palette.success);
			list.draw_rect(labrador::RectangleF(r.x + 23.0f, sy + 3.0f, 3.0f, 5.0f), paper);
			list.draw_rect(labrador::RectangleF(r.x + 6.0f, sy + 11.0f, 4.0f, 5.0f),
						   palette.mana_colors[2]);
			list.draw_rect(labrador::RectangleF(r.x + 11.0f, sy + 10.0f, 3.0f, 6.0f),
						   palette.accent);
			list.draw_rect(labrador::RectangleF(r.x + 16.0f, sy + 11.0f, 3.0f, 5.0f),
						   palette.danger);
			list.draw_rect(labrador::RectangleF(r.x + 20.0f, sy + 10.0f, 4.0f, 6.0f),
						   palette.mana_colors[1]);
			break;
		}
		case RoomPropKind::banner:
		{
			// Hanging pennant below row 0 HUD trim so it peeks gracefully into the hall.
			const float by = (prop.pos.y == 0) ? (r.y + 28.0f) : (r.y + 4.0f);
			list.draw_rect(labrador::RectangleF(r.x + 8.0f, by, 16.0f, 2.0f), theme.carpet_trim);
			list.draw_rect(labrador::RectangleF(r.x + 10.0f, by + 2.0f, 12.0f, 11.0f),
						   theme.carpet_main);
			list.draw_rect(labrador::RectangleF(r.x + 12.0f, by + 13.0f, 8.0f, 3.0f),
						   theme.carpet_main);
			list.draw_rect(labrador::RectangleF(r.x + 14.0f, by + 16.0f, 4.0f, 2.0f),
						   theme.carpet_main);
			list.draw_rect(labrador::RectangleF(r.x + 14.0f, by + 5.0f, 4.0f, 5.0f),
						   theme.carpet_trim);
			break;
		}
		case RoomPropKind::duel_table:
			break;
		}
	}

	void draw_plinth_base_quads(labrador::DrawList& list, const labrador::RectangleF& r,
								const ClubRoom& room, const PaletteColours& palette,
								float anim_time, bool master_unlocked_alert, bool has_ng_plus,
								bool reduce_motion)
	{
		list.draw_rect(labrador::RectangleF(r.x + 4.0f, r.y + 24.0f, 24.0f, 6.0f),
					   labrador::Colour::black.premultiplied(0.42f));
		const labrador::Colour stone_dark =
			mix_colour(palette.border, labrador::Colour::black, 0.35f);
		const labrador::Colour stone_top =
			mix_colour(palette.border, labrador::Colour::white, 0.25f);
		list.draw_rect(labrador::RectangleF(r.x + 4.0f, r.y + 20.0f, 24.0f, 8.0f), stone_dark);
		list.draw_rect(labrador::RectangleF(r.x + 6.0f, r.y + 14.0f, 20.0f, 8.0f), palette.border);
		list.draw_rect(labrador::RectangleF(r.x + 4.0f, r.y + 10.0f, 24.0f, 6.0f), stone_top);

		if ((room.badge_earned && room.club_unlocked) || master_unlocked_alert || has_ng_plus)
		{
			const float pulse = reduce_motion ? 1.0f : (0.5f + 0.5f * std::sin(anim_time * 3.8f));
			list.draw_rect(labrador::RectangleF(r.x + 6.0f, r.y - 2.0f, 20.0f, 20.0f),
						   palette.accent.premultiplied(0.18f + 0.22f * pulse));
		}
	}

	void emit_plinth_pip(labrador::DrawList& list, const labrador::RenderResources& resources,
						 labrador::FontHandle small_font, const labrador::RectangleF& r,
						 const ClubRoom& room, const PaletteColours& palette, float anim_time,
						 bool master_unlocked_alert, int master_league_tier, bool has_ng_plus,
						 bool reduce_motion, std::vector<DeferredUiText>& deferred_text)
	{
		if (master_unlocked_alert)
		{
			draw_alert_badge_pip(list, resources, small_font, r.x + 2.0f, r.y + 6.0f, palette,
								 anim_time, reduce_motion, &deferred_text);
		}
		else if (room.is_champion && master_league_tier > 0)
		{
			const labrador::RectangleF mp(r.x + 5.0f, r.y + 17.0f, 22.0f, 11.0f);
			draw_panel(list, mp, labrador::Colour(14, 18, 26), palette.accent, 1.0f);
			deferred_text.push_back(DeferredUiText{
				small_font, "M" + std::to_string(master_league_tier), labrador::Vector2F::zero, mp,
				contrasting_ink(palette.accent), true});
		}
		else if (!room.is_champion && master_league_tier > 0 && has_ng_plus)
		{
			const labrador::RectangleF np(r.x + 6.0f, r.y + 17.0f, 20.0f, 11.0f);
			draw_panel(list, np, labrador::Colour(14, 18, 26), palette.accent, 1.0f);
			deferred_text.push_back(DeferredUiText{small_font, "NG+", labrador::Vector2F::zero, np,
												   contrasting_ink(palette.accent), true});
		}
	}

	void draw_door_base_quads(labrador::DrawList& list, const labrador::RectangleF& r, GridPos pos,
							  const ClubRoom& room, const ClubRoomTheme& theme)
	{
		list.draw_rect(r, labrador::Colour(14, 16, 24));
		const labrador::Colour frame = theme.wall_trim;

		if (pos == room.door_left)
		{
			list.draw_rect(labrador::RectangleF(r.x, r.y, 32.0f, 4.0f), frame);
			list.draw_rect(labrador::RectangleF(r.x, r.y + 28.0f, 32.0f, 4.0f), frame);
			list.draw_rect(labrador::RectangleF(r.x + 22.0f, r.y + 4.0f, 10.0f, 24.0f),
						   theme.carpet_main.premultiplied(0.85f));
		}
		else if (pos == room.door_right)
		{
			list.draw_rect(labrador::RectangleF(r.x, r.y, 32.0f, 4.0f), frame);
			list.draw_rect(labrador::RectangleF(r.x, r.y + 28.0f, 32.0f, 4.0f), frame);
			list.draw_rect(labrador::RectangleF(r.x, r.y + 4.0f, 10.0f, 24.0f),
						   theme.carpet_main.premultiplied(0.85f));
		}
		else
		{
			list.draw_rect(labrador::RectangleF(r.x, r.y, 4.0f, 32.0f), frame);
			list.draw_rect(labrador::RectangleF(r.x + 28.0f, r.y, 4.0f, 32.0f), frame);
			list.draw_rect(labrador::RectangleF(r.x + 4.0f, r.y, 24.0f, 10.0f),
						   theme.carpet_main.premultiplied(0.85f));
		}
	}

	void push_door_label_text(labrador::FontHandle small_font, const labrador::RectangleF& r,
							  GridPos pos, const ClubRoom& room, const PaletteColours& palette,
							  bool has_multiple_clubs, float anim_time, bool reduce_motion,
							  std::vector<DeferredUiText>& deferred_text)
	{
		const float pulse = reduce_motion ? 1.0f : (0.5f + 0.5f * std::sin(anim_time * 3.0f));
		const labrador::Colour chevron_col = palette.accent.premultiplied(0.65f + 0.35f * pulse);
		if (pos == room.door_left)
		{
			if (has_multiple_clubs)
			{
				deferred_text.push_back(DeferredUiText{small_font, "<", labrador::Vector2F::zero, r,
													   chevron_col, true});
			}
		}
		else if (pos == room.door_right)
		{
			if (has_multiple_clubs)
			{
				deferred_text.push_back(DeferredUiText{small_font, ">", labrador::Vector2F::zero, r,
													   chevron_col, true});
			}
		}
		else
		{
			deferred_text.push_back(DeferredUiText{
				small_font, "MAP", labrador::Vector2F::zero,
				labrador::RectangleF(r.x, r.y + 10.0f, r.width, 18.0f), chevron_col, true});
		}
	}

	void draw_character_sprite(labrador::DrawList& list, float tile_x, float tile_y,
							   FacingDir facing, const labrador::Colour& hair_colour,
							   const labrador::Colour& skin_colour,
							   const labrador::Colour& coat_colour,
							   const labrador::Colour& trim_colour, bool has_cape, bool has_crown,
							   bool dimmed, bool walking, float anim_time)
	{
		const float bob = walking ? -std::fabs(std::sin(anim_time * 18.0f)) * 2.0f
								  : (std::sin(anim_time * 3.0f) > 0.35f ? -1.0f : 0.0f);
		const float stride = walking ? std::sin(anim_time * 18.0f) * 2.0f : 0.0f;

		const float ox = std::floor(tile_x + 4.0f);
		const float oy = std::floor(tile_y + 2.0f + bob);
		const float sx = tile_x + 6.0f;
		const float sy = tile_y + 25.0f;

		const labrador::Colour outline = labrador::Colour(14, 14, 22);
		const labrador::Colour boot_col =
			dimmed ? labrador::Colour(42, 46, 56) : labrador::Colour(46, 36, 34);
		const labrador::Colour hair =
			dimmed ? mix_colour(hair_colour, outline, 0.55f) : hair_colour;
		const labrador::Colour skin =
			dimmed ? mix_colour(skin_colour, outline, 0.45f) : skin_colour;
		const labrador::Colour coat =
			dimmed ? mix_colour(coat_colour, outline, 0.55f) : coat_colour;
		const labrador::Colour trim =
			dimmed ? mix_colour(trim_colour, outline, 0.55f) : trim_colour;

		list.draw_rect(labrador::RectangleF(sx, sy, 20.0f, 5.0f),
					   labrador::Colour::black.premultiplied(0.42f));

		if (has_cape)
		{
			const float cape_sway = walking ? stride * 0.5f : 0.0f;
			list.draw_rect(labrador::RectangleF(ox + 2.0f + cape_sway, oy + 14.0f, 20.0f, 12.0f),
						   mix_colour(trim, outline, 0.25f));
		}

		const float left_foot_y =
			oy + 24.0f + (stride > 0.0f ? -1.0f : 1.0f) * (walking ? 1.0f : 0.0f);
		const float right_foot_y =
			oy + 24.0f + (stride < 0.0f ? -1.0f : 1.0f) * (walking ? 1.0f : 0.0f);
		list.draw_rect(labrador::RectangleF(ox + 6.0f, left_foot_y, 5.0f, 4.0f), boot_col);
		list.draw_rect(labrador::RectangleF(ox + 13.0f, right_foot_y, 5.0f, 4.0f), boot_col);

		list.draw_rect(labrador::RectangleF(ox + 4.0f, oy + 13.0f, 16.0f, 12.0f), outline);
		list.draw_rect(labrador::RectangleF(ox + 6.0f, oy + 15.0f, 12.0f, 9.0f), coat);
		list.draw_rect(labrador::RectangleF(ox + 6.0f, oy + 15.0f, 12.0f, 2.0f), trim);
		if (facing != FacingDir::up)
		{
			list.draw_rect(labrador::RectangleF(ox + 10.0f, oy + 17.0f, 4.0f, 7.0f), trim);
		}

		list.draw_rect(labrador::RectangleF(ox + 2.0f, oy + 15.0f, 4.0f, 7.0f), coat);
		list.draw_rect(labrador::RectangleF(ox + 18.0f, oy + 15.0f, 4.0f, 7.0f), coat);
		list.draw_rect(labrador::RectangleF(ox + 2.0f, oy + 21.0f, 4.0f, 2.0f), skin);
		list.draw_rect(labrador::RectangleF(ox + 18.0f, oy + 21.0f, 4.0f, 2.0f), skin);

		list.draw_rect(labrador::RectangleF(ox + 4.0f, oy + 2.0f, 16.0f, 13.0f), outline);
		list.draw_rect(labrador::RectangleF(ox + 6.0f, oy + 4.0f, 12.0f, 9.0f), skin);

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

		if (has_crown)
		{
			const labrador::Colour gold =
				dimmed ? labrador::Colour(112, 96, 52) : labrador::Colour(248, 208, 72);
			list.draw_rect(labrador::RectangleF(ox + 6.0f, oy, 12.0f, 3.0f), gold);
			list.draw_rect(labrador::RectangleF(ox + 6.0f, oy - 2.0f, 2.0f, 2.0f), gold);
			list.draw_rect(labrador::RectangleF(ox + 11.0f, oy - 3.0f, 2.0f, 3.0f), gold);
			list.draw_rect(labrador::RectangleF(ox + 16.0f, oy - 2.0f, 2.0f, 2.0f), gold);
		}
	}

	void draw_npc_status_pip(labrador::DrawList& list, const labrador::RenderResources& resources,
							 labrador::FontHandle small_font, float tile_x, float tile_y,
							 bool unlocked, bool defeated, bool is_rival, bool is_secret,
							 bool pulse_alert, const PaletteColours& palette, float anim_time,
							 bool reduce_motion)
	{
		const float bob = reduce_motion ? 0.0f : (std::sin(anim_time * 4.5f) * 1.5f);
		const float px = tile_x + 19.0f;
		const float py = std::floor(tile_y - 3.0f + bob);

		if (!unlocked)
		{
			list.draw_rect(labrador::RectangleF(px + 2.0f, py, 6.0f, 5.0f), palette.border);
			list.draw_rect(labrador::RectangleF(px + 4.0f, py + 2.0f, 2.0f, 3.0f), palette.bg);
			list.draw_rect(labrador::RectangleF(px, py + 4.0f, 10.0f, 7.0f), palette.panel);
			list.draw_rect(labrador::RectangleF(px + 1.0f, py + 5.0f, 8.0f, 5.0f),
						   palette.text_muted);
			list.draw_rect(labrador::RectangleF(px + 4.0f, py + 6.0f, 2.0f, 3.0f), palette.bg);
			return;
		}

		if (defeated)
		{
			const labrador::RectangleF pip(px - 1.0f, py, 12.0f, 11.0f);
			draw_panel(list, pip, labrador::Colour(14, 18, 26), palette.success, 1.0f);
			const labrador::Colour ink = contrasting_ink(palette.success);
			list.draw_rect(labrador::RectangleF(px + 2.0f, py + 5.0f, 2.0f, 2.0f), ink);
			list.draw_rect(labrador::RectangleF(px + 4.0f, py + 7.0f, 2.0f, 2.0f), ink);
			list.draw_rect(labrador::RectangleF(px + 6.0f, py + 5.0f, 2.0f, 2.0f), ink);
			list.draw_rect(labrador::RectangleF(px + 8.0f, py + 3.0f, 2.0f, 2.0f), ink);
			return;
		}

		if (pulse_alert)
		{
			draw_alert_badge_pip(list, resources, small_font, tile_x, tile_y, palette, anim_time,
								 reduce_motion);
			return;
		}

		const labrador::RectangleF pip(px - 1.0f, py, 12.0f, 11.0f);
		const labrador::Colour fill =
			is_rival ? palette.mana_colors[2] : (is_secret ? palette.danger : palette.accent);
		draw_panel(list, pip, labrador::Colour(14, 18, 26), fill, 1.0f);
		draw_centered_text(list, resources, small_font, pip, is_rival ? "R" : "!",
						   contrasting_ink(fill));
	}

	void draw_visitor_status_pip(labrador::DrawList& list,
								 const labrador::RenderResources& resources,
								 labrador::FontHandle small_font, float tile_x, float tile_y,
								 const RoomVisitorPlacement& visitor, const PaletteColours& palette,
								 float anim_time, bool reduce_motion)
	{
		if (visitor.pulse_alert)
		{
			draw_alert_badge_pip(list, resources, small_font, tile_x, tile_y, palette, anim_time,
								 reduce_motion);
			return;
		}
		const float bob = reduce_motion ? 0.0f : (std::sin(anim_time * 3.5f) * 1.0f);
		const float px = tile_x + 19.0f;
		const float py = std::floor(tile_y - 3.0f + bob);
		const labrador::RectangleF pip(px - 1.0f, py, 12.0f, 11.0f);
		if (visitor.kind == world::HubVisitorKind::club_scout)
		{
			draw_panel(list, pip, labrador::Colour(14, 18, 26), palette.mana_colors[1], 1.0f);
			draw_centered_text(list, resources, small_font, pip, "?",
							   contrasting_ink(palette.mana_colors[1]));
		}
		else
		{
			draw_panel(list, pip, labrador::Colour(14, 18, 26), palette.panel, 1.0f);
			draw_centered_text(list, resources, small_font, pip, "$", palette.accent);
		}
	}

	void draw_player_avatar_chip(labrador::DrawList& list,
								 const labrador::RenderResources& resources,
								 labrador::FontHandle small_font, const PackAssets* assets,
								 const world::PackData& pack, const world::CampaignSave& save,
								 const labrador::RectangleF& rect, const PaletteColours& palette)
	{
		if (!save.equipped_avatar_id.empty())
		{
			if (const world::CosmeticDef* def = world::find_cosmetic(pack, save.equipped_avatar_id);
				def != nullptr && def->kind == world::CosmeticKind::avatar)
			{
				labrador::Colour accent = palette.accent;
				if (!def->accent_hex.empty())
				{
					std::string_view hex(def->accent_hex);
					if (hex.front() == '#')
						hex.remove_prefix(1);
					accent = labrador::colour_from_hex(hex).value_or(accent);
				}
				labrador::Colour primary = palette.panel_alt;
				if (!def->primary_hex.empty())
				{
					std::string_view hex(def->primary_hex);
					if (hex.front() == '#')
						hex.remove_prefix(1);
					primary = labrador::colour_from_hex(hex).value_or(primary);
				}
				PaletteColours chip_pal = palette;
				chip_pal.bg = primary;
				draw_portrait_box(list, resources, small_font, assets, def->art_key, def->name,
								  rect, chip_pal, accent);
				return;
			}
		}
		draw_panel(list, rect, save.champion_defeated ? palette.accent : palette.border,
				   palette.panel_alt, 1.5f);
		const float cx = rect.x + rect.width * 0.5f;
		const float head_y = rect.y + 5.0f;
		list.draw_rect(labrador::RectangleF(std::floor(cx - 3.5f), head_y, 7.0f, 6.0f),
					   palette.text);
		list.draw_rect(labrador::RectangleF(std::floor(cx - 5.5f), head_y + 7.0f, 11.0f, 7.0f),
					   save.champion_defeated ? palette.accent : palette.mana_colors[1]);
		if (save.champion_defeated)
		{
			list.draw_rect(labrador::RectangleF(std::floor(cx - 4.0f), head_y - 2.0f, 8.0f, 2.0f),
						   palette.accent);
		}
	}

	void draw_dpad_button(labrador::DrawList& list, const labrador::RenderResources& resources,
						  labrador::FontHandle mono_font, const labrador::RectangleF& rect,
						  const char* glyph, bool pressed, const PaletteColours& palette)
	{
		const labrador::Colour fill = pressed ? palette.accent : palette.panel;
		const labrador::Colour border = pressed ? palette.text : palette.border;
		const labrador::Colour ink = pressed ? contrasting_ink(palette.accent) : palette.text;
		draw_panel(list, rect, border, fill, 2.0f);
		draw_centered_text(list, resources, mono_font, rect, glyph, ink);
	}

	struct NgPlusBadgeProgress
	{
		std::size_t earned = 0;
		std::size_t total = 0;

		bool complete() const noexcept
		{
			return this->total > 0 && this->earned >= this->total;
		}
	};

	NgPlusBadgeProgress compute_ng_plus_badge_progress(const world::CampaignSave& save,
													   const world::PackData& pack) noexcept
	{
		NgPlusBadgeProgress progress;
		for (const world::ClubDef& club : pack.clubs)
		{
			if (club.npcs.empty())
			{
				continue;
			}
			++progress.total;
			if (world::has_ng_plus_badge(save, club.id))
			{
				++progress.earned;
			}
		}
		return progress;
	}
} // namespace

ClubOverworldState::ClubOverworldState(std::shared_ptr<GameSession> session,
									   bool auto_launch_first_duel)
	: session_(std::move(session)), auto_launch_first_duel_(auto_launch_first_duel)
{
}

void ClubOverworldState::init()
{
	this->club_index_ = 0;
	this->last_reload_generation_ = this->session_->reload_generation();
	this->dialogue_npc_index_.reset();
	this->dialogue_visitor_index_.reset();
	this->master_league_open_ = false;
	this->master_confirm_next_tier_ = false;
	this->master_focus_ = 0;
	this->visitor_focus_ = 0;
	this->prop_inspection_.reset();
	this->map_open_ = false;
	this->map_page_ = 0;
	this->map_focus_ = 0;
	this->modes_drawer_open_ = false;
	this->modes_focus_ = 0;
	this->active_beat_id_.clear();
	this->beat_step_index_ = 0;
	this->beat_choice_focus_ = 0;
	this->beat_showing_response_ = false;
	this->beat_wrapped_text_.clear();
	this->pending_sync_club_index_.reset();
	this->pending_talk_npc_index_.reset();
	this->pending_visitor_index_.reset();
	this->pending_station_kind_.reset();
	this->pending_prop_pos_.reset();
	this->path_.clear();
	this->moving_ = false;
	this->move_progress_ = 0.0f;
	this->toast_text_.clear();
	this->toast_timer_ = 0.0f;
	this->pending_toast_text_.clear();
	this->pending_victory_screen_ = false;
	this->pending_return_to_title_ = false;
	this->pointer_contact_active_ = false;
	this->suppress_pointer_until_release_ = false;
	this->hub_mode_ = !(this->auto_launch_first_duel_ && !this->session_->pack.clubs.empty());
	this->dialogue_rematch_mode_ = false;
	this->dialogue_focus_ = 0;
	this->session_->stop_rumble();
	this->sync_secret_unlocks(false);
	this->refresh_view();
	this->rebuild_room();
	this->player_pos_ = this->room_.spawn;
	this->move_from_ = this->room_.spawn;
	this->move_to_ = this->room_.spawn;
	this->player_facing_ = FacingDir::up;
	if (this->hub_mode_)
	{
		this->request_current_room_bgm();
		this->session_->announce_accessibility("ManaClub Central Hub", false);
	}
	else if (this->club_index_ < this->session_->pack.clubs.size())
	{
		this->request_current_room_bgm();
		this->session_->announce_accessibility(this->session_->pack.clubs[this->club_index_].name,
											   false);
	}
	this->transition_.start_fade_in(this->session_->effective_palette().bg, 0.15f,
									this->session_->save.reduce_motion);
	if (!this->auto_launch_first_duel_)
	{
		this->try_trigger_beat_sheet();
	}
	this->sync_room_mood_override();
}

void ClubOverworldState::on_activated()
{
	if (this->session_ != nullptr)
	{
		this->session_->set_focus_muted(false);
	}
}

void ClubOverworldState::on_deactivated()
{
	if (this->session_ != nullptr)
	{
		this->session_->set_focus_muted(true);
	}
}

void ClubOverworldState::on_resume()
{
	this->session_->stop_rumble();
	this->pointer_contact_active_ = false;
	this->suppress_pointer_until_release_ = false;
	this->refresh_view();
	if (this->handle_pending_transitions())
	{
		return;
	}
	const bool reloaded = this->sync_reload_generation();
	this->sync_secret_unlocks(true);
	if (!reloaded && this->pending_sync_club_index_.has_value())
	{
		const std::size_t target = *this->pending_sync_club_index_;
		this->pending_sync_club_index_.reset();
		if (target < this->session_->pack.clubs.size() &&
			(this->hub_mode_ || target != this->club_index_))
		{
			this->map_open_ = false;
			this->modes_drawer_open_ = false;
			this->active_beat_id_.clear();
			this->beat_step_index_ = 0;
			this->beat_choice_focus_ = 0;
			this->beat_showing_response_ = false;
			this->beat_wrapped_text_.clear();
			this->hub_mode_ = false;
			this->club_index_ = target;
			this->dialogue_npc_index_.reset();
			this->dialogue_visitor_index_.reset();
			this->master_league_open_ = false;
			this->master_confirm_next_tier_ = false;
			this->dialogue_rematch_mode_ = false;
			this->prop_inspection_.reset();
			this->clear_pending_movement_and_settle();
			this->rebuild_room();
			this->player_pos_ = this->room_.spawn;
			this->move_from_ = this->room_.spawn;
			this->move_to_ = this->room_.spawn;
			this->player_facing_ = FacingDir::up;
		}
		else
		{
			this->rebuild_room();
		}
	}
	else if (!reloaded)
	{
		this->rebuild_room();
	}
	this->sync_room_mood_override();

	// Clear dialogue if the referenced actor disappeared after progression (e.g. rival moved on),
	// or re-wrap with accessible font routing in case large_text changed in Settings.
	if (this->dialogue_npc_index_.has_value())
	{
		const ResolvedRoomActor actor = this->resolve_room_npc_by_index(*this->dialogue_npc_index_);
		if (!actor.valid)
		{
			this->dialogue_npc_index_.reset();
			this->dialogue_npc_unlocked_ = false;
			this->dialogue_wrapped_text_.clear();
		}
		else if (!this->hub_mode_ && this->club_index_ < this->session_->pack.clubs.size())
		{
			const auto& club = this->session_->pack.clubs[this->club_index_];
			std::string body_text;
			if (!actor.is_rival && *this->dialogue_npc_index_ < club.npcs.size())
			{
				const auto& npc = club.npcs[*this->dialogue_npc_index_];
				if (!this->room_.club_unlocked || !actor.unlocked)
				{
					body_text = npc_lock_reason(this->session_->save, this->session_->pack, club,
												npc, this->room_.club_unlocked, false);
				}
				else if (this->dialogue_rematch_mode_ && can_npc_rematch(this->session_->save, npc))
				{
					const bool lost_last = (this->session_->get_last_lost_npc_id() == npc.id);
					const world::DialogueContext ctx =
						world::build_dialogue_context(this->session_->save, this->session_->pack,
													  club.id, npc.id, true, lost_last);
					body_text = std::string(world::resolve_npc_greeting(npc, ctx));
				}
				else
				{
					body_text = actor.greeting;
				}
			}
			else
			{
				body_text = actor.greeting;
			}
			const labrador::RenderResources* resources = this->session_->app->render_resources();
			this->dialogue_wrapped_text_ =
				wrap_utf8_text(*resources, route_accessible_font(this->session_->mono_font),
							   body_text, 238.0f, this->camera_.scale);
		}
	}
	if (this->dialogue_visitor_index_.has_value())
	{
		if (*this->dialogue_visitor_index_ >= this->room_.visitors.size())
		{
			this->dialogue_visitor_index_.reset();
			this->visitor_wrapped_greeting_.clear();
			this->visitor_wrapped_tip_.clear();
		}
		else
		{
			const RoomVisitorPlacement& v = this->room_.visitors[*this->dialogue_visitor_index_];
			const labrador::RenderResources* resources = this->session_->app->render_resources();
			this->visitor_wrapped_greeting_ =
				wrap_utf8_text(*resources, route_accessible_font(this->session_->mono_font),
							   v.greeting, 238.0f, this->camera_.scale);
			this->visitor_wrapped_tip_ =
				wrap_utf8_text(*resources, route_accessible_font(this->session_->small_font),
							   v.tip_line, 238.0f, this->camera_.scale);
			const bool can_trade = (v.kind == world::HubVisitorKind::card_trader) &&
								   v.trader_offer.has_value() && v.trader_offer->available;
			if (!can_trade)
			{
				this->visitor_focus_ = 1;
			}
		}
	}

	if (!this->pending_toast_text_.empty())
	{
		this->show_toast(this->pending_toast_text_, 2.4f);
		this->pending_toast_text_.clear();
	}
	this->request_current_room_bgm();
	this->transition_.start_fade_in(this->session_->effective_palette().bg, 0.15f,
									this->session_->save.reduce_motion);
	if (!this->auto_launch_first_duel_)
	{
		this->try_trigger_beat_sheet();
	}
}

void ClubOverworldState::sync_secret_unlocks(bool notify)
{
	if (this->pending_return_to_title_ ||
		(this->session_->enable_saves && !this->session_->has_existing_save))
	{
		return;
	}
	const std::vector<std::string> unlocked =
		world::refresh_unlocked_secret_npcs(this->session_->save, this->session_->pack);
	if (unlocked.empty())
	{
		return;
	}
	this->session_->persist_save();
	if (notify && this->pending_toast_text_.empty())
	{
		this->pending_toast_text_ =
			(unlocked.size() == 1)
				? "Secret challenger appeared!"
				: (std::to_string(unlocked.size()) + " secret challengers appeared!");
	}
}

void ClubOverworldState::refresh_view()
{
	const PortraitView view = this->session_->portrait_view();
	this->viewport_ = view.viewport;
	this->camera_ = view.camera;
	this->view_height_ = view.logical_h;
}

bool ClubOverworldState::is_overlay_open() const noexcept
{
	return this->modes_drawer_open_ || this->map_open_ || this->master_league_open_ ||
		   this->is_beat_overlay_open() || this->dialogue_visitor_index_.has_value() ||
		   this->dialogue_npc_index_.has_value() || this->prop_inspection_.has_value();
}

void ClubOverworldState::clear_pending_movement_and_settle() noexcept
{
	this->path_.clear();
	this->pending_talk_npc_index_.reset();
	this->pending_visitor_index_.reset();
	this->pending_station_kind_.reset();
	this->pending_prop_pos_.reset();
	this->moving_ = false;
	this->move_progress_ = 0.0f;
	this->move_from_ = this->player_pos_;
	this->move_to_ = this->player_pos_;
}

void ClubOverworldState::suppress_active_pointer() noexcept
{
	if (this->pointer_contact_active_)
	{
		this->suppress_pointer_until_release_ = true;
	}
}

bool ClubOverworldState::sync_reload_generation()
{
	const std::uint64_t gen = this->session_->reload_generation();
	if (gen == this->last_reload_generation_)
	{
		return false;
	}
	this->last_reload_generation_ = gen;
	this->dialogue_npc_index_.reset();
	this->dialogue_npc_unlocked_ = false;
	this->dialogue_rematch_mode_ = false;
	this->dialogue_wrapped_text_.clear();
	this->dialogue_visitor_index_.reset();
	this->visitor_wrapped_greeting_.clear();
	this->visitor_wrapped_tip_.clear();
	this->master_league_open_ = false;
	this->master_confirm_next_tier_ = false;
	this->prop_inspection_.reset();
	this->map_open_ = false;
	this->map_page_ = 0;
	this->map_focus_ = 0;
	this->modes_drawer_open_ = false;
	this->modes_focus_ = 0;
	this->active_beat_id_.clear();
	this->beat_step_index_ = 0;
	this->beat_choice_focus_ = 0;
	this->beat_showing_response_ = false;
	this->beat_wrapped_text_.clear();
	this->pending_sync_club_index_.reset();
	this->clear_pending_movement_and_settle();
	this->suppress_active_pointer();
	this->toast_text_.clear();
	this->toast_timer_ = 0.0f;
	this->pending_toast_text_.clear();
	if (this->session_->pack.clubs.empty())
	{
		this->club_index_ = 0;
		this->hub_mode_ = true;
	}
	else if (this->club_index_ >= this->session_->pack.clubs.size())
	{
		this->club_index_ = 0;
	}
	this->refresh_view();
	this->rebuild_room();
	this->player_pos_ = this->room_.spawn;
	this->move_from_ = this->room_.spawn;
	this->move_to_ = this->room_.spawn;
	this->player_facing_ = FacingDir::up;
	this->request_current_room_bgm();
	this->sync_room_mood_override();
	return true;
}

void ClubOverworldState::refresh_deck_validation_cache()
{
	this->cached_deck_status_ = this->active_deck_status();
	this->cached_club_mod_legal_ = true;
	this->cached_title_defense_mod_legal_ = true;

	if (!this->cached_deck_status_.valid)
	{
		return;
	}

	const world::PackData& pack = this->session_->pack;
	const world::CampaignSave& save = this->session_->save;
	std::optional<std::vector<world::DeckEntry>> entries;
	auto get_entries = [&]() -> const std::vector<world::DeckEntry>&
	{
		if (!entries.has_value())
		{
			entries = active_deck_entries(save, pack);
		}
		return *entries;
	};

	const std::vector<world::DeckEntry>& sideboard = active_deck_sideboard(save);

	if (!this->hub_mode_ && this->club_index_ < pack.clubs.size())
	{
		const rules::ModifierFlags eff_mods =
			world::effective_club_modifiers(pack.clubs[this->club_index_], save.master_league_tier);
		if (!eff_mods.empty())
		{
			this->cached_club_mod_legal_ =
				world::validate_deck_for_modifiers(get_entries(), sideboard, pack, eff_mods).legal;
		}
	}

	if (save.master_league_tier > 0)
	{
		const world::TitleDefenseChallenger challenger =
			world::current_title_defense_challenger(save, pack);
		if (!challenger.modifiers.empty())
		{
			this->cached_title_defense_mod_legal_ =
				world::validate_deck_for_modifiers(get_entries(), sideboard, pack,
												   challenger.modifiers)
					.legal;
		}
	}
}

void ClubOverworldState::sync_room_mood_override()
{
	if (this->session_ == nullptr)
	{
		return;
	}
	if (this->is_beat_overlay_open())
	{
		const world::BeatSheetDef* beat =
			world::find_beat_sheet(this->session_->pack.beat_sheets, this->active_beat_id_);
		if (beat != nullptr && this->beat_step_index_ < beat->steps.size())
		{
			const std::string& beat_mood = beat->steps[this->beat_step_index_].mood_id;
			if (!beat_mood.empty())
			{
				this->session_->set_mood_override(beat_mood);
				return;
			}
		}
	}
	if (!this->hub_mode_ && this->club_index_ < this->session_->pack.clubs.size())
	{
		const std::string& mood_id = this->session_->pack.clubs[this->club_index_].mood_id;
		if (!mood_id.empty())
		{
			this->session_->set_mood_override(mood_id);
			return;
		}
	}
	this->session_->clear_mood_override();
}

void ClubOverworldState::request_current_room_bgm()
{
	if (!this->hub_mode_ && this->club_index_ < this->session_->pack.clubs.size())
	{
		const auto& club = this->session_->pack.clubs[this->club_index_];
		this->session_->audio.request_music(this->session_->assets.club_room_bgm(club),
											BgmTrack::club,
											this->session_->assets.club_room_bgm_stem(club));
	}
	else
	{
		this->session_->audio.request_bgm(BgmTrack::club);
	}
}

void ClubOverworldState::rebuild_room()
{
	this->has_active_spire_run_ = spire_run_exists(this->session_->pack.id);
	const PaletteColours palette = this->session_->effective_palette();
	if (this->hub_mode_)
	{
		this->room_ = build_hub_room(this->session_->pack, this->session_->save);
		this->room_theme_.accent = palette.accent;
		this->room_theme_.wall_base = mix_colour(palette.panel, palette.bg, 0.25f);
		this->room_theme_.wall_trim = palette.accent;
		this->room_theme_.floor_light =
			mix_colour(palette.panel, labrador::Colour(210, 198, 174), 0.30f);
		this->room_theme_.floor_dark =
			mix_colour(palette.panel_alt, labrador::Colour(152, 140, 118), 0.24f);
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
		this->refresh_deck_validation_cache();
		return;
	}
	if (this->session_->pack.clubs.empty())
	{
		this->club_index_ = 0;
		this->room_ = ClubRoom{};
		this->refresh_deck_validation_cache();
		return;
	}
	if (this->club_index_ >= this->session_->pack.clubs.size())
	{
		this->club_index_ = 0;
	}
	this->room_ = build_club_room(this->session_->pack, this->session_->save, this->club_index_);
	this->room_theme_ =
		club_room_theme(this->session_->pack.clubs[this->club_index_], this->club_index_, palette);

	if (!is_walkable(this->room_, this->player_pos_))
	{
		this->player_pos_ = this->room_.spawn;
		this->move_from_ = this->room_.spawn;
		this->move_to_ = this->room_.spawn;
		this->moving_ = false;
		this->path_.clear();
	}
	this->refresh_deck_validation_cache();
}

bool ClubOverworldState::handle_pending_transitions()
{
	if (this->pending_return_to_title_)
	{
		this->pending_return_to_title_ = false;
		this->close_dialogue();
		this->close_visitor_dialogue();
		this->close_master_league_panel();
		this->close_prop_inspection();
		this->map_open_ = false;
		this->modes_drawer_open_ = false;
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
			this->close_visitor_dialogue();
			this->close_master_league_panel();
			this->close_prop_inspection();
			this->map_open_ = false;
			this->modes_drawer_open_ = false;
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
	status.name =
		deck.name.empty() ? ("Deck " + std::to_string(save.active_deck_slot + 1)) : deck.name;
	const world::DeckValidationResult result =
		world::validate_custom_deck(deck, save, this->session_->pack);
	status.card_count = result.total_cards;
	status.valid = result.valid;
	status.error = result.error;
	return status;
}

ClubOverworldState::ResolvedRoomActor
ClubOverworldState::resolve_room_npc(const RoomNpcPlacement& placement) const
{
	ResolvedRoomActor actor;
	const auto& pack = this->session_->pack;
	const auto& save = this->session_->save;
	if (this->hub_mode_ || this->club_index_ >= pack.clubs.size())
	{
		return actor;
	}
	const auto& club = pack.clubs[this->club_index_];

	if (placement.is_rival)
	{
		const world::RivalArcDef* arc = world::find_rival_arc(pack, placement.rival_id);
		if (arc == nullptr)
		{
			return actor;
		}
		const world::RivalStageDef* stage = nullptr;
		for (const world::RivalStageDef& candidate : arc->stages)
		{
			if (candidate.stage_index == placement.rival_stage_index)
			{
				stage = &candidate;
				break;
			}
		}
		if (stage == nullptr)
		{
			return actor;
		}
		bool lost_last = (this->session_->get_last_lost_npc_id() == arc->id);
		if (const auto it = save.rival_stage_progress.find(arc->id);
			it != save.rival_stage_progress.end())
		{
			lost_last = lost_last || it->second.last_match_lost;
		}
		world::DialogueContext ctx =
			world::build_dialogue_context(save, pack, club.id, arc->id, false, lost_last);
		ctx.defeated_once = placement.defeated;

		actor.valid = true;
		actor.is_rival = true;
		actor.id = arc->id;
		actor.name = arc->name;
		actor.title = arc->title.empty()
						  ? ("Rival Stage " + std::to_string(stage->stage_index + 1))
						  : (arc->title + " (St." + std::to_string(stage->stage_index + 1) + ")");
		actor.portrait = !arc->portrait.empty() ? arc->portrait : arc->id;
		actor.deck_id = stage->deck_id;
		actor.greeting = std::string(world::resolve_rival_stage_greeting(*stage, ctx));
		actor.victory_line = stage->victory_line;
		actor.defeat_line = stage->defeat_line;
		actor.reward_booster_id = stage->reward_booster_id;
		actor.duel_bgm = stage->duel_bgm;
		actor.reward_currency = stage->reward_currency;
		actor.rival_stage_index = stage->stage_index;
		actor.role = world::NpcRole::rival;
		actor.ai_tier = stage->ai_tier;
		actor.unlocked = placement.unlocked;
		actor.defeated = placement.defeated;
		return actor;
	}

	if (placement.npc_index >= club.npcs.size())
	{
		return actor;
	}
	const auto& npc = club.npcs[placement.npc_index];
	const bool lost_last = (this->session_->get_last_lost_npc_id() == npc.id);
	const world::DialogueContext ctx =
		world::build_dialogue_context(save, pack, club.id, npc.id, false, lost_last);

	actor.valid = true;
	actor.is_rival = false;
	actor.id = npc.id;
	actor.name = npc.name;
	actor.title = npc.title;
	actor.portrait = npc.portrait;
	actor.deck_id = npc.deck_id;
	actor.rematch_deck_id = npc.rematch_deck_id;
	actor.greeting = std::string(world::resolve_npc_greeting(npc, ctx));
	actor.rematch_greeting = npc.rematch_greeting;
	actor.victory_line = npc.victory_line;
	actor.defeat_line = npc.defeat_line;
	actor.reward_booster_id = npc.reward_booster_id;
	actor.duel_bgm = npc.duel_bgm;
	actor.reward_currency = npc.reward_currency;
	actor.role = npc.role;
	actor.ai_tier = world::effective_npc_ai_tier(this->club_index_, npc, false, save.casual_assist,
												 save.master_league_tier);
	actor.unlocked = placement.unlocked;
	actor.defeated = placement.defeated;
	actor.is_secret = placement.is_secret || npc_has_secret_gate(npc);
	actor.pulse_alert = placement.pulse_alert;
	actor.has_post_defeat_greeting = !npc.post_defeat_greeting.empty();
	actor.ambient_line = placement.ambient_line;
	actor.active_deck_id =
		std::string(world::effective_npc_deck_id(npc, false, save.master_league_tier));
	actor.effective_reward =
		world::effective_npc_reward(npc.reward_currency, false, save.master_league_tier);
	return actor;
}

ClubOverworldState::ResolvedRoomActor
ClubOverworldState::resolve_room_npc_by_index(std::size_t npc_index) const
{
	for (const RoomNpcPlacement& placement : this->room_.npcs)
	{
		if (placement.npc_index == npc_index)
		{
			return this->resolve_room_npc(placement);
		}
	}
	return ResolvedRoomActor{};
}

std::size_t ClubOverworldState::total_map_pages() const noexcept
{
	const std::size_t count = this->session_->pack.clubs.size();
	if (count == 0)
	{
		return 1;
	}
	return (count + map_clubs_per_page - 1) / map_clubs_per_page;
}

void ClubOverworldState::show_toast(const std::string& text, float duration)
{
	this->toast_text_ = text;
	this->toast_timer_ = duration;
	if (!text.empty())
	{
		this->session_->announce_accessibility(text, false);
	}
}

void ClubOverworldState::announce_map_focus() const
{
	const std::size_t start = this->map_page_ * map_clubs_per_page;
	if (this->map_focus_ == 0 ||
		start + (this->map_focus_ - 1) >= this->session_->pack.clubs.size())
	{
		this->session_->announce_accessibility("Central Hub", false);
		return;
	}
	const world::ClubDef& club = this->session_->pack.clubs[start + (this->map_focus_ - 1)];
	const bool unlocked =
		world::is_club_unlocked(this->session_->save, this->session_->pack, club.id);
	const std::string label =
		unlocked ? club.name
				 : (club.name + ", locked, " + badge_unlock_message(club.required_badges));
	this->session_->announce_accessibility(label, false);
}

void ClubOverworldState::announce_dialogue_focus() const
{
	if (!this->dialogue_npc_index_.has_value())
	{
		return;
	}
	if (this->dialogue_focus_ == 2)
	{
		this->session_->announce_accessibility(
			this->dialogue_rematch_mode_ ? "Rematch toggle on" : "Rematch toggle off", false);
	}
	else if (this->dialogue_focus_ == 0 && this->dialogue_npc_unlocked_)
	{
		this->session_->announce_accessibility(
			this->dialogue_rematch_mode_ ? "Start rematch duel" : "Start duel", false);
	}
	else
	{
		this->session_->announce_accessibility("Close dialogue", false);
	}
}

void ClubOverworldState::announce_visitor_focus() const
{
	if (!this->dialogue_visitor_index_.has_value() ||
		*this->dialogue_visitor_index_ >= this->room_.visitors.size())
	{
		return;
	}
	const RoomVisitorPlacement& v = this->room_.visitors[*this->dialogue_visitor_index_];
	const bool can_trade = (v.kind == world::HubVisitorKind::card_trader) &&
						   v.trader_offer.has_value() && v.trader_offer->available;
	if (can_trade && this->visitor_focus_ == 0)
	{
		this->session_->announce_accessibility("Execute card trade", false);
	}
	else
	{
		this->session_->announce_accessibility("Close visitor dialogue", false);
	}
}

void ClubOverworldState::announce_master_focus() const
{
	if (this->master_focus_ == 2)
	{
		this->session_->announce_accessibility("Advance Master League tier", false);
	}
	else if (this->master_focus_ == 0)
	{
		this->session_->announce_accessibility(this->session_->save.master_league_tier > 0
												   ? "Start Title Defense duel"
												   : "Enter Master League New Game Plus",
											   false);
	}
	else
	{
		this->session_->announce_accessibility("Close Master League panel", false);
	}
}

void ClubOverworldState::warp_to_hub()
{
	this->suppress_active_pointer();
	this->map_open_ = false;
	this->modes_drawer_open_ = false;
	this->active_beat_id_.clear();
	this->beat_showing_response_ = false;
	this->hub_mode_ = true;
	this->dialogue_npc_index_.reset();
	this->dialogue_visitor_index_.reset();
	this->master_league_open_ = false;
	this->master_confirm_next_tier_ = false;
	this->dialogue_rematch_mode_ = false;
	this->prop_inspection_.reset();
	this->pending_talk_npc_index_.reset();
	this->pending_visitor_index_.reset();
	this->pending_station_kind_.reset();
	this->pending_prop_pos_.reset();
	this->path_.clear();
	this->moving_ = false;
	this->move_progress_ = 0.0f;
	this->rebuild_room();

	this->player_pos_ = this->room_.spawn;
	this->move_from_ = this->room_.spawn;
	this->move_to_ = this->room_.spawn;
	this->player_facing_ = FacingDir::up;

	this->request_current_room_bgm();
	this->session_->audio.play_sfx(SfxId::door_step, 0.7f);
	this->transition_.start_fade_in(this->session_->effective_palette().bg, 0.15f,
									this->session_->save.reduce_motion);
	this->show_toast("ManaClub Central Hub", 1.3f);
	this->try_trigger_beat_sheet();
	this->sync_room_mood_override();
}

void ClubOverworldState::warp_to_club(std::size_t target_club_index,
									  std::optional<GridPos> spawn_override,
									  FacingDir facing_override)
{
	const auto& clubs = this->session_->pack.clubs;
	if (clubs.empty())
	{
		this->warp_to_hub();
		return;
	}
	if (target_club_index >= clubs.size())
	{
		target_club_index = 0;
	}
	this->suppress_active_pointer();
	this->map_open_ = false;
	this->modes_drawer_open_ = false;
	this->active_beat_id_.clear();
	this->beat_showing_response_ = false;
	this->hub_mode_ = false;
	this->club_index_ = target_club_index;
	this->dialogue_npc_index_.reset();
	this->dialogue_visitor_index_.reset();
	this->master_league_open_ = false;
	this->master_confirm_next_tier_ = false;
	this->dialogue_rematch_mode_ = false;
	this->prop_inspection_.reset();
	this->pending_talk_npc_index_.reset();
	this->pending_visitor_index_.reset();
	this->pending_station_kind_.reset();
	this->pending_prop_pos_.reset();
	this->path_.clear();
	this->moving_ = false;
	this->move_progress_ = 0.0f;
	this->rebuild_room();

	const GridPos desired = spawn_override.value_or(this->room_.spawn);
	this->player_pos_ = is_walkable(this->room_, desired) ? desired : this->room_.spawn;
	this->move_from_ = this->player_pos_;
	this->move_to_ = this->player_pos_;
	this->player_facing_ = facing_override;

	this->request_current_room_bgm();
	this->session_->audio.play_sfx(SfxId::door_step, 0.7f);
	this->transition_.start_fade_in(this->session_->effective_palette().bg, 0.15f,
									this->session_->save.reduce_motion);

	const auto& club = clubs[this->club_index_];
	const rules::ModifierFlags eff_mods =
		world::effective_club_modifiers(club, this->session_->save.master_league_tier);
	if (!this->room_.club_unlocked)
	{
		this->show_toast(club.name + " (" + badge_unlock_message(club.required_badges) + ")");
	}
	else if (!eff_mods.empty())
	{
		this->show_toast(club.name + " [" + world::format_modifiers_short(eff_mods) + "]", 1.6f);
	}
	else
	{
		this->show_toast(club.name, 1.3f);
	}
	this->try_trigger_beat_sheet();
	this->sync_room_mood_override();
}

void ClubOverworldState::cycle_club(int delta, std::optional<GridPos> spawn_override,
									FacingDir facing_override)
{
	const auto& clubs = this->session_->pack.clubs;
	const int total_rooms = 1 + static_cast<int>(clubs.size());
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
		this->warp_to_hub();
	}
	else
	{
		this->warp_to_club(static_cast<std::size_t>(next - 1), spawn_override, facing_override);
	}
}

void ClubOverworldState::open_fast_travel_map()
{
	this->suppress_active_pointer();
	this->modes_drawer_open_ = false;
	this->dialogue_npc_index_.reset();
	this->dialogue_npc_unlocked_ = false;
	this->dialogue_rematch_mode_ = false;
	this->dialogue_visitor_index_.reset();
	this->master_league_open_ = false;
	this->master_confirm_next_tier_ = false;
	this->prop_inspection_.reset();
	this->map_open_ = true;
	this->clear_pending_movement_and_settle();
	if (this->hub_mode_ || this->session_->pack.clubs.empty())
	{
		this->map_page_ = 0;
		this->map_focus_ = 0;
	}
	else
	{
		this->map_page_ = this->club_index_ / map_clubs_per_page;
		this->map_focus_ = 1 + (this->club_index_ % map_clubs_per_page);
	}
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->session_->announce_accessibility("Fast-Travel Map opened", false);
	this->announce_map_focus();
}

void ClubOverworldState::close_fast_travel_map()
{
	if (this->map_open_)
	{
		this->map_open_ = false;
		this->session_->audio.play_sfx(SfxId::ui_back);
	}
}

void ClubOverworldState::change_map_page(int delta)
{
	const std::size_t pages = this->total_map_pages();
	if (pages <= 1 || delta == 0)
	{
		return;
	}
	const int count = static_cast<int>(pages);
	int next = (static_cast<int>(this->map_page_) + delta) % count;
	if (next < 0)
	{
		next += count;
	}
	this->map_page_ = static_cast<std::size_t>(next);
	this->map_focus_ = 0;
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->announce_map_focus();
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

bool ClubOverworldState::finish_step()
{
	this->player_pos_ = this->move_to_;
	this->move_from_ = this->player_pos_;
	this->moving_ = false;
	this->move_progress_ = 0.0f;

	if (tile_at(this->room_, this->player_pos_) == RoomTile::door)
	{
		this->path_.clear();
		this->pending_talk_npc_index_.reset();
		this->pending_visitor_index_.reset();
		this->pending_station_kind_.reset();
		this->pending_prop_pos_.reset();
		if (!this->is_overlay_open())
		{
			this->handle_door_arrival(this->player_pos_);
			return true;
		}
		return false;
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
		return true;
	}

	if (this->path_.empty() && this->pending_prop_pos_.has_value())
	{
		const GridPos prop_pos = *this->pending_prop_pos_;
		this->pending_prop_pos_.reset();
		if (const RoomProp* prop = prop_at(this->room_, prop_pos);
			prop != nullptr && prop->inspectable)
		{
			this->player_facing_ =
				direction_between(this->player_pos_, prop_pos, this->player_facing_);
			this->open_prop_inspection(*prop);
			return true;
		}
		return false;
	}

	if (this->path_.empty() && this->pending_visitor_index_.has_value())
	{
		const std::size_t vis_idx = *this->pending_visitor_index_;
		this->pending_visitor_index_.reset();
		if (vis_idx < this->room_.visitors.size())
		{
			this->player_facing_ = direction_between(
				this->player_pos_, this->room_.visitors[vis_idx].pos, this->player_facing_);
			this->open_visitor_dialogue(vis_idx);
			return this->dialogue_visitor_index_.has_value();
		}
		return false;
	}

	if (this->path_.empty() && this->pending_talk_npc_index_.has_value())
	{
		const std::size_t npc_idx = *this->pending_talk_npc_index_;
		this->pending_talk_npc_index_.reset();
		for (const RoomNpcPlacement& placement : this->room_.npcs)
		{
			if (placement.npc_index == npc_idx)
			{
				this->player_facing_ =
					direction_between(this->player_pos_, placement.pos, this->player_facing_);
				break;
			}
		}
		this->open_npc_dialogue(npc_idx);
		return this->dialogue_npc_index_.has_value();
	}

	return false;
}

void ClubOverworldState::handle_door_arrival(GridPos door_pos)
{
	if (door_pos == this->room_.door_left)
	{
		if (!this->session_->pack.clubs.empty())
		{
			this->cycle_club(-1, GridPos{7, 4}, FacingDir::left);
		}
		else
		{
			this->player_pos_ = GridPos{1, 4};
			this->move_from_ = this->player_pos_;
			this->move_to_ = this->player_pos_;
			this->player_facing_ = FacingDir::right;
		}
	}
	else if (door_pos == this->room_.door_right)
	{
		if (!this->session_->pack.clubs.empty())
		{
			this->cycle_club(1, GridPos{1, 4}, FacingDir::right);
		}
		else
		{
			this->player_pos_ = GridPos{7, 4};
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
		this->open_fast_travel_map();
	}
	else
	{
		// Fallback for extra authored 'D' door tiles in custom grids.
		this->player_pos_ =
			is_walkable(this->room_, this->room_.spawn) ? this->room_.spawn : GridPos{4, 6};
		this->move_from_ = this->player_pos_;
		this->move_to_ = this->player_pos_;
		this->player_facing_ = FacingDir::up;
		this->open_fast_travel_map();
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

std::optional<std::size_t> ClubOverworldState::faced_visitor_index() const noexcept
{
	const GridPos ahead = step_pos(this->player_pos_, this->player_facing_);
	for (std::size_t i = 0; i < this->room_.visitors.size(); ++i)
	{
		if (this->room_.visitors[i].pos == ahead)
		{
			return i;
		}
	}
	return std::nullopt;
}

std::string ClubOverworldState::interact_prompt_label() const
{
	const GridPos ahead = step_pos(this->player_pos_, this->player_facing_);
	if (this->hub_mode_)
	{
		if (const RoomVisitorPlacement* visitor = visitor_at(this->room_, ahead);
			visitor != nullptr)
		{
			return "A: " + visitor->name;
		}
		if (const RoomStation* st = station_at(this->room_, ahead); st != nullptr)
		{
			return "A: " + st->label;
		}
		if (const RoomProp* prop = prop_at(this->room_, ahead);
			prop != nullptr && prop->inspectable)
		{
			return prop_prompt_label(*prop);
		}
		if (ahead == this->room_.door_left && !this->session_->pack.clubs.empty())
		{
			return "A: Prev Club";
		}
		if (ahead == this->room_.door_right && !this->session_->pack.clubs.empty())
		{
			return "A: Next Club";
		}
		if (ahead == this->room_.door_bottom || tile_at(this->room_, ahead) == RoomTile::door)
		{
			return "A: Club Map";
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
		const ResolvedRoomActor actor = this->resolve_room_npc(*npc);
		if (actor.valid)
		{
			return "A: " + actor.name;
		}
	}
	if (ahead == this->room_.plinth_pos)
	{
		if (club.is_champion && this->session_->save.champion_defeated)
		{
			return "A: Master League";
		}
		return "A: " + club.badge_name;
	}
	if (const RoomProp* prop = prop_at(this->room_, ahead); prop != nullptr && prop->inspectable)
	{
		return prop_prompt_label(*prop);
	}
	if (ahead == this->room_.door_left && !this->session_->pack.clubs.empty())
	{
		return "A: Prev Club";
	}
	if (ahead == this->room_.door_right && !this->session_->pack.clubs.empty())
	{
		return "A: Next Club";
	}
	if (ahead == this->room_.door_bottom || tile_at(this->room_, ahead) == RoomTile::door)
	{
		return "A: Club Map";
	}
	return "Tap floor or D-pad";
}

void ClubOverworldState::activate_station(RoomStationKind kind)
{
	if (kind == RoomStationKind::club_directory)
	{
		this->open_fast_travel_map();
		return;
	}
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
	case RoomStationKind::spire:
		this->context()->push(std::make_unique<SpireState>(this->session_));
		break;
	case RoomStationKind::club_directory:
		break;
	}
}

void ClubOverworldState::handle_interact()
{
	if (this->master_league_open_)
	{
		if (this->master_focus_ == 0)
		{
			if (this->session_->save.master_league_tier == 0)
			{
				this->enter_or_advance_master_league();
			}
			else
			{
				this->launch_title_defense_duel();
			}
		}
		else if (this->master_focus_ == 2 && this->session_->save.master_league_tier > 0)
		{
			this->enter_or_advance_master_league();
		}
		else
		{
			this->close_master_league_panel();
		}
		return;
	}
	if (this->dialogue_visitor_index_.has_value())
	{
		const std::size_t idx = *this->dialogue_visitor_index_;
		const bool can_trade =
			idx < this->room_.visitors.size() &&
			this->room_.visitors[idx].kind == world::HubVisitorKind::card_trader &&
			this->room_.visitors[idx].trader_offer.has_value() &&
			this->room_.visitors[idx].trader_offer->available;
		if (can_trade && this->visitor_focus_ == 0)
		{
			this->execute_visitor_trade();
		}
		else
		{
			this->close_visitor_dialogue();
		}
		return;
	}
	if (this->prop_inspection_.has_value())
	{
		this->close_prop_inspection();
		return;
	}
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

	if (const std::optional<std::size_t> vis_idx = this->faced_visitor_index(); vis_idx.has_value())
	{
		this->open_visitor_dialogue(*vis_idx);
		return;
	}

	if (const std::optional<std::size_t> npc_idx = this->faced_npc_index(); npc_idx.has_value())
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
	if (!this->hub_mode_ && ahead == this->room_.plinth_pos &&
		this->club_index_ < this->session_->pack.clubs.size())
	{
		const auto& club = this->session_->pack.clubs[this->club_index_];
		if (club.is_champion && this->session_->save.champion_defeated)
		{
			this->open_master_league_panel();
			return;
		}
		this->session_->audio.play_sfx(SfxId::trigger_chime, 0.7f);
		if (!this->room_.club_unlocked)
		{
			this->show_toast(club.badge_name + " - " + badge_unlock_message(club.required_badges));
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
	if (const RoomProp* prop = prop_at(this->room_, ahead); prop != nullptr && prop->inspectable)
	{
		this->open_prop_inspection(*prop);
		return;
	}

	if (ahead == this->room_.door_left || ahead == this->room_.door_right ||
		ahead == this->room_.door_bottom || tile_at(this->room_, ahead) == RoomTile::door)
	{
		this->handle_door_arrival(ahead);
		return;
	}

	this->session_->audio.play_sfx(SfxId::ui_back, 0.5f);
}

void ClubOverworldState::open_modes_drawer()
{
	this->suppress_active_pointer();
	this->dialogue_npc_index_.reset();
	this->dialogue_npc_unlocked_ = false;
	this->dialogue_rematch_mode_ = false;
	this->dialogue_visitor_index_.reset();
	this->master_league_open_ = false;
	this->master_confirm_next_tier_ = false;
	this->prop_inspection_.reset();
	this->map_open_ = false;
	this->clear_pending_movement_and_settle();
	this->modes_drawer_open_ = true;
	this->modes_focus_ = 0;
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->announce_modes_focus();
}

void ClubOverworldState::close_modes_drawer()
{
	if (!this->modes_drawer_open_)
	{
		return;
	}
	this->modes_drawer_open_ = false;
	this->session_->audio.play_sfx(SfxId::ui_back);
	this->session_->announce_accessibility("Game Modes menu closed", false);
}

void ClubOverworldState::announce_modes_focus() const
{
	const int claimable = count_claimable_bounties(this->session_->save);
	const int unsolved = count_unsolved_puzzles(this->session_->save, this->session_->pack);
	std::string msg;
	switch (this->modes_focus_)
	{
	case 0:
		msg = "Limited Draft. Draft or sealed deck run";
		break;
	case 1:
		msg = unsolved > 0 ? ("Duel Puzzles. " + std::to_string(unsolved) + " unsolved")
						   : "Duel Puzzles. All puzzles solved";
		break;
	case 2:
		msg = claimable > 0
				  ? ("Bounties and Quests. " + std::to_string(claimable) + " ready to claim")
				  : "Bounties and Quests. Track goals and earn coins";
		break;
	case 3:
		msg = "Skirmish Lab. Custom rules and free play";
		break;
	case 4:
		msg = "Tournament Cup. Bracket and daily challenge";
		break;
	case 5:
		msg = "Profile and Style. Badges, stats and cosmetics";
		break;
	case 6:
		msg = this->has_active_spire_run_ ? "Relic Spire. Resume active run"
										  : "Relic Spire. 9-floor roguelike gauntlet";
		break;
	default:
		msg = "Close Game Modes menu";
		break;
	}
	this->session_->announce_accessibility(msg, false);
}

void ClubOverworldState::activate_modes_item(std::size_t index)
{
	if (index >= 7)
	{
		this->close_modes_drawer();
		return;
	}
	this->modes_drawer_open_ = false;
	switch (index)
	{
	case 0:
		this->activate_station(RoomStationKind::limited);
		break;
	case 1:
		this->activate_station(RoomStationKind::puzzles);
		break;
	case 2:
		this->activate_station(RoomStationKind::bounties);
		break;
	case 3:
		this->activate_station(RoomStationKind::skirmish);
		break;
	case 4:
		this->activate_station(RoomStationKind::tournament);
		break;
	case 5:
		this->activate_station(RoomStationKind::trophy_plinth);
		break;
	case 6:
		this->activate_station(RoomStationKind::spire);
		break;
	default:
		break;
	}
}

void ClubOverworldState::try_auto_launch_first_duel()
{
	if (this->session_->pack.clubs.empty())
	{
		return;
	}
	this->hub_mode_ = false;
	this->club_index_ = 0;
	this->rebuild_room();
	this->player_pos_ = this->room_.spawn;
	this->move_from_ = this->room_.spawn;
	this->move_to_ = this->room_.spawn;
	this->player_facing_ = FacingDir::up;

	const auto& club = this->session_->pack.clubs[0];
	std::optional<std::size_t> target_npc;
	for (std::size_t i = 0; i < club.npcs.size(); ++i)
	{
		const world::NpcDef& npc = club.npcs[i];
		if (npc.role == world::NpcRole::member &&
			world::is_npc_visible(this->session_->save, this->session_->pack, club.id, npc.id) &&
			world::is_npc_unlocked(this->session_->save, this->session_->pack, club.id, npc.id))
		{
			target_npc = i;
			break;
		}
	}
	if (!target_npc.has_value())
	{
		for (std::size_t i = 0; i < club.npcs.size(); ++i)
		{
			const world::NpcDef& npc = club.npcs[i];
			if (world::is_npc_visible(this->session_->save, this->session_->pack, club.id,
									  npc.id) &&
				world::is_npc_unlocked(this->session_->save, this->session_->pack, club.id, npc.id))
			{
				target_npc = i;
				break;
			}
		}
	}
	if (!target_npc.has_value())
	{
		return;
	}
	this->dialogue_npc_index_ = *target_npc;
	this->dialogue_npc_unlocked_ = true;
	this->dialogue_rematch_mode_ = false;
	this->launch_selected_duel();
}

void ClubOverworldState::handle_cancel()
{
	if (this->modes_drawer_open_)
	{
		this->close_modes_drawer();
		return;
	}
	if (this->map_open_)
	{
		this->close_fast_travel_map();
		return;
	}
	if (this->master_league_open_)
	{
		this->close_master_league_panel();
		return;
	}
	if (this->is_beat_overlay_open())
	{
		this->skip_active_beat();
		return;
	}
	if (this->dialogue_visitor_index_.has_value())
	{
		this->close_visitor_dialogue();
		return;
	}
	if (this->prop_inspection_.has_value())
	{
		this->close_prop_inspection();
		return;
	}
	if (this->dialogue_npc_index_.has_value())
	{
		this->close_dialogue();
		return;
	}
	if (!this->path_.empty() || this->pending_talk_npc_index_.has_value() ||
		this->pending_visitor_index_.has_value() || this->pending_station_kind_.has_value() ||
		this->pending_prop_pos_.has_value())
	{
		this->path_.clear();
		this->pending_talk_npc_index_.reset();
		this->pending_visitor_index_.reset();
		this->pending_station_kind_.reset();
		this->pending_prop_pos_.reset();
		this->session_->audio.play_sfx(SfxId::ui_back, 0.6f);
		return;
	}
	this->session_->stop_rumble();
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->context()->push(std::make_unique<SettingsState>(
		this->session_, true, [this]() { this->pending_return_to_title_ = true; }));
}

void ClubOverworldState::open_npc_dialogue(std::size_t npc_index)
{
	if (this->hub_mode_ || this->club_index_ >= this->session_->pack.clubs.size())
	{
		return;
	}
	const ResolvedRoomActor actor = this->resolve_room_npc_by_index(npc_index);
	if (!actor.valid)
	{
		return;
	}
	const auto& club = this->session_->pack.clubs[this->club_index_];

	std::string body_text;
	if (!actor.is_rival && npc_index < club.npcs.size())
	{
		const auto& npc = club.npcs[npc_index];
		if (!this->room_.club_unlocked || !actor.unlocked)
		{
			body_text = npc_lock_reason(this->session_->save, this->session_->pack, club, npc,
										this->room_.club_unlocked, false);
		}
		else
		{
			body_text = actor.greeting;
		}
	}
	else if (!this->room_.club_unlocked)
	{
		body_text = badge_unlock_message(club.required_badges) + " to challenge " + club.name + ".";
	}
	else if (!actor.unlocked)
	{
		body_text = "Defeat the club regulars first to challenge " + actor.name + ".";
	}
	else
	{
		body_text = actor.greeting;
	}

	const labrador::RenderResources* resources = this->session_->app->render_resources();
	this->suppress_active_pointer();
	this->prop_inspection_.reset();
	this->dialogue_visitor_index_.reset();
	this->master_league_open_ = false;
	this->master_confirm_next_tier_ = false;
	this->dialogue_npc_index_ = npc_index;
	this->dialogue_npc_unlocked_ = actor.unlocked;
	this->dialogue_rematch_mode_ = false;
	this->dialogue_focus_ = actor.unlocked ? 0 : 1;
	this->dialogue_wrapped_text_ =
		wrap_utf8_text(*resources, route_accessible_font(this->session_->mono_font), body_text,
					   238.0f, this->camera_.scale);
	this->clear_pending_movement_and_settle();
	this->refresh_deck_validation_cache();
	this->session_->audio.play_sfx(actor.unlocked ? SfxId::ui_tap : SfxId::ui_back);
	this->session_->announce_accessibility(actor.unlocked ? (actor.name + ". " + body_text)
														  : (actor.name + " locked. " + body_text),
										   false);
}

void ClubOverworldState::close_dialogue()
{
	if (this->dialogue_npc_index_.has_value())
	{
		this->dialogue_npc_index_.reset();
		this->dialogue_npc_unlocked_ = false;
		this->dialogue_rematch_mode_ = false;
		this->dialogue_wrapped_text_.clear();
		this->session_->audio.play_sfx(SfxId::ui_back);
	}
}

void ClubOverworldState::open_visitor_dialogue(std::size_t visitor_index)
{
	if (visitor_index >= this->room_.visitors.size())
	{
		return;
	}
	const RoomVisitorPlacement& v = this->room_.visitors[visitor_index];
	const labrador::RenderResources* resources = this->session_->app->render_resources();
	this->suppress_active_pointer();
	this->dialogue_npc_index_.reset();
	this->dialogue_npc_unlocked_ = false;
	this->dialogue_rematch_mode_ = false;
	this->dialogue_wrapped_text_.clear();
	this->prop_inspection_.reset();
	this->master_league_open_ = false;
	this->master_confirm_next_tier_ = false;
	this->clear_pending_movement_and_settle();

	this->dialogue_visitor_index_ = visitor_index;
	this->visitor_wrapped_greeting_ =
		wrap_utf8_text(*resources, route_accessible_font(this->session_->mono_font), v.greeting,
					   238.0f, this->camera_.scale);
	this->visitor_wrapped_tip_ =
		wrap_utf8_text(*resources, route_accessible_font(this->session_->small_font), v.tip_line,
					   238.0f, this->camera_.scale);
	const bool can_trade = (v.kind == world::HubVisitorKind::card_trader) &&
						   v.trader_offer.has_value() && v.trader_offer->available;
	this->visitor_focus_ = can_trade ? 0 : 1;
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->session_->announce_accessibility(v.name + ". " + v.greeting, false);
}

void ClubOverworldState::close_visitor_dialogue()
{
	if (this->dialogue_visitor_index_.has_value())
	{
		this->dialogue_visitor_index_.reset();
		this->visitor_wrapped_greeting_.clear();
		this->visitor_wrapped_tip_.clear();
		this->session_->audio.play_sfx(SfxId::ui_back);
	}
}

void ClubOverworldState::execute_visitor_trade()
{
	if (!this->dialogue_visitor_index_.has_value() ||
		*this->dialogue_visitor_index_ >= this->room_.visitors.size())
	{
		return;
	}
	const world::HubTraderOffer pre_offer =
		world::current_hub_trader_offer(this->session_->save, this->session_->pack);
	if (!pre_offer.available)
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast((this->session_->save.trader_last_swap_seed == pre_offer.seed)
							 ? "Already traded this rotation!"
							 : "Cannot complete trade right now.");
		return;
	}
	if (!world::execute_hub_trader_swap(this->session_->save, this->session_->pack))
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Trade unavailable.");
		return;
	}
	const rules::CardDef* recv_card =
		world::find_card(this->session_->pack, pre_offer.receive_card_id);
	const std::string recv_name = recv_card ? recv_card->name : pre_offer.receive_card_id;

	this->session_->persist_save();
	this->sync_secret_unlocks(false);
	this->rebuild_room();
	this->session_->audio.play_sfx(SfxId::badge_jingle, 0.85f);
	this->show_toast("Traded for " + recv_name + "!", 2.2f);

	if (*this->dialogue_visitor_index_ < this->room_.visitors.size())
	{
		const RoomVisitorPlacement& v = this->room_.visitors[*this->dialogue_visitor_index_];
		const labrador::RenderResources* resources = this->session_->app->render_resources();
		this->visitor_wrapped_greeting_ =
			wrap_utf8_text(*resources, route_accessible_font(this->session_->mono_font), v.greeting,
						   238.0f, this->camera_.scale);
		this->visitor_wrapped_tip_ =
			wrap_utf8_text(*resources, route_accessible_font(this->session_->small_font),
						   v.tip_line, 238.0f, this->camera_.scale);
	}
	this->visitor_focus_ = 1;
}

void ClubOverworldState::open_master_league_panel()
{
	if (!this->session_->save.champion_defeated)
	{
		return;
	}
	this->suppress_active_pointer();
	this->dialogue_npc_index_.reset();
	this->dialogue_npc_unlocked_ = false;
	this->dialogue_rematch_mode_ = false;
	this->dialogue_wrapped_text_.clear();
	this->dialogue_visitor_index_.reset();
	this->prop_inspection_.reset();
	this->clear_pending_movement_and_settle();
	this->refresh_deck_validation_cache();
	this->master_league_open_ = true;
	this->master_confirm_next_tier_ = false;
	this->master_focus_ = 0;
	this->session_->audio.play_sfx(SfxId::trigger_chime, 0.75f);
	this->session_->announce_accessibility("Master League panel opened", false);
	this->announce_master_focus();
}

void ClubOverworldState::close_master_league_panel()
{
	if (this->master_league_open_)
	{
		this->master_league_open_ = false;
		this->master_confirm_next_tier_ = false;
		this->session_->audio.play_sfx(SfxId::ui_back);
	}
}

void ClubOverworldState::enter_or_advance_master_league()
{
	if (!world::can_enter_master_league(this->session_->save))
	{
		this->master_confirm_next_tier_ = false;
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast(this->session_->save.champion_defeated ? "Max Master Tier reached!"
																: "Defeat the Champion first!");
		return;
	}
	if (this->session_->save.master_league_tier > 0 &&
		!world::can_advance_master_league(this->session_->save, this->session_->pack))
	{
		this->master_confirm_next_tier_ = false;
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Earn all NG+ club badges first!");
		return;
	}
	if (this->session_->save.master_league_tier > 0 && !this->master_confirm_next_tier_)
	{
		this->master_confirm_next_tier_ = true;
		this->session_->audio.play_sfx(SfxId::ui_tap, 0.65f);
		this->show_toast("Tap again to advance Master Tier");
		return;
	}
	if (world::enter_master_league(this->session_->save, this->session_->pack))
	{
		this->master_confirm_next_tier_ = false;
		this->master_focus_ = 0;
		this->sync_secret_unlocks(false);
		this->session_->persist_save();
		this->rebuild_room();
		this->session_->audio.play_sfx(SfxId::trophy_fanfare);
		const std::string msg = "Master League Tier " +
								std::to_string(this->session_->save.master_league_tier) +
								" active!";
		this->show_toast(msg, 2.4f);
		this->session_->announce_accessibility(msg, true);
	}
	else
	{
		this->master_confirm_next_tier_ = false;
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Cannot advance Master Tier yet!");
	}
}

void ClubOverworldState::launch_title_defense_duel()
{
	if (this->session_->save.master_league_tier <= 0)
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

	const world::TitleDefenseChallenger challenger =
		world::current_title_defense_challenger(this->session_->save, this->session_->pack);
	if (challenger.npc_id.empty() || challenger.deck_id.empty())
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("No Title Challenger available.");
		return;
	}

	if (!challenger.modifiers.empty())
	{
		const world::ModifierLegalityResult mod_check = world::validate_deck_for_modifiers(
			active_deck_entries(this->session_->save, this->session_->pack),
			active_deck_sideboard(this->session_->save), this->session_->pack,
			challenger.modifiers);
		if (!mod_check.legal)
		{
			const std::string mod_label = world::format_modifiers_label(challenger.modifiers);
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Deck illegal for " + mod_label + "!", 2.4f);
			return;
		}
	}

	world::NpcDef npc;
	npc.id = challenger.npc_id;
	npc.name = challenger.name;
	npc.title = challenger.title;
	npc.deck_id = challenger.deck_id;
	npc.portrait = challenger.portrait;
	npc.reward_currency = challenger.reward_currency;
	npc.reward_booster_id = challenger.reward_booster_id;
	npc.role = world::NpcRole::champion;
	npc.ai_tier = challenger.ai_tier;
	npc.greeting = "Ready to defend your crown in the Master League?";
	std::size_t td_club_idx = this->club_index_;
	for (std::size_t ci = 0; ci < this->session_->pack.clubs.size(); ++ci)
	{
		const world::ClubDef& club = this->session_->pack.clubs[ci];
		if (club.id != challenger.club_id)
		{
			continue;
		}
		td_club_idx = ci;
		for (const world::NpcDef& club_npc : club.npcs)
		{
			if (club_npc.id == challenger.npc_id)
			{
				npc.rule_overrides = club_npc.rule_overrides;
				npc.ai_profile = club_npc.ai_profile;
				npc.master_ai_profile = club_npc.master_ai_profile;
				npc.ai_tells = club_npc.ai_tells;
				break;
			}
		}
		break;
	}
	const rules::AiProfile td_profile = world::effective_npc_ai_profile(
		td_club_idx, npc, true, this->session_->save.casual_assist, true);

	const std::string club_id = challenger.club_id;
	const std::uint64_t seed = this->session_->next_rng_seed();

	this->master_league_open_ = false;
	this->master_confirm_next_tier_ = false;
	this->session_->stop_rumble();
	this->session_->audio.play_sfx(SfxId::ui_tap);

	auto duel = std::make_unique<DuelState>(this->session_, club_id, npc, seed,
											DuelState::MatchCompleteCallback{}, false,
											challenger.ai_tier, true, true);
	duel->set_seat_ai_profile(1, td_profile, npc.ai_tells);
	duel->set_match_complete_with_telemetry_callback(
		[this, club_id,
		 npc_id = npc.id](int outcome, const world::DuelTelemetry& tel) -> world::DuelRewardSummary
		{
			CampaignPostDuelInput input;
			input.club_id = club_id;
			input.npc_id = npc_id;
			input.is_title_defense = true;
			input.victory_shown_this_session = this->session_->victory_shown_this_session;
			input.outcome = outcome;
			input.telemetry = tel;
			const CampaignPostDuelOutcome post =
				apply_campaign_post_duel(this->session_->save, this->session_->pack, input);
			this->session_->persist_save();
			if (!post.primary_toast.text.empty())
			{
				this->pending_toast_text_ = post.primary_toast.text;
			}
			return post.reward;
		});
	duel->set_title_defense(true);
	duel->set_modifiers(challenger.modifiers);
	duel->set_rule_overrides(npc.rule_overrides);
	this->context()->push(std::move(duel));
}

void ClubOverworldState::open_prop_inspection(const RoomProp& prop)
{
	const labrador::RenderResources* resources = this->session_->app->render_resources();
	this->suppress_active_pointer();
	this->dialogue_npc_index_.reset();
	this->dialogue_npc_unlocked_ = false;
	this->dialogue_rematch_mode_ = false;
	this->dialogue_wrapped_text_.clear();
	this->dialogue_visitor_index_.reset();
	this->master_league_open_ = false;
	this->master_confirm_next_tier_ = false;
	this->clear_pending_movement_and_settle();

	PropInspection insp;
	insp.kind = prop.kind;
	insp.club_prop_kind = prop.club_prop_kind;
	insp.title = prop.title.empty() ? std::string(prop_kind_badge(prop.kind, prop.club_prop_kind))
									: prop.title;
	const std::string body = prop.text.empty() ? "Nothing written here." : prop.text;
	insp.wrapped_text = wrap_utf8_text(*resources, route_accessible_font(this->session_->mono_font),
									   body, 238.0f, this->camera_.scale);
	const std::string announce_line = insp.title + ". " + body;
	this->prop_inspection_ = std::move(insp);
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->session_->announce_accessibility(announce_line, false);
}

void ClubOverworldState::close_prop_inspection()
{
	if (this->prop_inspection_.has_value())
	{
		this->prop_inspection_.reset();
		this->session_->audio.play_sfx(SfxId::ui_back);
	}
}

void ClubOverworldState::launch_selected_duel()
{
	if (!this->dialogue_npc_index_.has_value() || !this->dialogue_npc_unlocked_ ||
		this->hub_mode_ || this->club_index_ >= this->session_->pack.clubs.size())
	{
		return;
	}
	const ResolvedRoomActor actor = this->resolve_room_npc_by_index(*this->dialogue_npc_index_);
	if (!actor.valid)
	{
		this->close_dialogue();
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
	const int master_tier = this->session_->save.master_league_tier;
	const rules::ModifierFlags effective_mods = world::effective_club_modifiers(club, master_tier);
	if (!effective_mods.empty())
	{
		const world::ModifierLegalityResult mod_check = world::validate_deck_for_modifiers(
			active_deck_entries(this->session_->save, this->session_->pack),
			active_deck_sideboard(this->session_->save), this->session_->pack, effective_mods);
		if (!mod_check.legal)
		{
			const std::string mod_label = world::format_modifiers_label(effective_mods);
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Deck illegal for " + mod_label + "!", 2.4f);
			return;
		}
	}

	world::NpcDef npc;
	const bool is_rival = actor.is_rival;
	const bool is_secret = actor.is_secret;
	bool rematch_mode = false;
	if (!is_rival && *this->dialogue_npc_index_ < club.npcs.size())
	{
		npc = club.npcs[*this->dialogue_npc_index_];
		rematch_mode = this->dialogue_rematch_mode_ && can_npc_rematch(this->session_->save, npc);
		npc.deck_id = std::string(world::effective_npc_deck_id(npc, rematch_mode, master_tier));
	}
	else
	{
		npc.id = actor.id;
		npc.name = actor.name;
		npc.title = actor.title;
		npc.deck_id = actor.deck_id;
		npc.greeting = actor.greeting;
		npc.reward_currency = actor.reward_currency;
		npc.role = actor.role;
		npc.portrait = actor.portrait;
		npc.reward_booster_id = actor.reward_booster_id;
		npc.victory_line = actor.victory_line;
		npc.defeat_line = actor.defeat_line;
		npc.ai_tier = actor.ai_tier;
		npc.duel_bgm = actor.duel_bgm;
		if (is_rival)
		{
			if (const world::RivalArcDef* arc =
					world::find_rival_arc(this->session_->pack, actor.id))
			{
				for (const world::RivalStageDef& st : arc->stages)
				{
					if (st.stage_index == actor.rival_stage_index)
					{
						npc.ai_profile = st.ai_profile;
						npc.ai_tells = st.ai_tells;
						break;
					}
				}
			}
		}
	}

	const rules::AiDifficulty ai_tier = world::effective_npc_ai_tier(
		this->club_index_, npc, rematch_mode, this->session_->save.casual_assist, master_tier);
	const rules::AiProfile ai_profile = world::effective_npc_ai_profile(
		this->club_index_, npc, rematch_mode, this->session_->save.casual_assist, master_tier > 0);
	const bool boss_bgm =
		rematch_mode || npc.role == world::NpcRole::champion || is_rival || is_secret;
	const std::string club_id = club.id;
	const std::string opp_id = actor.id;
	this->dialogue_npc_index_.reset();
	this->dialogue_npc_unlocked_ = false;
	this->dialogue_rematch_mode_ = false;

	const std::uint64_t seed = this->session_->next_rng_seed();
	this->session_->stop_rumble();
	this->session_->audio.play_sfx(SfxId::ui_tap);

	auto duel = std::make_unique<DuelState>(this->session_, club_id, npc, seed,
											DuelState::MatchCompleteCallback{}, false, ai_tier,
											boss_bgm, rematch_mode);
	duel->set_seat_ai_profile(1, ai_profile, npc.ai_tells);
	duel->set_match_complete_with_telemetry_callback(
		[this, club_id, opp_id, is_rival, is_secret,
		 rematch_mode](int outcome, const world::DuelTelemetry& tel) -> world::DuelRewardSummary
		{
			CampaignPostDuelInput input;
			input.club_id = club_id;
			input.npc_id = opp_id;
			input.is_rival = is_rival;
			input.is_secret = is_secret;
			input.rival_arc_id = is_rival ? std::string_view(opp_id) : std::string_view{};
			input.rematch_mode = rematch_mode;
			input.victory_shown_this_session = this->session_->victory_shown_this_session;
			input.outcome = outcome;
			input.telemetry = tel;
			const CampaignPostDuelOutcome post =
				apply_campaign_post_duel(this->session_->save, this->session_->pack, input);
			this->session_->persist_save();
			if (post.show_victory_screen)
			{
				this->pending_victory_screen_ = true;
			}
			else if (!post.primary_toast.text.empty())
			{
				this->pending_toast_text_ = post.primary_toast.text;
			}
			return post.reward;
		});
	duel->set_modifiers(effective_mods);
	duel->set_rule_overrides(npc.rule_overrides);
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
	std::optional<world::BoosterOpenResult> result =
		world::open_booster(this->session_->save, this->session_->pack, booster_id,
							this->session_->next_rng_seed(), false);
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
	this->context()->push(std::make_unique<BoosterOpenState>(this->session_, std::move(*result)));
}

void ClubOverworldState::open_club_hall_list()
{
	this->map_open_ = false;
	this->session_->stop_rumble();
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->context()->push(std::make_unique<ClubHallState>(
		this->session_, this->club_index_,
		[this](std::size_t selected_idx) { this->pending_sync_club_index_ = selected_idx; }));
}

void ClubOverworldState::handle_room_tap(const labrador::Vector2F& pos)
{
	const int tx = static_cast<int>(std::floor(pos.x / overworld_tile_px));
	const int ty = static_cast<int>(std::floor(pos.y / overworld_tile_px));
	const GridPos goal{tx, ty};
	if (!in_room_bounds(goal))
	{
		return;
	}

	// Tapped a Hub visitor (Club Scout / Rotating Card Trader).
	for (std::size_t vi = 0; vi < this->room_.visitors.size(); ++vi)
	{
		if (this->room_.visitors[vi].pos != goal)
		{
			continue;
		}
		const GridPos origin = this->moving_ ? this->move_to_ : this->player_pos_;
		const int manhattan = (goal.x > origin.x ? goal.x - origin.x : origin.x - goal.x) +
							  (goal.y > origin.y ? goal.y - origin.y : origin.y - goal.y);
		if (manhattan == 1 && !this->moving_)
		{
			this->player_facing_ = direction_between(this->player_pos_, goal, this->player_facing_);
			this->open_visitor_dialogue(vi);
			return;
		}
		const std::optional<GridPos> stand_pos = find_adjacent_walkable(this->room_, goal, origin);
		if (!stand_pos.has_value())
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Path blocked");
			return;
		}
		if (*stand_pos == origin)
		{
			this->path_.clear();
			this->pending_talk_npc_index_.reset();
			this->pending_station_kind_.reset();
			this->pending_prop_pos_.reset();
			this->pending_visitor_index_ = vi;
			if (!this->moving_)
			{
				this->player_facing_ =
					direction_between(this->player_pos_, goal, this->player_facing_);
				this->pending_visitor_index_.reset();
				this->open_visitor_dialogue(vi);
			}
			return;
		}
		this->path_ = find_path(this->room_, origin, *stand_pos);
		this->pending_talk_npc_index_.reset();
		this->pending_station_kind_.reset();
		this->pending_prop_pos_.reset();
		this->pending_visitor_index_ = vi;
		this->session_->audio.play_sfx(SfxId::ui_tap, 0.55f);
		return;
	}

	// Tapped an NPC / Rival.
	if (const RoomNpcPlacement* npc = npc_at(this->room_, goal); npc != nullptr)
	{
		const GridPos origin = this->moving_ ? this->move_to_ : this->player_pos_;
		const int manhattan = (goal.x > origin.x ? goal.x - origin.x : origin.x - goal.x) +
							  (goal.y > origin.y ? goal.y - origin.y : origin.y - goal.y);
		if (manhattan == 1 && !this->moving_)
		{
			this->player_facing_ = direction_between(this->player_pos_, goal, this->player_facing_);
			this->open_npc_dialogue(npc->npc_index);
			return;
		}
		const std::optional<GridPos> stand_pos = find_adjacent_walkable(this->room_, goal, origin);
		if (!stand_pos.has_value())
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Path blocked");
			return;
		}
		if (*stand_pos == origin)
		{
			this->path_.clear();
			this->pending_visitor_index_.reset();
			this->pending_station_kind_.reset();
			this->pending_prop_pos_.reset();
			this->pending_talk_npc_index_ = npc->npc_index;
			if (!this->moving_)
			{
				this->player_facing_ =
					direction_between(this->player_pos_, goal, this->player_facing_);
				this->pending_talk_npc_index_.reset();
				this->open_npc_dialogue(npc->npc_index);
			}
			return;
		}
		this->path_ = find_path(this->room_, origin, *stand_pos);
		this->pending_visitor_index_.reset();
		this->pending_station_kind_.reset();
		this->pending_prop_pos_.reset();
		this->pending_talk_npc_index_ = npc->npc_index;
		this->session_->audio.play_sfx(SfxId::ui_tap, 0.55f);
		return;
	}

	// Tapped an interactive Hub station.
	if (const RoomStation* st = station_at(this->room_, goal); st != nullptr)
	{
		const GridPos origin = this->moving_ ? this->move_to_ : this->player_pos_;
		const int manhattan = (goal.x > origin.x ? goal.x - origin.x : origin.x - goal.x) +
							  (goal.y > origin.y ? goal.y - origin.y : origin.y - goal.y);
		if (manhattan == 1 && !this->moving_)
		{
			this->player_facing_ = direction_between(this->player_pos_, goal, this->player_facing_);
			this->activate_station(st->kind);
			return;
		}
		const std::optional<GridPos> stand_pos = find_adjacent_walkable(this->room_, goal, origin);
		if (!stand_pos.has_value())
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}
		this->path_ = find_path(this->room_, origin, *stand_pos);
		this->pending_talk_npc_index_.reset();
		this->pending_visitor_index_.reset();
		this->pending_prop_pos_.reset();
		this->pending_station_kind_ = st->kind;
		this->session_->audio.play_sfx(SfxId::ui_tap, 0.55f);
		return;
	}

	// Tapped the trophy plinth.
	if (!this->hub_mode_ && goal == this->room_.plinth_pos &&
		this->club_index_ < this->session_->pack.clubs.size())
	{
		const auto& club = this->session_->pack.clubs[this->club_index_];
		if (club.is_champion && this->session_->save.champion_defeated)
		{
			this->open_master_league_panel();
			return;
		}
		this->session_->audio.play_sfx(SfxId::trigger_chime, 0.7f);
		if (!this->room_.club_unlocked)
		{
			this->show_toast(club.badge_name + " - " + badge_unlock_message(club.required_badges));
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

	// Tapped an inspectable prop (rule_board, signpost, bookshelf, duel_table, banner, ClubProps).
	if (const RoomProp* prop = prop_at(this->room_, goal); prop != nullptr && prop->inspectable)
	{
		if (!prop->blocks_movement)
		{
			this->open_prop_inspection(*prop);
			return;
		}
		const GridPos origin = this->moving_ ? this->move_to_ : this->player_pos_;
		const int manhattan = (goal.x > origin.x ? goal.x - origin.x : origin.x - goal.x) +
							  (goal.y > origin.y ? goal.y - origin.y : origin.y - goal.y);
		if (manhattan == 1 && !this->moving_)
		{
			this->player_facing_ = direction_between(this->player_pos_, goal, this->player_facing_);
			this->open_prop_inspection(*prop);
			return;
		}
		const std::optional<GridPos> stand_pos = find_adjacent_walkable(this->room_, goal, origin);
		if (stand_pos.has_value() && *stand_pos != origin)
		{
			this->path_ = find_path(this->room_, origin, *stand_pos);
			this->pending_talk_npc_index_.reset();
			this->pending_visitor_index_.reset();
			this->pending_station_kind_.reset();
			this->pending_prop_pos_ = goal;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.55f);
			return;
		}
		this->open_prop_inspection(*prop);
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
	this->pending_visitor_index_.reset();
	this->pending_station_kind_.reset();
	this->pending_prop_pos_.reset();
	this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
}

std::optional<FacingDir>
ClubOverworldState::read_held_direction(const PointerSnapshot& ptr,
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
		if (contains(offset_rect_y(dpad_up_btn, ctrl_eh), ptr.pos))
			return FacingDir::up;
		if (contains(offset_rect_y(dpad_down_btn, ctrl_eh), ptr.pos))
			return FacingDir::down;
		if (contains(offset_rect_y(dpad_left_btn, ctrl_eh), ptr.pos))
			return FacingDir::left;
		if (contains(offset_rect_y(dpad_right_btn, ctrl_eh), ptr.pos))
			return FacingDir::right;
	}
	return std::nullopt;
}

void ClubOverworldState::update(float dt)
{
	this->session_->poll_audio(dt);
	if (this->sync_reload_generation())
	{
		return;
	}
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
	if (this->auto_launch_first_duel_)
	{
		this->auto_launch_first_duel_ = false;
		this->try_auto_launch_first_duel();
		return;
	}

	PointerSnapshot ptr =
		this->pointer_.update(dt, *this->session_->app->mouse(), *this->session_->app->touch(),
							  this->camera_, this->viewport_);
	const bool contact_active = (ptr.pressed || ptr.held) && !ptr.released;
	if (this->suppress_pointer_until_release_)
	{
		if (!contact_active || ptr.pressed)
		{
			this->suppress_pointer_until_release_ = false;
		}
		if (this->suppress_pointer_until_release_ || ptr.released)
		{
			ptr.pressed = false;
			ptr.held = false;
			ptr.released = false;
			ptr.tap_released = false;
			ptr.long_pressed = false;
			ptr.drag_started = false;
			ptr.dragging = false;
			ptr.drag_released = false;
		}
	}
	this->pointer_contact_active_ = contact_active;
	const bool tap_released = effective_tap_released(ptr, this->session_->save.tap_only_mode);
	const bool pointer_active = ptr.pressed || ptr.held || ptr.released || ptr.right_pressed;
	const UiInputSnapshot ui = this->session_->poll_ui_input(dt, pointer_active);

	// Advance current tile-to-tile interpolation only while no overlay is open.
	if (!this->is_overlay_open() && this->moving_)
	{
		this->move_progress_ += dt / step_duration_sec;
		if (this->move_progress_ >= 1.0f)
		{
			const bool arrival_triggered = this->finish_step();
			if (this->handle_pending_transitions() || arrival_triggered)
			{
				return;
			}
		}
	}

	const float eh = std::max(0.0f, this->view_height_ - logical_height);
	const float ctrl_eh = std::floor(eh * 0.5f);

	// Modes Drawer Overlay input.
	if (this->modes_drawer_open_)
	{
		if (this->modes_focus_ >= modes_item_count)
		{
			this->modes_focus_ = 0;
		}
		if (ui.is_pressed(UiNavAction::cancel) || ptr.right_pressed)
		{
			this->close_modes_drawer();
			return;
		}
		if (ui.is_pressed(UiNavAction::up) || ui.is_pressed(UiNavAction::left) ||
			ui.is_pressed(UiNavAction::tab_prev) || ptr.wheel_delta > 0.001f)
		{
			this->modes_focus_ = (this->modes_focus_ + modes_item_count - 1) % modes_item_count;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			this->announce_modes_focus();
			return;
		}
		if (ui.is_pressed(UiNavAction::down) || ui.is_pressed(UiNavAction::right) ||
			ui.is_pressed(UiNavAction::tab_next) || ptr.wheel_delta < -0.001f)
		{
			this->modes_focus_ = (this->modes_focus_ + 1) % modes_item_count;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			this->announce_modes_focus();
			return;
		}
		if (ui.is_pressed(UiNavAction::confirm))
		{
			this->activate_modes_item(this->modes_focus_);
			return;
		}
		if (!tap_released)
		{
			return;
		}
		if (contains(offset_rect_y(modes_close_btn, ctrl_eh), ptr.pos) ||
			!contains(offset_rect_y(modes_panel_rect, ctrl_eh), ptr.pos))
		{
			this->close_modes_drawer();
			return;
		}
		for (std::size_t i = 0; i < 7; ++i)
		{
			if (contains(offset_rect_y(modes_row_rect(i), ctrl_eh), ptr.pos))
			{
				this->modes_focus_ = i;
				this->activate_modes_item(i);
				return;
			}
		}
		return;
	}

	// Fast-Travel Map Overlay input.
	if (this->map_open_)
	{
		const std::size_t club_count = this->session_->pack.clubs.size();
		const std::size_t pages = this->total_map_pages();
		if (this->map_page_ >= pages)
		{
			this->map_page_ = pages - 1;
		}
		const std::size_t start = this->map_page_ * map_clubs_per_page;
		const std::size_t vis_clubs =
			(club_count > start) ? std::min(map_clubs_per_page, club_count - start) : 0;
		const std::size_t total_nodes = 1 + vis_clubs;
		if (this->map_focus_ >= total_nodes)
		{
			this->map_focus_ = 0;
		}

		if (ui.is_pressed(UiNavAction::cancel) || ptr.right_pressed)
		{
			this->close_fast_travel_map();
			return;
		}
		if (ui.is_pressed(UiNavAction::up))
		{
			this->map_focus_ = (this->map_focus_ + total_nodes - 1) % total_nodes;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			this->announce_map_focus();
			return;
		}
		if (ui.is_pressed(UiNavAction::down))
		{
			this->map_focus_ = (this->map_focus_ + 1) % total_nodes;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			this->announce_map_focus();
			return;
		}
		if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::tab_prev))
		{
			this->change_map_page(-1);
			return;
		}
		if (ui.is_pressed(UiNavAction::right) || ui.is_pressed(UiNavAction::tab_next))
		{
			this->change_map_page(1);
			return;
		}
		if (pages > 1 && std::abs(ptr.wheel_delta) > 0.001f)
		{
			this->change_map_page(ptr.wheel_delta > 0.0f ? -1 : 1);
			return;
		}
		if (ui.is_pressed(UiNavAction::confirm))
		{
			if (this->map_focus_ == 0)
			{
				this->warp_to_hub();
			}
			else
			{
				this->warp_to_club(start + (this->map_focus_ - 1));
			}
			return;
		}
		if (ui.is_pressed(UiNavAction::back))
		{
			this->open_club_hall_list();
			return;
		}
		if (!tap_released)
		{
			return;
		}
		if (contains(offset_rect_y(map_close_btn, eh), ptr.pos) ||
			!contains(expand_rect_h(map_panel_rect, eh), ptr.pos))
		{
			this->close_fast_travel_map();
			return;
		}
		if (contains(offset_rect_y(map_list_btn, eh), ptr.pos))
		{
			this->open_club_hall_list();
			return;
		}
		if (contains(map_hub_rect, ptr.pos))
		{
			this->warp_to_hub();
			return;
		}
		if (pages > 1)
		{
			if (contains(offset_rect_y(map_page_prev_btn, eh), ptr.pos))
			{
				this->change_map_page(-1);
				return;
			}
			if (contains(offset_rect_y(map_page_next_btn, eh), ptr.pos))
			{
				this->change_map_page(1);
				return;
			}
		}
		for (std::size_t slot = 0; slot < vis_clubs; ++slot)
		{
			if (contains(map_club_node_rect(slot), ptr.pos))
			{
				this->warp_to_club(start + slot);
				return;
			}
		}
		return;
	}

	// Unified keyboard / gamepad cancel.
	if (ui.is_pressed(UiNavAction::cancel))
	{
		this->handle_cancel();
		return;
	}
	if (ptr.right_pressed)
	{
		if (this->master_league_open_)
		{
			this->close_master_league_panel();
			return;
		}
		if (this->dialogue_visitor_index_.has_value())
		{
			this->close_visitor_dialogue();
			return;
		}
		if (this->prop_inspection_.has_value())
		{
			this->close_prop_inspection();
			return;
		}
		if (this->dialogue_npc_index_.has_value())
		{
			this->close_dialogue();
			return;
		}
		if (!this->path_.empty() || this->pending_talk_npc_index_.has_value() ||
			this->pending_visitor_index_.has_value() || this->pending_station_kind_.has_value() ||
			this->pending_prop_pos_.has_value())
		{
			this->path_.clear();
			this->pending_talk_npc_index_.reset();
			this->pending_visitor_index_.reset();
			this->pending_station_kind_.reset();
			this->pending_prop_pos_.reset();
			this->session_->audio.play_sfx(SfxId::ui_back, 0.6f);
			return;
		}
	}

	if (this->is_beat_overlay_open())
	{
		const world::BeatSheetDef* beat =
			world::find_beat_sheet(this->session_->pack.beat_sheets, this->active_beat_id_);
		if (beat == nullptr || this->beat_step_index_ >= beat->steps.size())
		{
			this->active_beat_id_.clear();
			this->beat_showing_response_ = false;
			return;
		}
		const world::BeatStepDef& step = beat->steps[this->beat_step_index_];
		const bool has_choices = !this->beat_showing_response_ && !step.choices.empty();
		const std::size_t choice_count =
			has_choices ? std::min<std::size_t>(step.choices.size(), 2u) : 0u;
		if (ui.is_pressed(UiNavAction::cancel))
		{
			this->skip_active_beat();
			return;
		}
		if (has_choices && choice_count > 1 &&
			(ui.is_pressed(UiNavAction::up) || ui.is_pressed(UiNavAction::down) ||
			 ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right)))
		{
			this->beat_choice_focus_ = (this->beat_choice_focus_ + 1) % choice_count;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			return;
		}
		if (ui.is_pressed(UiNavAction::confirm))
		{
			if (has_choices)
			{
				this->select_beat_choice(std::min(this->beat_choice_focus_, choice_count - 1));
			}
			else
			{
				this->advance_or_close_beat();
			}
			return;
		}
		if (!tap_released)
		{
			return;
		}
		if (contains(offset_rect_y(beat_skip_btn, ctrl_eh), ptr.pos))
		{
			this->skip_active_beat();
			return;
		}
		if (has_choices)
		{
			if (choice_count >= 1 && contains(offset_rect_y(beat_choice_0_btn, ctrl_eh), ptr.pos))
			{
				this->select_beat_choice(0);
				return;
			}
			if (choice_count >= 2 && contains(offset_rect_y(beat_choice_1_btn, ctrl_eh), ptr.pos))
			{
				this->select_beat_choice(1);
				return;
			}
		}
		else if (contains(offset_rect_y(beat_next_btn, ctrl_eh), ptr.pos) ||
				 contains(offset_rect_y(dlg_panel_rect, ctrl_eh), ptr.pos))
		{
			this->advance_or_close_beat();
			return;
		}
		return;
	}

	if (this->master_league_open_)
	{
		const bool in_master = (this->session_->save.master_league_tier > 0);
		const bool can_advance = in_master && world::can_advance_master_league(
												  this->session_->save, this->session_->pack);
		if (!can_advance)
		{
			if (this->master_focus_ == 2)
			{
				this->master_focus_ = 0;
			}
			this->master_confirm_next_tier_ = false;
		}
		if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right))
		{
			this->master_focus_ = (this->master_focus_ == 0) ? 1 : 0;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			this->announce_master_focus();
			return;
		}
		if (can_advance && (ui.is_pressed(UiNavAction::up) || ui.is_pressed(UiNavAction::down)))
		{
			this->master_focus_ = (this->master_focus_ == 2) ? 0 : 2;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			this->announce_master_focus();
			return;
		}
		if (ui.is_pressed(UiNavAction::confirm))
		{
			this->handle_interact();
			return;
		}
		if (tap_released)
		{
			if (in_master && contains(offset_rect_y(dlg_rematch_btn, eh), ptr.pos))
			{
				this->enter_or_advance_master_league();
				return;
			}
			if (contains(offset_rect_y(dlg_duel_btn, eh), ptr.pos))
			{
				if (!in_master)
				{
					this->enter_or_advance_master_league();
				}
				else
				{
					this->launch_title_defense_duel();
				}
				return;
			}
			if (contains(offset_rect_y(dlg_close_btn, eh), ptr.pos) ||
				(ptr.pos.y >= 32.0f && ptr.pos.y < room_height_px))
			{
				this->close_master_league_panel();
			}
		}
		return;
	}

	if (this->dialogue_visitor_index_.has_value())
	{
		const std::size_t vi = *this->dialogue_visitor_index_;
		const bool is_trader =
			(vi < this->room_.visitors.size()) &&
			(this->room_.visitors[vi].kind == world::HubVisitorKind::card_trader);
		const bool can_trade = is_trader && this->room_.visitors[vi].trader_offer.has_value() &&
							   this->room_.visitors[vi].trader_offer->available;
		if (!can_trade)
		{
			this->visitor_focus_ = 1;
		}
		if (can_trade && (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right)))
		{
			this->visitor_focus_ = (this->visitor_focus_ == 0) ? 1 : 0;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			this->announce_visitor_focus();
			return;
		}
		if (ui.is_pressed(UiNavAction::confirm))
		{
			this->handle_interact();
			return;
		}
		if (tap_released)
		{
			if (is_trader)
			{
				if (contains(offset_rect_y(dlg_duel_btn, eh), ptr.pos))
				{
					this->execute_visitor_trade();
					return;
				}
				if (contains(offset_rect_y(dlg_close_btn, eh), ptr.pos) ||
					(ptr.pos.y >= 32.0f && ptr.pos.y < room_height_px))
				{
					this->close_visitor_dialogue();
				}
			}
			else
			{
				if (contains(offset_rect_y(prop_close_btn, eh), ptr.pos) ||
					(ptr.pos.y >= 32.0f && ptr.pos.y < room_height_px))
				{
					this->close_visitor_dialogue();
				}
			}
		}
		return;
	}

	if (this->prop_inspection_.has_value())
	{
		if (ui.is_pressed(UiNavAction::confirm))
		{
			this->close_prop_inspection();
			return;
		}
		if (tap_released)
		{
			if (contains(offset_rect_y(prop_close_btn, eh), ptr.pos) ||
				(ptr.pos.y >= 32.0f && ptr.pos.y < room_height_px))
			{
				this->close_prop_inspection();
			}
		}
		return;
	}

	if (this->dialogue_npc_index_.has_value())
	{
		const bool can_rematch =
			!this->hub_mode_ && this->club_index_ < this->session_->pack.clubs.size() &&
			this->dialogue_npc_unlocked_ &&
			*this->dialogue_npc_index_ <
				this->session_->pack.clubs[this->club_index_].npcs.size() &&
			can_npc_rematch(
				this->session_->save,
				this->session_->pack.clubs[this->club_index_].npcs[*this->dialogue_npc_index_]);

		auto toggle_rematch = [&]()
		{
			const auto& club = this->session_->pack.clubs[this->club_index_];
			const auto& npc = club.npcs[*this->dialogue_npc_index_];
			this->dialogue_rematch_mode_ = !this->dialogue_rematch_mode_;
			const bool lost_last = (this->session_->get_last_lost_npc_id() == npc.id);
			const world::DialogueContext ctx =
				world::build_dialogue_context(this->session_->save, this->session_->pack, club.id,
											  npc.id, this->dialogue_rematch_mode_, lost_last);
			const std::string_view line = world::resolve_npc_greeting(npc, ctx);
			this->dialogue_wrapped_text_ =
				wrap_utf8_text(*this->session_->app->render_resources(),
							   route_accessible_font(this->session_->mono_font), line, 238.0f,
							   this->camera_.scale);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->session_->announce_accessibility(
				this->dialogue_rematch_mode_ ? "Rematch mode enabled" : "Rematch mode disabled",
				false);
		};

		if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right))
		{
			if (this->dialogue_npc_unlocked_)
			{
				this->dialogue_focus_ = (this->dialogue_focus_ == 0) ? 1 : 0;
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				this->announce_dialogue_focus();
			}
			return;
		}
		if (ui.is_pressed(UiNavAction::up) || ui.is_pressed(UiNavAction::down))
		{
			if (can_rematch)
			{
				this->dialogue_focus_ = (this->dialogue_focus_ == 2) ? 0 : 2;
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				this->announce_dialogue_focus();
			}
			return;
		}
		if (ui.is_pressed(UiNavAction::alt_x) && can_rematch)
		{
			toggle_rematch();
			return;
		}
		if (ui.is_pressed(UiNavAction::confirm))
		{
			if (this->dialogue_focus_ == 2 && can_rematch)
			{
				toggle_rematch();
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

		if (tap_released)
		{
			if (can_rematch && contains(offset_rect_y(dlg_rematch_btn, eh), ptr.pos))
			{
				toggle_rematch();
				return;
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
				this->close_dialogue();
			}
		}
		return;
	}

	// Normal room keyboard / gamepad navigation.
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
	if (ui.is_pressed(UiNavAction::tab_next))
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
		this->open_fast_travel_map();
		return;
	}
	if (ui.is_pressed(UiNavAction::start))
	{
		if (!this->session_->save.pending_bonus_boosters.empty())
		{
			this->open_bonus_booster();
		}
		else
		{
			this->open_club_hall_list();
		}
		return;
	}

	// Track held D-pad / WASD / Arrow movement.
	this->active_dpad_dir_.reset();
	const std::optional<FacingDir> held_dir =
		this->read_held_direction(ptr, ptr.held || ptr.pressed);
	if (held_dir.has_value())
	{
		this->active_dpad_dir_ = held_dir;
		this->path_.clear();
		this->pending_talk_npc_index_.reset();
		this->pending_visitor_index_.reset();
		this->pending_station_kind_.reset();
		this->pending_prop_pos_.reset();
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
			this->pending_visitor_index_.reset();
			this->pending_station_kind_.reset();
			this->pending_prop_pos_.reset();
		}
	}

	if (!tap_released)
	{
		return;
	}

	// Top HUD bar controls.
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
	if (contains(hud_title_btn, ptr.pos))
	{
		this->open_fast_travel_map();
		return;
	}

	// Room tap-to-walk / tap-NPC / tap-station / tap-prop.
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

	// Hub quick-access MODES button.
	if (this->hub_mode_ && contains(offset_rect_y(hub_modes_btn, ctrl_eh), ptr.pos))
	{
		this->open_modes_drawer();
		return;
	}

	// A / B handheld buttons.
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
			this->session_, true, [this]() { this->pending_return_to_title_ = true; }));
		return;
	}
}

void ClubOverworldState::on_window_size_changed(int, int)
{
	this->refresh_view();
	this->session_->sync_post_fx();
}

void ClubOverworldState::draw_room(labrador::DrawList& list,
								   const labrador::RenderResources& resources) const
{
	const PaletteColours palette = this->session_->effective_palette();
	const world::PackData& pack = this->session_->pack;
	const world::CampaignSave& save = this->session_->save;
	const labrador::FontHandle small_font = this->session_->small_font;
	const PackAssets& assets = this->session_->assets;
	const bool has_multiple_clubs = !pack.clubs.empty();
	const std::string_view badge_key =
		(!this->hub_mode_ && this->club_index_ < pack.clubs.size())
			? std::string_view(pack.clubs[this->club_index_].badge_art)
			: std::string_view{};

	const int claimable_bounties = count_claimable_bounties(save);
	const int unsolved_puzzles = count_unsolved_puzzles(save, pack);
	const int regular_total = count_regular_clubs(pack);
	const int regular_earned = world::earned_regular_badge_count(save, pack);
	const bool master_alert = !this->hub_mode_ && this->room_.is_champion &&
							  save.champion_defeated && save.master_league_tier == 0;
	const bool has_ng_plus = !this->hub_mode_ && this->club_index_ < pack.clubs.size() &&
							 world::has_ng_plus_badge(save, pack.clubs[this->club_index_].id);

	const bool has_floor_sprite = !this->room_.floor_tile_key.empty() &&
								  assets.has_overworld_sprite(this->room_.floor_tile_key);
	const bool has_table_sprite = !this->room_.table_tile_key.empty() &&
								  assets.has_overworld_sprite(this->room_.table_tile_key);

	std::vector<DeferredUiText> deferred_text;
	deferred_text.reserve(32);

	// Pass 1a: Floor base sprites (overworld sprite sheet texture).
	if (has_floor_sprite)
	{
		for (int ty = 0; ty < overworld_room_height; ++ty)
		{
			for (int tx = 0; tx < overworld_room_width; ++tx)
			{
				const RoomTile t = tile_at(this->room_, GridPos{tx, ty});
				if (t == RoomTile::floor || t == RoomTile::table || t == RoomTile::plinth ||
					t == RoomTile::station)
				{
					(void)assets.draw_overworld_sprite(list, resources, this->room_.floor_tile_key,
													   tile_rect(tx, ty));
				}
			}
		}
	}

	// Pass 1b: Base tile quads (white_texture).
	for (int ty = 0; ty < overworld_room_height; ++ty)
	{
		for (int tx = 0; tx < overworld_room_width; ++tx)
		{
			const GridPos pos{tx, ty};
			const labrador::RectangleF r = tile_rect(tx, ty);
			switch (tile_at(this->room_, pos))
			{
			case RoomTile::wall:
				draw_wall_tile(list, r, tx, ty, this->room_theme_, this->room_);
				break;
			case RoomTile::floor:
				if (!has_floor_sprite)
				{
					draw_floor_tile(list, r, tx, ty, this->room_theme_);
				}
				break;
			case RoomTile::carpet:
				draw_carpet_tile_base(list, r, tx, ty, this->room_, this->room_theme_);
				break;
			case RoomTile::table:
				if (!has_floor_sprite)
				{
					draw_floor_tile(list, r, tx, ty, this->room_theme_);
				}
				if (!has_table_sprite)
				{
					draw_table_tile_fallback(list, r, this->room_theme_);
				}
				break;
			case RoomTile::plinth:
				if (!has_floor_sprite)
				{
					draw_floor_tile(list, r, tx, ty, this->room_theme_);
				}
				draw_plinth_base_quads(list, r, this->room_, palette, this->anim_time_,
									   master_alert, has_ng_plus, save.reduce_motion);
				break;
			case RoomTile::door:
				draw_door_base_quads(list, r, pos, this->room_, this->room_theme_);
				break;
			case RoomTile::station:
				if (!has_floor_sprite)
				{
					draw_floor_tile(list, r, tx, ty, this->room_theme_);
				}
				break;
			}
		}
	}

	// Pass 1c: Carpet diamond polygons (grouped polygon topology).
	for (int ty = 0; ty < overworld_room_height; ++ty)
	{
		for (int tx = 0; tx < overworld_room_width; ++tx)
		{
			if (tile_at(this->room_, GridPos{tx, ty}) == RoomTile::carpet)
			{
				draw_carpet_diamond_polygon(list, tile_rect(tx, ty), this->room_theme_);
			}
		}
	}

	// Pass 1d: Table, station, and prop sprites (overworld sprite sheet texture).
	if (has_table_sprite)
	{
		for (int ty = 0; ty < overworld_room_height; ++ty)
		{
			for (int tx = 0; tx < overworld_room_width; ++tx)
			{
				if (tile_at(this->room_, GridPos{tx, ty}) == RoomTile::table)
				{
					(void)assets.draw_overworld_sprite(list, resources, this->room_.table_tile_key,
													   tile_rect(tx, ty));
				}
			}
		}
	}
	for (const RoomStation& st : this->room_.stations)
	{
		if (tile_at(this->room_, st.pos) != RoomTile::station)
		{
			continue;
		}
		const labrador::RectangleF r = tile_rect(st.pos.x, st.pos.y);
		(void)assets.draw_overworld_sprite(
			list, resources, station_sprite_key(st.kind),
			labrador::RectangleF(r.x + 2.0f, r.y + 2.0f, 28.0f, 28.0f));
	}
	for (const RoomProp& prop : this->room_.props)
	{
		if (prop.kind == RoomPropKind::duel_table && !prop.club_prop_kind.has_value())
		{
			continue;
		}
		if (!prop.sprite_key.empty())
		{
			(void)assets.draw_overworld_sprite(list, resources, prop.sprite_key,
											   tile_rect(prop.pos.x, prop.pos.y));
		}
	}

	// Pass 1e: Badge box on plinth tiles (at most one per room).
	for (int ty = 0; ty < overworld_room_height; ++ty)
	{
		for (int tx = 0; tx < overworld_room_width; ++tx)
		{
			if (tile_at(this->room_, GridPos{tx, ty}) == RoomTile::plinth)
			{
				const labrador::RectangleF r = tile_rect(tx, ty);
				draw_badge_box(list, resources, small_font, &assets, badge_key,
							   labrador::RectangleF(r.x + 7.0f, r.y - 1.0f, 18.0f, 18.0f), palette,
							   this->room_.badge_earned || has_ng_plus, !this->room_.club_unlocked);
			}
		}
	}

	// Pass 1f: Overlay quads (carpet centers, station fallbacks/pips/labels, plinth pips, props).
	for (int ty = 0; ty < overworld_room_height; ++ty)
	{
		for (int tx = 0; tx < overworld_room_width; ++tx)
		{
			const GridPos pos{tx, ty};
			const labrador::RectangleF r = tile_rect(tx, ty);
			const RoomTile tile = tile_at(this->room_, pos);
			if (tile == RoomTile::carpet)
			{
				list.draw_rect(labrador::RectangleF(r.x + 14.0f, r.y + 14.0f, 4.0f, 4.0f),
							   this->room_theme_.carpet_main);
			}
			else if (tile == RoomTile::plinth)
			{
				emit_plinth_pip(list, resources, small_font, r, this->room_, palette,
								this->anim_time_, master_alert, save.master_league_tier,
								has_ng_plus, save.reduce_motion, deferred_text);
			}
			else if (tile == RoomTile::door)
			{
				push_door_label_text(small_font, r, pos, this->room_, palette, has_multiple_clubs,
									 this->anim_time_, save.reduce_motion, deferred_text);
			}
			else if (tile == RoomTile::station)
			{
				if (const RoomStation* st = station_at(this->room_, pos); st != nullptr)
				{
					if (!assets.has_overworld_sprite(station_sprite_key(st->kind)))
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
						case RoomStationKind::spire:
							fill = mix_colour(palette.mana_colors[2], palette.panel, 0.35f);
							glyph = "^";
							break;
						default:
							break;
						}
						const labrador::RectangleF box(r.x + 4.0f, r.y + 6.0f, 24.0f, 22.0f);
						draw_panel(list, box, palette.accent, fill, 1.5f);
						deferred_text.push_back(DeferredUiText{small_font, glyph,
															   labrador::Vector2F::zero, box,
															   palette.accent, true});
					}

					bool has_top_pip = false;
					if (this->hub_mode_)
					{
						if (st->kind == RoomStationKind::bounties)
						{
							if (claimable_bounties > 0)
							{
								has_top_pip = true;
								const float pulse =
									save.reduce_motion
										? 1.0f
										: (0.5f + 0.5f * std::sin(this->anim_time_ * 5.0f));
								const labrador::Colour pip_fill =
									(save.reduce_motion || pulse > 0.5f) ? palette.accent
																		 : palette.success;
								const labrador::RectangleF pip(r.x + 15.0f, r.y - 3.0f, 18.0f,
															   12.0f);
								draw_panel(list, pip, labrador::Colour(14, 18, 26), pip_fill, 1.0f);
								deferred_text.push_back(DeferredUiText{
									small_font, std::to_string(claimable_bounties) + "!",
									labrador::Vector2F::zero, pip, contrasting_ink(pip_fill),
									true});
							}
							else if (!save.active_bounties.empty())
							{
								has_top_pip = true;
								const labrador::RectangleF pip(r.x + 20.0f, r.y - 2.0f, 12.0f,
															   11.0f);
								draw_panel(list, pip, palette.border, palette.panel, 1.0f);
								deferred_text.push_back(DeferredUiText{
									small_font, std::to_string(save.active_bounties.size()),
									labrador::Vector2F::zero, pip, palette.text_muted, true});
							}
						}
						else if (st->kind == RoomStationKind::puzzles && !pack.puzzles.empty())
						{
							has_top_pip = true;
							const labrador::RectangleF pip(r.x + 16.0f, r.y - 2.0f, 16.0f, 11.0f);
							if (unsolved_puzzles > 0)
							{
								draw_panel(list, pip, labrador::Colour(14, 18, 26), palette.accent,
										   1.0f);
								deferred_text.push_back(
									DeferredUiText{small_font, std::to_string(unsolved_puzzles),
												   labrador::Vector2F::zero, pip,
												   contrasting_ink(palette.accent), true});
							}
							else
							{
								draw_panel(list, pip, labrador::Colour(14, 18, 26), palette.success,
										   1.0f);
								deferred_text.push_back(
									DeferredUiText{small_font, "OK", labrador::Vector2F::zero, pip,
												   contrasting_ink(palette.success), true});
							}
						}
						else if (st->kind == RoomStationKind::trophy_plinth && regular_total > 0)
						{
							const labrador::RectangleF pip(r.x + 6.0f, r.y + 1.0f, 22.0f, 11.0f);
							const labrador::Colour fill =
								save.champion_defeated
									? palette.accent
									: (regular_earned > 0 ? palette.success : palette.panel);
							draw_panel(list, pip, labrador::Colour(14, 18, 26), fill, 1.0f);
							const std::string tag = save.champion_defeated
														? "WIN"
														: (std::to_string(regular_earned) + "/" +
														   std::to_string(regular_total));
							deferred_text.push_back(
								DeferredUiText{small_font, tag, labrador::Vector2F::zero, pip,
											   (save.champion_defeated || regular_earned > 0)
												   ? contrasting_ink(fill)
												   : palette.text_muted,
											   true});
						}
					}

					// Offset label clear of top status pips (bounties/puzzles) and row-0 HUD bar.
					const float lbl_y = (r.y < 42.0f || has_top_pip) ? (r.y + 22.0f) : (r.y - 8.0f);
					const labrador::RectangleF lbl_rect(r.x - 6.0f, lbl_y, 44.0f, 11.0f);
					list.draw_rect(lbl_rect, palette.bg.premultiplied(0.88f));
					deferred_text.push_back(DeferredUiText{
						small_font, truncate_text(resources, small_font, st->label, 42.0f),
						labrador::Vector2F::zero, lbl_rect, palette.accent, true});
				}
			}
		}
	}

	// Procedural room props fallback (rule_board, signpost, bookshelf, banner, ClubProps).
	for (const RoomProp& prop : this->room_.props)
	{
		if (!prop.sprite_key.empty() && assets.has_overworld_sprite(prop.sprite_key))
		{
			continue;
		}
		draw_prop_fallback_quads(list, small_font, prop, this->room_theme_, palette,
								 this->anim_time_, save.reduce_motion, deferred_text);
	}

	// 2. Subtle locked room vignette overlay if club is not yet unlocked.
	if (!this->room_.club_unlocked)
	{
		list.draw_rect(labrador::RectangleF(0.0f, 32.0f, logical_width, room_height_px - 32.0f),
					   labrador::Colour::black.premultiplied(0.26f));
	}

	// 3. Path destination highlight cursor (gated on reduce_motion).
	if (!this->path_.empty())
	{
		const GridPos dest = this->path_.back();
		const float pulse =
			save.reduce_motion ? 1.0f : (0.5f + 0.5f * std::sin(this->anim_time_ * 7.0f));
		draw_corner_brackets(
			list,
			labrador::RectangleF(static_cast<float>(dest.x) * overworld_tile_px + 2.0f,
								 static_cast<float>(dest.y) * overworld_tile_px + 2.0f,
								 overworld_tile_px - 4.0f, overworld_tile_px - 4.0f),
			palette.accent.premultiplied(0.55f + 0.45f * pulse), 7.0f, 2.0f);
	}

	// Pass 1g: Flush all grouped tile/station/door/plinth/prop small_font text in one batch.
	flush_deferred_ui_text(list, resources, deferred_text);

	// 4. Interpolated player screen position.
	float px = static_cast<float>(this->player_pos_.x) * overworld_tile_px;
	float py = static_cast<float>(this->player_pos_.y) * overworld_tile_px;
	if (this->moving_)
	{
		const float t = std::clamp(this->move_progress_, 0.0f, 1.0f);
		px = (static_cast<float>(this->move_from_.x) +
			  static_cast<float>(this->move_to_.x - this->move_from_.x) * t) *
			 overworld_tile_px;
		py = (static_cast<float>(this->move_from_.y) +
			  static_cast<float>(this->move_to_.y - this->move_from_.y) * t) *
			 overworld_tile_px;
	}

	// 5. Depth-sorted characters (NPCs + Rivals + Hub visitors + player).
	struct DrawActor
	{
		float sort_y = 0.0f;
		bool is_player = false;
		const RoomNpcPlacement* npc = nullptr;
		const RoomVisitorPlacement* visitor = nullptr;
		std::size_t visitor_index = 0;
	};
	std::vector<DrawActor> actors;
	actors.reserve(this->room_.npcs.size() + this->room_.visitors.size() + 1);
	actors.push_back(DrawActor{py, true, nullptr, nullptr, 0});
	for (const RoomNpcPlacement& npc : this->room_.npcs)
	{
		actors.push_back(
			DrawActor{static_cast<float>(npc.pos.y) * overworld_tile_px, false, &npc, nullptr, 0});
	}
	for (std::size_t vi = 0; vi < this->room_.visitors.size(); ++vi)
	{
		actors.push_back(
			DrawActor{static_cast<float>(this->room_.visitors[vi].pos.y) * overworld_tile_px, false,
					  nullptr, &this->room_.visitors[vi], vi});
	}
	rules::compact_sort(actors.begin(), actors.end(),
						[](const DrawActor& a, const DrawActor& b) { return a.sort_y < b.sort_y; });

	const std::optional<std::size_t> highlight_npc =
		this->dialogue_npc_index_.has_value()
			? this->dialogue_npc_index_
			: (this->pending_talk_npc_index_.has_value() ? this->pending_talk_npc_index_
														 : this->faced_npc_index());
	const std::optional<std::size_t> highlight_visitor =
		this->dialogue_visitor_index_.has_value()
			? this->dialogue_visitor_index_
			: (this->pending_visitor_index_.has_value() ? this->pending_visitor_index_
														: this->faced_visitor_index());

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
			const int step_frame =
				this->moving_ ? (static_cast<int>(this->anim_time_ * 10.0f) & 1) : 0;
			const std::string pkey = std::string("player_") +
									 facing_key_name(this->player_facing_) + "_" +
									 std::to_string(step_frame);
			if (!this->session_->assets.draw_overworld_sprite(
					list, resources, pkey,
					labrador::RectangleF(px + 1.0f, py - 1.0f, 30.0f, 30.0f)))
			{
				draw_character_sprite(list, px, py, this->player_facing_,
									  labrador::Colour(62, 46, 38), labrador::Colour(238, 198, 162),
									  palette.mana_colors[1], palette.accent, false, false, false,
									  this->moving_, save.reduce_motion ? 0.0f : this->anim_time_);
			}
			continue;
		}

		if (actor.visitor != nullptr)
		{
			const RoomVisitorPlacement& visitor = *actor.visitor;
			const float vx = static_cast<float>(visitor.pos.x) * overworld_tile_px;
			const float vy = static_cast<float>(visitor.pos.y) * overworld_tile_px;

			if (highlight_visitor.has_value() && *highlight_visitor == actor.visitor_index)
			{
				const float pulse =
					save.reduce_motion ? 1.0f : (0.5f + 0.5f * std::sin(this->anim_time_ * 6.0f));
				draw_corner_brackets(list, labrador::RectangleF(vx + 1.0f, vy + 1.0f, 30.0f, 30.0f),
									 palette.accent.premultiplied(0.65f + 0.35f * pulse), 6.0f,
									 2.0f);
			}

			const FacingDir v_facing =
				(highlight_visitor.has_value() && *highlight_visitor == actor.visitor_index &&
				 this->dialogue_visitor_index_.has_value())
					? direction_between(visitor.pos, this->player_pos_, visitor.facing)
					: visitor.facing;
			if (!this->session_->assets.draw_overworld_sprite(
					list, resources, visitor_sprite_key(visitor.kind),
					labrador::RectangleF(vx + 1.0f, vy - 1.0f, 30.0f, 30.0f)))
			{
				const bool is_trader = (visitor.kind == world::HubVisitorKind::card_trader);
				draw_character_sprite(
					list, vx, vy, v_facing,
					is_trader ? labrador::Colour(68, 42, 34) : labrador::Colour(104, 62, 42),
					labrador::Colour(236, 198, 162),
					is_trader ? mix_colour(palette.accent, palette.danger, 0.45f)
							  : mix_colour(palette.success, palette.mana_colors[1], 0.35f),
					is_trader ? palette.accent : labrador::Colour(236, 224, 188), is_trader, false,
					false, false,
					save.reduce_motion
						? 0.0f
						: (this->anim_time_ + static_cast<float>(actor.visitor_index) * 1.1f));
			}

			draw_visitor_status_pip(list, resources, small_font, vx, vy, visitor, palette,
									this->anim_time_ +
										static_cast<float>(actor.visitor_index) * 0.6f,
									save.reduce_motion);
			continue;
		}

		const RoomNpcPlacement& npc = *actor.npc;
		const float nx = static_cast<float>(npc.pos.x) * overworld_tile_px;
		const float ny = static_cast<float>(npc.pos.y) * overworld_tile_px;

		if (highlight_npc.has_value() && *highlight_npc == npc.npc_index)
		{
			const float pulse =
				save.reduce_motion ? 1.0f : (0.5f + 0.5f * std::sin(this->anim_time_ * 6.0f));
			draw_corner_brackets(list, labrador::RectangleF(nx + 1.0f, ny + 1.0f, 30.0f, 30.0f),
								 npc.unlocked ? palette.accent.premultiplied(0.65f + 0.35f * pulse)
											  : palette.border.premultiplied(0.6f),
								 6.0f, 2.0f);
		}

		labrador::Colour coat = mix_colour(this->room_theme_.accent, palette.panel, 0.32f);
		labrador::Colour trim = palette.text;
		bool has_cape = false;
		bool has_crown = false;
		if (npc.is_secret && npc.unlocked && !npc.defeated)
		{
			coat = mix_colour(palette.danger, labrador::Colour(48, 22, 54), 0.45f);
			trim = palette.accent;
			has_cape = true;
		}
		else if (npc.role == world::NpcRole::champion)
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
		else if (npc.role == world::NpcRole::rival)
		{
			coat = mix_colour(palette.mana_colors[2], labrador::Colour(48, 24, 72), 0.30f);
			trim = palette.accent;
			has_cape = true;
		}
		else if (npc.defeated)
		{
			trim = palette.success;
		}

		const labrador::Colour hair = (npc.role == world::NpcRole::rival)
										  ? labrador::Colour(188, 68, 86)
										  : hair_swatches[npc.npc_index % hair_swatches.size()];
		const FacingDir npc_facing =
			(highlight_npc.has_value() && *highlight_npc == npc.npc_index &&
			 this->dialogue_npc_index_.has_value())
				? direction_between(npc.pos, this->player_pos_, npc.facing)
				: npc.facing;

		draw_character_sprite(list, nx, ny, npc_facing, hair, labrador::Colour(236, 194, 158), coat,
							  trim, has_cape, has_crown, !npc.unlocked, false,
							  save.reduce_motion
								  ? 0.0f
								  : (this->anim_time_ + static_cast<float>(npc.npc_index) * 0.9f));

		draw_npc_status_pip(list, resources, small_font, nx, ny, npc.unlocked, npc.defeated,
							npc.is_rival, npc.is_secret, npc.pulse_alert, palette,
							this->anim_time_ + static_cast<float>(npc.npc_index) * 0.7f,
							save.reduce_motion);
	}
}

void ClubOverworldState::draw_top_hud(labrador::DrawList& list,
									  const labrador::RenderResources& resources) const
{
	const PaletteColours palette = this->session_->effective_palette();
	const world::PackData& pack = this->session_->pack;
	const world::CampaignSave& save = this->session_->save;
	const labrador::FontHandle mono_font = this->session_->mono_font;
	const labrador::FontHandle small_font = this->session_->small_font;

	list.draw_rect(hud_bar_rect, palette.bg.premultiplied(0.92f));
	list.draw_rect(labrador::RectangleF(0.0f, 30.0f, logical_width, 2.0f),
				   this->room_.club_unlocked ? palette.border : palette.panel_alt);

	const bool has_multi = !pack.clubs.empty();
	draw_button(list, resources, mono_font, hud_prev_btn, "<", palette, has_multi);
	draw_button(list, resources, mono_font, hud_next_btn, ">", palette, has_multi);

	const labrador::RectangleF map_chip(216.0f, 3.0f, 36.0f, 13.0f);

	if (this->hub_mode_)
	{
		draw_badge_box(list, resources, small_font, &this->session_->assets, "", hud_badge_rect,
					   palette, save.champion_defeated, false);
		draw_ui_text(list, mono_font, "Central Hub", labrador::Vector2F(61.0f, 2.0f),
					 palette.accent);
		if (save.master_league_tier > 0)
		{
			const labrador::RectangleF mt_pill(160.0f, 3.0f, 52.0f, 13.0f);
			draw_panel(list, mt_pill, palette.accent, palette.accent, 1.0f);
			draw_centered_text(list, resources, small_font, mt_pill,
							   "MASTER " + std::to_string(save.master_league_tier),
							   contrasting_ink(palette.accent));
		}
		draw_panel(list, map_chip, palette.accent, palette.panel, 1.0f);
		draw_centered_text(list, resources, small_font, map_chip, "MAP", palette.accent);

		const std::string currency_str = std::to_string(save.currency) + " " + pack.currency_name;
		draw_ui_text(list, small_font, truncate_text(resources, small_font, currency_str, 118.0f),
					 labrador::Vector2F(61.0f, 17.0f), palette.success);
		const std::string cup_str = "CUPS:" + std::to_string(save.tournaments_won);
		const labrador::Vector2F cup_sz = resources.measure_text(small_font, cup_str);
		draw_ui_text(list, small_font, cup_str,
					 labrador::Vector2F(std::floor(250.0f - cup_sz.x), 17.0f), palette.accent);
		return;
	}
	if (this->club_index_ >= pack.clubs.size())
	{
		draw_centered_text(list, resources, mono_font,
						   labrador::RectangleF(36.0f, 0.0f, 216.0f, 30.0f), "No Clubs",
						   palette.text_muted);
		return;
	}

	const auto& club = pack.clubs[this->club_index_];
	draw_badge_box(list, resources, small_font, &this->session_->assets, club.badge_art,
				   hud_badge_rect, palette,
				   this->room_.badge_earned || world::has_ng_plus_badge(save, club.id),
				   !this->room_.club_unlocked);

	const labrador::Colour title_col =
		!this->room_.club_unlocked
			? palette.text_muted
			: (club.is_champion ? palette.accent
								: (this->room_.badge_earned ? palette.success : palette.text));
	const rules::ModifierFlags effective_mods =
		world::effective_club_modifiers(club, save.master_league_tier);
	const bool has_club_mod = !effective_mods.empty();
	const float club_name_max_w = has_club_mod ? 144.0f : 150.0f;
	draw_ui_text(list, mono_font, truncate_text(resources, mono_font, club.name, club_name_max_w),
				 labrador::Vector2F(61.0f, 2.0f), title_col);
	if (has_club_mod)
	{
		const std::string mod_short = world::format_modifiers_short(effective_mods);
		const labrador::RectangleF mod_pill(208.0f, 3.0f, 44.0f, 13.0f);
		draw_panel(list, mod_pill, this->room_.club_unlocked ? palette.accent : palette.border,
				   palette.bg, 1.0f);
		draw_centered_text(list, resources, small_font, mod_pill,
						   truncate_text(resources, small_font, mod_short, mod_pill.width - 4.0f),
						   this->room_.club_unlocked ? palette.accent : palette.text_muted);
	}
	else
	{
		draw_panel(list, map_chip, palette.border, palette.panel, 1.0f);
		draw_centered_text(list, resources, small_font, map_chip, "MAP", palette.accent);
	}

	const std::string currency_str = std::to_string(save.currency) + " " + pack.currency_name;
	draw_ui_text(list, small_font, truncate_text(resources, small_font, currency_str, 118.0f),
				 labrador::Vector2F(61.0f, 17.0f), palette.success);

	const int regular_total = count_regular_clubs(pack);
	const int regular_earned = world::earned_regular_badge_count(save, pack);
	const std::string badge_str =
		(save.master_league_tier > 0)
			? ("MASTER T" + std::to_string(save.master_league_tier))
			: (save.champion_defeated ? "CROWNED"
									  : (std::to_string(regular_earned) + "/" +
										 std::to_string(regular_total) + " BDG"));
	const labrador::Vector2F badge_sz = resources.measure_text(small_font, badge_str);
	draw_ui_text(list, small_font, badge_str,
				 labrador::Vector2F(std::floor(250.0f - badge_sz.x), 17.0f),
				 save.champion_defeated ? palette.accent : palette.text_muted);
}

void ClubOverworldState::draw_controls_panel(labrador::DrawList& list,
											 const labrador::RenderResources& resources) const
{
	const PaletteColours palette = this->session_->effective_palette();
	const world::CampaignSave& save = this->session_->save;
	const world::PackData& pack = this->session_->pack;
	const labrador::FontHandle mono_font = this->session_->mono_font;
	const labrador::FontHandle small_font = this->session_->small_font;

	const bool has_free_pack = !save.pending_bonus_boosters.empty();
	const labrador::RectangleF deck_rect =
		has_free_pack ? deck_strip_short_rect : deck_strip_full_rect;
	const ActiveDeckStatus& deck_status = this->cached_deck_status_;
	draw_panel(list, deck_rect, deck_status.valid ? palette.border : palette.danger, palette.panel,
			   1.5f);

	const labrador::RectangleF avatar_chip(deck_rect.x + 5.0f, deck_rect.y + 5.0f, 26.0f, 26.0f);
	draw_player_avatar_chip(list, resources, small_font, &this->session_->assets, pack, save,
							avatar_chip, palette);

	draw_ui_text(
		list, mono_font,
		truncate_text(resources, mono_font, "Deck: " + deck_status.name, deck_rect.width - 54.0f),
		labrador::Vector2F(deck_rect.x + 36.0f, deck_rect.y + 4.0f), palette.text);
	const labrador::Colour dot_col = deck_status.valid ? palette.success : palette.danger;
	list.draw_rect(labrador::RectangleF(deck_rect.x + 36.0f, deck_rect.y + 23.0f, 6.0f, 6.0f),
				   dot_col);
	const std::string status_line =
		deck_status.valid ? ("READY (" + std::to_string(deck_status.card_count) + " cards)")
						  : ("ILLEGAL (" + std::to_string(deck_status.card_count) + ") - FIX");
	draw_ui_text(list, small_font,
				 truncate_text(resources, small_font, status_line, deck_rect.width - 64.0f),
				 labrador::Vector2F(deck_rect.x + 46.0f, deck_rect.y + 20.0f), dot_col);
	draw_centered_text(list, resources, mono_font,
					   labrador::RectangleF(deck_rect.x + deck_rect.width - 16.0f, deck_rect.y,
											14.0f, deck_rect.height),
					   ">", deck_status.valid ? palette.text_muted : palette.danger);

	if (has_free_pack)
	{
		const float pulse =
			save.reduce_motion ? 0.5f : (0.5f + 0.5f * std::sin(this->anim_time_ * 5.0f));
		list.draw_rect(labrador::RectangleF(free_pack_btn.x - 2.0f, free_pack_btn.y - 2.0f,
											free_pack_btn.width + 4.0f,
											free_pack_btn.height + 4.0f),
					   palette.accent.premultiplied(0.28f + 0.44f * pulse));
		const std::string label =
			save.pending_bonus_boosters.size() > 1
				? ("FREE x" + std::to_string(save.pending_bonus_boosters.size()))
				: "FREE PACK!";
		draw_button(list, resources, small_font, free_pack_btn, label, palette, true, false, true);
	}

	const float eh = std::max(0.0f, this->view_height_ - logical_height);
	const float ctrl_eh = std::floor(eh * 0.5f);

	draw_panel(list, expand_rect_h(controls_panel_rect, eh), palette.border, palette.panel_alt,
			   1.5f);

	const bool up_active = this->active_dpad_dir_ == FacingDir::up;
	const bool down_active = this->active_dpad_dir_ == FacingDir::down;
	const bool left_active = this->active_dpad_dir_ == FacingDir::left;
	const bool right_active = this->active_dpad_dir_ == FacingDir::right;

	const labrador::RectangleF dpad_c = offset_rect_y(dpad_center_rect, ctrl_eh);
	draw_panel(list, dpad_c, palette.border, palette.panel, 2.0f);
	list.draw_rect(labrador::RectangleF(dpad_c.x + 12.0f, dpad_c.y + 12.0f, 16.0f, 16.0f),
				   palette.bg);
	draw_dpad_button(list, resources, mono_font, offset_rect_y(dpad_up_btn, ctrl_eh), "^",
					 up_active, palette);
	draw_dpad_button(list, resources, mono_font, offset_rect_y(dpad_down_btn, ctrl_eh), "v",
					 down_active, palette);
	draw_dpad_button(list, resources, mono_font, offset_rect_y(dpad_left_btn, ctrl_eh), "<",
					 left_active, palette);
	draw_dpad_button(list, resources, mono_font, offset_rect_y(dpad_right_btn, ctrl_eh), ">",
					 right_active, palette);

	const std::string prompt = this->interact_prompt_label();
	if (this->hub_mode_)
	{
		const int claimable = count_claimable_bounties(save);
		const int unsolved = count_unsolved_puzzles(save, pack);
		const bool has_alert = (claimable > 0 || unsolved > 0);
		const labrador::RectangleF modes_rect = offset_rect_y(hub_modes_btn, ctrl_eh);
		draw_button(list, resources, mono_font, modes_rect, "MODES", palette, true, has_alert,
					false);
		if (claimable > 0)
		{
			const bool flash = !save.reduce_motion && (std::sin(this->anim_time_ * 8.0f) > 0.0f);
			const labrador::Colour fill = flash ? palette.danger : palette.accent;
			const labrador::Colour border = flash ? palette.accent : palette.danger;
			const labrador::RectangleF pip(modes_rect.x + modes_rect.width - 15.0f,
										   modes_rect.y + 3.0f, 12.0f, 12.0f);
			draw_panel(list, pip, border, fill, 1.0f);
			draw_centered_text(list, resources, small_font, pip, "!", contrasting_ink(fill));
		}
		else if (unsolved > 0)
		{
			const labrador::RectangleF pip(modes_rect.x + modes_rect.width - 11.0f,
										   modes_rect.y + 5.0f, 6.0f, 6.0f);
			list.draw_rect(pip, palette.accent);
		}
		draw_centered_text(
			list, resources, small_font,
			labrador::RectangleF(140.0f, 344.0f + ctrl_eh, 68.0f, 28.0f),
			truncate_text(resources, small_font, prompt, 66.0f),
			(this->faced_npc_index().has_value() || this->faced_visitor_index().has_value())
				? palette.accent
				: palette.text_muted);
	}
	else
	{
		draw_centered_text(list, resources, small_font,
						   labrador::RectangleF(140.0f, 310.0f + ctrl_eh, 134.0f, 22.0f),
						   truncate_text(resources, small_font, prompt, 130.0f),
						   this->faced_npc_index().has_value() ? palette.accent
															   : palette.text_muted);
	}

	const labrador::RectangleF a_rect = offset_rect_y(btn_a_rect, ctrl_eh);
	draw_button(list, resources, mono_font, a_rect, "A", palette, true, false, true);
	draw_centered_text(
		list, resources, small_font,
		labrador::RectangleF(a_rect.x, a_rect.y + a_rect.height + 2.0f, a_rect.width, 14.0f),
		"TALK", palette.accent);

	const labrador::RectangleF b_rect = offset_rect_y(btn_b_rect, ctrl_eh);
	draw_button(list, resources, mono_font, b_rect, "B", palette, true, false, false);
	draw_centered_text(
		list, resources, small_font,
		labrador::RectangleF(b_rect.x, b_rect.y + b_rect.height + 2.0f, b_rect.width, 14.0f),
		"BACK", palette.text_muted);

	for (int i = 0; i < 4; ++i)
	{
		list.draw_rect(
			labrador::RectangleF(118.0f + static_cast<float>(i) * 7.0f, 439.0f + eh, 3.0f, 6.0f),
			palette.bg);
	}

	draw_button(list, resources, small_font, offset_rect_y(nav_list_btn, eh), "LIST", palette);
	draw_button(list, resources, small_font, offset_rect_y(nav_decks_btn, eh), "DECKS", palette);
	draw_button(list, resources, small_font, offset_rect_y(nav_shop_btn, eh), "SHOP", palette);
	draw_button(list, resources, small_font, offset_rect_y(nav_cards_btn, eh), "CARDS", palette);
	draw_button(list, resources, small_font, offset_rect_y(nav_menu_btn, eh), "MENU", palette);
}

void ClubOverworldState::draw_dialogue_panel(labrador::DrawList& list,
											 const labrador::RenderResources& resources) const
{
	if (!this->dialogue_npc_index_.has_value() || this->hub_mode_ ||
		this->club_index_ >= this->session_->pack.clubs.size())
	{
		return;
	}
	const ResolvedRoomActor actor = this->resolve_room_npc_by_index(*this->dialogue_npc_index_);
	if (!actor.valid)
	{
		return;
	}
	const PaletteColours palette = this->session_->effective_palette();
	const world::PackData& pack = this->session_->pack;
	const world::CampaignSave& save = this->session_->save;
	const labrador::FontHandle mono_font = this->session_->mono_font;
	const labrador::FontHandle small_font = this->session_->small_font;

	const auto& club = pack.clubs[this->club_index_];
	const bool beaten = actor.defeated;
	const bool unlocked = this->dialogue_npc_unlocked_;

	const float eh = std::max(0.0f, this->view_height_ - logical_height);
	const labrador::RectangleF panel_rect = expand_rect_h(dlg_panel_rect, eh);
	const labrador::RectangleF speech_rect = expand_rect_h(dlg_speech_rect, eh);

	draw_panel(list, panel_rect, unlocked ? palette.accent : palette.border, palette.panel, 2.5f);
	draw_corner_brackets(list, panel_rect, palette.text.premultiplied(0.35f), 8.0f, 2.0f);

	draw_portrait_box(list, resources, small_font, &this->session_->assets, actor.portrait,
					  actor.name, dlg_portrait_rect, palette,
					  unlocked ? (beaten ? palette.success : palette.accent) : palette.border);
	if (actor.pulse_alert)
	{
		draw_alert_badge_pip(
			list, resources, small_font, dlg_portrait_rect.x + dlg_portrait_rect.width - 28.0f,
			dlg_portrait_rect.y + 1.0f, palette, this->anim_time_, save.reduce_motion);
	}
	if (!unlocked)
	{
		list.draw_rect(labrador::RectangleF(dlg_portrait_rect.x + 2.0f, dlg_portrait_rect.y + 2.0f,
											dlg_portrait_rect.width - 4.0f,
											dlg_portrait_rect.height - 4.0f),
					   labrador::Colour::black.premultiplied(0.45f));
	}

	if (actor.is_secret)
	{
		const labrador::RectangleF secret_pill(88.0f, 272.0f, 64.0f, 16.0f);
		draw_panel(list, secret_pill, unlocked ? palette.danger : palette.border,
				   unlocked ? palette.accent : palette.panel_alt, 1.0f);
		draw_centered_text(list, resources, small_font, secret_pill, "SECRET",
						   unlocked ? contrasting_ink(palette.accent) : palette.text_muted);
	}
	else
	{
		draw_role_pill(list, resources, small_font,
					   labrador::RectangleF(88.0f, 272.0f, 64.0f, 16.0f), actor.role, palette,
					   !unlocked);
	}
	const rules::ModifierFlags effective_mods =
		world::effective_club_modifiers(club, save.master_league_tier);
	if (!effective_mods.empty())
	{
		const std::string mod_short = world::format_modifiers_short(effective_mods);
		const labrador::RectangleF mod_pill(156.0f, 272.0f, 52.0f, 16.0f);
		draw_panel(list, mod_pill, unlocked ? palette.accent : palette.border, palette.bg, 1.0f);
		draw_centered_text(list, resources, small_font, mod_pill,
						   truncate_text(resources, small_font, mod_short, mod_pill.width - 4.0f),
						   unlocked ? palette.accent : palette.text_muted);
	}

	const char* status_text = beaten ? "BEATEN" : (unlocked ? "READY" : "LOCKED");
	const labrador::Colour status_col =
		beaten ? palette.success : (unlocked ? palette.accent : palette.text_muted);
	const labrador::Vector2F status_sz = resources.measure_text(small_font, status_text);
	draw_ui_text(list, small_font, status_text,
				 labrador::Vector2F(std::floor(270.0f - status_sz.x), 273.0f), status_col);

	draw_ui_text(list, mono_font, truncate_text(resources, mono_font, actor.name, 182.0f),
				 labrador::Vector2F(88.0f, 291.0f),
				 unlocked ? (beaten ? palette.success : palette.accent) : palette.text_muted);
	draw_ui_text(list, small_font, truncate_text(resources, small_font, actor.title, 182.0f),
				 labrador::Vector2F(88.0f, 309.0f), palette.text_muted);

	const bool can_rematch = unlocked && !actor.is_rival &&
							 *this->dialogue_npc_index_ < club.npcs.size() &&
							 can_npc_rematch(save, club.npcs[*this->dialogue_npc_index_]);
	const bool preview_rematch = can_rematch && this->dialogue_rematch_mode_;
	const std::string display_deck_id =
		(!actor.is_rival && *this->dialogue_npc_index_ < club.npcs.size())
			? std::string(world::effective_npc_deck_id(club.npcs[*this->dialogue_npc_index_],
													   preview_rematch, save.master_league_tier))
			: actor.deck_id;
	const world::DeckDef* npc_deck = world::find_deck(pack, display_deck_id);
	draw_ui_text(list, small_font,
				 truncate_text(resources, small_font,
							   "Deck: " + (npc_deck != nullptr ? npc_deck->name : display_deck_id),
							   182.0f),
				 labrador::Vector2F(88.0f, 323.0f),
				 save.master_league_tier > 0 ? palette.accent : palette.text);

	draw_panel(list, speech_rect, palette.border, palette.panel_alt, 1.5f);
	draw_ui_text(list, route_accessible_font(mono_font), this->dialogue_wrapped_text_,
				 labrador::Vector2F(speech_rect.x + 8.0f, speech_rect.y + 7.0f),
				 unlocked ? palette.text : palette.text_muted);
	if (unlocked && beaten && !preview_rematch && !actor.ambient_line.empty())
	{
		draw_ui_text(
			list, small_font,
			truncate_text(resources, small_font, "\"" + actor.ambient_line + "\"",
						  speech_rect.width - 16.0f),
			labrador::Vector2F(speech_rect.x + 8.0f, speech_rect.y + speech_rect.height - 17.0f),
			palette.text_muted);
	}

	const ActiveDeckStatus& deck_status = this->cached_deck_status_;
	if (unlocked)
	{
		const int display_reward =
			(!actor.is_rival && *this->dialogue_npc_index_ < club.npcs.size())
				? world::effective_npc_reward(club.npcs[*this->dialogue_npc_index_].reward_currency,
											  preview_rematch, save.master_league_tier)
				: actor.reward_currency;
		std::string reward_line = "+" + std::to_string(display_reward) + " " + pack.currency_name;
		if (!actor.reward_booster_id.empty())
		{
			if (!beaten)
			{
				const world::BoosterDef* booster =
					world::find_booster(pack, actor.reward_booster_id);
				const std::string booster_name =
					booster != nullptr ? booster->name : actor.reward_booster_id;
				reward_line += " + " + booster_name;
			}
			else
			{
				reward_line += " (pack claimed)";
			}
		}
		const labrador::RectangleF reward_rect =
			can_rematch ? labrador::RectangleF(146.0f, 421.0f + eh, 126.0f, 15.0f)
						: labrador::RectangleF(16.0f, 422.0f + eh, 256.0f, 15.0f);
		draw_centered_text(
			list, resources, small_font, reward_rect,
			truncate_text(resources, small_font, reward_line, reward_rect.width - 4.0f),
			palette.success);

		const labrador::RectangleF warn_rect =
			can_rematch ? labrador::RectangleF(146.0f, 436.0f + eh, 126.0f, 14.0f)
						: labrador::RectangleF(16.0f, 437.0f + eh, 256.0f, 14.0f);
		if (!deck_status.valid)
		{
			draw_centered_text(list, resources, small_font, warn_rect,
							   truncate_text(resources, small_font,
											 can_rematch ? "Fix deck in DECKS"
														 : "Active deck invalid - fix in DECKS",
											 warn_rect.width - 4.0f),
							   palette.danger);
		}
		else if (!effective_mods.empty() && !this->cached_club_mod_legal_)
		{
			const std::string mod_label = world::format_modifiers_label(effective_mods);
			draw_centered_text(
				list, resources, small_font, warn_rect,
				truncate_text(resources, small_font,
							  can_rematch
								  ? ("Illegal: " + world::format_modifiers_short(effective_mods))
								  : ("Illegal for " + mod_label + " - fix in DECKS"),
							  warn_rect.width - 4.0f),
				palette.danger);
		}
	}
	else
	{
		const std::string lock_footer =
			(!actor.is_rival && *this->dialogue_npc_index_ < club.npcs.size())
				? npc_lock_reason(save, pack, club, club.npcs[*this->dialogue_npc_index_],
								  this->room_.club_unlocked, true)
				: (this->room_.club_unlocked ? std::string("Beat club regulars to unlock this duel")
											 : badge_unlock_message(club.required_badges));
		draw_centered_text(
			list, resources, small_font, labrador::RectangleF(16.0f, 425.0f + eh, 256.0f, 20.0f),
			truncate_text(resources, small_font, lock_footer, 250.0f), palette.accent);
	}

	if (unlocked)
	{
		if (can_rematch)
		{
			draw_button(list, resources, small_font, offset_rect_y(dlg_rematch_btn, eh),
						this->dialogue_rematch_mode_ ? "REMATCH * ON" : "REMATCH *", palette, true,
						this->dialogue_rematch_mode_, this->dialogue_rematch_mode_);
		}
		draw_button(list, resources, mono_font, offset_rect_y(dlg_duel_btn, eh),
					(can_rematch && this->dialogue_rematch_mode_) ? "REMATCH!" : "DUEL!", palette,
					true, false, true);
	}
	else
	{
		draw_button(list, resources, mono_font, offset_rect_y(dlg_duel_btn, eh), "LOCKED", palette,
					false, false, false);
	}
	draw_button(list, resources, mono_font, offset_rect_y(dlg_close_btn, eh), "CLOSE", palette);
	if (this->session_->last_ui_input().show_focus_ring())
	{
		labrador::RectangleF target = offset_rect_y(dlg_close_btn, eh);
		if (this->dialogue_focus_ == 2 && can_rematch)
		{
			target = offset_rect_y(dlg_rematch_btn, eh);
		}
		else if (this->dialogue_focus_ == 0 && unlocked)
		{
			target = offset_rect_y(dlg_duel_btn, eh);
		}
		draw_focus_ring(list, target, palette, save.reduce_motion ? 0.0f : this->anim_time_);
	}
}

void ClubOverworldState::draw_visitor_panel(labrador::DrawList& list,
											const labrador::RenderResources& resources) const
{
	if (!this->dialogue_visitor_index_.has_value() ||
		*this->dialogue_visitor_index_ >= this->room_.visitors.size())
	{
		return;
	}
	const RoomVisitorPlacement& v = this->room_.visitors[*this->dialogue_visitor_index_];
	const PaletteColours palette = this->session_->effective_palette();
	const world::PackData& pack = this->session_->pack;
	const world::CampaignSave& save = this->session_->save;
	const labrador::FontHandle mono_font = this->session_->mono_font;
	const labrador::FontHandle small_font = this->session_->small_font;
	const float eh = std::max(0.0f, this->view_height_ - logical_height);

	const bool is_trader = (v.kind == world::HubVisitorKind::card_trader);
	const world::HubTraderOffer offer = v.trader_offer.value_or(world::HubTraderOffer{});
	const bool already_traded = is_trader && (save.trader_last_swap_seed == offer.seed);

	const labrador::RectangleF panel_rect = expand_rect_h(dlg_panel_rect, eh);
	const labrador::RectangleF speech_rect = expand_rect_h(dlg_speech_rect, eh);

	draw_panel(list, panel_rect, palette.accent, palette.panel, 2.5f);
	draw_corner_brackets(list, panel_rect, palette.text.premultiplied(0.35f), 8.0f, 2.0f);

	draw_portrait_box(list, resources, small_font, &this->session_->assets, v.portrait, v.name,
					  dlg_portrait_rect, palette, is_trader ? palette.accent : palette.success);
	if (v.pulse_alert)
	{
		draw_alert_badge_pip(
			list, resources, small_font, dlg_portrait_rect.x + dlg_portrait_rect.width - 28.0f,
			dlg_portrait_rect.y + 1.0f, palette, this->anim_time_, save.reduce_motion);
	}

	const labrador::RectangleF role_pill(88.0f, 272.0f, 64.0f, 16.0f);
	const labrador::Colour pill_fill = is_trader ? palette.accent : palette.success;
	draw_panel(list, role_pill, palette.border, pill_fill, 1.0f);
	draw_centered_text(list, resources, small_font, role_pill, is_trader ? "TRADER" : "SCOUT",
					   contrasting_ink(pill_fill));

	const char* status_str =
		is_trader ? (offer.available ? "DEAL!" : (already_traded ? "TRADED" : "WAIT"))
				  : (v.pulse_alert ? "GOAL!" : "HINT");
	const labrador::Colour status_col =
		is_trader ? (offer.available ? palette.success : palette.text_muted)
				  : (v.pulse_alert ? palette.accent : palette.text_muted);
	const labrador::Vector2F status_sz = resources.measure_text(small_font, status_str);
	draw_ui_text(list, small_font, status_str,
				 labrador::Vector2F(std::floor(270.0f - status_sz.x), 273.0f), status_col);

	draw_ui_text(list, mono_font, truncate_text(resources, mono_font, v.name, 182.0f),
				 labrador::Vector2F(88.0f, 293.0f), palette.accent);
	draw_ui_text(list, small_font, truncate_text(resources, small_font, v.title, 182.0f),
				 labrador::Vector2F(88.0f, 313.0f), palette.text_muted);

	draw_panel(list, speech_rect, palette.border, palette.panel_alt, 1.5f);
	draw_ui_text(list, route_accessible_font(mono_font), this->visitor_wrapped_greeting_,
				 labrador::Vector2F(speech_rect.x + 8.0f, speech_rect.y + 6.0f), palette.text);
	list.draw_rect(labrador::RectangleF(speech_rect.x + 8.0f, speech_rect.y + 39.0f,
										speech_rect.width - 16.0f, 1.0f),
				   palette.border.premultiplied(0.55f));
	draw_ui_text(list, route_accessible_font(small_font), this->visitor_wrapped_tip_,
				 labrador::Vector2F(speech_rect.x + 8.0f, speech_rect.y + 44.0f),
				 is_trader ? palette.accent : palette.success);

	if (is_trader)
	{
		const labrador::RectangleF offer_rect(16.0f, 422.0f + eh, 256.0f, 26.0f);
		draw_panel(list, offer_rect, offer.available ? palette.success : palette.border, palette.bg,
				   1.0f);
		std::string offer_line;
		labrador::Colour offer_col = palette.text_muted;
		if (!offer.give_card_id.empty() && !offer.receive_card_id.empty())
		{
			const rules::CardDef* give_c = world::find_card(pack, offer.give_card_id);
			const rules::CardDef* recv_c = world::find_card(pack, offer.receive_card_id);
			const std::string give_name = give_c ? give_c->name : offer.give_card_id;
			const std::string recv_name = recv_c ? recv_c->name : offer.receive_card_id;
			offer_line = give_name + " +" + std::to_string(offer.coin_fee) + " -> " + recv_name;
			offer_col = offer.available ? palette.success : palette.danger;
		}
		else if (already_traded)
		{
			offer_line = "Traded! Play 2 duels for next deal.";
		}
		else
		{
			offer_line = "Need duplicate non-land card to trade.";
		}
		draw_centered_text(
			list, resources, small_font, offer_rect,
			truncate_text(resources, small_font, offer_line, offer_rect.width - 8.0f), offer_col);

		draw_button(list, resources, mono_font, offset_rect_y(dlg_duel_btn, eh),
					already_traded ? "TRADED" : "TRADE", palette, offer.available, false,
					offer.available);
		draw_button(list, resources, mono_font, offset_rect_y(dlg_close_btn, eh), "CLOSE", palette,
					true, false, !offer.available);

		if (this->session_->last_ui_input().show_focus_ring())
		{
			const labrador::RectangleF target = (this->visitor_focus_ == 0 && offer.available)
													? offset_rect_y(dlg_duel_btn, eh)
													: offset_rect_y(dlg_close_btn, eh);
			draw_focus_ring(list, target, palette, save.reduce_motion ? 0.0f : this->anim_time_);
		}
	}
	else
	{
		draw_button(list, resources, mono_font, offset_rect_y(prop_close_btn, eh), "CLOSE", palette,
					true, false, true);
		if (this->session_->last_ui_input().show_focus_ring())
		{
			draw_focus_ring(list, offset_rect_y(prop_close_btn, eh), palette,
							save.reduce_motion ? 0.0f : this->anim_time_);
		}
	}
}

void ClubOverworldState::draw_master_league_panel(labrador::DrawList& list,
												  const labrador::RenderResources& resources) const
{
	if (!this->master_league_open_)
	{
		return;
	}
	const PaletteColours palette = this->session_->effective_palette();
	const world::PackData& pack = this->session_->pack;
	const world::CampaignSave& save = this->session_->save;
	const labrador::FontHandle mono_font = this->session_->mono_font;
	const labrador::FontHandle small_font = this->session_->small_font;
	const float eh = std::max(0.0f, this->view_height_ - logical_height);

	const labrador::RectangleF panel_rect = expand_rect_h(dlg_panel_rect, eh);
	draw_panel(list, panel_rect, palette.accent, palette.panel, 2.5f);
	draw_corner_brackets(list, panel_rect, palette.text.premultiplied(0.35f), 8.0f, 2.0f);

	const bool in_master = (save.master_league_tier > 0);
	const labrador::RectangleF tier_pill(16.0f, 272.0f, 108.0f, 18.0f);
	draw_panel(list, tier_pill, palette.border, palette.accent, 1.0f);
	draw_centered_text(list, resources, small_font, tier_pill,
					   in_master ? ("MASTER TIER " + std::to_string(save.master_league_tier))
								 : "NEW GAME+",
					   contrasting_ink(palette.accent));

	const std::string def_str = "DEF: " + std::to_string(save.title_defenses);
	const float def_w = resources.measure_text(small_font, def_str).x;
	draw_ui_text(list, small_font, def_str, labrador::Vector2F(std::floor(270.0f - def_w), 275.0f),
				 palette.success);

	if (!in_master)
	{
		const labrador::RectangleF body_rect(16.0f, 298.0f, 256.0f, 146.0f + eh);
		draw_panel(list, body_rect, palette.border, palette.panel_alt, 1.5f);
		draw_centered_text(list, resources, mono_font,
						   labrador::RectangleF(24.0f, 306.0f, 240.0f, 20.0f),
						   "Master League Unlocked!", palette.accent);
		const labrador::FontHandle body_font = route_accessible_font(small_font);
		const std::string desc =
			wrap_utf8_text(resources, body_font,
						   "Enter New Game+ to face upgraded member rematch decks, escalated club "
						   "master rules, 1.5x duel rewards, and rotating Title Defense "
						   "challengers. Your cards and unlocks remain intact.",
						   236.0f, this->camera_.scale);
		draw_ui_text(list, body_font, desc, labrador::Vector2F(26.0f, 332.0f), palette.text);
		draw_centered_text(list, resources, small_font,
						   labrador::RectangleF(24.0f, 412.0f + eh, 240.0f, 18.0f),
						   "NG+ resets badge marks for a fresh climb.", palette.text_muted);

		draw_button(list, resources, mono_font, offset_rect_y(dlg_duel_btn, eh), "ENTER NG+",
					palette, true, false, true);
		draw_button(list, resources, mono_font, offset_rect_y(dlg_close_btn, eh), "CLOSE", palette,
					true, false, false);
		if (this->session_->last_ui_input().show_focus_ring())
		{
			const labrador::RectangleF target = (this->master_focus_ == 0)
													? offset_rect_y(dlg_duel_btn, eh)
													: offset_rect_y(dlg_close_btn, eh);
			draw_focus_ring(list, target, palette, save.reduce_motion ? 0.0f : this->anim_time_);
		}
		return;
	}

	const world::TitleDefenseChallenger challenger =
		world::current_title_defense_challenger(save, pack);
	const labrador::RectangleF ch_rect(16.0f, 298.0f, 256.0f, 76.0f);
	draw_panel(list, ch_rect, palette.border, palette.panel_alt, 1.5f);
	draw_portrait_box(list, resources, small_font, &this->session_->assets, challenger.portrait,
					  challenger.name, labrador::RectangleF(24.0f, 306.0f, 60.0f, 60.0f), palette,
					  palette.accent);

	const labrador::RectangleF td_pill(92.0f, 305.0f, 82.0f, 15.0f);
	draw_panel(list, td_pill, palette.accent, palette.danger, 1.0f);
	draw_centered_text(list, resources, small_font, td_pill, "TITLE DEFENSE",
					   contrasting_ink(palette.danger));

	if (!challenger.modifiers.empty())
	{
		const labrador::RectangleF mp(178.0f, 305.0f, 86.0f, 15.0f);
		draw_panel(list, mp, palette.accent, palette.bg, 1.0f);
		draw_centered_text(list, resources, small_font, mp,
						   truncate_text(resources, small_font,
										 world::format_modifiers_short(challenger.modifiers),
										 mp.width - 4.0f),
						   palette.accent);
	}

	draw_ui_text(list, mono_font, truncate_text(resources, mono_font, challenger.name, 170.0f),
				 labrador::Vector2F(92.0f, 325.0f), palette.accent);
	const world::DeckDef* ch_deck = world::find_deck(pack, challenger.deck_id);
	draw_ui_text(list, small_font,
				 truncate_text(resources, small_font,
							   "Deck: " + (ch_deck ? ch_deck->name : challenger.deck_id), 170.0f),
				 labrador::Vector2F(92.0f, 344.0f), palette.text_muted);

	const labrador::RectangleF info_rect(16.0f, 380.0f, 256.0f, 36.0f + eh);
	draw_panel(list, info_rect, palette.border, palette.bg, 1.0f);
	std::string reward_line =
		"Reward: +" + std::to_string(challenger.reward_currency) + " " + pack.currency_name;
	if (!challenger.reward_booster_id.empty())
	{
		const world::BoosterDef* b = world::find_booster(pack, challenger.reward_booster_id);
		reward_line += " + " + (b ? b->name : challenger.reward_booster_id);
	}
	draw_centered_text(list, resources, small_font,
					   labrador::RectangleF(20.0f, 383.0f, 248.0f, 14.0f),
					   truncate_text(resources, small_font, reward_line, 242.0f), palette.success);
	const NgPlusBadgeProgress ng_progress_counts = compute_ng_plus_badge_progress(save, pack);
	const bool below_max_tier = world::can_enter_master_league(save);
	const bool can_advance = world::can_advance_master_league(save, pack);
	const std::string ng_progress = "NG+ Badges: " + std::to_string(ng_progress_counts.earned) +
									"/" + std::to_string(ng_progress_counts.total);
	draw_centered_text(list, resources, small_font,
					   labrador::RectangleF(20.0f, 398.0f, 248.0f, 14.0f), ng_progress,
					   can_advance ? palette.success : palette.accent);

	const std::string tier_label =
		!below_max_tier ? "MAX TIER"
						: ((can_advance && this->master_confirm_next_tier_)
							   ? ("CONFIRM T" + std::to_string(save.master_league_tier + 1) + "?")
							   : ("NEXT TIER " + std::to_string(save.master_league_tier + 1)));
	const bool confirm_active = can_advance && this->master_confirm_next_tier_;
	draw_button(list, resources, small_font, offset_rect_y(dlg_rematch_btn, eh), tier_label,
				palette, can_advance, confirm_active, confirm_active);

	const ActiveDeckStatus& deck_status = this->cached_deck_status_;
	if (!deck_status.valid)
	{
		draw_centered_text(list, resources, small_font,
						   labrador::RectangleF(146.0f, 426.0f + eh, 126.0f, 18.0f),
						   "Fix deck first", palette.danger);
	}
	else if (!challenger.modifiers.empty() && !this->cached_title_defense_mod_legal_)
	{
		draw_centered_text(
			list, resources, small_font, labrador::RectangleF(146.0f, 426.0f + eh, 126.0f, 18.0f),
			truncate_text(resources, small_font,
						  "Illegal: " + world::format_modifiers_short(challenger.modifiers),
						  122.0f),
			palette.danger);
	}

	draw_button(list, resources, mono_font, offset_rect_y(dlg_duel_btn, eh), "DEFEND!", palette,
				true, false, true);
	draw_button(list, resources, mono_font, offset_rect_y(dlg_close_btn, eh), "CLOSE", palette,
				true, false, false);

	if (this->session_->last_ui_input().show_focus_ring())
	{
		labrador::RectangleF target = offset_rect_y(dlg_close_btn, eh);
		if (this->master_focus_ == 2 && can_advance)
		{
			target = offset_rect_y(dlg_rematch_btn, eh);
		}
		else if (this->master_focus_ == 0)
		{
			target = offset_rect_y(dlg_duel_btn, eh);
		}
		draw_focus_ring(list, target, palette, save.reduce_motion ? 0.0f : this->anim_time_);
	}
}

void ClubOverworldState::draw_prop_panel(labrador::DrawList& list,
										 const labrador::RenderResources& resources) const
{
	if (!this->prop_inspection_.has_value())
	{
		return;
	}
	const PropInspection& insp = *this->prop_inspection_;
	const PaletteColours palette = this->session_->effective_palette();
	const labrador::FontHandle mono_font = this->session_->mono_font;
	const labrador::FontHandle small_font = this->session_->small_font;
	const float eh = std::max(0.0f, this->view_height_ - logical_height);

	const labrador::RectangleF panel_rect = expand_rect_h(dlg_panel_rect, eh);
	const labrador::RectangleF body_rect = expand_rect_h(prop_body_rect, eh);

	draw_panel(list, panel_rect, palette.accent, palette.panel, 2.5f);
	draw_corner_brackets(list, panel_rect, palette.text.premultiplied(0.35f), 8.0f, 2.0f);

	const labrador::RectangleF kind_pill(16.0f, 274.0f, 58.0f, 18.0f);
	draw_panel(list, kind_pill, palette.accent, palette.panel_alt, 1.0f);
	draw_centered_text(list, resources, small_font, kind_pill,
					   prop_kind_badge(insp.kind, insp.club_prop_kind), palette.accent);

	draw_ui_text(list, mono_font, truncate_text(resources, mono_font, insp.title, 190.0f),
				 labrador::Vector2F(82.0f, 275.0f), palette.accent);

	draw_panel(list, body_rect, palette.border, palette.panel_alt, 1.5f);
	draw_ui_text(list, route_accessible_font(mono_font), insp.wrapped_text,
				 labrador::Vector2F(body_rect.x + 8.0f, body_rect.y + 8.0f), palette.text);

	draw_button(list, resources, mono_font, offset_rect_y(prop_close_btn, eh), "CLOSE", palette,
				true, false, true);
	if (this->session_->last_ui_input().show_focus_ring())
	{
		draw_focus_ring(list, offset_rect_y(prop_close_btn, eh), palette,
						this->session_->save.reduce_motion ? 0.0f : this->anim_time_);
	}
}

void ClubOverworldState::draw_fast_travel_map(labrador::DrawList& list,
											  const labrador::RenderResources& resources) const
{
	const PaletteColours palette = this->session_->effective_palette();
	const world::PackData& pack = this->session_->pack;
	const world::CampaignSave& save = this->session_->save;
	const labrador::FontHandle mono_font = this->session_->mono_font;
	const labrador::FontHandle small_font = this->session_->small_font;
	const float eh = std::max(0.0f, this->view_height_ - logical_height);

	list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				   labrador::Colour::black.premultiplied(0.78f));

	const labrador::RectangleF panel = expand_rect_h(map_panel_rect, eh);
	draw_panel(list, panel, palette.accent, palette.panel, 2.5f);

	// Header.
	const int regular_total = count_regular_clubs(pack);
	const int regular_earned = world::earned_regular_badge_count(save, pack);
	draw_ui_text(list, mono_font, "FAST-TRAVEL MAP", labrador::Vector2F(18.0f, 22.0f),
				 palette.accent);
	const std::string bdg_str =
		(save.master_league_tier > 0)
			? ("MASTER T" + std::to_string(save.master_league_tier))
			: (save.champion_defeated ? "CROWNED"
									  : (std::to_string(regular_earned) + "/" +
										 std::to_string(regular_total) + " BDG"));
	const float bdg_w = resources.measure_text(small_font, bdg_str).x;
	draw_ui_text(list, small_font, bdg_str, labrador::Vector2F(std::floor(270.0f - bdg_w), 24.0f),
				 save.champion_defeated ? palette.accent : palette.success);

	// Central Hub Node with live status chips.
	draw_panel(list, map_hub_rect, this->hub_mode_ ? palette.accent : palette.border,
			   this->hub_mode_ ? palette.panel_alt : palette.bg, 1.5f);
	draw_ui_text(list, mono_font, "CENTRAL HUB", labrador::Vector2F(26.0f, 54.0f),
				 this->hub_mode_ ? palette.accent : palette.text);
	if (this->hub_mode_)
	{
		const labrador::RectangleF here_pill(224.0f, 53.0f, 38.0f, 14.0f);
		draw_panel(list, here_pill, palette.accent, palette.accent, 1.0f);
		draw_centered_text(list, resources, small_font, here_pill, "HERE",
						   contrasting_ink(palette.accent));
	}

	const int claimable = count_claimable_bounties(save);
	const int unsolved = count_unsolved_puzzles(save, pack);
	const labrador::RectangleF chip_bnt(26.0f, 73.0f, 72.0f, 16.0f);
	const labrador::RectangleF chip_pzl(104.0f, 73.0f, 74.0f, 16.0f);
	const labrador::RectangleF chip_bdg(184.0f, 73.0f, 78.0f, 16.0f);

	draw_panel(list, chip_bnt, claimable > 0 ? palette.success : palette.border, palette.panel,
			   1.0f);
	draw_centered_text(list, resources, small_font, chip_bnt,
					   claimable > 0
						   ? ("BNT " + std::to_string(claimable) + " READY")
						   : ("BNT " + std::to_string(save.active_bounties.size()) + " ACT"),
					   claimable > 0 ? palette.success : palette.text_muted);

	draw_panel(
		list, chip_pzl,
		(unsolved > 0 ? palette.accent : (pack.puzzles.empty() ? palette.border : palette.success)),
		palette.panel, 1.0f);
	draw_centered_text(
		list, resources, small_font, chip_pzl,
		pack.puzzles.empty()
			? "NO PZL"
			: (unsolved > 0 ? ("PZL " + std::to_string(unsolved) + " LEFT") : "PZL CLEAR"),
		unsolved > 0 ? palette.accent
					 : (pack.puzzles.empty() ? palette.text_muted : palette.success));

	draw_panel(list, chip_bdg, regular_earned > 0 ? palette.success : palette.border, palette.panel,
			   1.0f);
	draw_centered_text(list, resources, small_font, chip_bdg,
					   "CUPS " + std::to_string(save.tournaments_won), palette.accent);

	// Connected node trunk and club cards.
	const std::size_t pages = this->total_map_pages();
	const std::size_t safe_page = (this->map_page_ < pages) ? this->map_page_ : 0;
	const std::size_t start = safe_page * map_clubs_per_page;
	const std::size_t vis_clubs =
		(pack.clubs.size() > start) ? std::min(map_clubs_per_page, pack.clubs.size() - start) : 0;

	if (vis_clubs > 0)
	{
		const labrador::RectangleF last_card = map_club_node_rect(vis_clubs - 1);
		const float trunk_y0 = map_hub_rect.y + map_hub_rect.height;
		const float trunk_y1 = last_card.y + last_card.height * 0.5f;
		list.draw_rect(labrador::RectangleF(27.0f, trunk_y0, 2.0f, trunk_y1 - trunk_y0),
					   palette.border);
	}

	for (std::size_t slot = 0; slot < vis_clubs; ++slot)
	{
		const std::size_t idx = start + slot;
		const world::ClubDef& club = pack.clubs[idx];
		const bool unlocked = world::is_club_unlocked(save, pack, club.id);
		const bool has_badge = world::has_club_badge(save, club.id);
		const bool has_ng_plus =
			save.master_league_tier > 0 && world::has_ng_plus_badge(save, club.id);
		const bool is_here = !this->hub_mode_ && this->club_index_ == idx;
		const VisibleNpcCounts npc_counts = count_visible_club_npcs(save, pack, club);
		const int defeated_npcs = npc_counts.defeated;
		const int total_npcs = npc_counts.total;
		const auto active_rivals = world::active_rival_stages_in_club(save, pack, club.id);
		const bool has_rival = !active_rivals.empty();
		const bool has_secret_alert = club_has_secret_alert(save, pack, club);

		const labrador::RectangleF card = map_club_node_rect(slot);
		const float cy = std::floor(card.y + card.height * 0.5f);
		const labrador::Colour link_col = unlocked ? palette.accent : palette.border;
		list.draw_rect(labrador::RectangleF(27.0f, cy - 1.0f, 11.0f, 2.0f), link_col);
		list.draw_rect(
			labrador::RectangleF(24.0f, cy - 4.0f, 8.0f, 8.0f),
			is_here ? palette.accent
					: (has_badge ? palette.success : (unlocked ? palette.border : palette.bg)));
		list.draw_rect(labrador::RectangleF(26.0f, cy - 2.0f, 4.0f, 4.0f),
					   unlocked ? palette.bg : palette.border);

		labrador::Colour border = palette.border;
		labrador::Colour fill = unlocked ? palette.panel : palette.bg;
		if (is_here)
		{
			border = palette.accent;
			fill = palette.panel_alt;
		}
		else if (has_badge)
		{
			border = palette.success;
		}
		else if (!unlocked)
		{
			border = palette.panel_alt;
		}
		else if (club.room.has_value() && !club.room->theme_hex.empty())
		{
			if (const auto custom_theme = labrador::colour_from_hex(club.room->theme_hex);
				custom_theme.has_value())
			{
				border = *custom_theme;
			}
		}

		draw_panel(list, card, border, fill, is_here ? 2.0f : 1.5f);
		draw_badge_box(list, resources, small_font, &this->session_->assets, club.badge_art,
					   labrador::RectangleF(card.x + 8.0f, card.y + 12.0f, 28.0f, 28.0f), palette,
					   has_badge, !unlocked);

		// Row 1: Club name + HERE / LOCK / BDG status pill.
		draw_ui_text(
			list, mono_font, truncate_text(resources, mono_font, club.name, 134.0f),
			labrador::Vector2F(card.x + 42.0f, card.y + 7.0f),
			!unlocked ? palette.text_muted
					  : (has_badge ? palette.success : (is_here ? palette.accent : palette.text)));

		const labrador::RectangleF st_pill(card.x + card.width - 48.0f, card.y + 7.0f, 40.0f,
										   14.0f);
		if (is_here)
		{
			draw_panel(list, st_pill, palette.accent, palette.accent, 1.0f);
			draw_centered_text(list, resources, small_font, st_pill, "HERE",
							   contrasting_ink(palette.accent));
		}
		else if (has_ng_plus)
		{
			draw_panel(list, st_pill, palette.accent, palette.accent, 1.0f);
			draw_centered_text(list, resources, small_font, st_pill, "NG+",
							   contrasting_ink(palette.accent));
		}
		else if (has_badge)
		{
			draw_panel(list, st_pill, palette.success, palette.bg, 1.0f);
			draw_centered_text(list, resources, small_font, st_pill, "BDG", palette.success);
		}
		else if (!unlocked)
		{
			draw_panel(list, st_pill, palette.border, palette.bg, 1.0f);
			draw_centered_text(list, resources, small_font, st_pill, "LOCK", palette.text_muted);
		}

		// Row 2: Lock requirement or badge name.
		const std::string line2 =
			!unlocked ? ("Need " + std::to_string(club.required_badges) +
						 (club.required_badges == 1 ? " badge" : " badges"))
					  : (club.is_champion ? "Champion Club"
										  : (has_badge ? ("Earned: " + club.badge_name)
													   : ("Prize: " + club.badge_name)));
		draw_ui_text(list, small_font, truncate_text(resources, small_font, line2, 180.0f),
					 labrador::Vector2F(card.x + 42.0f, card.y + 26.0f),
					 !unlocked ? palette.accent
							   : (has_badge ? palette.success : palette.text_muted));

		// Row 3: Modifier tag + optional RIVAL! / SECRET! pill + NPC count (e.g. 2/3).
		float chip_x = card.x + 42.0f;
		const rules::ModifierFlags effective_mods =
			world::effective_club_modifiers(club, save.master_league_tier);
		if (!effective_mods.empty())
		{
			const std::string mod_short = world::format_modifiers_short(effective_mods);
			const labrador::RectangleF mod_pill(chip_x, card.y + 44.0f, 44.0f, 15.0f);
			draw_panel(list, mod_pill, unlocked ? palette.accent : palette.border, palette.bg,
					   1.0f);
			draw_centered_text(
				list, resources, small_font, mod_pill,
				truncate_text(resources, small_font, mod_short, mod_pill.width - 4.0f),
				unlocked ? palette.accent : palette.text_muted);
			chip_x += 47.0f;
		}
		if (has_secret_alert)
		{
			const labrador::RectangleF s_pill(chip_x, card.y + 44.0f, 46.0f, 15.0f);
			draw_panel(list, s_pill, palette.danger, palette.accent, 1.0f);
			draw_centered_text(list, resources, small_font, s_pill, "SECRET!",
							   contrasting_ink(palette.accent));
			chip_x += 49.0f;
		}
		else if (has_rival)
		{
			const labrador::RectangleF r_pill(chip_x, card.y + 44.0f, 46.0f, 15.0f);
			draw_panel(list, r_pill, palette.accent, palette.mana_colors[2], 1.0f);
			draw_centered_text(list, resources, small_font, r_pill, "RIVAL!",
							   contrasting_ink(palette.mana_colors[2]));
		}

		const std::string npc_str =
			"NPC " + std::to_string(defeated_npcs) + "/" + std::to_string(total_npcs);
		const float npc_w = resources.measure_text(small_font, npc_str).x;
		draw_ui_text(
			list, small_font, npc_str,
			labrador::Vector2F(std::floor(card.x + card.width - 8.0f - npc_w), card.y + 46.0f),
			(total_npcs > 0 && defeated_npcs == total_npcs) ? palette.success : palette.text_muted);

		if (this->session_->last_ui_input().show_focus_ring() && this->map_focus_ == slot + 1)
		{
			draw_focus_ring(list, card, palette, save.reduce_motion ? 0.0f : this->anim_time_);
		}
	}

	if (this->session_->last_ui_input().show_focus_ring() && this->map_focus_ == 0)
	{
		draw_focus_ring(list, map_hub_rect, palette, save.reduce_motion ? 0.0f : this->anim_time_);
	}

	if (pages > 1)
	{
		draw_button(list, resources, mono_font, offset_rect_y(map_page_prev_btn, eh), "<", palette);
		draw_centered_text(list, resources, small_font, offset_rect_y(map_page_label_rect, eh),
						   std::to_string(safe_page + 1) + " / " + std::to_string(pages),
						   palette.text);
		draw_button(list, resources, mono_font, offset_rect_y(map_page_next_btn, eh), ">", palette);
	}

	draw_button(list, resources, mono_font, offset_rect_y(map_list_btn, eh), "CLUB LIST", palette);
	draw_button(list, resources, mono_font, offset_rect_y(map_close_btn, eh), "CLOSE", palette,
				true, false, true);
}

void ClubOverworldState::draw_modes_drawer(labrador::DrawList& list,
										   const labrador::RenderResources& resources) const
{
	const PaletteColours palette = this->session_->effective_palette();
	const labrador::FontHandle title_font = this->session_->title_font;
	const labrador::FontHandle mono_font = this->session_->mono_font;
	const labrador::FontHandle small_font = this->session_->small_font;
	const float eh = std::max(0.0f, this->view_height_ - logical_height);
	const float drawer_eh = std::floor(eh * 0.5f);

	list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				   labrador::Colour::black.premultiplied(0.76f));

	const labrador::RectangleF panel = offset_rect_y(modes_panel_rect, drawer_eh);
	draw_panel(list, panel, palette.accent, palette.panel, 2.0f);
	draw_centered_text(list, resources, title_font,
					   labrador::RectangleF(panel.x, panel.y + 8.0f, panel.width, 18.0f),
					   "GAME MODES", palette.accent);
	draw_centered_text(list, resources, small_font,
					   labrador::RectangleF(panel.x, panel.y + 27.0f, panel.width, 14.0f),
					   "Choose a mode", palette.text_muted);

	const int claimable = count_claimable_bounties(this->session_->save);
	const int unsolved = count_unsolved_puzzles(this->session_->save, this->session_->pack);
	const std::string puzzle_sub =
		unsolved > 0 ? (std::to_string(unsolved) + " unsolved") : "All puzzles solved!";
	const std::string bounty_sub = claimable > 0 ? (std::to_string(claimable) + " ready to claim!")
												 : "Track goals & earn coins";

	struct ModeEntry
	{
		const char* title;
		const char* subtitle;
		labrador::Colour stripe;
		int badge_count;
		bool urgent;
	};
	const std::array<ModeEntry, 7> entries = {{
		{"LIMITED DRAFT", "Draft or sealed deck run", palette.mana_colors[1], 0, false},
		{"DUEL PUZZLES", puzzle_sub.c_str(), palette.accent, unsolved, false},
		{"BOUNTIES & QUESTS", bounty_sub.c_str(), claimable > 0 ? palette.danger : palette.accent,
		 claimable, claimable > 0},
		{"SKIRMISH LAB", "Custom rules & free play", palette.mana_colors[2], 0, false},
		{"TOURNAMENT CUP", "Bracket & daily challenge", palette.accent, 0, false},
		{"PROFILE & STYLE", "Badges, stats & cosmetics", palette.success, 0, false},
		{"RELIC SPIRE",
		 this->has_active_spire_run_ ? "Resume active Spire run!" : "9-floor roguelike gauntlet",
		 palette.mana_colors[2], 0, this->has_active_spire_run_},
	}};

	const bool show_ring = this->session_->last_ui_input().show_focus_ring();
	for (std::size_t i = 0; i < entries.size(); ++i)
	{
		const ModeEntry& entry = entries[i];
		const labrador::RectangleF row = offset_rect_y(modes_row_rect(i), drawer_eh);
		const bool focused = show_ring && this->modes_focus_ == i;
		const labrador::Colour border = (focused || entry.urgent) ? entry.stripe : palette.border;
		draw_panel(list, row, border, palette.panel_alt, focused ? 2.0f : 1.5f);
		list.draw_rect(labrador::RectangleF(row.x + 2.0f, row.y + 3.0f, 3.0f, row.height - 6.0f),
					   entry.stripe);

		draw_ui_text(list, mono_font,
					 truncate_text(resources, mono_font, entry.title, row.width - 52.0f),
					 labrador::Vector2F(row.x + 12.0f, row.y + 8.0f),
					 entry.urgent ? palette.accent : palette.text);
		draw_ui_text(list, small_font,
					 truncate_text(resources, small_font, entry.subtitle, row.width - 52.0f),
					 labrador::Vector2F(row.x + 12.0f, row.y + 27.0f),
					 entry.badge_count > 0 ? palette.accent : palette.text_muted);

		if (entry.badge_count > 0)
		{
			const std::string badge = entry.urgent ? (std::to_string(entry.badge_count) + "!")
												   : std::to_string(entry.badge_count);
			const labrador::Colour fill = entry.urgent ? palette.danger : palette.accent;
			const labrador::RectangleF pip(row.x + row.width - 34.0f, row.y + 14.0f, 26.0f, 20.0f);
			draw_panel(list, pip, palette.text, fill, 1.0f);
			draw_centered_text(list, resources, small_font, pip, badge, contrasting_ink(fill));
		}
		else
		{
			draw_centered_text(
				list, resources, mono_font,
				labrador::RectangleF(row.x + row.width - 20.0f, row.y, 16.0f, row.height), ">",
				palette.text_muted);
		}
	}

	list.draw_rect(
		labrador::RectangleF(panel.x + 16.0f, panel.y + 394.0f, panel.width - 32.0f, 1.0f),
		palette.border);
	const labrador::RectangleF close_rect = offset_rect_y(modes_close_btn, drawer_eh);
	draw_button(list, resources, mono_font, close_rect, "CLOSE", palette, true, false, true);

	if (show_ring)
	{
		const labrador::RectangleF target =
			(this->modes_focus_ < 7) ? offset_rect_y(modes_row_rect(this->modes_focus_), drawer_eh)
									 : close_rect;
		draw_focus_ring(list, target, palette,
						this->session_->save.reduce_motion ? 0.0f : this->anim_time_);
	}
}

void ClubOverworldState::try_trigger_beat_sheet()
{
	if (this->session_ == nullptr || this->is_beat_overlay_open() ||
		this->session_->pack.beat_sheets.empty())
	{
		return;
	}
	const world::CampaignSave& save = this->session_->save;
	const world::PackData& pack = this->session_->pack;
	world::BeatContext ctx;
	ctx.badges_earned = world::earned_regular_badge_count(save, pack);
	ctx.champion_defeated = save.champion_defeated;
	ctx.spire_clears = save.spire_clears;
	ctx.story_flags = save.story_flags;
	ctx.completed_quest_ids = save.completed_quest_ids;

	const std::string_view club_id = (!this->hub_mode_ && this->club_index_ < pack.clubs.size())
										 ? std::string_view(pack.clubs[this->club_index_].id)
										 : std::string_view{};
	const world::BeatSheetDef* beat =
		world::select_next_beat(pack.beat_sheets, club_id, save.seen_beat_ids, ctx);
	if (beat == nullptr || beat->steps.empty())
	{
		return;
	}
	this->clear_pending_movement_and_settle();
	this->active_beat_id_ = beat->id;
	this->beat_step_index_ = 0;
	this->beat_choice_focus_ = 0;
	this->beat_showing_response_ = false;
	this->sync_room_mood_override();
	this->refresh_beat_wrapped_text();
	this->session_->audio.play_sfx(SfxId::trigger_chime, 0.55f);
}

void ClubOverworldState::refresh_beat_wrapped_text()
{
	this->beat_wrapped_text_.clear();
	const world::BeatSheetDef* beat =
		world::find_beat_sheet(this->session_->pack.beat_sheets, this->active_beat_id_);
	if (beat == nullptr || this->beat_step_index_ >= beat->steps.size())
	{
		return;
	}
	const labrador::RenderResources* resources = this->session_->app->render_resources();
	const std::string& line = beat->steps[this->beat_step_index_].line;
	this->beat_wrapped_text_ =
		wrap_utf8_text(*resources, route_accessible_font(this->session_->mono_font), line, 240.0f,
					   this->camera_.scale);
	this->session_->announce_accessibility(
		beat->steps[this->beat_step_index_].speaker_name + ": " + line, false);
}

void ClubOverworldState::skip_active_beat()
{
	if (!this->is_beat_overlay_open())
	{
		return;
	}
	const world::BeatSheetDef* beat =
		world::find_beat_sheet(this->session_->pack.beat_sheets, this->active_beat_id_);
	world::CampaignSave& save = this->session_->save;
	if (beat != nullptr && !beat->repeatable &&
		std::find(save.seen_beat_ids.begin(), save.seen_beat_ids.end(), beat->id) ==
			save.seen_beat_ids.end())
	{
		save.seen_beat_ids.push_back(beat->id);
		this->session_->persist_save();
	}
	this->active_beat_id_.clear();
	this->beat_step_index_ = 0;
	this->beat_showing_response_ = false;
	this->beat_wrapped_text_.clear();
	this->sync_room_mood_override();
	this->session_->audio.play_sfx(SfxId::ui_back);
}

void ClubOverworldState::select_beat_choice(std::size_t choice_index)
{
	const world::BeatSheetDef* beat =
		world::find_beat_sheet(this->session_->pack.beat_sheets, this->active_beat_id_);
	if (beat == nullptr || this->beat_step_index_ >= beat->steps.size())
	{
		this->skip_active_beat();
		return;
	}
	const world::BeatStepDef& step = beat->steps[this->beat_step_index_];
	if (choice_index >= step.choices.size())
	{
		return;
	}
	const world::BeatChoiceDef& choice = step.choices[choice_index];
	world::CampaignSave& save = this->session_->save;
	if (!choice.sets_story_flag.empty())
	{
		world::set_story_flag(save, choice.sets_story_flag, true);
	}
	if (choice.reward_currency > 0)
	{
		save.currency += choice.reward_currency;
		this->show_toast("+" + std::to_string(choice.reward_currency) + " " +
							 this->session_->pack.currency_name + "!",
						 2.0f);
	}
	if (!choice.unlocks_quest_id.empty())
	{
		const world::QuestDef* quest =
			world::find_quest(this->session_->pack, choice.unlocks_quest_id);
		const std::string qname =
			(quest != nullptr && !quest->title.empty()) ? quest->title : choice.unlocks_quest_id;
		bool newly_unlocked = false;
		if (quest != nullptr && !quest->requires_story_flag.empty() &&
			!world::has_story_flag(save, quest->requires_story_flag))
		{
			world::set_story_flag(save, quest->requires_story_flag, true);
			newly_unlocked = true;
		}
		this->show_toast((newly_unlocked ? "Quest unlocked: " : "Quest noted: ") + qname, 2.2f);
		this->session_->announce_accessibility(
			(newly_unlocked ? "Quest unlocked: " : "Quest active: ") + qname, false);
	}
	if (!beat->repeatable && std::find(save.seen_beat_ids.begin(), save.seen_beat_ids.end(),
									   beat->id) == save.seen_beat_ids.end())
	{
		save.seen_beat_ids.push_back(beat->id);
	}
	this->session_->persist_save();
	this->session_->audio.play_sfx(
		choice.reward_currency > 0 ? SfxId::badge_jingle : SfxId::scry_chime, 0.85f);

	if (!choice.response_line.empty())
	{
		const labrador::RenderResources* resources = this->session_->app->render_resources();
		this->beat_showing_response_ = true;
		this->beat_wrapped_text_ =
			wrap_utf8_text(*resources, route_accessible_font(this->session_->mono_font),
						   choice.response_line, 240.0f, this->camera_.scale);
		this->session_->announce_accessibility(step.speaker_name + ": " + choice.response_line,
											   false);
	}
	else
	{
		this->advance_or_close_beat();
	}
}

void ClubOverworldState::advance_or_close_beat()
{
	const world::BeatSheetDef* beat =
		world::find_beat_sheet(this->session_->pack.beat_sheets, this->active_beat_id_);
	if (beat == nullptr)
	{
		this->active_beat_id_.clear();
		this->beat_showing_response_ = false;
		return;
	}
	this->beat_showing_response_ = false;
	if (this->beat_step_index_ + 1 < beat->steps.size())
	{
		++this->beat_step_index_;
		this->beat_choice_focus_ = 0;
		this->sync_room_mood_override();
		this->refresh_beat_wrapped_text();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		return;
	}
	world::CampaignSave& save = this->session_->save;
	if (!beat->repeatable && std::find(save.seen_beat_ids.begin(), save.seen_beat_ids.end(),
									   beat->id) == save.seen_beat_ids.end())
	{
		save.seen_beat_ids.push_back(beat->id);
		this->session_->persist_save();
	}
	this->active_beat_id_.clear();
	this->beat_step_index_ = 0;
	this->beat_wrapped_text_.clear();
	this->sync_room_mood_override();
	this->session_->audio.play_sfx(SfxId::ui_tap);
}

void ClubOverworldState::draw_beat_panel(labrador::DrawList& list,
										 const labrador::RenderResources& resources) const
{
	const world::BeatSheetDef* beat =
		world::find_beat_sheet(this->session_->pack.beat_sheets, this->active_beat_id_);
	if (beat == nullptr || this->beat_step_index_ >= beat->steps.size())
	{
		return;
	}
	const world::BeatStepDef& step = beat->steps[this->beat_step_index_];
	const PaletteColours palette = this->session_->effective_palette();
	const labrador::FontHandle mono_font = this->session_->mono_font;
	const labrador::FontHandle small_font = this->session_->small_font;
	const float ctrl_eh = std::floor(std::max(0.0f, this->view_height_ - logical_height) * 0.5f);

	const labrador::RectangleF panel = offset_rect_y(dlg_panel_rect, ctrl_eh);
	draw_panel(list, panel, palette.accent, palette.panel, 2.0f);

	const labrador::RectangleF port = offset_rect_y(dlg_portrait_rect, ctrl_eh);
	draw_panel(list, port, palette.border, palette.bg, 1.0f);
	if (!step.speaker_portrait.empty())
	{
		this->session_->assets.draw_portrait(list, resources, step.speaker_portrait, port);
	}

	const std::string speaker = step.speaker_name.empty() ? "Guide" : step.speaker_name;
	draw_ui_text(list, mono_font,
				 truncate_text(resources, mono_font, speaker, 122.0f, this->camera_.scale),
				 labrador::Vector2F(88.0f, 274.0f + ctrl_eh), palette.accent);
	FixedBuf<32> step_tag_buf;
	step_tag_buf.push("STORY ");
	step_tag_buf.push_int(this->beat_step_index_ + 1);
	step_tag_buf.push("/");
	step_tag_buf.push_int(beat->steps.size());
	draw_ui_text(list, small_font, step_tag_buf.view(), labrador::Vector2F(88.0f, 296.0f + ctrl_eh),
				 palette.text_muted);

	draw_button(list, resources, small_font, offset_rect_y(beat_skip_btn, ctrl_eh), "SKIP",
				palette);

	const labrador::RectangleF speech(16.0f, 340.0f + ctrl_eh, 256.0f, 68.0f);
	draw_panel(list, speech, palette.border, palette.bg, 1.0f);
	draw_ui_text(list, route_accessible_font(mono_font), this->beat_wrapped_text_,
				 labrador::Vector2F(speech.x + 8.0f, speech.y + 8.0f), palette.text);

	const bool has_choices = !this->beat_showing_response_ && !step.choices.empty();
	if (has_choices)
	{
		const std::size_t n = std::min<std::size_t>(step.choices.size(), 2u);
		const std::array<labrador::RectangleF, 2> btns = {{
			offset_rect_y(beat_choice_0_btn, ctrl_eh),
			offset_rect_y(beat_choice_1_btn, ctrl_eh),
		}};
		for (std::size_t i = 0; i < n; ++i)
		{
			const bool focused = (i == this->beat_choice_focus_);
			draw_button(list, resources, mono_font, btns[i], step.choices[i].label, palette, true,
						focused, focused);
		}
	}
	else
	{
		const bool is_last = (this->beat_step_index_ + 1 >= beat->steps.size());
		draw_button(list, resources, mono_font, offset_rect_y(beat_next_btn, ctrl_eh),
					is_last ? "CONTINUE" : "NEXT", palette, true, false, true);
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
	const PaletteColours palette = this->session_->effective_palette();
	const labrador::FontHandle small_font = this->session_->small_font;

	list.set_viewport(this->viewport_);
	list.set_camera(this->camera_);
	list.set_filter(labrador::TextureFilter::point);

	list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_), palette.bg);

	this->draw_room(list, resources);
	if (this->session_->last_ui_input().show_focus_ring() &&
		!this->dialogue_npc_index_.has_value() && !this->dialogue_visitor_index_.has_value() &&
		!this->master_league_open_ && !this->is_beat_overlay_open() &&
		!this->prop_inspection_.has_value() && !this->map_open_ && !this->modes_drawer_open_)
	{
		const GridPos ahead = step_pos(this->player_pos_, this->player_facing_);
		const RoomProp* ahead_prop = prop_at(this->room_, ahead);
		const bool facing_interactable =
			npc_at(this->room_, ahead) != nullptr || visitor_at(this->room_, ahead) != nullptr ||
			station_at(this->room_, ahead) != nullptr ||
			(ahead_prop != nullptr && ahead_prop->inspectable) ||
			(!this->hub_mode_ && ahead == this->room_.plinth_pos) ||
			ahead == this->room_.door_left || ahead == this->room_.door_right ||
			ahead == this->room_.door_bottom || tile_at(this->room_, ahead) == RoomTile::door;
		const GridPos ring_pos = facing_interactable ? ahead : this->player_pos_;
		draw_focus_ring(
			list,
			labrador::RectangleF(static_cast<float>(ring_pos.x) * overworld_tile_px + 1.0f,
								 static_cast<float>(ring_pos.y) * overworld_tile_px + 1.0f,
								 overworld_tile_px - 2.0f, overworld_tile_px - 2.0f),
			palette, this->session_->save.reduce_motion ? 0.0f : this->anim_time_);
	}
	this->draw_top_hud(list, resources);

	list.draw_rect(labrador::RectangleF(0.0f, room_height_px - 1.0f, logical_width, 3.0f),
				   palette.border);

	if (this->master_league_open_)
	{
		this->draw_master_league_panel(list, resources);
	}
	else if (this->is_beat_overlay_open())
	{
		this->draw_beat_panel(list, resources);
	}
	else if (this->dialogue_visitor_index_.has_value())
	{
		this->draw_visitor_panel(list, resources);
	}
	else if (this->dialogue_npc_index_.has_value())
	{
		this->draw_dialogue_panel(list, resources);
	}
	else if (this->prop_inspection_.has_value())
	{
		this->draw_prop_panel(list, resources);
	}
	else
	{
		this->draw_controls_panel(list, resources);
	}

	if (this->map_open_)
	{
		this->draw_fast_travel_map(list, resources);
	}
	if (this->modes_drawer_open_)
	{
		this->draw_modes_drawer(list, resources);
	}

	if (this->toast_timer_ > 0.0f && !this->toast_text_.empty())
	{
		const labrador::RectangleF toast_rect(16.0f, 36.0f, 256.0f, 26.0f);
		const labrador::FontHandle toast_font = route_accessible_font(small_font);
		draw_panel(list, toast_rect, palette.accent, palette.bg, 1.5f);
		draw_centered_text(
			list, resources, toast_font, toast_rect,
			truncate_text(resources, toast_font, this->toast_text_, 244.0f, this->camera_.scale),
			palette.accent);
	}

	this->session_->draw_status_banner(list, resources, this->view_height_);

	this->transition_.draw(list, logical_width, this->view_height_,
						   this->session_->save.reduce_motion);
}
} // namespace manaclub::game
