#include "game/states/settings_state.h"

#include "engine/app/content_root.h"
#include "engine/core/state_context.h"
#include "engine/math/rectanglef.h"
#include "engine/render/render_resources.h"
#include "game/card_renderer.h"
#include "game/desktop_prefs.h"
#include "game/diagnostics_log.h"
#include "game/platform_transfer.h"
#include "game/resume_io.h"
#include "game/save_io.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace manaclub::game
{
namespace
{
	using Category = SettingsState::Category;

	constexpr float panel_x = 12.0f;
	constexpr float panel_w = 264.0f;
	constexpr float header_y = 6.0f;
	constexpr float header_h = 32.0f;

	constexpr float tabs_y = 42.0f;
	constexpr float tabs_h = 22.0f;
	constexpr float tab_gap = 4.0f;
	constexpr std::array<float, 4> tab_widths = {56.0f, 68.0f, 72.0f, 56.0f};
	constexpr std::array<const char*, 4> tab_labels = {
		"AUDIO",
		"DISPLAY",
		"ACCESS",
		"DATA",
	};
	constexpr std::array<const char*, 4> tab_spoken_names = {
		"Audio",
		"Display",
		"Accessibility",
		"Data",
	};

	constexpr float body_y = 68.0f;
	constexpr float body_bottom_base = 412.0f;
	constexpr float preview_h = 64.0f;
	constexpr float preview_gap = 4.0f;

	constexpr float content_x = 18.0f;
	constexpr float content_w = 246.0f;
	constexpr float scrollbar_x = 267.0f;
	constexpr float scrollbar_w = 4.0f;

	constexpr float toast_y_base = 416.0f;
	constexpr float toast_h = 24.0f;
	constexpr float back_y_base = 446.0f;
	constexpr float back_h = 44.0f;

	constexpr float wheel_scroll_step = 28.0f;
	constexpr float slider_hit_pad_y = 3.0f;

	const labrador::RectangleF modal_panel_base(20.0f, 158.0f, 248.0f, 192.0f);
	const labrador::RectangleF modal_confirm_btn_base(30.0f, 294.0f, 116.0f, 40.0f);
	const labrador::RectangleF modal_cancel_btn_base(152.0f, 294.0f, 106.0f, 40.0f);

	float modal_offset_y(float eh) noexcept
	{
		return std::floor(std::max(0.0f, eh) * 0.5f);
	}

	const char* display_filter_name(world::DisplayFilter filter) noexcept
	{
		switch (filter)
		{
		case world::DisplayFilter::off:
			return "Off";
		case world::DisplayFilter::lcd:
			return "LCD";
		case world::DisplayFilter::crt:
			return "CRT";
		}
		return "Off";
	}

	struct ThemeChoice
	{
		std::string id;
		std::string label;
	};

	std::vector<ThemeChoice> build_mood_theme_choices(const world::PackData& pack)
	{
		std::vector<ThemeChoice> out;
		out.push_back(ThemeChoice{"", "DEFAULT"});
		auto push_unique_choice = [&](const std::string& id, const std::string& name)
		{
			if (id.empty() || id == "neutral")
			{
				return;
			}
			for (const ThemeChoice& existing : out)
			{
				if (existing.id == id)
				{
					return;
				}
			}
			out.push_back(ThemeChoice{id, name.empty() ? id : name});
		};
		for (const world::MoodThemeDef& mood : pack.palette.moods)
		{
			push_unique_choice(mood.id, mood.name);
		}
		for (const MoodParams& preset : builtin_mood_presets())
		{
			push_unique_choice(preset.id, preset.name);
		}
		return out;
	}

	std::string resolve_mood_label(const world::PackData& pack, std::string_view mood_id)
	{
		if (mood_id.empty() || mood_id == "neutral")
		{
			return "DEFAULT";
		}
		for (const ThemeChoice& choice : build_mood_theme_choices(pack))
		{
			if (choice.id == mood_id)
			{
				return choice.label;
			}
		}
		return std::string(mood_id);
	}

	std::vector<ThemeChoice> build_locale_choices(const world::PackData& pack)
	{
		std::vector<ThemeChoice> out;
		out.push_back(ThemeChoice{"", "DEFAULT"});
		for (const world::LocaleManifestEntry& entry : pack.locale_entries)
		{
			if (entry.code.empty())
			{
				continue;
			}
			bool duplicate = false;
			for (const ThemeChoice& existing : out)
			{
				if (existing.id == entry.code)
				{
					duplicate = true;
					break;
				}
			}
			if (!duplicate)
			{
				out.push_back(ThemeChoice{
					entry.code, entry.display_name.empty() ? entry.code : entry.display_name});
			}
		}
		return out;
	}

	std::string resolve_locale_label(const world::PackData& pack, std::string_view code)
	{
		if (code.empty())
		{
			return "DEFAULT";
		}
		for (const ThemeChoice& choice : build_locale_choices(pack))
		{
			if (choice.id == code)
			{
				return choice.label;
			}
		}
		return std::string(code);
	}

	std::string format_toggle_aria(const char* name, bool enabled_state)
	{
		return std::string(name) + (enabled_state ? ": ON" : ": OFF");
	}

	std::string flatten_newlines(std::string_view text)
	{
		std::string out;
		out.reserve(text.size());
		for (const char ch : text)
		{
			if (ch == '\n')
			{
				if (!out.empty() && out.back() != ' ')
				{
					out += ", ";
				}
			}
			else if (ch != '\r')
			{
				out.push_back(ch);
			}
		}
		return out;
	}

	std::string build_import_summary(const world::CampaignSave& imported,
									 const GameSession& session)
	{
		std::string summary = "Incoming: " + std::to_string(imported.wins) + "W-" +
							  std::to_string(imported.losses) + "L";
		if (imported.draws > 0)
		{
			summary += "-" + std::to_string(imported.draws) + "D";
		}
		summary += "\nBadges: " + std::to_string(imported.earned_badge_club_ids.size()) + "/" +
				   std::to_string(session.pack.clubs.size());
		summary += "\n" + session.pack.currency_name + ": " + std::to_string(imported.currency);
		if (session.has_existing_save)
		{
			summary += "\nReplaces current save.";
		}
		return summary;
	}

	std::array<labrador::RectangleF, 4> tab_rects() noexcept
	{
		std::array<labrador::RectangleF, 4> rects{};
		float x = panel_x;
		for (std::size_t i = 0; i < 4; ++i)
		{
			rects[i] = labrador::RectangleF(x, tabs_y, tab_widths[i], tabs_h);
			x += tab_widths[i] + tab_gap;
		}
		return rects;
	}

	labrador::RectangleF body_panel_rect(float eh) noexcept
	{
		return labrador::RectangleF(panel_x, body_y, panel_w, (body_bottom_base + eh) - body_y);
	}

	labrador::RectangleF preview_strip_rect() noexcept
	{
		return labrador::RectangleF(content_x, body_y + 5.0f, content_w, preview_h);
	}

	labrador::RectangleF scroll_clip_rect(Category category, float eh) noexcept
	{
		const float top = (category == Category::accessibility)
							  ? (body_y + 5.0f + preview_h + preview_gap)
							  : (body_y + 3.0f);
		const float bottom = body_bottom_base + eh - 3.0f;
		return labrador::RectangleF(panel_x + 2.0f, top, panel_w - 4.0f,
									std::max(1.0f, bottom - top));
	}

	labrador::RectangleF toast_rect(float eh) noexcept
	{
		return labrador::RectangleF(14.0f, toast_y_base + eh, 260.0f, toast_h);
	}

	struct FooterRects
	{
		labrador::RectangleF back{};
		labrador::RectangleF scroll_up{};
		labrador::RectangleF scroll_down{};
		bool has_scroll_buttons = false;
	};

	FooterRects footer_rects(float eh, float max_scroll) noexcept
	{
		FooterRects out;
		const float y = back_y_base + eh;
		if (max_scroll > 0.5f)
		{
			out.has_scroll_buttons = true;
			out.back = labrador::RectangleF(20.0f, y, 152.0f, back_h);
			out.scroll_up = labrador::RectangleF(176.0f, y, 44.0f, back_h);
			out.scroll_down = labrador::RectangleF(224.0f, y, 44.0f, back_h);
		}
		else
		{
			out.back = labrador::RectangleF(20.0f, y, 248.0f, back_h);
		}
		return out;
	}

	bool is_legacy_all_muted(const world::CampaignSave& save) noexcept
	{
		return save.muted && !save.sfx_muted && !save.music_muted;
	}

	bool effective_sfx_muted(const world::CampaignSave& save) noexcept
	{
		return is_legacy_all_muted(save) || save.sfx_muted;
	}

	bool effective_music_muted(const world::CampaignSave& save) noexcept
	{
		return is_legacy_all_muted(save) || save.music_muted;
	}

	float step_volume(float current, int step_delta) noexcept
	{
		const int step = std::clamp(
			static_cast<int>(std::lround(std::clamp(current, 0.0f, 1.0f) * 10.0f)) + step_delta, 0,
			10);
		return static_cast<float>(step) * 0.1f;
	}

	float scrub_volume_from_x(const labrador::RectangleF& bar_rect, float x) noexcept
	{
		const float inner_x = bar_rect.x + 3.0f;
		const float inner_w = std::max(1.0f, bar_rect.width - 6.0f);
		const float t = std::clamp((x - inner_x) / inner_w, 0.0f, 1.0f);
		const int step = std::clamp(static_cast<int>(std::lround(t * 10.0f)), 0, 10);
		return static_cast<float>(step) * 0.1f;
	}

	int volume_percent(float value) noexcept
	{
		return static_cast<int>(std::lround(std::clamp(value, 0.0f, 1.0f) * 100.0f));
	}

	labrador::RectangleF pad_rect_y(const labrador::RectangleF& rect, float pad_y) noexcept
	{
		return labrador::RectangleF(rect.x, rect.y - pad_y, rect.width, rect.height + pad_y * 2.0f);
	}

	labrador::RectangleF shift_rect_y(const labrador::RectangleF& rect, float dy) noexcept
	{
		return labrador::RectangleF(rect.x, rect.y + dy, rect.width, rect.height);
	}

	labrador::RectangleI intersect_clip(const std::optional<labrador::RectangleI>& prev,
										const labrador::RectangleI& next) noexcept
	{
		if (!prev.has_value())
		{
			return next;
		}
		const int x0 = std::max(prev->x, next.x);
		const int y0 = std::max(prev->y, next.y);
		const int x1 = std::min(prev->x + prev->width, next.x + next.width);
		const int y1 = std::min(prev->y + prev->height, next.y + next.height);
		return labrador::RectangleI(x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0));
	}

	void draw_volume_bar(labrador::DrawList& list, const labrador::RectangleF& rect, float volume,
						 bool muted, bool scrubbing, const PaletteColours& palette)
	{
		draw_panel(list, rect, scrubbing ? palette.accent : palette.border, palette.bg, 1.5f);
		const int filled_steps = std::clamp(
			static_cast<int>(std::lround(std::clamp(volume, 0.0f, 1.0f) * 10.0f)), 0, 10);
		constexpr int total_steps = 10;
		const float inner_x = rect.x + 3.0f;
		const float inner_y = rect.y + 3.0f;
		const float inner_w = rect.width - 6.0f;
		const float inner_h = rect.height - 6.0f;
		const float gap = 2.0f;
		const float seg_w =
			(inner_w - gap * static_cast<float>(total_steps - 1)) / static_cast<float>(total_steps);

		const labrador::Colour fill_colour = muted ? palette.text_muted : palette.accent;
		for (int i = 0; i < total_steps; ++i)
		{
			const float sx = inner_x + static_cast<float>(i) * (seg_w + gap);
			list.draw_rect(labrador::RectangleF(sx, inner_y, seg_w, inner_h),
						   i < filled_steps ? fill_colour : palette.panel_alt);
		}
	}

	enum class ControlId : std::uint8_t
	{
		tab_bar,
		// Audio
		sfx_slider,
		sfx_mute,
		music_slider,
		music_mute,
		mute_all,
		adaptive_bgm,
		// Display
		filter_row,
		scaling_row,
		window_mode_row,
		window_scale_row,
		vsync_toggle,
		ai_speed,
		mood_theme,
		// Accessibility
		colorblind,
		high_contrast,
		large_text,
		tap_only,
		left_handed,
		reduce_motion,
		rumble,
		casual_assist,
		auto_resume,
		language,
		// Data
		packs,
		refresh_packs,
		reload_pack,
		export_save,
		import_save,
		export_diagnostics,
		reset_save,
		// Footer
		back,
	};

	struct PackSummary
	{
		std::size_t valid_count = 0;
		std::size_t quarantined_count = 0;
		std::string first_quarantined_error;
	};

	PackSummary summarize_packs(const std::vector<StagedPackInfo>& packs)
	{
		PackSummary out;
		for (const StagedPackInfo& info : packs)
		{
			if (info.valid)
			{
				++out.valid_count;
			}
			else
			{
				++out.quarantined_count;
				if (out.first_quarantined_error.empty())
				{
					out.first_quarantined_error = !info.error_summary.empty()
													  ? (info.id + ": " + info.error_summary)
													  : info.id;
				}
			}
		}
		return out;
	}

	// Local coordinates inside the scrollable viewport (y = 0 at top of content).
	struct TabLayout
	{
		float content_height = 0.0f;
		// Audio
		labrador::RectangleF sfx_label_rect{};
		labrador::RectangleF sfx_row_rect{};
		labrador::RectangleF sfx_minus{};
		labrador::RectangleF sfx_bar{};
		labrador::RectangleF sfx_plus{};
		labrador::RectangleF sfx_mute{};
		labrador::RectangleF music_label_rect{};
		labrador::RectangleF music_row_rect{};
		labrador::RectangleF music_minus{};
		labrador::RectangleF music_bar{};
		labrador::RectangleF music_plus{};
		labrador::RectangleF music_mute{};
		labrador::RectangleF mute_all{};
		labrador::RectangleF adaptive_bgm_btn{};
		labrador::RectangleF audio_status_rect{};
		labrador::RectangleF audio_tip_rect{};
		// Display
		labrador::RectangleF filter_label_rect{};
		labrador::RectangleF filter_row_rect{};
		std::array<labrador::RectangleF, 3> filter_btns{};
		labrador::RectangleF scaling_label_rect{};
		labrador::RectangleF scaling_row_rect{};
		std::array<labrador::RectangleF, 2> scaling_btns{};
		labrador::RectangleF window_mode_label_rect{};
		labrador::RectangleF window_mode_row_rect{};
		std::array<labrador::RectangleF, 2> window_mode_btns{};
		labrador::RectangleF window_scale_label_rect{};
		labrador::RectangleF window_scale_row_rect{};
		std::array<labrador::RectangleF, 3> window_scale_btns{};
		labrador::RectangleF client_size_rect{};
		labrador::RectangleF vsync_btn{};
		labrador::RectangleF web_display_note_rect{};
		labrador::RectangleF gameplay_label_rect{};
		labrador::RectangleF ai_speed_btn{};
		labrador::RectangleF mood_theme_btn{};
		// Accessibility
		labrador::RectangleF colorblind_btn{};
		labrador::RectangleF high_contrast_btn{};
		labrador::RectangleF large_text_btn{};
		labrador::RectangleF tap_only_btn{};
		labrador::RectangleF left_handed_btn{};
		labrador::RectangleF reduce_motion_btn{};
		labrador::RectangleF rumble_btn{};
		labrador::RectangleF rumble_note_rect{};
		bool show_rumble_note = false;
		labrador::RectangleF casual_assist_btn{};
		labrador::RectangleF auto_resume_btn{};
		labrador::RectangleF language_btn{};
		// Data
		labrador::RectangleF pack_header_rect{};
		labrador::RectangleF pack_name_rect{};
		labrador::RectangleF packs_btn{};
		labrador::RectangleF refresh_packs_btn{};
		labrador::RectangleF reload_pack_btn{};
		labrador::RectangleF quarantined_note_rect{};
		bool show_quarantined_note = false;
		labrador::RectangleF backup_header_rect{};
		labrador::RectangleF export_btn{};
		labrador::RectangleF import_btn{};
		labrador::RectangleF export_diag_btn{};
		labrador::RectangleF danger_panel_rect{};
		labrador::RectangleF reset_btn{};

		std::vector<ControlId> focus_items;
	};

	TabLayout build_tab_layout(Category category, bool show_rumble_note, bool show_quarantined_note,
							   bool allow_reset_save)
	{
		TabLayout layout;
		layout.focus_items.push_back(ControlId::tab_bar);

		if (category == Category::audio)
		{
			float y = 6.0f;
			layout.sfx_label_rect = labrador::RectangleF(content_x, y, content_w, 15.0f);
			y += 17.0f;
			layout.sfx_row_rect = labrador::RectangleF(content_x, y, content_w, 22.0f);
			layout.sfx_minus = labrador::RectangleF(content_x, y, 36.0f, 22.0f);
			layout.sfx_bar = labrador::RectangleF(content_x + 40.0f, y + 2.0f, 166.0f, 18.0f);
			layout.sfx_plus = labrador::RectangleF(content_x + 210.0f, y, 36.0f, 22.0f);
			layout.focus_items.push_back(ControlId::sfx_slider);
			y += 27.0f;

			layout.sfx_mute = labrador::RectangleF(content_x, y, content_w, 24.0f);
			layout.focus_items.push_back(ControlId::sfx_mute);
			y += 35.0f;

			layout.music_label_rect = labrador::RectangleF(content_x, y, content_w, 15.0f);
			y += 17.0f;
			layout.music_row_rect = labrador::RectangleF(content_x, y, content_w, 22.0f);
			layout.music_minus = labrador::RectangleF(content_x, y, 36.0f, 22.0f);
			layout.music_bar = labrador::RectangleF(content_x + 40.0f, y + 2.0f, 166.0f, 18.0f);
			layout.music_plus = labrador::RectangleF(content_x + 210.0f, y, 36.0f, 22.0f);
			layout.focus_items.push_back(ControlId::music_slider);
			y += 27.0f;

			layout.music_mute = labrador::RectangleF(content_x, y, content_w, 24.0f);
			layout.focus_items.push_back(ControlId::music_mute);
			y += 34.0f;

			layout.mute_all = labrador::RectangleF(content_x, y, content_w, 24.0f);
			layout.focus_items.push_back(ControlId::mute_all);
			y += 29.0f;

			layout.adaptive_bgm_btn = labrador::RectangleF(content_x, y, content_w, 24.0f);
			layout.focus_items.push_back(ControlId::adaptive_bgm);
			y += 32.0f;

			layout.audio_status_rect = labrador::RectangleF(content_x, y, content_w, 15.0f);
			y += 18.0f;
			layout.audio_tip_rect = labrador::RectangleF(content_x, y, content_w, 14.0f);
			y += 20.0f;
			layout.content_height = y;
		}
		else if (category == Category::display)
		{
			float y = 6.0f;
			layout.filter_label_rect = labrador::RectangleF(content_x, y, content_w, 13.0f);
			y += 15.0f;
			layout.filter_row_rect = labrador::RectangleF(content_x, y, content_w, 24.0f);
			layout.filter_btns = {{
				labrador::RectangleF(content_x, y, 79.0f, 24.0f),
				labrador::RectangleF(content_x + 83.0f, y, 80.0f, 24.0f),
				labrador::RectangleF(content_x + 167.0f, y, 79.0f, 24.0f),
			}};
			layout.focus_items.push_back(ControlId::filter_row);
			y += 31.0f;

			layout.scaling_label_rect = labrador::RectangleF(content_x, y, content_w, 13.0f);
			y += 15.0f;
			layout.scaling_row_rect = labrador::RectangleF(content_x, y, content_w, 24.0f);
			layout.scaling_btns = {{
				labrador::RectangleF(content_x, y, 121.0f, 24.0f),
				labrador::RectangleF(content_x + 125.0f, y, 121.0f, 24.0f),
			}};
			layout.focus_items.push_back(ControlId::scaling_row);
			y += 31.0f;

#if !defined(__EMSCRIPTEN__)
			layout.window_mode_label_rect = labrador::RectangleF(content_x, y, content_w, 13.0f);
			y += 15.0f;
			layout.window_mode_row_rect = labrador::RectangleF(content_x, y, content_w, 24.0f);
			layout.window_mode_btns = {{
				labrador::RectangleF(content_x, y, 121.0f, 24.0f),
				labrador::RectangleF(content_x + 125.0f, y, 121.0f, 24.0f),
			}};
			layout.focus_items.push_back(ControlId::window_mode_row);
			y += 31.0f;

			layout.window_scale_label_rect = labrador::RectangleF(content_x, y, content_w, 13.0f);
			y += 15.0f;
			layout.window_scale_row_rect = labrador::RectangleF(content_x, y, content_w, 24.0f);
			layout.window_scale_btns = {{
				labrador::RectangleF(content_x, y, 79.0f, 24.0f),
				labrador::RectangleF(content_x + 83.0f, y, 80.0f, 24.0f),
				labrador::RectangleF(content_x + 167.0f, y, 79.0f, 24.0f),
			}};
			layout.focus_items.push_back(ControlId::window_scale_row);
			y += 27.0f;

			layout.client_size_rect = labrador::RectangleF(content_x, y, content_w, 14.0f);
			y += 18.0f;

			layout.vsync_btn = labrador::RectangleF(content_x, y, content_w, 24.0f);
			layout.focus_items.push_back(ControlId::vsync_toggle);
			y += 33.0f;
#else
			layout.web_display_note_rect = labrador::RectangleF(content_x, y, content_w, 28.0f);
			y += 34.0f;
#endif

			layout.gameplay_label_rect = labrador::RectangleF(content_x, y, content_w, 13.0f);
			y += 15.0f;
			layout.ai_speed_btn = labrador::RectangleF(content_x, y, content_w, 24.0f);
			layout.focus_items.push_back(ControlId::ai_speed);
			y += 28.0f;

			layout.mood_theme_btn = labrador::RectangleF(content_x, y, content_w, 24.0f);
			layout.focus_items.push_back(ControlId::mood_theme);
			y += 30.0f;
			layout.content_height = y;
		}
		else if (category == Category::accessibility)
		{
			layout.show_rumble_note = show_rumble_note;
			float y = 3.0f;
			constexpr float btn_h = 24.0f;
			constexpr float gap = 4.0f;

			layout.colorblind_btn = labrador::RectangleF(content_x, y, content_w, btn_h);
			layout.focus_items.push_back(ControlId::colorblind);
			y += btn_h + gap;

			layout.high_contrast_btn = labrador::RectangleF(content_x, y, content_w, btn_h);
			layout.focus_items.push_back(ControlId::high_contrast);
			y += btn_h + gap;

			layout.large_text_btn = labrador::RectangleF(content_x, y, content_w, btn_h);
			layout.focus_items.push_back(ControlId::large_text);
			y += btn_h + gap;

			layout.tap_only_btn = labrador::RectangleF(content_x, y, content_w, btn_h);
			layout.focus_items.push_back(ControlId::tap_only);
			y += btn_h + gap;

			layout.left_handed_btn = labrador::RectangleF(content_x, y, content_w, btn_h);
			layout.focus_items.push_back(ControlId::left_handed);
			y += btn_h + gap;

			layout.reduce_motion_btn = labrador::RectangleF(content_x, y, content_w, btn_h);
			layout.focus_items.push_back(ControlId::reduce_motion);
			y += btn_h + gap;

			layout.rumble_btn = labrador::RectangleF(content_x, y, content_w, btn_h);
			layout.focus_items.push_back(ControlId::rumble);
			y += btn_h + gap;

			if (show_rumble_note)
			{
				layout.rumble_note_rect =
					labrador::RectangleF(content_x, y - 2.0f, content_w, 12.0f);
				y += 13.0f;
			}

			layout.casual_assist_btn = labrador::RectangleF(content_x, y, content_w, btn_h);
			layout.focus_items.push_back(ControlId::casual_assist);
			y += btn_h + gap;

			layout.auto_resume_btn = labrador::RectangleF(content_x, y, content_w, btn_h);
			layout.focus_items.push_back(ControlId::auto_resume);
			y += btn_h + gap;

			layout.language_btn = labrador::RectangleF(content_x, y, content_w, btn_h);
			layout.focus_items.push_back(ControlId::language);
			y += btn_h + 6.0f;

			layout.content_height = y;
		}
		else // Category::data
		{
			layout.show_quarantined_note = show_quarantined_note;
			float y = 6.0f;
			layout.pack_header_rect = labrador::RectangleF(content_x, y, content_w, 13.0f);
			y += 15.0f;
			layout.pack_name_rect = labrador::RectangleF(content_x, y, content_w, 13.0f);
			y += 16.0f;

			layout.packs_btn = labrador::RectangleF(content_x, y, content_w, 25.0f);
			layout.focus_items.push_back(ControlId::packs);
			y += 29.0f;

#if !defined(__EMSCRIPTEN__)
			layout.refresh_packs_btn = labrador::RectangleF(content_x, y, 121.0f, 25.0f);
			layout.reload_pack_btn = labrador::RectangleF(content_x + 125.0f, y, 121.0f, 25.0f);
			layout.focus_items.push_back(ControlId::refresh_packs);
			layout.focus_items.push_back(ControlId::reload_pack);
#else
			layout.refresh_packs_btn = labrador::RectangleF(content_x, y, content_w, 25.0f);
			layout.focus_items.push_back(ControlId::refresh_packs);
#endif
			y += 30.0f;

			if (show_quarantined_note)
			{
				layout.quarantined_note_rect = labrador::RectangleF(content_x, y, content_w, 13.0f);
				y += 17.0f;
			}
			y += 6.0f;

			layout.backup_header_rect = labrador::RectangleF(content_x, y, content_w, 13.0f);
			y += 16.0f;
			layout.export_btn = labrador::RectangleF(content_x, y, 121.0f, 26.0f);
			layout.import_btn = labrador::RectangleF(content_x + 125.0f, y, 121.0f, 26.0f);
			layout.focus_items.push_back(ControlId::export_save);
			layout.focus_items.push_back(ControlId::import_save);
			y += 31.0f;

			layout.export_diag_btn = labrador::RectangleF(content_x, y, content_w, 26.0f);
			layout.focus_items.push_back(ControlId::export_diagnostics);
			y += 34.0f;

			if (allow_reset_save)
			{
				layout.danger_panel_rect = labrador::RectangleF(content_x, y, content_w, 46.0f);
				layout.reset_btn =
					labrador::RectangleF(content_x + 8.0f, y + 6.0f, content_w - 16.0f, 34.0f);
				layout.focus_items.push_back(ControlId::reset_save);
				y += 54.0f;
			}
			layout.content_height = y;
		}

		layout.focus_items.push_back(ControlId::back);
		return layout;
	}

	bool control_local_rect(const TabLayout& layout, ControlId id,
							labrador::RectangleF& out) noexcept
	{
		switch (id)
		{
		case ControlId::sfx_slider:
			out = layout.sfx_row_rect;
			return true;
		case ControlId::sfx_mute:
			out = layout.sfx_mute;
			return true;
		case ControlId::music_slider:
			out = layout.music_row_rect;
			return true;
		case ControlId::music_mute:
			out = layout.music_mute;
			return true;
		case ControlId::mute_all:
			out = layout.mute_all;
			return true;
		case ControlId::adaptive_bgm:
			out = layout.adaptive_bgm_btn;
			return true;
		case ControlId::filter_row:
			out = layout.filter_row_rect;
			return true;
		case ControlId::scaling_row:
			out = layout.scaling_row_rect;
			return true;
		case ControlId::window_mode_row:
			out = layout.window_mode_row_rect;
			return true;
		case ControlId::window_scale_row:
			out = layout.window_scale_row_rect;
			return true;
		case ControlId::vsync_toggle:
			out = layout.vsync_btn;
			return true;
		case ControlId::ai_speed:
			out = layout.ai_speed_btn;
			return true;
		case ControlId::mood_theme:
			out = layout.mood_theme_btn;
			return true;
		case ControlId::colorblind:
			out = layout.colorblind_btn;
			return true;
		case ControlId::high_contrast:
			out = layout.high_contrast_btn;
			return true;
		case ControlId::large_text:
			out = layout.large_text_btn;
			return true;
		case ControlId::tap_only:
			out = layout.tap_only_btn;
			return true;
		case ControlId::left_handed:
			out = layout.left_handed_btn;
			return true;
		case ControlId::reduce_motion:
			out = layout.reduce_motion_btn;
			return true;
		case ControlId::rumble:
			out = layout.rumble_btn;
			return true;
		case ControlId::casual_assist:
			out = layout.casual_assist_btn;
			return true;
		case ControlId::auto_resume:
			out = layout.auto_resume_btn;
			return true;
		case ControlId::language:
			out = layout.language_btn;
			return true;
		case ControlId::packs:
			out = layout.packs_btn;
			return true;
		case ControlId::refresh_packs:
			out = layout.refresh_packs_btn;
			return true;
		case ControlId::reload_pack:
			out = layout.reload_pack_btn;
			return true;
		case ControlId::export_save:
			out = layout.export_btn;
			return true;
		case ControlId::import_save:
			out = layout.import_btn;
			return true;
		case ControlId::export_diagnostics:
			out = layout.export_diag_btn;
			return true;
		case ControlId::reset_save:
			out = layout.reset_btn;
			return true;
		case ControlId::tab_bar:
		case ControlId::back:
			return false;
		}
		return false;
	}

	float compute_max_scroll(const TabLayout& layout, const labrador::RectangleF& clip) noexcept
	{
		return std::max(0.0f, layout.content_height - clip.height);
	}

	std::string format_rumble_aria(const world::CampaignSave& save)
	{
		if (!save.rumble_enabled)
		{
			return "Rumble: OFF";
		}
		return save.reduce_motion ? "Rumble: ON, muted by Reduce Motion" : "Rumble: ON";
	}

	std::string format_window_scale_aria(const GameSession& session)
	{
		const DesktopPrefs& dp = session.desktop_prefs();
		for (int s = desktop_window_preset_scale_min; s <= desktop_window_preset_scale_max; ++s)
		{
			const labrador::Vector2I sz = desktop_window_preset_size(s);
			if (dp.client_width == sz.x && dp.client_height == sz.y)
			{
				return "Window scale: " + std::to_string(s) + "x";
			}
		}
		return "Window scale: " + std::to_string(dp.client_width) + "x" +
			   std::to_string(dp.client_height);
	}

	std::string describe_control_for_aria(ControlId id, Category category,
										  const GameSession& session, bool allow_pack_switch,
										  bool has_pack_select_callback, const PackSummary& packs)
	{
		const world::CampaignSave& save = session.save;
		switch (id)
		{
		case ControlId::tab_bar:
		{
			const std::size_t idx = std::min<std::size_t>(static_cast<std::size_t>(category),
														  tab_spoken_names.size() - 1);
			return std::string("Category tabs. ") + tab_spoken_names[idx] +
				   " tab selected. Left or right to switch.";
		}
		case ControlId::sfx_slider:
		{
			std::string msg = "SFX volume " + std::to_string(volume_percent(save.sfx_volume)) + "%";
			if (effective_sfx_muted(save))
			{
				msg += ", muted";
			}
			return msg;
		}
		case ControlId::sfx_mute:
			return format_toggle_aria("SFX mute", effective_sfx_muted(save));
		case ControlId::music_slider:
		{
			std::string msg =
				"Music volume " + std::to_string(volume_percent(save.music_volume)) + "%";
			if (effective_music_muted(save))
			{
				msg += ", muted";
			}
			return msg;
		}
		case ControlId::music_mute:
			return format_toggle_aria("Music mute", effective_music_muted(save));
		case ControlId::mute_all:
			return format_toggle_aria("Mute all",
									  effective_sfx_muted(save) && effective_music_muted(save));
		case ControlId::adaptive_bgm:
			return format_toggle_aria("Adaptive BGM", save.adaptive_bgm_enabled);
		case ControlId::filter_row:
			return std::string("Post-FX filter: ") + display_filter_name(save.display_filter);
		case ControlId::scaling_row:
			return session.scaling_mode() == ScalingMode::integer_pixel
					   ? "Scaling mode: Integer"
					   : "Scaling mode: Aspect fit";
		case ControlId::window_mode_row:
		{
			const bool is_fs = (session.app != nullptr) ? session.app->fullscreen()
														: session.desktop_prefs().fullscreen;
			return is_fs ? "Window mode: Borderless fullscreen" : "Window mode: Windowed";
		}
		case ControlId::window_scale_row:
			return format_window_scale_aria(session);
		case ControlId::vsync_toggle:
			return format_toggle_aria("VSync", session.desktop_prefs().vsync);
		case ControlId::ai_speed:
			return save.ai_speed == world::AiSpeed::fast ? "AI speed: Fast" : "AI speed: Normal";
		case ControlId::mood_theme:
			return "Mood theme: " + resolve_mood_label(session.pack, save.active_mood_id);
		case ControlId::colorblind:
			return format_toggle_aria("Colorblind mode", save.colorblind_mode);
		case ControlId::high_contrast:
			return format_toggle_aria("High contrast", save.high_contrast);
		case ControlId::large_text:
			return format_toggle_aria("Large text", save.large_text);
		case ControlId::tap_only:
			return format_toggle_aria("Tap-only mode", save.tap_only_mode);
		case ControlId::left_handed:
			return format_toggle_aria("Left-handed HUD", save.left_handed_hud);
		case ControlId::reduce_motion:
			return format_toggle_aria("Reduce motion", save.reduce_motion);
		case ControlId::rumble:
			return format_rumble_aria(save);
		case ControlId::casual_assist:
			return format_toggle_aria("Casual assist", save.casual_assist);
		case ControlId::auto_resume:
			return format_toggle_aria("Auto-resume", save.auto_resume_on_launch);
		case ControlId::language:
			return "Language: " + resolve_locale_label(session.pack, save.active_locale);
		case ControlId::packs:
			if (!allow_pack_switch)
			{
				return "Packs, locked in duel";
			}
			if (has_pack_select_callback)
			{
				return "Packs, " + std::to_string(packs.valid_count) + " installed";
			}
			if (packs.valid_count >= 2)
			{
				return "Pack: " + session.pack.display_name;
			}
			return "Packs, 1 installed";
		case ControlId::refresh_packs:
			return "Refresh packs";
		case ControlId::reload_pack:
			return "Reload pack, F5";
		case ControlId::export_save:
			return "Export save";
		case ControlId::import_save:
			return allow_pack_switch ? "Import save" : "Import save, locked in duel";
		case ControlId::export_diagnostics:
			return "Export diagnostics";
		case ControlId::reset_save:
			return "Reset save";
		case ControlId::back:
			return "Back";
		}
		return {};
	}

	void draw_toggle_button(labrador::DrawList& list, const labrador::RenderResources& resources,
							labrador::FontHandle font, const labrador::RectangleF& rect,
							const char* name, bool enabled_state, const PaletteColours& palette)
	{
		std::string label(name);
		label += enabled_state ? ": ON" : ": OFF";
		draw_button(list, resources, font, rect, label, palette, true, enabled_state, false);
	}

	void draw_accessibility_preview(labrador::DrawList& list,
									const labrador::RenderResources& resources,
									const GameSession& session, const PaletteColours& palette)
	{
		const labrador::RectangleF box = preview_strip_rect();
		draw_panel(list, box, palette.border, palette.panel_alt,
				   high_contrast_mode() ? 2.0f : 1.5f);

		const bool mirrored = session.save.left_handed_hud;
		const float cam_scale = list.camera().scale;
		const labrador::FontHandle preview_font = route_accessible_font(session.small_font);

		constexpr std::array<rules::ManaColor, 5> colors = {
			rules::ManaColor::white, rules::ManaColor::blue,  rules::ManaColor::black,
			rules::ManaColor::red,	 rules::ManaColor::green,
		};
		constexpr std::array<const char*, 5> symbols = {"W", "U", "B", "R", "G"};

		const float pip_cy = box.y + 13.5f;
		const float pip_start_x = mirrored ? (box.x + box.width - 70.0f) : (box.x + 12.0f);
		for (std::size_t i = 0; i < colors.size(); ++i)
		{
			const std::size_t c_idx = rules::color_index(colors[i]);
			const float cx = pip_start_x + static_cast<float>(i) * 14.5f;
			draw_mana_pip(list, resources, session.small_font, labrador::Vector2F(cx, pip_cy),
						  palette.mana_colors[c_idx], symbols[i], 5.0f, colors[i]);
		}

		const labrador::RectangleF pt_rect(mirrored ? (box.x + 64.0f) : (box.x + box.width - 90.0f),
										   box.y + 6.0f, 28.0f, 15.0f);
		const labrador::RectangleF trade_rect(
			mirrored ? (box.x + 6.0f) : (box.x + box.width - 59.0f), box.y + 6.0f, 53.0f, 15.0f);

		draw_panel(list, pt_rect, palette.border, palette.bg, 1.0f);
		draw_centered_text(list, resources, session.small_font, pt_rect, "3/2", palette.text);
		draw_combat_trade_badge(list, resources, session.small_font, trade_rect, false, true, 0,
								palette);

		const labrador::RectangleF tag_rect(mirrored ? (box.x + 96.0f) : (box.x + 82.0f),
											box.y + 6.0f, 70.0f, 15.0f);
		std::string tag = "PREVIEW";
		if (mirrored)
		{
			tag = "LH PREVIEW";
		}
		else if (session.save.tap_only_mode)
		{
			tag = "TAP PREVIEW";
		}
		draw_centered_text(
			list, resources, session.small_font, tag_rect,
			truncate_text(resources, session.small_font, tag, tag_rect.width, cam_scale),
			palette.text_muted);

		// Divider
		list.draw_rect(labrador::RectangleF(box.x + 6.0f, box.y + 24.0f, box.width - 12.0f, 1.0f),
					   palette.border);

		// Sample rules text clipped inside preview panel
		const labrador::RectangleF rules_rect(box.x + 6.0f, box.y + 27.0f, box.width - 12.0f,
											  box.height - 31.0f);
		const std::optional<labrador::RectangleI> prev_clip = list.clip_rect();
		const labrador::RectangleI next_clip = intersect_clip(
			prev_clip, world_rect_to_clip(rules_rect, list.camera(), list.viewport()));
		if (next_clip.width > 0 && next_clip.height > 0)
		{
			list.set_clip_rect(next_clip);
			const std::string wrapped =
				wrap_utf8_text(resources, preview_font, "Flying. Deal 2 damage.\nTap: add 1 mana.",
							   rules_rect.width - 2.0f, cam_scale);
			draw_ui_text(list, preview_font, wrapped,
						 labrador::Vector2F(rules_rect.x + 1.0f, rules_rect.y), palette.text);
		}
		if (prev_clip.has_value())
		{
			list.set_clip_rect(*prev_clip);
		}
		else
		{
			list.clear_clip_rect();
		}
	}

	void draw_scrollbar(labrador::DrawList& list, const labrador::RectangleF& clip,
						float content_height, float scroll_offset, float max_scroll, bool dragging,
						const PaletteColours& palette)
	{
		if (max_scroll <= 0.5f || content_height <= clip.height)
		{
			return;
		}
		const labrador::RectangleF track(scrollbar_x, clip.y + 2.0f, scrollbar_w,
										 clip.height - 4.0f);
		list.draw_rect(track, palette.bg);
		const float thumb_h = std::max(18.0f, track.height * (clip.height / content_height));
		const float travel = std::max(0.0f, track.height - thumb_h);
		const float t = std::clamp(scroll_offset / max_scroll, 0.0f, 1.0f);
		const labrador::RectangleF thumb(track.x, track.y + travel * t, track.width, thumb_h);
		list.draw_rect(thumb, dragging ? palette.accent : palette.border);
	}
} // namespace

