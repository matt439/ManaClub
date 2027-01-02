#include "game/spire_io.h"

#include "engine/app/content_root.h"
#include "engine/assets/json.h"
#include "engine/core/file_path.h"
#include "game/hardened_fs.h"
#include "game/json_codec.h"

#include <cstddef>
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
	constexpr std::size_t k_max_spire_nodes = 256u;
	constexpr int k_max_spire_floors = 64;
	constexpr int k_max_spire_lanes = 32;

	void write_spire_node_kind(labrador::JsonWriter& w, std::string_view k,
							   const world::SpireNodeKind& kind)
	{
		w.key(k);
		w.string(world::to_string(kind));
	}

	void read_spire_node_kind(const labrador::JsonValue& n, const char* k,
							  world::SpireNodeKind& out, int /*version*/)
	{
		out = codec::parse_enum_field(n, k, world::parse_spire_node_kind);
	}

	struct SpireNodeDefSchema
	{
		static constexpr auto fields = std::make_tuple(
			codec::Field<world::SpireNodeDef, &world::SpireNodeDef::floor, 1>{"floor"},
			codec::Field<world::SpireNodeDef, &world::SpireNodeDef::lane, 1>{"lane"},
			codec::Field<world::SpireNodeDef, &world::SpireNodeDef::kind, 1>{
				"kind", codec::FieldPresence::required, write_spire_node_kind,
				read_spire_node_kind},
			codec::Field<world::SpireNodeDef, &world::SpireNodeDef::encounter_id, 1>{
				"encounter_id"},
			codec::Field<world::SpireNodeDef, &world::SpireNodeDef::label, 1>{"label"},
			codec::Field<world::SpireNodeDef, &world::SpireNodeDef::next_lanes, 1>{"next_lanes"},
			codec::Field<world::SpireNodeDef, &world::SpireNodeDef::cleared, 1>{"cleared"});
	};

	void write_spire_nodes(labrador::JsonWriter& w, std::string_view k,
						   const std::vector<world::SpireNodeDef>& nodes)
	{
		w.key(k);
		w.begin_array();
		for (const world::SpireNodeDef& node : nodes)
		{
			w.begin_object();
			codec::write_fields<SpireNodeDefSchema>(w, node, current_spire_run_schema_version);
			w.end_object();
		}
		w.end_array();
	}

	void read_spire_nodes(const labrador::JsonValue& n, const char* k,
						  std::vector<world::SpireNodeDef>& out, int version)
	{
		const labrador::JsonValue arr = n.array(k);
		codec::require_element_limit(arr, arr.size(), k_max_spire_nodes, k);
		out.clear();
		out.reserve(arr.size());
		for (std::size_t i = 0; i < arr.size(); ++i)
		{
			const labrador::JsonValue node_val = arr.at(i);
			codec::reject_unknown_keys_for_version<1, current_spire_run_schema_version,
												   SpireNodeDefSchema>(node_val, version);
			world::SpireNodeDef node;
			codec::read_fields<SpireNodeDefSchema>(node_val, node, version);
			out.push_back(std::move(node));
		}
	}

	struct SpireRunStateSchema
	{
		static constexpr auto fields = std::make_tuple(
			codec::Field<world::SpireRunState, &world::SpireRunState::schema_version, 1>{
				"schema_version"},
			codec::Field<world::SpireRunState, &world::SpireRunState::pack_id, 1>{"pack_id"},
			codec::Field<world::SpireRunState, &world::SpireRunState::seed, 1>{"seed"},
			codec::Field<world::SpireRunState, &world::SpireRunState::current_floor, 1>{
				"current_floor"},
			codec::Field<world::SpireRunState, &world::SpireRunState::current_lane, 1>{
				"current_lane"},
			codec::Field<world::SpireRunState, &world::SpireRunState::total_floors, 1>{
				"total_floors"},
			codec::Field<world::SpireRunState, &world::SpireRunState::player_hp, 1>{"player_hp"},
			codec::Field<world::SpireRunState, &world::SpireRunState::max_hp, 1>{"max_hp"},
			codec::Field<world::SpireRunState, &world::SpireRunState::spire_gold, 1>{"spire_gold"},
			codec::Field<world::SpireRunState, &world::SpireRunState::deck_cards, 1>{"deck_cards"},
			codec::Field<world::SpireRunState, &world::SpireRunState::relic_ids, 1>{"relic_ids"},
			codec::Field<world::SpireRunState, &world::SpireRunState::nodes, 1>{
				"nodes", codec::FieldPresence::required, write_spire_nodes, read_spire_nodes},
			codec::Field<world::SpireRunState, &world::SpireRunState::awaiting_reward, 1>{
				"awaiting_reward"},
			codec::Field<world::SpireRunState, &world::SpireRunState::reward_card_choices, 1>{
				"reward_card_choices"},
			codec::Field<world::SpireRunState, &world::SpireRunState::reward_relic_choices, 1>{
				"reward_relic_choices"},
			codec::Field<world::SpireRunState, &world::SpireRunState::merchant_relic_ids, 1>{
				"merchant_relic_ids"},
			codec::Field<world::SpireRunState, &world::SpireRunState::merchant_card_ids, 1>{
				"merchant_card_ids"},
			codec::Field<world::SpireRunState, &world::SpireRunState::finished, 1>{"finished"},
			codec::Field<world::SpireRunState, &world::SpireRunState::won, 1>{"won"},
			codec::Field<world::SpireRunState, &world::SpireRunState::active_node_index, 1>{
				"active_node_index"});
	};

	world::SpireRunState parse_spire_root(const labrador::JsonValue& root)
	{
		const int version = root.integer("schema_version");
		if (version != current_spire_run_schema_version)
		{
			throw std::runtime_error(root.where() + ": unsupported spire_run schema_version " +
									 std::to_string(version) + " (expected " +
									 std::to_string(current_spire_run_schema_version) + ").");
		}
		codec::reject_unknown_keys_for_version<1, current_spire_run_schema_version,
											   SpireRunStateSchema>(root, version);
		world::SpireRunState run;
		codec::read_fields<SpireRunStateSchema>(root, run, version);
		return run;
	}

	bool is_valid_spire_node_kind(world::SpireNodeKind kind) noexcept
	{
		switch (kind)
		{
		case world::SpireNodeKind::battle:
		case world::SpireNodeKind::elite:
		case world::SpireNodeKind::rest_camp:
		case world::SpireNodeKind::relic_shrine:
		case world::SpireNodeKind::card_draft:
		case world::SpireNodeKind::merchant:
		case world::SpireNodeKind::boss:
			return true;
		}
		return false;
	}

	void validate_spire_card_list(const world::PackData& pack,
								  const std::vector<std::string>& cards, std::string_view prefix)
	{
		for (std::size_t i = 0; i < cards.size(); ++i)
		{
			if (cards[i].empty() || world::find_card(pack, cards[i]) == nullptr)
			{
				throw std::runtime_error("Spire run field '" + std::string(prefix) + "[" +
										 std::to_string(i) + "]' references unknown card_id '" +
										 cards[i] + "' for pack '" + pack.id + "'.");
			}
		}
	}

	void validate_spire_relic_list(const world::PackData& pack,
								   const std::vector<std::string>& relics, std::string_view prefix)
	{
		const std::vector<world::SpireRelicDef>& fallbacks = world::default_spire_relics();
		for (std::size_t i = 0; i < relics.size(); ++i)
		{
			const std::string& id = relics[i];
			const bool found =
				!id.empty() && (world::find_spire_relic(pack.spire_relics, id) != nullptr ||
								world::find_spire_relic(fallbacks, id) != nullptr);
			if (!found)
			{
				throw std::runtime_error("Spire run field '" + std::string(prefix) + "[" +
										 std::to_string(i) + "]' references unknown relic_id '" +
										 id + "' for pack '" + pack.id + "'.");
			}
		}
	}

	struct PathProbeResult
	{
		bool exists = false;
		std::string error;
	};

	PathProbeResult probe_spire_path(const std::string& path)
	{
		PathProbeResult result;
		const std::filesystem::path native = codec::normalize_path_for_symlink_check(
			labrador::path_from_utf8(codec::trim_trailing_separators(path)));
		std::error_code ec;
		const std::filesystem::file_status st = std::filesystem::symlink_status(native, ec);
		if (ec)
		{
			if (!fs_hardening::is_not_found_error(ec))
			{
				result.error = ec.message();
			}
			return result;
		}
		result.exists =
			(st.type() != std::filesystem::file_type::not_found) || codec::is_symlink_entry(native);
		return result;
	}

	void rotate_verified_spire_backup(const std::string& path, std::string_view expected_pack_id)
	{
		const std::filesystem::path native = codec::normalize_path_for_symlink_check(
			labrador::path_from_utf8(codec::trim_trailing_separators(path)));
		std::error_code ec;
		const std::filesystem::file_status st = std::filesystem::symlink_status(native, ec);
		if (ec)
		{
			if (fs_hardening::is_not_found_error(ec))
			{
				return;
			}
			throw std::runtime_error("Failed to inspect existing spire run '" + path +
									 "': " + ec.message());
		}
		if (st.type() == std::filesystem::file_type::not_found && !codec::is_symlink_entry(native))
		{
			return;
		}
		if (codec::is_symlink_entry(native) || st.type() != std::filesystem::file_type::regular)
		{
			throw std::runtime_error("Existing spire run path '" + path +
									 "' is not a regular file.");
		}

		std::string existing_text;
		bool existing_valid = false;
		try
		{
			const labrador::JsonDocument existing_doc = codec::read_json_file_bounded(
				path, max_spire_run_json_bytes, max_spire_run_json_nesting_depth, true,
				&existing_text);
			const world::SpireRunState existing = parse_spire_root(existing_doc.root());
			existing_valid = (existing.pack_id == expected_pack_id);
		}
		catch (const std::exception&)
		{
			existing_valid = false;
		}

		if (!existing_valid)
		{
			const fs_hardening::QuarantineResult quarantine =
				fs_hardening::quarantine_corrupt_file(path, max_spire_run_json_bytes);
			if (quarantine.quarantined)
			{
				labrador::sync_user_save_directory();
			}
			if (!quarantine.error.empty())
			{
				throw std::runtime_error("Failed to quarantine unreadable spire run '" + path +
										 "': " + quarantine.error);
			}
			return;
		}

		const std::string bak_path = codec::backup_path_for(path);
		fs_hardening::write_json_file_atomic_hardened(bak_path, existing_text);
	}
} // namespace

