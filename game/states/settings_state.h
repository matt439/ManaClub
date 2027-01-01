#pragma once

#include "engine/core/state.h"
#include "engine/render/camera.h"
#include "engine/render/renderer.h"
#include "engine/render/viewport.h"
#include "game/game_session.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace manaclub::game
{
	class SettingsState final : public labrador::State
	{
	public:
		SettingsState(
			std::shared_ptr<GameSession> session,
			bool allow_reset_save = true,
			std::function<void()> on_reset_save = {},
			bool allow_pack_switch = true);

		void init() override;
		void update(float dt) override;
		void draw(labrador::Renderer& renderer) const override;
		void on_window_size_changed(int width, int height) override;

	private:
		void refresh_view();
		void surface_session_warning();
		void adjust_sfx_volume(int step_delta);
		void adjust_music_volume(int step_delta);
		void toggle_muted();
		void cycle_display_filter();
		void toggle_reduce_motion();
		void toggle_colorblind_mode();
		void toggle_rumble();
		void toggle_ai_speed();
		void cycle_pack();
		void export_save();
		void request_import_save();
		void apply_imported_save_json(const std::string& json);
		void open_import_confirm_modal(world::CampaignSave imported);
		void confirm_import_save();
		void cancel_import_save();
		void show_toast(const std::string& text, bool is_error = false, float duration = 2.6f);
		void persist_if_saved();
		void open_reset_modal();
		void confirm_reset_save();

		struct ImportSyncState
		{
			bool done = false;
			bool succeeded = false;
			std::string error;
		};

		std::shared_ptr<GameSession> session_;
		bool allow_reset_save_ = true;
		std::function<void()> on_reset_save_;
		bool allow_pack_switch_ = true;
		labrador::Viewport viewport_;
		labrador::Camera camera_ = labrador::Camera::default_camera;
		float view_height_ = logical_height;
		PointerTracker pointer_;

		bool confirm_reset_ = false;
		int modal_focus_ = 1; // 0 = RESET NOW, 1 = CANCEL
		bool confirm_import_ = false;
		int import_modal_focus_ = 1; // 0 = IMPORT, 1 = CANCEL
		std::optional<world::CampaignSave> pending_import_save_;
		std::shared_ptr<ImportSyncState> pending_import_sync_;
		std::size_t focus_index_ = 0;
		float focus_pulse_ = 0.0f;
		std::string reset_message_;
		std::string import_message_;
		std::string toast_text_;
		bool toast_is_error_ = false;
		float toast_timer_ = 0.0f;
	};
}
