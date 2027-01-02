#pragma once

#include "rules/match.h"
#include "world/campaign.h"
#include "world/club.h"
#include "world/limited.h"
#include "world/pack.h"
#include "world/spire.h"
#include "world/tournament.h"

#include <string>
#include <string_view>
#include <vector>

namespace manaclub::game
{
struct PostDuelToast
{
	std::string text;
	bool is_positive = true;
	float duration = 2.4f;
	bool urgent = false;
};

rules::ModifierFlags merge_cup_modifiers(rules::ModifierFlags flags, rules::DuelModifier legacy_mod,
										 rules::ModifierFlags locked = {}) noexcept;

struct CampaignPostDuelInput
{
	const world::ClubDef* club = nullptr;
	const world::NpcDef* npc = nullptr;
	std::string_view club_id{};
	std::string_view npc_id{};
	bool is_rival = false;
	bool is_secret = false;
	std::string_view rival_arc_id{};
	int rival_stage_index = -1;
	bool rematch_mode = false;
	bool is_title_defense = false;
	bool victory_shown_this_session = false;
	int fallback_reward_currency = 0;
	int outcome = 0; // 1 = player win, -1 = player loss, 0 = draw
	world::DuelTelemetry telemetry{};
};

struct CampaignPostDuelOutcome
{
	world::DuelRewardSummary reward{};
	std::vector<std::string> newly_unlocked_secret_npc_ids{};
	bool show_victory_screen = false;
	bool play_trophy_fanfare = false;
	PostDuelToast primary_toast{};
	std::vector<PostDuelToast> toasts{};
};

CampaignPostDuelOutcome apply_campaign_post_duel(world::CampaignSave& save,
												 const world::PackData& pack,
												 const CampaignPostDuelInput& input);

struct TournamentPostDuelOutcome
{
	world::TournamentRoundSummary round_summary{};
	world::DuelRewardSummary reward{};
	rules::ModifierFlags effective_modifiers{};
	bool return_to_bracket = false;
	bool clear_resume = false;
	bool play_trophy_fanfare = false;
	PostDuelToast primary_toast{};
	std::vector<PostDuelToast> toasts{};
};

TournamentPostDuelOutcome
apply_tournament_post_duel(world::CampaignSave& save, const world::PackData& pack,
						   world::TournamentBracket& bracket, rules::ModifierFlags cup_modifiers,
						   rules::DuelModifier legacy_cup_modifier, int outcome,
						   const world::DuelTelemetry& telemetry);

struct LimitedPostDuelOutcome
{
	world::LimitedRoundSummary round_summary{};
	world::DuelRewardSummary reward{};
	bool return_to_limited = false;
	bool clear_resume = false;
	bool play_trophy_fanfare = false;
	PostDuelToast primary_toast{};
	std::vector<PostDuelToast> toasts{};
};

LimitedPostDuelOutcome apply_limited_post_duel(world::CampaignSave& save,
											   const world::PackData& pack,
											   world::LimitedRunState& run, int outcome,
											   const world::DuelTelemetry& telemetry);

struct SpirePostDuelOutcome
{
	bool updated = false;
	bool run_finished = false;
	bool run_won = false;
	PostDuelToast primary_toast{};
};

SpirePostDuelOutcome
apply_spire_post_duel(world::SpireRunState& run, const world::PackData& pack, bool won,
					  int ending_player_hp,
					  std::span<const world::SpireRelicDef> relics = {},
					  std::span<const world::SpireEncounterDef> encounters = {});

PostDuelToast
format_post_duel_progression_toast(const world::PackData& pack,
								   const world::PostDuelProgressionResult& progression);
} // namespace manaclub::game
