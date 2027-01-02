#include "game/pack_loader.h"
#include "rules/compact_sort.h"

#include "engine/app/content_root.h"
#include "engine/assets/json.h"
#include "engine/core/file_path.h"
#include "game/hardened_fs.h"
#include "game/json_codec.h"
#include "game/pack_loader_internal.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace manaclub::game::pack_loader_detail
{
std::string extract_entity_id(const labrador::JsonValue& node, std::size_t index)
{
	try
	{
		if (node.is_object() && node.has("id"))
		{
			const std::string id = node.identifier("id");
			if (!id.empty())
			{
				return id;
			}
		}
	}
	catch (const std::exception&)
	{
	}
	return "#" + std::to_string(index);
}

void add_error_diag(std::vector<world::PackDiagnostic>& diags, std::string file,
					std::string entity_id, std::string field, std::string message)
{
	diags.push_back(world::PackDiagnostic{
		world::PackDiagnosticSeverity::error,
		std::move(file),
		std::move(entity_id),
		std::move(field),
		std::move(message),
	});
}
} // namespace manaclub::game::pack_loader_detail

namespace manaclub::game
{
namespace
{
	constexpr std::array<std::string_view, 24> k_pack_manifest_allowed = {
		"schema_version",
		"id",
		"display_name",
		"currency_name",
		"min_deck_size",
		"max_copies_per_card",
		"max_creature_slots",
		"max_support_slots",
		"starter_decks",
		"audio",
		"art_sheets",
		"duplicate_refund",
		"singles_pricing",
		"author",
		"version",
		"description",
		"icon",
		"crafting_shards",
		"shop_deals",
		"foil_pricing",
		"limited_entry_fees",
		"cosmetics",
		"limited_cubes",
		"locales",
	};

	// Mirrors world/pack.cpp limits to reject oversized untrusted packs before allocation.
	constexpr int k_max_cube_pack_count = 24;
	constexpr int k_max_cube_pack_size = 64;
	constexpr int k_max_cube_total_draft_cards = 512;
	constexpr int k_max_cube_sealed_pool_size = 512;

	std::filesystem::path read_env_packs_dir()
	{
#if defined(_WIN32)
		struct FreeDeleter
		{
			void operator()(void* ptr) const noexcept
			{
				std::free(ptr);
			}
		};
		wchar_t* raw = nullptr;
		std::size_t len = 0u;
		if (_wdupenv_s(&raw, &len, L"MANACLUB_PACKS_DIR") != 0 || raw == nullptr)
		{
			return {};
		}
		const std::unique_ptr<wchar_t, FreeDeleter> guard(raw);
		return std::filesystem::path(guard.get());
#else
		const char* raw = std::getenv("MANACLUB_PACKS_DIR");
		if (raw == nullptr || *raw == '\0')
		{
			return {};
		}
		return labrador::path_from_utf8(raw);
#endif
	}

	void require_valid_slug(std::string_view value, const std::string& where,
							std::string_view field_name)
	{
		if (!world::is_valid_slug(value))
		{
			throw std::runtime_error(where + " field '" + std::string(field_name) + "' value '" +
									 std::string(value) +
									 "' must be a valid ASCII slug ([a-z0-9_-]+, 1.." +
									 std::to_string(world::max_slug_length) + " chars).");
		}
	}

	void validate_optional_asset_slug(std::string_view value, const std::string& where,
									  std::string_view field_name)
	{
		if (!value.empty())
		{
			require_valid_slug(value, where, field_name);
		}
	}

	std::string join_path(const std::string& dir, std::string_view file)
	{
		if (dir.empty() || dir.back() == '/' || dir.back() == '\\')
		{
			return dir + std::string(file);
		}
		return dir + "/" + std::string(file);
	}

	std::string read_active_pack_file(const std::string& path)
	{
		const std::optional<labrador::JsonDocument> doc_opt =
			fs_hardening::read_json_file_bounded_nofollow(labrador::path_from_utf8(path), path,
														  max_pack_json_bytes,
														  max_json_nesting_depth, true);
		const labrador::JsonValue root = doc_opt->root();
		constexpr std::array<std::string_view, 1> allowed = {"active_pack"};
		root.reject_unknown_keys(allowed);

		const std::string active_pack = root.identifier("active_pack");
		require_valid_slug(active_pack, root.where(), "active_pack");
		return active_pack;
	}

	world::PackAudioConfig load_audio_config(const labrador::JsonValue& node)
	{
		constexpr std::array<std::string_view, 8> allowed = {
			"club_bgm",	  "duel_bgm",	 "boss_bgm",  "cup_bgm",
			"puzzle_bgm", "victory_bgm", "spire_bgm", "adaptive_layers",
		};
		node.reject_unknown_keys(allowed);

		world::PackAudioConfig audio;
		audio.club_bgm = node.string_or("club_bgm", "");
		audio.duel_bgm = node.string_or("duel_bgm", "");
		audio.boss_bgm = node.string_or("boss_bgm", "");
		audio.cup_bgm = node.string_or("cup_bgm", "");
		audio.puzzle_bgm = node.string_or("puzzle_bgm", "");
		audio.victory_bgm = node.string_or("victory_bgm", "");
		audio.spire_bgm = node.string_or("spire_bgm", "");
		if (node.has("adaptive_layers"))
		{
			constexpr std::array<std::string_view, 2> layer_allowed = {
				"tension_stem",
				"low_life_stem",
			};
			const labrador::JsonValue layers_obj = node.object("adaptive_layers");
			const std::vector<std::string> keys = layers_obj.keys();
			codec::require_element_limit(layers_obj, keys.size(), 64u, "adaptive_layers");
			for (const std::string& k : keys)
			{
				if (k.empty() || k.find('\0') != std::string::npos)
				{
					throw std::runtime_error(
						layers_obj.where() +
						": adaptive_layers key must be non-empty without NUL bytes.");
				}
				const labrador::JsonValue lnode = layers_obj.object(k.c_str());
				lnode.reject_unknown_keys(layer_allowed);
				world::AdaptiveBgmLayerDef layer;
				layer.tension_stem = lnode.string_or("tension_stem", "");
				layer.low_life_stem = lnode.string_or("low_life_stem", "");
				audio.adaptive_layers.try_emplace(k, std::move(layer));
			}
		}
		return audio;
	}

