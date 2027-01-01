#include "game/game_session.h"

#include "engine/app/content_root.h"
#include "engine/app/motion_preference.h"
#include "engine/input/keyboard.h"
#include "engine/input/mouse.h"
#include "engine/input/touch.h"
#include "engine/render/render_resources.h"
#include "game/card_renderer.h"
#include "game/diagnostics_log.h"
#include "game/platform_transfer.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <exception>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#if defined(__EMSCRIPTEN__)
#include <emscripten/em_js.h>
#include <emscripten/emscripten.h>

namespace
{
	std::atomic<bool> g_web_focus_muted{ false };
}

extern "C" EMSCRIPTEN_KEEPALIVE void manaclub_set_focus_muted(int muted)
{
	g_web_focus_muted.store(muted != 0, std::memory_order_relaxed);
}

EM_JS(void, manaclub_sync_web_bg, (int r, int g, int b), {
	const hex = "#" + [r, g, b].map((c) =>
		Math.max(0, Math.min(255, c | 0)).toString(16).padStart(2, "0")
	).join("");
	const sheets = document.styleSheets;
	for (let i = 0; i < sheets.length; i += 1) {
		let rules = null;
		try {
			rules = sheets[i].cssRules;
		} catch (err) {
			continue;
		}
		if (!rules) {
			continue;
		}
		let updated = false;
		for (let j = 0; j < rules.length; j += 1) {
			const rule = rules[j];
			if (rule.selectorText === ":root" && rule.style &&
				rule.style.getPropertyValue("--mc-bg").trim()) {
				rule.style.setProperty("--mc-bg", hex);
				updated = true;
				break;
			}
		}
		if (updated) {
			break;
		}
	}
	const meta = document.querySelector('meta[name="theme-color"]');
	if (meta) {
		meta.setAttribute("content", hex);
	}
});
#endif

namespace manaclub::game
{
	namespace
	{
		std::string g_startup_extra_packs_dir;

#if !defined(__EMSCRIPTEN__)
		constexpr float desktop_prefs_flush_delay_sec = 0.30f;
#endif
		constexpr auto aria_polite_throttle = std::chrono::milliseconds(180);
		constexpr auto aria_assertive_throttle = std::chrono::milliseconds(120);
		constexpr std::size_t max_aria_announcement_bytes = 1024u;

		bool is_stripped_accessibility_cp(std::uint32_t cp) noexcept
		{
			if (cp <= 0x20u || (cp >= 0x7Fu && cp <= 0x9Fu))
			{
				return true;
			}
			if (cp == 0x061Cu || cp == 0x200Eu || cp == 0x200Fu)
			{
				return true;
			}
			return (cp >= 0x202Au && cp <= 0x202Eu) ||
				(cp >= 0x2066u && cp <= 0x2069u);
		}

		std::string normalize_accessibility_text(std::string_view text)
		{
			std::string cleaned;
			cleaned.reserve(text.size() < max_aria_announcement_bytes
				? text.size()
				: max_aria_announcement_bytes);
			std::size_t i = 0u;
			while (i < text.size())
			{
				const unsigned char lead = static_cast<unsigned char>(text[i]);
				std::size_t seq_len = 0u;
				std::uint32_t cp = 0u;
				if (lead < 0x80u)
				{
					seq_len = 1u;
					cp = lead;
				}
				else if ((lead & 0xE0u) == 0xC0u && i + 1u < text.size())
				{
					const unsigned char b1 = static_cast<unsigned char>(text[i + 1u]);
					if ((b1 & 0xC0u) == 0x80u)
					{
						const std::uint32_t v =
							((static_cast<std::uint32_t>(lead & 0x1Fu) << 6u) |
							 static_cast<std::uint32_t>(b1 & 0x3Fu));
						if (v >= 0x80u)
						{
							seq_len = 2u;
							cp = v;
						}
					}
				}
				else if ((lead & 0xF0u) == 0xE0u && i + 2u < text.size())
				{
					const unsigned char b1 = static_cast<unsigned char>(text[i + 1u]);
					const unsigned char b2 = static_cast<unsigned char>(text[i + 2u]);
					if ((b1 & 0xC0u) == 0x80u && (b2 & 0xC0u) == 0x80u)
					{
						const std::uint32_t v =
							((static_cast<std::uint32_t>(lead & 0x0Fu) << 12u) |
							 (static_cast<std::uint32_t>(b1 & 0x3Fu) << 6u) |
							 static_cast<std::uint32_t>(b2 & 0x3Fu));
						if (v >= 0x800u && !(v >= 0xD800u && v <= 0xDFFFu))
						{
							seq_len = 3u;
							cp = v;
						}
					}
				}
				else if ((lead & 0xF8u) == 0xF0u && i + 3u < text.size())
				{
					const unsigned char b1 = static_cast<unsigned char>(text[i + 1u]);
					const unsigned char b2 = static_cast<unsigned char>(text[i + 2u]);
					const unsigned char b3 = static_cast<unsigned char>(text[i + 3u]);
					if ((b1 & 0xC0u) == 0x80u && (b2 & 0xC0u) == 0x80u && (b3 & 0xC0u) == 0x80u)
					{
						const std::uint32_t v =
							((static_cast<std::uint32_t>(lead & 0x07u) << 18u) |
							 (static_cast<std::uint32_t>(b1 & 0x3Fu) << 12u) |
							 (static_cast<std::uint32_t>(b2 & 0x3Fu) << 6u) |
							 static_cast<std::uint32_t>(b3 & 0x3Fu));
						if (v >= 0x10000u && v <= 0x10FFFFu)
						{
							seq_len = 4u;
							cp = v;
						}
					}
				}
				if (seq_len == 0u)
				{
					++i;
					continue;
				}
				if (is_stripped_accessibility_cp(cp))
				{
					if (!cleaned.empty() && cleaned.back() != ' ')
					{
						if (cleaned.size() >= max_aria_announcement_bytes)
						{
							break;
						}
						cleaned.push_back(' ');
					}
					i += seq_len;
					continue;
				}
				if (cleaned.size() + seq_len > max_aria_announcement_bytes)
				{
					break;
				}
				cleaned.append(text.data() + i, seq_len);
				i += seq_len;
			}
			while (!cleaned.empty() && cleaned.back() == ' ')
			{
				cleaned.pop_back();
			}
			return cleaned;
		}

