#include "game/pack_assets.h"
#include "rules/compact_sort.h"

#include "engine/app/content_root.h"
#include "engine/assets/asset_manifest.h"
#include "engine/assets/json.h"
#include "engine/assets/resource_loader.h"
#include "engine/assets/sprite_sheet_loader.h"
#include "engine/audio/audio_device.h"
#include "engine/audio/music_stream.h"
#include "engine/core/file_path.h"
#include "engine/render/png_file.h"
#include "engine/render/resource_factory.h"
#include "engine/render/sprite_sheet.h"
#include "engine/render/texture_data.h"
#include "game/hardened_fs.h"
#include "game/json_codec.h"
#include "game/pack_loader.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#if defined(__EMSCRIPTEN__)
#include <emscripten/em_js.h>

// clang-format off
EM_JS_DEPS(manaclub_pack_assets, "$UTF8ToString,$stringToUTF8,$setValue");

EM_JS(void, manaclub_set_lazy_bgm_gen, (double gen), {
	Module.__mcBgmGen = gen;
});

EM_JS(void, manaclub_fetch_lazy_bgm, (const char* url_c, const char* memfs_path_c, const char* stem_c, double gen), {
	const url = UTF8ToString(url_c);
	const memfsPath = UTF8ToString(memfs_path_c);
	const stem = UTF8ToString(stem_c);
	if (!Module.__mcReadyBgm) Module.__mcReadyBgm = [];
	if (!Module.__mcFailedBgm) Module.__mcFailedBgm = [];
	if (typeof fetch !== "function" || typeof FS === "undefined") {
		if (typeof Module.__mcBgmGen !== "number" || gen === Module.__mcBgmGen) {
			Module.__mcFailedBgm.push({ stem: stem, gen: gen });
		}
		return;
	}
	fetch(url, { cache: "default" })
		.then((resp) => {
			if (!resp || !resp.ok) {
				throw new Error("HTTP " + (resp ? resp.status : 0));
			}
			const contentType = (resp.headers && typeof resp.headers.get === "function")
				? String(resp.headers.get("content-type") || "").toLowerCase()
				: "";
			if (contentType.indexOf("text/") !== -1 ||
				contentType.indexOf("application/xhtml") !== -1 ||
				contentType.indexOf("application/xml") !== -1 ||
				contentType.indexOf("application/json") !== -1 ||
				contentType.indexOf("image/") !== -1) {
				throw new Error("Unexpected non-audio content-type: " + contentType);
			}
			return resp.arrayBuffer();
		})
		.then((buf) => {
			if (typeof Module.__mcBgmGen === "number" && gen !== Module.__mcBgmGen) {
				return;
			}
			const bytes = new Uint8Array(buf);
			if (bytes.length < 4 ||
				bytes[0] !== 0x4f || bytes[1] !== 0x67 ||
				bytes[2] !== 0x67 || bytes[3] !== 0x53) {
				throw new Error("Invalid Ogg capture header");
			}
			const slash = memfsPath.lastIndexOf("/");
			if (slash > 0) {
				const dir = memfsPath.slice(0, slash);
				try {
					FS.mkdirTree(dir);
				} catch (_err) {
					// Already exists.
				}
			}
			FS.writeFile(memfsPath, bytes);
			Module.__mcReadyBgm.push({ stem: stem, gen: gen });
		})
		.catch(() => {
			if (typeof Module.__mcBgmGen !== "number" || gen === Module.__mcBgmGen) {
				Module.__mcFailedBgm.push({ stem: stem, gen: gen });
			}
		});
});

EM_JS(int, manaclub_pop_lazy_bgm_result, (char* out_buf, int buf_len, int* out_ok, double* out_gen), {
	if (!Module.__mcReadyBgm) Module.__mcReadyBgm = [];
	if (!Module.__mcFailedBgm) Module.__mcFailedBgm = [];
	let item = null;
	let ok = 0;
	if (Module.__mcReadyBgm.length > 0) {
		item = Module.__mcReadyBgm.shift();
		ok = 1;
	} else if (Module.__mcFailedBgm.length > 0) {
		item = Module.__mcFailedBgm.shift();
		ok = 0;
	} else {
		return 0;
	}
	const stem = (item && typeof item === "object") ? String(item.stem) : "";
	const gen = (item && typeof item === "object" && typeof item.gen === "number") ? item.gen : -1;
	if (out_ok) setValue(out_ok, ok, "i32");
	if (out_gen) setValue(out_gen, gen, "double");
	stringToUTF8(stem, out_buf, buf_len);
	return 1;
});
// clang-format on
#endif

namespace manaclub::game
{
namespace
{
	std::string join_path(const std::string& base, std::string_view leaf)
	{
		if (base.empty() || base.back() == '/' || base.back() == '\\')
		{
			return base + std::string(leaf);
		}
		return base + "/" + std::string(leaf);
	}

	void validate_asset_stem(const std::string& manifest_path, std::string_view field,
							 std::string_view stem)
	{
		if (!stem.empty() && !world::is_valid_slug(stem))
		{
			throw std::runtime_error("Invalid asset stem in '" + manifest_path + "' field '" +
									 std::string(field) + "': '" + std::string(stem) +
									 "' (must be a valid ASCII slug matching [a-z0-9_-]+, 1.." +
									 std::to_string(world::max_slug_length) + " chars).");
		}
	}

	bool is_contained_regular_file(const std::filesystem::path& root_dir,
								   const std::filesystem::path& file_path) noexcept
	{
		try
		{
			const std::filesystem::path norm_root =
				codec::normalize_path_for_symlink_check(root_dir);
			const std::filesystem::path norm_file =
				codec::normalize_path_for_symlink_check(file_path);
			if (!codec::is_real_directory_nofollow(norm_root) || codec::is_symlink_entry(norm_file))
			{
				return false;
			}
			if (!fs_hardening::is_path_contained(norm_root, norm_file))
			{
				return false;
			}
			std::error_code ec;
			const std::filesystem::file_status st = std::filesystem::symlink_status(norm_file, ec);
			return !ec && st.type() == std::filesystem::file_type::regular;
		}
		catch (...)
		{
			return false;
		}
	}

	bool sprite_sheet_files_exist(const std::string& art_dir, const std::string& stem) noexcept
	{
		if (!world::is_valid_slug(stem))
		{
			return false;
		}
		const std::filesystem::path root = labrador::path_from_utf8(art_dir);
		const std::filesystem::path png =
			labrador::path_from_utf8(join_path(art_dir, stem + ".png"));
		const std::filesystem::path json =
			labrador::path_from_utf8(join_path(art_dir, stem + ".json"));
		return is_contained_regular_file(root, png) && is_contained_regular_file(root, json);
	}

	bool music_file_exists(const std::string& audio_dir, const std::string& stem) noexcept
	{
		if (!world::is_valid_slug(stem))
		{
			return false;
		}
		const std::filesystem::path root = labrador::path_from_utf8(audio_dir);
		const std::filesystem::path ogg =
			labrador::path_from_utf8(join_path(audio_dir, stem + ".ogg"));
		return is_contained_regular_file(root, ogg);
	}

	std::uint64_t allocate_instance_id() noexcept
	{
		static std::atomic<std::uint64_t> next_id{1};
		return next_id.fetch_add(1, std::memory_order_relaxed);
	}

	// Disjoint ping-pong registry slot naming (`pack:<id>:<a|b>:<stem>`) lets
	// staging load without touching live slots or polluting ResourceLoader's
	// persistent replay manifest, while keeping Registry slot count bounded.
	std::string make_slot_name(std::uint64_t instance_id, int parity, std::string_view stem)
	{
		std::string out = "pack:";
		out += std::to_string(instance_id);
		out += (parity == 0) ? ":a:" : ":b:";
		out += stem;
		return out;
	}

