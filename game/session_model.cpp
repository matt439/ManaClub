#include "game/session_model.h"

#include "engine/input/keyboard.h"
#include "game/json_codec.h"
#include "game/save_io.h"
#include "world/puzzle.h"

#include <algorithm>
#include <array>
#include <exception>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace manaclub::game
{
	namespace
	{
		struct UserPrefs
		{
			float sfx_volume = 0.8f;
			float music_volume = 0.6f;
			bool muted = false;
			bool sfx_muted = false;
			bool music_muted = false;
			world::DisplayFilter display_filter = world::DisplayFilter::off;
			world::AiSpeed ai_speed = world::AiSpeed::normal;
			bool reduce_motion = false;
			bool colorblind_mode = false;
			bool high_contrast = false;
			bool large_text = false;
			bool tap_only_mode = false;
			bool left_handed_hud = false;
			bool casual_assist = false;
			bool auto_resume_on_launch = false;
			bool rumble_enabled = true;
		};

		UserPrefs capture_user_prefs(const world::CampaignSave& save) noexcept
		{
			return UserPrefs{
				save.sfx_volume,
				save.music_volume,
				save.muted,
				save.sfx_muted,
				save.music_muted,
				save.display_filter,
				save.ai_speed,
				save.reduce_motion,
				save.colorblind_mode,
				save.high_contrast,
				save.large_text,
				save.tap_only_mode,
				save.left_handed_hud,
				save.casual_assist,
				save.auto_resume_on_launch,
				save.rumble_enabled,
			};
		}

		void restore_user_prefs(world::CampaignSave& save, const UserPrefs& prefs) noexcept
		{
			save.sfx_volume = prefs.sfx_volume;
			save.music_volume = prefs.music_volume;
			save.muted = prefs.muted;
			save.sfx_muted = prefs.sfx_muted;
			save.music_muted = prefs.music_muted;
			save.display_filter = prefs.display_filter;
			save.ai_speed = prefs.ai_speed;
			save.reduce_motion = prefs.reduce_motion;
			save.colorblind_mode = prefs.colorblind_mode;
			save.high_contrast = prefs.high_contrast;
			save.large_text = prefs.large_text;
			save.tap_only_mode = prefs.tap_only_mode;
			save.left_handed_hud = prefs.left_handed_hud;
			save.casual_assist = prefs.casual_assist;
			save.auto_resume_on_launch = prefs.auto_resume_on_launch;
			save.rumble_enabled = prefs.rumble_enabled;
		}

		std::string trim_trailing_period(std::string text)
		{
			while (!text.empty() && text.back() == '.')
			{
				text.pop_back();
			}
			return text;
		}

		void append_detail(std::string& target, const std::string& detail)
		{
			if (detail.empty())
			{
				return;
			}
			if (!target.empty())
			{
				target += " | ";
			}
			target += detail;
		}

		const StagedPackInfo* find_staged_pack(
			const std::vector<StagedPackInfo>& packs,
			const std::string& pack_id,
			bool require_valid) noexcept
		{
			const StagedPackInfo* first_invalid = nullptr;
			for (const StagedPackInfo& info : packs)
			{
				if (info.id != pack_id)
				{
					continue;
				}
				if (info.valid)
				{
					return &info;
				}
				if (first_invalid == nullptr)
				{
					first_invalid = &info;
				}
			}
			return require_valid ? nullptr : first_invalid;
		}

		world::CampaignSave load_save_for_pack(
			const world::PackData& target_pack,
			bool saves_enabled,
			bool default_reduce_motion,
			bool& out_has_save,
			std::string& out_warning)
		{
			out_has_save = false;
			world::CampaignSave loaded = world::make_default_save(target_pack);
			if (saves_enabled)
			{
				try
				{
					if (campaign_save_exists(target_pack.id))
					{
						std::string save_warning;
						loaded = load_campaign_save(target_pack, &save_warning);
						if (!save_warning.empty())
						{
							append_detail(out_warning, save_warning);
							out_has_save =
								save_warning.find("starting fresh") == std::string::npos;
						}
						else
						{
							out_has_save = true;
						}
					}
				}
				catch (const std::exception& err)
				{
					append_detail(
						out_warning,
						"Failed to load save for pack '" + target_pack.id + "': " + err.what());
					loaded = world::make_default_save(target_pack);
					out_has_save = false;
				}
			}
			if (!out_has_save)
			{
				loaded.reduce_motion = default_reduce_motion;
			}
			return loaded;
		}

		bool probe_resume_for_pack(
			const world::PackData& target_pack,
			bool saves_enabled,
			std::string& out_warning)
		{
			if (!saves_enabled)
			{
				return false;
			}
			try
			{
				std::string resume_warning;
				const std::optional<ResumeSnapshot> snapshot =
					load_resume_snapshot(target_pack, &resume_warning);
				if (!resume_warning.empty())
				{
					append_detail(out_warning, resume_warning);
				}
				return snapshot.has_value();
			}
			catch (const std::exception& err)
			{
				append_detail(
					out_warning,
					"Failed to inspect resume snapshot for pack '" +
						target_pack.id + "': " + err.what());
				return false;
			}
		}

		void append_unique_candidate(
			std::vector<const StagedPackInfo*>& candidates,
			const StagedPackInfo* info)
		{
			if (info == nullptr || !info->valid)
			{
				return;
			}
			for (const StagedPackInfo* existing : candidates)
			{
				if (existing->dir == info->dir)
				{
					return;
				}
			}
			candidates.push_back(info);
		}

		std::optional<std::string> read_optional_persisted_active_pack_id()
		{
			const std::string persisted_path = persisted_active_pack_path();
			const std::optional<labrador::JsonDocument> doc =
				codec::read_optional_json_file_bounded(
					persisted_path,
					max_pack_json_bytes,
					max_json_nesting_depth,
					true);
			if (!doc.has_value())
			{
				return std::nullopt;
			}
			const labrador::JsonValue root = doc->root();
			constexpr std::array<std::string_view, 1> allowed = { "active_pack" };
			root.reject_unknown_keys(allowed);

			const std::string active_pack = root.identifier("active_pack");
			if (!world::is_valid_slug(active_pack))
			{
				throw std::runtime_error(
					root.where() + " field 'active_pack' value '" + active_pack +
					"' must be a valid ASCII slug ([a-z0-9_-]+, 1.." +
					std::to_string(world::max_slug_length) + " chars).");
			}
			return active_pack;
		}
	}

	void SessionModel::init(
		std::string content_root_path,
		bool saves_enabled,
		bool default_reduce_motion)
	{
		this->content_root = std::move(content_root_path);
		this->enable_saves = saves_enabled;
		this->clear_warning();
		this->available_packs = discover_staged_packs(
			this->content_root,
			this->extra_packs_dir,
			this->include_default_pack_roots);

		std::string requested_pack_id;
		std::string bundled_pack_id;
		std::string failure_reasons;
		bool read_persisted_attempted = false;
		bool read_persisted_failed = false;
		bool read_bundled_failed = false;

		if (this->persist_active_pack && this->enable_saves)
		{
			try
			{
				std::optional<std::string> persisted_id =
					read_optional_persisted_active_pack_id();
				if (persisted_id.has_value())
				{
					read_persisted_attempted = true;
					requested_pack_id = std::move(*persisted_id);
				}
			}
			catch (const std::exception& err)
			{
				read_persisted_attempted = true;
				read_persisted_failed = true;
				append_detail(
					failure_reasons,
					"Failed to read persisted active_pack.json (" +
						std::string(err.what()) + ")");
			}
		}

		std::vector<const StagedPackInfo*> candidates;
		auto enqueue_requested_id = [&](const std::string& pack_id, const char* label)
		{
			if (const StagedPackInfo* requested =
				find_staged_pack(this->available_packs, pack_id, false);
				requested != nullptr)
			{
				if (requested->valid)
				{
					append_unique_candidate(candidates, requested);
				}
				else
				{
					append_detail(
						failure_reasons,
						std::string(label) + " '" + pack_id + "' is quarantined: " +
							requested->error_summary);
				}
			}
			else
			{
				append_detail(
					failure_reasons,
					std::string(label) + " '" + pack_id +
						"' was not found among staged packs");
			}
		};

		if (read_persisted_attempted && !read_persisted_failed)
		{
			enqueue_requested_id(requested_pack_id, "Persisted active pack");
		}

		std::string bundled_failure;
		try
		{
			bundled_pack_id = read_active_pack_id(this->content_root);
		}
		catch (const std::exception& err)
		{
			read_bundled_failed = true;
			bundled_failure =
				"Failed to read active_pack.json (" + std::string(err.what()) + ")";
		}

		if (!read_persisted_attempted)
		{
			if (read_bundled_failed)
			{
				append_detail(failure_reasons, bundled_failure);
			}
			else
			{
				requested_pack_id = bundled_pack_id;
				enqueue_requested_id(requested_pack_id, "Active pack");
			}
		}
		else if (!read_bundled_failed && bundled_pack_id != requested_pack_id)
		{
			if (const StagedPackInfo* bundled =
				find_staged_pack(this->available_packs, bundled_pack_id, true);
				bundled != nullptr)
			{
				append_unique_candidate(candidates, bundled);
			}
		}
		else if (read_persisted_failed)
		{
			append_detail(failure_reasons, bundled_failure);
		}

		append_unique_candidate(
			candidates,
			find_staged_pack(this->available_packs, "demo", true));
		for (const StagedPackInfo& info : this->available_packs)
		{
			append_unique_candidate(candidates, &info);
		}

		world::PackData next_pack;
		std::string loaded_dir;
		bool loaded_ok = false;
		for (const StagedPackInfo* candidate : candidates)
		{
			try
			{
				world::PackData candidate_pack = load_pack_from_directory(candidate->dir);
				if (candidate_pack.id != candidate->id)
				{
					throw std::runtime_error(
						"pack manifest id '" + candidate_pack.id +
						"' does not match expected id '" + candidate->id + "'");
				}
				next_pack = std::move(candidate_pack);
				loaded_dir = candidate->dir;
				loaded_ok = true;
				break;
			}
			catch (const std::exception& err)
			{
				const bool is_requested =
					!(read_persisted_attempted ? read_persisted_failed : read_bundled_failed) &&
					candidate->id == requested_pack_id;
				append_detail(
					failure_reasons,
					(is_requested ? "Failed to load active pack '" : "Failed to load pack '") +
						candidate->id + "': " + err.what());
			}
		}

		if (!loaded_ok)
		{
			std::string message =
				"No valid content packs found under '" + this->content_root + "/packs'";
			if (!failure_reasons.empty())
			{
				message += ": " + failure_reasons;
			}
			this->set_warning(message);
			throw std::runtime_error(message);
		}

		std::string warnings;
		const bool primary_read_failed =
			read_persisted_attempted ? read_persisted_failed : read_bundled_failed;
		if (primary_read_failed || next_pack.id != requested_pack_id)
		{
			std::string fallback_msg = trim_trailing_period(failure_reasons);
			if (!fallback_msg.empty())
			{
				fallback_msg += "; ";
			}
			fallback_msg += "fell back to pack '" + next_pack.id + "'.";
			append_detail(warnings, fallback_msg);
		}

		bool next_has_save = false;
		world::CampaignSave next_save = load_save_for_pack(
			next_pack, this->enable_saves, default_reduce_motion, next_has_save, warnings);
		const bool next_has_resume =
			probe_resume_for_pack(next_pack, this->enable_saves, warnings);

		this->reset_ui_input();
		this->active_pack_id = next_pack.id;
		this->pack_dir = std::move(loaded_dir);
		this->pack = std::move(next_pack);
		this->save = std::move(next_save);
		this->has_existing_save = next_has_save;
		this->has_resume_snapshot = next_has_resume;
		this->victory_shown_this_session = false;
		this->last_lost_npc_id.clear();
		this->set_warning(std::move(warnings));
	}

	void SessionModel::refresh_available_packs()
	{
		if (this->content_root.empty() && this->extra_packs_dir.empty())
		{
			return;
		}
		this->available_packs = discover_staged_packs(
			this->content_root,
			this->extra_packs_dir,
			this->include_default_pack_roots);
	}

	bool SessionModel::reload_active_pack()
	{
		if (this->pack_dir.empty())
		{
			this->set_warning("Reload failed: no active pack directory is loaded.");
			return false;
		}

		world::PackData next_pack;
		try
		{
			next_pack = load_pack_from_directory(this->pack_dir);
		}
		catch (const std::exception& err)
		{
			this->set_warning("Reload failed: " + std::string(err.what()));
			return false;
		}

		const std::string& expected_pack_id =
			!this->active_pack_id.empty() ? this->active_pack_id : this->pack.id;
		if (!expected_pack_id.empty() && next_pack.id != expected_pack_id)
		{
			this->set_warning(
				"Reload failed: pack manifest id '" + next_pack.id +
				"' does not match active pack '" + expected_pack_id + "'.");
			return false;
		}

		world::CampaignSave next_save = this->save;
		try
		{
			world::sanitize_save(next_save, next_pack);
		}
		catch (const std::exception& err)
		{
			this->set_warning("Reload sanitize failed: " + std::string(err.what()));
			return false;
		}

		std::string warnings;
		const bool next_has_save = this->enable_saves ? this->has_existing_save : false;
		const bool next_has_resume =
			probe_resume_for_pack(next_pack, this->enable_saves, warnings);

		bool rescan_ok = false;
		std::vector<StagedPackInfo> next_available_packs;
		if (!this->content_root.empty() || !this->extra_packs_dir.empty())
		{
			try
			{
				next_available_packs = discover_staged_packs(
					this->content_root,
					this->extra_packs_dir,
					this->include_default_pack_roots);
				rescan_ok = true;
			}
			catch (const std::exception& err)
			{
				append_detail(
					warnings,
					"Failed to rescan pack roots: " + std::string(err.what()));
			}
		}

		this->active_pack_id = next_pack.id;
		this->pack = std::move(next_pack);
		this->save = std::move(next_save);
		this->has_existing_save = next_has_save;
		this->has_resume_snapshot = next_has_resume;
		if (rescan_ok)
		{
			this->available_packs = std::move(next_available_packs);
		}
		this->set_warning(std::move(warnings));
		return true;
	}

	void SessionModel::load_direct(
		const std::string& target_pack_dir,
		bool saves_enabled,
		bool default_reduce_motion)
	{
		world::PackData next_pack = load_pack_from_directory(target_pack_dir);
		std::string warnings;
		bool next_has_save = false;
		world::CampaignSave next_save = load_save_for_pack(
			next_pack, saves_enabled, default_reduce_motion, next_has_save, warnings);
		const bool next_has_resume =
			probe_resume_for_pack(next_pack, saves_enabled, warnings);

		this->enable_saves = saves_enabled;
		this->content_root.clear();
		this->available_packs.clear();
		this->available_packs.push_back(StagedPackInfo{
			next_pack.id,
			next_pack.display_name,
			target_pack_dir,
			true,
			{},
		});
		this->reset_ui_input();
		this->active_pack_id = next_pack.id;
		this->pack_dir = target_pack_dir;
		this->pack = std::move(next_pack);
		this->save = std::move(next_save);
		this->has_existing_save = next_has_save;
		this->has_resume_snapshot = next_has_resume;
		this->victory_shown_this_session = false;
		this->last_lost_npc_id.clear();
		this->set_warning(std::move(warnings));
	}

	void SessionModel::switch_pack(
		const std::string& pack_id,
		bool default_reduce_motion)
	{
		if (pack_id == this->active_pack_id && !this->pack.id.empty())
		{
			return;
		}

		const StagedPackInfo* target =
			find_staged_pack(this->available_packs, pack_id, false);
		if (target == nullptr)
		{
			const std::string msg = "Unknown staged pack id: " + pack_id;
			this->set_warning(msg);
			throw std::runtime_error(msg);
		}
		if (!target->valid)
		{
			const std::string msg =
				"Staged pack '" + pack_id + "' is invalid and quarantined: " +
				target->error_summary;
			this->set_warning(msg);
			throw std::runtime_error(msg);
		}

		std::string target_dir = target->dir;
		world::PackData next_pack;
		try
		{
			next_pack = load_pack_from_directory(target_dir);
		}
		catch (const std::exception& err)
		{
			const std::string msg =
				"Failed to load pack '" + pack_id + "': " + err.what();
			this->set_warning(msg);
			throw std::runtime_error(msg);
		}

		if (next_pack.id != pack_id)
		{
			const std::string msg =
				"Failed to load pack '" + pack_id + "': pack manifest id '" +
				next_pack.id + "' does not match expected id '" + pack_id + "'.";
			this->set_warning(msg);
			throw std::runtime_error(msg);
		}

		std::string warnings;
		bool next_has_save = false;
		world::CampaignSave next_save = load_save_for_pack(
			next_pack, this->enable_saves, default_reduce_motion, next_has_save, warnings);
		const bool next_has_resume =
			probe_resume_for_pack(next_pack, this->enable_saves, warnings);

		this->reset_ui_input();
		this->active_pack_id = next_pack.id;
		this->pack_dir = std::move(target_dir);
		this->pack = std::move(next_pack);
		this->save = std::move(next_save);
		this->has_existing_save = next_has_save;
		this->has_resume_snapshot = next_has_resume;
		this->victory_shown_this_session = false;
		this->last_lost_npc_id.clear();
		if (this->persist_active_pack && this->enable_saves)
		{
			try
			{
				write_persisted_active_pack_id(this->active_pack_id);
			}
			catch (const std::exception& err)
			{
				append_detail(
					warnings,
					"Failed to persist active_pack.json: " + std::string(err.what()));
			}
		}
		this->set_warning(std::move(warnings));
	}

	void SessionModel::refresh_resume_availability() noexcept
	{
		if (!this->enable_saves)
		{
			this->has_resume_snapshot = false;
			return;
		}
		try
		{
			this->has_resume_snapshot = resume_snapshot_exists(this->pack.id);
		}
		catch (const std::exception& err)
		{
			this->has_resume_snapshot = false;
			try
			{
				this->set_warning(
					"Failed to inspect resume snapshot for pack '" +
					this->pack.id + "': " + err.what());
			}
			catch (...)
			{
			}
		}
		catch (...)
		{
			this->has_resume_snapshot = false;
			try
			{
				this->set_warning(
					"Failed to inspect resume snapshot for pack '" +
					this->pack.id + "': unknown error");
			}
			catch (...)
			{
			}
		}
	}

	std::optional<ResumeSnapshot> SessionModel::load_resume(std::string* out_warning)
	{
		if (out_warning != nullptr)
		{
			out_warning->clear();
		}
		if (!this->enable_saves)
		{
			this->has_resume_snapshot = false;
			return std::nullopt;
		}
		std::optional<ResumeSnapshot> snapshot =
			load_resume_snapshot(this->pack, out_warning);
		this->has_resume_snapshot = snapshot.has_value();
		return snapshot;
	}

	void SessionModel::save_resume(const ResumeSnapshot& snapshot)
	{
		if (!this->enable_saves)
		{
			return;
		}
		save_resume_snapshot(snapshot);
		this->has_resume_snapshot = true;
	}

	void SessionModel::clear_resume()
	{
		if (this->enable_saves)
		{
			clear_resume_snapshot(this->pack.id);
		}
		this->has_resume_snapshot = false;
	}

	void SessionModel::persist_save()
	{
		if (this->enable_saves)
		{
			save_campaign_save(this->save);
			this->has_existing_save = true;
		}
	}

	void SessionModel::start_new_game_with_starter(const std::string& starter_deck_id)
	{
		const UserPrefs prefs = capture_user_prefs(this->save);
		std::vector<std::string> completed_lessons;
		int lesson_reward_total = 0;
		for (const std::string& lesson_id : this->save.completed_lesson_ids)
		{
			const world::LessonDef* lesson = world::find_lesson(lesson_id);
			if (lesson == nullptr ||
				std::find(completed_lessons.begin(), completed_lessons.end(), lesson->id) !=
					completed_lessons.end())
			{
				continue;
			}
			completed_lessons.push_back(lesson->id);
			const int reward = std::max(0, lesson->reward_currency);
			if (lesson_reward_total > std::numeric_limits<int>::max() - reward)
			{
				lesson_reward_total = std::numeric_limits<int>::max();
			}
			else
			{
				lesson_reward_total += reward;
			}
		}

		this->save = world::make_new_game_save(this->pack, starter_deck_id);
		restore_user_prefs(this->save, prefs);
		this->save.completed_lesson_ids = std::move(completed_lessons);
		if (lesson_reward_total > 0)
		{
			if (this->save.currency > std::numeric_limits<int>::max() - lesson_reward_total)
			{
				this->save.currency = std::numeric_limits<int>::max();
			}
			else
			{
				this->save.currency += lesson_reward_total;
			}
		}
		this->victory_shown_this_session = false;
		this->last_lost_npc_id.clear();
		this->persist_save();
		try
		{
			this->clear_resume();
		}
		catch (const std::exception& err)
		{
			this->append_warning(
				"Failed to clear previous resume snapshot: " + std::string(err.what()));
		}
	}

	void SessionModel::reset_save()
	{
		const UserPrefs prefs = capture_user_prefs(this->save);
		if (this->enable_saves)
		{
			delete_campaign_save(this->pack.id);
		}
		this->save = world::make_default_save(this->pack);
		restore_user_prefs(this->save, prefs);
		this->has_existing_save = false;
		this->victory_shown_this_session = false;
		this->last_lost_npc_id.clear();
		try
		{
			this->clear_resume();
		}
		catch (const std::exception& err)
		{
			this->refresh_resume_availability();
			this->append_warning(
				"Failed to clear previous resume snapshot: " + std::string(err.what()));
		}
	}

	UiInputSnapshot SessionModel::poll_ui_input(
		float dt,
		const labrador::Keyboard* keyboard,
		const labrador::Gamepads* gamepads,
		bool pointer_active)
	{
		this->last_ui_input_ =
			this->ui_input_.update(dt, keyboard, gamepads, pointer_active);
		if (keyboard != nullptr &&
			keyboard->held(labrador::Key::alt) &&
			keyboard->pressed(labrador::Key::enter))
		{
			this->last_ui_input_.pressed[static_cast<std::size_t>(UiNavAction::confirm)] = false;
			this->last_ui_input_.pressed[static_cast<std::size_t>(UiNavAction::start)] = false;
		}
		return this->last_ui_input_;
	}

	void SessionModel::reset_ui_input() noexcept
	{
		this->ui_input_.reset();
		this->last_ui_input_ = UiInputSnapshot{};
	}

	std::uint64_t SessionModel::next_rng_seed() noexcept
	{
		std::uint64_t z = (this->next_seed += 0x9E3779B97F4A7C15ULL);
		z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
		z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
		return z ^ (z >> 31U);
	}

	std::string SessionModel::take_warning() noexcept
	{
		std::string taken = std::move(this->last_warning_);
		this->last_warning_.clear();
		return taken;
	}

	void SessionModel::set_warning(std::string warning)
	{
		this->last_warning_ = std::move(warning);
	}

	void SessionModel::append_warning(std::string warning)
	{
		append_detail(this->last_warning_, warning);
	}
}
