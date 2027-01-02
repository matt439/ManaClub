#include "game/json_codec.h"
#include "game/resume_io.h"
#include "game/resume_io_internal.h"
#include "world/modifiers.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace manaclub::game::codec
{
namespace
{
	void write_npc_role(labrador::JsonWriter& w, std::string_view k, const world::NpcRole& role)
	{
		w.key(k);
		w.string(world::to_string(role));
	}
	void read_npc_role(const labrador::JsonValue& n, const char* k, world::NpcRole& out, int)
	{
		out = parse_enum_field(n, k, world::parse_npc_role);
	}

	void write_ai_tier(labrador::JsonWriter& w, std::string_view k, const rules::AiDifficulty& tier)
	{
		w.key(k);
		w.string(rules::to_string(tier));
	}
	void read_ai_tier(const labrador::JsonValue& n, const char* k, rules::AiDifficulty& out, int)
	{
		out = parse_enum_field(n, k, rules::parse_ai_difficulty);
	}

	void write_opt_ai_tier(labrador::JsonWriter& w, std::string_view k,
						   const std::optional<rules::AiDifficulty>& tier)
	{
		if (tier.has_value())
		{
			w.key(k);
			w.string(rules::to_string(*tier));
		}
	}
	void read_opt_ai_tier(const labrador::JsonValue& n, const char* k,
						  std::optional<rules::AiDifficulty>& out, int)
	{
		out = parse_enum_field(n, k, rules::parse_ai_difficulty);
	}

	void write_dialogue_field(labrador::JsonWriter& w, std::string_view k,
							  const std::vector<world::DialogueVariant>& variants)
	{
		write_dialogue_variants(w, k, variants);
	}
	void read_dialogue_field(const labrador::JsonValue& n, const char* k,
							 std::vector<world::DialogueVariant>& out, int)
	{
		out = read_dialogue_variants(n.array(k));
	}

	void write_resume_kind(labrador::JsonWriter& w, std::string_view k, const DuelResumeKind& kind)
	{
		w.key(k);
		w.string(to_string(kind));
	}
	void read_resume_kind(const labrador::JsonValue& n, const char* k, DuelResumeKind& out, int)
	{
		out = parse_enum_field(n, k, parse_duel_resume_kind);
	}

	bool is_valid_limited_format(world::LimitedFormat fmt) noexcept
	{
		switch (fmt)
		{
		case world::LimitedFormat::sealed:
		case world::LimitedFormat::draft:
			return true;
		}
		return false;
	}

	bool is_valid_limited_stage(world::LimitedStage st) noexcept
	{
		switch (st)
		{
		case world::LimitedStage::drafting:
		case world::LimitedStage::deck_building:
		case world::LimitedStage::gauntlet:
		case world::LimitedStage::finished:
			return true;
		}
		return false;
	}

	void write_limited_format(labrador::JsonWriter& w, std::string_view k,
							  const world::LimitedFormat& fmt)
	{
		w.key(k);
		w.string(world::to_string(fmt));
	}
	void read_limited_format(const labrador::JsonValue& n, const char* k, world::LimitedFormat& out,
							 int)
	{
		out = parse_enum_field(n, k, world::parse_limited_format);
	}

	void write_limited_stage(labrador::JsonWriter& w, std::string_view k,
							 const world::LimitedStage& st)
	{
		w.key(k);
		w.string(world::to_string(st));
	}
	void read_limited_stage(const labrador::JsonValue& n, const char* k, world::LimitedStage& out,
							int)
	{
		out = parse_enum_field(n, k, world::parse_limited_stage);
	}

	void write_seat_card_arrays(
		labrador::JsonWriter& w, std::string_view key_name,
		const std::array<std::vector<std::string>, world::limited_seat_count>& seats)
	{
		w.key(key_name);
		w.begin_array();
		for (const std::vector<std::string>& pool : seats)
		{
			w.begin_array();
			for (const std::string& card_id : pool)
			{
				w.string(card_id);
			}
			w.end_array();
		}
		w.end_array();
	}
	void read_seat_card_arrays(const labrador::JsonValue& n, const char* key_name,
							   std::array<std::vector<std::string>, world::limited_seat_count>& out,
							   int)
	{
		const labrador::JsonValue arr = n.array(key_name);
		if (arr.size() != world::limited_seat_count)
		{
			throw std::runtime_error(arr.where() + ": expected array of size " +
									 std::to_string(world::limited_seat_count) + ", got " +
									 std::to_string(arr.size()) + ".");
		}
		for (std::size_t i = 0; i < world::limited_seat_count; ++i)
		{
			out[i] = read_string_array_node(arr.at(i), "seat_cards");
		}
	}

	struct NpcUnlockConditionSchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<world::NpcUnlockCondition, &world::NpcUnlockCondition::min_badges, 4>{
				"min_badges", FieldPresence::optional},
			Field<world::NpcUnlockCondition, &world::NpcUnlockCondition::require_champion, 4>{
				"require_champion", FieldPresence::optional},
			Field<world::NpcUnlockCondition, &world::NpcUnlockCondition::min_tournaments_won, 4>{
				"min_tournaments_won", FieldPresence::optional},
			Field<world::NpcUnlockCondition, &world::NpcUnlockCondition::min_win_streak, 4>{
				"min_win_streak", FieldPresence::optional},
			Field<world::NpcUnlockCondition, &world::NpcUnlockCondition::min_collection_pct, 4>{
				"min_collection_pct", FieldPresence::optional},
			Field<world::NpcUnlockCondition, &world::NpcUnlockCondition::hidden_until_unlocked, 4>{
				"hidden_until_unlocked", FieldPresence::optional});
	};

	void write_opt_unlock_condition(labrador::JsonWriter& w, std::string_view k,
									const std::optional<world::NpcUnlockCondition>& cond)
	{
		if (!cond.has_value())
		{
			return;
		}
		w.key(k);
		w.begin_object();
		write_fields<NpcUnlockConditionSchema>(w, *cond, current_resume_schema_version);
		w.end_object();
	}
	void read_opt_unlock_condition(const labrador::JsonValue& n, const char* k,
								   std::optional<world::NpcUnlockCondition>& out, int version)
	{
		const labrador::JsonValue obj = n.object(k);
		reject_unknown_keys_for_version<4, current_resume_schema_version, NpcUnlockConditionSchema>(
			obj, version);
		world::NpcUnlockCondition cond;
		read_fields<NpcUnlockConditionSchema>(obj, cond, version);
		out = cond;
	}

	void write_facing_direction(labrador::JsonWriter& w, std::string_view k,
								const world::FacingDirection& dir)
	{
		w.key(k);
		w.string(world::to_string(dir));
	}
	void read_facing_direction(const labrador::JsonValue& n, const char* k,
							   world::FacingDirection& out, int)
	{
		out = parse_enum_field(n, k, world::parse_facing_direction);
	}

	struct RoomNpcSlotDefSchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<world::RoomNpcSlotDef, &world::RoomNpcSlotDef::x, 4>{"x"},
			Field<world::RoomNpcSlotDef, &world::RoomNpcSlotDef::y, 4>{"y"},
			Field<world::RoomNpcSlotDef, &world::RoomNpcSlotDef::facing, 4>{
				"facing", FieldPresence::optional, write_facing_direction, read_facing_direction});
	};

	void write_opt_room_npc_slot(labrador::JsonWriter& w, std::string_view k,
								 const std::optional<world::RoomNpcSlotDef>& slot)
	{
		if (!slot.has_value())
		{
			return;
		}
		w.key(k);
		w.begin_object();
		write_fields<RoomNpcSlotDefSchema>(w, *slot, current_resume_schema_version);
		w.end_object();
	}
	void read_opt_room_npc_slot(const labrador::JsonValue& n, const char* k,
								std::optional<world::RoomNpcSlotDef>& out, int version)
	{
		const labrador::JsonValue obj = n.object(k);
		reject_unknown_keys_for_version<4, current_resume_schema_version, RoomNpcSlotDefSchema>(
			obj, version);
		world::RoomNpcSlotDef slot;
		read_fields<RoomNpcSlotDefSchema>(obj, slot, version);
		out = slot;
	}

	void validate_limited_player_deck_entries(const std::vector<world::DeckEntry>& entries,
											  std::string_view context_prefix)
	{
		std::size_t total_cards = 0;
		for (std::size_t i = 0; i < entries.size(); ++i)
		{
			const int count = entries[i].count;
			if (count < 1 || static_cast<std::size_t>(count) > k_max_array_items)
			{
				throw std::runtime_error(std::string(context_prefix) + "[" + std::to_string(i) +
										 "].count must be in [1, " +
										 std::to_string(k_max_array_items) + "] (got " +
										 std::to_string(count) + ").");
			}
			const std::size_t ucount = static_cast<std::size_t>(count);
			if (total_cards > k_max_array_items - ucount)
			{
				throw std::runtime_error(std::string(context_prefix) +
										 " total expanded card count exceeds limit of " +
										 std::to_string(k_max_array_items) + ".");
			}
			total_cards += ucount;
		}
	}

	void write_limited_player_deck(labrador::JsonWriter& w, std::string_view k,
								   const std::vector<world::DeckEntry>& entries)
	{
		write_deck_entries(w, k, entries);
	}
	void read_limited_player_deck(const labrador::JsonValue& n, const char* k,
								  std::vector<world::DeckEntry>& out, int)
	{
		out = read_deck_entries(n, k, k);
		validate_limited_player_deck_entries(out, n.where() + " field '" + k + "'");
	}

	struct NpcDefSchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<world::NpcDef, &world::NpcDef::id, 2>{"id"},
			Field<world::NpcDef, &world::NpcDef::name, 2>{"name"},
			Field<world::NpcDef, &world::NpcDef::title, 2>{"title"},
			Field<world::NpcDef, &world::NpcDef::deck_id, 2>{"deck_id"},
			Field<world::NpcDef, &world::NpcDef::greeting, 2>{"greeting"},
			Field<world::NpcDef, &world::NpcDef::reward_currency, 2>{"reward_currency"},
			Field<world::NpcDef, &world::NpcDef::role, 2>{"role", FieldPresence::required,
														  write_npc_role, read_npc_role},
			Field<world::NpcDef, &world::NpcDef::portrait, 2>{"portrait"},
			Field<world::NpcDef, &world::NpcDef::reward_booster_id, 2>{"reward_booster_id"},
			Field<world::NpcDef, &world::NpcDef::victory_line, 2>{"victory_line"},
			Field<world::NpcDef, &world::NpcDef::defeat_line, 2>{"defeat_line"},
			Field<world::NpcDef, &world::NpcDef::rematch_deck_id, 2>{"rematch_deck_id"},
			Field<world::NpcDef, &world::NpcDef::ai_tier, 2>{"ai_tier",
															 FieldPresence::optional_omit_default,
															 write_opt_ai_tier, read_opt_ai_tier},
			Field<world::NpcDef, &world::NpcDef::rematch_greeting, 2>{"rematch_greeting"},
			Field<world::NpcDef, &world::NpcDef::dialogue_variants, 3>{
				"dialogue_variants", FieldPresence::optional_omit_default, write_dialogue_field,
				read_dialogue_field},
			Field<world::NpcDef, &world::NpcDef::duel_bgm, 3>{"duel_bgm",
															  FieldPresence::optional_omit_default},
			Field<world::NpcDef, &world::NpcDef::post_defeat_greeting, 4>{
				"post_defeat_greeting", FieldPresence::optional_omit_default},
			Field<world::NpcDef, &world::NpcDef::ambient_lines, 4>{
				"ambient_lines", FieldPresence::optional_omit_default},
			Field<world::NpcDef, &world::NpcDef::unlock_condition, 4>{
				"unlock_condition", FieldPresence::optional_omit_default,
				write_opt_unlock_condition, read_opt_unlock_condition},
			Field<world::NpcDef, &world::NpcDef::rule_overrides, 4>{
				"rule_overrides", FieldPresence::optional, write_rule_overrides,
				read_rule_overrides},
			Field<world::NpcDef, &world::NpcDef::secret_slot, 4>{
				"secret_slot", FieldPresence::optional_omit_default, write_opt_room_npc_slot,
				read_opt_room_npc_slot},
			Field<world::NpcDef, &world::NpcDef::master_deck_id, 4>{
				"master_deck_id", FieldPresence::optional_omit_default},
			Field<world::NpcDef, &world::NpcDef::master_ai_tier, 4>{
				"master_ai_tier", FieldPresence::optional_omit_default, write_opt_ai_tier,
				read_opt_ai_tier});
	};

	void write_npc(labrador::JsonWriter& w, std::string_view k, const world::NpcDef& npc)
	{
		w.key(k);
		w.begin_object();
		write_fields<NpcDefSchema>(w, npc, current_resume_schema_version);
		w.end_object();
	}
	void read_npc(const labrador::JsonValue& n, const char* k, world::NpcDef& out, int version)
	{
		const labrador::JsonValue obj = n.object(k);
		reject_unknown_keys_for_version<2, current_resume_schema_version, NpcDefSchema>(obj,
																						version);
		read_fields<NpcDefSchema>(obj, out, version);
	}

	struct AiProfileSchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<rules::AiProfile, &rules::AiProfile::base_difficulty, 4>{
				"base_difficulty", FieldPresence::optional, write_ai_tier, read_ai_tier},
			Field<rules::AiProfile, &rules::AiProfile::aggression, 4>{"aggression",
																	  FieldPresence::optional},
			Field<rules::AiProfile, &rules::AiProfile::card_advantage, 4>{"card_advantage",
																		  FieldPresence::optional},
			Field<rules::AiProfile, &rules::AiProfile::tempo, 4>{"tempo", FieldPresence::optional},
			Field<rules::AiProfile, &rules::AiProfile::patience, 4>{"patience",
																	FieldPresence::optional},
			Field<rules::AiProfile, &rules::AiProfile::risk_tolerance, 4>{"risk_tolerance",
																		  FieldPresence::optional},
			Field<rules::AiProfile, &rules::AiProfile::mulligan_min_lands, 4>{
				"mulligan_min_lands", FieldPresence::optional},
			Field<rules::AiProfile, &rules::AiProfile::mulligan_max_lands, 4>{
				"mulligan_max_lands", FieldPresence::optional},
			Field<rules::AiProfile, &rules::AiProfile::mulligan_curve_cap, 4>{
				"mulligan_curve_cap", FieldPresence::optional},
			Field<rules::AiProfile, &rules::AiProfile::max_mulligans, 4>{"max_mulligans",
																		 FieldPresence::optional},
			Field<rules::AiProfile, &rules::AiProfile::use_lookahead, 4>{"use_lookahead",
																		 FieldPresence::optional},
			Field<rules::AiProfile, &rules::AiProfile::hold_creatures_main2, 4>{
				"hold_creatures_main2", FieldPresence::optional},
			Field<rules::AiProfile, &rules::AiProfile::max_instant_lookahead_sims, 4>{
				"max_instant_lookahead_sims", FieldPresence::optional},
			Field<rules::AiProfile, &rules::AiProfile::search_beam_width, 5>{
				"search_beam_width", FieldPresence::optional},
			Field<rules::AiProfile, &rules::AiProfile::ismcts_determinizations, 5>{
				"ismcts_determinizations", FieldPresence::optional});
	};

	void write_opt_ai_profile(labrador::JsonWriter& w, std::string_view k,
							  const std::optional<rules::AiProfile>& prof)
	{
		if (!prof.has_value())
		{
			return;
		}
		w.key(k);
		w.begin_object();
		write_fields<AiProfileSchema>(w, *prof, current_resume_schema_version);
		w.end_object();
	}
	void read_opt_ai_profile(const labrador::JsonValue& n, const char* k,
							 std::optional<rules::AiProfile>& out, int version)
	{
		const labrador::JsonValue obj = n.object(k);
		reject_unknown_keys_for_version<4, current_resume_schema_version, AiProfileSchema>(obj,
																						   version);
		rules::AiProfile prof;
		read_fields<AiProfileSchema>(obj, prof, version);
		prof.clamp_to_valid_ranges();
		out = prof;
	}

	struct DuelResumeContextSchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<DuelResumeContext, &DuelResumeContext::kind, 2>{
				"kind", FieldPresence::required, write_resume_kind, read_resume_kind},
			Field<DuelResumeContext, &DuelResumeContext::club_id, 2>{"club_id"},
			Field<DuelResumeContext, &DuelResumeContext::npc, 2>{"npc", FieldPresence::required,
																 write_npc, read_npc},
			Field<DuelResumeContext, &DuelResumeContext::seed, 2>{"seed"},
			Field<DuelResumeContext, &DuelResumeContext::ai_tier, 2>{
				"ai_tier", FieldPresence::required, write_ai_tier, read_ai_tier},
			Field<DuelResumeContext, &DuelResumeContext::boss_bgm, 2>{"boss_bgm"},
			Field<DuelResumeContext, &DuelResumeContext::rematch_mode, 2>{"rematch_mode"},
			Field<DuelResumeContext, &DuelResumeContext::round_index, 2>{"round_index"},
			Field<DuelResumeContext, &DuelResumeContext::player_deck_name, 2>{"player_deck_name"},
			Field<DuelResumeContext, &DuelResumeContext::player_deck_cards, 2>{"player_deck_cards"},
			Field<DuelResumeContext, &DuelResumeContext::opp_deck_cards, 2>{"opp_deck_cards"},
			Field<DuelResumeContext, &DuelResumeContext::is_title_defense, 4>{
				"is_title_defense", FieldPresence::optional_omit_default},
			Field<DuelResumeContext, &DuelResumeContext::ai_profile, 4>{
				"ai_profile", FieldPresence::optional_omit_default, write_opt_ai_profile,
				read_opt_ai_profile});
	};

	struct LimitedMatchupSchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<world::LimitedMatchup, &world::LimitedMatchup::round_index, 2>{"round_index"},
			Field<world::LimitedMatchup, &world::LimitedMatchup::opponent_name, 2>{"opponent_name"},
			Field<world::LimitedMatchup, &world::LimitedMatchup::deck, 2>{"deck"},
			Field<world::LimitedMatchup, &world::LimitedMatchup::ai_tier, 2>{
				"ai_tier", FieldPresence::required, write_ai_tier, read_ai_tier},
			Field<world::LimitedMatchup, &world::LimitedMatchup::reward_currency, 2>{
				"reward_currency"},
			Field<world::LimitedMatchup, &world::LimitedMatchup::completed, 2>{"completed"},
			Field<world::LimitedMatchup, &world::LimitedMatchup::won, 2>{"won"});
	};

	void write_limited_rounds(labrador::JsonWriter& w, std::string_view k,
							  const std::vector<world::LimitedMatchup>& rounds)
	{
		w.key(k);
		w.begin_array();
		for (const world::LimitedMatchup& round : rounds)
		{
			w.begin_object();
			write_fields<LimitedMatchupSchema>(w, round, current_resume_schema_version);
			w.end_object();
		}
		w.end_array();
	}
	void read_limited_rounds(const labrador::JsonValue& n, const char* k,
							 std::vector<world::LimitedMatchup>& out, int version)
	{
		const labrador::JsonValue arr = n.array(k);
		require_element_limit(arr, arr.size(), k_max_rounds, k);
		out.clear();
		out.reserve(arr.size());
		for (std::size_t i = 0; i < arr.size(); ++i)
		{
			const labrador::JsonValue rnode = arr.at(i);
			reject_unknown_keys_for_version<2, current_resume_schema_version, LimitedMatchupSchema>(
				rnode, version);
			world::LimitedMatchup round;
			read_fields<LimitedMatchupSchema>(rnode, round, version);
			out.push_back(std::move(round));
		}
	}

	void write_mana_float_array(labrador::JsonWriter& w, std::string_view key_name,
								const std::array<float, rules::mana_color_count>& values)
	{
		w.key(key_name);
		w.begin_array();
		for (const float v : values)
		{
			w.number(static_cast<double>(v));
		}
		w.end_array();
	}

	void read_mana_float_array(const labrador::JsonValue& n, const char* key_name,
							   std::array<float, rules::mana_color_count>& out, int)
	{
		const labrador::JsonValue arr = n.array(key_name);
		if (arr.size() != rules::mana_color_count)
		{
			throw std::runtime_error(arr.where() + ": expected array of size " +
									 std::to_string(rules::mana_color_count) + ", got " +
									 std::to_string(arr.size()) + ".");
		}
		for (std::size_t i = 0; i < rules::mana_color_count; ++i)
		{
			const double raw = arr.at(i).as_number_double();
			if (!std::isfinite(raw))
			{
				throw std::runtime_error(arr.at(i).where() + ": expected finite number.");
			}
			out[i] = static_cast<float>(raw);
		}
	}

	struct DraftSeatMemorySchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<world::DraftSeatMemory, &world::DraftSeatMemory::signal_weights, 5>{
				"signal_weights", FieldPresence::optional, write_mana_float_array,
				read_mana_float_array},
			Field<world::DraftSeatMemory, &world::DraftSeatMemory::picked_weights, 5>{
				"picked_weights", FieldPresence::optional, write_mana_float_array,
				read_mana_float_array},
			Field<world::DraftSeatMemory, &world::DraftSeatMemory::primary_color, 5>{
				"primary_color", FieldPresence::optional},
			Field<world::DraftSeatMemory, &world::DraftSeatMemory::secondary_color, 5>{
				"secondary_color", FieldPresence::optional},
			Field<world::DraftSeatMemory, &world::DraftSeatMemory::picks_made, 5>{
				"picks_made", FieldPresence::optional});
	};

	void write_seat_memories(
		labrador::JsonWriter& w, std::string_view key_name,
		const std::array<world::DraftSeatMemory, world::limited_seat_count>& memories)
	{
		w.key(key_name);
		w.begin_array();
		for (const world::DraftSeatMemory& mem : memories)
		{
			w.begin_object();
			write_fields<DraftSeatMemorySchema>(w, mem, current_resume_schema_version);
			w.end_object();
		}
		w.end_array();
	}

	void read_seat_memories(const labrador::JsonValue& n, const char* key_name,
							std::array<world::DraftSeatMemory, world::limited_seat_count>& out,
							int version)
	{
		const labrador::JsonValue arr = n.array(key_name);
		if (arr.size() != world::limited_seat_count)
		{
			throw std::runtime_error(arr.where() + ": expected array of size " +
									 std::to_string(world::limited_seat_count) + ", got " +
									 std::to_string(arr.size()) + ".");
		}
		for (std::size_t i = 0; i < world::limited_seat_count; ++i)
		{
			const labrador::JsonValue mnode = arr.at(i);
			reject_unknown_keys_for_version<5, current_resume_schema_version,
											DraftSeatMemorySchema>(mnode, version);
			world::DraftSeatMemory mem;
			read_fields<DraftSeatMemorySchema>(mnode, mem, version);
			out[i] = mem;
		}
	}

	struct LimitedRunStateSchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<world::LimitedRunState, &world::LimitedRunState::format, 2>{
				"format", FieldPresence::required, write_limited_format, read_limited_format},
			Field<world::LimitedRunState, &world::LimitedRunState::stage, 2>{
				"stage", FieldPresence::required, write_limited_stage, read_limited_stage},
			Field<world::LimitedRunState, &world::LimitedRunState::seed, 2>{"seed"},
			Field<world::LimitedRunState, &world::LimitedRunState::player_pool, 2>{"player_pool"},
			Field<world::LimitedRunState, &world::LimitedRunState::pack_index, 2>{"pack_index"},
			Field<world::LimitedRunState, &world::LimitedRunState::pick_index, 2>{"pick_index"},
			Field<world::LimitedRunState, &world::LimitedRunState::seat_pools, 2>{
				"seat_pools", FieldPresence::required, write_seat_card_arrays,
				read_seat_card_arrays},
			Field<world::LimitedRunState, &world::LimitedRunState::current_packs, 2>{
				"current_packs", FieldPresence::required, write_seat_card_arrays,
				read_seat_card_arrays},
			Field<world::LimitedRunState, &world::LimitedRunState::player_deck, 2>{
				"player_deck", FieldPresence::required, write_limited_player_deck,
				read_limited_player_deck},
			Field<world::LimitedRunState, &world::LimitedRunState::rounds, 2>{
				"rounds", FieldPresence::required, write_limited_rounds, read_limited_rounds},
			Field<world::LimitedRunState, &world::LimitedRunState::current_round, 2>{
				"current_round"},
			Field<world::LimitedRunState, &world::LimitedRunState::wins, 2>{"wins"},
			Field<world::LimitedRunState, &world::LimitedRunState::losses, 2>{"losses"},
			Field<world::LimitedRunState, &world::LimitedRunState::finished, 2>{"finished"},
			Field<world::LimitedRunState, &world::LimitedRunState::won, 2>{"won"},
			Field<world::LimitedRunState, &world::LimitedRunState::is_keeper, 3>{
				"is_keeper", FieldPresence::optional_omit_default},
			Field<world::LimitedRunState, &world::LimitedRunState::cube_id, 3>{
				"cube_id", FieldPresence::optional_omit_default},
			Field<world::LimitedRunState, &world::LimitedRunState::pool_granted_to_collection, 3>{
				"pool_granted_to_collection", FieldPresence::optional_omit_default},
			Field<world::LimitedRunState, &world::LimitedRunState::seat_memories, 5>{
				"seat_memories", FieldPresence::optional, write_seat_memories, read_seat_memories});
	};

	struct TournamentMatchupSchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<world::TournamentMatchup, &world::TournamentMatchup::round_index, 2>{
				"round_index"},
			Field<world::TournamentMatchup, &world::TournamentMatchup::club_id, 2>{"club_id"},
			Field<world::TournamentMatchup, &world::TournamentMatchup::npc_id, 2>{"npc_id"},
			Field<world::TournamentMatchup, &world::TournamentMatchup::npc_name, 2>{"npc_name"},
			Field<world::TournamentMatchup, &world::TournamentMatchup::npc_title, 2>{"npc_title"},
			Field<world::TournamentMatchup, &world::TournamentMatchup::portrait, 2>{"portrait"},
			Field<world::TournamentMatchup, &world::TournamentMatchup::deck_id, 2>{"deck_id"},
			Field<world::TournamentMatchup, &world::TournamentMatchup::ai_tier, 2>{
				"ai_tier", FieldPresence::required, write_ai_tier, read_ai_tier},
			Field<world::TournamentMatchup, &world::TournamentMatchup::reward_currency, 2>{
				"reward_currency"},
			Field<world::TournamentMatchup, &world::TournamentMatchup::is_final, 2>{"is_final"});
	};

	void write_tournament_rounds(labrador::JsonWriter& w, std::string_view k,
								 const std::vector<world::TournamentMatchup>& rounds)
	{
		w.key(k);
		w.begin_array();
		for (const world::TournamentMatchup& round : rounds)
		{
			w.begin_object();
			write_fields<TournamentMatchupSchema>(w, round, current_resume_schema_version);
			w.end_object();
		}
		w.end_array();
	}
	void read_tournament_rounds(const labrador::JsonValue& n, const char* k,
								std::vector<world::TournamentMatchup>& out, int version)
	{
		const labrador::JsonValue arr = n.array(k);
		require_element_limit(arr, arr.size(), k_max_rounds, "tournament.rounds");
		out.clear();
		out.reserve(arr.size());
		for (std::size_t i = 0; i < arr.size(); ++i)
		{
			const labrador::JsonValue rnode = arr.at(i);
			reject_unknown_keys_for_version<2, current_resume_schema_version,
											TournamentMatchupSchema>(rnode, version);
			world::TournamentMatchup round;
			read_fields<TournamentMatchupSchema>(rnode, round, version);
			out.push_back(std::move(round));
		}
	}

	bool is_valid_tournament_format(world::TournamentFormat format) noexcept
	{
		switch (format)
		{
		// Retain legacy_4 (4-round linear cup, 0 entrants) so v2/v3 resume
		// snapshots deserialize cleanly without rewriting bracket structure.
		// world::apply_tournament_round_result() now handles modifier_cups_won
		// for legacy_4 directly when locked_modifiers is non-empty.
		case world::TournamentFormat::legacy_4:
		case world::TournamentFormat::knockout_8:
		case world::TournamentFormat::swiss_4:
		case world::TournamentFormat::daily_cup:
		case world::TournamentFormat::weekly_cup:
			return true;
		}
		return false;
	}

	void write_tournament_format(labrador::JsonWriter& w, std::string_view k,
								 const world::TournamentFormat& format)
	{
		w.key(k);
		w.string(world::to_string(format));
	}
	void read_tournament_format(const labrador::JsonValue& n, const char* k,
								world::TournamentFormat& out, int)
	{
		out = parse_enum_field(n, k, world::parse_tournament_format);
	}

	struct TournamentEntrantSchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<world::TournamentEntrant, &world::TournamentEntrant::seat, 4>{"seat"},
			Field<world::TournamentEntrant, &world::TournamentEntrant::is_player, 4>{"is_player"},
			Field<world::TournamentEntrant, &world::TournamentEntrant::club_id, 4>{"club_id"},
			Field<world::TournamentEntrant, &world::TournamentEntrant::npc_id, 4>{"npc_id"},
			Field<world::TournamentEntrant, &world::TournamentEntrant::name, 4>{"name"},
			Field<world::TournamentEntrant, &world::TournamentEntrant::title, 4>{"title"},
			Field<world::TournamentEntrant, &world::TournamentEntrant::portrait, 4>{"portrait"},
			Field<world::TournamentEntrant, &world::TournamentEntrant::deck_id, 4>{"deck_id"},
			Field<world::TournamentEntrant, &world::TournamentEntrant::ai_tier, 4>{
				"ai_tier", FieldPresence::required, write_ai_tier, read_ai_tier},
			Field<world::TournamentEntrant, &world::TournamentEntrant::match_wins, 4>{"match_wins"},
			Field<world::TournamentEntrant, &world::TournamentEntrant::match_draws, 4>{
				"match_draws"},
			Field<world::TournamentEntrant, &world::TournamentEntrant::match_losses, 4>{
				"match_losses"},
			Field<world::TournamentEntrant, &world::TournamentEntrant::match_points, 4>{
				"match_points"},
			Field<world::TournamentEntrant, &world::TournamentEntrant::omw_pct, 4>{"omw_pct"},
			Field<world::TournamentEntrant, &world::TournamentEntrant::opponent_seats, 4>{
				"opponent_seats", FieldPresence::optional_omit_default});
	};

	void write_tournament_entrants(labrador::JsonWriter& w, std::string_view k,
								   const std::vector<world::TournamentEntrant>& entrants)
	{
		w.key(k);
		w.begin_array();
		for (const world::TournamentEntrant& ent : entrants)
		{
			w.begin_object();
			write_fields<TournamentEntrantSchema>(w, ent, current_resume_schema_version);
			w.end_object();
		}
		w.end_array();
	}
	void read_tournament_entrants(const labrador::JsonValue& n, const char* k,
								  std::vector<world::TournamentEntrant>& out, int version)
	{
		const labrador::JsonValue arr = n.array(k);
		require_element_limit(arr, arr.size(), k_max_rounds, "tournament.entrants");
		out.clear();
		out.reserve(arr.size());
		for (std::size_t i = 0; i < arr.size(); ++i)
		{
			const labrador::JsonValue node = arr.at(i);
			reject_unknown_keys_for_version<4, current_resume_schema_version,
											TournamentEntrantSchema>(node, version);
			world::TournamentEntrant ent;
			read_fields<TournamentEntrantSchema>(node, ent, version);
			out.push_back(std::move(ent));
		}
	}

	struct BracketMatchNodeSchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<world::BracketMatchNode, &world::BracketMatchNode::match_index, 4>{"match_index"},
			Field<world::BracketMatchNode, &world::BracketMatchNode::round_index, 4>{"round_index"},
			Field<world::BracketMatchNode, &world::BracketMatchNode::slot_in_round, 4>{
				"slot_in_round"},
			Field<world::BracketMatchNode, &world::BracketMatchNode::seat_a, 4>{"seat_a"},
			Field<world::BracketMatchNode, &world::BracketMatchNode::seat_b, 4>{"seat_b"},
			Field<world::BracketMatchNode, &world::BracketMatchNode::winner_seat, 4>{"winner_seat"},
			Field<world::BracketMatchNode, &world::BracketMatchNode::completed, 4>{"completed"},
			Field<world::BracketMatchNode, &world::BracketMatchNode::is_player_match, 4>{
				"is_player_match"},
			Field<world::BracketMatchNode, &world::BracketMatchNode::reward_currency, 4>{
				"reward_currency"},
			Field<world::BracketMatchNode, &world::BracketMatchNode::is_final, 4>{"is_final"});
	};

	void write_bracket_matches(labrador::JsonWriter& w, std::string_view k,
							   const std::vector<world::BracketMatchNode>& matches)
	{
		w.key(k);
		w.begin_array();
		for (const world::BracketMatchNode& node : matches)
		{
			w.begin_object();
			write_fields<BracketMatchNodeSchema>(w, node, current_resume_schema_version);
			w.end_object();
		}
		w.end_array();
	}
	void read_bracket_matches(const labrador::JsonValue& n, const char* k,
							  std::vector<world::BracketMatchNode>& out, int version)
	{
		const labrador::JsonValue arr = n.array(k);
		require_element_limit(arr, arr.size(), 256u, "tournament.bracket_matches");
		out.clear();
		out.reserve(arr.size());
		for (std::size_t i = 0; i < arr.size(); ++i)
		{
			const labrador::JsonValue node = arr.at(i);
			reject_unknown_keys_for_version<4, current_resume_schema_version,
											BracketMatchNodeSchema>(node, version);
			world::BracketMatchNode match;
			read_fields<BracketMatchNodeSchema>(node, match, version);
			out.push_back(std::move(match));
		}
	}

	struct TournamentBracketSchema
	{
		static constexpr auto fields = std::make_tuple(
			Field<world::TournamentBracket, &world::TournamentBracket::seed, 2>{"seed"},
			Field<world::TournamentBracket, &world::TournamentBracket::rounds, 2>{
				"rounds", FieldPresence::required, write_tournament_rounds, read_tournament_rounds},
			Field<world::TournamentBracket, &world::TournamentBracket::current_round, 2>{
				"current_round"},
			Field<world::TournamentBracket, &world::TournamentBracket::finished, 2>{"finished"},
			Field<world::TournamentBracket, &world::TournamentBracket::won, 2>{"won"},
			Field<world::TournamentBracket, &world::TournamentBracket::format, 4>{
				"format", FieldPresence::optional, write_tournament_format, read_tournament_format},
			Field<world::TournamentBracket, &world::TournamentBracket::total_rounds, 4>{
				"total_rounds", FieldPresence::optional},
			Field<world::TournamentBracket, &world::TournamentBracket::entrants, 4>{
				"entrants", FieldPresence::optional_omit_default, write_tournament_entrants,
				read_tournament_entrants},
			Field<world::TournamentBracket, &world::TournamentBracket::bracket_matches, 4>{
				"bracket_matches", FieldPresence::optional_omit_default, write_bracket_matches,
				read_bracket_matches},
			Field<world::TournamentBracket, &world::TournamentBracket::challenge_seed, 4>{
				"challenge_seed", FieldPresence::optional_omit_default},
			Field<world::TournamentBracket, &world::TournamentBracket::locked_modifiers, 4>{
				"locked_modifiers", FieldPresence::optional_omit_default},
			Field<world::TournamentBracket, &world::TournamentBracket::loaner_deck_id, 4>{
				"loaner_deck_id", FieldPresence::optional_omit_default},
			Field<world::TournamentBracket, &world::TournamentBracket::challenge_score, 4>{
				"challenge_score", FieldPresence::optional_omit_default});
	};
} // namespace

