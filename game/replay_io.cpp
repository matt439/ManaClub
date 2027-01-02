#include "game/replay_io.h"

#include "engine/app/content_root.h"
#include "engine/assets/json.h"
#include "engine/core/file_path.h"
#include "game/hardened_fs.h"
#include "game/json_codec.h"
#include "game/resume_io.h"
#include "game/resume_io_internal.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

namespace manaclub::game
{
namespace
{
	void write_match_rules_config_adapter(labrador::JsonWriter& w, std::string_view k,
										  const rules::MatchRulesConfig& cfg)
	{
		codec::write_match_rules_config(w, k, cfg);
	}

	void read_match_rules_config_adapter(const labrador::JsonValue& n, const char* k,
										 rules::MatchRulesConfig& out, int /*version*/)
	{
		out = codec::read_match_rules_config(n, k, current_resume_schema_version);
	}

	void write_replay_commands(labrador::JsonWriter& w, std::string_view k,
							   const std::vector<rules::MatchCommand>& commands)
	{
		w.key(k);
		w.begin_array();
		for (const rules::MatchCommand& cmd : commands)
		{
			codec::write_match_command(w, cmd);
		}
		w.end_array();
	}

	void read_replay_commands(const labrador::JsonValue& n, const char* k,
							  std::vector<rules::MatchCommand>& out, int /*version*/)
	{
		const labrador::JsonValue arr = n.array(k);
		codec::require_element_limit(arr, arr.size(), codec::k_max_command_log_items, k);
		out.clear();
		out.reserve(arr.size());
		for (std::size_t i = 0; i < arr.size(); ++i)
		{
			out.push_back(codec::read_match_command(arr.at(i), current_resume_schema_version));
		}
	}

	struct ReplayMetadataSchema
	{
		static constexpr auto fields = std::make_tuple(
			codec::Field<ReplayMetadata, &ReplayMetadata::schema_version, 1>{"schema_version"},
			codec::Field<ReplayMetadata, &ReplayMetadata::replay_id, 1>{"replay_id"},
			codec::Field<ReplayMetadata, &ReplayMetadata::pack_id, 1>{"pack_id"},
			codec::Field<ReplayMetadata, &ReplayMetadata::timestamp_utc, 1>{"timestamp_utc"},
			codec::Field<ReplayMetadata, &ReplayMetadata::mode, 1>{"mode"},
			codec::Field<ReplayMetadata, &ReplayMetadata::player_deck_name, 1>{"player_deck_name"},
			codec::Field<ReplayMetadata, &ReplayMetadata::opp_name, 1>{"opp_name"},
			codec::Field<ReplayMetadata, &ReplayMetadata::opp_deck_name, 1>{"opp_deck_name"},
			codec::Field<ReplayMetadata, &ReplayMetadata::winner, 1>{
				"winner", codec::FieldPresence::optional_omit_default},
			codec::Field<ReplayMetadata, &ReplayMetadata::is_draw, 1>{"is_draw"},
			codec::Field<ReplayMetadata, &ReplayMetadata::turn_count, 1>{"turn_count"},
			codec::Field<ReplayMetadata, &ReplayMetadata::command_count, 1>{"command_count"});
	};

	void write_replay_meta(labrador::JsonWriter& w, std::string_view k, const ReplayMetadata& meta)
	{
		w.key(k);
		w.begin_object();
		codec::write_fields<ReplayMetadataSchema>(w, meta, current_replay_schema_version,
												  current_replay_schema_version);
		w.end_object();
	}

	void read_replay_meta(const labrador::JsonValue& n, const char* k, ReplayMetadata& out,
						  int version)
	{
		const labrador::JsonValue obj = n.object(k);
		codec::reject_unknown_keys_for_version<1, current_replay_schema_version,
											   ReplayMetadataSchema>(obj, version);
		codec::read_fields<ReplayMetadataSchema>(obj, out, version);
	}

	struct ReplayEnvelopeSchema
	{
		static constexpr auto fields = std::make_tuple(
			codec::Field<ReplayEnvelope, &ReplayEnvelope::schema_version, 1>{"schema_version"},
			codec::Field<ReplayEnvelope, &ReplayEnvelope::meta, 1>{
				"meta", codec::FieldPresence::required, write_replay_meta, read_replay_meta},
			codec::Field<ReplayEnvelope, &ReplayEnvelope::deck_0, 1>{"deck_0"},
			codec::Field<ReplayEnvelope, &ReplayEnvelope::deck_1, 1>{"deck_1"},
			codec::Field<ReplayEnvelope, &ReplayEnvelope::seed, 1>{"seed"},
			codec::Field<ReplayEnvelope, &ReplayEnvelope::starting_player, 1>{"starting_player"},
			codec::Field<ReplayEnvelope, &ReplayEnvelope::with_mulligan, 1>{"with_mulligan"},
			codec::Field<ReplayEnvelope, &ReplayEnvelope::config, 1>{
				"config", codec::FieldPresence::required, write_match_rules_config_adapter,
				read_match_rules_config_adapter},
			codec::Field<ReplayEnvelope, &ReplayEnvelope::commands, 1>{
				"commands", codec::FieldPresence::required, write_replay_commands,
				read_replay_commands});
	};