	// Validates a pack-relative font path (manifest `font_file`): a clean, forward-slash
	// relative path that cannot traverse out of the pack and names a TrueType/OpenType font.
	void require_clean_font_file_path(std::string_view font_file, const std::string& where)
	{
		if (font_file.empty())
		{
			return;
		}
		constexpr std::size_t k_max_font_path_chars = 256u;
		if (font_file.size() > k_max_font_path_chars ||
			font_file.find('\0') != std::string_view::npos ||
			font_file.find('\\') != std::string_view::npos ||
			font_file.find(':') != std::string_view::npos || font_file.front() == '/' ||
			font_file.back() == '/')
		{
			throw std::runtime_error(where + " field 'font_file': must be a clean relative path "
											 "inside the pack directory.");
		}
		std::size_t start = 0u;
		std::size_t segments = 0u;
		while (start <= font_file.size())
		{
			const std::size_t slash = font_file.find('/', start);
			const std::size_t end = slash == std::string_view::npos ? font_file.size() : slash;
			const std::string_view part = font_file.substr(start, end - start);
			if (part.empty() || part == "." || part == "..")
			{
				throw std::runtime_error(where + " field 'font_file': path traversal or invalid "
												 "segment in relative pack file path.");
			}
			++segments;
			if (slash == std::string_view::npos)
			{
				break;
			}
			start = slash + 1u;
		}
		if (segments > 5u)
		{
			throw std::runtime_error(where + " field 'font_file': relative pack file path nesting "
											 "depth is invalid.");
		}
		const std::size_t dot_pos = font_file.rfind('.');
		const std::size_t last_slash = font_file.rfind('/');
		bool ext_ok = false;
		if (dot_pos != std::string_view::npos && dot_pos > 0u &&
			(last_slash == std::string_view::npos || dot_pos > last_slash + 1u))
		{
			std::string ext(font_file.substr(dot_pos));
			for (char& ch : ext)
			{
				if (ch >= 'A' && ch <= 'Z')
				{
					ch = static_cast<char>(ch - 'A' + 'a');
				}
			}
			ext_ok = ext == ".ttf" || ext == ".otf";
		}
		if (!ext_ok)
		{
			throw std::runtime_error(where +
									 " field 'font_file': must have a .ttf or .otf extension.");
		}
	}

	std::vector<world::LocaleManifestEntry>
	load_locales_manifest(const labrador::JsonValue& arr, std::vector<world::PackDiagnostic>& diags)
	{
		constexpr std::array<std::string_view, 4> allowed = {
			"code",
			"display_name",
			"file",
			"font_file",
		};
		codec::require_element_limit(arr, arr.size(), 64u, "locales");
		std::vector<world::LocaleManifestEntry> entries;
		entries.reserve(arr.size());
		for (std::size_t i = 0; i < arr.size(); ++i)
		{
			std::string entity_id = "#" + std::to_string(i);
			try
			{
				const labrador::JsonValue node = arr.at(i);
				if (node.is_object() && node.has("code"))
				{
					const std::string code = node.string("code");
					if (!code.empty())
					{
						entity_id = code;
					}
				}
				node.reject_unknown_keys(allowed);

				world::LocaleManifestEntry entry;
				entry.code = node.identifier("code");
				entry.display_name = node.string("display_name");
				entry.file = node.string("file");
				entry.font_file = node.string_or("font_file", "");
				require_clean_font_file_path(entry.font_file, node.where());
				entries.push_back(std::move(entry));
			}
			catch (const std::exception& err)
			{
				pack_loader_detail::add_error_diag(diags, "pack.json", std::move(entity_id),
												   "locales", err.what());
			}
		}
		return entries;
	}

	std::optional<labrador::JsonDocument>
	read_pack_relative_json(const std::filesystem::path& pack_root, std::string_view rel_path,
							const std::string& display_path)
	{
		if (rel_path.empty() || rel_path.find('\0') != std::string_view::npos ||
			rel_path.find('\\') != std::string_view::npos ||
			rel_path.find(':') != std::string_view::npos || rel_path.front() == '/')
		{
			throw std::runtime_error(
				display_path +
				": locale file path must be a clean relative path inside pack directory.");
		}
		std::vector<std::string_view> parts;
		std::size_t start = 0;
		while (start < rel_path.size())
		{
			const std::size_t slash = rel_path.find('/', start);
			const std::size_t end = slash == std::string_view::npos ? rel_path.size() : slash;
			const std::string_view part = rel_path.substr(start, end - start);
			if (part.empty() || part == "." || part == "..")
			{
				throw std::runtime_error(
					display_path +
					": path traversal or invalid segment in relative pack file path.");
			}
			parts.push_back(part);
			if (slash == std::string_view::npos)
			{
				break;
			}
			start = slash + 1u;
		}
		if (parts.empty() || parts.size() > 5u)
		{
			throw std::runtime_error(display_path +
									 ": relative pack file path nesting depth is invalid.");
		}

		std::filesystem::path current_dir = pack_root;
		// Every directory on the way to the leaf must be a real directory (no symlink, junction
		// or reparse point) that still resolves inside the pack. Run once before pinning and once
		// after, so a component swapped for a link in between is caught.
		const auto verify_directory_chain = [&]()
		{
			fs_hardening::require_real_directory(pack_root, display_path, "pack directory");
			std::filesystem::path walk = pack_root;
			for (std::size_t i = 0; i + 1u < parts.size(); ++i)
			{
				walk /= labrador::path_from_utf8(parts[i]);
				if (!fs_hardening::is_path_contained(pack_root, walk))
				{
					throw std::runtime_error(display_path +
											 ": directory path escapes pack directory.");
				}
				fs_hardening::require_real_directory(walk, display_path, "locale directory");
			}
		};
		verify_directory_chain();
		for (std::size_t i = 0; i + 1u < parts.size(); ++i)
		{
			current_dir /= labrador::path_from_utf8(parts[i]);
		}
		const fs_hardening::PinnedDirectory pinned_parent(current_dir, display_path,
														  "locale directory");
		verify_directory_chain();
		const std::string_view leaf = parts.back();
		const std::filesystem::path full_path = current_dir / labrador::path_from_utf8(leaf);
		fs_hardening::require_contained_regular_file(pack_root, full_path, display_path);
		return fs_hardening::read_json_file_bounded_from_dir(
			pinned_parent, leaf, display_path, max_pack_json_bytes, max_json_nesting_depth, true);
	}

