#include "game/json_codec.h"
#include "game/resume_io.h"

#include <array>
#include <cstddef>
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

		void write_opt_ai_tier(
			labrador::JsonWriter& w,
			std::string_view k,
			const std::optional<rules::AiDifficulty>& tier)
		{
			if (tier.has_value())
			{
				w.key(k);
				w.string(rules::to_string(*tier));
			}
		}
		void read_opt_ai_tier(
			const labrador::JsonValue& n,
			const char* k,
			std::optional<rules::AiDifficulty>& out,
			int)
		{
			out = parse_enum_field(n, k, rules::parse_ai_difficulty);
		}

		void write_dialogue_field(
			labrador::JsonWriter& w,
			std::string_view k,
			const std::vector<world::DialogueVariant>& variants)
		{
			write_dialogue_variants(w, k, variants);
		}
		void read_dialogue_field(
			const labrador::JsonValue& n,
			const char* k,
			std::vector<world::DialogueVariant>& out,
			int)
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

		void write_limited_format(labrador::JsonWriter& w, std::string_view k, const world::LimitedFormat& fmt)
		{
			w.key(k);
			w.string(world::to_string(fmt));
		}
		void read_limited_format(const labrador::JsonValue& n, const char* k, world::LimitedFormat& out, int)
		{
			out = parse_enum_field(n, k, world::parse_limited_format);
		}

		void write_limited_stage(labrador::JsonWriter& w, std::string_view k, const world::LimitedStage& st)
		{
			w.key(k);
			w.string(world::to_string(st));
		}
		void read_limited_stage(const labrador::JsonValue& n, const char* k, world::LimitedStage& out, int)
		{
			out = parse_enum_field(n, k, world::parse_limited_stage);
		}

		void write_seat_card_arrays(
			labrador::JsonWriter& w,
			std::string_view key_name,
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
		void read_seat_card_arrays(
			const labrador::JsonValue& n,
			const char* key_name,
			std::array<std::vector<std::string>, world::limited_seat_count>& out,
			int)
		{
			const labrador::JsonValue arr = n.array(key_name);
			if (arr.size() != world::limited_seat_count)
			{
				throw std::runtime_error(
					arr.where() + ": expected array of size " +
					std::to_string(world::limited_seat_count) + ", got " +
					std::to_string(arr.size()) + ".");
			}
			for (std::size_t i = 0; i < world::limited_seat_count; ++i)
			{
				out[i] = read_string_array_node(arr.at(i), "seat_cards");
			}
		}

		struct NpcDefSchema
		{
			static constexpr auto fields = std::make_tuple(
				Field<world::NpcDef, &world::NpcDef::id, 2>{ "id" },
				Field<world::NpcDef, &world::NpcDef::name, 2>{ "name" },
				Field<world::NpcDef, &world::NpcDef::title, 2>{ "title" },
				Field<world::NpcDef, &world::NpcDef::deck_id, 2>{ "deck_id" },
				Field<world::NpcDef, &world::NpcDef::greeting, 2>{ "greeting" },
				Field<world::NpcDef, &world::NpcDef::reward_currency, 2>{ "reward_currency" },
				Field<world::NpcDef, &world::NpcDef::role, 2>{
					"role", FieldPresence::required, write_npc_role, read_npc_role },
				Field<world::NpcDef, &world::NpcDef::portrait, 2>{ "portrait" },
				Field<world::NpcDef, &world::NpcDef::reward_booster_id, 2>{ "reward_booster_id" },
				Field<world::NpcDef, &world::NpcDef::victory_line, 2>{ "victory_line" },
				Field<world::NpcDef, &world::NpcDef::defeat_line, 2>{ "defeat_line" },
				Field<world::NpcDef, &world::NpcDef::rematch_deck_id, 2>{ "rematch_deck_id" },
				Field<world::NpcDef, &world::NpcDef::ai_tier, 2>{
					"ai_tier", FieldPresence::optional_omit_default,
					write_opt_ai_tier, read_opt_ai_tier },
				Field<world::NpcDef, &world::NpcDef::rematch_greeting, 2>{ "rematch_greeting" },
				Field<world::NpcDef, &world::NpcDef::dialogue_variants, 3>{
					"dialogue_variants", FieldPresence::optional_omit_default,
					write_dialogue_field, read_dialogue_field },
				Field<world::NpcDef, &world::NpcDef::duel_bgm, 3>{
					"duel_bgm", FieldPresence::optional_omit_default });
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
			reject_unknown_keys_for_version<2, current_resume_schema_version, NpcDefSchema>(obj, version);
			read_fields<NpcDefSchema>(obj, out, version);
		}

		struct DuelResumeContextSchema
		{
			static constexpr auto fields = std::make_tuple(
				Field<DuelResumeContext, &DuelResumeContext::kind, 2>{
					"kind", FieldPresence::required, write_resume_kind, read_resume_kind },
				Field<DuelResumeContext, &DuelResumeContext::club_id, 2>{ "club_id" },
				Field<DuelResumeContext, &DuelResumeContext::npc, 2>{
					"npc", FieldPresence::required, write_npc, read_npc },
				Field<DuelResumeContext, &DuelResumeContext::seed, 2>{ "seed" },
				Field<DuelResumeContext, &DuelResumeContext::ai_tier, 2>{
					"ai_tier", FieldPresence::required, write_ai_tier, read_ai_tier },
				Field<DuelResumeContext, &DuelResumeContext::boss_bgm, 2>{ "boss_bgm" },
				Field<DuelResumeContext, &DuelResumeContext::rematch_mode, 2>{ "rematch_mode" },
				Field<DuelResumeContext, &DuelResumeContext::round_index, 2>{ "round_index" },
				Field<DuelResumeContext, &DuelResumeContext::player_deck_name, 2>{ "player_deck_name" },
				Field<DuelResumeContext, &DuelResumeContext::player_deck_cards, 2>{ "player_deck_cards" },
				Field<DuelResumeContext, &DuelResumeContext::opp_deck_cards, 2>{ "opp_deck_cards" });
		};

		struct LimitedMatchupSchema
		{
			static constexpr auto fields = std::make_tuple(
				Field<world::LimitedMatchup, &world::LimitedMatchup::round_index, 2>{ "round_index" },
				Field<world::LimitedMatchup, &world::LimitedMatchup::opponent_name, 2>{ "opponent_name" },
				Field<world::LimitedMatchup, &world::LimitedMatchup::deck, 2>{ "deck" },
				Field<world::LimitedMatchup, &world::LimitedMatchup::ai_tier, 2>{
					"ai_tier", FieldPresence::required, write_ai_tier, read_ai_tier },
				Field<world::LimitedMatchup, &world::LimitedMatchup::reward_currency, 2>{ "reward_currency" },
				Field<world::LimitedMatchup, &world::LimitedMatchup::completed, 2>{ "completed" },
				Field<world::LimitedMatchup, &world::LimitedMatchup::won, 2>{ "won" });
		};

		void write_limited_rounds(
			labrador::JsonWriter& w,
			std::string_view k,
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
		void read_limited_rounds(
			const labrador::JsonValue& n,
			const char* k,
			std::vector<world::LimitedMatchup>& out,
			int version)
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

		struct LimitedRunStateSchema
		{
			static constexpr auto fields = std::make_tuple(
				Field<world::LimitedRunState, &world::LimitedRunState::format, 2>{
					"format", FieldPresence::required, write_limited_format, read_limited_format },
				Field<world::LimitedRunState, &world::LimitedRunState::stage, 2>{
					"stage", FieldPresence::required, write_limited_stage, read_limited_stage },
				Field<world::LimitedRunState, &world::LimitedRunState::seed, 2>{ "seed" },
				Field<world::LimitedRunState, &world::LimitedRunState::player_pool, 2>{ "player_pool" },
				Field<world::LimitedRunState, &world::LimitedRunState::pack_index, 2>{ "pack_index" },
				Field<world::LimitedRunState, &world::LimitedRunState::pick_index, 2>{ "pick_index" },
				Field<world::LimitedRunState, &world::LimitedRunState::seat_pools, 2>{
					"seat_pools", FieldPresence::required, write_seat_card_arrays, read_seat_card_arrays },
				Field<world::LimitedRunState, &world::LimitedRunState::current_packs, 2>{
					"current_packs", FieldPresence::required, write_seat_card_arrays, read_seat_card_arrays },
				Field<world::LimitedRunState, &world::LimitedRunState::player_deck, 2>{ "player_deck" },
				Field<world::LimitedRunState, &world::LimitedRunState::rounds, 2>{
					"rounds", FieldPresence::required, write_limited_rounds, read_limited_rounds },
				Field<world::LimitedRunState, &world::LimitedRunState::current_round, 2>{ "current_round" },
				Field<world::LimitedRunState, &world::LimitedRunState::wins, 2>{ "wins" },
				Field<world::LimitedRunState, &world::LimitedRunState::losses, 2>{ "losses" },
				Field<world::LimitedRunState, &world::LimitedRunState::finished, 2>{ "finished" },
				Field<world::LimitedRunState, &world::LimitedRunState::won, 2>{ "won" },
				Field<world::LimitedRunState, &world::LimitedRunState::is_keeper, 3>{
					"is_keeper", FieldPresence::optional_omit_default },
				Field<world::LimitedRunState, &world::LimitedRunState::cube_id, 3>{
					"cube_id", FieldPresence::optional_omit_default },
				Field<world::LimitedRunState, &world::LimitedRunState::pool_granted_to_collection, 3>{
					"pool_granted_to_collection", FieldPresence::optional_omit_default });
		};

		struct TournamentMatchupSchema
		{
			static constexpr auto fields = std::make_tuple(
				Field<world::TournamentMatchup, &world::TournamentMatchup::round_index, 2>{ "round_index" },
				Field<world::TournamentMatchup, &world::TournamentMatchup::club_id, 2>{ "club_id" },
				Field<world::TournamentMatchup, &world::TournamentMatchup::npc_id, 2>{ "npc_id" },
				Field<world::TournamentMatchup, &world::TournamentMatchup::npc_name, 2>{ "npc_name" },
				Field<world::TournamentMatchup, &world::TournamentMatchup::npc_title, 2>{ "npc_title" },
				Field<world::TournamentMatchup, &world::TournamentMatchup::portrait, 2>{ "portrait" },
				Field<world::TournamentMatchup, &world::TournamentMatchup::deck_id, 2>{ "deck_id" },
				Field<world::TournamentMatchup, &world::TournamentMatchup::ai_tier, 2>{
					"ai_tier", FieldPresence::required, write_ai_tier, read_ai_tier },
				Field<world::TournamentMatchup, &world::TournamentMatchup::reward_currency, 2>{ "reward_currency" },
				Field<world::TournamentMatchup, &world::TournamentMatchup::is_final, 2>{ "is_final" });
		};

		void write_tournament_rounds(
			labrador::JsonWriter& w,
			std::string_view k,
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
		void read_tournament_rounds(
			const labrador::JsonValue& n,
			const char* k,
			std::vector<world::TournamentMatchup>& out,
			int version)
		{
			const labrador::JsonValue arr = n.array(k);
			require_element_limit(arr, arr.size(), k_max_rounds, "tournament.rounds");
			out.clear();
			out.reserve(arr.size());
			for (std::size_t i = 0; i < arr.size(); ++i)
			{
				const labrador::JsonValue rnode = arr.at(i);
				reject_unknown_keys_for_version<2, current_resume_schema_version, TournamentMatchupSchema>(
					rnode, version);
				world::TournamentMatchup round;
				read_fields<TournamentMatchupSchema>(rnode, round, version);
				out.push_back(std::move(round));
			}
		}

		struct TournamentBracketSchema
		{
			static constexpr auto fields = std::make_tuple(
				Field<world::TournamentBracket, &world::TournamentBracket::seed, 2>{ "seed" },
				Field<world::TournamentBracket, &world::TournamentBracket::rounds, 2>{
					"rounds", FieldPresence::required,
					write_tournament_rounds, read_tournament_rounds },
				Field<world::TournamentBracket, &world::TournamentBracket::current_round, 2>{ "current_round" },
				Field<world::TournamentBracket, &world::TournamentBracket::finished, 2>{ "finished" },
				Field<world::TournamentBracket, &world::TournamentBracket::won, 2>{ "won" });
		};
	}

	void write_duel_context(
		labrador::JsonWriter& writer,
		const DuelResumeContext& ctx)
	{
		writer.begin_object();
		write_fields<DuelResumeContextSchema>(writer, ctx, current_resume_schema_version);
		writer.end_object();
	}

	DuelResumeContext read_duel_context(
		const labrador::JsonValue& node,
		int version)
	{
		reject_unknown_keys_for_version<2, current_resume_schema_version, DuelResumeContextSchema>(
			node, version);
		DuelResumeContext ctx;
		read_fields<DuelResumeContextSchema>(node, ctx, version);
		return ctx;
	}

	void validate_duel_context(
		const DuelResumeContext& ctx,
		const world::PackData& pack)
	{
		if (!is_valid_ai_difficulty(ctx.ai_tier))
		{
			throw std::runtime_error(
				"Resume snapshot field 'duel_context.ai_tier' has invalid value.");
		}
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

	void write_limited_run(
		labrador::JsonWriter& writer,
		const world::LimitedRunState& run)
	{
		writer.begin_object();
		write_fields<LimitedRunStateSchema>(writer, run, current_resume_schema_version);
		writer.end_object();
	}

	world::LimitedRunState read_limited_run(
		const labrador::JsonValue& node,
		int version)
	{
		reject_unknown_keys_for_version<2, current_resume_schema_version, LimitedRunStateSchema>(
			node, version);
		world::LimitedRunState run;
		read_fields<LimitedRunStateSchema>(node, run, version);
		return run;
	}

	void validate_limited_run(
		const world::LimitedRunState& run,
		const world::PackData& pack)
	{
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
		const int expected_pack_count = active_cube != nullptr
			? active_cube->pack_count
			: world::draft_pack_count;
		const int expected_max_pack_size = active_cube != nullptr
			? active_cube->pack_size
			: world::draft_pack_size;

		validate_card_list(pack, run.player_pool, "limited_run.player_pool");
		for (std::size_t s = 0; s < world::limited_seat_count; ++s)
		{
			const std::string s_idx = std::to_string(s);
			validate_card_list(
				pack, run.seat_pools[s], "limited_run.seat_pools[" + s_idx + "]");
			validate_card_list(
				pack, run.current_packs[s], "limited_run.current_packs[" + s_idx + "]");
		}
		for (std::size_t i = 0; i < run.player_deck.size(); ++i)
		{
			require_card(
				pack,
				run.player_deck[i].card_id,
				"limited_run.player_deck[" + std::to_string(i) + "].card_id");
		}
		for (std::size_t r = 0; r < run.rounds.size(); ++r)
		{
			validate_card_list(
				pack, run.rounds[r].deck, "limited_run.rounds[" + std::to_string(r) + "].deck");
		}
		if (run.wins < 0 || run.losses < 0 ||
			static_cast<std::size_t>(run.wins) > run.rounds.size() ||
			static_cast<std::size_t>(run.losses) > run.rounds.size() ||
			static_cast<std::size_t>(run.wins + run.losses) > run.rounds.size())
		{
			throw std::runtime_error(
				"Resume snapshot field 'limited_run' has invalid wins/losses (" +
				std::to_string(run.wins) + "/" + std::to_string(run.losses) +
				" for " + std::to_string(run.rounds.size()) + " rounds).");
		}
		if (run.stage == world::LimitedStage::deck_building)
		{
			if (run.current_round < 0 ||
				static_cast<std::size_t>(run.current_round) > run.rounds.size())
			{
				throw std::runtime_error(
					"Resume snapshot field 'limited_run.current_round' is " +
					std::to_string(run.current_round) + " (out of range for " +
					std::to_string(run.rounds.size()) + " rounds).");
			}
		}
		if (run.stage == world::LimitedStage::drafting)
		{
			if (run.pack_index < 0 || run.pack_index >= expected_pack_count)
			{
				throw std::runtime_error(
					"Resume snapshot field 'limited_run.pack_index' is " +
					std::to_string(run.pack_index) + " (expected [0, " +
					std::to_string(expected_pack_count - 1) + "]).");
			}
			if (run.pick_index < 0 || run.pick_index >= expected_max_pack_size)
			{
				throw std::runtime_error(
					"Resume snapshot field 'limited_run.pick_index' is " +
					std::to_string(run.pick_index) + " (expected [0, " +
					std::to_string(expected_max_pack_size - 1) + "]).");
			}
			const std::size_t cur_pack_size = run.current_packs[0].size();
			if (cur_pack_size == 0 ||
				cur_pack_size > static_cast<std::size_t>(expected_max_pack_size))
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
						"Resume snapshot field 'limited_run.current_packs[" +
						std::to_string(s) + "]' size " +
						std::to_string(run.current_packs[s].size()) +
						" does not match seat 0 size " +
						std::to_string(cur_pack_size) + ".");
				}
			}
		}
		else if (run.stage == world::LimitedStage::gauntlet)
		{
			if (run.rounds.empty() || run.current_round < 0 ||
				static_cast<std::size_t>(run.current_round) >= run.rounds.size())
			{
				throw std::runtime_error(
					"Resume snapshot field 'limited_run.current_round' is " +
					std::to_string(run.current_round) + " (expected [0, " +
					std::to_string(run.rounds.size()) + ")) during gauntlet.");
			}
		}
		else if (run.stage == world::LimitedStage::finished)
		{
			if (run.current_round < 0 ||
				static_cast<std::size_t>(run.current_round) > run.rounds.size())
			{
				throw std::runtime_error(
					"Resume snapshot field 'limited_run.current_round' is " +
					std::to_string(run.current_round) + " (out of range for " +
					std::to_string(run.rounds.size()) + " rounds).");
			}
		}
	}

	void write_tournament_bracket(
		labrador::JsonWriter& writer,
		const world::TournamentBracket& bracket)
	{
		writer.begin_object();
		write_fields<TournamentBracketSchema>(writer, bracket, current_resume_schema_version);
		writer.end_object();
	}

	world::TournamentBracket read_tournament_bracket(
		const labrador::JsonValue& node,
		int version)
	{
		reject_unknown_keys_for_version<2, current_resume_schema_version, TournamentBracketSchema>(
			node, version);
		world::TournamentBracket bracket;
		read_fields<TournamentBracketSchema>(node, bracket, version);
		return bracket;
	}

	void validate_tournament_bracket(
		const world::TournamentBracket& bracket,
		const std::optional<DuelResumeContext>& duel_context,
		const world::PackData& pack)
	{
		if (bracket.rounds.empty())
		{
			throw std::runtime_error(
				"Resume snapshot field 'tournament.rounds' must not be empty.");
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
			throw std::runtime_error(
				"Resume snapshot field 'tournament.current_round' is " +
				std::to_string(bracket.current_round) + " (expected [0, " +
				std::to_string(bracket.rounds.size()) + ")).");
		}
		if (bracket.finished &&
			static_cast<std::size_t>(bracket.current_round) > bracket.rounds.size())
		{
			throw std::runtime_error(
				"Resume snapshot field 'tournament.current_round' is " +
				std::to_string(bracket.current_round) + " (exceeds rounds size " +
				std::to_string(bracket.rounds.size()) + ").");
		}
		for (std::size_t r = 0; r < bracket.rounds.size(); ++r)
		{
			const world::TournamentMatchup& round = bracket.rounds[r];
			const std::string prefix = "tournament.rounds[" + std::to_string(r) + "]";
			if (round.round_index != static_cast<int>(r))
			{
				throw std::runtime_error(
					"Resume snapshot field '" + prefix + ".round_index' is " +
					std::to_string(round.round_index) + " (expected " +
					std::to_string(r) + ").");
			}
			if (round.reward_currency < 0)
			{
				throw std::runtime_error(
					"Resume snapshot field '" + prefix + ".reward_currency' must be >= 0 (got " +
					std::to_string(round.reward_currency) + ").");
			}
			if (!is_valid_ai_difficulty(round.ai_tier))
			{
				throw std::runtime_error(
					"Resume snapshot field '" + prefix + ".ai_tier' has invalid value.");
			}
			if (round.deck_id.empty() || world::find_deck(pack, round.deck_id) == nullptr)
			{
				throw std::runtime_error(
					"Resume snapshot field '" + prefix + ".deck_id' references unknown deck_id '" +
					round.deck_id + "' for pack '" + pack.id + "'.");
			}
			if (!round.club_id.empty() && world::find_club(pack, round.club_id) == nullptr)
			{
				throw std::runtime_error(
					"Resume snapshot field '" + prefix + ".club_id' references unknown club_id '" +
					round.club_id + "' for pack '" + pack.id + "'.");
			}
		}
		if (duel_context.has_value() &&
			duel_context->kind == DuelResumeKind::tournament &&
			!bracket.finished &&
			duel_context->round_index != bracket.current_round)
		{
			throw std::runtime_error(
				"Resume snapshot field 'duel_context.round_index' (" +
				std::to_string(duel_context->round_index) +
				") does not match tournament.current_round (" +
				std::to_string(bracket.current_round) + ").");
		}
	}
}
