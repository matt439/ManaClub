#pragma once

#include "engine/core/state.h"
#include "engine/render/camera.h"
#include "engine/render/renderer.h"
#include "engine/render/viewport.h"
#include "game/game_session.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace manaclub::game
{
class SettingsState final : public labrador::State
{
public:
	enum class Category : std::uint8_t
	{
		audio,
		display,
		accessibility,
		data,
	};

	SettingsState(std::shared_ptr<GameSession> session, bool allow_reset_save = true,
				  std::function<void()> on_reset_save = {}, bool allow_pack_switch = true,
				  std::function<void()> on_open_pack_select = {});

	void init() override;
	void on_activated() override;
	void on_deactivated() override;
	void update(float dt) override;
	void draw(labrador::Renderer& renderer) const override;
	void on_window_size_changed(int width, int height) override;

private:
	enum class SliderTarget : std::uint8_t
	{
		none,
		sfx,
		music,
	};

	void refresh_view();
	void sync_after_reload();
	void surface_session_warning();
	void select_category(Category next);
	void cycle_category(int delta);
	void clamp_scroll() noexcept;
	void ensure_focus_visible();
	void announce_focus();
	std::string format_import_message(const world::CampaignSave& imported) const;
	std::string format_reset_message() const;

	void adjust_sfx_volume(int step_delta);
	void adjust_music_volume(int step_delta);
	void set_sfx_volume_snapped(float volume);
	void set_music_volume_snapped(float volume);
	void toggle_sfx_muted();
	void toggle_music_muted();
	void toggle_muted();
	void toggle_adaptive_bgm();

	void set_display_filter(world::DisplayFilter filter);
	void cycle_display_filter(int delta);
	void set_scaling_mode(ScalingMode mode);
	void set_fullscreen(bool fullscreen);
	void set_window_scale_preset(int scale);
	void toggle_vsync();
	void toggle_ai_speed();
	void cycle_mood_theme(int delta);

	void toggle_colorblind_mode();
	void toggle_high_contrast();
	void toggle_large_text();
	void toggle_tap_only_mode();
	void toggle_left_handed_hud();
	void toggle_reduce_motion();
	void toggle_rumble();
	void toggle_casual_assist();
	void toggle_auto_resume();
	void cycle_language(int delta);

	void activate_packs_button();
	void refresh_packs();
	void reload_pack();
	void cycle_pack();
	void export_save();
	void export_diagnostics();
	void request_import_save();
	void apply_imported_save_json(const std::string& json);
	void open_import_confirm_modal(world::CampaignSave imported);
	void confirm_import_save();
	void cancel_import_save();
	void show_toast(const std::string& text, bool is_error = false, float duration = 2.6f);
	void persist_if_saved();
	void open_reset_modal();
	void confirm_reset_save();

	std::shared_ptr<GameSession> session_;
	bool allow_reset_save_ = true;
	bool reset_save_allowed_ = true;
	std::function<void()> on_reset_save_;
	bool allow_pack_switch_ = true;
	std::function<void()> on_open_pack_select_;
	labrador::Viewport viewport_;
	labrador::Camera camera_ = labrador::Camera::default_camera;
	float view_height_ = logical_height;
	PointerTracker pointer_;
	std::uint64_t seen_reload_generation_ = 0;

	Category category_ = Category::audio;
	float scroll_offset_ = 0.0f;
	SliderTarget active_slider_ = SliderTarget::none;
	bool scrolling_drag_ = false;
	float scroll_drag_start_offset_ = 0.0f;

	bool confirm_reset_ = false;
	int modal_focus_ = 1; // 0 = RESET NOW, 1 = CANCEL
	bool confirm_import_ = false;
	int import_modal_focus_ = 1; // 0 = IMPORT, 1 = CANCEL
	std::optional<world::CampaignSave> pending_import_save_;
	std::size_t focus_index_ = 0;
	float focus_pulse_ = 0.0f;
	std::string reset_message_;
	std::string import_message_;
	std::string saved_mood_override_;
	std::string toast_text_;
	bool toast_is_error_ = false;
	float toast_timer_ = 0.0f;
};
} // namespace manaclub::game