SettingsState::SettingsState(std::shared_ptr<GameSession> session, bool allow_reset_save,
							 std::function<void()> on_reset_save, bool allow_pack_switch,
							 std::function<void()> on_open_pack_select)
	: session_(std::move(session)), allow_reset_save_(allow_reset_save),
	  reset_save_allowed_(allow_reset_save), on_reset_save_(std::move(on_reset_save)),
	  allow_pack_switch_(allow_pack_switch), on_open_pack_select_(std::move(on_open_pack_select))
{
	if (this->session_ == nullptr)
	{
		throw std::invalid_argument("SettingsState requires a non-null GameSession.");
	}
}

void SettingsState::init()
{
	this->confirm_reset_ = false;
	this->modal_focus_ = 1;
	this->confirm_import_ = false;
	this->import_modal_focus_ = 1;
	this->pending_import_save_.reset();
	this->import_message_.clear();
	this->category_ = Category::audio;
	this->scroll_offset_ = 0.0f;
	this->active_slider_ = SliderTarget::none;
	this->scrolling_drag_ = false;
	this->focus_index_ = 0;
	this->focus_pulse_ = 0.0f;
	this->seen_reload_generation_ = this->session_->reload_generation();
	this->saved_mood_override_ = this->session_->mood_override();
	if (!this->saved_mood_override_.empty())
	{
		this->session_->clear_mood_override();
	}
	this->session_->stop_rumble();
	set_diagnostics_active_pack(!this->session_->active_pack_id.empty()
									? this->session_->active_pack_id
									: this->session_->pack.id);
	this->refresh_view();
	this->session_->announce_accessibility("Settings. Audio tab.", false);
	this->surface_session_warning();
}

