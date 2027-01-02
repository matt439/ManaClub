#include "game/states/title_state.h"

#include "engine/core/state_context.h"
#include "engine/input/keyboard.h"
#include "engine/math/rectanglef.h"
#include "engine/render/render_resources.h"
#include "game/states/club_overworld_state.h"
#include "game/states/duel_state.h"
#include "game/states/limited_state.h"
#include "game/states/pack_select_state.h"
#include "game/states/settings_state.h"
#include "game/states/starter_picker_state.h"
#include "game/states/tournament_state.h"
#include "game/states/victory_state.h"
#include "world/campaign.h"
#include "world/pack.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace manaclub::game
{
	namespace
	{
		const labrador::RectangleF pack_switch_btn(24.0f, 102.0f, 240.0f, 24.0f);

		const labrador::RectangleF resume_btn(24.0f, 246.0f, 170.0f, 38.0f);
		const labrador::RectangleF resume_discard_btn(198.0f, 246.0f, 66.0f, 38.0f);

		const labrador::RectangleF continue_btn(24.0f, 290.0f, 240.0f, 34.0f);
		const labrador::RectangleF new_game_btn(24.0f, 329.0f, 240.0f, 34.0f);
		const labrador::RectangleF tutorial_btn(24.0f, 368.0f, 240.0f, 34.0f);
		const labrador::RectangleF settings_btn(24.0f, 407.0f, 240.0f, 34.0f);
		const labrador::RectangleF quit_btn(24.0f, 446.0f, 240.0f, 34.0f);

		const labrador::RectangleF modal_panel(20.0f, 166.0f, 248.0f, 174.0f);
		const labrador::RectangleF modal_start_btn(32.0f, 286.0f, 108.0f, 40.0f);
		const labrador::RectangleF modal_cancel_btn(148.0f, 286.0f, 108.0f, 40.0f);

		const labrador::RectangleF academy_modal_panel(12.0f, 18.0f, 264.0f, 476.0f);
		const labrador::RectangleF academy_progress_bar(24.0f, 63.0f, 240.0f, 6.0f);
		const labrador::RectangleF academy_practice_btn(22.0f, 444.0f, 120.0f, 38.0f);
		const labrador::RectangleF academy_close_btn(146.0f, 444.0f, 120.0f, 38.0f);

		labrador::RectangleF academy_row_rect(std::size_t index, float mid_eh) noexcept
		{
			constexpr float row_x = 22.0f;
			constexpr float row_w = 244.0f;
			constexpr float row_h = 56.0f;
			constexpr float row_gap = 5.0f;
			constexpr float start_y = 75.0f;
			return labrador::RectangleF(
				row_x,
				start_y + mid_eh + static_cast<float>(index) * (row_h + row_gap),
				row_w,
				row_h);
		}

		void draw_pixel_checkmark(
			labrador::DrawList& list,
			const labrador::Vector2F& origin,
			const labrador::Colour& colour)
		{
			const float x = std::floor(origin.x);
			const float y = std::floor(origin.y);
			list.draw_rect(labrador::RectangleF(x + 0.0f, y + 3.0f, 1.0f, 2.0f), colour);
			list.draw_rect(labrador::RectangleF(x + 1.0f, y + 4.0f, 1.0f, 2.0f), colour);
			list.draw_rect(labrador::RectangleF(x + 2.0f, y + 4.0f, 1.0f, 2.0f), colour);
			list.draw_rect(labrador::RectangleF(x + 3.0f, y + 3.0f, 1.0f, 2.0f), colour);
			list.draw_rect(labrador::RectangleF(x + 4.0f, y + 2.0f, 1.0f, 2.0f), colour);
			list.draw_rect(labrador::RectangleF(x + 5.0f, y + 1.0f, 1.0f, 2.0f), colour);
			list.draw_rect(labrador::RectangleF(x + 6.0f, y + 0.0f, 1.0f, 2.0f), colour);
		}

		void draw_goal_badge_glyph(
			labrador::DrawList& list,
			rules::PuzzleGoal goal,
			const labrador::Vector2F& origin,
			const labrador::Colour& colour)
		{
			const float x = std::floor(origin.x);
			const float y = std::floor(origin.y);
			if (goal == rules::PuzzleGoal::survive)
			{
				// Compact 5x5 pixel shield glyph.
				list.draw_rect(labrador::RectangleF(x + 0.0f, y + 0.0f, 5.0f, 3.0f), colour);
				list.draw_rect(labrador::RectangleF(x + 1.0f, y + 3.0f, 3.0f, 1.0f), colour);
				list.draw_rect(labrador::RectangleF(x + 2.0f, y + 4.0f, 1.0f, 1.0f), colour);
			}
			else
			{
				// Compact 5x5 pixel crosshair/diamond glyph.
				list.draw_rect(labrador::RectangleF(x + 2.0f, y + 0.0f, 1.0f, 5.0f), colour);
				list.draw_rect(labrador::RectangleF(x + 0.0f, y + 2.0f, 5.0f, 1.0f), colour);
				list.draw_rect(labrador::RectangleF(x + 1.0f, y + 1.0f, 3.0f, 3.0f), colour);
			}
		}

		std::string describe_title_focus_item(
			const GameSession& session,
			bool has_resume,
			std::size_t focus_index)
		{
			// Mirrors build_title_focus_items order so ARIA always matches visuals.
			std::vector<std::string> labels;
			labels.reserve(8);
			labels.push_back("Packs: " + session.pack.display_name);
			if (has_resume)
			{
				labels.emplace_back("Resume saved session");
				labels.emplace_back("Discard saved session");
			}
			if (session.has_existing_save)
			{
				labels.emplace_back("Continue campaign");
			}
			labels.emplace_back("New game");
			labels.emplace_back("Tutorial and Duel Academy");
			labels.emplace_back("Settings");
			labels.emplace_back("Quit");
			if (labels.empty())
			{
				return {};
			}
			return labels[std::min(focus_index, labels.size() - 1)];
		}

		enum class TitleFocusItem : std::uint8_t
		{
			pack_switch,
			resume,
			resume_discard,
			cont,
			new_game,
			tutorial,
			settings,
			quit,
		};

		std::vector<TitleFocusItem> build_title_focus_items(
			bool has_resume,
			bool has_save)
		{
			std::vector<TitleFocusItem> items;
			items.reserve(8);
			items.push_back(TitleFocusItem::pack_switch);
			if (has_resume)
			{
				items.push_back(TitleFocusItem::resume);
				items.push_back(TitleFocusItem::resume_discard);
			}
			if (has_save)
			{
				items.push_back(TitleFocusItem::cont);
			}
			items.push_back(TitleFocusItem::new_game);
			items.push_back(TitleFocusItem::tutorial);
			items.push_back(TitleFocusItem::settings);
			items.push_back(TitleFocusItem::quit);
			return items;
		}

		rules::ModifierFlags merge_cup_modifiers(
			rules::ModifierFlags flags,
			rules::DuelModifier legacy_mod,
			rules::ModifierFlags locked = {}) noexcept
		{
			rules::ModifierFlags merged = flags;
			merged.add(legacy_mod);
			merged.bits |= locked.bits;
			return merged;
		}

		void draw_crest_diamond(
			labrador::DrawList& list,
			const labrador::Vector2F& center,
			float half_w,
			float half_h,
			const labrador::Colour& border,
			const labrador::Colour& fill)
		{
			const std::array<labrador::Vector2F, 4> outer = {{
				labrador::Vector2F(center.x, center.y - half_h - 1.5f),
				labrador::Vector2F(center.x + half_w + 1.5f, center.y),
				labrador::Vector2F(center.x, center.y + half_h + 1.5f),
				labrador::Vector2F(center.x - half_w - 1.5f, center.y),
			}};
			list.draw_polygon(outer, border);

			const std::array<labrador::Vector2F, 4> inner = {{
				labrador::Vector2F(center.x, center.y - half_h),
				labrador::Vector2F(center.x + half_w, center.y),
				labrador::Vector2F(center.x, center.y + half_h),
				labrador::Vector2F(center.x - half_w, center.y),
			}};
			list.draw_polygon(inner, fill);
		}
	}

	TitleState::TitleState(labrador::Application* app, bool enable_saves)
		: app_(app)
		, enable_saves_(enable_saves)
		, session_(std::make_shared<GameSession>())
		, allow_auto_resume_(enable_saves)
	{
		if (this->app_ == nullptr)
		{
			throw std::invalid_argument("TitleState requires a non-null Application.");
		}
	}

	TitleState::TitleState(std::shared_ptr<GameSession> session)
		: app_(session != nullptr ? session->app : nullptr)
		, enable_saves_(session != nullptr ? session->enable_saves : true)
		, session_(std::move(session))
		, allow_auto_resume_(false)
	{
		if (this->session_ == nullptr)
		{
			throw std::invalid_argument("TitleState requires a non-null GameSession.");
		}
	}

	void TitleState::init()
	{
		if (!this->session_->initialized)
		{
			this->session_->init(this->app_, this->enable_saves_);
		}
		if (this->app_ == nullptr)
		{
			this->app_ = this->session_->app;
		}
		this->confirm_overwrite_ = false;
		this->modal_focus_ = 1;
		this->confirm_discard_resume_ = false;
		this->discard_modal_focus_ = 1;
		this->academy_picker_open_ = false;
		this->academy_focus_ = 0;
		this->academy_lessons_.clear();
		this->pending_limited_return_.reset();
		this->pending_tournament_return_.reset();
		this->pending_victory_screen_ = false;
		this->last_resume_error_.clear();
		this->seen_reload_generation_ = this->session_->reload_generation();
		this->focus_index_ = 0;
		this->toast_text_.clear();
		this->toast_timer_ = 0.0f;
		this->session_->stop_rumble();
		this->session_->audio.request_bgm(BgmTrack::club);
		this->refresh_view();
		this->refresh_resume_state();
		this->surface_session_warning();
		// Default focus to primary action (Resume > Continue > New Game).
		const auto items = build_title_focus_items(
			this->resume_snapshot_.has_value(),
			this->session_->has_existing_save);
		for (std::size_t i = 0; i < items.size(); ++i)
		{
			if (items[i] == TitleFocusItem::resume ||
				items[i] == TitleFocusItem::cont ||
				items[i] == TitleFocusItem::new_game)
			{
				this->focus_index_ = i;
				break;
			}
		}

		// Honor auto_resume_on_launch once on initial application launch only;
		// returning to TitleState later via TitleState(session) or on_resume() never loops.
		if (this->allow_auto_resume_)
		{
			this->allow_auto_resume_ = false;
			if (this->session_->enable_saves &&
				this->session_->save.auto_resume_on_launch &&
				this->resume_snapshot_.has_value())
			{
				try
				{
					this->resume_saved_session();
					return;
				}
				catch (const std::exception& err)
				{
					this->show_toast(
						std::string("Auto-resume failed: ") + err.what(), 3.2f);
				}
			}
		}
		this->session_->announce_accessibility(
			"ManaClub title screen. Pack: " + this->session_->pack.display_name +
			". Focus: " +
			describe_title_focus_item(
				*this->session_, this->resume_snapshot_.has_value(), this->focus_index_),
			false);
	}

	void TitleState::on_activated()
	{
		if (this->session_ != nullptr)
		{
			this->session_->set_focus_muted(false);
		}
	}

	void TitleState::on_deactivated()
	{
		if (this->session_ != nullptr)
		{
			this->session_->set_focus_muted(true);
		}
	}

	void TitleState::on_resume()
	{
		this->confirm_overwrite_ = false;
		this->confirm_discard_resume_ = false;
		this->seen_reload_generation_ = this->session_->reload_generation();
		this->session_->stop_rumble();
		if (this->pending_victory_screen_)
		{
			this->pending_victory_screen_ = false;
			if (!this->session_->victory_shown_this_session)
			{
				this->session_->victory_shown_this_session = true;
				this->academy_picker_open_ = false;
				this->context()->push(std::make_unique<VictoryState>(this->session_));
				return;
			}
		}
		if (this->pending_limited_return_.has_value())
		{
			world::LimitedRunState run = std::move(*this->pending_limited_return_);
			this->pending_limited_return_.reset();
			this->context()->push(
				std::make_unique<LimitedState>(this->session_, std::move(run)));
			return;
		}
		if (this->pending_tournament_return_.has_value())
		{
			PendingTournamentReturn ret = std::move(*this->pending_tournament_return_);
			this->pending_tournament_return_.reset();
			const rules::ModifierFlags effective_mods = merge_cup_modifiers(
				ret.cup_modifiers, ret.cup_modifier, ret.bracket.locked_modifiers);
			if (this->session_->enable_saves && !ret.bracket.finished)
			{
				try
				{
					ResumeSnapshot next_snap;
					next_snap.schema_version = current_resume_schema_version;
					next_snap.pack_id = this->session_->pack.id;
					next_snap.tournament = ret.bracket;
					next_snap.cup_modifier = ret.cup_modifier;
					next_snap.cup_modifiers = effective_mods;
					this->session_->model.save_resume(next_snap);
				}
				catch (const std::exception&)
				{
				}
			}
			this->context()->push(
				std::make_unique<TournamentState>(
					this->session_, std::move(ret.bracket), ret.cup_modifier, effective_mods));
			return;
		}
		this->session_->audio.request_bgm(BgmTrack::club);
		this->refresh_view();
		this->refresh_resume_state();
		this->surface_session_warning();
		if (this->academy_picker_open_)
		{
			this->refresh_academy_lessons();
			const std::size_t lesson_count = this->academy_lessons_.size();
			if (this->academy_focus_ < lesson_count &&
				world::is_lesson_completed(
					this->session_->save, this->academy_lessons_[this->academy_focus_].lesson_id))
			{
				for (std::size_t i = 0; i < lesson_count; ++i)
				{
					if (!world::is_lesson_completed(
						this->session_->save, this->academy_lessons_[i].lesson_id))
					{
						this->academy_focus_ = i;
						break;
					}
				}
			}
			const int done = this->count_completed_lessons();
			const int total = static_cast<int>(this->academy_lessons_.size());
			const std::string prefix = (this->toast_timer_ > 0.0f && !this->toast_text_.empty())
				? (this->toast_text_ + " ")
				: std::string{};
			this->session_->announce_accessibility(
				prefix + "Duel Academy. " + std::to_string(done) + " of " +
				std::to_string(total) + " lessons complete.",
				false);
		}
		else
		{
			const auto items = build_title_focus_items(
				this->resume_snapshot_.has_value(),
				this->session_->has_existing_save);
			if (this->focus_index_ >= items.size())
			{
				this->focus_index_ = items.empty() ? 0 : items.size() - 1;
			}
			const std::string prefix = (this->toast_timer_ > 0.0f && !this->toast_text_.empty())
				? (this->toast_text_ + " ")
				: std::string{};
			this->session_->announce_accessibility(
				prefix + "ManaClub title screen. Pack: " + this->session_->pack.display_name +
				". Focus: " +
				describe_title_focus_item(
					*this->session_, this->resume_snapshot_.has_value(), this->focus_index_),
				false);
		}
	}

	void TitleState::surface_session_warning()
	{
		const std::string warning = this->session_->take_warning();
		if (!warning.empty())
		{
			this->show_toast(warning, 3.6f);
		}
	}

	void TitleState::show_toast(const std::string& text, float duration)
	{
		this->toast_text_ = text;
		this->toast_timer_ = duration;
	}

	void TitleState::refresh_resume_state()
	{
		this->resume_snapshot_.reset();
		if (!this->session_->enable_saves)
		{
			this->session_->has_resume_snapshot = false;
			this->last_resume_error_.clear();
			return;
		}
		try
		{
			if (!resume_snapshot_exists(this->session_->pack.id))
			{
				this->session_->has_resume_snapshot = false;
				this->last_resume_error_.clear();
				return;
			}
			std::string error;
			std::optional<ResumeSnapshot> loaded =
				this->session_->model.load_resume(&error);
			if (loaded.has_value())
			{
				this->resume_snapshot_ = std::move(loaded);
				this->last_resume_error_.clear();
				if (!error.empty() &&
					this->session_->last_warning().find(error) == std::string::npos)
				{
					this->session_->model.append_warning(error);
				}
				return;
			}
			// Preserve unreadable/incompatible resume files rather than deleting both
			// primary and .bak, and surface the underlying diagnostic verbatim.
			this->session_->has_resume_snapshot = false;
			if (!error.empty())
			{
				const std::string msg = (error.find("(v1)") != std::string::npos)
					? error
					: ("Resume load failed: " + error);
				const std::string error_key = this->session_->pack.id + "\n" + msg;
				if (this->last_resume_error_ != error_key)
				{
					this->last_resume_error_ = error_key;
					if (this->session_->last_warning().find(msg) == std::string::npos &&
						this->session_->last_warning().find(error) == std::string::npos)
					{
						this->session_->model.append_warning(msg);
					}
				}
			}
		}
		catch (const std::exception& err)
		{
			this->resume_snapshot_.reset();
			this->session_->has_resume_snapshot = false;
			const std::string err_text = err.what();
			const std::string msg = "Resume check failed: " + err_text;
			const std::string error_key = this->session_->pack.id + "\n" + msg;
			if (this->last_resume_error_ != error_key)
			{
				this->last_resume_error_ = error_key;
				if (this->session_->last_warning().find(msg) == std::string::npos &&
					(err_text.empty() ||
						this->session_->last_warning().find(err_text) == std::string::npos))
				{
					this->session_->model.append_warning(msg);
				}
			}
		}
	}

	void TitleState::resume_saved_session()
	{
		if (!this->resume_snapshot_.has_value())
		{
			return;
		}
		ResumeSnapshot snap = *this->resume_snapshot_;
		this->resume_snapshot_.reset();
		this->session_->has_resume_snapshot = false;
		this->confirm_overwrite_ = false;
		this->confirm_discard_resume_ = false;
		this->pending_limited_return_.reset();
		this->pending_tournament_return_.reset();
		this->pending_victory_screen_ = false;

		if (snap.duel_context.has_value() && snap.match_state.has_value())
		{
			const DuelResumeKind kind = snap.duel_context->kind;
			const std::string club_id = snap.duel_context->club_id;
			const std::string npc_id = snap.duel_context->npc.id;
			const int npc_reward = snap.duel_context->npc.reward_currency;
			const bool rematch_mode = snap.duel_context->rematch_mode;
			const bool is_title_defense = snap.duel_context->is_title_defense;
			const std::optional<world::LimitedRunState> limited_run = snap.limited_run;
			const std::optional<world::TournamentBracket> tournament = snap.tournament;
			const rules::DuelModifier cup_modifier = snap.cup_modifier;
			const rules::ModifierFlags cup_modifiers = snap.cup_modifiers;

			auto duel = DuelState::create_resumed(
				this->session_,
				std::move(snap),
				DuelState::MatchCompleteCallback{});
			duel->set_match_complete_with_telemetry_callback(
				[this, kind, club_id, npc_id, npc_reward, rematch_mode, is_title_defense,
					limited_run, tournament, cup_modifier, cup_modifiers](
						int outcome,
						const world::DuelTelemetry& tel) -> world::DuelRewardSummary
				{
					if (kind == DuelResumeKind::campaign && is_title_defense)
					{
						const world::DuelRewardSummary reward =
							world::apply_title_defense_result(
								this->session_->save,
								this->session_->pack,
								outcome,
								tel);
						const std::vector<std::string> newly_unlocked =
							world::refresh_unlocked_secret_npcs(
								this->session_->save, this->session_->pack);
						this->session_->persist_save();
						if (outcome > 0)
						{
							const std::string msg = !newly_unlocked.empty()
								? "Crown defended! Secret challenger appeared!"
								: (reward.bonus_booster_id.has_value()
									? "Crown defended! Bonus pack awarded!"
									: "Crown defended!");
							this->show_toast(msg, 3.0f);
						}
						return reward;
					}
					const bool is_rival =
						kind == DuelResumeKind::campaign &&
						world::find_rival_arc(this->session_->pack, npc_id) != nullptr;
					if (kind == DuelResumeKind::campaign && (!club_id.empty() || is_rival))
					{
						const world::DuelRewardSummary reward = is_rival
							? world::apply_rival_duel_result(
								this->session_->save,
								this->session_->pack,
								npc_id,
								outcome,
								tel)
							: world::apply_duel_result(
								this->session_->save,
								this->session_->pack,
								club_id,
								npc_id,
								outcome,
								rematch_mode,
								tel);
						const std::vector<std::string> newly_unlocked =
							world::refresh_unlocked_secret_npcs(
								this->session_->save, this->session_->pack);
						this->session_->persist_save();
						if (reward.champion_defeated_now &&
							!this->session_->victory_shown_this_session)
						{
							this->pending_victory_screen_ = true;
						}
						else if (!newly_unlocked.empty())
						{
							this->show_toast(
								newly_unlocked.size() == 1
									? "Secret challenger appeared!"
									: (std::to_string(newly_unlocked.size()) + " secret challengers appeared!"),
								3.0f);
						}
						return reward;
					}
					if (kind == DuelResumeKind::tournament && tournament.has_value())
					{
						world::TournamentBracket bracket = *tournament;
						const bool is_legacy =
							bracket.format == world::TournamentFormat::legacy_4;
						const rules::ModifierFlags effective_mods = merge_cup_modifiers(
							cup_modifiers, cup_modifier, bracket.locked_modifiers);
						const world::TournamentRoundSummary res =
							world::apply_tournament_round_result(
								this->session_->save,
								this->session_->pack,
								bracket,
								outcome,
								tel);
						// Non-legacy formats already increment modifier_cups_won inside
						// world::apply_tournament_round_result() when !bracket.locked_modifiers.empty().
						if (is_legacy && res.tournament_won_now && !effective_mods.empty())
						{
							this->session_->save.modifier_cups_won += 1;
						}
						this->session_->persist_save();
						if (this->session_->enable_saves)
						{
							try
							{
								if (!bracket.finished)
								{
									ResumeSnapshot next_snap;
									next_snap.schema_version = current_resume_schema_version;
									next_snap.pack_id = this->session_->pack.id;
									next_snap.tournament = bracket;
									next_snap.cup_modifier = cup_modifier;
									next_snap.cup_modifiers = effective_mods;
									this->session_->model.save_resume(next_snap);
								}
								else
								{
									this->session_->model.clear_resume();
								}
							}
							catch (const std::exception&)
							{
							}
						}
						if (res.tournament_won_now)
						{
							this->session_->audio.play_sfx(SfxId::trophy_fanfare);
							this->show_toast(
								(!effective_mods.empty()
									? "MOD CUP CHAMP! +"
									: "CUP CHAMPION! +") + std::to_string(res.currency_earned),
								3.0f);
						}
						else if (!bracket.finished)
						{
							this->pending_tournament_return_ =
								PendingTournamentReturn{ bracket, cup_modifier, effective_mods };
						}
						else if (outcome < 0)
						{
							this->show_toast("Eliminated! Start a new cup.", 2.2f);
						}
						world::DuelRewardSummary reward;
						reward.currency_earned = res.currency_earned;
						reward.bonus_booster_id = res.bonus_booster_id;
						return reward;
					}
					if (kind == DuelResumeKind::limited && limited_run.has_value())
					{
						world::LimitedRunState run = *limited_run;
						const world::LimitedRoundSummary res =
							world::apply_limited_round_result(
								this->session_->save,
								this->session_->pack,
								run,
								outcome,
								tel);
						this->session_->persist_save();
						if (this->session_->enable_saves)
						{
							try
							{
								if (!res.run_finished)
								{
									ResumeSnapshot next_snap;
									next_snap.schema_version = current_resume_schema_version;
									next_snap.pack_id = this->session_->pack.id;
									next_snap.limited_run = run;
									this->session_->model.save_resume(next_snap);
								}
								else
								{
									this->session_->model.clear_resume();
								}
							}
							catch (const std::exception&)
							{
							}
						}
						if (!res.run_finished)
						{
							this->pending_limited_return_ = run;
						}
						else if (res.run_won_now)
						{
							this->session_->audio.play_sfx(SfxId::trophy_fanfare);
							this->show_toast(
								"3-0 TROPHY! +" + std::to_string(res.currency_earned),
								3.0f);
						}
						else
						{
							this->show_toast(
								"Run done (" + std::to_string(run.wins) + "-" +
								std::to_string(run.losses) + ")",
								2.4f);
						}
						world::DuelRewardSummary reward;
						reward.currency_earned = res.currency_earned;
						reward.bonus_booster_id = res.bonus_booster_id;
						return reward;
					}

					world::DuelRewardSummary reward;
					this->session_->save.total_damage_dealt += std::max(0, tel.damage_dealt);
					this->session_->save.total_spells_cast += std::max(0, tel.spells_cast);
					this->session_->save.total_creatures_summoned += std::max(0, tel.creatures_summoned);
					if (outcome > 0)
					{
						this->session_->save.wins += 1;
						this->session_->save.current_win_streak += 1;
						this->session_->save.best_win_streak = std::max(
							this->session_->save.best_win_streak,
							this->session_->save.current_win_streak);
						reward.currency_earned = std::max(0, npc_reward);
						this->session_->save.currency += reward.currency_earned;
					}
					else if (outcome < 0)
					{
						this->session_->save.losses += 1;
						this->session_->save.current_win_streak = 0;
					}
					else
					{
						this->session_->save.draws += 1;
					}
					this->session_->persist_save();
					return reward;
				});
			this->session_->stop_rumble();
			this->context()->push(std::move(duel));
			return;
		}

		if (snap.limited_run.has_value())
		{
			this->session_->stop_rumble();
			this->context()->push(
				std::make_unique<LimitedState>(this->session_, *snap.limited_run));
			return;
		}

		if (snap.tournament.has_value())
		{
			const rules::ModifierFlags effective_mods = merge_cup_modifiers(
				snap.cup_modifiers, snap.cup_modifier, snap.tournament->locked_modifiers);
			this->session_->stop_rumble();
			this->context()->push(
				std::make_unique<TournamentState>(
					this->session_, *snap.tournament, snap.cup_modifier, effective_mods));
		}
	}

	void TitleState::discard_saved_session()
	{
		try
		{
			this->session_->model.clear_resume();
		}
		catch (const std::exception& err)
		{
			this->confirm_discard_resume_ = false;
			const std::string msg = std::string("Discard failed: ") + err.what();
			this->show_toast(msg, 3.2f);
			const std::string focus_label = describe_title_focus_item(
				*this->session_, this->resume_snapshot_.has_value(), this->focus_index_);
			this->session_->announce_accessibility(
				focus_label.empty() ? msg : (msg + ". Focus: " + focus_label),
				true);
			return;
		}
		this->resume_snapshot_.reset();
		this->last_resume_error_.clear();
		this->confirm_discard_resume_ = false;
		this->pending_limited_return_.reset();
		this->pending_tournament_return_.reset();
		const auto items = build_title_focus_items(
			false, this->session_->has_existing_save);
		this->focus_index_ = 0;
		const TitleFocusItem target_item = this->session_->has_existing_save
			? TitleFocusItem::cont
			: TitleFocusItem::new_game;
		for (std::size_t i = 0; i < items.size(); ++i)
		{
			if (items[i] == target_item)
			{
				this->focus_index_ = i;
				break;
			}
		}
		const std::string msg = "Saved session discarded";
		this->show_toast(msg, 1.8f);
		const std::string focus_label = describe_title_focus_item(
			*this->session_, false, this->focus_index_);
		this->session_->announce_accessibility(
			focus_label.empty() ? msg : (msg + ". Focus: " + focus_label),
			false);
	}

	void TitleState::open_pack_select()
	{
		this->session_->stop_rumble();
		this->confirm_overwrite_ = false;
		this->confirm_discard_resume_ = false;
		this->academy_picker_open_ = false;
		this->context()->push(std::make_unique<PackSelectState>(
			this->session_,
			[this](bool /*pack_changed*/)
			{
				this->confirm_overwrite_ = false;
				this->confirm_discard_resume_ = false;
				this->academy_picker_open_ = false;
				this->academy_lessons_.clear();
				this->last_resume_error_.clear();
			}));
	}

	void TitleState::refresh_view()
	{
		if (this->app_ == nullptr && this->session_->app == nullptr)
		{
			return;
		}
		const PortraitView view = this->session_->portrait_view();
		this->viewport_ = view.viewport;
		this->camera_ = view.camera;
		this->view_height_ = view.logical_h;
	}

	void TitleState::open_overwrite_modal()
	{
		const labrador::RenderResources* resources = this->app_->render_resources();
		this->overwrite_message_ = wrap_utf8_text(
			*resources,
			route_accessible_font(this->session_->small_font),
			"Starting a new game replaces your saved campaign progress.",
			216.0f,
			this->camera_.scale);
		this->modal_focus_ = 1;
		this->confirm_discard_resume_ = false;
		this->academy_picker_open_ = false;
		this->confirm_overwrite_ = true;
		this->session_->announce_accessibility(
			"Overwrite save? Starting a new game replaces your saved campaign progress. Focus: Cancel.",
			true);
	}

	void TitleState::open_discard_resume_modal()
	{
		if (!this->resume_snapshot_.has_value())
		{
			return;
		}
		const ResumeSnapshot& snap = *this->resume_snapshot_;
		std::string text = "Discard your saved session? This cannot be undone.";
		if (snap.duel_context.has_value() && snap.match_state.has_value())
		{
			switch (snap.duel_context->kind)
			{
			case DuelResumeKind::tournament:
				text = "Discard saved cup duel and bracket?";
				break;
			case DuelResumeKind::limited:
				text = "Discard saved limited duel and run?";
				break;
			case DuelResumeKind::campaign:
				text = snap.duel_context->is_title_defense
					? "Discard your saved Title Defense duel?"
					: "Discard your saved in-progress duel?";
				break;
			}
		}
		else if (snap.tournament.has_value())
		{
			text = "Discard your saved cup bracket?";
		}
		else if (snap.limited_run.has_value())
		{
			text = "Discard your saved limited run?";
		}
		const labrador::RenderResources* resources = this->app_->render_resources();
		this->discard_resume_message_ = wrap_utf8_text(
			*resources, route_accessible_font(this->session_->small_font),
			text, 216.0f, this->camera_.scale);
		this->discard_modal_focus_ = 1;
		this->confirm_overwrite_ = false;
		this->academy_picker_open_ = false;
		this->confirm_discard_resume_ = true;
		this->session_->announce_accessibility(
			"Discard resume? " + text + " Focus: Cancel.",
			true);
	}

	void TitleState::refresh_academy_lessons()
	{
		this->academy_lessons_ = build_all_academy_lessons(this->session_->pack);
		const std::size_t total_items = this->academy_lessons_.size() + 2;
		if (total_items == 0)
		{
			this->academy_focus_ = 0;
		}
		else if (this->academy_focus_ >= total_items)
		{
			this->academy_focus_ = total_items - 1;
		}
	}

	int TitleState::count_completed_lessons() const noexcept
	{
		int done = 0;
		const auto& lessons = world::all_lessons();
		for (const world::LessonDef& lesson : lessons)
		{
			if (world::is_lesson_completed(this->session_->save, lesson.id))
			{
				++done;
			}
		}
		return done;
	}

	void TitleState::open_academy_picker()
	{
		this->session_->stop_rumble();
		this->confirm_overwrite_ = false;
		this->confirm_discard_resume_ = false;
		this->refresh_academy_lessons();
		this->academy_focus_ = 0;
		for (std::size_t i = 0; i < this->academy_lessons_.size(); ++i)
		{
			if (!world::is_lesson_completed(
				this->session_->save, this->academy_lessons_[i].lesson_id))
			{
				this->academy_focus_ = i;
				break;
			}
		}
		this->academy_picker_open_ = true;
		const int done = this->count_completed_lessons();
		const int total = static_cast<int>(this->academy_lessons_.size());
		std::string msg = "Duel Academy picker. " + std::to_string(done) + " of " +
			std::to_string(total) + " lessons complete.";
		if (this->academy_focus_ < this->academy_lessons_.size())
		{
			const AcademyLessonPreset& preset = this->academy_lessons_[this->academy_focus_];
			msg += " Focus: Lesson " + std::to_string(this->academy_focus_ + 1) +
				", " + preset.title + ".";
		}
		this->session_->announce_accessibility(msg, false);
	}

	void TitleState::close_academy_picker()
	{
		this->academy_picker_open_ = false;
		this->announce_title_focus();
	}

	void TitleState::launch_academy_lesson(std::size_t index)
	{
		if (index >= this->academy_lessons_.size())
		{
			return;
		}
		const AcademyLessonPreset preset = this->academy_lessons_[index];
		const std::string lesson_id = preset.lesson_id;
		const std::string lesson_title = preset.title;
		this->session_->stop_rumble();
		this->confirm_overwrite_ = false;
		this->confirm_discard_resume_ = false;
		this->session_->announce_accessibility(
			"Starting lesson " + std::to_string(index + 1) + ": " + lesson_title,
			false);
		auto duel = DuelState::create_puzzle(
			this->session_,
			preset.puzzle_def,
			[this, lesson_id](int outcome, int /*action_count*/) -> world::DuelRewardSummary
			{
				world::DuelRewardSummary reward;
				if (outcome <= 0)
				{
					return reward;
				}
				const bool already_done =
					world::is_lesson_completed(this->session_->save, lesson_id);
				const int earned = world::mark_lesson_completed(
					this->session_->save, lesson_id);
				// Avoid creating a default campaign save (with starter deck #0 and
				// has_existing_save = true) before the player picks a starter deck.
				// SessionModel::start_new_game_with_starter() carries completed_lesson_ids
				// and lesson rewards over when the player starts their campaign.
				if (this->session_->has_existing_save)
				{
					this->session_->persist_save();
				}
				reward.currency_earned = earned;
				reward.first_npc_win = !already_done;
				if (!already_done && earned > 0)
				{
					this->show_toast(
						"Lesson done! +" + std::to_string(earned) + " " +
							this->session_->pack.currency_name,
						3.0f);
				}
				else if (!already_done)
				{
					this->show_toast("Lesson complete!", 2.6f);
				}
				else
				{
					this->show_toast("Lesson replayed!", 2.2f);
				}
				return reward;
			});
		this->context()->push(std::move(duel));
	}

	void TitleState::announce_title_focus() const
	{
		const std::string label = describe_title_focus_item(
			*this->session_, this->resume_snapshot_.has_value(), this->focus_index_);
		if (!label.empty())
		{
			this->session_->announce_accessibility(label, false);
		}
	}

	void TitleState::announce_academy_focus() const
	{
		const std::size_t lesson_count = this->academy_lessons_.size();
		if (this->academy_focus_ < lesson_count)
		{
			const AcademyLessonPreset& preset = this->academy_lessons_[this->academy_focus_];
			const bool done = world::is_lesson_completed(this->session_->save, preset.lesson_id);
			const std::string goal_str = (preset.goal == rules::PuzzleGoal::survive)
				? "Survive"
				: "Lethal";
			this->session_->announce_accessibility(
				"Lesson " + std::to_string(this->academy_focus_ + 1) + ": " +
				preset.title + ". " + goal_str + ". " +
				(done ? "Completed. " : "Not completed. ") +
				preset.focus_topic,
				false);
		}
		else if (this->academy_focus_ == lesson_count)
		{
			this->session_->announce_accessibility("Practice duel", false);
		}
		else
		{
			this->session_->announce_accessibility("Back to title screen", false);
		}
	}

	void TitleState::enter_starter_picker()
	{
		this->session_->stop_rumble();
		this->confirm_overwrite_ = false;
		this->confirm_discard_resume_ = false;
		this->academy_picker_open_ = false;
		this->context()->transition_to(std::make_unique<StarterPickerState>(this->session_, true));
	}

	void TitleState::enter_club_hall()
	{
		this->session_->stop_rumble();
		this->confirm_overwrite_ = false;
		this->confirm_discard_resume_ = false;
		this->academy_picker_open_ = false;
		this->context()->transition_to(std::make_unique<ClubOverworldState>(this->session_));
	}

	void TitleState::enter_tutorial()
	{
		this->session_->stop_rumble();
		this->confirm_overwrite_ = false;
		this->confirm_discard_resume_ = false;
		this->session_->announce_accessibility("Starting practice duel", false);
		this->context()->push(DuelState::create_tutorial(this->session_));
	}

	void TitleState::open_settings()
	{
		this->session_->stop_rumble();
		this->confirm_overwrite_ = false;
		this->confirm_discard_resume_ = false;
		this->academy_picker_open_ = false;
		this->context()->push(std::make_unique<SettingsState>(
			this->session_,
			this->session_->has_existing_save,
			[this]()
			{
				this->confirm_overwrite_ = false;
				this->confirm_discard_resume_ = false;
			}));
	}

	void TitleState::update(float dt)
	{
		this->session_->poll_audio(dt);
		if (this->session_->reload_generation() != this->seen_reload_generation_)
		{
			this->seen_reload_generation_ = this->session_->reload_generation();
			this->refresh_view();
			this->refresh_resume_state();
			this->surface_session_warning();
			if (this->academy_picker_open_)
			{
				this->refresh_academy_lessons();
			}
			if (this->confirm_discard_resume_ && !this->resume_snapshot_.has_value())
			{
				this->confirm_discard_resume_ = false;
			}
			if (this->confirm_overwrite_ && !this->session_->has_existing_save)
			{
				this->confirm_overwrite_ = false;
			}
		}
		this->anim_time_ += dt;
		if (this->toast_timer_ > 0.0f)
		{
			this->toast_timer_ = std::max(0.0f, this->toast_timer_ - dt);
		}

		const PointerSnapshot ptr = this->pointer_.update(
			dt, *this->app_->mouse(), *this->app_->touch(),
			this->camera_, this->viewport_);
		const bool tap_only = this->session_->save.tap_only_mode;
		const bool tap_released = effective_tap_released(ptr, tap_only);
		const labrador::Vector2F tap_pos = effective_tap_pos(ptr, tap_only);
		const bool pointer_active = ptr.pressed || ptr.held || ptr.released;
		const UiInputSnapshot ui = this->session_->poll_ui_input(dt, pointer_active);

		const bool has_resume = this->resume_snapshot_.has_value();
		const auto items = build_title_focus_items(
			has_resume, this->session_->has_existing_save);
		if (this->focus_index_ >= items.size())
		{
			this->focus_index_ = items.empty() ? 0 : items.size() - 1;
		}

		if (ui.is_pressed(UiNavAction::cancel))
		{
			if (this->confirm_overwrite_)
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->confirm_overwrite_ = false;
				this->announce_title_focus();
			}
			else if (this->confirm_discard_resume_)
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->confirm_discard_resume_ = false;
				this->announce_title_focus();
			}
			else if (this->academy_picker_open_)
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->close_academy_picker();
			}
			else
			{
				this->session_->stop_rumble();
				this->app_->quit();
			}
			return;
		}

		if (this->confirm_discard_resume_)
		{
			if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right) ||
				ui.is_pressed(UiNavAction::up) || ui.is_pressed(UiNavAction::down))
			{
				this->discard_modal_focus_ = 1 - this->discard_modal_focus_;
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.55f);
				this->session_->announce_accessibility(
					this->discard_modal_focus_ == 0 ? "Discard" : "Cancel", false);
				return;
			}
			if (ui.is_pressed(UiNavAction::confirm))
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				if (this->discard_modal_focus_ == 0)
				{
					this->discard_saved_session();
				}
				else
				{
					this->confirm_discard_resume_ = false;
					this->announce_title_focus();
				}
				return;
			}
			if (!tap_released)
			{
				return;
			}
			const float modal_eh = std::max(0.0f, this->view_height_ - logical_height);
			const float modal_mid_eh = std::floor(modal_eh * 0.4f);
			if (contains(offset_rect_y(modal_start_btn, modal_mid_eh), tap_pos))
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->discard_saved_session();
			}
			else if (contains(offset_rect_y(modal_cancel_btn, modal_mid_eh), tap_pos) ||
				!contains(offset_rect_y(modal_panel, modal_mid_eh), tap_pos))
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->confirm_discard_resume_ = false;
				this->announce_title_focus();
			}
			return;
		}

		if (this->confirm_overwrite_)
		{
			if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right) ||
				ui.is_pressed(UiNavAction::up) || ui.is_pressed(UiNavAction::down))
			{
				this->modal_focus_ = 1 - this->modal_focus_;
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.55f);
				this->session_->announce_accessibility(
					this->modal_focus_ == 0 ? "Start new game" : "Cancel", false);
				return;
			}
			if (ui.is_pressed(UiNavAction::confirm))
			{
				if (this->modal_focus_ == 0)
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->enter_starter_picker();
				}
				else
				{
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->confirm_overwrite_ = false;
					this->announce_title_focus();
				}
				return;
			}
			if (!tap_released)
			{
				return;
			}
			const float modal_eh = std::max(0.0f, this->view_height_ - logical_height);
			const float modal_mid_eh = std::floor(modal_eh * 0.4f);
			if (contains(offset_rect_y(modal_start_btn, modal_mid_eh), tap_pos))
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->enter_starter_picker();
			}
			else if (contains(offset_rect_y(modal_cancel_btn, modal_mid_eh), tap_pos) ||
				!contains(offset_rect_y(modal_panel, modal_mid_eh), tap_pos))
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->confirm_overwrite_ = false;
				this->announce_title_focus();
			}
			return;
		}

		if (this->academy_picker_open_)
		{
			const std::size_t lesson_count = this->academy_lessons_.size();
			const std::size_t total_items = lesson_count + 2;
			if (this->academy_focus_ >= total_items)
			{
				this->academy_focus_ = 0;
			}
			if (ui.is_pressed(UiNavAction::up))
			{
				this->academy_focus_ = (this->academy_focus_ + total_items - 1) % total_items;
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				this->announce_academy_focus();
				return;
			}
			if (ui.is_pressed(UiNavAction::down))
			{
				this->academy_focus_ = (this->academy_focus_ + 1) % total_items;
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				this->announce_academy_focus();
				return;
			}
			if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right))
			{
				if (this->academy_focus_ == lesson_count)
				{
					this->academy_focus_ = lesson_count + 1;
					this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
					this->announce_academy_focus();
					return;
				}
				if (this->academy_focus_ == lesson_count + 1)
				{
					this->academy_focus_ = lesson_count;
					this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
					this->announce_academy_focus();
					return;
				}
			}
			if (ui.is_pressed(UiNavAction::confirm) || ui.is_pressed(UiNavAction::start))
			{
				if (this->academy_focus_ < lesson_count)
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->launch_academy_lesson(this->academy_focus_);
				}
				else if (this->academy_focus_ == lesson_count)
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->enter_tutorial();
				}
				else
				{
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->close_academy_picker();
				}
				return;
			}
			if (!tap_released)
			{
				return;
			}
			const float eh = std::max(0.0f, this->view_height_ - logical_height);
			const float mid_eh = std::floor(eh * 0.4f);
			const labrador::RectangleF panel = offset_rect_y(academy_modal_panel, mid_eh);
			for (std::size_t i = 0; i < lesson_count; ++i)
			{
				if (contains(academy_row_rect(i, mid_eh), tap_pos))
				{
					this->academy_focus_ = i;
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->launch_academy_lesson(i);
					return;
				}
			}
			if (contains(offset_rect_y(academy_practice_btn, mid_eh), tap_pos))
			{
				this->academy_focus_ = lesson_count;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->enter_tutorial();
				return;
			}
			if (contains(offset_rect_y(academy_close_btn, mid_eh), tap_pos) ||
				!contains(panel, tap_pos))
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->close_academy_picker();
			}
			return;
		}

		if (ui.is_pressed(UiNavAction::up))
		{
			this->focus_index_ = (this->focus_index_ + items.size() - 1) % items.size();
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			this->announce_title_focus();
			return;
		}
		if (ui.is_pressed(UiNavAction::down))
		{
			this->focus_index_ = (this->focus_index_ + 1) % items.size();
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			this->announce_title_focus();
			return;
		}
		if ((ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right)) && !items.empty())
		{
			const TitleFocusItem cur = items[this->focus_index_];
			if (cur == TitleFocusItem::resume && this->focus_index_ + 1 < items.size())
			{
				this->focus_index_ += 1;
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				this->announce_title_focus();
				return;
			}
			if (cur == TitleFocusItem::resume_discard && this->focus_index_ > 0)
			{
				this->focus_index_ -= 1;
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				this->announce_title_focus();
				return;
			}
		}
		if ((ui.is_pressed(UiNavAction::confirm) || ui.is_pressed(UiNavAction::start)) && !items.empty())
		{
			switch (items[this->focus_index_])
			{
			case TitleFocusItem::pack_switch:
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->open_pack_select();
				return;
			case TitleFocusItem::resume:
				this->session_->stop_rumble();
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->resume_saved_session();
				return;
			case TitleFocusItem::resume_discard:
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->open_discard_resume_modal();
				return;
			case TitleFocusItem::cont:
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->enter_club_hall();
				return;
			case TitleFocusItem::new_game:
				this->session_->audio.play_sfx(SfxId::ui_tap);
				if (this->session_->has_existing_save)
				{
					this->open_overwrite_modal();
				}
				else
				{
					this->enter_starter_picker();
				}
				return;
			case TitleFocusItem::tutorial:
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->open_academy_picker();
				return;
			case TitleFocusItem::settings:
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->open_settings();
				return;
			case TitleFocusItem::quit:
				this->session_->stop_rumble();
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->app_->quit();
				return;
			}
		}

		if (!tap_released)
		{
			return;
		}

		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const float mid_eh = std::floor(eh * 0.4f);
		if (contains(pack_switch_btn, tap_pos))
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->open_pack_select();
			return;
		}
		if (this->resume_snapshot_.has_value())
		{
			if (contains(offset_rect_y(resume_btn, mid_eh), tap_pos))
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->resume_saved_session();
				return;
			}
			if (contains(offset_rect_y(resume_discard_btn, mid_eh), tap_pos))
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->open_discard_resume_modal();
				return;
			}
		}
		if (contains(offset_rect_y(continue_btn, eh), tap_pos) && this->session_->has_existing_save)
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->enter_club_hall();
			return;
		}
		if (contains(offset_rect_y(new_game_btn, eh), tap_pos))
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			if (this->session_->has_existing_save)
			{
				this->open_overwrite_modal();
			}
			else
			{
				this->enter_starter_picker();
			}
			return;
		}
		if (contains(offset_rect_y(tutorial_btn, eh), tap_pos))
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->open_academy_picker();
			return;
		}
		if (contains(offset_rect_y(settings_btn, eh), tap_pos))
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->open_settings();
			return;
		}
		if (contains(offset_rect_y(quit_btn, eh), tap_pos))
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->app_->quit();
		}
	}

	void TitleState::on_window_size_changed(int width, int height)
	{
		this->session_->on_window_size_changed(width, height);
		this->refresh_view();
	}

	void TitleState::draw(labrador::Renderer& renderer) const
	{
		renderer.set_view_count(1);
		labrador::DrawList list = renderer.view(0);
		if (!list.valid())
		{
			return;
		}

		const GameSession& session = *this->session_;
		const PaletteColours palette = session.effective_palette();
		const labrador::RenderResources& resources = *this->app_->render_resources();

		list.set_viewport(this->viewport_);
		list.set_camera(this->camera_);
		list.set_filter(labrador::TextureFilter::point);

		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const float mid_eh = std::floor(eh * 0.4f);

		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
			palette.bg);
		draw_panel(
			list,
			labrador::RectangleF(6.0f, 6.0f, logical_width - 12.0f, this->view_height_ - 12.0f),
			palette.panel_alt,
			palette.bg,
			1.5f);

		// Stylized crest banner
		std::size_t valid_pack_count = 0;
		std::size_t quarantined_pack_count = 0;
		for (const StagedPackInfo& info : session.available_packs)
		{
			if (info.valid)
			{
				++valid_pack_count;
			}
			else
			{
				++quarantined_pack_count;
			}
		}
		const labrador::RectangleF banner(16.0f, 12.0f, 256.0f, 86.0f);
		draw_panel(list, banner, palette.accent, palette.panel, 2.5f);
		draw_foil_shimmer(list, banner, this->anim_time_, session.save.reduce_motion);
		list.draw_rect(
			labrador::RectangleF(banner.x + 6.0f, banner.y + 4.0f, banner.width - 12.0f, 2.0f),
			palette.accent.premultiplied(0.55f));
		list.draw_rect(
			labrador::RectangleF(
				banner.x + 6.0f, banner.y + banner.height - 6.0f, banner.width - 12.0f, 2.0f),
			palette.accent.premultiplied(0.55f));

		const labrador::Vector2F crest_center(logical_width * 0.5f, 26.0f);
		draw_crest_diamond(list, crest_center, 9.0f, 9.0f, palette.text, palette.accent);
		draw_crest_diamond(list, crest_center, 4.0f, 4.0f, palette.panel, palette.mana_colors[1]);
		list.draw_rect(labrador::RectangleF(crest_center.x - 32.0f, crest_center.y - 1.0f, 16.0f, 2.0f),
			palette.border);
		list.draw_rect(labrador::RectangleF(crest_center.x + 16.0f, crest_center.y - 1.0f, 16.0f, 2.0f),
			palette.border);

		draw_centered_text(
			list, resources, session.title_font,
			labrador::RectangleF(banner.x, 38.0f, banner.width, 24.0f),
			"MANACLUB", palette.accent);
		draw_centered_text(
			list, resources, session.mono_font,
			labrador::RectangleF(banner.x + 8.0f, 62.0f, banner.width - 16.0f, 16.0f),
			truncate_text(
				resources, session.mono_font, session.pack.display_name,
				banner.width - 20.0f, this->camera_.scale),
			palette.text);
		draw_centered_text(
			list, resources, session.small_font,
			labrador::RectangleF(banner.x, 79.0f, banner.width, 13.0f),
			"CLUB CARD RPG", palette.text_muted);

		// Dedicated Pack Select button (always reachable, even with a single pack).
		const std::string pack_suffix = (quarantined_pack_count > 0)
			? ("  !" + std::to_string(quarantined_pack_count) + " >")
			: (" [" + std::to_string(valid_pack_count) + "] >");
		const float suffix_w = measure_ui_text(
			resources, session.small_font, pack_suffix, this->camera_.scale).x;
		const std::string pack_label =
			"PACKS: " + truncate_text(
				resources, session.small_font, session.pack.display_name,
				std::max(60.0f, pack_switch_btn.width - 52.0f - suffix_w),
				this->camera_.scale) +
			pack_suffix;
		if (quarantined_pack_count > 0)
		{
			draw_panel(list, pack_switch_btn, palette.danger, palette.panel, 1.5f);
			draw_centered_text(
				list, resources, session.small_font, pack_switch_btn,
				pack_label, palette.danger);
		}
		else
		{
			draw_button(
				list, resources, session.small_font, pack_switch_btn,
				pack_label, palette, true, false, false);
		}

		// Badge preview strip
		const labrador::RectangleF badge_panel(16.0f, 130.0f + mid_eh, 256.0f, 66.0f);
		draw_panel(list, badge_panel, palette.border, palette.panel_alt, 1.5f);
		const std::string badge_header = session.has_existing_save
			? ("CLUB BADGES  " +
				std::to_string(session.save.earned_badge_club_ids.size()) + "/" +
				std::to_string(session.pack.clubs.size()))
			: "CLUB BADGES";
		draw_centered_text(
			list, resources, session.small_font,
			labrador::RectangleF(badge_panel.x, badge_panel.y + 4.0f, badge_panel.width, 13.0f),
			badge_header, palette.text_muted);

		const std::size_t club_count = session.pack.clubs.size();
		if (club_count > 0)
		{
			const float max_row_w = badge_panel.width - 24.0f;
			const float row_h = badge_panel.height - 22.0f;
			if (club_count <= 10)
			{
				const float gap = club_count <= 4
					? 12.0f
					: (club_count <= 6 ? 6.0f : (club_count <= 9 ? 4.0f : 3.0f));
				const float count_f = static_cast<float>(club_count);
				const float raw_size = (max_row_w - gap * (count_f - 1.0f)) / count_f;
				const float max_badge = 34.0f;
				const float badge_size = std::clamp(raw_size, 20.0f, max_badge);
				const float total_w = badge_size * count_f + gap * (count_f - 1.0f);
				float bx = std::floor(badge_panel.x + (badge_panel.width - total_w) * 0.5f);
				const float by = std::floor(badge_panel.y + 19.0f + (row_h - badge_size) * 0.5f);

				for (const world::ClubDef& club : session.pack.clubs)
				{
					const bool earned = world::has_club_badge(session.save, club.id);
					const bool locked = !earned &&
						!world::is_club_unlocked(session.save, session.pack, club.id);
					const std::string_view badge_key =
						!club.badge_art.empty()
							? std::string_view(club.badge_art)
							: std::string_view(club.id);
					draw_badge_box(
						list,
						resources,
						session.small_font,
						&session.assets,
						badge_key,
						labrador::RectangleF(bx, by, badge_size, badge_size),
						palette,
						earned,
						locked);
					bx += badge_size + gap;
				}
			}
			else
			{
				// Wrap custom packs with >10 clubs into two centered rows (with a +N
				// overflow tile past 20 clubs) so badges stay inside badge_panel.
				constexpr std::size_t max_two_row_slots = 20;
				const bool has_overflow = club_count > max_two_row_slots;
				const std::size_t shown_slots = has_overflow ? max_two_row_slots : club_count;
				const std::size_t visible_clubs = has_overflow ? (max_two_row_slots - 1) : club_count;
				const std::size_t row0_count = (shown_slots + 1) / 2;
				const std::size_t row1_count = shown_slots - row0_count;
				constexpr float gap = 3.0f;
				constexpr float row_gap = 2.0f;
				const float max_per_row_f = static_cast<float>(row0_count);
				const float max_h_badge = std::floor((row_h - row_gap) * 0.5f);
				const float max_w_badge = (max_row_w - gap * (max_per_row_f - 1.0f)) / max_per_row_f;
				const float badge_size = std::clamp(std::min(max_h_badge, max_w_badge), 12.0f, 20.0f);
				const float total_h = badge_size * 2.0f + row_gap;
				const float start_y = std::floor(badge_panel.y + 19.0f + (row_h - total_h) * 0.5f);

				std::size_t slot_index = 0;
				for (std::size_t r = 0; r < 2; ++r)
				{
					const std::size_t cols = (r == 0) ? row0_count : row1_count;
					const float cols_f = static_cast<float>(cols);
					const float total_w = badge_size * cols_f + gap * (cols_f - 1.0f);
					float bx = std::floor(badge_panel.x + (badge_panel.width - total_w) * 0.5f);
					const float by = start_y + static_cast<float>(r) * (badge_size + row_gap);
					for (std::size_t c = 0; c < cols; ++c)
					{
						const labrador::RectangleF slot_rect(bx, by, badge_size, badge_size);
						if (slot_index < visible_clubs)
						{
							const world::ClubDef& club = session.pack.clubs[slot_index];
							const bool earned = world::has_club_badge(session.save, club.id);
							const bool locked = !earned &&
								!world::is_club_unlocked(session.save, session.pack, club.id);
							const std::string_view badge_key =
								!club.badge_art.empty()
									? std::string_view(club.badge_art)
									: std::string_view(club.id);
							draw_badge_box(
								list,
								resources,
								session.small_font,
								&session.assets,
								badge_key,
								slot_rect,
								palette,
								earned,
								locked);
						}
						else
						{
							const std::string overflow_label =
								"+" + std::to_string(club_count - visible_clubs);
							draw_panel(list, slot_rect, palette.accent, palette.panel, 1.5f);
							draw_centered_text(
								list,
								resources,
								session.small_font,
								slot_rect,
								truncate_text(
									resources,
									session.small_font,
									overflow_label,
									std::max(8.0f, slot_rect.width - 2.0f),
									this->camera_.scale),
								palette.accent);
						}
						bx += badge_size + gap;
						++slot_index;
					}
				}
			}
		}

		// Save summary or tagline
		const labrador::RectangleF summary_panel(16.0f, 200.0f + mid_eh, 256.0f, 42.0f);
		draw_panel(list, summary_panel, palette.border, palette.panel, 1.5f);
		if (session.has_existing_save)
		{
			std::string record_line =
				std::to_string(session.save.wins) + "W-" +
				std::to_string(session.save.losses) + "L";
			if (session.save.draws > 0)
			{
				record_line += "-" + std::to_string(session.save.draws) + "D";
			}
			record_line += "  |  " + std::to_string(session.save.currency) + " " +
				session.pack.currency_name;
			draw_centered_text(
				list, resources, session.mono_font,
				labrador::RectangleF(summary_panel.x + 6.0f, summary_panel.y + 4.0f,
					summary_panel.width - 12.0f, 18.0f),
				truncate_text(
					resources, session.mono_font, record_line,
					summary_panel.width - 16.0f, this->camera_.scale),
				palette.text);

			const int unique_owned = world::collection_unique_owned(session.save, session.pack);
			const int total_unique = world::collection_total_unique(session.pack);
			const std::string progress_line =
				"Badges: " + std::to_string(session.save.earned_badge_club_ids.size()) + "/" +
				std::to_string(session.pack.clubs.size()) +
				"  Cards: " + std::to_string(unique_owned) + "/" + std::to_string(total_unique);
			draw_centered_text(
				list, resources, session.small_font,
				labrador::RectangleF(summary_panel.x + 6.0f, summary_panel.y + 23.0f,
					summary_panel.width - 12.0f, 14.0f),
				progress_line,
				session.save.champion_defeated ? palette.accent : palette.success);
		}
		else
		{
			draw_centered_text(
				list, resources, session.mono_font,
				labrador::RectangleF(summary_panel.x + 6.0f, summary_panel.y + 4.0f,
					summary_panel.width - 12.0f, 18.0f),
				"CHALLENGE EVERY CLUB", palette.text);
			draw_centered_text(
				list, resources, session.small_font,
				labrador::RectangleF(summary_panel.x + 6.0f, summary_panel.y + 23.0f,
					summary_panel.width - 12.0f, 14.0f),
				"Pick a starter deck and earn every crest!",
				palette.text_muted);
		}

		// Resume checkpoint banner (mid-duel, mid-Cup, or mid-Limited run)
		if (this->resume_snapshot_.has_value())
		{
			const ResumeSnapshot& snap = *this->resume_snapshot_;
			const bool has_duel =
				snap.duel_context.has_value() && snap.match_state.has_value();
			const bool has_tournament = snap.tournament.has_value();
			const std::string resume_label = has_duel
				? "RESUME DUEL"
				: (has_tournament ? "RESUME CUP" : "RESUME RUN");
			const labrador::RectangleF r_rect = offset_rect_y(resume_btn, mid_eh);
			std::string resume_detail;
			if (has_duel)
			{
				const DuelResumeContext& ctx = *snap.duel_context;
				const rules::MatchState& ms = *snap.match_state;
				const std::string stats =
					" T" + std::to_string(ms.turn_number) +
					" " + std::to_string(ms.players[0].life) +
					"-" + std::to_string(ms.players[1].life);
				const float max_w = r_rect.width - 10.0f;
				const float stats_w = measure_ui_text(
					resources, session.small_font, stats, this->camera_.scale).x;
				const std::string opp_raw = !ctx.npc.name.empty()
					? ("vs " + ctx.npc.name)
					: std::string("Duel");
				const float opp_budget = std::max(28.0f, max_w - stats_w);
				const std::string opp_fit = truncate_text(
					resources, session.small_font, opp_raw, opp_budget, this->camera_.scale);
				resume_detail = opp_fit + stats;
			}
			else if (has_tournament)
			{
				const world::TournamentBracket& br = *snap.tournament;
				resume_detail =
					"Round " + std::to_string(br.current_round + 1) +
					"/" + std::to_string(std::max(1, br.total_rounds));
			}
			else if (snap.limited_run.has_value())
			{
				const world::LimitedRunState& run = *snap.limited_run;
				const char* stage =
					run.stage == world::LimitedStage::drafting ? "Draft"
					: (run.stage == world::LimitedStage::deck_building ? "Build" : "Run");
				resume_detail =
					std::to_string(run.wins) + "-" + std::to_string(run.losses) + " " + stage;
			}

			draw_panel(list, r_rect, palette.text, palette.accent, 2.0f);
			const labrador::Colour ink = contrasting_ink(palette.accent);
			if (!resume_detail.empty())
			{
				draw_centered_text(
					list, resources, session.mono_font,
					labrador::RectangleF(r_rect.x + 4.0f, r_rect.y + 3.0f,
						r_rect.width - 8.0f, 16.0f),
					resume_label, ink);
				draw_centered_text(
					list, resources, session.small_font,
					labrador::RectangleF(r_rect.x + 4.0f, r_rect.y + 20.0f,
						r_rect.width - 8.0f, 14.0f),
					truncate_text(resources, session.small_font, resume_detail,
						r_rect.width - 10.0f, this->camera_.scale),
					ink);
			}
			else
			{
				draw_centered_text(list, resources, session.mono_font, r_rect, resume_label, ink);
			}

			const labrador::RectangleF discard_rect = offset_rect_y(resume_discard_btn, mid_eh);
			draw_panel(list, discard_rect, palette.danger, palette.panel, 1.5f);
			draw_centered_text(
				list, resources, session.small_font, discard_rect,
				"DISCARD", palette.danger);
		}

		// Primary action buttons
		draw_button(
			list, resources, session.mono_font, offset_rect_y(continue_btn, eh),
			"CONTINUE", palette,
			session.has_existing_save, false, session.has_existing_save);
		draw_button(
			list, resources, session.mono_font, offset_rect_y(new_game_btn, eh),
			"NEW GAME", palette,
			true, false, !session.has_existing_save);
		const int done_lessons = this->count_completed_lessons();
		const int total_lessons = static_cast<int>(world::all_lessons().size());
		const std::string tutorial_label = (done_lessons > 0 && total_lessons > 0)
			? ("TUTORIAL (" + std::to_string(done_lessons) + "/" +
				std::to_string(total_lessons) + ")")
			: std::string("TUTORIAL");
		draw_button(
			list, resources, session.mono_font, offset_rect_y(tutorial_btn, eh),
			tutorial_label, palette);
		draw_button(
			list, resources, session.mono_font, offset_rect_y(settings_btn, eh),
			"SETTINGS", palette);
		draw_button(
			list, resources, session.mono_font, offset_rect_y(quit_btn, eh),
			"QUIT", palette);

		// Subtle 5-color mana pip ornament along footer
		const float pip_step = 18.0f;
		const float pip_start_x = logical_width * 0.5f - pip_step * 2.0f;
		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			const char sym = rules::to_char(static_cast<rules::ManaColor>(c));
			draw_mana_pip(
				list, resources, session.small_font,
				labrador::Vector2F(pip_start_x + static_cast<float>(c) * pip_step, 496.0f + eh),
				palette.mana_colors[c],
				std::string(1, sym),
				4.5f);
		}

		// Toast banner for resume discard / pack switch feedback (when Academy picker is closed)
		if (!this->academy_picker_open_ && this->toast_timer_ > 0.0f && !this->toast_text_.empty())
		{
			const labrador::RectangleF toast_rect(16.0f, 14.0f, 256.0f, 24.0f);
			const labrador::FontHandle toast_font = route_accessible_font(session.small_font);
			draw_panel(list, toast_rect, palette.accent, palette.bg, 1.5f);
			draw_centered_text(
				list, resources, toast_font, toast_rect,
				truncate_text(resources, toast_font, this->toast_text_, 244.0f, this->camera_.scale),
				palette.accent);
		}

		// Overwrite save confirmation modal
		const bool show_focus = session.last_ui_input().show_focus_ring();
		if (show_focus && !this->confirm_overwrite_ && !this->confirm_discard_resume_ &&
			!this->academy_picker_open_)
		{
			const auto items = build_title_focus_items(
				this->resume_snapshot_.has_value(),
				session.has_existing_save);
			if (!items.empty())
			{
				const std::size_t idx = std::min(this->focus_index_, items.size() - 1);
				labrador::RectangleF target = offset_rect_y(new_game_btn, eh);
				switch (items[idx])
				{
				case TitleFocusItem::pack_switch: target = pack_switch_btn; break;
				case TitleFocusItem::resume: target = offset_rect_y(resume_btn, mid_eh); break;
				case TitleFocusItem::resume_discard: target = offset_rect_y(resume_discard_btn, mid_eh); break;
				case TitleFocusItem::cont: target = offset_rect_y(continue_btn, eh); break;
				case TitleFocusItem::new_game: target = offset_rect_y(new_game_btn, eh); break;
				case TitleFocusItem::tutorial: target = offset_rect_y(tutorial_btn, eh); break;
				case TitleFocusItem::settings: target = offset_rect_y(settings_btn, eh); break;
				case TitleFocusItem::quit: target = offset_rect_y(quit_btn, eh); break;
				}
				draw_focus_ring(list, target, palette, this->anim_time_);
			}
		}

		if (this->confirm_overwrite_)
		{
			const labrador::RectangleF m_panel = offset_rect_y(modal_panel, mid_eh);
			const labrador::RectangleF m_start = offset_rect_y(modal_start_btn, mid_eh);
			const labrador::RectangleF m_cancel = offset_rect_y(modal_cancel_btn, mid_eh);
			const labrador::FontHandle modal_body_font = route_accessible_font(session.small_font);
			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				labrador::Colour::black.premultiplied(0.76f));
			draw_panel(list, m_panel, palette.danger, palette.panel, 2.5f);
			draw_centered_text(
				list, resources, session.title_font,
				labrador::RectangleF(m_panel.x, m_panel.y + 12.0f, m_panel.width, 26.0f),
				"OVERWRITE SAVE?", palette.accent);
			draw_panel(
				list,
				labrador::RectangleF(m_panel.x + 12.0f, m_panel.y + 46.0f,
					m_panel.width - 24.0f, 64.0f),
				palette.border, palette.panel_alt, 1.0f);
			draw_ui_text(
				list,
				modal_body_font,
				this->overwrite_message_,
				labrador::Vector2F(m_panel.x + 20.0f, m_panel.y + 56.0f),
				palette.text);
			draw_button(
				list, resources, session.mono_font, m_start,
				"START NEW", palette, true, false, true);
			draw_button(
				list, resources, session.mono_font, m_cancel,
				"CANCEL", palette);
			if (show_focus)
			{
				draw_focus_ring(
					list,
					this->modal_focus_ == 0 ? m_start : m_cancel,
					palette,
					this->anim_time_);
			}
		}

		if (this->confirm_discard_resume_)
		{
			const labrador::RectangleF m_panel = offset_rect_y(modal_panel, mid_eh);
			const labrador::RectangleF m_start = offset_rect_y(modal_start_btn, mid_eh);
			const labrador::RectangleF m_cancel = offset_rect_y(modal_cancel_btn, mid_eh);
			const labrador::FontHandle modal_body_font = route_accessible_font(session.small_font);
			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				labrador::Colour::black.premultiplied(0.76f));
			draw_panel(list, m_panel, palette.danger, palette.panel, 2.5f);
			draw_centered_text(
				list, resources, session.title_font,
				labrador::RectangleF(m_panel.x, m_panel.y + 12.0f, m_panel.width, 26.0f),
				"DISCARD RESUME?", palette.danger);
			draw_panel(
				list,
				labrador::RectangleF(m_panel.x + 12.0f, m_panel.y + 46.0f,
					m_panel.width - 24.0f, 64.0f),
				palette.border, palette.panel_alt, 1.0f);
			draw_ui_text(
				list,
				modal_body_font,
				this->discard_resume_message_,
				labrador::Vector2F(m_panel.x + 20.0f, m_panel.y + 56.0f),
				palette.text);
			draw_panel(list, m_start, palette.text, palette.danger, 1.5f);
			draw_centered_text(
				list, resources, session.mono_font, m_start,
				"DISCARD", contrasting_ink(palette.danger));
			draw_button(
				list, resources, session.mono_font, m_cancel,
				"CANCEL", palette);
			if (show_focus)
			{
				draw_focus_ring(
					list,
					this->discard_modal_focus_ == 0 ? m_start : m_cancel,
					palette,
					this->anim_time_);
			}
		}

		if (this->academy_picker_open_)
		{
			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				labrador::Colour::black.premultiplied(0.80f));
			const labrador::RectangleF panel = offset_rect_y(academy_modal_panel, mid_eh);
			draw_panel(list, panel, palette.accent, palette.panel, 2.0f);
			draw_foil_shimmer(
				list,
				labrador::RectangleF(panel.x, panel.y, panel.width, 42.0f),
				this->anim_time_,
				session.save.reduce_motion);

			draw_centered_text(
				list, resources, session.title_font,
				labrador::RectangleF(panel.x + 8.0f, panel.y + 8.0f, panel.width - 16.0f, 20.0f),
				"DUEL ACADEMY", palette.accent);

			const int lesson_total = static_cast<int>(this->academy_lessons_.size());
			const bool all_done = (lesson_total > 0 && done_lessons >= lesson_total);
			const std::string progress_label =
				std::to_string(done_lessons) + " / " + std::to_string(lesson_total) +
				" LESSONS COMPLETE";
			draw_centered_text(
				list, resources, session.small_font,
				labrador::RectangleF(panel.x + 10.0f, panel.y + 29.0f, panel.width - 20.0f, 13.0f),
				progress_label,
				all_done ? palette.success : palette.text_muted);

			const labrador::RectangleF bar = offset_rect_y(academy_progress_bar, mid_eh);
			draw_panel(list, bar, palette.border, palette.panel_alt, 1.0f);
			if (lesson_total > 0 && done_lessons > 0)
			{
				const float ratio = std::clamp(
					static_cast<float>(done_lessons) / static_cast<float>(lesson_total),
					0.0f, 1.0f);
				const float fill_w = std::max(2.0f, std::round((bar.width - 2.0f) * ratio));
				list.draw_rect(
					labrador::RectangleF(bar.x + 1.0f, bar.y + 1.0f, fill_w, bar.height - 2.0f),
					all_done ? palette.accent : palette.success);
			}

			const std::size_t lesson_count = this->academy_lessons_.size();
			for (std::size_t i = 0; i < lesson_count; ++i)
			{
				const AcademyLessonPreset& preset = this->academy_lessons_[i];
				const bool done = world::is_lesson_completed(session.save, preset.lesson_id);
				const bool is_survive = (preset.goal == rules::PuzzleGoal::survive);
				const bool focused = (this->academy_focus_ == i);
				const labrador::RectangleF row = academy_row_rect(i, mid_eh);
				const labrador::Colour goal_col = is_survive
					? palette.mana_colors[1]
					: palette.danger;
				const labrador::Colour border = focused
					? palette.accent
					: (done ? palette.success : palette.border);
				const labrador::Colour fill = focused ? palette.panel_alt : palette.bg;

				draw_panel(list, row, border, fill, focused ? 2.0f : 1.0f);
				list.draw_rect(
					labrador::RectangleF(row.x + 2.0f, row.y + 2.0f, 3.0f, row.height - 4.0f),
					done ? palette.success : goal_col);

				const float text_x = row.x + 9.0f;
				const float right_x = row.x + row.width - 6.0f;

				// Row 1: Lesson number + title and completion checkmark / reward badge.
				const float top_badge_w = done ? 48.0f : 38.0f;
				const labrador::RectangleF top_badge(
					right_x - top_badge_w, row.y + 4.0f, top_badge_w, 14.0f);
				if (done)
				{
					draw_panel(list, top_badge, palette.success, palette.panel_alt, 1.0f);
					draw_pixel_checkmark(
						list,
						labrador::Vector2F(top_badge.x + 4.0f, top_badge.y + 4.0f),
						palette.success);
					draw_centered_text(
						list, resources, session.small_font,
						labrador::RectangleF(
							top_badge.x + 12.0f, top_badge.y, top_badge.width - 14.0f, top_badge.height),
						"DONE", palette.success);
				}
				else
				{
					const std::string reward_text = (preset.reward_currency > 0)
						? ("+" + std::to_string(preset.reward_currency))
						: std::string("FREE");
					const labrador::Colour r_col = (preset.reward_currency > 0)
						? palette.accent
						: palette.text_muted;
					draw_panel(list, top_badge, r_col, palette.panel_alt, 1.0f);
					draw_centered_text(
						list, resources, session.small_font, top_badge,
						truncate_text(
							resources, session.small_font, reward_text,
							top_badge.width - 4.0f, this->camera_.scale),
						r_col);
				}

				const std::string row_title =
					std::to_string(i + 1) + ". " + preset.title;
				draw_ui_text(
					list,
					session.mono_font,
					truncate_text(
						resources, session.mono_font, row_title,
						std::max(60.0f, top_badge.x - text_x - 4.0f),
						this->camera_.scale),
					labrador::Vector2F(text_x, row.y + 4.0f),
					done ? palette.success : (focused ? palette.accent : palette.text));

				// Row 2: Concise summary line.
				draw_ui_text(
					list,
					session.small_font,
					truncate_text(
						resources, session.small_font, preset.summary,
						right_x - text_x, this->camera_.scale),
					labrador::Vector2F(text_x, row.y + 21.0f),
					palette.text_muted);

				// Row 3: Goal badge (SURVIVE/LETHAL) + turn limit + topic.
				const char* goal_label = is_survive ? "SURVIVE" : "LETHAL";
				const float goal_text_w = measure_ui_text(
					resources, session.small_font, goal_label, this->camera_.scale).x;
				const float goal_w = std::clamp(std::ceil(goal_text_w) + 16.0f, 44.0f, 64.0f);
				const labrador::RectangleF goal_pill(text_x, row.y + 37.0f, goal_w, 15.0f);
				draw_panel(list, goal_pill, goal_col, palette.panel, 1.0f);
				draw_goal_badge_glyph(
					list,
					preset.goal,
					labrador::Vector2F(goal_pill.x + 4.0f, goal_pill.y + 5.0f),
					goal_col);
				draw_centered_text(
					list, resources, session.small_font,
					labrador::RectangleF(
						goal_pill.x + 10.0f, goal_pill.y, goal_pill.width - 12.0f, goal_pill.height),
					goal_label, goal_col);

				const std::string turn_label =
					std::to_string(std::max(1, preset.turn_limit)) + "T";
				const labrador::RectangleF turn_pill(
					goal_pill.x + goal_pill.width + 4.0f, row.y + 37.0f, 24.0f, 15.0f);
				draw_panel(list, turn_pill, palette.border, palette.panel, 1.0f);
				draw_centered_text(
					list, resources, session.small_font, turn_pill, turn_label, palette.text);

				const float topic_x = turn_pill.x + turn_pill.width + 5.0f;
				const std::string topic_text = preset.used_fallback
					? ("ADAPTED: " + preset.focus_topic)
					: preset.focus_topic;
				draw_ui_text(
					list,
					session.small_font,
					truncate_text(
						resources, session.small_font, topic_text,
						std::max(30.0f, right_x - topic_x), this->camera_.scale),
					labrador::Vector2F(topic_x, row.y + 39.0f),
					preset.used_fallback ? palette.accent : palette.text_muted);

				if (show_focus && focused)
				{
					draw_focus_ring(list, row, palette, this->anim_time_);
				}
			}

			const labrador::RectangleF practice_rect = offset_rect_y(academy_practice_btn, mid_eh);
			const labrador::RectangleF close_rect = offset_rect_y(academy_close_btn, mid_eh);
			draw_button(
				list, resources, session.mono_font, practice_rect,
				"PRACTICE", palette);
			draw_button(
				list, resources, session.mono_font, close_rect,
				"BACK", palette);
			if (show_focus)
			{
				if (this->academy_focus_ == lesson_count)
				{
					draw_focus_ring(list, practice_rect, palette, this->anim_time_);
				}
				else if (this->academy_focus_ == lesson_count + 1)
				{
					draw_focus_ring(list, close_rect, palette, this->anim_time_);
				}
			}

			if (this->toast_timer_ > 0.0f && !this->toast_text_.empty())
			{
				const labrador::RectangleF toast_rect(panel.x + 12.0f, panel.y + 39.0f, panel.width - 24.0f, 16.0f);
				draw_panel(list, toast_rect, palette.accent, palette.bg, 1.5f);
				draw_centered_text(
					list, resources, session.small_font, toast_rect,
					truncate_text(resources, session.small_font, this->toast_text_, toast_rect.width - 10.0f, this->camera_.scale),
					palette.accent);
			}
		}

		session.draw_status_banner(list, resources, this->view_height_);
	}
}
