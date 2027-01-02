#include "game/glyph_atlas.h"

#include "engine/core/file_path.h"
#include "engine/core/utf8.h"
#include "engine/render/font.h"
#include "engine/render/resource_factory.h"
#include "engine/render/sprite_font_file.h"
#include "engine/render/texture_data.h"
#include "engine/render/texture_format.h"
#include "engine/render/truetype_font_file.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>

namespace manaclub::game
{
namespace
{
	constexpr std::size_t max_font_file_bytes = 64u * 1024u * 1024u;
	constexpr int atlas_padding = 1;

	bool read_binary_file_bounded(const std::string& path, std::vector<unsigned char>& out_bytes,
								  std::string& out_error)
	{
		if (path.empty())
		{
			out_error = "Font path is empty.";
			return false;
		}
		const std::filesystem::path fs_path = labrador::path_from_utf8(path);
		std::error_code ec;
		const std::filesystem::file_status st = std::filesystem::symlink_status(fs_path, ec);
		if (ec || st.type() != std::filesystem::file_type::regular)
		{
			out_error = "Font path is not a regular non-symlink file: " + path;
			return false;
		}
		std::ifstream in(fs_path, std::ios::binary | std::ios::ate);
		if (!in)
		{
			out_error = "Failed to open font file: " + path;
			return false;
		}
		const std::streampos end_pos = in.tellg();
		if (end_pos <= 0)
		{
			out_error = "Font file is empty or unreadable: " + path;
			return false;
		}
		const std::uint64_t file_size = static_cast<std::uint64_t>(end_pos);
		if (file_size > static_cast<std::uint64_t>(max_font_file_bytes))
		{
			out_error = "Font file exceeds 64 MiB limit: " + path;
			return false;
		}
		in.seekg(0, std::ios::beg);
		std::vector<unsigned char> buf(static_cast<std::size_t>(file_size));
		if (!in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(file_size)))
		{
			out_error = "Failed to read font file: " + path;
			return false;
		}
		out_bytes = std::move(buf);
		out_error.clear();
		return true;
	}

	bool is_recordable_bmp_codepoint(char32_t cp) noexcept
	{
		// Skip ASCII/C1 controls, surrogates, U+FFFD, and non-BMP scalars
		// (TrueTypeFontOptions only supports BMP code points <= U+FFFF).
		if (cp < 0x20u || (cp >= 0x7Fu && cp <= 0x9Fu))
		{
			return false;
		}
		if (cp == 0xFFFDu || (cp >= 0xD800u && cp <= 0xDFFFu) || cp > 0xFFFFu)
		{
			return false;
		}
		return true;
	}

	struct StandardFontSlotSpec
	{
		const char* name;
		float height_scale; // Relative to base_pixel_height (12.0f).
	};

	constexpr std::array<StandardFontSlotSpec, 9> standard_font_slots = {{
		{"ui_small", 9.0f / 12.0f},
		{"ui_mono", 1.0f},
		{"ui_title", 18.0f / 12.0f},
		{"ui_24", 2.0f},
		{"ui_27", 27.0f / 12.0f},
		{"ui_36", 3.0f},
		{"ui_48", 4.0f},
		{"ui_54", 54.0f / 12.0f},
		{"ui_72", 6.0f},
	}};

	struct ResolvedBakeTarget
	{
		std::string name;
		float pixel_height = 12.0f;
	};

	float default_scale_for_family(int family_index, std::size_t tier_index) noexcept
	{
		const float mult = static_cast<float>(tier_index + 1u);
		switch (family_index)
		{
		case 0: // small
			return (9.0f / 12.0f) * mult;
		case 1: // mono
			return mult;
		case 2: // title
			return (18.0f / 12.0f) * mult;
		default:
			return mult;
		}
	}

