#pragma once

#include "engine/input/mouse.h"
#include "engine/input/touch.h"
#include "engine/math/rectanglef.h"
#include "engine/math/rectanglei.h"
#include "engine/math/vector2f.h"
#include "engine/math/vector2i.h"
#include "engine/render/camera.h"
#include "engine/render/colour.h"
#include "engine/render/render_resources.h"
#include "engine/render/renderer.h"
#include "engine/render/viewport.h"
#include "rules/card.h"
#include "rules/mana.h"
#include "world/pack.h"

#include <array>
#include <cstdint>
#include <optional>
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
class PackAssets;

inline constexpr float logical_width = 288.0f;
inline constexpr float logical_height = 512.0f;
inline constexpr float max_logical_height = 640.0f;

enum class ScalingMode : std::uint8_t
{
	integer_pixel,
	aspect_fit,
};

struct PortraitView
{
	labrador::Viewport viewport;
	labrador::Camera camera = labrador::Camera::default_camera;
	int integer_scale = 1;
	float effective_scale = 1.0f;
	float logical_h = logical_height;
	ScalingMode scaling_mode = ScalingMode::integer_pixel;
};

PortraitView compute_portrait_view(const labrador::Vector2F& resolution,
								   ScalingMode mode = ScalingMode::integer_pixel) noexcept;

inline labrador::RectangleF offset_rect_y(const labrador::RectangleF& rect, float dy) noexcept
{
	return labrador::RectangleF(rect.x, rect.y + dy, rect.width, rect.height);
}

inline labrador::RectangleF expand_rect_h(const labrador::RectangleF& rect, float dh) noexcept
{
	return labrador::RectangleF(rect.x, rect.y, rect.width, rect.height + dh);
}

struct UiFontScaleMap
{
	std::array<labrador::FontHandle, 4> small_fonts{}; // 1x..4x
	std::array<labrador::FontHandle, 4> mono_fonts{};  // 1x..4x
	std::array<labrador::FontHandle, 4> title_fonts{}; // 1x..4x
};

struct ScaledFontChoice
{
	labrador::FontHandle font;
	float draw_scale = 1.0f;
};

void set_ui_font_scale_map(const UiFontScaleMap& map) noexcept;
ScaledFontChoice select_scaled_font(labrador::FontHandle base_font, float camera_scale) noexcept;
labrador::Vector2F measure_ui_text(const labrador::RenderResources& resources,
								   labrador::FontHandle base_font, std::string_view text,
								   float camera_scale = 1.0f);

void set_colorblind_mode(bool enabled) noexcept;
bool colorblind_mode() noexcept;

void set_high_contrast_mode(bool enabled) noexcept;
bool high_contrast_mode() noexcept;

void set_large_text_mode(bool enabled) noexcept;
bool large_text_mode() noexcept;
labrador::FontHandle route_accessible_font(labrador::FontHandle base_font) noexcept;

// Lightweight deferred text entry enabling quad -> sprite -> text batching.
struct DeferredUiText
{
	labrador::FontHandle font;
	std::string text;
	labrador::Vector2F pos = labrador::Vector2F::zero;
	labrador::RectangleF rect{};
	labrador::Colour colour = labrador::Colour::white;
	bool centered = false;
};

void flush_deferred_ui_text(labrador::DrawList& list, const labrador::RenderResources& resources,
							std::span<const DeferredUiText> items);

using PointerUnwarpFn = labrador::Vector2F (*)(const labrador::Vector2F&, const void*);
void set_pointer_unwarp(PointerUnwarpFn fn, const void* ctx) noexcept;

using UiStringLookupFn = std::string_view (*)(const world::LocaleTable*, std::string_view key,
											  std::string_view fallback);

labrador::Vector2F screen_to_world(const labrador::Vector2F& raw_screen,
								   const labrador::Camera& camera,
								   const labrador::Viewport& viewport) noexcept;