		void sync_clear_colour(
			labrador::Application& app,
			const PaletteColours& palette)
		{
			if (app.renderer() != nullptr)
			{
				app.renderer()->set_clear_colour(palette.bg);
			}
#if defined(__EMSCRIPTEN__)
			manaclub_sync_web_bg(
				static_cast<int>(std::lround(std::clamp(palette.bg.r, 0.0f, 1.0f) * 255.0f)),
				static_cast<int>(std::lround(std::clamp(palette.bg.g, 0.0f, 1.0f) * 255.0f)),
				static_cast<int>(std::lround(std::clamp(palette.bg.b, 0.0f, 1.0f) * 255.0f)));
#endif
		}

		labrador::Vector2F unwarp_post_fx_pointer(
			const labrador::Vector2F& screen_px,
			const void* ctx) noexcept
		{
			if (ctx == nullptr)
			{
				return screen_px;
			}
			return static_cast<const PostFxController*>(ctx)->unwarp_screen_point(screen_px);
		}

		std::string_view card_frame_style_prefix(CardFrameStyle style) noexcept
		{
			switch (style)
			{
			case CardFrameStyle::compact_tile: return "compact";
			case CardFrameStyle::hand_tile: return "hand";
			case CardFrameStyle::inspector: return "inspector";
			}
			return "hand";
		}

		std::string_view card_type_frame_name(rules::CardType type) noexcept
		{
			switch (type)
			{
			case rules::CardType::land: return "land";
			case rules::CardType::creature: return "creature";
			case rules::CardType::sorcery: return "sorcery";
			case rules::CardType::instant: return "instant";
			case rules::CardType::artifact: return "artifact";
			case rules::CardType::enchantment: return "enchantment";
			}
			return "creature";
		}

		char mana_color_lower(rules::ManaColor color) noexcept
		{
			switch (color)
			{
			case rules::ManaColor::white: return 'w';
			case rules::ManaColor::blue: return 'u';
			case rules::ManaColor::black: return 'b';
			case rules::ManaColor::red: return 'r';
			case rules::ManaColor::green: return 'g';
			}
			return 'c';
		}

		bool draw_pack_card_back_hook(
			labrador::DrawList& list,
			const labrador::RenderResources& resources,
			const labrador::RectangleF& dst,
			std::string_view card_back_id,
			const void* ctx)
		{
			if (ctx == nullptr)
			{
				return false;
			}
			const auto* session = static_cast<const GameSession*>(ctx);
			const std::string_view requested =
				card_back_id.empty()
					? std::string_view(session->model.save.equipped_card_back_id)
					: card_back_id;

			if (!requested.empty())
			{
				if (const world::CosmeticDef* cosmetic =
						world::find_cosmetic(session->model.pack, requested);
					cosmetic != nullptr && cosmetic->kind == world::CosmeticKind::card_back)
				{
					if (!cosmetic->art_key.empty() &&
						session->assets.draw_card_back(list, resources, cosmetic->art_key, dst))
					{
						return true;
					}
					if (cosmetic->id != cosmetic->art_key &&
						session->assets.draw_card_back(list, resources, cosmetic->id, dst))
					{
						return true;
					}
					if (!cosmetic->primary_hex.empty() ||
						!cosmetic->secondary_hex.empty() ||
						!cosmetic->accent_hex.empty())
					{
						const PaletteColours pal = session->effective_palette();
						const labrador::Colour primary =
							colour_from_hex_or(cosmetic->primary_hex, pal.panel);
						const labrador::Colour secondary =
							colour_from_hex_or(cosmetic->secondary_hex, pal.bg);
						const labrador::Colour accent =
							colour_from_hex_or(cosmetic->accent_hex, pal.accent);
						draw_panel(list, dst, accent, primary, 1.5f);
						const float inset = std::max(2.0f, std::min(dst.width, dst.height) * 0.12f);
						if (dst.width > inset * 2.0f + 2.0f && dst.height > inset * 2.0f + 2.0f)
						{
							const labrador::RectangleF inner(
								dst.x + inset,
								dst.y + inset,
								dst.width - inset * 2.0f,
								dst.height - inset * 2.0f);
							draw_panel(list, inner, accent, secondary, 1.0f);
							const float cx = inner.x + inner.width * 0.5f;
							const float cy = inner.y + inner.height * 0.5f;
							const float rx = std::max(2.0f, inner.width * 0.30f);
							const float ry = std::max(2.0f, inner.height * 0.28f);
							const std::array<labrador::Vector2F, 4> diamond = {{
								{ cx, cy - ry }, { cx + rx, cy }, { cx, cy + ry }, { cx - rx, cy },
							}};
							list.draw_polygon(diamond, accent);
							if (rx >= 3.0f && ry >= 3.0f)
							{
								const std::array<labrador::Vector2F, 4> core = {{
									{ cx, cy - ry * 0.5f },
									{ cx + rx * 0.5f, cy },
									{ cx, cy + ry * 0.5f },
									{ cx - rx * 0.5f, cy },
								}};
								list.draw_polygon(core, primary);
							}
						}
						return true;
					}
				}
				if (session->assets.draw_card_back(list, resources, requested, dst))
				{
					return true;
				}
			}
			if (requested != "default" &&
				session->assets.draw_card_back(list, resources, "default", dst))
			{
				return true;
			}
			return false;
		}

