#pragma once

#include "engine/core/state.h"
#include "engine/render/camera.h"
#include "engine/render/renderer.h"
#include "engine/render/viewport.h"
#include "game/game_session.h"
#include "game/ui_theme.h"
#include "rules/mana.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace manaclub::game
{
	class ShopState final : public labrador::State
	{
	public:
		explicit ShopState(std::shared_ptr<GameSession> session);

		void init() override;
		void on_resume() override;
		void update(float dt) override;
		void draw(labrador::Renderer& renderer) const override;
		void on_window_size_changed(int width, int height) override;

	private:
		enum class ShopTab : std::uint8_t
		{
			packs,
			singles,
		};

		void refresh_view();
		void set_tab(ShopTab tab);
		void set_booster_qty(int qty);
		void set_color_filter(std::optional<rules::ManaColor> color);
		void rebuild_filtered_singles();
		std::size_t items_per_page() const noexcept;
		std::size_t total_pages() const noexcept;
		std::size_t& active_page_ref() noexcept;
		std::size_t active_page() const noexcept;
		void clamp_page() noexcept;
		void step_page(int delta);
		void open_free_bonus_booster();
		void open_all_bonus_boosters();
		void buy_booster(std::size_t booster_index);
		void buy_single(std::size_t pack_card_index);
		void open_inspector(std::size_t pack_card_index);
		void close_inspector() noexcept;
		void show_toast(std::string message, bool is_success = false);

		std::shared_ptr<GameSession> session_;
		labrador::Viewport viewport_;
		labrador::Camera camera_ = labrador::Camera::default_camera;
		float view_height_ = logical_height;
		PointerTracker pointer_;

		ShopTab tab_ = ShopTab::packs;
		int booster_qty_ = 1;
		std::optional<rules::ManaColor> color_filter_;
		std::vector<std::size_t> filtered_singles_;

		std::size_t packs_page_ = 0;
		std::size_t singles_page_ = 0;

		std::optional<std::size_t> inspected_card_index_;
		std::string inspected_wrapped_rules_;
		std::string inspected_wrapped_flavor_;

		float pulse_time_ = 0.0f;
		std::size_t focus_index_ = 0;
		std::string toast_text_;
		float toast_timer_ = 0.0f;
		bool toast_is_success_ = false;
	};
}
