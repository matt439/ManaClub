#include "game/save_io.h"

#include "engine/app/content_root.h"
#include "engine/assets/json.h"
#include "engine/core/file_path.h"
#include "game/hardened_fs.h"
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
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

namespace manaclub::game
{
namespace
{
	void write_display_filter(labrador::JsonWriter& writer, std::string_view key,
							  const world::DisplayFilter& filter)
	{
		writer.key(key);
		writer.string(world::to_string(filter));
	}

	void read_display_filter(const labrador::JsonValue& node, const char* key,
							 world::DisplayFilter& out, int /*version*/)
	{
		out = codec::parse_enum_field(node, key, world::parse_display_filter);
	}

	void write_ai_speed(labrador::JsonWriter& writer, std::string_view key,
						const world::AiSpeed& speed)
	{
		writer.key(key);
		writer.string(world::to_string(speed));
	}

	void read_ai_speed(const labrador::JsonValue& node, const char* key, world::AiSpeed& out,
					   int /*version*/)
	{
		out = codec::parse_enum_field(node, key, world::parse_ai_speed);
	}

	void write_bounty_kind(labrador::JsonWriter& writer, std::string_view key,
						   const world::BountyKind& kind)
	{
		writer.key(key);
		writer.string(world::to_string(kind));
	}

	void read_bounty_kind(const labrador::JsonValue& node, const char* key, world::BountyKind& out,
						  int /*version*/)
	{
		out = codec::parse_enum_field(node, key, world::parse_bounty_kind);
	}

	void write_opt_predicate(labrador::JsonWriter& writer, std::string_view key,
							 const std::optional<world::ProgressionPredicate>& pred)
	{
		if (pred.has_value())
		{
			writer.key(key);
			codec::write_progression_predicate(writer, *pred);
		}
	}

	void read_opt_predicate(const labrador::JsonValue& node, const char* key,
							std::optional<world::ProgressionPredicate>& out, int /*version*/)
	{
		out = codec::read_progression_predicate(node.object(key));
	}

	void read_collection_map(const labrador::JsonValue& node, const char* key,
							 std::map<std::string, int>& out, int /*version*/)
	{
		out = codec::read_string_int_map(node, key, codec::k_max_collection_entries);
	}

	void write_string_string_map(labrador::JsonWriter& writer, std::string_view key,
								 const std::map<std::string, std::string>& items)
	{
		writer.key(key);
		writer.begin_object();
		for (const auto& [k, v] : items)
		{
			writer.key(k);
			writer.string(v);
		}
		writer.end_object();
	}

	void read_string_string_map(const labrador::JsonValue& node, const char* key,
								std::map<std::string, std::string>& out, int /*version*/)
	{
		const labrador::JsonValue obj = node.object(key);
		const std::vector<std::string> keys = obj.keys();
		codec::require_element_limit(obj, keys.size(), codec::k_max_map_entries, key);
		out.clear();
		for (const std::string& k : keys)
		{
			if (k.empty() || k.find('\0') != std::string::npos)
			{
				throw std::runtime_error(obj.where() + ": " + std::string(key) +
										 " key must be non-empty without NUL bytes.");
			}
			const auto inserted = out.try_emplace(k);
			if (!inserted.second)
			{
				throw std::runtime_error(obj.where() + ": " + std::string(key) +
										 " contains duplicate key '" + k + "'.");
			}
			inserted.first->second = obj.string(k.c_str());
		}
	}

	struct CustomDeckSchema
	{
		static constexpr auto fields = std::make_tuple(
			codec::Field<world::CustomDeck, &world::CustomDeck::name, 2>{"name"},
			codec::Field<world::CustomDeck, &world::CustomDeck::entries, 2>{"cards"},
			codec::Field<world::CustomDeck, &world::CustomDeck::sideboard, 8>{
				"sideboard", codec::FieldPresence::optional});
	};

	void write_custom_decks(labrador::JsonWriter& writer, std::string_view key,
							const std::vector<world::CustomDeck>& decks)
	{
		writer.key(key);
		writer.begin_array();
		for (const world::CustomDeck& deck : decks)
		{
			writer.begin_object();
			codec::write_fields<CustomDeckSchema>(writer, deck, world::current_save_schema_version);
			writer.end_object();
		}
		writer.end_array();
	}

	void read_custom_decks(const labrador::JsonValue& node, const char* key,
						   std::vector<world::CustomDeck>& out, int version)
	{
		const labrador::JsonValue arr = node.array(key);
		codec::require_element_limit(arr, arr.size(), codec::k_max_custom_decks, "custom_decks");
		out.clear();
		out.reserve(arr.size());
		for (std::size_t i = 0; i < arr.size(); ++i)
		{
			const labrador::JsonValue deck_node = arr.at(i);
			codec::reject_unknown_keys_for_version<2, world::current_save_schema_version,
												   CustomDeckSchema>(deck_node, version);
			world::CustomDeck deck;
			codec::read_fields<CustomDeckSchema>(deck_node, deck, version);
			out.push_back(std::move(deck));
		}
	}

