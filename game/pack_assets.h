#pragma once

#include "engine/app/application.h"
#include "engine/audio/audio_resources.h"
#include "engine/math/rectanglef.h"
#include "engine/render/render_resources.h"
#include "engine/render/renderer.h"
#include "world/pack.h"

#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::game
{
	class PackAssets
	{
	public:
		void load(
			labrador::Application& app,
			const std::string& pack_dir,
			const world::PackData& pack);

		bool draw_card_art(
			labrador::DrawList& list,
			const labrador::RenderResources& resources,
			std::string_view art_key,
			const labrador::RectangleF& dst) const;

		bool draw_portrait(
			labrador::DrawList& list,
			const labrador::RenderResources& resources,
			std::string_view portrait_key,
			const labrador::RectangleF& dst) const;

		bool draw_badge(
			labrador::DrawList& list,
			const labrador::RenderResources& resources,
			std::string_view badge_key,
			const labrador::RectangleF& dst) const;

		bool draw_overworld_sprite(
			labrador::DrawList& list,
			const labrador::RenderResources& resources,
			std::string_view sprite_key,
			const labrador::RectangleF& dst) const;

		labrador::AudioResources::MusicHandle club_bgm() const noexcept;
		labrador::AudioResources::MusicHandle duel_bgm() const noexcept;
		labrador::AudioResources::MusicHandle boss_bgm() const noexcept;
		labrador::AudioResources::MusicHandle cup_bgm() const noexcept;
		labrador::AudioResources::MusicHandle puzzle_bgm() const noexcept;
		labrador::AudioResources::MusicHandle victory_bgm() const noexcept;

		bool has_card_art(std::string_view art_key) const noexcept;
		bool has_portrait(std::string_view portrait_key) const noexcept;
		bool has_badge(std::string_view badge_key) const noexcept;
		bool has_overworld_sprite(std::string_view sprite_key) const noexcept;

	private:
		using FrameMap = std::map<std::string, labrador::RenderResources::SheetFrame, std::less<>>;

		static bool draw_frame(
			labrador::DrawList& list,
			const labrador::RenderResources& resources,
			const FrameMap& frames,
			std::string_view key,
			const labrador::RectangleF& dst);

		void release_prior_resources(
			labrador::RenderResources* render_resources,
			labrador::AudioResources* audio_resources) noexcept;

		FrameMap card_art_frames_;
		FrameMap portrait_frames_;
		FrameMap badge_frames_;
		FrameMap overworld_frames_;
		std::vector<labrador::RenderResources::SpriteSheetHandle> loaded_sprite_sheets_;
		std::vector<labrador::TextureHandle> loaded_textures_;
		std::vector<labrador::AudioResources::MusicHandle> loaded_music_;
		labrador::AudioResources::MusicHandle club_bgm_;
		labrador::AudioResources::MusicHandle duel_bgm_;
		labrador::AudioResources::MusicHandle boss_bgm_;
		labrador::AudioResources::MusicHandle cup_bgm_;
		labrador::AudioResources::MusicHandle puzzle_bgm_;
		labrador::AudioResources::MusicHandle victory_bgm_;
	};
}
