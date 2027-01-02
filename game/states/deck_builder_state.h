#pragma once

#include "engine/app/application.h"
#include "engine/core/state.h"
#include "engine/render/camera.h"
#include "engine/render/renderer.h"
#include "engine/render/viewport.h"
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
	enum class OwnershipFilter : std::uint8_t
	{
		all,
		owned,
		missing,
	};

	enum class CardColorFilterBit : std::uint8_t
	{
		white = 1u << 0,
		blue = 1u << 1,
		black = 1u << 2,
		red = 1u << 3,
		green = 1u << 4,
		colorless = 1u << 5,
		multicolor = 1u << 6,
	};

	enum class CardTypeFilterBit : std::uint8_t
	{
		creature = 1u << 0,
		instant = 1u << 1,
		sorcery = 1u << 2,
		artifact = 1u << 3,
		enchantment = 1u << 4,
		land = 1u << 5,
	};

	struct CardFilterState
	{
		std::uint8_t color_mask = 0;    // CardColorFilterBit (W/U/B/R/G/C/M); 0 = any
		std::uint8_t mv_mask = 0;       // bits 0..6 for MV 0,1,2,3,4,5,6+; 0 = any
		std::uint8_t rarity_mask = 0;   // bits 0..2 for C/U/R; 0 = any
		std::uint8_t type_mask = 0;     // CardTypeFilterBit; 0 = any
		OwnershipFilter ownership = OwnershipFilter::all;
		std::uint32_t keyword_mask = 0; // rules::KeywordFlags::bits; 0 = any

		void reset(OwnershipFilter default_ownership = OwnershipFilter::all) noexcept;
		int active_count(
			OwnershipFilter default_ownership = OwnershipFilter::all,
			bool count_ownership = true) const noexcept;
		bool has_mv(int bucket) const noexcept;
		void toggle_mv(int bucket) noexcept;
	};

	struct CardFilterSheetOptions
	{
		bool show_ownership = true;
		OwnershipFilter default_ownership = OwnershipFilter::all;
		const char* title = "FILTER CARDS";
	};

	enum class FilterSheetAction : std::uint8_t
	{
		none,
		changed,
		closed,
	};

	bool card_is_colorless(const rules::CardDef& card) noexcept;
	bool card_is_multicolor(const rules::CardDef& card) noexcept;
	bool card_matches_color_mask(
		const rules::CardDef& card,
		std::uint8_t color_mask) noexcept;
	std::uint8_t card_type_filter_bit(rules::CardType type) noexcept;
	std::uint32_t card_effective_keyword_bits(const rules::CardDef& card) noexcept;
	bool card_matches_facets(
		const rules::CardDef& card,
		const CardFilterState& filter) noexcept;
	std::vector<rules::Keyword> collect_pack_keywords(const world::PackData& pack);
	const char* short_keyword_label(rules::Keyword keyword) noexcept;
	int card_primary_color_index(const rules::CardDef& card) noexcept;
	int card_rarity_sort_rank(rules::CardRarity rarity) noexcept;
	std::string compact_card_meta_text(const rules::CardDef& card);

	class CardFilterSheet
	{
	public:
		bool is_open() const noexcept { return this->open_; }
		void open(
			const world::PackData& pack,
			const CardFilterSheetOptions& options);
		void close() noexcept { this->open_ = false; }

		FilterSheetAction handle_tap(
			const labrador::Vector2F& pos,
			float view_height,
			CardFilterState& filter,
			const CardFilterSheetOptions& options);
		FilterSheetAction handle_wheel(float wheel_delta) noexcept;
		FilterSheetAction handle_nav(
			const UiInputSnapshot& ui,
			CardFilterState& filter,
			const CardFilterSheetOptions& options);

		void draw(
			labrador::DrawList& list,
			const labrador::RenderResources& resources,
			labrador::FontHandle mono_font,
			labrador::FontHandle small_font,
			const PaletteColours& palette,
			const CardFilterState& filter,
			const CardFilterSheetOptions& options,
			int match_count,
			float view_height,
			bool show_focus,
			float pulse_time) const;

	private:
		enum class ChipKind : std::uint8_t
		{
			mv,
			color,
			rarity,
			type,
			ownership,
			keyword,
			kw_up,
			kw_down,
			reset,
			close,
		};

		struct Chip
		{
			ChipKind kind = ChipKind::mv;
			std::uint32_t value = 0;
			std::string label;
			labrador::RectangleF rect;
			std::size_t row = 0;
			std::size_t kw_row = 0; // relative row inside keyword viewport (for scroll)
			bool is_keyword_cell = false;
		};

		void rebuild_layout(const CardFilterSheetOptions& options);
		FilterSheetAction activate_chip(
			const Chip& chip,
			CardFilterState& filter,
			const CardFilterSheetOptions& options);
		bool is_chip_selected(
			const Chip& chip,
			const CardFilterState& filter) const noexcept;
		bool is_chip_visible(const Chip& chip) const noexcept;
		labrador::RectangleF visual_chip_rect(
			const Chip& chip,
			float mid_eh) const noexcept;
		void clamp_scroll() noexcept;
		void ensure_focus_visible() noexcept;
		void move_focus_horizontal(int dir) noexcept;
		void move_focus_vertical(int dir) noexcept;

		bool open_ = false;
		std::vector<rules::Keyword> pack_keywords_;
		std::vector<Chip> chips_;
		std::size_t focus_index_ = 0;
		std::size_t keyword_scroll_row_ = 0;
		std::size_t keyword_total_rows_ = 0;
		float kw_section_top_ = 282.0f;
	};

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