		bool draw_pack_card_frame_hook(
			labrador::DrawList& list,
			const labrador::RenderResources& resources,
			const labrador::RectangleF& dst,
			const rules::CardDef& def,
			CardFrameStyle style,
			const labrador::Colour&,
			const labrador::Colour&,
			const void* ctx)
		{
			if (ctx == nullptr)
			{
				return false;
			}
			const auto* session = static_cast<const GameSession*>(ctx);
			const std::string_view style_name = card_frame_style_prefix(style);
			const std::string_view type_name = card_type_frame_name(def.type);

			std::string candidate;
			if (def.color.has_value())
			{
				const char color_ch = mana_color_lower(*def.color);
				candidate = std::string(style_name) + "_" + color_ch;
				if (session->assets.draw_card_frame(list, resources, candidate, dst))
				{
					return true;
				}
			}
			candidate = std::string(style_name) + "_" + std::string(type_name);
			if (session->assets.draw_card_frame(list, resources, candidate, dst))
			{
				return true;
			}
			if (session->assets.draw_card_frame(list, resources, style_name, dst))
			{
				return true;
			}
			if (def.color.has_value())
			{
				const char color_ch = mana_color_lower(*def.color);
				candidate = std::string(type_name) + "_" + color_ch;
				if (session->assets.draw_card_frame(list, resources, candidate, dst))
				{
					return true;
				}
			}
			if (session->assets.draw_card_frame(list, resources, type_name, dst))
			{
				return true;
			}
			if (def.color.has_value())
			{
				const char color_ch = mana_color_lower(*def.color);
				if (session->assets.draw_card_frame(
					list, resources, std::string_view(&color_ch, 1), dst))
				{
					return true;
				}
			}
			return session->assets.draw_card_frame(list, resources, "default", dst);
		}

		std::uint64_t splitmix64(std::uint64_t x) noexcept
		{
			x += 0x9E3779B97F4A7C15ULL;
			x = (x ^ (x >> 30U)) * 0xBF58476D1CE4E5B9ULL;
			x = (x ^ (x >> 27U)) * 0x94D049BB133111EBULL;
			return x ^ (x >> 31U);
		}

		std::uint64_t sample_startup_entropy_seed() noexcept
		{
			std::uint64_t seed = 0xD1B54A32D192ED03ULL;
			const auto now_sys = std::chrono::system_clock::now().time_since_epoch();
			const auto now_steady = std::chrono::steady_clock::now().time_since_epoch();
			seed ^= splitmix64(static_cast<std::uint64_t>(
				std::chrono::duration_cast<std::chrono::nanoseconds>(now_sys).count()));
			seed ^= splitmix64(static_cast<std::uint64_t>(
				std::chrono::duration_cast<std::chrono::nanoseconds>(now_steady).count()) +
				0x9E3779B97F4A7C15ULL);
			try
			{
				std::random_device rd;
				const std::uint64_t r0 = static_cast<std::uint64_t>(rd());
				const std::uint64_t r1 = static_cast<std::uint64_t>(rd());
				seed ^= splitmix64((r0 << 32U) ^ r1);
			}
			catch (...)
			{
				// Fall back to clock-based entropy if random_device is unavailable.
			}
			seed = splitmix64(seed);
			return (seed != 0ULL) ? seed : 1001ULL;
		}

#if !defined(__EMSCRIPTEN__)
		bool detect_user_gesture(const labrador::Application& app) noexcept
		{
			if (const labrador::Keyboard* keyboard = app.keyboard(); keyboard != nullptr)
			{
				for (int i = static_cast<int>(labrador::Key::a);
					i < static_cast<int>(labrador::Key::count); ++i)
				{
					const auto key = static_cast<labrador::Key>(i);
					if (key == labrador::Key::escape)
					{
						continue;
					}
					if (keyboard->pressed(key))
					{
						return true;
					}
				}
			}

			if (const labrador::Mouse* mouse = app.mouse(); mouse != nullptr)
			{
				constexpr std::array<labrador::MouseButton, 5> buttons = {
					labrador::MouseButton::left,
					labrador::MouseButton::right,
					labrador::MouseButton::middle,
					labrador::MouseButton::x1,
					labrador::MouseButton::x2,
				};
				for (const labrador::MouseButton btn : buttons)
				{
					if (mouse->pressed(btn))
					{
						return true;
					}
				}
			}

			if (const labrador::Touch* touch = app.touch(); touch != nullptr)
			{
				for (const labrador::TouchPoint& pt : touch->points())
				{
					if (touch->pressed(pt.id))
					{
						return true;
					}
				}
			}

			return false;
		}
#endif
	}

	void set_startup_extra_packs_dir(std::string dir)
	{
		g_startup_extra_packs_dir = std::move(dir);
	}

	const std::string& startup_extra_packs_dir() noexcept
	{
		return g_startup_extra_packs_dir;
	}

