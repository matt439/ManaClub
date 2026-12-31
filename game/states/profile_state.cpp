#include "game/states/profile_state.h"

#include "engine/core/state_context.h"
#include "engine/input/keyboard.h"
#include "engine/render/render_resources.h"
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
		const labrador::RectangleF back_btn(20.0f, 456.0f, 248.0f, 42.0f);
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

	void ProfileState::update(float dt)
	{
		this->session_->poll_audio(dt);
		this->anim_time_ += dt;
		const labrador::Keyboard& kb = *this->session_->app->keyboard();
		if (kb.pressed(labrador::Key::escape) || kb.pressed(labrador::Key::enter))
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->context()->pop();
			return;
		}
		const PointerSnapshot ptr = this->pointer_.update(
			dt,
			*this->session_->app->mouse(),
			*this->session_->app->touch(),
			this->camera_,
			this->viewport_);
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		if (ptr.tap_released && contains(offset_rect_y(back_btn, eh), ptr.pos))
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->context()->pop();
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

		draw_panel(list, labrador::RectangleF(12.0f, 8.0f, 264.0f, 38.0f), pal.accent, pal.panel, 2.0f);
		draw_foil_shimmer(list, labrador::RectangleF(12.0f, 8.0f, 264.0f, 38.0f),
			this->anim_time_, save.reduce_motion);
		draw_centered_text(list, resources, title_font,
			labrador::RectangleF(16.0f, 11.0f, 256.0f, 32.0f),
			"DUELIST PROFILE", pal.accent);

		// Stats card
		const labrador::RectangleF stats_box(12.0f, 52.0f, 264.0f, 208.0f);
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
			const float y = stats_box.y + 8.0f + static_cast<float>(row) * 18.0f;
			draw_ui_text(list, small_font, label, labrador::Vector2F(stats_box.x + 12.0f, y), pal.text_muted);
			const labrador::Vector2F sz = resources.measure_text(small_font, val);
			draw_ui_text(list, small_font, val,
				labrador::Vector2F(std::floor(stats_box.x + stats_box.width - 12.0f - sz.x), y), col);
		};

		draw_row(0, "Record", std::to_string(save.wins) + "W " + std::to_string(save.losses) + "L " + std::to_string(save.draws) + "D", pal.text);
		draw_row(1, "Win Rate", std::to_string(win_pct) + "%", pal.success);
		draw_row(2, "Streak / Best", std::to_string(save.current_win_streak) + " / " + std::to_string(save.best_win_streak), pal.accent);
		draw_row(3, "Cup Trophies", std::to_string(save.tournaments_won) + " (Best R" + std::to_string(save.best_tournament_round) + ")", pal.accent);
		draw_row(4, "Rematch * Wins", std::to_string(save.rematch_defeated_npc_ids.size()), pal.accent);
		draw_row(5, "Puzzles Solved", std::to_string(solved_puzzles) + " / " + std::to_string(pack.puzzles.size()),
			(pack.puzzles.size() > 0 && solved_puzzles == static_cast<int>(pack.puzzles.size())) ? pal.accent : pal.success);
		draw_row(6, "Limited Runs", std::to_string(save.limited_runs_completed), pal.text);
		draw_row(7, "Limited Trophies", std::to_string(save.limited_trophies), pal.accent);
		draw_row(8, "Best Limited Wins", std::to_string(save.best_limited_wins), pal.success);
		draw_row(9, "Total Damage", std::to_string(save.total_damage_dealt), pal.danger);
		draw_row(10, "Spells / Summons", std::to_string(save.total_spells_cast) + " / " + std::to_string(save.total_creatures_summoned), pal.mana_colors[1]);

		// Collection progress bar
		const labrador::RectangleF col_box(12.0f, 266.0f, 264.0f, 44.0f);
		draw_panel(list, col_box, pal.border, pal.panel, 1.5f);
		draw_ui_text(list, small_font,
			"COLLECTION: " + std::to_string(owned_u) + " / " + std::to_string(total_u) +
			" (" + std::to_string((owned_u * 100) / total_u) + "%)",
			labrador::Vector2F(col_box.x + 12.0f, col_box.y + 6.0f), pal.text);
		const labrador::RectangleF bar_bg(col_box.x + 12.0f, col_box.y + 23.0f, col_box.width - 24.0f, 13.0f);
		draw_panel(list, bar_bg, pal.border, pal.bg, 1.0f);
		const float fill_w = (bar_bg.width - 4.0f) * std::clamp(static_cast<float>(owned_u) / static_cast<float>(total_u), 0.0f, 1.0f);
		if (fill_w > 0.0f)
		{
			list.draw_rect(labrador::RectangleF(bar_bg.x + 2.0f, bar_bg.y + 2.0f, fill_w, bar_bg.height - 4.0f), pal.success);
		}

		// Badge showcase
		const labrador::RectangleF badge_box(12.0f, 316.0f, 264.0f, 130.0f);
		draw_panel(list, badge_box, pal.border, pal.panel, 1.5f);
		draw_ui_text(list, mono_font, "BADGE CASE",
			labrador::Vector2F(badge_box.x + 12.0f, badge_box.y + 6.0f), pal.accent);
		const int cols = 3;
		for (std::size_t i = 0; i < pack.clubs.size() && i < 6; ++i)
		{
			const auto& club = pack.clubs[i];
			const int col = static_cast<int>(i) % cols;
			const int row = static_cast<int>(i) / cols;
			const labrador::RectangleF br(
				badge_box.x + 16.0f + static_cast<float>(col) * 82.0f,
				badge_box.y + 30.0f + static_cast<float>(row) * 48.0f,
				40.0f, 40.0f);
			const bool earned = world::has_club_badge(save, club.id);
			const bool unlocked = world::is_club_unlocked(save, pack, club.id);
			draw_badge_box(list, resources, small_font, &this->session_->assets,
				club.badge_art, br, pal, earned, !unlocked);
			draw_ui_text(list, small_font,
				truncate_text(resources, small_font, club.badge_name, 36.0f),
				labrador::Vector2F(br.x + 42.0f, br.y + 14.0f),
				earned ? pal.success : pal.text_muted);
		}

		draw_button(list, resources, mono_font, offset_rect_y(back_btn, eh), "BACK", pal);
	}
}
