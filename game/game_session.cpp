#include "game/game_session.h"

#include "engine/app/content_root.h"
#include "engine/app/motion_preference.h"
#include "engine/core/file_path.h"
#include "engine/input/gamepads.h"
#include "engine/input/keyboard.h"
#include "engine/input/mouse.h"
#include "engine/input/touch.h"
#include "engine/render/render_resources.h"
#include "game/card_renderer.h"
#include "game/diagnostics_log.h"
#include "game/hardened_fs.h"
#include "game/json_codec.h"
#include "game/platform_transfer.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#if defined(__EMSCRIPTEN__)
#include <emscripten/em_js.h>
#include <emscripten/emscripten.h>

namespace
{
std::atomic<bool> g_web_focus_muted{false};
}

extern "C" EMSCRIPTEN_KEEPALIVE void manaclub_set_focus_muted(int muted)
{
	g_web_focus_muted.store(muted != 0, std::memory_order_relaxed);
}

// clang-format off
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
// clang-format on
#endif

namespace manaclub::game
{
namespace
{
	std::string g_startup_extra_packs_dir;
	const PostFxController* g_active_pointer_unwarp_owner = nullptr;

	struct SaveSyncReportEntry
	{
		const GameSession* session = nullptr;
		labrador::SaveSyncState state = labrador::SaveSyncState::idle;
		std::string error;
	};

	std::vector<SaveSyncReportEntry>& save_sync_reports()
	{
		static std::vector<SaveSyncReportEntry> entries;
		return entries;
	}

	SaveSyncReportEntry& find_or_create_save_sync_entry(const GameSession* session)
	{
		auto& entries = save_sync_reports();
		for (SaveSyncReportEntry& entry : entries)
		{
			if (entry.session == session)
			{
				return entry;
			}
		}
		entries.push_back(SaveSyncReportEntry{session, labrador::SaveSyncState::idle, {}});
		return entries.back();
	}

	void erase_save_sync_entry(const GameSession* session) noexcept
	{
		try
		{
			auto& entries = save_sync_reports();
			for (std::size_t i = 0u; i < entries.size(); ++i)
			{
				if (entries[i].session == session)
				{
					if (i + 1u < entries.size())
					{
						entries[i] = std::move(entries.back());
					}
					entries.pop_back();
					return;
				}
			}
		}
		catch (...)
		{
		}
	}

	void report_persistence_failure(GameSession& session, std::string_view context,
									std::string_view detail, std::string_view banner_msg) noexcept
	{
		try
		{
			const std::string diag =
				std::string(context) + ": " +
				(detail.empty() ? std::string("unknown error") : std::string(detail));
			record_diagnostics_line(diag);
			session.model.append_warning(diag);
			session.show_status_banner(std::string(banner_msg), 6.0f, true);
			session.announce_accessibility(banner_msg, true);
		}
		catch (...)
		{
		}
	}

	std::string truncate_banner_lines(const labrador::RenderResources& resources,
									  labrador::FontHandle font, const std::string& wrapped,
									  float max_text_w, float max_text_h, float cam_scale)
	{
		if (wrapped.empty() || !std::isfinite(max_text_h) || max_text_h <= 0.0f)
		{
			return wrapped;
		}
		const labrador::Vector2F full_measured =
			measure_ui_text(resources, font, wrapped, cam_scale);
		if (full_measured.y <= 0.0f || full_measured.y <= max_text_h)
		{
			return wrapped;
		}

		std::vector<std::string_view> lines;
		std::size_t start = 0u;
		while (start <= wrapped.size())
		{
			const std::size_t nl = wrapped.find('\n', start);
			if (nl == std::string::npos)
			{
				lines.push_back(std::string_view(wrapped).substr(start));
				break;
			}
			lines.push_back(std::string_view(wrapped).substr(start, nl - start));
			start = nl + 1u;
		}
		if (lines.empty())
		{
			return wrapped;
		}

		std::string display;
		std::size_t kept = 0u;
		for (std::size_t i = 0u; i < lines.size(); ++i)
		{
			std::string candidate = display;
			if (i > 0u)
			{
				candidate.push_back('\n');
			}
			candidate.append(lines[i].data(), lines[i].size());
			if (i > 0u && measure_ui_text(resources, font, candidate, cam_scale).y > max_text_h)
			{
				break;
			}
			display = std::move(candidate);
			kept = i + 1u;
		}

		if (kept < lines.size() && kept > 0u)
		{
			const std::size_t last_nl = display.rfind('\n');
			const std::size_t line_start = (last_nl == std::string::npos) ? 0u : (last_nl + 1u);
			std::string last_line = display.substr(line_start);
			while (!last_line.empty() && last_line.back() == ' ')
			{
				last_line.pop_back();
			}
			constexpr std::string_view ellipsis = "...";
			while (
				!last_line.empty() &&
				measure_ui_text(resources, font, last_line + std::string(ellipsis), cam_scale).x >
					max_text_w)
			{
				pop_utf8_code_point(last_line);
				while (!last_line.empty() && last_line.back() == ' ')
				{
					last_line.pop_back();
				}
			}
			last_line = truncate_text(resources, font,
									  last_line.empty() ? std::string(ellipsis)
														: (last_line + std::string(ellipsis)),
									  max_text_w, cam_scale);
			display.resize(line_start);
			display += last_line;
		}
		return display;
	}

#if !defined(__EMSCRIPTEN__)
	constexpr float desktop_prefs_flush_delay_sec = 0.30f;
#endif
	constexpr auto aria_polite_throttle = std::chrono::milliseconds(180);
	constexpr auto aria_assertive_throttle = std::chrono::milliseconds(120);
	constexpr auto aria_repeat_suppress_window = std::chrono::milliseconds(250);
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
		return (cp >= 0x202Au && cp <= 0x202Eu) || (cp >= 0x2066u && cp <= 0x2069u);
	}

