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

struct CardSlam
{
	int instance_id = 0;
	float timer = 0.0f;
	float duration = 0.20f;
	float peak_scale = 1.25f;
	bool heavy = false;
};

struct DuelProjectile
{
	labrador::Vector2F from{};
	labrador::Vector2F to{};
	labrador::Colour colour = labrador::Colour::white;
	float timer = 0.0f;
	float duration = 0.26f;
	float size = 6.0f;
	float delay = 0.0f;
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
	labrador::Vector2F size{14.0f, 20.0f};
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

struct SagaFlipFx
{
	labrador::Vector2F center{};
	std::string chapter_label;
	labrador::Colour parchment_colour = labrador::Colour(238, 226, 192);
	labrador::Colour sparkle_colour = labrador::Colour(248, 210, 92);
	float timer = 0.0f;
	float duration = 0.44f;
	bool burst_spawned = false;
};

struct ExileImplosionFx
{
	labrador::Vector2F center{};
	labrador::Colour violet_colour = labrador::Colour(176, 98, 240);
	labrador::Colour gold_colour = labrador::Colour(248, 208, 96);
	float timer = 0.0f;
	float duration = 0.36f;
};

struct CounterShatterFx
{
	labrador::Vector2F center{};
	labrador::Colour red_colour = labrador::Colour(236, 72, 82);
	labrador::Colour cyan_colour = labrador::Colour(72, 224, 240);
	float timer = 0.0f;
	float duration = 0.38f;
};

// Lightweight visual-effects state for duels: attack lunges, projectiles,
// mini-card flight arcs, combat clash rings, Saga parchment chapter flips,
// exile implosions, counterspell X shatters, floating damage/status tags,
// pixel particle bursts, phase banner, and damped screen shake
// (automatically suppressed when reduce_motion is true).
class DuelVfxState
{
public:
	void reset() noexcept;
	void update(float dt, bool reduce_motion);

	void trigger_shake(float intensity, float duration = 0.18f,
					   bool reduce_motion = false) noexcept;
	void trigger_hitstop(float duration, bool reduce_motion = false) noexcept;
	bool in_hitstop() const noexcept;
	bool tick_hitstop(float dt) noexcept;
	void trigger_lunge(int instance_id, const labrador::Vector2F& offset, float duration = 0.22f,
					   bool reduce_motion = false);
	void trigger_card_slam(int instance_id, const labrador::Vector2F& center, bool heavy = false,
						   float duration = 0.20f, float peak_scale = 1.25f,
						   bool reduce_motion = false);
	void spawn_projectile(const labrador::Vector2F& from, const labrador::Vector2F& to,
						  const labrador::Colour& colour, float duration = 0.26f, float size = 6.0f,
						  bool reduce_motion = false);
	void spawn_floating_text(const labrador::Vector2F& pos, std::string text,
							 const labrador::Colour& colour, float duration = 0.78f);
	void spawn_burst(const labrador::Vector2F& center, const labrador::Colour& colour,
					 int count = 8, float speed = 58.0f, bool reduce_motion = false);
	void spawn_card_flight(const labrador::Vector2F& from, const labrador::Vector2F& to,
						   const labrador::Colour& colour, std::string label = "",
						   float duration = 0.22f, float arc_height = 18.0f,
						   bool reduce_motion = false);
	void spawn_clash_ring(const labrador::Vector2F& center, const labrador::Colour& colour,
						  float duration = 0.24f, float end_radius = 26.0f,
						  bool reduce_motion = false);
	void spawn_combat_lunge(int instance_id, const labrador::Vector2F& from,
							const labrador::Vector2F& to, float distance = 12.0f,
							float duration = 0.22f, bool reduce_motion = false);
	void spawn_projectile_stream(const labrador::Vector2F& from, const labrador::Vector2F& to,
								 const labrador::Colour& colour, int count = 3,
								 float duration = 0.26f, float size = 5.0f, float stagger = 0.055f,
								 bool reduce_motion = false);
	void spawn_lifelink_stream(const labrador::Vector2F& from,
							   const labrador::Vector2F& life_box_center,
							   const labrador::Colour& colour = labrador::Colour(96, 226, 134),
							   int count = 3, bool reduce_motion = false);
	void spawn_damage_stream(const labrador::Vector2F& from, const labrador::Vector2F& target,
							 const labrador::Colour& colour = labrador::Colour(236, 92, 72),
							 int count = 2, bool reduce_motion = false);
	void spawn_saga_flip(const labrador::Vector2F& center, std::string chapter_label = {},
						 const labrador::Colour& parchment_colour = labrador::Colour(238, 226, 192),
						 const labrador::Colour& sparkle_colour = labrador::Colour(248, 210, 92),
						 float duration = 0.44f, bool reduce_motion = false);
	void spawn_exile_implosion(const labrador::Vector2F& center, float duration = 0.36f,
							   bool reduce_motion = false);
	void spawn_death_burst(const labrador::Vector2F& center, bool reduce_motion = false);
	void spawn_counter_shatter(const labrador::Vector2F& center, bool reduce_motion = false,
							   float duration = 0.38f);
	void show_phase_banner(std::string text, const labrador::Colour& colour,
						   float duration = 0.95f);

