#pragma once

#include "rules/ai.h"
#include "world/campaign.h"
#include "world/pack.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace manaclub::world
{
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

	struct TournamentBracket
	{
		std::uint64_t seed = 0;
		std::vector<TournamentMatchup> rounds;
		int current_round = 0;
		bool finished = false;
		bool won = false;
	};

	struct TournamentRoundSummary
	{
		int currency_earned = 0;
		bool tournament_won_now = false;
		std::optional<std::string> bonus_booster_id;
	};

	TournamentBracket generate_tournament_bracket(
		const PackData& pack,
		std::uint64_t seed);

	TournamentRoundSummary apply_tournament_round_result(
		CampaignSave& save,
		const PackData& pack,
		TournamentBracket& bracket,
		int outcome,
		const DuelTelemetry& telemetry = {});
}
