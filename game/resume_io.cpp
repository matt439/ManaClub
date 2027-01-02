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
#include <system_error>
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

		struct PathProbeResult
		{
			bool exists = false;
			std::string error;
		};

		struct QuarantineResult
		{
			bool quarantined = false;
			std::string path;
			std::string error;
		};

		std::string corrupt_path_for(const std::string& path)
		{
			return path + ".corrupt";
		}

		void append_error_detail(std::string& out, std::string_view detail)
		{
			if (detail.empty())
			{
				return;
			}
			if (!out.empty())
			{
				out += " | ";
			}
			out.append(detail);
		}

		bool is_not_found_error(const std::error_code& ec) noexcept
		{
			return ec == std::errc::no_such_file_or_directory;
		}

		PathProbeResult probe_resume_path(const std::string& path)
		{
			PathProbeResult result;
			const std::filesystem::path native = codec::normalize_path_for_symlink_check(
				labrador::path_from_utf8(codec::trim_trailing_separators(path)));
			std::error_code ec;
			const std::filesystem::file_status st =
				std::filesystem::symlink_status(native, ec);
			if (ec)
			{
				if (!is_not_found_error(ec))
				{
					result.error = ec.message();
				}
				return result;
			}
			result.exists = (st.type() != std::filesystem::file_type::not_found) ||
				codec::is_symlink_entry(native);
			return result;
		}

		std::string combine_probe_errors(
			const std::string& primary_path,
			const PathProbeResult& primary,
			const std::string& bak_path,
			const PathProbeResult& backup)
		{
			std::string combined;
			if (!primary.error.empty())
			{
				append_error_detail(
					combined,
					"Failed to inspect resume snapshot '" + primary_path + "': " + primary.error);
			}
			if (!backup.error.empty())
			{
				append_error_detail(
					combined,
					"Failed to inspect resume snapshot backup '" + bak_path + "': " + backup.error);
			}
			return combined;
		}

		QuarantineResult quarantine_corrupt_file(const std::string& path)
		{
			QuarantineResult result;
			const std::filesystem::path native = codec::normalize_path_for_symlink_check(
				labrador::path_from_utf8(codec::trim_trailing_separators(path)));
			std::error_code st_ec;
			const std::filesystem::file_status st =
				std::filesystem::symlink_status(native, st_ec);
			if (st_ec)
			{
				if (!is_not_found_error(st_ec))
				{
					result.error =
						"failed to inspect '" + path + "': " + st_ec.message();
				}
				return result;
			}
			if (st.type() == std::filesystem::file_type::not_found &&
				!codec::is_symlink_entry(native))
			{
				return result;
			}
			if (codec::is_symlink_entry(native) ||
				st.type() != std::filesystem::file_type::regular)
			{
				result.error = "'" + path + "' is not a regular file";
				return result;
			}

			const std::string dst_path = corrupt_path_for(path);
			const std::filesystem::path dst_native = codec::normalize_path_for_symlink_check(
				labrador::path_from_utf8(codec::trim_trailing_separators(dst_path)));
			std::error_code dst_ec;
			const std::filesystem::file_status dst_st =
				std::filesystem::symlink_status(dst_native, dst_ec);
			if (dst_ec && !is_not_found_error(dst_ec))
			{
				result.error =
					"failed to inspect quarantine path '" + dst_path + "': " + dst_ec.message();
				return result;
			}
			if (codec::is_symlink_entry(dst_native) ||
				(!dst_ec &&
					dst_st.type() != std::filesystem::file_type::not_found &&
					dst_st.type() != std::filesystem::file_type::regular))
			{
				result.error =
					"quarantine path '" + dst_path + "' is not a regular file";
				return result;
			}

			std::error_code size_ec;
			const std::uintmax_t file_bytes = std::filesystem::file_size(native, size_ec);
			std::error_code op_ec;
			if (!size_ec && file_bytes <= static_cast<std::uintmax_t>(max_resume_json_bytes))
			{
				std::filesystem::copy_file(
					native,
					dst_native,
					std::filesystem::copy_options::overwrite_existing,
					op_ec);
				if (op_ec)
				{
					result.error =
						"failed to copy '" + path + "' to '" + dst_path + "': " + op_ec.message();
					return result;
				}
			}
			else
			{
				// Avoid doubling disk usage when quarantining oversized or unsized corrupt files.
				std::filesystem::rename(native, dst_native, op_ec);
				if (op_ec)
				{
					result.error =
						"failed to move '" + path + "' to '" + dst_path + "': " + op_ec.message();
					return result;
				}
			}

			result.quarantined = true;
			result.path = dst_path;
			return result;
		}

		void rotate_verified_resume_backup(
			const std::string& path,
			std::string_view expected_pack_id)
		{
			const std::filesystem::path native = codec::normalize_path_for_symlink_check(
				labrador::path_from_utf8(codec::trim_trailing_separators(path)));
			std::error_code ec;
			const std::filesystem::file_status st =
				std::filesystem::symlink_status(native, ec);
			if (ec)
			{
				if (is_not_found_error(ec))
				{
					return;
				}
				throw std::runtime_error(
					"Failed to inspect existing resume snapshot '" + path + "': " + ec.message());
			}
			if (st.type() == std::filesystem::file_type::not_found &&
				!codec::is_symlink_entry(native))
			{
				return;
			}
			if (codec::is_symlink_entry(native) ||
				st.type() != std::filesystem::file_type::regular)
			{
				throw std::runtime_error(
					"Existing resume snapshot path '" + path + "' is not a regular file.");
			}

			std::string existing_text;
			bool existing_valid = false;
			try
			{
				const labrador::JsonDocument existing_doc = codec::read_json_file_bounded(
					path, max_resume_json_bytes, max_resume_json_nesting_depth, true,
					&existing_text);
				const ResumeSnapshot existing = parse_resume_root(existing_doc.root());
				existing_valid = (existing.pack_id == expected_pack_id);
			}
			catch (const std::exception&)
			{
				existing_valid = false;
			}

			if (!existing_valid)
			{
				// Never overwrite a valid .bak with unreadable, corrupt, or outdated resume data;
				// preserve a quarantined copy before the primary snapshot is overwritten.
				const QuarantineResult quarantine = quarantine_corrupt_file(path);
				if (quarantine.quarantined)
				{
					labrador::sync_user_save_directory();
				}
				if (!quarantine.error.empty())
				{
					throw std::runtime_error(
						"Failed to quarantine unreadable resume snapshot '" + path + "': " +
						quarantine.error);
				}
				return;
			}

			const std::string bak_path = codec::backup_path_for(path);
			labrador::write_json_file(bak_path.c_str(), existing_text);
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
			// backup first (so a partial failure cannot resurrect an older v1 .bak)
			// without touching campaign save.
			std::string rm_errors;
			std::error_code bak_ec;
			const bool bak_removed =
				std::filesystem::remove(labrador::path_from_utf8(bak_path), bak_ec);
			if (bak_ec && !is_not_found_error(bak_ec))
			{
				append_error_detail(
					rm_errors,
					"failed to remove '" + bak_path + "': " + bak_ec.message());
			}
			std::error_code rm_ec;
			const bool primary_removed =
				std::filesystem::remove(labrador::path_from_utf8(path), rm_ec);
			if (rm_ec && !is_not_found_error(rm_ec))
			{
				append_error_detail(
					rm_errors,
					"failed to remove '" + path + "': " + rm_ec.message());
			}
			if (bak_removed || primary_removed)
			{
				labrador::sync_user_save_directory();
			}
			if (out_error != nullptr)
			{
				if (rm_errors.empty())
				{
					*out_error =
						"Previous mid-duel snapshot (v1) was outdated and safely discarded.";
				}
				else
				{
					*out_error =
						"Previous mid-duel snapshot (v1) was outdated and could not be fully discarded. (" +
						rm_errors + ")";
				}
			}
		}

		void discard_legacy_v1_backup_only(
			const std::string& bak_path,
			const std::string& primary_error,
			std::string* out_error)
		{
			// Primary exists and failed independently; only remove the outdated v1 backup
			// without deleting primary, and preserve primary_error for diagnostics.
			std::error_code bak_ec;
			const bool bak_removed =
				std::filesystem::remove(labrador::path_from_utf8(bak_path), bak_ec);
			std::string rm_error;
			if (bak_ec && !is_not_found_error(bak_ec))
			{
				rm_error = "failed to remove '" + bak_path + "': " + bak_ec.message();
			}
			if (bak_removed)
			{
				labrador::sync_user_save_directory();
			}
			if (out_error != nullptr)
			{
				*out_error = primary_error;
				if (rm_error.empty())
				{
					append_error_detail(
						*out_error,
						"Outdated mid-duel backup snapshot (v1) was safely discarded.");
				}
				else
				{
					append_error_detail(
						*out_error,
						"Outdated mid-duel backup snapshot (v1) could not be discarded. (" +
						rm_error + ")");
				}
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
		labrador::JsonWriter writer(false);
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
		rules::ModifierFlags combined_cup_modifiers = snapshot.cup_modifiers;
		combined_cup_modifiers.add(snapshot.cup_modifier);
		{
			std::string conflict_reason;
			if (world::modifiers_conflict(combined_cup_modifiers, &conflict_reason))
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
			if (snapshot.duel_context.has_value() &&
				snapshot.duel_context->kind == DuelResumeKind::limited &&
				(snapshot.limited_run->finished ||
					snapshot.limited_run->stage != world::LimitedStage::gauntlet))
			{
				throw std::runtime_error(
					"Resume snapshot cannot have an active limited 'duel_context' when 'limited_run' is finished or not in gauntlet stage.");
			}
		}
		if (snapshot.tournament.has_value())
		{
			codec::validate_tournament_bracket(*snapshot.tournament, snapshot.duel_context, pack);
			combined_cup_modifiers.bits |= snapshot.tournament->locked_modifiers.bits;
			std::string conflict_reason;
			if (world::modifiers_conflict(combined_cup_modifiers, &conflict_reason))
			{
				throw std::runtime_error(
					"Resume snapshot field 'cup_modifiers' conflicts with 'tournament.locked_modifiers': " +
					conflict_reason);
			}
		}
	}

	bool resume_snapshot_exists(std::string_view pack_id)
	{
		const std::string path = resume_snapshot_path(pack_id);
		const std::string bak_path = codec::backup_path_for(path);
		const PathProbeResult primary = probe_resume_path(path);
		const PathProbeResult backup = probe_resume_path(bak_path);
		if (primary.exists || backup.exists)
		{
			return true;
		}
		const std::string probe_errors = combine_probe_errors(path, primary, bak_path, backup);
		if (!probe_errors.empty())
		{
			throw std::runtime_error(probe_errors);
		}
		return false;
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

		bool saw_primary = false;
		std::string primary_error;
		try
		{
			const std::optional<labrador::JsonDocument> doc =
				codec::read_optional_json_file_bounded(
					path, max_resume_json_bytes, max_resume_json_nesting_depth, true);
			if (doc.has_value())
			{
				saw_primary = true;
				const labrador::JsonValue root = doc->root();
				if (is_legacy_v1_resume(root))
				{
					discard_legacy_v1_resume(path, bak_path, out_error);
					return std::nullopt;
				}
				ResumeSnapshot snapshot = parse_resume_root(root);
				validate_resume_snapshot(snapshot, pack);
				return snapshot;
			}
		}
		catch (const std::exception& err)
		{
			saw_primary = true;
			primary_error = path + ": " + err.what();
		}

		try
		{
			const std::optional<labrador::JsonDocument> doc =
				codec::read_optional_json_file_bounded(
					bak_path, max_resume_json_bytes, max_resume_json_nesting_depth, true);
			if (doc.has_value())
			{
				const labrador::JsonValue root = doc->root();
				if (is_legacy_v1_resume(root))
				{
					if (saw_primary)
					{
						discard_legacy_v1_backup_only(bak_path, primary_error, out_error);
					}
					else
					{
						discard_legacy_v1_resume(path, bak_path, out_error);
					}
					return std::nullopt;
				}
				ResumeSnapshot snapshot = parse_resume_root(root);
				validate_resume_snapshot(snapshot, pack);
				if (out_error != nullptr)
				{
					*out_error = saw_primary
						? ("Primary resume snapshot was unreadable; restored backup. (" +
							primary_error + ")")
						: "Primary resume snapshot missing; restored backup.";
				}
				return snapshot;
			}
		}
		catch (const std::exception& bak_err)
		{
			if (out_error != nullptr)
			{
				*out_error = saw_primary
					? (primary_error + " | backup: " + bak_path + ": " + bak_err.what())
					: (bak_path + ": " + bak_err.what());
			}
			return std::nullopt;
		}

		if (saw_primary && out_error != nullptr)
		{
			*out_error = primary_error;
		}
		return std::nullopt;
	}

	void save_resume_snapshot(const ResumeSnapshot& snapshot)
	{
		const std::string path = resume_snapshot_path(snapshot.pack_id);
		std::string json;
		if (snapshot.match_state.has_value() &&
			snapshot.match_state->command_log.size() > codec::k_max_command_log_items)
		{
			ResumeSnapshot trimmed = snapshot;
			trimmed.match_state->command_log.clear();
			json = serialize_resume_snapshot(trimmed);
		}
		else
		{
			json = serialize_resume_snapshot(snapshot);
			if (snapshot.match_state.has_value() &&
				!snapshot.match_state->command_log.empty() &&
				json.size() > max_resume_json_bytes)
			{
				ResumeSnapshot trimmed = snapshot;
				trimmed.match_state->command_log.clear();
				json = serialize_resume_snapshot(trimmed);
			}
		}
		codec::check_json_depth_and_size(
			json, path, max_resume_json_bytes, max_resume_json_nesting_depth);
		rotate_verified_resume_backup(path, snapshot.pack_id);
		labrador::write_json_file(path.c_str(), json);
		labrador::sync_user_save_directory();
	}

	void clear_resume_snapshot(std::string_view pack_id)
	{
		const std::string path = resume_snapshot_path(pack_id);
		const std::string bak_path = codec::backup_path_for(path);

		// Remove backup first so a partial failure cannot resurrect an older .bak snapshot.
		std::error_code bak_ec;
		const bool bak_removed =
			std::filesystem::remove(labrador::path_from_utf8(bak_path), bak_ec);
		if (bak_ec && !is_not_found_error(bak_ec))
		{
			throw std::runtime_error(
				"Failed to delete resume snapshot backup '" + bak_path + "': " + bak_ec.message());
		}

		std::error_code ec;
		const bool primary_removed =
			std::filesystem::remove(labrador::path_from_utf8(path), ec);
		if (ec && !is_not_found_error(ec))
		{
			if (bak_removed)
			{
				labrador::sync_user_save_directory();
			}
			throw std::runtime_error(
				"Failed to delete resume snapshot '" + path + "': " + ec.message());
		}

		if (bak_removed || primary_removed)
		{
			labrador::sync_user_save_directory();
		}
	}
}
