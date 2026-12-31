#pragma once

#include "engine/math/rectanglef.h"
#include "engine/math/vector2f.h"
#include "engine/render/colour.h"
#include "engine/render/render_resources.h"
#include "engine/render/renderer.h"
#include "game/ui_theme.h"

#include <string>
#include <vector>

namespace manaclub::game
{
	struct PermLunge
	{
		int instance_id = 0;
		labrador::Vector2F offset{};
		float timer = 0.0f;
		float duration = 0.22f;
	};

	struct DuelProjectile
	{
		labrador::Vector2F from{};
		labrador::Vector2F to{};
		labrador::Colour colour = labrador::Colour::white;
		float timer = 0.0f;
		float duration = 0.26f;
		float size = 6.0f;
	};

	struct FloatingTextPop
	{
		labrador::Vector2F pos{};
		labrador::Colour colour = labrador::Colour::white;
		std::string text;
		float timer = 0.0f;
		float duration = 0.78f;
		float rise_px = 24.0f;
	};

	struct DuelParticle
	{
		labrador::Vector2F pos{};
		labrador::Vector2F vel{};
		labrador::Colour colour = labrador::Colour::white;
		float timer = 0.0f;
		float duration = 0.36f;
		float size = 3.0f;
	};

	struct CardFlight
	{
		labrador::Vector2F from{};
		labrador::Vector2F to{};
		labrador::Colour colour = labrador::Colour::white;
		std::string label;
		float timer = 0.0f;
		float duration = 0.22f;
		float arc_height = 18.0f;
		labrador::Vector2F size{ 14.0f, 20.0f };
	};

	struct ClashRing
	{
		labrador::Vector2F center{};
		labrador::Colour colour = labrador::Colour::white;
		float timer = 0.0f;
		float duration = 0.24f;
		float start_radius = 4.0f;
		float end_radius = 26.0f;
	};

	// Lightweight visual-effects state for duels: attack lunges, projectiles,
	// mini-card flight arcs, combat clash rings, floating damage/status tags,
	// pixel particle bursts, phase banner, and damped screen shake
	// (automatically suppressed when reduce_motion is true).
	class DuelVfxState
	{
	public:
		void reset() noexcept;
		void update(float dt, bool reduce_motion);

		void trigger_shake(float intensity, float duration = 0.18f, bool reduce_motion = false) noexcept;
		void trigger_lunge(int instance_id, const labrador::Vector2F& offset, float duration = 0.22f);
		void spawn_projectile(
			const labrador::Vector2F& from,
			const labrador::Vector2F& to,
			const labrador::Colour& colour,
			float duration = 0.26f,
			float size = 6.0f);
		void spawn_floating_text(
			const labrador::Vector2F& pos,
			std::string text,
			const labrador::Colour& colour,
			float duration = 0.78f);
		void spawn_burst(
			const labrador::Vector2F& center,
			const labrador::Colour& colour,
			int count = 8,
			float speed = 58.0f);
		void spawn_card_flight(
			const labrador::Vector2F& from,
			const labrador::Vector2F& to,
			const labrador::Colour& colour,
			std::string label = "",
			float duration = 0.22f,
			float arc_height = 18.0f,
			bool reduce_motion = false);
		void spawn_clash_ring(
			const labrador::Vector2F& center,
			const labrador::Colour& colour,
			float duration = 0.24f,
			float end_radius = 26.0f,
			bool reduce_motion = false);
		void show_phase_banner(std::string text, const labrador::Colour& colour, float duration = 0.95f);

		labrador::Vector2F shake_offset(bool reduce_motion) const noexcept;
		labrador::Vector2F lunge_offset(int instance_id, bool reduce_motion) const noexcept;

		std::size_t active_projectile_count() const noexcept { return this->projectiles_.size(); }
		std::size_t active_text_count() const noexcept { return this->floating_texts_.size(); }
		std::size_t active_particle_count() const noexcept { return this->particles_.size(); }
		std::size_t active_flight_count() const noexcept { return this->card_flights_.size(); }
		std::size_t active_clash_count() const noexcept { return this->clash_rings_.size(); }
		float shake_timer() const noexcept { return this->shake_timer_; }
		bool has_phase_banner() const noexcept { return this->banner_timer_ > 0.0f && !this->banner_text_.empty(); }

		void draw(
			labrador::DrawList& list,
			const labrador::RenderResources& resources,
			labrador::FontHandle small_font,
			labrador::FontHandle mono_font,
			const PaletteColours& palette,
			bool reduce_motion) const;

	private:
		std::vector<PermLunge> lunges_;
		std::vector<DuelProjectile> projectiles_;
		std::vector<FloatingTextPop> floating_texts_;
		std::vector<DuelParticle> particles_;
		std::vector<CardFlight> card_flights_;
		std::vector<ClashRing> clash_rings_;
		std::string banner_text_;
		labrador::Colour banner_colour_ = labrador::Colour::white;
		float banner_timer_ = 0.0f;
		float banner_duration_ = 0.95f;
		float shake_timer_ = 0.0f;
		float shake_duration_ = 0.18f;
		float shake_intensity_ = 0.0f;
		float elapsed_ = 0.0f;
	};
}