void SettingsState::on_activated()
{
	if (this->session_ != nullptr)
	{
		this->session_->set_focus_muted(false);
	}
}

void SettingsState::on_deactivated()
{
	const bool was_scrubbing = this->active_slider_ != SliderTarget::none;
	this->active_slider_ = SliderTarget::none;
	this->scrolling_drag_ = false;
	if (this->session_ != nullptr)
	{
		if (was_scrubbing)
		{
			this->persist_if_saved();
		}
		this->session_->set_focus_muted(true);
	}
}

void SettingsState::surface_session_warning()
{
	const std::string warning = this->session_->take_warning();
	const labrador::SaveSyncStatus sync = labrador::save_sync_status();
	if (sync.state == labrador::SaveSyncState::failed)
	{
		const std::string msg = warning.empty()
									? std::string("Save sync failed! Export a backup.")
									: ("Save sync failed! Export a backup. | " + warning);
		this->show_toast(msg, true, 4.0f);
	}
	else if (sync.state == labrador::SaveSyncState::unavailable)
	{
		const std::string msg = warning.empty()
									? std::string("Browser storage unavailable. Export backups.")
									: ("Browser storage unavailable. Export backups. | " + warning);
		this->show_toast(msg, true, 4.0f);
	}
	else if (!warning.empty())
	{
		this->show_toast(warning, false, 3.6f);
	}
	else if (is_non_standalone_webkit())
	{
		this->show_toast("Safari tip: Add to Home Screen or export backup.", false, 4.0f);
	}
}

void SettingsState::refresh_view()
{
	if (this->session_->app == nullptr)
	{
		return;
	}
	const PortraitView view = this->session_->portrait_view();
	this->viewport_ = view.viewport;
	this->camera_ = view.camera;
	this->view_height_ = view.logical_h;
}

void SettingsState::sync_after_reload()
{
	this->seen_reload_generation_ = this->session_->reload_generation();
	this->active_slider_ = SliderTarget::none;
	this->scrolling_drag_ = false;
	this->refresh_view();
	this->allow_reset_save_ = this->reset_save_allowed_ && this->session_->has_existing_save;
	if (!this->allow_reset_save_ && this->confirm_reset_)
	{
		this->confirm_reset_ = false;
		this->reset_message_.clear();
	}
	if (this->confirm_import_)
	{
		if (!this->allow_pack_switch_ || !this->pending_import_save_.has_value() ||
			this->pending_import_save_->pack_id != this->session_->pack.id)
		{
			this->pending_import_save_.reset();
			this->confirm_import_ = false;
			this->import_message_.clear();
			this->show_toast("Pack reloaded; import cancelled.", true, 2.8f);
		}
		else
		{
			world::sanitize_save(*this->pending_import_save_, this->session_->pack);
			this->import_message_ = this->format_import_message(*this->pending_import_save_);
		}
	}
	if (this->confirm_reset_)
	{
		this->reset_message_ = this->format_reset_message();
	}
	this->clamp_scroll();
	if (!this->session_->status_banner().empty())
	{
		this->session_->announce_accessibility(this->session_->status_banner(),
											   this->session_->status_banner_is_error());
	}
}

void SettingsState::announce_focus()
{
	const PackSummary packs = summarize_packs(this->session_->available_packs);
	const bool show_rumble_note =
		this->session_->save.rumble_enabled && this->session_->save.reduce_motion;
	const bool show_quarantined_note = this->allow_pack_switch_ && packs.quarantined_count > 0;
	const TabLayout layout = build_tab_layout(this->category_, show_rumble_note,
											  show_quarantined_note, this->allow_reset_save_);
	if (layout.focus_items.empty())
	{
		return;
	}
	const std::size_t idx = std::min(this->focus_index_, layout.focus_items.size() - 1);
	const std::string description = describe_control_for_aria(
		layout.focus_items[idx], this->category_, *this->session_, this->allow_pack_switch_,
		static_cast<bool>(this->on_open_pack_select_), packs);
	if (!description.empty())
	{
		this->session_->announce_accessibility(description, false);
	}
}

std::string SettingsState::format_import_message(const world::CampaignSave& imported) const
{
	const std::string summary = build_import_summary(imported, *this->session_);
	if (this->session_->app == nullptr)
	{
		return summary;
	}
	const labrador::RenderResources* resources = this->session_->app->render_resources();
	if (resources == nullptr)
	{
		return summary;
	}
	return wrap_utf8_text(*resources, this->session_->mono_font, summary, 208.0f,
						  this->camera_.scale);
}

std::string SettingsState::format_reset_message() const
{
	static constexpr std::string_view warning =
		"All badges, cards, custom decks, and coins for this pack will be deleted.";
	if (this->session_->app == nullptr)
	{
		return std::string(warning);
	}
	const labrador::RenderResources* resources = this->session_->app->render_resources();
	if (resources == nullptr)
	{
		return std::string(warning);
	}
	return wrap_utf8_text(*resources, this->session_->mono_font, warning, 208.0f,
						  this->camera_.scale);
}

void SettingsState::select_category(Category next)
{
	if (this->category_ == next)
	{
		return;
	}
	this->category_ = next;
	this->scroll_offset_ = 0.0f;
	this->active_slider_ = SliderTarget::none;
	this->scrolling_drag_ = false;
	this->focus_index_ = 0;
	this->session_->audio.play_sfx(SfxId::ui_tap, 0.5f);
	const std::size_t idx =
		std::min<std::size_t>(static_cast<std::size_t>(next), tab_spoken_names.size() - 1);
	this->session_->announce_accessibility(std::string(tab_spoken_names[idx]) + " tab", false);
}

void SettingsState::cycle_category(int delta)
{
	const int idx = static_cast<int>(this->category_);
	const int next_idx = ((idx + delta) % 4 + 4) % 4;
	this->select_category(static_cast<Category>(next_idx));
}

void SettingsState::clamp_scroll() noexcept
{
	const float eh = std::max(0.0f, this->view_height_ - logical_height);
	const PackSummary packs = summarize_packs(this->session_->available_packs);
	const bool show_rumble_note =
		this->session_->save.rumble_enabled && this->session_->save.reduce_motion;
	const bool show_quarantined_note = this->allow_pack_switch_ && packs.quarantined_count > 0;
	const TabLayout layout = build_tab_layout(this->category_, show_rumble_note,
											  show_quarantined_note, this->allow_reset_save_);
	const labrador::RectangleF clip = scroll_clip_rect(this->category_, eh);
	const float max_scroll = compute_max_scroll(layout, clip);
	this->scroll_offset_ = std::clamp(this->scroll_offset_, 0.0f, max_scroll);
}

