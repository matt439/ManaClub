#pragma once

#include "engine/core/state.h"
#include "engine/render/camera.h"
#include "engine/render/colour.h"
#include "engine/render/renderer.h"
#include "engine/render/viewport.h"
#include "game/game_session.h"
#include "game/ui_theme.h"
#include "world/campaign.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace manaclub::game
{
	class BoosterOpenState final : public labrador::State
	{
	public:
		BoosterOpenState(
			std::shared_ptr<GameSession> session,
			world::BoosterOpenResult result);

		void init() override;
		void update(float dt) override;
		void draw(labrador::Renderer& renderer) const override;
		void on_activated() override;
		void on_deactivated() override;
		void on_window_size_changed(int width, int height) override;

	private:
		enum class Stage : std::uint8_t
		{
			sealed,
			revealing,
			summary,
		};

		struct SparkParticle
		{
			float x = 0.0f;
			float y = 0.0f;
			float vx = 0.0f;
			float vy = 0.0f;
			float size = 3.0f;
			float life = 0.0f;
			float max_life = 0.5f;
			labrador::Colour colour = labrador::Colour::white;
		};

		void refresh_view();
		const rules::CardDef* find_pull_card(std::size_t index) const noexcept;
		labrador::Colour pack_theme_colour() const noexcept;
		float next_unit_float() noexcept;
		void spawn_burst(
			float cx,
			float cy,
			int count,
			float min_speed,
			float max_speed,
			const labrador::Colour& primary,
			const labrador::Colour& secondary);
		void trigger_flash(const labrador::Colour& colour, float alpha) noexcept;
		void update_effects(float dt);
		void update_foil_tilt(float dt, const PointerSnapshot& ptr);
		void tear_pack();
		void reveal_next();
		void reveal_all();
		void open_inspector(std::size_t index);
		void close_inspector();
		void cache_reveal_rules_text();
		void rewrap_cached_text();
		std::string describe_summary_focus() const;
		void announce_stage_entry() const;
		std::size_t summary_page_count() const noexcept;
		void step_summary_page(int delta);
		std::size_t mini_strip_start() const noexcept;
		std::size_t mini_strip_count() const noexcept;

		void draw_sealed(
			labrador::DrawList& list,
			const labrador::RenderResources& resources) const;
		void draw_revealing(
			labrador::DrawList& list,
			const labrador::RenderResources& resources) const;
		void draw_summary(
			labrador::DrawList& list,
			const labrador::RenderResources& resources) const;
		void draw_spotlight_card(
			labrador::DrawList& list,
			const labrador::RenderResources& resources,
			const world::BoosterPull& pull,
			const rules::CardDef* def) const;
		void draw_equipped_card_back(
			labrador::DrawList& list,
			const labrador::RenderResources& resources,
			const labrador::RectangleF& rect,
			const PaletteColours& palette) const;
		void draw_particles(labrador::DrawList& list) const;

		std::shared_ptr<GameSession> session_;
		world::BoosterOpenResult result_;
		labrador::Viewport viewport_;
		labrador::Camera camera_ = labrador::Camera::default_camera;
		float view_height_ = logical_height;
		PointerTracker pointer_;

		Stage stage_ = Stage::sealed;
		std::size_t revealed_count_ = 0;
		std::size_t summary_page_ = 0;
		float elapsed_time_ = 0.0f;
		float reveal_anim_ = 1.0f;
		float flash_alpha_ = 0.0f;
		labrador::Colour flash_colour_ = labrador::Colour::white;
		std::uint32_t fx_rng_ = 0x51A7C3D9u;
		std::vector<SparkParticle> particles_;

		std::string cached_reveal_rules_;
		std::optional<std::size_t> inspected_index_;
		std::string inspected_rules_;
		std::string inspected_flavor_;
		std::size_t summary_focus_ = 0; // 0..page_items-1 = cards, then prev/next/done
		int reveal_focus_ = 0; // 0 = NEXT/SUMMARY, 1 = REVEAL ALL
		labrador::Vector2F foil_tilt_ = labrador::Vector2F::zero;
		std::uint64_t last_reload_gen_ = 0;
		bool last_large_text_mode_ = false;
	};
}
