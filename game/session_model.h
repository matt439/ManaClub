#pragma once

#include "game/pack_loader.h"
#include "game/resume_io.h"
#include "game/ui_input.h"
#include "world/campaign.h"
#include "world/pack.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace labrador
{
	class Gamepads;
	class Keyboard;
}

namespace manaclub::game
{
	// Headless, engine-light session state owned by GameSession and directly
	// unit-testable in ManaClubCore without a window, renderer, or audio device.
	struct SessionModel
	{
		bool enable_saves = true;
		std::string content_root;
		std::string extra_packs_dir;
		bool include_default_pack_roots = true;
		bool persist_active_pack = false;
		std::vector<StagedPackInfo> available_packs;
		std::string active_pack_id;
		std::string pack_dir;
		world::PackData pack;
		world::CampaignSave save;
		bool has_existing_save = false;
		bool has_resume_snapshot = false;
		std::uint64_t next_seed = 1001;
		bool victory_shown_this_session = false;
		std::string last_lost_npc_id;

		// Discovers staged packs across `<content_root>/packs`, default roots
		// (when `include_default_pack_roots` is true), and `extra_packs_dir`.
		// When `persist_active_pack && saves_enabled`, reads persisted
		// `<user_save_directory("ManaClub")>/active_pack.json` before bundled
		// `<content_root>/active_pack.json`. If missing/invalid or the requested
		// pack is quarantined or fails to load, falls back cleanly to "demo"
		// (or the first valid discovered pack) and records the exact diagnostic
		// in `last_warning()`. Also loads the campaign save and probes the resume
		// snapshot with warning capture.
		void init(
			std::string content_root_path,
			bool saves_enabled,
			bool default_reduce_motion = false);

		// Re-runs multi-root pack discovery using `content_root`,
		// `extra_packs_dir`, and `include_default_pack_roots`. No-op if both
		// `content_root` and `extra_packs_dir` are empty (e.g. after load_direct).
		void refresh_available_packs();

		// Transactionally reloads `pack_dir` into a temporary PackData, sanitizes
		// a copy of `save` against it, rescans available pack roots, and swaps on
		// success. On failure leaves active state intact, records the exact error
		// in `last_warning()`, and returns false.
		bool reload_active_pack();

		// Loads a single pack directory directly (e.g. headless unit tests
		// without an `active_pack.json`). Loads its save and probes any resume
		// snapshot with warning capture.
		void load_direct(
			const std::string& target_pack_dir,
			bool saves_enabled,
			bool default_reduce_motion = false);

		// Validates and switches to `pack_id` from `available_packs`, refusing
		// quarantined (`valid == false`) entries. Loads target pack, save, and
		// resume snapshot into temporaries before mutating active state. When
		// `persist_active_pack && enable_saves`, persists `active_pack.json`. On
		// failure, preserves the active session, records the exact diagnostic in
		// `last_warning()`, and throws std::runtime_error.
		void switch_pack(
			const std::string& pack_id,
			bool default_reduce_motion = false);

		void refresh_resume_availability() noexcept;
		std::optional<ResumeSnapshot> load_resume(std::string* out_warning = nullptr);
		void save_resume(const ResumeSnapshot& snapshot);
		void clear_resume();

		void persist_save();
		void start_new_game_with_starter(const std::string& starter_deck_id);
		void reset_save();

		UiInputSnapshot poll_ui_input(
			float dt,
			const labrador::Keyboard* keyboard,
			const labrador::Gamepads* gamepads,
			bool pointer_active);
		const UiInputSnapshot& last_ui_input() const noexcept { return this->last_ui_input_; }
		void reset_ui_input() noexcept;
		int last_active_gamepad_slot() const noexcept
		{
			return this->ui_input_.last_active_gamepad_slot();
		}

		std::uint64_t next_rng_seed() noexcept;

		const std::string& get_last_lost_npc_id() const noexcept { return this->last_lost_npc_id; }
		void set_last_lost_npc_id(std::string npc_id) { this->last_lost_npc_id = std::move(npc_id); }
		void clear_last_lost_npc_id() noexcept { this->last_lost_npc_id.clear(); }

		bool has_warning() const noexcept { return !this->last_warning_.empty(); }
		const std::string& last_warning() const noexcept { return this->last_warning_; }
		std::string take_warning() noexcept;
		void set_warning(std::string warning);
		void append_warning(std::string warning);
		void clear_warning() noexcept { this->last_warning_.clear(); }

	private:
		UiInput ui_input_;
		UiInputSnapshot last_ui_input_;
		std::string last_warning_;
	};
}