	std::optional<labrador::SpriteFontFile>
	merge_sprite_fonts(const labrador::SpriteFontFile& primary,
					   const labrador::SpriteFontFile& fallback, int max_atlas_side, int padding)
	{
		struct SourceRef
		{
			const labrador::SpriteFontFile* file = nullptr;
			std::size_t glyph_index = 0u;
		};

		std::vector<SourceRef> combined;
		combined.reserve(primary.glyphs.size() + fallback.glyphs.size());
		std::set<char32_t> seen;

		for (std::size_t i = 0u; i < primary.glyphs.size(); ++i)
		{
			if (seen.insert(primary.glyphs[i].character).second)
			{
				combined.push_back(SourceRef{&primary, i});
			}
		}
		for (std::size_t i = 0u; i < fallback.glyphs.size(); ++i)
		{
			if (seen.insert(fallback.glyphs[i].character).second)
			{
				combined.push_back(SourceRef{&fallback, i});
			}
		}

		// Sort non-empty glyphs tallest-first for compact deterministic shelf packing.
		std::vector<std::size_t> pack_order;
		pack_order.reserve(combined.size());
		for (std::size_t i = 0u; i < combined.size(); ++i)
		{
			const labrador::Glyph& g = combined[i].file->glyphs[combined[i].glyph_index];
			if (g.subrect.width > 0 && g.subrect.height > 0)
			{
				pack_order.push_back(i);
			}
		}
		std::sort(pack_order.begin(), pack_order.end(),
				  [&](std::size_t a, std::size_t b)
				  {
					  const labrador::Glyph& ga = combined[a].file->glyphs[combined[a].glyph_index];
					  const labrador::Glyph& gb = combined[b].file->glyphs[combined[b].glyph_index];
					  if (ga.subrect.height != gb.subrect.height)
					  {
						  return ga.subrect.height > gb.subrect.height;
					  }
					  return ga.subrect.width > gb.subrect.width;
				  });

		struct PlacedRect
		{
			int x = 0;
			int y = 0;
		};

		auto try_shelf_pack = [&](int atlas_w, int atlas_h,
								  std::vector<PlacedRect>& out_pos) -> bool
		{
			out_pos.assign(pack_order.size(), PlacedRect{});
			int cursor_x = 0;
			int cursor_y = 0;
			int shelf_h = 0;
			for (std::size_t k = 0u; k < pack_order.size(); ++k)
			{
				const labrador::Glyph& g =
					combined[pack_order[k]].file->glyphs[combined[pack_order[k]].glyph_index];
				const int cell_w = g.subrect.width + padding * 2;
				const int cell_h = g.subrect.height + padding * 2;
				if (cell_w > atlas_w || cell_h > atlas_h)
				{
					return false;
				}
				if (cursor_x + cell_w > atlas_w)
				{
					cursor_x = 0;
					cursor_y += shelf_h;
					shelf_h = 0;
				}
				if (cursor_y + cell_h > atlas_h)
				{
					return false;
				}
				out_pos[k] = PlacedRect{cursor_x + padding, cursor_y + padding};
				cursor_x += cell_w;
				if (cell_h > shelf_h)
				{
					shelf_h = cell_h;
				}
			}
			return true;
		};

		int atlas_w = DynamicGlyphAtlas::min_dynamic_atlas_side;
		int atlas_h = DynamicGlyphAtlas::min_dynamic_atlas_side;
		std::vector<PlacedRect> placed;
		bool packed = pack_order.empty();
		while (!packed)
		{
			if (try_shelf_pack(atlas_w, atlas_h, placed))
			{
				packed = true;
				break;
			}
			if (atlas_w <= atlas_h)
			{
				if (atlas_w >= max_atlas_side)
				{
					if (atlas_h >= max_atlas_side)
					{
						break;
					}
					atlas_h = (atlas_h > max_atlas_side / 2) ? max_atlas_side : (atlas_h * 2);
				}
				else
				{
					atlas_w = (atlas_w > max_atlas_side / 2) ? max_atlas_side : (atlas_w * 2);
				}
			}
			else
			{
				if (atlas_h >= max_atlas_side)
				{
					if (atlas_w >= max_atlas_side)
					{
						break;
					}
					atlas_w = (atlas_w > max_atlas_side / 2) ? max_atlas_side : (atlas_w * 2);
				}
				else
				{
					atlas_h = (atlas_h > max_atlas_side / 2) ? max_atlas_side : (atlas_h * 2);
				}
			}
		}

		if (!packed)
		{
			return std::nullopt;
		}

		labrador::SpriteFontFile result;
		result.line_spacing =
			(primary.line_spacing > 0.0f) ? primary.line_spacing : fallback.line_spacing;
		result.atlas.format = labrador::TextureFormat::r8g8b8a8_unorm;
		result.atlas.width = atlas_w;
		result.atlas.height = atlas_h;
		result.atlas.levels.push_back(
			labrador::texture_level(result.atlas.format, atlas_w, atlas_h, 0u));
		result.atlas.pixels.assign(
			static_cast<std::size_t>(atlas_w) * static_cast<std::size_t>(atlas_h) * 4u, 0u);

		result.glyphs.reserve(combined.size());
		for (const SourceRef& ref : combined)
		{
			labrador::Glyph g = ref.file->glyphs[ref.glyph_index];
			g.subrect = labrador::RectangleI(0, 0, 0, 0);
			result.glyphs.push_back(g);
		}

		for (std::size_t k = 0u; k < pack_order.size(); ++k)
		{
			const std::size_t combined_idx = pack_order[k];
			const SourceRef& ref = combined[combined_idx];
			const labrador::Glyph& src_g = ref.file->glyphs[ref.glyph_index];
			const labrador::TextureData& src_atlas = ref.file->atlas;
			const PlacedRect& dst = placed[k];

			if (src_atlas.format != labrador::TextureFormat::r8g8b8a8_unorm ||
				src_g.subrect.x < 0 || src_g.subrect.y < 0 ||
				src_g.subrect.x + src_g.subrect.width > src_atlas.width ||
				src_g.subrect.y + src_g.subrect.height > src_atlas.height)
			{
				continue;
			}

			result.glyphs[combined_idx].subrect =
				labrador::RectangleI(dst.x, dst.y, src_g.subrect.width, src_g.subrect.height);

			const std::size_t row_bytes = static_cast<std::size_t>(src_g.subrect.width) * 4u;
			for (int row = 0; row < src_g.subrect.height; ++row)
			{
				const std::size_t src_off = (static_cast<std::size_t>(src_g.subrect.y + row) *
												 static_cast<std::size_t>(src_atlas.width) +
											 static_cast<std::size_t>(src_g.subrect.x)) *
											4u;
				const std::size_t dst_off =
					(static_cast<std::size_t>(dst.y + row) * static_cast<std::size_t>(atlas_w) +
					 static_cast<std::size_t>(dst.x)) *
					4u;
				std::memcpy(result.atlas.pixels.data() + dst_off, src_atlas.pixels.data() + src_off,
							row_bytes);
			}
		}

		// Preserve ASCII stand-in '?' if present, else primary's stand-in, else ' '.
		const char32_t preferred_stand_in = (primary.stand_in != 0) ? primary.stand_in : U'?';
		if (seen.find(preferred_stand_in) != seen.end())
		{
			result.stand_in = preferred_stand_in;
		}
		else if (seen.find(U'?') != seen.end())
		{
			result.stand_in = U'?';
		}
		else if (seen.find(U' ') != seen.end())
		{
			result.stand_in = U' ';
		}
		else
		{
			result.stand_in = 0;
		}
		return result;
	}