	struct ActiveBountySchema
	{
		static constexpr auto fields = std::make_tuple(
			codec::Field<world::ActiveBounty, &world::ActiveBounty::id, 5>{"id"},
			codec::Field<world::ActiveBounty, &world::ActiveBounty::kind, 5>{
				"kind", codec::FieldPresence::required, write_bounty_kind, read_bounty_kind},
			codec::Field<world::ActiveBounty, &world::ActiveBounty::label, 5>{
				"label", codec::FieldPresence::optional},
			codec::Field<world::ActiveBounty, &world::ActiveBounty::target_value, 5>{
				"target_value"},
			codec::Field<world::ActiveBounty, &world::ActiveBounty::progress, 5>{"progress"},
			codec::Field<world::ActiveBounty, &world::ActiveBounty::reward_currency, 5>{
				"reward_currency"},
			codec::Field<world::ActiveBounty, &world::ActiveBounty::completed, 5>{"completed"},
			codec::Field<world::ActiveBounty, &world::ActiveBounty::template_id, 8>{
				"template_id", codec::FieldPresence::optional_omit_default},
			codec::Field<world::ActiveBounty, &world::ActiveBounty::predicate, 8>{
				"predicate", codec::FieldPresence::optional_omit_default, write_opt_predicate,
				read_opt_predicate});
	};

	void write_active_bounties(labrador::JsonWriter& writer, std::string_view key,
							   const std::vector<world::ActiveBounty>& bounties)
	{
		writer.key(key);
		writer.begin_array();
		for (const world::ActiveBounty& bounty : bounties)
		{
			writer.begin_object();
			codec::write_fields<ActiveBountySchema>(writer, bounty,
													world::current_save_schema_version);
			writer.end_object();
		}
		writer.end_array();
	}

	void read_active_bounties(const labrador::JsonValue& node, const char* key,
							  std::vector<world::ActiveBounty>& out, int version)
	{
		const labrador::JsonValue arr = node.array(key);
		codec::require_element_limit(arr, arr.size(), codec::k_max_active_bounties,
									 "active_bounties");
		out.clear();
		out.reserve(arr.size());
		for (std::size_t i = 0; i < arr.size(); ++i)
		{
			const labrador::JsonValue bnode = arr.at(i);
			codec::reject_unknown_keys_for_version<5, world::current_save_schema_version,
												   ActiveBountySchema>(bnode, version);
			world::ActiveBounty bounty;
			codec::read_fields<ActiveBountySchema>(bnode, bounty, version);
			out.push_back(std::move(bounty));
		}
	}

	struct RivalProgressSchema
	{
		static constexpr auto fields = std::make_tuple(
			codec::Field<world::RivalProgress, &world::RivalProgress::current_stage, 8>{
				"current_stage"},
			codec::Field<world::RivalProgress, &world::RivalProgress::wins, 8>{"wins"},
			codec::Field<world::RivalProgress, &world::RivalProgress::losses, 8>{"losses"},
			codec::Field<world::RivalProgress, &world::RivalProgress::highest_stage_won, 8>{
				"highest_stage_won"},
			codec::Field<world::RivalProgress, &world::RivalProgress::last_match_lost, 8>{
				"last_match_lost"});
	};

	void write_rival_progress_map(labrador::JsonWriter& writer, std::string_view key,
								  const std::map<std::string, world::RivalProgress>& items)
	{
		writer.key(key);
		writer.begin_object();
		for (const auto& [rival_id, prog] : items)
		{
			writer.key(rival_id);
			writer.begin_object();
			codec::write_fields<RivalProgressSchema>(writer, prog,
													 world::current_save_schema_version);
			writer.end_object();
		}
		writer.end_object();
	}

