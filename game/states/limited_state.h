#pragma once

#include "engine/core/state.h"
#include "engine/render/camera.h"
#include "engine/render/renderer.h"
#include "engine/render/viewport.h"
#include "game/card_filter_sheet.h"
#include "game/game_session.h"
#include "game/ui_theme.h"
#include "world/campaign.h"
#include "world/limited.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace manaclub::game
{
	class LimitedState final : public labrador::State
	{
	public:
		explicit LimitedState(std::shared_ptr<GameSession> session);
		LimitedState(
			std::shared_ptr<GameSession> session,
			world::LimitedRunState resumed_run);

		void init() override;
		void on_resume() override;
		void on_activated() override;
		void on_deactivated() override;
		void update(float dt) override;
		void draw(labrador::Renderer& renderer) const override;
		void on_window_size_changed(int width, int height) override;

	private:
		enum class View : std::uint8_t
		{
			launcher,
			drafting,
			deck_building,
			gauntlet,
		};

		enum class DeckListMode : std::uint8_t
		{
			deck,
			pool,
		};

		enum class DeckSortMode : std::uint8_t
		{
			mana_cost,
			color,
			rarity,
		};

		struct LandTileLayout
		{
			std::string card_id;
			labrador::RectangleF tile_rect;
			labrador::RectangleF minus_rect;
			labrador::RectangleF plus_rect;
		};

		void refresh_view();
		void sync_view_from_run();
		const world::LimitedCubeDef* selected_cube() const noexcept;
		const world::LimitedCubeDef* active_run_cube() const noexcept;
		int active_launcher_sealed_size() const noexcept;
		int active_launcher_pack_count() const noexcept;
		int active_launcher_pack_size() const noexcept;
		int active_run_pack_count() const noexcept;
		int active_run_pack_size() const noexcept;
		void set_keeper_mode(bool keeper);
		void cycle_selected_cube(int delta);
		void start_new_run(world::LimitedFormat format, bool confirmed_overwrite = false);
		void abandon_run();
		void save_limited_resume() const;
		void clear_limited_resume() const;
		void show_toast(const std::string& text, float duration = 1.8f);

		// Draft helpers
		void clamp_draft_selection();
		std::size_t draft_page_count() const noexcept;
		void step_draft_page(int delta);
		void confirm_draft_pick();
		void rebuild_draft_pool_summary();

		// Deckbuilder helpers
		void rebuild_basic_lands();
		void rebuild_pool_counts();
		void rebuild_deck_stats();
		void rebuild_filtered_cards();
		void clamp_deck_page();
		std::size_t deck_page_count() const noexcept;
		void step_deck_page(int delta);
		int count_in_deck(const std::string& card_id) const noexcept;
		int count_in_pool(const std::string& card_id) const noexcept;
		void add_card_to_deck(const std::string& card_id);
		void remove_card_from_deck(const std::string& card_id);
		void apply_auto_build();
		void confirm_deck_and_enter_gauntlet();
		void enter_between_round_edit_deck();
		void set_deck_list_mode(DeckListMode mode);
		void clear_color_filter();
		void toggle_color_bit(std::uint8_t bit);
		void toggle_mv_bucket(int bucket);
		void cycle_sort_mode();
		void open_filter_sheet();
		CardFilterSheetOptions filter_sheet_options() const noexcept;

		// Gauntlet helpers
		void launch_current_round();
		void open_prize_pack();
		int total_run_currency_earned() const noexcept;
		int gauntlet_focus_count() const noexcept;
		void clamp_gauntlet_focus() noexcept;

		// Inspector, reload & export helpers
		void open_inspector(const std::string& card_id);
		void close_inspector();
		void rewrap_inspector_text();
		void handle_pack_reload_or_font_change();
		std::string describe_current_focus() const;
		void announce_focus_if_changed(bool show_focus_ring) noexcept;
		void open_export_modal();
		void close_export_modal();
		void step_export_slot(int delta);
		std::string export_deck_name() const;
		std::vector<world::DeckEntry> current_export_entries() const;
		void export_to_constructed_slot();
		void export_to_mc2_code();

		// Input handlers
		void handle_tap(const labrador::Vector2F& pos);
		void handle_long_press(const labrador::Vector2F& pos);
		void handle_launcher_tap(const labrador::Vector2F& pos);
		void handle_draft_tap(const labrador::Vector2F& pos);
		void handle_deck_tap(const labrador::Vector2F& pos);
		void handle_gauntlet_tap(const labrador::Vector2F& pos);
		void handle_abandon_tap(const labrador::Vector2F& pos);
		void handle_overwrite_tap(const labrador::Vector2F& pos);
		void handle_export_tap(const labrador::Vector2F& pos);
		void handle_keyboard(const UiInputSnapshot& ui);
		std::string draft_card_id_at(const labrador::Vector2F& pos) const;
		std::string deck_card_id_at(const labrador::Vector2F& pos) const;

		// Drawing helpers (const)
		void draw_launcher(
			labrador::DrawList& list,
			const labrador::RenderResources& resources) const;
		void draw_draft(
			labrador::DrawList& list,
			const labrador::RenderResources& resources) const;
		void draw_draft_pool_strip(
			labrador::DrawList& list,
			const labrador::RenderResources& resources) const;
		void draw_deck_builder(
			labrador::DrawList& list,
			const labrador::RenderResources& resources) const;
		void draw_deck_header(
			labrador::DrawList& list,
			const labrador::RenderResources& resources) const;
		void draw_deck_curve_bar(
			labrador::DrawList& list,
			const labrador::RenderResources& resources) const;
		void draw_deck_land_strip(
			labrador::DrawList& list,
			const labrador::RenderResources& resources) const;
		void draw_deck_filter_bar(
			labrador::DrawList& list,
			const labrador::RenderResources& resources) const;
		void draw_deck_card_list(
			labrador::DrawList& list,
			const labrador::RenderResources& resources) const;
		void draw_gauntlet(
			labrador::DrawList& list,
			const labrador::RenderResources& resources) const;
		void draw_stats_modal(
			labrador::DrawList& list,
			const labrador::RenderResources& resources) const;
		void draw_abandon_modal(
			labrador::DrawList& list,
			const labrador::RenderResources& resources) const;
		void draw_overwrite_modal(
			labrador::DrawList& list,
			const labrador::RenderResources& resources) const;
		void draw_export_modal(
			labrador::DrawList& list,
			const labrador::RenderResources& resources) const;
		void draw_toast(
			labrador::DrawList& list,
			const labrador::RenderResources& resources) const;

		std::shared_ptr<GameSession> session_;
		labrador::Viewport viewport_;
		labrador::Camera camera_ = labrador::Camera::default_camera;
		float view_height_ = logical_height;
		PointerTracker pointer_;

		bool has_active_run_ = false;
		world::LimitedRunState run_;
		View view_ = View::launcher;
		bool keeper_mode_ = false;
		std::string selected_cube_id_;
		bool resumed_init_ = false;
		bool pending_resume_sync_ = false;
		bool pending_trophy_fanfare_ = false;

		// Draft state
		std::size_t draft_page_ = 0;
		std::optional<std::size_t> draft_selected_index_;
		std::array<int, rules::mana_color_count> draft_color_counts_{};
		std::array<int, 6> draft_curve_buckets_{};
		int draft_creature_count_ = 0;
		int draft_total_picked_ = 0;

		// Deckbuilder state
		std::vector<world::DeckEntry> deck_entries_;
		std::map<std::string, int> pool_counts_;
		std::vector<LandTileLayout> land_tiles_;
		std::vector<std::string> filtered_card_ids_;
		DeckListMode deck_mode_ = DeckListMode::pool;
		DeckSortMode sort_mode_ = DeckSortMode::mana_cost;
		CardFilterState filter_{};
		CardFilterSheet filter_sheet_;
		CardSearchIndex search_index_;
		std::size_t deck_page_ = 0;
		world::LimitedDeckValidationResult validation_;
		world::DeckStats deck_stats_;
		int total_deck_cards_ = 0;

		// Overlays / modals
		bool stats_modal_open_ = false;
		bool abandon_modal_open_ = false;
		bool overwrite_modal_open_ = false;
		world::LimitedFormat pending_start_format_ = world::LimitedFormat::sealed;
		bool overwrite_is_keeper_ = false;
		int overwrite_existing_fee_ = 0;
		std::string overwrite_existing_summary_;
		bool launcher_has_saved_resume_ = false;
		std::string launcher_saved_resume_note_;
		bool export_modal_open_ = false;
		std::size_t export_slot_index_ = 0;
		std::optional<std::string> inspected_card_id_;
		std::string inspected_wrapped_rules_;
		std::string inspected_wrapped_flavor_;

		std::string toast_text_;
		float toast_timer_ = 0.0f;
		float anim_time_ = 0.0f;

		// Unified nav focus cursors
		int launcher_focus_ = 0; // 0=sealed, 1=draft, 2=back, 3=phantom, 4=keeper, 5=cube
		int deck_focus_zone_ = 2; // 0=curve bars(0..6)+STATS(7)+AUTO-BUILD(8), 1=SORT/FILT(0..1), 2=list rows, 3=header EXPORT/DROP/BACK(0..2)
		int deck_header_focus_ = 0; // 0=EXPORT, 1=DROP, 2=BACK
		std::size_t deck_curve_focus_ = 0;
		int deck_bar_focus_ = 0; // 0=SORT, 1=FILT
		std::size_t deck_cursor_row_ = 0;
		int gauntlet_focus_ = 0; // !finished: 0=action,1=export,2=edit,3=drop,4=back; finished: 0=new,1=export,(2=prize),last=back
		int stats_modal_focus_ = 0; // 0=auto-build, 1=close, 2..8=MV bars 0..6+
		int abandon_modal_focus_ = 0; // 0=keep, 1=drop
		int overwrite_modal_focus_ = 0; // 0=keep, 1=replace
		int export_modal_focus_ = 0; // 0=slot picker, 1=save slot, 2=copy mc2, 3=close
		std::uint64_t seen_reload_generation_ = 0;
		bool last_large_text_mode_ = false;
		std::string last_aria_focus_;
	};
}
