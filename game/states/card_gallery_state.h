#pragma once

#include "engine/core/state.h"
#include "engine/render/camera.h"
#include "engine/render/renderer.h"
#include "engine/render/viewport.h"
#include "game/game_session.h"
#include "game/ui_theme.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace manaclub::game
{
	class CardGalleryState final : public labrador::State
	{
	public:
		explicit CardGalleryState(std::shared_ptr<GameSession> session);

		void init() override;
		void update(float dt) override;
		void draw(labrador::Renderer& renderer) const override;
		void on_window_size_changed(int width, int height) override;

	private:
		enum class GalleryFilter : std::uint8_t
		{
			all,
			owned,
			missing,
		};

		void refresh_view();
		void set_filter(GalleryFilter filter);
		void rebuild_filtered_list();
		void refresh_collection_summary();
		void step_card(int delta);
		void update_cached_card_text();

		std::shared_ptr<GameSession> session_;
		labrador::Viewport viewport_;
		labrador::Camera camera_ = labrador::Camera::default_camera;
		float view_height_ = logical_height;
		PointerTracker pointer_;

		GalleryFilter filter_ = GalleryFilter::all;
		std::vector<std::size_t> filtered_indices_;
		std::size_t filtered_pos_ = 0;

		std::string pack_name_line_;
		std::string collection_line_;
		bool collection_complete_ = false;

		std::string counter_line_;
		std::string owned_badge_text_;
		bool current_is_land_ = false;
		int current_owned_count_ = 0;
		std::string wrapped_rules_;
		std::string wrapped_flavor_;
		std::size_t focus_zone_ = 2; // 0 = filter, 1 = card browse, 2 = bottom bar
		std::size_t focus_col_ = 2;  // filter: 0..2, bottom: 0=prev,1=back,2=next
		float focus_pulse_ = 0.0f;
	};
}
