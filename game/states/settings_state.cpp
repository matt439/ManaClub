#include "game/states/settings_state.h"

#include "engine/core/state_context.h"
#include "engine/input/keyboard.h"
#include "engine/math/rectanglef.h"
#include "engine/render/render_resources.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>

namespace manaclub::game
{
	namespace
	{
		const labrador::RectangleF sfx_minus_btn(20.0f, 76.0f, 40.0f, 26.0f);
		const labrador::RectangleF sfx_bar_rect(68.0f, 79.0f, 152.0f, 20.0f);
		const labrador::RectangleF sfx_plus_btn(228.0f, 76.0f, 40.0f, 26.0f);

		const labrador::RectangleF music_minus_btn(20.0f, 125.0f, 40.0f, 26.0f);
		const labrador::RectangleF music_bar_rect(68.0f, 128.0f, 152.0f, 20.0f);
		const labrador::RectangleF music_plus_btn(228.0f, 125.0f, 40.0f, 26.0f);

		const labrador::RectangleF mute_btn(20.0f, 158.0f, 248.0f, 30.0f);
		const labrador::RectangleF display_filter_btn(20.0f, 232.0f, 248.0f, 30.0f);
		const labrador::RectangleF reduce_motion_btn(20.0f, 267.0f, 248.0f, 30.0f);
		const labrador::RectangleF ai_speed_btn(20.0f, 302.0f, 248.0f, 30.0f);
		const labrador::RectangleF pack_switch_btn(20.0f, 337.0f, 248.0f, 30.0f);
		const labrador::RectangleF reset_btn(20.0f, 390.0f, 248.0f, 40.0f);
		const labrador::RectangleF back_btn(20.0f, 452.0f, 248.0f, 42.0f);

		const char* display_filter_label(world::DisplayFilter f) noexcept
		{
			switch (f)
			{
			case world::DisplayFilter::off: return "DISPLAY: OFF";
			case world::DisplayFilter::lcd: return "DISPLAY: HANDHELD LCD";
			case world::DisplayFilter::crt: return "DISPLAY: RETRO CRT";
			}
			return "DISPLAY: OFF";
		}

		const labrador::RectangleF modal_panel(20.0f, 158.0f, 248.0f, 192.0f);
		const labrador::RectangleF modal_confirm_btn(30.0f, 294.0f, 116.0f, 40.0f);
		const labrador::RectangleF modal_cancel_btn(152.0f, 294.0f, 106.0f, 40.0f);

		float step_volume(float current, int step_delta) noexcept
		{
			const int step = std::clamp(
				static_cast<int>(std::lround(std::clamp(current, 0.0f, 1.0f) * 10.0f)) + step_delta,
				0,
				10);
			return static_cast<float>(step) * 0.1f;
		}

		int volume_percent(float value) noexcept
		{
			return static_cast<int>(std::lround(std::clamp(value, 0.0f, 1.0f) * 100.0f));
		}

		void draw_volume_bar(
			labrador::DrawList& list,
			const labrador::RectangleF& rect,
			float volume,
			bool muted,
			const PaletteColours& palette)
		{
			draw_panel(list, rect, palette.border, palette.bg, 1.5f);
			const int filled_steps = std::clamp(
				static_cast<int>(std::lround(std::clamp(volume, 0.0f, 1.0f) * 10.0f)),
				0,
				10);
			constexpr int total_steps = 10;
			const float inner_x = rect.x + 3.0f;
			const float inner_y = rect.y + 3.0f;
			const float inner_w = rect.width - 6.0f;
			const float inner_h = rect.height - 6.0f;
			const float gap = 2.0f;
			const float seg_w = (inner_w - gap * static_cast<float>(total_steps - 1)) /
				static_cast<float>(total_steps);

			const labrador::Colour fill_colour = muted ? palette.text_muted : palette.accent;
			for (int i = 0; i < total_steps; ++i)
			{
				const float sx = inner_x + static_cast<float>(i) * (seg_w + gap);
				list.draw_rect(
					labrador::RectangleF(sx, inner_y, seg_w, inner_h),
					i < filled_steps ? fill_colour : palette.panel_alt);
			}
		}
	}

	SettingsState::SettingsState(
		std::shared_ptr<GameSession> session,
		bool allow_reset_save,
		std::function<void()> on_reset_save)
		: session_(std::move(session))
		, allow_reset_save_(allow_reset_save)
		, on_reset_save_(std::move(on_reset_save))
	{
		if (this->session_ == nullptr)
		{
			throw std::invalid_argument("SettingsState requires a non-null GameSession.");
		}
	}

