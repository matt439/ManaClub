#include "game/states/puzzle_state.h"
#include "rules/compact_sort.h"

#include "engine/core/state_context.h"
#include "engine/input/gamepads.h"
#include "engine/input/keyboard.h"
#include "engine/math/rectanglef.h"
#include "engine/render/render_resources.h"
#include "game/states/duel_state.h"
#include "world/campaign.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>

namespace manaclub::game
{
	namespace
	{
		constexpr float toast_duration_sec = 2.8f;
		constexpr std::size_t filter_count = 4;

		constexpr float list_top_y = 109.0f;
		constexpr float card_x = 12.0f;
		constexpr float card_w = 264.0f;
		constexpr float card_h = 66.0f;
		constexpr float card_gap = 4.0f;
		constexpr float toast_base_y = 390.0f;

		const labrador::RectangleF header_rect(10.0f, 8.0f, 268.0f, 62.0f);
		const labrador::RectangleF progress_bar_rect(20.0f, 52.0f, 248.0f, 10.0f);
		const labrador::RectangleF empty_panel_rect(12.0f, 114.0f, 264.0f, 264.0f);

		const labrador::RectangleF toast_rect(12.0f, toast_base_y, 264.0f, 20.0f);
		const labrador::RectangleF prev_page_btn(12.0f, 414.0f, 56.0f, 36.0f);
		const labrador::RectangleF page_label_rect(76.0f, 414.0f, 136.0f, 36.0f);
		const labrador::RectangleF next_page_btn(220.0f, 414.0f, 56.0f, 36.0f);
		const labrador::RectangleF back_btn(12.0f, 458.0f, 264.0f, 42.0f);

		labrador::RectangleF filter_tab_rect(std::size_t index) noexcept
		{
			constexpr float gap = 4.0f;
			constexpr float tab_w = 64.0f;
			return labrador::RectangleF(
				10.0f + static_cast<float>(index) * (tab_w + gap),
				76.0f,
				tab_w,
				28.0f);
		}

		labrador::RectangleF puzzle_card_rect(std::size_t slot) noexcept
		{
			return labrador::RectangleF(
				card_x,
				list_top_y + static_cast<float>(slot) * (card_h + card_gap),
				card_w,
				card_h);
		}

		const char* difficulty_short_label(world::PuzzleDifficulty difficulty) noexcept
		{
			switch (difficulty)
			{
			case world::PuzzleDifficulty::easy: return "EASY";
			case world::PuzzleDifficulty::medium: return "MED";
			case world::PuzzleDifficulty::hard: return "HARD";
			}
			return "EASY";
		}

		labrador::Colour difficulty_colour(
			world::PuzzleDifficulty difficulty,
			const PaletteColours& pal) noexcept
		{
			switch (difficulty)
			{
			case world::PuzzleDifficulty::easy: return pal.success;
			case world::PuzzleDifficulty::medium: return pal.accent;
			case world::PuzzleDifficulty::hard: return pal.danger;
			}
			return pal.accent;
		}

		const char* goal_badge_label(rules::PuzzleGoal goal) noexcept
		{
			return (goal == rules::PuzzleGoal::survive) ? "SURVIVE" : "LETHAL";
		}

		labrador::Colour goal_colour(
			rules::PuzzleGoal goal,
			const PaletteColours& pal) noexcept
		{
			return (goal == rules::PuzzleGoal::survive) ? pal.mana_colors[1] : pal.danger;
		}

		std::string format_goal_line(const world::PuzzleDef& puzzle)
		{
			const int turn_limit = std::max(1, puzzle.turn_limit);
			const char* noun = (turn_limit == 1) ? "turn" : "turns";
			if (puzzle.goal == rules::PuzzleGoal::survive)
			{
				return "GOAL: Survive " + std::to_string(turn_limit) + " " + noun;
			}
			return "GOAL: Win in " + std::to_string(turn_limit) + " " + noun;
		}

