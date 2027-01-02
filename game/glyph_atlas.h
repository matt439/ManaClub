#pragma once

#include "engine/render/render_resources.h"
#include "engine/render/renderer.h"
#include "game/ui_theme.h"
#include "world/pack.h"

#include <cstddef>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::world
{
struct LocaleTable;
} // namespace manaclub::world

namespace manaclub::game
{
// Dynamically tracks BMP Unicode code points used by active pack/locale text
// and rebakes TrueType font atlas slots in-place between frames via Labrador's
// runtime TrueType baker. Zero edits to external/labrador are required.
class DynamicGlyphAtlas
{
public:
	static constexpr std::size_t max_dynamic_glyphs = 2048u;
	static constexpr int max_dynamic_atlas_side = 2048;
	static constexpr int min_dynamic_atlas_side = 64;

	DynamicGlyphAtlas();

	// Exact 102 baseline code points from content/fonts/ui_mono.json:
	// [32, 126], 160, 168, 176, 184, 305, U+2018, U+2019.
	static const std::vector<char32_t>& baseline_codepoints();

	bool load_primary_font(const std::string& path);
	bool load_primary_bytes(std::vector<unsigned char> bytes);
	bool load_fallback_font(const std::string& path);
	bool load_fallback_bytes(std::vector<unsigned char> bytes);
	void clear_fallback_font() noexcept;

	bool has_primary_font() const noexcept
	{
		return !this->primary_bytes_.empty();
	}
	bool has_fallback_font() const noexcept
	{
		return !this->fallback_bytes_.empty();
	}

	// Optional mapping from a FontHandle in UiFontScaleMap to its resource name
	// when a caller registers font slots under non-standard names.
	void set_font_slot_name(labrador::FontHandle handle, std::string name);

	// Scans UTF-8 text and records unseen BMP scalar code points up to
	// max_dynamic_glyphs. Marks the atlas dirty when new code points are added.
	void record_codepoints(std::string_view utf8);

	// Scans user-visible strings across a PackData instance and records all
	// discovered BMP code points.
	void collect_pack_codepoints(const world::PackData& pack);

	// Resets tracked code points back to the 102 baseline glyphs, marking the
	// atlas dirty only if non-baseline code points were removed.
	void reset_to_baseline();

	// Replaces tracked code points with baseline + pack strings + extra_strings
	// so pack/locale switches do not monotonically accumulate stale glyphs.
	// Marks dirty_ only when the resulting set differs from the current set.
	void replace_pack_codepoints(const world::PackData& pack,
								 std::span<const std::string_view> extra_strings = {});

	bool needs_rebake() const noexcept
	{
		return this->dirty_;
	}
	std::size_t glyph_count() const noexcept
	{
		return this->codepoints_.size();
	}
	bool contains_requested(char32_t codepoint) const noexcept
	{
		return this->codepoints_.find(codepoint) != this->codepoints_.end();
	}
	std::size_t last_baked_glyph_count() const noexcept
	{
		return this->last_baked_glyph_count_;
	}
	std::size_t downgraded_slot_count() const noexcept
	{
		return this->downgraded_slot_count_;
	}
	const std::string& last_error() const noexcept
	{
		return this->last_error_;
	}

	// Re-bakes dirty font slots into existing RenderResources slots via
	// labrador::bake_truetype_font_bytes + labrador::add_font_asset.
	//
	// PRECONDITION: MUST only be called outside an open frame (never between
	// Renderer::begin_frame() and Renderer::submit()).
	bool rebake_if_dirty(labrador::Renderer& renderer, labrador::RenderResources& resources,
						 const UiFontScaleMap& scale_map, float base_pixel_height = 12.0f);

private:
	struct SlotNameOverride
	{
		labrador::FontHandle handle;
		std::string name;
	};

	std::set<char32_t> codepoints_;
	std::vector<unsigned char> primary_bytes_;
	std::vector<unsigned char> fallback_bytes_;
	std::string primary_label_ = "primary";
	std::string fallback_label_ = "fallback";
	std::vector<SlotNameOverride> slot_name_overrides_;
	bool dirty_ = false;
	std::size_t last_baked_glyph_count_ = 0u;
	std::size_t downgraded_slot_count_ = 0u;
	std::string last_error_;
};
} // namespace manaclub::game