	GameSession::~GameSession()
	{
		if (this->desktop_prefs_dirty_ && this->enable_saves)
		{
			this->flush_desktop_prefs();
		}
		const CardVisualHooks& hooks = card_visual_hooks();
		if (hooks.card_back_ctx == this || hooks.card_frame_ctx == this)
		{
			set_card_visual_hooks(CardVisualHooks{});
		}
		if (this->initialized)
		{
			set_pointer_unwarp(nullptr, nullptr);
		}
	}

	void GameSession::init(labrador::Application* app_ptr, bool saves_enabled)
	{
		if (this->initialized)
		{
			return;
		}
		if (app_ptr == nullptr)
		{
			throw std::invalid_argument("GameSession::init requires a non-null Application.");
		}

		this->app = app_ptr;

		labrador::RenderResources* resources = this->app->render_resources();
		this->title_font = resources->resolve_sprite_font("ui_title");
		this->mono_font = resources->resolve_sprite_font("ui_mono");
		this->small_font = resources->resolve_sprite_font("ui_small");

		const labrador::FontHandle ui_24 = resources->resolve_sprite_font("ui_24");
		const labrador::FontHandle ui_27 = resources->resolve_sprite_font("ui_27");
		const labrador::FontHandle ui_36 = resources->resolve_sprite_font("ui_36");
		const labrador::FontHandle ui_48 = resources->resolve_sprite_font("ui_48");
		const labrador::FontHandle ui_54 = resources->resolve_sprite_font("ui_54");
		const labrador::FontHandle ui_72 = resources->resolve_sprite_font("ui_72");
		set_ui_font_scale_map(UiFontScaleMap{
			{ this->small_font, this->title_font, ui_27, ui_36 },
			{ this->mono_font, ui_24, ui_36, ui_48 },
			{ this->title_font, ui_36, ui_54, ui_72 },
		});

		std::string prefs_warning;
#if !defined(__EMSCRIPTEN__)
		if (saves_enabled)
		{
			this->desktop_prefs_ = load_desktop_prefs(&prefs_warning);
		}
		else
		{
			this->desktop_prefs_ = DesktopPrefs{};
		}
#else
		this->desktop_prefs_ = DesktopPrefs{};
#endif
		this->desktop_prefs_dirty_ = false;
		this->desktop_prefs_flush_timer_ = 0.0f;

		if (this->model.extra_packs_dir.empty() && !g_startup_extra_packs_dir.empty())
		{
			this->model.extra_packs_dir = g_startup_extra_packs_dir;
		}
		this->model.persist_active_pack = saves_enabled;
		this->model.init(
			labrador::executable_directory(),
			saves_enabled,
			labrador::prefers_reduced_motion());
		if (saves_enabled)
		{
			this->model.next_seed = sample_startup_entropy_seed();
		}
		set_diagnostics_active_pack(this->model.active_pack_id);
		if (!prefs_warning.empty())
		{
			this->model.append_warning(std::move(prefs_warning));
		}

		this->apply_accessibility_settings();
		this->assets.load(*this->app, this->model.pack_dir, this->model.pack);
		this->register_card_visual_hooks();
		this->audio.init(this->app->audio_device(), this->app->audio_resources());
		this->bind_pack_audio();
		this->apply_audio_settings();
		this->post_fx.reset();
		set_pointer_unwarp(&unwarp_post_fx_pointer, &this->post_fx);
		this->sync_post_fx();

		this->initialized = true;
	}

	void GameSession::set_extra_packs_dir(std::string dir)
	{
		this->model.extra_packs_dir = std::move(dir);
	}

	void GameSession::refresh_available_packs()
	{
		this->model.refresh_available_packs();
	}

	void GameSession::refresh_resume_availability() noexcept
	{
		this->model.refresh_resume_availability();
	}

	void GameSession::switch_pack(const std::string& pack_id)
	{
		if (!this->initialized || this->app == nullptr)
		{
			return;
		}
		if (pack_id == this->model.active_pack_id && !this->model.pack.id.empty())
		{
			return;
		}

		// Preserve outgoing session state so pack switch is atomic if assets.load() fails.
		const std::string prev_pack_id = this->model.active_pack_id;
		const std::string prev_pack_dir = this->model.pack_dir;
		const world::PackData prev_pack = this->model.pack;
		const world::CampaignSave prev_save = this->model.save;
		const bool prev_has_save = this->model.has_existing_save;
		const bool prev_has_resume = this->model.has_resume_snapshot;
		const bool prev_victory_shown = this->model.victory_shown_this_session;
		const std::string prev_last_lost_npc_id = this->model.last_lost_npc_id;
		const bool prev_persist_active = this->model.persist_active_pack;
		const PaletteColours prev_palette = this->palette;
		const bool prev_colorblind = colorblind_mode();
		const bool prev_high_contrast = high_contrast_mode();
		const bool prev_large_text = large_text_mode();
		const std::string prev_warning = this->model.last_warning();

		// Defer active_pack.json persistence until GPU/audio assets succeed.
		this->model.persist_active_pack = false;
		try
		{
			this->model.switch_pack(pack_id, labrador::prefers_reduced_motion());
		}
		catch (...)
		{
			this->model.persist_active_pack = prev_persist_active;
			throw;
		}

		try
		{
			this->assets.load(*this->app, this->model.pack_dir, this->model.pack);
		}
		catch (...)
		{
			this->model.persist_active_pack = prev_persist_active;
			this->model.active_pack_id = prev_pack_id;
			this->model.pack_dir = prev_pack_dir;
			this->model.pack = prev_pack;
			this->model.save = prev_save;
			this->model.has_existing_save = prev_has_save;
			this->model.has_resume_snapshot = prev_has_resume;
			this->model.victory_shown_this_session = prev_victory_shown;
			this->model.last_lost_npc_id = prev_last_lost_npc_id;
			this->palette = prev_palette;
			set_colorblind_mode(prev_colorblind);
			set_high_contrast_mode(prev_high_contrast);
			set_large_text_mode(prev_large_text);
			sync_clear_colour(*this->app, this->palette);
			// PackAssets::load() stages into the inactive ping-pong slot and commits
			// atomically, so outgoing assets and active BGM remain intact on failure.
			if (prev_warning.empty())
			{
				this->model.clear_warning();
			}
			else
			{
				this->model.set_warning(prev_warning);
			}
			throw;
		}

		this->audio.reset_bgm_state();
		this->model.persist_active_pack = prev_persist_active;
		set_diagnostics_active_pack(this->model.active_pack_id);
		if (this->model.persist_active_pack && this->enable_saves)
		{
			try
			{
				write_persisted_active_pack_id(this->model.active_pack_id);
			}
			catch (const std::exception& err)
			{
				this->model.append_warning(
					"Failed to persist active_pack.json: " + std::string(err.what()));
			}
		}

		this->apply_accessibility_settings();
		this->register_card_visual_hooks();
		this->stop_rumble();
		this->bind_pack_audio();
		this->apply_audio_settings();
		this->sync_post_fx();
		this->audio.request_bgm(BgmTrack::club);
		this->app->reset_elapsed_time();
		++this->reload_generation_;
	}