	void require_valid_slug(std::string_view value, std::string_view label)
	{
		if (!world::is_valid_slug(value))
		{
			throw std::runtime_error("Invalid replay " + std::string(label) + " '" +
									 std::string(value) + "': must be a valid ASCII slug ([a-z0-9_-]+, 1.." +
									 std::to_string(world::max_slug_length) + " chars).");
		}
	}

	std::string replay_file_path_for(std::string_view pack_id, std::string_view replay_id)
	{
		require_valid_slug(replay_id, "replay_id");
		return replay_directory_path(pack_id) + std::string(replay_id) + ".json";
	}

	ReplayEnvelope parse_replay_root(const labrador::JsonValue& root)
	{
		const int version = root.integer("schema_version");
		if (version != current_replay_schema_version)
		{
			throw std::runtime_error(root.where() + ": unsupported replay schema_version " +
									 std::to_string(version) + " (expected " +
									 std::to_string(current_replay_schema_version) + ").");
		}
		codec::reject_unknown_keys_for_version<1, current_replay_schema_version,
											   ReplayEnvelopeSchema>(root, version);
		ReplayEnvelope env;
		codec::read_fields<ReplayEnvelopeSchema>(root, env, version);
		return env;
	}

	struct SavedReplayEntry
	{
		ReplayMetadata meta;
		std::filesystem::path file_path;
	};

	std::vector<SavedReplayEntry> scan_saved_replays(std::string_view pack_id)
	{
		const std::string dir_utf8 = replay_directory_path(pack_id);
		const std::filesystem::path dir_path =
			codec::normalize_path_for_symlink_check(labrador::path_from_utf8(dir_utf8));
		if (!codec::is_real_directory_nofollow(dir_path))
		{
			return {};
		}

		std::vector<SavedReplayEntry> entries;
		std::error_code ec;
		const std::filesystem::directory_iterator it_end;
		for (std::filesystem::directory_iterator it(dir_path, ec); !ec && it != it_end;
			 it.increment(ec))
		{
			const std::filesystem::path entry_path = it->path();
			const fs_hardening::EntryStatus st = fs_hardening::inspect_entry_nofollow(entry_path);
			if (st.kind != fs_hardening::EntryKind::regular)
			{
				continue;
			}
			if (entry_path.extension() != ".json")
			{
				continue;
			}
			std::string stem;
			try
			{
				stem = labrador::path_to_utf8(entry_path.stem());
			}
			catch (const std::exception&)
			{
				// Non-UTF-8 / unconvertible filename: cannot be a valid replay slug.
				continue;
			}
			if (!world::is_valid_slug(stem))
			{
				continue;
			}
			try
			{
				const std::string path_utf8 = labrador::path_to_utf8(entry_path);
				const labrador::JsonDocument doc = codec::read_json_file_bounded(
					path_utf8, max_replay_json_bytes, max_replay_json_nesting_depth, true);
				const ReplayEnvelope env = parse_replay_root(doc.root());
				if (env.meta.pack_id != pack_id || env.meta.replay_id != stem)
				{
					continue;
				}
				SavedReplayEntry entry;
				entry.meta = env.meta;
				entry.file_path = entry_path;
				entries.push_back(std::move(entry));
			}
			catch (const std::exception&)
			{
				// Skip corrupt or incompatible replay entries without failing listing.
			}
		}
		return entries;
	}