labrador::Vector2F screen_to_world(const labrador::Vector2I& raw_screen,
								   const labrador::Camera& camera,
								   const labrador::Viewport& viewport) noexcept;

void draw_foil_shimmer(labrador::DrawList& list, const labrador::RectangleF& rect, float anim_time,
					   bool reduce_motion,
					   const labrador::Vector2F& tilt = labrador::Vector2F::zero);

void draw_ui_text(labrador::DrawList& list, const labrador::RenderResources& resources,
				  labrador::FontHandle font, std::string_view text,
				  const labrador::Vector2F& position, const labrador::Colour& colour);

void draw_ui_text(labrador::DrawList& list, labrador::FontHandle font, std::string_view text,
				  const labrador::Vector2F& position, const labrador::Colour& colour);

struct PaletteColours
{
	labrador::Colour bg = labrador::Colour(20, 24, 36);
	labrador::Colour panel = labrador::Colour(34, 41, 59);
	labrador::Colour panel_alt = labrador::Colour(26, 32, 46);
	labrador::Colour border = labrador::Colour(104, 122, 156);
	labrador::Colour accent = labrador::Colour(242, 193, 78);
	labrador::Colour text = labrador::Colour(244, 241, 234);
	labrador::Colour text_muted = labrador::Colour(160, 172, 194);
	labrador::Colour danger = labrador::Colour(220, 82, 82);
	labrador::Colour success = labrador::Colour(88, 196, 118);
	labrador::Colour mana_generic = labrador::Colour(138, 146, 162);
	std::array<labrador::Colour, rules::mana_color_count> mana_colors = {
		labrador::Colour(236, 224, 176), // W
		labrador::Colour(74, 150, 226),	 // U
		labrador::Colour(134, 96, 178),	 // B
		labrador::Colour(222, 88, 72),	 // R
		labrador::Colour(78, 172, 102),	 // G
	};
};

labrador::Colour colour_from_hex_or(std::string_view hex, const labrador::Colour& fallback);

PaletteColours build_palette(const world::PaletteInfo& info);
PaletteColours apply_high_contrast(const PaletteColours& base) noexcept;

struct UiThemeContext
{
	PaletteColours palette{};
	UiFontScaleMap font_scale_map{};
	const world::LocaleTable* locale = nullptr;
	UiStringLookupFn string_lookup = nullptr;
	bool colorblind = false;
	bool high_contrast = false;
	bool large_text = false;
	bool reduce_motion = false;
	std::string active_mood_id{};
	PointerUnwarpFn pointer_unwarp = nullptr;
	const void* pointer_unwarp_ctx = nullptr;

	std::string_view tr(std::string_view key, std::string_view fallback) const
	{
		if (this->string_lookup != nullptr)
		{
			return this->string_lookup(this->locale, key, fallback);
		}
		return fallback;
	}
};

UiThemeContext& current_ui_theme_context() noexcept;
const UiThemeContext& get_ui_theme_context() noexcept;

class ScopedUiThemeContext
{
public:
	explicit ScopedUiThemeContext(UiThemeContext next);
	~ScopedUiThemeContext() noexcept;

	ScopedUiThemeContext(const ScopedUiThemeContext&) = delete;
	ScopedUiThemeContext& operator=(const ScopedUiThemeContext&) = delete;
	ScopedUiThemeContext(ScopedUiThemeContext&&) = delete;
	ScopedUiThemeContext& operator=(ScopedUiThemeContext&&) = delete;

private:
	UiThemeContext previous_;
};

// Maps common typographic punctuation (UTF-8 E2 80 xx) onto crisp ASCII
// equivalents unless active_font is non-null and already contains the native
// code point, keeping measure/wrap/draw consistent.
std::string_view normalize_ui_punctuation(std::string_view text, std::string& scratch,
										  const labrador::Font* active_font = nullptr);