	bool GameSession::reload_active_pack()
	{
#if defined(__EMSCRIPTEN__)
		return false;
#else
		if (!this->initialized || this->app == nullptr || this->model.pack_dir.empty())
		{
			return false;
		}

		const std::string prev_pack_id = this->model.active_pack_id;
		const world::PackData prev_pack = this->model.pack;
		const world::CampaignSave prev_save = this->model.save;
		const bool prev_has_save = this->model.has_existing_save;
		const bool prev_has_resume = this->model.has_resume_snapshot;
		const std::vector<StagedPackInfo> prev_available_packs = this->model.available_packs;
		const PaletteColours prev_palette = this->palette;
		const bool prev_colorblind = colorblind_mode();
		const bool prev_high_contrast = high_contrast_mode();
		const bool prev_large_text = large_text_mode();
		const BgmTrack prev_bgm_track =
			(this->audio.desired_track() != BgmTrack::none)
				? this->audio.desired_track()
				: BgmTrack::club;
		const labrador::AudioResources::MusicHandle prev_bgm_override =
			this->audio.desired_override_handle();
		const std::string prev_bgm_override_stem =
			prev_bgm_override.valid()
				? std::string(this->assets.stem_for_music(prev_bgm_override))
				: std::string{};

		if (!this->model.reload_active_pack())
		{
			const std::string msg = this->model.last_warning().empty()
				? std::string("Reload failed.")
				: this->model.last_warning();
			this->show_status_banner(msg, 4.5f, true);
			this->audio.play_sfx(SfxId::ui_back);
			return false;
		}

		std::string rescan_warning = this->model.last_warning();
		try
		{
			this->assets.load(*this->app, this->model.pack_dir, this->model.pack);
		}
		catch (const std::exception& err)
		{
			const std::string msg = "Reload assets failed: " + std::string(err.what());
			this->model.active_pack_id = prev_pack_id;
			this->model.pack = prev_pack;
			this->model.save = prev_save;
			this->model.has_existing_save = prev_has_save;
			this->model.has_resume_snapshot = prev_has_resume;
			this->model.available_packs = prev_available_packs;
			this->palette = prev_palette;
			set_colorblind_mode(prev_colorblind);
			set_high_contrast_mode(prev_high_contrast);
			set_large_text_mode(prev_large_text);
			sync_clear_colour(*this->app, this->palette);
			// PackAssets::load() stages into the inactive ping-pong slot and commits
			// atomically, so live assets and active BGM (including custom overrides)
			// remain intact on failure without retrying disk loads.
			this->model.set_warning(msg);
			this->show_status_banner(msg, 4.5f, true);
			this->audio.play_sfx(SfxId::ui_back);
			this->app->reset_elapsed_time();
			return false;
		}

		this->audio.reset_bgm_state();
		this->apply_accessibility_settings();
		this->register_card_visual_hooks();
		this->bind_pack_audio();
		this->apply_audio_settings();
		this->sync_post_fx();
		if (!prev_bgm_override_stem.empty())
		{
			this->audio.request_music(
				this->assets.music_for_stem(prev_bgm_override_stem),
				prev_bgm_track);
		}
		else
		{
			this->audio.request_bgm(prev_bgm_track);
		}
		this->audio.play_sfx(SfxId::ui_tap);
		this->app->reset_elapsed_time();
		++this->reload_generation_;

		if (!rescan_warning.empty())
		{
			this->show_status_banner(
				"Reloaded " + this->model.pack.display_name + " (" + rescan_warning + ")",
				3.5f,
				false);
		}
		else
		{
			this->show_status_banner("Reloaded " + this->model.pack.display_name, 2.2f, false);
		}
		return true;
#endif
	}

	void GameSession::persist_save()
	{
		this->model.persist_save();
	}

	void GameSession::start_new_game_with_starter(const std::string& starter_deck_id)
	{
		this->model.start_new_game_with_starter(starter_deck_id);
		this->apply_accessibility_settings();
		this->apply_audio_settings();
	}

