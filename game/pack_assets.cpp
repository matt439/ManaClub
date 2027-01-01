#include "game/pack_assets.h"

#include "engine/assets/asset_manifest.h"
#include "engine/assets/resource_loader.h"
#include "engine/render/sprite_sheet.h"

#include <algorithm>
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

		void try_resolve_frame(
			const labrador::RenderResources& resources,
			const std::string& sheet_name,
			const std::string& frame_name,
			std::map<std::string, labrador::RenderResources::SheetFrame, std::less<>>& out)
		{
			if (sheet_name.empty() || frame_name.empty())
			{
				return;
			}
			try
			{
				const labrador::RenderResources::SheetFrame frame =
					resources.resolve_sheet_frame(sheet_name, frame_name);
				out.insert_or_assign(frame_name, frame);
			}
			catch (const std::out_of_range&)
			{
			}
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
		validate_asset_stem(manifest_path, "art_sheets.card_art", pack.art_sheets.card_art);
		validate_asset_stem(manifest_path, "art_sheets.portraits", pack.art_sheets.portraits);
		validate_asset_stem(manifest_path, "art_sheets.badges", pack.art_sheets.badges);
		validate_asset_stem(manifest_path, "art_sheets.overworld", pack.art_sheets.overworld);
		validate_asset_stem(manifest_path, "audio.club_bgm", pack.audio.club_bgm);
		validate_asset_stem(manifest_path, "audio.duel_bgm", pack.audio.duel_bgm);
		validate_asset_stem(manifest_path, "audio.boss_bgm", pack.audio.boss_bgm);
		validate_asset_stem(manifest_path, "audio.cup_bgm", pack.audio.cup_bgm);
		validate_asset_stem(manifest_path, "audio.puzzle_bgm", pack.audio.puzzle_bgm);
		validate_asset_stem(manifest_path, "audio.victory_bgm", pack.audio.victory_bgm);

		this->card_art_frames_.clear();
		this->portrait_frames_.clear();
		this->badge_frames_.clear();
		this->overworld_frames_.clear();
		this->club_bgm_ = {};
		this->duel_bgm_ = {};
		this->boss_bgm_ = {};
		this->cup_bgm_ = {};
		this->puzzle_bgm_ = {};
		this->victory_bgm_ = {};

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
		maybe_add_music(pack.audio.duel_bgm, false);
		maybe_add_music(pack.audio.boss_bgm, true);
		maybe_add_music(pack.audio.cup_bgm, true);
		maybe_add_music(pack.audio.puzzle_bgm, true);
		maybe_add_music(pack.audio.victory_bgm, true);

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
		if (render_resources != nullptr)
		{
			if (queued_sheets.contains(pack.art_sheets.card_art))
			{
				for (const rules::CardDef& card : pack.cards)
				{
					const std::string& key = !card.art.empty() ? card.art : card.id;
					try_resolve_frame(*render_resources, pack.art_sheets.card_art, key,
						this->card_art_frames_);
				}
			}

			if (queued_sheets.contains(pack.art_sheets.portraits))
			{
				for (const world::ClubDef& club : pack.clubs)
				{
					for (const world::NpcDef& npc : club.npcs)
					{
						const std::string& key = !npc.portrait.empty() ? npc.portrait : npc.id;
						try_resolve_frame(*render_resources, pack.art_sheets.portraits, key,
							this->portrait_frames_);
					}
				}
			}

			if (queued_sheets.contains(pack.art_sheets.badges))
			{
				for (const world::ClubDef& club : pack.clubs)
				{
					const std::string& key = !club.badge_art.empty() ? club.badge_art : club.id;
					try_resolve_frame(*render_resources, pack.art_sheets.badges, key,
						this->badge_frames_);
				}
			}

			if (queued_sheets.contains(pack.art_sheets.overworld))
			{
				constexpr const char* archetypes[] = {
					"player", "npc_member", "npc_leader", "npc_champion"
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
							try_resolve_frame(*render_resources, pack.art_sheets.overworld, key,
								this->overworld_frames_);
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
					try_resolve_frame(*render_resources, pack.art_sheets.overworld, st,
						this->overworld_frames_);
				}
			}
		}

		const labrador::AudioResources* audio_resources = app.audio_resources();
		auto resolve_queued_music = [&](const std::string& stem) noexcept
			-> labrador::AudioResources::MusicHandle
		{
			if (!queued_music.contains(stem))
			{
				return {};
			}
			return try_resolve_music(audio_resources, stem);
		};
		this->club_bgm_ = resolve_queued_music(pack.audio.club_bgm);
		this->duel_bgm_ = resolve_queued_music(pack.audio.duel_bgm);
		this->boss_bgm_ = resolve_queued_music(pack.audio.boss_bgm);
		this->cup_bgm_ = resolve_queued_music(pack.audio.cup_bgm);
		this->puzzle_bgm_ = resolve_queued_music(pack.audio.puzzle_bgm);
		this->victory_bgm_ = resolve_queued_music(pack.audio.victory_bgm);
	}

	bool PackAssets::draw_frame(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		const FrameMap& frames,
		std::string_view key,
		const labrador::RectangleF& dst)
	{
		if (key.empty())
		{
			return false;
		}
		const auto it = frames.find(key);
		if (it == frames.end() || !it->second.sheet().valid() || !it->second.frame().valid())
		{
			return false;
		}
		try
		{
			const labrador::SpriteSheet* sheet = resources.sprite_sheet(it->second.sheet());
			if (sheet == nullptr)
			{
				return false;
			}
			sheet->draw(list, it->second.frame(), dst);
			return true;
		}
		catch (const std::out_of_range&)
		{
			return false;
		}
	}

	bool PackAssets::draw_card_art(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		std::string_view art_key,
		const labrador::RectangleF& dst) const
	{
		return draw_frame(list, resources, this->card_art_frames_, art_key, dst);
	}

	bool PackAssets::draw_portrait(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		std::string_view portrait_key,
		const labrador::RectangleF& dst) const
	{
		return draw_frame(list, resources, this->portrait_frames_, portrait_key, dst);
	}

	bool PackAssets::draw_badge(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		std::string_view badge_key,
		const labrador::RectangleF& dst) const
	{
		return draw_frame(list, resources, this->badge_frames_, badge_key, dst);
	}

	bool PackAssets::draw_overworld_sprite(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		std::string_view sprite_key,
		const labrador::RectangleF& dst) const
	{
		return draw_frame(list, resources, this->overworld_frames_, sprite_key, dst);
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

	bool PackAssets::has_card_art(std::string_view art_key) const noexcept
	{
		return !art_key.empty() && this->card_art_frames_.find(art_key) != this->card_art_frames_.end();
	}

	bool PackAssets::has_portrait(std::string_view portrait_key) const noexcept
	{
		return !portrait_key.empty() &&
			this->portrait_frames_.find(portrait_key) != this->portrait_frames_.end();
	}

	bool PackAssets::has_badge(std::string_view badge_key) const noexcept
	{
		return !badge_key.empty() && this->badge_frames_.find(badge_key) != this->badge_frames_.end();
	}

	bool PackAssets::has_overworld_sprite(std::string_view sprite_key) const noexcept
	{
		return !sprite_key.empty() &&
			this->overworld_frames_.find(sprite_key) != this->overworld_frames_.end();
	}
}
