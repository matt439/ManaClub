#pragma once

#include "engine/core/state.h"
#include "engine/render/camera.h"
#include "engine/render/renderer.h"
#include "engine/render/viewport.h"
#include "game/game_session.h"

#include <array>
#include <cstddef>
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
		void on_window_size_changed(int width, int height) override;

	private:
		void refresh_view();
		void step_deck(int delta);
		void rebuild_preview();
		void open_inspector(const std::string& card_id);
		void start_adventure();

		std::shared_ptr<GameSession> session_;
		bool allow_back_ = true;
		labrador::Viewport viewport_;
		labrador::Camera camera_ = labrador::Camera::default_camera;
		float view_height_ = logical_height;
		PointerTracker pointer_;

		std::size_t deck_index_ = 0;
		std::string current_deck_id_;
		std::string current_deck_name_;
		int land_count_ = 0;
		int creature_count_ = 0;
		int spell_count_ = 0;
		std::array<bool, rules::mana_color_count> deck_colors_{};
		std::vector<std::string> key_card_ids_;

		std::optional<std::string> inspected_card_id_;
		std::string wrapped_rules_;
		std::string wrapped_flavor_;
		std::size_t focus_index_ = 0; // 0 = selector, 1..N = key cards, N+1 = start, N+2 = back
		float focus_pulse_ = 0.0f;
	};
}