	void GameSession::reset_save()
	{
		this->model.reset_save();
		this->apply_accessibility_settings();
		this->stop_rumble();
		this->apply_audio_settings();
	}

	void GameSession::apply_audio_settings()
	{
		const bool legacy_all_muted =
			this->model.save.muted &&
			!this->model.save.sfx_muted &&
			!this->model.save.music_muted;
		const bool eff_sfx_muted = legacy_all_muted ? true : this->model.save.sfx_muted;
		const bool eff_music_muted = legacy_all_muted ? true : this->model.save.music_muted;
		this->audio.apply_settings(
			this->model.save.sfx_volume,
			this->model.save.music_volume,
			eff_sfx_muted,
			eff_music_muted);
	}

	void GameSession::set_focus_muted(bool muted) noexcept
	{
		this->audio.set_focus_muted(muted);
	}

	void GameSession::set_sfx_muted(bool muted)
	{
		this->model.save.sfx_muted = muted;
		this->model.save.muted = this->model.save.sfx_muted && this->model.save.music_muted;
		this->apply_audio_settings();
	}

	void GameSession::set_music_muted(bool muted)
	{
		this->model.save.music_muted = muted;
		this->model.save.muted = this->model.save.sfx_muted && this->model.save.music_muted;
		this->apply_audio_settings();
	}

	void GameSession::set_muted(bool muted)
	{
		this->model.save.sfx_muted = muted;
		this->model.save.music_muted = muted;
		this->model.save.muted = muted;
		this->apply_audio_settings();
	}

	void GameSession::apply_accessibility_settings()
	{
		set_colorblind_mode(this->model.save.colorblind_mode);
		set_high_contrast_mode(this->model.save.high_contrast);
		set_large_text_mode(this->model.save.large_text);
		if (!this->model.pack.palette.bg_hex.empty())
		{
			this->palette = build_palette(this->model.pack.palette);
		}
		else if (this->model.save.high_contrast)
		{
			this->palette = apply_high_contrast(this->palette);
		}
		else
		{
			this->palette = PaletteColours{};
		}
		if (this->app != nullptr)
		{
			sync_clear_colour(*this->app, this->palette);
		}
	}

	void GameSession::announce_accessibility(
		std::string_view text,
		bool assertive) noexcept
	{
		if (text.empty())
		{
			return;
		}
		try
		{
			std::string normalized = normalize_accessibility_text(text);
			if (normalized.empty())
			{
				return;
			}
			AriaChannelState& channel =
				assertive ? this->aria_assertive_ : this->aria_polite_;
			if (!channel.pending_text.empty() && normalized == channel.pending_text)
			{
				return;
			}
			if (channel.pending_text.empty() &&
				channel.has_sent &&
				normalized == channel.last_text)
			{
				return;
			}
			const auto now = std::chrono::steady_clock::now();
			const auto throttle =
				assertive ? aria_assertive_throttle : aria_polite_throttle;
			if (!channel.has_sent || (now - channel.last_sent_at) >= throttle)
			{
				announce_aria(normalized, assertive);
				channel.last_text = std::move(normalized);
				channel.pending_text.clear();
				channel.last_sent_at = now;
				channel.has_sent = true;
			}
			else if (channel.has_sent && normalized == channel.last_text)
			{
				channel.pending_text.clear();
			}
			else
			{
				channel.pending_text = std::move(normalized);
			}
		}
		catch (...)
		{
		}
	}

	void GameSession::flush_accessibility_announcements() noexcept
	{
		if (this->aria_polite_.pending_text.empty() &&
			this->aria_assertive_.pending_text.empty())
		{
			return;
		}
		try
		{
			const auto now = std::chrono::steady_clock::now();
			auto flush_channel = [&](
				AriaChannelState& channel,
				std::chrono::milliseconds throttle,
				bool assertive) {
				if (channel.pending_text.empty())
				{
					return;
				}
				if (channel.has_sent && (now - channel.last_sent_at) < throttle)
				{
					return;
				}
				announce_aria(channel.pending_text, assertive);
				channel.last_text = std::move(channel.pending_text);
				channel.pending_text.clear();
				channel.last_sent_at = now;
				channel.has_sent = true;
			};
			flush_channel(this->aria_assertive_, aria_assertive_throttle, true);
			flush_channel(this->aria_polite_, aria_polite_throttle, false);
		}
		catch (...)
		{
		}
	}

	PaletteColours GameSession::effective_palette() const noexcept
	{
		return this->model.save.high_contrast
			? apply_high_contrast(this->palette)
			: this->palette;
	}

	PortraitView GameSession::portrait_view() const noexcept
	{
		if (this->app != nullptr && this->app->resolution_manager() != nullptr)
		{
			return compute_portrait_view(
				this->app->resolution_manager()->resolution_vec(),
				this->desktop_prefs_.scaling_mode);
		}
		return compute_portrait_view(
			labrador::Vector2F(logical_width, logical_height),
			this->desktop_prefs_.scaling_mode);
	}

	void GameSession::sync_post_fx()
	{
		if (this->app == nullptr ||
			this->app->renderer() == nullptr ||
			this->app->resolution_manager() == nullptr)
		{
			return;
		}
		const PortraitView view = this->portrait_view();
		this->post_fx.sync(
			this->app->renderer(),
			this->model.save.display_filter,
			view,
			this->app->renderer()->back_buffer_size());
	}

	void GameSession::set_scaling_mode(ScalingMode mode)
	{
		if (this->desktop_prefs_.scaling_mode == mode)
		{
			return;
		}
		this->desktop_prefs_.scaling_mode = mode;
		this->sync_post_fx();
#if !defined(__EMSCRIPTEN__)
		this->desktop_prefs_dirty_ = true;
		this->flush_desktop_prefs();
#endif
	}