		void draw_goal_glyph(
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

		std::string format_reward_label(
			const labrador::RenderResources& resources,
			labrador::FontHandle font,
			int reward_currency,
			const std::string& currency_name,
			float max_width,
			float camera_scale)
		{
			if (reward_currency <= 0)
			{
				return "PRACTICE";
			}
			const std::string full = "+" + std::to_string(reward_currency) + " " + currency_name;
			if (measure_ui_text(resources, font, full, camera_scale).x <= max_width)
			{
				return full;
			}
			return truncate_text(
				resources, font, "+" + std::to_string(reward_currency), max_width, camera_scale);
		}

		void draw_checkmark(
			labrador::DrawList& list,
			const labrador::Vector2F& origin,
			float unit,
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

		void draw_pill(
			labrador::DrawList& list,
			const labrador::RenderResources& resources,
			labrador::FontHandle font,
			const labrador::RectangleF& rect,
			const std::string& label,
			const labrador::Colour& border,
			const labrador::Colour& fill,
			const labrador::Colour& ink)
		{
			draw_panel(list, rect, border, fill, 1.0f);
			draw_centered_text(
				list,
				resources,
				font,
				rect,
				truncate_text(
					resources, font, label, std::max(4.0f, rect.width - 4.0f), list.camera().scale),
				ink);
		}

		int best_puzzle_actions(
			const world::CampaignSave& save,
			const std::string& puzzle_id) noexcept
		{
			const auto it = save.puzzle_best_actions.find(puzzle_id);
			if (it == save.puzzle_best_actions.end() || it->second < 0)
			{
				return -1;
			}
			return it->second;
		}
	}

	PuzzleState::PuzzleState(std::shared_ptr<GameSession> session)
		: session_(std::move(session))
	{
		if (this->session_ == nullptr || this->session_->app == nullptr)
		{
			throw std::invalid_argument("PuzzleState requires an initialized GameSession.");
		}
	}

	void PuzzleState::init()
	{
		this->filter_ = PuzzleFilter::all;
		this->page_ = 0;
		this->selected_slot_ = 0;
		this->toast_text_.clear();
		this->toast_timer_ = 0.0f;
		this->toast_is_success_ = false;
		this->anim_time_ = 0.0f;
		this->session_->stop_rumble();
		this->refresh_view();
		this->rebuild_filtered_puzzles();
		this->last_reload_gen_ = this->session_->reload_generation();
		this->session_->audio.request_bgm(BgmTrack::puzzle);
		const int solved = this->count_solved_total();
		const int total = static_cast<int>(this->session_->pack.puzzles.size());
		this->session_->announce_accessibility(
			"Duel Puzzles. " + std::to_string(solved) + " of " +
			std::to_string(total) + " solved.",
			false);
		this->announce_puzzle_selection();
	}

	void PuzzleState::on_resume()
	{
		this->session_->stop_rumble();
		this->refresh_view();
		this->rebuild_filtered_puzzles();
		this->last_reload_gen_ = this->session_->reload_generation();
		this->session_->audio.request_bgm(BgmTrack::puzzle);
		const int solved = this->count_solved_total();
		const int total = static_cast<int>(this->session_->pack.puzzles.size());
		const std::string prefix = (this->toast_timer_ > 0.0f && !this->toast_text_.empty())
			? (this->toast_text_ + " ")
			: std::string{};
		this->session_->announce_accessibility(
			prefix + "Duel Puzzles. " + std::to_string(solved) + " of " +
			std::to_string(total) + " solved.",
			false);
		if (this->toast_timer_ <= 0.0f)
		{
			this->announce_puzzle_selection();
		}
	}

	void PuzzleState::on_activated()
	{
		if (this->session_ != nullptr)
		{
			this->session_->set_focus_muted(false);
		}
	}

	void PuzzleState::on_deactivated()
	{
		if (this->session_ != nullptr)
		{
			this->session_->set_focus_muted(true);
		}
	}

	void PuzzleState::refresh_view()
	{
		const PortraitView view = this->session_->portrait_view();
		this->viewport_ = view.viewport;
		this->camera_ = view.camera;
		this->view_height_ = view.logical_h;
		this->clamp_page_and_selection();
	}

	void PuzzleState::set_filter(PuzzleFilter filter)
	{
		if (this->filter_ == filter)
		{
			return;
		}
		this->filter_ = filter;
		this->page_ = 0;
		this->selected_slot_ = 0;
		this->rebuild_filtered_puzzles();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		const char* filter_name = "All";
		switch (filter)
		{
		case PuzzleFilter::all: filter_name = "All"; break;
		case PuzzleFilter::easy: filter_name = "Easy"; break;
		case PuzzleFilter::medium: filter_name = "Medium"; break;
		case PuzzleFilter::hard: filter_name = "Hard"; break;
		}
		this->session_->announce_accessibility(
			std::string("Filter: ") + filter_name + ". " +
			std::to_string(this->filtered_indices_.size()) + " puzzles.",
			false);
		this->announce_puzzle_selection();
	}

	void PuzzleState::cycle_filter(int delta)
	{
		const int count = static_cast<int>(filter_count);
		int next = (static_cast<int>(this->filter_) + delta) % count;
		if (next < 0)
		{
			next += count;
		}
		this->set_filter(static_cast<PuzzleFilter>(next));
	}

	void PuzzleState::rebuild_filtered_puzzles()
	{
		this->filtered_indices_.clear();
		const auto& puzzles = this->session_->pack.puzzles;
		this->filtered_indices_.reserve(puzzles.size());
		for (std::size_t i = 0; i < puzzles.size(); ++i)
		{
			const world::PuzzleDifficulty diff = puzzles[i].difficulty;
			bool match = false;
			switch (this->filter_)
			{
			case PuzzleFilter::all:
				match = true;
				break;
			case PuzzleFilter::easy:
				match = (diff == world::PuzzleDifficulty::easy);
				break;
			case PuzzleFilter::medium:
				match = (diff == world::PuzzleDifficulty::medium);
				break;
			case PuzzleFilter::hard:
				match = (diff == world::PuzzleDifficulty::hard);
				break;
			}
			if (match)
			{
				this->filtered_indices_.push_back(i);
			}
		}

		// Stable grouping by difficulty when viewing All.
		if (this->filter_ == PuzzleFilter::all)
		{
			rules::compact_stable_sort(
				this->filtered_indices_.begin(),
				this->filtered_indices_.end(),
				[&puzzles](std::size_t a_idx, std::size_t b_idx)
				{
					return static_cast<int>(puzzles[a_idx].difficulty) <
						static_cast<int>(puzzles[b_idx].difficulty);
				});
		}

		this->clamp_page_and_selection();
	}

	std::size_t PuzzleState::items_per_page() const noexcept
	{
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const float available_h = (toast_base_y + eh) - list_top_y;
		const float row_stride = card_h + card_gap;
		const int count = static_cast<int>((available_h + card_gap) / row_stride);
		return static_cast<std::size_t>(std::max(1, count));
	}

	std::size_t PuzzleState::total_pages() const noexcept
	{
		if (this->filtered_indices_.empty())
		{
			return 1;
		}
		const std::size_t per_page = this->items_per_page();
		return (this->filtered_indices_.size() + per_page - 1) / per_page;
	}

	void PuzzleState::clamp_page_and_selection() noexcept
	{
		const std::size_t pages = this->total_pages();
		if (this->page_ >= pages)
		{
			this->page_ = pages - 1;
		}
		const std::size_t per_page = this->items_per_page();
		const std::size_t start = this->page_ * per_page;
		if (start >= this->filtered_indices_.size())
		{
			this->selected_slot_ = 0;
			return;
		}
		const std::size_t visible = std::min(per_page, this->filtered_indices_.size() - start);
		if (this->selected_slot_ >= visible)
		{
			this->selected_slot_ = visible - 1;
		}
	}

	void PuzzleState::step_page(int delta)
	{
		const std::size_t pages = this->total_pages();
		if (pages <= 1 || delta == 0)
		{
			return;
		}
		const int count = static_cast<int>(pages);
		int next = (static_cast<int>(this->page_) + delta) % count;
		if (next < 0)
		{
			next += count;
		}
		this->page_ = static_cast<std::size_t>(next);
		this->selected_slot_ = 0;
		this->clamp_page_and_selection();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->session_->announce_accessibility(
			"Page " + std::to_string(this->page_ + 1) + " of " +
			std::to_string(this->total_pages()) + ".",
			false);
		this->announce_puzzle_selection();
	}

	void PuzzleState::step_selection(int delta)
	{
		if (this->filtered_indices_.empty() || delta == 0)
		{
			return;
		}
		const std::size_t per_page = this->items_per_page();
		const std::size_t start = this->page_ * per_page;
		if (start >= this->filtered_indices_.size())
		{
			return;
		}
		const std::size_t visible = std::min(per_page, this->filtered_indices_.size() - start);
		if (visible == 0)
		{
			return;
		}
		const int count = static_cast<int>(visible);
		int next = (static_cast<int>(this->selected_slot_) + delta) % count;
		if (next < 0)
		{
			next += count;
		}
		this->selected_slot_ = static_cast<std::size_t>(next);
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->announce_puzzle_selection();
	}

	void PuzzleState::show_toast(std::string message, bool is_success)
	{
		this->toast_text_ = std::move(message);
		this->toast_timer_ = toast_duration_sec;
		this->toast_is_success_ = is_success;
		if (!this->toast_text_.empty())
		{
			this->session_->announce_accessibility(this->toast_text_, false);
		}
	}

	void PuzzleState::announce_puzzle_selection() const
	{
		if (this->filtered_indices_.empty())
		{
			return;
		}
		const std::size_t list_idx =
			this->page_ * this->items_per_page() + this->selected_slot_;
		if (list_idx >= this->filtered_indices_.size())
		{
			return;
		}
		const std::size_t pack_idx = this->filtered_indices_[list_idx];
		if (pack_idx >= this->session_->pack.puzzles.size())
		{
			return;
		}
		const world::PuzzleDef& puzzle = this->session_->pack.puzzles[pack_idx];
		const bool solved = world::is_puzzle_solved(this->session_->save, puzzle.id);
		const int best_actions = best_puzzle_actions(this->session_->save, puzzle.id);
		const bool par_achieved =
			world::is_puzzle_par_achieved(this->session_->save, this->session_->pack, puzzle.id);
		std::string details = solved ? "Solved. " : "Unsolved. ";
		if (puzzle.par_actions > 0 && best_actions >= 0)
		{
			details += "Best " + std::to_string(best_actions) + " of par " +
				std::to_string(puzzle.par_actions) +
				(par_achieved ? ". Par achieved. " : ". ");
		}
		else if (puzzle.par_actions > 0)
		{
			details += "Par " + std::to_string(puzzle.par_actions) + ". ";
		}
		else if (best_actions >= 0)
		{
			details += "Best " + std::to_string(best_actions) + ". ";
		}
		this->session_->announce_accessibility(
			puzzle.title + ". " + format_goal_line(puzzle) + ". " +
			std::string(difficulty_short_label(puzzle.difficulty)) + ". " + details,
			false);
	}

	int PuzzleState::count_solved_total() const noexcept
	{
		int solved = 0;
		for (const world::PuzzleDef& puzzle : this->session_->pack.puzzles)
		{
			if (world::is_puzzle_solved(this->session_->save, puzzle.id))
			{
				++solved;
			}
		}
		return solved;
	}

	int PuzzleState::count_par_achieved() const noexcept
	{
		int achieved = 0;
		for (const world::PuzzleDef& puzzle : this->session_->pack.puzzles)
		{
			if (world::is_puzzle_par_achieved(this->session_->save, this->session_->pack, puzzle.id))
			{
				++achieved;
			}
		}
		return achieved;
	}

	int PuzzleState::count_par_total() const noexcept
	{
		int total = 0;
		for (const world::PuzzleDef& puzzle : this->session_->pack.puzzles)
		{
			if (puzzle.par_actions > 0)
			{
				++total;
			}
		}
		return total;
	}

	void PuzzleState::launch_puzzle(std::size_t pack_puzzle_index)
	{
		const auto& puzzles = this->session_->pack.puzzles;
		if (pack_puzzle_index >= puzzles.size())
		{
			return;
		}
		const world::PuzzleDef puzzle = puzzles[pack_puzzle_index];
		const std::string puzzle_id = puzzle.id;
		const int par_actions = puzzle.par_actions;

		this->session_->stop_rumble();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->session_->announce_accessibility(
			"Starting puzzle " + puzzle.title + ". " + format_goal_line(puzzle) + ".",
			false);
		auto duel = DuelState::create_puzzle(
			this->session_,
			puzzle,
			[this, puzzle_id, par_actions](int outcome, int action_count) -> world::DuelRewardSummary
			{
				world::DuelRewardSummary reward;
				if (outcome <= 0)
				{
					return reward;
				}
				const bool already_solved =
					world::is_puzzle_solved(this->session_->save, puzzle_id);
				const int earned = world::mark_puzzle_solved(
					this->session_->save,
					this->session_->pack,
					puzzle_id,
					action_count);
				this->session_->persist_save();
				reward.currency_earned = earned;
				reward.first_npc_win = !already_solved;
				const bool met_par =
					(par_actions > 0 && action_count >= 0 && action_count <= par_actions);
				if (!already_solved && earned > 0)
				{
					this->show_toast(
						std::string(met_par ? "Solved (Par)! +" : "Solved! +") +
							std::to_string(earned) + " " +
							this->session_->pack.currency_name,
						true);
				}
				else if (!already_solved)
				{
					this->show_toast(met_par ? "Puzzle solved (Par)!" : "Puzzle solved!", true);
				}
				else
				{
					this->show_toast(
						met_par
							? "Replayed (Par)! Reward already claimed"
							: "Replayed! Reward already claimed",
						false);
				}
				return reward;
			});
		this->context()->push(std::move(duel));
	}

	void PuzzleState::update(float dt)
	{
		this->session_->poll_audio(dt);
		const std::uint64_t reload_gen = this->session_->reload_generation();
		if (reload_gen != this->last_reload_gen_)
		{
			this->last_reload_gen_ = reload_gen;
			this->refresh_view();
			this->rebuild_filtered_puzzles();
		}
		this->anim_time_ += dt;
		if (this->toast_timer_ > 0.0f)
		{
			this->toast_timer_ = std::max(0.0f, this->toast_timer_ - dt);
			if (this->toast_timer_ == 0.0f)
			{
				this->toast_text_.clear();
				this->toast_is_success_ = false;
			}
		}

		this->clamp_page_and_selection();

		const labrador::Keyboard& kb = *this->session_->app->keyboard();
		const PointerSnapshot ptr = this->pointer_.update(
			dt,
			*this->session_->app->mouse(),
			*this->session_->app->touch(),
			this->camera_,
			this->viewport_);
		const bool pointer_active = ptr.pressed || ptr.held || ptr.released;
		const UiInputSnapshot ui = this->session_->poll_ui_input(dt, pointer_active);

		bool back_requested = ui.is_pressed(UiNavAction::cancel);
		bool confirm_requested = ui.is_pressed(UiNavAction::confirm) || ui.is_pressed(UiNavAction::start);
		int page_delta = 0;
		int sel_delta = 0;
		int filter_delta = 0;

		if (ui.is_pressed(UiNavAction::left))
		{
			page_delta -= 1;
		}
		if (ui.is_pressed(UiNavAction::right))
		{
			page_delta += 1;
		}
		if (ui.is_pressed(UiNavAction::up))
		{
			sel_delta -= 1;
		}
		if (ui.is_pressed(UiNavAction::down))
		{
			sel_delta += 1;
		}
		if (ui.is_pressed(UiNavAction::tab_next))
		{
			filter_delta += 1;
		}
		if (ui.is_pressed(UiNavAction::tab_prev))
		{
			filter_delta -= 1;
		}
		if (kb.focused())
		{
			if (kb.pressed(labrador::Key::digit_1))
			{
				this->set_filter(PuzzleFilter::all);
				return;
			}
			if (kb.pressed(labrador::Key::digit_2))
			{
				this->set_filter(PuzzleFilter::easy);
				return;
			}
			if (kb.pressed(labrador::Key::digit_3))
			{
				this->set_filter(PuzzleFilter::medium);
				return;
			}
			if (kb.pressed(labrador::Key::digit_4))
			{
				this->set_filter(PuzzleFilter::hard);
				return;
			}
		}

		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const bool tap_rel =
			ptr.tap_released || (this->session_->save.tap_only_mode && ptr.drag_released);
		if (tap_rel)
		{
			if (contains(offset_rect_y(back_btn, eh), ptr.pos))
			{
				back_requested = true;
			}
			else if (this->total_pages() > 1 && contains(offset_rect_y(prev_page_btn, eh), ptr.pos))
			{
				page_delta -= 1;
			}
			else if (this->total_pages() > 1 && contains(offset_rect_y(next_page_btn, eh), ptr.pos))
			{
				page_delta += 1;
			}
			else
			{
				for (std::size_t i = 0; i < filter_count; ++i)
				{
					if (contains(filter_tab_rect(i), ptr.pos))
					{
						this->set_filter(static_cast<PuzzleFilter>(i));
						return;
					}
				}

				const std::size_t per_page = this->items_per_page();
				const std::size_t start = this->page_ * per_page;
				for (std::size_t slot = 0; slot < per_page; ++slot)
				{
					const std::size_t list_idx = start + slot;
					if (list_idx >= this->filtered_indices_.size())
					{
						break;
					}
					if (contains(puzzle_card_rect(slot), ptr.pos))
					{
						const std::size_t pack_idx = this->filtered_indices_[list_idx];
						if (pack_idx < this->session_->pack.puzzles.size())
						{
							this->selected_slot_ = slot;
							this->launch_puzzle(pack_idx);
						}
						return;
					}
				}
			}
		}

		if (back_requested)
		{
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->context()->pop();
			return;
		}
		if (filter_delta != 0)
		{
			this->cycle_filter(filter_delta);
			return;
		}
		if (page_delta != 0)
		{
			this->step_page(page_delta);
			return;
		}
		if (sel_delta != 0)
		{
			this->step_selection(sel_delta);
			return;
		}
		if (confirm_requested && !this->filtered_indices_.empty())
		{
			const std::size_t list_idx = this->page_ * this->items_per_page() + this->selected_slot_;
			if (list_idx < this->filtered_indices_.size())
			{
				const std::size_t pack_idx = this->filtered_indices_[list_idx];
				if (pack_idx < this->session_->pack.puzzles.size())
				{
					this->launch_puzzle(pack_idx);
				}
			}
		}
	}

	void PuzzleState::on_window_size_changed(int width, int height)
	{
		this->session_->on_window_size_changed(width, height);
		this->refresh_view();
	}

	void PuzzleState::draw(labrador::Renderer& renderer) const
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
		const labrador::FontHandle eff_mono = route_accessible_font(mono_font);
		const labrador::FontHandle eff_small = route_accessible_font(small_font);
		const float focus_pulse = save.reduce_motion ? 0.0f : this->anim_time_;
		const float eh = std::max(0.0f, this->view_height_ - logical_height);

		list.set_viewport(this->viewport_);
		list.set_camera(this->camera_);
		const float cam_scale = list.camera().scale;
		list.set_filter(labrador::TextureFilter::point);
		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
			pal.bg);