	labrador::TrueTypeFontOptions make_bake_options(const std::vector<char32_t>& codepoints,
													float pixel_height, int max_atlas_side,
													char32_t stand_in)
	{
		labrador::TrueTypeFontOptions opts;
		opts.pixel_height = pixel_height;
		opts.ranges.clear();
		opts.extra_codepoints = codepoints;
		opts.stand_in = stand_in;
		opts.padding = atlas_padding;
		opts.max_atlas_side = max_atlas_side;
		return opts;
	}

	std::optional<labrador::SpriteFontFile>
	bake_with_fallback(std::span<const unsigned char> primary_bytes, std::string_view primary_label,
					   std::span<const unsigned char> fallback_bytes,
					   std::string_view fallback_label, const std::vector<char32_t>& requested,
					   float pixel_height, int max_atlas_side, std::string& out_error)
	{
		if (requested.empty())
		{
			out_error = "No code points requested.";
			return std::nullopt;
		}

		std::optional<labrador::SpriteFontFile> primary_baked;
		if (!primary_bytes.empty())
		{
			try
			{
				const auto opts = make_bake_options(requested, pixel_height, max_atlas_side, U'?');
				primary_baked =
					labrador::bake_truetype_font_bytes(primary_bytes, opts, primary_label);
			}
			catch (const std::exception& ex)
			{
				out_error = ex.what();
			}
		}

		if (fallback_bytes.empty())
		{
			return primary_baked;
		}

		std::vector<char32_t> missing;
		if (primary_baked.has_value())
		{
			std::set<char32_t> present;
			for (const labrador::Glyph& g : primary_baked->glyphs)
			{
				present.insert(g.character);
			}
			for (const char32_t cp : requested)
			{
				if (present.find(cp) == present.end())
				{
					missing.push_back(cp);
				}
			}
			if (missing.empty())
			{
				return primary_baked;
			}
		}
		else
		{
			missing = requested;
		}

		try
		{
			const char32_t fb_stand_in = primary_baked.has_value() ? 0u : U'?';
			const auto fb_opts =
				make_bake_options(missing, pixel_height, max_atlas_side, fb_stand_in);
			const labrador::SpriteFontFile fb_baked =
				labrador::bake_truetype_font_bytes(fallback_bytes, fb_opts, fallback_label);
			if (!primary_baked.has_value())
			{
				return fb_baked;
			}
			std::optional<labrador::SpriteFontFile> merged =
				merge_sprite_fonts(*primary_baked, fb_baked, max_atlas_side, atlas_padding);
			if (merged.has_value())
			{
				return merged;
			}
			// Merged atlas exceeded max_atlas_side; keep primary intact.
			out_error = "Merged primary+fallback font exceeded max_atlas_side.";
			return primary_baked;
		}
		catch (const std::exception& ex)
		{
			if (!primary_baked.has_value())
			{
				out_error = ex.what();
			}
			// Fallback had none of the missing glyphs or failed to bake; keep primary.
			return primary_baked;
		}
	}

