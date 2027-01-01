#include "game/pack_assets.h"

#include "engine/assets/asset_manifest.h"
#include "engine/assets/json.h"
#include "engine/assets/resource_loader.h"
#include "engine/core/file_path.h"
#include "engine/render/sprite_sheet.h"
#include "game/json_codec.h"
#include "game/pack_loader.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#if defined(__EMSCRIPTEN__)
#include <emscripten/em_js.h>

EM_JS(void, manaclub_fetch_lazy_bgm, (const char* url_c, const char* memfs_path_c, const char* stem_c), {
	const url = UTF8ToString(url_c);
	const memfsPath = UTF8ToString(memfs_path_c);
	const stem = UTF8ToString(stem_c);
	if (!Module.__mcReadyBgm) Module.__mcReadyBgm = [];
	if (!Module.__mcFailedBgm) Module.__mcFailedBgm = [];
	if (typeof fetch !== "function" || typeof FS === "undefined") {
		Module.__mcFailedBgm.push(stem);
		return;
	}
	fetch(url, { cache: "default" })
		.then((resp) => {
			if (!resp || !resp.ok) {
				throw new Error("HTTP " + (resp ? resp.status : 0));
			}
			return resp.arrayBuffer();
		})
		.then((buf) => {
			const bytes = new Uint8Array(buf);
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
			Module.__mcReadyBgm.push(stem);
		})
		.catch(() => {
			Module.__mcFailedBgm.push(stem);
		});
});