	labrador::Vector2F shake_offset(bool reduce_motion) const noexcept;
	labrador::Vector2F lunge_offset(int instance_id, bool reduce_motion) const noexcept;
	bool card_slam_offset_and_scale(int instance_id, bool reduce_motion,
									labrador::Vector2F& out_offset,
									float& out_scale) const noexcept;

	std::size_t active_card_slam_count() const noexcept
	{
		return this->card_slams_.size();
	}

	std::size_t active_projectile_count() const noexcept
	{
		return this->projectiles_.size();
	}
	std::size_t active_text_count() const noexcept
	{
		return this->floating_texts_.size();
	}
	std::size_t active_particle_count() const noexcept
	{
		return this->particles_.size();
	}
	std::size_t active_flight_count() const noexcept
	{
		return this->card_flights_.size();
	}
	std::size_t active_clash_count() const noexcept
	{
		return this->clash_rings_.size();
	}
	std::size_t active_saga_flip_count() const noexcept
	{
		return this->saga_flips_.size();
	}
	std::size_t active_exile_count() const noexcept
	{
		return this->exile_implosions_.size();
	}
	std::size_t active_counter_shatter_count() const noexcept
	{
		return this->counter_shatters_.size();
	}
	float shake_timer() const noexcept
	{
		return this->shake_timer_;
	}
	bool has_phase_banner() const noexcept
	{
		return this->banner_timer_ > 0.0f && !this->banner_text_.empty();
	}

	void draw(labrador::DrawList& list, const labrador::RenderResources& resources,
			  labrador::FontHandle small_font, labrador::FontHandle mono_font,
			  const PaletteColours& palette, bool reduce_motion) const;

private:
	std::vector<PermLunge> lunges_;
	std::vector<CardSlam> card_slams_;
	std::vector<DuelProjectile> projectiles_;
	std::vector<FloatingTextPop> floating_texts_;
	std::vector<DuelParticle> particles_;
	std::vector<CardFlight> card_flights_;
	std::vector<ClashRing> clash_rings_;
	std::vector<SagaFlipFx> saga_flips_;
	std::vector<ExileImplosionFx> exile_implosions_;
	std::vector<CounterShatterFx> counter_shatters_;
	std::string banner_text_;
	labrador::Colour banner_colour_ = labrador::Colour::white;
	float banner_timer_ = 0.0f;
	float banner_duration_ = 0.95f;
	float shake_timer_ = 0.0f;
	float shake_duration_ = 0.18f;
	float shake_intensity_ = 0.0f;
	float hitstop_timer_ = 0.0f;
	float elapsed_ = 0.0f;
};
} // namespace manaclub::game