void SettingsState::ensure_focus_visible()
{
	const float eh = std::max(0.0f, this->view_height_ - logical_height);
	const PackSummary packs = summarize_packs(this->session_->available_packs);
	const bool show_rumble_note =
		this->session_->save.rumble_enabled && this->session_->save.reduce_motion;
	const bool show_quarantined_note = this->allow_pack_switch_ && packs.quarantined_count > 0;
	const TabLayout layout = build_tab_layout(this->category_, show_rumble_note,
											  show_quarantined_note, this->allow_reset_save_);
	if (layout.focus_items.empty())
	{
		return;
	}
	const std::size_t idx = std::min(this->focus_index_, layout.focus_items.size() - 1);
	labrador::RectangleF local_rect;
	if (!control_local_rect(layout, layout.focus_items[idx], local_rect))
	{
		return;
	}
	const labrador::RectangleF clip = scroll_clip_rect(this->category_, eh);
	const float max_scroll = compute_max_scroll(layout, clip);
	const float pad = 4.0f;
	if (local_rect.y - pad < this->scroll_offset_)
	{
		this->scroll_offset_ = local_rect.y - pad;
	}
	else if (local_rect.y + local_rect.height + pad > this->scroll_offset_ + clip.height)
	{
		this->scroll_offset_ = local_rect.y + local_rect.height + pad - clip.height;
	}
	this->scroll_offset_ = std::clamp(this->scroll_offset_, 0.0f, max_scroll);
}

void SettingsState::persist_if_saved()
{
	// Avoid creating an empty save file on disk when tweaking settings from a
	// fresh Title screen before the player picks a starter deck.
	if (this->session_->has_existing_save)
	{
		this->session_->persist_save();
	}
}

void SettingsState::adjust_sfx_volume(int step_delta)
{
	this->session_->save.sfx_volume = step_volume(this->session_->save.sfx_volume, step_delta);
	this->session_->apply_audio_settings();
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->persist_if_saved();
	std::string msg =
		"SFX volume " + std::to_string(volume_percent(this->session_->save.sfx_volume)) + "%";
	if (effective_sfx_muted(this->session_->save))
	{
		msg += ", muted";
	}
	this->session_->announce_accessibility(msg, false);
}

void SettingsState::adjust_music_volume(int step_delta)
{
	this->session_->save.music_volume = step_volume(this->session_->save.music_volume, step_delta);
	this->session_->apply_audio_settings();
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->persist_if_saved();
	std::string msg =
		"Music volume " + std::to_string(volume_percent(this->session_->save.music_volume)) + "%";
	if (effective_music_muted(this->session_->save))
	{
		msg += ", muted";
	}
	this->session_->announce_accessibility(msg, false);
}

void SettingsState::set_sfx_volume_snapped(float volume)
{
	const float clamped = step_volume(volume, 0);
	if (std::fabs(clamped - this->session_->save.sfx_volume) <= 0.001f)
	{
		return;
	}
	this->session_->save.sfx_volume = clamped;
	this->session_->apply_audio_settings();
	this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
	std::string msg = "SFX volume " + std::to_string(volume_percent(clamped)) + "%";
	if (effective_sfx_muted(this->session_->save))
	{
		msg += ", muted";
	}
	this->session_->announce_accessibility(msg, false);
}

void SettingsState::set_music_volume_snapped(float volume)
{
	const float clamped = step_volume(volume, 0);
	if (std::fabs(clamped - this->session_->save.music_volume) <= 0.001f)
	{
		return;
	}
	this->session_->save.music_volume = clamped;
	this->session_->apply_audio_settings();
	this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
	std::string msg = "Music volume " + std::to_string(volume_percent(clamped)) + "%";
	if (effective_music_muted(this->session_->save))
	{
		msg += ", muted";
	}
	this->session_->announce_accessibility(msg, false);
}

void SettingsState::toggle_sfx_muted()
{
	const bool legacy = is_legacy_all_muted(this->session_->save);
	const bool next_sfx = !effective_sfx_muted(this->session_->save);
	if (legacy)
	{
		this->session_->save.music_muted = true;
	}
	this->session_->set_sfx_muted(next_sfx);
	if (!next_sfx)
	{
		this->session_->audio.play_sfx(SfxId::ui_tap);
	}
	this->persist_if_saved();
	this->session_->announce_accessibility(format_toggle_aria("SFX mute", next_sfx), false);
}

void SettingsState::toggle_music_muted()
{
	const bool legacy = is_legacy_all_muted(this->session_->save);
	const bool next_music = !effective_music_muted(this->session_->save);
	if (legacy)
	{
		this->session_->save.sfx_muted = true;
	}
	this->session_->set_music_muted(next_music);
	if (!effective_sfx_muted(this->session_->save))
	{
		this->session_->audio.play_sfx(SfxId::ui_tap);
	}
	this->persist_if_saved();
	this->session_->announce_accessibility(format_toggle_aria("Music mute", next_music), false);
}

void SettingsState::toggle_muted()
{
	const bool all_muted =
		effective_sfx_muted(this->session_->save) && effective_music_muted(this->session_->save);
	const bool next_muted = !all_muted;
	this->session_->set_muted(next_muted);
	if (all_muted)
	{
		this->session_->audio.play_sfx(SfxId::ui_tap);
	}
	this->persist_if_saved();
	this->session_->announce_accessibility(format_toggle_aria("Mute all", next_muted), false);
}

void SettingsState::toggle_adaptive_bgm()
{
	const bool next_enabled = !this->session_->save.adaptive_bgm_enabled;
	this->session_->set_adaptive_bgm_enabled(next_enabled);
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->persist_if_saved();
	this->session_->announce_accessibility(format_toggle_aria("Adaptive BGM", next_enabled), false);
}

void SettingsState::set_display_filter(world::DisplayFilter filter)
{
	if (this->session_->save.display_filter == filter)
	{
		return;
	}
	this->session_->save.display_filter = filter;
	this->session_->sync_post_fx();
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->persist_if_saved();
	this->session_->announce_accessibility(
		std::string("Post-FX filter: ") + display_filter_name(filter), false);
}

void SettingsState::cycle_display_filter(int delta)
{
	const int idx = static_cast<int>(this->session_->save.display_filter);
	const int next_idx = ((idx + delta) % 3 + 3) % 3;
	this->set_display_filter(static_cast<world::DisplayFilter>(next_idx));
}

void SettingsState::set_scaling_mode(ScalingMode mode)
{
	this->session_->set_scaling_mode(mode);
	this->refresh_view();
	this->clamp_scroll();
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->session_->announce_accessibility(
		mode == ScalingMode::integer_pixel ? "Scaling mode: Integer" : "Scaling mode: Aspect fit",
		false);
}

void SettingsState::set_fullscreen(bool fullscreen)
{
	const bool current_fs = (this->session_->app != nullptr)
								? this->session_->app->fullscreen()
								: this->session_->desktop_prefs().fullscreen;
	if (current_fs == fullscreen)
	{
		return;
	}
	this->session_->set_fullscreen(fullscreen);
	this->refresh_view();
	this->clamp_scroll();
	this->session_->audio.play_sfx(SfxId::ui_tap);
	const bool is_fs = (this->session_->app != nullptr)
						   ? this->session_->app->fullscreen()
						   : this->session_->desktop_prefs().fullscreen;
	this->session_->announce_accessibility(
		is_fs ? "Window mode: Borderless fullscreen" : "Window mode: Windowed", false);
}

void SettingsState::set_window_scale_preset(int scale)
{
	this->session_->set_window_scale_preset(scale);
	this->refresh_view();
	this->clamp_scroll();
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->session_->announce_accessibility("Window scale: " + std::to_string(scale) + "x", false);
}

void SettingsState::toggle_vsync()
{
	this->session_->set_vsync(!this->session_->desktop_prefs().vsync);
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->session_->announce_accessibility(
		format_toggle_aria("VSync", this->session_->desktop_prefs().vsync), false);
}

void SettingsState::toggle_ai_speed()
{
	this->session_->save.ai_speed = (this->session_->save.ai_speed == world::AiSpeed::fast)
										? world::AiSpeed::normal
										: world::AiSpeed::fast;
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->persist_if_saved();
	this->session_->announce_accessibility(this->session_->save.ai_speed == world::AiSpeed::fast
											   ? "AI speed: Fast"
											   : "AI speed: Normal",
										   false);
}

void SettingsState::cycle_mood_theme(int delta)
{
	const std::vector<ThemeChoice> choices = build_mood_theme_choices(this->session_->pack);
	if (choices.empty())
	{
		return;
	}
	std::size_t current = 0;
	for (std::size_t i = 0; i < choices.size(); ++i)
	{
		if (choices[i].id == this->session_->save.active_mood_id)
		{
			current = i;
			break;
		}
	}
	const std::size_t count = choices.size();
	const int step = (delta < 0) ? -1 : 1;
	const std::size_t next = (current + count + static_cast<std::size_t>(step)) % count;
	// Bypass any active scene mood override so cycling MOOD previews live in Settings.
	this->session_->clear_mood_override();
	this->session_->set_active_mood(choices[next].id);
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->persist_if_saved();
	this->session_->announce_accessibility("Mood theme: " + choices[next].label, false);
}

void SettingsState::toggle_colorblind_mode()
{
	this->session_->save.colorblind_mode = !this->session_->save.colorblind_mode;
	this->session_->apply_accessibility_settings();
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->persist_if_saved();
	this->session_->announce_accessibility(
		format_toggle_aria("Colorblind mode", this->session_->save.colorblind_mode), false);
}

void SettingsState::toggle_high_contrast()
{
	this->session_->save.high_contrast = !this->session_->save.high_contrast;
	this->session_->apply_accessibility_settings();
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->persist_if_saved();
	this->session_->announce_accessibility(
		format_toggle_aria("High contrast", this->session_->save.high_contrast), false);
}

void SettingsState::toggle_large_text()
{
	this->session_->save.large_text = !this->session_->save.large_text;
	this->session_->apply_accessibility_settings();
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->persist_if_saved();
	this->session_->announce_accessibility(
		format_toggle_aria("Large text", this->session_->save.large_text), false);
}

void SettingsState::toggle_tap_only_mode()
{
	this->session_->save.tap_only_mode = !this->session_->save.tap_only_mode;
	this->session_->apply_accessibility_settings();
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->persist_if_saved();
	this->session_->announce_accessibility(
		format_toggle_aria("Tap-only mode", this->session_->save.tap_only_mode), false);
}

void SettingsState::toggle_left_handed_hud()
{
	this->session_->save.left_handed_hud = !this->session_->save.left_handed_hud;
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->persist_if_saved();
	this->session_->announce_accessibility(
		format_toggle_aria("Left-handed HUD", this->session_->save.left_handed_hud), false);
}

void SettingsState::toggle_reduce_motion()
{
	this->session_->save.reduce_motion = !this->session_->save.reduce_motion;
	if (this->session_->save.reduce_motion)
	{
		this->focus_pulse_ = 0.0f;
		this->session_->stop_rumble();
	}
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->persist_if_saved();
	this->session_->announce_accessibility(
		format_toggle_aria("Reduce motion", this->session_->save.reduce_motion), false);
}

void SettingsState::toggle_rumble()
{
	this->session_->save.rumble_enabled = !this->session_->save.rumble_enabled;
	if (!this->session_->save.rumble_enabled)
	{
		this->session_->stop_rumble();
	}
	else if (!this->session_->save.reduce_motion)
	{
		this->session_->trigger_rumble(0.28f, 0.36f, 0.08f);
	}
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->persist_if_saved();
	this->session_->announce_accessibility(format_rumble_aria(this->session_->save), false);
}

void SettingsState::toggle_casual_assist()
{
	this->session_->save.casual_assist = !this->session_->save.casual_assist;
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->persist_if_saved();
	this->session_->announce_accessibility(
		format_toggle_aria("Casual assist", this->session_->save.casual_assist), false);
}

void SettingsState::toggle_auto_resume()
{
	this->session_->save.auto_resume_on_launch = !this->session_->save.auto_resume_on_launch;
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->persist_if_saved();
	this->session_->announce_accessibility(
		format_toggle_aria("Auto-resume", this->session_->save.auto_resume_on_launch), false);
}

void SettingsState::cycle_language(int delta)
{
	const std::vector<ThemeChoice> choices = build_locale_choices(this->session_->pack);
	if (choices.empty())
	{
		return;
	}
	std::size_t current = 0;
	for (std::size_t i = 0; i < choices.size(); ++i)
	{
		if (choices[i].id == this->session_->save.active_locale)
		{
			current = i;
			break;
		}
	}
	const std::size_t count = choices.size();
	const int step = (delta < 0) ? -1 : 1;
	const std::size_t next = (current + count + static_cast<std::size_t>(step)) % count;
	this->session_->set_active_locale(choices[next].id);
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->persist_if_saved();
	this->session_->announce_accessibility("Language: " + choices[next].label, false);
}

void SettingsState::activate_packs_button()
{
	if (!this->allow_pack_switch_)
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Packs are locked in duel.", false, 2.2f);
		return;
	}
	if (this->on_open_pack_select_)
	{
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->on_open_pack_select_();
		return;
	}
	this->cycle_pack();
}

void SettingsState::refresh_packs()
{
	this->session_->refresh_available_packs();
	const PackSummary summary = summarize_packs(this->session_->available_packs);
	this->session_->audio.play_sfx(SfxId::ui_tap);
	if (summary.quarantined_count > 0)
	{
		this->show_toast(std::to_string(summary.valid_count) + " valid, " +
							 std::to_string(summary.quarantined_count) + " quarantined",
						 true, 3.0f);
	}
	else
	{
		this->show_toast("Found " + std::to_string(summary.valid_count) + " valid pack(s)", false,
						 2.4f);
	}
}

void SettingsState::reload_pack()
{
#if defined(__EMSCRIPTEN__)
	this->session_->audio.play_sfx(SfxId::ui_back);
	this->show_toast("Hot-reload is desktop-only.", false, 2.4f);
#else
	const bool ok = this->session_->reload_active_pack();
	if (ok)
	{
		this->sync_after_reload();
	}
	else if (!this->session_->status_banner().empty())
	{
		this->session_->announce_accessibility(this->session_->status_banner(),
											   this->session_->status_banner_is_error());
	}
#endif
}

void SettingsState::cycle_pack()
{
	const auto& packs = this->session_->available_packs;
	const PackSummary summary = summarize_packs(packs);
	if (!this->allow_pack_switch_ || summary.valid_count < 2)
	{
		return;
	}
	std::size_t current_idx = 0;
	for (std::size_t i = 0; i < packs.size(); ++i)
	{
		if (packs[i].id == this->session_->active_pack_id)
		{
			current_idx = i;
			break;
		}
	}
	std::size_t next_idx = packs.size();
	for (std::size_t step = 1; step < packs.size(); ++step)
	{
		const std::size_t candidate = (current_idx + step) % packs.size();
		if (packs[candidate].valid)
		{
			next_idx = candidate;
			break;
		}
	}
	if (next_idx >= packs.size())
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("No other valid pack available", true, 2.8f);
		return;
	}
	this->session_->stop_rumble();
	try
	{
		this->session_->switch_pack(packs[next_idx].id);
	}
	catch (const std::exception& err)
	{
		const std::string warning = this->session_->take_warning();
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast(warning.empty() ? std::string(err.what()) : warning, true, 3.4f);
		return;
	}
	this->allow_reset_save_ = this->reset_save_allowed_ && this->session_->has_existing_save;
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->session_->announce_accessibility("Switched pack to " + this->session_->pack.display_name,
										   false);
	if (this->on_reset_save_)
	{
		this->on_reset_save_();
	}
	this->context()->pop();
}

void SettingsState::show_toast(const std::string& text, bool is_error, float duration)
{
	this->toast_text_ = text;
	this->toast_is_error_ = is_error;
	this->toast_timer_ = duration;
	this->session_->announce_accessibility(text, is_error);
}