	struct StagedHandlesGuard
	{
		labrador::RenderResources* render_resources = nullptr;
		labrador::AudioResources* audio_resources = nullptr;
		std::vector<labrador::RenderResources::SpriteSheetHandle> sheets;
		std::vector<labrador::TextureHandle> textures;
		std::vector<labrador::AudioResources::MusicHandle> music;
		bool committed = false;

		~StagedHandlesGuard() noexcept
		{
			if (this->committed)
			{
				return;
			}
			if (this->render_resources != nullptr)
			{
				for (const labrador::RenderResources::SpriteSheetHandle sheet : this->sheets)
				{
					if (!sheet.valid())
					{
						continue;
					}
					try
					{
						this->render_resources->release_sprite_sheet(sheet);
					}
					catch (const std::out_of_range&)
					{
					}
				}
				for (const labrador::TextureHandle tex : this->textures)
				{
					if (!tex.valid())
					{
						continue;
					}
					try
					{
						this->render_resources->release_texture(tex);
					}
					catch (const std::out_of_range&)
					{
					}
				}
			}
			if (this->audio_resources != nullptr)
			{
				for (const labrador::AudioResources::MusicHandle handle : this->music)
				{
					if (!handle.valid())
					{
						continue;
					}
					try
					{
						this->audio_resources->release_music(handle);
					}
					catch (const std::out_of_range&)
					{
					}
				}
			}
		}
	};

	labrador::AudioResources::MusicHandle
	load_music_direct(labrador::AudioDevice* audio_device,
					  labrador::AudioResources* audio_resources, const std::string& registry_name,
					  const std::string& ogg_path)
	{
		const labrador::AudioDevice::StreamHandle stream =
			audio_device->open_music_stream(ogg_path);
		struct StreamGuard
		{
			labrador::AudioDevice* device = nullptr;
			labrador::AudioDevice::StreamHandle handle{};
			bool active = true;

			~StreamGuard() noexcept
			{
				if (this->active && this->device != nullptr)
				{
					try
					{
						this->device->close_music_stream(this->handle);
					}
					catch (...)
					{
					}
				}
			}
		};
		StreamGuard guard{audio_device, stream, true};
		std::unique_ptr<labrador::MusicStream> music =
			std::make_unique<labrador::MusicStream>(audio_device, stream);
		guard.active = false;
		audio_resources->add_music(registry_name, std::move(music));
		return audio_resources->resolve_music(registry_name);
	}

#if defined(__EMSCRIPTEN__)
	bool is_bundled_active_pack(const std::string& pack_dir, std::string_view pack_id) noexcept
	{
		try
		{
			const std::string exe_dir = labrador::executable_directory();
			if (exe_dir.empty())
			{
				return false;
			}
			const std::filesystem::path bundled_packs_root =
				codec::normalize_path_for_symlink_check(labrador::path_from_utf8(exe_dir) /
														"packs");
			const std::filesystem::path pack_root =
				codec::normalize_path_for_symlink_check(labrador::path_from_utf8(pack_dir));
			if (!codec::is_real_directory_nofollow(bundled_packs_root) ||
				!codec::is_real_directory_nofollow(pack_root) ||
				!fs_hardening::is_path_contained(bundled_packs_root, pack_root))
			{
				return false;
			}
			const std::string bundled_active_id = read_active_pack_id(exe_dir);
			return !bundled_active_id.empty() && bundled_active_id == pack_id;
		}
		catch (...)
		{
			return false;
		}
	}
#endif

	std::vector<std::string> collect_sprite_sheet_frame_names(const std::string& json_path)
	{
		const labrador::JsonDocument doc = codec::read_json_file_bounded(
			json_path, max_pack_json_bytes, max_json_nesting_depth, true);
		const labrador::JsonValue root = doc.root();
		constexpr std::array<std::string_view, 2> root_keys = {"sprite_frames", "animation_strips"};
		root.reject_unknown_keys(root_keys);

		const labrador::JsonValue frames = root.array("sprite_frames");
		std::vector<std::string> names;
		names.reserve(frames.size());
		constexpr std::array<std::string_view, 5> frame_keys = {"name", "position", "size",
																"origin", "rotated"};
		constexpr std::array<std::string_view, 2> size_keys = {"w", "h"};
		for (std::size_t i = 0; i < frames.size(); ++i)
		{
			const labrador::JsonValue frame = frames.at(i);
			frame.reject_unknown_keys(frame_keys);
			const std::string name = frame.identifier("name");
			const labrador::JsonValue size = frame.object("size");
			size.reject_unknown_keys(size_keys);
			const std::int64_t width = size.integer("w");
			const std::int64_t height = size.integer("h");
			if (width <= 0 || height <= 0)
			{
				throw std::runtime_error("Invalid sprite frame '" + name + "' in '" + json_path +
										 "': field 'size' must have positive dimensions (got " +
										 std::to_string(width) + "x" + std::to_string(height) +
										 ").");
			}
			if (!name.empty())
			{
				names.push_back(name);
			}
		}
		return names;
	}

	template <typename Handle> void push_unique(std::vector<Handle>& handles, Handle handle)
	{
		if (!handle.valid())
		{
			return;
		}
		if (std::find(handles.begin(), handles.end(), handle) == handles.end())
		{
			handles.push_back(handle);
		}
	}
} // namespace

struct PackAssets::DeviceRestoreState
{
	struct TextureEntry
	{
		std::string registry_name;
		std::string path;
	};

