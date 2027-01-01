#pragma once

#include "engine/app/application.h"
#include "engine/render/renderer.h"
#include "game/audio_manager.h"
#include "game/pack_assets.h"
#include "game/pack_loader.h"
#include "game/post_fx.h"
#include "game/session_model.h"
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
		SessionModel model;
		labrador::Application* app = nullptr;
		bool& enable_saves = model.enable_saves;
		std::string& content_root = model.content_root;
		std::vector<StagedPackInfo>& available_packs = model.available_packs;
		std::string& active_pack_id = model.active_pack_id;
		std::string& pack_dir = model.pack_dir;
		world::PackData& pack = model.pack;
		world::CampaignSave& save = model.save;
		bool& has_existing_save = model.has_existing_save;
		bool& has_resume_snapshot = model.has_resume_snapshot;
		PaletteColours palette;
		labrador::FontHandle title_font;
		labrador::FontHandle mono_font;
		labrador::FontHandle small_font;
		PackAssets assets;
		AudioManager audio;
		PostFxController post_fx;
		std::uint64_t& next_seed = model.next_seed;
		bool& victory_shown_this_session = model.victory_shown_this_session;
		bool initialized = false;

		GameSession() = default;
		GameSession(const GameSession&) = delete;
		GameSession& operator=(const GameSession&) = delete;
		GameSession(GameSession&&) = delete;
		GameSession& operator=(GameSession&&) = delete;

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
		const UiInputSnapshot& last_ui_input() const noexcept { return this->model.last_ui_input(); }
		void reset_ui_input() noexcept;
		void trigger_rumble(float low_freq, float high_freq, float seconds = 0.12f) noexcept;
		void stop_rumble() noexcept;
		std::uint64_t next_rng_seed() noexcept;

		bool has_warning() const noexcept { return this->model.has_warning(); }
		const std::string& last_warning() const noexcept { return this->model.last_warning(); }
		std::string take_warning() noexcept { return this->model.take_warning(); }
		void clear_warning() noexcept { this->model.clear_warning(); }
	};
}
