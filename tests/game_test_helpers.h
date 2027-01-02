#pragma once

#include <doctest/doctest.h>

#include "engine/input/gamepad_reader.h"
#include "engine/input/gamepads.h"
#include "engine/input/keyboard.h"
#include "engine/input/mouse.h"
#include "engine/input/scripted_gamepad_source.h"
#include "engine/input/touch.h"
#include "engine/audio/audio_device.h"
#include "engine/audio/audio_resources.h"
#include "engine/audio/music_stream.h"
#include "engine/core/diagnostic.h"
#include "engine/core/file_path.h"
#include "engine/core/utf8.h"
#include "engine/render/font.h"
#include "engine/render/render_resources.h"
#include "engine/render/renderer.h"
#include "engine/render/resource_factory.h"
#include "game/audio_manager.h"
#include "game/card_renderer.h"
#include "game/desktop_prefs.h"
#include "game/diagnostics_log.h"
#include "game/duel_hud.h"
#include "game/duel_layout.h"
#include "game/duel_modals.h"
#include "game/duel_target_flow.h"
#include "game/duel_vfx.h"
#include "game/overworld_map.h"
#include "game/pack_assets.h"
#include "game/pack_loader.h"
#include "game/post_duel_routing.h"
#include "game/resume_io.h"
#include "game/save_io.h"
#include "game/screen_transition.h"
#include "game/session_model.h"
#include "game/tutorial_script.h"
#include "game/ui_input.h"
#include "game/ui_theme.h"
#include "game/zip_import.h"
#include "rules/ai.h"
#include "rules/card.h"
#include "rules/catalog.h"
#include "rules/match.h"
#include "world/bounties.h"
#include "world/campaign.h"
#include "world/club.h"
#include "world/deck_code.h"
#include "world/modifiers.h"
#include "world/puzzle.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace manaclub::game_test
{
inline bool rects_overlap(const labrador::RectangleF& a, const labrador::RectangleF& b,
						  float eps = 0.001f) noexcept
{
	return a.x < (b.x + b.width - eps) && b.x < (a.x + a.width - eps) &&
		   a.y < (b.y + b.height - eps) && b.y < (a.y + a.height - eps);
}

inline void check_rect_in_bounds(const labrador::RectangleF& rect, float view_height)
{
	CHECK(rect.width > 0.0f);
	CHECK(rect.height > 0.0f);
	CHECK(rect.x >= -0.001f);
	CHECK(rect.y >= -0.001f);
	CHECK(rect.x + rect.width <= game::logical_width + 0.01f);
	CHECK(rect.y + rect.height <= view_height + 0.01f);
}

inline void check_pairwise_disjoint(const std::vector<labrador::RectangleF>& rects)
{
	for (std::size_t i = 0; i < rects.size(); ++i)
	{
		for (std::size_t j = i + 1; j < rects.size(); ++j)
		{
			CHECK_FALSE(rects_overlap(rects[i], rects[j]));
		}
	}
}

inline void check_mirrored_x(const labrador::RectangleF& normal,
							 const labrador::RectangleF& left_handed)
{
	CHECK(left_handed.x == doctest::Approx(game::logical_width - normal.x - normal.width));
	CHECK(left_handed.y == doctest::Approx(normal.y));
	CHECK(left_handed.width == doctest::Approx(normal.width));
	CHECK(left_handed.height == doctest::Approx(normal.height));
}

inline rules::CardDef make_tf_land(const char* id, const char* name, rules::ManaColor color)
{
	rules::CardDef card;
	card.id = id;
	card.name = name;
	card.type = rules::CardType::land;
	card.produces_colors = {color};
	return card;
}

inline rules::CardDef make_tf_creature(const char* id, const char* name, const char* cost,
									   int power, int toughness, int ward_cost = 0,
									   bool is_token = false)
{
	rules::CardDef card;
	card.id = id;
	card.name = name;
	card.cost = rules::parse_mana_cost(cost);
	card.type = rules::CardType::creature;
	card.power = power;
	card.toughness = toughness;
	card.ward_cost = ward_cost;
	card.is_token = is_token;
	return card;
}

inline int add_tf_perm(rules::MatchState& match, int controller, const char* card_id,
					   bool tapped = false, bool sick = false, bool is_token = false)
{
	rules::Permanent perm;
	perm.instance_id = match.next_instance_id++;
	perm.card_id = card_id;
	perm.controller = controller;
	perm.tapped = tapped;
	perm.summoning_sick = sick;
	perm.is_token = is_token;
	match.battlefield.push_back(perm);
	return perm.instance_id;
}

inline rules::MatchState make_tf_match()
{
	rules::MatchState match;
	match.active_player = 0;
	match.priority_player = 0;
	match.phase = rules::Phase::main_1;
	match.turn_number = 3;
	match.players[0].life = 20;
	match.players[1].life = 20;
	match.players[0].library = {"t_mountain", "t_mountain", "t_mountain"};
	match.players[1].library = {"t_mountain", "t_mountain", "t_mountain"};
	return match;
}

inline std::string read_text_file(const std::filesystem::path& path)
{
	std::ifstream in(path, std::ios::binary);
	if (!in)
	{
		throw std::runtime_error("Failed to open test input file: " + path.string());
	}
	std::ostringstream ss;
	ss << in.rdbuf();
	return ss.str();
}

inline void write_text_file(const std::filesystem::path& path, std::string_view content)
{
	std::filesystem::create_directories(path.parent_path());
	std::ofstream out(path, std::ios::binary | std::ios::trunc);
	if (!out)
	{
		throw std::runtime_error("Failed to write test output file: " + path.string());
	}
	out.write(content.data(), static_cast<std::streamsize>(content.size()));
}

struct ScopedTempDir
{
	std::filesystem::path path;

	explicit ScopedTempDir(const std::string& tag)
	{
		static int counter = 0;
		++counter;
		path = std::filesystem::temp_directory_path() /
			   ("manaclub_w5c_" + tag + "_" + std::to_string(counter));
		std::error_code ec;
		std::filesystem::remove_all(path, ec);
		std::filesystem::create_directories(path);
	}

	~ScopedTempDir()
	{
		std::error_code ec;
		std::filesystem::remove_all(path, ec);
	}

	ScopedTempDir(const ScopedTempDir&) = delete;
	ScopedTempDir& operator=(const ScopedTempDir&) = delete;
};

struct ScopedSaveCleanup
{
	std::vector<std::string> pack_ids;

	void track(const std::string& pack_id)
	{
		pack_ids.push_back(pack_id);
		remove_files_for(pack_id);
	}

	~ScopedSaveCleanup()
	{
		for (const std::string& id : pack_ids)
		{
			remove_files_for(id);
		}
	}

	static void remove_files_for(const std::string& pack_id) noexcept
	{
		try
		{
			const std::string save_path = game::campaign_save_path(pack_id);
			const std::string resume_path = game::resume_snapshot_path(pack_id);
			std::error_code ec;
			std::filesystem::remove(save_path, ec);
			std::filesystem::remove(save_path + ".bak", ec);
			std::filesystem::remove(resume_path, ec);
			std::filesystem::remove(resume_path + ".bak", ec);
		}
		catch (...)
		{
		}
	}
};

inline void copy_demo_pack_with_id(const std::filesystem::path& dest_dir,
								   const std::string& pack_id)
{
	const std::filesystem::path src_dir(MANACLUB_DEMO_PACK_DIR);
	std::filesystem::create_directories(dest_dir);

	std::string pack_json = read_text_file(src_dir / "pack.json");
	const std::string needle = "\"id\": \"demo\"";
	const std::size_t pos = pack_json.find(needle);
	REQUIRE(pos != std::string::npos);
	pack_json.replace(pos, needle.size(), "\"id\": \"" + pack_id + "\"");
	write_text_file(dest_dir / "pack.json", pack_json);

	constexpr std::array<const char*, 9> copy_files = {{
		"palette.json",
		"cards.json",
		"decks.json",
		"clubs.json",
		"boosters.json",
		"puzzles.json",
		"quests.json",
		"beats.json",
		"spire.json",
	}};
	for (const char* name : copy_files)
	{
		const std::filesystem::path src_file = src_dir / name;
		std::error_code ec;
		if (std::filesystem::exists(src_file, ec) && !ec)
		{
			write_text_file(dest_dir / name, read_text_file(src_file));
		}
	}
	const std::filesystem::path src_locales = src_dir / "locales";
	std::error_code loc_ec;
	if (std::filesystem::is_directory(src_locales, loc_ec) && !loc_ec)
	{
		std::filesystem::create_directories(dest_dir / "locales");
		for (const auto& entry : std::filesystem::directory_iterator(src_locales))
		{
			if (entry.is_regular_file())
			{
				write_text_file(dest_dir / "locales" / entry.path().filename(),
								read_text_file(entry.path()));
			}
		}
	}
}

inline std::unique_ptr<labrador::Font> make_fixed_width_test_font(int advance_w, int line_h)
{
	std::vector<labrador::Glyph> glyphs;
	glyphs.reserve(100);
	auto push_glyph = [&](char32_t cp)
	{
		labrador::Glyph g;
		g.character = cp;
		g.subrect = labrador::RectangleI(0, 0, advance_w, line_h);
		g.x_offset = 0.0f;
		g.y_offset = 0.0f;
		g.x_advance = 0.0f;
		glyphs.push_back(g);
	};
	for (char32_t cp = 32; cp <= 126; ++cp)
	{
		push_glyph(cp);
	}
	push_glyph(U'\u00E9');	   // 2-byte UTF-8: é
	push_glyph(U'\u03A9');	   // 2-byte UTF-8: Ω
	push_glyph(U'\u2605');	   // 3-byte UTF-8: ★
	push_glyph(U'\U0001F600'); // 4-byte UTF-8: 😀

	auto font = std::make_unique<labrador::Font>(labrador::TextureHandle{}, std::move(glyphs),
												 static_cast<float>(line_h));
	font->set_stand_in('?');
	return font;
}

struct ScopedFontScaleMap
{
	explicit ScopedFontScaleMap(const game::UiFontScaleMap& map)
	{
		game::set_ui_font_scale_map(map);
	}

	~ScopedFontScaleMap()
	{
		game::set_ui_font_scale_map(game::UiFontScaleMap{});
	}

	ScopedFontScaleMap(const ScopedFontScaleMap&) = delete;
	ScopedFontScaleMap& operator=(const ScopedFontScaleMap&) = delete;
};

inline bool is_valid_utf8_prefix_of_codepoints(std::string_view value)
{
	std::size_t idx = 0;
	while (idx < value.size())
	{
		const std::size_t before = idx;
		const char32_t cp = labrador::next_utf8_code_point(value, idx);
		if (idx <= before || cp == U'\uFFFD')
		{
			return false;
		}
	}
	return true;
}

struct ScopedAccessibilityFlags
{
	bool prev_hc = false;
	bool prev_lt = false;

	ScopedAccessibilityFlags()
		: prev_hc(game::high_contrast_mode()), prev_lt(game::large_text_mode())
	{
	}

	~ScopedAccessibilityFlags()
	{
		game::set_high_contrast_mode(this->prev_hc);
		game::set_large_text_mode(this->prev_lt);
	}

	ScopedAccessibilityFlags(const ScopedAccessibilityFlags&) = delete;
	ScopedAccessibilityFlags& operator=(const ScopedAccessibilityFlags&) = delete;
};

inline bool rects_overlap_x(const labrador::RectangleF& a, const labrador::RectangleF& b,
							float eps = 0.01f) noexcept
{
	return a.x < (b.x + b.width - eps) && b.x < (a.x + a.width - eps);
}

inline bool same_colour(const labrador::Colour& a, const labrador::Colour& b) noexcept
{
	return a.r == doctest::Approx(b.r) && a.g == doctest::Approx(b.g) &&
		   a.b == doctest::Approx(b.b) && a.a == doctest::Approx(b.a);
}

inline float approx_luminance(const labrador::Colour& c) noexcept
{
	return 0.299f * c.r + 0.587f * c.g + 0.114f * c.b;
}

inline std::string strip_whitespace_and_newlines(std::string_view text)
{
	std::string out;
	out.reserve(text.size());
	std::size_t idx = 0;
	while (idx < text.size())
	{
		const std::size_t cp_start = idx;
		const char32_t cp = labrador::next_utf8_code_point(text, idx);
		if (!game::is_utf8_whitespace(cp))
		{
			out.append(text.substr(cp_start, idx - cp_start));
		}
	}
	return out;
}

inline std::vector<std::string> split_lines(std::string_view text)
{
	std::vector<std::string> lines;
	std::size_t start = 0;
	while (start <= text.size())
	{
		const std::size_t nl = text.find('\n', start);
		if (nl == std::string_view::npos)
		{
			lines.emplace_back(text.substr(start));
			break;
		}
		lines.emplace_back(text.substr(start, nl - start));
		start = nl + 1;
	}
	return lines;
}

inline void press_single_key(labrador::Keyboard& keyboard, game::UiInput& ui_input,
							 labrador::Key key, game::UiInputSnapshot& out_snap)
{
	keyboard.on_key_down(key);
	keyboard.poll();
	out_snap = ui_input.update(0.016f, &keyboard, nullptr, false);
	keyboard.on_key_up(key);
	keyboard.poll();
	(void)ui_input.update(0.016f, &keyboard, nullptr, false);
}

inline int active_ai_actor(const rules::MatchState& match) noexcept
{
	if (match.phase == rules::Phase::mulligan)
	{
		return (!match.players[0].mulligan_kept || match.players[0].bottom_cards_needed > 0) ? 0
																							 : 1;
	}
	if (const std::optional<int> cp = match.pending_choice_player(); cp.has_value())
	{
		return *cp;
	}
	if (!match.pending_triggers.empty())
	{
		return match.pending_triggers.front().controller;
	}
	if (match.phase == rules::Phase::combat_blockers && !match.combat.blockers_declared)
	{
		return 1 - match.active_player;
	}
	if (match.phase == rules::Phase::combat_blockers && !match.combat.blocker_order_declared)
	{
		return match.active_player;
	}
	return match.priority_player;
}

struct ScopedAllAccessibilityFlags
{
	bool prev_cb = false;
	bool prev_hc = false;
	bool prev_lt = false;

	ScopedAllAccessibilityFlags()
		: prev_cb(game::colorblind_mode()), prev_hc(game::high_contrast_mode()),
		  prev_lt(game::large_text_mode())
	{
	}

	~ScopedAllAccessibilityFlags()
	{
		game::set_colorblind_mode(this->prev_cb);
		game::set_high_contrast_mode(this->prev_hc);
		game::set_large_text_mode(this->prev_lt);
	}

	ScopedAllAccessibilityFlags(const ScopedAllAccessibilityFlags&) = delete;
	ScopedAllAccessibilityFlags& operator=(const ScopedAllAccessibilityFlags&) = delete;
};

struct TempDirGuard
{
	std::filesystem::path dir;
	explicit TempDirGuard(const std::string& label)
		: dir(std::filesystem::temp_directory_path() / label)
	{
		std::error_code ec;
		std::filesystem::remove_all(this->dir, ec);
		std::filesystem::create_directories(this->dir, ec);
	}
	~TempDirGuard()
	{
		std::error_code ec;
		std::filesystem::remove_all(this->dir, ec);
	}
};

struct ScopedTempDesktopPrefsDir
{
	std::filesystem::path dir;
	std::string dir_utf8;
	std::filesystem::path primary;
	std::filesystem::path backup;

	ScopedTempDesktopPrefsDir()
	{
		static std::uint64_t counter = 0;
		const std::uint64_t tick =
			static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
		const std::string name =
			"manaclub_test_prefs_" + std::to_string(tick) + "_" + std::to_string(++counter);
		this->dir = std::filesystem::temp_directory_path() / name;
		std::error_code ec;
		std::filesystem::remove_all(this->dir, ec);
		std::filesystem::create_directories(this->dir, ec);
		this->dir_utf8 = labrador::path_to_utf8(this->dir);
		this->primary = labrador::path_from_utf8(game::desktop_prefs_path(this->dir_utf8));
		this->backup = labrador::path_from_utf8(game::desktop_prefs_path(this->dir_utf8) + ".bak");
	}

	~ScopedTempDesktopPrefsDir()
	{
		std::error_code ec;
		std::filesystem::remove_all(this->dir, ec);
	}

	ScopedTempDesktopPrefsDir(const ScopedTempDesktopPrefsDir&) = delete;
	ScopedTempDesktopPrefsDir& operator=(const ScopedTempDesktopPrefsDir&) = delete;
};

inline std::unique_ptr<labrador::Font> make_drawable_test_font(labrador::TextureHandle atlas,
															   int advance_w, int line_h)
{
	std::vector<labrador::Glyph> glyphs;
	glyphs.reserve(96);
	for (char32_t cp = 32; cp <= 126; ++cp)
	{
		labrador::Glyph g;
		g.character = cp;
		g.subrect = labrador::RectangleI(0, 0, advance_w, line_h);
		g.x_offset = 0.0f;
		g.y_offset = 0.0f;
		g.x_advance = 0.0f;
		glyphs.push_back(g);
	}
	auto font =
		std::make_unique<labrador::Font>(atlas, std::move(glyphs), static_cast<float>(line_h));
	font->set_stand_in('?');
	return font;
}

inline bool try_init_null_renderer(labrador::Renderer& renderer,
								   labrador::RenderResources& resources,
								   labrador::FontHandle& out_mono, labrador::FontHandle& out_small)
{
	try
	{
		renderer.create_device(nullptr, 288, 512, 1);
	}
	catch (const std::invalid_argument&)
	{
		return false;
	}
	if (renderer.device_info().kind != labrador::RenderDeviceKind::null_device)
	{
		return false;
	}
	renderer.set_resources(&resources);
	labrador::add_white_texture(renderer, resources);
	resources.add_font("w3c_mono", make_drawable_test_font(resources.white_texture(), 6, 10));
	resources.add_font("w3c_small", make_drawable_test_font(resources.white_texture(), 5, 8));
	out_mono = resources.resolve_sprite_font("w3c_mono");
	out_small = resources.resolve_sprite_font("w3c_small");
	return true;
}

inline rules::ActivatedAbilityDef make_mana_ability(int amount,
													std::optional<rules::ManaColor> mana_color,
													bool tap = true, bool sacrifice_self = false)
{
	rules::ActivatedAbilityDef ab;
	ab.tap = tap;
	ab.sacrifice_self = sacrifice_self;
	rules::SpellEffect ab_eff;
	ab_eff.kind = rules::EffectKind::add_mana;
	ab_eff.amount = amount;
	ab_eff.mana_color = mana_color;
	ab.effects.push_back(std::move(ab_eff));
	return ab;
}

inline const game::DuelLandBadge* find_land_badge(const std::vector<game::DuelLandBadge>& badges,
												  rules::ManaColor color,
												  bool is_colorless = false) noexcept
{
	for (const game::DuelLandBadge& b : badges)
	{
		if (is_colorless)
		{
			if (b.is_colorless)
			{
				return &b;
			}
		}
		else if (!b.is_colorless && b.color == color)
		{
			return &b;
		}
	}
	return nullptr;
}
} // namespace manaclub::game_test
