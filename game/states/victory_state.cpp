#include "game/states/victory_state.h"

#include "engine/core/state_context.h"
#include "engine/input/keyboard.h"
#include "engine/math/rectanglef.h"
#include "engine/render/render_resources.h"
#include "world/campaign.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>

namespace manaclub::game
{
	namespace
	{
		const labrador::RectangleF master_league_btn(20.0f, 418.0f, 248.0f, 36.0f);
		const labrador::RectangleF continue_split_btn(20.0f, 460.0f, 248.0f, 36.0f);
		const labrador::RectangleF continue_btn(20.0f, 444.0f, 248.0f, 44.0f);

		const world::ClubDef* find_champion_club(const world::PackData& pack) noexcept
		{
			for (const world::ClubDef& club : pack.clubs)
			{
				if (club.is_champion)
				{
					return &club;
				}
			}
			return pack.clubs.empty() ? nullptr : &pack.clubs.front();
		}

		bool can_advance_master_league(
			const world::CampaignSave& save,
			const world::PackData& pack) noexcept
		{
			if (!world::can_enter_master_league(save))
			{
				return false;
			}
			if (save.master_league_tier > 0)
			{
				int eligible_clubs = 0;
				for (const world::ClubDef& club : pack.clubs)
				{
					if (club.npcs.empty())
					{
						continue;
					}
					++eligible_clubs;
					if (!world::has_ng_plus_badge(save, club.id))
					{
						return false;
					}
				}
				if (eligible_clubs == 0)
				{
					return false;
				}
			}
			return true;
		}

		std::string master_league_label(int current_tier)
		{
			return (current_tier == 0)
				? std::string("ENTER MASTER LEAGUE (NG+)")
				: ("NEXT MASTER TIER (" + std::to_string(current_tier + 1) + ")");
		}

		std::string focused_button_label(bool can_master, int focus_index, int current_tier)
		{
			return (can_master && focus_index == 0)
				? master_league_label(current_tier)
				: std::string("CONTINUE POST-GAME");
		}

		void draw_accessible_small_centered(
			labrador::DrawList& list,
			const labrador::RenderResources& resources,
			labrador::FontHandle base_small_font,
			const labrador::RectangleF& rect,
			std::string_view text,
			float max_width,
			const labrador::Colour& colour)
		{
			const float cam_scale = list.camera().scale;
			const labrador::FontHandle routed = route_accessible_font(base_small_font);
			const labrador::FontHandle chosen =
				(routed == base_small_font ||
					measure_ui_text(resources, routed, text, cam_scale).x <= max_width)
					? routed
					: base_small_font;
			draw_centered_text(
				list,
				resources,
				chosen,
				rect,
				truncate_text(resources, chosen, text, max_width, cam_scale),
				colour);
		}

		void draw_stat_row(
			labrador::DrawList& list,
			const labrador::RenderResources& resources,
			labrador::FontHandle mono_font,
			float y,
			std::string_view label,
			std::string_view value,
			const PaletteColours& palette,
			const labrador::Colour& value_colour)
		{
			draw_ui_text(
				list,
				mono_font, label,
				labrador::Vector2F(30.0f, y), palette.text_muted);
			const float val_w =
				measure_ui_text(resources, mono_font, value, list.camera().scale).x;
			draw_ui_text(
				list,
				mono_font, value,
				labrador::Vector2F(std::floor(258.0f - val_w), y), value_colour);
		}
	}

	VictoryState::VictoryState(std::shared_ptr<GameSession> session)
		: session_(std::move(session))
	{
		if (this->session_ == nullptr)
		{
			throw std::invalid_argument("VictoryState requires a non-null GameSession.");
		}
	}

