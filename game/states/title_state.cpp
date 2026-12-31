#include "game/states/title_state.h"

#include "engine/core/state_context.h"
#include "engine/input/keyboard.h"
#include "engine/math/rectanglef.h"
#include "engine/render/render_resources.h"
#include "game/states/club_overworld_state.h"
#include "game/states/duel_state.h"
#include "game/states/settings_state.h"
#include "game/states/starter_picker_state.h"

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
		const labrador::RectangleF continue_btn(24.0f, 278.0f, 240.0f, 36.0f);
		const labrador::RectangleF new_game_btn(24.0f, 320.0f, 240.0f, 36.0f);
		const labrador::RectangleF tutorial_btn(24.0f, 362.0f, 240.0f, 36.0f);
		const labrador::RectangleF settings_btn(24.0f, 404.0f, 240.0f, 36.0f);
		const labrador::RectangleF quit_btn(24.0f, 446.0f, 240.0f, 36.0f);

		const labrador::RectangleF modal_panel(20.0f, 166.0f, 248.0f, 174.0f);
		const labrador::RectangleF modal_start_btn(32.0f, 286.0f, 108.0f, 40.0f);
		const labrador::RectangleF modal_cancel_btn(148.0f, 286.0f, 108.0f, 40.0f);

		void draw_crest_diamond(
			labrador::DrawList& list,
			const labrador::Vector2F& center,
			float half_w,
			float half_h,
			const labrador::Colour& border,
			const labrador::Colour& fill)
		{
			const std::array<labrador::Vector2F, 4> outer = {{
				labrador::Vector2F(center.x, center.y - half_h - 1.5f),
				labrador::Vector2F(center.x + half_w + 1.5f, center.y),
				labrador::Vector2F(center.x, center.y + half_h + 1.5f),
				labrador::Vector2F(center.x - half_w - 1.5f, center.y),
			}};
			list.draw_polygon(outer, border);

			const std::array<labrador::Vector2F, 4> inner = {{
				labrador::Vector2F(center.x, center.y - half_h),
				labrador::Vector2F(center.x + half_w, center.y),
				labrador::Vector2F(center.x, center.y + half_h),
				labrador::Vector2F(center.x - half_w, center.y),
			}};
			list.draw_polygon(inner, fill);
		}
	}

	TitleState::TitleState(labrador::Application* app, bool enable_saves)
		: app_(app)
		, enable_saves_(enable_saves)
		, session_(std::make_shared<GameSession>())
	{
		if (this->app_ == nullptr)
		{
			throw std::invalid_argument("TitleState requires a non-null Application.");
		}
	}

	TitleState::TitleState(std::shared_ptr<GameSession> session)
		: app_(session != nullptr ? session->app : nullptr)
		, enable_saves_(session != nullptr ? session->enable_saves : true)
		, session_(std::move(session))
	{
		if (this->session_ == nullptr)
		{
			throw std::invalid_argument("TitleState requires a non-null GameSession.");
		}
	}

	void TitleState::init()
	{
		if (!this->session_->initialized)
		{
			this->session_->init(this->app_, this->enable_saves_);
		}
		if (this->app_ == nullptr)
		{
			this->app_ = this->session_->app;
		}
		this->confirm_overwrite_ = false;
		this->session_->audio.request_bgm(BgmTrack::club);
		this->refresh_view();
	}

	void TitleState::on_resume()
	{
		this->confirm_overwrite_ = false;
		this->session_->audio.request_bgm(BgmTrack::club);
		this->refresh_view();
	}

	void TitleState::refresh_view()
	{
		if (this->app_ == nullptr)
		{
			return;
		}
		const labrador::Vector2F resolution =
			this->app_->resolution_manager()->resolution_vec();
		const PortraitView view = compute_portrait_view(resolution);
		this->viewport_ = view.viewport;
		this->camera_ = view.camera;
		this->view_height_ = view.logical_h;
	}

	void TitleState::open_overwrite_modal()
	{
		const labrador::RenderResources* resources = this->app_->render_resources();
		this->overwrite_message_ = resources->wrap_text(
			this->session_->mono_font,
			"Starting a new game replaces your saved campaign progress.",
			216.0f);
		this->confirm_overwrite_ = true;
	}

	void TitleState::enter_starter_picker()
	{
		this->confirm_overwrite_ = false;
		this->context()->transition_to(std::make_unique<StarterPickerState>(this->session_, true));
	}

	void TitleState::enter_club_hall()
	{
		this->confirm_overwrite_ = false;
		this->context()->transition_to(std::make_unique<ClubOverworldState>(this->session_));
	}

	void TitleState::enter_tutorial()
	{
		this->confirm_overwrite_ = false;
		this->context()->push(DuelState::create_tutorial(this->session_));
	}

	void TitleState::open_settings()
	{
		this->confirm_overwrite_ = false;
		this->context()->push(std::make_unique<SettingsState>(
			this->session_,
			this->session_->has_existing_save,
			[this]()
			{
				this->confirm_overwrite_ = false;
			}));
	}

	void TitleState::update(float dt)
	{
		this->session_->poll_audio(dt);
		this->anim_time_ += dt;

		const labrador::Keyboard& keyboard = *this->app_->keyboard();
		const PointerSnapshot ptr = this->pointer_.update(
			dt, *this->app_->mouse(), *this->app_->touch(),
			this->camera_, this->viewport_);

		if (keyboard.pressed(labrador::Key::escape))
		{
			if (this->confirm_overwrite_)
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->confirm_overwrite_ = false;
			}
			else
			{
				this->app_->quit();
			}
			return;
		}

		if (!ptr.tap_released)
		{
			return;
		}

		if (this->confirm_overwrite_)
		{
			if (contains(modal_start_btn, ptr.pos))
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->enter_starter_picker();
			}
			else if (contains(modal_cancel_btn, ptr.pos) || !contains(modal_panel, ptr.pos))
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->confirm_overwrite_ = false;
			}
			return;
		}

		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		if (contains(offset_rect_y(continue_btn, eh), ptr.pos) && this->session_->has_existing_save)
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->enter_club_hall();
			return;
		}
		if (contains(offset_rect_y(new_game_btn, eh), ptr.pos))
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			if (this->session_->has_existing_save)
			{
				this->open_overwrite_modal();
			}
			else
			{
				this->enter_starter_picker();
			}
			return;
		}
		if (contains(offset_rect_y(tutorial_btn, eh), ptr.pos))
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->enter_tutorial();
			return;
		}
		if (contains(offset_rect_y(settings_btn, eh), ptr.pos))
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->open_settings();
			return;
		}
		if (contains(offset_rect_y(quit_btn, eh), ptr.pos))
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->app_->quit();
		}
	}

	void TitleState::on_window_size_changed(int, int)
	{
		this->refresh_view();
	}

	void TitleState::draw(labrador::Renderer& renderer) const
	{
		renderer.set_view_count(1);
		labrador::DrawList list = renderer.view(0);
		if (!list.valid())
		{
			return;
		}

		const GameSession& session = *this->session_;
		const PaletteColours& palette = session.palette;
		const labrador::RenderResources& resources = *this->app_->render_resources();

		list.set_viewport(this->viewport_);
		list.set_camera(this->camera_);
		list.set_filter(labrador::TextureFilter::point);

		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const float mid_eh = std::floor(eh * 0.4f);

		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
			palette.bg);
		draw_panel(
			list,
			labrador::RectangleF(6.0f, 6.0f, logical_width - 12.0f, this->view_height_ - 12.0f),
			palette.panel_alt,
			palette.bg,
			1.5f);

		// Stylized crest banner
		const labrador::RectangleF banner(16.0f, 18.0f, 256.0f, 110.0f);
		draw_panel(list, banner, palette.accent, palette.panel, 2.5f);
		draw_foil_shimmer(list, banner, this->anim_time_, session.save.reduce_motion);
		list.draw_rect(
			labrador::RectangleF(banner.x + 6.0f, banner.y + 6.0f, banner.width - 12.0f, 3.0f),
			palette.accent.premultiplied(0.55f));
		list.draw_rect(
			labrador::RectangleF(
				banner.x + 6.0f, banner.y + banner.height - 9.0f, banner.width - 12.0f, 3.0f),
			palette.accent.premultiplied(0.55f));

		const labrador::Vector2F crest_center(logical_width * 0.5f, 39.0f);
		draw_crest_diamond(list, crest_center, 11.0f, 11.0f, palette.text, palette.accent);
		draw_crest_diamond(list, crest_center, 5.0f, 5.0f, palette.panel, palette.mana_colors[1]);
		list.draw_rect(labrador::RectangleF(crest_center.x - 36.0f, crest_center.y - 1.0f, 18.0f, 2.0f),
			palette.border);
		list.draw_rect(labrador::RectangleF(crest_center.x + 18.0f, crest_center.y - 1.0f, 18.0f, 2.0f),
			palette.border);

		draw_centered_text(
			list, resources, session.title_font,
			labrador::RectangleF(banner.x, 54.0f, banner.width, 28.0f),
			"MANACLUB", palette.accent);
		draw_centered_text(
			list, resources, session.mono_font,
			labrador::RectangleF(banner.x + 8.0f, 82.0f, banner.width - 16.0f, 18.0f),
			truncate_text(resources, session.mono_font, session.pack.display_name, banner.width - 20.0f),
			palette.text);
		draw_centered_text(
			list, resources, session.small_font,
			labrador::RectangleF(banner.x, 102.0f, banner.width, 14.0f),
			"CLUB CARD RPG", palette.text_muted);

		// Badge preview strip
		const labrador::RectangleF badge_panel(16.0f, 138.0f + mid_eh, 256.0f, 78.0f);
		draw_panel(list, badge_panel, palette.border, palette.panel_alt, 1.5f);
		const std::string badge_header = session.has_existing_save
			? ("CLUB BADGES  " +
				std::to_string(session.save.earned_badge_club_ids.size()) + "/" +
				std::to_string(session.pack.clubs.size()))
			: "CLUB BADGES";
		draw_centered_text(
			list, resources, session.small_font,
			labrador::RectangleF(badge_panel.x, badge_panel.y + 6.0f, badge_panel.width, 14.0f),
			badge_header, palette.text_muted);

		const std::size_t club_count = session.pack.clubs.size();
		if (club_count > 0)
		{
			const float max_row_w = badge_panel.width - 24.0f;
			const float gap = club_count <= 4 ? 12.0f : (club_count <= 6 ? 6.0f : 4.0f);
			const float count_f = static_cast<float>(club_count);
			const float raw_size = (max_row_w - gap * (count_f - 1.0f)) / count_f;
			const float badge_size = std::clamp(raw_size, 20.0f, 38.0f);
			const float total_w = badge_size * count_f + gap * (count_f - 1.0f);
			float bx = std::floor(badge_panel.x + (badge_panel.width - total_w) * 0.5f);
			const float by = std::floor(badge_panel.y + 26.0f + (44.0f - badge_size) * 0.5f);

			for (const world::ClubDef& club : session.pack.clubs)
			{
				const bool earned = world::has_club_badge(session.save, club.id);
				const bool locked = !earned &&
					!world::is_club_unlocked(session.save, session.pack, club.id);
				const std::string_view badge_key =
					!club.badge_art.empty() ? std::string_view(club.badge_art) : std::string_view(club.id);
				draw_badge_box(
					list,
					resources,
					session.small_font,
					&session.assets,
					badge_key,
					labrador::RectangleF(bx, by, badge_size, badge_size),
					palette,
					earned,
					locked);
				bx += badge_size + gap;
			}
		}

		// Save summary or tagline
		const labrador::RectangleF summary_panel(16.0f, 226.0f + mid_eh, 256.0f, 46.0f);
		draw_panel(list, summary_panel, palette.border, palette.panel, 1.5f);
		if (session.has_existing_save)
		{
			std::string record_line =
				std::to_string(session.save.wins) + "W-" +
				std::to_string(session.save.losses) + "L";
			if (session.save.draws > 0)
			{
				record_line += "-" + std::to_string(session.save.draws) + "D";
			}
			record_line += "  |  " + std::to_string(session.save.currency) + " " +
				session.pack.currency_name;
			draw_centered_text(
				list, resources, session.mono_font,
				labrador::RectangleF(summary_panel.x + 6.0f, summary_panel.y + 6.0f,
					summary_panel.width - 12.0f, 18.0f),
				truncate_text(resources, session.mono_font, record_line, summary_panel.width - 16.0f),
				palette.text);

			const int unique_owned = world::collection_unique_owned(session.save, session.pack);
			const int total_unique = world::collection_total_unique(session.pack);
			const std::string progress_line =
				"Badges: " + std::to_string(session.save.earned_badge_club_ids.size()) + "/" +
				std::to_string(session.pack.clubs.size()) +
				"  Cards: " + std::to_string(unique_owned) + "/" + std::to_string(total_unique);
			draw_centered_text(
				list, resources, session.small_font,
				labrador::RectangleF(summary_panel.x + 6.0f, summary_panel.y + 26.0f,
					summary_panel.width - 12.0f, 14.0f),
				progress_line,
				session.save.champion_defeated ? palette.accent : palette.success);
		}
		else
		{
			draw_centered_text(
				list, resources, session.mono_font,
				labrador::RectangleF(summary_panel.x + 6.0f, summary_panel.y + 6.0f,
					summary_panel.width - 12.0f, 18.0f),
				"CHALLENGE EVERY CLUB", palette.text);
			draw_centered_text(
				list, resources, session.small_font,
				labrador::RectangleF(summary_panel.x + 6.0f, summary_panel.y + 26.0f,
					summary_panel.width - 12.0f, 14.0f),
				"Pick a starter deck and earn every crest!",
				palette.text_muted);
		}

		// Primary action buttons
		draw_button(
			list, resources, session.mono_font, offset_rect_y(continue_btn, eh),
			"CONTINUE", palette,
			session.has_existing_save, false, session.has_existing_save);
		draw_button(
			list, resources, session.mono_font, offset_rect_y(new_game_btn, eh),
			"NEW GAME", palette,
			true, false, !session.has_existing_save);
		draw_button(
			list, resources, session.mono_font, offset_rect_y(tutorial_btn, eh),
			"TUTORIAL", palette);
		draw_button(
			list, resources, session.mono_font, offset_rect_y(settings_btn, eh),
			"SETTINGS", palette);
		draw_button(
			list, resources, session.mono_font, offset_rect_y(quit_btn, eh),
			"QUIT", palette);

		// Subtle 5-color mana pip ornament along footer
		const float pip_step = 18.0f;
		const float pip_start_x = logical_width * 0.5f - pip_step * 2.0f;
		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			const char sym = rules::to_char(static_cast<rules::ManaColor>(c));
			draw_mana_pip(
				list, resources, session.small_font,
				labrador::Vector2F(pip_start_x + static_cast<float>(c) * pip_step, 496.0f + eh),
				palette.mana_colors[c],
				std::string(1, sym),
				4.5f);
		}

		// Overwrite save confirmation modal
		if (this->confirm_overwrite_)
		{
			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				labrador::Colour::black.premultiplied(0.76f));
			draw_panel(list, modal_panel, palette.danger, palette.panel, 2.5f);
			draw_centered_text(
				list, resources, session.title_font,
				labrador::RectangleF(modal_panel.x, modal_panel.y + 12.0f, modal_panel.width, 26.0f),
				"OVERWRITE SAVE?", palette.accent);
			draw_panel(
				list,
				labrador::RectangleF(modal_panel.x + 12.0f, modal_panel.y + 46.0f,
					modal_panel.width - 24.0f, 64.0f),
				palette.border, palette.panel_alt, 1.0f);
			draw_ui_text(
				list,
				session.mono_font,
				this->overwrite_message_,
				labrador::Vector2F(modal_panel.x + 20.0f, modal_panel.y + 56.0f),
				palette.text);
			draw_button(
				list, resources, session.mono_font, modal_start_btn,
				"START NEW", palette, true, false, true);
			draw_button(
				list, resources, session.mono_font, modal_cancel_btn,
				"CANCEL", palette);
		}
	}
}