	void record_npc_strings(DynamicGlyphAtlas& atlas, const world::NpcDef& npc)
	{
		atlas.record_codepoints(npc.name);
		atlas.record_codepoints(npc.title);
		atlas.record_codepoints(npc.greeting);
		atlas.record_codepoints(npc.victory_line);
		atlas.record_codepoints(npc.defeat_line);
		atlas.record_codepoints(npc.rematch_greeting);
		atlas.record_codepoints(npc.post_defeat_greeting);
		for (const world::DialogueVariant& dv : npc.dialogue_variants)
		{
			atlas.record_codepoints(dv.line);
		}
		for (const std::string& line : npc.ambient_lines)
		{
			atlas.record_codepoints(line);
		}
		for (const world::AiTellLine& tell : npc.ai_tells)
		{
			atlas.record_codepoints(tell.text);
		}
	}
} // namespace

DynamicGlyphAtlas::DynamicGlyphAtlas()
{
	const std::vector<char32_t>& base = baseline_codepoints();
	for (const char32_t cp : base)
	{
		this->codepoints_.insert(cp);
	}
}

const std::vector<char32_t>& DynamicGlyphAtlas::baseline_codepoints()
{
	static const std::vector<char32_t> k_baseline = []()
	{
		std::vector<char32_t> cps;
		cps.reserve(102u);
		for (char32_t cp = 32u; cp <= 126u; ++cp)
		{
			cps.push_back(cp);
		}
		cps.push_back(160u);
		cps.push_back(168u);
		cps.push_back(176u);
		cps.push_back(184u);
		cps.push_back(305u);
		cps.push_back(0x2018u);
		cps.push_back(0x2019u);
		return cps;
	}();
	return k_baseline;
}