void SettingsState::export_save()
{
	try
	{
		const std::string filename = "save_" + this->session_->pack.id + ".json";
		const std::string json = serialize_campaign_save(this->session_->save);
		std::string status;
		if (export_save_json_file(filename, json, &status))
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->show_toast(status.empty() ? "Save exported!" : status, false, 2.8f);
		}
		else
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast(status.empty() ? "Save export failed." : status, true, 3.0f);
		}
	}
	catch (const std::exception& err)
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast(std::string("Export failed: ") + err.what(), true, 3.2f);
	}
}

void SettingsState::export_diagnostics()
{
	try
	{
		const std::string pack_id = !this->session_->active_pack_id.empty()
										? this->session_->active_pack_id
										: this->session_->pack.id;
		set_diagnostics_active_pack(pack_id);

		DiagnosticsSnapshot snapshot;
		snapshot.active_pack_id = pack_id;
		snapshot.save_schema_version = world::current_save_schema_version;
		snapshot.resume_schema_version = current_resume_schema_version;
#if defined(__EMSCRIPTEN__)
		snapshot.platform_label = "Web (Emscripten/WebGL2)";
#elif defined(_WIN32)
		snapshot.platform_label = "Windows";
#elif defined(__APPLE__)
		snapshot.platform_label = "macOS";
#elif defined(__linux__)
		snapshot.platform_label = "Linux";
#else
		snapshot.platform_label = "Desktop";
#endif
		if (this->session_->app != nullptr)
		{
			const labrador::WindowDisplayInfo display = this->session_->app->display_info();
			if (display.content_scale.has_value())
			{
				snapshot.content_scale = *display.content_scale;
			}
			if (display.nominal_refresh_hz.has_value())
			{
				snapshot.refresh_hz = *display.nominal_refresh_hz;
			}
			if (const labrador::ResolutionManager* rm = this->session_->app->resolution_manager())
			{
				const labrador::Vector2I size = rm->resolution_ivec();
				snapshot.display_width = size.x;
				snapshot.display_height = size.y;
			}
			const labrador::FrameTimings timings = this->session_->app->frame_timings();
			snapshot.frame_time_ms =
				std::chrono::duration<double, std::milli>(timings.interval).count();
			snapshot.update_time_ms =
				std::chrono::duration<double, std::milli>(timings.update_time).count();
			snapshot.draw_time_ms =
				std::chrono::duration<double, std::milli>(timings.draw_time).count();
		}
		snapshot.lines = recent_diagnostics_lines();

		const std::string report = format_diagnostics_report(snapshot);
		std::string status;
		if (export_diagnostics_text_file("manaclub_diagnostics.txt", report, &status))
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->show_toast(status.empty() ? "Diagnostics exported!" : status, false, 2.8f);
		}
		else
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast(status.empty() ? "Diagnostics export failed." : status, true, 3.0f);
		}
	}
	catch (const std::exception& err)
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast(std::string("Diagnostics export failed: ") + err.what(), true, 3.2f);
	}
}

void SettingsState::request_import_save()
{
	if (!this->allow_pack_switch_)
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Save import is locked in duel.", true, 2.8f);
		return;
	}
	std::string status;
	if (!request_import_save_json(&status))
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast(status.empty() ? "Save import failed." : status, true, 3.0f);
		return;
	}
	this->session_->audio.play_sfx(SfxId::ui_tap);
	if (supports_async_modal_transfer())
	{
		this->show_toast(status.empty() ? "Choose a save JSON file." : status, false, 2.4f);
	}
}

void SettingsState::apply_imported_save_json(const std::string& json)
{
	if (!this->allow_pack_switch_)
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Save import is locked in duel.", true, 2.8f);
		return;
	}
	try
	{
		world::CampaignSave imported = parse_campaign_save(json, "imported_save.json");
		if (imported.pack_id != this->session_->pack.id)
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Wrong pack: got '" + imported.pack_id + "' (need '" +
								 this->session_->pack.id + "')",
							 true, 3.4f);
			return;
		}
		world::sanitize_save(imported, this->session_->pack);
		const std::string serialized = serialize_campaign_save(imported);
		if (serialized.size() > max_save_json_bytes)
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Import error: formatted save exceeds " +
								 std::to_string(max_save_json_bytes) + " bytes.",
							 true, 3.4f);
			return;
		}
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->open_import_confirm_modal(std::move(imported));
	}
	catch (const std::exception& err)
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast(std::string("Import error: ") + err.what(), true, 3.4f);
	}
}

void SettingsState::open_import_confirm_modal(world::CampaignSave imported)
{
	if (!this->allow_pack_switch_)
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Save import is locked in duel.", true, 2.8f);
		return;
	}
	const std::string summary = build_import_summary(imported, *this->session_);
	this->import_message_ = this->format_import_message(imported);
	this->pending_import_save_ = std::move(imported);
	this->import_modal_focus_ = 1; // default CANCEL
	this->active_slider_ = SliderTarget::none;
	this->scrolling_drag_ = false;
	this->confirm_reset_ = false;
	this->confirm_import_ = true;
	const bool overwriting = this->session_->has_existing_save;
	this->session_->announce_accessibility(
		std::string(overwriting ? "Overwrite save? " : "Import save? ") +
			flatten_newlines(summary) + " Cancel selected.",
		true);
}

void SettingsState::confirm_import_save()
{
	if (!this->allow_pack_switch_)
	{
		this->pending_import_save_.reset();
		this->confirm_import_ = false;
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Save import is locked in duel.", true, 2.8f);
		return;
	}
	if (!this->pending_import_save_.has_value())
	{
		this->confirm_import_ = false;
		return;
	}
	world::CampaignSave next_save = std::move(*this->pending_import_save_);
	this->pending_import_save_.reset();
	this->confirm_import_ = false;
	if (next_save.pack_id != this->session_->pack.id)
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Wrong pack: got '" + next_save.pack_id + "' (need '" +
							 this->session_->pack.id + "')",
						 true, 3.4f);
		return;
	}
	world::sanitize_save(next_save, this->session_->pack);

	world::CampaignSave prev_save = this->session_->save;
	const bool prev_has_existing_save = this->session_->has_existing_save;
	const bool prev_victory_shown = this->session_->victory_shown_this_session;
	const std::string prev_last_lost_npc_id = this->session_->get_last_lost_npc_id();

	this->session_->save = std::move(next_save);
	this->session_->victory_shown_this_session = false;
	this->session_->clear_last_lost_npc_id();
	this->session_->stop_rumble();
	this->session_->apply_accessibility_settings();

	auto rollback_import = [&](std::string_view detail)
	{
		this->session_->save = std::move(prev_save);
		this->session_->has_existing_save = prev_has_existing_save;
		this->session_->victory_shown_this_session = prev_victory_shown;
		this->session_->set_last_lost_npc_id(prev_last_lost_npc_id);
		this->session_->apply_accessibility_settings();
		this->session_->apply_audio_settings();
		this->session_->sync_post_fx();
		record_diagnostics_line("Failed to import save: " + (detail.empty()
																 ? std::string("unknown error")
																 : std::string(detail)));
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast(detail.empty() ? std::string("Import failed.")
										: ("Import failed: " + std::string(detail)),
						 true, 3.6f);
	};

	try
	{
		this->session_->model.persist_save();
	}
	catch (const std::exception& err)
	{
		rollback_import(err.what());
		return;
	}
	catch (...)
	{
		rollback_import("unknown error");
		return;
	}

	if (this->session_->enable_saves)
	{
		try
		{
			this->session_->model.clear_resume();
		}
		catch (const std::exception&)
		{
			// Best-effort removal of stale resume checkpoint after save import.
		}
	}
	this->session_->refresh_resume_availability();
	this->allow_reset_save_ = this->reset_save_allowed_ && this->session_->has_existing_save;
	this->session_->apply_audio_settings();
	this->session_->sync_post_fx();

	auto sync_done = std::make_shared<bool>(false);
	auto sync_ok = std::make_shared<bool>(false);
	const std::weak_ptr<GameSession> weak_session = this->session_;
	labrador::sync_user_save_directory(
		[sync_done, sync_ok, weak_session](bool succeeded, std::string_view error)
		{
			*sync_ok = succeeded;
			*sync_done = true;
			if (const std::shared_ptr<GameSession> session = weak_session.lock())
			{
				if (succeeded)
				{
					session->show_status_banner("Save imported successfully!", 2.8f, false);
					session->announce_accessibility("Save imported successfully!", false);
				}
				else
				{
					const std::string msg = error.empty() ? std::string("Save import sync failed!")
														  : ("Sync failed: " + std::string(error));
					session->show_status_banner(msg, 3.6f, true);
					session->announce_accessibility(msg, true);
				}
			}
		});
	if (*sync_done)
	{
		this->session_->audio.play_sfx(*sync_ok ? SfxId::ui_tap : SfxId::ui_back);
	}
	else
	{
		this->session_->show_status_banner("Saving imported save...", 4.0f, false);
		this->session_->announce_accessibility("Saving imported save...", false);
		this->session_->audio.play_sfx(SfxId::ui_tap);
	}
	if (this->on_reset_save_)
	{
		this->on_reset_save_();
	}
	this->context()->pop();
}

void SettingsState::cancel_import_save()
{
	this->pending_import_save_.reset();
	this->confirm_import_ = false;
	this->session_->audio.play_sfx(SfxId::ui_back);
	this->show_toast("Save import cancelled", false, 2.0f);
}

void SettingsState::open_reset_modal()
{
	if (!this->allow_reset_save_ || !this->reset_save_allowed_)
	{
		this->confirm_reset_ = false;
		return;
	}
	this->reset_message_ = this->format_reset_message();
	this->active_slider_ = SliderTarget::none;
	this->scrolling_drag_ = false;
	this->confirm_import_ = false;
	this->pending_import_save_.reset();
	this->confirm_reset_ = true;
	this->session_->announce_accessibility(
		"Delete all progress? All badges, cards, custom decks, and coins for this pack will be "
		"deleted. Cancel selected.",
		true);
}

void SettingsState::confirm_reset_save()
{
	if (!this->allow_reset_save_ || !this->reset_save_allowed_)
	{
		this->confirm_reset_ = false;
		return;
	}
	this->session_->reset_save();
	this->confirm_reset_ = false;
	this->session_->stop_rumble();
	this->session_->announce_accessibility("Save deleted. Returning to title.", true);
	if (this->on_reset_save_)
	{
		this->on_reset_save_();
	}
	this->session_->audio.play_sfx(SfxId::ui_back);
	this->context()->pop();
}

