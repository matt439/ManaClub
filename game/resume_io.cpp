#include "game/resume_io.h"

#include "engine/app/content_root.h"
#include "engine/assets/json.h"
#include "engine/core/file_path.h"
#include "game/json_codec.h"
#include "world/modifiers.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace manaclub::game
{
	namespace
	{
		void write_opt_duel_context(
			labrador::JsonWriter& writer,
			std::string_view key,
			const std::optional<DuelResumeContext>& ctx)
		{
			if (ctx.has_value())
			{
				writer.key(key);
				codec::write_duel_context(writer, *ctx);
			}
		}

		void read_opt_duel_context(
			const labrador::JsonValue& node,
			const char* key,
			std::optional<DuelResumeContext>& out,
			int version)
		{
			out = codec::read_duel_context(node.object(key), version);
		}

		void write_opt_match_state(
			labrador::JsonWriter& writer,
			std::string_view key,
			const std::optional<rules::MatchState>& state)
		{
			if (state.has_value())
			{
				writer.key(key);
				codec::write_match_state(writer, *state);
			}
		}

		void read_opt_match_state(
			const labrador::JsonValue& node,
			const char* key,
			std::optional<rules::MatchState>& out,
			int version)
		{
			out = codec::read_match_state(node.object(key), version);
		}

		void write_opt_limited_run(
			labrador::JsonWriter& writer,
			std::string_view key,
			const std::optional<world::LimitedRunState>& run)
		{
			if (run.has_value())
			{
				writer.key(key);
				codec::write_limited_run(writer, *run);
			}
		}

		void read_opt_limited_run(
			const labrador::JsonValue& node,
			const char* key,
			std::optional<world::LimitedRunState>& out,
			int version)
		{
			out = codec::read_limited_run(node.object(key), version);
		}

		void write_opt_tournament(
			labrador::JsonWriter& writer,
			std::string_view key,
			const std::optional<world::TournamentBracket>& bracket)
		{
			if (bracket.has_value())
			{
				writer.key(key);
				codec::write_tournament_bracket(writer, *bracket);
			}
		}

		void read_opt_tournament(
			const labrador::JsonValue& node,
			const char* key,
			std::optional<world::TournamentBracket>& out,
			int version)
		{
			out = codec::read_tournament_bracket(node.object(key), version);
		}

		void write_cup_modifier(
			labrador::JsonWriter& writer,
			std::string_view key,
			const rules::DuelModifier& modifier)
		{
			writer.key(key);
			writer.string(rules::to_string(modifier));
		}

		void read_cup_modifier(
			const labrador::JsonValue& node,
			const char* key,
			rules::DuelModifier& out,
			int /*version*/)
		{
			out = codec::parse_enum_field(node, key, rules::parse_duel_modifier);
		}

		void write_pending_blocks(
			labrador::JsonWriter& writer,
			std::string_view key,
			const std::vector<rules::BlockAssignment>& blocks)
		{
			codec::write_block_assignments(writer, key, blocks);
		}

		void read_pending_blocks(
			const labrador::JsonValue& node,
			const char* key,
			std::vector<rules::BlockAssignment>& out,
			int version)
		{
			out = codec::read_block_assignments(node, key, version);
		}

		struct ResumeSnapshotSchema
		{
			static constexpr auto fields = std::make_tuple(
				codec::Field<ResumeSnapshot, &ResumeSnapshot::schema_version, 2>{ "schema_version" },
				codec::Field<ResumeSnapshot, &ResumeSnapshot::pack_id, 2>{ "pack_id" },
				codec::Field<ResumeSnapshot, &ResumeSnapshot::duel_context, 2>{
					"duel_context", codec::FieldPresence::optional_omit_default,
					write_opt_duel_context, read_opt_duel_context },
				codec::Field<ResumeSnapshot, &ResumeSnapshot::match_state, 2>{
					"match_state", codec::FieldPresence::optional_omit_default,
					write_opt_match_state, read_opt_match_state },
				codec::Field<ResumeSnapshot, &ResumeSnapshot::limited_run, 2>{
					"limited_run", codec::FieldPresence::optional_omit_default,
					write_opt_limited_run, read_opt_limited_run },
				codec::Field<ResumeSnapshot, &ResumeSnapshot::tournament, 2>{
					"tournament", codec::FieldPresence::optional_omit_default,
					write_opt_tournament, read_opt_tournament },
				codec::Field<ResumeSnapshot, &ResumeSnapshot::cup_modifier, 2>{
					"cup_modifier", codec::FieldPresence::optional,
					write_cup_modifier, read_cup_modifier },
				codec::Field<ResumeSnapshot, &ResumeSnapshot::cup_modifiers, 4>{
					"cup_modifiers", codec::FieldPresence::optional_omit_default },
				codec::Field<ResumeSnapshot, &ResumeSnapshot::pending_attackers, 3>{
					"pending_attackers", codec::FieldPresence::optional_omit_default },
				codec::Field<ResumeSnapshot, &ResumeSnapshot::pending_blocks, 3>{
					"pending_blocks", codec::FieldPresence::optional_omit_default,
					write_pending_blocks, read_pending_blocks });
		};

		ResumeSnapshot parse_resume_root(const labrador::JsonValue& root)
		{
			const int source_version = root.integer("schema_version");
			if (source_version < 2 || source_version > current_resume_schema_version)
			{
				throw std::runtime_error(
					root.where() + ": unsupported resume schema_version " +
					std::to_string(source_version) + " (expected 2.." +
					std::to_string(current_resume_schema_version) + ").");
			}
			codec::reject_unknown_keys_for_version<2, current_resume_schema_version, ResumeSnapshotSchema>(
				root, source_version);

			ResumeSnapshot snapshot;
			codec::read_fields<ResumeSnapshotSchema>(root, snapshot, source_version);
			// Additive migration: upgrade v2..v(N-1) snapshots to current version with defaults.
			snapshot.schema_version = current_resume_schema_version;
			return snapshot;
		}

		void rotate_verified_resume_backup(
			const std::string& path,
			std::string_view expected_pack_id)
		{
			const std::filesystem::path native = labrador::path_from_utf8(path);
			std::error_code ec;
			const std::filesystem::file_status st =
				std::filesystem::symlink_status(native, ec);
			if (ec || st.type() != std::filesystem::file_type::regular)
			{
				return;
			}
			try
			{
				std::string existing_text;
				const labrador::JsonDocument existing_doc = codec::read_json_file_bounded(
					path, max_resume_json_bytes, max_resume_json_nesting_depth, true, &existing_text);
				const ResumeSnapshot existing = parse_resume_root(existing_doc.root());
				if (existing.pack_id != expected_pack_id)
				{
					return;
				}
				const std::string bak_path = codec::backup_path_for(path);
				labrador::write_json_file(bak_path.c_str(), existing_text);
			}
			catch (const std::exception&)
			{
				// Never overwrite a valid .bak with corrupt or outdated resume data.
			}
		}

		bool is_legacy_v1_resume(const labrador::JsonValue& root)
		{
			return root.is_object() &&
				root.has("schema_version") &&
				root.integer("schema_version") == 1;
		}

		void discard_legacy_v1_resume(
			const std::string& path,
			const std::string& bak_path,
			std::string* out_error)
		{
			// Legacy v1 resume snapshot: breaking structural change; safely discard
			// (and sibling .bak) without touching campaign save.
			std::error_code rm_ec;
			std::filesystem::remove(labrador::path_from_utf8(path), rm_ec);
			rm_ec.clear();
			std::filesystem::remove(labrador::path_from_utf8(bak_path), rm_ec);
			labrador::sync_user_save_directory();
			if (out_error != nullptr)
			{
				*out_error =
					"Previous mid-duel snapshot (v1) was outdated and safely discarded.";
			}
		}
	}

	std::string_view to_string(DuelResumeKind kind) noexcept
	{
		switch (kind)
		{
		case DuelResumeKind::campaign: return "campaign";
		case DuelResumeKind::tournament: return "tournament";
		case DuelResumeKind::limited: return "limited";
		}
		return "unknown";
	}

	DuelResumeKind parse_duel_resume_kind(std::string_view text)
	{
		if (text == "campaign") return DuelResumeKind::campaign;
		if (text == "tournament") return DuelResumeKind::tournament;
		if (text == "limited") return DuelResumeKind::limited;
		throw std::invalid_argument(
			"Unknown duel resume kind '" + std::string(text) + "'.");
	}

	std::string resume_snapshot_path(std::string_view pack_id)
	{
		if (!world::is_valid_slug(pack_id))
		{
			throw std::runtime_error(
				"Invalid resume pack_id '" + std::string(pack_id) +
				"': must be a valid ASCII slug ([a-z0-9_-]+, 1.." +
				std::to_string(world::max_slug_length) + " chars).");
		}
		const std::string dir = labrador::user_save_directory("ManaClub");
		return dir + "resume_" + std::string(pack_id) + ".json";
	}

	std::string serialize_resume_snapshot(const ResumeSnapshot& snapshot)
	{
		labrador::JsonWriter writer(true);
		writer.begin_object();
		codec::write_fields<ResumeSnapshotSchema>(
			writer,
			snapshot,
			current_resume_schema_version,
			current_resume_schema_version);
		writer.end_object();
		return writer.finish();
	}

	ResumeSnapshot parse_resume_snapshot(
		std::string_view json,
		std::string_view source_name)
	{
		codec::check_json_depth_and_size(
			json, source_name, max_resume_json_bytes, max_resume_json_nesting_depth);
		const labrador::JsonDocument doc =
			labrador::parse_json(json, std::string(source_name));
		return parse_resume_root(doc.root());
	}

	void validate_resume_snapshot(
		const ResumeSnapshot& snapshot,
		const world::PackData& pack)
	{
		if (snapshot.schema_version < 2 || snapshot.schema_version > current_resume_schema_version)
		{
			throw std::runtime_error(
				"Resume snapshot field 'schema_version' is " +
				std::to_string(snapshot.schema_version) + " (expected 2.." +
				std::to_string(current_resume_schema_version) + ").");
		}
		if (snapshot.pack_id != pack.id)
		{
			throw std::runtime_error(
				"Resume snapshot field 'pack_id' is '" + snapshot.pack_id +
				"', which does not match active pack '" + pack.id + "'.");
		}
		if (!codec::is_valid_duel_modifier(snapshot.cup_modifier))
		{
			throw std::runtime_error(
				"Resume snapshot field 'cup_modifier' has invalid modifier value " +
				std::to_string(static_cast<int>(snapshot.cup_modifier)) + ".");
		}
		if (!codec::is_valid_modifier_flags(snapshot.cup_modifiers))
		{
			throw std::runtime_error(
				"Resume snapshot field 'cup_modifiers' contains unsupported flag bits.");
		}
		{
			rules::ModifierFlags combined = snapshot.cup_modifiers;
			combined.add(snapshot.cup_modifier);
			std::string conflict_reason;
			if (world::modifiers_conflict(combined, &conflict_reason))
			{
				throw std::runtime_error(
					"Resume snapshot field 'cup_modifiers' conflicts: " + conflict_reason);
			}
		}

		if (snapshot.duel_context.has_value())
		{
			codec::validate_duel_context(*snapshot.duel_context, pack);
		}
		if (snapshot.match_state.has_value())
		{
			codec::validate_match_state(*snapshot.match_state, pack);
		}
		if ((!snapshot.pending_attackers.empty() || !snapshot.pending_blocks.empty()) &&
			!snapshot.match_state.has_value())
		{
			throw std::runtime_error(
				"Resume snapshot cannot specify 'pending_attackers' or 'pending_blocks' without 'match_state'.");
		}
		if (snapshot.match_state.has_value())
		{
			const rules::MatchState& state = *snapshot.match_state;
			std::set<int> seen_pending_attackers;
			for (std::size_t i = 0; i < snapshot.pending_attackers.size(); ++i)
			{
				const int id = snapshot.pending_attackers[i];
				const rules::Permanent* atk = rules::find_permanent(state, id);
				if (atk == nullptr)
				{
					throw std::runtime_error(
						"Resume snapshot field 'pending_attackers[" + std::to_string(i) +
						"]' references unknown permanent id " + std::to_string(id) + ".");
				}
				if (atk->controller != state.active_player)
				{
					throw std::runtime_error(
						"Resume snapshot field 'pending_attackers[" + std::to_string(i) +
						"]' references permanent not controlled by active player.");
				}
				if (!seen_pending_attackers.insert(id).second)
				{
					throw std::runtime_error(
						"Resume snapshot field 'pending_attackers[" + std::to_string(i) +
						"]' duplicates permanent id " + std::to_string(id) + ".");
				}
			}
			std::set<int> seen_pending_blockers;
			for (std::size_t i = 0; i < snapshot.pending_blocks.size(); ++i)
			{
				const rules::BlockAssignment& block = snapshot.pending_blocks[i];
				const std::string prefix = "pending_blocks[" + std::to_string(i) + "]";
				const rules::Permanent* blk = rules::find_permanent(state, block.blocker_id);
				if (blk == nullptr)
				{
					throw std::runtime_error(
						"Resume snapshot field '" + prefix +
						".blocker_id' references unknown permanent id " +
						std::to_string(block.blocker_id) + ".");
				}
				if (blk->controller != 1 - state.active_player)
				{
					throw std::runtime_error(
						"Resume snapshot field '" + prefix +
						".blocker_id' references permanent not controlled by defending player.");
				}
				if (!seen_pending_blockers.insert(block.blocker_id).second)
				{
					throw std::runtime_error(
						"Resume snapshot field '" + prefix +
						".blocker_id' duplicates blocker id " +
						std::to_string(block.blocker_id) + ".");
				}
				if (std::find(
						state.combat.attackers.begin(),
						state.combat.attackers.end(),
						block.attacker_id) == state.combat.attackers.end())
				{
					throw std::runtime_error(
						"Resume snapshot field '" + prefix +
						".attacker_id' references non-attacker permanent id " +
						std::to_string(block.attacker_id) + ".");
				}
				if (block.blocker_id == block.attacker_id)
				{
					throw std::runtime_error(
						"Resume snapshot field '" + prefix +
						"' references the same permanent as blocker and attacker.");
				}
			}
		}

		if (snapshot.limited_run.has_value())
		{
			codec::validate_limited_run(*snapshot.limited_run, pack);
		}
		if (snapshot.tournament.has_value())
		{
			codec::validate_tournament_bracket(*snapshot.tournament, snapshot.duel_context, pack);
		}
	}

	bool resume_snapshot_exists(std::string_view pack_id)
	{
		const std::string path = resume_snapshot_path(pack_id);
		const std::string bak_path = codec::backup_path_for(path);
		std::error_code ec;
		const bool has_primary =
			std::filesystem::exists(labrador::path_from_utf8(path), ec) && !ec;
		ec.clear();
		const bool has_backup =
			std::filesystem::exists(labrador::path_from_utf8(bak_path), ec) && !ec;
		return has_primary || has_backup;
	}

	std::optional<ResumeSnapshot> load_resume_snapshot(
		const world::PackData& pack,
		std::string* out_error)
	{
		if (out_error != nullptr)
		{
			out_error->clear();
		}

		const std::string path = resume_snapshot_path(pack.id);
		const std::string bak_path = codec::backup_path_for(path);
		std::error_code ec;
		const bool has_primary =
			std::filesystem::exists(labrador::path_from_utf8(path), ec) && !ec;
		ec.clear();
		const bool has_backup =
			std::filesystem::exists(labrador::path_from_utf8(bak_path), ec) && !ec;

		if (!has_primary && !has_backup)
		{
			return std::nullopt;
		}

		std::string primary_error;
		if (has_primary)
		{
			try
			{
				const labrador::JsonDocument doc = codec::read_json_file_bounded(
					path, max_resume_json_bytes, max_resume_json_nesting_depth);
				const labrador::JsonValue root = doc.root();
				if (is_legacy_v1_resume(root))
				{
					discard_legacy_v1_resume(path, bak_path, out_error);
					return std::nullopt;
				}
				ResumeSnapshot snapshot = parse_resume_root(root);
				validate_resume_snapshot(snapshot, pack);
				return snapshot;
			}
			catch (const std::exception& err)
			{
				primary_error = path + ": " + err.what();
			}
		}

		if (has_backup)
		{
			try
			{
				const labrador::JsonDocument doc = codec::read_json_file_bounded(
					bak_path, max_resume_json_bytes, max_resume_json_nesting_depth);
				const labrador::JsonValue root = doc.root();
				if (is_legacy_v1_resume(root))
				{
					discard_legacy_v1_resume(path, bak_path, out_error);
					return std::nullopt;
				}
				ResumeSnapshot snapshot = parse_resume_root(root);
				validate_resume_snapshot(snapshot, pack);
				if (out_error != nullptr)
				{
					*out_error = has_primary
						? ("Primary resume snapshot was unreadable; restored backup. (" +
							primary_error + ")")
						: "Primary resume snapshot missing; restored backup.";
				}
				return snapshot;
			}
			catch (const std::exception& bak_err)
			{
				if (out_error != nullptr)
				{
					*out_error = has_primary
						? (primary_error + " | backup: " + bak_path + ": " + bak_err.what())
						: (bak_path + ": " + bak_err.what());
				}
				return std::nullopt;
			}
		}

		if (out_error != nullptr)
		{
			*out_error = primary_error;
		}
		return std::nullopt;
	}

	void save_resume_snapshot(const ResumeSnapshot& snapshot)
	{
		const std::string path = resume_snapshot_path(snapshot.pack_id);
		const std::string json = serialize_resume_snapshot(snapshot);
		rotate_verified_resume_backup(path, snapshot.pack_id);
		labrador::write_json_file(path.c_str(), json);
		labrador::sync_user_save_directory();
	}

	void clear_resume_snapshot(std::string_view pack_id)
	{
		const std::string path = resume_snapshot_path(pack_id);
		const std::string bak_path = codec::backup_path_for(path);
		std::error_code ec;
		std::filesystem::remove(labrador::path_from_utf8(path), ec);
		if (ec)
		{
			throw std::runtime_error(
				"Failed to delete resume snapshot '" + path + "': " + ec.message());
		}
		std::error_code bak_ec;
		std::filesystem::remove(labrador::path_from_utf8(bak_path), bak_ec);
		if (bak_ec)
		{
			throw std::runtime_error(
				"Failed to delete resume snapshot backup '" + bak_path + "': " + bak_ec.message());
		}
		labrador::sync_user_save_directory();
	}
}