	void read_rival_progress_map(const labrador::JsonValue& node, const char* key,
								 std::map<std::string, world::RivalProgress>& out, int version)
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
					obj.where() +
					": rival_stage_progress key must be non-empty without NUL bytes.");
			}
			const std::pair<std::map<std::string, world::RivalProgress>::iterator, bool> inserted =
				out.try_emplace(rival_id);
			if (!inserted.second)
			{
				throw std::runtime_error(obj.where() + ": " + std::string(key) +
										 " contains duplicate key '" + rival_id + "'.");
			}
			const labrador::JsonValue pnode = obj.object(rival_id.c_str());
			codec::reject_unknown_keys_for_version<8, world::current_save_schema_version,
												   RivalProgressSchema>(pnode, version);
			world::RivalProgress prog;
			codec::read_fields<RivalProgressSchema>(pnode, prog, version);
			inserted.first->second = prog;
		}
	}

	struct CampaignSaveSchema
	{
		static constexpr auto fields = std::make_tuple(
			// v1 (9 fields)
			codec::Field<world::CampaignSave, &world::CampaignSave::schema_version, 1>{
				"schema_version"},
			codec::Field<world::CampaignSave, &world::CampaignSave::pack_id, 1>{"pack_id"},
			codec::Field<world::CampaignSave, &world::CampaignSave::selected_deck_id, 1>{
				"selected_deck_id"},
			codec::Field<world::CampaignSave, &world::CampaignSave::currency, 1>{"currency"},
			codec::Field<world::CampaignSave, &world::CampaignSave::wins, 1>{"wins"},
			codec::Field<world::CampaignSave, &world::CampaignSave::losses, 1>{"losses"},
			codec::Field<world::CampaignSave, &world::CampaignSave::draws, 1>{"draws"},
			codec::Field<world::CampaignSave, &world::CampaignSave::defeated_npc_ids, 1>{
				"defeated_npc_ids"},
			codec::Field<world::CampaignSave, &world::CampaignSave::earned_badge_club_ids, 1>{
				"earned_badge_club_ids"},
			// v2 (+8 = 17 fields)
			codec::Field<world::CampaignSave, &world::CampaignSave::collection, 2>{
				"collection", codec::FieldPresence::required, nullptr, read_collection_map},
			codec::Field<world::CampaignSave, &world::CampaignSave::custom_decks, 2>{
				"custom_decks", codec::FieldPresence::required, write_custom_decks,
				read_custom_decks},
			codec::Field<world::CampaignSave, &world::CampaignSave::active_deck_slot, 2>{
				"active_deck_slot"},
			codec::Field<world::CampaignSave, &world::CampaignSave::pending_bonus_boosters, 2>{
				"pending_bonus_boosters"},
			codec::Field<world::CampaignSave, &world::CampaignSave::champion_defeated, 2>{
				"champion_defeated"},
			codec::Field<world::CampaignSave, &world::CampaignSave::sfx_volume, 2>{"sfx_volume"},
			codec::Field<world::CampaignSave, &world::CampaignSave::music_volume, 2>{
				"music_volume"},
			codec::Field<world::CampaignSave, &world::CampaignSave::muted, 2>{"muted"},
			// v3 (+10 = 27 fields)
			codec::Field<world::CampaignSave, &world::CampaignSave::display_filter, 3>{
				"display_filter", codec::FieldPresence::required, write_display_filter,
				read_display_filter},
			codec::Field<world::CampaignSave, &world::CampaignSave::reduce_motion, 3>{
				"reduce_motion"},
			codec::Field<world::CampaignSave, &world::CampaignSave::tournaments_won, 3>{
				"tournaments_won"},
			codec::Field<world::CampaignSave, &world::CampaignSave::best_tournament_round, 3>{
				"best_tournament_round"},
			codec::Field<world::CampaignSave, &world::CampaignSave::current_win_streak, 3>{
				"current_win_streak"},
			codec::Field<world::CampaignSave, &world::CampaignSave::best_win_streak, 3>{
				"best_win_streak"},
			codec::Field<world::CampaignSave, &world::CampaignSave::total_damage_dealt, 3>{
				"total_damage_dealt"},
			codec::Field<world::CampaignSave, &world::CampaignSave::total_spells_cast, 3>{
				"total_spells_cast"},
			codec::Field<world::CampaignSave, &world::CampaignSave::total_creatures_summoned, 3>{
				"total_creatures_summoned"},
			codec::Field<world::CampaignSave, &world::CampaignSave::rematch_defeated_npc_ids, 3>{
				"rematch_defeated_npc_ids"},
			// v4 (+5 = 32 fields)
			codec::Field<world::CampaignSave, &world::CampaignSave::ai_speed, 4>{
				"ai_speed", codec::FieldPresence::required, write_ai_speed, read_ai_speed},
			codec::Field<world::CampaignSave, &world::CampaignSave::solved_puzzle_ids, 4>{
				"solved_puzzle_ids"},
			codec::Field<world::CampaignSave, &world::CampaignSave::limited_runs_completed, 4>{
				"limited_runs_completed"},
			codec::Field<world::CampaignSave, &world::CampaignSave::limited_trophies, 4>{
				"limited_trophies"},
			codec::Field<world::CampaignSave, &world::CampaignSave::best_limited_wins, 4>{
				"best_limited_wins"},
			// v5 (+7 = 39 fields)
			codec::Field<world::CampaignSave, &world::CampaignSave::unlocked_achievement_ids, 5>{
				"unlocked_achievement_ids"},
			codec::Field<world::CampaignSave, &world::CampaignSave::active_bounties, 5>{
				"active_bounties", codec::FieldPresence::required, write_active_bounties,
				read_active_bounties},
			codec::Field<world::CampaignSave, &world::CampaignSave::bounty_rotation_seed, 5>{
				"bounty_rotation_seed"},
			codec::Field<world::CampaignSave, &world::CampaignSave::bounty_reroll_available, 5>{
				"bounty_reroll_available"},
			codec::Field<world::CampaignSave, &world::CampaignSave::bounties_completed, 5>{
				"bounties_completed"},
			codec::Field<world::CampaignSave, &world::CampaignSave::skirmishes_played, 5>{
				"skirmishes_played"},
			codec::Field<world::CampaignSave, &world::CampaignSave::modifier_cups_won, 5>{
				"modifier_cups_won"},
			// v6 (+2 = 41 fields)
			codec::Field<world::CampaignSave, &world::CampaignSave::colorblind_mode, 6>{
				"colorblind_mode"},
			codec::Field<world::CampaignSave, &world::CampaignSave::rumble_enabled, 6>{
				"rumble_enabled"},
			// v7 (+3 = 44 fields)
			codec::Field<world::CampaignSave, &world::CampaignSave::bounty_streak, 7>{
				"bounty_streak"},
			codec::Field<world::CampaignSave, &world::CampaignSave::pity_uncommon, 7>{
				"pity_uncommon"},
			codec::Field<world::CampaignSave, &world::CampaignSave::pity_rare, 7>{"pity_rare"},
			// v8 (+21 = 65 fields)
			codec::Field<world::CampaignSave, &world::CampaignSave::crafting_shards, 8>{
				"crafting_shards"},
			codec::Field<world::CampaignSave, &world::CampaignSave::shop_rotation_seed, 8>{
				"shop_rotation_seed"},
			codec::Field<world::CampaignSave, &world::CampaignSave::duels_since_shop_refresh, 8>{
				"duels_since_shop_refresh"},
			codec::Field<world::CampaignSave, &world::CampaignSave::purchased_shop_deals, 8>{
				"purchased_shop_deals", codec::FieldPresence::optional},
			codec::Field<world::CampaignSave, &world::CampaignSave::completed_quest_ids, 8>{
				"completed_quest_ids"},
			codec::Field<world::CampaignSave, &world::CampaignSave::quest_progress, 8>{
				"quest_progress"},
			codec::Field<world::CampaignSave, &world::CampaignSave::unlocked_cosmetic_ids, 8>{
				"unlocked_cosmetic_ids"},
			codec::Field<world::CampaignSave, &world::CampaignSave::foil_card_ids, 8>{
				"foil_card_ids"},
			codec::Field<world::CampaignSave, &world::CampaignSave::equipped_playmat_id, 8>{
				"equipped_playmat_id"},
			codec::Field<world::CampaignSave, &world::CampaignSave::equipped_card_back_id, 8>{
				"equipped_card_back_id"},
			codec::Field<world::CampaignSave, &world::CampaignSave::equipped_avatar_id, 8>{
				"equipped_avatar_id"},
			codec::Field<world::CampaignSave, &world::CampaignSave::rival_stage_progress, 8>{
				"rival_stage_progress", codec::FieldPresence::required, write_rival_progress_map,
				read_rival_progress_map},
			codec::Field<world::CampaignSave, &world::CampaignSave::puzzle_best_actions, 8>{
				"puzzle_best_actions"},
			codec::Field<world::CampaignSave, &world::CampaignSave::sfx_muted, 8>{"sfx_muted"},
			codec::Field<world::CampaignSave, &world::CampaignSave::music_muted, 8>{"music_muted"},
			codec::Field<world::CampaignSave, &world::CampaignSave::high_contrast, 8>{
				"high_contrast"},
			codec::Field<world::CampaignSave, &world::CampaignSave::large_text, 8>{"large_text"},
			codec::Field<world::CampaignSave, &world::CampaignSave::tap_only_mode, 8>{
				"tap_only_mode"},
			codec::Field<world::CampaignSave, &world::CampaignSave::left_handed_hud, 8>{
				"left_handed_hud"},
			codec::Field<world::CampaignSave, &world::CampaignSave::casual_assist, 8>{
				"casual_assist"},
			codec::Field<world::CampaignSave, &world::CampaignSave::auto_resume_on_launch, 8>{
				"auto_resume_on_launch"},
			// v9 (+14 = 79 fields; paid-round tracking fields are optional/additive)
			codec::Field<world::CampaignSave, &world::CampaignSave::master_league_tier, 9>{
				"master_league_tier"},
			codec::Field<world::CampaignSave, &world::CampaignSave::title_defenses, 9>{
				"title_defenses"},
			codec::Field<world::CampaignSave, &world::CampaignSave::ng_plus_badge_club_ids, 9>{
				"ng_plus_badge_club_ids"},
			codec::Field<world::CampaignSave, &world::CampaignSave::completed_lesson_ids, 9>{
				"completed_lesson_ids"},
			codec::Field<world::CampaignSave, &world::CampaignSave::completed_daily_seed, 9>{
				"completed_daily_seed"},
			codec::Field<world::CampaignSave, &world::CampaignSave::completed_weekly_seed, 9>{
				"completed_weekly_seed"},
			codec::Field<world::CampaignSave, &world::CampaignSave::daily_cup_best_score, 9>{
				"daily_cup_best_score"},
			codec::Field<world::CampaignSave, &world::CampaignSave::swiss_leagues_won, 9>{
				"swiss_leagues_won"},
			codec::Field<world::CampaignSave, &world::CampaignSave::unlocked_secret_npc_ids, 9>{
				"unlocked_secret_npc_ids"},
			codec::Field<world::CampaignSave, &world::CampaignSave::trader_last_swap_seed, 9>{
				"trader_last_swap_seed"},
			codec::Field<world::CampaignSave, &world::CampaignSave::daily_paid_seed, 9>{
				"daily_paid_seed", codec::FieldPresence::optional_omit_default},
			codec::Field<world::CampaignSave, &world::CampaignSave::daily_paid_rounds_mask, 9>{
				"daily_paid_rounds_mask", codec::FieldPresence::optional_omit_default},
			codec::Field<world::CampaignSave, &world::CampaignSave::weekly_paid_seed, 9>{
				"weekly_paid_seed", codec::FieldPresence::optional_omit_default},
			codec::Field<world::CampaignSave, &world::CampaignSave::weekly_paid_rounds_mask, 9>{
				"weekly_paid_rounds_mask", codec::FieldPresence::optional_omit_default},
			// v10 (+9 = 88 fields; optional for safe migration / partial v10 payloads)
			codec::Field<world::CampaignSave, &world::CampaignSave::story_flags, 10>{
				"story_flags", codec::FieldPresence::optional},
			codec::Field<world::CampaignSave, &world::CampaignSave::seen_beat_ids, 10>{
				"seen_beat_ids", codec::FieldPresence::optional},
			codec::Field<world::CampaignSave, &world::CampaignSave::quest_branch_choices, 10>{
				"quest_branch_choices", codec::FieldPresence::optional, write_string_string_map,
				read_string_string_map},
			codec::Field<world::CampaignSave, &world::CampaignSave::spire_runs_completed, 10>{
				"spire_runs_completed", codec::FieldPresence::optional},
			codec::Field<world::CampaignSave, &world::CampaignSave::spire_highest_floor, 10>{
				"spire_highest_floor", codec::FieldPresence::optional},
			codec::Field<world::CampaignSave, &world::CampaignSave::spire_clears, 10>{
				"spire_clears", codec::FieldPresence::optional},
			codec::Field<world::CampaignSave, &world::CampaignSave::active_locale, 10>{
				"active_locale", codec::FieldPresence::optional},
			codec::Field<world::CampaignSave, &world::CampaignSave::active_mood_id, 10>{
				"active_mood_id", codec::FieldPresence::optional},
			codec::Field<world::CampaignSave, &world::CampaignSave::adaptive_bgm_enabled, 10>{
				"adaptive_bgm_enabled", codec::FieldPresence::optional});
	};

	world::CampaignSave parse_save_root(const labrador::JsonValue& root)
	{
		world::CampaignSave save;
		const int version = root.integer("schema_version");
		if (version < 1 || version > world::current_save_schema_version)
		{
			throw std::runtime_error(root.where() + ": unsupported save schema_version " +
									 std::to_string(version) + " (expected 1.." +
									 std::to_string(world::current_save_schema_version) + ").");
		}
		codec::reject_unknown_keys_for_version<1, world::current_save_schema_version,
											   CampaignSaveSchema>(root, version);
		codec::read_fields<CampaignSaveSchema>(root, save, version);
		save.schema_version = version;

		// Migrate field-level legacy schema upgrades immediately on parse while
		// preserving save.schema_version so sanitize_save() still sees it.
		world::migrate_save_fields(save, version);
		return save;
	}

	world::CampaignSave load_and_verify_save_file(const std::string& candidate_path,
												  const world::PackData& pack)
	{
		const labrador::JsonDocument doc = codec::read_json_file_bounded(
			candidate_path, max_save_json_bytes, max_save_json_nesting_depth);
		world::CampaignSave save = parse_save_root(doc.root());
		if (save.pack_id != pack.id)
		{
			throw std::runtime_error(candidate_path + ": field 'pack_id' is '" + save.pack_id +
									 "', expected '" + pack.id + "'.");
		}
		world::sanitize_save(save, pack);
		return save;
	}

	struct PathProbeResult
	{
		bool exists = false;
		std::string error;
	};

	void append_warning_detail(std::string& out, std::string_view detail)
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

	PathProbeResult probe_save_path(const std::string& path)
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

	std::string combine_probe_errors(const std::string& primary_path,
									 const PathProbeResult& primary, const std::string& bak_path,
									 const PathProbeResult& backup)
	{
		std::string combined;
		if (!primary.error.empty())
		{
			append_warning_detail(combined, "Failed to inspect save file '" + primary_path +
												"': " + primary.error);
		}
		if (!backup.error.empty())
		{
			append_warning_detail(combined, "Failed to inspect save backup '" + bak_path +
												"': " + backup.error);
		}
		return combined;
	}

	std::string format_quarantine_clause(const fs_hardening::QuarantineResult& primary_q,
										 const fs_hardening::QuarantineResult* backup_q = nullptr)
	{
		std::string preserved;
		std::string failed;
		const auto record = [&](const fs_hardening::QuarantineResult& q)
		{
			if (q.quarantined)
			{
				append_warning_detail(preserved, q.path);
			}
			else if (!q.error.empty())
			{
				append_warning_detail(failed, q.error);
			}
		};
		record(primary_q);
		if (backup_q != nullptr)
		{
			record(*backup_q);
		}
		std::string clause;
		if (!preserved.empty())
		{
			clause += "preserved copy at '" + preserved + "'";
		}
		if (!failed.empty())
		{
			if (!clause.empty())
			{
				clause += "; ";
			}
			clause += "failed to preserve copy (" + failed + ")";
		}
		if (!clause.empty())
		{
			clause += "; ";
		}
		return clause;
	}

	void require_write_limit(std::string_view source, std::size_t count, std::size_t limit,
							 std::string_view label)
	{
		if (count > limit)
		{
			throw std::runtime_error("'" + std::string(source) + "': " + std::string(label) +
									 " count " + std::to_string(count) + " exceeds limit of " +
									 std::to_string(limit) + ".");
		}
	}

	template <typename Map>
	void require_valid_map_keys(std::string_view source, const Map& items, std::size_t limit,
								std::string_view label)
	{
		require_write_limit(source, items.size(), limit, label);
		for (const auto& [k, v] : items)
		{
			(void)v;
			if (k.empty() || k.find('\0') != std::string::npos)
			{
				throw std::runtime_error("'" + std::string(source) + "': " + std::string(label) +
										 " key must be non-empty without NUL bytes.");
			}
		}
	}

	void validate_save_write_limits(const world::CampaignSave& save, std::string_view source)
	{
		require_write_limit(source, save.defeated_npc_ids.size(), codec::k_max_array_items,
							"defeated_npc_ids");
		require_write_limit(source, save.earned_badge_club_ids.size(), codec::k_max_array_items,
							"earned_badge_club_ids");
		require_valid_map_keys(source, save.collection, codec::k_max_collection_entries,
							   "collection");
		require_write_limit(source, save.custom_decks.size(), codec::k_max_custom_decks,
							"custom_decks");
		for (std::size_t i = 0; i < save.custom_decks.size(); ++i)
		{
			const std::string deck_label = "custom_decks[" + std::to_string(i) + "]";
			require_write_limit(source, save.custom_decks[i].entries.size(),
								codec::k_max_deck_entries, deck_label + ".cards");
			require_write_limit(source, save.custom_decks[i].sideboard.size(),
								codec::k_max_deck_entries, deck_label + ".sideboard");
		}
		require_write_limit(source, save.pending_bonus_boosters.size(), codec::k_max_array_items,
							"pending_bonus_boosters");
		require_write_limit(source, save.rematch_defeated_npc_ids.size(), codec::k_max_array_items,
							"rematch_defeated_npc_ids");
		require_write_limit(source, save.solved_puzzle_ids.size(), codec::k_max_array_items,
							"solved_puzzle_ids");
		require_write_limit(source, save.unlocked_achievement_ids.size(), codec::k_max_array_items,
							"unlocked_achievement_ids");
		require_write_limit(source, save.active_bounties.size(), codec::k_max_active_bounties,
							"active_bounties");
		require_write_limit(source, save.purchased_shop_deals.size(), codec::k_max_array_items,
							"purchased_shop_deals");
		require_write_limit(source, save.completed_quest_ids.size(), codec::k_max_array_items,
							"completed_quest_ids");
		require_valid_map_keys(source, save.quest_progress, codec::k_max_map_entries,
							   "quest_progress");
		require_write_limit(source, save.unlocked_cosmetic_ids.size(), codec::k_max_array_items,
							"unlocked_cosmetic_ids");
		require_write_limit(source, save.foil_card_ids.size(), codec::k_max_array_items,
							"foil_card_ids");
		require_valid_map_keys(source, save.rival_stage_progress, codec::k_max_map_entries,
							   "rival_stage_progress");
		require_valid_map_keys(source, save.puzzle_best_actions, codec::k_max_map_entries,
							   "puzzle_best_actions");
		require_write_limit(source, save.ng_plus_badge_club_ids.size(), codec::k_max_array_items,
							"ng_plus_badge_club_ids");
		require_write_limit(source, save.completed_lesson_ids.size(), codec::k_max_array_items,
							"completed_lesson_ids");
		require_write_limit(source, save.unlocked_secret_npc_ids.size(), codec::k_max_array_items,
							"unlocked_secret_npc_ids");
		require_write_limit(source, save.story_flags.size(), codec::k_max_array_items,
							"story_flags");
		require_write_limit(source, save.seen_beat_ids.size(), codec::k_max_array_items,
							"seen_beat_ids");
		require_valid_map_keys(source, save.quest_branch_choices, codec::k_max_map_entries,
							   "quest_branch_choices");
	}

	void rotate_verified_save_backup(const std::string& path, std::string_view expected_pack_id)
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
			throw std::runtime_error("Failed to inspect existing save file '" + path +
									 "': " + ec.message());
		}
		if (st.type() == std::filesystem::file_type::not_found && !codec::is_symlink_entry(native))
		{
			return;
		}
		if (codec::is_symlink_entry(native) || st.type() != std::filesystem::file_type::regular)
		{
			throw std::runtime_error("Existing save path '" + path + "' is not a regular file.");
		}

		std::string existing_text;
		bool existing_valid = false;
		try
		{
			const labrador::JsonDocument existing_doc = codec::read_json_file_bounded(
				path, max_save_json_bytes, max_save_json_nesting_depth, true, &existing_text);
			const world::CampaignSave existing_save = parse_save_root(existing_doc.root());
			existing_valid = (existing_save.pack_id == expected_pack_id);
		}
		catch (const std::exception&)
		{
			existing_valid = false;
		}

		if (!existing_valid)
		{
			// Never overwrite a valid .bak with an unreadable, corrupt, or mismatched primary;
			// preserve a quarantined copy before the primary file is overwritten.
			const fs_hardening::QuarantineResult quarantine =
				fs_hardening::quarantine_corrupt_file(path, max_save_json_bytes);
			if (quarantine.quarantined)
			{
				labrador::sync_user_save_directory();
			}
			if (!quarantine.error.empty())
			{
				throw std::runtime_error("Failed to quarantine unreadable save file '" + path +
										 "': " + quarantine.error);
			}
			return;
		}

		const std::string bak_path = codec::backup_path_for(path);
		if (codec::is_symlink_entry(labrador::path_from_utf8(bak_path)))
		{
			throw std::runtime_error("Save backup path '" + bak_path +
									 "' is a symlink or reparse point; refusing to write.");
		}
		fs_hardening::write_json_file_atomic_hardened(bak_path, existing_text);
	}
} // namespace

