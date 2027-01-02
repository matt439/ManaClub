#pragma once

#include "engine/app/application.h"
#include "engine/core/state.h"
#include "engine/render/camera.h"
#include "engine/render/renderer.h"
#include "engine/render/viewport.h"
#include "game/card_filter_sheet.h"
#include "game/game_session.h"
#include "game/ui_theme.h"
#include "rules/card.h"
#include "world/campaign.h"
#include "world/deck_code.h"
#include "world/modifiers.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace manaclub::game
{
	class DeckBuilderState final : public labrador::State
	{
	public:
		explicit DeckBuilderState(std::shared_ptr<GameSession> session);

		void init() override;
		void on_activated() override;
		void on_deactivated() override;
		void update(float dt) override;
		void draw(labrador::Renderer& renderer) const override;
		void on_window_size_changed(int width, int height) override;

	private:
		enum class ListMode : std::uint8_t
		{
			deck,
			collection,
			sideboard,
		};

		enum class ConfirmAction : std::uint8_t
		{
			none,
			import_deck,
			reset_starter,
			auto_build,
			salvage_card,
		};

		struct LandTileLayout
		{
			std::string card_id;
			labrador::RectangleF tile_rect;
			labrador::RectangleF minus_rect;
			labrador::RectangleF plus_rect;
		};

		struct RenameKey
		{
			std::string label;
			std::string token;
			labrador::RectangleF rect;
		};

		void refresh_view();
		void on_pack_reloaded();
		void rebuild_basic_lands();
		void rebuild_rename_keys();
		void rebuild_deck_stats();
		void rebuild_filtered_cards();
		void clamp_page();
		void clamp_list_focus_after_removal(std::size_t prev_vis_rows) noexcept;
		std::size_t total_pages() const noexcept;

		void select_slot(std::size_t slot_index);
		void step_slot(int delta);
		void try_activate_selected_slot();
		int count_in_deck(const std::string& card_id) const noexcept;
		int count_in_sideboard(const std::string& card_id) const noexcept;
		void add_card(const std::string& card_id);
		void remove_card(const std::string& card_id);
		void add_sideboard_card(const std::string& card_id);
		void remove_sideboard_card(const std::string& card_id);
		void set_mode(ListMode mode);
		void clear_color_filter();
		void toggle_color_bit(std::uint8_t bit);
		void toggle_mv_bucket(int bucket);
		void toggle_modifier_flag(rules::ModifierFlag flag);
		void toggle_upgrade_sort();
		void open_filter_sheet();
		CardFilterSheetOptions filter_sheet_options() const noexcept;
		void on_filter_changed();
		void step_page(int delta);
		const world::DeckUpgradeSuggestion* find_upgrade_suggestion(
			const std::string& card_id) const noexcept;

		void open_stats_modal(int initial_tab = 0);
		void reset_goldfish_state();
		void sync_goldfish_after_deck_change();
		void goldfish_deal_new_hand(bool advance_seed = true);
		void goldfish_mulligan();
		void goldfish_toggle_bottom_index(std::size_t hand_index);
		void goldfish_keep_hand();
		void goldfish_step_turn();
		void rebuild_goldfish_odds();

		void open_rename_modal();
		void close_rename_modal();
		void confirm_rename();
		void handle_rename_tap(const labrador::Vector2F& pos);

		void open_inspector(const std::string& card_id);
		void close_inspector();
		void craft_inspected_card();
		void request_salvage_inspected_card();
		void execute_salvage_card();
		void apply_auto_lands();
		void request_auto_build();
		void execute_auto_build();
		void request_reset_starter();
		void execute_reset_starter();
		void export_deck_code();
		void request_import_deck_code();
		void apply_imported_deck_code(const std::string& raw_text);
		void confirm_pending_action();
		void cancel_pending_action();
		void show_toast(const std::string& text, float duration = 1.8f);
		std::string describe_current_focus() const;
		void announce_focus_if_changed(bool show_focus_ring) noexcept;

		void handle_tap(const labrador::Vector2F& pos);
		void handle_long_press(const labrador::Vector2F& pos);
		std::string card_id_at(const labrador::Vector2F& pos) const;

		world::CustomDeck* current_deck() noexcept;
		const world::CustomDeck* current_deck() const noexcept;

		void draw_top_slot_bar(
			labrador::DrawList& list,
			const labrador::RenderResources& resources) const;
		void draw_deck_header(
			labrador::DrawList& list,
			const labrador::RenderResources& resources) const;
		void draw_mana_curve(
			labrador::DrawList& list,
			const labrador::RenderResources& resources) const;
		void draw_land_strip(
			labrador::DrawList& list,
			const labrador::RenderResources& resources) const;
		void draw_filter_bar(
			labrador::DrawList& list,
			const labrador::RenderResources& resources) const;
		void draw_card_list(
			labrador::DrawList& list,
			const labrador::RenderResources& resources) const;
		void draw_bottom_bar(
			labrador::DrawList& list,
			const labrador::RenderResources& resources) const;
		void draw_rename_modal(
			labrador::DrawList& list,
			const labrador::RenderResources& resources) const;
		void draw_stats_modal(
			labrador::DrawList& list,
			const labrador::RenderResources& resources) const;
		void draw_confirm_modal(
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

		std::size_t selected_slot_ = 0;
		ListMode mode_ = ListMode::deck;
		CardFilterState filter_{};
		CardFilterSheet filter_sheet_;
		CardSearchIndex search_index_;
		bool upgrade_sort_ = false;
		std::size_t page_ = 0;

		std::vector<LandTileLayout> land_tiles_;
		std::vector<std::string> filtered_card_ids_;
		std::vector<world::DeckUpgradeSuggestion> upgrade_suggestions_;

		world::DeckValidationResult validation_;
		rules::ModifierFlags active_modifier_flags_{};
		std::array<world::ModifierLegalityResult, 4> format_legalities_{}; // pauper, singleton, peasant, tribal
		world::ModifierLegalityResult combined_modifier_legality_{};
		world::ModifierLegalityResult pauper_legality_;
		world::ModifierLegalityResult singleton_legality_;
		world::DeckStats deck_stats_;
		int land_count_ = 0;
		int creature_count_ = 0;
		int spell_count_ = 0;
		int total_count_ = 0;
		int sideboard_count_ = 0;

		bool stats_modal_open_ = false;
		int stats_modal_tab_ = 0; // 0 = STATS, 1 = GOLDFISH
		std::uint64_t goldfish_seed_ = 0x474F4C44ULL;
		int goldfish_hand_num_ = 0;
		int goldfish_mulligans_ = 0;
		bool goldfish_kept_ = false;
		bool goldfish_on_draw_ = false;
		int goldfish_turn_ = 0;
		std::vector<std::string> goldfish_library_;
		std::vector<std::string> goldfish_hand_;
		std::vector<bool> goldfish_bottom_marks_;
		int goldfish_lands_in_play_ = 0;
		int goldfish_creatures_played_ = 0;
		int goldfish_spells_played_ = 0;
		std::array<std::string, 3> goldfish_turn_logs_{};
		int goldfish_odds_keep_pct_ = 0;
		int goldfish_odds_screw_pct_ = 0;
		int goldfish_odds_flood_pct_ = 0;
		int goldfish_odds_t3_3lands_pct_ = 0;
		int goldfish_odds_t3_lands_tenths_ = 0;
		bool rename_open_ = false;
		ConfirmAction confirm_action_ = ConfirmAction::none;
		int confirm_focus_ = 1; // 0 = confirm, 1 = CANCEL
		std::string confirm_title_;
		std::string confirm_body_;
		std::string confirm_ok_label_;
		std::optional<world::DeckCodeImportSummary> pending_import_summary_;
		std::string rename_draft_;
		float cursor_timer_ = 0.0f;
		std::vector<RenameKey> rename_keys_;

		std::optional<std::string> inspected_card_id_;
		std::string inspected_wrapped_rules_;
		std::string inspected_wrapped_flavor_;
		int inspector_action_focus_ = 2; // 0 = CRAFT, 1 = SALVAGE, 2 = CLOSE
		std::optional<std::string> pending_salvage_card_id_;

		std::string toast_text_;
		float toast_timer_ = 0.0f;
		int focus_zone_ = 2; // 0 = curve bars (0..6) + actions (7..9), 1 = bar (0=UPG, 1=FILTER), 2 = list/BACK, 3 = header (0..3), 4 = land strip
		std::size_t curve_focus_ = 0;
		std::size_t header_focus_ = 0; // 0=RENAME, 1=USE DECK, 2=EXPORT CODE, 3=IMPORT CODE
		std::size_t land_focus_ = 0;   // 0..land_tiles_.size()-1
		std::size_t bar_focus_ = 1;    // 0=UPG, 1=FILTER
		std::size_t list_focus_ = 0;   // 0..vis_rows-1 = card rows, vis_rows = BACK
		int stats_modal_focus_ = 3;    // 0=AUTO-LANDS, 1=AUTO-BUILD, 2=RESET STARTER, 3=CLOSE, 4..10=MV 0..6+
		std::size_t rename_focus_ = 0; // 0..keys-1 = keys, keys = CANCEL, keys+1 = SAVE
		float focus_pulse_ = 0.0f;
		std::uint64_t seen_reload_generation_ = 0;
		std::string last_aria_focus_;
	};
}