	void SettingsState::init()
	{
		this->confirm_reset_ = false;
		this->refresh_view();
	}

	void SettingsState::refresh_view()
	{
		if (this->session_->app == nullptr)
		{
			return;
		}
		const labrador::Vector2F resolution =
			this->session_->app->resolution_manager()->resolution_vec();
		const PortraitView view = compute_portrait_view(resolution);
		this->viewport_ = view.viewport;
		this->camera_ = view.camera;
		this->view_height_ = view.logical_h;
	}

	void SettingsState::persist_if_saved()
	{
		// Avoid creating an empty save file on disk when tweaking volume from a
		// fresh Title screen before the player picks a starter deck.
		if (this->session_->has_existing_save)
		{
			this->session_->persist_save();
		}
	}

	void SettingsState::adjust_sfx_volume(int step_delta)
	{
		this->session_->save.sfx_volume =
			step_volume(this->session_->save.sfx_volume, step_delta);
		this->session_->apply_audio_settings();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->persist_if_saved();
	}

	void SettingsState::adjust_music_volume(int step_delta)
	{
		this->session_->save.music_volume =
			step_volume(this->session_->save.music_volume, step_delta);
		this->session_->apply_audio_settings();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->persist_if_saved();
	}

	void SettingsState::toggle_muted()
	{
		this->session_->save.muted = !this->session_->save.muted;
		this->session_->apply_audio_settings();
		if (!this->session_->save.muted)
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
		}
		this->persist_if_saved();
	}

	void SettingsState::cycle_display_filter()
	{
		auto& f = this->session_->save.display_filter;
		switch (f)
		{
		case world::DisplayFilter::off: f = world::DisplayFilter::lcd; break;
		case world::DisplayFilter::lcd: f = world::DisplayFilter::crt; break;
		case world::DisplayFilter::crt: f = world::DisplayFilter::off; break;
		}
		this->session_->sync_post_fx();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->persist_if_saved();
	}

	void SettingsState::toggle_reduce_motion()
	{
		this->session_->save.reduce_motion = !this->session_->save.reduce_motion;
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->persist_if_saved();
	}

	void SettingsState::toggle_ai_speed()
	{
		this->session_->save.ai_speed =
			(this->session_->save.ai_speed == world::AiSpeed::fast)
				? world::AiSpeed::normal
				: world::AiSpeed::fast;
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->persist_if_saved();
	}

	void SettingsState::cycle_pack()
	{
		const auto& packs = this->session_->available_packs;
		if (packs.size() < 2)
		{
			return;
		}
		std::size_t current_idx = 0;
		for (std::size_t i = 0; i < packs.size(); ++i)
		{
			if (packs[i].id == this->session_->active_pack_id)
			{
				current_idx = i;
				break;
			}
		}
		const std::size_t next_idx = (current_idx + 1) % packs.size();
		this->session_->switch_pack(packs[next_idx].id);
		this->allow_reset_save_ = this->session_->has_existing_save;
		this->session_->audio.play_sfx(SfxId::ui_tap);
		if (this->on_reset_save_)
		{
			this->on_reset_save_();
		}
		this->context()->pop();
	}

	void SettingsState::open_reset_modal()
	{
		const labrador::RenderResources* resources = this->session_->app->render_resources();
		this->reset_message_ = resources->wrap_text(
			this->session_->mono_font,
			"All badges, cards, custom decks, and coins for this pack will be deleted.",
			214.0f);
		this->confirm_reset_ = true;
	}

	void SettingsState::confirm_reset_save()
	{
		this->session_->reset_save();
		this->confirm_reset_ = false;
		if (this->on_reset_save_)
		{
			this->on_reset_save_();
		}
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->context()->pop();
	}

	void SettingsState::update(float dt)
	{
		this->session_->poll_audio(dt);

		const labrador::Keyboard& keyboard = *this->session_->app->keyboard();
		const PointerSnapshot ptr = this->pointer_.update(
			dt, *this->session_->app->mouse(), *this->session_->app->touch(),
			this->camera_, this->viewport_);

		if (keyboard.pressed(labrador::Key::escape))
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			if (this->confirm_reset_)
			{
				this->confirm_reset_ = false;
			}
			else
			{
				this->context()->pop();
			}
			return;
		}

		if (!ptr.tap_released)
		{
			return;
		}

		if (this->confirm_reset_)
		{
			if (contains(modal_confirm_btn, ptr.pos))
			{
				this->confirm_reset_save();
			}
			else if (contains(modal_cancel_btn, ptr.pos) || !contains(modal_panel, ptr.pos))
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->confirm_reset_ = false;
			}
			return;
		}

		if (contains(sfx_minus_btn, ptr.pos))
		{
			this->adjust_sfx_volume(-1);
			return;
		}
		if (contains(sfx_plus_btn, ptr.pos))
		{
			this->adjust_sfx_volume(1);
			return;
		}
		if (contains(music_minus_btn, ptr.pos))
		{
			this->adjust_music_volume(-1);
			return;
		}
		if (contains(music_plus_btn, ptr.pos))
		{
			this->adjust_music_volume(1);
			return;
		}
		if (contains(mute_btn, ptr.pos))
		{
			this->toggle_muted();
			return;
		}
		if (contains(display_filter_btn, ptr.pos))
		{
			this->cycle_display_filter();
			return;
		}
		if (contains(reduce_motion_btn, ptr.pos))
		{
			this->toggle_reduce_motion();
			return;
		}
		if (contains(ai_speed_btn, ptr.pos))
		{
			this->toggle_ai_speed();
			return;
		}
		if (this->session_->available_packs.size() >= 2 &&
			contains(pack_switch_btn, ptr.pos))
		{
			this->cycle_pack();
			return;
		}
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		if (this->allow_reset_save_ && contains(offset_rect_y(reset_btn, eh), ptr.pos))
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->open_reset_modal();
			return;
		}
		if (contains(offset_rect_y(back_btn, eh), ptr.pos))
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->context()->pop();
		}
	}

	void SettingsState::on_window_size_changed(int, int)
	{
		this->refresh_view();
	}

	void SettingsState::draw(labrador::Renderer& renderer) const
	{
		renderer.set_view_count(1);
		labrador::DrawList list = renderer.view(0);
		if (!list.valid())
		{
			return;
		}

		const GameSession& session = *this->session_;
		const PaletteColours& palette = session.palette;
		const labrador::RenderResources& resources = *this->session_->app->render_resources();

		list.set_viewport(this->viewport_);
		list.set_camera(this->camera_);
		list.set_filter(labrador::TextureFilter::point);

		const float eh = std::max(0.0f, this->view_height_ - logical_height);

		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
			palette.bg);

		// Header
		draw_panel(list, labrador::RectangleF(12.0f, 8.0f, 264.0f, 40.0f),
			palette.border, palette.panel, 1.5f);
		draw_centered_text(
			list, resources, session.title_font,
			labrador::RectangleF(12.0f, 9.0f, 264.0f, 22.0f),
			"SETTINGS", palette.accent);
		draw_centered_text(
			list, resources, session.small_font,
			labrador::RectangleF(12.0f, 31.0f, 264.0f, 14.0f),
			session.pack.display_name, palette.text_muted);

		// Audio controls panel
		draw_panel(list, labrador::RectangleF(12.0f, 54.0f, 264.0f, 154.0f),
			palette.border, palette.panel, 1.5f);

		// SFX volume
		draw_ui_text(
			list,
			session.mono_font, "SFX VOLUME",
			labrador::Vector2F(22.0f, 59.0f), palette.text);
		const std::string sfx_pct = std::to_string(volume_percent(session.save.sfx_volume)) + "%";
		const float sfx_pct_w = resources.measure_text(session.mono_font, sfx_pct).x;
		draw_ui_text(
			list,
			session.mono_font, sfx_pct,
			labrador::Vector2F(std::floor(266.0f - sfx_pct_w), 59.0f),
			session.save.muted ? palette.text_muted : palette.accent);
		draw_button(list, resources, session.mono_font, sfx_minus_btn, "-", palette,
			session.save.sfx_volume > 0.001f);
		draw_volume_bar(list, sfx_bar_rect, session.save.sfx_volume, session.save.muted, palette);
		draw_button(list, resources, session.mono_font, sfx_plus_btn, "+", palette,
			session.save.sfx_volume < 0.999f);

		// Music volume
		draw_ui_text(
			list,
			session.mono_font, "MUSIC VOLUME",
			labrador::Vector2F(22.0f, 108.0f), palette.text);
		const std::string music_pct = std::to_string(volume_percent(session.save.music_volume)) + "%";
		const float music_pct_w = resources.measure_text(session.mono_font, music_pct).x;
		draw_ui_text(
			list,
			session.mono_font, music_pct,
			labrador::Vector2F(std::floor(266.0f - music_pct_w), 108.0f),
			session.save.muted ? palette.text_muted : palette.accent);
		draw_button(list, resources, session.mono_font, music_minus_btn, "-", palette,
			session.save.music_volume > 0.001f);
		draw_volume_bar(list, music_bar_rect, session.save.music_volume, session.save.muted, palette);
		draw_button(list, resources, session.mono_font, music_plus_btn, "+", palette,
			session.save.music_volume < 0.999f);

		// Mute toggle
		draw_button(
			list, resources, session.mono_font, mute_btn,
			session.save.muted ? "MUTED: ON" : "MUTED: OFF",
			palette, true, session.save.muted, false);

		draw_centered_text(
			list, resources, session.small_font,
			labrador::RectangleF(20.0f, 191.0f, 248.0f, 14.0f),
			session.audio.unlocked() ? "Audio active" : "Tap to unlock browser audio",
			palette.text_muted);

		// Display, Accessibility, AI Speed & Pack panel
		const bool has_pack_switcher = session.available_packs.size() >= 2;
		const float display_panel_h = has_pack_switcher ? 160.0f : 126.0f;
		draw_panel(list, labrador::RectangleF(12.0f, 214.0f, 264.0f, display_panel_h),
			palette.border, palette.panel, 1.5f);
		draw_centered_text(
			list, resources, session.small_font,
			labrador::RectangleF(20.0f, 217.0f, 248.0f, 12.0f),
			"GAMEPLAY & DISPLAY", palette.text_muted);
		draw_button(
			list, resources, session.mono_font, display_filter_btn,
			display_filter_label(session.save.display_filter),
			palette, true, session.save.display_filter != world::DisplayFilter::off, false);
		draw_button(
			list, resources, session.mono_font, reduce_motion_btn,
			session.save.reduce_motion ? "REDUCE MOTION: ON" : "REDUCE MOTION: OFF",
			palette, true, session.save.reduce_motion, false);
		const bool fast_ai = session.save.ai_speed == world::AiSpeed::fast;
		draw_button(
			list, resources, session.mono_font, ai_speed_btn,
			fast_ai ? "AI SPEED: FAST" : "AI SPEED: NORMAL",
			palette, true, fast_ai, false);
		if (has_pack_switcher)
		{
			const std::string pack_label =
				"PACK: " + truncate_text(resources, session.small_font,
					session.pack.display_name, 168.0f) + "  >";
			draw_button(
				list, resources, session.small_font, pack_switch_btn,
				pack_label, palette, true, false, false);
		}

		// Danger zone (Reset Save)
		if (this->allow_reset_save_)
		{
			const labrador::RectangleF reset_rect = offset_rect_y(reset_btn, eh);
			draw_panel(list, labrador::RectangleF(12.0f, 382.0f + eh, 264.0f, 56.0f),
				palette.danger.premultiplied(0.7f), palette.panel_alt, 1.5f);
			draw_panel(list, reset_rect, palette.danger, palette.panel, 1.5f);
			draw_centered_text(
				list, resources, session.mono_font, reset_rect,
				"RESET SAVE", palette.danger);
		}

		// Footer Back button
		draw_button(list, resources, session.mono_font, offset_rect_y(back_btn, eh), "BACK", palette, true, false, true);

		// Two-step Reset Save confirmation modal
		if (this->confirm_reset_)
		{
			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				labrador::Colour::black.premultiplied(0.78f));
			draw_panel(list, modal_panel, palette.danger, palette.panel, 2.5f);
			draw_centered_text(
				list, resources, session.mono_font,
				labrador::RectangleF(modal_panel.x, modal_panel.y + 14.0f, modal_panel.width, 22.0f),
				"DELETE ALL PROGRESS?", palette.danger);
			draw_panel(
				list,
				labrador::RectangleF(modal_panel.x + 12.0f, modal_panel.y + 42.0f,
					modal_panel.width - 24.0f, 82.0f),
				palette.border, palette.panel_alt, 1.0f);
			draw_ui_text(
				list,
				session.mono_font,
				this->reset_message_,
				labrador::Vector2F(modal_panel.x + 20.0f, modal_panel.y + 52.0f),
				palette.text);

			draw_panel(list, modal_confirm_btn, palette.text, palette.danger, 1.5f);
			draw_centered_text(
				list, resources, session.mono_font, modal_confirm_btn,
				"RESET NOW", contrasting_ink(palette.danger));
			draw_button(
				list, resources, session.mono_font, modal_cancel_btn,
				"CANCEL", palette);
		}
	}
}
