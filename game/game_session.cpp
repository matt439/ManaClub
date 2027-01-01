#include "game/game_session.h"

#include "engine/app/content_root.h"
#include "engine/app/motion_preference.h"
#include "engine/input/keyboard.h"
#include "engine/input/mouse.h"
#include "engine/input/touch.h"
#include "engine/render/render_resources.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <string>

#if defined(__EMSCRIPTEN__)
#include <emscripten/em_js.h>

EM_JS(void, manaclub_sync_web_bg, (int r, int g, int b), {
	const hex = "#" + [r, g, b].map((c) =>
		Math.max(0, Math.min(255, c | 0)).toString(16).padStart(2, "0")
	).join("");
	document.documentElement.style.setProperty("--mc-bg", hex);
	const meta = document.querySelector('meta[name="theme-color"]');
	if (meta) {
		meta.setAttribute("content", hex);
	}
});
#endif

namespace manaclub::game
{
	namespace
	{
		void sync_clear_colour(
			labrador::Application& app,
			const PaletteColours& palette)
		{
			if (app.renderer() != nullptr)
			{
				app.renderer()->set_clear_colour(palette.bg);
			}
#if defined(__EMSCRIPTEN__)
			manaclub_sync_web_bg(
				static_cast<int>(std::lround(std::clamp(palette.bg.r, 0.0f, 1.0f) * 255.0f)),
				static_cast<int>(std::lround(std::clamp(palette.bg.g, 0.0f, 1.0f) * 255.0f)),
				static_cast<int>(std::lround(std::clamp(palette.bg.b, 0.0f, 1.0f) * 255.0f)));
#endif
		}

		labrador::Vector2F unwarp_post_fx_pointer(
			const labrador::Vector2F& screen_px,
			const void* ctx) noexcept
		{
			if (ctx == nullptr)
			{
				return screen_px;
			}
			return static_cast<const PostFxController*>(ctx)->unwarp_screen_point(screen_px);
		}

		bool detect_user_gesture(const labrador::Application& app) noexcept
		{
			if (const labrador::Keyboard* keyboard = app.keyboard(); keyboard != nullptr)
			{
				for (int i = static_cast<int>(labrador::Key::a);
					i < static_cast<int>(labrador::Key::count); ++i)
				{
					const auto key = static_cast<labrador::Key>(i);
					if (key == labrador::Key::escape)
					{
						continue;
					}
					if (keyboard->pressed(key))
					{
						return true;
					}
				}
			}

			if (const labrador::Mouse* mouse = app.mouse(); mouse != nullptr)
			{
				constexpr std::array<labrador::MouseButton, 5> buttons = {
					labrador::MouseButton::left,
					labrador::MouseButton::right,
					labrador::MouseButton::middle,
					labrador::MouseButton::x1,
					labrador::MouseButton::x2,
				};
				for (const labrador::MouseButton btn : buttons)
				{
					if (mouse->pressed(btn))
					{
						return true;
					}
				}
			}

			if (const labrador::Touch* touch = app.touch(); touch != nullptr)
			{
				for (const labrador::TouchPoint& pt : touch->points())
				{
					if (touch->pressed(pt.id))
					{
						return true;
					}
				}
			}

			return false;
		}
	}

	void GameSession::init(labrador::Application* app_ptr, bool saves_enabled)
	{
		if (this->initialized)
		{
			return;
		}
		if (app_ptr == nullptr)
		{
			throw std::invalid_argument("GameSession::init requires a non-null Application.");
		}

		this->app = app_ptr;

		labrador::RenderResources* resources = this->app->render_resources();
		this->title_font = resources->resolve_sprite_font("ui_title");
		this->mono_font = resources->resolve_sprite_font("ui_mono");
		this->small_font = resources->resolve_sprite_font("ui_small");

		const labrador::FontHandle ui_24 = resources->resolve_sprite_font("ui_24");
		const labrador::FontHandle ui_27 = resources->resolve_sprite_font("ui_27");
		const labrador::FontHandle ui_36 = resources->resolve_sprite_font("ui_36");
		const labrador::FontHandle ui_48 = resources->resolve_sprite_font("ui_48");
		const labrador::FontHandle ui_54 = resources->resolve_sprite_font("ui_54");
		const labrador::FontHandle ui_72 = resources->resolve_sprite_font("ui_72");
		set_ui_font_scale_map(UiFontScaleMap{
			{ this->small_font, this->title_font, ui_27, ui_36 },
			{ this->mono_font, ui_24, ui_36, ui_48 },
			{ this->title_font, ui_36, ui_54, ui_72 },
		});

		this->model.init(
			labrador::executable_directory(),
			saves_enabled,
			labrador::prefers_reduced_motion());
		this->palette = build_palette(this->model.pack.palette);
		sync_clear_colour(*this->app, this->palette);
		set_colorblind_mode(this->model.save.colorblind_mode);

		this->assets.load(*this->app, this->model.pack_dir, this->model.pack);
		this->audio.init(this->app->audio_device(), this->app->audio_resources());
		this->audio.bind_music(
			this->assets.club_bgm(),
			this->assets.duel_bgm(),
			this->assets.boss_bgm(),
			this->assets.cup_bgm(),
			this->assets.puzzle_bgm(),
			this->assets.victory_bgm());
		this->apply_audio_settings();
		this->post_fx.reset();
		set_pointer_unwarp(&unwarp_post_fx_pointer, &this->post_fx);
		this->sync_post_fx();

		this->initialized = true;
	}

	void GameSession::refresh_resume_availability() noexcept
	{
		this->model.refresh_resume_availability();
	}

