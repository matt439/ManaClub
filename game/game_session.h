#pragma once

#include "engine/app/application.h"
#include "engine/render/renderer.h"
#include "game/audio_manager.h"
#include "game/desktop_prefs.h"
#include "game/glyph_atlas.h"
#include "game/pack_assets.h"
#include "game/pack_loader.h"
#include "game/post_fx.h"
#include "game/session_model.h"
#include "game/ui_input.h"
#include "game/ui_theme.h"
#include "world/campaign.h"
#include "world/localization.h"
#include "world/pack.h"

#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::game
{
// Configures an optional CLI `--packs-dir` root before GameSession::init().
void set_startup_extra_packs_dir(std::string dir);
const std::string& startup_extra_packs_dir() noexcept;

struct GameSession
{
	SessionModel model;
	labrador::Application* app = nullptr;
	bool& enable_saves = model.enable_saves;
	std::string& content_root = model.content_root;
	std::string& extra_packs_dir = model.extra_packs_dir;
	bool& include_default_pack_roots = model.include_default_pack_roots;
	bool& persist_active_pack = model.persist_active_pack;
	std::vector<StagedPackInfo>& available_packs = model.available_packs;
	std::string& active_pack_id = model.active_pack_id;
	std::string& pack_dir = model.pack_dir;
	world::PackData& pack = model.pack;
	world::CampaignSave& save = model.save;
	bool& has_existing_save = model.has_existing_save;
	bool& has_resume_snapshot = model.has_resume_snapshot;
	PaletteColours palette;
	labrador::FontHandle title_font;
	labrador::FontHandle mono_font;
	labrador::FontHandle small_font;
	PackAssets assets;
	AudioManager audio;
	PostFxController post_fx;
	std::uint64_t& next_seed = model.next_seed;
	bool& victory_shown_this_session = model.victory_shown_this_session;
	std::string& last_lost_npc_id = model.last_lost_npc_id;
	bool initialized = false;

	GameSession() = default;
	~GameSession();
	GameSession(const GameSession&) = delete;
	GameSession& operator=(const GameSession&) = delete;
	GameSession(GameSession&&) = delete;
	GameSession& operator=(GameSession&&) = delete;

	void init(labrador::Application* app, bool enable_saves);
	void set_extra_packs_dir(std::string dir);
	void refresh_available_packs();
	void switch_pack(const std::string& pack_id);

	// Desktop-only transactional JSON & asset hot-reload (bound to F5).
	// Returns true on success; on failure leaves the active session intact,
	// stores the exact diagnostic in last_warning() and status_banner(), and
	// returns false. Always returns false on Emscripten.
	bool reload_active_pack();
	std::uint64_t reload_generation() const noexcept
	{
		return this->reload_generation_;
	}

	void refresh_resume_availability() noexcept;
	void persist_save();
	void start_new_game_with_starter(const std::string& starter_deck_id);
	void reset_save();

	void apply_audio_settings();
	void set_focus_muted(bool muted) noexcept;
	void set_sfx_muted(bool muted);
	void set_music_muted(bool muted);
	void set_muted(bool muted);
	void set_adaptive_bgm_enabled(bool enabled);

	void set_active_locale(const std::string& code);
	void set_active_mood(const std::string& mood_id);
	void set_mood_override(std::string mood_id);
	void clear_mood_override();
	const std::string& mood_override() const noexcept
	{
		return this->mood_override_id_;
	}
	std::string_view effective_mood_id() const noexcept;
	const world::LocaleTable* active_locale_table() const noexcept
	{
		return this->active_locale_table_;
	}
	const DynamicGlyphAtlas& glyph_atlas() const noexcept
	{
		return this->glyph_atlas_;
	}
	const UiThemeContext& theme_ctx() const noexcept
	{
		return this->theme_ctx_;
	}
	UiThemeContext& theme_ctx() noexcept
	{
		return this->theme_ctx_;
	}

	void apply_accessibility_settings();
	void announce_accessibility(std::string_view text, bool assertive = false) noexcept;
	PaletteColours effective_palette() const noexcept;
	PortraitView portrait_view() const noexcept;
	void sync_post_fx();

	const DesktopPrefs& desktop_prefs() const noexcept
	{
		return this->desktop_prefs_;
	}
	ScalingMode scaling_mode() const noexcept
	{
		return this->desktop_prefs_.scaling_mode;
	}
	void set_scaling_mode(ScalingMode mode);
	void set_window_scale_preset(int scale);
	void set_client_size(int width, int height);
	void set_fullscreen(bool fullscreen);
	void toggle_fullscreen();
	void set_vsync(bool vsync);
	void on_window_size_changed(int width, int height);
	void flush_desktop_prefs() noexcept;

	void poll_audio(float dt);
	UiInputSnapshot poll_ui_input(float dt, bool pointer_active);
	const UiInputSnapshot& last_ui_input() const noexcept
	{
		return this->model.last_ui_input();
	}
	void reset_ui_input() noexcept;
	void trigger_rumble(float low_freq, float high_freq, float seconds = 0.12f) noexcept;
	void stop_rumble() noexcept;
	std::uint64_t next_rng_seed() noexcept;

	const std::string& get_last_lost_npc_id() const noexcept
	{
		return this->model.get_last_lost_npc_id();
	}
	void set_last_lost_npc_id(std::string npc_id)
	{
		this->model.set_last_lost_npc_id(std::move(npc_id));
	}
	void clear_last_lost_npc_id() noexcept
	{
		this->model.clear_last_lost_npc_id();
	}

	bool has_warning() const noexcept
	{
		return this->model.has_warning();
	}
	const std::string& last_warning() const noexcept
	{
		return this->model.last_warning();
	}
	std::string take_warning() noexcept
	{
		return this->model.take_warning();
	}
	void clear_warning() noexcept
	{
		this->model.clear_warning();
	}

	void show_status_banner(std::string text, float duration = 3.0f, bool is_error = false);
	void clear_status_banner() noexcept;
	const std::string& status_banner() const noexcept
	{
		return this->status_banner_;
	}
	bool status_banner_is_error() const noexcept
	{
		return this->status_banner_is_error_;
	}
	float status_banner_timer() const noexcept
	{
		return this->status_banner_timer_;
	}
	void draw_status_banner(labrador::DrawList& list, const labrador::RenderResources& resources,
							float view_height = logical_height) const;

private:
	struct AriaChannelState
	{
		std::string last_text;
		std::string pending_text;
		std::chrono::steady_clock::time_point last_sent_at{};
		bool has_sent = false;
	};

	void bind_pack_audio();
	void clear_active_locale_refs() noexcept;
	void resolve_active_locale_table() noexcept;
	void sync_locale_and_glyphs(bool rebake_now);
	void sync_theme_context() noexcept;
	void rebake_glyphs_if_dirty();
	void register_card_visual_hooks() noexcept;
	void mark_desktop_prefs_dirty() noexcept;
	void poll_desktop_hotkeys(float dt);
	void flush_accessibility_announcements() noexcept;

	DesktopPrefs desktop_prefs_;
	DynamicGlyphAtlas glyph_atlas_;
	UiThemeContext theme_ctx_;
	const world::LocaleTable* active_locale_table_ = nullptr;
	std::string loaded_fallback_font_path_;
	std::string last_locale_font_error_;
	std::string mood_override_id_;
	std::uint64_t last_failed_bake_glyphs_ = 0;
	bool glyph_bake_failed_ = false;
	bool desktop_prefs_dirty_ = false;
	float desktop_prefs_flush_timer_ = 0.0f;
	std::string status_banner_;
	bool status_banner_is_error_ = false;
	float status_banner_timer_ = 0.0f;
	std::uint64_t reload_generation_ = 0;
	AriaChannelState aria_polite_;
	AriaChannelState aria_assertive_;
	std::chrono::steady_clock::time_point last_rumble_at_{};
	float last_rumble_intensity_ = 0.0f;
	bool has_rumbled_ = false;
};
} // namespace manaclub::game