namespace
{
	// Pack-independent invariants: safe to enforce before writing or rotating a backup, when
	// the caller has no PackData handy.
	void validate_spire_run_invariants(const world::SpireRunState& run)
	{
		if (run.schema_version != current_spire_run_schema_version)
		{
			throw std::runtime_error("Spire run field 'schema_version' is " +
									 std::to_string(run.schema_version) + " (expected " +
									 std::to_string(current_spire_run_schema_version) + ").");
		}
		if (!world::is_valid_slug(run.pack_id))
		{
			throw std::runtime_error("Spire run field 'pack_id' '" + run.pack_id +
									 "' is not a valid slug.");
		}
		if (run.total_floors < 1 || run.total_floors > k_max_spire_floors)
		{
			throw std::runtime_error("Spire run field 'total_floors' is " +
									 std::to_string(run.total_floors) + " (expected [1, " +
									 std::to_string(k_max_spire_floors) + "]).");
		}
		if (run.current_floor < 0 || run.current_floor > run.total_floors)
		{
			throw std::runtime_error("Spire run field 'current_floor' is " +
									 std::to_string(run.current_floor) + " (expected [0, " +
									 std::to_string(run.total_floors) + "]).");
		}
		if (run.current_lane < 0 || run.current_lane > k_max_spire_lanes)
		{
			throw std::runtime_error("Spire run field 'current_lane' is " +
									 std::to_string(run.current_lane) + " (expected [0, " +
									 std::to_string(k_max_spire_lanes) + "]).");
		}
		if (run.max_hp < 1 || run.max_hp > 10000)
		{
			throw std::runtime_error("Spire run field 'max_hp' is " + std::to_string(run.max_hp) +
									 " (expected [1, 10000]).");
		}
		if (run.player_hp < 0 || run.player_hp > run.max_hp)
		{
			throw std::runtime_error("Spire run field 'player_hp' is " +
									 std::to_string(run.player_hp) + " (expected [0, " +
									 std::to_string(run.max_hp) + "]).");
		}
		if (run.spire_gold < 0)
		{
			throw std::runtime_error("Spire run field 'spire_gold' must be >= 0 (got " +
									 std::to_string(run.spire_gold) + ").");
		}
		if (run.won && !run.finished)
		{
			throw std::runtime_error("Spire run cannot have 'won' true while 'finished' is false.");
		}
		if (run.nodes.size() > k_max_spire_nodes)
		{
			throw std::runtime_error("Spire run field 'nodes' size " +
									 std::to_string(run.nodes.size()) + " exceeds limit of " +
									 std::to_string(k_max_spire_nodes) + ".");
		}
		if (run.active_node_index < -1 ||
			(run.active_node_index >= 0 &&
			 static_cast<std::size_t>(run.active_node_index) >= run.nodes.size()))
		{
			throw std::runtime_error("Spire run field 'active_node_index' (" +
									 std::to_string(run.active_node_index) + ") is out of range.");
		}
		for (std::size_t i = 0; i < run.nodes.size(); ++i)
		{
			const world::SpireNodeDef& node = run.nodes[i];
			const std::string prefix = "nodes[" + std::to_string(i) + "]";
			if (!is_valid_spire_node_kind(node.kind))
			{
				throw std::runtime_error("Spire run field '" + prefix +
										 ".kind' has invalid value.");
			}
			if (node.floor < 0 || node.floor >= run.total_floors)
			{
				throw std::runtime_error("Spire run field '" + prefix + ".floor' is " +
										 std::to_string(node.floor) + " (expected [0, " +
										 std::to_string(run.total_floors) + ")).");
			}
			if (node.lane < 0 || node.lane > k_max_spire_lanes)
			{
				throw std::runtime_error("Spire run field '" + prefix + ".lane' is " +
										 std::to_string(node.lane) + " (expected [0, " +
										 std::to_string(k_max_spire_lanes) + "]).");
			}
			if (node.next_lanes.size() > static_cast<std::size_t>(k_max_spire_lanes))
			{
				throw std::runtime_error("Spire run field '" + prefix +
										 ".next_lanes' exceeds limit.");
			}
			for (std::size_t j = 0; j < node.next_lanes.size(); ++j)
			{
				if (node.next_lanes[j] < 0 || node.next_lanes[j] > k_max_spire_lanes)
				{
					throw std::runtime_error("Spire run field '" + prefix + ".next_lanes[" +
											 std::to_string(j) + "]' out of range.");
				}
			}
		}
	}
} // namespace