void SettingsState::update(float dt)
{
	this->session_->poll_audio(dt);
	if (this->session_->save.reduce_motion)
	{
		this->focus_pulse_ = 0.0f;
	}
	else
	{
		this->focus_pulse_ += dt;
	}
	if (this->toast_timer_ > 0.0f)
	{
		this->toast_timer_ = std::max(0.0f, this->toast_timer_ - dt);
	}
	if (const std::optional<std::string> imported = poll_imported_save_json())
	{
		if (this->allow_pack_switch_)
		{
			this->apply_imported_save_json(*imported);
		}
		else
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Save import is locked in duel.", true, 2.8f);
		}
	}

	const PointerSnapshot ptr =
		this->pointer_.update(dt, *this->session_->app->mouse(), *this->session_->app->touch(),
							  this->camera_, this->viewport_);
	const bool pointer_active = ptr.pressed || ptr.held || ptr.released;
	const UiInputSnapshot ui = this->session_->poll_ui_input(dt, pointer_active);
	if (this->session_->reload_generation() != this->seen_reload_generation_)
	{
		this->sync_after_reload();
	}

	const bool tap_only = this->session_->save.tap_only_mode;
	const float eh = std::max(0.0f, this->view_height_ - logical_height);
	const float modal_dy = modal_offset_y(eh);
	const labrador::RectangleF modal_panel = shift_rect_y(modal_panel_base, modal_dy);
	const labrador::RectangleF modal_confirm_btn = shift_rect_y(modal_confirm_btn_base, modal_dy);
	const labrador::RectangleF modal_cancel_btn = shift_rect_y(modal_cancel_btn_base, modal_dy);
	const PackSummary packs = summarize_packs(this->session_->available_packs);
	const bool show_rumble_note =
		this->session_->save.rumble_enabled && this->session_->save.reduce_motion;
	const bool show_quarantined_note = this->allow_pack_switch_ && packs.quarantined_count > 0;
	const TabLayout layout = build_tab_layout(this->category_, show_rumble_note,
											  show_quarantined_note, this->allow_reset_save_);
	const labrador::RectangleF clip = scroll_clip_rect(this->category_, eh);
	const float max_scroll = compute_max_scroll(layout, clip);
	this->scroll_offset_ = std::clamp(this->scroll_offset_, 0.0f, max_scroll);
	const float content_origin_y = clip.y - this->scroll_offset_;

	if (this->focus_index_ >= layout.focus_items.size())
	{
		this->focus_index_ = layout.focus_items.empty() ? 0 : layout.focus_items.size() - 1;
	}

	if (ui.is_pressed(UiNavAction::cancel))
	{
		this->active_slider_ = SliderTarget::none;
		this->scrolling_drag_ = false;
		this->session_->stop_rumble();
		if (this->confirm_import_)
		{
			this->cancel_import_save();
		}
		else if (this->confirm_reset_)
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->confirm_reset_ = false;
			this->session_->announce_accessibility("Reset save cancelled.", false);
		}
		else
		{
			this->session_->announce_accessibility("Closing settings.", false);
			this->session_->audio.play_sfx(SfxId::ui_back);
			if (!this->saved_mood_override_.empty())
			{
				this->session_->set_mood_override(this->saved_mood_override_);
				this->saved_mood_override_.clear();
			}
			this->context()->pop();
		}
		return;
	}

	if (this->confirm_import_)
	{
		if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right) ||
			ui.is_pressed(UiNavAction::up) || ui.is_pressed(UiNavAction::down))
		{
			this->import_modal_focus_ = 1 - this->import_modal_focus_;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.55f);
			this->session_->announce_accessibility(
				this->import_modal_focus_ == 0 ? "Import button" : "Cancel button", false);
			return;
		}
		if (ui.is_pressed(UiNavAction::confirm))
		{
			if (this->import_modal_focus_ == 0)
			{
				this->confirm_import_save();
			}
			else
			{
				this->cancel_import_save();
			}
			return;
		}
		if (!effective_tap_released(ptr, tap_only))
		{
			return;
		}
		const labrador::Vector2F tap_pos = effective_tap_pos(ptr, tap_only);
		if (contains(modal_confirm_btn, tap_pos))
		{
			this->confirm_import_save();
		}
		else if (contains(modal_cancel_btn, tap_pos) || !contains(modal_panel, tap_pos))
		{
			this->cancel_import_save();
		}
		return;
	}

	if (this->confirm_reset_)
	{
		if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right) ||
			ui.is_pressed(UiNavAction::up) || ui.is_pressed(UiNavAction::down))
		{
			this->modal_focus_ = 1 - this->modal_focus_;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.55f);
			this->session_->announce_accessibility(
				this->modal_focus_ == 0 ? "Reset now button" : "Cancel button", false);
			return;
		}
		if (ui.is_pressed(UiNavAction::confirm))
		{
			if (this->modal_focus_ == 0)
			{
				this->confirm_reset_save();
			}
			else
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->confirm_reset_ = false;
				this->session_->announce_accessibility("Reset save cancelled.", false);
			}
			return;
		}
		if (!effective_tap_released(ptr, tap_only))
		{
			return;
		}
		const labrador::Vector2F tap_pos = effective_tap_pos(ptr, tap_only);
		if (contains(modal_confirm_btn, tap_pos))
		{
			this->confirm_reset_save();
		}
		else if (contains(modal_cancel_btn, tap_pos) || !contains(modal_panel, tap_pos))
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->confirm_reset_ = false;
			this->session_->announce_accessibility("Reset save cancelled.", false);
		}
		return;
	}

	// Handle active volume-bar drag scrubbing before list scroll or taps.
	if (this->active_slider_ != SliderTarget::none)
	{
		if (this->category_ != Category::audio)
		{
			this->active_slider_ = SliderTarget::none;
			this->persist_if_saved();
		}
		else
		{
			const labrador::RectangleF bar = shift_rect_y(
				this->active_slider_ == SliderTarget::sfx ? layout.sfx_bar : layout.music_bar,
				content_origin_y);
			if (ptr.held || ptr.released)
			{
				const float next_vol = scrub_volume_from_x(bar, ptr.pos.x);
				if (this->active_slider_ == SliderTarget::sfx)
				{
					this->set_sfx_volume_snapped(next_vol);
				}
				else
				{
					this->set_music_volume_snapped(next_vol);
				}
			}
			if (ptr.released || !ptr.held)
			{
				this->active_slider_ = SliderTarget::none;
				this->persist_if_saved();
			}
			return;
		}
	}

	// Start slider scrub immediately on pointer press inside SFX/Music bar.
	if (this->category_ == Category::audio && ptr.pressed && contains(clip, ptr.pos))
	{
		const labrador::RectangleF sfx_bar_w = shift_rect_y(layout.sfx_bar, content_origin_y);
		const labrador::RectangleF music_bar_w = shift_rect_y(layout.music_bar, content_origin_y);
		if (contains(pad_rect_y(sfx_bar_w, slider_hit_pad_y), ptr.pos))
		{
			this->active_slider_ = SliderTarget::sfx;
			this->set_sfx_volume_snapped(scrub_volume_from_x(sfx_bar_w, ptr.pos.x));
			if (!ptr.held)
			{
				this->active_slider_ = SliderTarget::none;
				this->persist_if_saved();
			}
			return;
		}
		if (contains(pad_rect_y(music_bar_w, slider_hit_pad_y), ptr.pos))
		{
			this->active_slider_ = SliderTarget::music;
			this->set_music_volume_snapped(scrub_volume_from_x(music_bar_w, ptr.pos.x));
			if (!ptr.held)
			{
				this->active_slider_ = SliderTarget::none;
				this->persist_if_saved();
			}
			return;
		}
	}

	// Mouse wheel scrolling inside clipped body.
	if (max_scroll > 0.0f && std::fabs(ptr.wheel_delta) > 0.001f)
	{
		this->scroll_offset_ = std::clamp(
			this->scroll_offset_ - ptr.wheel_delta * wheel_scroll_step, 0.0f, max_scroll);
	}

	// Drag scrolling inside clipped body (non-slider).
	if (!tap_only && max_scroll > 0.0f && ptr.drag_started && contains(clip, ptr.press_pos))
	{
		this->scrolling_drag_ = true;
		this->scroll_drag_start_offset_ = this->scroll_offset_;
	}
	if (this->scrolling_drag_)
	{
		if (tap_only)
		{
			this->scrolling_drag_ = false;
		}
		else
		{
			if (ptr.dragging)
			{
				this->scroll_offset_ = std::clamp(
					this->scroll_drag_start_offset_ - ptr.drag_delta.y, 0.0f, max_scroll);
			}
			if (ptr.drag_released || !ptr.held)
			{
				this->scrolling_drag_ = false;
			}
			return;
		}
	}

	// Global tab cycling shortcuts (Q/E or LB/RB).
	if (ui.is_pressed(UiNavAction::tab_prev))
	{
		this->cycle_category(-1);
		return;
	}
	if (ui.is_pressed(UiNavAction::tab_next))
	{
		this->cycle_category(1);
		return;
	}

	if (ui.is_pressed(UiNavAction::up))
	{
		this->focus_index_ =
			(this->focus_index_ + layout.focus_items.size() - 1) % layout.focus_items.size();
		this->ensure_focus_visible();
		this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
		this->announce_focus();
		return;
	}
	if (ui.is_pressed(UiNavAction::down))
	{
		this->focus_index_ = (this->focus_index_ + 1) % layout.focus_items.size();
		this->ensure_focus_visible();
		this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
		this->announce_focus();
		return;
	}

	const int lr_delta =
		(ui.is_pressed(UiNavAction::right) ? 1 : 0) - (ui.is_pressed(UiNavAction::left) ? 1 : 0);
	if (lr_delta != 0 && !layout.focus_items.empty())
	{
		const ControlId focused = layout.focus_items[this->focus_index_];
		switch (focused)
		{
		case ControlId::tab_bar:
			this->cycle_category(lr_delta);
			return;
		case ControlId::sfx_slider:
			this->adjust_sfx_volume(lr_delta);
			return;
		case ControlId::sfx_mute:
			this->toggle_sfx_muted();
			return;
		case ControlId::music_slider:
			this->adjust_music_volume(lr_delta);
			return;
		case ControlId::music_mute:
			this->toggle_music_muted();
			return;
		case ControlId::mute_all:
			this->toggle_muted();
			return;
		case ControlId::adaptive_bgm:
			this->toggle_adaptive_bgm();
			return;
		case ControlId::filter_row:
			this->cycle_display_filter(lr_delta);
			return;
		case ControlId::scaling_row:
			this->set_scaling_mode(this->session_->scaling_mode() == ScalingMode::integer_pixel
									   ? ScalingMode::aspect_fit
									   : ScalingMode::integer_pixel);
			return;
		case ControlId::window_mode_row:
		{
			const bool is_fs = (this->session_->app != nullptr)
								   ? this->session_->app->fullscreen()
								   : this->session_->desktop_prefs().fullscreen;
			this->set_fullscreen(!is_fs);
			return;
		}
		case ControlId::window_scale_row:
		{
			const DesktopPrefs& dp = this->session_->desktop_prefs();
			int cur = 2;
			for (int s = desktop_window_preset_scale_min; s <= desktop_window_preset_scale_max; ++s)
			{
				const labrador::Vector2I sz = desktop_window_preset_size(s);
				if (dp.client_width == sz.x && dp.client_height == sz.y)
				{
					cur = s;
					break;
				}
			}
			const int next = std::clamp(cur + lr_delta, desktop_window_preset_scale_min,
										desktop_window_preset_scale_max);
			this->set_window_scale_preset(next);
			return;
		}
		case ControlId::vsync_toggle:
			this->toggle_vsync();
			return;
		case ControlId::ai_speed:
			this->toggle_ai_speed();
			return;
		case ControlId::mood_theme:
			this->cycle_mood_theme(lr_delta);
			return;
		case ControlId::colorblind:
			this->toggle_colorblind_mode();
			return;
		case ControlId::high_contrast:
			this->toggle_high_contrast();
			return;
		case ControlId::large_text:
			this->toggle_large_text();
			return;
		case ControlId::tap_only:
			this->toggle_tap_only_mode();
			return;
		case ControlId::left_handed:
			this->toggle_left_handed_hud();
			return;
		case ControlId::reduce_motion:
			this->toggle_reduce_motion();
			return;
		case ControlId::rumble:
			this->toggle_rumble();
			return;
		case ControlId::casual_assist:
			this->toggle_casual_assist();
			return;
		case ControlId::auto_resume:
			this->toggle_auto_resume();
			return;
		case ControlId::language:
			this->cycle_language(lr_delta);
			return;
		case ControlId::refresh_packs:
			if (lr_delta > 0 && this->focus_index_ + 1 < layout.focus_items.size() &&
				layout.focus_items[this->focus_index_ + 1] == ControlId::reload_pack)
			{
				this->focus_index_ += 1;
				this->ensure_focus_visible();
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				this->announce_focus();
			}
			return;
		case ControlId::reload_pack:
			if (lr_delta < 0 && this->focus_index_ > 0 &&
				layout.focus_items[this->focus_index_ - 1] == ControlId::refresh_packs)
			{
				this->focus_index_ -= 1;
				this->ensure_focus_visible();
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				this->announce_focus();
			}
			return;
		case ControlId::export_save:
			if (lr_delta > 0 && this->focus_index_ + 1 < layout.focus_items.size() &&
				layout.focus_items[this->focus_index_ + 1] == ControlId::import_save)
			{
				this->focus_index_ += 1;
				this->ensure_focus_visible();
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				this->announce_focus();
			}
			return;
		case ControlId::import_save:
			if (lr_delta < 0 && this->focus_index_ > 0 &&
				layout.focus_items[this->focus_index_ - 1] == ControlId::export_save)
			{
				this->focus_index_ -= 1;
				this->ensure_focus_visible();
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				this->announce_focus();
			}
			return;
		default:
			break;
		}
	}

	if (ui.is_pressed(UiNavAction::confirm) && !layout.focus_items.empty())
	{
		const ControlId focused = layout.focus_items[this->focus_index_];
		switch (focused)
		{
		case ControlId::tab_bar:
			this->cycle_category(1);
			return;
		case ControlId::sfx_slider:
			this->adjust_sfx_volume(1);
			return;
		case ControlId::sfx_mute:
			this->toggle_sfx_muted();
			return;
		case ControlId::music_slider:
			this->adjust_music_volume(1);
			return;
		case ControlId::music_mute:
			this->toggle_music_muted();
			return;
		case ControlId::mute_all:
			this->toggle_muted();
			return;
		case ControlId::adaptive_bgm:
			this->toggle_adaptive_bgm();
			return;
		case ControlId::filter_row:
			this->cycle_display_filter(1);
			return;
		case ControlId::scaling_row:
			this->set_scaling_mode(this->session_->scaling_mode() == ScalingMode::integer_pixel
									   ? ScalingMode::aspect_fit
									   : ScalingMode::integer_pixel);
			return;
		case ControlId::window_mode_row:
		{
			const bool is_fs = (this->session_->app != nullptr)
								   ? this->session_->app->fullscreen()
								   : this->session_->desktop_prefs().fullscreen;
			this->set_fullscreen(!is_fs);
			return;
		}
		case ControlId::window_scale_row:
		{
			const DesktopPrefs& dp = this->session_->desktop_prefs();
			int cur = 1;
			for (int s = desktop_window_preset_scale_min; s <= desktop_window_preset_scale_max; ++s)
			{
				const labrador::Vector2I sz = desktop_window_preset_size(s);
				if (dp.client_width == sz.x && dp.client_height == sz.y)
				{
					cur = s;
					break;
				}
			}
			const int next = (cur >= desktop_window_preset_scale_max)
								 ? desktop_window_preset_scale_min
								 : (cur + 1);
			this->set_window_scale_preset(next);
			return;
		}
		case ControlId::vsync_toggle:
			this->toggle_vsync();
			return;
		case ControlId::ai_speed:
			this->toggle_ai_speed();
			return;
		case ControlId::mood_theme:
			this->cycle_mood_theme(1);
			return;
		case ControlId::colorblind:
			this->toggle_colorblind_mode();
			return;
		case ControlId::high_contrast:
			this->toggle_high_contrast();
			return;
		case ControlId::large_text:
			this->toggle_large_text();
			return;
		case ControlId::tap_only:
			this->toggle_tap_only_mode();
			return;
		case ControlId::left_handed:
			this->toggle_left_handed_hud();
			return;
		case ControlId::reduce_motion:
			this->toggle_reduce_motion();
			return;
		case ControlId::rumble:
			this->toggle_rumble();
			return;
		case ControlId::casual_assist:
			this->toggle_casual_assist();
			return;
		case ControlId::auto_resume:
			this->toggle_auto_resume();
			return;
		case ControlId::language:
			this->cycle_language(1);
			return;
		case ControlId::packs:
			this->activate_packs_button();
			return;
		case ControlId::refresh_packs:
			this->refresh_packs();
			return;
		case ControlId::reload_pack:
			this->reload_pack();
			return;
		case ControlId::export_save:
			this->export_save();
			return;
		case ControlId::import_save:
			if (this->allow_pack_switch_)
			{
				this->request_import_save();
			}
			else
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->show_toast("Save import is locked in duel.", true, 2.4f);
			}
			return;
		case ControlId::export_diagnostics:
			this->export_diagnostics();
			return;
		case ControlId::reset_save:
			if (this->allow_reset_save_ && this->reset_save_allowed_)
			{
				this->modal_focus_ = 1;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->open_reset_modal();
			}
			return;
		case ControlId::back:
			this->session_->stop_rumble();
			this->session_->announce_accessibility("Closing settings.", false);
			this->session_->audio.play_sfx(SfxId::ui_back);
			if (!this->saved_mood_override_.empty())
			{
				this->session_->set_mood_override(this->saved_mood_override_);
				this->saved_mood_override_.clear();
			}
			this->context()->pop();
			return;
		}
	}

	if (!effective_tap_released(ptr, tap_only))
	{
		return;
	}
	const labrador::Vector2F tap_pos = effective_tap_pos(ptr, tap_only);

	// Category tab taps (pinned above scroll clip).
	const std::array<labrador::RectangleF, 4> tabs = tab_rects();
	for (std::size_t i = 0; i < tabs.size(); ++i)
	{
		if (contains(tabs[i], tap_pos))
		{
			this->select_category(static_cast<Category>(i));
			return;
		}
	}

	// Footer Back button and tap-friendly scroll buttons (pinned below scroll clip).
	const FooterRects footer = footer_rects(eh, max_scroll);
	if (contains(footer.back, tap_pos))
	{
		this->session_->stop_rumble();
		this->session_->announce_accessibility("Closing settings.", false);
		this->session_->audio.play_sfx(SfxId::ui_back);
		if (!this->saved_mood_override_.empty())
		{
			this->session_->set_mood_override(this->saved_mood_override_);
			this->saved_mood_override_.clear();
		}
		this->context()->pop();
		return;
	}
	if (footer.has_scroll_buttons)
	{
		const float page_step = std::max(wheel_scroll_step, clip.height * 0.75f);
		if (contains(footer.scroll_up, tap_pos))
		{
			if (this->scroll_offset_ > 0.5f)
			{
				this->scroll_offset_ = std::max(0.0f, this->scroll_offset_ - page_step);
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.5f);
				this->session_->announce_accessibility(
					this->scroll_offset_ <= 0.5f ? "Scrolled to top." : "Scrolled up.", false);
			}
			return;
		}
		if (contains(footer.scroll_down, tap_pos))
		{
			if (this->scroll_offset_ < max_scroll - 0.5f)
			{
				this->scroll_offset_ = std::min(max_scroll, this->scroll_offset_ + page_step);
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.5f);
				this->session_->announce_accessibility(this->scroll_offset_ >= max_scroll - 0.5f
														   ? "Scrolled to bottom."
														   : "Scrolled down.",
													   false);
			}
			return;
		}
	}

	// Scrolled controls only respond if tap landed inside the clip viewport.
	if (!contains(clip, tap_pos))
	{
		return;
	}

	if (this->category_ == Category::audio)
	{
		if (contains(shift_rect_y(layout.sfx_minus, content_origin_y), tap_pos))
		{
			this->adjust_sfx_volume(-1);
		}
		else if (contains(shift_rect_y(layout.sfx_plus, content_origin_y), tap_pos))
		{
			this->adjust_sfx_volume(1);
		}
		else if (contains(shift_rect_y(layout.sfx_mute, content_origin_y), tap_pos))
		{
			this->toggle_sfx_muted();
		}
		else if (contains(shift_rect_y(layout.music_minus, content_origin_y), tap_pos))
		{
			this->adjust_music_volume(-1);
		}
		else if (contains(shift_rect_y(layout.music_plus, content_origin_y), tap_pos))
		{
			this->adjust_music_volume(1);
		}
		else if (contains(shift_rect_y(layout.music_mute, content_origin_y), tap_pos))
		{
			this->toggle_music_muted();
		}
		else if (contains(shift_rect_y(layout.mute_all, content_origin_y), tap_pos))
		{
			this->toggle_muted();
		}
		else if (contains(shift_rect_y(layout.adaptive_bgm_btn, content_origin_y), tap_pos))
		{
			this->toggle_adaptive_bgm();
		}
		return;
	}

	if (this->category_ == Category::display)
	{
		constexpr std::array<world::DisplayFilter, 3> filters = {
			world::DisplayFilter::off,
			world::DisplayFilter::lcd,
			world::DisplayFilter::crt,
		};
		for (std::size_t i = 0; i < filters.size(); ++i)
		{
			if (contains(shift_rect_y(layout.filter_btns[i], content_origin_y), tap_pos))
			{
				this->set_display_filter(filters[i]);
				return;
			}
		}
		if (contains(shift_rect_y(layout.scaling_btns[0], content_origin_y), tap_pos))
		{
			this->set_scaling_mode(ScalingMode::integer_pixel);
			return;
		}
		if (contains(shift_rect_y(layout.scaling_btns[1], content_origin_y), tap_pos))
		{
			this->set_scaling_mode(ScalingMode::aspect_fit);
			return;
		}
#if !defined(__EMSCRIPTEN__)
		if (contains(shift_rect_y(layout.window_mode_btns[0], content_origin_y), tap_pos))
		{
			this->set_fullscreen(false);
			return;
		}
		if (contains(shift_rect_y(layout.window_mode_btns[1], content_origin_y), tap_pos))
		{
			this->set_fullscreen(true);
			return;
		}
		for (int s = desktop_window_preset_scale_min; s <= desktop_window_preset_scale_max; ++s)
		{
			const std::size_t idx = static_cast<std::size_t>(s - desktop_window_preset_scale_min);
			if (contains(shift_rect_y(layout.window_scale_btns[idx], content_origin_y), tap_pos))
			{
				this->set_window_scale_preset(s);
				return;
			}
		}
		if (contains(shift_rect_y(layout.vsync_btn, content_origin_y), tap_pos))
		{
			this->toggle_vsync();
			return;
		}
#endif
		if (contains(shift_rect_y(layout.ai_speed_btn, content_origin_y), tap_pos))
		{
			this->toggle_ai_speed();
			return;
		}
		if (contains(shift_rect_y(layout.mood_theme_btn, content_origin_y), tap_pos))
		{
			this->cycle_mood_theme(1);
			return;
		}
		return;
	}

	if (this->category_ == Category::accessibility)
	{
		if (contains(shift_rect_y(layout.colorblind_btn, content_origin_y), tap_pos))
		{
			this->toggle_colorblind_mode();
		}
		else if (contains(shift_rect_y(layout.high_contrast_btn, content_origin_y), tap_pos))
		{
			this->toggle_high_contrast();
		}
		else if (contains(shift_rect_y(layout.large_text_btn, content_origin_y), tap_pos))
		{
			this->toggle_large_text();
		}
		else if (contains(shift_rect_y(layout.tap_only_btn, content_origin_y), tap_pos))
		{
			this->toggle_tap_only_mode();
		}
		else if (contains(shift_rect_y(layout.left_handed_btn, content_origin_y), tap_pos))
		{
			this->toggle_left_handed_hud();
		}
		else if (contains(shift_rect_y(layout.reduce_motion_btn, content_origin_y), tap_pos))
		{
			this->toggle_reduce_motion();
		}
		else if (contains(shift_rect_y(layout.rumble_btn, content_origin_y), tap_pos))
		{
			this->toggle_rumble();
		}
		else if (contains(shift_rect_y(layout.casual_assist_btn, content_origin_y), tap_pos))
		{
			this->toggle_casual_assist();
		}
		else if (contains(shift_rect_y(layout.auto_resume_btn, content_origin_y), tap_pos))
		{
			this->toggle_auto_resume();
		}
		else if (contains(shift_rect_y(layout.language_btn, content_origin_y), tap_pos))
		{
			this->cycle_language(1);
		}
		return;
	}

	// Category::data
	const bool packs_enabled =
		this->allow_pack_switch_ &&
		(static_cast<bool>(this->on_open_pack_select_) || packs.valid_count >= 2);
	if (packs_enabled && contains(shift_rect_y(layout.packs_btn, content_origin_y), tap_pos))
	{
		this->activate_packs_button();
		return;
	}
	if (contains(shift_rect_y(layout.refresh_packs_btn, content_origin_y), tap_pos))
	{
		this->refresh_packs();
		return;
	}