	void VictoryState::init()
	{
		this->session_->stop_rumble();
		this->session_->victory_shown_this_session = true;
		this->last_reload_generation_ = this->session_->reload_generation();
		const bool can_master = can_advance_master_league(this->session_->save, this->session_->pack);
		this->focus_index_ = can_master ? 0 : 1;
		this->session_->audio.request_bgm(BgmTrack::victory);
		this->session_->audio.play_sfx(SfxId::victory_fanfare);
		this->refresh_view();

		const int owned_unique =
			world::collection_unique_owned(this->session_->save, this->session_->pack);
		const int total_unique = world::collection_total_unique(this->session_->pack);
		const std::string heading = (this->session_->save.master_league_tier > 0)
			? ("Master Tier " + std::to_string(this->session_->save.master_league_tier))
			: std::string("Champion");
		this->session_->announce_accessibility(
			"Hall of Fame: " + heading + ". " + this->session_->pack.display_name +
			". Record " + std::to_string(this->session_->save.wins) + " wins, " +
			std::to_string(this->session_->save.losses) + " losses, " +
			std::to_string(this->session_->save.draws) + " draws. Badges " +
			std::to_string(this->session_->save.earned_badge_club_ids.size()) + " of " +
			std::to_string(this->session_->pack.clubs.size()) + ". Collection " +
			std::to_string(owned_unique) + " of " + std::to_string(total_unique) +
			". Focus: " +
			focused_button_label(
				can_master, this->focus_index_, this->session_->save.master_league_tier) +
			".",
			false);
	}

	void VictoryState::on_activated()
	{
		if (this->session_ != nullptr)
		{
			this->session_->set_focus_muted(false);
		}
	}

	void VictoryState::on_deactivated()
	{
		if (this->session_ != nullptr)
		{
			this->session_->set_focus_muted(true);
		}
	}

	void VictoryState::refresh_view()
	{
		if (this->session_->app == nullptr)
		{
			return;
		}
		const PortraitView view = this->session_->portrait_view();
		this->viewport_ = view.viewport;
		this->camera_ = view.camera;
		this->view_height_ = view.logical_h;
	}

	void VictoryState::update(float dt)
	{
		this->session_->poll_audio(dt);
		if (this->session_->save.reduce_motion)
		{
			this->anim_time_ = 0.0f;
		}
		else
		{
			this->anim_time_ += dt;
		}

		const bool can_master = can_advance_master_league(this->session_->save, this->session_->pack);
		if (this->session_->reload_generation() != this->last_reload_generation_)
		{
			this->last_reload_generation_ = this->session_->reload_generation();
			this->refresh_view();
		}
		this->focus_index_ = can_master ? std::clamp(this->focus_index_, 0, 1) : 1;

		const PointerSnapshot ptr = this->pointer_.update(
			dt, *this->session_->app->mouse(), *this->session_->app->touch(),
			this->camera_, this->viewport_);
		const bool pointer_active = ptr.pressed || ptr.held || ptr.released;
		const UiInputSnapshot ui = this->session_->poll_ui_input(dt, pointer_active);
		auto enter_master_and_pop = [this]()
		{
			if (world::enter_master_league(this->session_->save, this->session_->pack))
			{
				(void)world::refresh_unlocked_secret_npcs(this->session_->save, this->session_->pack);
				this->session_->persist_save();
				this->session_->stop_rumble();
				this->session_->audio.play_sfx(SfxId::trophy_fanfare);
				const std::string msg =
					"Master League Tier " + std::to_string(this->session_->save.master_league_tier) + " active!";
				this->session_->show_status_banner(msg, 3.2f, false);
				this->session_->announce_accessibility(msg, true);
				this->context()->pop();
			}
			else
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				const std::string msg =
					(world::can_enter_master_league(this->session_->save) &&
					 this->session_->save.master_league_tier > 0)
						? std::string("Earn all NG+ club badges to advance Master Tier.")
						: std::string("Master League advancement is not available.");
				this->session_->show_status_banner(msg, 3.0f, true);
				this->session_->announce_accessibility(msg, true);
			}
		};