	world::PackArtSheets load_art_sheets(const labrador::JsonValue& node)
	{
		constexpr std::array<std::string_view, 6> allowed = {
			"card_art", "portraits", "badges", "overworld", "card_back", "card_frames",
		};
		node.reject_unknown_keys(allowed);

		world::PackArtSheets sheets;
		sheets.card_art = node.string_or("card_art", "");
		sheets.portraits = node.string_or("portraits", "");
		sheets.badges = node.string_or("badges", "");
		sheets.overworld = node.string_or("overworld", "");
		sheets.card_back = node.string_or("card_back", "");
		sheets.card_frames = node.string_or("card_frames", "");
		return sheets;
	}

	world::DuplicateRefundConfig load_duplicate_refund(const labrador::JsonValue& node)
	{
		constexpr std::array<std::string_view, 3> allowed = {
			"common",
			"uncommon",
			"rare",
		};
		node.reject_unknown_keys(allowed);

		world::DuplicateRefundConfig refund;
		refund.common = node.integer_or("common", refund.common);
		refund.uncommon = node.integer_or("uncommon", refund.uncommon);
		refund.rare = node.integer_or("rare", refund.rare);
		return refund;
	}

	world::SinglesPricing load_singles_pricing(const labrador::JsonValue& node)
	{
		constexpr std::array<std::string_view, 3> allowed = {
			"common",
			"uncommon",
			"rare",
		};
		node.reject_unknown_keys(allowed);

		world::SinglesPricing pricing;
		pricing.common = node.integer_or("common", pricing.common);
		pricing.uncommon = node.integer_or("uncommon", pricing.uncommon);
		pricing.rare = node.integer_or("rare", pricing.rare);
		return pricing;
	}

	world::CraftingShardsConfig load_crafting_shards(const labrador::JsonValue& node)
	{
		constexpr std::array<std::string_view, 6> allowed = {
			"refund_common", "refund_uncommon", "refund_rare",
			"cost_common",	 "cost_uncommon",	"cost_rare",
		};
		node.reject_unknown_keys(allowed);

		world::CraftingShardsConfig cfg;
		cfg.refund_common = node.integer_or("refund_common", cfg.refund_common);
		cfg.refund_uncommon = node.integer_or("refund_uncommon", cfg.refund_uncommon);
		cfg.refund_rare = node.integer_or("refund_rare", cfg.refund_rare);
		cfg.cost_common = node.integer_or("cost_common", cfg.cost_common);
		cfg.cost_uncommon = node.integer_or("cost_uncommon", cfg.cost_uncommon);
		cfg.cost_rare = node.integer_or("cost_rare", cfg.cost_rare);
		return cfg;
	}

	world::ShopDealsConfig load_shop_deals(const labrador::JsonValue& node)
	{
		constexpr std::array<std::string_view, 4> allowed = {
			"deal_count",
			"discount_percent",
			"refresh_interval_duels",
			"reroll_cost",
		};
		node.reject_unknown_keys(allowed);

		world::ShopDealsConfig cfg;
		cfg.deal_count = node.integer_or("deal_count", cfg.deal_count);
		cfg.discount_percent = node.integer_or("discount_percent", cfg.discount_percent);
		cfg.refresh_interval_duels =
			node.integer_or("refresh_interval_duels", cfg.refresh_interval_duels);
		cfg.reroll_cost = node.integer_or("reroll_cost", cfg.reroll_cost);
		return cfg;
	}

	world::FoilPricingConfig load_foil_pricing(const labrador::JsonValue& node)
	{
		constexpr std::array<std::string_view, 3> allowed = {
			"common",
			"uncommon",
			"rare",
		};
		node.reject_unknown_keys(allowed);

		world::FoilPricingConfig cfg;
		cfg.common = node.integer_or("common", cfg.common);
		cfg.uncommon = node.integer_or("uncommon", cfg.uncommon);
		cfg.rare = node.integer_or("rare", cfg.rare);
		return cfg;
	}

	world::LimitedEntryFeesConfig load_limited_entry_fees(const labrador::JsonValue& node)
	{
		constexpr std::array<std::string_view, 2> allowed = {
			"keeper_draft_fee",
			"keeper_sealed_fee",
		};
		node.reject_unknown_keys(allowed);

		world::LimitedEntryFeesConfig cfg;
		cfg.keeper_draft_fee = node.integer_or("keeper_draft_fee", cfg.keeper_draft_fee);
		cfg.keeper_sealed_fee = node.integer_or("keeper_sealed_fee", cfg.keeper_sealed_fee);
		return cfg;
	}

	std::vector<world::CosmeticDef> load_cosmetics(const labrador::JsonValue& arr,
												   std::vector<world::PackDiagnostic>& diags)
	{
		constexpr std::array<std::string_view, 13> allowed = {
			"id",
			"name",
			"description",
			"kind",
			"price",
			"required_badges",
			"art_key",
			"primary_hex",
			"secondary_hex",
			"accent_hex",
			"default_unlocked",
			"target_card_id",
			"quest_only",
		};
		codec::require_element_limit(arr, arr.size(), codec::k_max_array_items, "cosmetics");
		std::vector<world::CosmeticDef> items;
		items.reserve(arr.size());
		for (std::size_t i = 0; i < arr.size(); ++i)
		{
			std::string entity_id = "#" + std::to_string(i);
			try
			{
				const labrador::JsonValue node = arr.at(i);
				entity_id = pack_loader_detail::extract_entity_id(node, i);
				node.reject_unknown_keys(allowed);

				world::CosmeticDef c;
				c.id = node.identifier("id");
				c.name = node.string("name");
				c.description = node.string_or("description", "");
				c.kind = codec::parse_enum_field(node, "kind", world::parse_cosmetic_kind);
				c.price = node.integer_or("price", c.price);
				c.required_badges = node.integer_or("required_badges", 0);
				c.art_key = node.string_or("art_key", "");
				c.primary_hex = node.string_or("primary_hex", "");
				c.secondary_hex = node.string_or("secondary_hex", "");
				c.accent_hex = node.string_or("accent_hex", "");
				c.default_unlocked = node.boolean_or("default_unlocked", false);
				c.target_card_id = node.string_or("target_card_id", "");
				c.quest_only = node.boolean_or("quest_only", false);
				items.push_back(std::move(c));
			}
			catch (const std::exception& err)
			{
				pack_loader_detail::add_error_diag(diags, "pack.json", std::move(entity_id), "",
												   err.what());
			}
		}
		return items;
	}