		// Header panel with overall progress bar.
		draw_panel(list, header_rect, pal.accent, pal.panel, 2.0f);
		draw_foil_shimmer(list, header_rect, this->anim_time_, save.reduce_motion);
		draw_centered_text(
			list,
			resources,
			title_font,
			labrador::RectangleF(14.0f, 12.0f, 260.0f, 22.0f),
			"DUEL PUZZLES",
			pal.accent);

		const int total_puzzles = static_cast<int>(pack.puzzles.size());
		const int solved_total = this->count_solved_total();
		const int par_total = this->count_par_total();
		const int par_achieved_total = (par_total > 0) ? this->count_par_achieved() : 0;
		std::string progress_text = (total_puzzles > 0)
			? (std::to_string(solved_total) + " / " + std::to_string(total_puzzles) + " SOLVED")
			: "0 / 0 SOLVED";
		if (par_total > 0)
		{
			progress_text += "  |  " + std::to_string(par_achieved_total) + " / " +
				std::to_string(par_total) + " PAR";
		}
		const bool all_solved = (total_puzzles > 0 && solved_total >= total_puzzles);
		draw_centered_text(
			list,
			resources,
			eff_small,
			labrador::RectangleF(20.0f, 35.0f, 248.0f, 14.0f),
			truncate_text(resources, eff_small, progress_text, 246.0f, cam_scale),
			all_solved ? pal.accent : pal.text);