		if (ui.is_pressed(UiNavAction::cancel))
		{
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->context()->pop();
			return;
		}
		if (can_master &&
			(ui.is_pressed(UiNavAction::up) || ui.is_pressed(UiNavAction::down) ||
			 ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right)))
		{
			this->focus_index_ = (this->focus_index_ == 0) ? 1 : 0;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			this->session_->announce_accessibility(
				"Focus: " + focused_button_label(
					can_master, this->focus_index_, this->session_->save.master_league_tier),
				false);
			return;
		}
		if (ui.is_pressed(UiNavAction::confirm) || ui.is_pressed(UiNavAction::start))
		{
			if (can_master && this->focus_index_ == 0)
			{
				enter_master_and_pop();
			}
			else
			{
				this->session_->stop_rumble();
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->context()->pop();
			}
			return;
		}

		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const bool tap_only = this->session_->save.tap_only_mode;
		const bool tap_released = effective_tap_released(ptr, tap_only);
		const labrador::Vector2F tap_pos = effective_tap_pos(ptr, tap_only);
		if (tap_released)
		{
			if (can_master)
			{
				if (contains(offset_rect_y(master_league_btn, eh), tap_pos))
				{
					enter_master_and_pop();
					return;
				}
				if (contains(offset_rect_y(continue_split_btn, eh), tap_pos))
				{
					this->session_->stop_rumble();
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->context()->pop();
					return;
				}
			}
			else if (contains(offset_rect_y(continue_btn, eh), tap_pos))
			{
				this->session_->stop_rumble();
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->context()->pop();
			}
		}
	}

	void VictoryState::on_window_size_changed(int width, int height)
	{
		this->session_->on_window_size_changed(width, height);
		this->refresh_view();
	}

	void VictoryState::draw(labrador::Renderer& renderer) const
	{
		renderer.set_view_count(1);
		labrador::DrawList list = renderer.view(0);
		if (!list.valid())
		{
			return;
		}

		const GameSession& session = *this->session_;
		const PaletteColours palette = session.effective_palette();
		const labrador::RenderResources& resources = *this->session_->app->render_resources();

		list.set_viewport(this->viewport_);
		list.set_camera(this->camera_);
		list.set_filter(labrador::TextureFilter::point);

		const float cam_scale = this->camera_.scale;
		const float focus_pulse = session.save.reduce_motion ? 0.0f : this->anim_time_;
		const float eh = std::max(0.0f, this->view_height_ - logical_height);

		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
			palette.bg);
		draw_panel(
			list,
			labrador::RectangleF(6.0f, 6.0f, logical_width - 12.0f, this->view_height_ - 12.0f),
			palette.accent,
			palette.bg,
			2.0f);

		// Hall of Fame header
		const labrador::RectangleF header(16.0f, 16.0f, 256.0f, 54.0f);
		draw_panel(list, header, palette.accent, palette.panel, 2.5f);
		draw_centered_text(
			list, resources, session.title_font,
			labrador::RectangleF(header.x, header.y + 6.0f, header.width, 26.0f),
			"HALL OF FAME", palette.accent);
		const std::string crown_subtitle = (session.save.master_league_tier > 0)
			? ("MASTER TIER " + std::to_string(session.save.master_league_tier))
			: "CHAMPION!";
		draw_centered_text(
			list, resources, session.mono_font,
			labrador::RectangleF(header.x, header.y + 32.0f, header.width, 16.0f),
			crown_subtitle, session.save.master_league_tier > 0 ? palette.accent : palette.success);

		// Champion badge showcase
		const labrador::RectangleF badge_panel(16.0f, 78.0f, 256.0f, 124.0f);
		draw_panel(list, badge_panel, palette.border, palette.panel_alt, 1.5f);
		draw_foil_shimmer(list, badge_panel, this->anim_time_, session.save.reduce_motion);

		// Decorative pixel confetti around the champion badge
		struct ConfettiDot
		{
			float x;
			float y;
			float size;
			std::size_t color_slot;
		};
		constexpr std::array<ConfettiDot, 12> dots = {{
			{ 36.0f, 96.0f, 4.0f, 0 }, { 58.0f, 120.0f, 3.0f, 1 },
			{ 42.0f, 148.0f, 4.0f, 3 }, { 78.0f, 92.0f, 3.0f, 4 },
			{ 82.0f, 140.0f, 3.0f, 0 }, { 64.0f, 162.0f, 3.0f, 2 },
			{ 204.0f, 92.0f, 3.0f, 1 }, { 226.0f, 112.0f, 4.0f, 0 },
			{ 246.0f, 96.0f, 3.0f, 3 }, { 202.0f, 140.0f, 3.0f, 4 },
			{ 238.0f, 150.0f, 4.0f, 2 }, { 220.0f, 162.0f, 3.0f, 0 },
		}};
		for (const ConfettiDot& dot : dots)
		{
			list.draw_rect(
				labrador::RectangleF(dot.x, dot.y, dot.size, dot.size),
				palette.mana_colors[dot.color_slot]);
		}

		const world::ClubDef* champion_club = find_champion_club(session.pack);
		const std::string_view badge_key = champion_club != nullptr
			? (!champion_club->badge_art.empty()
				? std::string_view(champion_club->badge_art)
				: std::string_view(champion_club->id))
			: std::string_view("");
		draw_badge_box(
			list,
			resources,
			session.small_font,
			&session.assets,
			badge_key,
			labrador::RectangleF(110.0f, 88.0f, 68.0f, 68.0f),
			palette,
			true,
			false);

		const std::string badge_title = champion_club != nullptr
			? (!champion_club->badge_name.empty() ? champion_club->badge_name : champion_club->name)
			: "Grand Crown";
		draw_centered_text(
			list, resources, session.mono_font,
			labrador::RectangleF(badge_panel.x + 12.0f, 162.0f, badge_panel.width - 24.0f, 18.0f),
			truncate_text(
				resources, session.mono_font, badge_title, badge_panel.width - 28.0f, cam_scale),
			palette.accent);
		draw_accessible_small_centered(
			list, resources, session.small_font,
			labrador::RectangleF(badge_panel.x + 12.0f, 181.0f, badge_panel.width - 24.0f, 14.0f),
			session.pack.display_name, badge_panel.width - 28.0f, palette.text_muted);

		// Stats summary panel
		const labrador::RectangleF stats_panel(16.0f, 210.0f, 256.0f, 178.0f);
		draw_panel(list, stats_panel, palette.border, palette.panel, 1.5f);

		draw_accessible_small_centered(
			list, resources, session.small_font,
			labrador::RectangleF(stats_panel.x, stats_panel.y + 7.0f, stats_panel.width, 14.0f),
			"CAMPAIGN SUMMARY", stats_panel.width - 16.0f, palette.text_muted);
		list.draw_rect(
			labrador::RectangleF(28.0f, 234.0f, 232.0f, 1.0f),
			palette.border.premultiplied(0.6f));

		const std::string record_text =
			std::to_string(session.save.wins) + "W-" +
			std::to_string(session.save.losses) + "L-" +
			std::to_string(session.save.draws) + "D";
		draw_stat_row(
			list, resources, session.mono_font, 242.0f,
			"RECORD", record_text, palette, palette.text);

		const std::string badges_text =
			std::to_string(session.save.earned_badge_club_ids.size()) + "/" +
			std::to_string(session.pack.clubs.size());
		draw_stat_row(
			list, resources, session.mono_font, 266.0f,
			"BADGES", badges_text, palette, palette.accent);

		draw_stat_row(
			list, resources, session.mono_font, 290.0f,
			truncate_text(resources, session.mono_font, session.pack.currency_name, 120.0f, cam_scale),
			std::to_string(session.save.currency), palette, palette.success);

		const int owned_unique = world::collection_unique_owned(session.save, session.pack);
		const int total_unique = world::collection_total_unique(session.pack);
		const int pct = total_unique > 0
			? std::clamp(
				static_cast<int>(std::lround(
					(static_cast<double>(owned_unique) * 100.0) /
					static_cast<double>(total_unique))),
				0, 100)
			: 0;
		const std::string collection_text =
			std::to_string(owned_unique) + "/" + std::to_string(total_unique) +
			" (" + std::to_string(pct) + "%)";
		draw_stat_row(
			list, resources, session.mono_font, 314.0f,
			"COLLECTION", collection_text, palette, palette.text);

		// Collection progress bar
		const labrador::RectangleF bar(28.0f, 342.0f, 232.0f, 16.0f);
		draw_panel(list, bar, palette.border, palette.bg, 1.5f);
		if (total_unique > 0 && owned_unique > 0)
		{
			const float frac = std::clamp(
				static_cast<float>(owned_unique) / static_cast<float>(total_unique),
				0.0f, 1.0f);
			const float fill_w = std::floor((bar.width - 4.0f) * frac);
			if (fill_w > 0.0f)
			{
				list.draw_rect(
					labrador::RectangleF(bar.x + 2.0f, bar.y + 2.0f, fill_w, bar.height - 4.0f),
					pct >= 100 ? palette.accent : palette.success);
			}
		}

		// Master League / NG+ summary line inside stats panel
		const std::string ng_line = (session.save.master_league_tier > 0)
			? ("MASTER TIER " + std::to_string(session.save.master_league_tier) +
				"  |  DEF: " + std::to_string(session.save.title_defenses) +
				"  |  NG+: " + std::to_string(session.save.ng_plus_badge_club_ids.size()) +
				"/" + std::to_string(session.pack.clubs.size()))
			: "Master League (NG+) unlocked!";
		draw_accessible_small_centered(
			list, resources, session.small_font,
			labrador::RectangleF(24.0f, 364.0f, 240.0f, 16.0f),
			ng_line, 236.0f, palette.accent);

		// Footer hint + buttons
		const bool can_master = can_advance_master_league(session.save, session.pack);
		const bool needs_ng_badges =
			world::can_enter_master_league(session.save) &&
			session.save.master_league_tier > 0 &&
			!can_master;
		draw_accessible_small_centered(
			list, resources, session.small_font,
			labrador::RectangleF(16.0f, 396.0f + eh, 256.0f, 16.0f),
			can_master
				? "Harder decks, 1.5x rewards & Title Defense!"
				: (needs_ng_badges
					? "Earn all NG+ club badges for next Master Tier!"
					: "Rematches, boosters & decks remain open!"),
			248.0f, palette.text_muted);

		if (can_master)
		{
			const std::string master_label =
				master_league_label(session.save.master_league_tier);
			const labrador::RectangleF m_rect = offset_rect_y(master_league_btn, eh);
			const labrador::RectangleF c_rect = offset_rect_y(continue_split_btn, eh);
			draw_button(
				list, resources, session.small_font, m_rect,
				master_label, palette, true, false, true);
			draw_button(
				list, resources, session.mono_font, c_rect,
				"CONTINUE POST-GAME", palette, true, false, false);

			if (session.last_ui_input().show_focus_ring())
			{
				draw_focus_ring(
					list,
					(this->focus_index_ == 0) ? m_rect : c_rect,
					palette,
					focus_pulse);
			}
		}
		else
		{
			draw_button(
				list, resources, session.mono_font, offset_rect_y(continue_btn, eh),
				"CONTINUE POST-GAME", palette, true, false, true);

			if (session.last_ui_input().show_focus_ring())
			{
				draw_focus_ring(list, offset_rect_y(continue_btn, eh), palette, focus_pulse);
			}
		}

		session.draw_status_banner(list, resources, this->view_height_);
	}
}
