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
#include <optional>
#include <string>
#include <vector>

namespace manaclub::game
{
	class ProfileState final : public labrador::State
	{
	public:
		explicit ProfileState(std::shared_ptr<GameSession> session);

		void init() override;
		void update(float dt) override;
		void draw(labrador::Renderer& renderer) const override;
		void on_resume() override;
		void on_activated() override;
		void on_deactivated() override;
		void on_window_size_changed(int width, int height) override;

	private:
		enum class Tab : std::uint8_t
		{
			stats,
			achievements,
			style,
		};

		enum class StyleCategory : std::uint8_t
		{
			playmats,
			card_backs,
			avatars,
			foils,
		};

		struct StyleItem
		{
			std::string id;
			std::string name;
			std::string description;
			std::string art_key;
			std::string primary_hex;
			std::string secondary_hex;
			std::string accent_hex;
			bool is_default = false;
			bool is_equipped = false;
			bool is_foil = false;
		};

		void refresh_view();
		void set_tab(Tab tab);
		void step_tab(int delta);
		void set_style_category(StyleCategory category);
		void step_style_category(int delta);
		void step_badge_page(int delta);
		void step_ach_page(int delta);
		void step_style_page(int delta);
		std::size_t badge_total_pages() const noexcept;
		std::size_t ach_total_pages() const noexcept;
		std::vector<StyleItem> build_style_items() const;
		std::size_t style_total_pages(std::size_t item_count) const noexcept;
		void sync_style_preview_selection(bool reset_to_equipped);
		void activate_style_preview_action();
		void equip_style_item(const StyleItem& item);
		void open_foil_inspector(const std::string& card_id);
		void rewrap_inspector_text();
		void clamp_inspector_scroll();
		std::string describe_focus() const;
		void announce_focus() const;
		void draw_style_tab(
			labrador::DrawList& list,
			const labrador::RenderResources& resources,
			float eh) const;

		std::shared_ptr<GameSession> session_;
		labrador::Viewport viewport_;
		labrador::Camera camera_ = labrador::Camera::default_camera;
		float view_height_ = logical_height;
		PointerTracker pointer_;
		Tab active_tab_ = Tab::stats;
		std::size_t badge_page_ = 0;
		std::size_t ach_page_ = 0;
		StyleCategory style_category_ = StyleCategory::playmats;
		std::size_t style_page_ = 0;
		std::string style_preview_id_;
		bool played_ach_fanfare_ = false;
		std::optional<std::string> inspected_card_id_;
		std::string wrapped_rules_;
		std::string wrapped_flavor_;
		float inspector_scroll_ = 0.0f;
		bool inspector_show_reminders_ = true;
		std::size_t focus_index_ = 0;
		std::uint64_t last_reload_gen_ = 0;
		bool last_large_text_mode_ = false;
		float anim_time_ = 0.0f;
	};
}
