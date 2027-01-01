#pragma once

#include "engine/core/state.h"
#include "engine/render/camera.h"
#include "engine/render/renderer.h"
#include "engine/render/viewport.h"
#include "game/game_session.h"
#include "game/ui_theme.h"
#include "world/puzzle.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace manaclub::game
{
	class PuzzleState final : public labrador::State
	{
	public:
		explicit PuzzleState(std::shared_ptr<GameSession> session);

		void init() override;
		void on_resume() override;
		void on_activated() override;
		void on_deactivated() override;
		void update(float dt) override;
		void draw(labrador::Renderer& renderer) const override;
		void on_window_size_changed(int width, int height) override;

	private:
		enum class PuzzleFilter : std::uint8_t
		{
			all,
			easy,
			medium,
			hard,
		};

		void refresh_view();
		void set_filter(PuzzleFilter filter);
		void cycle_filter(int delta);
		void rebuild_filtered_puzzles();
		std::size_t items_per_page() const noexcept;
		std::size_t total_pages() const noexcept;
		void clamp_page_and_selection() noexcept;
		void step_page(int delta);
		void step_selection(int delta);
		void launch_puzzle(std::size_t pack_puzzle_index);
		void show_toast(std::string message, bool is_success);
		void announce_puzzle_selection() const;
		int count_solved_total() const noexcept;
		int count_par_achieved() const noexcept;
		int count_par_total() const noexcept;

		std::shared_ptr<GameSession> session_;
		labrador::Viewport viewport_;
		labrador::Camera camera_ = labrador::Camera::default_camera;
		float view_height_ = logical_height;
		PointerTracker pointer_;

		PuzzleFilter filter_ = PuzzleFilter::all;
		std::vector<std::size_t> filtered_indices_;
		std::size_t page_ = 0;
		std::size_t selected_slot_ = 0;

		std::string toast_text_;
		float toast_timer_ = 0.0f;
		bool toast_is_success_ = false;
		float anim_time_ = 0.0f;
		std::uint64_t last_reload_gen_ = 0;
	};
}