bool DynamicGlyphAtlas::load_primary_font(const std::string& path)
{
	std::vector<unsigned char> buf;
	if (!read_binary_file_bounded(path, buf, this->last_error_))
	{
		return false;
	}
	this->primary_label_ = path;
	return this->load_primary_bytes(std::move(buf));
}

bool DynamicGlyphAtlas::load_primary_bytes(std::vector<unsigned char> bytes)
{
	if (bytes.empty())
	{
		this->last_error_ = "Primary font buffer is empty.";
		return false;
	}
	this->primary_bytes_ = std::move(bytes);
	this->dirty_ = true;
	this->last_error_.clear();
	return true;
}

bool DynamicGlyphAtlas::load_fallback_font(const std::string& path)
{
	std::vector<unsigned char> buf;
	if (!read_binary_file_bounded(path, buf, this->last_error_))
	{
		return false;
	}
	this->fallback_label_ = path;
	return this->load_fallback_bytes(std::move(buf));
}

bool DynamicGlyphAtlas::load_fallback_bytes(std::vector<unsigned char> bytes)
{
	if (bytes.empty())
	{
		this->last_error_ = "Fallback font buffer is empty.";
		return false;
	}
	this->fallback_bytes_ = std::move(bytes);
	this->dirty_ = true;
	this->last_error_.clear();
	return true;
}

void DynamicGlyphAtlas::clear_fallback_font() noexcept
{
	if (!this->fallback_bytes_.empty())
	{
		this->fallback_bytes_.clear();
		this->fallback_label_ = "fallback";
		this->dirty_ = true;
	}
}

void DynamicGlyphAtlas::set_font_slot_name(labrador::FontHandle handle, std::string name)
{
	if (!handle.valid() || name.empty())
	{
		return;
	}
	for (SlotNameOverride& entry : this->slot_name_overrides_)
	{
		if (entry.handle == handle)
		{
			entry.name = std::move(name);
			return;
		}
	}
	this->slot_name_overrides_.push_back(SlotNameOverride{handle, std::move(name)});
}

void DynamicGlyphAtlas::record_codepoints(std::string_view utf8)
{
	std::size_t idx = 0u;
	while (idx < utf8.size())
	{
		if (this->codepoints_.size() >= max_dynamic_glyphs)
		{
			return;
		}
		const char32_t cp = labrador::next_utf8_code_point(utf8, idx);
		if (!is_recordable_bmp_codepoint(cp))
		{
			continue;
		}
		if (this->codepoints_.insert(cp).second)
		{
			this->dirty_ = true;
		}
	}
}

