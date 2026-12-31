#pragma once

#include "engine/app/application.h"
#include "engine/core/state.h"
#include "engine/render/camera.h"
#include "engine/render/renderer.h"
#include "engine/render/viewport.h"
#include "game/game_session.h"
#include "game/ui_theme.h"
#include "world/campaign.h"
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
		void update(float dt) override;
		void draw(labrador::Renderer& renderer) const override;
		void on_window_size_changed(int width, int height) override;

	private:
		enum class ListMode : std::uint8_t
		{
			deck,
			collection,
		};

		enum class TypeFilter : std::uint8_t
		{
			all,
			creature,
			spell,
			land,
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
		void rebuild_basic_lands();
		void rebuild_rename_keys();
		void rebuild_deck_stats();
		void rebuild_filtered_cards();
		void clamp_page();
		std::size_t total_pages() const noexcept;

		void select_slot(std::size_t slot_index);
		void try_activate_selected_slot();
		int count_in_deck(const std::string& card_id) const noexcept;
		void add_card(const std::string& card_id);
		void remove_card(const std::string& card_id);
		void set_mode(ListMode mode);
		void set_color_filter(std::optional<rules::ManaColor> color);
		void cycle_type_filter();
		void step_page(int delta);

		void open_rename_modal();
		void close_rename_modal();
		void confirm_rename();
		void handle_rename_tap(const labrador::Vector2F& pos);

		void open_inspector(const std::string& card_id);
		void close_inspector();
		void apply_auto_lands();
		void export_deck_code();
		void request_import_deck_code();
		void apply_imported_deck_code(const std::string& raw_text);
		void show_toast(const std::string& text, float duration = 1.8f);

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
		std::optional<rules::ManaColor> color_filter_;
		TypeFilter type_filter_ = TypeFilter::all;
		std::size_t page_ = 0;

		std::vector<LandTileLayout> land_tiles_;
		std::vector<std::string> filtered_card_ids_;

		world::DeckValidationResult validation_;
		world::ModifierLegalityResult pauper_legality_;
		world::ModifierLegalityResult singleton_legality_;
		world::DeckStats deck_stats_;
		std::array<int, 6> curve_buckets_{};
		int land_count_ = 0;
		int creature_count_ = 0;
		int spell_count_ = 0;
		int total_count_ = 0;

		bool stats_modal_open_ = false;
		bool rename_open_ = false;
		std::string rename_draft_;
		float cursor_timer_ = 0.0f;
		std::vector<RenameKey> rename_keys_;

		std::optional<std::string> inspected_card_id_;
		std::string inspected_wrapped_rules_;
		std::string inspected_wrapped_flavor_;

		std::string toast_text_;
		float toast_timer_ = 0.0f;
		std::size_t list_focus_ = 0; // 0..vis_rows-1 = card rows, vis_rows = BACK
		int stats_modal_focus_ = 1;  // 0 = AUTO-LANDS, 1 = CLOSE
		std::size_t rename_focus_ = 0; // 0..keys-1 = keys, keys = CANCEL, keys+1 = SAVE
		float focus_pulse_ = 0.0f;
	};
}
