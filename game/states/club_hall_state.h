#pragma once

#include "engine/app/application.h"
#include "engine/core/state.h"
#include "engine/render/camera.h"
#include "engine/render/renderer.h"
#include "engine/render/viewport.h"
#include "game/ui_theme.h"
#include "world/campaign.h"
#include "world/pack.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace manaclub::game
{
	class ClubHallState final : public labrador::State
	{
	public:
		ClubHallState(labrador::Application* app, bool enable_saves);

		void init() override;
		void update(float dt) override;
		void draw(labrador::Renderer& renderer) const override;
		void on_window_size_changed(int width, int height) override;

	private:
		void refresh_view();
		void cycle_deck(int delta);
		void cycle_club(int delta);
		void open_npc_modal(std::size_t npc_index);
		void launch_selected_duel();
		void persist_save();

		labrador::Application* app_ = nullptr;
		bool enable_saves_ = true;
		labrador::FontHandle title_font_;
		labrador::FontHandle mono_font_;
		labrador::FontHandle small_font_;
		labrador::Viewport viewport_;
		labrador::Camera camera_ = labrador::Camera::default_camera;
		PointerTracker pointer_;

		world::PackData pack_;
		world::CampaignSave save_;
		PaletteColours palette_;

		std::size_t club_index_ = 0;
		std::size_t npc_page_ = 0;
		std::optional<std::size_t> modal_npc_index_;
		std::string modal_wrapped_greeting_;
		std::uint64_t next_seed_ = 1001;
	};
}