void DynamicGlyphAtlas::collect_pack_codepoints(const world::PackData& pack)
{
	this->record_codepoints(pack.display_name);
	this->record_codepoints(pack.currency_name);
	this->record_codepoints(pack.author);
	this->record_codepoints(pack.description);

	for (const rules::CardDef& card : pack.cards)
	{
		this->record_codepoints(card.name);
		this->record_codepoints(card.rules_text);
		this->record_codepoints(card.flavor_text);
		for (const std::string& st : card.subtypes)
		{
			this->record_codepoints(st);
		}
		for (const rules::ModalOption& opt : card.modal_options)
		{
			this->record_codepoints(opt.label);
		}
		for (const rules::SagaChapterDef& ch : card.saga_chapters)
		{
			this->record_codepoints(ch.label);
		}
		for (const rules::ActivatedAbilityDef& ab : card.activated_abilities)
		{
			this->record_codepoints(ab.label);
		}
		if (card.back_face.has_value())
		{
			const rules::CardFaceDef& back = *card.back_face;
			this->record_codepoints(back.name);
			this->record_codepoints(back.rules_text);
			this->record_codepoints(back.flavor_text);
			for (const std::string& st : back.subtypes)
			{
				this->record_codepoints(st);
			}
			for (const rules::ActivatedAbilityDef& ab : back.activated_abilities)
			{
				this->record_codepoints(ab.label);
			}
		}
	}

	for (const world::DeckDef& deck : pack.decks)
	{
		this->record_codepoints(deck.name);
		this->record_codepoints(deck.archetype_tag);
		this->record_codepoints(deck.difficulty_tag);
		this->record_codepoints(deck.summary);
	}

	for (const world::BoosterDef& booster : pack.boosters)
	{
		this->record_codepoints(booster.name);
	}

	for (const world::ClubDef& club : pack.clubs)
	{
		this->record_codepoints(club.name);
		this->record_codepoints(club.badge_name);
		for (const world::ClubProp& prop : club.props)
		{
			this->record_codepoints(prop.label);
			this->record_codepoints(prop.tip_line);
		}
		for (const world::NpcDef& npc : club.npcs)
		{
			record_npc_strings(*this, npc);
		}
	}

	for (const world::PuzzleDef& puzzle : pack.puzzles)
	{
		this->record_codepoints(puzzle.title);
		this->record_codepoints(puzzle.description);
		this->record_codepoints(puzzle.hint);
		for (const std::string& h : puzzle.hints)
		{
			this->record_codepoints(h);
		}
	}

	for (const world::CosmeticDef& cos : pack.cosmetics)
	{
		this->record_codepoints(cos.name);
		this->record_codepoints(cos.description);
	}

	for (const world::LimitedCubeDef& cube : pack.limited_cubes)
	{
		this->record_codepoints(cube.name);
		this->record_codepoints(cube.description);
	}

	for (const world::AchievementDef& ach : pack.pack_achievements)
	{
		this->record_codepoints(ach.name);
		this->record_codepoints(ach.description);
	}

	for (const world::BountyTemplateDef& b : pack.pack_bounties)
	{
		this->record_codepoints(b.label);
	}

	for (const world::QuestDef& q : pack.quests)
	{
		this->record_codepoints(q.title);
		this->record_codepoints(q.description);
		for (const world::QuestChoiceDef& choice : q.choices)
		{
			this->record_codepoints(choice.label);
			this->record_codepoints(choice.summary);
		}
	}

	for (const world::SpireRelicDef& relic : pack.spire_relics)
	{
		this->record_codepoints(relic.name);
		this->record_codepoints(relic.description);
	}

	for (const world::SpireEncounterDef& enc : pack.spire_encounters)
	{
		this->record_codepoints(enc.name);
		this->record_codepoints(enc.title);
	}

	for (const world::BeatSheetDef& sheet : pack.beat_sheets)
	{
		for (const world::BeatStepDef& step : sheet.steps)
		{
			this->record_codepoints(step.speaker_name);
			this->record_codepoints(step.line);
			for (const world::BeatChoiceDef& choice : step.choices)
			{
				this->record_codepoints(choice.label);
				this->record_codepoints(choice.response_line);
			}
		}
	}

	for (const world::LocaleManifestEntry& entry : pack.locale_entries)
	{
		this->record_codepoints(entry.display_name);
	}

	for (const world::RivalArcDef& arc : pack.rival_arcs)
	{
		this->record_codepoints(arc.name);
		this->record_codepoints(arc.title);
		for (const world::RivalStageDef& stage : arc.stages)
		{
			this->record_codepoints(stage.greeting);
			this->record_codepoints(stage.victory_line);
			this->record_codepoints(stage.defeat_line);
			for (const world::DialogueVariant& dv : stage.dialogue_variants)
			{
				this->record_codepoints(dv.line);
			}
			for (const world::AiTellLine& tell : stage.ai_tells)
			{
				this->record_codepoints(tell.text);
			}
		}
	}

	if (pack.has_tutorial)
	{
		record_npc_strings(*this, pack.tutorial.tutor_npc);
		for (const world::TutorialHintRule& rule : pack.tutorial.hints)
		{
			this->record_codepoints(rule.text);
		}
	}
}