void write_duel_context(labrador::JsonWriter& writer, const DuelResumeContext& ctx)
{
	writer.begin_object();
	write_fields<DuelResumeContextSchema>(writer, ctx, current_resume_schema_version);
	writer.end_object();
}

DuelResumeContext read_duel_context(const labrador::JsonValue& node, int version)
{
	reject_unknown_keys_for_version<2, current_resume_schema_version, DuelResumeContextSchema>(
		node, version);
	DuelResumeContext ctx;
	read_fields<DuelResumeContextSchema>(node, ctx, version);
	return ctx;
}

void validate_duel_context(const DuelResumeContext& ctx, const world::PackData& pack)
{
	if (!is_valid_ai_difficulty(ctx.ai_tier))
	{
		throw std::runtime_error("Resume snapshot field 'duel_context.ai_tier' has invalid value.");
	}
	if (ctx.is_title_defense && ctx.kind != DuelResumeKind::campaign)
	{
		throw std::runtime_error("Resume snapshot field 'duel_context.is_title_defense' can only "
								 "be true when 'kind' is 'campaign'.");
	}
	if (ctx.npc.master_ai_tier.has_value() && !is_valid_ai_difficulty(*ctx.npc.master_ai_tier))
	{
		throw std::runtime_error(
			"Resume snapshot field 'duel_context.npc.master_ai_tier' has invalid value.");
	}
	if (ctx.ai_profile.has_value() && !is_valid_ai_difficulty(ctx.ai_profile->base_difficulty))
	{
		throw std::runtime_error(
			"Resume snapshot field 'duel_context.ai_profile.base_difficulty' has invalid value.");
	}
	validate_rule_overrides(ctx.npc.rule_overrides, pack, "duel_context.npc.rule_overrides");
	if (!ctx.club_id.empty())
	{
		const world::ClubDef* club = world::find_club(pack, ctx.club_id);
		if (club == nullptr)
		{
			throw std::runtime_error(
				"Resume snapshot field 'duel_context.club_id' references unknown club_id '" +
				ctx.club_id + "' for pack '" + pack.id + "'.");
		}
		if (!ctx.npc.id.empty() && ctx.kind == DuelResumeKind::campaign)
		{
			bool found_npc = false;
			for (const world::NpcDef& npc : club->npcs)
			{
				if (npc.id == ctx.npc.id)
				{
					found_npc = true;
					break;
				}
			}
			if (!found_npc && ctx.npc.role == world::NpcRole::rival)
			{
				if (const world::RivalArcDef* arc = world::find_rival_arc(pack, ctx.npc.id))
				{
					for (const world::RivalStageDef& stage : arc->stages)
					{
						if (stage.club_id == ctx.club_id)
						{
							found_npc = true;
							break;
						}
					}
				}
			}
			if (!found_npc)
			{
				throw std::runtime_error(
					"Resume snapshot field 'duel_context.npc.id' references unknown npc_id '" +
					ctx.npc.id + "' in club '" + ctx.club_id + "'.");
			}
		}
	}
	validate_card_list(pack, ctx.player_deck_cards, "duel_context.player_deck_cards");
	validate_card_list(pack, ctx.opp_deck_cards, "duel_context.opp_deck_cards");
}

