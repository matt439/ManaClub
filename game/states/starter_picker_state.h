#pragma once

#include "engine/core/state.h"
#include "engine/render/camera.h"
#include "engine/render/renderer.h"
#include "engine/render/viewport.h"
#include "game/game_session.h"
#include "world/campaign.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace manaclub::game
{
	class StarterPickerState final : public labrador::State
	{
	public:
		StarterPickerState(std::shared_ptr<GameSession> session, bool allow_back = true);

		void init() override;
		void update(float dt) override;
		void draw(labrador::Renderer& renderer) const override;
		void on_activated() override;
		void on_deactivated() override;
		void on_window_size_changed(int width, int height) override;

	private:
		struct DeckListEntry
		{
			std::string card_id;
			int count = 0;
		};

		void refresh_view();
		void handle_pack_reloaded();
		std::size_t main_focus_item_count() const noexcept;
		std::size_t full_deck_visible_count() const noexcept;
		void clamp_full_deck_focus() noexcept;
		void step_deck(int delta);
		void rebuild_preview();
		void open_full_deck();
		void close_full_deck();
		void step_full_deck_page(int delta);
		std::size_t full_deck_total_pages() const noexcept;
		void open_inspector(const std::string& card_id);
		void rewrap_inspector_text();
		void clamp_inspector_scroll();
		void toggle_casual_assist();
		void start_adventure();
		void play_first_duel();
		std::string describe_main_focus() const;
		std::string describe_full_deck_focus() const;
		void announce_deck_summary() const;
		void draw_full_deck_modal(
			labrador::DrawList& list,
			const labrador::RenderResources& resources,
			float eh) const;

		std::shared_ptr<GameSession> session_;
		bool allow_back_ = true;
		labrador::Viewport viewport_;
		labrador::Camera camera_ = labrador::Camera::default_camera;
		float view_height_ = logical_height;
		PointerTracker pointer_;

		std::size_t deck_index_ = 0;
		std::string current_deck_id_;
		std::string current_deck_name_;
		world::DeckStats deck_stats_;
		float avg_mana_value_ = 0.0f;
		std::string archetype_label_;
		std::string difficulty_label_;
		std::string summary_line_;
		std::vector<std::string> key_card_ids_;
		std::vector<DeckListEntry> full_deck_entries_;

		bool full_deck_open_ = false;
		std::size_t full_deck_page_ = 0;
		std::size_t full_deck_focus_index_ = 0;

		std::optional<std::string> inspected_card_id_;
		std::string wrapped_rules_;
		std::string wrapped_flavor_;
		float inspector_scroll_ = 0.0f;
		bool inspector_scroll_dragging_ = false;
		float inspector_scroll_drag_start_ = 0.0f;
		bool inspector_show_reminders_ = true;

		// Main focus order: 0 = selector, 1 = FULL DECK, 2..1+key_count = key cards,
		// 2+key_count = CASUAL ASSIST, 3+key_count = START,
		// 4+key_count = BACK (optional), 5+key_count = PLAY FIRST DUEL (optional).
		std::size_t focus_index_ = 0;
		float focus_pulse_ = 0.0f;
		std::uint64_t seen_reload_generation_ = 0;
		bool pending_casual_assist_ = false;
	};
}