std::string spire_run_path(std::string_view pack_id)
{
	if (!world::is_valid_slug(pack_id))
	{
		throw std::runtime_error("Invalid spire_run pack_id '" + std::string(pack_id) +
								 "': must be a valid ASCII slug ([a-z0-9_-]+, 1.." +
								 std::to_string(world::max_slug_length) + " chars).");
	}
	const std::string dir = labrador::user_save_directory("ManaClub");
	return dir + "spire_run_" + std::string(pack_id) + ".json";
}

std::string serialize_spire_run(const world::SpireRunState& run)
{
	labrador::JsonWriter writer(false);
	writer.begin_object();
	codec::write_fields<SpireRunStateSchema>(writer, run, current_spire_run_schema_version,
											 current_spire_run_schema_version);
	writer.end_object();
	return writer.finish();
}

world::SpireRunState parse_spire_run(std::string_view json, std::string_view source_name)
{
	codec::check_json_depth_and_size(json, source_name, max_spire_run_json_bytes,
									 max_spire_run_json_nesting_depth);
	const labrador::JsonDocument doc = labrador::parse_json(json, std::string(source_name));
	return parse_spire_root(doc.root());
}

void validate_spire_run(const world::SpireRunState& run, const world::PackData& pack)
{
	validate_spire_run_invariants(run);
	if (run.pack_id != pack.id)
	{
		throw std::runtime_error("Spire run field 'pack_id' is '" + run.pack_id +
								 "', which does not match active pack '" + pack.id + "'.");
	}
	validate_spire_card_list(pack, run.deck_cards, "deck_cards");
	validate_spire_card_list(pack, run.reward_card_choices, "reward_card_choices");
	validate_spire_card_list(pack, run.merchant_card_ids, "merchant_card_ids");
	validate_spire_relic_list(pack, run.relic_ids, "relic_ids");
	validate_spire_relic_list(pack, run.reward_relic_choices, "reward_relic_choices");
	validate_spire_relic_list(pack, run.merchant_relic_ids, "merchant_relic_ids");
}

