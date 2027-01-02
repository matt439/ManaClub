#include "game/post_duel_routing.h"

#include "world/achievements.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>

namespace manaclub::game
{
namespace
{
	void add_saturated_int(int& target, int delta) noexcept
	{
		if (delta <= 0)
		{
			return;
		}
		const std::int64_t sum =
			static_cast<std::int64_t>(target) + static_cast<std::int64_t>(delta);
		target = static_cast<int>(std::min<std::int64_t>(sum, std::numeric_limits<int>::max()));
	}

	void inc_saturated_int(int& target) noexcept
	{
		if (target < std::numeric_limits<int>::max())
		{
			++target;
		}
	}

	bool npc_has_secret_gate(const world::NpcDef& npc) noexcept
	{
		return npc.unlock_condition.has_value() && (npc.unlock_condition->has_requirements() ||
													npc.unlock_condition->hidden_until_unlocked);
	}

	void push_toast(std::vector<PostDuelToast>& toasts, std::string text, bool is_positive,
					float duration, bool urgent = false)
	{
		if (!text.empty())
		{
			toasts.push_back(PostDuelToast{std::move(text), is_positive, duration, urgent});
		}
	}

	std::string format_secret_unlock_toast(std::size_t count)
	{
		return (count == 1u) ? std::string("Secret challenger appeared!")
							 : (std::to_string(count) + " secret challengers appeared!");
	}