	std::vector<world::LimitedCubeDef> load_limited_cubes(const labrador::JsonValue& arr,
														  std::vector<world::PackDiagnostic>& diags)
	{
		constexpr std::array<std::string_view, 8> allowed = {
			"id",		  "name",	   "description",	   "singleton",
			"pack_count", "pack_size", "sealed_pool_size", "card_ids",
		};
		codec::require_element_limit(arr, arr.size(), 64u, "limited_cubes");
		std::vector<world::LimitedCubeDef> cubes;
		cubes.reserve(arr.size());
		for (std::size_t i = 0; i < arr.size(); ++i)
		{
			std::string entity_id = "#" + std::to_string(i);
			try
			{
				const labrador::JsonValue node = arr.at(i);
				entity_id = pack_loader_detail::extract_entity_id(node, i);
				node.reject_unknown_keys(allowed);

				world::LimitedCubeDef cube;
				cube.id = node.identifier("id");
				cube.name = node.string("name");
				cube.description = node.string_or("description", "");
				cube.singleton = node.boolean_or("singleton", cube.singleton);
				cube.pack_count = node.integer_or("pack_count", cube.pack_count);
				cube.pack_size = node.integer_or("pack_size", cube.pack_size);
				cube.sealed_pool_size = node.integer_or("sealed_pool_size", cube.sealed_pool_size);
				if (cube.pack_count > k_max_cube_pack_count)
				{
					throw std::runtime_error(node.where() + ": limited cube '" + cube.id +
											 "' field 'pack_count' (" +
											 std::to_string(cube.pack_count) + ") exceeds max (" +
											 std::to_string(k_max_cube_pack_count) + ").");
				}
				if (cube.pack_size > k_max_cube_pack_size)
				{
					throw std::runtime_error(node.where() + ": limited cube '" + cube.id +
											 "' field 'pack_size' (" +
											 std::to_string(cube.pack_size) + ") exceeds max (" +
											 std::to_string(k_max_cube_pack_size) + ").");
				}
				if (cube.pack_count > 0 && cube.pack_size > 0)
				{
					const std::int64_t draft_total_cards =
						static_cast<std::int64_t>(cube.pack_count) *
						static_cast<std::int64_t>(cube.pack_size);
					if (draft_total_cards > static_cast<std::int64_t>(k_max_cube_total_draft_cards))
					{
						throw std::runtime_error(
							node.where() + ": limited cube '" + cube.id + "' total draft cards (" +
							std::to_string(draft_total_cards) + ") exceeds max (" +
							std::to_string(k_max_cube_total_draft_cards) + ").");
					}
				}
				if (cube.sealed_pool_size > k_max_cube_sealed_pool_size)
				{
					throw std::runtime_error(
						node.where() + ": limited cube '" + cube.id +
						"' field 'sealed_pool_size' (" + std::to_string(cube.sealed_pool_size) +
						") exceeds max (" + std::to_string(k_max_cube_sealed_pool_size) + ").");
				}
				const labrador::JsonValue cids = node.array("card_ids");
				codec::require_element_limit(cids, cids.size(), codec::k_max_array_items,
											 "card_ids");
				cube.card_ids.reserve(cids.size());
				for (std::size_t j = 0; j < cids.size(); ++j)
				{
					cube.card_ids.push_back(cids.at(j).as_identifier());
				}
				cubes.push_back(std::move(cube));
			}
			catch (const std::exception& err)
			{
				pack_loader_detail::add_error_diag(diags, "pack.json", std::move(entity_id), "",
												   err.what());
			}
		}
		return cubes;
	}

	world::PaletteInfo load_palette(const labrador::JsonDocument& doc,
									std::vector<world::PackDiagnostic>& diags)
	{
		const labrador::JsonValue root = doc.root();
		constexpr std::array<std::string_view, 8> allowed = {
			"name",		  "max_colors", "bg_hex",	"panel_hex",
			"border_hex", "accent_hex", "text_hex", "moods",
		};
		root.reject_unknown_keys(allowed);

		world::PaletteInfo palette;
		palette.name = root.string("name");
		palette.max_colors = root.integer("max_colors");
		palette.bg_hex = root.string("bg_hex");
		palette.panel_hex = root.string("panel_hex");
		palette.border_hex = root.string("border_hex");
		palette.accent_hex = root.string("accent_hex");
		palette.text_hex = root.string("text_hex");
		if (root.has("moods"))
		{
			constexpr std::array<std::string_view, 12> mood_allowed = {
				"id",
				"name",
				"strength",
				"quantize_levels",
				"dither_strength",
				"contrast",
				"saturation",
				"shadow_hex",
				"mid_dark_hex",
				"mid_light_hex",
				"highlight_hex",
				"accent_preserve",
			};
			const labrador::JsonValue moods_node = root.array("moods");
			codec::require_element_limit(moods_node, moods_node.size(), 64u, "moods");
			palette.moods.reserve(moods_node.size());
			for (std::size_t i = 0; i < moods_node.size(); ++i)
			{
				std::string entity_id = "#" + std::to_string(i);
				try
				{
					const labrador::JsonValue mnode = moods_node.at(i);
					entity_id = pack_loader_detail::extract_entity_id(mnode, i);
					mnode.reject_unknown_keys(mood_allowed);

					world::MoodThemeDef mood;
					mood.id = mnode.identifier("id");
					mood.name = mnode.string("name");
					mood.strength = mnode.number_or("strength", mood.strength);
					mood.quantize_levels =
						mnode.integer_or("quantize_levels", mood.quantize_levels);
					mood.dither_strength = mnode.number_or("dither_strength", mood.dither_strength);
					mood.contrast = mnode.number_or("contrast", mood.contrast);
					mood.saturation = mnode.number_or("saturation", mood.saturation);
					mood.shadow_hex = mnode.string_or("shadow_hex", "");
					mood.mid_dark_hex = mnode.string_or("mid_dark_hex", "");
					mood.mid_light_hex = mnode.string_or("mid_light_hex", "");
					mood.highlight_hex = mnode.string_or("highlight_hex", "");
					mood.accent_preserve = mnode.number_or("accent_preserve", mood.accent_preserve);
					palette.moods.push_back(std::move(mood));
				}
				catch (const std::exception& err)
				{
					pack_loader_detail::add_error_diag(diags, "palette.json", std::move(entity_id),
													   "moods", err.what());
				}
			}
		}
		return palette;
	}

	struct PackScanRoot
	{
		std::filesystem::path dir;
		std::string source;
	};

