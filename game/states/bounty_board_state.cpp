#include "game/states/bounty_board_state.h"

#include "engine/core/state_context.h"
#include "engine/input/gamepads.h"
#include "engine/input/keyboard.h"
#include "engine/math/rectanglef.h"
#include "engine/render/render_resources.h"
#include "world/achievements.h"
#include "world/bounties.h"
#include "world/campaign.h"
#include "world/pack.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace manaclub::game
{
namespace
{
	constexpr float toast_duration_sec = 2.6f;
	constexpr std::size_t quests_per_page = 3;

	constexpr float card_x = 12.0f;
	constexpr float card_w = 264.0f;
	constexpr float card_h = 82.0f;
	constexpr float card_gap = 5.0f;
	constexpr float cards_top_y = 112.0f;

	const labrador::RectangleF header_rect(10.0f, 6.0f, 268.0f, 44.0f);
	const labrador::RectangleF tab_bounties_btn(12.0f, 54.0f, 130.0f, 20.0f);
	const labrador::RectangleF tab_missions_btn(146.0f, 54.0f, 130.0f, 20.0f);
	const labrador::RectangleF reroll_banner_rect(12.0f, 78.0f, 264.0f, 28.0f);
	const labrador::RectangleF claim_all_btn(186.0f, 81.0f, 86.0f, 22.0f);
	const labrador::RectangleF mission_prev_btn(16.0f, 81.0f, 26.0f, 22.0f);
	const labrador::RectangleF mission_next_btn(246.0f, 81.0f, 26.0f, 22.0f);
	const labrador::RectangleF streak_meter_rect(12.0f, 374.0f, 264.0f, 40.0f);
	const labrador::RectangleF empty_missions_rect(12.0f, 148.0f, 264.0f, 128.0f);
	const labrador::RectangleF toast_rect(12.0f, 418.0f, 264.0f, 26.0f);
	const labrador::RectangleF hint_rect(12.0f, 424.0f, 264.0f, 16.0f);
	const labrador::RectangleF back_btn(12.0f, 456.0f, 264.0f, 42.0f);

	bool is_bounty_claimable(const world::ActiveBounty& bounty) noexcept
	{
		const int target = std::max(1, bounty.target_value);
		return bounty.completed || bounty.progress >= target;
	}

	bool is_quest_completed(const world::CampaignSave& save, const std::string& quest_id) noexcept
	{
		return std::find(save.completed_quest_ids.begin(), save.completed_quest_ids.end(),
						 quest_id) != save.completed_quest_ids.end();
	}

	int completed_quest_count(const world::CampaignSave& save, const world::PackData& pack) noexcept
	{
		int count = 0;
		for (const world::QuestDef& quest : pack.quests)
		{
			if (is_quest_completed(save, quest.id))
			{
				++count;
			}
		}
		return count;
	}

	int total_reachable_quest_count(const world::PackData& pack)
	{
		int total = 0;
		std::unordered_set<std::string> seen_groups;
		for (const world::QuestDef& quest : pack.quests)
		{
			if (quest.exclusive_group_id.empty())
			{
				++total;
			}
			else if (seen_groups.insert(quest.exclusive_group_id).second)
			{
				++total;
			}
		}
		return total;
	}

	world::AchievementEvalContext build_quest_eval_context(const world::CampaignSave& save,
														   const world::PackData& pack)
	{
		world::AchievementEvalContext ctx;
		ctx.wins = save.wins;
		ctx.losses = save.losses;
		ctx.draws = save.draws;
		int total_regular_badges = 0;
		for (const world::ClubDef& club : pack.clubs)
		{
			if (!club.is_champion)
			{
				++total_regular_badges;
			}
		}
		ctx.badges_earned = world::earned_regular_badge_count(save, pack);
		ctx.total_badges = total_regular_badges;
		ctx.champion_defeated = save.champion_defeated;
		ctx.rematch_wins = static_cast<int>(save.rematch_defeated_npc_ids.size());
		ctx.current_win_streak = save.current_win_streak;
		ctx.best_win_streak = save.best_win_streak;
		ctx.collection_owned = world::collection_unique_owned(save, pack);
		ctx.collection_total = world::collection_total_unique(pack);
		ctx.tournaments_won = save.tournaments_won;
		ctx.modifier_cups_won = save.modifier_cups_won;
		ctx.limited_runs_completed = save.limited_runs_completed;
		ctx.limited_trophies = save.limited_trophies;
		ctx.puzzles_solved = static_cast<int>(save.solved_puzzle_ids.size());
		ctx.total_puzzles = static_cast<int>(pack.puzzles.size());
		ctx.bounties_completed = save.bounties_completed;
		ctx.skirmishes_played = save.skirmishes_played;
		ctx.total_damage_dealt = save.total_damage_dealt;
		ctx.total_spells_cast = save.total_spells_cast;
		ctx.total_creatures_summoned = save.total_creatures_summoned;
		ctx.defeated_npc_ids = save.defeated_npc_ids;
		ctx.earned_badge_club_ids = save.earned_badge_club_ids;
		ctx.solved_puzzle_ids = save.solved_puzzle_ids;
		ctx.spire_clears = save.spire_clears;
		ctx.spire_highest_floor = save.spire_highest_floor;
		return ctx;
	}

	int effective_quest_progress(const world::QuestDef& quest, const world::CampaignSave& save,
								 const world::AchievementEvalContext& ctx) noexcept
	{
		const int target = std::max(1, quest.objective.min_value);
		if (is_quest_completed(save, quest.id))
		{
			return target;
		}
		int stored = 0;
		if (const auto it = save.quest_progress.find(quest.id); it != save.quest_progress.end())
		{
			stored = std::max(0, it->second);
		}
		if (!world::is_cumulative_predicate_metric(quest.objective.metric))
		{
			stored = std::max(stored, world::evaluate_predicate_value(quest.objective, ctx));
		}
		return std::clamp(stored, 0, target);
	}

	bool is_quest_exclusive_blocked(const world::CampaignSave& save, const world::PackData& pack,
									const world::QuestDef& quest) noexcept
	{
		if (quest.exclusive_group_id.empty())
		{
			return false;
		}
		for (const world::QuestDef& other : pack.quests)
		{
			if (other.id == quest.id || other.exclusive_group_id != quest.exclusive_group_id)
			{
				continue;
			}
			if (is_quest_completed(save, other.id) ||
				save.quest_branch_choices.find(other.id) != save.quest_branch_choices.end())
			{
				return true;
			}
		}
		return false;
	}

	bool is_quest_prereq_met(const world::CampaignSave& save, const world::QuestDef& quest) noexcept
	{
		return quest.prerequisite_quest_id.empty() ||
			   is_quest_completed(save, quest.prerequisite_quest_id);
	}

	bool is_quest_story_flag_met(const world::CampaignSave& save,
								 const world::QuestDef& quest) noexcept
	{
		return quest.requires_story_flag.empty() ||
			   world::has_story_flag(save, quest.requires_story_flag);
	}

	bool is_quest_choice_ready(const world::CampaignSave& save, const world::PackData& pack,
							   const world::QuestDef& quest,
							   const world::AchievementEvalContext& ctx) noexcept
	{
		if (quest.choices.empty())
		{
			return false;
		}
		if (save.quest_branch_choices.find(quest.id) != save.quest_branch_choices.end())
		{
			return false;
		}
		if (is_quest_exclusive_blocked(save, pack, quest) || !is_quest_prereq_met(save, quest) ||
			!is_quest_story_flag_met(save, quest))
		{
			return false;
		}
		if (is_quest_completed(save, quest.id))
		{
			return true;
		}
		const int earned_badges = world::earned_regular_badge_count(save, pack);
		if (earned_badges < quest.required_badges)
		{
			return false;
		}
		const int target = std::max(1, quest.objective.min_value);
		return effective_quest_progress(quest, save, ctx) >= target;
	}

	labrador::RectangleF mission_choice_rect(const labrador::RectangleF& card,
											 std::size_t choice_idx,
											 std::size_t choice_count) noexcept
	{
		const float total_w = card.width - 20.0f;
		const std::size_t n = std::max<std::size_t>(1u, choice_count);
		if (n <= 1u)
		{
			return labrador::RectangleF(card.x + 10.0f, card.y + 56.0f, total_w, 20.0f);
		}
		const float gap = (n > 2u) ? 4.0f : 6.0f;
		const float btn_w =
			std::floor((total_w - gap * static_cast<float>(n - 1u)) / static_cast<float>(n));
		return labrador::RectangleF(card.x + 10.0f + static_cast<float>(choice_idx) * (btn_w + gap),
									card.y + 56.0f, std::max(24.0f, btn_w), 20.0f);
	}

	std::string find_npc_name(const world::PackData& pack, std::string_view npc_id)
	{
		for (const world::ClubDef& club : pack.clubs)
		{
			for (const world::NpcDef& npc : club.npcs)
			{
				if (npc.id == npc_id)
				{
					return npc.name;
				}
			}
		}
		return std::string(npc_id);
	}

	std::string format_quest_rewards(const world::QuestDef& quest, const world::PackData& pack)
	{
		std::string out;
		if (quest.reward_currency > 0)
		{
			out += "+" + std::to_string(quest.reward_currency) + " " + pack.currency_name;
		}
		if (!quest.reward_booster_id.empty())
		{
			const world::BoosterDef* booster = world::find_booster(pack, quest.reward_booster_id);
			if (!out.empty())
				out += " + ";
			out += (booster != nullptr ? booster->name : quest.reward_booster_id);
		}
		if (!quest.reward_cosmetic_id.empty())
		{
			const world::CosmeticDef* cosmetic =
				world::find_cosmetic(pack, quest.reward_cosmetic_id);
			if (!out.empty())
				out += " + ";
			out += (cosmetic != nullptr ? cosmetic->name : quest.reward_cosmetic_id);
		}
		if (!quest.unlocks_npc_id.empty())
		{
			if (!out.empty())
				out += " | ";
			out += "Unlocks " + find_npc_name(pack, quest.unlocks_npc_id);
		}
		return out.empty() ? "Prestige reward" : out;
	}

	labrador::RectangleF bounty_card_rect(std::size_t slot) noexcept
	{
		return labrador::RectangleF(
			card_x, cards_top_y + static_cast<float>(slot) * (card_h + card_gap), card_w, card_h);
	}

	labrador::RectangleF action_button_rect(const labrador::RectangleF& card) noexcept
	{
		return labrador::RectangleF(card.x + card.width - 112.0f, card.y + 47.0f, 102.0f, 27.0f);
	}

	labrador::Colour bounty_accent_colour(world::BountyKind kind,
										  const PaletteColours& pal) noexcept
	{
		switch (kind)
		{
		case world::BountyKind::win_duels:
			return pal.accent;
		case world::BountyKind::mono_color_win:
			return pal.mana_colors[0];
		case world::BountyKind::high_life_win:
			return pal.success;
		case world::BountyKind::cast_spells:
			return pal.mana_colors[1];
		case world::BountyKind::summon_creatures:
			return pal.mana_colors[4];
		case world::BountyKind::deal_damage:
			return pal.danger;
		case world::BountyKind::win_with_modifier:
			return pal.mana_colors[2];
		case world::BountyKind::solve_puzzle:
			return pal.accent;
		case world::BountyKind::play_skirmish:
			return pal.mana_colors[3];
		case world::BountyKind::use_cycling_or_flashback:
			return pal.mana_colors[1];
		case world::BountyKind::win_cup_round:
			return pal.accent;
		case world::BountyKind::play_limited_match:
			return pal.mana_colors[4];
		case world::BountyKind::win_rematch:
			return pal.danger;
		}
		return pal.accent;
	}

	labrador::FontHandle pick_accessible_font(const labrador::RenderResources& resources,
											  labrador::FontHandle base_font, std::string_view text,
											  float max_width, float max_height, float cam_scale)
	{
		const labrador::FontHandle routed = route_accessible_font(base_font);
		if (routed == base_font)
		{
			return base_font;
		}
		const labrador::Vector2F sz = measure_ui_text(resources, routed, text, cam_scale);
		if (sz.x <= max_width && (max_height <= 0.0f || sz.y <= max_height))
		{
			return routed;
		}
		return base_font;
	}

	std::string format_reward_label(const labrador::RenderResources& resources,
									labrador::FontHandle font, int reward_currency,
									const std::string& currency_name, float max_width,
									float cam_scale)
	{
		const int amount = std::max(0, reward_currency);
		const std::string full = "+" + std::to_string(amount) + " " + currency_name;
		if (measure_ui_text(resources, font, full, cam_scale).x <= max_width)
		{
			return full;
		}
		return truncate_text(resources, font, "+" + std::to_string(amount), max_width, cam_scale);
	}

	void draw_checkmark(labrador::DrawList& list, const labrador::Vector2F& origin, float unit,
						const labrador::Colour& colour)
	{
		const float u = std::max(1.0f, std::floor(unit));
		const float x = std::floor(origin.x);
		const float y = std::floor(origin.y);
		list.draw_rect(labrador::RectangleF(x + 0.0f * u, y + 3.0f * u, u, 2.0f * u), colour);
		list.draw_rect(labrador::RectangleF(x + 1.0f * u, y + 4.0f * u, u, 2.0f * u), colour);
		list.draw_rect(labrador::RectangleF(x + 2.0f * u, y + 4.0f * u, u, 2.0f * u), colour);
		list.draw_rect(labrador::RectangleF(x + 3.0f * u, y + 3.0f * u, u, 2.0f * u), colour);
		list.draw_rect(labrador::RectangleF(x + 4.0f * u, y + 2.0f * u, u, 2.0f * u), colour);
		list.draw_rect(labrador::RectangleF(x + 5.0f * u, y + 1.0f * u, u, 2.0f * u), colour);
		list.draw_rect(labrador::RectangleF(x + 6.0f * u, y + 0.0f * u, u, 2.0f * u), colour);
	}
} // namespace

BountyBoardState::BountyBoardState(std::shared_ptr<GameSession> session)
	: session_(std::move(session))
{
	if (this->session_ == nullptr || this->session_->app == nullptr)
	{
		throw std::invalid_argument("BountyBoardState requires an initialized GameSession.");
	}
}

void BountyBoardState::init()
{
	this->tab_ = BoardTab::bounties;
	this->selected_slot_ = 0;
	this->selected_mission_ = 0;
	this->mission_page_ = 0;
	this->choice_focus_ = 0;
	this->toast_text_.clear();
	this->toast_timer_ = 0.0f;
	this->toast_is_success_ = false;
	this->anim_time_ = 0.0f;
	this->last_reload_generation_ = this->session_->reload_generation();
	this->session_->stop_rumble();
	this->ensure_bounties_ready();
	this->refresh_view();
	this->session_->audio.request_bgm(BgmTrack::club);
	for (const world::ActiveBounty& bounty : this->session_->save.active_bounties)
	{
		if (is_bounty_claimable(bounty))
		{
			this->session_->audio.play_sfx(SfxId::bounty_complete);
			break;
		}
	}
	this->announce_focus();
}

void BountyBoardState::on_resume()
{
	this->last_reload_generation_ = this->session_->reload_generation();
	this->session_->stop_rumble();
	this->ensure_bounties_ready();
	this->refresh_view();
	this->session_->audio.request_bgm(BgmTrack::club);
	for (const world::ActiveBounty& bounty : this->session_->save.active_bounties)
	{
		if (is_bounty_claimable(bounty))
		{
			this->session_->audio.play_sfx(SfxId::bounty_complete);
			break;
		}
	}
	this->announce_focus();
}

void BountyBoardState::on_activated()
{
	if (this->session_ != nullptr)
	{
		this->session_->set_focus_muted(false);
	}
}

void BountyBoardState::on_deactivated()
{
	if (this->session_ != nullptr)
	{
		this->session_->set_focus_muted(true);
	}
}

void BountyBoardState::refresh_view()
{
	const PortraitView view = this->session_->portrait_view();
	this->viewport_ = view.viewport;
	this->camera_ = view.camera;
	this->view_height_ = view.logical_h;
	this->clamp_selection();
}

void BountyBoardState::ensure_bounties_ready()
{
	world::CampaignSave& save = this->session_->save;
	const std::size_t before = save.active_bounties.size();
	world::ensure_active_bounties(save.active_bounties, save.bounty_rotation_seed,
								  this->session_->pack.pack_bounties,
								  world::make_bounty_roll_context(save, this->session_->pack));
	if (before != save.active_bounties.size())
	{
		this->session_->persist_save();
	}
	this->clamp_selection();
}

std::size_t BountyBoardState::total_mission_pages() const noexcept
{
	const std::size_t count = this->session_->pack.quests.size();
	if (count == 0)
	{
		return 1;
	}
	return (count + quests_per_page - 1) / quests_per_page;
}

void BountyBoardState::clamp_selection() noexcept
{
	const std::size_t count =
		std::min(world::active_bounty_count, this->session_->save.active_bounties.size());
	if (count == 0)
	{
		this->selected_slot_ = 0;
	}
	else if (this->selected_slot_ >= count)
	{
		this->selected_slot_ = count - 1;
	}

	const std::size_t pages = this->total_mission_pages();
	if (this->mission_page_ >= pages)
	{
		this->mission_page_ = pages - 1;
	}
	const std::size_t quest_count = this->session_->pack.quests.size();
	const std::size_t start = this->mission_page_ * quests_per_page;
	const std::size_t vis_count =
		(quest_count > start) ? std::min(quests_per_page, quest_count - start) : 0;
	if (vis_count == 0)
	{
		this->selected_mission_ = 0;
	}
	else if (this->selected_mission_ >= vis_count)
	{
		this->selected_mission_ = vis_count - 1;
	}
}

void BountyBoardState::set_tab(BoardTab tab)
{
	if (this->tab_ == tab)
	{
		return;
	}
	this->tab_ = tab;
	this->clamp_selection();
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->announce_focus();
}

void BountyBoardState::step_selection(int delta)
{
	if (delta == 0)
	{
		return;
	}
	if (this->tab_ == BoardTab::missions)
	{
		const std::size_t quest_count = this->session_->pack.quests.size();
		const std::size_t start = this->mission_page_ * quests_per_page;
		const std::size_t vis_count =
			(quest_count > start) ? std::min(quests_per_page, quest_count - start) : 0;
		if (vis_count == 0)
		{
			return;
		}
		const int n = static_cast<int>(vis_count);
		int next = (static_cast<int>(this->selected_mission_) + delta) % n;
		if (next < 0)
		{
			next += n;
		}
		this->selected_mission_ = static_cast<std::size_t>(next);
		this->choice_focus_ = 0;
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->announce_focus();
		return;
	}

	const std::size_t count =
		std::min(world::active_bounty_count, this->session_->save.active_bounties.size());
	if (count == 0)
	{
		return;
	}
	const int n = static_cast<int>(count);
	int next = (static_cast<int>(this->selected_slot_) + delta) % n;
	if (next < 0)
	{
		next += n;
	}
	this->selected_slot_ = static_cast<std::size_t>(next);
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->announce_focus();
}

void BountyBoardState::step_mission_page(int delta)
{
	const std::size_t pages = this->total_mission_pages();
	if (pages <= 1 || delta == 0)
	{
		return;
	}
	const int n = static_cast<int>(pages);
	int next = (static_cast<int>(this->mission_page_) + delta) % n;
	if (next < 0)
	{
		next += n;
	}
	this->mission_page_ = static_cast<std::size_t>(next);
	this->selected_mission_ = 0;
	this->choice_focus_ = 0;
	this->clamp_selection();
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->announce_focus();
}

void BountyBoardState::claim_slot(std::size_t slot_index)
{
	world::CampaignSave& save = this->session_->save;
	if (slot_index >= save.active_bounties.size())
	{
		return;
	}
	const world::BountyClaimResult res =
		world::claim_bounty(save, slot_index, &this->session_->pack);
	if (!res.claimed)
	{
		this->session_->audio.play_sfx(SfxId::ui_tap);
		return;
	}
	this->session_->persist_save();
	this->session_->audio.play_sfx(SfxId::bounty_complete);
	std::string message = "Claimed +" + std::to_string(res.total_reward_currency);
	if (res.milestone_bonus_currency > 0)
	{
		message += " (+" + std::to_string(res.milestone_bonus_currency) + " streak!)";
	}
	else
	{
		message += " " + this->session_->pack.currency_name + "!";
	}
	this->show_toast(std::move(message), true);
}

void BountyBoardState::claim_all()
{
	world::CampaignSave& save = this->session_->save;
	const world::BountyClaimResult res =
		world::claim_completed_bounties(save, &this->session_->pack);
	if (!res.claimed)
	{
		this->session_->audio.play_sfx(SfxId::ui_tap);
		return;
	}
	this->session_->persist_save();
	this->session_->audio.play_sfx(SfxId::bounty_complete);
	std::string message = "Claimed " + std::to_string(res.claimed_count) + ": +" +
						  std::to_string(res.total_reward_currency);
	if (res.milestone_bonus_currency > 0)
	{
		message += " (+" + std::to_string(res.milestone_bonus_currency) + " streak!)";
	}
	else
	{
		message += " " + this->session_->pack.currency_name + "!";
	}
	this->show_toast(std::move(message), true);
}

void BountyBoardState::reroll_slot(std::size_t slot_index)
{
	world::CampaignSave& save = this->session_->save;
	if (slot_index >= save.active_bounties.size())
	{
		return;
	}
	if (is_bounty_claimable(save.active_bounties[slot_index]))
	{
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->show_toast("Claim completed bounty first", false);
		return;
	}
	if (!save.bounty_reroll_available)
	{
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->show_toast("Play a duel to unlock reroll", false);
		return;
	}
	const bool rerolled =
		world::reroll_bounty(save.active_bounties, slot_index, save.bounty_rotation_seed,
							 save.bounty_reroll_available, this->session_->pack.pack_bounties,
							 world::make_bounty_roll_context(save, this->session_->pack));
	if (!rerolled)
	{
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->show_toast("Play a duel to unlock reroll", false);
		return;
	}
	this->session_->persist_save();
	this->session_->audio.play_sfx(SfxId::scry_chime);
	this->show_toast("Bounty #" + std::to_string(slot_index + 1) + " rerolled!", true);
}

void BountyBoardState::inspect_mission_slot(std::size_t visible_index)
{
	const std::size_t quest_count = this->session_->pack.quests.size();
	const std::size_t start = this->mission_page_ * quests_per_page;
	const std::size_t vis_count =
		(quest_count > start) ? std::min(quests_per_page, quest_count - start) : 0;
	if (visible_index >= vis_count)
	{
		return;
	}
	this->selected_mission_ = visible_index;
	const world::QuestDef& quest = this->session_->pack.quests[start + visible_index];
	const int badges =
		world::earned_regular_badge_count(this->session_->save, this->session_->pack);
	const bool prereq_ok = is_quest_prereq_met(this->session_->save, quest);
	const bool flag_ok = is_quest_story_flag_met(this->session_->save, quest);
	const bool excl_blocked =
		is_quest_exclusive_blocked(this->session_->save, this->session_->pack, quest);
	if (excl_blocked)
	{
		this->show_toast("Locked by rival path", false);
	}
	else if (!prereq_ok)
	{
		const world::QuestDef* pre =
			world::find_quest(this->session_->pack, quest.prerequisite_quest_id);
		this->show_toast(
			"Need quest: " + (pre != nullptr ? pre->title : quest.prerequisite_quest_id), false);
	}
	else if (!flag_ok)
	{
		this->show_toast("Advance story to unlock", false);
	}
	else if (is_quest_completed(this->session_->save, quest.id))
	{
		const auto it = this->session_->save.quest_branch_choices.find(quest.id);
		if (it != this->session_->save.quest_branch_choices.end())
		{
			this->show_toast("Branch chosen: " + it->second, true);
		}
		else if (!quest.choices.empty())
		{
			this->show_toast("Tap a choice button to pledge!", true);
		}
		else
		{
			this->show_toast("Mission complete!", true);
		}
	}
	else if (badges < quest.required_badges)
	{
		this->show_toast("Need " + std::to_string(quest.required_badges) +
							 (quest.required_badges == 1 ? " badge" : " badges"),
						 false);
	}
	else
	{
		this->show_toast(format_quest_rewards(quest, this->session_->pack), true);
	}
	this->session_->audio.play_sfx(SfxId::ui_tap);
}

void BountyBoardState::apply_mission_choice(std::size_t visible_index, std::size_t choice_index)
{
	const world::PackData& pack = this->session_->pack;
	world::CampaignSave& save = this->session_->save;
	const std::size_t start = this->mission_page_ * quests_per_page;
	const std::size_t vis_count =
		(pack.quests.size() > start) ? std::min(quests_per_page, pack.quests.size() - start) : 0;
	if (visible_index >= vis_count)
	{
		return;
	}
	const world::QuestDef& quest = pack.quests[start + visible_index];
	if (choice_index >= quest.choices.size())
	{
		return;
	}
	const world::QuestChoiceDef& choice = quest.choices[choice_index];
	if (!world::apply_quest_branch_choice(save, pack, quest.id, choice.id, choice.sets_story_flag,
										  choice.reward_currency, choice.reward_booster_id,
										  choice.reward_cosmetic_id))
	{
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->show_toast("Choice unavailable", false);
		return;
	}
	this->session_->persist_save();
	this->session_->audio.play_sfx(SfxId::badge_jingle, 0.9f);
	this->show_toast("Chosen: " + choice.label, true);
}

std::string BountyBoardState::describe_bounty_slot(std::size_t slot_index) const
{
	const world::CampaignSave& save = this->session_->save;
	if (slot_index >= save.active_bounties.size())
	{
		return {};
	}
	const world::ActiveBounty& bounty = save.active_bounties[slot_index];
	const int target = std::max(1, bounty.target_value);
	const int progress = std::clamp(bounty.progress, 0, target);
	const bool completed = is_bounty_claimable(bounty);
	const std::string label =
		bounty.label.empty() ? world::bounty_label(bounty.kind, target) : bounty.label;
	return "Bounty #" + std::to_string(slot_index + 1) + ": " + label + ". " +
		   std::to_string(progress) + " of " + std::to_string(target) + ". " +
		   (completed ? "Ready to claim. " : "In progress. ") + "Reward: +" +
		   std::to_string(std::max(0, bounty.reward_currency)) + " " +
		   this->session_->pack.currency_name + ".";
}

std::string BountyBoardState::describe_mission_slot(std::size_t visible_index) const
{
	const world::PackData& pack = this->session_->pack;
	const world::CampaignSave& save = this->session_->save;
	const std::size_t start = this->mission_page_ * quests_per_page;
	const std::size_t vis_count =
		(pack.quests.size() > start) ? std::min(quests_per_page, pack.quests.size() - start) : 0;
	if (visible_index >= vis_count)
	{
		return {};
	}
	const world::QuestDef& quest = pack.quests[start + visible_index];
	const int earned_badges = world::earned_regular_badge_count(save, pack);
	const bool completed = is_quest_completed(save, quest.id);
	const bool prereq_ok = is_quest_prereq_met(save, quest);
	const bool flag_ok = is_quest_story_flag_met(save, quest);
	const bool excl_blocked = is_quest_exclusive_blocked(save, pack, quest);
	const world::AchievementEvalContext eval_ctx = build_quest_eval_context(save, pack);
	const bool choice_ready = is_quest_choice_ready(save, pack, quest, eval_ctx);
	const bool unlocked = !excl_blocked && prereq_ok && flag_ok &&
						  (completed || earned_badges >= quest.required_badges);
	const int target = std::max(1, quest.objective.min_value);
	const int shown_progress =
		(unlocked || completed) ? effective_quest_progress(quest, save, eval_ctx) : 0;

	std::string desc = "Mission: " + quest.title + ". ";
	if (choice_ready)
	{
		desc += "Choice ready. Left or right to pick branch, confirm to pledge. ";
	}
	else if (completed)
	{
		desc += "Completed. ";
	}
	else if (excl_blocked)
	{
		desc += "Closed by an exclusive path choice. ";
	}
	else if (!prereq_ok)
	{
		const world::QuestDef* pre = world::find_quest(pack, quest.prerequisite_quest_id);
		desc += "Locked, finish " + (pre != nullptr ? pre->title : quest.prerequisite_quest_id) +
				" first. ";
	}
	else if (!flag_ok)
	{
		desc += "Locked, advance story beats to unlock. ";
	}
	else if (!unlocked)
	{
		desc += "Locked, requires " + std::to_string(quest.required_badges) +
				(quest.required_badges == 1 ? " badge. " : " badges. ");
	}
	else
	{
		desc += "Active. ";
	}
	desc += std::to_string(shown_progress) + " of " + std::to_string(target) + ".";
	if (choice_ready && !quest.choices.empty())
	{
		const std::size_t ci = std::min(this->choice_focus_, quest.choices.size() - 1u);
		desc += " Selected choice: " + quest.choices[ci].label + ".";
	}
	else if (unlocked)
	{
		desc += " " + format_quest_rewards(quest, pack) + ".";
	}
	return desc;
}

void BountyBoardState::announce_focus() const
{
	if (this->tab_ == BoardTab::missions)
	{
		const std::size_t pages = this->total_mission_pages();
		std::string text = "Side-Missions";
		if (this->session_->pack.quests.empty())
		{
			text += ". No side-missions in pack.";
		}
		else
		{
			if (pages > 1)
			{
				text += ", page " + std::to_string(this->mission_page_ + 1) + " of " +
						std::to_string(pages);
			}
			const std::string item = this->describe_mission_slot(this->selected_mission_);
			if (!item.empty())
			{
				text += ". " + item;
			}
		}
		this->session_->announce_accessibility(text, false);
		return;
	}

	const int claimable = world::claimable_bounty_count(this->session_->save.active_bounties);
	std::string text = "Club Bounties";
	if (claimable > 0)
	{
		text += ", " + std::to_string(claimable) + " ready to claim";
	}
	const std::string item = this->describe_bounty_slot(this->selected_slot_);
	if (!item.empty())
	{
		text += ". " + item;
	}
	this->session_->announce_accessibility(text, false);
}

void BountyBoardState::show_toast(std::string message, bool is_success)
{
	this->toast_text_ = std::move(message);
	this->toast_timer_ = toast_duration_sec;
	this->toast_is_success_ = is_success;
	this->session_->announce_accessibility(this->toast_text_, !is_success);
}

void BountyBoardState::update(float dt)
{
	this->session_->poll_audio(dt);
	if (this->session_->save.reduce_motion)
	{
		this->anim_time_ = 0.0f;
	}
	else
	{
		this->anim_time_ += dt;
	}
	if (this->toast_timer_ > 0.0f)
	{
		this->toast_timer_ = std::max(0.0f, this->toast_timer_ - dt);
		if (this->toast_timer_ == 0.0f)
		{
			this->toast_text_.clear();
			this->toast_is_success_ = false;
		}
	}

	if (this->session_->reload_generation() != this->last_reload_generation_)
	{
		this->last_reload_generation_ = this->session_->reload_generation();
		this->ensure_bounties_ready();
		this->refresh_view();
	}
	this->clamp_selection();

	const labrador::Keyboard& kb = *this->session_->app->keyboard();
	const PointerSnapshot ptr =
		this->pointer_.update(dt, *this->session_->app->mouse(), *this->session_->app->touch(),
							  this->camera_, this->viewport_);
	const bool pointer_active = ptr.pressed || ptr.held || ptr.released;
	const bool tap_released =
		ptr.tap_released || (this->session_->save.tap_only_mode && ptr.drag_released);
	const UiInputSnapshot ui = this->session_->poll_ui_input(dt, pointer_active);

	bool back_requested = ui.is_pressed(UiNavAction::cancel);
	if (back_requested)
	{
		this->session_->stop_rumble();
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->context()->pop();
		return;
	}

	if (ui.is_pressed(UiNavAction::tab_prev) || ui.is_pressed(UiNavAction::tab_next) ||
		kb.pressed(labrador::Key::tab))
	{
		this->set_tab(this->tab_ == BoardTab::bounties ? BoardTab::missions : BoardTab::bounties);
		return;
	}

	const float eh = std::max(0.0f, this->view_height_ - logical_height);
	if (tap_released)
	{
		if (contains(offset_rect_y(back_btn, eh), ptr.pos))
		{
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->context()->pop();
			return;
		}
		if (contains(tab_bounties_btn, ptr.pos))
		{
			this->set_tab(BoardTab::bounties);
			return;
		}
		if (contains(tab_missions_btn, ptr.pos))
		{
			this->set_tab(BoardTab::missions);
			return;
		}
	}

	if (this->tab_ == BoardTab::missions)
	{
		const std::size_t quest_count = this->session_->pack.quests.size();
		const std::size_t start = this->mission_page_ * quests_per_page;
		const std::size_t vis_count =
			(quest_count > start) ? std::min(quests_per_page, quest_count - start) : 0;
		const world::AchievementEvalContext eval_ctx =
			build_quest_eval_context(this->session_->save, this->session_->pack);
		const world::QuestDef* sel_quest =
			(this->selected_mission_ < vis_count)
				? &this->session_->pack.quests[start + this->selected_mission_]
				: nullptr;
		const bool sel_choice_ready =
			sel_quest != nullptr &&
			is_quest_choice_ready(this->session_->save, this->session_->pack, *sel_quest, eval_ctx);
		const std::size_t sel_choice_count = sel_choice_ready ? sel_quest->choices.size() : 0u;
		if (sel_choice_count > 0u && this->choice_focus_ >= sel_choice_count)
		{
			this->choice_focus_ = 0u;
		}
		if (ui.is_pressed(UiNavAction::up))
		{
			this->step_selection(-1);
			return;
		}
		if (ui.is_pressed(UiNavAction::down))
		{
			this->step_selection(1);
			return;
		}
		if (ui.is_pressed(UiNavAction::left))
		{
			if (sel_choice_count > 1u)
			{
				this->choice_focus_ =
					(this->choice_focus_ + sel_choice_count - 1u) % sel_choice_count;
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				this->announce_focus();
				return;
			}
			this->step_mission_page(-1);
			return;
		}
		if (ui.is_pressed(UiNavAction::right))
		{
			if (sel_choice_count > 1u)
			{
				this->choice_focus_ = (this->choice_focus_ + 1u) % sel_choice_count;
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				this->announce_focus();
				return;
			}
			this->step_mission_page(1);
			return;
		}
		if (ui.is_pressed(UiNavAction::confirm))
		{
			if (sel_choice_count > 0u)
			{
				this->apply_mission_choice(this->selected_mission_, this->choice_focus_);
				this->choice_focus_ = 0u;
				return;
			}
			this->inspect_mission_slot(this->selected_mission_);
			return;
		}
		if (this->total_mission_pages() > 1 && std::abs(ptr.wheel_delta) > 0.001f)
		{
			this->step_mission_page(ptr.wheel_delta > 0.0f ? -1 : 1);
			return;
		}
		if (tap_released)
		{
			if (this->total_mission_pages() > 1)
			{
				if (contains(mission_prev_btn, ptr.pos))
				{
					this->step_mission_page(-1);
					return;
				}
				if (contains(mission_next_btn, ptr.pos))
				{
					this->step_mission_page(1);
					return;
				}
			}
			for (std::size_t i = 0; i < vis_count; ++i)
			{
				const labrador::RectangleF card = bounty_card_rect(i);
				if (contains(card, ptr.pos))
				{
					const world::QuestDef& quest = this->session_->pack.quests[start + i];
					if (is_quest_choice_ready(this->session_->save, this->session_->pack, quest,
											  eval_ctx))
					{
						const std::size_t cn = quest.choices.size();
						for (std::size_t ci = 0; ci < cn; ++ci)
						{
							if (contains(mission_choice_rect(card, ci, cn), ptr.pos))
							{
								this->selected_mission_ = i;
								this->choice_focus_ = ci;
								this->apply_mission_choice(i, ci);
								this->choice_focus_ = 0u;
								return;
							}
						}
					}
					this->inspect_mission_slot(i);
					return;
				}
			}
		}
		return;
	}

	// Bounties tab input handling.
	bool confirm_requested = ui.is_pressed(UiNavAction::confirm);
	bool claim_all_requested = kb.pressed(labrador::Key::c) || ui.is_pressed(UiNavAction::alt_y);
	bool reroll_requested = kb.pressed(labrador::Key::r) || ui.is_pressed(UiNavAction::alt_x);
	int sel_delta = 0;

	if (ui.is_pressed(UiNavAction::up))
	{
		sel_delta -= 1;
	}
	if (ui.is_pressed(UiNavAction::down))
	{
		sel_delta += 1;
	}
	auto select_digit_slot = [this](std::size_t slot)
	{
		const std::size_t visible_count =
			std::min(world::active_bounty_count, this->session_->save.active_bounties.size());
		if (slot >= visible_count)
		{
			return;
		}
		const bool changed = (this->selected_slot_ != slot);
		this->selected_slot_ = slot;
		this->session_->audio.play_sfx(SfxId::ui_tap);
		if (changed)
		{
			this->announce_focus();
		}
	};
	if (kb.pressed(labrador::Key::digit_1))
	{
		select_digit_slot(0);
	}
	else if (kb.pressed(labrador::Key::digit_2))
	{
		select_digit_slot(1);
	}
	else if (kb.pressed(labrador::Key::digit_3))
	{
		select_digit_slot(2);
	}

	const int claimable_count = world::claimable_bounty_count(this->session_->save.active_bounties);
	if (tap_released)
	{
		if (claimable_count >= 2 && contains(claim_all_btn, ptr.pos))
		{
			this->claim_all();
			return;
		}
		const std::size_t visible_count =
			std::min(world::active_bounty_count, this->session_->save.active_bounties.size());
		for (std::size_t i = 0; i < visible_count; ++i)
		{
			const labrador::RectangleF card = bounty_card_rect(i);
			const labrador::RectangleF action_rect = action_button_rect(card);
			if (contains(action_rect, ptr.pos))
			{
				this->selected_slot_ = i;
				if (is_bounty_claimable(this->session_->save.active_bounties[i]))
				{
					this->claim_slot(i);
				}
				else
				{
					this->reroll_slot(i);
				}
				return;
			}
			if (contains(card, ptr.pos))
			{
				if (this->selected_slot_ != i)
				{
					this->selected_slot_ = i;
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->announce_focus();
				}
				return;
			}
		}
	}

	if (sel_delta != 0)
	{
		this->step_selection(sel_delta);
		return;
	}
	if (claim_all_requested && claimable_count > 0)
	{
		this->claim_all();
		return;
	}
	if (confirm_requested)
	{
		if (this->selected_slot_ < this->session_->save.active_bounties.size() &&
			is_bounty_claimable(this->session_->save.active_bounties[this->selected_slot_]))
		{
			this->claim_slot(this->selected_slot_);
		}
		else
		{
			this->reroll_slot(this->selected_slot_);
		}
		return;
	}
	if (reroll_requested)
	{
		this->reroll_slot(this->selected_slot_);
	}
}

void BountyBoardState::on_window_size_changed(int width, int height)
{
	if (this->session_ != nullptr)
	{
		this->session_->on_window_size_changed(width, height);
	}
	this->refresh_view();
}

void BountyBoardState::draw_bounties_tab(labrador::DrawList& list,
										 const labrador::RenderResources& resources,
										 const PaletteColours& pal, float eh) const
{
	const world::PackData& pack = this->session_->pack;
	const world::CampaignSave& save = this->session_->save;
	const labrador::FontHandle mono_font = this->session_->mono_font;
	const labrador::FontHandle small_font = this->session_->small_font;
	const float cam_scale = list.camera().scale;
	const float focus_pulse = save.reduce_motion ? 0.0f : this->anim_time_;

	// Status banner: claim-all shortcut when 2+ bounties are ready, else reroll status.
	const int claimable_count = world::claimable_bounty_count(save.active_bounties);
	const bool reroll_ready = save.bounty_reroll_available;
	draw_panel(list, reroll_banner_rect,
			   claimable_count > 0 ? pal.success : (reroll_ready ? pal.accent : pal.border),
			   pal.panel_alt, 1.5f);
	if (claimable_count >= 2)
	{
		const std::string ready_text = std::to_string(claimable_count) + " READY TO CLAIM!";
		const labrador::RectangleF ready_rect(reroll_banner_rect.x + 6.0f, reroll_banner_rect.y,
											  166.0f, reroll_banner_rect.height);
		const labrador::FontHandle ready_font =
			pick_accessible_font(resources, small_font, ready_text, ready_rect.width - 4.0f,
								 ready_rect.height - 4.0f, cam_scale);
		draw_centered_text(
			list, resources, ready_font, ready_rect,
			truncate_text(resources, ready_font, ready_text, ready_rect.width - 4.0f, cam_scale),
			pal.success);
		draw_button(list, resources, small_font, claim_all_btn, "CLAIM ALL", pal, true, false,
					true);
	}
	else if (claimable_count == 1)
	{
		const std::string_view banner_msg = "1 BOUNTY READY - TAP CLAIM!";
		const labrador::FontHandle banner_font = pick_accessible_font(
			resources, small_font, banner_msg, reroll_banner_rect.width - 12.0f,
			reroll_banner_rect.height - 4.0f, cam_scale);
		draw_centered_text(list, resources, banner_font, reroll_banner_rect, banner_msg,
						   pal.success);
	}
	else
	{
		const std::string_view banner_msg =
			reroll_ready ? "1 FREE REROLL READY" : "Play a duel to unlock reroll";
		const labrador::FontHandle banner_font = pick_accessible_font(
			resources, small_font, banner_msg, reroll_banner_rect.width - 12.0f,
			reroll_banner_rect.height - 4.0f, cam_scale);
		draw_centered_text(list, resources, banner_font, reroll_banner_rect, banner_msg,
						   reroll_ready ? pal.accent : pal.text_muted);
	}

	// Active bounty cards (3 slots).
	const std::size_t visible_count =
		std::min(world::active_bounty_count, save.active_bounties.size());
	for (std::size_t i = 0; i < visible_count; ++i)
	{
		const world::ActiveBounty& bounty = save.active_bounties[i];
		const bool selected = (i == this->selected_slot_);
		const int target = std::max(1, bounty.target_value);
		const int progress = std::clamp(bounty.progress, 0, target);
		const bool completed = is_bounty_claimable(bounty);

		const labrador::RectangleF card = bounty_card_rect(i);
		const labrador::Colour accent = bounty_accent_colour(bounty.kind, pal);
		const labrador::Colour border =
			selected ? pal.accent : (completed ? pal.success : pal.border);
		const labrador::Colour fill = selected ? pal.panel_alt : pal.panel;

		draw_panel(list, card, border, fill, selected ? 2.0f : 1.5f);
		list.draw_rect(labrador::RectangleF(card.x + 2.0f, card.y + 2.0f, 3.0f, card.height - 4.0f),
					   completed ? pal.success : accent);

		const labrador::RectangleF slot_pill(card.x + 10.0f, card.y + 6.0f, 24.0f, 16.0f);
		const std::string slot_label = "#" + std::to_string(i + 1);
		const labrador::FontHandle slot_font =
			pick_accessible_font(resources, small_font, slot_label, slot_pill.width - 4.0f,
								 slot_pill.height - 2.0f, cam_scale);
		draw_panel(list, slot_pill, selected ? pal.accent : accent, pal.bg, 1.0f);
		draw_centered_text(list, resources, slot_font, slot_pill, slot_label,
						   selected ? pal.accent : accent);

		const std::string label =
			bounty.label.empty() ? world::bounty_label(bounty.kind, target) : bounty.label;
		const float label_max_w = completed ? 150.0f : 214.0f;
		const labrador::FontHandle label_font =
			pick_accessible_font(resources, small_font, label, label_max_w, 17.0f, cam_scale);
		draw_ui_text(
			list, label_font, truncate_text(resources, label_font, label, label_max_w, cam_scale),
			labrador::Vector2F(card.x + 40.0f, card.y + 8.0f), completed ? pal.success : pal.text);

		if (completed)
		{
			const labrador::RectangleF done_badge(card.x + card.width - 62.0f, card.y + 6.0f, 52.0f,
												  16.0f);
			const labrador::RectangleF done_text_rect(done_badge.x + 14.0f, done_badge.y,
													  done_badge.width - 16.0f, done_badge.height);
			const labrador::FontHandle done_font =
				pick_accessible_font(resources, small_font, "DONE", done_text_rect.width - 2.0f,
									 done_text_rect.height - 2.0f, cam_scale);
			draw_panel(list, done_badge, pal.success, pal.panel_alt, 1.0f);
			draw_checkmark(list, labrador::Vector2F(done_badge.x + 5.0f, done_badge.y + 5.0f), 1.0f,
						   pal.success);
			draw_centered_text(list, resources, done_font, done_text_rect, "DONE", pal.success);
		}

		const labrador::RectangleF bar_bg(card.x + 10.0f, card.y + 28.0f, 174.0f, 12.0f);
		draw_panel(list, bar_bg, pal.border, pal.bg, 1.0f);
		if (progress > 0)
		{
			const float ratio =
				std::clamp(static_cast<float>(progress) / static_cast<float>(target), 0.0f, 1.0f);
			const float fill_w = std::max(2.0f, std::round((bar_bg.width - 2.0f) * ratio));
			const labrador::Colour fill_col = completed ? pal.success : accent;
			list.draw_rect(labrador::RectangleF(bar_bg.x + 1.0f, bar_bg.y + 1.0f, fill_w,
												bar_bg.height - 2.0f),
						   fill_col);
			list.draw_rect(labrador::RectangleF(bar_bg.x + 1.0f, bar_bg.y + 1.0f, fill_w, 2.0f),
						   labrador::Colour::white.premultiplied(0.28f));
		}

		const std::string prog_text = std::to_string(progress) + " / " + std::to_string(target);
		const labrador::RectangleF prog_rect(card.x + 188.0f, card.y + 26.0f, 66.0f, 16.0f);
		const labrador::FontHandle prog_font =
			pick_accessible_font(resources, small_font, prog_text, prog_rect.width - 2.0f,
								 prog_rect.height - 2.0f, cam_scale);
		draw_centered_text(list, resources, prog_font, prog_rect, prog_text,
						   completed ? pal.success : pal.text);

		const labrador::RectangleF reward_badge(card.x + 10.0f, card.y + 49.0f, 128.0f, 24.0f);
		const labrador::Colour reward_col = completed ? pal.success : pal.accent;
		draw_panel(list, reward_badge, reward_col, pal.bg, 1.0f);
		const std::string full_reward =
			"+" + std::to_string(std::max(0, bounty.reward_currency)) + " " + pack.currency_name;
		const labrador::FontHandle reward_font =
			pick_accessible_font(resources, small_font, full_reward, reward_badge.width - 10.0f,
								 reward_badge.height - 4.0f, cam_scale);
		const std::string reward_text =
			format_reward_label(resources, reward_font, bounty.reward_currency, pack.currency_name,
								reward_badge.width - 10.0f, cam_scale);
		draw_centered_text(list, resources, reward_font, reward_badge, reward_text, reward_col);

		const labrador::RectangleF action_rect = action_button_rect(card);
		draw_button(list, resources, mono_font, action_rect, completed ? "CLAIM" : "REROLL", pal,
					completed || reroll_ready, false, completed || reroll_ready);

		if (selected && this->session_->last_ui_input().show_focus_ring())
		{
			draw_focus_ring(list, card, pal, focus_pulse);
		}
	}

	// Compact 3/6/10 Bounty Streak Milestone meter anchored above hint_rect.
	const labrador::RectangleF meter_panel = offset_rect_y(streak_meter_rect, eh);
	const int total_streak = std::max(0, save.bounty_streak);
	const int meter = world::bounty_streak_meter_value(total_streak);
	const bool at_cap = (meter >= 10);
	draw_panel(list, meter_panel, at_cap ? pal.success : pal.border, pal.panel, 1.5f);

	const std::string streak_left =
		"STREAK " + std::to_string(total_streak) + " (" + std::to_string(meter) + "/10)";
	const labrador::FontHandle streak_font = pick_accessible_font(
		resources, small_font, streak_left, meter_panel.width * 0.5f, 13.0f, cam_scale);
	draw_ui_text(
		list, streak_font, streak_left,
		labrador::Vector2F(std::floor(meter_panel.x + 8.0f), std::floor(meter_panel.y + 4.0f)),
		at_cap ? pal.success : pal.text);

	std::string next_text = "10/10 HIT!";
	labrador::Colour next_col = pal.success;
	for (std::size_t m = 0; m < world::bounty_streak_milestones.size(); ++m)
	{
		if (meter < world::bounty_streak_milestones[m])
		{
			next_text = "NEXT " + std::to_string(world::bounty_streak_milestones[m]) + ": +" +
						std::to_string(world::bounty_streak_milestone_rewards[m]);
			next_col = pal.accent;
			break;
		}
	}
	const labrador::FontHandle next_font = pick_accessible_font(
		resources, small_font, next_text, meter_panel.width * 0.45f, 13.0f, cam_scale);
	const float next_w = measure_ui_text(resources, next_font, next_text, cam_scale).x;
	draw_ui_text(list, next_font, next_text,
				 labrador::Vector2F(std::floor(meter_panel.x + meter_panel.width - 8.0f - next_w),
									std::floor(meter_panel.y + 4.0f)),
				 next_col);

	const labrador::RectangleF bar_rect(meter_panel.x + 8.0f, meter_panel.y + 17.0f,
										meter_panel.width - 16.0f, 8.0f);
	draw_panel(list, bar_rect, pal.border, pal.bg, 1.0f);
	const float inner_w = bar_rect.width - 2.0f;
	if (meter > 0)
	{
		const float fill_w =
			std::max(2.0f, std::round(inner_w * (static_cast<float>(meter) / 10.0f)));
		list.draw_rect(labrador::RectangleF(bar_rect.x + 1.0f, bar_rect.y + 1.0f, fill_w,
											bar_rect.height - 2.0f),
					   at_cap ? pal.success : pal.accent);
		list.draw_rect(labrador::RectangleF(bar_rect.x + 1.0f, bar_rect.y + 1.0f, fill_w, 2.0f),
					   labrador::Colour::white.premultiplied(0.25f));
	}

	for (std::size_t m = 0; m < world::bounty_streak_milestones.size(); ++m)
	{
		const int step = world::bounty_streak_milestones[m];
		const int bonus = world::bounty_streak_milestone_rewards[m];
		const bool reached = (meter >= step);
		const float raw_mx = bar_rect.x + 1.0f + inner_w * (static_cast<float>(step) / 10.0f);
		const float mx =
			std::clamp(std::floor(raw_mx), bar_rect.x + 1.0f, bar_rect.x + bar_rect.width - 2.0f);
		list.draw_rect(
			labrador::RectangleF(mx - 1.0f, bar_rect.y - 1.0f, 3.0f, bar_rect.height + 2.0f),
			reached ? pal.success : pal.text_muted);

		const std::string tick = std::to_string(step) + ":+" + std::to_string(bonus);
		const float tick_w = measure_ui_text(resources, small_font, tick, cam_scale).x;
		const float lx = std::clamp(std::floor(mx - tick_w * 0.5f), meter_panel.x + 6.0f,
									meter_panel.x + meter_panel.width - 6.0f - tick_w);
		draw_ui_text(list, small_font, tick,
					 labrador::Vector2F(lx, std::floor(meter_panel.y + 27.0f)),
					 reached ? pal.success : pal.text_muted);
	}
}

void BountyBoardState::draw_missions_tab(labrador::DrawList& list,
										 const labrador::RenderResources& resources,
										 const PaletteColours& pal, float eh) const
{
	const world::PackData& pack = this->session_->pack;
	const world::CampaignSave& save = this->session_->save;
	const labrador::FontHandle mono_font = this->session_->mono_font;
	const labrador::FontHandle small_font = this->session_->small_font;
	const float cam_scale = list.camera().scale;
	const float focus_pulse = save.reduce_motion ? 0.0f : this->anim_time_;

	const int total_quests = total_reachable_quest_count(pack);
	const int done_quests = std::min(completed_quest_count(save, pack), total_quests);
	const std::size_t pages = this->total_mission_pages();

	// Mission status / pager banner.
	draw_panel(list, reroll_banner_rect,
			   (total_quests > 0 && done_quests == total_quests) ? pal.success : pal.border,
			   pal.panel_alt, 1.5f);
	if (pages > 1)
	{
		draw_button(list, resources, mono_font, mission_prev_btn, "<", pal);
		draw_button(list, resources, mono_font, mission_next_btn, ">", pal);
	}
	const std::string banner_text =
		total_quests == 0
			? "NO SIDE-MISSIONS IN PACK"
			: ("MISSIONS " + std::to_string(done_quests) + "/" + std::to_string(total_quests) +
			   (pages > 1 ? ("  P" + std::to_string(this->mission_page_ + 1) + "/" +
							 std::to_string(pages))
						  : ""));
	const labrador::RectangleF banner_text_rect =
		(pages > 1)
			? labrador::RectangleF(46.0f, reroll_banner_rect.y, 196.0f, reroll_banner_rect.height)
			: reroll_banner_rect;
	const labrador::FontHandle banner_font =
		pick_accessible_font(resources, small_font, banner_text, banner_text_rect.width - 8.0f,
							 banner_text_rect.height - 4.0f, cam_scale);
	draw_centered_text(list, resources, banner_font, banner_text_rect,
					   truncate_text(resources, banner_font, banner_text,
									 banner_text_rect.width - 8.0f, cam_scale),
					   (total_quests > 0 && done_quests == total_quests) ? pal.success
																		 : pal.accent);

	if (pack.quests.empty())
	{
		draw_panel(list, empty_missions_rect, pal.border, pal.panel, 1.5f);
		draw_centered_text(list, resources, mono_font,
						   labrador::RectangleF(empty_missions_rect.x + 12.0f,
												empty_missions_rect.y + 24.0f,
												empty_missions_rect.width - 24.0f, 22.0f),
						   "No Side-Missions", pal.text);
		const std::string_view empty_body =
			"This pack does not define quests.json side-missions. Complete rotating Club Bounties "
			"on the first tab for bonus rewards!";
		const float body_max_w = empty_missions_rect.width - 28.0f;
		const float body_max_h = empty_missions_rect.height - 62.0f;
		const labrador::FontHandle routed_small = route_accessible_font(small_font);
		labrador::FontHandle body_font = small_font;
		std::string wrapped =
			wrap_utf8_text(resources, small_font, empty_body, body_max_w, cam_scale);
		if (routed_small != small_font)
		{
			std::string large_wrapped =
				wrap_utf8_text(resources, routed_small, empty_body, body_max_w, cam_scale);
			if (measure_ui_text(resources, routed_small, large_wrapped, cam_scale).y <= body_max_h)
			{
				body_font = routed_small;
				wrapped = std::move(large_wrapped);
			}
		}
		draw_ui_text(
			list, body_font, wrapped,
			labrador::Vector2F(empty_missions_rect.x + 14.0f, empty_missions_rect.y + 56.0f),
			pal.text_muted);
		return;
	}

	const int earned_badges = world::earned_regular_badge_count(save, pack);
	const world::AchievementEvalContext eval_ctx = build_quest_eval_context(save, pack);
	const std::size_t start = this->mission_page_ * quests_per_page;
	const std::size_t vis_count =
		(pack.quests.size() > start) ? std::min(quests_per_page, pack.quests.size() - start) : 0;

	for (std::size_t i = 0; i < vis_count; ++i)
	{
		const world::QuestDef& quest = pack.quests[start + i];
		const bool selected = (i == this->selected_mission_);
		const bool completed = is_quest_completed(save, quest.id);
		const bool prereq_ok = is_quest_prereq_met(save, quest);
		const bool flag_ok = is_quest_story_flag_met(save, quest);
		const bool excl_blocked = is_quest_exclusive_blocked(save, pack, quest);
		const bool choice_ready = is_quest_choice_ready(save, pack, quest, eval_ctx);
		const bool has_chosen =
			save.quest_branch_choices.find(quest.id) != save.quest_branch_choices.end();
		const bool unlocked = !excl_blocked && prereq_ok && flag_ok &&
							  (completed || earned_badges >= quest.required_badges);
		const int target = std::max(1, quest.objective.min_value);
		const int progress = effective_quest_progress(quest, save, eval_ctx);
		const int shown_progress = (unlocked || completed) ? progress : 0;

		const labrador::RectangleF card = bounty_card_rect(i);
		const labrador::Colour accent =
			choice_ready ? pal.accent
						 : (completed ? pal.success : (unlocked ? pal.accent : pal.border));
		const labrador::Colour border = selected ? pal.accent : accent;
		const labrador::Colour fill =
			selected ? pal.panel_alt : ((unlocked || completed) ? pal.panel : pal.bg);

		draw_panel(list, card, border, fill, (selected || choice_ready) ? 2.0f : 1.5f);
		list.draw_rect(labrador::RectangleF(card.x + 2.0f, card.y + 2.0f, 3.0f, card.height - 4.0f),
					   accent);

		// Row 1: Title + Status badge.
		draw_ui_text(list, mono_font,
					 truncate_text(resources, mono_font, quest.title, 182.0f, cam_scale),
					 labrador::Vector2F(card.x + 10.0f, card.y + 6.0f),
					 completed ? pal.success : (unlocked ? pal.text : pal.text_muted));

		const labrador::RectangleF status_badge(card.x + card.width - 66.0f, card.y + 6.0f, 56.0f,
												16.0f);
		if (choice_ready)
		{
			const labrador::FontHandle badge_font =
				pick_accessible_font(resources, small_font, "CHOOSE", status_badge.width - 4.0f,
									 status_badge.height - 2.0f, cam_scale);
			draw_panel(list, status_badge, pal.accent, pal.accent, 1.0f);
			draw_centered_text(list, resources, badge_font, status_badge, "CHOOSE",
							   contrasting_ink(pal.accent));
		}
		else if (completed)
		{
			const std::string done_lbl = has_chosen ? "CHOSEN" : "DONE";
			const labrador::RectangleF done_text_rect(status_badge.x + 12.0f, status_badge.y,
													  status_badge.width - 14.0f,
													  status_badge.height);
			const labrador::FontHandle done_font =
				pick_accessible_font(resources, small_font, done_lbl, done_text_rect.width - 2.0f,
									 done_text_rect.height - 2.0f, cam_scale);
			draw_panel(list, status_badge, pal.success, pal.panel_alt, 1.0f);
			draw_checkmark(list, labrador::Vector2F(status_badge.x + 4.0f, status_badge.y + 5.0f),
						   1.0f, pal.success);
			draw_centered_text(list, resources, done_font, done_text_rect, done_lbl, pal.success);
		}
		else if (excl_blocked)
		{
			const labrador::FontHandle badge_font =
				pick_accessible_font(resources, small_font, "CLOSED", status_badge.width - 4.0f,
									 status_badge.height - 2.0f, cam_scale);
			draw_panel(list, status_badge, pal.border, pal.bg, 1.0f);
			draw_centered_text(list, resources, badge_font, status_badge, "CLOSED", pal.text_muted);
		}
		else if (!unlocked)
		{
			const labrador::FontHandle badge_font =
				pick_accessible_font(resources, small_font, "LOCK", status_badge.width - 4.0f,
									 status_badge.height - 2.0f, cam_scale);
			draw_panel(list, status_badge, pal.border, pal.bg, 1.0f);
			draw_centered_text(list, resources, badge_font, status_badge, "LOCK", pal.text_muted);
		}
		else
		{
			const labrador::FontHandle badge_font =
				pick_accessible_font(resources, small_font, "ACTIVE", status_badge.width - 4.0f,
									 status_badge.height - 2.0f, cam_scale);
			draw_panel(list, status_badge, pal.accent, pal.bg, 1.0f);
			draw_centered_text(list, resources, badge_font, status_badge, "ACTIVE", pal.accent);
		}

		// Row 2: Description / prereq / exclusive-group / club tag.
		std::string desc = quest.description;
		if (excl_blocked)
		{
			desc = "[EXCL] Closed by another path choice.";
		}
		else if (!prereq_ok)
		{
			const world::QuestDef* pre = world::find_quest(pack, quest.prerequisite_quest_id);
			desc = "[PREREQ] Finish " + (pre != nullptr ? pre->title : quest.prerequisite_quest_id);
		}
		else if (!flag_ok)
		{
			desc = "[STORY] Advance story beats to unlock.";
		}
		else if (!unlocked)
		{
			desc = "Requires " + std::to_string(quest.required_badges) +
				   (quest.required_badges == 1 ? " badge" : " badges") + " to unlock.";
		}
		else if (!quest.exclusive_group_id.empty())
		{
			desc = "[BRANCH] " + desc;
		}
		else if (desc.empty() && !quest.club_id.empty())
		{
			if (const world::ClubDef* club = world::find_club(pack, quest.club_id); club != nullptr)
			{
				desc = "Club: " + club->name;
			}
		}
		const labrador::FontHandle desc_font =
			pick_accessible_font(resources, small_font, desc, 244.0f, 15.0f, cam_scale);
		draw_ui_text(list, desc_font, truncate_text(resources, desc_font, desc, 244.0f, cam_scale),
					 labrador::Vector2F(card.x + 10.0f, card.y + 25.0f),
					 unlocked ? pal.text_muted : pal.accent);

		// Row 3: Progress bar + numeric readout.
		const labrador::RectangleF bar_bg(card.x + 10.0f, card.y + 42.0f, 178.0f, 10.0f);
		draw_panel(list, bar_bg, pal.border, pal.bg, 1.0f);
		if (shown_progress > 0)
		{
			const float ratio = std::clamp(
				static_cast<float>(shown_progress) / static_cast<float>(target), 0.0f, 1.0f);
			const float fill_w = std::max(2.0f, std::round((bar_bg.width - 2.0f) * ratio));
			list.draw_rect(labrador::RectangleF(bar_bg.x + 1.0f, bar_bg.y + 1.0f, fill_w,
												bar_bg.height - 2.0f),
						   completed ? pal.success : pal.accent);
		}
		const std::string prog_text =
			std::to_string(shown_progress) + " / " + std::to_string(target);
		const labrador::RectangleF prog_rect(card.x + 192.0f, card.y + 40.0f, 62.0f, 14.0f);
		const labrador::FontHandle prog_font =
			pick_accessible_font(resources, small_font, prog_text, prog_rect.width - 2.0f,
								 prog_rect.height - 1.0f, cam_scale);
		draw_centered_text(list, resources, prog_font, prog_rect, prog_text,
						   completed ? pal.success : (unlocked ? pal.text : pal.text_muted));

		// Row 4: Selectable branch choice buttons OR rewards summary line.
		if (choice_ready)
		{
			const std::size_t cn = quest.choices.size();
			const std::size_t focused_ci =
				(selected && cn > 0u) ? std::min(this->choice_focus_, cn - 1u) : 0u;
			for (std::size_t ci = 0; ci < cn; ++ci)
			{
				const labrador::RectangleF cbtn = mission_choice_rect(card, ci, cn);
				const std::string& clbl = quest.choices[ci].label;
				const labrador::FontHandle cfont = pick_accessible_font(
					resources, small_font, clbl, cbtn.width - 8.0f, cbtn.height - 2.0f, cam_scale);
				draw_button(list, resources, cfont, cbtn,
							truncate_text(resources, cfont, clbl, cbtn.width - 8.0f, cam_scale),
							pal, true, selected && ci == focused_ci,
							selected ? (ci == focused_ci) : (ci == 0u));
				if (selected && ci == focused_ci &&
					this->session_->last_ui_input().show_focus_ring())
				{
					draw_focus_ring(list, cbtn, pal, focus_pulse);
				}
			}
		}
		else
		{
			const std::string rewards = format_quest_rewards(quest, pack);
			const labrador::FontHandle rewards_font =
				pick_accessible_font(resources, small_font, rewards, 244.0f, 18.0f, cam_scale);
			draw_ui_text(list, rewards_font,
						 truncate_text(resources, rewards_font, rewards, 244.0f, cam_scale),
						 labrador::Vector2F(card.x + 10.0f, card.y + 60.0f),
						 completed ? pal.success : (unlocked ? pal.accent : pal.text_muted));
		}

		if (selected && !choice_ready && this->session_->last_ui_input().show_focus_ring())
		{
			draw_focus_ring(list, card, pal, focus_pulse);
		}
	}

	// Summary card anchored cleanly at the streak meter slot.
	const labrador::RectangleF summary_panel = offset_rect_y(streak_meter_rect, eh);
	draw_panel(list, summary_panel, pal.border, pal.panel, 1.5f);
	const std::string completed_summary =
		"COMPLETED: " + std::to_string(done_quests) + " / " + std::to_string(total_quests);
	const labrador::RectangleF summary_top(summary_panel.x + 8.0f, summary_panel.y + 4.0f,
										   summary_panel.width - 16.0f, 16.0f);
	const labrador::FontHandle summary_top_font = pick_accessible_font(
		resources, small_font, completed_summary, summary_top.width - 4.0f, 15.0f, cam_scale);
	draw_centered_text(list, resources, summary_top_font, summary_top,
					   truncate_text(resources, summary_top_font, completed_summary,
									 summary_top.width - 4.0f, cam_scale),
					   done_quests == total_quests ? pal.success : pal.text);
	const std::string_view summary_note = "Missions auto-complete & grant rewards after duels";
	const labrador::RectangleF summary_bot(summary_panel.x + 8.0f, summary_panel.y + 20.0f,
										   summary_panel.width - 16.0f, 16.0f);
	const labrador::FontHandle summary_bot_font = pick_accessible_font(
		resources, small_font, summary_note, summary_bot.width - 4.0f, 15.0f, cam_scale);
	draw_centered_text(list, resources, summary_bot_font, summary_bot,
					   truncate_text(resources, summary_bot_font, summary_note,
									 summary_bot.width - 4.0f, cam_scale),
					   pal.text_muted);
}

void BountyBoardState::draw(labrador::Renderer& renderer) const
{
	renderer.set_view_count(1);
	labrador::DrawList list = renderer.view(0);
	if (!list.valid())
	{
		return;
	}

	const labrador::RenderResources& resources = *this->session_->app->render_resources();
	const PaletteColours pal = this->session_->effective_palette();
	const world::PackData& pack = this->session_->pack;
	const world::CampaignSave& save = this->session_->save;
	const labrador::FontHandle title_font = this->session_->title_font;
	const labrador::FontHandle mono_font = this->session_->mono_font;
	const labrador::FontHandle small_font = this->session_->small_font;
	const float eh = std::max(0.0f, this->view_height_ - logical_height);

	list.set_viewport(this->viewport_);
	list.set_camera(this->camera_);
	list.set_filter(labrador::TextureFilter::point);
	const float cam_scale = list.camera().scale;
	list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_), pal.bg);

	// Header panel.
	draw_panel(list, header_rect, pal.accent, pal.panel, 2.0f);
	draw_foil_shimmer(list, header_rect, this->anim_time_, save.reduce_motion);
	draw_centered_text(
		list, resources, title_font, labrador::RectangleF(14.0f, 8.0f, 260.0f, 22.0f),
		this->tab_ == BoardTab::bounties ? "CLUB BOUNTIES" : "SIDE-MISSIONS", pal.accent);
	const std::string sub =
		this->tab_ == BoardTab::bounties
			? ("LIFETIME COMPLETED: " + std::to_string(std::max(0, save.bounties_completed)))
			: ("BADGES EARNED: " + std::to_string(world::earned_regular_badge_count(save, pack)));
	const labrador::RectangleF sub_rect(16.0f, 31.0f, 256.0f, 15.0f);
	const labrador::FontHandle sub_font = pick_accessible_font(
		resources, small_font, sub, sub_rect.width - 4.0f, sub_rect.height - 1.0f, cam_scale);
	draw_centered_text(list, resources, sub_font, sub_rect,
					   truncate_text(resources, sub_font, sub, sub_rect.width - 4.0f, cam_scale),
					   save.bounties_completed > 0 ? pal.success : pal.text_muted);

	// Tab bar: BOUNTIES | MISSIONS.
	const int claimable_count = world::claimable_bounty_count(save.active_bounties);
	const std::string bnt_tab_label =
		claimable_count > 0 ? ("BOUNTIES (" + std::to_string(claimable_count) + "!)") : "BOUNTIES";
	const int total_quests = total_reachable_quest_count(pack);
	const int done_quests = std::min(completed_quest_count(save, pack), total_quests);
	const std::string mis_tab_label = total_quests > 0
										  ? ("MISSIONS (" + std::to_string(done_quests) + "/" +
											 std::to_string(total_quests) + ")")
										  : "MISSIONS";
	draw_button(list, resources, small_font, tab_bounties_btn, bnt_tab_label, pal, true,
				this->tab_ == BoardTab::bounties,
				claimable_count > 0 && this->tab_ != BoardTab::bounties);
	draw_button(list, resources, small_font, tab_missions_btn, mis_tab_label, pal, true,
				this->tab_ == BoardTab::missions, false);

	if (this->tab_ == BoardTab::bounties)
	{
		this->draw_bounties_tab(list, resources, pal, eh);
	}
	else
	{
		this->draw_missions_tab(list, resources, pal, eh);
	}

	// Optional toast feedback or compact key hint anchored to adaptive bottom.
	if (this->toast_timer_ > 0.0f && !this->toast_text_.empty())
	{
		const labrador::RectangleF toast = offset_rect_y(toast_rect, eh);
		const labrador::Colour toast_col = this->toast_is_success_ ? pal.success : pal.accent;
		const labrador::FontHandle toast_font =
			pick_accessible_font(resources, small_font, this->toast_text_, toast.width - 12.0f,
								 toast.height - 6.0f, cam_scale);
		draw_panel(list, toast, toast_col, pal.bg, 1.5f);
		draw_centered_text(
			list, resources, toast_font, toast,
			truncate_text(resources, toast_font, this->toast_text_, toast.width - 12.0f, cam_scale),
			toast_col);
	}
	else
	{
		const std::string_view hint_text =
			(this->tab_ == BoardTab::missions)
				? "ENTER: INFO  L/R: PAGE  ESC: BACK"
				: (claimable_count > 0 ? "ENTER: CLAIM  C: CLAIM ALL  TAB: MISSIONS"
									   : "TAB: MISSIONS  R: REROLL  ESC: BACK");
		const labrador::RectangleF hint = offset_rect_y(hint_rect, eh);
		const labrador::FontHandle hint_font = pick_accessible_font(
			resources, small_font, hint_text, hint.width - 4.0f, hint.height - 1.0f, cam_scale);
		draw_centered_text(
			list, resources, hint_font, hint,
			truncate_text(resources, hint_font, hint_text, hint.width - 4.0f, cam_scale),
			pal.text_muted);
	}

	draw_button(list, resources, mono_font, offset_rect_y(back_btn, eh), "BACK", pal);
	this->session_->draw_status_banner(list, resources, this->view_height_);
}
} // namespace manaclub::game