	labrador::Renderer* renderer = nullptr;
	labrador::RenderResources* render_resources = nullptr;
	std::vector<TextureEntry> textures;
	bool alive = true;
};

PackAssets::~PackAssets() noexcept
{
	this->release_all();
}

void PackAssets::FlatFrameCache::clear() noexcept
{
	this->entries_.clear();
}

void PackAssets::FlatFrameCache::emplace(std::string key, const CachedFrame& frame)
{
	if (key.empty() || !frame.valid())
	{
		return;
	}
	this->entries_.push_back(Entry{std::move(key), frame});
}

void PackAssets::FlatFrameCache::finalize()
{
	rules::compact_stable_sort(this->entries_.begin(), this->entries_.end(),
							   [](const Entry& a, const Entry& b) noexcept
							   { return a.key < b.key; });
	if (this->entries_.size() <= 1)
	{
		return;
	}
	std::size_t write = 0;
	for (std::size_t read = 0; read < this->entries_.size(); ++read)
	{
		if (read + 1 < this->entries_.size() &&
			this->entries_[read].key == this->entries_[read + 1].key)
		{
			continue;
		}
		if (write != read)
		{
			this->entries_[write] = std::move(this->entries_[read]);
		}
		++write;
	}
	this->entries_.resize(write);
}

const PackAssets::CachedFrame* PackAssets::FlatFrameCache::find(std::string_view key) const noexcept
{
	if (key.empty() || this->entries_.empty())
	{
		return nullptr;
	}
	const auto it = std::lower_bound(this->entries_.begin(), this->entries_.end(), key,
									 [](const Entry& entry, std::string_view target) noexcept
									 { return entry.key < target; });
	if (it == this->entries_.end() || it->key != key)
	{
		return nullptr;
	}
	return &it->frame;
}

void PackAssets::FlatMusicCache::clear() noexcept
{
	this->entries_.clear();
}

void PackAssets::FlatMusicCache::emplace(std::string stem,
										 labrador::AudioResources::MusicHandle handle)
{
	if (stem.empty() || !handle.valid())
	{
		return;
	}
	this->entries_.push_back(Entry{std::move(stem), handle});
}

void PackAssets::FlatMusicCache::finalize()
{
	rules::compact_stable_sort(this->entries_.begin(), this->entries_.end(),
							   [](const Entry& a, const Entry& b) noexcept
							   { return a.stem < b.stem; });
	if (this->entries_.size() <= 1)
	{
		return;
	}
	std::size_t write = 0;
	for (std::size_t read = 0; read < this->entries_.size(); ++read)
	{
		if (read + 1 < this->entries_.size() &&
			this->entries_[read].stem == this->entries_[read + 1].stem)
		{
			continue;
		}
		if (write != read)
		{
			this->entries_[write] = std::move(this->entries_[read]);
		}
		++write;
	}
	this->entries_.resize(write);
}

labrador::AudioResources::MusicHandle
PackAssets::FlatMusicCache::find(std::string_view stem) const noexcept
{
	if (stem.empty() || this->entries_.empty())
	{
		return {};
	}
	const auto it = std::lower_bound(this->entries_.begin(), this->entries_.end(), stem,
									 [](const Entry& entry, std::string_view target) noexcept
									 { return entry.stem < target; });
	if (it == this->entries_.end() || it->stem != stem)
	{
		return {};
	}
	return it->handle;
}

std::string_view
PackAssets::FlatMusicCache::find_stem(labrador::AudioResources::MusicHandle handle) const noexcept
{
	if (!handle.valid())
	{
		return {};
	}
	for (const Entry& entry : this->entries_)
	{
		if (entry.handle == handle)
		{
			return entry.stem;
		}
	}
	return {};
}

void PackAssets::release_all() noexcept
{
	++this->load_generation_;
#if defined(__EMSCRIPTEN__)
	manaclub_set_lazy_bgm_gen(static_cast<double>(this->load_generation_));
#endif
	if (this->device_restore_state_)
	{
		this->device_restore_state_->textures.clear();
		this->device_restore_state_->renderer = nullptr;
		this->device_restore_state_->render_resources = nullptr;
		this->device_restore_state_->alive = false;
	}
	const std::vector<labrador::RenderResources::SpriteSheetHandle> no_sheets;
	const std::vector<labrador::TextureHandle> no_textures;
	const std::vector<labrador::AudioResources::MusicHandle> no_music;
	this->release_unused_resources(this->render_resources_, this->audio_resources_, no_sheets,
								   no_textures, no_music);
	this->loaded_sprite_sheets_.clear();
	this->loaded_textures_.clear();
	this->loaded_music_.clear();
	this->clear_caches();
	this->audio_dir_.clear();
	this->club_bgm_stem_.clear();
	this->duel_bgm_stem_.clear();
	this->boss_bgm_stem_.clear();
	this->cup_bgm_stem_.clear();
	this->puzzle_bgm_stem_.clear();
	this->victory_bgm_stem_.clear();
	this->spire_bgm_stem_.clear();
	this->adaptive_layers_.clear();
	this->pending_lazy_stems_.clear();
	this->inflight_lazy_stems_.clear();
	this->failed_lazy_stems_.clear();
	this->allow_lazy_http_fetch_ = false;
	this->render_resources_ = nullptr;
	this->audio_resources_ = nullptr;
}

void PackAssets::clear_caches() noexcept
{
	this->card_art_frames_.clear();
	this->portrait_frames_.clear();
	this->badge_frames_.clear();
	this->overworld_frames_.clear();
	this->card_back_frames_.clear();
	this->card_frames_.clear();
	this->music_by_stem_.clear();
	this->club_bgm_ = {};
	this->duel_bgm_ = {};
	this->boss_bgm_ = {};
	this->cup_bgm_ = {};
	this->puzzle_bgm_ = {};
	this->victory_bgm_ = {};
	this->spire_bgm_ = {};
}

void PackAssets::release_unused_resources(
	labrador::RenderResources* render_resources, labrador::AudioResources* audio_resources,
	const std::vector<labrador::RenderResources::SpriteSheetHandle>& keep_sheets,
	const std::vector<labrador::TextureHandle>& keep_textures,
	const std::vector<labrador::AudioResources::MusicHandle>& keep_music) noexcept
{
	auto contains_handle = [](const auto& vec, auto h) noexcept
	{ return std::find(vec.begin(), vec.end(), h) != vec.end(); };

	if (render_resources != nullptr)
	{
		for (const labrador::RenderResources::SpriteSheetHandle sheet : this->loaded_sprite_sheets_)
		{
			if (!sheet.valid() || contains_handle(keep_sheets, sheet))
			{
				continue;
			}
			try
			{
				render_resources->release_sprite_sheet(sheet);
			}
			catch (const std::out_of_range&)
			{
			}
		}
		for (const labrador::TextureHandle texture : this->loaded_textures_)
		{
			if (!texture.valid() || contains_handle(keep_textures, texture))
			{
				continue;
			}
			try
			{
				render_resources->release_texture(texture);
			}
			catch (const std::out_of_range&)
			{
			}
		}
	}

	if (audio_resources != nullptr)
	{
		for (const labrador::AudioResources::MusicHandle music : this->loaded_music_)
		{
			if (!music.valid() || contains_handle(keep_music, music))
			{
				continue;
			}
			try
			{
				audio_resources->release_music(music);
			}
			catch (const std::out_of_range&)
			{
			}
		}
	}
}

void PackAssets::register_loaded_music_handle(const std::string& stem,
											  labrador::AudioResources::MusicHandle handle)
{
	if (!handle.valid())
	{
		return;
	}
	push_unique(this->loaded_music_, handle);
	this->music_by_stem_.emplace(stem, handle);
	this->music_by_stem_.finalize();
	if (stem == this->club_bgm_stem_)
		this->club_bgm_ = handle;
	if (stem == this->duel_bgm_stem_)
		this->duel_bgm_ = handle;
	if (stem == this->boss_bgm_stem_)
		this->boss_bgm_ = handle;
	if (stem == this->cup_bgm_stem_)
		this->cup_bgm_ = handle;
	if (stem == this->puzzle_bgm_stem_)
		this->puzzle_bgm_ = handle;
	if (stem == this->victory_bgm_stem_)
		this->victory_bgm_ = handle;
	if (stem == this->spire_bgm_stem_)
		this->spire_bgm_ = handle;
}

bool PackAssets::poll_lazy_audio(labrador::Application& app, BgmTrack desired_track,
								 std::string_view desired_override_stem)
{
#if defined(__EMSCRIPTEN__)
	const auto stem_for_track = [this](BgmTrack track) -> const std::string&
	{
		switch (track)
		{
		case BgmTrack::duel:
			return this->duel_bgm_stem_;
		case BgmTrack::boss:
			return this->boss_bgm_stem_;
		case BgmTrack::cup:
			return this->cup_bgm_stem_;
		case BgmTrack::puzzle:
			return this->puzzle_bgm_stem_;
		case BgmTrack::victory:
			return this->victory_bgm_stem_;
		case BgmTrack::spire:
			return this->spire_bgm_stem_;
		case BgmTrack::club:
			return this->club_bgm_stem_;
		case BgmTrack::none:
		default:
			return this->duel_bgm_stem_;
		}
	};
	const auto can_fetch_stem = [this](const std::string& stem) noexcept
	{
		return !stem.empty() && world::is_valid_slug(stem) &&
			   this->pending_lazy_stems_.contains(stem) &&
			   !this->inflight_lazy_stems_.contains(stem) &&
			   !this->failed_lazy_stems_.contains(stem);
	};

	if (this->allow_lazy_http_fetch_ &&
		(desired_track != BgmTrack::none || !desired_override_stem.empty()))
	{
		std::string_view wanted;
		const std::string override_str(desired_override_stem);
		const bool has_override = !override_str.empty();
		const bool override_inflight =
			has_override && this->inflight_lazy_stems_.contains(override_str);
		const bool override_loaded =
			has_override && this->music_by_stem_.find(override_str).valid();
		auto queue_adaptive_for = [&](const std::string& base_stem) -> std::string_view
		{
			const auto it = this->adaptive_layers_.find(base_stem);
			if (it == this->adaptive_layers_.end())
			{
				return {};
			}
			if (can_fetch_stem(it->second.tension_stem))
			{
				return it->second.tension_stem;
			}
			if (can_fetch_stem(it->second.low_life_stem))
			{
				return it->second.low_life_stem;
			}
			return {};
		};
		if (can_fetch_stem(override_str))
		{
			wanted = override_str;
		}
		else if (has_override && override_loaded)
		{
			wanted = queue_adaptive_for(override_str);
		}
		else if (!override_inflight && desired_track != BgmTrack::none)
		{
			const std::string& primary = stem_for_track(desired_track);
			const bool primary_loaded =
				!primary.empty() && this->music_by_stem_.find(primary).valid();
			const bool primary_inflight =
				!primary.empty() && this->inflight_lazy_stems_.contains(primary);
			const bool is_duel_fallback_track = desired_track == BgmTrack::boss ||
												desired_track == BgmTrack::cup ||
												desired_track == BgmTrack::puzzle ||
												desired_track == BgmTrack::spire;
			if (can_fetch_stem(primary))
			{
				wanted = primary;
			}
			else if (primary_loaded)
			{
				wanted = queue_adaptive_for(primary);
			}
			else if (!primary_inflight && is_duel_fallback_track)
			{
				if (can_fetch_stem(this->duel_bgm_stem_))
				{
					wanted = this->duel_bgm_stem_;
				}
				else if (!this->duel_bgm_stem_.empty() &&
						 this->music_by_stem_.find(this->duel_bgm_stem_).valid())
				{
					wanted = queue_adaptive_for(this->duel_bgm_stem_);
				}
			}
		}
		if (!wanted.empty())
		{
			const std::string stem_str(wanted);
			const std::string url = "./" + stem_str + ".ogg";
			const std::string dst = join_path(this->audio_dir_, stem_str + ".ogg");
			this->inflight_lazy_stems_.insert(stem_str);
			manaclub_fetch_lazy_bgm(url.c_str(), dst.c_str(), stem_str.c_str(),
									static_cast<double>(this->load_generation_));
		}
	}

	bool updated = false;
	char stem_buf[128]{};
	int ok = 0;
	double result_gen = -1.0;
	while (manaclub_pop_lazy_bgm_result(stem_buf, static_cast<int>(sizeof(stem_buf)), &ok,
										&result_gen) != 0)
	{
		if (!(result_gen == static_cast<double>(this->load_generation_)))
		{
			continue;
		}
		const std::string stem(stem_buf);
		if (this->inflight_lazy_stems_.erase(stem) == 0u)
		{
			continue;
		}
		this->pending_lazy_stems_.erase(stem);
		if (!this->allow_lazy_http_fetch_ || ok == 0 || !world::is_valid_slug(stem) ||
			!music_file_exists(this->audio_dir_, stem) || app.audio_device() == nullptr ||
			app.audio_resources() == nullptr)
		{
			this->failed_lazy_stems_.insert(stem);
			continue;
		}
		const std::string ogg_path = join_path(this->audio_dir_, stem + ".ogg");
		const auto remove_corrupt_ogg = [&ogg_path]() noexcept
		{
			try
			{
				std::error_code rm_ec;
				std::filesystem::remove(labrador::path_from_utf8(ogg_path), rm_ec);
			}
			catch (...)
			{
			}
		};
		try
		{
			const std::string reg_name =
				make_slot_name(this->instance_id_, this->active_slot_parity_, stem);
			const labrador::AudioResources::MusicHandle handle =
				load_music_direct(app.audio_device(), app.audio_resources(), reg_name, ogg_path);
			if (handle.valid())
			{
				this->register_loaded_music_handle(stem, handle);
				updated = true;
			}
			else
			{
				remove_corrupt_ogg();
				this->failed_lazy_stems_.insert(stem);
			}
		}
		catch (...)
		{
			remove_corrupt_ogg();
			this->failed_lazy_stems_.insert(stem);
		}
	}
	return updated;
#else
	static_cast<void>(app);
	static_cast<void>(desired_track);
	static_cast<void>(desired_override_stem);
	return false;
#endif
}

void PackAssets::load(labrador::Application& app, const std::string& pack_dir,
					  const world::PackData& pack)
{
	const std::string manifest_path = join_path(pack_dir, "pack.json");
	const std::string clubs_path = join_path(pack_dir, "clubs.json");
	const std::string rivals_path = join_path(pack_dir, "rivals.json");
	const std::string tutorial_path = join_path(pack_dir, "tutorial.json");

	validate_asset_stem(manifest_path, "art_sheets.card_art", pack.art_sheets.card_art);
	validate_asset_stem(manifest_path, "art_sheets.portraits", pack.art_sheets.portraits);
	validate_asset_stem(manifest_path, "art_sheets.badges", pack.art_sheets.badges);
	validate_asset_stem(manifest_path, "art_sheets.overworld", pack.art_sheets.overworld);
	validate_asset_stem(manifest_path, "art_sheets.card_back", pack.art_sheets.card_back);
	validate_asset_stem(manifest_path, "art_sheets.card_frames", pack.art_sheets.card_frames);
	validate_asset_stem(manifest_path, "audio.club_bgm", pack.audio.club_bgm);
	validate_asset_stem(manifest_path, "audio.duel_bgm", pack.audio.duel_bgm);
	validate_asset_stem(manifest_path, "audio.boss_bgm", pack.audio.boss_bgm);
	validate_asset_stem(manifest_path, "audio.cup_bgm", pack.audio.cup_bgm);
	validate_asset_stem(manifest_path, "audio.puzzle_bgm", pack.audio.puzzle_bgm);
	validate_asset_stem(manifest_path, "audio.victory_bgm", pack.audio.victory_bgm);
	validate_asset_stem(manifest_path, "audio.spire_bgm", pack.audio.spire_bgm);
	for (const auto& [base_stem, layer] : pack.audio.adaptive_layers)
	{
		validate_asset_stem(manifest_path, "audio.adaptive_layers[" + base_stem + "]", base_stem);
		validate_asset_stem(manifest_path,
							"audio.adaptive_layers[" + base_stem + "].tension_stem",
							layer.tension_stem);
		validate_asset_stem(manifest_path,
							"audio.adaptive_layers[" + base_stem + "].low_life_stem",
							layer.low_life_stem);
	}

	for (const world::ClubDef& club : pack.clubs)
	{
		validate_asset_stem(clubs_path, "clubs[" + club.id + "].room_bgm", club.room_bgm);
		validate_asset_stem(clubs_path, "clubs[" + club.id + "].duel_bgm", club.duel_bgm);
		if (club.room.has_value())
		{
			validate_asset_stem(clubs_path, "clubs[" + club.id + "].room.floor_tile_key",
								club.room->floor_tile_key);
			validate_asset_stem(clubs_path, "clubs[" + club.id + "].room.table_tile_key",
								club.room->table_tile_key);
		}
		for (const world::NpcDef& npc : club.npcs)
		{
			validate_asset_stem(clubs_path, "clubs[" + club.id + "].npcs[" + npc.id + "].duel_bgm",
								npc.duel_bgm);
		}
	}
	for (const world::RivalArcDef& arc : pack.rival_arcs)
	{
		for (const world::RivalStageDef& stage : arc.stages)
		{
			validate_asset_stem(rivals_path,
								"rivals[" + arc.id + "].stages[" + stage.id + "].duel_bgm",
								stage.duel_bgm);
		}
	}
	if (pack.has_tutorial)
	{
		validate_asset_stem(tutorial_path, "tutor_npc.duel_bgm", pack.tutorial.tutor_npc.duel_bgm);
	}

	const std::string art_dir = join_path(pack_dir, "art");
	const std::string audio_dir = join_path(pack_dir, "audio");
	const std::filesystem::path pack_root =
		codec::normalize_path_for_symlink_check(labrador::path_from_utf8(pack_dir));
	const std::filesystem::path art_root =
		codec::normalize_path_for_symlink_check(labrador::path_from_utf8(art_dir));
	const std::filesystem::path audio_root =
		codec::normalize_path_for_symlink_check(labrador::path_from_utf8(audio_dir));
	if (codec::is_symlink_entry(art_root) ||
		(codec::is_real_directory_nofollow(art_root) &&
		 !fs_hardening::is_path_contained(pack_root, art_root)))
	{
		throw std::runtime_error("Pack art directory escapes pack root or is a symlink: '" +
								 art_dir + "'");
	}
	if (codec::is_symlink_entry(audio_root) ||
		(codec::is_real_directory_nofollow(audio_root) &&
		 !fs_hardening::is_path_contained(pack_root, audio_root)))
	{
		throw std::runtime_error("Pack audio directory escapes pack root or is a symlink: '" +
								 audio_dir + "'");
	}

#if defined(__EMSCRIPTEN__)
	const bool next_allow_lazy_http_fetch = is_bundled_active_pack(pack_dir, pack.id);
#else
	const bool next_allow_lazy_http_fetch = false;
#endif

	std::set<std::string> queued_sheets;
	const auto maybe_add_sheet = [&](const std::string& stem)
	{
		if (stem.empty() || queued_sheets.contains(stem))
		{
			return;
		}
		if (sprite_sheet_files_exist(art_dir, stem))
		{
			queued_sheets.insert(stem);
		}
	};

	maybe_add_sheet(pack.art_sheets.card_art);
	maybe_add_sheet(pack.art_sheets.portraits);
	maybe_add_sheet(pack.art_sheets.badges);
	maybe_add_sheet(pack.art_sheets.overworld);
	maybe_add_sheet(pack.art_sheets.card_back);
	maybe_add_sheet(pack.art_sheets.card_frames);

	// Pre-validate all queued sprite-sheet JSONs before mutating any resources.
	std::vector<std::string> card_back_frame_names;
	std::vector<std::string> card_frame_names;
	for (const std::string& stem : queued_sheets)
	{
		std::vector<std::string> names =
			collect_sprite_sheet_frame_names(join_path(art_dir, stem + ".json"));
		if (stem == pack.art_sheets.card_back && stem == pack.art_sheets.card_frames)
		{
			card_back_frame_names = names;
			card_frame_names = std::move(names);
		}
		else if (stem == pack.art_sheets.card_back)
		{
			card_back_frame_names = std::move(names);
		}
		else if (stem == pack.art_sheets.card_frames)
		{
			card_frame_names = std::move(names);
		}
	}

	std::set<std::string> queued_music;
	std::set<std::string> next_pending_lazy_stems;
	const auto maybe_add_music = [&](const std::string& stem, bool allow_lazy_queue)
	{
		if (stem.empty() || queued_music.contains(stem))
		{
			return;
		}
		if (!music_file_exists(audio_dir, stem))
		{
#if defined(__EMSCRIPTEN__)
			if (allow_lazy_queue && world::is_valid_slug(stem))
			{
				next_pending_lazy_stems.insert(stem);
			}
#else
			static_cast<void>(allow_lazy_queue);
#endif
			return;
		}
		queued_music.insert(stem);
	};

	const auto is_stripped_lazy_bgm_stem = [](std::string_view stem) noexcept -> bool
	{
		return stem == "duel_bgm" || stem == "boss_bgm" || stem == "cup_bgm" ||
			   stem == "puzzle_bgm" || stem == "victory_bgm" || stem == "spire_bgm";
	};
	const auto allow_lazy_for_override = [&](const std::string& stem) noexcept -> bool
	{ return next_allow_lazy_http_fetch && is_stripped_lazy_bgm_stem(stem); };

	maybe_add_music(pack.audio.club_bgm, allow_lazy_for_override(pack.audio.club_bgm));
	maybe_add_music(pack.audio.duel_bgm, next_allow_lazy_http_fetch);
	maybe_add_music(pack.audio.boss_bgm, next_allow_lazy_http_fetch);
	maybe_add_music(pack.audio.cup_bgm, next_allow_lazy_http_fetch);
	maybe_add_music(pack.audio.puzzle_bgm, next_allow_lazy_http_fetch);
	maybe_add_music(pack.audio.victory_bgm, next_allow_lazy_http_fetch);
	maybe_add_music(pack.audio.spire_bgm, next_allow_lazy_http_fetch);
	for (const auto& [base_stem, layer] : pack.audio.adaptive_layers)
	{
		static_cast<void>(base_stem);
		maybe_add_music(layer.tension_stem, next_allow_lazy_http_fetch);
		maybe_add_music(layer.low_life_stem, next_allow_lazy_http_fetch);
	}

	for (const world::ClubDef& club : pack.clubs)
	{
		maybe_add_music(club.room_bgm, allow_lazy_for_override(club.room_bgm));
		maybe_add_music(club.duel_bgm, allow_lazy_for_override(club.duel_bgm));
		for (const world::NpcDef& npc : club.npcs)
		{
			maybe_add_music(npc.duel_bgm, allow_lazy_for_override(npc.duel_bgm));
		}
	}
	for (const world::RivalArcDef& arc : pack.rival_arcs)
	{
		for (const world::RivalStageDef& stage : arc.stages)
		{
			maybe_add_music(stage.duel_bgm, allow_lazy_for_override(stage.duel_bgm));
		}
	}
	if (pack.has_tutorial)
	{
		maybe_add_music(pack.tutorial.tutor_npc.duel_bgm,
						allow_lazy_for_override(pack.tutorial.tutor_npc.duel_bgm));
	}

	labrador::Renderer* renderer = app.renderer();
	labrador::RenderResources* render_resources = app.render_resources();
	labrador::AudioDevice* audio_device = app.audio_device();
	labrador::AudioResources* audio_resources = app.audio_resources();
	if (!queued_sheets.empty() && (renderer == nullptr || render_resources == nullptr))
	{
		throw std::logic_error(
			"PackAssets::load: cannot load sprite sheets without Renderer and RenderResources.");
	}
	if (!queued_music.empty() && (audio_device == nullptr || audio_resources == nullptr))
	{
		throw std::logic_error(
			"PackAssets::load: cannot load music without AudioDevice and AudioResources.");
	}

	if (this->instance_id_ == 0)
	{
		this->instance_id_ = allocate_instance_id();
	}
	if (!this->device_restore_state_)
	{
		this->device_restore_state_ = std::make_shared<DeviceRestoreState>();
	}

	// Stage into the inactive ping-pong slot parity so live handles, caches,
	// and device-restore entries survive any mid-load error untouched.
	const int next_parity = (this->active_slot_parity_ == 0) ? 1 : 0;
	StagedHandlesGuard staged;
	staged.render_resources = render_resources;
	staged.audio_resources = audio_resources;
	staged.sheets.reserve(queued_sheets.size());
	staged.textures.reserve(queued_sheets.size());
	staged.music.reserve(queued_music.size());

	std::vector<DeviceRestoreState::TextureEntry> next_restore_textures;
	next_restore_textures.reserve(queued_sheets.size());

	for (const std::string& stem : queued_sheets)
	{
		const std::string reg_name = make_slot_name(this->instance_id_, next_parity, stem);
		const std::string png_path = join_path(art_dir, stem + ".png");
		const std::string json_path = join_path(art_dir, stem + ".json");
		const labrador::TextureData tex_data = labrador::read_png_file(png_path);
		labrador::add_texture_asset(*renderer, *render_resources, reg_name, tex_data);
		const labrador::TextureHandle tex_handle = render_resources->resolve_texture(reg_name);
		staged.textures.push_back(tex_handle);
		std::unique_ptr<labrador::SpriteSheet> sheet_ptr = labrador::read_sprite_sheet(
			json_path.c_str(), tex_handle, render_resources->texture_size(tex_handle));
		render_resources->add_sprite_sheet(reg_name, std::move(sheet_ptr));
		staged.sheets.push_back(render_resources->resolve_sprite_sheet(reg_name));
		next_restore_textures.push_back(DeviceRestoreState::TextureEntry{reg_name, png_path});
	}

	FlatMusicCache next_music_by_stem;
	for (const std::string& stem : queued_music)
	{
		const std::string reg_name = make_slot_name(this->instance_id_, next_parity, stem);
		const std::string ogg_path = join_path(audio_dir, stem + ".ogg");
		const labrador::AudioResources::MusicHandle music_handle =
			load_music_direct(audio_device, audio_resources, reg_name, ogg_path);
		staged.music.push_back(music_handle);
		next_music_by_stem.emplace(stem, music_handle);
	}
	next_music_by_stem.finalize();

	FlatFrameCache next_card_art;
	FlatFrameCache next_portraits;
	FlatFrameCache next_badges;
	FlatFrameCache next_overworld;
	FlatFrameCache next_card_backs;
	FlatFrameCache next_card_frames;

	const auto try_resolve_frame =
		[&](const std::string& sheet_name, const std::string& frame_name, FlatFrameCache& out)
	{
		if (render_resources == nullptr || sheet_name.empty() || frame_name.empty())
		{
			return;
		}
		const std::string slot_name = make_slot_name(this->instance_id_, next_parity, sheet_name);
		try
		{
			const labrador::RenderResources::SheetFrame resolved =
				render_resources->resolve_sheet_frame(slot_name, frame_name);
			const labrador::SpriteSheet* sheet = render_resources->sprite_sheet(resolved.sheet());
			if (sheet == nullptr)
			{
				return;
			}
			const labrador::TextureHandle texture = sheet->texture();
			if (!texture.valid())
			{
				return;
			}
			const labrador::SpriteFrame& sprite_frame = sheet->sprite_frame(resolved.frame());
			out.emplace(frame_name, CachedFrame{
										texture,
										sprite_frame.source_rectangle(),
										sprite_frame.origin(),
										resolved.sheet(),
										resolved.frame(),
									});
		}
		catch (const std::out_of_range&)
		{
		}
	};

	if (render_resources != nullptr)
	{
		if (queued_sheets.contains(pack.art_sheets.card_art))
		{
			for (const rules::CardDef& card : pack.cards)
			{
				const std::string& key = !card.art.empty() ? card.art : card.id;
				try_resolve_frame(pack.art_sheets.card_art, key, next_card_art);
				if (card.back_face.has_value() && !card.back_face->art.empty())
				{
					try_resolve_frame(pack.art_sheets.card_art, card.back_face->art, next_card_art);
				}
			}
			next_card_art.finalize();
		}

		if (queued_sheets.contains(pack.art_sheets.portraits))
		{
			for (const world::ClubDef& club : pack.clubs)
			{
				for (const world::NpcDef& npc : club.npcs)
				{
					const std::string& key = !npc.portrait.empty() ? npc.portrait : npc.id;
					try_resolve_frame(pack.art_sheets.portraits, key, next_portraits);
				}
			}
			for (const world::RivalArcDef& arc : pack.rival_arcs)
			{
				const std::string& key = !arc.portrait.empty() ? arc.portrait : arc.id;
				try_resolve_frame(pack.art_sheets.portraits, key, next_portraits);
			}
			for (const world::CosmeticDef& cosmetic : pack.cosmetics)
			{
				if (cosmetic.kind == world::CosmeticKind::avatar && !cosmetic.art_key.empty())
				{
					try_resolve_frame(pack.art_sheets.portraits, cosmetic.art_key, next_portraits);
				}
			}
			if (pack.has_tutorial)
			{
				const std::string& key = !pack.tutorial.tutor_npc.portrait.empty()
											 ? pack.tutorial.tutor_npc.portrait
											 : pack.tutorial.tutor_npc.id;
				try_resolve_frame(pack.art_sheets.portraits, key, next_portraits);
			}
			next_portraits.finalize();
		}

		if (queued_sheets.contains(pack.art_sheets.badges))
		{
			for (const world::ClubDef& club : pack.clubs)
			{
				const std::string& key = !club.badge_art.empty() ? club.badge_art : club.id;
				try_resolve_frame(pack.art_sheets.badges, key, next_badges);
			}
			if (!pack.icon.empty())
			{
				try_resolve_frame(pack.art_sheets.badges, pack.icon, next_badges);
			}
			next_badges.finalize();
		}

		if (queued_sheets.contains(pack.art_sheets.overworld))
		{
			constexpr const char* archetypes[] = {"player", "npc_member", "npc_leader",
												  "npc_champion", "npc_rival"};
			constexpr const char* dirs[] = {"down", "up", "left", "right"};
			for (const char* arch : archetypes)
			{
				for (const char* dir : dirs)
				{
					for (int step = 0; step < 2; ++step)
					{
						const std::string key =
							std::string(arch) + "_" + dir + "_" + std::to_string(step);
						try_resolve_frame(pack.art_sheets.overworld, key, next_overworld);
					}
				}
			}
			constexpr const char* stations[] = {
				"station_shop",	   "station_deck",		"station_tournament",
				"station_trophy",  "station_directory", "station_limited",
				"station_puzzles", "station_bounties",	"station_skirmish",
				"station_spire"};
			for (const char* st : stations)
			{
				try_resolve_frame(pack.art_sheets.overworld, st, next_overworld);
			}
			constexpr const char* visitors[] = {"visitor_club_scout", "visitor_card_trader"};
			for (const char* vis : visitors)
			{
				try_resolve_frame(pack.art_sheets.overworld, vis, next_overworld);
			}
			for (const world::ClubDef& club : pack.clubs)
			{
				if (club.room.has_value())
				{
					try_resolve_frame(pack.art_sheets.overworld, club.room->floor_tile_key,
									  next_overworld);
					try_resolve_frame(pack.art_sheets.overworld, club.room->table_tile_key,
									  next_overworld);
				}
				for (const world::ClubProp& prop : club.props)
				{
					if (!prop.sprite_key.empty())
					{
						try_resolve_frame(pack.art_sheets.overworld, prop.sprite_key,
										  next_overworld);
					}
				}
			}
			for (const world::CosmeticDef& cosmetic : pack.cosmetics)
			{
				if (cosmetic.kind == world::CosmeticKind::playmat && !cosmetic.art_key.empty())
				{
					try_resolve_frame(pack.art_sheets.overworld, cosmetic.art_key, next_overworld);
				}
			}
			if (!pack.icon.empty())
			{
				try_resolve_frame(pack.art_sheets.overworld, pack.icon, next_overworld);
			}
			next_overworld.finalize();
		}

		if (queued_sheets.contains(pack.art_sheets.card_back))
		{
			for (const std::string& frame_name : card_back_frame_names)
			{
				try_resolve_frame(pack.art_sheets.card_back, frame_name, next_card_backs);
			}
			next_card_backs.finalize();
		}

		if (queued_sheets.contains(pack.art_sheets.card_frames))
		{
			for (const std::string& frame_name : card_frame_names)
			{
				try_resolve_frame(pack.art_sheets.card_frames, frame_name, next_card_frames);
			}
			next_card_frames.finalize();
		}
	}

	// Register one lightweight device-restore hook per PackAssets instance so
	// released pack textures never stay in ResourceLoader::manifest_.
	if (labrador::ResourceLoader* loader = app.resource_loader();
		loader != nullptr && loader != this->sync_registered_loader_)
	{
		const std::string sync_kind = "manaclub_pack_sync_" + std::to_string(this->instance_id_);
		std::weak_ptr<DeviceRestoreState> weak_state = this->device_restore_state_;
		loader->register_kind(
			sync_kind,
			labrador::ResourceLoader::AssetKind{
				[](const std::string&, const std::string&, bool) {},
				[weak_state](const std::string&, const std::string&, bool)
				{
					const std::shared_ptr<DeviceRestoreState> restore = weak_state.lock();
					if (!restore || !restore->alive || restore->renderer == nullptr ||
						restore->render_resources == nullptr)
					{
						return;
					}
					for (const DeviceRestoreState::TextureEntry& tex_entry : restore->textures)
					{
						const labrador::TextureData tex_data =
							labrador::read_png_file(tex_entry.path);
						labrador::add_texture_asset(*restore->renderer, *restore->render_resources,
													tex_entry.registry_name, tex_data);
					}
				}});
		labrador::AssetManifest sync_manifest;
		sync_manifest.source_path = manifest_path;
		sync_manifest.entries.push_back(labrador::AssetEntry{
			sync_kind,
			"",
			"active",
			false,
		});
		loader->load_manifest(std::move(sync_manifest));
		this->sync_registered_loader_ = loader;
	}

	// Copy metadata before commit so swapping staged state cannot throw.
	std::string next_audio_dir = audio_dir;
	std::string next_club_bgm_stem = pack.audio.club_bgm;
	std::string next_duel_bgm_stem = pack.audio.duel_bgm;
	std::string next_boss_bgm_stem = pack.audio.boss_bgm;
	std::string next_cup_bgm_stem = pack.audio.cup_bgm;
	std::string next_puzzle_bgm_stem = pack.audio.puzzle_bgm;
	std::string next_victory_bgm_stem = pack.audio.victory_bgm;
	std::string next_spire_bgm_stem = pack.audio.spire_bgm;
	std::map<std::string, world::AdaptiveBgmLayerDef, std::less<>> next_adaptive_layers(
		pack.audio.adaptive_layers.begin(), pack.audio.adaptive_layers.end());

	// Commit transaction: release only obsolete handles and swap in staged state.
	staged.committed = true;
	this->release_unused_resources(this->render_resources_, this->audio_resources_, staged.sheets,
								   staged.textures, staged.music);
	this->render_resources_ = render_resources;
	this->audio_resources_ = audio_resources;
	this->active_slot_parity_ = next_parity;
	this->loaded_sprite_sheets_ = std::move(staged.sheets);
	this->loaded_textures_ = std::move(staged.textures);
	this->loaded_music_ = std::move(staged.music);
	this->card_art_frames_ = std::move(next_card_art);
	this->portrait_frames_ = std::move(next_portraits);
	this->badge_frames_ = std::move(next_badges);
	this->overworld_frames_ = std::move(next_overworld);
	this->card_back_frames_ = std::move(next_card_backs);
	this->card_frames_ = std::move(next_card_frames);
	this->music_by_stem_ = std::move(next_music_by_stem);
	this->device_restore_state_->renderer = renderer;
	this->device_restore_state_->render_resources = render_resources;
	this->device_restore_state_->textures = std::move(next_restore_textures);
	this->device_restore_state_->alive = true;
	this->audio_dir_ = std::move(next_audio_dir);
	this->club_bgm_stem_ = std::move(next_club_bgm_stem);
	this->duel_bgm_stem_ = std::move(next_duel_bgm_stem);
	this->boss_bgm_stem_ = std::move(next_boss_bgm_stem);
	this->cup_bgm_stem_ = std::move(next_cup_bgm_stem);
	this->puzzle_bgm_stem_ = std::move(next_puzzle_bgm_stem);
	this->victory_bgm_stem_ = std::move(next_victory_bgm_stem);
	this->spire_bgm_stem_ = std::move(next_spire_bgm_stem);
	this->adaptive_layers_ = std::move(next_adaptive_layers);
	this->pending_lazy_stems_ = std::move(next_pending_lazy_stems);
	this->inflight_lazy_stems_.clear();
	this->failed_lazy_stems_.clear();
	this->allow_lazy_http_fetch_ = next_allow_lazy_http_fetch;
	++this->load_generation_;
#if defined(__EMSCRIPTEN__)
	manaclub_set_lazy_bgm_gen(static_cast<double>(this->load_generation_));
#endif

	this->club_bgm_ = this->music_by_stem_.find(this->club_bgm_stem_);
	this->duel_bgm_ = this->music_by_stem_.find(this->duel_bgm_stem_);
	this->boss_bgm_ = this->music_by_stem_.find(this->boss_bgm_stem_);
	this->cup_bgm_ = this->music_by_stem_.find(this->cup_bgm_stem_);
	this->puzzle_bgm_ = this->music_by_stem_.find(this->puzzle_bgm_stem_);
	this->victory_bgm_ = this->music_by_stem_.find(this->victory_bgm_stem_);
	this->spire_bgm_ = this->music_by_stem_.find(this->spire_bgm_stem_);
}

bool PackAssets::draw_cached_frame(labrador::DrawList& list, const CachedFrame& frame,
								   const labrador::RectangleF& dst, const labrador::Colour& tint,
								   float rotation, const labrador::Vector2F& origin,
								   labrador::SpriteFlip flip)
{
	if (!frame.valid())
	{
		return false;
	}
	list.draw_sprite(frame.texture, frame.source, dst, tint, rotation, frame.origin + origin, flip);
	return true;
}

bool PackAssets::draw_frame(labrador::DrawList& list, const FlatFrameCache& frames,
							std::string_view key, const labrador::RectangleF& dst)
{
	const CachedFrame* entry = frames.find(key);
	if (entry == nullptr || !entry->valid())
	{
		return false;
	}
	return draw_cached_frame(list, *entry, dst);
}

bool PackAssets::draw_card_art(labrador::DrawList& list, const labrador::RenderResources& resources,
							   std::string_view art_key, const labrador::RectangleF& dst) const
{
	static_cast<void>(resources);
	return draw_frame(list, this->card_art_frames_, art_key, dst);
}

bool PackAssets::draw_portrait(labrador::DrawList& list, const labrador::RenderResources& resources,
							   std::string_view portrait_key, const labrador::RectangleF& dst) const
{
	static_cast<void>(resources);
	return draw_frame(list, this->portrait_frames_, portrait_key, dst);
}

bool PackAssets::draw_badge(labrador::DrawList& list, const labrador::RenderResources& resources,
							std::string_view badge_key, const labrador::RectangleF& dst) const
{
	static_cast<void>(resources);
	return draw_frame(list, this->badge_frames_, badge_key, dst);
}

bool PackAssets::draw_overworld_sprite(labrador::DrawList& list,
									   const labrador::RenderResources& resources,
									   std::string_view sprite_key,
									   const labrador::RectangleF& dst) const
{
	static_cast<void>(resources);
	return draw_frame(list, this->overworld_frames_, sprite_key, dst);
}

bool PackAssets::draw_card_back(labrador::DrawList& list,
								const labrador::RenderResources& resources,
								std::string_view back_key, const labrador::RectangleF& dst) const
{
	static_cast<void>(resources);
	const std::string_view resolved_key = back_key.empty() ? std::string_view("default") : back_key;
	return draw_frame(list, this->card_back_frames_, resolved_key, dst);
}

bool PackAssets::draw_card_frame(labrador::DrawList& list,
								 const labrador::RenderResources& resources,
								 std::string_view frame_key, const labrador::RectangleF& dst) const
{
	static_cast<void>(resources);
	return draw_frame(list, this->card_frames_, frame_key, dst);
}

const PackAssets::CachedFrame* PackAssets::find_card_art(std::string_view art_key) const noexcept
{
	return this->card_art_frames_.find(art_key);
}

const PackAssets::CachedFrame*
PackAssets::find_portrait(std::string_view portrait_key) const noexcept
{
	return this->portrait_frames_.find(portrait_key);
}

const PackAssets::CachedFrame* PackAssets::find_badge(std::string_view badge_key) const noexcept
{
	return this->badge_frames_.find(badge_key);
}

const PackAssets::CachedFrame*
PackAssets::find_overworld_sprite(std::string_view sprite_key) const noexcept
{
	return this->overworld_frames_.find(sprite_key);
}

const PackAssets::CachedFrame* PackAssets::find_card_back(std::string_view back_key) const noexcept
{
	return this->card_back_frames_.find(back_key);
}

const PackAssets::CachedFrame*
PackAssets::find_card_frame(std::string_view frame_key) const noexcept
{
	return this->card_frames_.find(frame_key);
}

labrador::AudioResources::MusicHandle PackAssets::club_bgm() const noexcept
{
	return this->club_bgm_;
}

labrador::AudioResources::MusicHandle PackAssets::duel_bgm() const noexcept
{
	return this->duel_bgm_;
}

labrador::AudioResources::MusicHandle PackAssets::boss_bgm() const noexcept
{
	return this->boss_bgm_;
}

labrador::AudioResources::MusicHandle PackAssets::cup_bgm() const noexcept
{
	return this->cup_bgm_;
}

labrador::AudioResources::MusicHandle PackAssets::puzzle_bgm() const noexcept
{
	return this->puzzle_bgm_;
}

labrador::AudioResources::MusicHandle PackAssets::victory_bgm() const noexcept
{
	return this->victory_bgm_;
}

labrador::AudioResources::MusicHandle PackAssets::spire_bgm() const noexcept
{
	return this->spire_bgm_;
}

std::string_view PackAssets::spire_bgm_stem() const noexcept
{
	return this->spire_bgm_stem_;
}

AdaptiveStemPair PackAssets::adaptive_stems(std::string_view stem_name) const noexcept
{
	if (stem_name.empty())
	{
		return {};
	}
	const auto it = this->adaptive_layers_.find(stem_name);
	if (it == this->adaptive_layers_.end())
	{
		return {};
	}
	return AdaptiveStemPair{
		this->music_by_stem_.find(it->second.tension_stem),
		this->music_by_stem_.find(it->second.low_life_stem),
	};
}

void PackAssets::bind_adaptive_stems(AudioManager& audio) const
{
	const auto bind_track = [&](BgmTrack track, std::string_view stem)
	{
		if (stem.empty())
		{
			return;
		}
		const AdaptiveStemPair pair = this->adaptive_stems(stem);
		if (pair.tension.valid() || pair.low_life.valid())
		{
			audio.bind_adaptive_stems(track, pair.tension, pair.low_life);
		}
	};
	bind_track(BgmTrack::club, this->club_bgm_stem_);
	bind_track(BgmTrack::duel, this->duel_bgm_stem_);
	bind_track(BgmTrack::boss, this->boss_bgm_stem_);
	bind_track(BgmTrack::cup, this->cup_bgm_stem_);
	bind_track(BgmTrack::puzzle, this->puzzle_bgm_stem_);
	bind_track(BgmTrack::victory, this->victory_bgm_stem_);
	bind_track(BgmTrack::spire, this->spire_bgm_stem_);
}

labrador::AudioResources::MusicHandle
PackAssets::music_for_stem(std::string_view stem) const noexcept
{
	return this->music_by_stem_.find(stem);
}

std::string_view
PackAssets::stem_for_music(labrador::AudioResources::MusicHandle handle) const noexcept
{
	return this->music_by_stem_.find_stem(handle);
}

labrador::AudioResources::MusicHandle
PackAssets::club_room_bgm(const world::ClubDef& club) const noexcept
{
	const labrador::AudioResources::MusicHandle custom = this->music_by_stem_.find(club.room_bgm);
	return custom.valid() ? custom : this->club_bgm_;
}

labrador::AudioResources::MusicHandle
PackAssets::club_duel_bgm(const world::ClubDef& club) const noexcept
{
	return this->music_by_stem_.find(club.duel_bgm);
}

labrador::AudioResources::MusicHandle
PackAssets::npc_duel_bgm(const world::ClubDef& club, const world::NpcDef& npc) const noexcept
{
	const labrador::AudioResources::MusicHandle npc_custom =
		this->music_by_stem_.find(npc.duel_bgm);
	if (npc_custom.valid())
	{
		return npc_custom;
	}
	return this->music_by_stem_.find(club.duel_bgm);
}

labrador::AudioResources::MusicHandle
PackAssets::rival_stage_duel_bgm(const world::RivalStageDef& stage) const noexcept
{
	return this->music_by_stem_.find(stage.duel_bgm);
}

bool PackAssets::is_lazy_music_pending(std::string_view stem) const noexcept
{
	if (!this->allow_lazy_http_fetch_ || stem.empty())
	{
		return false;
	}
	for (const std::string& pending : this->pending_lazy_stems_)
	{
		if (pending == stem)
		{
			return true;
		}
	}
	for (const std::string& inflight : this->inflight_lazy_stems_)
	{
		if (inflight == stem)
		{
			return true;
		}
	}
	return false;
}

std::string_view PackAssets::club_room_bgm_stem(const world::ClubDef& club) const noexcept
{
	if (!club.room_bgm.empty() && (this->music_by_stem_.find(club.room_bgm).valid() ||
								   this->is_lazy_music_pending(club.room_bgm)))
	{
		return club.room_bgm;
	}
	return {};
}

std::string_view PackAssets::club_duel_bgm_stem(const world::ClubDef& club) const noexcept
{
	if (!club.duel_bgm.empty() && (this->music_by_stem_.find(club.duel_bgm).valid() ||
								   this->is_lazy_music_pending(club.duel_bgm)))
	{
		return club.duel_bgm;
	}
	return {};
}

std::string_view PackAssets::npc_duel_bgm_stem(const world::ClubDef& club,
											   const world::NpcDef& npc) const noexcept
{
	if (!npc.duel_bgm.empty() && (this->music_by_stem_.find(npc.duel_bgm).valid() ||
								  this->is_lazy_music_pending(npc.duel_bgm)))
	{
		return npc.duel_bgm;
	}
	return this->club_duel_bgm_stem(club);
}

std::string_view
PackAssets::rival_stage_duel_bgm_stem(const world::RivalStageDef& stage) const noexcept
{
	if (!stage.duel_bgm.empty() && (this->music_by_stem_.find(stage.duel_bgm).valid() ||
									this->is_lazy_music_pending(stage.duel_bgm)))
	{
		return stage.duel_bgm;
	}
	return {};
}

bool PackAssets::has_card_art(std::string_view art_key) const noexcept
{
	return this->card_art_frames_.find(art_key) != nullptr;
}

bool PackAssets::has_portrait(std::string_view portrait_key) const noexcept
{
	return this->portrait_frames_.find(portrait_key) != nullptr;
}

bool PackAssets::has_badge(std::string_view badge_key) const noexcept
{
	return this->badge_frames_.find(badge_key) != nullptr;
}

bool PackAssets::has_overworld_sprite(std::string_view sprite_key) const noexcept
{
	return this->overworld_frames_.find(sprite_key) != nullptr;
}

bool PackAssets::has_card_back(std::string_view back_key) const noexcept
{
	return this->card_back_frames_.find(back_key) != nullptr;
}

bool PackAssets::has_card_frame(std::string_view frame_key) const noexcept
{
	return this->card_frames_.find(frame_key) != nullptr;
}
} // namespace manaclub::game
