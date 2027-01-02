#pragma once

#include "engine/app/application.h"
#include "engine/audio/audio_resources.h"
#include "engine/math/rectanglef.h"
#include "engine/math/rectanglei.h"
#include "engine/math/vector2f.h"
#include "engine/render/colour.h"
#include "engine/render/render_resources.h"
#include "engine/render/renderer.h"
#include "engine/render/sprite_sheet.h"
#include "game/audio_manager.h"
#include "world/club.h"
#include "world/pack.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::game
{
class PackAssets
{
public:
	struct CachedFrame
	{
		labrador::TextureHandle texture;
		labrador::RectangleI source = labrador::RectangleI::zero;
		labrador::Vector2F origin = labrador::Vector2F::zero;
		labrador::RenderResources::SpriteSheetHandle sheet;
		labrador::SpriteSheet::FrameHandle frame;

		bool valid() const noexcept
		{
			return this->texture.valid() && this->sheet.valid() && this->frame.valid() &&
				   this->source.width > 0 && this->source.height > 0;
		}
	};

	PackAssets() = default;
	~PackAssets() noexcept;
	PackAssets(const PackAssets&) = delete;
	PackAssets& operator=(const PackAssets&) = delete;
	PackAssets(PackAssets&&) = delete;
	PackAssets& operator=(PackAssets&&) = delete;

	void load(labrador::Application& app, const std::string& pack_dir, const world::PackData& pack);

	// Releases all loaded sprite-sheet, texture, and music handles and clears
	// all cached tables and active device-restore entries. Idempotent.
	void release_all() noexcept;

	// On Emscripten, lazily fetches missing mode-specific Ogg BGM tracks (or
	// an active custom override stem such as a stripped duel/boss/cup/puzzle/
	// victory stem) from HTTP/Service-Worker Cache Storage into MEMFS and
	// registers them once ready. Returns true if at least one newly loaded
	// track was bound.
	bool poll_lazy_audio(labrador::Application& app, BgmTrack desired_track,
						 std::string_view desired_override_stem = {});

	static bool draw_cached_frame(labrador::DrawList& list, const CachedFrame& frame,
								  const labrador::RectangleF& dst,
								  const labrador::Colour& tint = labrador::Colour::white,
								  float rotation = 0.0f,
								  const labrador::Vector2F& origin = labrador::Vector2F::zero,
								  labrador::SpriteFlip flip = labrador::SpriteFlip::none);

	bool draw_card_art(labrador::DrawList& list, const labrador::RenderResources& resources,
					   std::string_view art_key, const labrador::RectangleF& dst) const;

	bool draw_portrait(labrador::DrawList& list, const labrador::RenderResources& resources,
					   std::string_view portrait_key, const labrador::RectangleF& dst) const;

	bool draw_badge(labrador::DrawList& list, const labrador::RenderResources& resources,
					std::string_view badge_key, const labrador::RectangleF& dst) const;

	bool draw_overworld_sprite(labrador::DrawList& list, const labrador::RenderResources& resources,
							   std::string_view sprite_key, const labrador::RectangleF& dst) const;

	bool draw_card_back(labrador::DrawList& list, const labrador::RenderResources& resources,
						std::string_view back_key, const labrador::RectangleF& dst) const;

	bool draw_card_frame(labrador::DrawList& list, const labrador::RenderResources& resources,
						 std::string_view frame_key, const labrador::RectangleF& dst) const;

	const CachedFrame* find_card_art(std::string_view art_key) const noexcept;
	const CachedFrame* find_portrait(std::string_view portrait_key) const noexcept;
	const CachedFrame* find_badge(std::string_view badge_key) const noexcept;
	const CachedFrame* find_overworld_sprite(std::string_view sprite_key) const noexcept;
	const CachedFrame* find_card_back(std::string_view back_key = "default") const noexcept;
	const CachedFrame* find_card_frame(std::string_view frame_key) const noexcept;

	labrador::AudioResources::MusicHandle club_bgm() const noexcept;
	labrador::AudioResources::MusicHandle duel_bgm() const noexcept;
	labrador::AudioResources::MusicHandle boss_bgm() const noexcept;
	labrador::AudioResources::MusicHandle cup_bgm() const noexcept;
	labrador::AudioResources::MusicHandle puzzle_bgm() const noexcept;
	labrador::AudioResources::MusicHandle victory_bgm() const noexcept;
	labrador::AudioResources::MusicHandle spire_bgm() const noexcept;
	std::string_view spire_bgm_stem() const noexcept;
	AdaptiveStemPair adaptive_stems(std::string_view stem_name) const noexcept;
	void bind_adaptive_stems(AudioManager& audio) const;
	labrador::AudioResources::MusicHandle music_for_stem(std::string_view stem) const noexcept;
	std::string_view stem_for_music(labrador::AudioResources::MusicHandle handle) const noexcept;
	labrador::AudioResources::MusicHandle club_room_bgm(const world::ClubDef& club) const noexcept;
	labrador::AudioResources::MusicHandle club_duel_bgm(const world::ClubDef& club) const noexcept;
	labrador::AudioResources::MusicHandle npc_duel_bgm(const world::ClubDef& club,
													   const world::NpcDef& npc) const noexcept;
	labrador::AudioResources::MusicHandle
	rival_stage_duel_bgm(const world::RivalStageDef& stage) const noexcept;
	// Returns true when stem is queued for lazy WebGL2 fetch or currently
	// in flight (false once loaded, permanently failed, or on desktop).
	bool is_lazy_music_pending(std::string_view stem) const noexcept;
	// Returns the effective override stem for a club/NPC/rival track when
	// it is either loaded or pending/in-flight for lazy WebGL2 fetch.
	std::string_view club_room_bgm_stem(const world::ClubDef& club) const noexcept;
	std::string_view club_duel_bgm_stem(const world::ClubDef& club) const noexcept;
	std::string_view npc_duel_bgm_stem(const world::ClubDef& club,
									   const world::NpcDef& npc) const noexcept;
	std::string_view rival_stage_duel_bgm_stem(const world::RivalStageDef& stage) const noexcept;

	bool has_card_art(std::string_view art_key) const noexcept;
	bool has_portrait(std::string_view portrait_key) const noexcept;
	bool has_badge(std::string_view badge_key) const noexcept;
	bool has_overworld_sprite(std::string_view sprite_key) const noexcept;
	bool has_card_back(std::string_view back_key = "default") const noexcept;
	bool has_card_frame(std::string_view frame_key) const noexcept;

private:
	class FlatFrameCache
	{
	public:
		void clear() noexcept;
		void emplace(std::string key, const CachedFrame& frame);
		void finalize();
		const CachedFrame* find(std::string_view key) const noexcept;

	private:
		struct Entry
		{
			std::string key;
			CachedFrame frame;
		};

		std::vector<Entry> entries_;
	};

	class FlatMusicCache
	{
	public:
		void clear() noexcept;
		void emplace(std::string stem, labrador::AudioResources::MusicHandle handle);
		void finalize();
		labrador::AudioResources::MusicHandle find(std::string_view stem) const noexcept;
		std::string_view find_stem(labrador::AudioResources::MusicHandle handle) const noexcept;

	private:
		struct Entry
		{
			std::string stem;
			labrador::AudioResources::MusicHandle handle;
		};

		std::vector<Entry> entries_;
	};

	struct DeviceRestoreState;

	static bool draw_frame(labrador::DrawList& list, const FlatFrameCache& frames,
						   std::string_view key, const labrador::RectangleF& dst);

	void clear_caches() noexcept;
	void release_unused_resources(
		labrador::RenderResources* render_resources, labrador::AudioResources* audio_resources,
		const std::vector<labrador::RenderResources::SpriteSheetHandle>& keep_sheets,
		const std::vector<labrador::TextureHandle>& keep_textures,
		const std::vector<labrador::AudioResources::MusicHandle>& keep_music) noexcept;
	void register_loaded_music_handle(const std::string& stem,
									  labrador::AudioResources::MusicHandle handle);

	FlatFrameCache card_art_frames_;
	FlatFrameCache portrait_frames_;
	FlatFrameCache badge_frames_;
	FlatFrameCache overworld_frames_;
	FlatFrameCache card_back_frames_;
	FlatFrameCache card_frames_;
	FlatMusicCache music_by_stem_;
	std::vector<labrador::RenderResources::SpriteSheetHandle> loaded_sprite_sheets_;
	std::vector<labrador::TextureHandle> loaded_textures_;
	std::vector<labrador::AudioResources::MusicHandle> loaded_music_;
	std::string audio_dir_;
	std::string club_bgm_stem_;
	std::string duel_bgm_stem_;
	std::string boss_bgm_stem_;
	std::string cup_bgm_stem_;
	std::string puzzle_bgm_stem_;
	std::string victory_bgm_stem_;
	std::string spire_bgm_stem_;
	std::map<std::string, world::AdaptiveBgmLayerDef, std::less<>> adaptive_layers_;
	std::set<std::string> pending_lazy_stems_;
	std::set<std::string> inflight_lazy_stems_;
	std::set<std::string> failed_lazy_stems_;
	labrador::AudioResources::MusicHandle club_bgm_;
	labrador::AudioResources::MusicHandle duel_bgm_;
	labrador::AudioResources::MusicHandle boss_bgm_;
	labrador::AudioResources::MusicHandle cup_bgm_;
	labrador::AudioResources::MusicHandle puzzle_bgm_;
	labrador::AudioResources::MusicHandle victory_bgm_;
	labrador::AudioResources::MusicHandle spire_bgm_;
	std::uint64_t instance_id_ = 0;
	std::uint64_t load_generation_ = 0;
	int active_slot_parity_ = 0;
	bool allow_lazy_http_fetch_ = false;
	labrador::RenderResources* render_resources_ = nullptr;
	labrador::AudioResources* audio_resources_ = nullptr;
	labrador::ResourceLoader* sync_registered_loader_ = nullptr;
	std::shared_ptr<DeviceRestoreState> device_restore_state_;
};
} // namespace manaclub::game