	void append_scan_root(std::vector<PackScanRoot>& roots, std::set<std::string>& seen_root_paths,
						  const std::filesystem::path& raw_candidate, std::string source,
						  bool reject_symlink_root)
	{
		if (raw_candidate.empty())
		{
			return;
		}
		const std::filesystem::path candidate =
			fs_hardening::normalize_for_symlink_check(raw_candidate);
		if (reject_symlink_root)
		{
			const fs_hardening::EntryStatus status =
				fs_hardening::inspect_entry_nofollow(candidate);
			if (status.kind != fs_hardening::EntryKind::directory)
			{
				return;
			}
		}
		else
		{
			std::error_code ec;
			if (!std::filesystem::exists(candidate, ec) || ec ||
				!std::filesystem::is_directory(candidate, ec) || ec)
			{
				return;
			}
		}
		const std::filesystem::path resolved_root = fs_hardening::resolve_canonical_like(candidate);
		if (resolved_root.empty())
		{
			// Fail closed: an unresolvable scan root is skipped rather than deduplicated under
			// an empty key.
			return;
		}
		const std::string key = labrador::path_to_utf8(resolved_root);
		if (seen_root_paths.insert(key).second)
		{
			roots.push_back(PackScanRoot{candidate, std::move(source)});
		}
	}

	void scan_packs_root(const PackScanRoot& root_entry, std::set<std::string>& seen_ids,
						 std::vector<StagedPackInfo>& out_packs)
	{
		const std::filesystem::path& packs_dir = root_entry.dir;
		std::error_code dir_ec;
		std::filesystem::directory_iterator it(
			packs_dir, std::filesystem::directory_options::skip_permission_denied, dir_ec);
		if (dir_ec)
		{
			return;
		}
		const std::filesystem::directory_iterator end;
		for (; !dir_ec && it != end; it.increment(dir_ec))
		{
			const std::filesystem::path entry_path =
				fs_hardening::normalize_for_symlink_check(it->path());
			const std::filesystem::path filename_path = entry_path.filename();
			const auto& native_name = filename_path.native();
			if (!native_name.empty() &&
				native_name[0] == static_cast<std::filesystem::path::value_type>('.'))
			{
				continue;
			}
			const fs_hardening::EntryStatus entry_status =
				fs_hardening::inspect_entry_nofollow(entry_path);
			if (entry_status.kind == fs_hardening::EntryKind::not_found ||
				entry_status.kind == fs_hardening::EntryKind::regular ||
				entry_status.kind == fs_hardening::EntryKind::other)
			{
				continue;
			}
			const std::filesystem::path manifest_path = entry_path / "pack.json";
			if (entry_status.kind == fs_hardening::EntryKind::directory)
			{
				const fs_hardening::EntryStatus manifest_status =
					fs_hardening::inspect_entry_nofollow(manifest_path);
				if (manifest_status.kind == fs_hardening::EntryKind::not_found)
				{
					continue;
				}
			}

			std::string folder_name;
			std::string entry_dir_str;
			std::string parsed_display;
			try
			{
				entry_dir_str = labrador::path_to_utf8(entry_path);
				folder_name = labrador::path_to_utf8(filename_path);
				const std::string manifest_str = labrador::path_to_utf8(manifest_path);
				if (entry_status.kind == fs_hardening::EntryKind::link_or_reparse)
				{
					throw std::runtime_error(manifest_str +
											 ": symlinked pack directory is not permitted.");
				}
				if (entry_status.kind == fs_hardening::EntryKind::error)
				{
					throw std::runtime_error(manifest_str + ": unable to inspect pack directory (" +
											 entry_status.error_message + ").");
				}
				const fs_hardening::PinnedDirectory pinned_pack(entry_path, manifest_str,
																"pack directory");
				if (!fs_hardening::is_path_contained(packs_dir, entry_path))
				{
					throw std::runtime_error(manifest_str + ": pack directory escapes packs root.");
				}
				fs_hardening::require_contained_regular_file(entry_path, manifest_path,
															 manifest_str);
				require_valid_slug(folder_name, manifest_str, "directory");

				const std::optional<labrador::JsonDocument> doc_opt =
					fs_hardening::read_json_file_bounded_from_dir(pinned_pack, "pack.json",
																  manifest_str, max_pack_json_bytes,
																  max_json_nesting_depth, true);
				const labrador::JsonValue root = doc_opt->root();
				root.reject_unknown_keys(k_pack_manifest_allowed);

				StagedPackInfo info;
				info.id = root.identifier("id");
				info.display_name = root.string("display_name");
				parsed_display = info.display_name;
				info.dir = entry_dir_str;
				info.source = root_entry.source;

				require_valid_slug(info.id, root.where(), "id");
				if (info.id != folder_name)
				{
					throw std::runtime_error(root.where() + " field 'id' value '" + info.id +
											 "' does not match folder name '" + folder_name + "'.");
				}
				validate_optional_asset_slug(root.string_or("icon", ""), root.where(), "icon");
				if (root.has("audio"))
				{
					const world::PackAudioConfig audio = load_audio_config(root.object("audio"));
					validate_optional_asset_slug(audio.club_bgm, root.where(), "audio.club_bgm");
					validate_optional_asset_slug(audio.duel_bgm, root.where(), "audio.duel_bgm");
					validate_optional_asset_slug(audio.boss_bgm, root.where(), "audio.boss_bgm");
					validate_optional_asset_slug(audio.cup_bgm, root.where(), "audio.cup_bgm");
					validate_optional_asset_slug(audio.puzzle_bgm, root.where(),
												 "audio.puzzle_bgm");
					validate_optional_asset_slug(audio.victory_bgm, root.where(),
												 "audio.victory_bgm");
					validate_optional_asset_slug(audio.spire_bgm, root.where(), "audio.spire_bgm");
					for (const auto& [track_stem, layer] : audio.adaptive_layers)
					{
						validate_optional_asset_slug(track_stem, root.where(),
													 "audio.adaptive_layers");
						validate_optional_asset_slug(layer.tension_stem, root.where(),
													 "audio.adaptive_layers.tension_stem");
						validate_optional_asset_slug(layer.low_life_stem, root.where(),
													 "audio.adaptive_layers.low_life_stem");
					}
				}
				if (root.has("art_sheets"))
				{
					const world::PackArtSheets sheets = load_art_sheets(root.object("art_sheets"));
					validate_optional_asset_slug(sheets.card_art, root.where(),
												 "art_sheets.card_art");
					validate_optional_asset_slug(sheets.portraits, root.where(),
												 "art_sheets.portraits");
					validate_optional_asset_slug(sheets.badges, root.where(), "art_sheets.badges");
					validate_optional_asset_slug(sheets.overworld, root.where(),
												 "art_sheets.overworld");
					validate_optional_asset_slug(sheets.card_back, root.where(),
												 "art_sheets.card_back");
					validate_optional_asset_slug(sheets.card_frames, root.where(),
												 "art_sheets.card_frames");
				}
				if (!seen_ids.insert(info.id).second)
				{
					info.valid = false;
					info.error_summary = manifest_str + ": duplicate staged pack id '" + info.id +
										 "' (source: " + root_entry.source + ").";
				}
				out_packs.push_back(std::move(info));
			}
			catch (const std::exception& err)
			{
				StagedPackInfo quarantined;
				std::string safe_name = folder_name;
				std::string safe_dir = entry_dir_str;
				try
				{
					if (safe_name.empty())
					{
						safe_name = labrador::path_to_utf8(filename_path);
					}
					if (safe_dir.empty())
					{
						safe_dir = labrador::path_to_utf8(entry_path);
					}
				}
				catch (const std::exception&)
				{
					if (safe_name.empty())
					{
						safe_name = "<invalid-path>";
					}
				}
				quarantined.id = safe_name;
				quarantined.display_name = !parsed_display.empty() ? parsed_display : safe_name;
				quarantined.dir = std::move(safe_dir);
				quarantined.valid = false;
				quarantined.error_summary = err.what();
				quarantined.source = root_entry.source;
				out_packs.push_back(std::move(quarantined));
			}
		}
	}

