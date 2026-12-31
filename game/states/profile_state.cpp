#include "game/states/profile_state.h"

#include "engine/core/state_context.h"
#include "engine/input/keyboard.h"
#include "engine/render/render_resources.h"
#include "world/achievements.h"
#include "world/campaign.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>

namespace manaclub::game
{
	namespace
	{
		constexpr std::size_t ach_per_page = 5;

		const labrador::RectangleF header_rect(12.0f, 8.0f, 264.0f, 36.0f);
		const labrador::RectangleF tab_stats_btn(12.0f, 48.0f, 129.0f, 24.0f);
		const labrador::RectangleF tab_ach_btn(147.0f, 48.0f, 129.0f, 24.0f);

		const labrador::RectangleF stats_box(12.0f, 78.0f, 264.0f, 232.0f);
		const labrador::RectangleF col_box(12.0f, 316.0f, 264.0f, 38.0f);
		const labrador::RectangleF badge_box(12.0f, 360.0f, 264.0f, 88.0f);

		const labrador::RectangleF ach_header_rect(12.0f, 78.0f, 264.0f, 24.0f);
		const labrador::RectangleF ach_prev_btn(12.0f, 414.0f, 62.0f, 34.0f);
		const labrador::RectangleF ach_page_rect(82.0f, 414.0f, 124.0f, 34.0f);
		const labrador::RectangleF ach_next_btn(214.0f, 414.0f, 62.0f, 34.0f);

		const labrador::RectangleF back_btn(12.0f, 456.0f, 264.0f, 42.0f);

		labrador::RectangleF ach_card_rect(std::size_t slot) noexcept
		{
			return labrador::RectangleF(
				12.0f,
				108.0f + static_cast<float>(slot) * 60.0f,
				264.0f,
				54.0f);
		}

		bool is_achievement_unlocked(
			const world::CampaignSave& save,
			const std::string& id) noexcept
		{
			return std::find(
				save.unlocked_achievement_ids.begin(),
				save.unlocked_achievement_ids.end(),
				id) != save.unlocked_achievement_ids.end();
		}

		void draw_checkmark(
			labrador::DrawList& list,
			const labrador::Vector2F& origin,
			const labrador::Colour& colour)
		{
			const float x = std::floor(origin.x);
			const float y = std::floor(origin.y);
			list.draw_rect(labrador::RectangleF(x + 0.0f, y + 3.0f, 1.0f, 2.0f), colour);
			list.draw_rect(labrador::RectangleF(x + 1.0f, y + 4.0f, 1.0f, 2.0f), colour);
			list.draw_rect(labrador::RectangleF(x + 2.0f, y + 4.0f, 1.0f, 2.0f), colour);
			list.draw_rect(labrador::RectangleF(x + 3.0f, y + 3.0f, 1.0f, 2.0f), colour);
			list.draw_rect(labrador::RectangleF(x + 4.0f, y + 2.0f, 1.0f, 2.0f), colour);
			list.draw_rect(labrador::RectangleF(x + 5.0f, y + 1.0f, 1.0f, 2.0f), colour);
			list.draw_rect(labrador::RectangleF(x + 6.0f, y + 0.0f, 1.0f, 2.0f), colour);
		}
	}

	ProfileState::ProfileState(std::shared_ptr<GameSession> session)
		: session_(std::move(session))
	{
		if (this->session_ == nullptr)
		{
			throw std::invalid_argument("ProfileState requires a non-null GameSession.");
		}
	}

	void ProfileState::init()
	{
		this->active_tab_ = Tab::stats;
		this->ach_page_ = 0;
		this->played_ach_fanfare_ = false;
		this->focus_index_ = 0;
		this->session_->stop_rumble();
		this->refresh_view();
	}

	void ProfileState::refresh_view()
	{
		if (this->session_->app == nullptr)
		{
			return;
		}
		const PortraitView view = compute_portrait_view(
			this->session_->app->resolution_manager()->resolution_vec());
		this->viewport_ = view.viewport;
		this->camera_ = view.camera;
		this->view_height_ = view.logical_h;
	}

	std::size_t ProfileState::ach_total_pages() const noexcept
	{
		const std::size_t count = world::all_achievements().size();
		if (count == 0)
		{
			return 1;
		}
		return (count + ach_per_page - 1) / ach_per_page;
	}

