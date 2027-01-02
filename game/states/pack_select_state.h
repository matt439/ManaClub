#pragma once

#include "engine/core/state.h"
#include "engine/render/camera.h"
#include "engine/render/renderer.h"
#include "engine/render/viewport.h"
#include "game/game_session.h"
#include "game/ui_theme.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace manaclub::game
{
	class PackSelectState final : public labrador::State
	{
	public:
		explicit PackSelectState(
			std::shared_ptr<GameSession> session,
			std::function<void(bool pack_changed)> on_close = {});

		void init() override;
		void on_activated() override;
		void on_deactivated() override;
		void update(float dt) override;
		void draw(labrador::Renderer& renderer) const override;
		void on_window_size_changed(int width, int height) override;

	private:
		struct PackSummaryEntry
		{
			std::string id;
			std::string display_name;
			std::string dir;
			std::string source = "bundled";
			std::string author;
			std::string version;
			std::string description;
			std::string icon;
			std::string currency_name;
			bool valid = true;
			bool is_active = false;
			bool shadows_active_id = false;
			bool is_user_installed = false;
			bool can_delete = false;
			std::string error_summary;

			bool has_palette = false;
			std::array<labrador::Colour, 5> swatches{}; // bg, panel, border, accent, text

			bool has_save = false;
			bool save_unreadable = false;
			bool has_resume = false;
			int earned_badges = 0;
			int total_clubs = 0;
			bool has_total_clubs = false;
			int owned_cards = 0;
			int total_cards = 0;
			bool has_total_cards = false;
			int solved_puzzles = 0;
			int total_puzzles = 0;
			bool has_total_puzzles = false;
			bool has_champion = false;
			bool champion_defeated = false;
			int wins = 0;
			int losses = 0;
			int draws = 0;
			int completion_percent = 0;
		};

		enum class FocusZone : std::uint8_t
		{
			list,
			actions,
		};

		void refresh_view();
		void rebuild_entries(bool preserve_selection = true);
		void ensure_selected_visible() noexcept;
		std::size_t rows_per_page() const noexcept;
		std::size_t page_count() const noexcept;
		void show_toast(const std::string& text, bool is_error = false, float duration = 2.8f);
		void rewrap_delete_message();
		void announce_list_focus();
		void announce_action_focus();
		void activate_selected();
		void import_pack_zip();
		void poll_pack_zip_import();
		void rescan_packs();
		void open_delete_modal();
		void confirm_delete_selected();
		void close_state();
		bool can_activate_selected() const noexcept;
		bool can_delete_selected() const noexcept;

		std::shared_ptr<GameSession> session_;
		std::function<void(bool pack_changed)> on_close_;
		labrador::Viewport viewport_;
		labrador::Camera camera_ = labrador::Camera::default_camera;
		float view_height_ = logical_height;
		PointerTracker pointer_;

		std::vector<PackSummaryEntry> entries_;
		std::size_t selected_index_ = 0;
		std::size_t page_index_ = 0;
		FocusZone focus_zone_ = FocusZone::list;
		int action_focus_ = 0; // 0 = Activate, 1 = Import Zip, 2 = Rescan, 3 = Delete, 4 = Back
		bool confirm_delete_ = false;
		int delete_modal_focus_ = 1; // 0 = DELETE, 1 = CANCEL
		std::string delete_raw_message_;
		std::string delete_message_;
		bool pack_changed_ = false;
		std::uint64_t last_reload_generation_ = 0;

		std::string toast_text_;
		bool toast_is_error_ = false;
		float toast_timer_ = 0.0f;
		float anim_time_ = 0.0f;
	};
}