std::string serialize_campaign_save(const world::CampaignSave& save)
{
	labrador::JsonWriter writer(true);
	writer.begin_object();
	codec::write_fields<CampaignSaveSchema>(writer, save, world::current_save_schema_version,
											world::current_save_schema_version);
	writer.end_object();
	return writer.finish();
}

world::CampaignSave parse_campaign_save(std::string_view json, std::string_view source_name)
{
	codec::check_json_depth_and_size(json, source_name, max_save_json_bytes,
									 max_save_json_nesting_depth);
	const labrador::JsonDocument doc = labrador::parse_json(json, std::string(source_name));
	return parse_save_root(doc.root());
}

std::string campaign_save_path(std::string_view pack_id)
{
	if (!world::is_valid_slug(pack_id))
	{
		throw std::runtime_error("Invalid save pack_id '" + std::string(pack_id) +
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
	const PathProbeResult primary = probe_save_path(path);
	const PathProbeResult backup = probe_save_path(bak_path);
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

void delete_campaign_save(std::string_view pack_id)
{
	const std::string path = campaign_save_path(pack_id);
	const std::string bak_path = codec::backup_path_for(path);

	// Remove backup first so a partial failure cannot resurrect an older .bak snapshot.
	std::error_code bak_ec;
	const bool bak_removed = std::filesystem::remove(labrador::path_from_utf8(bak_path), bak_ec);
	if (bak_ec && !fs_hardening::is_not_found_error(bak_ec))
	{
		throw std::runtime_error("Failed to delete save backup '" + bak_path +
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
		throw std::runtime_error("Failed to delete save file '" + path + "': " + ec.message());
	}

	if (bak_removed || primary_removed)
	{
		labrador::sync_user_save_directory();
	}
}

world::CampaignSave load_campaign_save(const world::PackData& pack, std::string* out_warning)
{
	if (out_warning != nullptr)
	{
		out_warning->clear();
	}

	const std::string path = campaign_save_path(pack.id);
	const std::string bak_path = codec::backup_path_for(path);
	const PathProbeResult primary = probe_save_path(path);
	const PathProbeResult backup = probe_save_path(bak_path);
	const std::string primary_probe_error =
		primary.error.empty() ? std::string{}
							  : ("Failed to inspect save file '" + path + "': " + primary.error);
	const std::string backup_probe_error =
		backup.error.empty()
			? std::string{}
			: ("Failed to inspect save backup '" + bak_path + "': " + backup.error);
	const std::string probe_errors = combine_probe_errors(path, primary, bak_path, backup);

	if (primary.exists)
	{
		try
		{
			world::CampaignSave loaded = load_and_verify_save_file(path, pack);
			if (!backup_probe_error.empty() && out_warning != nullptr)
			{
				*out_warning = "Save backup could not be inspected. (" + backup_probe_error + ")";
			}
			return loaded;
		}
		catch (const std::exception& primary_err)
		{
			if (backup.exists)
			{
				try
				{
					world::CampaignSave recovered = load_and_verify_save_file(bak_path, pack);
					if (out_warning != nullptr)
					{
						*out_warning = "Save file was unreadable; restored backup. (" +
									   std::string(primary_err.what()) + ")";
					}
					return recovered;
				}
				catch (const std::exception& bak_err)
				{
					const fs_hardening::QuarantineResult primary_q =
						fs_hardening::quarantine_corrupt_file(path, max_save_json_bytes);
					const fs_hardening::QuarantineResult backup_q =
						fs_hardening::quarantine_corrupt_file(bak_path, max_save_json_bytes);
					if (primary_q.quarantined || backup_q.quarantined)
					{
						labrador::sync_user_save_directory();
					}
					if (out_warning != nullptr)
					{
						*out_warning = "Save file and backup were unreadable; " +
									   format_quarantine_clause(primary_q, &backup_q) +
									   "starting fresh. (" + std::string(primary_err.what()) +
									   " | " + bak_err.what() + ")";
					}
					return world::make_default_save(pack);
				}
			}
			const fs_hardening::QuarantineResult primary_q =
				fs_hardening::quarantine_corrupt_file(path, max_save_json_bytes);
			if (primary_q.quarantined)
			{
				labrador::sync_user_save_directory();
			}
			if (out_warning != nullptr)
			{
				std::string details = primary_err.what();
				append_warning_detail(details, backup_probe_error);
				const std::string header =
					backup_probe_error.empty()
						? "Save file was unreadable; "
						: "Save file was unreadable and backup could not be inspected; ";
				*out_warning = header + format_quarantine_clause(primary_q) + "starting fresh. (" +
							   details + ")";
			}
			return world::make_default_save(pack);
		}
	}

	if (backup.exists)
	{
		try
		{
			world::CampaignSave recovered = load_and_verify_save_file(bak_path, pack);
			if (out_warning != nullptr)
			{
				if (!primary_probe_error.empty())
				{
					*out_warning = "Primary save could not be inspected; restored backup. (" +
								   primary_probe_error + ")";
				}
				else
				{
					*out_warning = "Primary save missing; restored backup.";
				}
			}
			return recovered;
		}
		catch (const std::exception& bak_err)
		{
			const fs_hardening::QuarantineResult backup_q =
				fs_hardening::quarantine_corrupt_file(bak_path, max_save_json_bytes);
			if (backup_q.quarantined)
			{
				labrador::sync_user_save_directory();
			}
			if (out_warning != nullptr)
			{
				std::string details;
				append_warning_detail(details, primary_probe_error);
				append_warning_detail(details, bak_err.what());
				const std::string header =
					primary_probe_error.empty()
						? "Primary save missing and backup unreadable; "
						: "Primary save could not be inspected and backup was unreadable; ";
				*out_warning = header + format_quarantine_clause(backup_q) + "starting fresh. (" +
							   details + ")";
			}
			return world::make_default_save(pack);
		}
	}

	if (!probe_errors.empty() && out_warning != nullptr)
	{
		*out_warning = "Save files could not be inspected; starting fresh. (" + probe_errors + ")";
	}
	return world::make_default_save(pack);
}

void save_campaign_save(const world::CampaignSave& save)
{
	const std::string path = campaign_save_path(save.pack_id);
	validate_save_write_limits(save, path);
	const std::string json = serialize_campaign_save(save);
	codec::check_json_depth_and_size(json, path, max_save_json_bytes, max_save_json_nesting_depth);
	rotate_verified_save_backup(path, save.pack_id);
	fs_hardening::write_json_file_atomic_hardened(path, json);
	labrador::sync_user_save_directory();
}
} // namespace manaclub::game