// Pack-agnostic descriptor capturing WUBRG colors, card types, and rarity
// for split headers, metallic bezels, enchantment borders, and Saga rails.
// Named CardFrameDescriptor to avoid colliding with CardFrameStyle enum in card_renderer.h.
struct CardFrameDescriptor
{
	rules::ManaColorFlags color_flags{};
	std::array<labrador::Colour, rules::mana_color_count> palette_colors{};
	std::size_t color_count = 0;
	labrador::Colour primary_colour = labrador::Colour::white;
	labrador::Colour secondary_colour = labrador::Colour::white;
	bool is_multicolor = false;
	bool is_dual_land = false;
	bool is_land = false;
	bool is_generic_land = false;
	bool is_artifact = false;
	bool is_equipment = false;
	bool is_enchantment = false;
	bool is_aura = false;
	bool is_saga = false;
	bool is_creature = false;
	bool is_instant_or_sorcery = false;
	rules::CardRarity rarity = rules::CardRarity::common;
};

CardFrameDescriptor build_card_frame_descriptor(const rules::CardDef& card,
												const PaletteColours& palette) noexcept;

labrador::Colour card_accent_colour(const rules::CardDef& card,
									const PaletteColours& palette) noexcept;

labrador::Colour rarity_colour(rules::CardRarity rarity, const PaletteColours& palette) noexcept;

labrador::Colour contrasting_ink(const labrador::Colour& bg) noexcept;

bool contains(const labrador::RectangleF& rect, const labrador::Vector2F& pt) noexcept;

labrador::RectangleI world_rect_to_clip(const labrador::RectangleF& world_rect,
										const labrador::Camera& camera,
										const labrador::Viewport& viewport) noexcept;

bool is_utf8_whitespace(char32_t code_point) noexcept;
char32_t upper_utf8_code_point(char32_t code_point) noexcept;
void pop_utf8_code_point(std::string& text);
std::string trim_utf8(std::string_view text);

std::string truncate_text(const labrador::RenderResources& resources, labrador::FontHandle font,
						  std::string_view text, float max_width, float camera_scale = 1.0f);

// UTF-8 word wrapper capable of breaking overly long words and unspaced
// scripts on code point boundaries without slicing multi-byte sequences.
std::string wrap_utf8_text(const labrador::RenderResources& resources, labrador::FontHandle font,
						   std::string_view text, float max_width, float camera_scale = 1.0f);

// Tracks mouse left-button and primary touch contact seamlessly into 288x512
// world coordinates, distinguishing short taps, drags, and long presses (card inspect).
struct PointerSnapshot
{
	bool pressed = false;
	bool held = false;
	bool released = false;
	bool tap_released = false;
	bool long_pressed = false;
	bool drag_started = false;
	bool dragging = false;
	bool drag_released = false;
	bool right_pressed = false;
	float wheel_delta = 0.0f;
	labrador::Vector2F pos = labrador::Vector2F::zero;
	labrador::Vector2F press_pos = labrador::Vector2F::zero;
	// Cumulative displacement from press_pos while dragging (or on drag release).
	labrador::Vector2F drag_delta = labrador::Vector2F::zero;
	// Per-frame displacement from the previous pointer position while held or released.
	labrador::Vector2F drag_step = labrador::Vector2F::zero;
};

// Treats drag releases as taps when motor-accessibility tap_only_mode is enabled.
inline bool effective_tap_released(const PointerSnapshot& ptr, bool tap_only_mode) noexcept
{
	return ptr.tap_released || (tap_only_mode && ptr.drag_released);
}

// Returns press_pos when tap_only_mode promotes a drifted drag release into a tap,
// and pos otherwise.
inline labrador::Vector2F effective_tap_pos(const PointerSnapshot& ptr, bool tap_only_mode) noexcept
{
	return (!ptr.tap_released && tap_only_mode && ptr.drag_released) ? ptr.press_pos : ptr.pos;
}

