#include "game/states/booster_open_state.h"

#include "engine/core/state_context.h"
#include "engine/input/gamepads.h"
#include "engine/input/keyboard.h"
#include "engine/math/rectanglef.h"
#include "engine/render/render_resources.h"
#include "game/card_renderer.h"
#include "engine/render/colour.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace manaclub::game
{
	namespace
	{
		constexpr float pi = 3.14159265f;
		constexpr float reveal_anim_duration_sec = 0.28f;
		constexpr float stage_transition_guard_sec = 0.22f;
		constexpr float inspector_pop_in_face_threshold = 0.35f;
		constexpr std::size_t summary_cards_per_page = 6;
		constexpr std::size_t max_mini_slots = 6;

		// Kept file-local because booster_open_state.h is outside this edit scope;
		// promote to private members on BoosterOpenState when headers are editable.
		struct BoosterRuntimeState
		{
			float stage_guard_timer = 0.0f;
			float inspector_scroll = 0.0f;
			bool inspector_dragging = false;
		};

		std::vector<std::pair<const BoosterOpenState*, BoosterRuntimeState>>& booster_runtime_states()
		{
			static std::vector<std::pair<const BoosterOpenState*, BoosterRuntimeState>> states;
			return states;
		}

		BoosterRuntimeState& runtime_state(const BoosterOpenState* self)
		{
			auto& states = booster_runtime_states();
			for (auto& entry : states)
			{
				if (entry.first == self)
				{
					return entry.second;
				}
			}
			states.emplace_back(self, BoosterRuntimeState{});
			return states.back().second;
		}

		const BoosterRuntimeState* find_runtime_state(const BoosterOpenState* self) noexcept
		{
			const auto& states = booster_runtime_states();
			for (const auto& entry : states)
			{
				if (entry.first == self)
				{
					return &entry.second;
				}
			}
			return nullptr;
		}

		void erase_runtime_state(const BoosterOpenState* self) noexcept
		{
			auto& states = booster_runtime_states();
			for (std::size_t i = 0; i < states.size(); ++i)
			{
				if (states[i].first == self)
				{
					states[i] = states.back();
					states.pop_back();
					return;
				}
			}
		}

		float compute_booster_inspector_max_scroll(
			const GameSession& session,
			const rules::CardDef* def,
			std::string_view wrapped_rules,
			std::string_view wrapped_flavor,
			float camera_scale,
			float view_height)
		{
			if (def == nullptr || session.app == nullptr || session.app->render_resources() == nullptr)
			{
				return 0.0f;
			}
			return compute_inspector_rules_max_scroll(
				*session.app->render_resources(),
				session.mono_font,
				session.small_font,
				*def,
				nullptr,
				wrapped_rules,
				wrapped_flavor,
				nullptr,
				nullptr,
				true,
				camera_scale,
				view_height);
		}

		const labrador::RectangleF header_rect(12.0f, 12.0f, 264.0f, 46.0f);

		// Stage 1: sealed foil pack (120x176 virtual px, centered).
		const labrador::RectangleF sealed_pack_rect(84.0f, 134.0f, 120.0f, 176.0f);
		const labrador::RectangleF tear_btn(44.0f, 424.0f, 200.0f, 42.0f);

		// Stage 2: revealing spotlight card + controls (kept above Stage 3 done_btn y=454).
		const labrador::RectangleF spotlight_rect(60.0f, 76.0f, 168.0f, 228.0f);
		const labrador::RectangleF reveal_pill_rect(72.0f, 312.0f, 144.0f, 20.0f);
		const labrador::RectangleF reveal_next_btn(12.0f, 412.0f, 128.0f, 38.0f);
		const labrador::RectangleF reveal_all_btn(148.0f, 412.0f, 128.0f, 38.0f);
		const labrador::RectangleF view_summary_btn(12.0f, 412.0f, 264.0f, 38.0f);

		// Stage 3: summary grid + pagination + done button.
		const labrador::RectangleF refund_banner_rect(12.0f, 336.0f, 264.0f, 24.0f);
		const labrador::RectangleF summary_prev_btn(12.0f, 396.0f, 56.0f, 38.0f);
		const labrador::RectangleF summary_page_rect(76.0f, 396.0f, 136.0f, 38.0f);
		const labrador::RectangleF summary_next_btn(220.0f, 396.0f, 56.0f, 38.0f);
		const labrador::RectangleF done_btn(12.0f, 454.0f, 264.0f, 42.0f);

		float ease_out_back(float t) noexcept
		{
			const float c1 = 1.70158f;
			const float c3 = c1 + 1.0f;
			const float u = std::clamp(t, 0.0f, 1.0f) - 1.0f;
			return 1.0f + c3 * u * u * u + c1 * u * u;
		}

		std::string_view card_art_key(const rules::CardDef& def) noexcept
		{
			return !def.art.empty() ? std::string_view(def.art) : std::string_view(def.id);
		}

		const char* rarity_label(rules::CardRarity rarity) noexcept
		{
			switch (rarity)
			{
			case rules::CardRarity::common: return "COMMON";
			case rules::CardRarity::uncommon: return "UNCOMMON";
			case rules::CardRarity::rare: return "RARE";
			}
			return "COMMON";
		}

		const char* rarity_short_label(rules::CardRarity rarity) noexcept
		{
			switch (rarity)
			{
			case rules::CardRarity::common: return "C";
			case rules::CardRarity::uncommon: return "U";
			case rules::CardRarity::rare: return "R";
			}
			return "C";
		}

		labrador::Colour parse_cosmetic_hex(
			std::string_view hex,
			const labrador::Colour& fallback) noexcept
		{
			if (hex.empty())
			{
				return fallback;
			}
			if (hex.front() == '#')
			{
				hex.remove_prefix(1);
			}
			return labrador::colour_from_hex(hex).value_or(fallback);
		}

		void draw_procedural_card_back(
			labrador::DrawList& list,
			const labrador::RectangleF& rect,
			const labrador::Colour& primary,
			const labrador::Colour& secondary,
			const labrador::Colour& accent)
		{
			const float border_px = (rect.width >= 100.0f) ? 2.5f : 1.5f;
			draw_panel(list, rect, accent, secondary, border_px);
			const float inset = std::max(2.0f, std::min(rect.width, rect.height) * 0.09f);
			if (rect.width <= inset * 2.0f + 2.0f || rect.height <= inset * 2.0f + 2.0f)
			{
				return;
			}
			const labrador::RectangleF inner(
				rect.x + inset,
				rect.y + inset,
				rect.width - inset * 2.0f,
				rect.height - inset * 2.0f);
			draw_panel(list, inner, accent, primary, (rect.width >= 100.0f) ? 1.5f : 1.0f);

			const float cx = inner.x + inner.width * 0.5f;
			const float cy = inner.y + inner.height * 0.5f;
			const float rx = std::max(2.0f, inner.width * 0.30f);
			const float ry = std::max(2.0f, inner.height * 0.28f);
			if (rect.width >= 100.0f)
			{
				// Subtle corner filigree pips on full-size card backs.
				const float pip = 4.0f;
				const float pad = 6.0f;
				list.draw_rect(labrador::RectangleF(inner.x + pad, inner.y + pad, pip, pip), accent);
				list.draw_rect(
					labrador::RectangleF(inner.x + inner.width - pad - pip, inner.y + pad, pip, pip),
					accent);
				list.draw_rect(
					labrador::RectangleF(inner.x + pad, inner.y + inner.height - pad - pip, pip, pip),
					accent);
				list.draw_rect(
					labrador::RectangleF(
						inner.x + inner.width - pad - pip,
						inner.y + inner.height - pad - pip,
						pip,
						pip),
					accent);

				const std::array<labrador::Vector2F, 4> halo = {{
					labrador::Vector2F(cx, cy - ry - 4.0f),
					labrador::Vector2F(cx + rx + 4.0f, cy),
					labrador::Vector2F(cx, cy + ry + 4.0f),
					labrador::Vector2F(cx - rx - 4.0f, cy),
				}};
				list.draw_polygon(halo, secondary);
			}
			const std::array<labrador::Vector2F, 4> diamond = {{
				labrador::Vector2F(cx, cy - ry),
				labrador::Vector2F(cx + rx, cy),
				labrador::Vector2F(cx, cy + ry),
				labrador::Vector2F(cx - rx, cy),
			}};
			list.draw_polygon(diamond, accent);
			const std::array<labrador::Vector2F, 4> core = {{
				labrador::Vector2F(cx, cy - ry * 0.5f),
				labrador::Vector2F(cx + rx * 0.5f, cy),
				labrador::Vector2F(cx, cy + ry * 0.5f),
				labrador::Vector2F(cx - rx * 0.5f, cy),
			}};
			list.draw_polygon(core, secondary);
		}

		std::string format_spotlight_meta(const rules::CardDef& def)
		{
			std::string line(rules::to_string(def.type));
			if (def.type == rules::CardType::artifact && def.is_equipment)
			{
				line += " - equip";
			}
			else if (def.type == rules::CardType::enchantment && rules::is_saga(def))
			{
				line += " - " + format_saga_range_label(def);
			}
			else if (def.type == rules::CardType::enchantment && def.is_aura)
			{
				line += " - aura";
			}
			else if (def.type == rules::CardType::land)
			{
				const std::vector<rules::ManaColor> colors = rules::card_mana_colors(def);
				if (!colors.empty())
				{
					line += " [+";
					for (std::size_t i = 0; i < colors.size(); ++i)
					{
						if (i > 0) line.push_back('/');
						line.push_back(rules::to_char(colors[i]));
					}
					line.push_back(']');
				}
			}
			return line;
		}

		void draw_diamond_gem(
			labrador::DrawList& list,
			const labrador::Vector2F& center,
			float radius,
			const labrador::Colour& fill)
		{
			const float outer_r = radius + 1.0f;
			const std::array<labrador::Vector2F, 4> backing = {{
				labrador::Vector2F(center.x, center.y - outer_r),
				labrador::Vector2F(center.x + outer_r, center.y),
				labrador::Vector2F(center.x, center.y + outer_r),
				labrador::Vector2F(center.x - outer_r, center.y),
			}};
			list.draw_polygon(backing, labrador::Colour(10, 12, 18));

			const std::array<labrador::Vector2F, 4> gem = {{
				labrador::Vector2F(center.x, center.y - radius),
				labrador::Vector2F(center.x + radius, center.y),
				labrador::Vector2F(center.x, center.y + radius),
				labrador::Vector2F(center.x - radius, center.y),
			}};
			list.draw_polygon(gem, fill);
		}

		labrador::RectangleF mini_slot_rect(std::size_t vis_index, std::size_t vis_count) noexcept
		{
			const float slot_w = 38.0f;
			const float slot_h = 46.0f;
			const float gap = 5.0f;
			const float total_w = static_cast<float>(vis_count) * slot_w +
				static_cast<float>(vis_count > 0 ? vis_count - 1 : 0) * gap;
			const float start_x = std::floor((logical_width - total_w) * 0.5f);
			return labrador::RectangleF(
				start_x + static_cast<float>(vis_index) * (slot_w + gap),
				362.0f,
				slot_w,
				slot_h);
		}

		labrador::Vector2F compute_foil_tilt_target(
			const labrador::Mouse& mouse,
			const labrador::Gamepads* gamepads,
			const PointerSnapshot& ptr,
			const labrador::RectangleF& focal_rect) noexcept
		{
			if (gamepads != nullptr)
			{
				for (int slot = 0; slot < labrador::Gamepads::max_count; ++slot)
				{
					if (!gamepads->connected(slot))
					{
						continue;
					}
					const labrador::GamepadState& st = gamepads->state(slot);
					const float rx = st.right_stick.x;
					const float ry = st.right_stick.y;
					if (std::isfinite(rx) && std::isfinite(ry) &&
						(rx * rx + ry * ry) >= (0.08f * 0.08f))
					{
						return labrador::Vector2F(
							std::clamp(rx, -1.0f, 1.0f),
							std::clamp(ry, -1.0f, 1.0f));
					}
				}
			}

			const bool ptr_down = ptr.pressed || ptr.held || ptr.released;
			const labrador::Vector2I raw_mouse = mouse.position();
			if (!ptr_down && raw_mouse.x == 0 && raw_mouse.y == 0)
			{
				return labrador::Vector2F::zero;
			}
			// PointerTracker::update() converts active pointer and idle hover
			// positions via screen_to_world() (including post-FX unwarp).
			const labrador::Vector2F world_pos = ptr.pos;
			if (!std::isfinite(world_pos.x) || !std::isfinite(world_pos.y))
			{
				return labrador::Vector2F::zero;
			}
			const float cx = focal_rect.x + focal_rect.width * 0.5f;
			const float cy = focal_rect.y + focal_rect.height * 0.5f;
			const float half_w = std::max(1.0f, focal_rect.width * 0.5f);
			const float half_h = std::max(1.0f, focal_rect.height * 0.5f);
			const float nx = (world_pos.x - cx) / half_w;
			const float ny = (world_pos.y - cy) / half_h;
			if (std::fabs(nx) > 1.8f || std::fabs(ny) > 1.8f)
			{
				return labrador::Vector2F::zero;
			}
			return labrador::Vector2F(
				std::clamp(nx, -1.0f, 1.0f),
				std::clamp(ny, -1.0f, 1.0f));
		}

		labrador::RectangleF summary_card_rect(std::size_t slot, std::size_t page_item_count) noexcept
		{
			const float card_w = 80.0f;
			const float card_h = 96.0f;
			const float gap_x = 10.0f;
			const std::size_t row = slot / 3;
			const std::size_t col = slot % 3;
			const std::size_t row_count = (row == 0)
				? std::min<std::size_t>(3, page_item_count)
				: (page_item_count > 3 ? page_item_count - 3 : 0);
			const float row_w = static_cast<float>(row_count) * card_w +
				static_cast<float>(row_count > 0 ? row_count - 1 : 0) * gap_x;
			const float row_x = std::floor((logical_width - row_w) * 0.5f);
			const float y = (row == 0) ? 70.0f : 198.0f;
			return labrador::RectangleF(
				row_x + static_cast<float>(col) * (card_w + gap_x),
				y,
				card_w,
				card_h);
		}
	}

	BoosterOpenState::BoosterOpenState(
		std::shared_ptr<GameSession> session,
		world::BoosterOpenResult result)
		: session_(std::move(session))
		, result_(std::move(result))
	{
		if (this->session_ == nullptr || this->session_->app == nullptr)
		{
			throw std::invalid_argument("BoosterOpenState requires an initialized GameSession.");
		}
	}

	void BoosterOpenState::init()
	{
		this->elapsed_time_ = 0.0f;
		this->revealed_count_ = 0;
		this->summary_page_ = 0;
		this->reveal_anim_ = 1.0f;
		this->flash_alpha_ = 0.0f;
		this->particles_.clear();
		this->inspected_index_.reset();
		this->cached_reveal_rules_.clear();
		this->inspected_rules_.clear();
		this->inspected_flavor_.clear();
		runtime_state(this) = BoosterRuntimeState{};

		this->stage_ = this->result_.pulls.empty() ? Stage::summary : Stage::sealed;
		this->summary_focus_ = 0;
		this->reveal_focus_ = 0;
		this->foil_tilt_ = labrador::Vector2F::zero;
		this->last_reload_gen_ = this->session_->reload_generation();
		this->last_large_text_mode_ = large_text_mode();
		this->session_->stop_rumble();
		this->refresh_view();
		this->announce_stage_entry();
	}

	void BoosterOpenState::on_activated()
	{
		if (this->session_ != nullptr)
		{
			this->session_->set_focus_muted(false);
		}
	}

	void BoosterOpenState::on_deactivated()
	{
		BoosterRuntimeState& rt = runtime_state(this);
		rt.stage_guard_timer = 0.0f;
		rt.inspector_dragging = false;
		if (this->session_ != nullptr)
		{
			this->session_->set_focus_muted(true);
		}
	}

	void BoosterOpenState::refresh_view()
	{
		const PortraitView view = this->session_->portrait_view();
		this->viewport_ = view.viewport;
		this->camera_ = view.camera;
		this->view_height_ = view.logical_h;
	}

	const rules::CardDef* BoosterOpenState::find_pull_card(std::size_t index) const noexcept
	{
		if (index >= this->result_.pulls.size())
		{
			return nullptr;
		}
		return world::find_card(this->session_->pack, this->result_.pulls[index].card_id);
	}

	labrador::Colour BoosterOpenState::pack_theme_colour() const noexcept
	{
		const PaletteColours palette = this->session_->effective_palette();
		if (const world::BoosterDef* booster =
			world::find_booster(this->session_->pack, this->result_.booster_id))
		{
			for (const world::BoosterSlot& slot : booster->slots)
			{
				if (!slot.colors.empty())
				{
					return palette.mana_colors[rules::color_index(slot.colors.front())];
				}
			}
		}
		if (const rules::CardDef* first = this->find_pull_card(0))
		{
			return card_accent_colour(*first, palette);
		}
		return palette.accent;
	}

	float BoosterOpenState::next_unit_float() noexcept
	{
		std::uint32_t x = this->fx_rng_;
		x ^= x << 13;
		x ^= x >> 17;
		x ^= x << 5;
		this->fx_rng_ = x;
		return static_cast<float>(x & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
	}

	void BoosterOpenState::spawn_burst(
		float cx,
		float cy,
		int count,
		float min_speed,
		float max_speed,
		const labrador::Colour& primary,
		const labrador::Colour& secondary)
	{
		if (this->session_->save.reduce_motion)
		{
			this->particles_.clear();
			return;
		}
		for (int i = 0; i < count; ++i)
		{
			const float angle = this->next_unit_float() * 2.0f * pi;
			const float speed = min_speed + (max_speed - min_speed) * this->next_unit_float();
			const float life = 0.35f + 0.40f * this->next_unit_float();
			SparkParticle p;
			p.x = cx + (this->next_unit_float() - 0.5f) * 20.0f;
			p.y = cy + (this->next_unit_float() - 0.5f) * 20.0f;
			p.vx = std::cos(angle) * speed;
			p.vy = std::sin(angle) * speed - 20.0f;
			p.size = (this->next_unit_float() > 0.6f) ? 4.0f : 2.5f;
			p.life = life;
			p.max_life = life;
			p.colour = (i % 3 == 0) ? secondary : primary;
			this->particles_.push_back(p);
		}
	}

	void BoosterOpenState::trigger_flash(const labrador::Colour& colour, float alpha) noexcept
	{
		if (this->session_->save.reduce_motion)
		{
			this->flash_alpha_ = 0.0f;
			return;
		}
		this->flash_colour_ = colour;
		this->flash_alpha_ = std::max(this->flash_alpha_, alpha);
	}

	void BoosterOpenState::update_effects(float dt)
	{
		if (this->session_->save.reduce_motion)
		{
			this->reveal_anim_ = 1.0f;
			this->flash_alpha_ = 0.0f;
			this->particles_.clear();
			return;
		}
		if (this->reveal_anim_ < 1.0f)
		{
			this->reveal_anim_ = std::min(1.0f, this->reveal_anim_ + dt / reveal_anim_duration_sec);
		}
		if (this->flash_alpha_ > 0.0f)
		{
			this->flash_alpha_ = std::max(0.0f, this->flash_alpha_ - dt * 2.4f);
		}
		for (std::size_t i = this->particles_.size(); i > 0; --i)
		{
			SparkParticle& p = this->particles_[i - 1];
			p.life -= dt;
			if (p.life <= 0.0f)
			{
				this->particles_[i - 1] = this->particles_.back();
				this->particles_.pop_back();
				continue;
			}
			p.x += p.vx * dt;
			p.y += p.vy * dt;
			p.vy += 120.0f * dt;
		}
	}

	void BoosterOpenState::tear_pack()
	{
		const PaletteColours palette = this->session_->effective_palette();
		this->session_->audio.play_sfx(SfxId::booster_tear);
		if (!this->session_->save.reduce_motion)
		{
			this->trigger_flash(labrador::Colour::white, 0.85f);
			this->spawn_burst(
				sealed_pack_rect.x + sealed_pack_rect.width * 0.5f,
				sealed_pack_rect.y + sealed_pack_rect.height * 0.45f,
				30,
				55.0f,
				190.0f,
				this->pack_theme_colour(),
				palette.accent);
		}
		this->stage_ = this->result_.pulls.empty() ? Stage::summary : Stage::revealing;
		this->revealed_count_ = 0;
		this->reveal_anim_ = 1.0f;
		runtime_state(this).stage_guard_timer = stage_transition_guard_sec;
		this->announce_stage_entry();
	}

	void BoosterOpenState::cache_reveal_rules_text()
	{
		this->cached_reveal_rules_.clear();
		if (this->revealed_count_ == 0)
		{
			return;
		}
		const rules::CardDef* def = this->find_pull_card(this->revealed_count_ - 1);
		if (def == nullptr || def->rules_text.empty())
		{
			return;
		}
		const labrador::RenderResources* resources = this->session_->app->render_resources();
		this->cached_reveal_rules_ = wrap_utf8_text(
			*resources, route_accessible_font(this->session_->small_font),
			def->rules_text, spotlight_rect.width - 28.0f, this->camera_.scale);
	}

	void BoosterOpenState::rewrap_cached_text()
	{
		this->cache_reveal_rules_text();
		if (!this->inspected_index_.has_value())
		{
			return;
		}
		const rules::CardDef* def = this->find_pull_card(*this->inspected_index_);
		if (def == nullptr)
		{
			this->inspected_index_.reset();
			this->inspected_rules_.clear();
			this->inspected_flavor_.clear();
			BoosterRuntimeState& rt = runtime_state(this);
			rt.inspector_scroll = 0.0f;
			rt.inspector_dragging = false;
			return;
		}
		const labrador::RenderResources* resources = this->session_->app->render_resources();
		this->inspected_rules_ = wrap_utf8_text(
			*resources, route_accessible_font(this->session_->mono_font),
			def->rules_text, 218.0f, this->camera_.scale);
		this->inspected_flavor_ = wrap_utf8_text(
			*resources, route_accessible_font(this->session_->small_font),
			def->flavor_text, 218.0f, this->camera_.scale);
		const float max_scroll = compute_booster_inspector_max_scroll(
			*this->session_, def, this->inspected_rules_, this->inspected_flavor_,
			this->camera_.scale, this->view_height_);
		BoosterRuntimeState& rt = runtime_state(this);
		rt.inspector_scroll = std::clamp(rt.inspector_scroll, 0.0f, max_scroll);
	}

	std::string BoosterOpenState::describe_summary_focus() const
	{
		const std::size_t pages = this->summary_page_count();
		const std::size_t safe_page = std::min(this->summary_page_, pages - 1);
		const std::size_t start_idx = safe_page * summary_cards_per_page;
		const std::size_t page_items = (this->result_.pulls.size() > start_idx)
			? std::min(summary_cards_per_page, this->result_.pulls.size() - start_idx)
			: 0;
		if (this->summary_focus_ < page_items)
		{
			const std::size_t pull_idx = start_idx + this->summary_focus_;
			const world::BoosterPull& pull = this->result_.pulls[pull_idx];
			const rules::CardDef* def = this->find_pull_card(pull_idx);
			std::string desc = (def != nullptr) ? def->name : pull.card_id;
			desc += ", ";
			desc += rarity_label(pull.rarity);
			if (world::is_card_foiled(this->session_->save, pull.card_id))
			{
				desc += ", FOIL";
			}
			if (pull.is_new)
			{
				desc += ", NEW";
			}
			else if (pull.converted_to_currency)
			{
				desc += ", duplicate refunded";
			}
			else
			{
				desc += ", owned";
			}
			return desc;
		}
		if (pages > 1)
		{
			const std::size_t btn_i = this->summary_focus_ - page_items;
			if (btn_i == 0) return "Previous page button";
			if (btn_i == 1) return "Next page button";
		}
		return "Done button";
	}

	void BoosterOpenState::announce_stage_entry() const
	{
		if (this->stage_ == Stage::sealed)
		{
			this->session_->announce_accessibility(
				"Sealed booster pack: " + this->result_.booster_name + ", " +
				std::to_string(this->result_.pulls.size()) +
				" cards. Tap or press Confirm to tear open.",
				false);
		}
		else if (this->stage_ == Stage::revealing)
		{
			this->session_->announce_accessibility(
				"Pack opened. " + std::to_string(this->result_.pulls.size()) +
				" cards ready. Tap or press Confirm to reveal.",
				false);
		}
		else
		{
			std::string msg = "Booster summary: " + this->result_.booster_name + ", " +
				std::to_string(this->result_.pulls.size()) + " cards.";
			if (!this->result_.pulls.empty())
			{
				msg += " Focus: " + this->describe_summary_focus();
			}
			this->session_->announce_accessibility(msg, false);
		}
	}

	void BoosterOpenState::reveal_next()
	{
		if (this->revealed_count_ >= this->result_.pulls.size())
		{
			this->stage_ = Stage::summary;
			this->summary_page_ = 0;
			this->summary_focus_ = 0;
			runtime_state(this).stage_guard_timer = stage_transition_guard_sec;
			this->announce_stage_entry();
			return;
		}

		const PaletteColours palette = this->session_->effective_palette();
		const world::BoosterPull& pull = this->result_.pulls[this->revealed_count_];
		this->revealed_count_ += 1;
		this->reveal_anim_ = this->session_->save.reduce_motion ? 1.0f : 0.0f;
		this->cache_reveal_rules_text();

		const float cx = spotlight_rect.x + spotlight_rect.width * 0.5f;
		const float cy = spotlight_rect.y + spotlight_rect.height * 0.45f;
		if (pull.rarity == rules::CardRarity::rare)
		{
			this->session_->audio.play_sfx(SfxId::rare_reveal);
			this->trigger_flash(palette.accent, 0.52f);
			this->spawn_burst(cx, cy, 34, 48.0f, 170.0f, palette.accent, labrador::Colour::white);
		}
		else if (pull.rarity == rules::CardRarity::uncommon)
		{
			this->session_->audio.play_sfx(SfxId::card_flip);
			this->trigger_flash(rarity_colour(pull.rarity, palette), 0.22f);
			this->spawn_burst(cx, cy, 14, 34.0f, 100.0f, rarity_colour(pull.rarity, palette), labrador::Colour::white);
		}
		else
		{
			this->session_->audio.play_sfx(SfxId::card_flip);
			this->spawn_burst(cx, cy, 8, 28.0f, 75.0f, palette.border, palette.text);
		}

		const rules::CardDef* def = this->find_pull_card(this->revealed_count_ - 1);
		std::string msg = "Card " + std::to_string(this->revealed_count_) + " of " +
			std::to_string(this->result_.pulls.size()) + ": " +
			((def != nullptr) ? def->name : pull.card_id) + ", " + rarity_label(pull.rarity);
		if (world::is_card_foiled(this->session_->save, pull.card_id))
		{
			msg += ", FOIL";
		}
		if (pull.is_new)
		{
			msg += ", NEW";
		}
		else if (pull.converted_to_currency)
		{
			msg += ", duplicate refunded";
		}
		else
		{
			msg += ", +1 to collection";
		}
		this->session_->announce_accessibility(msg, false);
	}

	void BoosterOpenState::reveal_all()
	{
		const PaletteColours palette = this->session_->effective_palette();
		bool found_rare = false;
		for (std::size_t i = this->revealed_count_; i < this->result_.pulls.size(); ++i)
		{
			if (this->result_.pulls[i].rarity == rules::CardRarity::rare)
			{
				found_rare = true;
				break;
			}
		}

		this->revealed_count_ = this->result_.pulls.size();
		this->stage_ = Stage::summary;
		this->summary_page_ = 0;
		this->summary_focus_ = 0;
		runtime_state(this).stage_guard_timer = stage_transition_guard_sec;

		if (found_rare)
		{
			this->session_->audio.play_sfx(SfxId::rare_reveal);
			this->trigger_flash(palette.accent, 0.45f);
			this->spawn_burst(
				logical_width * 0.5f,
				195.0f,
				32,
				50.0f,
				180.0f,
				palette.accent,
				labrador::Colour::white);
		}
		else
		{
			this->session_->audio.play_sfx(SfxId::card_flip);
		}
		this->announce_stage_entry();
	}

	void BoosterOpenState::open_inspector(std::size_t index)
	{
		const rules::CardDef* def = this->find_pull_card(index);
		if (def == nullptr)
		{
			return;
		}
		this->inspected_index_ = index;
		{
			BoosterRuntimeState& rt = runtime_state(this);
			rt.inspector_scroll = 0.0f;
			rt.inspector_dragging = false;
		}
		this->rewrap_cached_text();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->session_->announce_accessibility(
			"Inspecting " + def->name + ", " + std::string(rules::to_string(def->type)) +
			". Tap anywhere or press Escape to close.",
			false);
	}

	void BoosterOpenState::close_inspector()
	{
		this->inspected_index_.reset();
		this->inspected_rules_.clear();
		this->inspected_flavor_.clear();
		{
			BoosterRuntimeState& rt = runtime_state(this);
			rt.inspector_scroll = 0.0f;
			rt.inspector_dragging = false;
		}
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->session_->announce_accessibility(
			this->stage_ == Stage::summary
				? ("Inspector closed. Focus: " + this->describe_summary_focus())
				: std::string("Inspector closed."),
			false);
	}

	std::size_t BoosterOpenState::summary_page_count() const noexcept
	{
		const std::size_t total = this->result_.pulls.size();
		if (total == 0)
		{
			return 1;
		}
		return (total + summary_cards_per_page - 1) / summary_cards_per_page;
	}

	void BoosterOpenState::step_summary_page(int delta)
	{
		const std::size_t pages = this->summary_page_count();
		if (pages <= 1 || delta == 0)
		{
			return;
		}
		const int count = static_cast<int>(pages);
		int next = (static_cast<int>(this->summary_page_) + delta) % count;
		if (next < 0)
		{
			next += count;
		}
		this->summary_page_ = static_cast<std::size_t>(next);
		const std::size_t start_idx = this->summary_page_ * summary_cards_per_page;
		const std::size_t page_items = (this->result_.pulls.size() > start_idx)
			? std::min(summary_cards_per_page, this->result_.pulls.size() - start_idx)
			: 0;
		const std::size_t item_count = page_items + ((pages > 1) ? 3u : 1u);
		if (this->summary_focus_ >= item_count)
		{
			this->summary_focus_ = item_count > 0 ? item_count - 1 : 0;
		}
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->session_->announce_accessibility(
			"Summary page " + std::to_string(this->summary_page_ + 1) + " of " +
			std::to_string(pages) + ". Focus: " + this->describe_summary_focus(),
			false);
	}

	std::size_t BoosterOpenState::mini_strip_start() const noexcept
	{
		const std::size_t total = this->result_.pulls.size();
		if (total <= max_mini_slots)
		{
			return 0;
		}
		const std::size_t focus = this->revealed_count_ > 0 ? this->revealed_count_ - 1 : 0;
		const std::size_t half = max_mini_slots / 2;
		if (focus <= half)
		{
			return 0;
		}
		return std::min(focus - half, total - max_mini_slots);
	}

	std::size_t BoosterOpenState::mini_strip_count() const noexcept
	{
		return std::min(this->result_.pulls.size(), max_mini_slots);
	}

	void BoosterOpenState::update_foil_tilt(float dt, const PointerSnapshot& ptr)
	{
		if (this->session_->save.reduce_motion)
		{
			this->foil_tilt_ = labrador::Vector2F::zero;
			return;
		}
		const float mid_eh = std::floor(std::max(0.0f, this->view_height_ - logical_height) * 0.5f);
		labrador::RectangleF focal(16.0f, 76.0f + mid_eh, 256.0f, 326.0f);
		if (!this->inspected_index_.has_value())
		{
			if (this->stage_ == Stage::sealed)
			{
				focal = sealed_pack_rect;
			}
			else if (this->stage_ == Stage::revealing)
			{
				focal = spotlight_rect;
			}
			else
			{
				focal = labrador::RectangleF(12.0f, 64.0f, 264.0f, 260.0f);
			}
		}
		const labrador::Vector2F target = compute_foil_tilt_target(
			*this->session_->app->mouse(),
			this->session_->app->gamepads(),
			ptr,
			focal);
		const float alpha = 1.0f - std::exp(-12.0f * std::clamp(dt, 0.0f, 0.1f));
		this->foil_tilt_.x += (target.x - this->foil_tilt_.x) * alpha;
		this->foil_tilt_.y += (target.y - this->foil_tilt_.y) * alpha;
	}

	void BoosterOpenState::update(float dt)
	{
		this->session_->poll_audio(dt);
		const std::uint64_t reload_gen = this->session_->reload_generation();
		const bool cur_large_text = large_text_mode();
		if (reload_gen != this->last_reload_gen_ || cur_large_text != this->last_large_text_mode_)
		{
			this->last_reload_gen_ = reload_gen;
			this->last_large_text_mode_ = cur_large_text;
			this->refresh_view();
			this->revealed_count_ = std::min(this->revealed_count_, this->result_.pulls.size());
			const std::size_t pages = this->summary_page_count();
			this->summary_page_ = std::min(this->summary_page_, pages - 1);
			this->rewrap_cached_text();
		}
		this->elapsed_time_ += dt;
		{
			BoosterRuntimeState& rt = runtime_state(this);
			if (rt.stage_guard_timer > 0.0f)
			{
				rt.stage_guard_timer = std::max(0.0f, rt.stage_guard_timer - std::max(0.0f, dt));
			}
		}
		this->update_effects(dt);

		const PointerSnapshot ptr = this->pointer_.update(
			dt,
			*this->session_->app->mouse(),
			*this->session_->app->touch(),
			this->camera_,
			this->viewport_);
		this->update_foil_tilt(dt, ptr);
		const bool tap_only = this->session_->save.tap_only_mode;
		const bool tap_rel = effective_tap_released(ptr, tap_only);
		const labrador::Vector2F tap_pos = effective_tap_pos(ptr, tap_only);
		const bool pointer_active = ptr.pressed || ptr.held || ptr.released;
		const UiInputSnapshot ui = this->session_->poll_ui_input(dt, pointer_active);

		const bool back_pressed = ui.is_pressed(UiNavAction::cancel);
		const bool confirm_pressed = ui.is_pressed(UiNavAction::confirm);
		int page_delta = (ui.is_pressed(UiNavAction::tab_next) ? 1 : 0) -
			(ui.is_pressed(UiNavAction::tab_prev) ? 1 : 0);

		if (this->inspected_index_.has_value())
		{
			const rules::CardDef* inspected_def = this->find_pull_card(*this->inspected_index_);
			if (inspected_def == nullptr)
			{
				this->close_inspector();
				return;
			}
			const float max_scroll = compute_booster_inspector_max_scroll(
				*this->session_, inspected_def, this->inspected_rules_, this->inspected_flavor_,
				this->camera_.scale, this->view_height_);
			BoosterRuntimeState& rt = runtime_state(this);
			rt.inspector_scroll = std::clamp(rt.inspector_scroll, 0.0f, max_scroll);
			if (back_pressed)
			{
				this->close_inspector();
				return;
			}
			if (ui.is_pressed(UiNavAction::up))
			{
				if (max_scroll > 0.0f)
				{
					rt.inspector_scroll = std::clamp(rt.inspector_scroll - 24.0f, 0.0f, max_scroll);
				}
				return;
			}
			if (ui.is_pressed(UiNavAction::down))
			{
				if (max_scroll > 0.0f)
				{
					rt.inspector_scroll = std::clamp(rt.inspector_scroll + 24.0f, 0.0f, max_scroll);
				}
				return;
			}
			if (std::fabs(ptr.wheel_delta) > 0.001f)
			{
				if (max_scroll > 0.0f)
				{
					rt.inspector_scroll = std::clamp(
						rt.inspector_scroll - ptr.wheel_delta * 20.0f, 0.0f, max_scroll);
				}
				return;
			}
			if (!tap_only && max_scroll > 0.0f)
			{
				if (ptr.dragging)
				{
					if (std::fabs(ptr.drag_step.y) > 0.001f)
					{
						rt.inspector_scroll = std::clamp(
							rt.inspector_scroll - ptr.drag_step.y, 0.0f, max_scroll);
					}
					rt.inspector_dragging = true;
					return;
				}
				if (ptr.drag_released && rt.inspector_dragging)
				{
					rt.inspector_dragging = false;
					return;
				}
			}
			if (!ptr.held && !ptr.dragging)
			{
				rt.inspector_dragging = false;
			}
			if (confirm_pressed || tap_rel)
			{
				this->close_inspector();
			}
			return;
		}

		const bool guarding = runtime_state(this).stage_guard_timer > 0.0f;
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		switch (this->stage_)
		{
		case Stage::sealed:
			if (back_pressed)
			{
				this->reveal_all();
				return;
			}
			if (confirm_pressed ||
				(tap_rel &&
					(contains(offset_rect_y(tear_btn, eh), tap_pos) ||
						contains(sealed_pack_rect, tap_pos) ||
						tap_pos.y >= 64.0f)))
			{
				this->tear_pack();
			}
			return;

		case Stage::revealing:
		{
			const bool pop_in_active =
				this->revealed_count_ > 0 &&
				!this->session_->save.reduce_motion &&
				this->reveal_anim_ < inspector_pop_in_face_threshold;
			if (back_pressed || ui.is_pressed(UiNavAction::alt_y))
			{
				if (!guarding)
				{
					this->reveal_all();
				}
				return;
			}
			if (ui.is_pressed(UiNavAction::alt_x) && this->revealed_count_ > 0)
			{
				this->open_inspector(this->revealed_count_ - 1);
				return;
			}
			if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right))
			{
				const bool all_revealed = this->revealed_count_ >= this->result_.pulls.size();
				if (!all_revealed)
				{
					this->reveal_focus_ = 1 - this->reveal_focus_;
					this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
					this->session_->announce_accessibility(
						this->reveal_focus_ == 1 ? "Reveal all button" : "Next card button",
						false);
				}
				return;
			}
			if (confirm_pressed)
			{
				if (guarding)
				{
					return;
				}
				if (pop_in_active)
				{
					this->reveal_anim_ = 1.0f;
					return;
				}
				const bool all_revealed = this->revealed_count_ >= this->result_.pulls.size();
				if (!all_revealed && this->reveal_focus_ == 1)
				{
					this->reveal_all();
				}
				else
				{
					this->reveal_next();
				}
				return;
			}
			if (tap_rel)
			{
				if (guarding)
				{
					return;
				}
				const bool all_revealed = this->revealed_count_ >= this->result_.pulls.size();
				if (all_revealed && contains(offset_rect_y(view_summary_btn, eh), tap_pos))
				{
					if (pop_in_active)
					{
						this->reveal_anim_ = 1.0f;
						return;
					}
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->stage_ = Stage::summary;
					this->summary_page_ = 0;
					this->summary_focus_ = 0;
					runtime_state(this).stage_guard_timer = stage_transition_guard_sec;
					this->announce_stage_entry();
					return;
				}
				if (!all_revealed && contains(offset_rect_y(reveal_all_btn, eh), tap_pos))
				{
					this->reveal_all();
					return;
				}
				if (!all_revealed && contains(offset_rect_y(reveal_next_btn, eh), tap_pos))
				{
					if (pop_in_active)
					{
						this->reveal_anim_ = 1.0f;
						return;
					}
					this->reveal_next();
					return;
				}

				// Check revealed mini strip taps for quick card inspection.
				const std::size_t strip_start = this->mini_strip_start();
				const std::size_t strip_count = this->mini_strip_count();
				for (std::size_t i = 0; i < strip_count; ++i)
				{
					const std::size_t pull_idx = strip_start + i;
					if (pull_idx < this->revealed_count_ &&
						contains(mini_slot_rect(i, strip_count), tap_pos))
					{
						this->open_inspector(pull_idx);
						return;
					}
				}

				// Tapping the revealed spotlight card inspects it; otherwise advances reveal.
				if (this->revealed_count_ > 0 && contains(spotlight_rect, tap_pos))
				{
					if (pop_in_active)
					{
						this->reveal_anim_ = 1.0f;
						return;
					}
					this->open_inspector(this->revealed_count_ - 1);
					return;
				}
				if (pop_in_active)
				{
					this->reveal_anim_ = 1.0f;
					return;
				}
				this->reveal_next();
			}
			return;
		}

		case Stage::summary:
		{
			const std::size_t pages = this->summary_page_count();
			const std::size_t safe_page = std::min(this->summary_page_, pages - 1);
			const std::size_t start_idx = safe_page * summary_cards_per_page;
			const std::size_t page_items = (this->result_.pulls.size() > start_idx)
				? std::min(summary_cards_per_page, this->result_.pulls.size() - start_idx)
				: 0;
			const std::size_t extra_btns = (pages > 1) ? 3u : 1u; // prev, next, done OR done
			const std::size_t item_count = page_items + extra_btns;
			if (this->summary_focus_ >= item_count)
			{
				this->summary_focus_ = item_count > 0 ? item_count - 1 : 0;
			}

			if (back_pressed || (tap_rel && contains(offset_rect_y(done_btn, eh), tap_pos)))
			{
				if (guarding)
				{
					return;
				}
				this->session_->stop_rumble();
				this->session_->audio.play_sfx(SfxId::ui_back);
				erase_runtime_state(this);
				this->context()->pop();
				return;
			}
			if (ui.is_pressed(UiNavAction::left))
			{
				if (this->summary_focus_ > 0) this->summary_focus_ -= 1;
				else this->summary_focus_ = item_count - 1;
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				this->session_->announce_accessibility(this->describe_summary_focus(), false);
				return;
			}
			if (ui.is_pressed(UiNavAction::right))
			{
				this->summary_focus_ = (this->summary_focus_ + 1) % item_count;
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				this->session_->announce_accessibility(this->describe_summary_focus(), false);
				return;
			}
			if (ui.is_pressed(UiNavAction::up))
			{
				if (this->summary_focus_ >= 3 && this->summary_focus_ < page_items)
				{
					this->summary_focus_ -= 3;
				}
				else if (pages > 1 &&
					this->summary_focus_ >= page_items &&
					this->summary_focus_ < item_count - 1)
				{
					if (page_items > 0)
					{
						this->summary_focus_ = (this->summary_focus_ == page_items)
							? (page_items > 3 ? 3u : 0u)
							: (page_items - 1);
					}
					else
					{
						this->summary_focus_ = item_count - 1;
					}
				}
				else if (this->summary_focus_ == item_count - 1)
				{
					if (pages > 1)
					{
						this->summary_focus_ = page_items;
					}
					else if (page_items > 0)
					{
						this->summary_focus_ = page_items - 1;
					}
				}
				else
				{
					this->summary_focus_ = item_count - 1;
				}
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				this->session_->announce_accessibility(this->describe_summary_focus(), false);
				return;
			}
			if (ui.is_pressed(UiNavAction::down))
			{
				if (this->summary_focus_ < 3 && this->summary_focus_ < page_items)
				{
					if (page_items > 3)
					{
						this->summary_focus_ = std::min(this->summary_focus_ + 3, page_items - 1);
					}
					else if (pages > 1)
					{
						this->summary_focus_ = (this->summary_focus_ % 3 == 2)
							? (page_items + 1)
							: page_items;
					}
					else
					{
						this->summary_focus_ = item_count - 1;
					}
				}
				else if (this->summary_focus_ < page_items)
				{
					if (pages > 1)
					{
						this->summary_focus_ = (this->summary_focus_ % 3 == 2)
							? (page_items + 1)
							: page_items;
					}
					else
					{
						this->summary_focus_ = item_count - 1;
					}
				}
				else if (pages > 1 && this->summary_focus_ < item_count - 1)
				{
					this->summary_focus_ = item_count - 1;
				}
				else
				{
					this->summary_focus_ = 0;
				}
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				this->session_->announce_accessibility(this->describe_summary_focus(), false);
				return;
			}
			if (confirm_pressed)
			{
				if (guarding)
				{
					return;
				}
				if (this->summary_focus_ < page_items)
				{
					this->open_inspector(start_idx + this->summary_focus_);
					return;
				}
				const std::size_t btn_i = this->summary_focus_ - page_items;
				if (pages > 1 && btn_i == 0)
				{
					this->summary_focus_ = 0;
					this->step_summary_page(-1);
					return;
				}
				if (pages > 1 && btn_i == 1)
				{
					this->summary_focus_ = 0;
					this->step_summary_page(1);
					return;
				}
				this->session_->stop_rumble();
				this->session_->audio.play_sfx(SfxId::ui_tap);
				erase_runtime_state(this);
				this->context()->pop();
				return;
			}
			if (tap_rel && !guarding)
			{
				if (pages > 1 && contains(offset_rect_y(summary_prev_btn, eh), tap_pos))
				{
					page_delta -= 1;
				}
				else if (pages > 1 && contains(offset_rect_y(summary_next_btn, eh), tap_pos))
				{
					page_delta += 1;
				}
				else
				{
					for (std::size_t slot = 0; slot < page_items; ++slot)
					{
						if (contains(summary_card_rect(slot, page_items), tap_pos))
						{
							this->open_inspector(start_idx + slot);
							return;
						}
					}
				}
			}
			if (page_delta != 0)
			{
				this->step_summary_page(page_delta);
			}
			return;
		}
		}
	}

	void BoosterOpenState::on_window_size_changed(int width, int height)
	{
		this->session_->on_window_size_changed(width, height);
		this->refresh_view();
		this->rewrap_cached_text();
	}

	void BoosterOpenState::draw_equipped_card_back(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		const labrador::RectangleF& rect,
		const PaletteColours& palette) const
	{
		const std::string& back_id = this->session_->save.equipped_card_back_id;
		if (!back_id.empty())
		{
			const world::CosmeticDef* cosmetic = world::find_cosmetic(this->session_->pack, back_id);
			if (cosmetic != nullptr && cosmetic->kind == world::CosmeticKind::card_back)
			{
				if (!cosmetic->art_key.empty() &&
					this->session_->assets.draw_card_back(list, resources, cosmetic->art_key, rect))
				{
					return;
				}
				if (this->session_->assets.draw_card_back(list, resources, cosmetic->id, rect))
				{
					return;
				}
				const bool has_custom_palette =
					!cosmetic->primary_hex.empty() ||
					!cosmetic->secondary_hex.empty() ||
					!cosmetic->accent_hex.empty();
				if (has_custom_palette)
				{
					draw_procedural_card_back(
						list,
						rect,
						parse_cosmetic_hex(cosmetic->primary_hex, palette.panel),
						parse_cosmetic_hex(cosmetic->secondary_hex, palette.bg),
						parse_cosmetic_hex(cosmetic->accent_hex, palette.accent));
					return;
				}
			}
		}
		draw_card_back(list, resources, rect, palette, back_id, &this->session_->assets);
	}

	void BoosterOpenState::draw_sealed(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours palette = this->session_->effective_palette();
		const labrador::Colour theme = this->pack_theme_colour();
		const float bob = this->session_->save.reduce_motion
			? 0.0f
			: std::round(std::sin(this->elapsed_time_ * 2.8f) * 4.0f);
		const labrador::RectangleF pack(
			sealed_pack_rect.x,
			sealed_pack_rect.y + bob,
			sealed_pack_rect.width,
			sealed_pack_rect.height);

		// Soft pedestal shadow under the floating foil pack.
		list.draw_rect(
			labrador::RectangleF(pack.x + 12.0f, sealed_pack_rect.y + sealed_pack_rect.height + 10.0f,
				pack.width - 24.0f, 8.0f),
			labrador::Colour::black.premultiplied(0.45f));

		// Outer accent halo pulse.
		const float glow_a = this->session_->save.reduce_motion
			? 0.18f
			: (0.16f + 0.08f * std::sin(this->elapsed_time_ * 4.2f));
		list.draw_rect(
			labrador::RectangleF(pack.x - 4.0f, pack.y - 4.0f, pack.width + 8.0f, pack.height + 8.0f),
			palette.accent.premultiplied(glow_a));

		// Foil pack shell.
		draw_panel(list, pack, palette.text, theme, 2.5f);

		// Top and bottom serrated crimp edges.
		list.draw_rect(
			labrador::RectangleF(pack.x + 2.0f, pack.y + 2.0f, pack.width - 4.0f, 14.0f),
			palette.accent);
		list.draw_rect(
			labrador::RectangleF(pack.x + 2.0f, pack.y + pack.height - 16.0f, pack.width - 4.0f, 14.0f),
			palette.accent);
		for (float tx = pack.x + 6.0f; tx < pack.x + pack.width - 6.0f; tx += 9.0f)
		{
			list.draw_rect(labrador::RectangleF(tx, pack.y + 2.0f, 3.0f, 9.0f), palette.bg);
			list.draw_rect(
				labrador::RectangleF(tx, pack.y + pack.height - 11.0f, 3.0f, 9.0f),
				palette.bg);
		}

		// Inner crest panel.
		const labrador::RectangleF inner(pack.x + 10.0f, pack.y + 28.0f, pack.width - 20.0f, pack.height - 56.0f);
		draw_panel(list, inner, palette.accent, palette.bg, 1.5f);

		const float cx = inner.x + inner.width * 0.5f;
		const float cy = inner.y + inner.height * 0.44f;
		const std::array<labrador::Vector2F, 4> emblem = {{
			labrador::Vector2F(cx, cy - 30.0f),
			labrador::Vector2F(cx + 28.0f, cy),
			labrador::Vector2F(cx, cy + 30.0f),
			labrador::Vector2F(cx - 28.0f, cy),
		}};
		list.draw_polygon(emblem, theme);
		const std::array<labrador::Vector2F, 4> core = {{
			labrador::Vector2F(cx, cy - 16.0f),
			labrador::Vector2F(cx + 15.0f, cy),
			labrador::Vector2F(cx, cy + 16.0f),
			labrador::Vector2F(cx - 15.0f, cy),
		}};
		list.draw_polygon(core, palette.accent);

		const std::string card_count_label =
			std::to_string(this->result_.pulls.size()) + " CARDS";
		draw_centered_text(
			list, resources, this->session_->mono_font,
			labrador::RectangleF(inner.x, inner.y + inner.height - 28.0f, inner.width, 20.0f),
			card_count_label,
			palette.text);

		// Diagonal animated foil shimmer clipped to the pack rectangle.
		draw_foil_shimmer(
			list, pack, this->elapsed_time_, this->session_->save.reduce_motion, this->foil_tilt_);

		// Prompt text + big button.
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const float text_pulse = this->session_->save.reduce_motion
			? 1.0f
			: (0.72f + 0.28f * std::sin(this->elapsed_time_ * 5.0f));
		draw_centered_text(
			list, resources, this->session_->mono_font,
			labrador::RectangleF(12.0f, 356.0f + eh, 264.0f, 24.0f),
			"TAP TO TEAR OPEN!",
			palette.accent.premultiplied(text_pulse));

		draw_button(
			list, resources, this->session_->mono_font,
			offset_rect_y(tear_btn, eh), "TEAR OPEN", palette,
			true, false, true);
		if (this->session_->last_ui_input().show_focus_ring())
		{
			const float focus_pulse = this->session_->save.reduce_motion ? 0.0f : this->elapsed_time_;
			draw_focus_ring(list, offset_rect_y(tear_btn, eh), palette, focus_pulse);
		}
	}

	void BoosterOpenState::draw_spotlight_card(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		const world::BoosterPull& pull,
		const rules::CardDef* def) const
	{
		const PaletteColours palette = this->session_->effective_palette();
		const bool reduce_motion = this->session_->save.reduce_motion;
		const bool is_foiled = world::is_card_foiled(this->session_->save, pull.card_id);
		const bool is_rare = (pull.rarity == rules::CardRarity::rare);
		const labrador::Colour rar_colour = rarity_colour(pull.rarity, palette);
		const labrador::Colour accent = (def != nullptr)
			? card_accent_colour(*def, palette)
			: rar_colour;
		const labrador::Colour frame_border = is_foiled ? palette.accent : rar_colour;

		const float t = reduce_motion ? 1.0f : std::clamp(this->reveal_anim_, 0.0f, 1.0f);
		const float scale = (t < 1.0f) ? (0.76f + 0.24f * ease_out_back(t)) : 1.0f;
		const float cx = spotlight_rect.x + spotlight_rect.width * 0.5f;
		const float cy = spotlight_rect.y + spotlight_rect.height * 0.5f;
		const float w = spotlight_rect.width * scale;
		const float h = spotlight_rect.height * scale;
		const labrador::RectangleF card(cx - w * 0.5f, cy - h * 0.5f, w, h);

		// Rarity / foil aura halo.
		if (is_foiled || is_rare || pull.rarity == rules::CardRarity::uncommon)
		{
			const float halo_pad = (is_foiled || is_rare) ? 6.0f : 4.0f;
			const float halo_alpha = (is_foiled || is_rare)
				? (reduce_motion
					? 0.34f
					: (0.34f + 0.14f * std::sin(this->elapsed_time_ * 6.0f)))
				: 0.22f;
			list.draw_rect(
				labrador::RectangleF(
					card.x - halo_pad, card.y - halo_pad,
					card.width + halo_pad * 2.0f, card.height + halo_pad * 2.0f),
				frame_border.premultiplied(halo_alpha));
		}

		// During the earliest frames of pop-in, render clean expanding card shell.
		if (t < 0.35f)
		{
			draw_panel(list, card, frame_border, accent, 3.0f);
			if (is_foiled || is_rare)
			{
				draw_foil_shimmer(
					list, card, this->elapsed_time_, reduce_motion, this->foil_tilt_);
			}
			const float flash = 1.0f - (t / 0.35f);
			list.draw_rect(card, labrador::Colour::white.premultiplied(flash * 0.65f));
			return;
		}

		const labrador::FontHandle mono_font = this->session_->mono_font;
		const labrador::FontHandle small_font = this->session_->small_font;
		const labrador::FontHandle eff_small = route_accessible_font(small_font);
		const float cam_scale = list.camera().scale;

		draw_panel(list, spotlight_rect, frame_border, palette.panel, 2.5f);

		if (def == nullptr)
		{
			draw_centered_text(
				list, resources, mono_font, spotlight_rect, pull.card_id, palette.text);
			return;
		}

		// Header strip with card name & inline mana cost.
		const labrador::RectangleF header(
			spotlight_rect.x + 4.0f, spotlight_rect.y + 4.0f, spotlight_rect.width - 8.0f, 22.0f);
		list.draw_rect(header, accent);
		constexpr float title_max_w = 106.0f;
		const float mana_max_w = std::max(0.0f, header.width - (title_max_w + 10.0f));
		const std::string title = truncate_text(resources, eff_small, def->name, title_max_w, cam_scale);
		const float title_y = (eff_small != small_font) ? (header.y + 5.0f) : (header.y + 6.0f);
		draw_ui_text(
			list,
			eff_small,
			title,
			labrador::Vector2F(std::floor(header.x + 5.0f), std::floor(title_y)),
			contrasting_ink(accent));

		if (def->type != rules::CardType::land)
		{
			draw_mana_cost(
				list, resources, small_font,
				header.x + header.width - 4.0f, header.y + header.height * 0.5f,
				def->cost, palette, 4.2f, mana_max_w, def->has_x_cost);
		}
		else
		{
			const std::vector<rules::ManaColor> colors = rules::card_mana_colors(*def);
			float px = header.x + header.width - 9.0f;
			const float min_px = header.x + header.width - 4.0f - mana_max_w + 4.5f;
			for (auto it = colors.rbegin(); it != colors.rend(); ++it)
			{
				if (px < min_px)
				{
					break;
				}
				draw_mana_pip(
					list, resources, small_font,
					labrador::Vector2F(px, header.y + header.height * 0.5f),
					palette.mana_colors[rules::color_index(*it)],
					std::string(1, rules::to_char(*it)),
					4.5f,
					*it);
				px -= 10.5f;
			}
		}

		// Art frame (pack PNG art or tinted fallback).
		const labrador::RectangleF art(
			spotlight_rect.x + 10.0f, spotlight_rect.y + 30.0f, spotlight_rect.width - 20.0f, 84.0f);
		draw_panel(list, art, palette.border, palette.bg, 1.5f);
		const labrador::RectangleF art_inner(art.x + 2.0f, art.y + 2.0f, art.width - 4.0f, art.height - 4.0f);
		if (!this->session_->assets.draw_card_art(list, resources, card_art_key(*def), art_inner))
		{
			list.draw_rect(
				labrador::RectangleF(art.x + 14.0f, art.y + 14.0f, art.width - 28.0f, art.height - 28.0f),
				accent.premultiplied(0.38f));
			draw_centered_text(
				list, resources, mono_font, art, rules::to_string(def->type), accent);
		}

		// Type line + rarity diamond gem.
		const float meta_y = (eff_small != small_font)
			? (spotlight_rect.y + 120.0f)
			: (spotlight_rect.y + 121.0f);
		draw_ui_text(
			list,
			eff_small,
			truncate_text(resources, eff_small, format_spotlight_meta(*def), 112.0f, cam_scale),
			labrador::Vector2F(std::floor(spotlight_rect.x + 10.0f), std::floor(meta_y)),
			palette.accent);
		draw_diamond_gem(
			list,
			labrador::Vector2F(spotlight_rect.x + spotlight_rect.width - 22.0f, spotlight_rect.y + 126.0f),
			4.0f,
			rar_colour);
		draw_ui_text(
			list,
			small_font,
			rarity_short_label(def->rarity),
			labrador::Vector2F(std::floor(spotlight_rect.x + spotlight_rect.width - 15.0f), std::floor(spotlight_rect.y + 121.0f)),
			rar_colour);

		// Keywords & trigger indicator row.
		float rules_y = spotlight_rect.y + 136.0f;
		const char* trg_label = format_card_trigger_badge(*def);
		if (!def->keywords.empty() || trg_label != nullptr)
		{
			const float tag_w = (trg_label != nullptr)
				? std::max(22.0f, measure_ui_text(resources, small_font, trg_label, cam_scale).x + 6.0f)
				: 0.0f;
			const float kw_max_w = std::max(
				0.0f,
				spotlight_rect.width - 20.0f - (trg_label != nullptr ? tag_w + 4.0f : 0.0f));
			draw_keyword_badges(
				list, resources, small_font, spotlight_rect.x + 10.0f, rules_y,
				def->keywords, palette, kw_max_w);
			if (trg_label != nullptr)
			{
				const labrador::RectangleF trg_box(
					spotlight_rect.x + spotlight_rect.width - 10.0f - tag_w, rules_y, tag_w, 9.0f);
				list.draw_rect(trg_box, palette.accent);
				draw_centered_text(
					list, resources, small_font, trg_box, trg_label, contrasting_ink(palette.accent));
			}
			rules_y += 13.0f;
		}

		// Rules box (cached wrap, clipped cleanly).
		const float rules_h = (spotlight_rect.y + 198.0f) - rules_y;
		const labrador::RectangleF rules_box(
			spotlight_rect.x + 10.0f, rules_y, spotlight_rect.width - 20.0f, rules_h);
		draw_panel(list, rules_box, palette.border, palette.panel_alt, 1.0f);
		if (!this->cached_reveal_rules_.empty())
		{
			const std::optional<labrador::RectangleI> prev_clip = list.clip_rect();
			list.set_clip_rect(world_rect_to_clip(
				labrador::RectangleF(rules_box.x + 2.0f, rules_box.y + 2.0f,
					rules_box.width - 4.0f, rules_box.height - 4.0f),
				list.camera(), list.viewport()));
			draw_ui_text(
				list,
				eff_small,
				this->cached_reveal_rules_,
				labrador::Vector2F(std::floor(rules_box.x + 4.0f), std::floor(rules_box.y + 4.0f)),
				palette.text);
			if (prev_clip.has_value())
			{
				list.set_clip_rect(*prev_clip);
			}
			else
			{
				list.clear_clip_rect();
			}
		}

		// Footer: rarity label left, optional FOIL pill, P/T right.
		draw_ui_text(
			list,
			small_font,
			rarity_label(def->rarity),
			labrador::Vector2F(std::floor(spotlight_rect.x + 10.0f), std::floor(spotlight_rect.y + 206.0f)),
			rar_colour);

		if (is_foiled)
		{
			const labrador::RectangleF foil_pill(
				spotlight_rect.x + 68.0f, spotlight_rect.y + 204.0f, 34.0f, 13.0f);
			draw_panel(list, foil_pill, palette.accent, palette.bg, 1.0f);
			draw_centered_text(list, resources, small_font, foil_pill, "FOIL", palette.accent);
		}

		if (def->type == rules::CardType::creature)
		{
			const labrador::RectangleF pt_box(
				spotlight_rect.x + spotlight_rect.width - 54.0f, spotlight_rect.y + 202.0f, 44.0f, 18.0f);
			draw_panel(list, pt_box, accent, palette.bg, 1.5f);
			draw_centered_text(
				list, resources, mono_font, pt_box,
				std::to_string(def->power) + "/" + std::to_string(def->toughness),
				palette.accent);
		}

		// Brief white pop flash settling over the card + foil shimmer on reveals.
		if (is_foiled)
		{
			draw_foil_shimmer(
				list, spotlight_rect, this->elapsed_time_, reduce_motion, this->foil_tilt_);
			if (!reduce_motion)
			{
				draw_foil_shimmer(
					list, spotlight_rect, this->elapsed_time_ + 1.6f, false, this->foil_tilt_);
			}
		}
		else if (is_rare)
		{
			draw_foil_shimmer(
				list, spotlight_rect, this->elapsed_time_, reduce_motion, this->foil_tilt_);
		}
		else if (!reduce_motion && t < 0.92f)
		{
			// Crisp one-shot foil sheen sweeping across newly revealed commons/uncommons.
			draw_foil_shimmer(
				list, spotlight_rect, t * 3.0f, false, this->foil_tilt_);
		}
		if (!reduce_motion && t < 0.72f)
		{
			const float card_flash = (1.0f - (t - 0.35f) / 0.37f) * 0.35f;
			list.draw_rect(spotlight_rect, labrador::Colour::white.premultiplied(card_flash));
		}
	}

	void BoosterOpenState::draw_revealing(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours palette = this->session_->effective_palette();
		const labrador::FontHandle mono_font = this->session_->mono_font;
		const labrador::FontHandle small_font = this->session_->small_font;
		const labrador::FontHandle eff_small = route_accessible_font(small_font);
		const float cam_scale = list.camera().scale;
		const float focus_pulse = this->session_->save.reduce_motion ? 0.0f : this->elapsed_time_;

		if (this->revealed_count_ == 0)
		{
			// Equipped custom card back (sprite or hex-tinted procedural fallback) before first flip.
			const float bob = this->session_->save.reduce_motion
				? 0.0f
				: std::round(std::sin(this->elapsed_time_ * 3.0f) * 3.0f);
			const labrador::RectangleF back(
				spotlight_rect.x, spotlight_rect.y + bob,
				spotlight_rect.width, spotlight_rect.height);
			list.draw_rect(
				labrador::RectangleF(back.x + 4.0f, back.y + 6.0f, back.width, back.height),
				labrador::Colour::black.premultiplied(0.45f));
			this->draw_equipped_card_back(list, resources, back, palette);
			draw_foil_shimmer(
				list, back, this->elapsed_time_ * 0.7f, this->session_->save.reduce_motion, this->foil_tilt_);

			draw_centered_text(
				list, resources, mono_font, reveal_pill_rect,
				"TAP TO REVEAL!", palette.accent);
		}
		else
		{
			const std::size_t idx = this->revealed_count_ - 1;
			const world::BoosterPull& pull = this->result_.pulls[idx];
			const rules::CardDef* def = this->find_pull_card(idx);
			this->draw_spotlight_card(list, resources, pull, def);

			// NEW! gold pill / duplicate refund pill / owned indicator.
			if (pull.is_new)
			{
				draw_panel(list, reveal_pill_rect, palette.text, palette.accent, 1.5f);
				draw_centered_text(
					list, resources, mono_font, reveal_pill_rect,
					"NEW!", contrasting_ink(palette.accent));
			}
			else if (pull.converted_to_currency)
			{
				std::string refund_text = "+" + std::to_string(pull.refund_currency) +
					" " + this->session_->pack.currency_name;
				if (pull.refund_shards > 0)
				{
					refund_text += " +" + std::to_string(pull.refund_shards) + " Shards";
				}
				draw_panel(list, reveal_pill_rect, palette.text, palette.success, 1.5f);
				draw_centered_text(
					list, resources, eff_small, reveal_pill_rect,
					truncate_text(resources, eff_small, refund_text, reveal_pill_rect.width - 10.0f, cam_scale),
					contrasting_ink(palette.success));
			}
			else
			{
				draw_panel(list, reveal_pill_rect, palette.border, palette.panel_alt, 1.0f);
				draw_centered_text(
					list, resources, eff_small, reveal_pill_rect,
					truncate_text(resources, eff_small, "+1 TO COLLECTION", reveal_pill_rect.width - 8.0f, cam_scale),
					palette.text_muted);
			}

			draw_centered_text(
				list, resources, eff_small,
				labrador::RectangleF(12.0f, 338.0f, 264.0f, 16.0f),
				"Tap card to inspect", palette.text_muted);
		}

		// Mini card progress strip.
		const std::size_t strip_start = this->mini_strip_start();
		const std::size_t strip_count = this->mini_strip_count();
		if (strip_start > 0)
		{
			draw_centered_text(
				list, resources, small_font,
				labrador::RectangleF(2.0f, 362.0f, 14.0f, 46.0f),
				"<", palette.text_muted);
		}
		if (strip_start + strip_count < this->result_.pulls.size())
		{
			draw_centered_text(
				list, resources, small_font,
				labrador::RectangleF(logical_width - 16.0f, 362.0f, 14.0f, 46.0f),
				">", palette.text_muted);
		}
		for (std::size_t i = 0; i < strip_count; ++i)
		{
			const std::size_t pull_idx = strip_start + i;
			const labrador::RectangleF slot_rect = mini_slot_rect(i, strip_count);
			if (pull_idx >= this->revealed_count_)
			{
				this->draw_equipped_card_back(list, resources, slot_rect, palette);
			}
			else
			{
				const world::BoosterPull& pull = this->result_.pulls[pull_idx];
				const rules::CardDef* def = this->find_pull_card(pull_idx);
				const bool current = (pull_idx + 1 == this->revealed_count_);
				const bool slot_foiled = world::is_card_foiled(this->session_->save, pull.card_id);
				const labrador::Colour rar = rarity_colour(pull.rarity, palette);
				const labrador::Colour strip_accent = (def != nullptr)
					? card_accent_colour(*def, palette)
					: rar;

				draw_panel(
					list, slot_rect,
					(current || slot_foiled) ? palette.accent : rar,
					palette.panel,
					current ? 2.0f : 1.5f);
				list.draw_rect(
					labrador::RectangleF(slot_rect.x + 2.0f, slot_rect.y + 2.0f, slot_rect.width - 4.0f, 7.0f),
					strip_accent);
				draw_diamond_gem(
					list,
					labrador::Vector2F(slot_rect.x + slot_rect.width * 0.5f, slot_rect.y + 22.0f),
					4.0f,
					rar);
				const char* tag = pull.is_new ? "NEW" : (pull.converted_to_currency ? "+$" : "");
				if (tag[0] != '\0')
				{
					draw_centered_text(
						list, resources, small_font,
						labrador::RectangleF(slot_rect.x, slot_rect.y + 30.0f, slot_rect.width, 13.0f),
						tag,
						pull.is_new ? palette.accent : palette.success);
				}
				if (slot_foiled || pull.rarity == rules::CardRarity::rare)
				{
					draw_foil_shimmer(
						list, slot_rect,
						this->elapsed_time_ + static_cast<float>(i) * 0.35f,
						this->session_->save.reduce_motion,
						this->foil_tilt_);
				}
			}
		}

		// Bottom action buttons.
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const bool all_revealed = this->revealed_count_ >= this->result_.pulls.size();
		if (all_revealed)
		{
			draw_button(
				list, resources, mono_font,
				offset_rect_y(view_summary_btn, eh), "VIEW SUMMARY", palette,
				true, false, true);
			if (this->session_->last_ui_input().show_focus_ring())
			{
				draw_focus_ring(list, offset_rect_y(view_summary_btn, eh), palette, focus_pulse);
			}
		}
		else
		{
			draw_button(
				list, resources, mono_font,
				offset_rect_y(reveal_next_btn, eh), "NEXT", palette,
				true, false, true);
			draw_button(
				list, resources, mono_font,
				offset_rect_y(reveal_all_btn, eh), "REVEAL ALL", palette,
				true, false, false);
			if (this->session_->last_ui_input().show_focus_ring())
			{
				draw_focus_ring(
					list,
					offset_rect_y(this->reveal_focus_ == 1 ? reveal_all_btn : reveal_next_btn, eh),
					palette,
					focus_pulse);
			}
		}
	}

	void BoosterOpenState::draw_summary(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours palette = this->session_->effective_palette();
		const labrador::FontHandle mono_font = this->session_->mono_font;
		const labrador::FontHandle small_font = this->session_->small_font;
		const labrador::FontHandle eff_small = route_accessible_font(small_font);
		const float cam_scale = list.camera().scale;
		const float focus_pulse = this->session_->save.reduce_motion ? 0.0f : this->elapsed_time_;

		if (this->result_.pulls.empty())
		{
			const labrador::RectangleF empty_rect(24.0f, 156.0f, 240.0f, 80.0f);
			draw_panel(list, empty_rect, palette.border, palette.panel, 1.5f);
			draw_centered_text(
				list, resources, mono_font, empty_rect, "No cards in pack.", palette.text_muted);
		}
		else
		{
			const std::size_t pages = this->summary_page_count();
			const std::size_t safe_page = std::min(this->summary_page_, pages - 1);
			const std::size_t start_idx = safe_page * summary_cards_per_page;
			const std::size_t page_items = std::min(
				summary_cards_per_page,
				this->result_.pulls.size() - start_idx);

			for (std::size_t slot = 0; slot < page_items; ++slot)
			{
				const std::size_t pull_idx = start_idx + slot;
				const world::BoosterPull& pull = this->result_.pulls[pull_idx];
				const rules::CardDef* def = this->find_pull_card(pull_idx);
				const bool is_foiled = world::is_card_foiled(this->session_->save, pull.card_id);
				const labrador::RectangleF card = summary_card_rect(slot, page_items);

				if (def != nullptr)
				{
					const float card_anim = this->elapsed_time_ + static_cast<float>(slot) * 0.45f;
					draw_hand_card_tile(
						list, resources, small_font, card, *def, palette,
						pull.rarity == rules::CardRarity::uncommon,
						pull.rarity == rules::CardRarity::rare || is_foiled,
						&this->session_->assets,
						is_foiled,
						card_anim,
						this->session_->save.reduce_motion,
						this->foil_tilt_);
					if (pull.rarity == rules::CardRarity::rare && !is_foiled)
					{
						draw_foil_shimmer(list, card,
							card_anim,
							this->session_->save.reduce_motion,
							this->foil_tilt_);
					}
				}
				else
				{
					draw_panel(list, card, rarity_colour(pull.rarity, palette), palette.panel, 1.5f);
					draw_centered_text(list, resources, small_font, card, pull.card_id, palette.text);
				}

				// NEW! / refund pill under each summary tile.
				const labrador::RectangleF pill(card.x, card.y + card.height + 3.0f, card.width, 15.0f);
				if (pull.is_new)
				{
					list.draw_rect(pill, palette.accent);
					draw_centered_text(
						list, resources, small_font, pill, "NEW!", contrasting_ink(palette.accent));
				}
				else if (pull.converted_to_currency)
				{
					const std::string refund_text = pull.refund_shards > 0
						? ("+" + std::to_string(pull.refund_currency) + "/+" + std::to_string(pull.refund_shards) + "S")
						: ("+" + std::to_string(pull.refund_currency) + " " + this->session_->pack.currency_name);
					list.draw_rect(pill, palette.success);
					draw_centered_text(
						list, resources, small_font, pill,
						truncate_text(resources, small_font, refund_text, pill.width - 4.0f),
						contrasting_ink(palette.success));
				}
				else
				{
					list.draw_rect(pill, palette.panel_alt);
					draw_centered_text(
						list, resources, small_font, pill, "OWNED", palette.text_muted);
				}
			}

			if (pages > 1)
			{
				const float eh = std::max(0.0f, this->view_height_ - logical_height);
				draw_button(list, resources, mono_font, offset_rect_y(summary_prev_btn, eh), "<", palette, true);
				draw_centered_text(
					list, resources, mono_font, offset_rect_y(summary_page_rect, eh),
					std::to_string(safe_page + 1) + " / " + std::to_string(pages),
					palette.text);
				draw_button(list, resources, mono_font, offset_rect_y(summary_next_btn, eh), ">", palette, true);
			}
		}

		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		if (this->result_.total_refund > 0 || this->result_.total_refund_shards > 0)
		{
			const labrador::RectangleF r_banner = offset_rect_y(refund_banner_rect, eh);
			draw_panel(list, r_banner, palette.success, palette.panel_alt, 1.5f);
			std::string refund_line;
			if (this->result_.total_refund > 0 && this->result_.total_refund_shards > 0)
			{
				refund_line = "Refund: +" + std::to_string(this->result_.total_refund) +
					" " + this->session_->pack.currency_name +
					" +" + std::to_string(this->result_.total_refund_shards) + " Shards";
			}
			else if (this->result_.total_refund > 0)
			{
				refund_line = "Duplicates refunded: +" + std::to_string(this->result_.total_refund) +
					" " + this->session_->pack.currency_name;
			}
			else
			{
				refund_line = "Duplicates refunded: +" + std::to_string(this->result_.total_refund_shards) +
					" Shards";
			}
			draw_centered_text(
				list, resources, eff_small, r_banner,
				truncate_text(resources, eff_small, refund_line, r_banner.width - 12.0f, cam_scale),
				palette.success);
		}

		if (!this->result_.pulls.empty())
		{
			draw_centered_text(
				list, resources, eff_small,
				labrador::RectangleF(12.0f, 368.0f + eh, 264.0f, 16.0f),
				"Tap any card to inspect", palette.text_muted);
		}

		draw_button(
			list, resources, mono_font,
			offset_rect_y(done_btn, eh), "DONE", palette,
			true, false, true);

		if (this->session_->last_ui_input().show_focus_ring() && !this->inspected_index_.has_value())
		{
			const std::size_t pages = this->summary_page_count();
			const std::size_t safe_page = std::min(this->summary_page_, pages - 1);
			const std::size_t start_idx = safe_page * summary_cards_per_page;
			const std::size_t page_items = (this->result_.pulls.size() > start_idx)
				? std::min(summary_cards_per_page, this->result_.pulls.size() - start_idx)
				: 0;
			labrador::RectangleF target = offset_rect_y(done_btn, eh);
			if (this->summary_focus_ < page_items)
			{
				target = summary_card_rect(this->summary_focus_, page_items);
			}
			else if (pages > 1)
			{
				const std::size_t btn_i = this->summary_focus_ - page_items;
				if (btn_i == 0) target = offset_rect_y(summary_prev_btn, eh);
				else if (btn_i == 1) target = offset_rect_y(summary_next_btn, eh);
			}
			draw_focus_ring(list, target, palette, focus_pulse);
		}
	}

	void BoosterOpenState::draw_particles(labrador::DrawList& list) const
	{
		if (this->session_->save.reduce_motion)
		{
			return;
		}
		for (const SparkParticle& p : this->particles_)
		{
			const float alpha = std::clamp(p.life / p.max_life, 0.0f, 1.0f);
			const float half = p.size * 0.5f;
			list.draw_rect(
				labrador::RectangleF(p.x - half, p.y - half, p.size, p.size),
				p.colour.premultiplied(alpha));
		}
	}

	void BoosterOpenState::draw(labrador::Renderer& renderer) const
	{
		renderer.set_view_count(1);
		labrador::DrawList list = renderer.view(0);
		if (!list.valid())
		{
			return;
		}

		const labrador::RenderResources& resources = *this->session_->app->render_resources();
		const PaletteColours palette = this->session_->effective_palette();
		const labrador::FontHandle title_font = this->session_->title_font;
		const labrador::FontHandle mono_font = this->session_->mono_font;
		const labrador::FontHandle small_font = this->session_->small_font;
		const labrador::FontHandle eff_small = route_accessible_font(small_font);
		const float cam_scale = this->camera_.scale;

		list.set_viewport(this->viewport_);
		list.set_camera(this->camera_);
		list.set_filter(labrador::TextureFilter::point);

		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
			palette.bg);

		// Header panel.
		draw_panel(list, header_rect, palette.border, palette.panel, 2.0f);
		draw_centered_text(
			list, resources, mono_font,
			labrador::RectangleF(header_rect.x + 6.0f, header_rect.y + 4.0f, header_rect.width - 12.0f, 20.0f),
			truncate_text(resources, mono_font, this->result_.booster_name, header_rect.width - 16.0f),
			palette.accent);

		std::string subline;
		if (this->stage_ == Stage::sealed)
		{
			subline = "SEALED BOOSTER PACK";
		}
		else if (this->stage_ == Stage::revealing)
		{
			subline = std::to_string(this->revealed_count_) + " / " +
				std::to_string(this->result_.pulls.size());
		}
		else
		{
			std::size_t new_count = 0;
			for (const world::BoosterPull& pull : this->result_.pulls)
			{
				if (pull.is_new)
				{
					++new_count;
				}
			}
			subline = "PACK SUMMARY (" + std::to_string(this->result_.pulls.size()) + " CARDS";
			if (new_count > 0)
			{
				subline += ", " + std::to_string(new_count) + " NEW";
			}
			subline += ")";
		}
		draw_centered_text(
			list, resources, eff_small,
			labrador::RectangleF(header_rect.x + 6.0f, header_rect.y + 26.0f, header_rect.width - 12.0f, 16.0f),
			truncate_text(resources, eff_small, subline, header_rect.width - 12.0f, cam_scale),
			this->stage_ == Stage::revealing ? palette.text : palette.text_muted);

		switch (this->stage_)
		{
		case Stage::sealed:
			this->draw_sealed(list, resources);
			break;
		case Stage::revealing:
			this->draw_revealing(list, resources);
			break;
		case Stage::summary:
			this->draw_summary(list, resources);
			break;
		}

		this->draw_particles(list);

		if (!this->session_->save.reduce_motion && this->flash_alpha_ > 0.01f)
		{
			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				this->flash_colour_.premultiplied(this->flash_alpha_));
		}

		if (this->inspected_index_.has_value())
		{
			if (const rules::CardDef* def = this->find_pull_card(*this->inspected_index_))
			{
				const bool is_foiled = world::is_card_foiled(this->session_->save, def->id);
				const BoosterRuntimeState* rt = find_runtime_state(this);
				const float inspector_scroll = (rt != nullptr) ? rt->inspector_scroll : 0.0f;
				draw_card_inspector_overlay(
					list,
					resources,
					title_font,
					mono_font,
					small_font,
					*def,
					nullptr,
					this->inspected_rules_,
					this->inspected_flavor_,
					palette,
					true,
					"Tap anywhere / Esc to close",
					&this->session_->assets,
					{},
					nullptr,
					nullptr,
					{},
					this->view_height_,
					inspector_scroll,
					true,
					is_foiled,
					this->elapsed_time_,
					this->session_->save.reduce_motion,
					this->foil_tilt_);
			}
		}

		this->session_->draw_status_banner(list, resources, this->view_height_);
	}
}