	void ensure_replay_directories(std::string_view pack_id)
	{
		const std::string base_dir = labrador::user_save_directory("ManaClub");
		const std::filesystem::path replays_root =
			codec::normalize_path_for_symlink_check(labrador::path_from_utf8(base_dir + "replays"));
		const std::filesystem::path pack_dir = codec::normalize_path_for_symlink_check(
			labrador::path_from_utf8(replay_directory_path(pack_id)));

		auto ensure_real_dir = [](const std::filesystem::path& p, const std::string& label)
		{
			const fs_hardening::EntryStatus st = fs_hardening::inspect_entry_nofollow(p);
			if (st.kind == fs_hardening::EntryKind::not_found)
			{
				std::error_code ec;
				std::filesystem::create_directories(p, ec);
				if (ec)
				{
					throw std::runtime_error("Failed to create replay directory '" + label +
											 "': " + ec.message());
				}
			}
			fs_hardening::require_real_directory(p, label, "replay directory");
		};

		ensure_real_dir(replays_root, labrador::path_to_utf8(replays_root));
		ensure_real_dir(pack_dir, labrador::path_to_utf8(pack_dir));
	}
} // namespace

std::string serialize_replay_envelope(const ReplayEnvelope& env)
{
	labrador::JsonWriter writer(false);
	writer.begin_object();
	codec::write_fields<ReplayEnvelopeSchema>(writer, env, current_replay_schema_version,
											  current_replay_schema_version);
	writer.end_object();
	return writer.finish();
}

ReplayEnvelope parse_replay_envelope(std::string_view json, std::string_view source_name)
{
	codec::check_json_depth_and_size(json, source_name, max_replay_json_bytes,
									 max_replay_json_nesting_depth);
	const labrador::JsonDocument doc = labrador::parse_json(json, std::string(source_name));
	return parse_replay_root(doc.root());
}

void validate_replay_envelope(const ReplayEnvelope& env, const world::PackData& pack)
{
	if (env.schema_version != current_replay_schema_version)
	{
		throw std::runtime_error("Replay field 'schema_version' is " +
								 std::to_string(env.schema_version) + " (expected " +
								 std::to_string(current_replay_schema_version) + ").");
	}
	if (env.meta.schema_version != current_replay_schema_version)
	{
		throw std::runtime_error("Replay field 'meta.schema_version' is " +
								 std::to_string(env.meta.schema_version) + " (expected " +
								 std::to_string(current_replay_schema_version) + ").");
	}
	require_valid_slug(env.meta.replay_id, "meta.replay_id");
	require_valid_slug(env.meta.pack_id, "meta.pack_id");
	if (env.meta.pack_id != pack.id)
	{
		throw std::runtime_error("Replay field 'meta.pack_id' is '" + env.meta.pack_id +
								 "', which does not match active pack '" + pack.id + "'.");
	}
	if (env.meta.winner.has_value() && env.meta.is_draw)
	{
		throw std::runtime_error("Replay field 'meta' cannot have both winner and is_draw set.");
	}
	if (env.meta.winner.has_value())
	{
		codec::require_player_index(*env.meta.winner, "meta.winner");
	}
	if (env.meta.turn_count < 0)
	{
		throw std::runtime_error("Replay field 'meta.turn_count' must be >= 0 (got " +
								 std::to_string(env.meta.turn_count) + ").");
	}
	if (env.commands.size() > codec::k_max_command_log_items)
	{
		throw std::runtime_error("Replay field 'commands' size " +
								 std::to_string(env.commands.size()) + " exceeds limit of " +
								 std::to_string(codec::k_max_command_log_items) + ".");
	}
	if (env.meta.command_count != env.commands.size())
	{
		throw std::runtime_error("Replay field 'meta.command_count' (" +
								 std::to_string(env.meta.command_count) +
								 ") does not match commands.size() (" +
								 std::to_string(env.commands.size()) + ").");
	}
	codec::require_player_index(env.starting_player, "starting_player");
	if (env.deck_0.empty())
	{
		throw std::runtime_error("Replay field 'deck_0' must not be empty.");
	}
	if (env.deck_1.empty())
	{
		throw std::runtime_error("Replay field 'deck_1' must not be empty.");
	}
	codec::validate_card_list(pack, env.deck_0, "deck_0");
	codec::validate_card_list(pack, env.deck_1, "deck_1");
	codec::validate_match_rules_config(env.config, pack, "config");
	for (std::size_t i = 0; i < env.commands.size(); ++i)
	{
		codec::validate_match_command(env.commands[i], "commands[" + std::to_string(i) + "]");
	}
}

std::string replay_directory_path(std::string_view pack_id)
{
	require_valid_slug(pack_id, "pack_id");
	const std::string dir = labrador::user_save_directory("ManaClub");
	return dir + "replays/" + std::string(pack_id) + "/";
}

bool save_replay_envelope(const ReplayEnvelope& env)
{
	try
	{
		require_valid_slug(env.meta.pack_id, "meta.pack_id");
		require_valid_slug(env.meta.replay_id, "meta.replay_id");
		if (env.schema_version != current_replay_schema_version ||
			env.meta.schema_version != current_replay_schema_version)
		{
			return false;
		}
		if (env.commands.size() > codec::k_max_command_log_items)
		{
			return false;
		}
		ReplayEnvelope normalized = env;
		normalized.meta.command_count = normalized.commands.size();

		const std::string path =
			replay_file_path_for(normalized.meta.pack_id, normalized.meta.replay_id);
		const std::string json = serialize_replay_envelope(normalized);
		codec::check_json_depth_and_size(json, path, max_replay_json_bytes,
										 max_replay_json_nesting_depth);

		ensure_replay_directories(normalized.meta.pack_id);
		fs_hardening::write_json_file_atomic_hardened(path, json);

		// Enforce rolling cap of max_saved_replays_per_pack by pruning oldest entries.
		std::vector<SavedReplayEntry> entries = scan_saved_replays(normalized.meta.pack_id);
		if (entries.size() > max_saved_replays_per_pack)
		{
			std::sort(entries.begin(), entries.end(),
					  [](const SavedReplayEntry& a, const SavedReplayEntry& b)
					  {
						  if (a.meta.timestamp_utc != b.meta.timestamp_utc)
						  {
							  return a.meta.timestamp_utc < b.meta.timestamp_utc;
						  }
						  return a.meta.replay_id < b.meta.replay_id;
					  });
			const std::size_t to_remove = entries.size() - max_saved_replays_per_pack;
			for (std::size_t i = 0; i < to_remove; ++i)
			{
				std::error_code rm_ec;
				std::filesystem::remove(entries[i].file_path, rm_ec);
			}
		}

		labrador::sync_user_save_directory();
		return true;
	}
	catch (const std::exception&)
	{
		return false;
	}
}

std::optional<ReplayEnvelope> load_replay_envelope(const world::PackData& pack,
												   std::string_view replay_id,
												   std::string* out_error)
{
	if (out_error != nullptr)
	{
		out_error->clear();
	}
	try
	{
		const std::string path = replay_file_path_for(pack.id, replay_id);
		const std::optional<labrador::JsonDocument> doc = codec::read_optional_json_file_bounded(
			path, max_replay_json_bytes, max_replay_json_nesting_depth, true);
		if (!doc.has_value())
		{
			return std::nullopt;
		}
		ReplayEnvelope env = parse_replay_root(doc->root());
		if (env.meta.replay_id != replay_id)
		{
			throw std::runtime_error(path + ": field 'meta.replay_id' is '" + env.meta.replay_id +
									 "', expected '" + std::string(replay_id) + "'.");
		}
		validate_replay_envelope(env, pack);
		return env;
	}
	catch (const std::exception& err)
	{
		if (out_error != nullptr)
		{
			*out_error = err.what();
		}
		return std::nullopt;
	}
}

std::vector<ReplayMetadata> list_saved_replays(std::string_view pack_id)
{
	std::vector<SavedReplayEntry> entries = scan_saved_replays(pack_id);
	std::sort(entries.begin(), entries.end(),
			  [](const SavedReplayEntry& a, const SavedReplayEntry& b)
			  {
				  if (a.meta.timestamp_utc != b.meta.timestamp_utc)
				  {
					  return a.meta.timestamp_utc > b.meta.timestamp_utc;
				  }
				  return a.meta.replay_id > b.meta.replay_id;
			  });
	std::vector<ReplayMetadata> result;
	result.reserve(entries.size());
	for (SavedReplayEntry& entry : entries)
	{
		result.push_back(std::move(entry.meta));
	}
	return result;
}

bool delete_saved_replay(std::string_view pack_id, std::string_view replay_id)
{
	try
	{
		const std::string path = replay_file_path_for(pack_id, replay_id);
		const std::filesystem::path native =
			codec::normalize_path_for_symlink_check(labrador::path_from_utf8(path));
		const fs_hardening::EntryStatus st = fs_hardening::inspect_entry_nofollow(native);
		if (st.kind != fs_hardening::EntryKind::regular)
		{
			return false;
		}
		std::error_code ec;
		const bool removed = std::filesystem::remove(native, ec);
		if (ec)
		{
			return false;
		}
		if (removed)
		{
			labrador::sync_user_save_directory();
		}
		return removed;
	}
	catch (const std::exception&)
	{
		return false;
	}
}

rules::MatchState reconstruct_initial_match(const ReplayEnvelope& env)
{
	const rules::ModifierFlags mods = env.config.effective_modifiers();
	// Both branches honor starting_player; the no-mulligan variant mirrors create_match()
	// (which hardcodes player 0) but seats the recorded starting player.
	rules::MatchState state = rules::create_match_with_mulligan(
		env.deck_0, env.deck_1, env.seed, env.starting_player, env.config.max_creature_slots,
		env.config.max_support_slots, mods, env.config.overrides);
	if (!env.with_mulligan)
	{
		state.players[0].mulligan_kept = true;
		state.players[1].mulligan_kept = true;
		state.active_player = env.starting_player;
		state.priority_player = env.starting_player;
		state.consecutive_passes = 0;
		state.turn_number = 1;
		state.phase = rules::Phase::main_1;
	}
	state.config.max_ally_slots = env.config.max_ally_slots;
	state.config.goldfish_mode = env.config.goldfish_mode;
	state.config.survive_turn_limit = env.config.survive_turn_limit;
	return state;
}
} // namespace manaclub::game
