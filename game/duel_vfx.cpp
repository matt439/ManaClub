#include "game/duel_vfx.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace manaclub::game
{
namespace
{
	constexpr std::size_t max_lunges = 48u;
	constexpr std::size_t max_card_slams = 16u;
	constexpr float max_hitstop_sec = 0.065f;
	constexpr std::size_t max_projectiles = 64u;
	constexpr std::size_t max_floating_texts = 24u;
	constexpr std::size_t max_particles = 256u;
	constexpr std::size_t max_card_flights = 16u;
	constexpr std::size_t max_clash_rings = 16u;
	constexpr std::size_t max_saga_flips = 12u;
	constexpr std::size_t max_exile_implosions = 16u;
	constexpr std::size_t max_counter_shatters = 8u;

	template <typename T> void push_capped(std::vector<T>& vec, std::size_t cap, T item)
	{
		if (cap == 0u)
		{
			return;
		}
		if (vec.size() < cap)
		{
			vec.push_back(std::move(item));
			return;
		}
		auto oldest = std::min_element(vec.begin(), vec.end(), [](const T& a, const T& b) noexcept
									   { return a.timer < b.timer; });
		*oldest = std::move(item);
	}

	struct FloatingTextPlacement
	{
		labrador::RectangleF bg{};
		float alpha = 1.0f;
	};

	FloatingTextPlacement compute_floating_text_placement(
		const FloatingTextPop& ft, const labrador::RenderResources& resources,
		labrador::FontHandle small_font, float cam_scale, bool reduce_motion)
	{
		constexpr float edge_pad = 2.0f;
		constexpr float box_h = 13.0f;
		const float progress =
			1.0f - std::clamp(ft.timer / std::max(0.01f, ft.duration), 0.0f, 1.0f);
		const float alpha = progress < 0.7f ? 1.0f : (1.0f - (progress - 0.7f) / 0.3f);
		const labrador::Vector2F sz = measure_ui_text(resources, small_font, ft.text, cam_scale);
		const float box_w = sz.x + 6.0f;
		const float offset = reduce_motion ? 8.0f : (progress * ft.rise_px);
		// Flip drift downward when spawned near the top edge (e.g. opponent life bar)
		// so the popup visibly animates without clipping off-screen.
		const bool flip_down = (ft.pos.y - ft.rise_px - 2.0f < edge_pad);
		const float raw_y = flip_down ? (ft.pos.y + offset) : (ft.pos.y - offset);
		const float max_x = std::max(edge_pad, logical_width - box_w - edge_pad);
		const float bg_x = std::clamp(std::floor(ft.pos.x - sz.x * 0.5f - 3.0f), edge_pad, max_x);
		const float bg_y = std::max(edge_pad, std::floor(raw_y - 2.0f));
		return FloatingTextPlacement{labrador::RectangleF(bg_x, bg_y, box_w, box_h), alpha};
	}
} // namespace

void DuelVfxState::reset() noexcept
{
	this->lunges_.clear();
	this->card_slams_.clear();
	this->projectiles_.clear();
	this->floating_texts_.clear();
	this->particles_.clear();
	this->card_flights_.clear();
	this->clash_rings_.clear();
	this->saga_flips_.clear();
	this->exile_implosions_.clear();
	this->counter_shatters_.clear();
	this->banner_text_.clear();
	this->banner_timer_ = 0.0f;
	this->shake_timer_ = 0.0f;
	this->shake_intensity_ = 0.0f;
	this->hitstop_timer_ = 0.0f;
	this->elapsed_ = 0.0f;
}

void DuelVfxState::update(float dt, bool reduce_motion)
{
	if (reduce_motion)
	{
		this->lunges_.clear();
		this->card_slams_.clear();
		this->projectiles_.clear();
		this->particles_.clear();
		this->card_flights_.clear();
		this->clash_rings_.clear();
		this->saga_flips_.clear();
		this->exile_implosions_.clear();
		this->counter_shatters_.clear();
		this->shake_timer_ = 0.0f;
		this->shake_intensity_ = 0.0f;
		this->hitstop_timer_ = 0.0f;
	}
	if (dt <= 0.0f || std::isnan(dt))
	{
		return;
	}
	this->elapsed_ += dt;

	auto decay_vec = [dt](auto& vec)
	{
		std::erase_if(vec,
					  [dt](auto& item) noexcept
					  {
						  item.timer -= dt;
						  return item.timer <= 0.0f;
					  });
	};

	decay_vec(this->floating_texts_);
	if (!reduce_motion)
	{
		decay_vec(this->lunges_);
		decay_vec(this->card_slams_);
		for (std::size_t i = this->projectiles_.size(); i > 0; --i)
		{
			DuelProjectile& pr = this->projectiles_[i - 1];
			if (pr.delay > 0.0f)
			{
				pr.delay = std::max(0.0f, pr.delay - dt);
				continue;
			}
			pr.timer -= dt;
			if (pr.timer <= 0.0f)
			{
				pr = std::move(this->projectiles_.back());
				this->projectiles_.pop_back();
			}
		}
		decay_vec(this->card_flights_);
		decay_vec(this->clash_rings_);
		decay_vec(this->exile_implosions_);
		decay_vec(this->counter_shatters_);
		for (std::size_t i = this->saga_flips_.size(); i > 0; --i)
		{
			SagaFlipFx& sf = this->saga_flips_[i - 1];
			sf.timer -= dt;
			if (sf.timer <= 0.0f)
			{
				sf = std::move(this->saga_flips_.back());
				this->saga_flips_.pop_back();
				continue;
			}
			const float progress =
				1.0f - std::clamp(sf.timer / std::max(0.01f, sf.duration), 0.0f, 1.0f);
			if (progress >= 0.5f && !sf.burst_spawned)
			{
				sf.burst_spawned = true;
				this->spawn_burst(sf.center, sf.sparkle_colour, 10, 48.0f, false);
			}
		}

		for (std::size_t i = this->particles_.size(); i > 0; --i)
		{
			DuelParticle& p = this->particles_[i - 1];
			p.timer -= dt;
			if (p.timer <= 0.0f)
			{
				p = std::move(this->particles_.back());
				this->particles_.pop_back();
				continue;
			}
			p.pos.x += p.vel.x * dt;
			p.pos.y += p.vel.y * dt;
			p.vel.x *= std::max(0.0f, 1.0f - 3.2f * dt);
			p.vel.y *= std::max(0.0f, 1.0f - 3.2f * dt);
		}
	}

	if (this->banner_timer_ > 0.0f)
	{
		this->banner_timer_ = std::max(0.0f, this->banner_timer_ - dt);
	}

	if (!reduce_motion && this->shake_timer_ > 0.0f)
	{
		this->shake_timer_ = std::max(0.0f, this->shake_timer_ - dt);
		if (this->shake_timer_ <= 0.0f)
		{
			this->shake_intensity_ = 0.0f;
		}
	}
}

void DuelVfxState::trigger_shake(float intensity, float duration, bool reduce_motion) noexcept
{
	if (reduce_motion || !std::isfinite(intensity) || !std::isfinite(duration) ||
		intensity <= 0.0f || duration <= 0.0f)
	{
		return;
	}
	this->shake_intensity_ = std::max(this->shake_intensity_, std::min(6.0f, intensity));
	this->shake_timer_ = std::max(this->shake_timer_, duration);
	this->shake_duration_ = std::max(0.05f, this->shake_timer_);
}

void DuelVfxState::trigger_hitstop(float duration, bool reduce_motion) noexcept
{
	if (reduce_motion || !std::isfinite(duration) || duration <= 0.0f)
	{
		return;
	}
	this->hitstop_timer_ = std::max(this->hitstop_timer_, std::min(max_hitstop_sec, duration));
}

bool DuelVfxState::in_hitstop() const noexcept
{
	return this->hitstop_timer_ > 0.0f;
}

bool DuelVfxState::tick_hitstop(float dt) noexcept
{
	if (this->hitstop_timer_ <= 0.0f)
	{
		return false;
	}
	if (dt > 0.0f && std::isfinite(dt))
	{
		this->hitstop_timer_ = std::max(0.0f, this->hitstop_timer_ - dt);
	}
	return this->hitstop_timer_ > 0.0f;
}

void DuelVfxState::trigger_lunge(int instance_id, const labrador::Vector2F& offset, float duration,
								 bool reduce_motion)
{
	if (reduce_motion || duration <= 0.0f)
	{
		return;
	}
	for (PermLunge& l : this->lunges_)
	{
		if (l.instance_id == instance_id)
		{
			l.offset = offset;
			l.duration = duration;
			l.timer = duration;
			return;
		}
	}
	push_capped(this->lunges_, max_lunges, PermLunge{instance_id, offset, duration, duration});
}

void DuelVfxState::trigger_card_slam(int instance_id, const labrador::Vector2F& center, bool heavy,
									 float duration, float peak_scale, bool reduce_motion)
{
	if (reduce_motion || !std::isfinite(duration) || duration <= 0.0f || !std::isfinite(peak_scale))
	{
		return;
	}
	const float safe_scale = std::clamp(peak_scale, 1.0f, 1.6f);
	bool updated = false;
	for (CardSlam& s : this->card_slams_)
	{
		if (s.instance_id == instance_id)
		{
			s.timer = duration;
			s.duration = duration;
			s.peak_scale = safe_scale;
			s.heavy = heavy;
			updated = true;
			break;
		}
	}
	if (!updated)
	{
		push_capped(this->card_slams_, max_card_slams,
					CardSlam{instance_id, duration, duration, safe_scale, heavy});
	}
	if (heavy)
	{
		this->spawn_burst(center, labrador::Colour(214, 198, 168), 6, 40.0f, false);
		this->spawn_clash_ring(center, labrador::Colour(248, 224, 148), 0.18f, 18.0f, false);
	}
}

void DuelVfxState::spawn_projectile(const labrador::Vector2F& from, const labrador::Vector2F& to,
									const labrador::Colour& colour, float duration, float size,
									bool reduce_motion)
{
	if (reduce_motion || duration <= 0.0f)
	{
		return;
	}
	push_capped(this->projectiles_, max_projectiles,
				DuelProjectile{from, to, colour, duration, duration, size});
}

void DuelVfxState::spawn_floating_text(const labrador::Vector2F& pos, std::string text,
									   const labrador::Colour& colour, float duration)
{
	if (text.empty() || duration <= 0.0f)
	{
		return;
	}
	push_capped(this->floating_texts_, max_floating_texts,
				FloatingTextPop{pos, colour, std::move(text), duration, duration, 24.0f});
}

void DuelVfxState::spawn_burst(const labrador::Vector2F& center, const labrador::Colour& colour,
							   int count, float speed, bool reduce_motion)
{
	if (reduce_motion || this->particles_.size() >= max_particles)
	{
		return;
	}
	constexpr float two_pi = 6.2831853f;
	const int remaining = static_cast<int>(max_particles - this->particles_.size());
	const int safe_count = std::clamp(count, 1, std::min(24, remaining));
	for (int i = 0; i < safe_count; ++i)
	{
		const float angle = two_pi * (static_cast<float>(i) / static_cast<float>(safe_count)) +
							static_cast<float>(i & 1) * 0.18f;
		const float mag = speed * (0.65f + 0.45f * static_cast<float>((i * 3) % 5) / 4.0f);
		this->particles_.push_back(DuelParticle{
			center,
			labrador::Vector2F(std::cos(angle) * mag, std::sin(angle) * mag),
			colour,
			0.34f,
			0.34f,
			(i % 2 == 0) ? 3.5f : 2.5f,
		});
	}
}

void DuelVfxState::spawn_card_flight(const labrador::Vector2F& from, const labrador::Vector2F& to,
									 const labrador::Colour& colour, std::string label,
									 float duration, float arc_height, bool reduce_motion)
{
	if (reduce_motion || duration <= 0.0f || !std::isfinite(duration) || !std::isfinite(arc_height))
	{
		return;
	}
	if (label.size() > 3)
	{
		label.resize(3);
	}
	push_capped(this->card_flights_, max_card_flights,
				CardFlight{
					from,
					to,
					colour,
					std::move(label),
					duration,
					duration,
					arc_height,
					labrador::Vector2F(14.0f, 20.0f),
				});
}

void DuelVfxState::spawn_clash_ring(const labrador::Vector2F& center,
									const labrador::Colour& colour, float duration,
									float end_radius, bool reduce_motion)
{
	if (reduce_motion || duration <= 0.0f || !std::isfinite(duration) || end_radius <= 0.0f ||
		!std::isfinite(end_radius))
	{
		return;
	}
	const float start_r = std::min(4.0f, end_radius);
	push_capped(this->clash_rings_, max_clash_rings,
				ClashRing{
					center,
					colour,
					duration,
					duration,
					start_r,
					end_radius,
				});
}

void DuelVfxState::spawn_combat_lunge(int instance_id, const labrador::Vector2F& from,
									  const labrador::Vector2F& to, float distance, float duration,
									  bool reduce_motion)
{
	if (reduce_motion || duration <= 0.0f || !std::isfinite(duration) || distance <= 0.0f ||
		!std::isfinite(distance))
	{
		return;
	}
	const float dx = to.x - from.x;
	const float dy = to.y - from.y;
	const float len_sq = dx * dx + dy * dy;
	if (!(len_sq > 0.01f) || !std::isfinite(len_sq))
	{
		return;
	}
	const float inv_len = 1.0f / std::sqrt(len_sq);
	const float clamped_dist = std::min(distance, 24.0f);
	this->trigger_lunge(
		instance_id, labrador::Vector2F(dx * inv_len * clamped_dist, dy * inv_len * clamped_dist),
		duration);
}

void DuelVfxState::spawn_projectile_stream(const labrador::Vector2F& from,
										   const labrador::Vector2F& to,
										   const labrador::Colour& colour, int count,
										   float duration, float size, float stagger,
										   bool reduce_motion)
{
	if (reduce_motion || duration <= 0.0f || !std::isfinite(duration) || size <= 0.0f ||
		!std::isfinite(size) || !std::isfinite(stagger))
	{
		return;
	}
	const int safe_count = std::clamp(count, 1, 6);
	const float safe_stagger = std::clamp(stagger, 0.0f, 0.25f);
	for (int i = 0; i < safe_count; ++i)
	{
		const float orb_size = (i == 0) ? size : std::max(3.0f, size - 0.8f);
		push_capped(this->projectiles_, max_projectiles,
					DuelProjectile{
						from,
						to,
						colour,
						duration,
						duration,
						orb_size,
						static_cast<float>(i) * safe_stagger,
					});
	}
}

void DuelVfxState::spawn_lifelink_stream(const labrador::Vector2F& from,
										 const labrador::Vector2F& life_box_center,
										 const labrador::Colour& colour, int count,
										 bool reduce_motion)
{
	if (reduce_motion)
	{
		return;
	}
	this->spawn_projectile_stream(from, life_box_center, colour, count, 0.30f, 5.5f, 0.055f, false);
	this->spawn_burst(from, colour, 5, 36.0f);
}

void DuelVfxState::spawn_damage_stream(const labrador::Vector2F& from,
									   const labrador::Vector2F& target,
									   const labrador::Colour& colour, int count,
									   bool reduce_motion)
{
	if (reduce_motion)
	{
		return;
	}
	this->spawn_projectile_stream(from, target, colour, count, 0.24f, 6.0f, 0.045f, false);
}

void DuelVfxState::spawn_saga_flip(const labrador::Vector2F& center, std::string chapter_label,
								   const labrador::Colour& parchment_colour,
								   const labrador::Colour& sparkle_colour, float duration,
								   bool reduce_motion)
{
	if (reduce_motion || duration <= 0.0f || !std::isfinite(duration))
	{
		return;
	}
	if (chapter_label.size() > 4)
	{
		chapter_label.resize(4);
	}
	push_capped(this->saga_flips_, max_saga_flips,
				SagaFlipFx{
					center,
					std::move(chapter_label),
					parchment_colour,
					sparkle_colour,
					duration,
					duration,
					false,
				});
}

void DuelVfxState::spawn_exile_implosion(const labrador::Vector2F& center, float duration,
										 bool reduce_motion)
{
	if (reduce_motion || duration <= 0.0f || !std::isfinite(duration))
	{
		return;
	}
	push_capped(this->exile_implosions_, max_exile_implosions,
				ExileImplosionFx{
					center,
					labrador::Colour(176, 98, 240),
					labrador::Colour(248, 208, 96),
					duration,
					duration,
				});
}

void DuelVfxState::spawn_death_burst(const labrador::Vector2F& center, bool reduce_motion)
{
	if (reduce_motion)
	{
		return;
	}
	// Ashen smoke ring + hotter ember core to visually separate death from exile.
	this->spawn_burst(center, labrador::Colour(118, 114, 128), 8, 52.0f);
	this->spawn_burst(center, labrador::Colour(226, 96, 56), 6, 38.0f);
}

void DuelVfxState::spawn_counter_shatter(const labrador::Vector2F& center, bool reduce_motion,
										 float duration)
{
	// Always show readable COUNTERED feedback; suppress X shatter & shards under reduce_motion.
	this->spawn_floating_text(labrador::Vector2F(center.x, center.y - 6.0f), "COUNTERED",
							  labrador::Colour(236, 92, 102), 0.88f);
	if (reduce_motion || duration <= 0.0f || !std::isfinite(duration))
	{
		return;
	}
	push_capped(this->counter_shatters_, max_counter_shatters,
				CounterShatterFx{
					center,
					labrador::Colour(236, 72, 82),
					labrador::Colour(72, 224, 240),
					duration,
					duration,
				});
	this->spawn_burst(center, labrador::Colour(236, 72, 82), 5, 62.0f);
	this->spawn_burst(center, labrador::Colour(72, 224, 240), 5, 58.0f);
}

void DuelVfxState::show_phase_banner(std::string text, const labrador::Colour& colour,
									 float duration)
{
	if (text.empty() || duration <= 0.0f)
	{
		return;
	}
	this->banner_text_ = std::move(text);
	this->banner_colour_ = colour;
	this->banner_duration_ = duration;
	this->banner_timer_ = duration;
}

labrador::Vector2F DuelVfxState::shake_offset(bool reduce_motion) const noexcept
{
	if (reduce_motion || this->shake_timer_ <= 0.0f || this->shake_duration_ <= 0.0f)
	{
		return labrador::Vector2F::zero;
	}
	const float ratio = std::clamp(this->shake_timer_ / this->shake_duration_, 0.0f, 1.0f);
	const float amp = this->shake_intensity_ * ratio;
	return labrador::Vector2F(std::round(std::sin(this->elapsed_ * 62.0f) * amp),
							  std::round(std::cos(this->elapsed_ * 51.0f) * amp * 0.7f));
}

labrador::Vector2F DuelVfxState::lunge_offset(int instance_id, bool reduce_motion) const noexcept
{
	if (reduce_motion)
	{
		return labrador::Vector2F::zero;
	}
	for (const PermLunge& l : this->lunges_)
	{
		if (l.instance_id == instance_id && l.duration > 0.0f)
		{
			const float t = 1.0f - (l.timer / l.duration);
			const float arc = std::sin(t * 3.14159265f);
			return labrador::Vector2F(std::round(l.offset.x * arc), std::round(l.offset.y * arc));
		}
	}
	return labrador::Vector2F::zero;
}

bool DuelVfxState::card_slam_offset_and_scale(int instance_id, bool reduce_motion,
											  labrador::Vector2F& out_offset,
											  float& out_scale) const noexcept
{
	out_offset = labrador::Vector2F::zero;
	out_scale = 1.0f;
	if (reduce_motion)
	{
		return false;
	}
	for (const CardSlam& s : this->card_slams_)
	{
		if (s.instance_id == instance_id && s.duration > 0.0f)
		{
			const float t = std::clamp(1.0f - (s.timer / s.duration), 0.0f, 1.0f);
			if (t < 0.35f)
			{
				const float u = t / 0.35f;
				const float ease = u * u;
				out_offset = labrador::Vector2F(0.0f, std::round(-10.0f * (1.0f - ease)));
				out_scale = s.peak_scale - (s.peak_scale - 1.0f) * ease * 0.4f;
			}
			else
			{
				const float u = (t - 0.35f) / 0.65f;
				const float bounce = std::sin(u * 3.14159265f) * (1.0f - u);
				const float drop_px = s.heavy ? 3.0f : 2.0f;
				out_offset = labrador::Vector2F(0.0f, std::round(drop_px * bounce));
				out_scale = 1.0f - 0.08f * bounce;
			}
			return true;
		}
	}
	return false;
}

void DuelVfxState::draw(labrador::DrawList& list, const labrador::RenderResources& resources,
						labrador::FontHandle small_font, labrador::FontHandle mono_font,
						const PaletteColours& palette, bool reduce_motion) const
{
	constexpr float pi = 3.14159265f;
	constexpr float two_pi = 6.2831853f;
	const bool has_banner = (this->banner_timer_ > 0.0f && !this->banner_text_.empty());
	const float cam_scale = list.camera().scale;

	// Pass 1: all untextured backdrop/VFX quads (single engine:white batch).
	if (!reduce_motion)
	{
		for (const DuelProjectile& pr : this->projectiles_)
		{
			if (pr.delay > 0.0f)
			{
				continue;
			}
			const float t = 1.0f - std::clamp(pr.timer / std::max(0.01f, pr.duration), 0.0f, 1.0f);
			// Subtle trailing specks for clear projectile stream readability.
			for (int ghost = 2; ghost >= 1; --ghost)
			{
				const float gt = t - static_cast<float>(ghost) * 0.07f;
				if (gt > 0.0f)
				{
					const float gx = pr.from.x + (pr.to.x - pr.from.x) * gt;
					const float gy = pr.from.y + (pr.to.y - pr.from.y) * gt;
					const float gs = std::max(2.0f, pr.size - static_cast<float>(ghost) * 1.4f);
					const float g_alpha = (ghost == 1) ? 0.50f : 0.25f;
					list.draw_rect(labrador::RectangleF(gx - gs * 0.5f, gy - gs * 0.5f, gs, gs),
								   pr.colour.premultiplied(g_alpha));
				}
			}
			const float x = pr.from.x + (pr.to.x - pr.from.x) * t;
			const float y = pr.from.y + (pr.to.y - pr.from.y) * t;
			const float hs = pr.size * 0.5f;
			list.draw_rect(
				labrador::RectangleF(x - hs - 1.0f, y - hs - 1.0f, pr.size + 2.0f, pr.size + 2.0f),
				labrador::Colour::black.premultiplied(0.5f));
			list.draw_rect(labrador::RectangleF(x - hs, y - hs, pr.size, pr.size), pr.colour);
		}

		for (const DuelParticle& p : this->particles_)
		{
			const float alpha = std::clamp(p.timer / std::max(0.01f, p.duration), 0.0f, 1.0f);
			const float hs = p.size * 0.5f;
			list.draw_rect(labrador::RectangleF(p.pos.x - hs, p.pos.y - hs, p.size, p.size),
						   p.colour.premultiplied(alpha));
		}

		for (const ClashRing& cr : this->clash_rings_)
		{
			const float t = 1.0f - std::clamp(cr.timer / std::max(0.01f, cr.duration), 0.0f, 1.0f);
			const float eased = 1.0f - (1.0f - t) * (1.0f - t);
			const float radius = cr.start_radius + (cr.end_radius - cr.start_radius) * eased;
			const float alpha = 1.0f - t * t;
			const int segments = std::clamp(static_cast<int>(std::round(radius * 1.4f)), 12, 36);
			const float px = (t < 0.35f) ? 3.0f : 2.0f;
			const float half_px = px * 0.5f;
			const labrador::Colour ring_col = cr.colour.premultiplied(alpha);
			const labrador::Colour shadow_col =
				labrador::Colour::black.premultiplied(0.45f * alpha);

			for (int i = 0; i < segments; ++i)
			{
				const float angle = two_pi * (static_cast<float>(i) / static_cast<float>(segments));
				const float rx = std::round(cr.center.x + std::cos(angle) * radius - half_px);
				const float ry = std::round(cr.center.y + std::sin(angle) * radius - half_px);
				list.draw_rect(labrador::RectangleF(rx, ry + 1.0f, px, px), shadow_col);
				list.draw_rect(labrador::RectangleF(rx, ry, px, px), ring_col);
			}

			if (t < 0.55f)
			{
				const float inner_r = std::max(1.0f, radius * 0.58f);
				const float inner_alpha = (1.0f - t / 0.55f) * 0.75f;
				const int inner_segs =
					std::clamp(static_cast<int>(std::round(inner_r * 1.2f)), 8, 24);
				const labrador::Colour inner_col =
					labrador::Colour::white.premultiplied(inner_alpha);
				for (int i = 0; i < inner_segs; ++i)
				{
					const float angle =
						two_pi * (static_cast<float>(i) / static_cast<float>(inner_segs));
					const float rx = std::round(cr.center.x + std::cos(angle) * inner_r - 1.0f);
					const float ry = std::round(cr.center.y + std::sin(angle) * inner_r - 1.0f);
					list.draw_rect(labrador::RectangleF(rx, ry, 2.0f, 2.0f), inner_col);
				}
			}
		}

		for (const CardFlight& fl : this->card_flights_)
		{
			const float t = 1.0f - std::clamp(fl.timer / std::max(0.01f, fl.duration), 0.0f, 1.0f);
			const float alpha = t > 0.82f ? (1.0f - (t - 0.82f) / 0.18f) : 1.0f;
			const float lift = std::sin(t * pi);
			const float cx = fl.from.x + (fl.to.x - fl.from.x) * t;
			const float cy = fl.from.y + (fl.to.y - fl.from.y) * t - lift * fl.arc_height;

			// Subtle trailing arc specks for fast-moving cards.
			for (int ghost = 1; ghost <= 2; ++ghost)
			{
				const float gt = t - static_cast<float>(ghost) * 0.08f;
				if (gt > 0.0f)
				{
					const float gx = std::round(fl.from.x + (fl.to.x - fl.from.x) * gt - 1.0f);
					const float gy = std::round(fl.from.y + (fl.to.y - fl.from.y) * gt -
												std::sin(gt * pi) * fl.arc_height - 1.0f);
					const float g_alpha = (ghost == 1 ? 0.45f : 0.22f) * alpha;
					list.draw_rect(labrador::RectangleF(gx, gy, 2.0f, 2.0f),
								   fl.colour.premultiplied(g_alpha));
				}
			}

			float w = std::round(fl.size.x * (1.0f + 0.14f * lift));
			const float h = std::round(fl.size.y * (1.0f + 0.14f * lift));
			if (!fl.label.empty())
			{
				const labrador::Vector2F label_sz =
					measure_ui_text(resources, small_font, fl.label, cam_scale);
				w = std::max(w, std::floor(label_sz.x + 4.0f));
			}

			const float left = std::floor(cx - w * 0.5f);
			const float top = std::floor(cy - h * 0.5f);
			const float shadow_offset = 2.0f + std::round(lift * 4.0f);

			list.draw_rect(labrador::RectangleF(left + 1.0f, top + shadow_offset, w, h),
						   labrador::Colour::black.premultiplied(0.32f * alpha));

			const labrador::RectangleF card_rect(left, top, w, h);
			list.draw_rect(labrador::RectangleF(left - 1.0f, top - 1.0f, w + 2.0f, h + 2.0f),
						   labrador::Colour::black.premultiplied(0.55f * alpha));
			draw_panel(list, card_rect, fl.colour.premultiplied(alpha),
					   palette.panel.premultiplied(0.96f * alpha), 1.0f);

			const float band_h = std::max(4.0f, std::floor((h - 4.0f) * 0.4f));
			const float band_alpha = fl.label.empty() ? 0.80f : 0.38f;
			list.draw_rect(
				labrador::RectangleF(left + 2.0f, top + 2.0f, std::max(1.0f, w - 4.0f), band_h),
				fl.colour.premultiplied(band_alpha * alpha));
		}

		// Two-stage Saga parchment chapter flip (width-squash -> unsquash + gold gleam).
		for (const SagaFlipFx& sf : this->saga_flips_)
		{
			const float p = 1.0f - std::clamp(sf.timer / std::max(0.01f, sf.duration), 0.0f, 1.0f);
			const float alpha = p > 0.80f ? (1.0f - (p - 0.80f) / 0.20f) : 1.0f;
			const bool stage_two = (p >= 0.5f);
			const float stage_u = stage_two ? ((p - 0.5f) / 0.5f) : (p / 0.5f);
			const float scale_x = stage_two ? std::max(0.08f, 0.08f + stage_u * 0.92f)
											: std::max(0.08f, 1.0f - stage_u * 0.92f);
			constexpr float base_w = 22.0f;
			constexpr float base_h = 28.0f;
			const float w = std::max(2.0f, std::round(base_w * scale_x));
			const float left = std::floor(sf.center.x - w * 0.5f);
			const float top = std::floor(sf.center.y - base_h * 0.5f);

			list.draw_rect(labrador::RectangleF(left - 1.0f, top + 2.0f, w + 2.0f, base_h),
						   labrador::Colour::black.premultiplied(0.38f * alpha));
			const labrador::Colour rim = stage_two ? sf.sparkle_colour : palette.border;
			draw_panel(list, labrador::RectangleF(left, top, w, base_h), rim.premultiplied(alpha),
					   sf.parchment_colour.premultiplied(alpha), 1.0f);

			if (w >= 6.0f)
			{
				const labrador::Colour ink_bar =
					labrador::Colour(98, 76, 46).premultiplied(0.55f * alpha);
				list.draw_rect(labrador::RectangleF(left + 2.0f, top + 5.0f, w - 4.0f, 1.5f),
							   ink_bar);
				list.draw_rect(
					labrador::RectangleF(left + 2.0f, top + base_h - 6.5f, w - 4.0f, 1.5f),
					ink_bar);
			}
			if (stage_two)
			{
				const float gleam = (1.0f - stage_u) * 0.58f;
				if (gleam > 0.02f)
				{
					list.draw_rect(labrador::RectangleF(left, top, w, base_h),
								   labrador::Colour::white.premultiplied(gleam));
				}
				// Crisp 4-corner sparkle ticks fanning briefly around the flipped card.
				const float spread = 3.0f + stage_u * 8.0f;
				const float tick_alpha = (1.0f - stage_u) * 0.90f;
				const labrador::Colour sc = sf.sparkle_colour.premultiplied(tick_alpha);
				const std::array<labrador::Vector2F, 4> corners = {{
					labrador::Vector2F(sf.center.x - base_w * 0.5f - spread,
									   sf.center.y - base_h * 0.5f - spread * 0.5f),
					labrador::Vector2F(sf.center.x + base_w * 0.5f + spread,
									   sf.center.y - base_h * 0.5f - spread * 0.5f),
					labrador::Vector2F(sf.center.x - base_w * 0.5f - spread,
									   sf.center.y + base_h * 0.5f + spread * 0.5f),
					labrador::Vector2F(sf.center.x + base_w * 0.5f + spread,
									   sf.center.y + base_h * 0.5f + spread * 0.5f),
				}};
				for (const labrador::Vector2F& c : corners)
				{
					list.draw_rect(labrador::RectangleF(std::floor(c.x - 1.0f),
														std::floor(c.y - 3.0f), 2.0f, 6.0f),
								   sc);
					list.draw_rect(labrador::RectangleF(std::floor(c.x - 3.0f),
														std::floor(c.y - 1.0f), 6.0f, 2.0f),
								   sc);
				}
			}
		}

		// Inward violet/gold exile implosion + crisp vertical slice beam.
		for (const ExileImplosionFx& ex : this->exile_implosions_)
		{
			const float p = 1.0f - std::clamp(ex.timer / std::max(0.01f, ex.duration), 0.0f, 1.0f);
			if (p < 0.68f)
			{
				const float u = p / 0.68f;
				const float radius = 21.0f * (1.0f - u * u);
				const float alpha = 0.25f + 0.75f * (1.0f - u * 0.5f);
				// Shrinking square outline ring.
				const float hs = std::max(1.0f, std::round(radius));
				const labrador::Colour ring_col = ex.violet_colour.premultiplied(alpha * 0.85f);
				list.draw_rect(
					labrador::RectangleF(ex.center.x - hs, ex.center.y - hs, hs * 2.0f, 1.5f),
					ring_col);
				list.draw_rect(labrador::RectangleF(ex.center.x - hs, ex.center.y + hs - 1.5f,
													hs * 2.0f, 1.5f),
							   ring_col);
				list.draw_rect(
					labrador::RectangleF(ex.center.x - hs, ex.center.y - hs, 1.5f, hs * 2.0f),
					ring_col);
				list.draw_rect(labrador::RectangleF(ex.center.x + hs - 1.5f, ex.center.y - hs, 1.5f,
													hs * 2.0f),
							   ring_col);

				// 8 converging violet/gold rune shards.
				for (int i = 0; i < 8; ++i)
				{
					const float angle = two_pi * (static_cast<float>(i) / 8.0f) + u * 0.65f;
					const float sx = std::round(ex.center.x + std::cos(angle) * radius - 1.5f);
					const float sy = std::round(ex.center.y + std::sin(angle) * radius - 1.5f);
					const labrador::Colour col =
						((i & 1) == 0 ? ex.violet_colour : ex.gold_colour).premultiplied(alpha);
					list.draw_rect(labrador::RectangleF(sx, sy, 3.0f, 3.0f), col);
				}
			}
			if (p >= 0.30f)
			{
				const float s = (p - 0.30f) / 0.70f;
				const float beam_w = std::max(1.0f, std::round(std::sin(s * pi) * 7.0f));
				const float beam_h = 44.0f * (0.4f + 0.6f * std::min(1.0f, s * 2.4f));
				const float beam_alpha = 1.0f - s * s;
				list.draw_rect(labrador::RectangleF(ex.center.x - beam_w * 0.5f - 2.0f,
													ex.center.y - beam_h * 0.5f, beam_w + 4.0f,
													beam_h),
							   ex.violet_colour.premultiplied(0.50f * beam_alpha));
				list.draw_rect(labrador::RectangleF(ex.center.x - beam_w * 0.5f - 0.5f,
													ex.center.y - beam_h * 0.5f, beam_w + 1.0f,
													beam_h),
							   ex.gold_colour.premultiplied(0.80f * beam_alpha));
				list.draw_rect(labrador::RectangleF(ex.center.x - std::max(0.5f, beam_w * 0.25f),
													ex.center.y - beam_h * 0.45f,
													std::max(1.0f, beam_w * 0.5f), beam_h * 0.9f),
							   labrador::Colour::white.premultiplied(beam_alpha));
			}
		}

		// Red-cyan chromatic X shatter on counterspell.
		for (const CounterShatterFx& cs : this->counter_shatters_)
		{
			const float p = 1.0f - std::clamp(cs.timer / std::max(0.01f, cs.duration), 0.0f, 1.0f);
			const float alpha = 1.0f - p * p;
			const float arm = 12.0f + p * 9.0f;
			const float half_t = std::max(0.8f, 2.2f * (1.0f - p * 0.65f));
			const float split = 1.5f + p * 4.0f;

			auto draw_slash = [&](float sign_y, float shift_x, const labrador::Colour& col)
			{
				const float cx = cs.center.x + shift_x;
				const float cy = cs.center.y;
				// Rotated convex rectangle along (+1, sign_y) diagonal.
				constexpr float inv_rt2 = 0.70710678f;
				const float dx = arm * inv_rt2;
				const float dy = arm * inv_rt2 * sign_y;
				const float nx = -sign_y * half_t * inv_rt2;
				const float ny = half_t * inv_rt2;
				const std::array<labrador::Vector2F, 4> quad = {{
					labrador::Vector2F(cx - dx + nx, cy - dy + ny),
					labrador::Vector2F(cx + dx + nx, cy + dy + ny),
					labrador::Vector2F(cx + dx - nx, cy + dy - ny),
					labrador::Vector2F(cx - dx - nx, cy - dy - ny),
				}};
				list.draw_polygon(quad, col);
			};

			draw_slash(1.0f, -split, cs.red_colour.premultiplied(alpha));
			draw_slash(-1.0f, -split, cs.red_colour.premultiplied(alpha * 0.9f));
			draw_slash(1.0f, split, cs.cyan_colour.premultiplied(alpha * 0.9f));
			draw_slash(-1.0f, split, cs.cyan_colour.premultiplied(alpha));

			if (p < 0.25f)
			{
				const float fa = (1.0f - p / 0.25f) * 0.85f;
				const std::array<labrador::Vector2F, 4> core = {{
					labrador::Vector2F(cs.center.x, cs.center.y - 6.0f),
					labrador::Vector2F(cs.center.x + 6.0f, cs.center.y),
					labrador::Vector2F(cs.center.x, cs.center.y + 6.0f),
					labrador::Vector2F(cs.center.x - 6.0f, cs.center.y),
				}};
				list.draw_polygon(core, labrador::Colour::white.premultiplied(fa));
			}

			// 4 corner pixel shards separating diagonally.
			const float shard_d = 6.0f + p * 16.0f;
			const labrador::Colour s_red = cs.red_colour.premultiplied(alpha * 0.85f);
			const labrador::Colour s_cyan = cs.cyan_colour.premultiplied(alpha * 0.85f);
			list.draw_rect(labrador::RectangleF(cs.center.x - shard_d - 2.0f,
												cs.center.y - shard_d - 2.0f, 3.0f, 3.0f),
						   s_red);
			list.draw_rect(labrador::RectangleF(cs.center.x + shard_d - 1.0f,
												cs.center.y - shard_d - 2.0f, 3.0f, 3.0f),
						   s_cyan);
			list.draw_rect(labrador::RectangleF(cs.center.x - shard_d - 2.0f,
												cs.center.y + shard_d - 1.0f, 3.0f, 3.0f),
						   s_cyan);
			list.draw_rect(labrador::RectangleF(cs.center.x + shard_d - 1.0f,
												cs.center.y + shard_d - 1.0f, 3.0f, 3.0f),
						   s_red);
		}
	}

	for (const FloatingTextPop& ft : this->floating_texts_)
	{
		const FloatingTextPlacement pl =
			compute_floating_text_placement(ft, resources, small_font, cam_scale, reduce_motion);
		list.draw_rect(pl.bg, palette.bg.premultiplied(0.85f * pl.alpha));
	}

	float banner_alpha = 0.0f;
	labrador::RectangleF banner_rect{};
	if (has_banner)
	{
		const float p =
			1.0f -
			std::clamp(this->banner_timer_ / std::max(0.01f, this->banner_duration_), 0.0f, 1.0f);
		banner_alpha = p < 0.15f ? (p / 0.15f) : (p > 0.78f ? (1.0f - (p - 0.78f) / 0.22f) : 1.0f);
		const float slide_x =
			reduce_motion ? 0.0f : (p < 0.15f ? (1.0f - p / 0.15f) * -40.0f : 0.0f);
		banner_rect = labrador::RectangleF(24.0f + slide_x, 198.0f, 240.0f, 24.0f);
		draw_panel(list, banner_rect, this->banner_colour_.premultiplied(banner_alpha),
				   palette.bg.premultiplied(0.92f * banner_alpha), 1.5f);
	}

	// Pass 2: all small_font labels together (single atlas batch).
	if (!reduce_motion)
	{
		for (const CardFlight& fl : this->card_flights_)
		{
			if (fl.label.empty())
			{
				continue;
			}
			const float t = 1.0f - std::clamp(fl.timer / std::max(0.01f, fl.duration), 0.0f, 1.0f);
			const float alpha = t > 0.82f ? (1.0f - (t - 0.82f) / 0.18f) : 1.0f;
			const float lift = std::sin(t * pi);
			const float cx = fl.from.x + (fl.to.x - fl.from.x) * t;
			const float cy = fl.from.y + (fl.to.y - fl.from.y) * t - lift * fl.arc_height;
			const labrador::Vector2F label_sz =
				measure_ui_text(resources, small_font, fl.label, cam_scale);
			const float w = std::max(std::round(fl.size.x * (1.0f + 0.14f * lift)),
									 std::floor(label_sz.x + 4.0f));
			const float h = std::round(fl.size.y * (1.0f + 0.14f * lift));
			const labrador::RectangleF card_rect(std::floor(cx - w * 0.5f),
												 std::floor(cy - h * 0.5f), w, h);
			draw_centered_text(list, resources, small_font, card_rect, fl.label,
							   palette.text.premultiplied(alpha));
		}

		for (const SagaFlipFx& sf : this->saga_flips_)
		{
			if (sf.chapter_label.empty())
			{
				continue;
			}
			const float p = 1.0f - std::clamp(sf.timer / std::max(0.01f, sf.duration), 0.0f, 1.0f);
			if (p < 0.68f)
			{
				continue;
			}
			const float alpha = p > 0.80f ? (1.0f - (p - 0.80f) / 0.20f) : 1.0f;
			const labrador::RectangleF box(sf.center.x - 10.0f, sf.center.y - 7.0f, 20.0f, 14.0f);
			draw_centered_text(list, resources, small_font, box, sf.chapter_label,
							   labrador::Colour(46, 34, 18).premultiplied(alpha));
		}
	}

	for (const FloatingTextPop& ft : this->floating_texts_)
	{
		const FloatingTextPlacement pl =
			compute_floating_text_placement(ft, resources, small_font, cam_scale, reduce_motion);
		draw_centered_text(list, resources, small_font, pl.bg, ft.text,
						   ft.colour.premultiplied(pl.alpha));
	}

	// Pass 3: phase banner text (mono_font atlas batch).
	if (has_banner)
	{
		draw_centered_text(list, resources, mono_font, banner_rect, this->banner_text_,
						   this->banner_colour_.premultiplied(banner_alpha));
	}
}
} // namespace manaclub::game