		draw_panel(list, progress_bar_rect, pal.border, pal.panel_alt, 1.0f);
		if (total_puzzles > 0 && solved_total > 0)
		{
			const float inner_w = progress_bar_rect.width - 2.0f;
			const float ratio = std::clamp(
				static_cast<float>(solved_total) / static_cast<float>(total_puzzles),
				0.0f,
				1.0f);
			const float fill_w = std::max(2.0f, std::round(inner_w * ratio));
			const labrador::Colour fill_col = all_solved ? pal.accent : pal.success;
			list.draw_rect(
				labrador::RectangleF(
					progress_bar_rect.x + 1.0f,
					progress_bar_rect.y + 1.0f,
					fill_w,
					progress_bar_rect.height - 2.0f),
				fill_col);
			list.draw_rect(
				labrador::RectangleF(
					progress_bar_rect.x + 1.0f,
					progress_bar_rect.y + 1.0f,
					fill_w,
					2.0f),
				labrador::Colour::white.premultiplied(0.28f));
		}

		// Tier filter tabs: ALL / EASY / MEDIUM / HARD.
		const std::array<const char*, filter_count> tab_labels = {{
			"ALL",
			"EASY",
			"MEDIUM",
			"HARD",
		}};
		const std::array<labrador::Colour, filter_count> tab_accents = {{
			pal.accent,
			pal.success,
			pal.accent,
			pal.danger,
		}};
		for (std::size_t i = 0; i < filter_count; ++i)
		{
			const bool active = (static_cast<std::size_t>(this->filter_) == i);
			const labrador::RectangleF tab = filter_tab_rect(i);
			const labrador::Colour border = active ? tab_accents[i] : pal.border;
			const labrador::Colour fill = active ? pal.panel_alt : pal.panel;
			draw_panel(list, tab, border, fill, active ? 2.0f : 1.0f);
			if (active)
			{
				list.draw_rect(
					labrador::RectangleF(tab.x + 2.0f, tab.y + tab.height - 4.0f, tab.width - 4.0f, 2.0f),
					tab_accents[i]);
			}
			draw_centered_text(
				list,
				resources,
				eff_small,
				tab,
				tab_labels[i],
				active ? tab_accents[i] : pal.text_muted);
		}

