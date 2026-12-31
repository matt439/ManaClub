#pragma once

#include "engine/app/application.h"
#include "engine/render/renderer.h"
#include "game/audio_manager.h"
#include "game/pack_assets.h"
#include "game/pack_loader.h"
#include "game/post_fx.h"
#include "game/ui_input.h"
#include "game/ui_theme.h"
#include "world/campaign.h"
#include "world/pack.h"

#include <cstdint>
#include <string>
#include <vector>

namespace manaclub::game
{
	struct GameSession
	{
		labrador::Application* app = nullptr;
		bool enable_saves = true;
		std::string content_root;
		std::vector<StagedPackInfo> available_packs;
		std::string active_pack_id;
		std::string pack_dir;
		world::PackData pack;
		world::CampaignSave save;
		bool has_existing_save = false;
		bool has_resume_snapshot = false;
		PaletteColours palette;
		labrador::FontHandle title_font;
		labrador::FontHandle mono_font;
		labrador::FontHandle small_font;
		PackAssets assets;
		AudioManager audio;
		PostFxController post_fx;
		UiInput ui_input_;
		UiInputSnapshot last_ui_input_;
		std::uint64_t next_seed = 1001;
		bool victory_shown_this_session = false;
		bool initialized = false;

		void init(labrador::Application* app, bool enable_saves);
		void switch_pack(const std::string& pack_id);
		void refresh_resume_availability() noexcept;
		void persist_save();
		void start_new_game_with_starter(const std::string& starter_deck_id);
		void reset_save();
		void apply_audio_settings();
		void sync_post_fx();
		void poll_audio(float dt);
		UiInputSnapshot poll_ui_input(float dt, bool pointer_active);
		const UiInputSnapshot& last_ui_input() const noexcept { return this->last_ui_input_; }
		void reset_ui_input() noexcept;
		void trigger_rumble(float low_freq, float high_freq, float seconds = 0.12f) noexcept;
		void stop_rumble() noexcept;
		std::uint64_t next_rng_seed() noexcept;
	};
}
