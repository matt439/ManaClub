#include "game/game_session.h"

#include "engine/app/content_root.h"
#include "engine/app/motion_preference.h"
#include "engine/input/keyboard.h"
#include "engine/input/mouse.h"
#include "engine/input/touch.h"
#include "engine/render/render_resources.h"
#include "game/pack_loader.h"
#include "game/resume_io.h"
#include "game/save_io.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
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
		std::string join_path(const std::string& base, const std::string& leaf)
		{
			if (base.empty() || base.back() == '/' || base.back() == '\\')
			{
				return base + leaf;
			}
			return base + "/" + leaf;
		}

		struct UserPrefs
		{
			float sfx_volume = 0.8f;
			float music_volume = 0.6f;
			bool muted = false;
			world::DisplayFilter display_filter = world::DisplayFilter::off;
			bool reduce_motion = false;
			bool colorblind_mode = false;
			bool rumble_enabled = true;
		};

		UserPrefs capture_user_prefs(const world::CampaignSave& save) noexcept
		{
			return UserPrefs{
				save.sfx_volume,
				save.music_volume,
				save.muted,
				save.display_filter,
				save.reduce_motion,
				save.colorblind_mode,
				save.rumble_enabled,
			};
		}

		void restore_user_prefs(world::CampaignSave& save, const UserPrefs& prefs) noexcept
		{
			save.sfx_volume = prefs.sfx_volume;
			save.music_volume = prefs.music_volume;
			save.muted = prefs.muted;
			save.display_filter = prefs.display_filter;
			save.reduce_motion = prefs.reduce_motion;
			save.colorblind_mode = prefs.colorblind_mode;
			save.rumble_enabled = prefs.rumble_enabled;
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
		this->enable_saves = saves_enabled;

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

		this->content_root = labrador::executable_directory();
		this->available_packs = discover_staged_packs(this->content_root);
		this->active_pack_id = read_active_pack_id(this->content_root);
		this->pack_dir = join_path(join_path(this->content_root, "packs"), this->active_pack_id);
		this->pack = load_pack_from_directory(this->pack_dir);
		this->palette = build_palette(this->pack.palette);
		if (this->app->renderer() != nullptr)
		{
			this->app->renderer()->set_clear_colour(this->palette.bg);
		}
#if defined(__EMSCRIPTEN__)
		manaclub_sync_web_bg(
			static_cast<int>(std::lround(std::clamp(this->palette.bg.r, 0.0f, 1.0f) * 255.0f)),
			static_cast<int>(std::lround(std::clamp(this->palette.bg.g, 0.0f, 1.0f) * 255.0f)),
			static_cast<int>(std::lround(std::clamp(this->palette.bg.b, 0.0f, 1.0f) * 255.0f)));
#endif

		if (this->enable_saves)
		{
			std::error_code ec;
			this->has_existing_save =
				std::filesystem::exists(campaign_save_path(this->pack.id), ec) && !ec;
			this->save = this->has_existing_save
				? load_campaign_save(this->pack)
				: world::make_default_save(this->pack);
		}
		else
		{
			this->has_existing_save = false;
			this->save = world::make_default_save(this->pack);
		}
		if (!this->has_existing_save)
		{
			this->save.reduce_motion = labrador::prefers_reduced_motion();
		}
		set_colorblind_mode(this->save.colorblind_mode);
		this->reset_ui_input();
		this->refresh_resume_availability();

		this->assets.load(*this->app, this->pack_dir, this->pack);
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

		this->victory_shown_this_session = false;
		this->initialized = true;
	}

	void GameSession::refresh_resume_availability() noexcept
	{
		if (!this->enable_saves)
		{
			this->has_resume_snapshot = false;
			return;
		}
		try
		{
			this->has_resume_snapshot = resume_snapshot_exists(this->pack.id);
		}
		catch (...)
		{
			this->has_resume_snapshot = false;
		}
	}

	void GameSession::switch_pack(const std::string& pack_id)
	{
		if (!this->initialized || this->app == nullptr)
		{
			return;
		}
		if (pack_id == this->active_pack_id && !this->pack.id.empty())
		{
			return;
		}

		std::string target_dir;
		for (const StagedPackInfo& info : this->available_packs)
		{
			if (info.id == pack_id)
			{
				target_dir = info.dir;
				break;
			}
		}
		if (target_dir.empty())
		{
			throw std::runtime_error("Unknown staged pack id: " + pack_id);
		}

		// Load and validate before mutating the active session.
		world::PackData next_pack = load_pack_from_directory(target_dir);
		PaletteColours next_palette = build_palette(next_pack.palette);

		bool next_has_save = false;
		world::CampaignSave next_save = world::make_default_save(next_pack);
		if (this->enable_saves)
		{
			std::error_code ec;
			next_has_save =
				std::filesystem::exists(campaign_save_path(next_pack.id), ec) && !ec;
			if (next_has_save)
			{
				next_save = load_campaign_save(next_pack);
			}
		}
		if (!next_has_save)
		{
			next_save.reduce_motion = labrador::prefers_reduced_motion();
		}

		this->stop_rumble();
		this->reset_ui_input();
		this->active_pack_id = next_pack.id;
		this->pack_dir = std::move(target_dir);
		this->pack = std::move(next_pack);
		this->palette = std::move(next_palette);
		this->save = std::move(next_save);
		set_colorblind_mode(this->save.colorblind_mode);
		this->has_existing_save = next_has_save;
		this->victory_shown_this_session = false;
		this->refresh_resume_availability();

		if (this->app->renderer() != nullptr)
		{
			this->app->renderer()->set_clear_colour(this->palette.bg);
		}
#if defined(__EMSCRIPTEN__)
		manaclub_sync_web_bg(
			static_cast<int>(std::lround(std::clamp(this->palette.bg.r, 0.0f, 1.0f) * 255.0f)),
			static_cast<int>(std::lround(std::clamp(this->palette.bg.g, 0.0f, 1.0f) * 255.0f)),
			static_cast<int>(std::lround(std::clamp(this->palette.bg.b, 0.0f, 1.0f) * 255.0f)));
#endif

		this->assets.load(*this->app, this->pack_dir, this->pack);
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
		if (this->enable_saves)
		{
			save_campaign_save(this->save);
			this->has_existing_save = true;
		}
	}

	void GameSession::start_new_game_with_starter(const std::string& starter_deck_id)
	{
		const UserPrefs prefs = capture_user_prefs(this->save);
		this->save = world::make_new_game_save(this->pack, starter_deck_id);
		restore_user_prefs(this->save, prefs);
		this->victory_shown_this_session = false;
		this->apply_audio_settings();
		this->persist_save();
	}

	void GameSession::reset_save()
	{
		const UserPrefs prefs = capture_user_prefs(this->save);
		if (this->enable_saves)
		{
			const std::string path = campaign_save_path(this->pack.id);
			std::error_code ec;
			if (std::filesystem::exists(path, ec) && !ec)
			{
				std::filesystem::remove(path, ec);
			}
			const std::string resume_path = resume_snapshot_path(this->pack.id);
			std::error_code resume_ec;
			if (std::filesystem::exists(resume_path, resume_ec) && !resume_ec)
			{
				std::filesystem::remove(resume_path, resume_ec);
			}
			labrador::sync_user_save_directory();
		}
		this->save = world::make_default_save(this->pack);
		restore_user_prefs(this->save, prefs);
		set_colorblind_mode(this->save.colorblind_mode);
		this->stop_rumble();
		this->has_existing_save = false;
		this->has_resume_snapshot = false;
		this->victory_shown_this_session = false;
		this->apply_audio_settings();
	}

	void GameSession::apply_audio_settings()
	{
		this->audio.apply_settings(
			this->save.sfx_volume,
			this->save.music_volume,
			this->save.muted);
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
			this->save.display_filter,
			view,
			this->app->renderer()->back_buffer_size());
	}

	void GameSession::poll_audio(float dt)
	{
		if (this->app != nullptr && !this->audio.unlocked() && detect_user_gesture(*this->app))
		{
			this->audio.notify_user_gesture();
		}
		this->sync_post_fx();
		this->audio.update(dt);
	}

	UiInputSnapshot GameSession::poll_ui_input(float dt, bool pointer_active)
	{
		const labrador::Keyboard* keyboard =
			(this->app != nullptr) ? this->app->keyboard() : nullptr;
		const labrador::Gamepads* gamepads =
			(this->app != nullptr) ? this->app->gamepads() : nullptr;
		this->last_ui_input_ =
			this->ui_input_.update(dt, keyboard, gamepads, pointer_active);
		return this->last_ui_input_;
	}

	void GameSession::reset_ui_input() noexcept
	{
		this->ui_input_.reset();
		this->last_ui_input_ = UiInputSnapshot{};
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
			this->save.rumble_enabled,
			this->save.reduce_motion,
			low_freq,
			high_freq,
			seconds,
			this->ui_input_.last_active_gamepad_slot());
	}

	void GameSession::stop_rumble() noexcept
	{
		labrador::Gamepads* gamepads =
			(this->app != nullptr) ? this->app->gamepads() : nullptr;
		stop_all_gamepad_rumble(gamepads);
	}

	std::uint64_t GameSession::next_rng_seed() noexcept
	{
		std::uint64_t z = (this->next_seed += 0x9E3779B97F4A7C15ULL);
		z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
		z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
		return z ^ (z >> 31U);
	}
}