#if !defined(__EMSCRIPTEN__)
	if (contains(shift_rect_y(layout.reload_pack_btn, content_origin_y), tap_pos))
	{
		this->reload_pack();
		return;
	}
#endif
	if (contains(shift_rect_y(layout.export_btn, content_origin_y), tap_pos))
	{
		this->export_save();
		return;
	}
	if (contains(shift_rect_y(layout.import_btn, content_origin_y), tap_pos))
	{
		if (this->allow_pack_switch_)
		{
			this->request_import_save();
		}
		else
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Save import is locked in duel.", true, 2.4f);
		}
		return;
	}
	if (contains(shift_rect_y(layout.export_diag_btn, content_origin_y), tap_pos))
	{
		this->export_diagnostics();
		return;
	}
	if (this->allow_reset_save_ && this->reset_save_allowed_ &&
		contains(shift_rect_y(layout.reset_btn, content_origin_y), tap_pos))
	{
		this->modal_focus_ = 1;
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->open_reset_modal();
		return;
	}
}

void SettingsState::on_window_size_changed(int width, int height)
{
	this->session_->on_window_size_changed(width, height);
	this->refresh_view();
	this->clamp_scroll();
	this->session_->sync_post_fx();
}

void SettingsState::draw(labrador::Renderer& renderer) const
{
	renderer.set_view_count(1);
	labrador::DrawList list = renderer.view(0);
	if (!list.valid())
	{
		return;
	}

	const GameSession& session = *this->session_;
	const PaletteColours palette = session.effective_palette();
	if (this->session_->app == nullptr || this->session_->app->render_resources() == nullptr)
	{
		return;
	}
	const labrador::RenderResources& resources = *this->session_->app->render_resources();

	list.set_viewport(this->viewport_);
	list.set_camera(this->camera_);
	list.set_filter(labrador::TextureFilter::point);

	const float eh = std::max(0.0f, this->view_height_ - logical_height);
	const float modal_dy = modal_offset_y(eh);
	const labrador::RectangleF modal_panel = shift_rect_y(modal_panel_base, modal_dy);
	const labrador::RectangleF modal_confirm_btn = shift_rect_y(modal_confirm_btn_base, modal_dy);
	const labrador::RectangleF modal_cancel_btn = shift_rect_y(modal_cancel_btn_base, modal_dy);
	const float cam_scale = list.camera().scale;
	const float panel_border = high_contrast_mode() ? 2.0f : 1.5f;
	const float focus_pulse_time = session.save.reduce_motion ? 0.0f : this->focus_pulse_;
	const labrador::FontHandle small_text_font = route_accessible_font(session.small_font);

	list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_), palette.bg);

	// Header
	draw_panel(list, labrador::RectangleF(panel_x, header_y, panel_w, header_h), palette.border,
			   palette.panel, panel_border);
	draw_centered_text(list, resources, session.title_font,
					   labrador::RectangleF(panel_x, header_y + 1.0f, panel_w, 17.0f), "SETTINGS",
					   palette.accent);
	draw_centered_text(list, resources, small_text_font,
					   labrador::RectangleF(panel_x, header_y + 17.0f, panel_w, 13.0f),
					   truncate_text(resources, small_text_font, session.pack.display_name,
									 panel_w - 16.0f, cam_scale),
					   palette.text_muted);

	// Category tabs
	const std::array<labrador::RectangleF, 4> tabs = tab_rects();
	for (std::size_t i = 0; i < tabs.size(); ++i)
	{
		const bool is_active = static_cast<std::size_t>(this->category_) == i;
		draw_button(list, resources, session.small_font, tabs[i], tab_labels[i], palette, true,
					is_active, is_active);
	}

	// Scrollable category body panel
	draw_panel(list, body_panel_rect(eh), palette.border, palette.panel, panel_border);

	if (this->category_ == Category::accessibility)
	{
		draw_accessibility_preview(list, resources, session, palette);
	}

	const PackSummary packs = summarize_packs(session.available_packs);
	const bool show_rumble_note = session.save.rumble_enabled && session.save.reduce_motion;
	const bool show_quarantined_note = this->allow_pack_switch_ && packs.quarantined_count > 0;
	const TabLayout layout = build_tab_layout(this->category_, show_rumble_note,
											  show_quarantined_note, this->allow_reset_save_);
	const labrador::RectangleF clip = scroll_clip_rect(this->category_, eh);
	const float max_scroll = compute_max_scroll(layout, clip);
	const float clamped_scroll = std::clamp(this->scroll_offset_, 0.0f, max_scroll);
	const float origin_y = clip.y - clamped_scroll;

	const bool show_focus = session.last_ui_input().show_focus_ring();
	const bool modal_open = this->confirm_reset_ || this->confirm_import_;
	const ControlId focused =
		(!layout.focus_items.empty())
			? layout.focus_items[std::min(this->focus_index_, layout.focus_items.size() - 1)]
			: ControlId::back;

	const std::optional<labrador::RectangleI> prev_clip = list.clip_rect();
	const labrador::RectangleI body_clip =
		intersect_clip(prev_clip, world_rect_to_clip(clip, list.camera(), list.viewport()));

	if (body_clip.width > 0 && body_clip.height > 0)
	{
		list.set_clip_rect(body_clip);

		if (this->category_ == Category::audio)
		{
			const bool sfx_muted = effective_sfx_muted(session.save);
			const bool music_muted = effective_music_muted(session.save);
			const bool all_muted = sfx_muted && music_muted;

			const labrador::RectangleF sfx_lbl = shift_rect_y(layout.sfx_label_rect, origin_y);
			draw_ui_text(list, session.mono_font, "SFX VOLUME",
						 labrador::Vector2F(sfx_lbl.x, sfx_lbl.y), palette.text);
			const std::string sfx_pct =
				std::to_string(volume_percent(session.save.sfx_volume)) + "%";
			const float sfx_pct_w =
				measure_ui_text(resources, session.mono_font, sfx_pct, cam_scale).x;
			draw_ui_text(
				list, session.mono_font, sfx_pct,
				labrador::Vector2F(std::floor(sfx_lbl.x + sfx_lbl.width - sfx_pct_w), sfx_lbl.y),
				sfx_muted ? palette.text_muted : palette.accent);

			draw_button(list, resources, session.mono_font,
						shift_rect_y(layout.sfx_minus, origin_y), "-", palette,
						session.save.sfx_volume > 0.001f);
			draw_volume_bar(list, shift_rect_y(layout.sfx_bar, origin_y), session.save.sfx_volume,
							sfx_muted, this->active_slider_ == SliderTarget::sfx, palette);
			draw_button(list, resources, session.mono_font, shift_rect_y(layout.sfx_plus, origin_y),
						"+", palette, session.save.sfx_volume < 0.999f);
			draw_toggle_button(list, resources, session.mono_font,
							   shift_rect_y(layout.sfx_mute, origin_y), "SFX MUTE", sfx_muted,
							   palette);

			const labrador::RectangleF music_lbl = shift_rect_y(layout.music_label_rect, origin_y);
			draw_ui_text(list, session.mono_font, "MUSIC VOLUME",
						 labrador::Vector2F(music_lbl.x, music_lbl.y), palette.text);
			const std::string music_pct =
				std::to_string(volume_percent(session.save.music_volume)) + "%";
			const float music_pct_w =
				measure_ui_text(resources, session.mono_font, music_pct, cam_scale).x;
			draw_ui_text(list, session.mono_font, music_pct,
						 labrador::Vector2F(std::floor(music_lbl.x + music_lbl.width - music_pct_w),
											music_lbl.y),
						 music_muted ? palette.text_muted : palette.accent);

			draw_button(list, resources, session.mono_font,
						shift_rect_y(layout.music_minus, origin_y), "-", palette,
						session.save.music_volume > 0.001f);
			draw_volume_bar(list, shift_rect_y(layout.music_bar, origin_y),
							session.save.music_volume, music_muted,
							this->active_slider_ == SliderTarget::music, palette);
			draw_button(list, resources, session.mono_font,
						shift_rect_y(layout.music_plus, origin_y), "+", palette,
						session.save.music_volume < 0.999f);
			draw_toggle_button(list, resources, session.mono_font,
							   shift_rect_y(layout.music_mute, origin_y), "MUSIC MUTE", music_muted,
							   palette);

			draw_toggle_button(list, resources, session.mono_font,
							   shift_rect_y(layout.mute_all, origin_y), "MUTE ALL", all_muted,
							   palette);
			draw_toggle_button(list, resources, session.mono_font,
							   shift_rect_y(layout.adaptive_bgm_btn, origin_y), "ADAPTIVE BGM",
							   session.save.adaptive_bgm_enabled, palette);

			const bool device_audio_unlocked =
				(session.app != nullptr && session.app->audio_device() != nullptr)
					? session.app->audio_device()->unlocked()
					: true;
			const char* audio_status_text = "Audio active";
			labrador::Colour audio_status_colour = palette.text_muted;
			if (!session.audio.unlocked())
			{
				audio_status_text = "Tap to unlock browser audio";
			}
			else if (!device_audio_unlocked)
			{
				audio_status_text = "Audio paused - tap to resume";
				audio_status_colour = palette.accent;
			}
			draw_centered_text(
				list, resources, small_text_font, shift_rect_y(layout.audio_status_rect, origin_y),
				truncate_text(resources, small_text_font, audio_status_text, content_w, cam_scale),
				audio_status_colour);
			draw_centered_text(list, resources, small_text_font,
							   shift_rect_y(layout.audio_tip_rect, origin_y),
							   truncate_text(resources, small_text_font,
											 "Tap or drag bars to scrub", content_w, cam_scale),
							   palette.text_muted);
		}
		else if (this->category_ == Category::display)
		{
			draw_ui_text(
				list, small_text_font,
				truncate_text(resources, small_text_font, "POST-FX FILTER", content_w, cam_scale),
				labrador::Vector2F(layout.filter_label_rect.x,
								   layout.filter_label_rect.y + origin_y),
				palette.text_muted);
			constexpr std::array<const char*, 3> filter_names = {"OFF", "LCD", "CRT"};
			constexpr std::array<world::DisplayFilter, 3> filters = {
				world::DisplayFilter::off,
				world::DisplayFilter::lcd,
				world::DisplayFilter::crt,
			};
			for (std::size_t i = 0; i < filters.size(); ++i)
			{
				draw_button(list, resources, session.mono_font,
							shift_rect_y(layout.filter_btns[i], origin_y), filter_names[i], palette,
							true, session.save.display_filter == filters[i], false);
			}

			draw_ui_text(
				list, small_text_font,
				truncate_text(resources, small_text_font, "SCALING MODE", content_w, cam_scale),
				labrador::Vector2F(layout.scaling_label_rect.x,
								   layout.scaling_label_rect.y + origin_y),
				palette.text_muted);
			const ScalingMode mode = session.scaling_mode();
			draw_button(list, resources, session.small_font,
						shift_rect_y(layout.scaling_btns[0], origin_y), "INTEGER", palette, true,
						mode == ScalingMode::integer_pixel, false);
			draw_button(list, resources, session.small_font,
						shift_rect_y(layout.scaling_btns[1], origin_y), "ASPECT FIT", palette, true,
						mode == ScalingMode::aspect_fit, false);

#if !defined(__EMSCRIPTEN__)
			const DesktopPrefs& dp = session.desktop_prefs();
			const bool is_fs = (session.app != nullptr) ? session.app->fullscreen() : dp.fullscreen;
			draw_ui_text(
				list, small_text_font,
				truncate_text(resources, small_text_font, "WINDOW MODE", content_w, cam_scale),
				labrador::Vector2F(layout.window_mode_label_rect.x,
								   layout.window_mode_label_rect.y + origin_y),
				palette.text_muted);
			draw_button(list, resources, session.small_font,
						shift_rect_y(layout.window_mode_btns[0], origin_y), "WINDOW", palette, true,
						!is_fs, false);
			draw_button(list, resources, session.small_font,
						shift_rect_y(layout.window_mode_btns[1], origin_y), "BORDERLESS", palette,
						true, is_fs, false);

			draw_ui_text(
				list, small_text_font,
				truncate_text(resources, small_text_font, "WINDOW SCALE", content_w, cam_scale),
				labrador::Vector2F(layout.window_scale_label_rect.x,
								   layout.window_scale_label_rect.y + origin_y),
				palette.text_muted);
			for (int s = desktop_window_preset_scale_min; s <= desktop_window_preset_scale_max; ++s)
			{
				const std::size_t idx =
					static_cast<std::size_t>(s - desktop_window_preset_scale_min);
				const labrador::Vector2I sz = desktop_window_preset_size(s);
				const bool matches = !is_fs && dp.client_width == sz.x && dp.client_height == sz.y;
				draw_button(list, resources, session.mono_font,
							shift_rect_y(layout.window_scale_btns[idx], origin_y),
							std::to_string(s) + "x", palette, true, matches, false);
			}

			const std::string size_text =
				is_fs ? std::string("Borderless fullscreen (F11)")
					  : ("Client: " + std::to_string(dp.client_width) + "x" +
						 std::to_string(dp.client_height) + "  (F11)");
			draw_centered_text(
				list, resources, small_text_font, shift_rect_y(layout.client_size_rect, origin_y),
				truncate_text(resources, small_text_font, size_text, content_w, cam_scale),
				palette.text_muted);

			draw_toggle_button(list, resources, session.mono_font,
							   shift_rect_y(layout.vsync_btn, origin_y), "VSYNC", dp.vsync,
							   palette);
#else
			draw_centered_text(list, resources, small_text_font,
							   shift_rect_y(layout.web_display_note_rect, origin_y),
							   truncate_text(resources, small_text_font,
											 "Window modes are desktop-only.", content_w,
											 cam_scale),
							   palette.text_muted);
#endif

			draw_ui_text(
				list, small_text_font,
				truncate_text(resources, small_text_font, "GAMEPLAY", content_w, cam_scale),
				labrador::Vector2F(layout.gameplay_label_rect.x,
								   layout.gameplay_label_rect.y + origin_y),
				palette.text_muted);
			const bool fast_ai = session.save.ai_speed == world::AiSpeed::fast;
			draw_button(
				list, resources, session.mono_font, shift_rect_y(layout.ai_speed_btn, origin_y),
				fast_ai ? "AI SPEED: FAST" : "AI SPEED: NORMAL", palette, true, fast_ai, false);
			const std::string mood_label = truncate_text(
				resources, session.mono_font,
				"MOOD: " + resolve_mood_label(session.pack, session.save.active_mood_id),
				content_w - 8.0f, cam_scale);
			const bool mood_active = !session.save.active_mood_id.empty() &&
									 session.save.active_mood_id != "neutral";
			draw_button(list, resources, session.mono_font,
						shift_rect_y(layout.mood_theme_btn, origin_y), mood_label, palette, true,
						mood_active, false);
		}
		else if (this->category_ == Category::accessibility)
		{
			draw_toggle_button(list, resources, session.mono_font,
							   shift_rect_y(layout.colorblind_btn, origin_y), "COLORBLIND",
							   session.save.colorblind_mode, palette);
			draw_toggle_button(list, resources, session.mono_font,
							   shift_rect_y(layout.high_contrast_btn, origin_y), "HIGH CONTRAST",
							   session.save.high_contrast, palette);
			draw_toggle_button(list, resources, session.mono_font,
							   shift_rect_y(layout.large_text_btn, origin_y), "LARGE TEXT",
							   session.save.large_text, palette);
			draw_toggle_button(list, resources, session.mono_font,
							   shift_rect_y(layout.tap_only_btn, origin_y), "TAP-ONLY",
							   session.save.tap_only_mode, palette);
			draw_toggle_button(list, resources, session.mono_font,
							   shift_rect_y(layout.left_handed_btn, origin_y), "LEFT-HANDED",
							   session.save.left_handed_hud, palette);
			draw_toggle_button(list, resources, session.mono_font,
							   shift_rect_y(layout.reduce_motion_btn, origin_y), "REDUCE MOTION",
							   session.save.reduce_motion, palette);
			const char* rumble_label =
				!session.save.rumble_enabled
					? "RUMBLE: OFF"
					: (session.save.reduce_motion ? "RUMBLE: ON (MUTED)" : "RUMBLE: ON");
			draw_button(list, resources, session.mono_font,
						shift_rect_y(layout.rumble_btn, origin_y), rumble_label, palette, true,
						session.save.rumble_enabled && !session.save.reduce_motion, false);
			if (layout.show_rumble_note)
			{
				draw_centered_text(list, resources, session.small_font,
								   shift_rect_y(layout.rumble_note_rect, origin_y),
								   "Rumble muted by Reduce Motion", palette.accent);
			}
			draw_toggle_button(list, resources, session.mono_font,
							   shift_rect_y(layout.casual_assist_btn, origin_y), "CASUAL ASSIST",
							   session.save.casual_assist, palette);
			draw_toggle_button(list, resources, session.mono_font,
							   shift_rect_y(layout.auto_resume_btn, origin_y), "AUTO-RESUME",
							   session.save.auto_resume_on_launch, palette);
			const std::string lang_label = truncate_text(
				resources, session.mono_font,
				"LANGUAGE: " + resolve_locale_label(session.pack, session.save.active_locale),
				content_w - 8.0f, cam_scale);
			const bool lang_active = !session.save.active_locale.empty();
			draw_button(list, resources, session.mono_font,
						shift_rect_y(layout.language_btn, origin_y), lang_label, palette, true,
						lang_active, false);
		}
		else // Category::data
		{
			draw_ui_text(
				list, small_text_font,
				truncate_text(resources, small_text_font, "CONTENT PACK", content_w, cam_scale),
				labrador::Vector2F(layout.pack_header_rect.x, layout.pack_header_rect.y + origin_y),
				palette.text_muted);
			const std::string pack_summary =
				session.pack.display_name + " (" + std::to_string(packs.valid_count) + ")";
			draw_ui_text(
				list, small_text_font,
				truncate_text(resources, small_text_font, pack_summary, content_w, cam_scale),
				labrador::Vector2F(layout.pack_name_rect.x, layout.pack_name_rect.y + origin_y),
				palette.text);

			const bool can_open_selector =
				this->allow_pack_switch_ && static_cast<bool>(this->on_open_pack_select_);
			const bool can_cycle = this->allow_pack_switch_ && packs.valid_count >= 2;
			std::string packs_label;
			if (!this->allow_pack_switch_)
			{
				packs_label = "PACKS (LOCKED IN DUEL)";
			}
			else if (can_open_selector)
			{
				packs_label = "PACKS (" + std::to_string(packs.valid_count) + ") >";
			}
			else if (can_cycle)
			{
				packs_label = "PACK: " +
							  truncate_text(resources, session.small_font,
											session.pack.display_name, 168.0f, cam_scale) +
							  " >";
			}
			else
			{
				packs_label = "PACKS: 1 INSTALLED";
			}
			draw_button(list, resources, session.small_font,
						shift_rect_y(layout.packs_btn, origin_y), packs_label, palette,
						can_open_selector || can_cycle, false, false);

			draw_button(list, resources, session.small_font,
						shift_rect_y(layout.refresh_packs_btn, origin_y), "REFRESH PACKS", palette,
						true, false, false);
#if !defined(__EMSCRIPTEN__)
			draw_button(list, resources, session.small_font,
						shift_rect_y(layout.reload_pack_btn, origin_y), "RELOAD (F5)", palette,
						true, false, false);
#endif

			if (layout.show_quarantined_note)
			{
				const std::string q_text = std::to_string(packs.quarantined_count) +
										   " quarantined: " + packs.first_quarantined_error;
				draw_centered_text(
					list, resources, small_text_font,
					shift_rect_y(layout.quarantined_note_rect, origin_y),
					truncate_text(resources, small_text_font, q_text, content_w, cam_scale),
					palette.danger);
			}

			const labrador::SaveSyncStatus sync = labrador::save_sync_status();
			std::string backup_header = "SAVE BACKUP";
			labrador::Colour backup_header_colour = palette.text_muted;
			if (sync.state == labrador::SaveSyncState::failed)
			{
				backup_header = "SAVE SYNC FAILED - EXPORT BACKUP";
				backup_header_colour = palette.danger;
			}
			else if (sync.state == labrador::SaveSyncState::unavailable)
			{
				backup_header = "STORAGE UNAVAILABLE - EXPORT";
				backup_header_colour = palette.danger;
			}
			else if (is_non_standalone_webkit())
			{
				backup_header = "SAVE BACKUP (ADD TO HOME / EXPORT)";
				backup_header_colour = palette.accent;
			}
			draw_ui_text(
				list, small_text_font,
				truncate_text(resources, small_text_font, backup_header, content_w, cam_scale),
				labrador::Vector2F(layout.backup_header_rect.x,
								   layout.backup_header_rect.y + origin_y),
				backup_header_colour);

			draw_button(list, resources, session.small_font,
						shift_rect_y(layout.export_btn, origin_y), "EXPORT SAVE", palette, true,
						false, false);
			draw_button(list, resources, session.small_font,
						shift_rect_y(layout.import_btn, origin_y),
						this->allow_pack_switch_ ? "IMPORT SAVE" : "IMPORT LOCKED", palette,
						this->allow_pack_switch_, false, false);
			draw_button(list, resources, session.small_font,
						shift_rect_y(layout.export_diag_btn, origin_y), "EXPORT DIAGNOSTICS",
						palette, true, false, false);

			if (this->allow_reset_save_)
			{
				draw_panel(list, shift_rect_y(layout.danger_panel_rect, origin_y),
						   palette.danger.premultiplied(0.7f), palette.panel_alt, panel_border);
				const labrador::RectangleF reset_w = shift_rect_y(layout.reset_btn, origin_y);
				draw_panel(list, reset_w, palette.danger, palette.panel, panel_border);
				draw_centered_text(list, resources, session.mono_font, reset_w, "RESET SAVE",
								   palette.danger);
			}
		}

		// Clipped focus ring for scrolled items.
		if (show_focus && !modal_open)
		{
			labrador::RectangleF focus_local;
			if (control_local_rect(layout, focused, focus_local))
			{
				draw_focus_ring(list, shift_rect_y(focus_local, origin_y), palette,
								focus_pulse_time);
			}
		}
	}

	if (prev_clip.has_value())
	{
		list.set_clip_rect(*prev_clip);
	}
	else
	{
		list.clear_clip_rect();
	}

	draw_scrollbar(list, clip, layout.content_height, clamped_scroll, max_scroll,
				   this->scrolling_drag_, palette);

	// Toast slot sits cleanly between the body panel and Back button.
	const labrador::RectangleF toast_box = toast_rect(eh);
	if (this->toast_timer_ > 0.0f && !this->toast_text_.empty())
	{
		const labrador::Colour toast_col = this->toast_is_error_ ? palette.danger : palette.accent;
		draw_panel(list, toast_box, toast_col, palette.bg, panel_border);
		const std::string msg = truncate_text(resources, small_text_font, this->toast_text_,
											  toast_box.width - 12.0f, cam_scale);
		draw_centered_text(list, resources, small_text_font, toast_box, msg, toast_col);
	}
	else if (session.status_banner_timer() <= 0.0f)
	{
		const char* hint = (max_scroll > 0.5f)
							   ? (session.save.tap_only_mode ? "Q/E: Tabs  UP/DN: Scroll"
															 : "Q/E: Tabs  UP/DN or Drag: Scroll")
#if !defined(__EMSCRIPTEN__)
							   : "Q/E: Tabs  F11: Screen  F5: Reload";
#else
							   : "Q/E: Switch category tabs";
#endif
		draw_centered_text(
			list, resources, small_text_font, toast_box,
			truncate_text(resources, small_text_font, hint, toast_box.width - 12.0f, cam_scale),
			palette.text_muted);
	}

	// Footer Back button (plus tap-friendly scroll buttons when scrollable)
	const FooterRects footer = footer_rects(eh, max_scroll);
	draw_button(list, resources, session.mono_font, footer.back, "BACK", palette, true, false,
				true);
	if (footer.has_scroll_buttons)
	{
		const bool can_scroll_up = clamped_scroll > 0.5f;
		const bool can_scroll_down = clamped_scroll < max_scroll - 0.5f;
		draw_button(list, resources, session.mono_font, footer.scroll_up, "UP", palette,
					can_scroll_up, false, false);
		draw_button(list, resources, session.mono_font, footer.scroll_down, "DN", palette,
					can_scroll_down, false, false);
	}

	// Unclipped focus ring for pinned controls (tab bar & back button).
	if (show_focus && !modal_open)
	{
		if (focused == ControlId::tab_bar)
		{
			draw_focus_ring(list, tabs[static_cast<std::size_t>(this->category_)], palette,
							focus_pulse_time);
		}
		else if (focused == ControlId::back)
		{
			draw_focus_ring(list, footer.back, palette, focus_pulse_time);
		}
	}

	// Two-step Reset Save confirmation modal
	if (this->confirm_reset_)
	{
		list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
					   labrador::Colour::black.premultiplied(0.78f));
		draw_panel(list, modal_panel, palette.danger, palette.panel, 2.5f);
		draw_centered_text(
			list, resources, session.mono_font,
			labrador::RectangleF(modal_panel.x, modal_panel.y + 14.0f, modal_panel.width, 22.0f),
			"DELETE ALL PROGRESS?", palette.danger);
		const labrador::RectangleF msg_box(modal_panel.x + 12.0f, modal_panel.y + 42.0f,
										   modal_panel.width - 24.0f, 82.0f);
		draw_panel(list, msg_box, palette.border, palette.panel_alt, 1.0f);
		draw_ui_text(list, session.mono_font, this->reset_message_,
					 labrador::Vector2F(msg_box.x + 8.0f, msg_box.y + 10.0f), palette.text);

		draw_panel(list, modal_confirm_btn, palette.text, palette.danger, 1.5f);
		draw_centered_text(list, resources, session.mono_font, modal_confirm_btn, "RESET NOW",
						   contrasting_ink(palette.danger));
		draw_button(list, resources, session.mono_font, modal_cancel_btn, "CANCEL", palette);
		if (show_focus)
		{
			draw_focus_ring(list, this->modal_focus_ == 0 ? modal_confirm_btn : modal_cancel_btn,
							palette, focus_pulse_time);
		}
	}

	// Two-step Save Import confirmation modal
	if (this->confirm_import_)
	{
		const bool overwriting = session.has_existing_save;
		const labrador::Colour modal_accent = overwriting ? palette.danger : palette.accent;
		list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
					   labrador::Colour::black.premultiplied(0.78f));
		draw_panel(list, modal_panel, modal_accent, palette.panel, 2.5f);
		draw_centered_text(
			list, resources, session.mono_font,
			labrador::RectangleF(modal_panel.x, modal_panel.y + 14.0f, modal_panel.width, 22.0f),
			overwriting ? "OVERWRITE SAVE?" : "IMPORT SAVE?", modal_accent);
		const labrador::RectangleF msg_box(modal_panel.x + 12.0f, modal_panel.y + 42.0f,
										   modal_panel.width - 24.0f, 82.0f);
		draw_panel(list, msg_box, palette.border, palette.panel_alt, 1.0f);
		draw_ui_text(list, session.mono_font, this->import_message_,
					 labrador::Vector2F(msg_box.x + 8.0f, msg_box.y + 10.0f), palette.text);

		draw_panel(list, modal_confirm_btn, palette.text, modal_accent, 1.5f);
		draw_centered_text(list, resources, session.mono_font, modal_confirm_btn, "IMPORT",
						   contrasting_ink(modal_accent));
		draw_button(list, resources, session.mono_font, modal_cancel_btn, "CANCEL", palette);
		if (show_focus)
		{
			draw_focus_ring(list,
							this->import_modal_focus_ == 0 ? modal_confirm_btn : modal_cancel_btn,
							palette, focus_pulse_time);
		}
	}

	// Global status banner (e.g. F5 hot-reload diagnostics).
	session.draw_status_banner(list, resources, this->view_height_);
}
} // namespace manaclub::game