	bool is_challenge_cup_format(world::TournamentFormat format) noexcept
	{
		return format == world::TournamentFormat::daily_cup ||
			   format == world::TournamentFormat::weekly_cup;
	}
} // namespace

rules::ModifierFlags merge_cup_modifiers(rules::ModifierFlags flags, rules::DuelModifier legacy_mod,
										 rules::ModifierFlags locked) noexcept
{
	rules::ModifierFlags merged = flags;
	merged.add(legacy_mod);
	merged.bits |= locked.bits;
	return merged;
}

CampaignPostDuelOutcome apply_campaign_post_duel(world::CampaignSave& save,
												 const world::PackData& pack,
												 const CampaignPostDuelInput& input)
{
	CampaignPostDuelOutcome out;

	const std::string_view club_id =
		!input.club_id.empty()
			? input.club_id
			: (input.club != nullptr ? std::string_view(input.club->id) : std::string_view{});
	const std::string_view npc_id =
		!input.npc_id.empty()
			? input.npc_id
			: (input.npc != nullptr ? std::string_view(input.npc->id) : std::string_view{});

	world::DuelTelemetry tel = input.telemetry;
	if (tel.club_id.empty() && !club_id.empty())
	{
		tel.club_id.assign(club_id);
	}
	if (tel.npc_id.empty() && !npc_id.empty())
	{
		tel.npc_id.assign(npc_id);
	}

	if (input.is_title_defense)
	{
		out.reward = world::apply_title_defense_result(save, pack, input.outcome, tel);
		out.newly_unlocked_secret_npc_ids = world::refresh_unlocked_secret_npcs(save, pack);
		if (input.outcome > 0)
		{
			const std::string msg = !out.newly_unlocked_secret_npc_ids.empty()
										? "Crown defended! Secret challenger appeared!"
										: (out.reward.bonus_booster_id.has_value()
											   ? "Crown defended! Bonus pack awarded!"
											   : "Crown defended!");
			push_toast(out.toasts, msg, true, 3.0f, false);
			out.primary_toast = out.toasts.front();
		}
		return out;
	}

	const std::string_view rival_id = !input.rival_arc_id.empty() ? input.rival_arc_id : npc_id;
	const bool is_rival =
		input.is_rival || (!rival_id.empty() && world::find_rival_arc(pack, rival_id) != nullptr);

	bool is_secret = input.is_secret;
	if (!is_secret && !is_rival)
	{
		const world::NpcDef* resolved_npc = input.npc;
		if (resolved_npc == nullptr && !npc_id.empty())
		{
			const world::ClubDef* resolved_club =
				input.club != nullptr
					? input.club
					: (!club_id.empty() ? world::find_club(pack, club_id) : nullptr);
			if (resolved_club != nullptr)
			{
				for (const world::NpcDef& candidate : resolved_club->npcs)
				{
					if (candidate.id == npc_id)
					{
						resolved_npc = &candidate;
						break;
					}
				}
			}
		}
		if (resolved_npc != nullptr)
		{
			is_secret = npc_has_secret_gate(*resolved_npc);
		}
	}

	if (is_rival)
	{
		out.reward = world::apply_rival_duel_result(save, pack, rival_id, input.outcome, tel);
	}
	else
	{
		out.reward = world::apply_duel_result(save, pack, club_id, npc_id, input.outcome,
											  input.rematch_mode, tel);
		if (club_id.empty() && input.outcome > 0 && input.fallback_reward_currency > 0)
		{
			out.reward.currency_earned = std::max(0, input.fallback_reward_currency);
			add_saturated_int(save.currency, out.reward.currency_earned);
		}
	}

	out.newly_unlocked_secret_npc_ids = world::refresh_unlocked_secret_npcs(save, pack);
	out.show_victory_screen = out.reward.champion_defeated_now && !input.victory_shown_this_session;

	if (!out.newly_unlocked_secret_npc_ids.empty())
	{
		push_toast(out.toasts, format_secret_unlock_toast(out.newly_unlocked_secret_npc_ids.size()),
				   true, 3.0f, false);
	}
	if (is_secret && out.reward.first_npc_win)
	{
		push_toast(out.toasts, "Secret challenger defeated!", true, 2.4f, false);
	}
	if (out.reward.first_npc_win && out.reward.bonus_booster_id.has_value())
	{
		push_toast(out.toasts, "Bonus pack unlocked! Tap FREE PACK", true, 2.4f, false);
	}
	if (out.reward.new_badge_name.has_value())
	{
		push_toast(out.toasts, "Earned badge: " + *out.reward.new_badge_name + "!", true, 2.6f,
				   false);
	}
	if (is_rival && input.outcome > 0)
	{
		push_toast(out.toasts, "Rival stage cleared!", true, 2.4f, false);
	}

	if (!out.show_victory_screen && !out.toasts.empty())
	{
		out.primary_toast = out.toasts.front();
	}
	return out;
}

TournamentPostDuelOutcome
apply_tournament_post_duel(world::CampaignSave& save, const world::PackData& pack,
						   world::TournamentBracket& bracket, rules::ModifierFlags cup_modifiers,
						   rules::DuelModifier legacy_cup_modifier, int outcome,
						   const world::DuelTelemetry& telemetry)
{
	TournamentPostDuelOutcome out;
	out.effective_modifiers =
		merge_cup_modifiers(cup_modifiers, legacy_cup_modifier, bracket.locked_modifiers);
	const bool is_legacy = (bracket.format == world::TournamentFormat::legacy_4);
	const bool is_challenge = is_challenge_cup_format(bracket.format);
	const int prev_mod_cups = save.modifier_cups_won;

	out.round_summary =
		world::apply_tournament_round_result(save, pack, bracket, outcome, telemetry);

	// world::apply_tournament_round_result() increments modifier_cups_won when
	// bracket.locked_modifiers is non-empty (including legacy_4). Preserve legacy
	// resume snapshots where modifiers only lived in cup_modifier/cup_modifiers.
	if (is_legacy && out.round_summary.tournament_won_now && !out.effective_modifiers.empty() &&
		save.modifier_cups_won == prev_mod_cups)
	{
		inc_saturated_int(save.modifier_cups_won);
	}

	if (bracket.finished && is_challenge)
	{
		const int life_bonus = bracket.won ? std::max(0, telemetry.final_player_life) : 0;
		const int computed_score = world::compute_challenge_cup_score(bracket, life_bonus);
		bracket.challenge_score = std::max(bracket.challenge_score, computed_score);
		if (bracket.format == world::TournamentFormat::daily_cup)
		{
			save.daily_cup_best_score =
				std::max(save.daily_cup_best_score, bracket.challenge_score);
		}
	}

	out.clear_resume = bracket.finished;
	out.return_to_bracket = !bracket.finished;
	out.reward.currency_earned = out.round_summary.currency_earned;
	out.reward.bonus_booster_id = out.round_summary.bonus_booster_id;

	if (out.round_summary.tournament_won_now)
	{
		out.play_trophy_fanfare = true;
		push_toast(out.toasts,
				   (!out.effective_modifiers.empty() ? "MOD CUP CHAMP! +" : "CUP CHAMPION! +") +
					   std::to_string(out.round_summary.currency_earned),
				   true, 3.0f, true);
	}
	else if (bracket.finished && bracket.won && is_challenge)
	{
		push_toast(out.toasts, "Cup cleared! Score: " + std::to_string(bracket.challenge_score),
				   true, 2.6f, false);
	}
	else if (outcome > 0)
	{
		push_toast(out.toasts, "Won! +" + std::to_string(out.round_summary.currency_earned), true,
				   2.0f, false);
	}
	else if (outcome < 0)
	{
		if (bracket.format == world::TournamentFormat::swiss_4)
		{
			push_toast(out.toasts,
					   bracket.finished ? "Final round lost. Check standings."
										: "Round lost. Next pairing ready!",
					   false, 2.4f, true);
		}
		else
		{
			push_toast(out.toasts, "Eliminated! Check bracket results.", false, 2.4f, true);
		}
	}
	else
	{
		if (bracket.format == world::TournamentFormat::swiss_4)
		{
			push_toast(out.toasts,
					   bracket.finished ? "Draw! Check final standings."
										: "Round drawn. Next pairing ready!",
					   true, 2.2f, false);
		}
		else
		{
			push_toast(out.toasts, "Draw! Replay this round.", true, 2.0f, false);
		}
	}

	if (!out.toasts.empty())
	{
		out.primary_toast = out.toasts.front();
	}
	return out;
}

LimitedPostDuelOutcome apply_limited_post_duel(world::CampaignSave& save,
											   const world::PackData& pack,
											   world::LimitedRunState& run, int outcome,
											   const world::DuelTelemetry& telemetry)
{
	LimitedPostDuelOutcome out;
	const int played_round = run.current_round + 1;

	out.round_summary = world::apply_limited_round_result(save, pack, run, outcome, telemetry);

	out.clear_resume = out.round_summary.run_finished;
	out.return_to_limited = !out.round_summary.run_finished;
	out.reward.currency_earned = out.round_summary.currency_earned;
	out.reward.bonus_booster_id = out.round_summary.bonus_booster_id;

	if (out.round_summary.run_won_now)
	{
		out.play_trophy_fanfare = true;
		push_toast(out.toasts, "3-0 TROPHY! +" + std::to_string(out.round_summary.currency_earned),
				   true, 3.0f, true);
	}
	else if (out.round_summary.run_finished)
	{
		push_toast(out.toasts,
				   "Run done (" + std::to_string(run.wins) + "-" + std::to_string(run.losses) + ")",
				   false, 2.4f, false);
	}
	else if (outcome > 0)
	{
		push_toast(out.toasts,
				   "Won R" + std::to_string(played_round) + "! +" +
					   std::to_string(out.round_summary.currency_earned),
				   true, 2.0f, false);
	}
	else if (outcome < 0)
	{
		push_toast(out.toasts, "Lost R" + std::to_string(played_round) + ". Next round ready!",
				   false, 2.0f, false);
	}
	else
	{
		push_toast(out.toasts, "Draw! Replay this round.", true, 2.0f, false);
	}

	if (!out.toasts.empty())
	{
		out.primary_toast = out.toasts.front();
	}
	return out;
}

SpirePostDuelOutcome apply_spire_post_duel(world::SpireRunState& run, const world::PackData& pack,
										   bool won, int ending_player_hp,
										   std::span<const world::SpireRelicDef> relics,
										   std::span<const world::SpireEncounterDef> encounters)
{
	SpirePostDuelOutcome out;
	const std::span<const world::SpireRelicDef> eff_relics =
		relics.empty() ? std::span<const world::SpireRelicDef>(pack.spire_relics) : relics;
	const std::span<const world::SpireEncounterDef> eff_encounters =
		encounters.empty() ? std::span<const world::SpireEncounterDef>(pack.spire_encounters)
						   : encounters;
	out.updated =
		world::complete_spire_battle(run, pack, won, ending_player_hp, eff_relics, eff_encounters);
	if (!out.updated)
	{
		return out;
	}
	out.run_finished = run.finished;
	out.run_won = run.won;
	if (run.finished && run.won)
	{
		out.primary_toast = PostDuelToast{"SPIRE CLEARED!", true, 3.2f, true};
	}
	else if (run.finished)
	{
		out.primary_toast = PostDuelToast{"Spire run ended.", false, 2.6f, true};
	}
	else if (won)
	{
		out.primary_toast = PostDuelToast{"Floor cleared! Pick a reward.", true, 2.4f, false};
	}
	else
	{
		out.primary_toast = PostDuelToast{"Defeated in the Spire.", false, 2.4f, true};
	}
	return out;
}

PostDuelToast
format_post_duel_progression_toast(const world::PackData& pack,
								   const world::PostDuelProgressionResult& progression)
{
	PostDuelToast toast;
	const bool has_ach = !progression.achievements.newly_unlocked_ids.empty();
	const bool has_bounty = (progression.bounties.completed_count > 0);
	const bool has_quest = !progression.quests.newly_completed_ids.empty();
	const int refunded_coins = std::max(0, progression.quests.refunded_cosmetic_currency);
	const int refunded_shards = std::max(0, progression.quests.refunded_cosmetic_shards);
	const bool has_cosmetic_refund = (refunded_coins > 0 || refunded_shards > 0);

	if (has_ach)
	{
		const std::string& first_id = progression.achievements.newly_unlocked_ids.front();
		const world::AchievementDef* adef =
			world::find_achievement(first_id, pack.pack_achievements);
		const std::string name = adef != nullptr ? adef->name : first_id;
		toast.text = (has_bounty || has_quest) ? ("Ach: " + name) : ("Achievement: " + name);
	}
	if (has_quest)
	{
		const std::string& qid = progression.quests.newly_completed_ids.front();
		const world::QuestDef* qdef = world::find_quest(pack, qid);
		const std::string qname = qdef != nullptr ? qdef->title : qid;
		if (!toast.text.empty())
		{
			toast.text += " | ";
		}
		toast.text += "Quest: " + qname;
	}
	if (has_cosmetic_refund)
	{
		if (!toast.text.empty())
		{
			toast.text += has_quest ? " (+" : " | Refund: +";
		}
		else
		{
			toast.text = "Cosmetic refund: +";
		}
		if (refunded_coins > 0)
		{
			toast.text += std::to_string(refunded_coins) + "c";
			if (refunded_shards > 0)
			{
				toast.text += "/+" + std::to_string(refunded_shards) + "s";
			}
		}
		else
		{
			toast.text += std::to_string(refunded_shards) + "s";
		}
		if (has_quest && !toast.text.empty())
		{
			toast.text += ")";
		}
	}
	if (has_bounty)
	{
		if (!toast.text.empty())
		{
			toast.text += " | Bounty ready";
		}
		else
		{
			toast.text = "Bounty ready! Claim at Bounty Board (+" +
						 std::to_string(progression.bounties.total_reward_currency) + ")";
		}
	}

	toast.is_positive = true;
	toast.duration = (has_ach && (has_bounty || has_quest)) ? 3.8f : 3.4f;
	toast.urgent = false;
	return toast;
}
} // namespace manaclub::game