	std::string normalize_accessibility_text(std::string_view text)
	{
		std::string cleaned;
		cleaned.reserve(text.size() < max_aria_announcement_bytes ? text.size()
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
					const std::uint32_t v = ((static_cast<std::uint32_t>(lead & 0x1Fu) << 6u) |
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
					const std::uint32_t v = ((static_cast<std::uint32_t>(lead & 0x0Fu) << 12u) |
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
					const std::uint32_t v = ((static_cast<std::uint32_t>(lead & 0x07u) << 18u) |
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

	void sync_clear_colour(labrador::Application& app, const PaletteColours& palette)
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

	labrador::Vector2F unwarp_post_fx_pointer(const labrador::Vector2F& screen_px,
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
		case CardFrameStyle::compact_tile:
			return "compact";
		case CardFrameStyle::hand_tile:
			return "hand";
		case CardFrameStyle::inspector:
			return "inspector";
		}
		return "hand";
	}

	std::string_view card_type_frame_name(rules::CardType type) noexcept
	{
		switch (type)
		{
		case rules::CardType::land:
			return "land";
		case rules::CardType::creature:
			return "creature";
		case rules::CardType::sorcery:
			return "sorcery";
		case rules::CardType::instant:
			return "instant";
		case rules::CardType::artifact:
			return "artifact";
		case rules::CardType::enchantment:
			return "enchantment";
		case rules::CardType::ally:
			return "enchantment";
		}
		return "creature";
	}

	char mana_color_lower(rules::ManaColor color) noexcept
	{
		switch (color)
		{
		case rules::ManaColor::white:
			return 'w';
		case rules::ManaColor::blue:
			return 'u';
		case rules::ManaColor::black:
			return 'b';
		case rules::ManaColor::red:
			return 'r';
		case rules::ManaColor::green:
			return 'g';
		}
		return 'c';
	}

	bool draw_pack_card_back_hook(labrador::DrawList& list,
								  const labrador::RenderResources& resources,
								  const labrador::RectangleF& dst, std::string_view card_back_id,
								  const void* ctx)
	{
		if (ctx == nullptr)
		{
			return false;
		}
		const auto* session = static_cast<const GameSession*>(ctx);
		const std::string_view requested =
			card_back_id.empty() ? std::string_view(session->model.save.equipped_card_back_id)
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
				if (!cosmetic->primary_hex.empty() || !cosmetic->secondary_hex.empty() ||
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
						const labrador::RectangleF inner(dst.x + inset, dst.y + inset,
														 dst.width - inset * 2.0f,
														 dst.height - inset * 2.0f);
						draw_panel(list, inner, accent, secondary, 1.0f);
						const float cx = inner.x + inner.width * 0.5f;
						const float cy = inner.y + inner.height * 0.5f;
						const float rx = std::max(2.0f, inner.width * 0.30f);
						const float ry = std::max(2.0f, inner.height * 0.28f);
						const std::array<labrador::Vector2F, 4> diamond = {{
							{cx, cy - ry},
							{cx + rx, cy},
							{cx, cy + ry},
							{cx - rx, cy},
						}};
						list.draw_polygon(diamond, accent);
						if (rx >= 3.0f && ry >= 3.0f)
						{
							const std::array<labrador::Vector2F, 4> core = {{
								{cx, cy - ry * 0.5f},
								{cx + rx * 0.5f, cy},
								{cx, cy + ry * 0.5f},
								{cx - rx * 0.5f, cy},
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

	bool draw_pack_card_frame_hook(labrador::DrawList& list,
								   const labrador::RenderResources& resources,
								   const labrador::RectangleF& dst, const rules::CardDef& def,
								   CardFrameStyle style, const labrador::Colour&,
								   const labrador::Colour&, const void* ctx)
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
			if (session->assets.draw_card_frame(list, resources, std::string_view(&color_ch, 1),
												dst))
			{
				return true;
			}
		}
		return session->assets.draw_card_frame(list, resources, "default", dst);
	}

	std::string resolve_ui_mono_ttf_path(const std::string& pack_dir) noexcept
	{
		try
		{
			auto is_regular = [](const std::filesystem::path& p) noexcept -> bool
			{
				std::error_code ec;
				return !p.empty() && std::filesystem::is_regular_file(p, ec) && !ec;
			};
			const std::string exe_dir = labrador::executable_directory();
			if (!exe_dir.empty())
			{
				const std::filesystem::path candidate =
					labrador::path_from_utf8(exe_dir) / "content" / "fonts" / "ui_mono.ttf";
				if (is_regular(candidate))
				{
					return labrador::path_to_utf8(candidate);
				}
			}
			const std::filesystem::path cwd_candidate =
				std::filesystem::path("content") / "fonts" / "ui_mono.ttf";
			if (is_regular(cwd_candidate))
			{
				return labrador::path_to_utf8(cwd_candidate);
			}
			if (!pack_dir.empty())
			{
				const std::filesystem::path pack_candidate =
					labrador::path_from_utf8(pack_dir).parent_path().parent_path() / "fonts" /
					"ui_mono.ttf";
				if (is_regular(pack_candidate))
				{
					return labrador::path_to_utf8(pack_candidate);
				}
			}
		}
		catch (...)
		{
		}
		return {};
	}

	std::string resolve_locale_fallback_font_path(const std::string& pack_dir,
												  std::string_view font_file,
												  std::string* out_error = nullptr) noexcept
	{
		if (out_error != nullptr)
		{
			out_error->clear();
		}
		if (pack_dir.empty() || font_file.empty())
		{
			return {};
		}
		auto fail = [&](std::string msg) -> std::string
		{
			if (out_error != nullptr)
			{
				*out_error = std::move(msg);
			}
			return {};
		};
		try
		{
			const std::filesystem::path raw_root = labrador::path_from_utf8(pack_dir);
			const std::filesystem::path root = codec::normalize_path_for_symlink_check(raw_root);
			const std::filesystem::path rel = labrador::path_from_utf8(font_file);
			if (rel.is_absolute())
			{
				return fail("Locale fallback font path must be relative: " +
							std::string(font_file));
			}
			const std::filesystem::path candidate =
				codec::normalize_path_for_symlink_check(root / rel);
			if (!codec::is_real_directory_nofollow(root))
			{
				return fail("Pack directory is not a real non-symlink directory: " + pack_dir);
			}
			if (codec::is_symlink_entry(candidate))
			{
				return fail("Locale fallback font must not be a symlink: " +
							std::string(font_file));
			}
			if (!fs_hardening::is_path_contained(root, candidate))
			{
				return fail("Locale fallback font escapes pack directory: " +
							std::string(font_file));
			}
			std::error_code ec;
			const std::filesystem::file_status st = std::filesystem::symlink_status(candidate, ec);
			if (ec || st.type() != std::filesystem::file_type::regular)
			{
				return fail("Locale fallback font is not a regular file: " +
							std::string(font_file));
			}
			const std::filesystem::path canon_root = std::filesystem::canonical(root, ec);
			if (ec)
			{
				return fail("Failed to canonicalize pack directory: " + pack_dir);
			}
			const std::filesystem::path canon_candidate = std::filesystem::canonical(candidate, ec);
			if (ec)
			{
				return fail("Failed to canonicalize locale fallback font: " +
							std::string(font_file));
			}
			if (!fs_hardening::is_path_contained(canon_root, canon_candidate))
			{
				return fail("Canonical locale fallback font escapes pack directory: " +
							std::string(font_file));
			}
			return labrador::path_to_utf8(canon_candidate);
		}
		catch (const std::exception& err)
		{
			return fail("Failed to resolve locale fallback font '" + std::string(font_file) +
						"': " + err.what());
		}
		catch (...)
		{
			return fail("Failed to resolve locale fallback font '" + std::string(font_file) +
						"': unknown error");
		}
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
		seed ^= splitmix64(
			static_cast<std::uint64_t>(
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
				labrador::MouseButton::left,   labrador::MouseButton::right,
				labrador::MouseButton::middle, labrador::MouseButton::x1,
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

		if (const labrador::Gamepads* gamepads = app.gamepads(); gamepads != nullptr)
		{
			constexpr std::array<labrador::GamepadButton, 14> pad_buttons = {
				labrador::GamepadButton::a,
				labrador::GamepadButton::b,
				labrador::GamepadButton::x,
				labrador::GamepadButton::y,
				labrador::GamepadButton::left_shoulder,
				labrador::GamepadButton::right_shoulder,
				labrador::GamepadButton::left_stick,
				labrador::GamepadButton::right_stick,
				labrador::GamepadButton::back,
				labrador::GamepadButton::start,
				labrador::GamepadButton::dpad_up,
				labrador::GamepadButton::dpad_down,
				labrador::GamepadButton::dpad_left,
				labrador::GamepadButton::dpad_right,
			};
			const float stick_sq = ui_input_stick_deadzone * ui_input_stick_deadzone;
			for (int slot = 0; slot < labrador::Gamepads::max_count; ++slot)
			{
				if (!gamepads->connected(slot))
				{
					continue;
				}
				for (const labrador::GamepadButton btn : pad_buttons)
				{
					if (gamepads->pressed(slot, btn))
					{
						return true;
					}
				}
				if (gamepads->trigger_pressed(slot, labrador::GamepadTrigger::left,
											  ui_input_trigger_threshold) ||
					gamepads->trigger_pressed(slot, labrador::GamepadTrigger::right,
											  ui_input_trigger_threshold))
				{
					return true;
				}
				const labrador::GamepadState& pad = gamepads->state(slot);
				if (std::isfinite(pad.left_stick.x) && std::isfinite(pad.left_stick.y) &&
					(pad.left_stick.x * pad.left_stick.x + pad.left_stick.y * pad.left_stick.y) >
						stick_sq)
				{
					return true;
				}
				if (std::isfinite(pad.right_stick.x) && std::isfinite(pad.right_stick.y) &&
					(pad.right_stick.x * pad.right_stick.x +
					 pad.right_stick.y * pad.right_stick.y) > stick_sq)
				{
					return true;
				}
			}
		}

		return false;
	}
#endif
} // namespace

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
	erase_save_sync_entry(this);
	this->clear_active_locale_refs();
	if (this->desktop_prefs_dirty_ && this->enable_saves)
	{
		this->flush_desktop_prefs();
	}
	const CardVisualHooks& hooks = card_visual_hooks();
	if (hooks.card_back_ctx == this || hooks.card_frame_ctx == this)
	{
		set_card_visual_hooks(CardVisualHooks{});
	}
	if (g_active_pointer_unwarp_owner == &this->post_fx)
	{
		set_pointer_unwarp(nullptr, nullptr);
		g_active_pointer_unwarp_owner = nullptr;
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
	const UiFontScaleMap font_scale_map{
		{this->small_font, this->title_font, ui_27, ui_36},
		{this->mono_font, ui_24, ui_36, ui_48},
		{this->title_font, ui_36, ui_54, ui_72},
	};
	this->theme_ctx_.font_scale_map = font_scale_map;
	this->theme_ctx_.string_lookup = &world::localize_ui;
	set_ui_font_scale_map(font_scale_map);

	std::string prefs_warning;
	if (saves_enabled)
	{
		this->desktop_prefs_ = load_desktop_prefs(&prefs_warning);
	}
	else
	{
		this->desktop_prefs_ = DesktopPrefs{};
	}
	this->desktop_prefs_dirty_ = false;
	this->desktop_prefs_flush_timer_ = 0.0f;

	if (this->model.extra_packs_dir.empty() && !g_startup_extra_packs_dir.empty())
	{
		this->model.extra_packs_dir = g_startup_extra_packs_dir;
	}
	this->model.persist_active_pack = saves_enabled;
	this->model.init(labrador::executable_directory(), saves_enabled,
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
	try
	{
		this->assets.load(*this->app, this->model.pack_dir, this->model.pack);
	}
	catch (const std::exception& asset_err)
	{
		const std::string orig_pack_id = this->model.active_pack_id;
		const std::string orig_pack_dir = this->model.pack_dir;
		const world::PackData orig_pack = this->model.pack;
		const world::CampaignSave orig_save = this->model.save;
		const bool orig_has_save = this->model.has_existing_save;
		const bool orig_has_resume = this->model.has_resume_snapshot;
		const bool orig_victory_shown = this->model.victory_shown_this_session;
		const std::string orig_last_lost_npc_id = this->model.last_lost_npc_id;
		const bool orig_persist_active = this->model.persist_active_pack;

		std::string combined_warnings = this->model.last_warning();
		const std::string initial_msg =
			"Failed to load assets for pack '" + orig_pack_id + "': " + asset_err.what();
		record_diagnostics_line(initial_msg);
		if (!combined_warnings.empty())
		{
			combined_warnings += " | ";
		}
		combined_warnings += initial_msg;

		std::vector<std::string> candidate_ids;
		auto enqueue_candidate = [&](const StagedPackInfo& info)
		{
			if (!info.valid || info.id == orig_pack_id)
			{
				return;
			}
			if (std::find(candidate_ids.begin(), candidate_ids.end(), info.id) ==
				candidate_ids.end())
			{
				candidate_ids.push_back(info.id);
			}
		};
		for (const StagedPackInfo& info : this->model.available_packs)
		{
			if (info.id == "demo")
			{
				enqueue_candidate(info);
			}
		}
		for (const StagedPackInfo& info : this->model.available_packs)
		{
			enqueue_candidate(info);
		}

		// Never overwrite persisted active_pack.json during startup asset fallback.
		this->model.persist_active_pack = false;
		bool fallback_loaded = false;
		const bool default_reduce_motion = labrador::prefers_reduced_motion();
		for (const std::string& candidate_id : candidate_ids)
		{
			try
			{
				this->model.switch_pack(candidate_id, default_reduce_motion);
			}
			catch (const std::exception& switch_err)
			{
				const std::string msg =
					"Fallback pack '" + candidate_id + "' failed to load: " + switch_err.what();
				record_diagnostics_line(msg);
				combined_warnings += " | " + msg;
				continue;
			}
			catch (...)
			{
				const std::string msg =
					"Fallback pack '" + candidate_id + "' failed to load: unknown error";
				record_diagnostics_line(msg);
				combined_warnings += " | " + msg;
				continue;
			}

			try
			{
				this->assets.load(*this->app, this->model.pack_dir, this->model.pack);
				fallback_loaded = true;
				break;
			}
			catch (const std::exception& fallback_err)
			{
				const std::string msg = "Failed to load assets for fallback pack '" + candidate_id +
										"': " + fallback_err.what();
				record_diagnostics_line(msg);
				combined_warnings += " | " + msg;
			}
			catch (...)
			{
				const std::string msg =
					"Failed to load assets for fallback pack '" + candidate_id + "': unknown error";
				record_diagnostics_line(msg);
				combined_warnings += " | " + msg;
			}
		}

		this->model.persist_active_pack = orig_persist_active;
		if (fallback_loaded)
		{
			const std::string fallback_note =
				"Fell back to pack '" + this->model.active_pack_id + "'.";
			combined_warnings += " | " + fallback_note;
			if (!this->model.last_warning().empty())
			{
				combined_warnings += " | " + this->model.last_warning();
			}
			this->model.set_warning(std::move(combined_warnings));
			set_diagnostics_active_pack(this->model.active_pack_id);
			this->apply_accessibility_settings();
			this->show_status_banner("Pack '" + orig_pack_id + "' assets failed; fell back to '" +
										 this->model.active_pack_id + "'.",
									 6.0f, true);
		}
		else
		{
			this->model.active_pack_id = orig_pack_id;
			this->model.pack_dir = orig_pack_dir;
			this->model.pack = orig_pack;
			this->model.save = orig_save;
			this->model.has_existing_save = orig_has_save;
			this->model.has_resume_snapshot = orig_has_resume;
			this->model.victory_shown_this_session = orig_victory_shown;
			this->model.last_lost_npc_id = orig_last_lost_npc_id;
			this->assets.release_all();
			combined_warnings += " | Using procedural art and silent music.";
			this->model.set_warning(std::move(combined_warnings));
			set_diagnostics_active_pack(this->model.active_pack_id);
			this->apply_accessibility_settings();
			this->show_status_banner("Pack assets failed to load; using procedural art.", 6.0f,
									 true);
		}
	}
	catch (...)
	{
		const std::string msg =
			"Failed to load assets for pack '" + this->model.active_pack_id + "': unknown error";
		record_diagnostics_line(msg);
		this->assets.release_all();
		this->model.append_warning(msg + " | Using procedural art and silent music.");
		this->show_status_banner("Pack assets failed to load; using procedural art.", 6.0f, true);
	}
	this->register_card_visual_hooks();
	this->sync_locale_and_glyphs(true);
	this->audio.init(this->app->audio_device(), this->app->audio_resources());
	this->bind_pack_audio();
	this->apply_audio_settings();
	this->post_fx.reset();
	this->sync_post_fx();
	set_pointer_unwarp(&unwarp_post_fx_pointer, &this->post_fx);
	g_active_pointer_unwarp_owner = &this->post_fx;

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
	const bool prev_pointer_mode =
		this->model.last_ui_input().visual_mode == InputVisualMode::pointer;

	// Clear locale table references before model.switch_pack() can reallocate
	// or destroy the active pack's locales map.
	this->clear_active_locale_refs();

	// Defer active_pack.json persistence until GPU/audio assets succeed.
	this->model.persist_active_pack = false;
	try
	{
		this->model.switch_pack(pack_id, labrador::prefers_reduced_motion());
	}
	catch (...)
	{
		this->model.persist_active_pack = prev_persist_active;
		this->resolve_active_locale_table();
		this->sync_theme_context();
		throw;
	}

	// SessionModel::switch_pack() calls reset_ui_input(), clearing prev_held_.
	// Resync immediately against live held keyboard/gamepad state so held
	// Confirm/direction inputs cannot fire phantom edges or retry loops.
	this->model.poll_ui_input(0.0f, this->app->keyboard(), this->app->gamepads(),
							  prev_pointer_mode);

	auto rollback_failed_pack = [&](const std::string& msg)
	{
		this->clear_active_locale_refs();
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
		this->resolve_active_locale_table();
		this->sync_theme_context();
		sync_clear_colour(*this->app, this->palette);
		// PackAssets::load() stages into the inactive ping-pong slot and commits
		// atomically, so outgoing assets and active BGM remain intact on failure.
		record_diagnostics_line(msg);
		this->model.set_warning(msg);
		this->app->reset_elapsed_time();
	};

	try
	{
		this->assets.load(*this->app, this->model.pack_dir, this->model.pack);
	}
	catch (const std::exception& err)
	{
		rollback_failed_pack("Failed to load assets for pack '" + pack_id + "': " + err.what());
		throw;
	}
	catch (...)
	{
		rollback_failed_pack("Failed to load assets for pack '" + pack_id + "': unknown error");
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
			this->model.append_warning("Failed to persist active_pack.json: " +
									   std::string(err.what()));
		}
	}

	this->mood_override_id_.clear();
	this->apply_accessibility_settings();
	this->register_card_visual_hooks();
	this->sync_locale_and_glyphs(true);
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
	const BgmTrack prev_bgm_track = (this->audio.desired_track() != BgmTrack::none)
										? this->audio.desired_track()
										: BgmTrack::club;
	const labrador::AudioResources::MusicHandle prev_bgm_override =
		this->audio.desired_override_handle();
	std::string prev_bgm_override_stem =
		prev_bgm_override.valid() ? std::string(this->assets.stem_for_music(prev_bgm_override))
								  : std::string{};
	if (prev_bgm_override_stem.empty())
	{
		prev_bgm_override_stem = std::string(this->audio.desired_override_stem());
	}

	// Clear locale table references before model.reload_active_pack() replaces model.pack.
	this->clear_active_locale_refs();
	if (!this->model.reload_active_pack())
	{
		this->resolve_active_locale_table();
		this->sync_theme_context();
		const std::string msg = this->model.last_warning().empty() ? std::string("Reload failed.")
																   : this->model.last_warning();
		this->show_status_banner(msg, 4.5f, true);
		this->audio.play_sfx(SfxId::ui_back);
		return false;
	}

	std::string rescan_warning = this->model.last_warning();
	auto rollback_reload = [&](const std::string& msg)
	{
		this->clear_active_locale_refs();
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
		this->resolve_active_locale_table();
		this->sync_theme_context();
		sync_clear_colour(*this->app, this->palette);
		// PackAssets::load() stages into the inactive ping-pong slot and commits
		// atomically, so live assets and active BGM (including custom overrides)
		// remain intact on failure without retrying disk loads.
		record_diagnostics_line(msg);
		this->model.set_warning(msg);
		this->show_status_banner(msg, 4.5f, true);
		this->audio.play_sfx(SfxId::ui_back);
		this->app->reset_elapsed_time();
	};

	try
	{
		this->assets.load(*this->app, this->model.pack_dir, this->model.pack);
	}
	catch (const std::exception& err)
	{
		rollback_reload("Reload assets failed: " + std::string(err.what()));
		return false;
	}
	catch (...)
	{
		rollback_reload("Reload assets failed: unknown error");
		return false;
	}

	this->audio.reset_bgm_state();
	this->apply_accessibility_settings();
	this->register_card_visual_hooks();
	this->sync_locale_and_glyphs(true);
	this->bind_pack_audio();
	this->apply_audio_settings();
	this->sync_post_fx();
	if (!prev_bgm_override_stem.empty())
	{
		const labrador::AudioResources::MusicHandle reloaded_override =
			this->assets.music_for_stem(prev_bgm_override_stem);
		this->audio.request_music(reloaded_override, prev_bgm_track,
								  (reloaded_override.valid() ||
								   this->assets.is_lazy_music_pending(prev_bgm_override_stem))
									  ? std::string_view(prev_bgm_override_stem)
									  : std::string_view{});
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
			"Reloaded " + this->model.pack.display_name + " (" + rescan_warning + ")", 3.5f, false);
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
	try
	{
		this->model.persist_save();
	}
	catch (const std::exception& err)
	{
		report_persistence_failure(*this, "Failed to save progress", err.what(),
								   "Save failed (storage full?): export backup in Settings.");
	}
	catch (...)
	{
		report_persistence_failure(*this, "Failed to save progress", "unknown error",
								   "Save failed (storage full?): export backup in Settings.");
	}
}

void GameSession::start_new_game_with_starter(const std::string& starter_deck_id)
{
	try
	{
		this->model.start_new_game_with_starter(starter_deck_id);
	}
	catch (const std::exception& err)
	{
		report_persistence_failure(
			*this, "Failed to save new game", err.what(),
			"New game save failed (storage full?): export backup in Settings.");
	}
	catch (...)
	{
		report_persistence_failure(
			*this, "Failed to save new game", "unknown error",
			"New game save failed (storage full?): export backup in Settings.");
	}
	this->apply_accessibility_settings();
	this->sync_locale_and_glyphs(true);
	this->apply_audio_settings();
}

void GameSession::reset_save()
{
	try
	{
		this->model.reset_save();
	}
	catch (const std::exception& err)
	{
		report_persistence_failure(*this, "Failed to reset save", err.what(),
								   "Save reset failed: check storage permissions.");
	}
	catch (...)
	{
		report_persistence_failure(*this, "Failed to reset save", "unknown error",
								   "Save reset failed: check storage permissions.");
	}
	this->apply_accessibility_settings();
	this->sync_locale_and_glyphs(true);
	this->stop_rumble();
	this->apply_audio_settings();
}

void GameSession::apply_audio_settings()
{
	const bool legacy_all_muted =
		this->model.save.muted && !this->model.save.sfx_muted && !this->model.save.music_muted;
	const bool eff_sfx_muted = legacy_all_muted ? true : this->model.save.sfx_muted;
	const bool eff_music_muted = legacy_all_muted ? true : this->model.save.music_muted;
	this->audio.apply_settings(this->model.save.sfx_volume, this->model.save.music_volume,
							   eff_sfx_muted, eff_music_muted);
	this->audio.set_adaptive_enabled(this->model.save.adaptive_bgm_enabled);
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

void GameSession::set_adaptive_bgm_enabled(bool enabled)
{
	this->model.save.adaptive_bgm_enabled = enabled;
	this->audio.set_adaptive_enabled(enabled);
}

void GameSession::set_active_locale(const std::string& code)
{
	this->model.save.active_locale = code;
	this->sync_locale_and_glyphs(true);
}

void GameSession::set_active_mood(const std::string& mood_id)
{
	this->model.save.active_mood_id = mood_id;
	this->sync_theme_context();
	this->sync_post_fx();
}

void GameSession::set_mood_override(std::string mood_id)
{
	this->mood_override_id_ = std::move(mood_id);
	this->sync_theme_context();
	this->sync_post_fx();
}

void GameSession::clear_mood_override()
{
	if (this->mood_override_id_.empty())
	{
		return;
	}
	this->mood_override_id_.clear();
	this->sync_theme_context();
	this->sync_post_fx();
}

std::string_view GameSession::effective_mood_id() const noexcept
{
	return !this->mood_override_id_.empty() ? std::string_view(this->mood_override_id_)
											: std::string_view(this->model.save.active_mood_id);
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
	this->sync_theme_context();
	if (this->initialized)
	{
		this->sync_post_fx();
	}
}

void GameSession::announce_accessibility(std::string_view text, bool assertive) noexcept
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
		AriaChannelState& channel = assertive ? this->aria_assertive_ : this->aria_polite_;
		const auto now = std::chrono::steady_clock::now();
		if (!channel.pending_text.empty() && normalized == channel.pending_text)
		{
			return;
		}
		if (channel.pending_text.empty() && channel.has_sent && normalized == channel.last_text &&
			(now - channel.last_sent_at) < aria_repeat_suppress_window)
		{
			return;
		}
		const auto throttle = assertive ? aria_assertive_throttle : aria_polite_throttle;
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
	if (this->aria_polite_.pending_text.empty() && this->aria_assertive_.pending_text.empty())
	{
		return;
	}
	try
	{
		const auto now = std::chrono::steady_clock::now();
		auto flush_channel =
			[&](AriaChannelState& channel, std::chrono::milliseconds throttle, bool assertive)
		{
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
	return this->model.save.high_contrast ? apply_high_contrast(this->palette) : this->palette;
}

PortraitView GameSession::portrait_view() const noexcept
{
	if (this->app != nullptr && this->app->resolution_manager() != nullptr)
	{
		return compute_portrait_view(this->app->resolution_manager()->resolution_vec(),
									 this->desktop_prefs_.scaling_mode);
	}
	return compute_portrait_view(labrador::Vector2F(logical_width, logical_height),
								 this->desktop_prefs_.scaling_mode);
}

void GameSession::sync_post_fx()
{
	if (this->app == nullptr || this->app->renderer() == nullptr ||
		this->app->resolution_manager() == nullptr)
	{
		return;
	}
	const PortraitView view = this->portrait_view();
	const MoodParams mood = resolve_mood_params(&this->model.pack, this->effective_mood_id(),
												this->model.save.high_contrast);
	this->post_fx.sync(this->app->renderer(), this->model.save.display_filter, view,
					   this->app->renderer()->back_buffer_size(), mood);
}

void GameSession::set_scaling_mode(ScalingMode mode)
{
	if (this->desktop_prefs_.scaling_mode == mode)
	{
		return;
	}
	this->desktop_prefs_.scaling_mode = mode;
	this->sync_post_fx();
	this->desktop_prefs_dirty_ = true;
	this->flush_desktop_prefs();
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
		this->app->set_resolution(labrador::Vector2I(clamped.client_width, clamped.client_height));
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
	const bool current =
		(this->app != nullptr) ? this->app->fullscreen() : this->desktop_prefs_.fullscreen;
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
	if (!is_fullscreen && width >= min_desktop_client_width && height >= min_desktop_client_height)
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
		const std::string msg = "Failed to save desktop prefs.json: " + std::string(err.what());
		record_diagnostics_line(msg);
		this->model.append_warning(msg);
	}
	catch (...)
	{
	}
}

void GameSession::poll_audio(float dt)
{
	if (this->status_banner_timer_ > 0.0f)
	{
		this->status_banner_timer_ = std::max(0.0f, this->status_banner_timer_ - dt);
	}
	if (this->enable_saves)
	{
		const labrador::SaveSyncStatus sync = labrador::save_sync_status();
		SaveSyncReportEntry& reported = find_or_create_save_sync_entry(this);
		if (sync.state == labrador::SaveSyncState::succeeded)
		{
			reported.state = labrador::SaveSyncState::idle;
			reported.error.clear();
		}
		else if (sync.state == labrador::SaveSyncState::failed ||
				 sync.state == labrador::SaveSyncState::unavailable)
		{
			if (reported.state != sync.state || reported.error != sync.error)
			{
				reported.state = sync.state;
				reported.error = sync.error;
				const bool is_failed = sync.state == labrador::SaveSyncState::failed;
				const std::string diag =
					is_failed ? ("Save sync failed: " +
								 (sync.error.empty() ? std::string("unknown error") : sync.error))
							  : ("Save storage unavailable: " +
								 (sync.error.empty() ? std::string("IDBFS mount unavailable")
													 : sync.error));
				const std::string banner =
					is_failed ? std::string(
									"Save sync failed (storage full?): export backup in Settings.")
							  : std::string("Save storage unavailable: export backup in Settings.");
				record_diagnostics_line(diag);
				this->show_status_banner(banner, 6.0f, true);
				this->announce_accessibility(banner, true);
			}
		}
	}
#if defined(__EMSCRIPTEN__)
	this->set_focus_muted(g_web_focus_muted.load(std::memory_order_relaxed));
#endif
	if (this->app != nullptr && !this->audio.unlocked())
	{
		const labrador::AudioDevice* device = this->app->audio_device();
		if (device != nullptr && device->unlocked())
		{
			this->audio.notify_user_gesture();
		}
#if !defined(__EMSCRIPTEN__)
		else if (detect_user_gesture(*this->app))
		{
			this->audio.notify_user_gesture();
		}
#endif
	}
#if defined(__EMSCRIPTEN__)
	if (this->app != nullptr &&
		this->assets.poll_lazy_audio(*this->app, this->audio.desired_track(),
									 this->audio.desired_override_stem()))
	{
		this->bind_pack_audio();
		const std::string override_stem(this->audio.desired_override_stem());
		if (!override_stem.empty())
		{
			const labrador::AudioResources::MusicHandle loaded =
				this->assets.music_for_stem(override_stem);
			if (loaded.valid() && loaded != this->audio.desired_override_handle())
			{
				this->audio.request_music(loaded, this->audio.desired_track(), override_stem);
			}
		}
	}
#endif
	this->audio.update(dt);
	this->rebake_glyphs_if_dirty();
	const MoodParams retry_mood = resolve_mood_params(&this->model.pack, this->effective_mood_id(),
													  this->model.save.high_contrast);
	if (this->post_fx.needs_retry(this->model.save.display_filter, retry_mood.active()))
	{
		this->sync_post_fx();
	}
	this->poll_desktop_hotkeys(dt);
	this->flush_accessibility_announcements();
}

UiInputSnapshot GameSession::poll_ui_input(float dt, bool pointer_active)
{
	const labrador::Keyboard* keyboard = (this->app != nullptr) ? this->app->keyboard() : nullptr;
	const labrador::Gamepads* gamepads = (this->app != nullptr) ? this->app->gamepads() : nullptr;
	return this->model.poll_ui_input(dt, keyboard, gamepads, pointer_active);
}

void GameSession::reset_ui_input() noexcept
{
	this->model.reset_ui_input();
}

void GameSession::trigger_rumble(float low_freq, float high_freq, float seconds) noexcept
{
	if (!this->model.save.rumble_enabled || this->model.save.reduce_motion)
	{
		return;
	}
	const float safe_low = std::isfinite(low_freq) ? std::clamp(low_freq, 0.0f, 1.0f) : 0.0f;
	const float safe_high = std::isfinite(high_freq) ? std::clamp(high_freq, 0.0f, 1.0f) : 0.0f;
	const float safe_sec = std::isfinite(seconds) ? seconds : 0.0f;
	const float intensity = std::max(safe_low, safe_high);
	if (intensity <= 0.0f || safe_sec <= 0.0f)
	{
		return;
	}
	constexpr auto rumble_cooldown = std::chrono::milliseconds(90);
	const auto now = std::chrono::steady_clock::now();
	if (this->has_rumbled_ && (now - this->last_rumble_at_) < rumble_cooldown &&
		intensity <= this->last_rumble_intensity_)
	{
		return;
	}
	this->has_rumbled_ = true;
	this->last_rumble_at_ = now;
	this->last_rumble_intensity_ = intensity;

	labrador::Gamepads* gamepads = (this->app != nullptr) ? this->app->gamepads() : nullptr;
	(void)trigger_gamepad_rumble(gamepads, this->model.save.rumble_enabled,
								 this->model.save.reduce_motion, safe_low, safe_high, safe_sec,
								 this->model.last_active_gamepad_slot());
	const int haptic_ms =
		static_cast<int>(std::lround(std::clamp(safe_sec * 1000.0f, 10.0f, 200.0f)));
	trigger_web_haptic(haptic_ms, intensity);
}

void GameSession::stop_rumble() noexcept
{
	this->has_rumbled_ = false;
	this->last_rumble_intensity_ = 0.0f;
	labrador::Gamepads* gamepads = (this->app != nullptr) ? this->app->gamepads() : nullptr;
	stop_all_gamepad_rumble(gamepads);
	stop_web_haptic();
}

std::uint64_t GameSession::next_rng_seed() noexcept
{
	return this->model.next_rng_seed();
}

void GameSession::show_status_banner(std::string text, float duration, bool is_error)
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

void GameSession::draw_status_banner(labrador::DrawList& list,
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
	const float max_text_w = logical_width - 28.0f;
	const float max_banner_h = std::clamp(view_height - 16.0f, 20.0f, 88.0f);
	const float max_text_h = std::max(0.0f, max_banner_h - 10.0f);
	const std::string wrapped =
		wrap_utf8_text(resources, font, this->status_banner_, max_text_w, cam_scale);
	const std::string display_text =
		truncate_banner_lines(resources, font, wrapped, max_text_w, max_text_h, cam_scale);
	const labrador::Vector2F measured = measure_ui_text(resources, font, display_text, cam_scale);
	const float h = std::clamp(measured.y + 10.0f, 20.0f, max_banner_h);
	const float y = std::max(6.0f, view_height - h - 10.0f);
	const labrador::RectangleF rect(8.0f, y, logical_width - 16.0f, h);
	const labrador::Colour border = this->status_banner_is_error_ ? pal.danger : pal.accent;
	draw_panel(list, rect, border, pal.panel, 2.0f);

	const labrador::RectangleF inner_clip(rect.x + 2.0f, rect.y + 2.0f,
										  std::max(0.0f, rect.width - 4.0f),
										  std::max(0.0f, rect.height - 4.0f));
	const std::optional<labrador::RectangleI> prev_clip = list.clip_rect();
	labrador::RectangleI next_clip = world_rect_to_clip(inner_clip, list.camera(), list.viewport());
	if (prev_clip.has_value())
	{
		const int cx0 = std::max(prev_clip->x, next_clip.x);
		const int cy0 = std::max(prev_clip->y, next_clip.y);
		const int cx1 = std::min(prev_clip->x + prev_clip->width, next_clip.x + next_clip.width);
		const int cy1 = std::min(prev_clip->y + prev_clip->height, next_clip.y + next_clip.height);
		next_clip = labrador::RectangleI(cx0, cy0, std::max(0, cx1 - cx0), std::max(0, cy1 - cy0));
	}
	list.set_clip_rect(next_clip);
	draw_ui_text(list, font, display_text, labrador::Vector2F(rect.x + 6.0f, rect.y + 5.0f),
				 this->status_banner_is_error_ ? pal.danger : pal.text);
	if (prev_clip.has_value())
	{
		list.set_clip_rect(*prev_clip);
	}
	else
	{
		list.clear_clip_rect();
	}
}

void GameSession::bind_pack_audio()
{
	this->audio.bind_music(this->assets.club_bgm(), this->assets.duel_bgm(),
						   this->assets.boss_bgm(), this->assets.cup_bgm(),
						   this->assets.puzzle_bgm(), this->assets.victory_bgm(),
						   this->assets.spire_bgm());
	this->audio.clear_adaptive_stems();
	this->assets.bind_adaptive_stems(this->audio);
	this->audio.set_adaptive_enabled(this->model.save.adaptive_bgm_enabled);
}

void GameSession::clear_active_locale_refs() noexcept
{
	if (this->active_locale_table_ != nullptr &&
		current_ui_theme_context().locale == this->active_locale_table_)
	{
		current_ui_theme_context().locale = nullptr;
	}
	this->active_locale_table_ = nullptr;
	this->theme_ctx_.locale = nullptr;
}

void GameSession::resolve_active_locale_table() noexcept
{
	const std::string& code = this->model.save.active_locale;
	if (code.empty())
	{
		this->active_locale_table_ = nullptr;
		return;
	}
	const auto it = this->model.pack.locales.find(code);
	this->active_locale_table_ = (it != this->model.pack.locales.end()) ? &it->second : nullptr;
}

void GameSession::sync_theme_context() noexcept
{
	this->theme_ctx_.palette = this->effective_palette();
	this->theme_ctx_.locale = this->active_locale_table_;
	this->theme_ctx_.string_lookup = &world::localize_ui;
	this->theme_ctx_.colorblind = this->model.save.colorblind_mode;
	this->theme_ctx_.high_contrast = this->model.save.high_contrast;
	this->theme_ctx_.large_text = this->model.save.large_text;
	this->theme_ctx_.reduce_motion = this->model.save.reduce_motion;
	try
	{
		this->theme_ctx_.active_mood_id = std::string(this->effective_mood_id());
	}
	catch (...)
	{
	}
	this->theme_ctx_.pointer_unwarp = &unwarp_post_fx_pointer;
	this->theme_ctx_.pointer_unwarp_ctx = &this->post_fx;
	current_ui_theme_context() = this->theme_ctx_;
}

void GameSession::sync_locale_and_glyphs(bool rebake_now)
{
	if (!this->glyph_atlas_.has_primary_font())
	{
		const std::string ttf_path = resolve_ui_mono_ttf_path(this->model.pack_dir);
		if (!ttf_path.empty())
		{
			if (!this->glyph_atlas_.load_primary_font(ttf_path))
			{
				const std::string msg =
					"Failed to load primary UI font: " + this->glyph_atlas_.last_error();
				record_diagnostics_line(msg);
				this->model.append_warning(msg);
			}
		}
	}

	const std::string& code = this->model.save.active_locale;
	const world::LocaleTable* table = nullptr;
	std::string fallback_path;
	std::string fallback_err;
	if (!code.empty())
	{
		const auto it = this->model.pack.locales.find(code);
		if (it != this->model.pack.locales.end())
		{
			table = &it->second;
			std::string_view declared_font_file;
			for (const world::LocaleManifestEntry& entry : this->model.pack.locale_entries)
			{
				if (entry.code == code && !entry.font_file.empty())
				{
					declared_font_file = entry.font_file;
					break;
				}
			}
			if (declared_font_file.empty() && !table->font_file.empty())
			{
				declared_font_file = table->font_file;
			}
			if (!declared_font_file.empty())
			{
				fallback_path = resolve_locale_fallback_font_path(
					this->model.pack_dir, declared_font_file, &fallback_err);
			}
		}
	}
	this->active_locale_table_ = table;

	if (!fallback_err.empty())
	{
		if (fallback_err != this->last_locale_font_error_)
		{
			this->last_locale_font_error_ = fallback_err;
			record_diagnostics_line(fallback_err);
			this->model.append_warning(fallback_err);
		}
	}
	else
	{
		this->last_locale_font_error_.clear();
	}

	if (fallback_path != this->loaded_fallback_font_path_)
	{
		if (fallback_path.empty())
		{
			this->glyph_atlas_.clear_fallback_font();
			this->loaded_fallback_font_path_.clear();
		}
		else if (this->glyph_atlas_.load_fallback_font(fallback_path))
		{
			this->loaded_fallback_font_path_ = fallback_path;
		}
		else
		{
			const std::string msg =
				"Failed to load locale fallback font: " + this->glyph_atlas_.last_error();
			record_diagnostics_line(msg);
			this->model.append_warning(msg);
			this->glyph_atlas_.clear_fallback_font();
			this->loaded_fallback_font_path_.clear();
		}
		this->glyph_bake_failed_ = false;
	}

	std::vector<std::string_view> locale_strings;
	if (this->active_locale_table_ != nullptr)
	{
		world::collect_locale_strings(*this->active_locale_table_, locale_strings);
	}
	this->glyph_atlas_.replace_pack_codepoints(this->model.pack, locale_strings);

	this->sync_theme_context();
	this->glyph_bake_failed_ = false;
	if (rebake_now)
	{
		this->rebake_glyphs_if_dirty();
	}
}

void GameSession::rebake_glyphs_if_dirty()
{
	if (!this->glyph_atlas_.needs_rebake() || this->app == nullptr ||
		this->app->renderer() == nullptr || this->app->render_resources() == nullptr)
	{
		return;
	}
	if (!this->glyph_atlas_.has_primary_font() && !this->glyph_atlas_.has_fallback_font())
	{
		return;
	}
	if (!this->mono_font.valid() && !this->small_font.valid() && !this->title_font.valid())
	{
		return;
	}
	const std::uint64_t count = static_cast<std::uint64_t>(this->glyph_atlas_.glyph_count());
	if (this->glyph_bake_failed_ && count == this->last_failed_bake_glyphs_)
	{
		return;
	}
	if (!this->glyph_atlas_.rebake_if_dirty(*this->app->renderer(), *this->app->render_resources(),
											 this->theme_ctx_.font_scale_map, 12.0f))
	{
		this->glyph_bake_failed_ = true;
		this->last_failed_bake_glyphs_ = count;
		if (!this->glyph_atlas_.last_error().empty())
		{
			record_diagnostics_line("Glyph atlas bake failed: " + this->glyph_atlas_.last_error());
		}
	}
	else
	{
		this->glyph_bake_failed_ = false;
		if (this->glyph_atlas_.downgraded_slot_count() > 0u ||
			!this->glyph_atlas_.last_error().empty())
		{
			record_diagnostics_line("Glyph atlas notice: " + this->glyph_atlas_.last_error());
		}
	}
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
		if (w >= min_desktop_client_width && h >= min_desktop_client_height &&
			(w != this->desktop_prefs_.client_width || h != this->desktop_prefs_.client_height))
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
} // namespace manaclub::game