		// Puzzle list or graceful empty state.
		if (pack.puzzles.empty())
		{
			const labrador::RectangleF panel = expand_rect_h(empty_panel_rect, eh);
			draw_panel(list, panel, pal.border, pal.panel, 1.5f);
			draw_centered_text(
				list,
				resources,
				eff_mono,
				labrador::RectangleF(panel.x + 12.0f, panel.y + 82.0f, panel.width - 24.0f, 22.0f),
				"NO PUZZLES AVAILABLE",
				pal.accent);
			const std::string wrapped = wrap_utf8_text(
				resources,
				eff_small,
				"This pack does not define any duel puzzles yet (puzzles.json).",
				panel.width - 36.0f,
				cam_scale);
			draw_ui_text(
				list,
				eff_small,
				wrapped,
				labrador::Vector2F(panel.x + 18.0f, panel.y + 114.0f),
				pal.text);
			draw_centered_text(
				list,
				resources,
				eff_small,
				labrador::RectangleF(panel.x + 12.0f, panel.y + 168.0f, panel.width - 24.0f, 16.0f),
				"Try another pack or come back later.",
				pal.text_muted);
		}
		else if (this->filtered_indices_.empty())
		{
			const labrador::RectangleF panel = expand_rect_h(empty_panel_rect, eh);
			draw_panel(list, panel, pal.border, pal.panel, 1.5f);
			const std::string empty_title =
				std::string("NO ") + tab_labels[static_cast<std::size_t>(this->filter_)] + " PUZZLES";
			draw_centered_text(
				list,
				resources,
				eff_mono,
				labrador::RectangleF(panel.x + 12.0f, panel.y + 98.0f, panel.width - 24.0f, 22.0f),
				empty_title,
				pal.accent);
			draw_centered_text(
				list,
				resources,
				eff_small,
				labrador::RectangleF(panel.x + 12.0f, panel.y + 128.0f, panel.width - 24.0f, 18.0f),
				"Try another difficulty tab.",
				pal.text_muted);
		}
		else
		{
			const std::size_t per_page = this->items_per_page();
			const std::size_t start = this->page_ * per_page;
			for (std::size_t slot = 0; slot < per_page; ++slot)
			{
				const std::size_t list_idx = start + slot;
				if (list_idx >= this->filtered_indices_.size())
				{
					break;
				}
				const std::size_t pack_idx = this->filtered_indices_[list_idx];
				if (pack_idx >= pack.puzzles.size())
				{
					continue;
				}
				const world::PuzzleDef& puzzle = pack.puzzles[pack_idx];
				const bool solved = world::is_puzzle_solved(save, puzzle.id);
				const bool has_par = (puzzle.par_actions > 0);
				const int best_actions = best_puzzle_actions(save, puzzle.id);
				const bool has_best = (best_actions >= 0);
				const bool par_achieved = world::is_puzzle_par_achieved(save, pack, puzzle.id);
				const bool selected = (slot == this->selected_slot_);
				const labrador::RectangleF card = puzzle_card_rect(slot);
				const bool is_survive = (puzzle.goal == rules::PuzzleGoal::survive);
				const labrador::Colour tier_col = difficulty_colour(puzzle.difficulty, pal);
				const labrador::Colour mode_col = goal_colour(puzzle.goal, pal);
				const labrador::Colour border = selected
					? pal.accent
					: (par_achieved ? pal.accent : (solved ? pal.success : (is_survive ? mode_col : pal.border)));
				const labrador::Colour fill = selected ? pal.panel_alt : pal.panel;

				draw_panel(list, card, border, fill, selected ? 2.0f : 1.5f);
				// Crisp left accent bar (distinct blue for unsolved SURVIVE puzzles).
				list.draw_rect(
					labrador::RectangleF(card.x + 2.0f, card.y + 2.0f, 3.0f, card.height - 4.0f),
					par_achieved ? pal.accent : (solved ? pal.success : (is_survive ? mode_col : tier_col)));

				// Row 1: Title + optional PAR & solved checkmark badges.
				const float title_x = card.x + 10.0f;
				const float title_max_w = (solved && par_achieved)
					? 152.0f
					: (solved ? 182.0f : 244.0f);
				draw_ui_text(
					list,
					mono_font,
					truncate_text(resources, mono_font, puzzle.title, title_max_w, cam_scale),
					labrador::Vector2F(title_x, card.y + 3.0f),
					solved ? (par_achieved ? pal.accent : pal.success) : (selected ? pal.accent : pal.text));

				if (solved && par_achieved)
				{
					const labrador::RectangleF par_badge(card.x + card.width - 96.0f, card.y + 3.0f, 34.0f, 15.0f);
					draw_pill(list, resources, eff_small, par_badge, "PAR", pal.accent, pal.panel_alt, pal.accent);

					const labrador::RectangleF badge(card.x + card.width - 58.0f, card.y + 3.0f, 50.0f, 15.0f);
					draw_panel(list, badge, pal.success, pal.panel_alt, 1.0f);
					draw_checkmark(
						list,
						labrador::Vector2F(badge.x + 4.0f, badge.y + 4.0f),
						1.0f,
						pal.success);
					draw_centered_text(
						list,
						resources,
						eff_small,
						labrador::RectangleF(badge.x + 12.0f, badge.y, badge.width - 14.0f, badge.height),
						"DONE",
						pal.success);
				}
				else if (solved)
				{
					const labrador::RectangleF badge(card.x + card.width - 66.0f, card.y + 3.0f, 58.0f, 15.0f);
					draw_panel(list, badge, pal.success, pal.panel_alt, 1.0f);
					draw_checkmark(
						list,
						labrador::Vector2F(badge.x + 5.0f, badge.y + 4.0f),
						1.0f,
						pal.success);
					draw_centered_text(
						list,
						resources,
						eff_small,
						labrador::RectangleF(badge.x + 14.0f, badge.y, badge.width - 16.0f, badge.height),
						"DONE",
						pal.success);
				}

				// Row 2: Explicit goal line tinted by goal kind (SURVIVE vs LETHAL).
				draw_ui_text(
					list,
					eff_small,
					truncate_text(resources, eff_small, format_goal_line(puzzle), 244.0f, cam_scale),
					labrador::Vector2F(title_x, card.y + 19.0f),
					mode_col);

				// Row 3: Short description.
				draw_ui_text(
					list,
					eff_small,
					truncate_text(resources, eff_small, puzzle.description, 244.0f, cam_scale),
					labrador::Vector2F(title_x, card.y + 32.0f),
					pal.text_muted);

				// Row 4: SURVIVE/LETHAL badge, tier pill, optional PAR/best-action pill, and reward badge.
				const bool show_action_pill = (has_par || has_best);
				const float pill_gap = show_action_pill ? 3.0f : 4.0f;
				const char* mode_label = goal_badge_label(puzzle.goal);
				const float mode_text_w = measure_ui_text(resources, eff_small, mode_label, cam_scale).x;
				const float mode_w = std::clamp(std::ceil(mode_text_w) + 16.0f, 44.0f, 70.0f);
				const labrador::RectangleF mode_pill(title_x, card.y + 46.0f, mode_w, 16.0f);
				draw_panel(list, mode_pill, mode_col, pal.bg, 1.0f);
				draw_goal_glyph(
					list,
					puzzle.goal,
					labrador::Vector2F(mode_pill.x + 4.0f, mode_pill.y + 5.0f),
					mode_col);
				draw_centered_text(
					list,
					resources,
					eff_small,
					labrador::RectangleF(
						mode_pill.x + 10.0f, mode_pill.y, mode_pill.width - 12.0f, mode_pill.height),
					truncate_text(
						resources,
						eff_small,
						mode_label,
						std::max(12.0f, mode_pill.width - 12.0f),
						cam_scale),
					mode_col);

				const float tier_w = show_action_pill ? 34.0f : 40.0f;
				const labrador::RectangleF tier_pill(title_x + mode_w + pill_gap, card.y + 46.0f, tier_w, 16.0f);
				draw_pill(
					list,
					resources,
					eff_small,
					tier_pill,
					difficulty_short_label(puzzle.difficulty),
					tier_col,
					pal.bg,
					tier_col);

				const float card_right = card.x + card.width - 8.0f;
				float reward_left_x = tier_pill.x + tier_pill.width + pill_gap;
				if (show_action_pill)
				{
					std::string action_text;
					float min_action_w = 50.0f;
					labrador::Colour action_col = pal.text;
					labrador::Colour action_border = pal.border;
					if (has_par && has_best)
					{
						action_text = "BEST " + std::to_string(best_actions) + "/" + std::to_string(puzzle.par_actions);
						min_action_w = 64.0f;
						if (par_achieved)
						{
							action_col = pal.accent;
							action_border = pal.accent;
						}
					}
					else if (has_par)
					{
						action_text = "PAR " + std::to_string(puzzle.par_actions);
						min_action_w = 46.0f;
						action_col = pal.accent;
						action_border = pal.accent;
					}
					else
					{
						action_text = "BEST " + std::to_string(best_actions);
						min_action_w = 50.0f;
					}
					const float action_text_w =
						std::ceil(measure_ui_text(resources, eff_small, action_text, cam_scale).x) + 8.0f;
					const float max_action_w =
						std::max(36.0f, (card_right - reward_left_x) - pill_gap - 44.0f);
					const float eff_min_action_w = std::min(min_action_w, max_action_w);
					const float action_w = std::clamp(action_text_w, eff_min_action_w, max_action_w);
					const labrador::RectangleF action_pill(reward_left_x, card.y + 46.0f, action_w, 16.0f);
					draw_pill(
						list,
						resources,
						eff_small,
						action_pill,
						action_text,
						action_border,
						pal.bg,
						action_col);
					reward_left_x = action_pill.x + action_pill.width + pill_gap;
				}

				const float reward_w = show_action_pill
					? std::max(40.0f, card_right - reward_left_x)
					: std::min(120.0f, std::max(40.0f, card_right - reward_left_x));
				const labrador::RectangleF reward_pill(
					card_right - reward_w,
					card.y + 46.0f,
					reward_w,
					16.0f);
				if (solved)
				{
					draw_pill(
						list,
						resources,
						eff_small,
						reward_pill,
						"CLAIMED",
						pal.success,
						pal.bg,
						pal.success);
				}
				else
				{
					const std::string reward_text = format_reward_label(
						resources,
						eff_small,
						puzzle.reward_currency,
						pack.currency_name,
						reward_pill.width - 8.0f,
						cam_scale);
					const labrador::Colour r_col =
						(puzzle.reward_currency > 0) ? pal.accent : pal.text_muted;
					draw_pill(
						list,
						resources,
						eff_small,
						reward_pill,
						reward_text,
						r_col,
						pal.bg,
						r_col);
				}

				if (selected && this->session_->last_ui_input().show_focus_ring())
				{
					draw_focus_ring(list, card, pal, focus_pulse);
				}
			}
		}