	void GameSession::set_window_scale_preset(int scale)
	{
		const labrador::Vector2I size = desktop_window_preset_size(scale);
#if !defined(__EMSCRIPTEN__)
		if (this->app != nullptr && this->app->fullscreen())
		{
			this->app->set_fullscreen(false);
			this->desktop_prefs_.fullscreen = this->app->fullscreen();
		}
#endif
		this->set_client_size(size.x, size.y);
	}

	void GameSession::set_client_size(int width, int height)
	{
		DesktopPrefs clamped = this->desktop_prefs_;
		clamped.client_width = width;
		clamped.client_height = height;
		sanitize_desktop_prefs(clamped);
		this->desktop_prefs_.client_width = clamped.client_width;
		this->desktop_prefs_.client_height = clamped.client_height;
#if !defined(__EMSCRIPTEN__)
		if (this->app != nullptr)
		{
			this->app->set_resolution(
				labrador::Vector2I(clamped.client_width, clamped.client_height));
		}
		this->desktop_prefs_dirty_ = true;
		this->flush_desktop_prefs();
#endif
		this->sync_post_fx();
	}

	void GameSession::set_fullscreen(bool fullscreen)
	{
#if !defined(__EMSCRIPTEN__)
		if (this->app != nullptr)
		{
			this->app->set_fullscreen(fullscreen);
			this->desktop_prefs_.fullscreen = this->app->fullscreen();
		}
		else
		{
			this->desktop_prefs_.fullscreen = fullscreen;
		}
		this->desktop_prefs_dirty_ = true;
		this->flush_desktop_prefs();
		this->sync_post_fx();
#else
		this->desktop_prefs_.fullscreen = fullscreen;
#endif
	}

	void GameSession::toggle_fullscreen()
	{
#if !defined(__EMSCRIPTEN__)
		const bool current = (this->app != nullptr)
			? this->app->fullscreen()
			: this->desktop_prefs_.fullscreen;
		this->set_fullscreen(!current);
#endif
	}

	void GameSession::set_vsync(bool vsync)
	{
		this->desktop_prefs_.vsync = vsync;
#if !defined(__EMSCRIPTEN__)
		if (this->app != nullptr && this->app->renderer() != nullptr)
		{
			this->app->renderer()->set_vsync(vsync);
		}
		this->desktop_prefs_dirty_ = true;
		this->flush_desktop_prefs();
#endif
	}

	void GameSession::on_window_size_changed(int width, int height)
	{
#if !defined(__EMSCRIPTEN__)
		const bool is_fullscreen = (this->app != nullptr) && this->app->fullscreen();
		if (!is_fullscreen &&
			width >= min_desktop_client_width &&
			height >= min_desktop_client_height)
		{
			DesktopPrefs next = this->desktop_prefs_;
			next.client_width = width;
			next.client_height = height;
			sanitize_desktop_prefs(next);
			if (next.client_width != this->desktop_prefs_.client_width ||
				next.client_height != this->desktop_prefs_.client_height)
			{
				this->desktop_prefs_.client_width = next.client_width;
				this->desktop_prefs_.client_height = next.client_height;
				this->mark_desktop_prefs_dirty();
			}
		}
#else
		static_cast<void>(width);
		static_cast<void>(height);
#endif
		this->sync_post_fx();
	}

	void GameSession::flush_desktop_prefs() noexcept
	{
#if !defined(__EMSCRIPTEN__)
		if (!this->desktop_prefs_dirty_)
		{
			return;
		}
		this->desktop_prefs_dirty_ = false;
		this->desktop_prefs_flush_timer_ = 0.0f;
		if (!this->enable_saves)
		{
			return;
		}
		try
		{
			save_desktop_prefs(this->desktop_prefs_);
		}
		catch (const std::exception& err)
		{
			this->model.append_warning(
				"Failed to save desktop prefs.json: " + std::string(err.what()));
		}
		catch (...)
		{
		}
#endif
	}

	void GameSession::poll_audio(float dt)
	{
		if (this->status_banner_timer_ > 0.0f)
		{
			this->status_banner_timer_ = std::max(0.0f, this->status_banner_timer_ - dt);
		}
#if defined(__EMSCRIPTEN__)
		this->set_focus_muted(g_web_focus_muted.load(std::memory_order_relaxed));
#endif
		if (this->app != nullptr && !this->audio.unlocked())
		{
#if defined(__EMSCRIPTEN__)
			const labrador::AudioDevice* device = this->app->audio_device();
			if (device != nullptr && device->unlocked())
			{
				this->audio.notify_user_gesture();
			}
#else
			if (detect_user_gesture(*this->app))
			{
				this->audio.notify_user_gesture();
			}
#endif
		}
#if defined(__EMSCRIPTEN__)
		if (this->app != nullptr &&
			this->assets.poll_lazy_audio(*this->app, this->audio.desired_track()))
		{
			this->bind_pack_audio();
		}
#endif
		this->audio.update(dt);
		this->poll_desktop_hotkeys(dt);
		this->flush_accessibility_announcements();
	}

	UiInputSnapshot GameSession::poll_ui_input(float dt, bool pointer_active)
	{
		const labrador::Keyboard* keyboard =
			(this->app != nullptr) ? this->app->keyboard() : nullptr;
		const labrador::Gamepads* gamepads =
			(this->app != nullptr) ? this->app->gamepads() : nullptr;
		return this->model.poll_ui_input(dt, keyboard, gamepads, pointer_active);
	}