void write_limited_run(labrador::JsonWriter& writer, const world::LimitedRunState& run)
{
	writer.begin_object();
	write_fields<LimitedRunStateSchema>(writer, run, current_resume_schema_version);
	writer.end_object();
}

world::LimitedRunState read_limited_run(const labrador::JsonValue& node, int version)
{
	reject_unknown_keys_for_version<2, current_resume_schema_version, LimitedRunStateSchema>(
		node, version);
	world::LimitedRunState run;
	read_fields<LimitedRunStateSchema>(node, run, version);
	return run;
}

void validate_limited_run(const world::LimitedRunState& run, const world::PackData& pack)
{
	if (!is_valid_limited_format(run.format))
	{
		throw std::runtime_error("Resume snapshot field 'limited_run.format' has invalid value.");
	}
	if (!is_valid_limited_stage(run.stage))
	{
		throw std::runtime_error("Resume snapshot field 'limited_run.stage' has invalid value.");
	}
	if (run.format == world::LimitedFormat::sealed && run.stage == world::LimitedStage::drafting)
	{
		throw std::runtime_error(
			"Resume snapshot field 'limited_run' cannot have stage 'drafting' for sealed format.");
	}
	if (run.finished != (run.stage == world::LimitedStage::finished))
	{
		throw std::runtime_error(
			"Resume snapshot field 'limited_run.finished' does not match stage '" +
			std::string(world::to_string(run.stage)) + "'.");
	}

	const world::LimitedCubeDef* active_cube = nullptr;
	if (!run.cube_id.empty())
	{
		active_cube = world::find_limited_cube(pack, run.cube_id);
		if (active_cube == nullptr)
		{
			throw std::runtime_error(
				"Resume snapshot field 'limited_run.cube_id' references unknown cube_id '" +
				run.cube_id + "' for pack '" + pack.id + "'.");
		}
	}
	const int expected_pack_count =
		active_cube != nullptr ? active_cube->pack_count : world::draft_pack_count;
	const int expected_max_pack_size =
		active_cube != nullptr ? active_cube->pack_size : world::draft_pack_size;

	validate_card_list(pack, run.player_pool, "limited_run.player_pool");
	for (std::size_t s = 0; s < world::limited_seat_count; ++s)
	{
		const std::string s_idx = std::to_string(s);
		validate_card_list(pack, run.seat_pools[s], "limited_run.seat_pools[" + s_idx + "]");
		validate_card_list(pack, run.current_packs[s], "limited_run.current_packs[" + s_idx + "]");
		const world::DraftSeatMemory& mem = run.seat_memories[s];
		const std::string mem_prefix = "limited_run.seat_memories[" + s_idx + "]";
		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			if (!std::isfinite(mem.signal_weights[c]) || mem.signal_weights[c] < 0.0f)
			{
				throw std::runtime_error("Resume snapshot field '" + mem_prefix +
										 ".signal_weights[" + std::to_string(c) +
										 "]' must be finite and >= 0.");
			}
			if (!std::isfinite(mem.picked_weights[c]) || mem.picked_weights[c] < 0.0f)
			{
				throw std::runtime_error("Resume snapshot field '" + mem_prefix +
										 ".picked_weights[" + std::to_string(c) +
										 "]' must be finite and >= 0.");
			}
		}
		if (mem.primary_color < -1 ||
			mem.primary_color >= static_cast<int>(rules::mana_color_count))
		{
			throw std::runtime_error("Resume snapshot field '" + mem_prefix +
									 ".primary_color' out of range [-1, " +
									 std::to_string(static_cast<int>(rules::mana_color_count) - 1) +
									 "].");
		}
		if (mem.secondary_color < -1 ||
			mem.secondary_color >= static_cast<int>(rules::mana_color_count))
		{
			throw std::runtime_error("Resume snapshot field '" + mem_prefix +
									 ".secondary_color' out of range [-1, " +
									 std::to_string(static_cast<int>(rules::mana_color_count) - 1) +
									 "].");
		}
		if (mem.picks_made < 0)
		{
			throw std::runtime_error("Resume snapshot field '" + mem_prefix +
									 ".picks_made' must be >= 0.");
		}
	}
	validate_limited_player_deck_entries(run.player_deck,
										 "Resume snapshot field 'limited_run.player_deck'");
	for (std::size_t i = 0; i < run.player_deck.size(); ++i)
	{
		require_card(pack, run.player_deck[i].card_id,
					 "limited_run.player_deck[" + std::to_string(i) + "].card_id");
	}
	for (std::size_t r = 0; r < run.rounds.size(); ++r)
	{
		const world::LimitedMatchup& round = run.rounds[r];
		const std::string prefix = "limited_run.rounds[" + std::to_string(r) + "]";
		if (round.round_index != static_cast<int>(r))
		{
			throw std::runtime_error("Resume snapshot field '" + prefix + ".round_index' is " +
									 std::to_string(round.round_index) + " (expected " +
									 std::to_string(r) + ").");
		}
		if (round.reward_currency < 0)
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".reward_currency' must be >= 0 (got " +
									 std::to_string(round.reward_currency) + ").");
		}
		if (!is_valid_ai_difficulty(round.ai_tier))
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".ai_tier' has invalid value.");
		}
		if (run.stage == world::LimitedStage::gauntlet && round.deck.empty())
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".deck' must not be empty during gauntlet.");
		}
		validate_card_list(pack, round.deck, prefix + ".deck");
	}
	if (run.wins < 0 || run.losses < 0 || static_cast<std::size_t>(run.wins) > run.rounds.size() ||
		static_cast<std::size_t>(run.losses) > run.rounds.size() ||
		static_cast<std::size_t>(run.wins + run.losses) > run.rounds.size())
	{
		throw std::runtime_error("Resume snapshot field 'limited_run' has invalid wins/losses (" +
								 std::to_string(run.wins) + "/" + std::to_string(run.losses) +
								 " for " + std::to_string(run.rounds.size()) + " rounds).");
	}
	if (run.stage == world::LimitedStage::deck_building)
	{
		if (run.current_round < 0 ||
			static_cast<std::size_t>(run.current_round) > run.rounds.size())
		{
			throw std::runtime_error("Resume snapshot field 'limited_run.current_round' is " +
									 std::to_string(run.current_round) + " (out of range for " +
									 std::to_string(run.rounds.size()) + " rounds).");
		}
	}
	if (run.stage == world::LimitedStage::drafting)
	{
		if (run.pack_index < 0 || run.pack_index >= expected_pack_count)
		{
			throw std::runtime_error("Resume snapshot field 'limited_run.pack_index' is " +
									 std::to_string(run.pack_index) + " (expected [0, " +
									 std::to_string(expected_pack_count - 1) + "]).");
		}
		if (run.pick_index < 0 || run.pick_index >= expected_max_pack_size)
		{
			throw std::runtime_error("Resume snapshot field 'limited_run.pick_index' is " +
									 std::to_string(run.pick_index) + " (expected [0, " +
									 std::to_string(expected_max_pack_size - 1) + "]).");
		}
		const std::size_t cur_pack_size = run.current_packs[0].size();
		if (cur_pack_size == 0 || cur_pack_size > static_cast<std::size_t>(expected_max_pack_size))
		{
			throw std::runtime_error(
				"Resume snapshot field 'limited_run.current_packs[0]' must have size in [1, " +
				std::to_string(expected_max_pack_size) + "] while drafting (got " +
				std::to_string(cur_pack_size) + ").");
		}
		for (std::size_t s = 1; s < world::limited_seat_count; ++s)
		{
			if (run.current_packs[s].size() != cur_pack_size)
			{
				throw std::runtime_error(
					"Resume snapshot field 'limited_run.current_packs[" + std::to_string(s) +
					"]' size " + std::to_string(run.current_packs[s].size()) +
					" does not match seat 0 size " + std::to_string(cur_pack_size) + ".");
			}
		}
	}
	else if (run.stage == world::LimitedStage::gauntlet)
	{
		if (run.rounds.empty() || run.current_round < 0 ||
			static_cast<std::size_t>(run.current_round) >= run.rounds.size())
		{
			throw std::runtime_error("Resume snapshot field 'limited_run.current_round' is " +
									 std::to_string(run.current_round) + " (expected [0, " +
									 std::to_string(run.rounds.size()) + ")) during gauntlet.");
		}
	}
	else if (run.stage == world::LimitedStage::finished)
	{
		if (run.current_round < 0 ||
			static_cast<std::size_t>(run.current_round) > run.rounds.size())
		{
			throw std::runtime_error("Resume snapshot field 'limited_run.current_round' is " +
									 std::to_string(run.current_round) + " (out of range for " +
									 std::to_string(run.rounds.size()) + " rounds).");
		}
	}
}

