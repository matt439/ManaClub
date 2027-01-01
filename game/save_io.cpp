#include "game/save_io.h"

#include "engine/app/content_root.h"
#include "engine/assets/json.h"
#include "engine/core/file_path.h"
#include "game/json_codec.h"

#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <map>
#include <optional>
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
		void write_display_filter(
			labrador::JsonWriter& writer,
			std::string_view key,
			const world::DisplayFilter& filter)
		{
			writer.key(key);
			writer.string(world::to_string(filter));
		}

		void read_display_filter(
			const labrador::JsonValue& node,
			const char* key,
			world::DisplayFilter& out,
			int /*version*/)
		{
			out = codec::parse_enum_field(node, key, world::parse_display_filter);
		}

		void write_ai_speed(
			labrador::JsonWriter& writer,
			std::string_view key,
			const world::AiSpeed& speed)
		{
			writer.key(key);
			writer.string(world::to_string(speed));
		}

		void read_ai_speed(
			const labrador::JsonValue& node,
			const char* key,
			world::AiSpeed& out,
			int /*version*/)
		{
			out = codec::parse_enum_field(node, key, world::parse_ai_speed);
		}

		void write_bounty_kind(
			labrador::JsonWriter& writer,
			std::string_view key,
			const world::BountyKind& kind)
		{
			writer.key(key);
			writer.string(world::to_string(kind));
		}

		void read_bounty_kind(
			const labrador::JsonValue& node,
			const char* key,
			world::BountyKind& out,
			int /*version*/)
		{
			out = codec::parse_enum_field(node, key, world::parse_bounty_kind);
		}

		void write_opt_predicate(
			labrador::JsonWriter& writer,
			std::string_view key,
			const std::optional<world::ProgressionPredicate>& pred)
		{
			if (pred.has_value())
			{
				writer.key(key);
				codec::write_progression_predicate(writer, *pred);
			}
		}

		void read_opt_predicate(
			const labrador::JsonValue& node,
			const char* key,
			std::optional<world::ProgressionPredicate>& out,
			int /*version*/)
		{
			out = codec::read_progression_predicate(node.object(key));
		}

		void read_collection_map(
			const labrador::JsonValue& node,
			const char* key,
			std::map<std::string, int>& out,
			int /*version*/)
		{
			out = codec::read_string_int_map(node, key, codec::k_max_collection_entries);
		}

		struct CustomDeckSchema
		{
			static constexpr auto fields = std::make_tuple(
				codec::Field<world::CustomDeck, &world::CustomDeck::name, 2>{ "name" },
				codec::Field<world::CustomDeck, &world::CustomDeck::entries, 2>{ "cards" },
				codec::Field<world::CustomDeck, &world::CustomDeck::sideboard, 8>{
					"sideboard", codec::FieldPresence::optional });
		};

		void write_custom_decks(
			labrador::JsonWriter& writer,
			std::string_view key,
			const std::vector<world::CustomDeck>& decks)
		{
			writer.key(key);
			writer.begin_array();
			for (const world::CustomDeck& deck : decks)
			{
				writer.begin_object();
				codec::write_fields<CustomDeckSchema>(
					writer, deck, world::current_save_schema_version);
				writer.end_object();
			}
			writer.end_array();
		}

		void read_custom_decks(
			const labrador::JsonValue& node,
			const char* key,
			std::vector<world::CustomDeck>& out,
			int version)
		{
			const labrador::JsonValue arr = node.array(key);
			codec::require_element_limit(arr, arr.size(), codec::k_max_custom_decks, "custom_decks");
			out.clear();
			out.reserve(arr.size());
			for (std::size_t i = 0; i < arr.size(); ++i)
			{
				const labrador::JsonValue deck_node = arr.at(i);
				codec::reject_unknown_keys_for_version<2, world::current_save_schema_version, CustomDeckSchema>(
					deck_node, version);
				world::CustomDeck deck;
				codec::read_fields<CustomDeckSchema>(deck_node, deck, version);
				out.push_back(std::move(deck));
			}
		}

		struct ActiveBountySchema
		{
			static constexpr auto fields = std::make_tuple(
				codec::Field<world::ActiveBounty, &world::ActiveBounty::id, 5>{ "id" },
				codec::Field<world::ActiveBounty, &world::ActiveBounty::kind, 5>{
					"kind", codec::FieldPresence::required, write_bounty_kind, read_bounty_kind },
				codec::Field<world::ActiveBounty, &world::ActiveBounty::label, 5>{
					"label", codec::FieldPresence::optional },
				codec::Field<world::ActiveBounty, &world::ActiveBounty::target_value, 5>{ "target_value" },
				codec::Field<world::ActiveBounty, &world::ActiveBounty::progress, 5>{ "progress" },
				codec::Field<world::ActiveBounty, &world::ActiveBounty::reward_currency, 5>{ "reward_currency" },
				codec::Field<world::ActiveBounty, &world::ActiveBounty::completed, 5>{ "completed" },
				codec::Field<world::ActiveBounty, &world::ActiveBounty::template_id, 8>{
					"template_id", codec::FieldPresence::optional_omit_default },
				codec::Field<world::ActiveBounty, &world::ActiveBounty::predicate, 8>{
					"predicate", codec::FieldPresence::optional_omit_default,
					write_opt_predicate, read_opt_predicate });
		};

		void write_active_bounties(
			labrador::JsonWriter& writer,
			std::string_view key,
			const std::vector<world::ActiveBounty>& bounties)
		{
			writer.key(key);
			writer.begin_array();
			for (const world::ActiveBounty& bounty : bounties)
			{
				writer.begin_object();
				codec::write_fields<ActiveBountySchema>(
					writer, bounty, world::current_save_schema_version);
				writer.end_object();
			}
			writer.end_array();
		}

		void read_active_bounties(
			const labrador::JsonValue& node,
			const char* key,
			std::vector<world::ActiveBounty>& out,
			int version)
		{
			const labrador::JsonValue arr = node.array(key);
			codec::require_element_limit(
				arr, arr.size(), codec::k_max_active_bounties, "active_bounties");
			out.clear();
			out.reserve(arr.size());
			for (std::size_t i = 0; i < arr.size(); ++i)
			{
				const labrador::JsonValue bnode = arr.at(i);
				codec::reject_unknown_keys_for_version<5, world::current_save_schema_version, ActiveBountySchema>(
					bnode, version);
				world::ActiveBounty bounty;
				codec::read_fields<ActiveBountySchema>(bnode, bounty, version);
				out.push_back(std::move(bounty));
			}
		}

		struct RivalProgressSchema
		{
			static constexpr auto fields = std::make_tuple(
				codec::Field<world::RivalProgress, &world::RivalProgress::current_stage, 8>{ "current_stage" },
				codec::Field<world::RivalProgress, &world::RivalProgress::wins, 8>{ "wins" },
				codec::Field<world::RivalProgress, &world::RivalProgress::losses, 8>{ "losses" },
				codec::Field<world::RivalProgress, &world::RivalProgress::highest_stage_won, 8>{ "highest_stage_won" },
				codec::Field<world::RivalProgress, &world::RivalProgress::last_match_lost, 8>{ "last_match_lost" });
		};

		void write_rival_progress_map(
			labrador::JsonWriter& writer,
			std::string_view key,
			const std::map<std::string, world::RivalProgress>& items)
		{
			writer.key(key);
			writer.begin_object();
			for (const auto& [rival_id, prog] : items)
			{
				writer.key(rival_id);
				writer.begin_object();
				codec::write_fields<RivalProgressSchema>(
					writer, prog, world::current_save_schema_version);
				writer.end_object();
			}
			writer.end_object();
		}

		void read_rival_progress_map(
			const labrador::JsonValue& node,
			const char* key,
			std::map<std::string, world::RivalProgress>& out,
			int version)
		{
			const labrador::JsonValue obj = node.object(key);
			const std::vector<std::string> keys = obj.keys();
			codec::require_element_limit(obj, keys.size(), codec::k_max_map_entries, key);
			out.clear();
			for (const std::string& rival_id : keys)
			{
				if (rival_id.empty() || rival_id.find('\0') != std::string::npos)
				{
					throw std::runtime_error(
						obj.where() + ": rival_stage_progress key must be non-empty without NUL bytes.");
				}
				const labrador::JsonValue pnode = obj.object(rival_id.c_str());
				codec::reject_unknown_keys_for_version<8, world::current_save_schema_version, RivalProgressSchema>(
					pnode, version);
				world::RivalProgress prog;
				codec::read_fields<RivalProgressSchema>(pnode, prog, version);
				out[rival_id] = prog;
			}
		}

		struct CampaignSaveSchema
		{
			static constexpr auto fields = std::make_tuple(
				// v1 (9 fields)
				codec::Field<world::CampaignSave, &world::CampaignSave::schema_version, 1>{ "schema_version" },
				codec::Field<world::CampaignSave, &world::CampaignSave::pack_id, 1>{ "pack_id" },
				codec::Field<world::CampaignSave, &world::CampaignSave::selected_deck_id, 1>{ "selected_deck_id" },
				codec::Field<world::CampaignSave, &world::CampaignSave::currency, 1>{ "currency" },
				codec::Field<world::CampaignSave, &world::CampaignSave::wins, 1>{ "wins" },
				codec::Field<world::CampaignSave, &world::CampaignSave::losses, 1>{ "losses" },
				codec::Field<world::CampaignSave, &world::CampaignSave::draws, 1>{ "draws" },
				codec::Field<world::CampaignSave, &world::CampaignSave::defeated_npc_ids, 1>{ "defeated_npc_ids" },
				codec::Field<world::CampaignSave, &world::CampaignSave::earned_badge_club_ids, 1>{ "earned_badge_club_ids" },
				// v2 (+8 = 17 fields)
				codec::Field<world::CampaignSave, &world::CampaignSave::collection, 2>{
					"collection", codec::FieldPresence::required, nullptr, read_collection_map },
				codec::Field<world::CampaignSave, &world::CampaignSave::custom_decks, 2>{
					"custom_decks", codec::FieldPresence::required, write_custom_decks, read_custom_decks },
				codec::Field<world::CampaignSave, &world::CampaignSave::active_deck_slot, 2>{ "active_deck_slot" },
				codec::Field<world::CampaignSave, &world::CampaignSave::pending_bonus_boosters, 2>{ "pending_bonus_boosters" },
				codec::Field<world::CampaignSave, &world::CampaignSave::champion_defeated, 2>{ "champion_defeated" },
				codec::Field<world::CampaignSave, &world::CampaignSave::sfx_volume, 2>{ "sfx_volume" },
				codec::Field<world::CampaignSave, &world::CampaignSave::music_volume, 2>{ "music_volume" },
				codec::Field<world::CampaignSave, &world::CampaignSave::muted, 2>{ "muted" },
				// v3 (+10 = 27 fields)
				codec::Field<world::CampaignSave, &world::CampaignSave::display_filter, 3>{
					"display_filter", codec::FieldPresence::required, write_display_filter, read_display_filter },
				codec::Field<world::CampaignSave, &world::CampaignSave::reduce_motion, 3>{ "reduce_motion" },
				codec::Field<world::CampaignSave, &world::CampaignSave::tournaments_won, 3>{ "tournaments_won" },
				codec::Field<world::CampaignSave, &world::CampaignSave::best_tournament_round, 3>{ "best_tournament_round" },
				codec::Field<world::CampaignSave, &world::CampaignSave::current_win_streak, 3>{ "current_win_streak" },
				codec::Field<world::CampaignSave, &world::CampaignSave::best_win_streak, 3>{ "best_win_streak" },
				codec::Field<world::CampaignSave, &world::CampaignSave::total_damage_dealt, 3>{ "total_damage_dealt" },
				codec::Field<world::CampaignSave, &world::CampaignSave::total_spells_cast, 3>{ "total_spells_cast" },
				codec::Field<world::CampaignSave, &world::CampaignSave::total_creatures_summoned, 3>{ "total_creatures_summoned" },
				codec::Field<world::CampaignSave, &world::CampaignSave::rematch_defeated_npc_ids, 3>{ "rematch_defeated_npc_ids" },
				// v4 (+5 = 32 fields)
				codec::Field<world::CampaignSave, &world::CampaignSave::ai_speed, 4>{
					"ai_speed", codec::FieldPresence::required, write_ai_speed, read_ai_speed },
				codec::Field<world::CampaignSave, &world::CampaignSave::solved_puzzle_ids, 4>{ "solved_puzzle_ids" },
				codec::Field<world::CampaignSave, &world::CampaignSave::limited_runs_completed, 4>{ "limited_runs_completed" },
				codec::Field<world::CampaignSave, &world::CampaignSave::limited_trophies, 4>{ "limited_trophies" },
				codec::Field<world::CampaignSave, &world::CampaignSave::best_limited_wins, 4>{ "best_limited_wins" },
				// v5 (+7 = 39 fields)
				codec::Field<world::CampaignSave, &world::CampaignSave::unlocked_achievement_ids, 5>{ "unlocked_achievement_ids" },
				codec::Field<world::CampaignSave, &world::CampaignSave::active_bounties, 5>{
					"active_bounties", codec::FieldPresence::required, write_active_bounties, read_active_bounties },
				codec::Field<world::CampaignSave, &world::CampaignSave::bounty_rotation_seed, 5>{ "bounty_rotation_seed" },
				codec::Field<world::CampaignSave, &world::CampaignSave::bounty_reroll_available, 5>{ "bounty_reroll_available" },
				codec::Field<world::CampaignSave, &world::CampaignSave::bounties_completed, 5>{ "bounties_completed" },
				codec::Field<world::CampaignSave, &world::CampaignSave::skirmishes_played, 5>{ "skirmishes_played" },
				codec::Field<world::CampaignSave, &world::CampaignSave::modifier_cups_won, 5>{ "modifier_cups_won" },
				// v6 (+2 = 41 fields)
				codec::Field<world::CampaignSave, &world::CampaignSave::colorblind_mode, 6>{ "colorblind_mode" },
				codec::Field<world::CampaignSave, &world::CampaignSave::rumble_enabled, 6>{ "rumble_enabled" },
				// v7 (+3 = 44 fields)
				codec::Field<world::CampaignSave, &world::CampaignSave::bounty_streak, 7>{ "bounty_streak" },
				codec::Field<world::CampaignSave, &world::CampaignSave::pity_uncommon, 7>{ "pity_uncommon" },
				codec::Field<world::CampaignSave, &world::CampaignSave::pity_rare, 7>{ "pity_rare" },
				// v8 (+21 = 65 fields)
				codec::Field<world::CampaignSave, &world::CampaignSave::crafting_shards, 8>{ "crafting_shards" },
				codec::Field<world::CampaignSave, &world::CampaignSave::shop_rotation_seed, 8>{ "shop_rotation_seed" },
				codec::Field<world::CampaignSave, &world::CampaignSave::duels_since_shop_refresh, 8>{ "duels_since_shop_refresh" },
				codec::Field<world::CampaignSave, &world::CampaignSave::purchased_shop_deals, 8>{
					"purchased_shop_deals", codec::FieldPresence::optional },
				codec::Field<world::CampaignSave, &world::CampaignSave::completed_quest_ids, 8>{ "completed_quest_ids" },
				codec::Field<world::CampaignSave, &world::CampaignSave::quest_progress, 8>{ "quest_progress" },
				codec::Field<world::CampaignSave, &world::CampaignSave::unlocked_cosmetic_ids, 8>{ "unlocked_cosmetic_ids" },
				codec::Field<world::CampaignSave, &world::CampaignSave::foil_card_ids, 8>{ "foil_card_ids" },
				codec::Field<world::CampaignSave, &world::CampaignSave::equipped_playmat_id, 8>{ "equipped_playmat_id" },
				codec::Field<world::CampaignSave, &world::CampaignSave::equipped_card_back_id, 8>{ "equipped_card_back_id" },
				codec::Field<world::CampaignSave, &world::CampaignSave::equipped_avatar_id, 8>{ "equipped_avatar_id" },
				codec::Field<world::CampaignSave, &world::CampaignSave::rival_stage_progress, 8>{
					"rival_stage_progress", codec::FieldPresence::required,
					write_rival_progress_map, read_rival_progress_map },
				codec::Field<world::CampaignSave, &world::CampaignSave::puzzle_best_actions, 8>{ "puzzle_best_actions" },
				codec::Field<world::CampaignSave, &world::CampaignSave::sfx_muted, 8>{ "sfx_muted" },
				codec::Field<world::CampaignSave, &world::CampaignSave::music_muted, 8>{ "music_muted" },
				codec::Field<world::CampaignSave, &world::CampaignSave::high_contrast, 8>{ "high_contrast" },
				codec::Field<world::CampaignSave, &world::CampaignSave::large_text, 8>{ "large_text" },
				codec::Field<world::CampaignSave, &world::CampaignSave::tap_only_mode, 8>{ "tap_only_mode" },
				codec::Field<world::CampaignSave, &world::CampaignSave::left_handed_hud, 8>{ "left_handed_hud" },
				codec::Field<world::CampaignSave, &world::CampaignSave::casual_assist, 8>{ "casual_assist" },
				codec::Field<world::CampaignSave, &world::CampaignSave::auto_resume_on_launch, 8>{ "auto_resume_on_launch" },
				// v9 (+10 = 75 fields)
				codec::Field<world::CampaignSave, &world::CampaignSave::master_league_tier, 9>{ "master_league_tier" },
				codec::Field<world::CampaignSave, &world::CampaignSave::title_defenses, 9>{ "title_defenses" },
				codec::Field<world::CampaignSave, &world::CampaignSave::ng_plus_badge_club_ids, 9>{ "ng_plus_badge_club_ids" },
				codec::Field<world::CampaignSave, &world::CampaignSave::completed_lesson_ids, 9>{ "completed_lesson_ids" },
				codec::Field<world::CampaignSave, &world::CampaignSave::completed_daily_seed, 9>{ "completed_daily_seed" },
				codec::Field<world::CampaignSave, &world::CampaignSave::completed_weekly_seed, 9>{ "completed_weekly_seed" },
				codec::Field<world::CampaignSave, &world::CampaignSave::daily_cup_best_score, 9>{ "daily_cup_best_score" },
				codec::Field<world::CampaignSave, &world::CampaignSave::swiss_leagues_won, 9>{ "swiss_leagues_won" },
				codec::Field<world::CampaignSave, &world::CampaignSave::unlocked_secret_npc_ids, 9>{ "unlocked_secret_npc_ids" },
				codec::Field<world::CampaignSave, &world::CampaignSave::trader_last_swap_seed, 9>{ "trader_last_swap_seed" });
		};

		world::CampaignSave parse_save_root(const labrador::JsonValue& root)
		{
			world::CampaignSave save;
			const int version = root.integer("schema_version");
			if (version < 1 || version > world::current_save_schema_version)
			{
				throw std::runtime_error(
					root.where() + ": unsupported save schema_version " +
					std::to_string(version) +
					" (expected 1.." + std::to_string(world::current_save_schema_version) + ").");
			}
			codec::reject_unknown_keys_for_version<1, world::current_save_schema_version, CampaignSaveSchema>(
				root, version);
			codec::read_fields<CampaignSaveSchema>(root, save, version);
			save.schema_version = version;

			// Migrate legacy combined mute flag for pre-v8 saves immediately on parse.
			if (version < 8 && save.muted)
			{
				save.sfx_muted = true;
				save.music_muted = true;
			}
			return save;
		}

		world::CampaignSave load_and_verify_save_file(
			const std::string& candidate_path,
			const world::PackData& pack)
		{
			const labrador::JsonDocument doc = codec::read_json_file_bounded(
				candidate_path, max_save_json_bytes, max_save_json_nesting_depth);
			world::CampaignSave save = parse_save_root(doc.root());
			if (save.pack_id != pack.id)
			{
				throw std::runtime_error(
					candidate_path + ": field 'pack_id' is '" + save.pack_id +
					"', expected '" + pack.id + "'.");
			}
			world::sanitize_save(save, pack);
			return save;
		}

		void rotate_verified_save_backup(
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
					path, max_save_json_bytes, max_save_json_nesting_depth, true, &existing_text);
				const world::CampaignSave existing_save = parse_save_root(existing_doc.root());
				if (existing_save.pack_id != expected_pack_id)
				{
					return;
				}
				const std::string bak_path = codec::backup_path_for(path);
				labrador::write_json_file(bak_path.c_str(), existing_text);
			}
			catch (const std::exception&)
			{
				// Never overwrite a valid .bak with an unreadable or corrupt primary.
			}
		}
	}

	std::string serialize_campaign_save(const world::CampaignSave& save)
	{
		labrador::JsonWriter writer(true);
		writer.begin_object();
		codec::write_fields<CampaignSaveSchema>(
			writer,
			save,
			world::current_save_schema_version,
			world::current_save_schema_version);
		writer.end_object();
		return writer.finish();
	}

	world::CampaignSave parse_campaign_save(
		std::string_view json,
		std::string_view source_name)
	{
		codec::check_json_depth_and_size(
			json, source_name, max_save_json_bytes, max_save_json_nesting_depth);
		const labrador::JsonDocument doc =
			labrador::parse_json(json, std::string(source_name));
		return parse_save_root(doc.root());
	}

	std::string campaign_save_path(std::string_view pack_id)
	{
		if (!world::is_valid_slug(pack_id))
		{
			throw std::runtime_error(
				"Invalid save pack_id '" + std::string(pack_id) +
				"': must be a valid ASCII slug ([a-z0-9_-]+, 1.." +
				std::to_string(world::max_slug_length) + " chars).");
		}
		const std::string dir = labrador::user_save_directory("ManaClub");
		return dir + "save_" + std::string(pack_id) + ".json";
	}

	bool campaign_save_exists(std::string_view pack_id)
	{
		const std::string path = campaign_save_path(pack_id);
		const std::string bak_path = codec::backup_path_for(path);
		std::error_code ec;
		const bool has_primary =
			std::filesystem::exists(labrador::path_from_utf8(path), ec) && !ec;
		ec.clear();
		const bool has_backup =
			std::filesystem::exists(labrador::path_from_utf8(bak_path), ec) && !ec;
		return has_primary || has_backup;
	}

	void delete_campaign_save(std::string_view pack_id)
	{
		const std::string path = campaign_save_path(pack_id);
		const std::string bak_path = codec::backup_path_for(path);
		std::error_code ec;
		std::filesystem::remove(labrador::path_from_utf8(path), ec);
		if (ec)
		{
			throw std::runtime_error(
				"Failed to delete save file '" + path + "': " + ec.message());
		}
		std::error_code bak_ec;
		std::filesystem::remove(labrador::path_from_utf8(bak_path), bak_ec);
		if (bak_ec)
		{
			throw std::runtime_error(
				"Failed to delete save backup '" + bak_path + "': " + bak_ec.message());
		}
		labrador::sync_user_save_directory();
	}

	world::CampaignSave load_campaign_save(
		const world::PackData& pack,
		std::string* out_warning)
	{
		if (out_warning != nullptr)
		{
			out_warning->clear();
		}

		const std::string path = campaign_save_path(pack.id);
		const std::string bak_path = codec::backup_path_for(path);
		std::error_code ec;
		const bool has_primary =
			std::filesystem::exists(labrador::path_from_utf8(path), ec) && !ec;
		ec.clear();
		const bool has_backup =
			std::filesystem::exists(labrador::path_from_utf8(bak_path), ec) && !ec;

		if (has_primary)
		{
			try
			{
				return load_and_verify_save_file(path, pack);
			}
			catch (const std::exception& primary_err)
			{
				if (has_backup)
				{
					try
					{
						world::CampaignSave recovered = load_and_verify_save_file(bak_path, pack);
						if (out_warning != nullptr)
						{
							*out_warning =
								"Save file was unreadable; restored backup. (" +
								std::string(primary_err.what()) + ")";
						}
						return recovered;
					}
					catch (const std::exception& bak_err)
					{
						if (out_warning != nullptr)
						{
							*out_warning =
								"Save file and backup were unreadable; starting fresh. (" +
								std::string(primary_err.what()) + " | " + bak_err.what() + ")";
						}
						return world::make_default_save(pack);
					}
				}
				if (out_warning != nullptr)
				{
					*out_warning =
						"Save file was unreadable; starting fresh. (" +
						std::string(primary_err.what()) + ")";
				}
				return world::make_default_save(pack);
			}
		}

		if (has_backup)
		{
			try
			{
				world::CampaignSave recovered = load_and_verify_save_file(bak_path, pack);
				if (out_warning != nullptr)
				{
					*out_warning = "Primary save missing; restored backup.";
				}
				return recovered;
			}
			catch (const std::exception& bak_err)
			{
				if (out_warning != nullptr)
				{
					*out_warning =
						"Primary save missing and backup unreadable; starting fresh. (" +
						std::string(bak_err.what()) + ")";
				}
				return world::make_default_save(pack);
			}
		}

		return world::make_default_save(pack);
	}

	void save_campaign_save(const world::CampaignSave& save)
	{
		const std::string path = campaign_save_path(save.pack_id);
		const std::string json = serialize_campaign_save(save);
		rotate_verified_save_backup(path, save.pack_id);
		labrador::write_json_file(path.c_str(), json);
		labrador::sync_user_save_directory();
	}
}