		// Optional toast feedback banner.
		if (this->toast_timer_ > 0.0f && !this->toast_text_.empty())
		{
			const labrador::RectangleF toast = offset_rect_y(toast_rect, eh);
			const labrador::Colour toast_col = this->toast_is_success_ ? pal.success : pal.accent;
			draw_panel(list, toast, toast_col, pal.bg, 1.5f);
			draw_centered_text(
				list,
				resources,
				eff_small,
				toast,
				truncate_text(resources, eff_small, this->toast_text_, toast.width - 12.0f, cam_scale),
				toast_col);
		}

		// Pagination & Back controls anchored to adaptive bottom.
		const std::size_t pages = this->total_pages();
		const bool multi_page = (pages > 1);
		draw_button(
			list,
			resources,
			eff_mono,
			offset_rect_y(prev_page_btn, eh),
			"<",
			pal,
			multi_page);
		draw_centered_text(
			list,
			resources,
			eff_mono,
			offset_rect_y(page_label_rect, eh),
			std::to_string(this->page_ + 1) + " / " + std::to_string(pages),
			pal.text);
		draw_button(
			list,
			resources,
			eff_mono,
			offset_rect_y(next_page_btn, eh),
			">",
			pal,
			multi_page);
		draw_button(
			list,
			resources,
			eff_mono,
			offset_rect_y(back_btn, eh),
			"BACK",
			pal);
		this->session_->draw_status_banner(list, resources, this->view_height_);
	}
}