class PointerTracker
{
public:
	PointerSnapshot update(float dt, const labrador::Mouse& mouse, const labrador::Touch& touch,
						   const labrador::Camera& camera, const labrador::Viewport& viewport);

private:
	bool active_ = false;
	bool from_touch_ = false;
	std::uint32_t touch_id_ = 0;
	float held_time_ = 0.0f;
	bool long_press_fired_ = false;
	bool dragging_ = false;
	labrador::Vector2F press_pos_ = labrador::Vector2F::zero;
	labrador::Vector2F last_pos_ = labrador::Vector2F::zero;
};

void draw_focus_ring(labrador::DrawList& list, const labrador::RectangleF& rect,
					 const PaletteColours& palette, float pulse_time = 0.0f);

void draw_panel(labrador::DrawList& list, const labrador::RectangleF& rect,
				const labrador::Colour& border, const labrador::Colour& fill,
				float border_px = 2.0f);

void draw_centered_text(labrador::DrawList& list, const labrador::RenderResources& resources,
						labrador::FontHandle font, const labrador::RectangleF& rect,
						std::string_view text, const labrador::Colour& colour);

void draw_button(labrador::DrawList& list, const labrador::RenderResources& resources,
				 labrador::FontHandle font, const labrador::RectangleF& rect, std::string_view text,
				 const PaletteColours& palette, bool enabled = true, bool active = false,
				 bool accent = false);

void draw_mana_pip(labrador::DrawList& list, const labrador::RenderResources& resources,
				   labrador::FontHandle small_font, const labrador::Vector2F& center,
				   const labrador::Colour& colour, std::string_view label, float radius = 5.5f,
				   std::optional<rules::ManaColor> color_hint = std::nullopt,
				   std::vector<DeferredUiText>* deferred_text = nullptr);

void draw_mana_cost(labrador::DrawList& list, const labrador::RenderResources& resources,
					labrador::FontHandle small_font, float right_x, float center_y,
					const rules::ManaCost& cost, const PaletteColours& palette, float radius = 4.5f,
					float max_width = -1.0f, bool has_x_cost = false,
					std::vector<DeferredUiText>* deferred_text = nullptr);

void draw_keyword_badges(labrador::DrawList& list, const labrador::RenderResources& resources,
						 labrador::FontHandle small_font, float x, float y,
						 rules::KeywordFlags keywords, const PaletteColours& palette,
						 float max_width = -1.0f, bool compact_glyphs = false,
						 std::vector<DeferredUiText>* deferred_text = nullptr,
						 rules::KeywordFlags counter_keywords = {});

void draw_pixel_arrow(labrador::DrawList& list, const labrador::Vector2F& from,
					  const labrador::Vector2F& to, const labrador::Colour& colour,
					  float shaft_width = 2.5f);

void draw_portrait_box(labrador::DrawList& list, const labrador::RenderResources& resources,
					   labrador::FontHandle small_font, const PackAssets* assets,
					   std::string_view portrait_key, std::string_view fallback_name,
					   const labrador::RectangleF& rect, const PaletteColours& palette,
					   const labrador::Colour& border_colour);

// Renders an equipped avatar cosmetic badge using its portrait sprite frame
// when available, or a deterministic pixel silhouette/palette-tint fallback.
void draw_avatar_badge(labrador::DrawList& list, const labrador::RenderResources& resources,
					   labrador::FontHandle small_font, const PackAssets* assets,
					   const world::PackData* pack, std::string_view avatar_id,
					   const labrador::RectangleF& rect, const PaletteColours& palette,
					   const labrador::Colour& border_colour,
					   std::string_view fallback_label = "YOU");

void draw_badge_box(labrador::DrawList& list, const labrador::RenderResources& resources,
					labrador::FontHandle small_font, const PackAssets* assets,
					std::string_view badge_key, const labrador::RectangleF& rect,
					const PaletteColours& palette, bool earned, bool locked = false);
} // namespace manaclub::game