void write_tournament_bracket(labrador::JsonWriter& writer, const world::TournamentBracket& bracket)
{
	writer.begin_object();
	write_fields<TournamentBracketSchema>(writer, bracket, current_resume_schema_version);
	writer.end_object();
}

world::TournamentBracket read_tournament_bracket(const labrador::JsonValue& node, int version)
{
	reject_unknown_keys_for_version<2, current_resume_schema_version, TournamentBracketSchema>(
		node, version);
	world::TournamentBracket bracket;
	read_fields<TournamentBracketSchema>(node, bracket, version);
	// v2/v3 resume snapshots omit 'format' and 'total_rounds', defaulting to
	// legacy_4 / 4. Align total_rounds to the serialized round count so older
	// linear brackets with != 4 rounds stay valid without altering entrants.
	if (version < 4 && bracket.format == world::TournamentFormat::legacy_4 &&
		!bracket.rounds.empty())
	{
		bracket.total_rounds = static_cast<int>(bracket.rounds.size());
	}
	return bracket;
}

void validate_tournament_bracket(const world::TournamentBracket& bracket,
								 const std::optional<DuelResumeContext>& duel_context,
								 const world::PackData& pack)
{
	if (!is_valid_tournament_format(bracket.format))
	{
		throw std::runtime_error("Resume snapshot field 'tournament.format' has invalid value.");
	}
	if (bracket.total_rounds < 1)
	{
		throw std::runtime_error(
			"Resume snapshot field 'tournament.total_rounds' must be >= 1 (got " +
			std::to_string(bracket.total_rounds) + ").");
	}
	if (!is_valid_modifier_flags(bracket.locked_modifiers))
	{
		throw std::runtime_error(
			"Resume snapshot field 'tournament.locked_modifiers' contains unsupported flag bits.");
	}
	{
		std::string conflict_reason;
		if (world::modifiers_conflict(bracket.locked_modifiers, &conflict_reason))
		{
			throw std::runtime_error(
				"Resume snapshot field 'tournament.locked_modifiers' conflicts: " +
				conflict_reason);
		}
	}
	if (!bracket.loaner_deck_id.empty() &&
		world::find_deck(pack, bracket.loaner_deck_id) == nullptr)
	{
		throw std::runtime_error(
			"Resume snapshot field 'tournament.loaner_deck_id' references unknown deck_id '" +
			bracket.loaner_deck_id + "' for pack '" + pack.id + "'.");
	}
	if (bracket.challenge_score < 0)
	{
		throw std::runtime_error(
			"Resume snapshot field 'tournament.challenge_score' must be >= 0 (got " +
			std::to_string(bracket.challenge_score) + ").");
	}
	if (bracket.rounds.empty())
	{
		throw std::runtime_error("Resume snapshot field 'tournament.rounds' must not be empty.");
	}
	if (bracket.current_round < 0)
	{
		throw std::runtime_error(
			"Resume snapshot field 'tournament.current_round' must be >= 0 (got " +
			std::to_string(bracket.current_round) + ").");
	}
	if (!bracket.finished &&
		static_cast<std::size_t>(bracket.current_round) >= bracket.rounds.size())
	{
		throw std::runtime_error("Resume snapshot field 'tournament.current_round' is " +
								 std::to_string(bracket.current_round) + " (expected [0, " +
								 std::to_string(bracket.rounds.size()) + ")).");
	}
	if (!bracket.finished && bracket.current_round >= bracket.total_rounds)
	{
		throw std::runtime_error("Resume snapshot field 'tournament.current_round' is " +
								 std::to_string(bracket.current_round) + " (expected [0, " +
								 std::to_string(bracket.total_rounds) + ")).");
	}
	if (bracket.finished && static_cast<std::size_t>(bracket.current_round) > bracket.rounds.size())
	{
		throw std::runtime_error("Resume snapshot field 'tournament.current_round' is " +
								 std::to_string(bracket.current_round) + " (exceeds rounds size " +
								 std::to_string(bracket.rounds.size()) + ").");
	}
	if (bracket.finished && bracket.current_round > bracket.total_rounds)
	{
		throw std::runtime_error("Resume snapshot field 'tournament.current_round' is " +
								 std::to_string(bracket.current_round) + " (exceeds total_rounds " +
								 std::to_string(bracket.total_rounds) + ").");
	}
	const bool is_knockout_format = bracket.format == world::TournamentFormat::knockout_8 ||
									bracket.format == world::TournamentFormat::daily_cup ||
									bracket.format == world::TournamentFormat::weekly_cup;
	if (is_knockout_format)
	{
		if (bracket.total_rounds > 3)
		{
			throw std::runtime_error("Resume snapshot field 'tournament.total_rounds' must be in "
									 "[1, 3] for knockout format (got " +
									 std::to_string(bracket.total_rounds) + ").");
		}
		if (bracket.entrants.size() != static_cast<std::size_t>(world::tournament_entrant_count))
		{
			throw std::runtime_error("Resume snapshot field 'tournament.entrants' must have size " +
									 std::to_string(world::tournament_entrant_count) +
									 " for knockout format (got " +
									 std::to_string(bracket.entrants.size()) + ").");
		}
		if (!bracket.entrants[0].is_player)
		{
			throw std::runtime_error("Resume snapshot field 'tournament.entrants[0].is_player' "
									 "must be true for knockout format.");
		}
		if (bracket.bracket_matches.size() != 7u)
		{
			throw std::runtime_error("Resume snapshot field 'tournament.bracket_matches' must have "
									 "size 7 for knockout format (got " +
									 std::to_string(bracket.bracket_matches.size()) + ").");
		}
	}
	else if (bracket.format == world::TournamentFormat::swiss_4)
	{
		if (bracket.total_rounds > world::swiss_round_count)
		{
			throw std::runtime_error(
				"Resume snapshot field 'tournament.total_rounds' must be in [1, " +
				std::to_string(world::swiss_round_count) + "] for swiss_4 format (got " +
				std::to_string(bracket.total_rounds) + ").");
		}
		if (bracket.entrants.size() != static_cast<std::size_t>(world::tournament_entrant_count))
		{
			throw std::runtime_error("Resume snapshot field 'tournament.entrants' must have size " +
									 std::to_string(world::tournament_entrant_count) +
									 " for swiss_4 format (got " +
									 std::to_string(bracket.entrants.size()) + ").");
		}
		if (!bracket.entrants[0].is_player)
		{
			throw std::runtime_error("Resume snapshot field 'tournament.entrants[0].is_player' "
									 "must be true for swiss_4 format.");
		}
		if (bracket.bracket_matches.empty())
		{
			throw std::runtime_error("Resume snapshot field 'tournament.bracket_matches' must not "
									 "be empty for swiss_4 format.");
		}
	}
	for (std::size_t r = 0; r < bracket.rounds.size(); ++r)
	{
		const world::TournamentMatchup& round = bracket.rounds[r];
		const std::string prefix = "tournament.rounds[" + std::to_string(r) + "]";
		if (round.round_index != static_cast<int>(r))
		{
			throw std::runtime_error("Resume snapshot field '" + prefix + ".round_index' is " +
									 std::to_string(round.round_index) + " (expected " +
									 std::to_string(r) + ").");
		}
		if (round.reward_currency < 0)
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".reward_currency' must be >= 0 (got " +
									 std::to_string(round.reward_currency) + ").");
		}
		if (!is_valid_ai_difficulty(round.ai_tier))
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".ai_tier' has invalid value.");
		}
		if (round.deck_id.empty() || world::find_deck(pack, round.deck_id) == nullptr)
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".deck_id' references unknown deck_id '" + round.deck_id +
									 "' for pack '" + pack.id + "'.");
		}
		if (!round.club_id.empty() && world::find_club(pack, round.club_id) == nullptr)
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".club_id' references unknown club_id '" + round.club_id +
									 "' for pack '" + pack.id + "'.");
		}
	}
	const int entrant_count = static_cast<int>(bracket.entrants.size());
	for (std::size_t i = 0; i < bracket.entrants.size(); ++i)
	{
		const world::TournamentEntrant& ent = bracket.entrants[i];
		const std::string prefix = "tournament.entrants[" + std::to_string(i) + "]";
		if (ent.seat != static_cast<int>(i))
		{
			throw std::runtime_error("Resume snapshot field '" + prefix + ".seat' is " +
									 std::to_string(ent.seat) + " (expected " + std::to_string(i) +
									 ").");
		}
		if ((is_knockout_format || bracket.format == world::TournamentFormat::swiss_4) && i > 0 &&
			ent.is_player)
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".is_player' must be false for non-player seats.");
		}
		if (!is_valid_ai_difficulty(ent.ai_tier))
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".ai_tier' has invalid value.");
		}
		if (ent.match_wins < 0 || ent.match_draws < 0 || ent.match_losses < 0 ||
			ent.match_points < 0)
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 "' has negative match record counter.");
		}
		const std::int64_t played = static_cast<std::int64_t>(ent.match_wins) +
									static_cast<std::int64_t>(ent.match_draws) +
									static_cast<std::int64_t>(ent.match_losses);
		if (played > static_cast<std::int64_t>(k_max_rounds))
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 "' has total matches played " + std::to_string(played) +
									 " exceeding limit of " + std::to_string(k_max_rounds) + ".");
		}
		if (static_cast<std::int64_t>(ent.match_points) > played * std::int64_t{3})
		{
			throw std::runtime_error("Resume snapshot field '" + prefix + ".match_points' (" +
									 std::to_string(ent.match_points) +
									 ") exceeds maximum possible (" +
									 std::to_string(played * std::int64_t{3}) + ") for " +
									 std::to_string(played) + " matches played.");
		}
		if (ent.opponent_seats.size() > k_max_rounds)
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".opponent_seats' count " +
									 std::to_string(ent.opponent_seats.size()) +
									 " exceeds limit of " + std::to_string(k_max_rounds) + ".");
		}
		if (!std::isfinite(ent.omw_pct) || ent.omw_pct < 0.0 || ent.omw_pct > 1.0 + 1e-6)
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".omw_pct' must be finite in [0, 1].");
		}
		if (!ent.deck_id.empty() && world::find_deck(pack, ent.deck_id) == nullptr)
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".deck_id' references unknown deck_id '" + ent.deck_id +
									 "' for pack '" + pack.id + "'.");
		}
		if (!ent.club_id.empty() && world::find_club(pack, ent.club_id) == nullptr)
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".club_id' references unknown club_id '" + ent.club_id +
									 "' for pack '" + pack.id + "'.");
		}
		for (std::size_t oi = 0; oi < ent.opponent_seats.size(); ++oi)
		{
			const int opp = ent.opponent_seats[oi];
			if (opp < 0 || opp >= entrant_count || opp == ent.seat)
			{
				throw std::runtime_error("Resume snapshot field '" + prefix + ".opponent_seats[" +
										 std::to_string(oi) + "]' has invalid seat " +
										 std::to_string(opp) + ".");
			}
		}
	}
	for (std::size_t m = 0; m < bracket.bracket_matches.size(); ++m)
	{
		const world::BracketMatchNode& node = bracket.bracket_matches[m];
		const std::string prefix = "tournament.bracket_matches[" + std::to_string(m) + "]";
		if (node.match_index != static_cast<int>(m))
		{
			throw std::runtime_error("Resume snapshot field '" + prefix + ".match_index' is " +
									 std::to_string(node.match_index) + " (expected " +
									 std::to_string(m) + ").");
		}
		if (node.round_index < 0 || node.round_index >= bracket.total_rounds)
		{
			throw std::runtime_error("Resume snapshot field '" + prefix + ".round_index' is " +
									 std::to_string(node.round_index) + " (expected [0, " +
									 std::to_string(bracket.total_rounds) + ")).");
		}
		if (node.slot_in_round < 0)
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".slot_in_round' must be >= 0.");
		}
		if (node.reward_currency < 0)
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".reward_currency' must be >= 0.");
		}
		if (node.seat_a < -1 || node.seat_a >= entrant_count || node.seat_b < -1 ||
			node.seat_b >= entrant_count)
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 "' has seat index out of range.");
		}
		if (bracket.format == world::TournamentFormat::swiss_4 &&
			(node.seat_a < 0 || node.seat_b < 0))
		{
			throw std::runtime_error(
				"Resume snapshot field '" + prefix +
				"' must have non-negative seat_a and seat_b for swiss_4 format.");
		}
		if (is_knockout_format && node.round_index == 0 && (node.seat_a < 0 || node.seat_b < 0))
		{
			throw std::runtime_error(
				"Resume snapshot field '" + prefix +
				"' must have non-negative seat_a and seat_b in round 0 for knockout format.");
		}
		if (node.seat_a >= 0 && node.seat_b >= 0 && node.seat_a == node.seat_b)
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 "' pairs a seat against itself.");
		}
		if (node.winner_seat < -2 || node.winner_seat >= entrant_count)
		{
			throw std::runtime_error("Resume snapshot field '" + prefix +
									 ".winner_seat' is out of range.");
		}
		const bool involves_player = (node.seat_a == 0 || node.seat_b == 0);
		if (node.is_player_match != involves_player)
		{
			throw std::runtime_error(
				"Resume snapshot field '" + prefix +
				".is_player_match' does not match whether seat 0 is in the match.");
		}
	}
	if (bracket.format == world::TournamentFormat::swiss_4)
	{
		const int last_required_round = std::min(bracket.current_round, bracket.total_rounds - 1);
		for (int r = 0; r <= last_required_round; ++r)
		{
			bool has_round_pairing = false;
			bool has_player_match = false;
			for (const world::BracketMatchNode& node : bracket.bracket_matches)
			{
				if (node.round_index == r)
				{
					has_round_pairing = true;
					if (node.is_player_match)
					{
						has_player_match = true;
					}
				}
			}
			if (!has_round_pairing)
			{
				throw std::runtime_error("Resume snapshot field 'tournament.bracket_matches' is "
										 "missing pairings for swiss_4 round " +
										 std::to_string(r) + ".");
			}
			if (!bracket.finished && r == bracket.current_round && !has_player_match)
			{
				throw std::runtime_error("Resume snapshot field 'tournament.bracket_matches' is "
										 "missing a player match for active swiss_4 round " +
										 std::to_string(r) + ".");
			}
		}
	}
	if (is_knockout_format && !bracket.finished)
	{
		bool found_active_player_match = false;
		for (const world::BracketMatchNode& node : bracket.bracket_matches)
		{
			if (node.round_index == bracket.current_round && node.is_player_match)
			{
				found_active_player_match = true;
				if (node.seat_a < 0 || node.seat_b < 0)
				{
					throw std::runtime_error(
						"Resume snapshot field 'tournament.bracket_matches[" +
						std::to_string(node.match_index) +
						"]' must have non-negative seat_a and seat_b for active knockout round.");
				}
			}
		}
		if (!found_active_player_match)
		{
			throw std::runtime_error("Resume snapshot field 'tournament.bracket_matches' is "
									 "missing a player match for active knockout round " +
									 std::to_string(bracket.current_round) + ".");
		}
	}
	if (duel_context.has_value() && duel_context->kind == DuelResumeKind::tournament)
	{
		if (bracket.finished)
		{
			throw std::runtime_error("Resume snapshot cannot have an active tournament "
									 "'duel_context' when 'tournament.finished' is true.");
		}
		if (duel_context->round_index != bracket.current_round)
		{
			throw std::runtime_error("Resume snapshot field 'duel_context.round_index' (" +
									 std::to_string(duel_context->round_index) +
									 ") does not match tournament.current_round (" +
									 std::to_string(bracket.current_round) + ").");
		}
	}
}
} // namespace manaclub::game::codec
