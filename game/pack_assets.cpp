#include "game/pack_assets.h"

#include "engine/assets/asset_manifest.h"
#include "engine/assets/json.h"
#include "engine/assets/resource_loader.h"
#include "engine/render/sprite_sheet.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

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

		bool sprite_sheet_files_exist(const std::string& art_dir, const std::string& stem) noexcept
		{
			if (!world::is_valid_slug(stem))
			{
				return false;
			}
			std::error_code ec;
			const bool has_png = std::filesystem::exists(join_path(art_dir, stem + ".png"), ec) && !ec;
			ec.clear();
			const bool has_json = std::filesystem::exists(join_path(art_dir, stem + ".json"), ec) && !ec;
			return has_png && has_json;
		}

		bool music_file_exists(const std::string& audio_dir, const std::string& stem) noexcept
		{
			if (!world::is_valid_slug(stem))
			{
				return false;
			}
			std::error_code ec;
			return std::filesystem::exists(join_path(audio_dir, stem + ".ogg"), ec) && !ec;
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
			const labrador::JsonDocument doc = labrador::read_json_file(json_path.c_str());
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

	void PackAssets::release_prior_resources(
		labrador::RenderResources* render_resources,
		labrador::AudioResources* audio_resources) noexcept
	{
		if (render_resources != nullptr)
		{
			for (const labrador::RenderResources::SpriteSheetHandle sheet :
				this->loaded_sprite_sheets_)
			{
				if (!sheet.valid())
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
				if (!texture.valid())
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
		this->loaded_sprite_sheets_.clear();
		this->loaded_textures_.clear();

		if (audio_resources != nullptr)
		{
			for (const labrador::AudioResources::MusicHandle music : this->loaded_music_)
			{
				if (!music.valid())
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
		this->loaded_music_.clear();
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

		this->clear_caches();
		this->release_prior_resources(app.render_resources(), app.audio_resources());

		const std::string art_dir = join_path(pack_dir, "art");
		const std::string audio_dir = join_path(pack_dir, "audio");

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
		const auto maybe_add_music = [&](const std::string& stem, bool require_exists)
		{
			if (stem.empty() || queued_music.contains(stem))
			{
				return;
			}
			if (require_exists && !music_file_exists(audio_dir, stem))
			{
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
		// warmed asynchronously by sw.js for offline lazy streaming.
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

		if (!manifest.entries.empty() && app.resource_loader() != nullptr)
		{
			try
			{
				app.resource_loader()->load_manifest(std::move(manifest));
			}
			catch (...)
			{
				record_loaded_resources(
					app.render_resources(),
					app.audio_resources(),
					queued_sheets,
					queued_music,
					this->loaded_sprite_sheets_,
					this->loaded_textures_,
					this->loaded_music_);
				throw;
			}
			record_loaded_resources(
				app.render_resources(),
				app.audio_resources(),
				queued_sheets,
				queued_music,
				this->loaded_sprite_sheets_,
				this->loaded_textures_,
				this->loaded_music_);
		}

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
					try_resolve_frame(pack.art_sheets.card_art, key, this->card_art_frames_);
				}
				this->card_art_frames_.finalize();
			}

			if (queued_sheets.contains(pack.art_sheets.portraits))
			{
				for (const world::ClubDef& club : pack.clubs)
				{
					for (const world::NpcDef& npc : club.npcs)
					{
						const std::string& key = !npc.portrait.empty() ? npc.portrait : npc.id;
						try_resolve_frame(pack.art_sheets.portraits, key, this->portrait_frames_);
					}
				}
				for (const world::RivalArcDef& arc : pack.rival_arcs)
				{
					const std::string& key = !arc.portrait.empty() ? arc.portrait : arc.id;
					try_resolve_frame(pack.art_sheets.portraits, key, this->portrait_frames_);
				}
				for (const world::CosmeticDef& cosmetic : pack.cosmetics)
				{
					if (cosmetic.kind == world::CosmeticKind::avatar && !cosmetic.art_key.empty())
					{
						try_resolve_frame(
							pack.art_sheets.portraits, cosmetic.art_key, this->portrait_frames_);
					}
				}
				this->portrait_frames_.finalize();
			}

			if (queued_sheets.contains(pack.art_sheets.badges))
			{
				for (const world::ClubDef& club : pack.clubs)
				{
					const std::string& key = !club.badge_art.empty() ? club.badge_art : club.id;
					try_resolve_frame(pack.art_sheets.badges, key, this->badge_frames_);
				}
				this->badge_frames_.finalize();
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
								pack.art_sheets.overworld, key, this->overworld_frames_);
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
					try_resolve_frame(pack.art_sheets.overworld, st, this->overworld_frames_);
				}
				for (const world::ClubDef& club : pack.clubs)
				{
					if (club.room.has_value())
					{
						try_resolve_frame(
							pack.art_sheets.overworld,
							club.room->floor_tile_key,
							this->overworld_frames_);
						try_resolve_frame(
							pack.art_sheets.overworld,
							club.room->table_tile_key,
							this->overworld_frames_);
					}
				}
				this->overworld_frames_.finalize();
			}

			if (queued_sheets.contains(pack.art_sheets.card_back))
			{
				const std::string json_path =
					join_path(art_dir, pack.art_sheets.card_back + ".json");
				for (const std::string& frame_name : collect_sprite_sheet_frame_names(json_path))
				{
					try_resolve_frame(
						pack.art_sheets.card_back, frame_name, this->card_back_frames_);
				}
				this->card_back_frames_.finalize();
			}

			if (queued_sheets.contains(pack.art_sheets.card_frames))
			{
				const std::string json_path =
					join_path(art_dir, pack.art_sheets.card_frames + ".json");
				for (const std::string& frame_name : collect_sprite_sheet_frame_names(json_path))
				{
					try_resolve_frame(
						pack.art_sheets.card_frames, frame_name, this->card_frames_);
				}
				this->card_frames_.finalize();
			}
		}

		const labrador::AudioResources* audio_resources = app.audio_resources();
		if (audio_resources != nullptr)
		{
			for (const std::string& stem : queued_music)
			{
				const labrador::AudioResources::MusicHandle handle =
					try_resolve_music(audio_resources, stem);
				this->music_by_stem_.emplace(stem, handle);
			}
			this->music_by_stem_.finalize();
		}

		this->club_bgm_ = this->music_by_stem_.find(pack.audio.club_bgm);
		this->duel_bgm_ = this->music_by_stem_.find(pack.audio.duel_bgm);
		this->boss_bgm_ = this->music_by_stem_.find(pack.audio.boss_bgm);
		this->cup_bgm_ = this->music_by_stem_.find(pack.audio.cup_bgm);
		this->puzzle_bgm_ = this->music_by_stem_.find(pack.audio.puzzle_bgm);
		this->victory_bgm_ = this->music_by_stem_.find(pack.audio.victory_bgm);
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
