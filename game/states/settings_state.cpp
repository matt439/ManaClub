#include "game/states/settings_state.h"

#include "engine/app/content_root.h"
#include "engine/core/state_context.h"
#include "engine/input/keyboard.h"
#include "engine/math/rectanglef.h"
#include "engine/render/render_resources.h"
#include "game/platform_transfer.h"
#include "game/save_io.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace manaclub::game
{
	namespace
	{
		const labrador::RectangleF sfx_minus_btn(20.0f, 58.0f, 40.0f, 20.0f);
		const labrador::RectangleF sfx_bar_rect(68.0f, 60.0f, 152.0f, 16.0f);
		const labrador::RectangleF sfx_plus_btn(228.0f, 58.0f, 40.0f, 20.0f);
		const labrador::RectangleF sfx_row_rect(18.0f, 56.0f, 252.0f, 24.0f);

		const labrador::RectangleF music_minus_btn(20.0f, 94.0f, 40.0f, 20.0f);
		const labrador::RectangleF music_bar_rect(68.0f, 96.0f, 152.0f, 16.0f);
		const labrador::RectangleF music_plus_btn(228.0f, 94.0f, 40.0f, 20.0f);
		const labrador::RectangleF music_row_rect(18.0f, 92.0f, 252.0f, 24.0f);

		const labrador::RectangleF mute_btn(20.0f, 118.0f, 248.0f, 22.0f);
		const labrador::RectangleF display_filter_btn(20.0f, 178.0f, 248.0f, 22.0f);
		const labrador::RectangleF reduce_motion_btn(20.0f, 203.0f, 248.0f, 22.0f);
		const labrador::RectangleF colorblind_btn(20.0f, 228.0f, 248.0f, 22.0f);
		const labrador::RectangleF rumble_btn(20.0f, 253.0f, 248.0f, 22.0f);
		const labrador::RectangleF ai_speed_btn(20.0f, 278.0f, 248.0f, 22.0f);
		const labrador::RectangleF pack_switch_btn(20.0f, 303.0f, 248.0f, 22.0f);
		const labrador::RectangleF reset_btn(20.0f, 398.0f, 248.0f, 36.0f);
		const labrador::RectangleF back_btn(20.0f, 448.0f, 248.0f, 42.0f);

		float backup_panel_y(bool has_pack_switcher, bool show_rumble_note) noexcept
		{
			const float base = has_pack_switcher ? 333.0f : 308.0f;
			return show_rumble_note ? (base + 11.0f) : base;
		}

		labrador::RectangleF export_save_rect(bool has_pack_switcher, bool show_rumble_note) noexcept
		{
			return labrador::RectangleF(20.0f, backup_panel_y(has_pack_switcher, show_rumble_note) + 16.0f, 120.0f, 24.0f);
		}

		labrador::RectangleF import_save_rect(bool has_pack_switcher, bool show_rumble_note) noexcept
		{
			return labrador::RectangleF(148.0f, backup_panel_y(has_pack_switcher, show_rumble_note) + 16.0f, 120.0f, 24.0f);
		}

		enum class SettingsFocusItem : std::uint8_t
		{
			sfx,
			music,
			mute,
			display_filter,
			reduce_motion,
			colorblind,
			rumble,
			ai_speed,
			pack_switch,
			export_save,
			import_save,
			reset_save,
			back,
		};

		std::vector<SettingsFocusItem> build_focus_items(
			bool has_pack_switcher,
			bool allow_reset_save)
		{
			std::vector<SettingsFocusItem> items;
			items.reserve(13);
			items.push_back(SettingsFocusItem::sfx);
			items.push_back(SettingsFocusItem::music);
			items.push_back(SettingsFocusItem::mute);
			items.push_back(SettingsFocusItem::display_filter);
			items.push_back(SettingsFocusItem::reduce_motion);
			items.push_back(SettingsFocusItem::colorblind);
			items.push_back(SettingsFocusItem::rumble);
			items.push_back(SettingsFocusItem::ai_speed);
			if (has_pack_switcher)
			{
				items.push_back(SettingsFocusItem::pack_switch);
			}
			items.push_back(SettingsFocusItem::export_save);
			items.push_back(SettingsFocusItem::import_save);
			if (allow_reset_save)
			{
				items.push_back(SettingsFocusItem::reset_save);
			}
			items.push_back(SettingsFocusItem::back);
			return items;
		}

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
		std::function<void()> on_reset_save,
		bool allow_pack_switch)
		: session_(std::move(session))
		, allow_reset_save_(allow_reset_save)
		, on_reset_save_(std::move(on_reset_save))
		, allow_pack_switch_(allow_pack_switch)
	{
		if (this->session_ == nullptr)
		{
			throw std::invalid_argument("SettingsState requires a non-null GameSession.");
		}
	}

	void SettingsState::init()
	{
		this->confirm_reset_ = false;
		this->modal_focus_ = 1;
		this->confirm_import_ = false;
		this->import_modal_focus_ = 1;
		this->pending_import_save_.reset();
		this->import_message_.clear();
		this->focus_index_ = 0;
		this->focus_pulse_ = 0.0f;
		this->session_->stop_rumble();
		this->refresh_view();
		this->surface_session_warning();
	}

	void SettingsState::surface_session_warning()
	{
		const std::string warning = this->session_->take_warning();
		if (!warning.empty())
		{
			this->show_toast(warning, false, 3.6f);
			return;
		}
		const labrador::SaveSyncStatus sync = labrador::save_sync_status();
		if (sync.state == labrador::SaveSyncState::failed)
		{
			this->show_toast("Save sync failed! Export a backup.", true, 4.0f);
		}
		else if (sync.state == labrador::SaveSyncState::unavailable)
		{
			this->show_toast("Browser storage unavailable. Export backups.", true, 4.0f);
		}
		else if (is_non_standalone_webkit())
		{
			this->show_toast("Safari tip: Add to Home Screen or export backup.", false, 4.0f);
		}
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
		if (this->session_->save.reduce_motion)
		{
			this->session_->stop_rumble();
		}
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->persist_if_saved();
	}

	void SettingsState::toggle_colorblind_mode()
	{
		this->session_->save.colorblind_mode = !this->session_->save.colorblind_mode;
		set_colorblind_mode(this->session_->save.colorblind_mode);
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->persist_if_saved();
	}

	void SettingsState::toggle_rumble()
	{
		this->session_->save.rumble_enabled = !this->session_->save.rumble_enabled;
		if (!this->session_->save.rumble_enabled)
		{
			this->session_->stop_rumble();
		}
		else if (!this->session_->save.reduce_motion)
		{
			this->session_->trigger_rumble(0.28f, 0.36f, 0.08f);
		}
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
		std::size_t valid_count = 0;
		for (const StagedPackInfo& info : packs)
		{
			if (info.valid) ++valid_count;
		}
		if (!this->allow_pack_switch_ || valid_count < 2)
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
		std::size_t next_idx = packs.size();
		for (std::size_t step = 1; step < packs.size(); ++step)
		{
			const std::size_t candidate = (current_idx + step) % packs.size();
			if (packs[candidate].valid)
			{
				next_idx = candidate;
				break;
			}
		}
		if (next_idx >= packs.size())
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("No other valid pack available", true, 2.8f);
			return;
		}
		this->session_->stop_rumble();
		try
		{
			this->session_->switch_pack(packs[next_idx].id);
		}
		catch (const std::exception& err)
		{
			const std::string warning = this->session_->take_warning();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast(
				warning.empty() ? std::string(err.what()) : warning,
				true,
				3.4f);
			return;
		}
		this->allow_reset_save_ = this->session_->has_existing_save;
		this->session_->audio.play_sfx(SfxId::ui_tap);
		if (this->on_reset_save_)
		{
			this->on_reset_save_();
		}
		this->context()->pop();
	}

	void SettingsState::show_toast(const std::string& text, bool is_error, float duration)
	{
		this->toast_text_ = text;
		this->toast_is_error_ = is_error;
		this->toast_timer_ = duration;
	}

	void SettingsState::export_save()
	{
		try
		{
			const std::string filename = "save_" + this->session_->pack.id + ".json";
			const std::string json = serialize_campaign_save(this->session_->save);
			std::string status;
			if (export_save_json_file(filename, json, &status))
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->show_toast(status.empty() ? "Save exported!" : status, false, 2.8f);
			}
			else
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->show_toast(status.empty() ? "Save export failed." : status, true, 3.0f);
			}
		}
		catch (const std::exception& err)
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast(std::string("Export failed: ") + err.what(), true, 3.2f);
		}
	}

	void SettingsState::request_import_save()
	{
		std::string status;
		if (!request_import_save_json(&status))
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast(status.empty() ? "Save import failed." : status, true, 3.0f);
			return;
		}
		this->session_->audio.play_sfx(SfxId::ui_tap);
		if (supports_async_modal_transfer())
		{
			this->show_toast(status.empty() ? "Choose a save JSON file." : status, false, 2.4f);
		}
	}

	void SettingsState::apply_imported_save_json(const std::string& json)
	{
		try
		{
			world::CampaignSave imported = parse_campaign_save(json, "imported_save.json");
			if (imported.pack_id != this->session_->pack.id)
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->show_toast(
					"Wrong pack: got '" + imported.pack_id + "' (need '" + this->session_->pack.id + "')",
					true,
					3.4f);
				return;
			}
			world::sanitize_save(imported, this->session_->pack);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->open_import_confirm_modal(std::move(imported));
		}
		catch (const std::exception& err)
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast(std::string("Import error: ") + err.what(), true, 3.4f);
		}
	}

	void SettingsState::open_import_confirm_modal(world::CampaignSave imported)
	{
		std::string summary =
			"Incoming: " + std::to_string(imported.wins) + "W-" +
			std::to_string(imported.losses) + "L";
		if (imported.draws > 0)
		{
			summary += "-" + std::to_string(imported.draws) + "D";
		}
		summary += "\nBadges: " +
			std::to_string(imported.earned_badge_club_ids.size()) + "/" +
			std::to_string(this->session_->pack.clubs.size());
		summary += "\n" + this->session_->pack.currency_name + ": " +
			std::to_string(imported.currency);
		if (this->session_->has_existing_save)
		{
			summary += "\nReplaces current save.";
		}
		const labrador::RenderResources* resources = this->session_->app->render_resources();
		this->import_message_ = resources->wrap_text(
			this->session_->mono_font,
			summary,
			214.0f);
		this->pending_import_save_ = std::move(imported);
		this->import_modal_focus_ = 1; // default CANCEL
		this->confirm_reset_ = false;
		this->confirm_import_ = true;
	}

	void SettingsState::confirm_import_save()
	{
		if (!this->pending_import_save_.has_value())
		{
			this->confirm_import_ = false;
			return;
		}
		this->session_->save = std::move(*this->pending_import_save_);
		this->pending_import_save_.reset();
		this->confirm_import_ = false;
		set_colorblind_mode(this->session_->save.colorblind_mode);
		if (this->session_->enable_saves)
		{
			try
			{
				this->session_->model.clear_resume();
			}
			catch (const std::exception&)
			{
				// Best-effort removal of stale resume checkpoint after save import.
			}
		}
		this->session_->persist_save();
		this->allow_reset_save_ = this->session_->has_existing_save;
		this->session_->apply_audio_settings();
		this->session_->sync_post_fx();

		auto sync_state = std::make_shared<ImportSyncState>();
		this->pending_import_sync_ = sync_state;
		labrador::sync_user_save_directory(
			[sync_state](bool succeeded, std::string_view error)
			{
				sync_state->succeeded = succeeded;
				sync_state->error = std::string(error);
				sync_state->done = true;
			});
		if (sync_state->done)
		{
			this->pending_import_sync_.reset();
			if (sync_state->succeeded)
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->show_toast("Save imported successfully!", false, 2.8f);
			}
			else
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->show_toast(
					sync_state->error.empty()
						? "Save import sync failed!"
						: ("Sync failed: " + sync_state->error),
					true, 3.6f);
			}
		}
		else
		{
			this->show_toast("Saving imported save...", false, 4.0f);
		}
	}

	void SettingsState::cancel_import_save()
	{
		this->pending_import_save_.reset();
		this->confirm_import_ = false;
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Save import cancelled", false, 2.0f);
	}

	void SettingsState::open_reset_modal()
	{
		const labrador::RenderResources* resources = this->session_->app->render_resources();
		this->reset_message_ = resources->wrap_text(
			this->session_->mono_font,
			"All badges, cards, custom decks, and coins for this pack will be deleted.",
			214.0f);
		this->confirm_import_ = false;
		this->pending_import_save_.reset();
		this->confirm_reset_ = true;
	}

	void SettingsState::confirm_reset_save()
	{
		this->session_->reset_save();
		this->confirm_reset_ = false;
		this->session_->stop_rumble();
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
		this->focus_pulse_ += dt;
		if (this->toast_timer_ > 0.0f)
		{
			this->toast_timer_ = std::max(0.0f, this->toast_timer_ - dt);
		}
		if (this->pending_import_sync_ != nullptr && this->pending_import_sync_->done)
		{
			const bool ok = this->pending_import_sync_->succeeded;
			const std::string err = this->pending_import_sync_->error;
			this->pending_import_sync_.reset();
			if (ok)
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->show_toast("Save imported successfully!", false, 2.8f);
			}
			else
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->show_toast(
					err.empty() ? "Save import sync failed!" : ("Sync failed: " + err),
					true, 3.6f);
			}
		}
		if (const std::optional<std::string> imported = poll_imported_save_json())
		{
			this->apply_imported_save_json(*imported);
		}

		const PointerSnapshot ptr = this->pointer_.update(
			dt, *this->session_->app->mouse(), *this->session_->app->touch(),
			this->camera_, this->viewport_);
		const bool pointer_active = ptr.pressed || ptr.held || ptr.released;
		const UiInputSnapshot ui = this->session_->poll_ui_input(dt, pointer_active);

		std::size_t valid_pack_count = 0;
		for (const StagedPackInfo& info : this->session_->available_packs)
		{
			if (info.valid) ++valid_pack_count;
		}
		const bool has_pack_switcher =
			this->allow_pack_switch_ && valid_pack_count >= 2;
		const bool show_rumble_note =
			this->session_->save.rumble_enabled && this->session_->save.reduce_motion;
		const std::vector<SettingsFocusItem> items =
			build_focus_items(has_pack_switcher, this->allow_reset_save_);
		if (this->focus_index_ >= items.size())
		{
			this->focus_index_ = items.empty() ? 0 : items.size() - 1;
		}

		if (ui.is_pressed(UiNavAction::cancel))
		{
			this->session_->stop_rumble();
			if (this->confirm_import_)
			{
				this->cancel_import_save();
			}
			else if (this->confirm_reset_)
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->confirm_reset_ = false;
			}
			else
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->context()->pop();
			}
			return;
		}

		if (this->confirm_import_)
		{
			if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right) ||
				ui.is_pressed(UiNavAction::up) || ui.is_pressed(UiNavAction::down))
			{
				this->import_modal_focus_ = 1 - this->import_modal_focus_;
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.55f);
				return;
			}
			if (ui.is_pressed(UiNavAction::confirm))
			{
				if (this->import_modal_focus_ == 0)
				{
					this->confirm_import_save();
				}
				else
				{
					this->cancel_import_save();
				}
				return;
			}
			if (!ptr.tap_released)
			{
				return;
			}
			if (contains(modal_confirm_btn, ptr.pos))
			{
				this->confirm_import_save();
			}
			else if (contains(modal_cancel_btn, ptr.pos) || !contains(modal_panel, ptr.pos))
			{
				this->cancel_import_save();
			}
			return;
		}

		if (this->confirm_reset_)
		{
			if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right) ||
				ui.is_pressed(UiNavAction::up) || ui.is_pressed(UiNavAction::down))
			{
				this->modal_focus_ = 1 - this->modal_focus_;
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.55f);
				return;
			}
			if (ui.is_pressed(UiNavAction::confirm))
			{
				if (this->modal_focus_ == 0)
				{
					this->confirm_reset_save();
				}
				else
				{
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->confirm_reset_ = false;
				}
				return;
			}
			if (!ptr.tap_released)
			{
				return;
			}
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

		if (ui.is_pressed(UiNavAction::up))
		{
			this->focus_index_ = (this->focus_index_ + items.size() - 1) % items.size();
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			return;
		}
		if (ui.is_pressed(UiNavAction::down))
		{
			this->focus_index_ = (this->focus_index_ + 1) % items.size();
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			return;
		}

		const int lr_delta = (ui.is_pressed(UiNavAction::right) ? 1 : 0) -
			(ui.is_pressed(UiNavAction::left) ? 1 : 0);
		if (lr_delta != 0 && !items.empty())
		{
			switch (items[this->focus_index_])
			{
			case SettingsFocusItem::sfx: this->adjust_sfx_volume(lr_delta); return;
			case SettingsFocusItem::music: this->adjust_music_volume(lr_delta); return;
			case SettingsFocusItem::mute: this->toggle_muted(); return;
			case SettingsFocusItem::display_filter: this->cycle_display_filter(); return;
			case SettingsFocusItem::reduce_motion: this->toggle_reduce_motion(); return;
			case SettingsFocusItem::colorblind: this->toggle_colorblind_mode(); return;
			case SettingsFocusItem::rumble: this->toggle_rumble(); return;
			case SettingsFocusItem::ai_speed: this->toggle_ai_speed(); return;
			case SettingsFocusItem::export_save:
				this->focus_index_ = std::min(this->focus_index_ + 1, items.size() - 1);
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				return;
			case SettingsFocusItem::import_save:
				if (this->focus_index_ > 0) this->focus_index_ -= 1;
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				return;
			default:
				break;
			}
		}

		if (ui.is_pressed(UiNavAction::confirm) && !items.empty())
		{
			switch (items[this->focus_index_])
			{
			case SettingsFocusItem::sfx: this->adjust_sfx_volume(1); return;
			case SettingsFocusItem::music: this->adjust_music_volume(1); return;
			case SettingsFocusItem::mute: this->toggle_muted(); return;
			case SettingsFocusItem::display_filter: this->cycle_display_filter(); return;
			case SettingsFocusItem::reduce_motion: this->toggle_reduce_motion(); return;
			case SettingsFocusItem::colorblind: this->toggle_colorblind_mode(); return;
			case SettingsFocusItem::rumble: this->toggle_rumble(); return;
			case SettingsFocusItem::ai_speed: this->toggle_ai_speed(); return;
			case SettingsFocusItem::pack_switch: this->cycle_pack(); return;
			case SettingsFocusItem::export_save: this->export_save(); return;
			case SettingsFocusItem::import_save: this->request_import_save(); return;
			case SettingsFocusItem::reset_save:
				this->modal_focus_ = 1;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->open_reset_modal();
				return;
			case SettingsFocusItem::back:
				this->session_->stop_rumble();
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->context()->pop();
				return;
			}
		}

		if (!ptr.tap_released)
		{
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
		if (contains(colorblind_btn, ptr.pos))
		{
			this->toggle_colorblind_mode();
			return;
		}
		if (contains(rumble_btn, ptr.pos))
		{
			this->toggle_rumble();
			return;
		}
		if (contains(ai_speed_btn, ptr.pos))
		{
			this->toggle_ai_speed();
			return;
		}
		if (has_pack_switcher && contains(pack_switch_btn, ptr.pos))
		{
			this->cycle_pack();
			return;
		}
		if (contains(export_save_rect(has_pack_switcher, show_rumble_note), ptr.pos))
		{
			this->export_save();
			return;
		}
		if (contains(import_save_rect(has_pack_switcher, show_rumble_note), ptr.pos))
		{
			this->request_import_save();
			return;
		}
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		if (this->allow_reset_save_ && contains(offset_rect_y(reset_btn, eh), ptr.pos))
		{
			this->modal_focus_ = 1;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->open_reset_modal();
			return;
		}
		if (contains(offset_rect_y(back_btn, eh), ptr.pos))
		{
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->context()->pop();
		}
	}

	void SettingsState::on_window_size_changed(int, int)
	{
		this->refresh_view();
		this->session_->sync_post_fx();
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
		draw_panel(list, labrador::RectangleF(12.0f, 6.0f, 264.0f, 32.0f),
			palette.border, palette.panel, 1.5f);
		draw_centered_text(
			list, resources, session.title_font,
			labrador::RectangleF(12.0f, 6.0f, 264.0f, 18.0f),
			"SETTINGS", palette.accent);
		draw_centered_text(
			list, resources, session.small_font,
			labrador::RectangleF(12.0f, 24.0f, 264.0f, 12.0f),
			session.pack.display_name, palette.text_muted);

		// Audio controls panel
		draw_panel(list, labrador::RectangleF(12.0f, 42.0f, 264.0f, 116.0f),
			palette.border, palette.panel, 1.5f);

		// SFX volume
		draw_ui_text(
			list,
			session.mono_font, "SFX VOLUME",
			labrador::Vector2F(22.0f, 45.0f), palette.text);
		const std::string sfx_pct = std::to_string(volume_percent(session.save.sfx_volume)) + "%";
		const float sfx_pct_w = resources.measure_text(session.mono_font, sfx_pct).x;
		draw_ui_text(
			list,
			session.mono_font, sfx_pct,
			labrador::Vector2F(std::floor(266.0f - sfx_pct_w), 45.0f),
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
			labrador::Vector2F(22.0f, 81.0f), palette.text);
		const std::string music_pct = std::to_string(volume_percent(session.save.music_volume)) + "%";
		const float music_pct_w = resources.measure_text(session.mono_font, music_pct).x;
		draw_ui_text(
			list,
			session.mono_font, music_pct,
			labrador::Vector2F(std::floor(266.0f - music_pct_w), 81.0f),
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

		const bool device_audio_unlocked =
			(session.app != nullptr && session.app->audio_device() != nullptr)
				? session.app->audio_device()->unlocked()
				: true;
		const char* audio_status_text = "Audio active";
		labrador::Colour audio_status_colour = palette.text_muted;
		if (!session.audio.unlocked())
		{
			audio_status_text = "Tap to unlock browser audio";
		}
		else if (!device_audio_unlocked)
		{
			audio_status_text = "Audio paused - tap to resume";
			audio_status_colour = palette.accent;
		}
		draw_centered_text(
			list, resources, session.small_font,
			labrador::RectangleF(20.0f, 142.0f, 248.0f, 12.0f),
			audio_status_text,
			audio_status_colour);

		// Display, Accessibility, AI Speed & Pack panel
		std::size_t valid_pack_count = 0;
		std::size_t quarantined_pack_count = 0;
		std::string first_quarantined_error;
		for (const StagedPackInfo& info : session.available_packs)
		{
			if (info.valid)
			{
				++valid_pack_count;
			}
			else
			{
				++quarantined_pack_count;
				if (first_quarantined_error.empty())
				{
					first_quarantined_error = !info.error_summary.empty()
						? (info.id + ": " + info.error_summary)
						: info.id;
				}
			}
		}
		const bool has_pack_switcher =
			this->allow_pack_switch_ && valid_pack_count >= 2;
		const bool show_rumble_note =
			session.save.rumble_enabled && session.save.reduce_motion;
		const float display_panel_h =
			(has_pack_switcher ? 168.0f : 143.0f) + (show_rumble_note ? 11.0f : 0.0f);
		draw_panel(list, labrador::RectangleF(12.0f, 162.0f, 264.0f, display_panel_h),
			palette.border, palette.panel, 1.5f);
		draw_centered_text(
			list, resources, session.small_font,
			labrador::RectangleF(20.0f, 165.0f, 248.0f, 11.0f),
			"GAMEPLAY & DISPLAY", palette.text_muted);
		draw_button(
			list, resources, session.mono_font, display_filter_btn,
			display_filter_label(session.save.display_filter),
			palette, true, session.save.display_filter != world::DisplayFilter::off, false);
		draw_button(
			list, resources, session.mono_font, reduce_motion_btn,
			session.save.reduce_motion ? "REDUCE MOTION: ON" : "REDUCE MOTION: OFF",
			palette, true, session.save.reduce_motion, false);
		draw_button(
			list, resources, session.mono_font, colorblind_btn,
			session.save.colorblind_mode ? "COLORBLIND: ON" : "COLORBLIND: OFF",
			palette, true, session.save.colorblind_mode, false);
		const char* rumble_label = !session.save.rumble_enabled
			? "RUMBLE: OFF"
			: (session.save.reduce_motion ? "RUMBLE: ON (MUTED)" : "RUMBLE: ON");
		draw_button(
			list, resources, session.mono_font, rumble_btn,
			rumble_label,
			palette, true, session.save.rumble_enabled && !session.save.reduce_motion, false);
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
		else if (this->allow_pack_switch_ && quarantined_pack_count > 0)
		{
			const std::string q_text =
				std::to_string(quarantined_pack_count) + " quarantined: " +
				first_quarantined_error;
			draw_centered_text(
				list, resources, session.small_font,
				labrador::RectangleF(18.0f, 303.0f, 252.0f, 12.0f),
				truncate_text(resources, session.small_font, q_text, 248.0f),
				palette.danger);
		}
		if (show_rumble_note)
		{
			const float note_y = has_pack_switcher ? 328.0f : 303.0f;
			draw_centered_text(
				list, resources, session.small_font,
				labrador::RectangleF(18.0f, note_y, 252.0f, 11.0f),
				"Rumble muted by Reduce Motion",
				palette.accent);
		}

		// Save backup transfer panel
		const float backup_y = backup_panel_y(has_pack_switcher, show_rumble_note);
		const labrador::SaveSyncStatus sync = labrador::save_sync_status();
		std::string backup_header = "SAVE BACKUP";
		labrador::Colour backup_header_colour = palette.text_muted;
		if (sync.state == labrador::SaveSyncState::failed)
		{
			backup_header = "SAVE SYNC FAILED - EXPORT BACKUP";
			backup_header_colour = palette.danger;
		}
		else if (sync.state == labrador::SaveSyncState::unavailable)
		{
			backup_header = "STORAGE UNAVAILABLE - EXPORT";
			backup_header_colour = palette.danger;
		}
		else if (is_non_standalone_webkit())
		{
			backup_header = "SAVE BACKUP (ADD TO HOME / EXPORT)";
			backup_header_colour = palette.accent;
		}
		draw_panel(list, labrador::RectangleF(12.0f, backup_y, 264.0f, 46.0f),
			palette.border, palette.panel, 1.5f);
		draw_centered_text(
			list, resources, session.small_font,
			labrador::RectangleF(20.0f, backup_y + 3.0f, 248.0f, 11.0f),
			truncate_text(resources, session.small_font, backup_header, 244.0f),
			backup_header_colour);
		draw_button(
			list, resources, session.small_font,
			export_save_rect(has_pack_switcher, show_rumble_note),
			"EXPORT SAVE", palette, true, false, false);
		draw_button(
			list, resources, session.small_font,
			import_save_rect(has_pack_switcher, show_rumble_note),
			"IMPORT SAVE", palette, true, false, false);

		// Danger zone (Reset Save)
		if (this->allow_reset_save_)
		{
			const labrador::RectangleF reset_rect = offset_rect_y(reset_btn, eh);
			draw_panel(list, labrador::RectangleF(12.0f, 392.0f + eh, 264.0f, 48.0f),
				palette.danger.premultiplied(0.7f), palette.panel_alt, 1.5f);
			draw_panel(list, reset_rect, palette.danger, palette.panel, 1.5f);
			draw_centered_text(
				list, resources, session.mono_font, reset_rect,
				"RESET SAVE", palette.danger);
		}

		// Footer Back button
		draw_button(list, resources, session.mono_font, offset_rect_y(back_btn, eh), "BACK", palette, true, false, true);

		const bool show_focus = session.last_ui_input().show_focus_ring();
		if (show_focus && !this->confirm_reset_ && !this->confirm_import_)
		{
			const std::vector<SettingsFocusItem> items =
				build_focus_items(has_pack_switcher, this->allow_reset_save_);
			if (!items.empty())
			{
				const std::size_t idx = std::min(this->focus_index_, items.size() - 1);
				labrador::RectangleF target = back_btn;
				switch (items[idx])
				{
				case SettingsFocusItem::sfx: target = sfx_row_rect; break;
				case SettingsFocusItem::music: target = music_row_rect; break;
				case SettingsFocusItem::mute: target = mute_btn; break;
				case SettingsFocusItem::display_filter: target = display_filter_btn; break;
				case SettingsFocusItem::reduce_motion: target = reduce_motion_btn; break;
				case SettingsFocusItem::colorblind: target = colorblind_btn; break;
				case SettingsFocusItem::rumble: target = rumble_btn; break;
				case SettingsFocusItem::ai_speed: target = ai_speed_btn; break;
				case SettingsFocusItem::pack_switch: target = pack_switch_btn; break;
				case SettingsFocusItem::export_save:
					target = export_save_rect(has_pack_switcher, show_rumble_note);
					break;
				case SettingsFocusItem::import_save:
					target = import_save_rect(has_pack_switcher, show_rumble_note);
					break;
				case SettingsFocusItem::reset_save: target = offset_rect_y(reset_btn, eh); break;
				case SettingsFocusItem::back: target = offset_rect_y(back_btn, eh); break;
				}
				draw_focus_ring(list, target, palette, this->focus_pulse_);
			}
		}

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
			if (show_focus)
			{
				draw_focus_ring(
					list,
					this->modal_focus_ == 0 ? modal_confirm_btn : modal_cancel_btn,
					palette,
					this->focus_pulse_);
			}
		}

		// Two-step Save Import confirmation modal
		if (this->confirm_import_)
		{
			const bool overwriting = session.has_existing_save;
			const labrador::Colour modal_accent = overwriting ? palette.danger : palette.accent;
			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				labrador::Colour::black.premultiplied(0.78f));
			draw_panel(list, modal_panel, modal_accent, palette.panel, 2.5f);
			draw_centered_text(
				list, resources, session.mono_font,
				labrador::RectangleF(modal_panel.x, modal_panel.y + 14.0f, modal_panel.width, 22.0f),
				overwriting ? "OVERWRITE SAVE?" : "IMPORT SAVE?", modal_accent);
			draw_panel(
				list,
				labrador::RectangleF(modal_panel.x + 12.0f, modal_panel.y + 42.0f,
					modal_panel.width - 24.0f, 82.0f),
				palette.border, palette.panel_alt, 1.0f);
			draw_ui_text(
				list,
				session.mono_font,
				this->import_message_,
				labrador::Vector2F(modal_panel.x + 20.0f, modal_panel.y + 52.0f),
				palette.text);

			draw_panel(list, modal_confirm_btn, palette.text, modal_accent, 1.5f);
			draw_centered_text(
				list, resources, session.mono_font, modal_confirm_btn,
				"IMPORT", contrasting_ink(modal_accent));
			draw_button(
				list, resources, session.mono_font, modal_cancel_btn,
				"CANCEL", palette);
			if (show_focus)
			{
				draw_focus_ring(
					list,
					this->import_modal_focus_ == 0 ? modal_confirm_btn : modal_cancel_btn,
					palette,
					this->focus_pulse_);
			}
		}

		if (this->toast_timer_ > 0.0f && !this->toast_text_.empty())
		{
			const labrador::RectangleF toast_rect(14.0f, 422.0f + eh, 260.0f, 22.0f);
			const labrador::Colour toast_col = this->toast_is_error_ ? palette.danger : palette.accent;
			draw_panel(list, toast_rect, toast_col, palette.bg, 1.5f);
			const std::string msg = truncate_text(
				resources, session.small_font, this->toast_text_, toast_rect.width - 12.0f);
			draw_centered_text(list, resources, session.small_font, toast_rect, msg, toast_col);
		}
	}
}