	void ProfileState::set_tab(Tab tab)
	{
		if (this->active_tab_ == tab)
		{
			return;
		}
		this->active_tab_ = tab;
		if (tab == Tab::achievements && !this->played_ach_fanfare_ &&
			!this->session_->save.unlocked_achievement_ids.empty())
		{
			this->played_ach_fanfare_ = true;
			this->session_->audio.play_sfx(SfxId::achievement_fanfare);
		}
		else
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
		}
	}

	void ProfileState::step_ach_page(int delta)
	{
		const std::size_t pages = this->ach_total_pages();
		if (pages <= 1 || delta == 0)
		{
			return;
		}
		const int n = static_cast<int>(pages);
		int next = (static_cast<int>(this->ach_page_) + delta) % n;
		if (next < 0)
		{
			next += n;
		}
		this->ach_page_ = static_cast<std::size_t>(next);
		this->session_->audio.play_sfx(SfxId::ui_tap);
	}

	void ProfileState::update(float dt)
	{
		this->session_->poll_audio(dt);
		this->anim_time_ += dt;
		const PointerSnapshot ptr = this->pointer_.update(
			dt,
			*this->session_->app->mouse(),
			*this->session_->app->touch(),
			this->camera_,
			this->viewport_);
		const bool pointer_active = ptr.pressed || ptr.held || ptr.released;
		const UiInputSnapshot ui = this->session_->poll_ui_input(dt, pointer_active);

		const labrador::Keyboard& kb = *this->session_->app->keyboard();
		if (ui.is_pressed(UiNavAction::cancel))
		{
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->context()->pop();
			return;
		}
		if (kb.pressed(labrador::Key::digit_1))
		{
			this->set_tab(Tab::stats);
			this->focus_index_ = 0;
			return;
		}
		if (kb.pressed(labrador::Key::digit_2))
		{
			this->set_tab(Tab::achievements);
			this->focus_index_ = 1;
			return;
		}
		if (ui.is_pressed(UiNavAction::tab_prev) || ui.is_pressed(UiNavAction::tab_next))
		{
			this->set_tab(this->active_tab_ == Tab::stats ? Tab::achievements : Tab::stats);
			this->focus_index_ = (this->active_tab_ == Tab::stats) ? 0u : 1u;
			return;
		}

		const bool has_ach_pages =
			(this->active_tab_ == Tab::achievements) && (this->ach_total_pages() > 1);
		const std::size_t prev_idx = 2;
		const std::size_t next_idx = 3;
		const std::size_t back_idx = has_ach_pages ? 4 : 2;
		const std::size_t item_count = back_idx + 1;
		if (this->focus_index_ >= item_count)
		{
			this->focus_index_ = back_idx;
		}

		if (ui.is_pressed(UiNavAction::up))
		{
			this->focus_index_ = (this->focus_index_ + item_count - 1) % item_count;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			return;
		}
		if (ui.is_pressed(UiNavAction::down))
		{
			this->focus_index_ = (this->focus_index_ + 1) % item_count;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			return;
		}
		if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right))
		{
			const int lr = ui.is_pressed(UiNavAction::right) ? 1 : -1;
			if (this->focus_index_ == 0 || this->focus_index_ == 1)
			{
				this->set_tab(this->active_tab_ == Tab::stats ? Tab::achievements : Tab::stats);
				this->focus_index_ = (this->active_tab_ == Tab::stats) ? 0u : 1u;
				return;
			}
			if (this->active_tab_ == Tab::achievements)
			{
				this->step_ach_page(lr);
				return;
			}
		}
		if (ui.is_pressed(UiNavAction::confirm))
		{
			if (this->focus_index_ == 0)
			{
				this->set_tab(Tab::stats);
			}
			else if (this->focus_index_ == 1)
			{
				this->set_tab(Tab::achievements);
			}
			else if (has_ach_pages && this->focus_index_ == prev_idx)
			{
				this->step_ach_page(-1);
			}
			else if (has_ach_pages && this->focus_index_ == next_idx)
			{
				this->step_ach_page(1);
			}
			else
			{
				this->session_->stop_rumble();
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->context()->pop();
			}
			return;
		}

		if (!ptr.tap_released)
		{
			return;
		}
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		if (contains(offset_rect_y(back_btn, eh), ptr.pos))
		{
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->context()->pop();
			return;
		}
		if (contains(tab_stats_btn, ptr.pos))
		{
			this->set_tab(Tab::stats);
			return;
		}
		if (contains(tab_ach_btn, ptr.pos))
		{
			this->set_tab(Tab::achievements);
			return;
		}
		if (this->active_tab_ == Tab::achievements && this->ach_total_pages() > 1)
		{
			if (contains(offset_rect_y(ach_prev_btn, eh), ptr.pos))
			{
				this->step_ach_page(-1);
				return;
			}
			if (contains(offset_rect_y(ach_next_btn, eh), ptr.pos))
			{
				this->step_ach_page(1);
				return;
			}
		}
	}

	void ProfileState::on_window_size_changed(int, int)
	{
		this->refresh_view();
	}

	void ProfileState::draw(labrador::Renderer& renderer) const
	{
		renderer.set_view_count(1);
		labrador::DrawList list = renderer.view(0);
		if (!list.valid())
		{
			return;
		}
		const labrador::RenderResources& resources = *this->session_->app->render_resources();
		const PaletteColours& pal = this->session_->palette;
		const world::PackData& pack = this->session_->pack;
		const world::CampaignSave& save = this->session_->save;
		const labrador::FontHandle title_font = this->session_->title_font;
		const labrador::FontHandle mono_font = this->session_->mono_font;
		const labrador::FontHandle small_font = this->session_->small_font;
		const float eh = std::max(0.0f, this->view_height_ - logical_height);

		list.set_viewport(this->viewport_);
		list.set_camera(this->camera_);
		list.set_filter(labrador::TextureFilter::point);
		list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_), pal.bg);

		draw_panel(list, header_rect, pal.accent, pal.panel, 2.0f);
		draw_foil_shimmer(list, header_rect, this->anim_time_, save.reduce_motion);
		draw_centered_text(list, resources, title_font,
			labrador::RectangleF(16.0f, 11.0f, 256.0f, 30.0f),
			"DUELIST PROFILE", pal.accent);

		// Tab bar: STATS / ACHIEVEMENTS
		draw_button(list, resources, small_font, tab_stats_btn, "STATS", pal,
			true, this->active_tab_ == Tab::stats, false);
		draw_button(list, resources, small_font, tab_ach_btn, "ACHIEVEMENTS", pal,
			true, this->active_tab_ == Tab::achievements, false);

		if (this->active_tab_ == Tab::stats)
		{
			// Stats card (14 rows x 16px)
			draw_panel(list, stats_box, pal.border, pal.panel, 1.5f);

			const int total_games = save.wins + save.losses + save.draws;
			const int win_pct = total_games > 0
				? static_cast<int>(std::lround(100.0 * static_cast<double>(save.wins) / static_cast<double>(total_games)))
				: 0;
			const int owned_u = world::collection_unique_owned(save, pack);
			const int total_u = std::max(1, world::collection_total_unique(pack));
			int solved_puzzles = 0;
			for (const auto& p : pack.puzzles)
			{
				if (world::is_puzzle_solved(save, p.id))
				{
					++solved_puzzles;
				}
			}

			auto draw_row = [&](int row, const std::string& label, const std::string& val, const labrador::Colour& col)
			{
				const float y = stats_box.y + 5.0f + static_cast<float>(row) * 16.0f;
				draw_ui_text(list, small_font, label, labrador::Vector2F(stats_box.x + 12.0f, y), pal.text_muted);
				const labrador::Vector2F sz = resources.measure_text(small_font, val);
				draw_ui_text(list, small_font, val,
					labrador::Vector2F(std::floor(stats_box.x + stats_box.width - 12.0f - sz.x), y), col);
			};

			draw_row(0, "Record", std::to_string(save.wins) + "W " + std::to_string(save.losses) + "L " + std::to_string(save.draws) + "D", pal.text);
			draw_row(1, "Win Rate", std::to_string(win_pct) + "%", pal.success);
			draw_row(2, "Streak / Best", std::to_string(save.current_win_streak) + " / " + std::to_string(save.best_win_streak), pal.accent);
			draw_row(3, "Cup Trophies", std::to_string(save.tournaments_won) + " (Best R" + std::to_string(save.best_tournament_round) + ")", pal.accent);
			draw_row(4, "Modifier Cups Won", std::to_string(save.modifier_cups_won), pal.accent);
			draw_row(5, "Rematch * Wins", std::to_string(save.rematch_defeated_npc_ids.size()), pal.accent);
			draw_row(6, "Puzzles Solved", std::to_string(solved_puzzles) + " / " + std::to_string(pack.puzzles.size()),
				(pack.puzzles.size() > 0 && solved_puzzles == static_cast<int>(pack.puzzles.size())) ? pal.accent : pal.success);
			draw_row(7, "Limited Runs", std::to_string(save.limited_runs_completed), pal.text);
			draw_row(8, "Limited Trophies", std::to_string(save.limited_trophies), pal.accent);
			draw_row(9, "Best Limited Wins", std::to_string(save.best_limited_wins), pal.success);
			draw_row(10, "Bounties Completed", std::to_string(save.bounties_completed), pal.success);
			draw_row(11, "Skirmishes Played", std::to_string(save.skirmishes_played), pal.text);
			draw_row(12, "Total Damage", std::to_string(save.total_damage_dealt), pal.danger);
			draw_row(13, "Spells / Summons", std::to_string(save.total_spells_cast) + " / " + std::to_string(save.total_creatures_summoned), pal.mana_colors[1]);

			// Collection progress bar
			draw_panel(list, col_box, pal.border, pal.panel, 1.5f);
			draw_ui_text(list, small_font,
				"COLLECTION: " + std::to_string(owned_u) + " / " + std::to_string(total_u) +
				" (" + std::to_string((owned_u * 100) / total_u) + "%)",
				labrador::Vector2F(col_box.x + 12.0f, col_box.y + 5.0f), pal.text);
			const labrador::RectangleF bar_bg(col_box.x + 12.0f, col_box.y + 20.0f, col_box.width - 24.0f, 12.0f);
			draw_panel(list, bar_bg, pal.border, pal.bg, 1.0f);
			const float fill_w = (bar_bg.width - 4.0f) * std::clamp(static_cast<float>(owned_u) / static_cast<float>(total_u), 0.0f, 1.0f);
			if (fill_w > 0.0f)
			{
				list.draw_rect(labrador::RectangleF(bar_bg.x + 2.0f, bar_bg.y + 2.0f, fill_w, bar_bg.height - 4.0f), pal.success);
			}

			// Badge showcase
			draw_panel(list, badge_box, pal.border, pal.panel, 1.5f);
			draw_ui_text(list, small_font, "BADGE CASE",
				labrador::Vector2F(badge_box.x + 12.0f, badge_box.y + 4.0f), pal.accent);
			const int cols = 3;
			for (std::size_t i = 0; i < pack.clubs.size() && i < 6; ++i)
			{
				const auto& club = pack.clubs[i];
				const int col = static_cast<int>(i) % cols;
				const int row = static_cast<int>(i) / cols;
				const labrador::RectangleF br(
					badge_box.x + 14.0f + static_cast<float>(col) * 82.0f,
					badge_box.y + 20.0f + static_cast<float>(row) * 32.0f,
					28.0f, 28.0f);
				const bool earned = world::has_club_badge(save, club.id);
				const bool unlocked = world::is_club_unlocked(save, pack, club.id);
				draw_badge_box(list, resources, small_font, &this->session_->assets,
					club.badge_art, br, pal, earned, !unlocked);
				draw_ui_text(list, small_font,
					truncate_text(resources, small_font, club.badge_name, 48.0f),
					labrador::Vector2F(br.x + 31.0f, br.y + 8.0f),
					earned ? pal.success : pal.text_muted);
			}
		}
		else
		{
			const std::vector<world::AchievementDef>& catalog = world::all_achievements();
			int unlocked_count = 0;
			for (const world::AchievementDef& def : catalog)
			{
				if (is_achievement_unlocked(save, def.id))
				{
					++unlocked_count;
				}
			}

			draw_panel(list, ach_header_rect, pal.accent, pal.panel_alt, 1.5f);
			const std::string header_str =
				std::to_string(unlocked_count) + " / " + std::to_string(catalog.size()) + " UNLOCKED";
			draw_centered_text(list, resources, small_font, ach_header_rect, header_str,
				unlocked_count == static_cast<int>(catalog.size()) && !catalog.empty()
					? pal.success
					: pal.accent);

			const std::size_t pages = this->ach_total_pages();
			const std::size_t safe_page = std::min(this->ach_page_, pages - 1);
			const std::size_t start = safe_page * ach_per_page;

			for (std::size_t slot = 0; slot < ach_per_page; ++slot)
			{
				const std::size_t idx = start + slot;
				if (idx >= catalog.size())
				{
					break;
				}
				const world::AchievementDef& def = catalog[idx];
				const bool unlocked = is_achievement_unlocked(save, def.id);
				const labrador::RectangleF card = ach_card_rect(slot);
				const labrador::Colour border = unlocked ? pal.success : pal.border;
				const labrador::Colour fill = unlocked ? pal.panel_alt : pal.panel;

				draw_panel(list, card, border, fill, unlocked ? 1.5f : 1.0f);
				list.draw_rect(
					labrador::RectangleF(card.x + 2.0f, card.y + 2.0f, 3.0f, card.height - 4.0f),
					unlocked ? pal.success : pal.border);

				// Row 1: status badge + achievement name
				const labrador::RectangleF status_badge(card.x + 9.0f, card.y + 6.0f, 44.0f, 15.0f);
				draw_panel(list, status_badge,
					unlocked ? pal.success : pal.border, pal.bg, 1.0f);
				if (unlocked)
				{
					draw_checkmark(
						list,
						labrador::Vector2F(status_badge.x + 4.0f, status_badge.y + 4.0f),
						pal.success);
					draw_centered_text(list, resources, small_font,
						labrador::RectangleF(status_badge.x + 12.0f, status_badge.y,
							status_badge.width - 14.0f, status_badge.height),
						"DONE", pal.success);
				}
				else
				{
					draw_centered_text(list, resources, small_font,
						status_badge, "LOCK", pal.text_muted);
				}

				draw_ui_text(list, small_font,
					truncate_text(resources, small_font, def.name, 146.0f),
					labrador::Vector2F(card.x + 58.0f, card.y + 7.0f),
					unlocked ? pal.accent : pal.text);

				// Reward pill top-right
				const std::string reward_text = "+" + std::to_string(std::max(0, def.reward_currency));
				const labrador::RectangleF reward_pill(
					card.x + card.width - 54.0f, card.y + 6.0f, 46.0f, 15.0f);
				draw_panel(list, reward_pill,
					unlocked ? pal.success : pal.accent, pal.bg, 1.0f);
				draw_centered_text(list, resources, small_font, reward_pill,
					truncate_text(resources, small_font, reward_text, reward_pill.width - 6.0f),
					unlocked ? pal.success : pal.accent);

				// Row 2: wrapped description (up to 2 lines)
				const std::string wrapped = resources.wrap_text(
					small_font, def.description, card.width - 20.0f);
				draw_ui_text(list, small_font, wrapped,
					labrador::Vector2F(card.x + 10.0f, card.y + 25.0f),
					unlocked ? pal.text : pal.text_muted);
			}

			const bool multi = pages > 1;
			draw_button(list, resources, mono_font, offset_rect_y(ach_prev_btn, eh), "<", pal, multi);
			draw_centered_text(list, resources, small_font, offset_rect_y(ach_page_rect, eh),
				"PAGE " + std::to_string(safe_page + 1) + " / " + std::to_string(pages),
				pal.text);
			draw_button(list, resources, mono_font, offset_rect_y(ach_next_btn, eh), ">", pal, multi);
		}

		draw_button(list, resources, mono_font, offset_rect_y(back_btn, eh), "BACK", pal);

		if (this->session_->last_ui_input().show_focus_ring())
		{
			const bool has_ach_pages =
				(this->active_tab_ == Tab::achievements) && (this->ach_total_pages() > 1);
			const std::size_t back_idx = has_ach_pages ? 4 : 2;
			labrador::RectangleF target = offset_rect_y(back_btn, eh);
			if (this->focus_index_ == 0)
			{
				target = tab_stats_btn;
			}
			else if (this->focus_index_ == 1)
			{
				target = tab_ach_btn;
			}
			else if (has_ach_pages && this->focus_index_ == 2)
			{
				target = offset_rect_y(ach_prev_btn, eh);
			}
			else if (has_ach_pages && this->focus_index_ == 3)
			{
				target = offset_rect_y(ach_next_btn, eh);
			}
			else if (this->focus_index_ >= back_idx)
			{
				target = offset_rect_y(back_btn, eh);
			}
			draw_focus_ring(list, target, pal, this->anim_time_);
		}
	}
}