	void GameSession::switch_pack(const std::string& pack_id)
	{
		if (!this->initialized || this->app == nullptr)
		{
			return;
		}
		if (pack_id == this->model.active_pack_id && !this->model.pack.id.empty())
		{
			return;
		}

		// Preserve outgoing session state so pack switch is atomic if assets.load() fails.
		const std::string prev_pack_id = this->model.active_pack_id;
		const std::string prev_pack_dir = this->model.pack_dir;
		const world::PackData prev_pack = this->model.pack;
		const world::CampaignSave prev_save = this->model.save;
		const bool prev_has_save = this->model.has_existing_save;
		const bool prev_has_resume = this->model.has_resume_snapshot;
		const bool prev_victory_shown = this->model.victory_shown_this_session;
		const PaletteColours prev_palette = this->palette;
		const bool prev_colorblind = colorblind_mode();
		const std::string prev_warning = this->model.last_warning();

		// Validate and load target pack, save, and resume snapshot before
		// mutating active session state, audio, or GPU resources.
		this->model.switch_pack(pack_id, labrador::prefers_reduced_motion());
		this->audio.reset_bgm_state();
		try
		{
			this->assets.load(*this->app, this->model.pack_dir, this->model.pack);
		}
		catch (...)
		{
			this->model.active_pack_id = prev_pack_id;
			this->model.pack_dir = prev_pack_dir;
			this->model.pack = prev_pack;
			this->model.save = prev_save;
			this->model.has_existing_save = prev_has_save;
			this->model.has_resume_snapshot = prev_has_resume;
			this->model.victory_shown_this_session = prev_victory_shown;
			this->palette = prev_palette;
			set_colorblind_mode(prev_colorblind);
			sync_clear_colour(*this->app, this->palette);
			try
			{
				this->assets.load(*this->app, this->model.pack_dir, this->model.pack);
			}
			catch (...)
			{
				// Best-effort rollback of outgoing pack assets.
			}
			this->audio.bind_music(
				this->assets.club_bgm(),
				this->assets.duel_bgm(),
				this->assets.boss_bgm(),
				this->assets.cup_bgm(),
				this->assets.puzzle_bgm(),
				this->assets.victory_bgm());
			this->apply_audio_settings();
			this->sync_post_fx();
			this->audio.request_bgm(BgmTrack::club);
			if (prev_warning.empty())
			{
				this->model.clear_warning();
			}
			throw;
		}

		this->palette = build_palette(this->model.pack.palette);
		set_colorblind_mode(this->model.save.colorblind_mode);
		this->stop_rumble();
		sync_clear_colour(*this->app, this->palette);
		this->audio.bind_music(
			this->assets.club_bgm(),
			this->assets.duel_bgm(),
			this->assets.boss_bgm(),
			this->assets.cup_bgm(),
			this->assets.puzzle_bgm(),
			this->assets.victory_bgm());
		this->apply_audio_settings();
		this->sync_post_fx();
		this->audio.request_bgm(BgmTrack::club);
	}

	void GameSession::persist_save()
	{
		this->model.persist_save();
	}

	void GameSession::start_new_game_with_starter(const std::string& starter_deck_id)
	{
		this->model.start_new_game_with_starter(starter_deck_id);
		this->apply_audio_settings();
	}

	void GameSession::reset_save()
	{
		this->model.reset_save();
		set_colorblind_mode(this->model.save.colorblind_mode);
		this->stop_rumble();
		this->apply_audio_settings();
	}

	void GameSession::apply_audio_settings()
	{
		this->audio.apply_settings(
			this->model.save.sfx_volume,
			this->model.save.music_volume,
			this->model.save.muted);
	}

	void GameSession::sync_post_fx()
	{
		if (this->app == nullptr ||
			this->app->renderer() == nullptr ||
			this->app->resolution_manager() == nullptr)
		{
			return;
		}
		const labrador::Vector2F resolution =
			this->app->resolution_manager()->resolution_vec();
		const PortraitView view = compute_portrait_view(resolution);
		this->post_fx.sync(
			this->app->renderer(),
			this->model.save.display_filter,
			view,
			this->app->renderer()->back_buffer_size());
	}

	void GameSession::poll_audio(float dt)
	{
		if (this->app != nullptr && !this->audio.unlocked() && detect_user_gesture(*this->app))
		{
			this->audio.notify_user_gesture();
		}
		this->audio.update(dt);
	}

	UiInputSnapshot GameSession::poll_ui_input(float dt, bool pointer_active)
	{
		const labrador::Keyboard* keyboard =
			(this->app != nullptr) ? this->app->keyboard() : nullptr;
		const labrador::Gamepads* gamepads =
			(this->app != nullptr) ? this->app->gamepads() : nullptr;
		return this->model.poll_ui_input(dt, keyboard, gamepads, pointer_active);
	}

	void GameSession::reset_ui_input() noexcept
	{
		this->model.reset_ui_input();
	}

	void GameSession::trigger_rumble(
		float low_freq,
		float high_freq,
		float seconds) noexcept
	{
		labrador::Gamepads* gamepads =
			(this->app != nullptr) ? this->app->gamepads() : nullptr;
		(void)trigger_gamepad_rumble(
			gamepads,
			this->model.save.rumble_enabled,
			this->model.save.reduce_motion,
			low_freq,
			high_freq,
			seconds,
			this->model.last_active_gamepad_slot());
	}

	void GameSession::stop_rumble() noexcept
	{
		labrador::Gamepads* gamepads =
			(this->app != nullptr) ? this->app->gamepads() : nullptr;
		stop_all_gamepad_rumble(gamepads);
	}

	std::uint64_t GameSession::next_rng_seed() noexcept
	{
		return this->model.next_rng_seed();
	}
}