void DynamicGlyphAtlas::reset_to_baseline()
{
	const std::vector<char32_t>& base = baseline_codepoints();
	std::set<char32_t> fresh(base.begin(), base.end());
	if (this->codepoints_ != fresh)
	{
		this->codepoints_ = std::move(fresh);
		this->dirty_ = true;
	}
}

void DynamicGlyphAtlas::replace_pack_codepoints(const world::PackData& pack,
												std::span<const std::string_view> extra_strings)
{
	DynamicGlyphAtlas collector;
	collector.collect_pack_codepoints(pack);
	for (const std::string_view s : extra_strings)
	{
		collector.record_codepoints(s);
	}
	if (this->codepoints_ != collector.codepoints_)
	{
		this->codepoints_ = std::move(collector.codepoints_);
		this->dirty_ = true;
	}
}

bool DynamicGlyphAtlas::rebake_if_dirty(labrador::Renderer& renderer,
										labrador::RenderResources& resources,
										const UiFontScaleMap& scale_map, float base_pixel_height)
{
	if (!this->dirty_)
	{
		return false;
	}
	if (this->primary_bytes_.empty() && this->fallback_bytes_.empty())
	{
		this->last_error_ = "No TrueType font data loaded.";
		return false;
	}
	if (!std::isfinite(base_pixel_height) || base_pixel_height <= 0.0f)
	{
		this->last_error_ = "base_pixel_height must be finite and positive.";
		return false;
	}

	int max_atlas_side = max_dynamic_atlas_side;
	if (const std::optional<std::uint32_t> dev_limit = renderer.texture_dimension_limit();
		dev_limit.has_value())
	{
		const std::uint32_t clamped_u =
			std::min<std::uint32_t>(*dev_limit, static_cast<std::uint32_t>(max_dynamic_atlas_side));
		max_atlas_side = std::max(min_dynamic_atlas_side, static_cast<int>(clamped_u));
	}

	// Collect unique font slots referenced by scale_map.
	std::vector<ResolvedBakeTarget> targets;
	auto add_unique_target = [&](const std::string& name, float pixel_height)
	{
		if (name.empty() || !std::isfinite(pixel_height) || pixel_height <= 0.0f)
		{
			return;
		}
		for (const ResolvedBakeTarget& existing : targets)
		{
			if (existing.name == name)
			{
				return;
			}
		}
		targets.push_back(ResolvedBakeTarget{name, pixel_height});
	};

	const std::array<const std::array<labrador::FontHandle, 4>*, 3> families = {{
		&scale_map.small_fonts,
		&scale_map.mono_fonts,
		&scale_map.title_fonts,
	}};

	auto find_override_name = [&](labrador::FontHandle h) -> const std::string*
	{
		for (const SlotNameOverride& entry : this->slot_name_overrides_)
		{
			if (entry.handle == h)
			{
				return &entry.name;
			}
		}
		return nullptr;
	};

	// First match any explicit handle->name overrides registered by callers/tests.
	for (std::size_t f = 0u; f < families.size(); ++f)
	{
		for (std::size_t t = 0u; t < families[f]->size(); ++t)
		{
			const labrador::FontHandle h = (*families[f])[t];
			if (!h.valid())
			{
				continue;
			}
			if (const std::string* override_name = find_override_name(h); override_name != nullptr)
			{
				add_unique_target(*override_name, base_pixel_height * default_scale_for_family(
																		  static_cast<int>(f), t));
			}
		}
	}

	// Then match standard content/fonts/ names present in RenderResources.
	for (const StandardFontSlotSpec& spec : standard_font_slots)
	{
		labrador::FontHandle resolved;
		try
		{
			resolved = resources.resolve_sprite_font(spec.name);
		}
		catch (const std::out_of_range&)
		{
			continue;
		}
		bool used_in_map = false;
		for (const auto* fam : families)
		{
			for (const labrador::FontHandle h : *fam)
			{
				if (h.valid() && h == resolved)
				{
					used_in_map = true;
					break;
				}
			}
			if (used_in_map)
			{
				break;
			}
		}
		if (used_in_map)
		{
			add_unique_target(spec.name, base_pixel_height * spec.height_scale);
		}
	}

	if (targets.empty())
	{
		this->last_error_ = "No matching font slots found in UiFontScaleMap.";
		return false;
	}

	const std::vector<char32_t> requested(this->codepoints_.begin(), this->codepoints_.end());
	const std::vector<char32_t>& baseline = baseline_codepoints();

	std::size_t baked_ok = 0u;
	std::size_t max_glyphs_baked = 0u;
	std::size_t downgraded_slots = 0u;
	std::string first_error;

	for (const ResolvedBakeTarget& target : targets)
	{
		const float clamped_height = std::clamp(target.pixel_height, 1.0f, 512.0f);
		std::string bake_err;
		std::optional<labrador::SpriteFontFile> baked = bake_with_fallback(
			this->primary_bytes_, this->primary_label_, this->fallback_bytes_,
			this->fallback_label_, requested, clamped_height, max_atlas_side, bake_err);

		bool slot_downgraded = false;
		// If the full dynamic set overflows max_atlas_side for a large HiDPI tier,
		// retry that slot with the 102 baseline code points so it remains valid,
		// and record the downgrade explicitly rather than hiding it.
		if (!baked.has_value() && requested.size() > baseline.size())
		{
			std::string retry_err;
			baked = bake_with_fallback(this->primary_bytes_, this->primary_label_,
									   this->fallback_bytes_, this->fallback_label_, baseline,
									   clamped_height, max_atlas_side, retry_err);
			if (baked.has_value())
			{
				slot_downgraded = true;
				++downgraded_slots;
				if (first_error.empty())
				{
					first_error = "Font slot '" + target.name +
								  "' overflowed max_atlas_side with " +
								  std::to_string(requested.size()) + " glyphs and fell back to " +
								  std::to_string(baseline.size()) + " baseline glyphs" +
								  (bake_err.empty() ? "." : (": " + bake_err));
				}
			}
			else if (first_error.empty() && !bake_err.empty())
			{
				first_error = std::move(bake_err);
			}
		}

		if (!baked.has_value())
		{
			if (first_error.empty())
			{
				first_error = bake_err.empty() ? ("Failed to bake font slot '" + target.name + "'.")
											   : std::move(bake_err);
			}
			continue;
		}

		try
		{
			labrador::add_font_asset(renderer, resources, target.name, *baked);
			++baked_ok;
			if (!slot_downgraded && baked->glyphs.size() > max_glyphs_baked)
			{
				max_glyphs_baked = baked->glyphs.size();
			}
			else if (baked_ok == 1u && max_glyphs_baked == 0u)
			{
				max_glyphs_baked = baked->glyphs.size();
			}
		}
		catch (const std::exception& ex)
		{
			if (first_error.empty())
			{
				first_error = ex.what();
			}
		}
	}

	if (baked_ok == 0u)
	{
		this->downgraded_slot_count_ = 0u;
		this->last_error_ = first_error.empty() ? "All font slot bakes failed." : first_error;
		return false;
	}

	this->last_baked_glyph_count_ = max_glyphs_baked;
	this->downgraded_slot_count_ = downgraded_slots;
	this->last_error_ = std::move(first_error);
	this->dirty_ = false;
	return true;
}
} // namespace manaclub::game
