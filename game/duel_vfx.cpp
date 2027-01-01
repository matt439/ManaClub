#include "game/duel_vfx.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace manaclub::game
{
	void DuelVfxState::reset() noexcept
	{
		this->lunges_.clear();
		this->projectiles_.clear();
		this->floating_texts_.clear();
		this->particles_.clear();
		this->card_flights_.clear();
		this->clash_rings_.clear();
		this->banner_text_.clear();
		this->banner_timer_ = 0.0f;
		this->shake_timer_ = 0.0f;
		this->shake_intensity_ = 0.0f;
		this->elapsed_ = 0.0f;
	}

	void DuelVfxState::update(float dt, bool reduce_motion)
	{
		if (reduce_motion)
		{
			this->card_flights_.clear();
			this->clash_rings_.clear();
			this->shake_timer_ = 0.0f;
			this->shake_intensity_ = 0.0f;
		}
		if (dt <= 0.0f || std::isnan(dt))
		{
			return;
		}
		this->elapsed_ += dt;

		auto decay_vec = [dt](auto& vec)
		{
			for (std::size_t i = vec.size(); i > 0; --i)
			{
				vec[i - 1].timer -= dt;
				if (vec[i - 1].timer <= 0.0f)
				{
					vec.erase(vec.begin() + static_cast<std::ptrdiff_t>(i - 1));
				}
			}
		};

		decay_vec(this->lunges_);
		decay_vec(this->projectiles_);
		decay_vec(this->floating_texts_);
		if (!reduce_motion)
		{
			decay_vec(this->card_flights_);
			decay_vec(this->clash_rings_);
		}

		for (std::size_t i = this->particles_.size(); i > 0; --i)
		{
			DuelParticle& p = this->particles_[i - 1];
			p.timer -= dt;
			if (p.timer <= 0.0f)
			{
				this->particles_.erase(this->particles_.begin() + static_cast<std::ptrdiff_t>(i - 1));
				continue;
			}
			p.pos.x += p.vel.x * dt;
			p.pos.y += p.vel.y * dt;
			p.vel.x *= std::max(0.0f, 1.0f - 3.2f * dt);
			p.vel.y *= std::max(0.0f, 1.0f - 3.2f * dt);
		}

		if (this->banner_timer_ > 0.0f)
		{
			this->banner_timer_ = std::max(0.0f, this->banner_timer_ - dt);
		}

		if (!reduce_motion && this->shake_timer_ > 0.0f)
		{
			this->shake_timer_ = std::max(0.0f, this->shake_timer_ - dt);
		}
	}

	void DuelVfxState::trigger_shake(float intensity, float duration, bool reduce_motion) noexcept
	{
		if (reduce_motion || intensity <= 0.0f || duration <= 0.0f)
		{
			return;
		}
		this->shake_intensity_ = std::max(this->shake_intensity_, std::min(6.0f, intensity));
		this->shake_duration_ = std::max(0.05f, duration);
		this->shake_timer_ = std::max(this->shake_timer_, duration);
	}

	void DuelVfxState::trigger_lunge(
		int instance_id,
		const labrador::Vector2F& offset,
		float duration)
	{
		if (duration <= 0.0f)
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
		this->lunges_.push_back(PermLunge{ instance_id, offset, duration, duration });
	}

	void DuelVfxState::spawn_projectile(
		const labrador::Vector2F& from,
		const labrador::Vector2F& to,
		const labrador::Colour& colour,
		float duration,
		float size)
	{
		if (duration <= 0.0f)
		{
			return;
		}
		this->projectiles_.push_back(DuelProjectile{ from, to, colour, duration, duration, size });
	}

	void DuelVfxState::spawn_floating_text(
		const labrador::Vector2F& pos,
		std::string text,
		const labrador::Colour& colour,
		float duration)
	{
		if (text.empty() || duration <= 0.0f)
		{
			return;
		}
		this->floating_texts_.push_back(
			FloatingTextPop{ pos, colour, std::move(text), duration, duration, 24.0f });
	}

	void DuelVfxState::spawn_burst(
		const labrador::Vector2F& center,
		const labrador::Colour& colour,
		int count,
		float speed)
	{
		constexpr float two_pi = 6.2831853f;
		const int safe_count = std::clamp(count, 1, 24);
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

	void DuelVfxState::spawn_card_flight(
		const labrador::Vector2F& from,
		const labrador::Vector2F& to,
		const labrador::Colour& colour,
		std::string label,
		float duration,
		float arc_height,
		bool reduce_motion)
	{
		if (reduce_motion || duration <= 0.0f || !std::isfinite(duration) || !std::isfinite(arc_height))
		{
			return;
		}
		if (label.size() > 3)
		{
			label.resize(3);
		}
		this->card_flights_.push_back(CardFlight{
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

	void DuelVfxState::spawn_clash_ring(
		const labrador::Vector2F& center,
		const labrador::Colour& colour,
		float duration,
		float end_radius,
		bool reduce_motion)
	{
		if (reduce_motion || duration <= 0.0f || !std::isfinite(duration) ||
			end_radius <= 0.0f || !std::isfinite(end_radius))
		{
			return;
		}
		const float start_r = std::min(4.0f, end_radius);
		this->clash_rings_.push_back(ClashRing{
			center,
			colour,
			duration,
			duration,
			start_r,
			end_radius,
		});
	}

	void DuelVfxState::show_phase_banner(
		std::string text,
		const labrador::Colour& colour,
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
		const float ratio = this->shake_timer_ / this->shake_duration_;
		const float amp = this->shake_intensity_ * ratio;
		return labrador::Vector2F(
			std::round(std::sin(this->elapsed_ * 62.0f) * amp),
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
				return labrador::Vector2F(l.offset.x * arc, l.offset.y * arc);
			}
		}
		return labrador::Vector2F::zero;
	}

	void DuelVfxState::draw(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		labrador::FontHandle small_font,
		labrador::FontHandle mono_font,
		const PaletteColours& palette,
		bool reduce_motion) const
	{
		constexpr float pi = 3.14159265f;
		constexpr float two_pi = 6.2831853f;
		const bool has_banner = (this->banner_timer_ > 0.0f && !this->banner_text_.empty());

		// Pass 1: all untextured backdrop/VFX quads (single engine:white batch).
		if (!reduce_motion)
		{
			for (const DuelProjectile& pr : this->projectiles_)
			{
				const float t = 1.0f - std::clamp(pr.timer / std::max(0.01f, pr.duration), 0.0f, 1.0f);
				const float x = pr.from.x + (pr.to.x - pr.from.x) * t;
				const float y = pr.from.y + (pr.to.y - pr.from.y) * t;
				const float hs = pr.size * 0.5f;
				list.draw_rect(
					labrador::RectangleF(x - hs - 1.0f, y - hs - 1.0f, pr.size + 2.0f, pr.size + 2.0f),
					labrador::Colour::black.premultiplied(0.5f));
				list.draw_rect(
					labrador::RectangleF(x - hs, y - hs, pr.size, pr.size),
					pr.colour);
			}

			for (const DuelParticle& p : this->particles_)
			{
				const float alpha = std::clamp(p.timer / std::max(0.01f, p.duration), 0.0f, 1.0f);
				const float hs = p.size * 0.5f;
				list.draw_rect(
					labrador::RectangleF(p.pos.x - hs, p.pos.y - hs, p.size, p.size),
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
				const labrador::Colour shadow_col = labrador::Colour::black.premultiplied(0.45f * alpha);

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
					const int inner_segs = std::clamp(static_cast<int>(std::round(inner_r * 1.2f)), 8, 24);
					const labrador::Colour inner_col = labrador::Colour::white.premultiplied(inner_alpha);
					for (int i = 0; i < inner_segs; ++i)
					{
						const float angle = two_pi * (static_cast<float>(i) / static_cast<float>(inner_segs));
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
						list.draw_rect(
							labrador::RectangleF(gx, gy, 2.0f, 2.0f),
							fl.colour.premultiplied(g_alpha));
					}
				}

				float w = std::round(fl.size.x * (1.0f + 0.14f * lift));
				const float h = std::round(fl.size.y * (1.0f + 0.14f * lift));
				if (!fl.label.empty())
				{
					const labrador::Vector2F label_sz = resources.measure_text(small_font, fl.label);
					w = std::max(w, std::floor(label_sz.x + 4.0f));
				}

				const float left = std::floor(cx - w * 0.5f);
				const float top = std::floor(cy - h * 0.5f);
				const float shadow_offset = 2.0f + std::round(lift * 4.0f);

				list.draw_rect(
					labrador::RectangleF(left + 1.0f, top + shadow_offset, w, h),
					labrador::Colour::black.premultiplied(0.32f * alpha));

				const labrador::RectangleF card_rect(left, top, w, h);
				list.draw_rect(
					labrador::RectangleF(left - 1.0f, top - 1.0f, w + 2.0f, h + 2.0f),
					labrador::Colour::black.premultiplied(0.55f * alpha));
				draw_panel(
					list,
					card_rect,
					fl.colour.premultiplied(alpha),
					palette.panel.premultiplied(0.96f * alpha),
					1.0f);

				const float band_h = std::max(4.0f, std::floor((h - 4.0f) * 0.4f));
				const float band_alpha = fl.label.empty() ? 0.80f : 0.38f;
				list.draw_rect(
					labrador::RectangleF(left + 2.0f, top + 2.0f, std::max(1.0f, w - 4.0f), band_h),
					fl.colour.premultiplied(band_alpha * alpha));
			}
		}

		for (const FloatingTextPop& ft : this->floating_texts_)
		{
			const float progress = 1.0f - std::clamp(ft.timer / std::max(0.01f, ft.duration), 0.0f, 1.0f);
			const float alpha = progress < 0.7f ? 1.0f : (1.0f - (progress - 0.7f) / 0.3f);
			const float y = ft.pos.y - (reduce_motion ? 8.0f : progress * ft.rise_px);
			const labrador::Vector2F sz = resources.measure_text(small_font, ft.text);
			const labrador::RectangleF bg(
				std::floor(ft.pos.x - sz.x * 0.5f - 3.0f),
				std::floor(y - 2.0f),
				sz.x + 6.0f,
				13.0f);
			list.draw_rect(bg, palette.bg.premultiplied(0.85f * alpha));
		}

		float banner_alpha = 0.0f;
		labrador::RectangleF banner_rect{};
		if (has_banner)
		{
			const float p = 1.0f - std::clamp(this->banner_timer_ / std::max(0.01f, this->banner_duration_), 0.0f, 1.0f);
			banner_alpha = p < 0.15f ? (p / 0.15f) : (p > 0.78f ? (1.0f - (p - 0.78f) / 0.22f) : 1.0f);
			const float slide_x = reduce_motion ? 0.0f : (p < 0.15f ? (1.0f - p / 0.15f) * -40.0f : 0.0f);
			banner_rect = labrador::RectangleF(24.0f + slide_x, 198.0f, 240.0f, 24.0f);
			draw_panel(list, banner_rect,
				this->banner_colour_.premultiplied(banner_alpha),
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
				const labrador::Vector2F label_sz = resources.measure_text(small_font, fl.label);
				const float w = std::max(std::round(fl.size.x * (1.0f + 0.14f * lift)),
					std::floor(label_sz.x + 4.0f));
				const float h = std::round(fl.size.y * (1.0f + 0.14f * lift));
				const labrador::RectangleF card_rect(
					std::floor(cx - w * 0.5f),
					std::floor(cy - h * 0.5f),
					w,
					h);
				draw_centered_text(
					list,
					resources,
					small_font,
					card_rect,
					fl.label,
					palette.text.premultiplied(alpha));
			}
		}

		for (const FloatingTextPop& ft : this->floating_texts_)
		{
			const float progress = 1.0f - std::clamp(ft.timer / std::max(0.01f, ft.duration), 0.0f, 1.0f);
			const float alpha = progress < 0.7f ? 1.0f : (1.0f - (progress - 0.7f) / 0.3f);
			const float y = ft.pos.y - (reduce_motion ? 8.0f : progress * ft.rise_px);
			const labrador::Vector2F sz = resources.measure_text(small_font, ft.text);
			const labrador::RectangleF bg(
				std::floor(ft.pos.x - sz.x * 0.5f - 3.0f),
				std::floor(y - 2.0f),
				sz.x + 6.0f,
				13.0f);
			draw_centered_text(list, resources, small_font, bg, ft.text,
				ft.colour.premultiplied(alpha));
		}

		// Pass 3: phase banner text (mono_font atlas batch).
		if (has_banner)
		{
			draw_centered_text(list, resources, mono_font, banner_rect,
				this->banner_text_, this->banner_colour_.premultiplied(banner_alpha));
		}
	}
}