	void write_persisted_active_pack_to_path(std::string_view pack_id, const std::string& path,
											 bool sync_user_dir)
	{
		if (!world::is_valid_slug(pack_id))
		{
			throw std::runtime_error("Invalid active_pack id '" + std::string(pack_id) +
									 "': must be a valid ASCII slug ([a-z0-9_-]+, 1.." +
									 std::to_string(world::max_slug_length) + " chars).");
		}
		labrador::JsonWriter writer(true);
		writer.begin_object();
		writer.key("active_pack");
		writer.string(pack_id);
		writer.end_object();
		fs_hardening::write_json_file_atomic_hardened(path, writer.finish());
		if (sync_user_dir)
		{
			labrador::sync_user_save_directory();
		}
	}
} // namespace

std::string read_active_pack_id(const std::string& content_root)
{
	return read_active_pack_file(join_path(content_root, "active_pack.json"));
}

std::string persisted_active_pack_path()
{
	return persisted_active_pack_path(labrador::user_save_directory("ManaClub"));
}

std::string persisted_active_pack_path(std::string_view dir)
{
	if (dir.empty() || dir.find('\0') != std::string_view::npos)
	{
		throw std::invalid_argument(
			"persisted_active_pack directory must be non-empty without NUL bytes.");
	}
	return join_path(std::string(dir), "active_pack.json");
}

std::string read_persisted_active_pack_id()
{
	return read_active_pack_file(persisted_active_pack_path());
}

std::string read_persisted_active_pack_id(std::string_view dir)
{
	return read_active_pack_file(persisted_active_pack_path(dir));
}

void write_persisted_active_pack_id(std::string_view pack_id)
{
	write_persisted_active_pack_to_path(pack_id, persisted_active_pack_path(), true);
}

void write_persisted_active_pack_id(std::string_view pack_id, std::string_view dir)
{
	write_persisted_active_pack_to_path(pack_id, persisted_active_pack_path(dir), false);
}

std::vector<StagedPackInfo> discover_staged_packs(const std::string& content_root,
												  const std::string& extra_packs_dir,
												  bool include_default_roots)
{
	std::vector<PackScanRoot> roots;
	std::set<std::string> seen_root_paths;

	if (!content_root.empty())
	{
		append_scan_root(roots, seen_root_paths, labrador::path_from_utf8(content_root) / "packs",
						 "bundled", false);
	}

	if (include_default_roots)
	{
		try
		{
			const std::string exe_dir = labrador::executable_directory();
			if (!exe_dir.empty())
			{
				append_scan_root(roots, seen_root_paths,
								 labrador::path_from_utf8(exe_dir) / "packs", "executable", false);
			}
		}
		catch (const std::exception&)
		{
		}

		try
		{
			const std::string save_dir = labrador::user_save_directory("ManaClub");
			if (!save_dir.empty())
			{
				append_scan_root(roots, seen_root_paths,
								 labrador::path_from_utf8(save_dir) / "packs", "user", true);
			}
		}
		catch (const std::exception&)
		{
		}

		const std::filesystem::path env_dir = read_env_packs_dir();
		if (!env_dir.empty())
		{
			append_scan_root(roots, seen_root_paths, env_dir, "env", false);
		}
	}

	if (!extra_packs_dir.empty())
	{
		append_scan_root(roots, seen_root_paths, labrador::path_from_utf8(extra_packs_dir), "extra",
						 false);
	}

	std::vector<StagedPackInfo> packs;
	std::set<std::string> seen_ids;
	for (const PackScanRoot& root_entry : roots)
	{
		scan_packs_root(root_entry, seen_ids, packs);
	}

	rules::compact_sort(packs.begin(), packs.end(),
						[](const StagedPackInfo& a, const StagedPackInfo& b)
						{
							if (a.id != b.id)
							{
								return a.id < b.id;
							}
							if (a.valid != b.valid)
							{
								return a.valid;
							}
							if (a.source != b.source)
							{
								return a.source < b.source;
							}
							return a.dir < b.dir;
						});
	return packs;
}

PackLoadResult load_pack_from_directory_diagnosed(const std::string& pack_dir)
{
	PackLoadResult result;
	const std::filesystem::path pack_root = fs_hardening::normalize_for_symlink_check(
		labrador::path_from_utf8(codec::trim_trailing_separators(pack_dir)));

	std::optional<fs_hardening::PinnedDirectory> pinned_root;
	try
	{
		pinned_root.emplace(pack_root, pack_dir, "pack directory");
	}
	catch (const std::exception& err)
	{
		pack_loader_detail::add_error_diag(result.diagnostics, "pack.json", "", "", err.what());
		return result;
	}

	auto read_pack_json = [&](std::string_view leaf,
							  bool required) -> std::optional<labrador::JsonDocument>
	{
		const std::filesystem::path sub = pack_root / labrador::path_from_utf8(leaf);
		const std::string sub_str = labrador::path_to_utf8(sub);
		fs_hardening::require_contained_regular_file(pack_root, sub, sub_str);
		return fs_hardening::read_json_file_bounded_from_dir(
			*pinned_root, leaf, sub_str, max_pack_json_bytes, max_json_nesting_depth, required);
	};

	// pack.json sections are parsed in isolated try blocks: one malformed optional section is
	// reported as a diagnostic without discarding the rest of the manifest (notably pack.id,
	// which diagnostics and callers use to identify the pack).
	std::optional<labrador::JsonDocument> pack_doc;
	const auto record_manifest_error = [&](const std::exception& err, const char* field)
	{
		pack_loader_detail::add_error_diag(result.diagnostics, "pack.json", result.pack.id, field,
										   err.what());
	};
	try
	{
		pack_doc = read_pack_json("pack.json", true);
	}
	catch (const std::exception& err)
	{
		record_manifest_error(err, "");
	}
	if (pack_doc.has_value())
	{
		const labrador::JsonValue root = pack_doc->root();
		world::PackData& pack = result.pack;
		const auto manifest_section = [&](const char* field, auto&& fn)
		{
			try
			{
				fn();
			}
			catch (const std::exception& err)
			{
				record_manifest_error(err, field);
			}
		};

		manifest_section("", [&]() { root.reject_unknown_keys(k_pack_manifest_allowed); });
		manifest_section("id",
						 [&]()
						 {
							 std::string id = root.identifier("id");
							 require_valid_slug(id, root.where(), "id");
							 pack.id = std::move(id);
						 });
		manifest_section("schema_version",
						 [&]() { pack.schema_version = root.integer("schema_version"); });
		manifest_section("display_name",
						 [&]() { pack.display_name = root.string("display_name"); });
		manifest_section("currency_name",
						 [&]() { pack.currency_name = root.string("currency_name"); });
		manifest_section("min_deck_size",
						 [&]() { pack.min_deck_size = root.integer("min_deck_size"); });
		manifest_section("max_copies_per_card",
						 [&]() { pack.max_copies_per_card = root.integer("max_copies_per_card"); });
		manifest_section("max_creature_slots",
						 [&]()
						 {
							 pack.max_creature_slots =
								 root.integer_or("max_creature_slots", pack.max_creature_slots);
						 });
		manifest_section("max_support_slots",
						 [&]()
						 {
							 pack.max_support_slots =
								 root.integer_or("max_support_slots", pack.max_support_slots);
						 });
		manifest_section("author", [&]() { pack.author = root.string_or("author", ""); });
		manifest_section("version", [&]() { pack.version = root.string_or("version", ""); });
		manifest_section("description",
						 [&]() { pack.description = root.string_or("description", ""); });
		manifest_section("icon", [&]() { pack.icon = root.string_or("icon", ""); });
		manifest_section("starter_decks",
						 [&]()
						 {
							 const labrador::JsonValue starters = root.array("starter_decks");
							 codec::require_element_limit(starters, starters.size(),
														  codec::k_max_array_items,
														  "starter_decks");
							 std::vector<std::string> ids;
							 ids.reserve(starters.size());
							 for (std::size_t i = 0; i < starters.size(); ++i)
							 {
								 ids.push_back(starters.at(i).as_identifier());
							 }
							 pack.starter_deck_ids = std::move(ids);
						 });
		if (root.has("audio"))
		{
			manifest_section("audio",
							 [&]() { pack.audio = load_audio_config(root.object("audio")); });
		}
		if (root.has("art_sheets"))
		{
			manifest_section("art_sheets", [&]()
							 { pack.art_sheets = load_art_sheets(root.object("art_sheets")); });
		}
		if (root.has("duplicate_refund"))
		{
			manifest_section("duplicate_refund",
							 [&]()
							 {
								 pack.duplicate_refund =
									 load_duplicate_refund(root.object("duplicate_refund"));
							 });
		}
		if (root.has("singles_pricing"))
		{
			manifest_section(
				"singles_pricing", [&]()
				{ pack.singles_pricing = load_singles_pricing(root.object("singles_pricing")); });
		}
		if (root.has("crafting_shards"))
		{
			manifest_section(
				"crafting_shards", [&]()
				{ pack.crafting_shards = load_crafting_shards(root.object("crafting_shards")); });
		}
		if (root.has("shop_deals"))
		{
			manifest_section("shop_deals", [&]()
							 { pack.shop_deals = load_shop_deals(root.object("shop_deals")); });
		}
		if (root.has("foil_pricing"))
		{
			manifest_section(
				"foil_pricing",
				[&]() { pack.foil_pricing = load_foil_pricing(root.object("foil_pricing")); });
		}
		if (root.has("limited_entry_fees"))
		{
			manifest_section("limited_entry_fees",
							 [&]()
							 {
								 pack.limited_entry_fees =
									 load_limited_entry_fees(root.object("limited_entry_fees"));
							 });
		}
		if (root.has("cosmetics"))
		{
			manifest_section(
				"cosmetics", [&]()
				{ pack.cosmetics = load_cosmetics(root.array("cosmetics"), result.diagnostics); });
		}
		if (root.has("limited_cubes"))
		{
			manifest_section("limited_cubes",
							 [&]()
							 {
								 pack.limited_cubes = load_limited_cubes(
									 root.array("limited_cubes"), result.diagnostics);
							 });
		}
		if (root.has("locales"))
		{
			manifest_section("locales",
							 [&]()
							 {
								 pack.locale_entries = load_locales_manifest(root.array("locales"),
																			 result.diagnostics);
							 });
		}
	}

	auto try_load_section = [&](const char* file_name, auto&& fn)
	{
		try
		{
			fn();
		}
		catch (const std::exception& err)
		{
			pack_loader_detail::add_error_diag(result.diagnostics, file_name, "", "", err.what());
		}
	};

	try_load_section("palette.json",
					 [&]()
					 {
						 result.pack.palette = load_palette(*read_pack_json("palette.json", true),
															result.diagnostics);
					 });
	try_load_section("cards.json",
					 [&]()
					 {
						 result.pack.cards = pack_loader_detail::load_cards(
							 *read_pack_json("cards.json", true), result.diagnostics);
					 });
	try_load_section("decks.json",
					 [&]()
					 {
						 result.pack.decks = pack_loader_detail::load_decks(
							 *read_pack_json("decks.json", true), result.diagnostics);
					 });
	try_load_section("clubs.json",
					 [&]()
					 {
						 result.pack.clubs = pack_loader_detail::load_clubs(
							 *read_pack_json("clubs.json", true), result.diagnostics);
					 });

	try_load_section("boosters.json",
					 [&]()
					 {
						 const std::optional<labrador::JsonDocument> boosters_doc =
							 read_pack_json("boosters.json", false);
						 if (boosters_doc.has_value())
						 {
							 result.pack.boosters = pack_loader_detail::load_boosters(
								 *boosters_doc, result.diagnostics);
						 }
						 else if (!result.pack.cards.empty())
						 {
							 world::synthesize_default_boosters(result.pack);
						 }
					 });

	try_load_section("puzzles.json",
					 [&]()
					 {
						 const std::optional<labrador::JsonDocument> puzzles_doc =
							 read_pack_json("puzzles.json", false);
						 if (puzzles_doc.has_value())
						 {
							 result.pack.puzzles =
								 pack_loader_detail::load_puzzles(*puzzles_doc, result.diagnostics);
						 }
					 });

	try_load_section("achievements.json",
					 [&]()
					 {
						 const std::optional<labrador::JsonDocument> achievements_doc =
							 read_pack_json("achievements.json", false);
						 if (achievements_doc.has_value())
						 {
							 result.pack.pack_achievements = pack_loader_detail::load_achievements(
								 *achievements_doc, result.diagnostics);
						 }
					 });

	try_load_section("bounties.json",
					 [&]()
					 {
						 const std::optional<labrador::JsonDocument> bounties_doc =
							 read_pack_json("bounties.json", false);
						 if (bounties_doc.has_value())
						 {
							 result.pack.pack_bounties = pack_loader_detail::load_bounties(
								 *bounties_doc, result.diagnostics);
						 }
					 });

	try_load_section("quests.json",
					 [&]()
					 {
						 const std::optional<labrador::JsonDocument> quests_doc =
							 read_pack_json("quests.json", false);
						 if (quests_doc.has_value())
						 {
							 result.pack.quests =
								 pack_loader_detail::load_quests(*quests_doc, result.diagnostics);
						 }
					 });

	try_load_section("rivals.json",
					 [&]()
					 {
						 const std::optional<labrador::JsonDocument> rivals_doc =
							 read_pack_json("rivals.json", false);
						 if (rivals_doc.has_value())
						 {
							 result.pack.rival_arcs =
								 pack_loader_detail::load_rivals(*rivals_doc, result.diagnostics);
						 }
					 });

	try_load_section("tutorial.json",
					 [&]()
					 {
						 const std::optional<labrador::JsonDocument> tutorial_doc =
							 read_pack_json("tutorial.json", false);
						 if (tutorial_doc.has_value())
						 {
							 result.pack.tutorial = pack_loader_detail::load_tutorial(
								 *tutorial_doc, result.diagnostics);
							 result.pack.has_tutorial = true;
						 }
					 });

	try_load_section("beats.json",
					 [&]()
					 {
						 const std::optional<labrador::JsonDocument> beats_doc =
							 read_pack_json("beats.json", false);
						 if (beats_doc.has_value())
						 {
							 result.pack.beat_sheets =
								 pack_loader_detail::load_beats(*beats_doc, result.diagnostics);
						 }
					 });

	try_load_section("spire.json",
					 [&]()
					 {
						 const std::optional<labrador::JsonDocument> spire_doc =
							 read_pack_json("spire.json", false);
						 if (spire_doc.has_value())
						 {
							 pack_loader_detail::load_spire(*spire_doc, result.pack.spire_relics,
															result.pack.spire_encounters,
															result.diagnostics);
						 }
					 });

	for (const world::LocaleManifestEntry& entry : result.pack.locale_entries)
	{
		try
		{
			const std::string display_path = join_path(pack_dir, entry.file);
			if (!entry.font_file.empty())
			{
				// Containment + no-symlink check; a font that is simply absent is tolerated here
				// (pack validators report missing assets separately).
				const std::string font_display = join_path(pack_dir, entry.font_file);
				require_clean_font_file_path(entry.font_file, font_display);
				fs_hardening::require_contained_regular_file(
					pack_root, pack_root / labrador::path_from_utf8(entry.font_file), font_display);
			}
			const std::optional<labrador::JsonDocument> loc_doc =
				read_pack_relative_json(pack_root, entry.file, display_path);
			if (loc_doc.has_value())
			{
				world::LocaleTable table = pack_loader_detail::load_locale_table(*loc_doc, entry);
				// A locale table may override the manifest's font_file; hold it to the same rules.
				require_clean_font_file_path(table.font_file, display_path);
				if (result.pack.locales.contains(entry.code))
				{
					pack_loader_detail::add_error_diag(
						result.diagnostics, entry.file, entry.code, "locales",
						"duplicate locale code '" + entry.code + "'.");
				}
				else
				{
					result.pack.locales.emplace(entry.code, std::move(table));
				}
			}
		}
		catch (const std::exception& err)
		{
			pack_loader_detail::add_error_diag(result.diagnostics, entry.file, entry.code,
											   "locales", err.what());
		}
	}

	return result;
}

world::PackData load_pack_from_directory_unvalidated(const std::string& pack_dir)
{
	PackLoadResult result = load_pack_from_directory_diagnosed(pack_dir);
	std::string combined_errors;
	std::size_t error_count = 0;
	for (const world::PackDiagnostic& diag : result.diagnostics)
	{
		if (diag.severity != world::PackDiagnosticSeverity::error)
		{
			continue;
		}
		if (error_count > 0u)
		{
			combined_errors.push_back('\n');
		}
		combined_errors += diag.message;
		++error_count;
	}
	if (error_count > 0u)
	{
		throw std::runtime_error(combined_errors);
	}
	return std::move(result.pack);
}

world::PackData load_pack_from_directory(const std::string& pack_dir)
{
	world::PackData pack = load_pack_from_directory_unvalidated(pack_dir);
	const std::vector<world::PackDiagnostic> diags = world::lint_pack(pack);
	std::string combined_errors;
	std::size_t error_count = 0;
	for (const world::PackDiagnostic& diag : diags)
	{
		if (diag.severity != world::PackDiagnosticSeverity::error)
		{
			continue;
		}
		if (error_count == 0)
		{
			combined_errors = diag.message;
		}
		else
		{
			combined_errors += "\n- " + diag.message;
		}
		++error_count;
	}
	if (error_count > 0)
	{
		if (error_count > 1)
		{
			throw std::runtime_error("Pack '" + pack.id + "' has " + std::to_string(error_count) +
									 " validation errors:\n- " + combined_errors);
		}
		throw std::runtime_error(combined_errors);
	}
	return pack;
}
} // namespace manaclub::game