EM_JS(int, manaclub_pop_lazy_bgm_result, (char* out_buf, int buf_len, int* out_ok), {
	if (!Module.__mcReadyBgm) Module.__mcReadyBgm = [];
	if (!Module.__mcFailedBgm) Module.__mcFailedBgm = [];
	let stem = null;
	let ok = 0;
	if (Module.__mcReadyBgm.length > 0) {
		stem = Module.__mcReadyBgm.shift();
		ok = 1;
	} else if (Module.__mcFailedBgm.length > 0) {
		stem = Module.__mcFailedBgm.shift();
		ok = 0;
	} else {
		return 0;
	}
	if (out_ok) setValue(out_ok, ok, "i32");
	stringToUTF8(String(stem), out_buf, buf_len);
	return 1;
});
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

		void validate_asset_stem(
			const std::string& manifest_path,
			std::string_view field,
			std::string_view stem)
		{
			if (!stem.empty() && !world::is_valid_slug(stem))
			{
				throw std::runtime_error(
					"Invalid asset stem in '" + manifest_path + "' field '" +
					std::string(field) + "': '" + std::string(stem) +
					"' (must be a valid ASCII slug matching [a-z0-9_-]+, 1.." +
					std::to_string(world::max_slug_length) + " chars).");
			}
		}

		std::filesystem::path resolve_canonical_like(const std::filesystem::path& path) noexcept
		{
			std::error_code ec;
			const std::filesystem::path canon = std::filesystem::canonical(path, ec);
			if (!ec && !canon.empty())
			{
				return canon;
			}
			ec.clear();
			const std::filesystem::path weak = std::filesystem::weakly_canonical(path, ec);
			if (!ec && !weak.empty())
			{
				return weak;
			}
			ec.clear();
			const std::filesystem::path abs = std::filesystem::absolute(path, ec);
			if (!ec && !abs.empty())
			{
				return abs.lexically_normal();
			}
			return path.lexically_normal();
		}

		bool is_path_contained(
			const std::filesystem::path& root,
			const std::filesystem::path& candidate) noexcept
		{
			const std::filesystem::path root_norm = resolve_canonical_like(root);
			const std::filesystem::path cand_norm = resolve_canonical_like(candidate);
			auto r_it = root_norm.begin();
			auto c_it = cand_norm.begin();
			for (; r_it != root_norm.end(); ++r_it)
			{
				if (r_it->empty())
				{
					continue;
				}
				if (c_it == cand_norm.end() || *c_it != *r_it)
				{
					return false;
				}
				++c_it;
			}
			while (c_it != cand_norm.end() && c_it->empty())
			{
				++c_it;
			}
			return c_it != cand_norm.end();
		}

		bool is_contained_regular_file(
			const std::filesystem::path& root_dir,
			const std::filesystem::path& file_path) noexcept
		{
			if (codec::is_symlink_entry(root_dir) || codec::is_symlink_entry(file_path))
			{
				return false;
			}
			if (!is_path_contained(root_dir, file_path))
			{
				return false;
			}
			std::error_code ec;
			const std::filesystem::file_status st = std::filesystem::symlink_status(file_path, ec);
			return !ec && st.type() == std::filesystem::file_type::regular;
		}

		bool sprite_sheet_files_exist(const std::string& art_dir, const std::string& stem) noexcept
		{
			if (!world::is_valid_slug(stem))
			{
				return false;
			}
			const std::filesystem::path root = labrador::path_from_utf8(art_dir);
			const std::filesystem::path png = labrador::path_from_utf8(join_path(art_dir, stem + ".png"));
			const std::filesystem::path json = labrador::path_from_utf8(join_path(art_dir, stem + ".json"));
			return is_contained_regular_file(root, png) && is_contained_regular_file(root, json);
		}

		bool music_file_exists(const std::string& audio_dir, const std::string& stem) noexcept
		{
			if (!world::is_valid_slug(stem))
			{
				return false;
			}
			const std::filesystem::path root = labrador::path_from_utf8(audio_dir);
			const std::filesystem::path ogg = labrador::path_from_utf8(join_path(audio_dir, stem + ".ogg"));
			return is_contained_regular_file(root, ogg);
		}

		template <typename Handle>
		void push_unique(std::vector<Handle>& handles, Handle handle)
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

		void record_loaded_resources(
			const labrador::RenderResources* render_resources,
			const labrador::AudioResources* audio_resources,
			const std::set<std::string>& sheet_stems,
			const std::set<std::string>& music_stems,
			std::vector<labrador::RenderResources::SpriteSheetHandle>& loaded_sheets,
			std::vector<labrador::TextureHandle>& loaded_textures,
			std::vector<labrador::AudioResources::MusicHandle>& loaded_music)
		{
			if (render_resources != nullptr)
			{
				for (const std::string& stem : sheet_stems)
				{
					try
					{
						const labrador::TextureHandle texture =
							render_resources->resolve_texture(stem);
						static_cast<void>(render_resources->texture_size(texture));
						push_unique(loaded_textures, texture);
					}
					catch (const std::out_of_range&)
					{
					}
					try
					{
						const labrador::RenderResources::SpriteSheetHandle sheet_handle =
							render_resources->resolve_sprite_sheet(stem);
						const labrador::SpriteSheet* sheet =
							render_resources->sprite_sheet(sheet_handle);
						if (sheet != nullptr)
						{
							push_unique(loaded_sheets, sheet_handle);
							push_unique(loaded_textures, sheet->texture());
						}
					}
					catch (const std::out_of_range&)
					{
					}
				}
			}

			if (audio_resources != nullptr)
			{
				for (const std::string& stem : music_stems)
				{
					try
					{
						const labrador::AudioResources::MusicHandle music_handle =
							audio_resources->resolve_music(stem);
						if (audio_resources->music(music_handle) != nullptr)
						{
							push_unique(loaded_music, music_handle);
						}
					}
					catch (const std::out_of_range&)
					{
					}
				}
			}
		}

		std::vector<std::string> collect_sprite_sheet_frame_names(const std::string& json_path)
		{
			const labrador::JsonDocument doc = codec::read_json_file_bounded(
				json_path, max_pack_json_bytes, max_json_nesting_depth, true);
			const labrador::JsonValue root = doc.root();
			constexpr std::array<std::string_view, 2> root_keys = {
				"sprite_frames", "animation_strips"
			};
			root.reject_unknown_keys(root_keys);

			const labrador::JsonValue frames = root.array("sprite_frames");
			std::vector<std::string> names;
			names.reserve(frames.size());
			constexpr std::array<std::string_view, 5> frame_keys = {
				"name", "position", "size", "origin", "rotated"
			};
			for (std::size_t i = 0; i < frames.size(); ++i)
			{
				const labrador::JsonValue frame = frames.at(i);
				frame.reject_unknown_keys(frame_keys);
				const std::string name = frame.identifier("name");
				if (!name.empty())
				{
					names.push_back(name);
				}
			}
			return names;
		}

		labrador::AudioResources::MusicHandle try_resolve_music(
			const labrador::AudioResources* audio_resources,
			const std::string& stem) noexcept
		{
			if (audio_resources == nullptr || stem.empty())
			{
				return {};
			}
			try
			{
				return audio_resources->resolve_music(stem);
			}
			catch (const std::out_of_range&)
			{
				return {};
			}
		}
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
		this->entries_.push_back(Entry{ std::move(key), frame });
	}

	void PackAssets::FlatFrameCache::finalize()
	{
		std::stable_sort(
			this->entries_.begin(),
			this->entries_.end(),
			[](const Entry& a, const Entry& b) noexcept
			{
				return a.key < b.key;
			});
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

	const PackAssets::CachedFrame* PackAssets::FlatFrameCache::find(
		std::string_view key) const noexcept
	{
		if (key.empty() || this->entries_.empty())
		{
			return nullptr;
		}
		const auto it = std::lower_bound(
			this->entries_.begin(),
			this->entries_.end(),
			key,
			[](const Entry& entry, std::string_view target) noexcept
			{
				return entry.key < target;
			});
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

	void PackAssets::FlatMusicCache::emplace(
		std::string stem,
		labrador::AudioResources::MusicHandle handle)
	{
		if (stem.empty() || !handle.valid())
		{
			return;
		}
		this->entries_.push_back(Entry{ std::move(stem), handle });
	}

	void PackAssets::FlatMusicCache::finalize()
	{
		std::stable_sort(
			this->entries_.begin(),
			this->entries_.end(),
			[](const Entry& a, const Entry& b) noexcept
			{
				return a.stem < b.stem;
			});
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

	labrador::AudioResources::MusicHandle PackAssets::FlatMusicCache::find(
		std::string_view stem) const noexcept
	{
		if (stem.empty() || this->entries_.empty())
		{
			return {};
		}
		const auto it = std::lower_bound(
			this->entries_.begin(),
			this->entries_.end(),
			stem,
			[](const Entry& entry, std::string_view target) noexcept
			{
				return entry.stem < target;
			});
		if (it == this->entries_.end() || it->stem != stem)
		{
			return {};
		}
		return it->handle;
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
	}

	void PackAssets::release_unused_resources(
		labrador::RenderResources* render_resources,
		labrador::AudioResources* audio_resources,
		const std::vector<labrador::RenderResources::SpriteSheetHandle>& keep_sheets,
		const std::vector<labrador::TextureHandle>& keep_textures,
		const std::vector<labrador::AudioResources::MusicHandle>& keep_music) noexcept
	{
		auto contains_handle = [](const auto& vec, auto h) noexcept
		{
			return std::find(vec.begin(), vec.end(), h) != vec.end();
		};

		if (render_resources != nullptr)
		{
			for (const labrador::RenderResources::SpriteSheetHandle sheet :
				this->loaded_sprite_sheets_)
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

	void PackAssets::register_loaded_music_handle(
		const std::string& stem,
		labrador::AudioResources::MusicHandle handle)
	{
		if (!handle.valid())
		{
			return;
		}
		push_unique(this->loaded_music_, handle);
		this->music_by_stem_.emplace(stem, handle);
		this->music_by_stem_.finalize();
		if (stem == this->club_bgm_stem_) this->club_bgm_ = handle;
		if (stem == this->duel_bgm_stem_) this->duel_bgm_ = handle;
		if (stem == this->boss_bgm_stem_) this->boss_bgm_ = handle;
		if (stem == this->cup_bgm_stem_) this->cup_bgm_ = handle;
		if (stem == this->puzzle_bgm_stem_) this->puzzle_bgm_ = handle;
		if (stem == this->victory_bgm_stem_) this->victory_bgm_ = handle;
	}

	bool PackAssets::poll_lazy_audio(
		labrador::Application& app,
		BgmTrack desired_track)
	{
#if defined(__EMSCRIPTEN__)
		const auto stem_for_track = [this](BgmTrack track) -> const std::string&
		{
			switch (track)
			{
			case BgmTrack::duel: return this->duel_bgm_stem_;
			case BgmTrack::boss: return this->boss_bgm_stem_;
			case BgmTrack::cup: return this->cup_bgm_stem_;
			case BgmTrack::puzzle: return this->puzzle_bgm_stem_;
			case BgmTrack::victory: return this->victory_bgm_stem_;
			case BgmTrack::club: return this->club_bgm_stem_;
			case BgmTrack::none:
			default: return this->duel_bgm_stem_;
			}
		};

		if (desired_track != BgmTrack::none)
		{
			const std::string& wanted = stem_for_track(desired_track);
			if (!wanted.empty() &&
				world::is_valid_slug(wanted) &&
				this->pending_lazy_stems_.contains(wanted) &&
				!this->inflight_lazy_stems_.contains(wanted) &&
				!this->failed_lazy_stems_.contains(wanted))
			{
				const std::string url = "./" + wanted + ".ogg";
				const std::string dst = join_path(this->audio_dir_, wanted + ".ogg");
				this->inflight_lazy_stems_.insert(wanted);
				manaclub_fetch_lazy_bgm(url.c_str(), dst.c_str(), wanted.c_str());
			}
		}

		bool updated = false;
		char stem_buf[128]{};
		int ok = 0;
		while (manaclub_pop_lazy_bgm_result(stem_buf, static_cast<int>(sizeof(stem_buf)), &ok) != 0)
		{
			const std::string stem(stem_buf);
			this->inflight_lazy_stems_.erase(stem);
			this->pending_lazy_stems_.erase(stem);
			if (ok == 0 || !world::is_valid_slug(stem) ||
				!music_file_exists(this->audio_dir_, stem) ||
				app.resource_loader() == nullptr ||
				app.audio_resources() == nullptr)
			{
				this->failed_lazy_stems_.insert(stem);
				continue;
			}
			try
			{
				labrador::AssetManifest lazy_manifest;
				lazy_manifest.source_path = this->audio_dir_;
				lazy_manifest.entries.push_back(labrador::AssetEntry{
					"music",
					this->audio_dir_,
					stem,
					true,
				});
				app.resource_loader()->load_manifest(std::move(lazy_manifest));
				const labrador::AudioResources::MusicHandle handle =
					try_resolve_music(app.audio_resources(), stem);
				if (handle.valid())
				{
					this->register_loaded_music_handle(stem, handle);
					updated = true;
				}
				else
				{
					this->failed_lazy_stems_.insert(stem);
				}
			}
			catch (...)
			{
				this->failed_lazy_stems_.insert(stem);
			}
		}
		return updated;
#else
		static_cast<void>(app);
		static_cast<void>(desired_track);
		return false;
#endif
	}

	void PackAssets::load(
		labrador::Application& app,
		const std::string& pack_dir,
		const world::PackData& pack)
	{
		const std::string manifest_path = join_path(pack_dir, "pack.json");
		const std::string clubs_path = join_path(pack_dir, "clubs.json");
		const std::string rivals_path = join_path(pack_dir, "rivals.json");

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

		for (const world::ClubDef& club : pack.clubs)
		{
			validate_asset_stem(clubs_path, "clubs[" + club.id + "].room_bgm", club.room_bgm);
			validate_asset_stem(clubs_path, "clubs[" + club.id + "].duel_bgm", club.duel_bgm);
			if (club.room.has_value())
			{
				validate_asset_stem(
					clubs_path,
					"clubs[" + club.id + "].room.floor_tile_key",
					club.room->floor_tile_key);
				validate_asset_stem(
					clubs_path,
					"clubs[" + club.id + "].room.table_tile_key",
					club.room->table_tile_key);
			}
			for (const world::NpcDef& npc : club.npcs)
			{
				validate_asset_stem(
					clubs_path,
					"clubs[" + club.id + "].npcs[" + npc.id + "].duel_bgm",
					npc.duel_bgm);
			}
		}
		for (const world::RivalArcDef& arc : pack.rival_arcs)
		{
			for (const world::RivalStageDef& stage : arc.stages)
			{
				validate_asset_stem(
					rivals_path,
					"rivals[" + arc.id + "].stages[" + stage.id + "].duel_bgm",
					stage.duel_bgm);
			}
		}

		const std::string art_dir = join_path(pack_dir, "art");
		const std::string audio_dir = join_path(pack_dir, "audio");
		const std::filesystem::path pack_root = labrador::path_from_utf8(pack_dir);
		const std::filesystem::path art_root = labrador::path_from_utf8(art_dir);
		const std::filesystem::path audio_root = labrador::path_from_utf8(audio_dir);
		if (codec::is_symlink_entry(art_root) ||
			(std::filesystem::exists(art_root) && !is_path_contained(pack_root, art_root)))
		{
			throw std::runtime_error("Pack art directory escapes pack root or is a symlink: '" + art_dir + "'");
		}
		if (codec::is_symlink_entry(audio_root) ||
			(std::filesystem::exists(audio_root) && !is_path_contained(pack_root, audio_root)))
		{
			throw std::runtime_error("Pack audio directory escapes pack root or is a symlink: '" + audio_dir + "'");
		}

		// Pre-validate optional frame metadata JSONs before mutating any active resources.
		std::vector<std::string> card_back_frame_names;
		std::vector<std::string> card_frame_names;
		if (!pack.art_sheets.card_back.empty() &&
			sprite_sheet_files_exist(art_dir, pack.art_sheets.card_back))
		{
			card_back_frame_names = collect_sprite_sheet_frame_names(
				join_path(art_dir, pack.art_sheets.card_back + ".json"));
		}
		if (!pack.art_sheets.card_frames.empty() &&
			sprite_sheet_files_exist(art_dir, pack.art_sheets.card_frames))
		{
			card_frame_names = collect_sprite_sheet_frame_names(
				join_path(art_dir, pack.art_sheets.card_frames + ".json"));
		}

		labrador::AssetManifest manifest;
		manifest.source_path = manifest_path;

		std::set<std::string> queued_sheets;
		const auto maybe_add_sheet = [&](const std::string& stem)
		{
			if (stem.empty() || queued_sheets.contains(stem))
			{
				return;
			}
			if (sprite_sheet_files_exist(art_dir, stem))
			{
				manifest.entries.push_back(labrador::AssetEntry{
					"sprite_sheet",
					art_dir,
					stem,
					false,
				});
				queued_sheets.insert(stem);
			}
		};

		maybe_add_sheet(pack.art_sheets.card_art);
		maybe_add_sheet(pack.art_sheets.portraits);
		maybe_add_sheet(pack.art_sheets.badges);
		maybe_add_sheet(pack.art_sheets.overworld);
		maybe_add_sheet(pack.art_sheets.card_back);
		maybe_add_sheet(pack.art_sheets.card_frames);

		std::set<std::string> queued_music;
		std::set<std::string> next_pending_lazy_stems;
		const auto maybe_add_music = [&](const std::string& stem, bool require_exists)
		{
			if (stem.empty() || queued_music.contains(stem))
			{
				return;
			}
			if (require_exists && !music_file_exists(audio_dir, stem))
			{
#if defined(__EMSCRIPTEN__)
				if (world::is_valid_slug(stem))
				{
					next_pending_lazy_stems.insert(stem);
				}
#endif
				return;
			}
			manifest.entries.push_back(labrador::AssetEntry{
				"music",
				audio_dir,
				stem,
				true,
			});
			queued_music.insert(stem);
		};

		maybe_add_music(pack.audio.club_bgm, false);
#if defined(__EMSCRIPTEN__)
		// Mode-specific BGMs are split out of ManaClub.data on web builds and
		// fetched on demand from HTTP / sw.js Cache Storage into MEMFS.
		maybe_add_music(pack.audio.duel_bgm, true);
#else
		maybe_add_music(pack.audio.duel_bgm, false);
#endif
		maybe_add_music(pack.audio.boss_bgm, true);
		maybe_add_music(pack.audio.cup_bgm, true);
		maybe_add_music(pack.audio.puzzle_bgm, true);
		maybe_add_music(pack.audio.victory_bgm, true);

		for (const world::ClubDef& club : pack.clubs)
		{
			maybe_add_music(club.room_bgm, true);
			maybe_add_music(club.duel_bgm, true);
			for (const world::NpcDef& npc : club.npcs)
			{
				maybe_add_music(npc.duel_bgm, true);
			}
		}
		for (const world::RivalArcDef& arc : pack.rival_arcs)
		{
			for (const world::RivalStageDef& stage : arc.stages)
			{
				maybe_add_music(stage.duel_bgm, true);
			}
		}

		// Stage into temporary handle/cache tables so active state survives load errors.
		std::vector<labrador::RenderResources::SpriteSheetHandle> next_sheets;
		std::vector<labrador::TextureHandle> next_textures;
		std::vector<labrador::AudioResources::MusicHandle> next_music;
		if (!manifest.entries.empty() && app.resource_loader() != nullptr)
		{
			app.resource_loader()->load_manifest(std::move(manifest));
			record_loaded_resources(
				app.render_resources(),
				app.audio_resources(),
				queued_sheets,
				queued_music,
				next_sheets,
				next_textures,
				next_music);
		}

		FlatFrameCache next_card_art;
		FlatFrameCache next_portraits;
		FlatFrameCache next_badges;
		FlatFrameCache next_overworld;
		FlatFrameCache next_card_backs;
		FlatFrameCache next_card_frames;
		FlatMusicCache next_music_by_stem;

		const labrador::RenderResources* render_resources = app.render_resources();
		const auto try_resolve_frame = [&](
			const std::string& sheet_name,
			const std::string& frame_name,
			FlatFrameCache& out)
		{
			if (render_resources == nullptr || sheet_name.empty() || frame_name.empty())
			{
				return;
			}
			try
			{
				const labrador::RenderResources::SheetFrame resolved =
					render_resources->resolve_sheet_frame(sheet_name, frame_name);
				const labrador::SpriteSheet* sheet =
					render_resources->sprite_sheet(resolved.sheet());
				if (sheet == nullptr)
				{
					return;
				}
				const labrador::TextureHandle texture = sheet->texture();
				if (!texture.valid())
				{
					return;
				}
				const labrador::SpriteFrame& sprite_frame =
					sheet->sprite_frame(resolved.frame());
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
						try_resolve_frame(
							pack.art_sheets.portraits, cosmetic.art_key, next_portraits);
					}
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
				next_badges.finalize();
			}

			if (queued_sheets.contains(pack.art_sheets.overworld))
			{
				constexpr const char* archetypes[] = {
					"player", "npc_member", "npc_leader", "npc_champion", "npc_rival"
				};
				constexpr const char* dirs[] = { "down", "up", "left", "right" };
				for (const char* arch : archetypes)
				{
					for (const char* dir : dirs)
					{
						for (int step = 0; step < 2; ++step)
						{
							const std::string key =
								std::string(arch) + "_" + dir + "_" + std::to_string(step);
							try_resolve_frame(
								pack.art_sheets.overworld, key, next_overworld);
						}
					}
				}
				constexpr const char* stations[] = {
					"station_shop", "station_deck", "station_tournament",
					"station_trophy", "station_directory", "station_limited",
					"station_puzzles", "station_bounties", "station_skirmish"
				};
				for (const char* st : stations)
				{
					try_resolve_frame(pack.art_sheets.overworld, st, next_overworld);
				}
				for (const world::ClubDef& club : pack.clubs)
				{
					if (club.room.has_value())
					{
						try_resolve_frame(
							pack.art_sheets.overworld,
							club.room->floor_tile_key,
							next_overworld);
						try_resolve_frame(
							pack.art_sheets.overworld,
							club.room->table_tile_key,
							next_overworld);
					}
				}
				next_overworld.finalize();
			}

			if (queued_sheets.contains(pack.art_sheets.card_back))
			{
				for (const std::string& frame_name : card_back_frame_names)
				{
					try_resolve_frame(
						pack.art_sheets.card_back, frame_name, next_card_backs);
				}
				next_card_backs.finalize();
			}

			if (queued_sheets.contains(pack.art_sheets.card_frames))
			{
				for (const std::string& frame_name : card_frame_names)
				{
					try_resolve_frame(
						pack.art_sheets.card_frames, frame_name, next_card_frames);
				}
				next_card_frames.finalize();
			}
		}

		const labrador::AudioResources* audio_resources = app.audio_resources();
		if (audio_resources != nullptr)
		{
			for (const std::string& stem : queued_music)
			{
				const labrador::AudioResources::MusicHandle handle =
					try_resolve_music(audio_resources, stem);
				next_music_by_stem.emplace(stem, handle);
			}
			next_music_by_stem.finalize();
		}

		// Commit transaction: release only obsolete handles and swap in staged state.
		this->release_unused_resources(
			app.render_resources(),
			app.audio_resources(),
			next_sheets,
			next_textures,
			next_music);
		this->loaded_sprite_sheets_ = std::move(next_sheets);
		this->loaded_textures_ = std::move(next_textures);
		this->loaded_music_ = std::move(next_music);
		this->card_art_frames_ = std::move(next_card_art);
		this->portrait_frames_ = std::move(next_portraits);
		this->badge_frames_ = std::move(next_badges);
		this->overworld_frames_ = std::move(next_overworld);
		this->card_back_frames_ = std::move(next_card_backs);
		this->card_frames_ = std::move(next_card_frames);
		this->music_by_stem_ = std::move(next_music_by_stem);
		this->audio_dir_ = audio_dir;
		this->club_bgm_stem_ = pack.audio.club_bgm;
		this->duel_bgm_stem_ = pack.audio.duel_bgm;
		this->boss_bgm_stem_ = pack.audio.boss_bgm;
		this->cup_bgm_stem_ = pack.audio.cup_bgm;
		this->puzzle_bgm_stem_ = pack.audio.puzzle_bgm;
		this->victory_bgm_stem_ = pack.audio.victory_bgm;
		this->pending_lazy_stems_ = std::move(next_pending_lazy_stems);
		this->inflight_lazy_stems_.clear();
		this->failed_lazy_stems_.clear();

		this->club_bgm_ = this->music_by_stem_.find(this->club_bgm_stem_);
		this->duel_bgm_ = this->music_by_stem_.find(this->duel_bgm_stem_);
		this->boss_bgm_ = this->music_by_stem_.find(this->boss_bgm_stem_);
		this->cup_bgm_ = this->music_by_stem_.find(this->cup_bgm_stem_);
		this->puzzle_bgm_ = this->music_by_stem_.find(this->puzzle_bgm_stem_);
		this->victory_bgm_ = this->music_by_stem_.find(this->victory_bgm_stem_);
	}

	bool PackAssets::draw_cached_frame(
		labrador::DrawList& list,
		const CachedFrame& frame,
		const labrador::RectangleF& dst,
		const labrador::Colour& tint,
		float rotation,
		const labrador::Vector2F& origin,
		labrador::SpriteFlip flip)
	{
		if (!frame.valid())
		{
			return false;
		}
		list.draw_sprite(
			frame.texture,
			frame.source,
			dst,
			tint,
			rotation,
			frame.origin + origin,
			flip);
		return true;
	}

	bool PackAssets::draw_frame(
		labrador::DrawList& list,
		const FlatFrameCache& frames,
		std::string_view key,
		const labrador::RectangleF& dst)
	{
		const CachedFrame* entry = frames.find(key);
		if (entry == nullptr || !entry->valid())
		{
			return false;
		}
		return draw_cached_frame(list, *entry, dst);
	}

	bool PackAssets::draw_card_art(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		std::string_view art_key,
		const labrador::RectangleF& dst) const
	{
		static_cast<void>(resources);
		return draw_frame(list, this->card_art_frames_, art_key, dst);
	}

	bool PackAssets::draw_portrait(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		std::string_view portrait_key,
		const labrador::RectangleF& dst) const
	{
		static_cast<void>(resources);
		return draw_frame(list, this->portrait_frames_, portrait_key, dst);
	}

	bool PackAssets::draw_badge(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		std::string_view badge_key,
		const labrador::RectangleF& dst) const
	{
		static_cast<void>(resources);
		return draw_frame(list, this->badge_frames_, badge_key, dst);
	}

	bool PackAssets::draw_overworld_sprite(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		std::string_view sprite_key,
		const labrador::RectangleF& dst) const
	{
		static_cast<void>(resources);
		return draw_frame(list, this->overworld_frames_, sprite_key, dst);
	}

	bool PackAssets::draw_card_back(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		std::string_view back_key,
		const labrador::RectangleF& dst) const
	{
		static_cast<void>(resources);
		const std::string_view resolved_key = back_key.empty() ? std::string_view("default") : back_key;
		return draw_frame(list, this->card_back_frames_, resolved_key, dst);
	}

	bool PackAssets::draw_card_frame(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		std::string_view frame_key,
		const labrador::RectangleF& dst) const
	{
		static_cast<void>(resources);
		return draw_frame(list, this->card_frames_, frame_key, dst);
	}

	const PackAssets::CachedFrame* PackAssets::find_card_art(std::string_view art_key) const noexcept
	{
		return this->card_art_frames_.find(art_key);
	}

	const PackAssets::CachedFrame* PackAssets::find_portrait(std::string_view portrait_key) const noexcept
	{
		return this->portrait_frames_.find(portrait_key);
	}

	const PackAssets::CachedFrame* PackAssets::find_badge(std::string_view badge_key) const noexcept
	{
		return this->badge_frames_.find(badge_key);
	}

	const PackAssets::CachedFrame* PackAssets::find_overworld_sprite(std::string_view sprite_key) const noexcept
	{
		return this->overworld_frames_.find(sprite_key);
	}

	const PackAssets::CachedFrame* PackAssets::find_card_back(std::string_view back_key) const noexcept
	{
		return this->card_back_frames_.find(back_key);
	}

	const PackAssets::CachedFrame* PackAssets::find_card_frame(std::string_view frame_key) const noexcept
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

	labrador::AudioResources::MusicHandle PackAssets::music_for_stem(
		std::string_view stem) const noexcept
	{
		return this->music_by_stem_.find(stem);
	}

	labrador::AudioResources::MusicHandle PackAssets::club_room_bgm(
		const world::ClubDef& club) const noexcept
	{
		const labrador::AudioResources::MusicHandle custom =
			this->music_by_stem_.find(club.room_bgm);
		return custom.valid() ? custom : this->club_bgm_;
	}

	labrador::AudioResources::MusicHandle PackAssets::club_duel_bgm(
		const world::ClubDef& club) const noexcept
	{
		const labrador::AudioResources::MusicHandle custom =
			this->music_by_stem_.find(club.duel_bgm);
		return custom.valid() ? custom : this->duel_bgm_;
	}

	labrador::AudioResources::MusicHandle PackAssets::npc_duel_bgm(
		const world::ClubDef& club,
		const world::NpcDef& npc) const noexcept
	{
		const labrador::AudioResources::MusicHandle npc_custom =
			this->music_by_stem_.find(npc.duel_bgm);
		if (npc_custom.valid())
		{
			return npc_custom;
		}
		const labrador::AudioResources::MusicHandle club_custom =
			this->music_by_stem_.find(club.duel_bgm);
		if (club_custom.valid())
		{
			return club_custom;
		}
		const bool is_boss =
			npc.role == world::NpcRole::leader || npc.role == world::NpcRole::champion;
		if (is_boss && this->boss_bgm_.valid())
		{
			return this->boss_bgm_;
		}
		return this->duel_bgm_;
	}

	labrador::AudioResources::MusicHandle PackAssets::rival_stage_duel_bgm(
		const world::RivalStageDef& stage) const noexcept
	{
		const labrador::AudioResources::MusicHandle custom =
			this->music_by_stem_.find(stage.duel_bgm);
		return custom.valid() ? custom : this->duel_bgm_;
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
}