	void GameSession::reset_ui_input() noexcept
	{
		this->model.reset_ui_input();
	}

	void GameSession::trigger_rumble(
		float low_freq,
		float high_freq,
		float seconds) noexcept
	{
		labrador::Gamepads* gamepads =
			(this->app != nullptr) ? this->app->gamepads() : nullptr;
		(void)trigger_gamepad_rumble(
			gamepads,
			this->model.save.rumble_enabled,
			this->model.save.reduce_motion,
			low_freq,
			high_freq,
			seconds,
			this->model.last_active_gamepad_slot());
	}

	void GameSession::stop_rumble() noexcept
	{
		labrador::Gamepads* gamepads =
			(this->app != nullptr) ? this->app->gamepads() : nullptr;
		stop_all_gamepad_rumble(gamepads);
	}

	std::uint64_t GameSession::next_rng_seed() noexcept
	{
		return this->model.next_rng_seed();
	}

	void GameSession::show_status_banner(
		std::string text,
		float duration,
		bool is_error)
	{
		this->status_banner_ = std::move(text);
		this->status_banner_is_error_ = is_error;
		this->status_banner_timer_ = std::max(0.0f, duration);
	}

	void GameSession::clear_status_banner() noexcept
	{
		this->status_banner_.clear();
		this->status_banner_is_error_ = false;
		this->status_banner_timer_ = 0.0f;
	}

	void GameSession::draw_status_banner(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		float view_height) const
	{
		if (this->status_banner_timer_ <= 0.0f || this->status_banner_.empty())
		{
			return;
		}
		const PaletteColours pal = this->effective_palette();
		const labrador::FontHandle font = route_accessible_font(this->small_font);
		const float cam_scale = list.camera().scale;
		const std::string wrapped = wrap_utf8_text(
			resources, font, this->status_banner_, logical_width - 28.0f, cam_scale);
		const labrador::Vector2F measured =
			measure_ui_text(resources, font, wrapped, cam_scale);
		const float h = std::clamp(measured.y + 10.0f, 20.0f, 88.0f);
		const float y = std::max(6.0f, view_height - h - 10.0f);
		const labrador::RectangleF rect(8.0f, y, logical_width - 16.0f, h);
		const labrador::Colour border = this->status_banner_is_error_ ? pal.danger : pal.accent;
		draw_panel(list, rect, border, pal.panel, 2.0f);
		draw_ui_text(
			list,
			font,
			wrapped,
			labrador::Vector2F(rect.x + 6.0f, rect.y + 5.0f),
			this->status_banner_is_error_ ? pal.danger : pal.text);
	}

	void GameSession::bind_pack_audio()
	{
		this->audio.bind_music(
			this->assets.club_bgm(),
			this->assets.duel_bgm(),
			this->assets.boss_bgm(),
			this->assets.cup_bgm(),
			this->assets.puzzle_bgm(),
			this->assets.victory_bgm());
	}

	void GameSession::register_card_visual_hooks() noexcept
	{
		CardVisualHooks hooks;
		hooks.draw_card_back = &draw_pack_card_back_hook;
		hooks.card_back_ctx = this;
		hooks.draw_card_frame = &draw_pack_card_frame_hook;
		hooks.card_frame_ctx = this;
		set_card_visual_hooks(hooks);
	}

	void GameSession::mark_desktop_prefs_dirty() noexcept
	{
#if !defined(__EMSCRIPTEN__)
		this->desktop_prefs_dirty_ = true;
		this->desktop_prefs_flush_timer_ = desktop_prefs_flush_delay_sec;
#endif
	}

	void GameSession::poll_desktop_hotkeys(float dt)
	{
#if !defined(__EMSCRIPTEN__)
		if (!this->initialized || this->app == nullptr)
		{
			return;
		}
		if (const labrador::Keyboard* keyboard = this->app->keyboard(); keyboard != nullptr)
		{
			const bool toggle_fs =
				keyboard->pressed(labrador::Key::f11) ||
				(keyboard->held(labrador::Key::alt) && keyboard->pressed(labrador::Key::enter));
			if (toggle_fs)
			{
				this->toggle_fullscreen();
			}
			if (keyboard->pressed(labrador::Key::f5))
			{
				(void)this->reload_active_pack();
			}
		}

		const bool cur_fs = this->app->fullscreen();
		if (cur_fs != this->desktop_prefs_.fullscreen)
		{
			this->desktop_prefs_.fullscreen = cur_fs;
			this->mark_desktop_prefs_dirty();
			this->sync_post_fx();
		}
		else if (!cur_fs && this->app->resolution_manager() != nullptr)
		{
			const labrador::Vector2F res = this->app->resolution_manager()->resolution_vec();
			const int w = static_cast<int>(std::lround(res.x));
			const int h = static_cast<int>(std::lround(res.y));
			if (w >= min_desktop_client_width &&
				h >= min_desktop_client_height &&
				(w != this->desktop_prefs_.client_width ||
					h != this->desktop_prefs_.client_height))
			{
				this->desktop_prefs_.client_width = w;
				this->desktop_prefs_.client_height = h;
				this->mark_desktop_prefs_dirty();
				this->sync_post_fx();
			}
		}

		if (this->desktop_prefs_dirty_)
		{
			this->desktop_prefs_flush_timer_ -= dt;
			if (this->desktop_prefs_flush_timer_ <= 0.0f)
			{
				this->flush_desktop_prefs();
			}
		}
#else
		static_cast<void>(dt);
#endif
	}
}
