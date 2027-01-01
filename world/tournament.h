#pragma once

#include "rules/ai.h"
#include "rules/match.h"
#include "world/campaign.h"
#include "world/pack.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::world
{
	inline constexpr int tournament_entrant_count = 8;
	inline constexpr int swiss_round_count = 4;

	enum class TournamentFormat : std::uint8_t
	{
		legacy_4,
		knockout_8,
		swiss_4,
		daily_cup,
		weekly_cup,
	};

	std::string_view to_string(TournamentFormat format) noexcept;
	TournamentFormat parse_tournament_format(std::string_view text);

	struct TournamentMatchup
	{
		int round_index = 0;
		std::string club_id;
		std::string npc_id;
		std::string npc_name;
		std::string npc_title;
		std::string portrait;
		std::string deck_id;
		rules::AiDifficulty ai_tier = rules::AiDifficulty::veteran;
		int reward_currency = 60;
		bool is_final = false;
	};

	struct TournamentEntrant
	{
		int seat = 0;
		bool is_player = false;
		std::string club_id;
		std::string npc_id;
		std::string name;
		std::string title;
		std::string portrait;
		std::string deck_id;
		rules::AiDifficulty ai_tier = rules::AiDifficulty::veteran;
		int match_wins = 0;
		int match_draws = 0;
		int match_losses = 0;
		int match_points = 0;
		double omw_pct = 0.0;
		std::vector<int> opponent_seats;
	};

	struct BracketMatchNode
	{
		int match_index = 0;
		int round_index = 0;
		int slot_in_round = 0;
		int seat_a = -1;
		int seat_b = -1;
		int winner_seat = -1; // -1 undecided, -2 draw
		bool completed = false;
		bool is_player_match = false;
		int reward_currency = 0;
		bool is_final = false;
	};

	struct TournamentStanding
	{
		int seat = 0;
		std::string name;
		bool is_player = false;
		int match_points = 0;
		int wins = 0;
		int draws = 0;
		int losses = 0;
		double omw_pct = 0.0;
		int rank = 1;
	};

	struct EntrantScoutReport
	{
		DeckStats stats{};
		rules::AiDifficulty ai_tier = rules::AiDifficulty::veteran;
		std::vector<std::string> signature_card_ids;
	};

	struct TournamentBracket
	{
		std::uint64_t seed = 0;
		std::vector<TournamentMatchup> rounds;
		int current_round = 0;
		bool finished = false;
		bool won = false;
		// Wave 2A / Milestone 11A additive fields:
		TournamentFormat format = TournamentFormat::legacy_4;
		int total_rounds = 4;
		std::vector<TournamentEntrant> entrants;
		std::vector<BracketMatchNode> bracket_matches;
		std::uint64_t challenge_seed = 0;
		rules::ModifierFlags locked_modifiers{};
		std::string loaner_deck_id;
		int challenge_score = 0;
	};

	struct TournamentRoundSummary
	{
		int currency_earned = 0;
		bool tournament_won_now = false;
		std::optional<std::string> bonus_booster_id;
	};

	// Deterministic server-free UTC seeds for Daily and Weekly Challenge Cups.
	std::uint64_t compute_utc_day_seed(std::int64_t unix_seconds) noexcept;
	std::uint64_t compute_utc_week_seed(std::int64_t unix_seconds) noexcept;
	std::uint64_t current_utc_day_seed() noexcept;
	std::uint64_t current_utc_week_seed() noexcept;

	// Legacy 4-round linear cup (retained for save/resume & test compatibility).
	TournamentBracket generate_tournament_bracket(
		const PackData& pack,
		std::uint64_t seed);

	// 8-entrant QF/SF/F single-elimination bracket with deterministic AI-vs-AI simulation.
	TournamentBracket generate_knockout_cup(
		const PackData& pack,
		std::uint64_t seed,
		rules::ModifierFlags modifiers = {});

	// 4-round, 8-entrant Swiss League (W=3/D=1/L=0, OMW% tiebreakers, full standings).
	TournamentBracket generate_swiss_league(
		const PackData& pack,
		std::uint64_t seed,
		rules::ModifierFlags modifiers = {});

	// Server-free UTC-seeded Daily & Weekly Challenge Cups with locked ModifierFlags
	// and deterministic loaner deck selection.
	TournamentBracket generate_daily_cup(
		const PackData& pack,
		std::uint64_t utc_day_seed);
	TournamentBracket generate_weekly_cup(
		const PackData& pack,
		std::uint64_t utc_week_seed);

	// Advances the active bracket or Swiss league round, simulating non-player pairings
	// deterministically via rules::step_ai and updating CampaignSave rewards/records.
	TournamentRoundSummary apply_tournament_round_result(
		CampaignSave& save,
		const PackData& pack,
		TournamentBracket& bracket,
		int outcome,
		const DuelTelemetry& telemetry = {});

	std::vector<TournamentStanding> compute_tournament_standings(
		const TournamentBracket& bracket);
	const TournamentEntrant* find_tournament_entrant(
		const TournamentBracket& bracket,
		int seat) noexcept;
	EntrantScoutReport scout_tournament_entrant(
		const PackData& pack,
		const TournamentEntrant& entrant);
	int compute_challenge_cup_score(
		const TournamentBracket& bracket,
		int remaining_life_bonus = 0) noexcept;
}
