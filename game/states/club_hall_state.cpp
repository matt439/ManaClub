#include "game/states/club_hall_state.h"

#include "engine/core/state_context.h"
#include "engine/input/keyboard.h"
#include "engine/math/rectanglef.h"
#include "engine/render/render_resources.h"
#include "game/states/booster_open_state.h"
#include "game/states/card_gallery_state.h"
#include "game/states/deck_builder_state.h"
#include "game/states/duel_state.h"
#include "game/states/profile_state.h"
#include "game/states/settings_state.h"
#include "game/states/shop_state.h"
#include "game/states/title_state.h"
#include "game/states/tournament_state.h"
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
		constexpr std::size_t npcs_per_page = 4;

		const labrador::RectangleF header_rect(8.0f, 4.0f, 272.0f, 64.0f);
		const labrador::RectangleF cup_btn_rect(144.0f, 8.0f, 42.0f, 18.0f);
		const labrador::RectangleF prof_btn_rect(190.0f, 8.0f, 42.0f, 18.0f);

		const labrador::RectangleF deck_strip_full_rect(8.0f, 70.0f, 272.0f, 38.0f);
		const labrador::RectangleF deck_strip_short_rect(8.0f, 70.0f, 178.0f, 38.0f);
		const labrador::RectangleF free_pack_btn(192.0f, 70.0f, 88.0f, 38.0f);

		const labrador::RectangleF club_panel_rect(8.0f, 112.0f, 272.0f, 38.0f);
		const labrador::RectangleF club_prev_btn(12.0f, 116.0f, 26.0f, 30.0f);
		const labrador::RectangleF club_next_btn(250.0f, 116.0f, 26.0f, 30.0f);
		const labrador::RectangleF club_room_btn(206.0f, 132.0f, 40.0f, 14.0f);

		const labrador::RectangleF page_prev_btn(80.0f, 423.0f, 32.0f, 26.0f);
		const labrador::RectangleF page_label_rect(116.0f, 423.0f, 56.0f, 26.0f);
		const labrador::RectangleF page_next_btn(176.0f, 423.0f, 32.0f, 26.0f);
		const labrador::RectangleF club_lock_hint_rect(8.0f, 423.0f, 272.0f, 26.0f);

		const labrador::RectangleF nav_hall_btn(8.0f, 458.0f, 52.0f, 48.0f);
		const labrador::RectangleF nav_decks_btn(63.0f, 458.0f, 52.0f, 48.0f);
		const labrador::RectangleF nav_shop_btn(118.0f, 458.0f, 52.0f, 48.0f);
		const labrador::RectangleF nav_cards_btn(173.0f, 458.0f, 52.0f, 48.0f);
		const labrador::RectangleF nav_menu_btn(228.0f, 458.0f, 52.0f, 48.0f);

		const labrador::RectangleF modal_panel_rect(18.0f, 88.0f, 252.0f, 336.0f);
		const labrador::RectangleF modal_portrait_rect(30.0f, 102.0f, 72.0f, 72.0f);
		const labrador::RectangleF modal_rematch_btn(30.0f, 348.0f, 228.0f, 22.0f);
		const labrador::RectangleF modal_duel_btn(30.0f, 374.0f, 110.0f, 38.0f);
		const labrador::RectangleF modal_back_btn(148.0f, 374.0f, 110.0f, 38.0f);

		const labrador::RectangleF player_avatar_rect(13.0f, 29.0f, 26.0f, 26.0f);

		labrador::Colour parse_cosmetic_hex(
			std::string_view hex,
			const labrador::Colour& fallback) noexcept
		{
			if (hex.empty())
			{
				return fallback;
			}
			if (hex.front() == '#')
			{
				hex.remove_prefix(1);
			}
			return labrador::colour_from_hex(hex).value_or(fallback);
		}

		void draw_player_avatar_chip(
			labrador::DrawList& list,
			const labrador::RenderResources& resources,
			labrador::FontHandle small_font,
			const PackAssets* assets,
			const world::PackData& pack,
			const world::CampaignSave& save,
			const labrador::RectangleF& rect,
			const PaletteColours& palette)
		{
			if (!save.equipped_avatar_id.empty())
			{
				if (const world::CosmeticDef* def =
					world::find_cosmetic(pack, save.equipped_avatar_id);
					def != nullptr && def->kind == world::CosmeticKind::avatar)
				{
					const labrador::Colour accent = save.high_contrast
						? palette.accent
						: parse_cosmetic_hex(def->accent_hex, palette.accent);
					const labrador::Colour primary = save.high_contrast
						? palette.panel_alt
						: parse_cosmetic_hex(def->primary_hex, palette.panel_alt);
					PaletteColours chip_pal = palette;
					chip_pal.bg = primary;
					draw_portrait_box(
						list, resources, small_font, assets,
						def->art_key, def->name, rect, chip_pal, accent);
					return;
				}
			}
			draw_panel(
				list, rect,
				save.champion_defeated ? palette.accent : palette.border,
				palette.panel_alt, 1.5f);
			const float cx = rect.x + rect.width * 0.5f;
			const float head_y = rect.y + 5.0f;
			list.draw_rect(
				labrador::RectangleF(std::floor(cx - 3.5f), head_y, 7.0f, 6.0f),
				palette.text);
			list.draw_rect(
				labrador::RectangleF(std::floor(cx - 5.5f), head_y + 7.0f, 11.0f, 7.0f),
				save.champion_defeated ? palette.accent : palette.mana_colors[1]);
			if (save.champion_defeated)
			{
				list.draw_rect(
					labrador::RectangleF(std::floor(cx - 4.0f), head_y - 2.0f, 8.0f, 2.0f),
					palette.accent);
			}
		}

		labrador::RectangleF npc_card_rect(std::size_t slot) noexcept
		{
			return labrador::RectangleF(
				8.0f,
				156.0f + static_cast<float>(slot) * 67.0f,
				272.0f,
				62.0f);
		}

		const char* role_label(world::NpcRole role) noexcept
		{
			switch (role)
			{
			case world::NpcRole::member: return "MEMBER";
			case world::NpcRole::leader: return "LEADER";
			case world::NpcRole::champion: return "CHAMPION";
			case world::NpcRole::rival: return "RIVAL";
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

		bool npc_has_secret_gate(const world::NpcDef& npc) noexcept
		{
			return npc.unlock_condition.has_value() &&
				(npc.unlock_condition->has_requirements() ||
				 npc.unlock_condition->hidden_until_unlocked);
		}

		bool role_or_deck_allows_rematch(world::NpcRole role, bool has_rematch_deck) noexcept
		{
			return role == world::NpcRole::leader ||
				role == world::NpcRole::champion ||
				has_rematch_deck;
		}

		enum class FocusKind : std::uint8_t
		{
			cup,
			prof,
			decks,
			free_pack,
			npc,
			page_prev,
			page_next,
			nav,
		};

		struct FocusSlot
		{
			FocusKind kind = FocusKind::decks;
			labrador::RectangleF rect{};
			std::size_t index = 0;
		};

		std::vector<FocusSlot> build_focus_slots(
			std::size_t vis_npcs,
			bool has_free_pack,
			bool has_pager,
			float eh)
		{
			const labrador::RectangleF deck_rect =
				has_free_pack ? deck_strip_short_rect : deck_strip_full_rect;
			std::vector<FocusSlot> slots;
			slots.reserve(3u + (has_free_pack ? 1u : 0u) + vis_npcs + (has_pager ? 2u : 0u) + 5u);
			slots.push_back(FocusSlot{ FocusKind::cup, cup_btn_rect, 0 });
			slots.push_back(FocusSlot{ FocusKind::prof, prof_btn_rect, 0 });
			slots.push_back(FocusSlot{ FocusKind::decks, deck_rect, 0 });
			if (has_free_pack)
			{
				slots.push_back(FocusSlot{ FocusKind::free_pack, free_pack_btn, 0 });
			}
			for (std::size_t slot = 0; slot < vis_npcs; ++slot)
			{
				slots.push_back(FocusSlot{ FocusKind::npc, npc_card_rect(slot), slot });
			}
			if (has_pager)
			{
				slots.push_back(FocusSlot{ FocusKind::page_prev, offset_rect_y(page_prev_btn, eh), 0 });
				slots.push_back(FocusSlot{ FocusKind::page_next, offset_rect_y(page_next_btn, eh), 0 });
			}
			slots.push_back(FocusSlot{ FocusKind::nav, offset_rect_y(nav_hall_btn, eh), 0 });
			slots.push_back(FocusSlot{ FocusKind::nav, offset_rect_y(nav_decks_btn, eh), 1 });
			slots.push_back(FocusSlot{ FocusKind::nav, offset_rect_y(nav_shop_btn, eh), 2 });
			slots.push_back(FocusSlot{ FocusKind::nav, offset_rect_y(nav_cards_btn, eh), 3 });
			slots.push_back(FocusSlot{ FocusKind::nav, offset_rect_y(nav_menu_btn, eh), 4 });
			return slots;
		}

		std::size_t find_focus_slot(
			const std::vector<FocusSlot>& slots,
			FocusKind kind,
			std::size_t index = 0) noexcept
		{
			for (std::size_t i = 0; i < slots.size(); ++i)
			{
				if (slots[i].kind == kind && slots[i].index == index)
				{
					return i;
				}
			}
			return slots.empty() ? 0 : std::min(index, slots.size() - 1);
		}

		std::size_t clamped_page_vis_npcs(
			std::size_t roster_size,
			std::size_t page,
			std::size_t pages) noexcept
		{
			const std::size_t safe_page = (pages > 0)
				? std::min(page, pages - 1)
				: 0;
			const std::size_t page_start = safe_page * npcs_per_page;
			return (roster_size > page_start)
				? std::min(npcs_per_page, roster_size - page_start)
				: 0;
		}

		std::size_t remap_focus_index(
			const std::vector<FocusSlot>& new_slots,
			const FocusSlot& prev_focus,
			std::size_t new_vis_npcs) noexcept
		{
			if (new_slots.empty())
			{
				return 0;
			}
			switch (prev_focus.kind)
			{
			case FocusKind::npc:
				if (new_vis_npcs > 0)
				{
					return find_focus_slot(
						new_slots,
						FocusKind::npc,
						std::min(prev_focus.index, new_vis_npcs - 1));
				}
				return 0;
			case FocusKind::page_prev:
			case FocusKind::page_next:
				for (std::size_t i = 0; i < new_slots.size(); ++i)
				{
					if (new_slots[i].kind == prev_focus.kind &&
						new_slots[i].index == prev_focus.index)
					{
						return i;
					}
				}
				return (new_vis_npcs > 0)
					? find_focus_slot(new_slots, FocusKind::npc, 0)
					: 0;
			case FocusKind::cup:
			case FocusKind::prof:
			case FocusKind::decks:
			case FocusKind::free_pack:
			case FocusKind::nav:
				for (std::size_t i = 0; i < new_slots.size(); ++i)
				{
					if (new_slots[i].kind == prev_focus.kind &&
						new_slots[i].index == prev_focus.index)
					{
						return i;
					}
				}
				return 0;
			}
			return 0;
		}

		const char* nav_slot_label(std::size_t nav_i) noexcept
		{
			switch (nav_i)
			{
			case 0: return "Room";
			case 1: return "Decks";
			case 2: return "Shop";
			case 3: return "Cards";
			case 4: return "Menu";
			default: return "Navigation";
			}
		}

		void draw_secret_alert_pip(
			labrador::DrawList& list,
			const labrador::RenderResources& resources,
			labrador::FontHandle small_font,
			float x,
			float y,
			const PaletteColours& palette,
			float anim_time,
			bool reduce_motion)
		{
			const float bob = reduce_motion ? 0.0f : (std::sin(anim_time * 6.0f) * 1.5f);
			const bool flash = !reduce_motion && (std::sin(anim_time * 8.0f) > 0.0f);
			const labrador::Colour fill = flash ? palette.danger : palette.accent;
			const labrador::Colour border = flash ? palette.accent : palette.danger;
			const labrador::RectangleF pip(x, std::floor(y + bob), 12.0f, 12.0f);
			draw_panel(list, pip, border, fill, 1.0f);
			draw_centered_text(list, resources, small_font, pip, "!", contrasting_ink(fill));
		}

		std::string badge_unlock_toast(int required_badges)
		{
			return "Earn " + std::to_string(required_badges) +
				(required_badges == 1 ? " badge" : " badges") + " to unlock";
		}

		// Mirrors ClubOverworldState::npc_lock_reason(..., /*short_label=*/true).
		std::string npc_lock_reason(
			const world::CampaignSave& save,
			const world::PackData& pack,
			const world::ClubDef& club,
			const world::NpcDef& npc,
			bool club_unlocked)
		{
			if (!club_unlocked)
			{
				return badge_unlock_toast(club.required_badges);
			}

			for (const world::QuestDef& quest : pack.quests)
			{
				if (quest.unlocks_npc_id.empty() || quest.unlocks_npc_id != npc.id)
				{
					continue;
				}
				const bool done = std::find(
					save.completed_quest_ids.begin(),
					save.completed_quest_ids.end(),
					quest.id) != save.completed_quest_ids.end();
				if (!done)
				{
					const std::string& qname = quest.title.empty() ? quest.id : quest.title;
					return "Quest: " + qname;
				}
			}

			if (npc.unlock_condition.has_value() &&
				npc.unlock_condition->has_requirements() &&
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
					const int pct = (total > 0)
						? (world::collection_unique_owned(save, pack) * 100) / total
						: 0;
					if (pct < cond.min_collection_pct)
					{
						append_req(std::to_string(cond.min_collection_pct) + "% cards");
					}
				}
				if (!req.empty())
				{
					return "Req: " + req;
				}
			}

			return "Beat club regulars to unlock this duel";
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

		const std::vector<world::DeckEntry>& active_deck_sideboard(
			const world::CampaignSave& save) noexcept
		{
			if (save.active_deck_slot >= 0 &&
				static_cast<std::size_t>(save.active_deck_slot) < save.custom_decks.size())
			{
				return save.custom_decks[static_cast<std::size_t>(save.active_deck_slot)].sideboard;
			}
			static const std::vector<world::DeckEntry> empty;
			return empty;
		}
	}

	ClubHallState::ClubHallState(
		std::shared_ptr<GameSession> session,
		std::size_t initial_club_index,
		std::function<void(std::size_t)> on_club_changed)
		: session_(std::move(session)),
		  initial_club_index_(initial_club_index),
		  on_club_changed_(std::move(on_club_changed))
	{
	}

	void ClubHallState::init()
	{
		this->club_index_ = (!this->session_->pack.clubs.empty() &&
			this->initial_club_index_ < this->session_->pack.clubs.size())
				? this->initial_club_index_
				: 0;
		this->npc_page_ = 0;
		this->modal_npc_index_.reset();
		this->modal_rematch_mode_ = false;
		this->modal_focus_ = 0;
		this->focus_index_ = 0;
		this->modal_wrapped_greeting_.clear();
		this->modal_wrapped_large_text_ = large_text_mode();
		this->modal_wrapped_scale_ = this->camera_.scale;
		this->seen_reload_generation_ = this->session_->reload_generation();
		this->toast_text_.clear();
		this->toast_timer_ = 0.0f;
		this->pending_toast_text_.clear();
		this->pending_victory_screen_ = false;
		this->pending_return_to_title_ = false;
		this->session_->stop_rumble();
		this->sync_secret_unlocks(false);
		this->refresh_view();
		this->sync_pack_bounds(true);
		this->request_current_club_bgm();
		const std::vector<RosterEntry> roster = this->build_club_roster();
		const std::string club_name = (this->club_index_ < this->session_->pack.clubs.size())
			? this->session_->pack.clubs[this->club_index_].name
			: std::string("None");
		this->session_->announce_accessibility("Club Hall. Club: " + club_name, false);
		this->announce_current_focus(roster, false);
	}

	void ClubHallState::on_resume()
	{
		this->session_->stop_rumble();
		if (this->handle_pending_transitions())
		{
			return;
		}
		this->refresh_view();
		this->sync_secret_unlocks(true);
		this->sync_pack_bounds(true);
		if (!this->pending_toast_text_.empty())
		{
			this->show_toast(this->pending_toast_text_, 2.4f);
			this->pending_toast_text_.clear();
		}
		this->request_current_club_bgm();
	}

	void ClubHallState::on_activated()
	{
		if (this->session_ != nullptr)
		{
			this->session_->set_focus_muted(false);
		}
	}

	void ClubHallState::on_deactivated()
	{
		if (this->session_ != nullptr)
		{
			this->session_->set_focus_muted(true);
		}
	}

	void ClubHallState::sync_secret_unlocks(bool notify)
	{
		if (this->session_->enable_saves && !this->session_->has_existing_save)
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
			this->pending_toast_text_ = (unlocked.size() == 1)
				? "Secret challenger appeared!"
				: (std::to_string(unlocked.size()) + " secret challengers appeared!");
		}
	}

	void ClubHallState::refresh_view()
	{
		if (this->session_ == nullptr)
		{
			return;
		}
		const PortraitView view = this->session_->portrait_view();
		this->viewport_ = view.viewport;
		this->camera_ = view.camera;
		this->view_height_ = view.logical_h;
	}

	void ClubHallState::rewrap_modal_greeting(const std::vector<RosterEntry>& roster)
	{
		if (!this->modal_npc_index_.has_value() ||
			this->club_index_ >= this->session_->pack.clubs.size() ||
			*this->modal_npc_index_ >= roster.size())
		{
			this->modal_wrapped_greeting_.clear();
			return;
		}
		const labrador::RenderResources* resources =
			(this->session_->app != nullptr) ? this->session_->app->render_resources() : nullptr;
		if (resources == nullptr)
		{
			this->modal_wrapped_greeting_.clear();
			return;
		}
		const RosterEntry& entry = roster[*this->modal_npc_index_];
		std::string greeting = entry.resolved_greeting;
		if (!entry.is_rival && this->modal_rematch_mode_)
		{
			const auto& club = this->session_->pack.clubs[this->club_index_];
			if (entry.source_npc_index < club.npcs.size())
			{
				const auto& npc = club.npcs[entry.source_npc_index];
				const bool lost_last = (this->session_->get_last_lost_npc_id() == npc.id);
				const world::DialogueContext ctx = world::build_dialogue_context(
					this->session_->save,
					this->session_->pack,
					club.id,
					npc.id,
					true,
					lost_last);
				greeting = std::string(world::resolve_npc_greeting(npc, ctx));
			}
		}
		const bool large_txt = large_text_mode();
		const float cam_scale = this->camera_.scale;
		this->modal_wrapped_large_text_ = large_txt;
		this->modal_wrapped_scale_ = cam_scale;
		this->modal_wrapped_greeting_ = wrap_utf8_text(
			*resources,
			route_accessible_font(this->session_->mono_font),
			greeting,
			212.0f,
			cam_scale);
	}

	void ClubHallState::sync_pack_bounds(bool force_rewrap)
	{
		this->seen_reload_generation_ = this->session_->reload_generation();
		const auto& clubs = this->session_->pack.clubs;
		if (clubs.empty())
		{
			this->club_index_ = 0;
			this->npc_page_ = 0;
			this->modal_npc_index_.reset();
			this->modal_rematch_mode_ = false;
			this->modal_focus_ = 0;
			this->modal_wrapped_greeting_.clear();
		}
		else if (this->club_index_ >= clubs.size())
		{
			this->club_index_ = clubs.size() - 1;
			this->npc_page_ = 0;
			this->modal_npc_index_.reset();
			this->modal_rematch_mode_ = false;
			this->modal_focus_ = 0;
			this->modal_wrapped_greeting_.clear();
		}

		const std::vector<RosterEntry> roster = this->build_club_roster();
		const std::size_t pages = this->total_npc_pages(roster.size());
		if (this->npc_page_ >= pages)
		{
			this->npc_page_ = pages - 1;
		}

		if (this->modal_npc_index_.has_value())
		{
			if (this->club_index_ >= clubs.size() ||
				*this->modal_npc_index_ >= roster.size() ||
				!roster[*this->modal_npc_index_].unlocked)
			{
				this->modal_npc_index_.reset();
				this->modal_rematch_mode_ = false;
				this->modal_focus_ = 0;
				this->modal_wrapped_greeting_.clear();
			}
			else
			{
				const RosterEntry& entry = roster[*this->modal_npc_index_];
				const bool can_rematch = !entry.is_rival && entry.unlocked && entry.defeated &&
					role_or_deck_allows_rematch(entry.role, entry.has_rematch_deck);
				if (!can_rematch)
				{
					this->modal_rematch_mode_ = false;
					if (this->modal_focus_ == 2)
					{
						this->modal_focus_ = 0;
					}
				}
				if (force_rewrap ||
					this->modal_wrapped_large_text_ != large_text_mode() ||
					std::fabs(this->modal_wrapped_scale_ - this->camera_.scale) > 0.001f)
				{
					this->rewrap_modal_greeting(roster);
				}
			}
		}

		const std::size_t page_start = this->npc_page_ * npcs_per_page;
		const std::size_t vis_npcs = (roster.size() > page_start)
			? std::min(npcs_per_page, roster.size() - page_start)
			: 0;
		const bool has_free_pack = !this->session_->save.pending_bonus_boosters.empty();
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const std::vector<FocusSlot> slots =
			build_focus_slots(vis_npcs, has_free_pack, pages > 1, eh);
		if (!slots.empty() && this->focus_index_ >= slots.size())
		{
			this->focus_index_ = (vis_npcs > 0)
				? find_focus_slot(slots, FocusKind::npc, 0)
				: 0;
		}
	}

	void ClubHallState::announce_current_focus(
		const std::vector<RosterEntry>& roster,
		bool assertive) const
	{
		if (this->session_ == nullptr)
		{
			return;
		}
		const std::size_t pages = this->total_npc_pages(roster.size());
		const std::size_t clamped_page = (this->npc_page_ < pages) ? this->npc_page_ : 0;
		const std::size_t page_start = clamped_page * npcs_per_page;
		const std::size_t vis_npcs = (roster.size() > page_start)
			? std::min(npcs_per_page, roster.size() - page_start)
			: 0;
		const bool has_free_pack = !this->session_->save.pending_bonus_boosters.empty();
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const std::vector<FocusSlot> slots =
			build_focus_slots(vis_npcs, has_free_pack, pages > 1, eh);
		if (slots.empty())
		{
			return;
		}
		const FocusSlot& slot = slots[std::min(this->focus_index_, slots.size() - 1)];
		switch (slot.kind)
		{
		case FocusKind::cup:
			this->session_->announce_accessibility("Tournaments button", assertive);
			break;
		case FocusKind::prof:
			this->session_->announce_accessibility("Profile button", assertive);
			break;
		case FocusKind::decks:
		{
			const ActiveDeckStatus deck_status = this->active_deck_status();
			this->session_->announce_accessibility(
				"Active deck: " + deck_status.name + (deck_status.valid ? ", ready" : ", illegal"),
				assertive);
			break;
		}
		case FocusKind::free_pack:
		{
			const std::size_t count = this->session_->save.pending_bonus_boosters.size();
			this->session_->announce_accessibility(
				"Free bonus pack button, " + std::to_string(count) + " pending",
				assertive);
			break;
		}
		case FocusKind::npc:
		{
			const std::size_t r_idx = page_start + slot.index;
			if (r_idx < roster.size())
			{
				const RosterEntry& entry = roster[r_idx];
				const std::string status = entry.defeated
					? "beaten"
					: (entry.unlocked ? "ready to challenge" : "locked");
				this->session_->announce_accessibility(
					entry.name + ", " + role_label(entry.role) + ", " + status,
					assertive);
			}
			break;
		}
		case FocusKind::page_prev:
			this->session_->announce_accessibility(
				"Previous roster page, page " + std::to_string(clamped_page + 1) +
					" of " + std::to_string(pages),
				assertive);
			break;
		case FocusKind::page_next:
			this->session_->announce_accessibility(
				"Next roster page, page " + std::to_string(clamped_page + 1) +
					" of " + std::to_string(pages),
				assertive);
			break;
		case FocusKind::nav:
			this->session_->announce_accessibility(
				std::string("Navigation: ") + nav_slot_label(slot.index),
				assertive);
			break;
		}
	}

	void ClubHallState::announce_modal_focus(
		const std::vector<RosterEntry>& roster,
		bool assertive) const
	{
		if (this->session_ == nullptr || !this->modal_npc_index_.has_value() ||
			*this->modal_npc_index_ >= roster.size())
		{
			return;
		}
		const RosterEntry& entry = roster[*this->modal_npc_index_];
		const bool can_rematch = !entry.is_rival && entry.unlocked && entry.defeated &&
			role_or_deck_allows_rematch(entry.role, entry.has_rematch_deck);
		if (this->modal_focus_ == 2 && can_rematch)
		{
			this->session_->announce_accessibility(
				this->modal_rematch_mode_ ? "Focus: Rematch toggle on" : "Focus: Rematch toggle off",
				assertive);
		}
		else if (this->modal_focus_ == 0)
		{
			this->session_->announce_accessibility(
				(can_rematch && this->modal_rematch_mode_) ? "Focus: Rematch button" : "Focus: Duel button",
				assertive);
		}
		else
		{
			this->session_->announce_accessibility("Focus: Back button", assertive);
		}
	}

	void ClubHallState::request_current_club_bgm()
	{
		if (this->club_index_ < this->session_->pack.clubs.size())
		{
			const auto& club = this->session_->pack.clubs[this->club_index_];
			this->session_->audio.request_music(
				this->session_->assets.club_room_bgm(club),
				BgmTrack::club,
				this->session_->assets.club_room_bgm_stem(club));
		}
		else
		{
			this->session_->audio.request_bgm(BgmTrack::club);
		}
	}

	bool ClubHallState::handle_pending_transitions()
	{
		if (this->pending_return_to_title_)
		{
			this->pending_return_to_title_ = false;
			this->modal_npc_index_.reset();
			this->modal_rematch_mode_ = false;
			this->modal_wrapped_greeting_.clear();
			this->session_->stop_rumble();
			for (int d = this->context()->depth(); d > 1; --d)
			{
				this->context()->pop();
			}
			this->context()->transition_to(std::make_unique<TitleState>(this->session_));
			return true;
		}
		if (this->pending_victory_screen_)
		{
			this->pending_victory_screen_ = false;
			if (!this->session_->victory_shown_this_session)
			{
				this->session_->victory_shown_this_session = true;
				this->modal_npc_index_.reset();
				this->session_->stop_rumble();
				this->context()->push(std::make_unique<VictoryState>(this->session_));
				return true;
			}
		}
		return false;
	}

	ClubHallState::ActiveDeckStatus ClubHallState::active_deck_status() const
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

	std::vector<ClubHallState::RosterEntry> ClubHallState::build_club_roster() const
	{
		std::vector<RosterEntry> roster;
		const auto& pack = this->session_->pack;
		const auto& save = this->session_->save;
		if (this->club_index_ >= pack.clubs.size())
		{
			return roster;
		}
		const auto& club = pack.clubs[this->club_index_];
		const bool club_unlocked = world::is_club_unlocked(save, pack, club.id);

		roster.reserve(club.npcs.size() + 2);
		for (std::size_t i = 0; i < club.npcs.size(); ++i)
		{
			const auto& npc = club.npcs[i];
			if (!world::is_npc_visible(save, pack, club.id, npc.id))
			{
				continue;
			}
			const bool lost_last = (this->session_->get_last_lost_npc_id() == npc.id);
			const world::DialogueContext ctx =
				world::build_dialogue_context(save, pack, club.id, npc.id, false, lost_last);
			const bool is_secret = npc_has_secret_gate(npc);
			const bool unlocked = club_unlocked && world::is_npc_unlocked(save, pack, club.id, npc.id);
			const bool defeated = world::is_npc_defeated(save, npc.id);

			RosterEntry entry;
			entry.is_rival = false;
			entry.id = npc.id;
			entry.name = npc.name;
			entry.title = npc.title;
			entry.portrait = npc.portrait;
			entry.deck_id = std::string(world::effective_npc_deck_id(npc, false, save.master_league_tier));
			entry.reward_booster_id = npc.reward_booster_id;
			entry.duel_bgm = npc.duel_bgm;
			entry.victory_line = npc.victory_line;
			entry.defeat_line = npc.defeat_line;
			entry.reward_currency = world::effective_npc_reward(npc.reward_currency, false, save.master_league_tier);
			entry.role = npc.role;
			entry.ai_tier = world::effective_npc_ai_tier(
				this->club_index_, npc, false, save.casual_assist, save.master_league_tier);
			entry.source_npc_index = i;
			entry.unlocked = unlocked;
			entry.defeated = defeated;
			entry.has_rematch_deck = !npc.rematch_deck_id.empty();
			entry.is_secret = is_secret;
			entry.pulse_alert = is_secret && unlocked && !defeated;
			entry.resolved_greeting = std::string(world::resolve_npc_greeting(npc, ctx));
			if (!npc.ambient_lines.empty())
			{
				const std::uint64_t seed =
					static_cast<std::uint64_t>(std::max(0, save.wins) + std::max(0, save.losses) + i);
				entry.ambient_line = std::string(world::pick_npc_ambient_line(npc, seed));
			}
			roster.push_back(std::move(entry));
		}

		const auto active_rivals = world::active_rival_stages_in_club(save, pack, club.id);
		for (std::size_t ri = 0; ri < active_rivals.size(); ++ri)
		{
			const auto& [arc, stage] = active_rivals[ri];
			if (arc == nullptr || stage == nullptr)
			{
				continue;
			}
			bool defeated = false;
			bool lost_last = (this->session_->get_last_lost_npc_id() == arc->id);
			if (const auto it = save.rival_stage_progress.find(arc->id);
				it != save.rival_stage_progress.end())
			{
				defeated = it->second.highest_stage_won >= stage->stage_index;
				lost_last = lost_last || it->second.last_match_lost;
			}
			world::DialogueContext ctx =
				world::build_dialogue_context(save, pack, club.id, arc->id, defeated, lost_last);
			ctx.defeated_once = defeated;

			RosterEntry entry;
			entry.is_rival = true;
			entry.id = arc->id;
			entry.name = arc->name;
			entry.title = arc->title.empty()
				? ("Rival Stage " + std::to_string(stage->stage_index + 1))
				: (arc->title + " (St." + std::to_string(stage->stage_index + 1) + ")");
			entry.portrait = !arc->portrait.empty() ? arc->portrait : arc->id;
			entry.deck_id = stage->deck_id;
			entry.reward_booster_id = stage->reward_booster_id;
			entry.duel_bgm = stage->duel_bgm;
			entry.victory_line = stage->victory_line;
			entry.defeat_line = stage->defeat_line;
			entry.reward_currency = stage->reward_currency;
			entry.rival_stage_index = stage->stage_index;
			entry.role = world::NpcRole::rival;
			entry.ai_tier = stage->ai_tier;
			entry.source_npc_index = club.npcs.size() + ri;
			entry.unlocked = club_unlocked;
			entry.defeated = defeated;
			entry.resolved_greeting = std::string(world::resolve_rival_stage_greeting(*stage, ctx));
			roster.push_back(std::move(entry));
		}

		return roster;
	}

	std::size_t ClubHallState::total_npc_pages(std::size_t roster_count) const noexcept
	{
		if (roster_count == 0)
		{
			return 1;
		}
		return (roster_count + npcs_per_page - 1) / npcs_per_page;
	}

	void ClubHallState::show_toast(const std::string& text, float duration)
	{
		this->toast_text_ = text;
		this->toast_timer_ = duration;
		if (this->session_ != nullptr && !text.empty())
		{
			this->session_->announce_accessibility(text, false);
		}
	}

	void ClubHallState::cycle_club(int delta)
	{
		const auto& clubs = this->session_->pack.clubs;
		if (clubs.size() <= 1)
		{
			return;
		}
		const bool has_free_pack = !this->session_->save.pending_bonus_boosters.empty();
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const std::vector<RosterEntry> old_roster = this->build_club_roster();
		const std::size_t old_pages = this->total_npc_pages(old_roster.size());
		const std::size_t old_vis_npcs =
			clamped_page_vis_npcs(old_roster.size(), this->npc_page_, old_pages);
		const std::vector<FocusSlot> old_slots =
			build_focus_slots(old_vis_npcs, has_free_pack, old_pages > 1, eh);
		const std::size_t old_focus = (!old_slots.empty() && this->focus_index_ < old_slots.size())
			? this->focus_index_
			: ((old_vis_npcs > 0) ? find_focus_slot(old_slots, FocusKind::npc, 0) : 0);
		const FocusSlot prev_focus = old_slots.empty() ? FocusSlot{} : old_slots[old_focus];

		const int count = static_cast<int>(clubs.size());
		int next = (static_cast<int>(this->club_index_) + delta) % count;
		if (next < 0) next += count;
		this->club_index_ = static_cast<std::size_t>(next);
		this->npc_page_ = 0;
		this->modal_npc_index_.reset();
		this->modal_rematch_mode_ = false;
		this->modal_wrapped_greeting_.clear();

		const std::vector<RosterEntry> new_roster = this->build_club_roster();
		const std::size_t new_pages = this->total_npc_pages(new_roster.size());
		const std::size_t new_vis_npcs =
			clamped_page_vis_npcs(new_roster.size(), this->npc_page_, new_pages);
		const std::vector<FocusSlot> new_slots =
			build_focus_slots(new_vis_npcs, has_free_pack, new_pages > 1, eh);
		this->focus_index_ = remap_focus_index(new_slots, prev_focus, new_vis_npcs);

		if (this->on_club_changed_)
		{
			this->on_club_changed_(this->club_index_);
		}
		this->request_current_club_bgm();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		const auto& club = clubs[this->club_index_];
		const bool unlocked = world::is_club_unlocked(this->session_->save, this->session_->pack, club.id);
		this->session_->announce_accessibility(
			"Club: " + club.name + (unlocked ? "" : ", locked"),
			false);
	}

	void ClubHallState::warp_to_current_room()
	{
		if (this->on_club_changed_)
		{
			this->on_club_changed_(this->club_index_);
		}
		this->session_->stop_rumble();
		this->session_->audio.play_sfx(SfxId::door_step, 0.7f);
		this->context()->pop();
	}

	void ClubHallState::change_npc_page(int delta)
	{
		const std::vector<RosterEntry> roster = this->build_club_roster();
		const std::size_t pages = this->total_npc_pages(roster.size());
		if (pages <= 1)
		{
			return;
		}
		const bool has_free_pack = !this->session_->save.pending_bonus_boosters.empty();
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const std::size_t old_page = std::min(this->npc_page_, pages - 1);
		const std::size_t old_vis_npcs =
			clamped_page_vis_npcs(roster.size(), old_page, pages);
		const std::vector<FocusSlot> old_slots =
			build_focus_slots(old_vis_npcs, has_free_pack, true, eh);
		const std::size_t old_focus = (!old_slots.empty() && this->focus_index_ < old_slots.size())
			? this->focus_index_
			: ((old_vis_npcs > 0) ? find_focus_slot(old_slots, FocusKind::npc, 0) : 0);
		const FocusSlot prev_focus = old_slots.empty() ? FocusSlot{} : old_slots[old_focus];

		const int count = static_cast<int>(pages);
		int next = (static_cast<int>(old_page) + delta) % count;
		if (next < 0) next += count;
		this->npc_page_ = static_cast<std::size_t>(next);

		const std::size_t new_vis_npcs =
			clamped_page_vis_npcs(roster.size(), this->npc_page_, pages);
		const std::vector<FocusSlot> new_slots =
			build_focus_slots(new_vis_npcs, has_free_pack, true, eh);
		this->focus_index_ = remap_focus_index(new_slots, prev_focus, new_vis_npcs);

		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->session_->announce_accessibility(
			"Page " + std::to_string(this->npc_page_ + 1) + " of " + std::to_string(pages),
			false);
	}

	void ClubHallState::open_npc_modal(std::size_t roster_index)
	{
		const std::vector<RosterEntry> roster = this->build_club_roster();
		if (roster_index >= roster.size())
		{
			return;
		}
		this->modal_npc_index_ = roster_index;
		this->modal_rematch_mode_ = false;
		this->modal_focus_ = 0;
		this->rewrap_modal_greeting(roster);
		this->session_->audio.play_sfx(SfxId::ui_tap);
		const RosterEntry& entry = roster[roster_index];
		const std::string status = entry.defeated ? "beaten" : "ready";
		this->session_->announce_accessibility(
			entry.name + ", " + entry.title + ", " + status + ". " +
				entry.resolved_greeting + " Focus: Duel button.",
			true);
	}

	void ClubHallState::launch_selected_duel()
	{
		if (!this->modal_npc_index_.has_value() ||
			this->club_index_ >= this->session_->pack.clubs.size())
		{
			return;
		}
		const std::vector<RosterEntry> roster = this->build_club_roster();
		if (*this->modal_npc_index_ >= roster.size())
		{
			this->modal_npc_index_.reset();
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
		const rules::ModifierFlags effective_mods =
			world::effective_club_modifiers(club, master_tier);
		if (!effective_mods.empty())
		{
			const world::ModifierLegalityResult mod_check = world::validate_deck_for_modifiers(
				active_deck_entries(this->session_->save, this->session_->pack),
				active_deck_sideboard(this->session_->save),
				this->session_->pack,
				effective_mods);
			if (!mod_check.legal)
			{
				const std::string mod_label = world::format_modifiers_label(effective_mods);
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->show_toast("Deck illegal for " + mod_label + "!", 2.4f);
				return;
			}
		}

		const RosterEntry entry = roster[*this->modal_npc_index_];
		if (!entry.unlocked)
		{
			this->modal_npc_index_.reset();
			this->modal_rematch_mode_ = false;
			this->modal_wrapped_greeting_.clear();
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}
		world::NpcDef npc;
		bool rematch_mode = false;
		if (!entry.is_rival && entry.source_npc_index < club.npcs.size())
		{
			npc = club.npcs[entry.source_npc_index];
			rematch_mode = this->modal_rematch_mode_ &&
				entry.unlocked &&
				entry.defeated &&
				role_or_deck_allows_rematch(npc.role, !npc.rematch_deck_id.empty());
			npc.deck_id = std::string(world::effective_npc_deck_id(npc, rematch_mode, master_tier));
		}
		else
		{
			npc.id = entry.id;
			npc.name = entry.name;
			npc.title = entry.title;
			npc.deck_id = entry.deck_id;
			npc.greeting = entry.resolved_greeting;
			npc.reward_currency = entry.reward_currency;
			npc.role = entry.role;
			npc.portrait = entry.portrait;
			npc.reward_booster_id = entry.reward_booster_id;
			npc.victory_line = entry.victory_line;
			npc.defeat_line = entry.defeat_line;
			npc.ai_tier = entry.ai_tier;
			npc.duel_bgm = entry.duel_bgm;
		}

		const std::string club_id = club.id;
		const std::string opp_id = entry.id;
		const bool is_rival = entry.is_rival;
		const bool is_secret = entry.is_secret;
		const rules::AiDifficulty ai_tier = world::effective_npc_ai_tier(
			this->club_index_, npc, rematch_mode, this->session_->save.casual_assist, master_tier);
		const bool boss_bgm =
			rematch_mode || npc.role == world::NpcRole::champion || is_rival || is_secret;
		this->modal_npc_index_.reset();
		this->modal_rematch_mode_ = false;

		const std::uint64_t seed = this->session_->next_rng_seed();
		this->session_->stop_rumble();
		this->session_->audio.play_sfx(SfxId::ui_tap);

		auto duel = std::make_unique<DuelState>(
			this->session_,
			club_id,
			npc,
			seed,
			DuelState::MatchCompleteCallback{},
			false,
			ai_tier,
			boss_bgm,
			rematch_mode);
		duel->set_match_complete_with_telemetry_callback(
			[this, club_id, opp_id, is_rival, is_secret, rematch_mode](
				int outcome,
				const world::DuelTelemetry& tel) -> world::DuelRewardSummary
			{
				const world::DuelRewardSummary reward = is_rival
					? world::apply_rival_duel_result(
						this->session_->save,
						this->session_->pack,
						opp_id,
						outcome,
						tel)
					: world::apply_duel_result(
						this->session_->save,
						this->session_->pack,
						club_id,
						opp_id,
						outcome,
						rematch_mode,
						tel);
				const std::vector<std::string> newly_unlocked =
					world::refresh_unlocked_secret_npcs(this->session_->save, this->session_->pack);
				this->session_->persist_save();
				if (reward.champion_defeated_now &&
					!this->session_->victory_shown_this_session)
				{
					this->pending_victory_screen_ = true;
				}
				else if (!newly_unlocked.empty())
				{
					this->pending_toast_text_ = (newly_unlocked.size() == 1)
						? "Secret challenger appeared!"
						: (std::to_string(newly_unlocked.size()) + " secret challengers appeared!");
				}
				else if (is_secret && reward.first_npc_win)
				{
					this->pending_toast_text_ = "Secret challenger defeated!";
				}
				return reward;
			});
		duel->set_modifiers(effective_mods);
		duel->set_rule_overrides(npc.rule_overrides);
		this->context()->push(std::move(duel));
	}

	void ClubHallState::open_bonus_booster()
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
			this->session_->announce_accessibility("Bonus booster unavailable, opening shop", false);
			this->context()->push(std::make_unique<ShopState>(this->session_));
			return;
		}
		pending.erase(pending.begin());
		this->session_->persist_save();
		this->session_->stop_rumble();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->session_->announce_accessibility("Opening bonus booster pack", false);
		this->context()->push(
			std::make_unique<BoosterOpenState>(this->session_, std::move(*result)));
	}

	void ClubHallState::update(float dt)
	{
		this->session_->poll_audio(dt);
		this->anim_time_ += dt;
		if (this->toast_timer_ > 0.0f)
		{
			this->toast_timer_ = std::max(0.0f, this->toast_timer_ - dt);
		}

		if (this->handle_pending_transitions())
		{
			return;
		}

		if (this->session_->reload_generation() != this->seen_reload_generation_)
		{
			this->refresh_view();
			this->sync_pack_bounds(true);
			this->request_current_club_bgm();
		}

		const PointerSnapshot ptr = this->pointer_.update(
			dt,
			*this->session_->app->mouse(),
			*this->session_->app->touch(),
			this->camera_,
			this->viewport_);
		const bool tap_rel = effective_tap_released(ptr, this->session_->save.tap_only_mode);
		const bool pointer_active = ptr.pressed || ptr.held || ptr.released;
		const UiInputSnapshot ui = this->session_->poll_ui_input(dt, pointer_active);

		if (ui.is_pressed(UiNavAction::cancel))
		{
			if (this->modal_npc_index_.has_value())
			{
				this->modal_npc_index_.reset();
				this->modal_rematch_mode_ = false;
				this->modal_focus_ = 0;
				this->modal_wrapped_greeting_.clear();
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->session_->announce_accessibility("Challenge dialog closed", false);
			}
			else
			{
				this->session_->stop_rumble();
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->context()->pop();
			}
			return;
		}

		if (this->modal_npc_index_.has_value())
		{
			const std::vector<RosterEntry> roster = this->build_club_roster();
			const bool valid_modal =
				this->club_index_ < this->session_->pack.clubs.size() &&
				*this->modal_npc_index_ < roster.size() &&
				roster[*this->modal_npc_index_].unlocked;
			if (!valid_modal)
			{
				this->modal_npc_index_.reset();
				this->modal_rematch_mode_ = false;
				this->modal_focus_ = 0;
				this->modal_wrapped_greeting_.clear();
				return;
			}
			if (this->modal_wrapped_large_text_ != large_text_mode() ||
				std::fabs(this->modal_wrapped_scale_ - this->camera_.scale) > 0.001f)
			{
				this->rewrap_modal_greeting(roster);
			}
			const RosterEntry& modal_entry = roster[*this->modal_npc_index_];
			const bool can_rematch =
				!modal_entry.is_rival &&
				modal_entry.unlocked &&
				modal_entry.defeated &&
				role_or_deck_allows_rematch(modal_entry.role, modal_entry.has_rematch_deck);
			if (!can_rematch)
			{
				if (this->modal_focus_ == 2)
				{
					this->modal_focus_ = 0;
				}
				if (this->modal_rematch_mode_)
				{
					this->modal_rematch_mode_ = false;
					this->rewrap_modal_greeting(roster);
				}
			}

			auto toggle_rematch = [&]()
			{
				const auto& club = this->session_->pack.clubs[this->club_index_];
				if (modal_entry.source_npc_index >= club.npcs.size())
				{
					return;
				}
				this->modal_rematch_mode_ = !this->modal_rematch_mode_;
				this->rewrap_modal_greeting(roster);
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->session_->announce_accessibility(
					this->modal_rematch_mode_ ? "Rematch mode on" : "Rematch mode off",
					false);
			};

			if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right))
			{
				this->modal_focus_ = (this->modal_focus_ == 0) ? 1 : 0;
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				this->announce_modal_focus(roster, false);
				return;
			}
			if (ui.is_pressed(UiNavAction::up) || ui.is_pressed(UiNavAction::down))
			{
				if (can_rematch)
				{
					this->modal_focus_ = (this->modal_focus_ == 2) ? 0 : 2;
				}
				else
				{
					this->modal_focus_ = (this->modal_focus_ == 0) ? 1 : 0;
				}
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				this->announce_modal_focus(roster, false);
				return;
			}
			if (ui.is_pressed(UiNavAction::alt_x) && can_rematch)
			{
				toggle_rematch();
				return;
			}
			if (ui.is_pressed(UiNavAction::confirm))
			{
				if (this->modal_focus_ == 2 && can_rematch)
				{
					toggle_rematch();
				}
				else if (this->modal_focus_ == 0)
				{
					this->launch_selected_duel();
				}
				else
				{
					this->modal_npc_index_.reset();
					this->modal_rematch_mode_ = false;
					this->modal_focus_ = 0;
					this->modal_wrapped_greeting_.clear();
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->session_->announce_accessibility("Challenge dialog closed", false);
				}
				return;
			}
			if (!tap_rel)
			{
				return;
			}
			if (can_rematch && contains(modal_rematch_btn, ptr.pos))
			{
				toggle_rematch();
			}
			else if (contains(modal_duel_btn, ptr.pos))
			{
				this->launch_selected_duel();
			}
			else if (contains(modal_back_btn, ptr.pos) || !contains(modal_panel_rect, ptr.pos))
			{
				this->modal_npc_index_.reset();
				this->modal_rematch_mode_ = false;
				this->modal_focus_ = 0;
				this->modal_wrapped_greeting_.clear();
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->session_->announce_accessibility("Challenge dialog closed", false);
			}
			return;
		}

		// LB / RB cycles clubs cleanly.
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

		const std::vector<RosterEntry> roster = this->build_club_roster();
		const std::size_t pages = this->total_npc_pages(roster.size());
		if (this->npc_page_ >= pages)
		{
			this->npc_page_ = pages - 1;
		}

		// Mouse wheel paging across roster pages (or club switching when single-page).
		if (std::abs(ptr.wheel_delta) > 0.001f)
		{
			const int step = ptr.wheel_delta > 0.0f ? -1 : 1;
			if (pages > 1)
			{
				this->change_npc_page(step);
			}
			else if (this->session_->pack.clubs.size() > 1)
			{
				this->cycle_club(step);
			}
			return;
		}

		const std::size_t page_start = this->npc_page_ * npcs_per_page;
		const std::size_t vis_npcs = (roster.size() > page_start)
			? std::min(npcs_per_page, roster.size() - page_start)
			: 0;
		const bool has_free_pack = !this->session_->save.pending_bonus_boosters.empty();
		const bool has_pager = pages > 1;
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const std::vector<FocusSlot> slots =
			build_focus_slots(vis_npcs, has_free_pack, has_pager, eh);
		if (this->focus_index_ >= slots.size())
		{
			this->focus_index_ = (vis_npcs > 0)
				? find_focus_slot(slots, FocusKind::npc, 0)
				: 0;
		}
		const FocusSlot focused = slots[this->focus_index_];

		if (ui.is_pressed(UiNavAction::up))
		{
			this->focus_index_ = (this->focus_index_ + slots.size() - 1) % slots.size();
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			this->announce_current_focus(roster, false);
			return;
		}
		if (ui.is_pressed(UiNavAction::down))
		{
			this->focus_index_ = (this->focus_index_ + 1) % slots.size();
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			this->announce_current_focus(roster, false);
			return;
		}
		if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right))
		{
			const int lr = ui.is_pressed(UiNavAction::right) ? 1 : -1;
			if (focused.kind == FocusKind::nav)
			{
				const std::size_t next_nav =
					static_cast<std::size_t>((static_cast<int>(focused.index) + lr + 5) % 5);
				this->focus_index_ = find_focus_slot(slots, FocusKind::nav, next_nav);
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				this->announce_current_focus(roster, false);
				return;
			}
			if (focused.kind == FocusKind::page_prev || focused.kind == FocusKind::page_next)
			{
				const FocusKind next_kind =
					(focused.kind == FocusKind::page_prev) ? FocusKind::page_next : FocusKind::page_prev;
				this->focus_index_ = find_focus_slot(slots, next_kind, 0);
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				this->announce_current_focus(roster, false);
				return;
			}
			if (has_free_pack &&
				(focused.kind == FocusKind::decks || focused.kind == FocusKind::free_pack))
			{
				const FocusKind next_kind =
					(focused.kind == FocusKind::decks) ? FocusKind::free_pack : FocusKind::decks;
				this->focus_index_ = find_focus_slot(slots, next_kind, 0);
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				this->announce_current_focus(roster, false);
				return;
			}
			this->cycle_club(lr);
			return;
		}
		if (ui.is_pressed(UiNavAction::alt_y))
		{
			this->warp_to_current_room();
			return;
		}
		if (ui.is_pressed(UiNavAction::confirm))
		{
			switch (focused.kind)
			{
			case FocusKind::cup:
				this->session_->stop_rumble();
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->context()->push(std::make_unique<TournamentState>(this->session_));
				break;
			case FocusKind::prof:
				this->session_->stop_rumble();
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->context()->push(std::make_unique<ProfileState>(this->session_));
				break;
			case FocusKind::decks:
				this->session_->stop_rumble();
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->context()->push(std::make_unique<DeckBuilderState>(this->session_));
				break;
			case FocusKind::free_pack:
				this->open_bonus_booster();
				break;
			case FocusKind::npc:
				if (this->club_index_ < this->session_->pack.clubs.size())
				{
					const auto& club = this->session_->pack.clubs[this->club_index_];
					const std::size_t r_idx = page_start + focused.index;
					if (r_idx < roster.size())
					{
						const bool club_unlocked =
							world::is_club_unlocked(this->session_->save, this->session_->pack, club.id);
						if (!club_unlocked || !roster[r_idx].unlocked)
						{
							this->session_->audio.play_sfx(SfxId::ui_back);
							const RosterEntry& entry = roster[r_idx];
							const std::string reason =
								(!entry.is_rival && entry.source_npc_index < club.npcs.size())
									? npc_lock_reason(
										this->session_->save,
										this->session_->pack,
										club,
										club.npcs[entry.source_npc_index],
										club_unlocked)
									: (club_unlocked
										? std::string("Beat club regulars to unlock this duel")
										: badge_unlock_toast(club.required_badges));
							this->show_toast(reason);
						}
						else
						{
							this->open_npc_modal(r_idx);
						}
					}
				}
				break;
			case FocusKind::page_prev:
			case FocusKind::page_next:
				this->change_npc_page(focused.kind == FocusKind::page_prev ? -1 : 1);
				break;
			case FocusKind::nav:
				this->session_->stop_rumble();
				if (focused.index == 0)
				{
					this->warp_to_current_room();
				}
				else if (focused.index == 1)
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->context()->push(std::make_unique<DeckBuilderState>(this->session_));
				}
				else if (focused.index == 2)
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->context()->push(std::make_unique<ShopState>(this->session_));
				}
				else if (focused.index == 3)
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->context()->push(std::make_unique<CardGalleryState>(this->session_));
				}
				else if (focused.index == 4)
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->context()->push(std::make_unique<SettingsState>(
						this->session_,
						true,
						[this]() { this->pending_return_to_title_ = true; }));
				}
				break;
			}
			return;
		}

		if (!tap_rel)
		{
			return;
		}

		if (contains(cup_btn_rect, ptr.pos))
		{
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->context()->push(std::make_unique<TournamentState>(this->session_));
			return;
		}
		if (contains(prof_btn_rect, ptr.pos))
		{
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->context()->push(std::make_unique<ProfileState>(this->session_));
			return;
		}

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

		if (contains(club_prev_btn, ptr.pos))
		{
			this->cycle_club(-1);
			return;
		}
		if (contains(club_next_btn, ptr.pos))
		{
			this->cycle_club(1);
			return;
		}
		if (contains(club_room_btn, ptr.pos))
		{
			this->warp_to_current_room();
			return;
		}

		if (pages > 1)
		{
			if (contains(offset_rect_y(page_prev_btn, eh), ptr.pos))
			{
				this->change_npc_page(-1);
				return;
			}
			if (contains(offset_rect_y(page_next_btn, eh), ptr.pos))
			{
				this->change_npc_page(1);
				return;
			}
		}

		if (contains(offset_rect_y(nav_hall_btn, eh), ptr.pos))
		{
			this->warp_to_current_room();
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

		if (this->club_index_ < this->session_->pack.clubs.size())
		{
			const auto& club = this->session_->pack.clubs[this->club_index_];
			const bool club_unlocked =
				world::is_club_unlocked(this->session_->save, this->session_->pack, club.id);
			for (std::size_t slot = 0; slot < npcs_per_page; ++slot)
			{
				const std::size_t idx = page_start + slot;
				if (idx >= roster.size()) break;
				if (!contains(npc_card_rect(slot), ptr.pos)) continue;

				if (!club_unlocked || !roster[idx].unlocked)
				{
					this->session_->audio.play_sfx(SfxId::ui_back);
					const RosterEntry& entry = roster[idx];
					const std::string reason =
						(!entry.is_rival && entry.source_npc_index < club.npcs.size())
							? npc_lock_reason(
								this->session_->save,
								this->session_->pack,
								club,
								club.npcs[entry.source_npc_index],
								club_unlocked)
							: (club_unlocked
								? std::string("Beat club regulars to unlock this duel")
								: badge_unlock_toast(club.required_badges));
					this->show_toast(reason);
					return;
				}
				this->open_npc_modal(idx);
				return;
			}
		}
	}

	void ClubHallState::on_window_size_changed(int width, int height)
	{
		if (this->session_ != nullptr)
		{
			this->session_->on_window_size_changed(width, height);
		}
		this->refresh_view();
	}

	void ClubHallState::draw(labrador::Renderer& renderer) const
	{
		renderer.set_view_count(1);
		labrador::DrawList list = renderer.view(0);
		if (!list.valid())
		{
			return;
		}

		const labrador::RenderResources& resources = *this->session_->app->render_resources();
		const PaletteColours palette = this->session_->effective_palette();
		const world::PackData& pack = this->session_->pack;
		const world::CampaignSave& save = this->session_->save;
		const labrador::FontHandle title_font = this->session_->title_font;
		const labrador::FontHandle mono_font = this->session_->mono_font;
		const labrador::FontHandle small_font = this->session_->small_font;

		list.set_viewport(this->viewport_);
		list.set_camera(this->camera_);
		list.set_filter(labrador::TextureFilter::point);

		const float eh = std::max(0.0f, this->view_height_ - logical_height);

		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
			palette.bg);

		// Top Header (y=4..68)
		const labrador::Colour header_border =
			save.champion_defeated ? palette.accent : palette.border;
		draw_panel(list, header_rect, header_border, palette.panel, 2.0f);
		draw_ui_text(list, title_font, "MANACLUB",
			labrador::Vector2F(16.0f, 7.0f), palette.accent);
		draw_button(list, resources, small_font, cup_btn_rect, "CUP", palette, true, false, true);
		draw_button(list, resources, small_font, prof_btn_rect, "PROF", palette);

		const std::string record =
			std::to_string(save.wins) + "W-" + std::to_string(save.losses) + "L";
		const labrador::Vector2F record_size = resources.measure_text(small_font, record);
		draw_ui_text(list, small_font, record,
			labrador::Vector2F(std::floor(274.0f - record_size.x), 12.0f),
			palette.text_muted);

		draw_player_avatar_chip(
			list, resources, small_font, &this->session_->assets,
			pack, save, player_avatar_rect, palette);

		draw_ui_text(list, small_font,
			truncate_text(resources, small_font, pack.display_name, 108.0f),
			labrador::Vector2F(44.0f, 29.0f), palette.text);

		const std::string currency_text =
			std::to_string(save.currency) + " " + pack.currency_name;
		draw_ui_text(list, small_font,
			truncate_text(resources, small_font, currency_text, 108.0f),
			labrador::Vector2F(44.0f, 45.0f), palette.success);

		const std::string badge_summary = (save.master_league_tier > 0)
			? ("MASTER T" + std::to_string(save.master_league_tier))
			: (save.champion_defeated
				? "CROWNED"
				: (std::to_string(save.earned_badge_club_ids.size()) + "/" +
					std::to_string(pack.clubs.size()) + " BADGES"));
		const labrador::Vector2F badge_label_size =
			resources.measure_text(small_font, badge_summary);
		draw_ui_text(list, small_font, badge_summary,
			labrador::Vector2F(std::floor(272.0f - badge_label_size.x), 27.0f),
			save.champion_defeated ? palette.accent : palette.text_muted);

		if (!pack.clubs.empty())
		{
			const std::size_t max_visible = 10;
			const std::size_t count = std::min(pack.clubs.size(), max_visible);
			const float max_strip_w = 116.0f;
			const float gap = (count > 6) ? 2.0f : 3.0f;
			const float raw_size =
				(max_strip_w - gap * static_cast<float>(count - 1)) /
				static_cast<float>(count);
			const float box_size = std::clamp(std::floor(raw_size), 10.0f, 19.0f);
			const float total_w =
				box_size * static_cast<float>(count) + gap * static_cast<float>(count - 1);
			const float start_x = 272.0f - total_w;
			const float box_y = 41.0f + std::floor((20.0f - box_size) * 0.5f);

			for (std::size_t i = 0; i < count; ++i)
			{
				const auto& c = pack.clubs[i];
				const bool earned = world::has_club_badge(save, c.id);
				const bool unlocked = world::is_club_unlocked(save, pack, c.id);
				const labrador::RectangleF rect(
					start_x + static_cast<float>(i) * (box_size + gap),
					box_y,
					box_size,
					box_size);
				draw_badge_box(list, resources, small_font, &this->session_->assets,
					c.badge_art, rect, palette, earned, !unlocked);
			}
		}

		// Active Deck & Bonus Booster strip (y=70..108)
		const bool has_free_pack = !save.pending_bonus_boosters.empty();
		const labrador::RectangleF deck_rect =
			has_free_pack ? deck_strip_short_rect : deck_strip_full_rect;
		const ActiveDeckStatus deck_status = this->active_deck_status();
		draw_panel(list, deck_rect,
			deck_status.valid ? palette.border : palette.danger,
			palette.panel, 1.5f);

		const std::string deck_line = "Deck: " + deck_status.name;
		draw_ui_text(list, mono_font,
			truncate_text(resources, mono_font, deck_line, deck_rect.width - 26.0f),
			labrador::Vector2F(deck_rect.x + 8.0f, deck_rect.y + 5.0f),
			palette.text);

		const labrador::Colour dot_colour =
			deck_status.valid ? palette.success : palette.danger;
		list.draw_rect(
			labrador::RectangleF(deck_rect.x + 8.0f, deck_rect.y + 24.0f, 6.0f, 6.0f),
			dot_colour);
		const std::string status_line = deck_status.valid
			? ("READY (" + std::to_string(deck_status.card_count) + " cards)")
			: ("ILLEGAL (" + std::to_string(deck_status.card_count) + ") - TAP TO FIX");
		draw_ui_text(list, small_font,
			truncate_text(resources, small_font, status_line, deck_rect.width - 36.0f),
			labrador::Vector2F(deck_rect.x + 18.0f, deck_rect.y + 21.0f),
			dot_colour);
		draw_centered_text(list, resources, mono_font,
			labrador::RectangleF(deck_rect.x + deck_rect.width - 16.0f, deck_rect.y, 14.0f, deck_rect.height),
			">", deck_status.valid ? palette.text_muted : palette.danger);

		if (has_free_pack)
		{
			const float pulse = save.reduce_motion
				? 0.5f
				: (0.5f + 0.5f * std::sin(this->anim_time_ * 5.0f));
			const labrador::RectangleF glow_rect(
				free_pack_btn.x - 2.0f,
				free_pack_btn.y - 2.0f,
				free_pack_btn.width + 4.0f,
				free_pack_btn.height + 4.0f);
			list.draw_rect(glow_rect, palette.accent.premultiplied(0.30f + 0.45f * pulse));
			const std::string pack_label = (save.pending_bonus_boosters.size() > 1)
				? ("FREE x" + std::to_string(save.pending_bonus_boosters.size()) + "!")
				: "FREE PACK!";
			draw_button(list, resources, small_font, free_pack_btn,
				pack_label, palette, true, false, true);
		}

		const std::vector<RosterEntry> roster = this->build_club_roster();
		const std::size_t pages = this->total_npc_pages(roster.size());
		const std::size_t page_start = (this->npc_page_ < pages ? this->npc_page_ : 0) * npcs_per_page;

		// Club Selector (y=112..150)
		if (this->club_index_ < pack.clubs.size())
		{
			const auto& club = pack.clubs[this->club_index_];
			const bool unlocked = world::is_club_unlocked(save, pack, club.id);
			const bool has_badge = world::has_club_badge(save, club.id);

			labrador::Colour club_border = palette.border;
			labrador::Colour club_fill = palette.panel_alt;
			if (!unlocked)
			{
				club_border = palette.panel_alt;
				club_fill = palette.bg;
			}
			else if (!save.high_contrast &&
				club.room.has_value() && !club.room->theme_hex.empty())
			{
				if (const auto custom_theme = labrador::colour_from_hex(club.room->theme_hex);
					custom_theme.has_value())
				{
					club_border = *custom_theme;
				}
			}
			else if (club.is_champion)
			{
				club_border = palette.accent;
				club_fill = palette.panel;
			}
			else if (has_badge)
			{
				club_border = palette.success;
			}

			draw_panel(list, club_panel_rect, club_border, club_fill, 1.5f);
			draw_button(list, resources, mono_font, club_prev_btn, "<",
				palette, pack.clubs.size() > 1);
			draw_button(list, resources, mono_font, club_next_btn, ">",
				palette, pack.clubs.size() > 1);

			draw_badge_box(list, resources, small_font, &this->session_->assets,
				club.badge_art, labrador::RectangleF(43.0f, 119.0f, 24.0f, 24.0f),
				palette, has_badge, !unlocked);

			const labrador::Colour name_colour = !unlocked
				? palette.text_muted
				: (club.is_champion
					? palette.accent
					: (has_badge ? palette.success : palette.text));
			const rules::ModifierFlags effective_mods =
				world::effective_club_modifiers(club, save.master_league_tier);
			const bool has_ng_plus = save.master_league_tier > 0 &&
				world::has_ng_plus_badge(save, club.id);
			const bool has_club_mod = !effective_mods.empty();
			const float club_name_max_w = has_club_mod ? 130.0f : 132.0f;
			draw_ui_text(list, mono_font,
				truncate_text(resources, mono_font, club.name, club_name_max_w),
				labrador::Vector2F(72.0f, 116.0f), name_colour);
			if (has_club_mod)
			{
				const std::string mod_short = world::format_modifiers_short(effective_mods);
				const labrador::RectangleF mod_pill(206.0f, 116.0f, 40.0f, 14.0f);
				draw_panel(list, mod_pill, unlocked ? palette.accent : palette.border,
					unlocked ? palette.panel : palette.bg, 1.0f);
				draw_centered_text(list, resources, small_font, mod_pill,
					truncate_text(resources, small_font, mod_short, mod_pill.width - 4.0f),
					unlocked ? palette.accent : palette.text_muted);
			}
			draw_button(list, resources, small_font, club_room_btn, "ROOM", palette, true, false, false);

			if (!unlocked)
			{
				const std::string lock_label =
					"LOCKED (" + std::to_string(club.required_badges) + " bdg)";
				draw_ui_text(list, small_font,
					truncate_text(resources, small_font, lock_label, 128.0f),
					labrador::Vector2F(72.0f, 132.0f), palette.accent);
			}
			else if (has_ng_plus)
			{
				const labrador::RectangleF pill(72.0f, 132.0f, 40.0f, 13.0f);
				list.draw_rect(pill, palette.accent);
				draw_centered_text(list, resources, small_font, pill, "NG+",
					contrasting_ink(palette.accent));
				draw_ui_text(list, small_font,
					truncate_text(resources, small_font, club.badge_name, 86.0f),
					labrador::Vector2F(116.0f, 132.0f), palette.accent);
			}
			else if (has_badge)
			{
				const labrador::RectangleF pill(72.0f, 132.0f, 40.0f, 13.0f);
				list.draw_rect(pill, palette.success);
				draw_centered_text(list, resources, small_font, pill, "BADGE",
					contrasting_ink(palette.success));
				draw_ui_text(list, small_font,
					truncate_text(resources, small_font, club.badge_name, 86.0f),
					labrador::Vector2F(116.0f, 132.0f), palette.success);
			}
			else if (club.is_champion)
			{
				draw_ui_text(list, small_font, "CHAMPION CLUB",
					labrador::Vector2F(72.0f, 132.0f), palette.accent);
			}
			else
			{
				draw_ui_text(list, small_font,
					truncate_text(resources, small_font, "Badge: " + club.badge_name, 128.0f),
					labrador::Vector2F(72.0f, 132.0f), palette.text_muted);
			}

			// NPC & active Rival List (y=156..420)
			for (std::size_t slot = 0; slot < npcs_per_page; ++slot)
			{
				const std::size_t idx = page_start + slot;
				if (idx >= roster.size()) break;
				const RosterEntry& entry = roster[idx];

				const labrador::RectangleF card = npc_card_rect(slot);
				labrador::Colour card_border = palette.border;
				labrador::Colour card_fill = palette.panel;
				if (!entry.unlocked)
				{
					card_border = palette.panel_alt;
					card_fill = palette.panel_alt;
				}
				else if (entry.defeated)
				{
					card_border = palette.success;
				}
				else if (entry.role == world::NpcRole::champion ||
					entry.role == world::NpcRole::leader ||
					entry.role == world::NpcRole::rival)
				{
					card_border = palette.accent;
				}
				draw_panel(list, card, card_border, card_fill, 1.5f);

				const labrador::RectangleF portrait_rect(card.x + 6.0f, card.y + 7.0f, 48.0f, 48.0f);
				draw_portrait_box(list, resources, small_font, &this->session_->assets,
					entry.portrait, entry.name, portrait_rect, palette, card_border);
				if (entry.pulse_alert)
				{
					draw_secret_alert_pip(
						list, resources, small_font,
						portrait_rect.x + portrait_rect.width - 10.0f,
						portrait_rect.y - 3.0f,
						palette, this->anim_time_, save.reduce_motion);
				}
				if (!entry.unlocked)
				{
					list.draw_rect(
						labrador::RectangleF(
							portrait_rect.x + 2.0f,
							portrait_rect.y + 2.0f,
							portrait_rect.width - 4.0f,
							portrait_rect.height - 4.0f),
						labrador::Colour::black.premultiplied(0.45f));
				}

				draw_ui_text(list, mono_font,
					truncate_text(resources, mono_font, entry.name, 134.0f),
					labrador::Vector2F(card.x + 60.0f, card.y + 7.0f),
					entry.unlocked ? (entry.defeated ? palette.success : palette.accent) : palette.text_muted);

				draw_ui_text(list, small_font,
					truncate_text(resources, small_font, entry.title, 134.0f),
					labrador::Vector2F(card.x + 60.0f, card.y + 25.0f),
					palette.text_muted);

				const bool show_pack_tag = !entry.reward_booster_id.empty() && !entry.defeated;
				const std::string reward_text =
					std::to_string(entry.reward_currency) + " " + pack.currency_name;
				draw_ui_text(list, small_font,
					truncate_text(resources, small_font, reward_text, show_pack_tag ? 94.0f : 134.0f),
					labrador::Vector2F(card.x + 60.0f, card.y + 42.0f),
					entry.unlocked ? palette.text : palette.text_muted);

				if (show_pack_tag)
				{
					const labrador::RectangleF pack_pill(card.x + 158.0f, card.y + 41.0f, 36.0f, 13.0f);
					draw_panel(list, pack_pill,
						entry.unlocked ? palette.accent : palette.border,
						entry.unlocked ? palette.panel_alt : palette.bg, 1.0f);
					draw_centered_text(list, resources, small_font, pack_pill, "PACK",
						entry.unlocked ? palette.accent : palette.text_muted);
				}

				if (entry.is_secret)
				{
					const labrador::RectangleF secret_pill(card.x + 200.0f, card.y + 8.0f, 66.0f, 15.0f);
					draw_panel(list, secret_pill,
						entry.unlocked ? palette.danger : palette.border,
						entry.unlocked ? palette.accent : palette.panel_alt, 1.0f);
					draw_centered_text(list, resources, small_font, secret_pill, "SECRET",
						entry.unlocked ? contrasting_ink(palette.accent) : palette.text_muted);
				}
				else
				{
					draw_role_pill(list, resources, small_font,
						labrador::RectangleF(card.x + 200.0f, card.y + 8.0f, 66.0f, 15.0f),
						entry.role, palette, !entry.unlocked);
				}

				const char* status_text = entry.defeated
					? "BEATEN"
					: (entry.unlocked ? "CHALLENGE" : "LOCKED");
				const labrador::Colour status_colour = entry.defeated
					? palette.success
					: (entry.unlocked ? palette.accent : palette.text_muted);
				draw_centered_text(list, resources, small_font,
					labrador::RectangleF(card.x + 200.0f, card.y + 30.0f, 66.0f, 22.0f),
					status_text, status_colour);
			}

			if (pages > 1)
			{
				draw_button(list, resources, mono_font, offset_rect_y(page_prev_btn, eh), "<", palette);
				draw_centered_text(list, resources, small_font, offset_rect_y(page_label_rect, eh),
					std::to_string(this->npc_page_ + 1) + " / " + std::to_string(pages),
					palette.text);
				draw_button(list, resources, mono_font, offset_rect_y(page_next_btn, eh), ">", palette);
			}
			else if (!unlocked)
			{
				const labrador::RectangleF lock_rect = offset_rect_y(club_lock_hint_rect, eh);
				draw_panel(list, lock_rect, palette.accent, palette.panel_alt, 1.0f);
				draw_centered_text(list, resources, small_font, lock_rect,
					badge_unlock_toast(club.required_badges), palette.accent);
			}
		}

		// Bottom 5-button Nav Bar (y=458..506, height 48px)
		draw_button(list, resources, small_font, offset_rect_y(nav_hall_btn, eh), "ROOM", palette, true, true, false);
		draw_button(list, resources, small_font, offset_rect_y(nav_decks_btn, eh), "DECKS", palette);
		draw_button(list, resources, small_font, offset_rect_y(nav_shop_btn, eh), "SHOP", palette);
		draw_button(list, resources, small_font, offset_rect_y(nav_cards_btn, eh), "CARDS", palette);
		draw_button(list, resources, small_font, offset_rect_y(nav_menu_btn, eh), "MENU", palette);

		// Challenge Modal
		if (this->modal_npc_index_.has_value() &&
			this->club_index_ < pack.clubs.size() &&
			*this->modal_npc_index_ < roster.size())
		{
			const auto& club = pack.clubs[this->club_index_];
			const RosterEntry& entry = roster[*this->modal_npc_index_];
			const bool can_rematch = !entry.is_rival && entry.unlocked && entry.defeated &&
				role_or_deck_allows_rematch(entry.role, entry.has_rematch_deck);
			const bool preview_rematch = can_rematch && this->modal_rematch_mode_;
			const std::string display_deck_id = (!entry.is_rival && entry.source_npc_index < club.npcs.size())
				? std::string(world::effective_npc_deck_id(
					club.npcs[entry.source_npc_index], preview_rematch, save.master_league_tier))
				: entry.deck_id;
			const int display_reward = (!entry.is_rival && entry.source_npc_index < club.npcs.size())
				? world::effective_npc_reward(
					club.npcs[entry.source_npc_index].reward_currency,
					preview_rematch, save.master_league_tier)
				: entry.reward_currency;
			const world::DeckDef* npc_deck = world::find_deck(pack, display_deck_id);
			const rules::ModifierFlags effective_mods =
				world::effective_club_modifiers(club, save.master_league_tier);

			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				labrador::Colour::black.premultiplied(0.75f));
			draw_panel(list, modal_panel_rect, palette.accent, palette.panel, 2.5f);

			draw_portrait_box(list, resources, small_font, &this->session_->assets,
				entry.portrait, entry.name, modal_portrait_rect, palette, palette.accent);

			if (entry.is_secret)
			{
				const labrador::RectangleF secret_pill(110.0f, 108.0f, 70.0f, 16.0f);
				draw_panel(list, secret_pill, palette.danger, palette.accent, 1.0f);
				draw_centered_text(list, resources, small_font, secret_pill,
					"SECRET", contrasting_ink(palette.accent));
			}
			else
			{
				draw_role_pill(list, resources, small_font,
					labrador::RectangleF(110.0f, 108.0f, 70.0f, 16.0f),
					entry.role, palette, false);
			}
			if (!effective_mods.empty())
			{
				const std::string mod_short = world::format_modifiers_short(effective_mods);
				const labrador::RectangleF mod_pill(184.0f, 108.0f, 74.0f, 16.0f);
				draw_panel(list, mod_pill, palette.accent, palette.bg, 1.0f);
				draw_centered_text(list, resources, small_font, mod_pill,
					truncate_text(resources, small_font, mod_short, mod_pill.width - 6.0f),
					palette.accent);
			}

			draw_ui_text(list, mono_font,
				truncate_text(resources, mono_font, entry.name, 148.0f),
				labrador::Vector2F(110.0f, 128.0f), palette.accent);
			draw_ui_text(list, small_font,
				truncate_text(resources, small_font, entry.title, 148.0f),
				labrador::Vector2F(110.0f, 147.0f), palette.text_muted);
			draw_ui_text(list, small_font,
				truncate_text(resources, small_font,
					"Deck: " + (npc_deck != nullptr ? npc_deck->name : display_deck_id), 148.0f),
				labrador::Vector2F(110.0f, 162.0f), palette.text);

			draw_panel(list, labrador::RectangleF(30.0f, 188.0f, 228.0f, 96.0f),
				palette.border, palette.panel_alt, 1.0f);
			draw_ui_text(list, route_accessible_font(mono_font), this->modal_wrapped_greeting_,
				labrador::Vector2F(38.0f, 196.0f), palette.text);
			if (entry.unlocked && entry.defeated && !preview_rematch &&
				!entry.ambient_line.empty())
			{
				draw_ui_text(list, small_font,
					truncate_text(resources, small_font, "\"" + entry.ambient_line + "\"", 212.0f),
					labrador::Vector2F(38.0f, 267.0f),
					palette.text_muted);
			}

			draw_centered_text(list, resources, small_font,
				labrador::RectangleF(24.0f, 292.0f, 240.0f, 18.0f),
				"Reward: " + std::to_string(display_reward) + " " + pack.currency_name,
				palette.success);

			if (!entry.reward_booster_id.empty())
			{
				if (!entry.defeated)
				{
					const world::BoosterDef* booster =
						world::find_booster(pack, entry.reward_booster_id);
					const std::string booster_name =
						booster != nullptr ? booster->name : entry.reward_booster_id;
					draw_centered_text(list, resources, small_font,
						labrador::RectangleF(24.0f, 311.0f, 240.0f, 18.0f),
						truncate_text(resources, small_font,
							"+ 1st Win: " + booster_name, 232.0f),
						palette.accent);
				}
				else
				{
					draw_centered_text(list, resources, small_font,
						labrador::RectangleF(24.0f, 311.0f, 240.0f, 18.0f),
						"1st-win pack already claimed",
						palette.text_muted);
				}
			}

			if (!deck_status.valid)
			{
				draw_centered_text(list, resources, small_font,
					labrador::RectangleF(24.0f, 329.0f, 240.0f, 16.0f),
					"Active deck invalid - fix in DECKS",
					palette.danger);
			}
			else if (!effective_mods.empty())
			{
				const world::ModifierLegalityResult mod_check = world::validate_deck_for_modifiers(
					active_deck_entries(save, pack),
					active_deck_sideboard(save),
					pack,
					effective_mods);
				if (!mod_check.legal)
				{
					const std::string mod_label = world::format_modifiers_label(effective_mods);
					draw_centered_text(list, resources, small_font,
						labrador::RectangleF(24.0f, 329.0f, 240.0f, 16.0f),
						truncate_text(resources, small_font,
							"Illegal for " + mod_label + " - fix in DECKS", 232.0f),
						palette.danger);
				}
			}

			if (can_rematch)
			{
				draw_button(list, resources, small_font, modal_rematch_btn,
					this->modal_rematch_mode_ ? "REMATCH * ON" : "REMATCH *",
					palette, true, this->modal_rematch_mode_, this->modal_rematch_mode_);
			}

			draw_button(list, resources, mono_font, modal_duel_btn,
				(can_rematch && this->modal_rematch_mode_) ? "REMATCH!" : "DUEL!",
				palette, true, false, true);
			draw_button(list, resources, mono_font, modal_back_btn, "BACK", palette);
			if (this->session_->last_ui_input().show_focus_ring())
			{
				labrador::RectangleF target = modal_back_btn;
				if (this->modal_focus_ == 2 && can_rematch)
				{
					target = modal_rematch_btn;
				}
				else if (this->modal_focus_ == 0)
				{
					target = modal_duel_btn;
				}
				draw_focus_ring(list, target, palette, save.reduce_motion ? 0.0f : this->anim_time_);
			}
		}
		else if (this->session_->last_ui_input().show_focus_ring())
		{
			const std::size_t vis_npcs = (roster.size() > page_start)
				? std::min(npcs_per_page, roster.size() - page_start)
				: 0;
			const std::vector<FocusSlot> slots =
				build_focus_slots(vis_npcs, has_free_pack, pages > 1, eh);
			if (!slots.empty())
			{
				const std::size_t focus_i = std::min(this->focus_index_, slots.size() - 1);
				draw_focus_ring(
					list,
					slots[focus_i].rect,
					palette,
					save.reduce_motion ? 0.0f : this->anim_time_);
			}
		}

		// Toast overlay (always on top, including over modal)
		if (this->toast_timer_ > 0.0f && !this->toast_text_.empty())
		{
			const labrador::RectangleF toast_rect(16.0f, 418.0f + eh, 256.0f, 30.0f);
			const labrador::FontHandle toast_font = route_accessible_font(small_font);
			draw_panel(list, toast_rect, palette.accent, palette.bg, 2.0f);
			draw_centered_text(list, resources, toast_font, toast_rect,
				truncate_text(resources, toast_font, this->toast_text_, 244.0f, this->camera_.scale),
				palette.accent);
		}

		this->session_->draw_status_banner(list, resources, this->view_height_);
	}
}