bool spire_run_exists(std::string_view pack_id)
{
	const std::string path = spire_run_path(pack_id);
	const std::string bak_path = codec::backup_path_for(path);
	const PathProbeResult primary = probe_spire_path(path);
	const PathProbeResult backup = probe_spire_path(bak_path);
	if (primary.exists || backup.exists)
	{
		return true;
	}
	if (!primary.error.empty() || !backup.error.empty())
	{
		throw std::runtime_error("Failed to inspect spire run files for '" + std::string(pack_id) +
								 "': " + primary.error +
								 (!primary.error.empty() && !backup.error.empty() ? " | " : "") +
								 backup.error);
	}
	return false;
}

std::optional<world::SpireRunState> load_spire_run(const world::PackData& pack,
												   std::string* out_error)
{
	if (out_error != nullptr)
	{
		out_error->clear();
	}
	const std::string path = spire_run_path(pack.id);
	const std::string bak_path = codec::backup_path_for(path);

	bool saw_primary = false;
	std::string primary_error;
	try
	{
		const std::optional<labrador::JsonDocument> doc = codec::read_optional_json_file_bounded(
			path, max_spire_run_json_bytes, max_spire_run_json_nesting_depth, true);
		if (doc.has_value())
		{
			saw_primary = true;
			world::SpireRunState run = parse_spire_root(doc->root());
			validate_spire_run(run, pack);
			return run;
		}
	}
	catch (const std::exception& err)
	{
		saw_primary = true;
		primary_error = path + ": " + err.what();
	}

	try
	{
		const std::optional<labrador::JsonDocument> doc = codec::read_optional_json_file_bounded(
			bak_path, max_spire_run_json_bytes, max_spire_run_json_nesting_depth, true);
		if (doc.has_value())
		{
			world::SpireRunState run = parse_spire_root(doc->root());
			validate_spire_run(run, pack);
			if (out_error != nullptr)
			{
				*out_error = saw_primary ? ("Primary spire run was unreadable; restored backup. (" +
											primary_error + ")")
										 : "Primary spire run missing; restored backup.";
			}
			return run;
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

void save_spire_run(const world::SpireRunState& run)
{
	const std::string path = spire_run_path(run.pack_id);
	const std::string json = serialize_spire_run(run);
	codec::check_json_depth_and_size(json, path, max_spire_run_json_bytes,
									 max_spire_run_json_nesting_depth);
	// Refuse to persist (or rotate a backup for) a structurally invalid run.
	validate_spire_run_invariants(run);
	rotate_verified_spire_backup(path, run.pack_id);
	fs_hardening::write_json_file_atomic_hardened(path, json);
	labrador::sync_user_save_directory();
}

void clear_spire_run(std::string_view pack_id)
{
	const std::string path = spire_run_path(pack_id);
	const std::string bak_path = codec::backup_path_for(path);

	std::error_code bak_ec;
	const bool bak_removed = std::filesystem::remove(labrador::path_from_utf8(bak_path), bak_ec);
	if (bak_ec && !fs_hardening::is_not_found_error(bak_ec))
	{
		throw std::runtime_error("Failed to delete spire run backup '" + bak_path +
								 "': " + bak_ec.message());
	}

	std::error_code ec;
	const bool primary_removed = std::filesystem::remove(labrador::path_from_utf8(path), ec);
	if (ec && !fs_hardening::is_not_found_error(ec))
	{
		if (bak_removed)
		{
			labrador::sync_user_save_directory();
		}
		throw std::runtime_error("Failed to delete spire run '" + path + "': " + ec.message());
	}

	if (bak_removed || primary_removed)
	{
		labrador::sync_user_save_directory();
	}
}
} // namespace manaclub::game
