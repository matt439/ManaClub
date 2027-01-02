#include "game/states/replay_state.h"

#include "engine/core/state_context.h"
#include "engine/input/keyboard.h"
#include "engine/render/render_resources.h"
#include "game/duel_hud.h"
#include "game/duel_layout.h"
#include "game/states/duel_state.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstring>
#include <exception>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace manaclub::game
{
namespace
{
	template <std::size_t Cap>
	struct FixedBuf
	{
		char data[Cap]{};
		std::size_t len = 0;

		void push(std::string_view s) noexcept
		{
			const std::size_t n = std::min(s.size(), Cap - this->len);
			if (n > 0u)
			{
				std::memcpy(this->data + this->len, s.data(), n);
				this->len += n;
			}
		}

		template <typename Int>
		void push_int(Int v) noexcept
		{
			const auto res = std::to_chars(this->data + this->len, this->data + Cap, v);
			if (res.ec == std::errc{})
			{
				this->len = static_cast<std::size_t>(res.ptr - this->data);
			}
		}

		std::string_view view() const noexcept
		{
			return std::string_view(this->data, this->len);
		}
	};

	constexpr std::size_t browser_per_page = 5u;
	constexpr float dock_height = 84.0f;

	ReplayState::WhatIfLaunchCallback& default_what_if_slot() noexcept
	{
		static ReplayState::WhatIfLaunchCallback slot{};
		return slot;
	}

	// Browser layout rects (288x512 baseline, bottom anchored by extra height eh).
	const labrador::RectangleF browser_header_rect(10.0f, 8.0f, 268.0f, 34.0f);
	const labrador::RectangleF browser_prev_btn(12.0f, 412.0f, 58.0f, 34.0f);
	const labrador::RectangleF browser_page_rect(76.0f, 412.0f, 136.0f, 34.0f);
	const labrador::RectangleF browser_next_btn(218.0f, 412.0f, 58.0f, 34.0f);
	const labrador::RectangleF browser_back_btn(12.0f, 456.0f, 264.0f, 42.0f);

	labrador::RectangleF browser_row_rect(std::size_t slot) noexcept
	{
		return labrador::RectangleF(10.0f, 50.0f + static_cast<float>(slot) * 70.0f, 268.0f,
									64.0f);
	}

	labrador::RectangleF browser_load_btn(std::size_t slot) noexcept
	{
		const labrador::RectangleF row = browser_row_rect(slot);
		return labrador::RectangleF(row.x + row.width - 96.0f, row.y + 34.0f, 48.0f, 24.0f);
	}

	labrador::RectangleF browser_del_btn(std::size_t slot) noexcept
	{
		const labrador::RectangleF row = browser_row_rect(slot);
		return labrador::RectangleF(row.x + row.width - 44.0f, row.y + 34.0f, 38.0f, 24.0f);
	}

	// Anchored viewer scrubber dock (height = 84px at bottom of view_height_).
	struct ScrubberRects
	{
		labrador::RectangleF panel;
		labrador::RectangleF list_btn;
		labrador::RectangleF coach_btn;
		labrador::RectangleF what_if_btn;
		labrador::RectangleF counter_rect;
		labrador::RectangleF track_hit;
		labrador::RectangleF track_bar;
		labrador::RectangleF start_btn;
		labrador::RectangleF prev_btn;
		labrador::RectangleF play_btn;
		labrador::RectangleF next_btn;
		labrador::RectangleF end_btn;
	};

	ScrubberRects compute_scrubber_rects(float view_height) noexcept
	{
		const float dy = std::max(0.0f, view_height - dock_height);
		ScrubberRects r;
		r.panel = labrador::RectangleF(0.0f, dy, logical_width, dock_height);
		r.list_btn = labrador::RectangleF(4.0f, dy + 4.0f, 42.0f, 20.0f);
		r.coach_btn = labrador::RectangleF(50.0f, dy + 4.0f, 54.0f, 20.0f);
		r.what_if_btn = labrador::RectangleF(108.0f, dy + 4.0f, 68.0f, 20.0f);
		r.counter_rect = labrador::RectangleF(180.0f, dy + 4.0f, 104.0f, 20.0f);
		r.track_hit = labrador::RectangleF(6.0f, dy + 25.0f, logical_width - 12.0f, 20.0f);
		r.track_bar = labrador::RectangleF(10.0f, dy + 31.0f, logical_width - 20.0f, 8.0f);
		r.start_btn = labrador::RectangleF(4.0f, dy + 48.0f, 44.0f, 30.0f);
		r.prev_btn = labrador::RectangleF(52.0f, dy + 48.0f, 42.0f, 30.0f);
		r.play_btn = labrador::RectangleF(98.0f, dy + 48.0f, 92.0f, 30.0f);
		r.next_btn = labrador::RectangleF(194.0f, dy + 48.0f, 42.0f, 30.0f);
		r.end_btn = labrador::RectangleF(240.0f, dy + 48.0f, 44.0f, 30.0f);
		return r;
	}

	// Coach drawer rects (slides above scrubber dock).
	labrador::RectangleF coach_panel_rect(float eh) noexcept
	{
		return labrador::RectangleF(8.0f, 58.0f + std::floor(eh * 0.25f), 272.0f, 360.0f);
	}

	labrador::RectangleF coach_close_btn(float eh) noexcept
	{
		const labrador::RectangleF p = coach_panel_rect(eh);
		return labrador::RectangleF(p.x + p.width - 54.0f, p.y + 6.0f, 46.0f, 22.0f);
	}

	labrador::RectangleF coach_row_rect(std::size_t idx, float eh) noexcept
	{
		const labrador::RectangleF p = coach_panel_rect(eh);
		return labrador::RectangleF(p.x + 8.0f, p.y + 36.0f + static_cast<float>(idx) * 62.0f,
									p.width - 16.0f, 56.0f);
	}

	std::string format_outcome_badge(const ReplayMetadata& meta)
	{
		if (meta.is_draw)
		{
			return "DRAW";
		}
		if (meta.winner.has_value())
		{
			return (*meta.winner == 0) ? "WIN" : "LOSS";
		}
		return "END";
	}

	std::string format_mode_tag(std::string_view mode)
	{
		if (mode.empty())
		{
			return "DUEL";
		}
		std::string out;
		out.reserve(mode.size());
		for (const char ch : mode)
		{
			if (ch == '_' || ch == '-')
			{
				out.push_back(' ');
			}
			else if (ch >= 'a' && ch <= 'z')
			{
				out.push_back(static_cast<char>(ch - ('a' - 'A')));
			}
			else
			{
				out.push_back(ch);
			}
		}
		return out;
	}

	std::string format_command_short(const rules::MatchCommand& cmd)
	{
		switch (cmd.kind)
		{
		case rules::CommandKind::mulligan_hand:
			return "Mulligan";
		case rules::CommandKind::keep_hand:
			return "Keep hand";
		case rules::CommandKind::put_hand_card_on_bottom:
			return "Bottom card";
		case rules::CommandKind::play_land:
			return "Play land";
		case rules::CommandKind::tap_land_for_mana:
			return "Tap mana";
		case rules::CommandKind::undo_last_land_tap:
			return "Undo tap";
		case rules::CommandKind::undo_all_manual_land_taps:
			return "Undo taps";
		case rules::CommandKind::undo_last_action:
			return "Undo";
		case rules::CommandKind::cast_spell:
			return "Cast spell";
		case rules::CommandKind::cast_flashback:
			return "Flashback";
		case rules::CommandKind::cycle_card:
			return "Cycle";
		case rules::CommandKind::activate_ability:
			return "Ability";
		case rules::CommandKind::activate_equip:
			return "Equip";
		case rules::CommandKind::declare_attackers:
			return cmd.attacker_ids.empty() ? "No attacks" : "Attack";
		case rules::CommandKind::declare_blockers:
			return cmd.blocks.empty() ? "No blocks" : "Block";
		case rules::CommandKind::order_blockers:
			return "Order blockers";
		case rules::CommandKind::choose_trigger_target:
			return "Trigger target";
		case rules::CommandKind::resolve_forced_sacrifice:
			return "Sacrifice";
		case rules::CommandKind::resolve_forced_discard:
			return "Discard";
		case rules::CommandKind::resolve_land_fetch:
			return "Fetch land";
		case rules::CommandKind::resolve_scry_choice:
			return cmd.flag ? "Scry bottom" : "Scry top";
		case rules::CommandKind::pass_priority:
			return "Pass";
		case rules::CommandKind::discard_card:
			return "Cleanup discard";
		case rules::CommandKind::set_phase_stop:
			return "Phase stop";
		case rules::CommandKind::set_auto_pass_mode:
			return "Auto-pass";
		case rules::CommandKind::cast_escape:
			return "Escape";
		case rules::CommandKind::cast_adventure_exile:
			return "Adventure cast";
		case rules::CommandKind::activate_loyalty_ability:
			return "Loyalty ability";
		}
		return "Action";
	}
} // namespace

ReplayState::ReplayState(std::shared_ptr<GameSession> session, WhatIfLaunchCallback on_what_if)
	: session_(std::move(session)), on_what_if_(std::move(on_what_if)), mode_(Mode::browser),
	  opened_directly_in_viewer_(false)
{
	if (this->session_ == nullptr)
	{
		throw std::invalid_argument("ReplayState requires a non-null GameSession.");
	}
}

ReplayState::ReplayState(std::shared_ptr<GameSession> session, std::string replay_id,
						 WhatIfLaunchCallback on_what_if)
	: session_(std::move(session)), on_what_if_(std::move(on_what_if)), mode_(Mode::viewer),
	  opened_directly_in_viewer_(true), pending_replay_id_(std::move(replay_id))
{
	if (this->session_ == nullptr)
	{
		throw std::invalid_argument("ReplayState requires a non-null GameSession.");
	}
}

ReplayState::ReplayState(std::shared_ptr<GameSession> session, ReplayEnvelope envelope,
						 WhatIfLaunchCallback on_what_if)
	: session_(std::move(session)), on_what_if_(std::move(on_what_if)), mode_(Mode::viewer),
	  opened_directly_in_viewer_(true), has_pending_envelope_(true),
	  pending_envelope_(std::move(envelope))
{
	if (this->session_ == nullptr)
	{
		throw std::invalid_argument("ReplayState requires a non-null GameSession.");
	}
}

void ReplayState::set_default_what_if_callback(WhatIfLaunchCallback cb)
{
	default_what_if_slot() = std::move(cb);
}

const ReplayState::WhatIfLaunchCallback& ReplayState::default_what_if_callback() noexcept
{
	return default_what_if_slot();
}

void ReplayState::init()
{
	this->last_reload_gen_ = this->session_->reload_generation();
	this->last_large_text_mode_ = large_text_mode();
	this->session_->stop_rumble();
	this->refresh_view();
	this->catalog_ = rules::CardCatalog(this->session_->pack.cards);
	this->reload_browser_list();

	if (this->has_pending_envelope_)
	{
		this->has_pending_envelope_ = false;
		if (!this->load_envelope(std::move(this->pending_envelope_)))
		{
			this->mode_ = Mode::browser;
			this->session_->show_status_banner(
				this->load_error_.empty() ? "Replay could not be loaded." : this->load_error_, 3.0f,
				true);
		}
	}
	else if (!this->pending_replay_id_.empty())
	{
		const std::string rid = std::move(this->pending_replay_id_);
		this->pending_replay_id_.clear();
		if (!this->open_replay_by_id(rid))
		{
			this->mode_ = Mode::browser;
			this->session_->show_status_banner(
				this->load_error_.empty() ? "Replay could not be loaded." : this->load_error_, 3.0f,
				true);
		}
	}
	else
	{
		this->mode_ = Mode::browser;
	}

	this->session_->announce_accessibility(
		this->mode_ == Mode::browser ? "Saved Replays" : "Replay Viewer", false);
}

void ReplayState::on_resume()
{
	this->refresh_view();
	this->session_->sync_post_fx();
	if (this->mode_ == Mode::browser)
	{
		this->reload_browser_list();
	}
}

void ReplayState::on_activated()
{
	if (this->session_ != nullptr)
	{
		this->session_->set_focus_muted(false);
	}
}

void ReplayState::on_deactivated()
{
	if (this->session_ != nullptr)
	{
		this->session_->stop_rumble();
		this->session_->set_focus_muted(true);
	}
}

void ReplayState::on_window_size_changed(int width, int height)
{
	if (this->session_ != nullptr)
	{
		this->session_->on_window_size_changed(width, height);
	}
	this->refresh_view();
	this->view_cache_dirty_ = true;
}

void ReplayState::refresh_view()
{
	const PortraitView view = this->session_->portrait_view();
	this->viewport_ = view.viewport;
	this->camera_ = view.camera;
	this->view_height_ = view.logical_h;
}

void ReplayState::reload_browser_list()
{
	this->saved_replays_ = list_saved_replays(this->session_->pack.id);
	const std::size_t pages = this->browser_total_pages();
	if (this->browser_page_ >= pages)
	{
		this->browser_page_ = pages - 1u;
	}
	const std::size_t start = this->browser_page_ * browser_per_page;
	const std::size_t visible =
		(this->saved_replays_.size() > start)
			? std::min(browser_per_page, this->saved_replays_.size() - start)
			: 0u;
	if (visible == 0u)
	{
		this->browser_cursor_ = 0u;
	}
	else if (this->browser_cursor_ >= visible)
	{
		this->browser_cursor_ = visible - 1u;
	}
}

std::size_t ReplayState::browser_total_pages() const noexcept
{
	if (this->saved_replays_.empty())
	{
		return 1u;
	}
	return (this->saved_replays_.size() + browser_per_page - 1u) / browser_per_page;
}

bool ReplayState::open_replay_by_id(const std::string& replay_id)
{
	std::string err;
	std::optional<ReplayEnvelope> loaded =
		load_replay_envelope(this->session_->pack, replay_id, &err);
	if (!loaded.has_value())
	{
		this->load_error_ = err.empty() ? ("Failed to load replay '" + replay_id + "'.") : err;
		return false;
	}
	return this->load_envelope(std::move(*loaded));
}

bool ReplayState::load_envelope(ReplayEnvelope envelope)
{
	try
	{
		validate_replay_envelope(envelope, this->session_->pack);
	}
	catch (const std::exception& err)
	{
		this->load_error_ =
			err.what()[0] != '\0' ? std::string(err.what()) : "Invalid replay envelope.";
		return false;
	}

	this->envelope_ = std::move(envelope);
	this->catalog_ = rules::CardCatalog(this->session_->pack.cards);
	this->load_error_.clear();
	this->playing_ = false;
	this->playback_timer_ = 0.0f;
	this->scrubbing_ = false;
	this->coach_open_ = false;
	this->coach_analyzed_ = false;
	this->blunders_.clear();
	this->coach_cursor_ = 0u;
	this->inspected_card_id_.reset();
	this->inspected_perm_id_ = -1;
	this->mode_ = Mode::viewer;

	this->build_checkpoints();
	this->seek_to(0u);
	if (!this->load_error_.empty())
	{
		this->session_->show_status_banner(this->load_error_, 3.5f, true);
		this->session_->announce_accessibility(this->load_error_, true);
	}
	return true;
}

void ReplayState::build_checkpoints()
{
	this->checkpoints_.clear();
	this->max_reachable_cmd_ = 0u;

	this->initial_state_ = reconstruct_initial_match(this->envelope_);
	this->checkpoints_.reserve((this->envelope_.commands.size() / checkpoint_interval) + 1u);

	rules::MatchState cursor;
	rules::copy_for_sim(this->initial_state_, cursor);
	cursor.player_controls = this->initial_state_.player_controls;
	this->checkpoints_.push_back(this->initial_state_);

	for (std::size_t i = 0; i < this->envelope_.commands.size(); ++i)
	{
		if (!rules::apply_command(cursor, this->catalog_, this->envelope_.commands[i]))
		{
			FixedBuf<64> msg;
			msg.push("Replay stopped at command ");
			msg.push_int(i + 1u);
			msg.push(".");
			this->load_error_.assign(msg.data, msg.len);
			break;
		}
		this->max_reachable_cmd_ = i + 1u;
		if (((i + 1u) % checkpoint_interval) == 0u)
		{
			rules::MatchState snap;
			rules::copy_for_sim(cursor, snap);
			snap.player_controls = cursor.player_controls;
			this->checkpoints_.push_back(std::move(snap));
		}
	}
}

void ReplayState::seek_to(std::size_t target_cmd)
{
	if (this->checkpoints_.empty())
	{
		return;
	}
	const std::size_t clamped = std::min(target_cmd, this->max_reachable_cmd_);
	const std::size_t cp_idx =
		std::min(clamped / checkpoint_interval, this->checkpoints_.size() - 1u);
	const std::size_t start_cmd = cp_idx * checkpoint_interval;

	rules::copy_for_sim(this->checkpoints_[cp_idx], this->current_match_);
	this->current_match_.player_controls = this->checkpoints_[cp_idx].player_controls;
	std::size_t reached = start_cmd;
	for (std::size_t i = start_cmd; i < clamped && i < this->envelope_.commands.size(); ++i)
	{
		if (!rules::apply_command(this->current_match_, this->catalog_, this->envelope_.commands[i]))
		{
			FixedBuf<64> msg;
			msg.push("Replay stopped at command ");
			msg.push_int(i + 1u);
			msg.push(".");
			this->load_error_.assign(msg.data, msg.len);
			this->session_->show_status_banner(this->load_error_, 3.5f, true);
			break;
		}
		reached = i + 1u;
	}
	this->current_cmd_ = reached;
	this->view_cache_dirty_ = true;
	this->refresh_view_cache();
}

void ReplayState::step_command(int delta)
{
	if (delta < 0)
	{
		const std::size_t mag = static_cast<std::size_t>(-delta);
		const std::size_t next = (mag >= this->current_cmd_) ? 0u : (this->current_cmd_ - mag);
		if (next != this->current_cmd_)
		{
			this->seek_to(next);
		}
	}
	else if (delta > 0)
	{
		const std::size_t next =
			std::min(this->max_reachable_cmd_, this->current_cmd_ + static_cast<std::size_t>(delta));
		if (next != this->current_cmd_)
		{
			this->seek_to(next);
		}
	}
}

void ReplayState::toggle_playback()
{
	if (this->max_reachable_cmd_ == 0u)
	{
		return;
	}
	if (!this->playing_ && this->current_cmd_ >= this->max_reachable_cmd_)
	{
		this->seek_to(0u);
	}
	this->playing_ = !this->playing_;
	this->playback_timer_ = 0.0f;
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->session_->announce_accessibility(this->playing_ ? "Playback started" : "Playback paused",
										   false);
}

void ReplayState::toggle_coach_drawer()
{
	this->playing_ = false;
	this->coach_open_ = !this->coach_open_;
	if (this->coach_open_)
	{
		this->ensure_coach_analysis();
		this->coach_cursor_ = 0u;
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->session_->announce_accessibility(
			this->blunders_.empty()
				? "Coach drawer: no major blunders found"
				: ("Coach drawer: " + std::to_string(this->blunders_.size()) + " moments"),
			false);
	}
	else
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
	}
}

void ReplayState::ensure_coach_analysis()
{
	if (this->coach_analyzed_)
	{
		return;
	}
	this->coach_analyzed_ = true;
	this->blunders_ = rules::analyze_match_blunders(
		this->initial_state_,
		std::span<const rules::MatchCommand>(this->envelope_.commands.data(),
											 this->max_reachable_cmd_),
		this->catalog_, 0, 5u, 120);
}

void ReplayState::trigger_what_if()
{
	this->playing_ = false;
	rules::MatchState branch_state;
	rules::copy_for_sim(this->current_match_, branch_state);
	branch_state.player_controls = this->current_match_.player_controls;
	if (this->on_what_if_)
	{
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->on_what_if_(branch_state, this->envelope_.meta, this->current_cmd_);
		return;
	}
	const WhatIfLaunchCallback& default_cb = default_what_if_slot();
	if (default_cb)
	{
		this->session_->audio.play_sfx(SfxId::ui_tap);
		default_cb(branch_state, this->envelope_.meta, this->current_cmd_);
		return;
	}
	this->session_->audio.play_sfx(SfxId::ui_tap);
	if (this->context() != nullptr)
	{
		DuelState::set_pending_what_if_match(branch_state, this->envelope_.meta.opp_name,
											 this->envelope_.meta.opp_deck_name,
											 this->envelope_.meta.replay_id);
		if (auto pending = DuelState::consume_pending_what_if_match())
		{
			this->context()->push(DuelState::create_what_if(this->session_, std::move(*pending)));
			return;
		}
	}
	this->session_->show_status_banner(
		"What-If branch ready (T" + std::to_string(this->current_match_.turn_number) + " cmd " +
			std::to_string(this->current_cmd_) + ")",
		2.4f, false);
	this->session_->announce_accessibility("What-If branch prepared", false);
}

void ReplayState::return_to_browser_or_pop()
{
	this->playing_ = false;
	this->coach_open_ = false;
	this->inspected_card_id_.reset();
	this->session_->audio.play_sfx(SfxId::ui_back);
	if (this->mode_ == Mode::viewer && !this->opened_directly_in_viewer_)
	{
		this->mode_ = Mode::browser;
		this->reload_browser_list();
		this->session_->announce_accessibility("Saved Replays", false);
		return;
	}
	this->session_->stop_rumble();
	this->context()->pop();
}

void ReplayState::refresh_view_cache()
{
	if (!this->session_ || !this->session_->app)
	{
		return;
	}
	const labrador::RenderResources* resources = this->session_->app->render_resources();
	const PaletteColours pal = this->session_->effective_palette();

	DuelViewBuildInput input;
	input.match = &this->current_match_;
	input.catalog = &this->catalog_;
	input.pack = &this->session_->pack;
	input.save = &this->session_->save;
	input.palette = &pal;
	input.target_flow = &this->empty_target_flow_;
	input.modals = &this->empty_modals_;
	input.resources = resources;
	input.small_font = this->session_->small_font;
	input.human_seat = 0;
	input.seat0_is_ai = true;
	input.seat1_is_ai = true;
	input.spectator_mode = true;
	input.spectator_paused = !this->playing_;
	input.spectator_peek_hands = true;
	input.reload_generation = this->session_->reload_generation();
	input.view_height = this->view_height_;
	input.camera_scale = this->camera_.scale;
	input.large_text = large_text_mode();
	input.colorblind = colorblind_mode();
	input.high_contrast = high_contrast_mode();
	input.sync_wrapped_log = false;

	build_duel_view_cache(input, this->view_cache_);
	this->view_cache_dirty_ = false;
}

void ReplayState::open_inspector_for(const std::string& card_id, int perm_id)
{
	const rules::CardDef* def = this->catalog_.find(card_id);
	if (def == nullptr)
	{
		return;
	}
	this->inspected_card_id_ = card_id;
	this->inspected_perm_id_ = perm_id;
	this->inspector_scroll_ = 0.0f;
	if (this->session_->app != nullptr && this->session_->app->render_resources() != nullptr)
	{
		const labrador::RenderResources& resources = *this->session_->app->render_resources();
		this->wrapped_rules_ =
			wrap_utf8_text(resources, route_accessible_font(this->session_->mono_font),
						   def->rules_text, 218.0f, this->camera_.scale);
		this->wrapped_flavor_ =
			wrap_utf8_text(resources, route_accessible_font(this->session_->small_font),
						   def->flavor_text, 218.0f, this->camera_.scale);
	}
	this->session_->audio.play_sfx(SfxId::ui_tap);
}

void ReplayState::close_inspector()
{
	this->inspected_card_id_.reset();
	this->inspected_perm_id_ = -1;
	this->session_->audio.play_sfx(SfxId::ui_back);
}

labrador::RectangleF ReplayState::dock_hand_rect(const labrador::RectangleF& raw_rect,
												 const DuelLayoutRects& layout,
												 float dock_y) const noexcept
{
	const float avail_top = layout.banner_strip.y + layout.banner_strip.height + 2.0f;
	const float avail_h = std::max(0.0f, dock_y - avail_top);
	const float card_h = std::min(raw_rect.height, std::max(40.0f, avail_h - 4.0f));
	const float clamped_y =
		std::clamp(raw_rect.y, avail_top, std::max(avail_top, dock_y - card_h - 2.0f));
	return labrador::RectangleF(raw_rect.x, clamped_y, raw_rect.width, card_h);
}

labrador::Colour ReplayState::blunder_colour(const std::string& category,
											 const PaletteColours& pal) const noexcept
{
	if (category == "MISSED LETHAL")
	{
		return pal.danger;
	}
	if (category == "COMBAT BLUNDER")
	{
		return labrador::Colour(242, 140, 56);
	}
	if (category == "MANA EFFICIENCY")
	{
		return pal.mana_colors[1];
	}
	return pal.accent;
}

void ReplayState::update(float dt)
{
	this->session_->poll_audio(dt);
	const std::uint64_t reload_gen = this->session_->reload_generation();
	const bool cur_large_text = large_text_mode();
	if (reload_gen != this->last_reload_gen_ || cur_large_text != this->last_large_text_mode_)
	{
		this->last_reload_gen_ = reload_gen;
		this->last_large_text_mode_ = cur_large_text;
		this->refresh_view();
		this->catalog_ = rules::CardCatalog(this->session_->pack.cards);
		this->view_cache_dirty_ = true;
		if (this->inspected_card_id_.has_value())
		{
			if (const rules::CardDef* def = this->catalog_.find(*this->inspected_card_id_))
			{
				if (this->session_->app != nullptr &&
					this->session_->app->render_resources() != nullptr)
				{
					const labrador::RenderResources& resources =
						*this->session_->app->render_resources();
					this->wrapped_rules_ =
						wrap_utf8_text(resources, route_accessible_font(this->session_->mono_font),
									   def->rules_text, 218.0f, this->camera_.scale);
					this->wrapped_flavor_ =
						wrap_utf8_text(resources, route_accessible_font(this->session_->small_font),
									   def->flavor_text, 218.0f, this->camera_.scale);
				}
			}
			else
			{
				this->inspected_card_id_.reset();
				this->inspected_perm_id_ = -1;
			}
		}
	}
	if (this->mode_ == Mode::viewer && this->view_cache_dirty_)
	{
		this->refresh_view_cache();
	}
	this->anim_time_ += dt;

	const PointerSnapshot ptr =
		this->pointer_.update(dt, *this->session_->app->mouse(), *this->session_->app->touch(),
							  this->camera_, this->viewport_);
	const bool pointer_active = ptr.pressed || ptr.held || ptr.released;
	const UiInputSnapshot ui = this->session_->poll_ui_input(dt, pointer_active);
	const labrador::Keyboard& kb = *this->session_->app->keyboard();

	if (this->mode_ == Mode::browser)
	{
		this->update_browser(dt, ptr, ui, kb);
	}
	else
	{
		this->update_viewer(dt, ptr, ui, kb);
	}
}

void ReplayState::update_browser(float /*dt*/, const PointerSnapshot& ptr,
								 const UiInputSnapshot& ui, const labrador::Keyboard& kb)
{
	const float eh = std::max(0.0f, this->view_height_ - logical_height);
	const bool tap_rel = effective_tap_released(ptr, this->session_->save.tap_only_mode);
	const labrador::Vector2F tap_pos = effective_tap_pos(ptr, this->session_->save.tap_only_mode);

	if (this->confirm_delete_id_.has_value())
	{
		const float mid_eh = std::floor(eh * 0.5f);
		const labrador::RectangleF cancel_btn(28.0f, 274.0f + mid_eh, 110.0f, 34.0f);
		const labrador::RectangleF del_btn(150.0f, 274.0f + mid_eh, 110.0f, 34.0f);
		if (ui.is_pressed(UiNavAction::cancel) || kb.pressed(labrador::Key::escape))
		{
			this->confirm_delete_id_.reset();
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}
		if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right))
		{
			this->confirm_focus_btn_ = 1 - this->confirm_focus_btn_;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			return;
		}
		if (ui.is_pressed(UiNavAction::confirm))
		{
			if (this->confirm_focus_btn_ == 1)
			{
				const std::string id = *this->confirm_delete_id_;
				this->confirm_delete_id_.reset();
				if (delete_saved_replay(this->session_->pack.id, id))
				{
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->session_->show_status_banner("Replay deleted.", 1.8f, false);
					this->reload_browser_list();
				}
			}
			else
			{
				this->confirm_delete_id_.reset();
				this->session_->audio.play_sfx(SfxId::ui_back);
			}
			return;
		}
		if (tap_rel)
		{
			if (contains(del_btn, tap_pos))
			{
				const std::string id = *this->confirm_delete_id_;
				this->confirm_delete_id_.reset();
				if (delete_saved_replay(this->session_->pack.id, id))
				{
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->session_->show_status_banner("Replay deleted.", 1.8f, false);
					this->reload_browser_list();
				}
			}
			else if (contains(cancel_btn, tap_pos))
			{
				this->confirm_delete_id_.reset();
				this->session_->audio.play_sfx(SfxId::ui_back);
			}
		}
		return;
	}

	if (ui.is_pressed(UiNavAction::cancel) || kb.pressed(labrador::Key::escape))
	{
		this->session_->stop_rumble();
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->context()->pop();
		return;
	}

	const std::size_t pages = this->browser_total_pages();
	const std::size_t start = this->browser_page_ * browser_per_page;
	const std::size_t visible =
		(this->saved_replays_.size() > start)
			? std::min(browser_per_page, this->saved_replays_.size() - start)
			: 0u;

	if (visible > 0u)
	{
		if (ui.is_pressed(UiNavAction::up))
		{
			this->browser_cursor_ = (this->browser_cursor_ + visible - 1u) % visible;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			return;
		}
		if (ui.is_pressed(UiNavAction::down))
		{
			this->browser_cursor_ = (this->browser_cursor_ + 1u) % visible;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			return;
		}
		if (ui.is_pressed(UiNavAction::alt_x))
		{
			const ReplayMetadata& meta = this->saved_replays_[start + this->browser_cursor_];
			this->confirm_delete_id_ = meta.replay_id;
			this->confirm_delete_label_ = meta.opp_name.empty() ? meta.replay_id : meta.opp_name;
			this->confirm_focus_btn_ = 0;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (ui.is_pressed(UiNavAction::confirm))
		{
			const std::string rid = this->saved_replays_[start + this->browser_cursor_].replay_id;
			if (this->open_replay_by_id(rid))
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else
			{
				this->session_->show_status_banner(this->load_error_, 2.5f, true);
			}
			return;
		}
	}

	if (pages > 1u)
	{
		if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::tab_prev))
		{
			this->browser_page_ = (this->browser_page_ + pages - 1u) % pages;
			this->browser_cursor_ = 0u;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (ui.is_pressed(UiNavAction::right) || ui.is_pressed(UiNavAction::tab_next))
		{
			this->browser_page_ = (this->browser_page_ + 1u) % pages;
			this->browser_cursor_ = 0u;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
	}

	if (!tap_rel)
	{
		return;
	}
	if (contains(offset_rect_y(browser_back_btn, eh), tap_pos))
	{
		this->session_->stop_rumble();
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->context()->pop();
		return;
	}
	if (pages > 1u)
	{
		if (contains(offset_rect_y(browser_prev_btn, eh), tap_pos))
		{
			this->browser_page_ = (this->browser_page_ + pages - 1u) % pages;
			this->browser_cursor_ = 0u;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (contains(offset_rect_y(browser_next_btn, eh), tap_pos))
		{
			this->browser_page_ = (this->browser_page_ + 1u) % pages;
			this->browser_cursor_ = 0u;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
	}
	for (std::size_t slot = 0; slot < visible; ++slot)
	{
		const ReplayMetadata& meta = this->saved_replays_[start + slot];
		if (contains(browser_del_btn(slot), tap_pos))
		{
			this->browser_cursor_ = slot;
			this->confirm_delete_id_ = meta.replay_id;
			this->confirm_delete_label_ = meta.opp_name.empty() ? meta.replay_id : meta.opp_name;
			this->confirm_focus_btn_ = 0;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (contains(browser_load_btn(slot), tap_pos) || contains(browser_row_rect(slot), tap_pos))
		{
			this->browser_cursor_ = slot;
			if (this->open_replay_by_id(meta.replay_id))
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else
			{
				this->session_->show_status_banner(this->load_error_, 2.5f, true);
			}
			return;
		}
	}
}

void ReplayState::update_viewer(float dt, const PointerSnapshot& ptr, const UiInputSnapshot& ui,
								const labrador::Keyboard& kb)
{
	const float eh = std::max(0.0f, this->view_height_ - logical_height);
	const ScrubberRects sr = compute_scrubber_rects(this->view_height_);
	const bool tap_rel = effective_tap_released(ptr, this->session_->save.tap_only_mode);
	const labrador::Vector2F tap_pos = effective_tap_pos(ptr, this->session_->save.tap_only_mode);

	if (this->inspected_card_id_.has_value())
	{
		if (ui.is_pressed(UiNavAction::cancel) || kb.pressed(labrador::Key::escape))
		{
			this->close_inspector();
			return;
		}
		if (ui.is_pressed(UiNavAction::up))
		{
			this->inspector_scroll_ = std::max(0.0f, this->inspector_scroll_ - 24.0f);
			return;
		}
		if (ui.is_pressed(UiNavAction::down))
		{
			this->inspector_scroll_ += 24.0f;
			return;
		}
		if (std::abs(ptr.wheel_delta) > 0.001f)
		{
			this->inspector_scroll_ =
				std::max(0.0f, this->inspector_scroll_ - ptr.wheel_delta * 20.0f);
			return;
		}
		if (tap_rel || ui.is_pressed(UiNavAction::confirm))
		{
			this->close_inspector();
		}
		return;
	}

	if (this->coach_open_)
	{
		if (ui.is_pressed(UiNavAction::cancel) || kb.pressed(labrador::Key::escape) ||
			kb.pressed(labrador::Key::c) || ui.is_pressed(UiNavAction::alt_y))
		{
			this->coach_open_ = false;
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}
		if (!this->blunders_.empty())
		{
			if (ui.is_pressed(UiNavAction::up))
			{
				this->coach_cursor_ =
					(this->coach_cursor_ + this->blunders_.size() - 1u) % this->blunders_.size();
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				return;
			}
			if (ui.is_pressed(UiNavAction::down))
			{
				this->coach_cursor_ = (this->coach_cursor_ + 1u) % this->blunders_.size();
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				return;
			}
			if (ui.is_pressed(UiNavAction::confirm))
			{
				const rules::BlunderMoment& m = this->blunders_[this->coach_cursor_];
				this->seek_to(m.command_index);
				this->coach_open_ = false;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->session_->show_status_banner("Jumped to T" + std::to_string(m.turn_number) +
													   " (" + m.category + ")",
												   2.0f, false);
				return;
			}
		}
		if (tap_rel)
		{
			if (contains(coach_close_btn(eh), tap_pos) || !contains(coach_panel_rect(eh), tap_pos))
			{
				this->coach_open_ = false;
				this->session_->audio.play_sfx(SfxId::ui_back);
				return;
			}
			for (std::size_t i = 0; i < this->blunders_.size(); ++i)
			{
				if (contains(coach_row_rect(i, eh), tap_pos))
				{
					const rules::BlunderMoment& m = this->blunders_[i];
					this->seek_to(m.command_index);
					this->coach_open_ = false;
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->session_->show_status_banner(
						"Jumped to T" + std::to_string(m.turn_number) + " (" + m.category + ")",
						2.0f, false);
					return;
				}
			}
		}
		return;
	}

	// Keyboard & Gamepad parity
	if (ui.is_pressed(UiNavAction::cancel) || kb.pressed(labrador::Key::escape))
	{
		this->return_to_browser_or_pop();
		return;
	}
	if (kb.pressed(labrador::Key::c) || ui.is_pressed(UiNavAction::alt_y))
	{
		this->toggle_coach_drawer();
		return;
	}
	if (kb.pressed(labrador::Key::home))
	{
		this->playing_ = false;
		this->seek_to(0u);
		this->session_->audio.play_sfx(SfxId::ui_tap);
		return;
	}
	if (kb.pressed(labrador::Key::end))
	{
		this->playing_ = false;
		this->seek_to(this->max_reachable_cmd_);
		this->session_->audio.play_sfx(SfxId::ui_tap);
		return;
	}
	if (kb.pressed(labrador::Key::left) || ui.is_pressed(UiNavAction::left))
	{
		this->playing_ = false;
		this->step_command(-1);
		this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
		return;
	}
	if (kb.pressed(labrador::Key::right) || ui.is_pressed(UiNavAction::right))
	{
		this->playing_ = false;
		this->step_command(1);
		this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
		return;
	}
	if (kb.pressed(labrador::Key::space) || ui.is_pressed(UiNavAction::confirm))
	{
		this->toggle_playback();
		return;
	}
	if (ui.is_pressed(UiNavAction::alt_x))
	{
		this->trigger_what_if();
		return;
	}

	// Auto-advance during playback
	if (this->playing_)
	{
		this->playback_timer_ += dt;
		if (this->playback_timer_ >= this->playback_interval_)
		{
			this->playback_timer_ -= this->playback_interval_;
			if (this->current_cmd_ < this->max_reachable_cmd_)
			{
				this->step_command(1);
			}
			else
			{
				this->playing_ = false;
			}
		}
	}

	// Scrubber drag/tap seeking
	auto seek_from_x = [&](float x)
	{
		if (this->max_reachable_cmd_ == 0u || sr.track_bar.width <= 1.0f)
		{
			return;
		}
		const float t = std::clamp((x - sr.track_bar.x) / sr.track_bar.width, 0.0f, 1.0f);
		const std::size_t idx =
			static_cast<std::size_t>(std::lround(t * static_cast<float>(this->max_reachable_cmd_)));
		if (idx == this->current_cmd_)
		{
			return;
		}
		this->seek_to(idx);
	};
	if (ptr.pressed && contains(sr.track_hit, ptr.pos))
	{
		this->scrubbing_ = true;
		this->playing_ = false;
		seek_from_x(ptr.pos.x);
		return;
	}
	if (this->scrubbing_)
	{
		if (ptr.held)
		{
			seek_from_x(ptr.pos.x);
			return;
		}
		this->scrubbing_ = false;
		seek_from_x(ptr.pos.x);
		this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
		return;
	}

	if (!tap_rel)
	{
		return;
	}

	// Scrubber bar buttons
	if (contains(sr.list_btn, tap_pos))
	{
		this->return_to_browser_or_pop();
		return;
	}
	if (contains(sr.coach_btn, tap_pos))
	{
		this->toggle_coach_drawer();
		return;
	}
	if (contains(sr.what_if_btn, tap_pos))
	{
		this->trigger_what_if();
		return;
	}
	if (contains(sr.start_btn, tap_pos))
	{
		this->playing_ = false;
		this->seek_to(0u);
		this->session_->audio.play_sfx(SfxId::ui_tap);
		return;
	}
	if (contains(sr.prev_btn, tap_pos))
	{
		this->playing_ = false;
		this->step_command(-1);
		this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
		return;
	}
	if (contains(sr.play_btn, tap_pos))
	{
		this->toggle_playback();
		return;
	}
	if (contains(sr.next_btn, tap_pos))
	{
		this->playing_ = false;
		this->step_command(1);
		this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
		return;
	}
	if (contains(sr.end_btn, tap_pos))
	{
		this->playing_ = false;
		this->seek_to(this->max_reachable_cmd_);
		this->session_->audio.play_sfx(SfxId::ui_tap);
		return;
	}

	// Tap any creature on board or card in hand to inspect
	if (this->view_cache_.valid)
	{
		for (const DuelCachedSlotData& slot : this->view_cache_.opp_slots)
		{
			if (contains(slot.slot.rect, tap_pos) && !slot.slot.card_id.empty())
			{
				this->open_inspector_for(slot.slot.card_id, slot.representative_perm_id);
				return;
			}
		}
		for (const DuelCachedSlotData& slot : this->view_cache_.plr_slots)
		{
			if (contains(slot.slot.rect, tap_pos) && !slot.slot.card_id.empty())
			{
				this->open_inspector_for(slot.slot.card_id, slot.representative_perm_id);
				return;
			}
		}
		const auto& p0 = this->current_match_.players[0];
		for (std::size_t i = this->view_cache_.hand_items.size(); i > 0u; --i)
		{
			const DuelCachedHandItem& item = this->view_cache_.hand_items[i - 1u];
			const labrador::RectangleF rect =
				this->dock_hand_rect(item.rect, this->view_cache_.layout, sr.panel.y);
			if (contains(rect, tap_pos) && item.hand_index < p0.hand.size())
			{
				this->open_inspector_for(p0.hand[item.hand_index], -1);
				return;
			}
		}
	}
}

void ReplayState::draw(labrador::Renderer& renderer) const
{
	renderer.set_view_count(1);
	labrador::DrawList list = renderer.view(0);
	if (!list.valid())
	{
		return;
	}
	const labrador::RenderResources& resources = *this->session_->app->render_resources();
	const PaletteColours pal = this->session_->effective_palette();
	const float eh = std::max(0.0f, this->view_height_ - logical_height);

	list.set_viewport(this->viewport_);
	list.set_camera(this->camera_);
	list.set_filter(labrador::TextureFilter::point);
	list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_), pal.bg);

	if (this->mode_ == Mode::browser)
	{
		this->draw_browser(list, resources, eh);
	}
	else
	{
		this->draw_viewer(list, resources, eh);
	}

	this->session_->draw_status_banner(list, resources, this->view_height_);
}

void ReplayState::draw_browser(labrador::DrawList& list, const labrador::RenderResources& resources,
							   float eh) const
{
	const PaletteColours pal = this->session_->effective_palette();
	const labrador::FontHandle title_font = this->session_->title_font;
	const labrador::FontHandle mono_font = this->session_->mono_font;
	const labrador::FontHandle small_font = this->session_->small_font;
	const labrador::FontHandle eff_small = route_accessible_font(small_font);
	const float cam_scale = this->camera_.scale;
	const float focus_pulse = this->session_->save.reduce_motion ? 0.0f : this->anim_time_;

	draw_panel(list, browser_header_rect, pal.accent, pal.panel, 2.0f);
	draw_foil_shimmer(list, browser_header_rect, this->anim_time_, this->session_->save.reduce_motion);
	draw_ui_text(list, title_font, "SAVED REPLAYS", labrador::Vector2F(18.0f, 13.0f), pal.accent);
	const std::string cap_label = std::to_string(this->saved_replays_.size()) + " / " +
								  std::to_string(max_saved_replays_per_pack);
	const float cw = measure_ui_text(resources, eff_small, cap_label, cam_scale).x;
	draw_ui_text(list, eff_small, cap_label,
				 labrador::Vector2F(browser_header_rect.x + browser_header_rect.width - cw - 8.0f,
									17.0f),
				 pal.text_muted);

	if (this->saved_replays_.empty())
	{
		const labrador::RectangleF empty_box(16.0f, 130.0f, 256.0f, 120.0f);
		draw_panel(list, empty_box, pal.border, pal.panel, 1.5f);
		draw_centered_text(list, resources, mono_font,
						   labrador::RectangleF(empty_box.x + 8.0f, empty_box.y + 30.0f,
												empty_box.width - 16.0f, 22.0f),
						   "NO SAVED REPLAYS", pal.accent);
		draw_centered_text(list, resources, eff_small,
						   labrador::RectangleF(empty_box.x + 12.0f, empty_box.y + 60.0f,
												empty_box.width - 24.0f, 34.0f),
						   "Complete a duel to auto-save.", pal.text_muted);
	}
	else
	{
		const std::size_t pages = this->browser_total_pages();
		const std::size_t safe_page = std::min(this->browser_page_, pages - 1u);
		const std::size_t start = safe_page * browser_per_page;
		const std::size_t visible = std::min(browser_per_page, this->saved_replays_.size() - start);
		for (std::size_t slot = 0; slot < visible; ++slot)
		{
			const ReplayMetadata& meta = this->saved_replays_[start + slot];
			const bool selected = (slot == this->browser_cursor_);
			const labrador::RectangleF row = browser_row_rect(slot);
			draw_panel(list, row, selected ? pal.accent : pal.border,
					   selected ? pal.panel_alt : pal.panel, selected ? 1.5f : 1.0f);

			const std::string opp = meta.opp_name.empty() ? meta.replay_id : meta.opp_name;
			draw_ui_text(list, mono_font,
						 truncate_text(resources, mono_font, opp, 198.0f, cam_scale),
						 labrador::Vector2F(row.x + 8.0f, row.y + 6.0f), pal.text);

			const std::string out_lbl = format_outcome_badge(meta);
			const labrador::Colour out_col =
				meta.is_draw ? pal.accent
							 : ((meta.winner.has_value() && *meta.winner == 0) ? pal.success
																			   : pal.danger);
			const labrador::RectangleF pill(row.x + row.width - 48.0f, row.y + 6.0f, 42.0f, 16.0f);
			draw_panel(list, pill, out_col, pal.bg, 1.0f);
			draw_centered_text(list, resources, small_font, pill, out_lbl, out_col);

			const std::string meta1 =
				format_mode_tag(meta.mode) + " | " +
				(meta.player_deck_name.empty() ? "Deck" : meta.player_deck_name);
			draw_ui_text(list, eff_small,
						 truncate_text(resources, eff_small, meta1, 158.0f, cam_scale),
						 labrador::Vector2F(row.x + 8.0f, row.y + 27.0f), pal.accent);

			const std::string meta2 =
				"T" + std::to_string(meta.turn_count) + " | " +
				std::to_string(meta.command_count) + " cmds";
			draw_ui_text(list, eff_small, meta2, labrador::Vector2F(row.x + 8.0f, row.y + 43.0f),
						 pal.text_muted);

			draw_button(list, resources, small_font, browser_load_btn(slot), "LOAD", pal, true,
						selected, selected);
			draw_button(list, resources, small_font, browser_del_btn(slot), "DEL", pal, true, false,
						false);

			if (selected && this->session_->last_ui_input().show_focus_ring() &&
				!this->confirm_delete_id_.has_value())
			{
				draw_focus_ring(list, row, pal, focus_pulse);
			}
		}

		const bool multi = pages > 1u;
		draw_button(list, resources, mono_font, offset_rect_y(browser_prev_btn, eh), "<", pal,
					multi);
		draw_centered_text(list, resources, eff_small, offset_rect_y(browser_page_rect, eh),
						   "PAGE " + std::to_string(safe_page + 1u) + " / " + std::to_string(pages),
						   pal.text);
		draw_button(list, resources, mono_font, offset_rect_y(browser_next_btn, eh), ">", pal,
					multi);
	}

	draw_button(list, resources, mono_font, offset_rect_y(browser_back_btn, eh), "BACK", pal);

	if (this->confirm_delete_id_.has_value())
	{
		this->draw_delete_confirm(list, resources, eh);
	}
}

void ReplayState::draw_delete_confirm(labrador::DrawList& list,
									  const labrador::RenderResources& resources, float eh) const
{
	const PaletteColours pal = this->session_->effective_palette();
	const labrador::FontHandle mono_font = this->session_->mono_font;
	const labrador::FontHandle small_font = route_accessible_font(this->session_->small_font);
	const float mid_eh = std::floor(eh * 0.5f);
	const float focus_pulse = this->session_->save.reduce_motion ? 0.0f : this->anim_time_;

	list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				   labrador::Colour::black.premultiplied(0.75f));
	const labrador::RectangleF box(16.0f, 200.0f + mid_eh, 256.0f, 120.0f);
	draw_panel(list, box, pal.danger, pal.panel, 2.0f);
	draw_centered_text(list, resources, mono_font,
					   labrador::RectangleF(box.x + 8.0f, box.y + 12.0f, box.width - 16.0f, 20.0f),
					   "DELETE REPLAY?", pal.danger);
	draw_centered_text(list, resources, small_font,
					   labrador::RectangleF(box.x + 10.0f, box.y + 38.0f, box.width - 20.0f, 24.0f),
					   truncate_text(resources, small_font, this->confirm_delete_label_, 224.0f,
									 this->camera_.scale),
					   pal.text);
	const labrador::RectangleF cancel_btn(28.0f, 274.0f + mid_eh, 110.0f, 34.0f);
	const labrador::RectangleF del_btn(150.0f, 274.0f + mid_eh, 110.0f, 34.0f);
	draw_button(list, resources, mono_font, cancel_btn, "CANCEL", pal);
	draw_button(list, resources, mono_font, del_btn, "DELETE", pal, true, false, true);
	if (this->session_->last_ui_input().show_focus_ring())
	{
		draw_focus_ring(list, this->confirm_focus_btn_ == 1 ? del_btn : cancel_btn, pal,
						focus_pulse);
	}
}

void ReplayState::draw_viewer(labrador::DrawList& list, const labrador::RenderResources& resources,
							  float eh) const
{
	const PaletteColours pal = this->session_->effective_palette();
	const labrador::FontHandle title_font = this->session_->title_font;
	const labrador::FontHandle mono_font = this->session_->mono_font;
	const labrador::FontHandle small_font = this->session_->small_font;
	const labrador::FontHandle eff_small = route_accessible_font(small_font);
	const PackAssets* assets = &this->session_->assets;
	const float cam_scale = this->camera_.scale;
	const bool reduce_motion = this->session_->save.reduce_motion;
	const ScrubberRects sr = compute_scrubber_rects(this->view_height_);

	if (!this->view_cache_.valid)
	{
		draw_centered_text(list, resources, mono_font,
						   labrador::RectangleF(12.0f, 200.0f, 264.0f, 40.0f), "REPLAY UNAVAILABLE",
						   pal.danger);
		draw_button(list, resources, mono_font, sr.play_btn, "BACK", pal);
		return;
	}

	const DuelViewCache& vc = this->view_cache_;
	const DuelLayoutRects& layout = vc.layout;
	const auto& p0 = this->current_match_.players[0];
	const auto& p1 = this->current_match_.players[1];

	// 1. Optional equipped playmat surface
	if (vc.has_playmat_cosmetic)
	{
		const float mat_top = layout.opp_bar.y + layout.opp_bar.height;
		const float mat_h = std::max(0.0f, layout.player_land_bar.y - mat_top);
		if (mat_h > 8.0f)
		{
			const labrador::RectangleF mat_rect(2.0f, mat_top + 1.0f, logical_width - 4.0f,
												mat_h - 2.0f);
			list.draw_rect(mat_rect, vc.playmat_secondary.premultiplied(0.65f));
			draw_panel(list, mat_rect, vc.playmat_accent.premultiplied(0.45f),
					   vc.playmat_primary.premultiplied(0.40f), 1.0f);
		}
	}

	// 2. Shared Duel Top Bar
	const std::string opp_name =
		this->envelope_.meta.opp_name.empty() ? "OPPONENT" : this->envelope_.meta.opp_name;
	draw_duel_top_bar(list, resources, mono_font, small_font, assets, layout, pal,
					  DuelHudTopBarModel{
						  opp_name,
						  {},
						  p1.life,
						  static_cast<int>(p1.hand.size()),
						  static_cast<int>(p1.library.size()),
						  static_cast<int>(p1.graveyard.size()),
						  static_cast<int>(p1.exile.size()),
						  false,
						  false,
						  false,
						  false,
						  false,
						  false,
						  vc.modifier_short_tag,
						  vc.opp_lands,
						  cam_scale,
						  vc.opp_support_count,
						  false,
						  false,
						  vc.projected_opp_delta,
						  vc.projected_opp_life,
						  vc.projected_opp_lethal,
						  this->anim_time_,
						  reduce_motion,
						  vc.opp_emblem_count,
						  true,
						  static_cast<int>(vc.opp_allies.size()),
					  });

	// 3. Shared Creature Slots & Batched Renderer
	for (const labrador::RectangleF& frame : vc.opp_slot_frames)
	{
		draw_panel(list, frame, pal.border.premultiplied(0.32f), pal.panel_alt.premultiplied(0.38f),
				   1.0f);
	}
	for (const labrador::RectangleF& frame : vc.plr_slot_frames)
	{
		draw_panel(list, frame, pal.border.premultiplied(0.32f), pal.panel_alt.premultiplied(0.38f),
				   1.0f);
	}

	this->scratch_deferred_text_.clear();
	auto draw_slots = [&](const std::vector<DuelCachedSlotData>& slots)
	{
		this->scratch_slot_batch_.clear();
		this->scratch_slot_batch_.reserve(slots.size());
		for (const DuelCachedSlotData& data : slots)
		{
			const rules::Permanent* perm =
				rules::find_permanent(this->current_match_, data.representative_perm_id);
			const rules::CardDef* def =
				(perm != nullptr) ? this->catalog_.find(perm->card_id) : nullptr;
			if (perm == nullptr || def == nullptr)
			{
				continue;
			}
			TileHighlight hl = TileHighlight::normal;
			if (data.is_attacking)
			{
				hl = TileHighlight::attacking;
			}
			else if (data.is_blocking)
			{
				hl = TileHighlight::blocking;
			}
			this->scratch_slot_batch_.push_back(CompactCreatureTileItem{
				data.slot.rect,
				perm,
				def,
				hl,
				0.0f,
				data.slot.is_token_stack ? &data.token_visual : nullptr,
				data.attached_count,
				false,
				data.foiled,
				labrador::Vector2F::zero,
			});
		}
		draw_compact_creature_tiles_batched(list, resources, small_font, this->scratch_slot_batch_,
											pal, assets, &this->current_match_, &this->catalog_,
											this->anim_time_, reduce_motion,
											&this->scratch_deferred_text_);
	};
	draw_slots(vc.opp_slots);
	draw_slots(vc.plr_slots);
	flush_deferred_ui_text(list, resources, this->scratch_deferred_text_);

	// 4. Shared Center Phase Bar (shows last/next command label)
	FixedBuf<64> status_buf;
	if (this->current_cmd_ > 0u && this->current_cmd_ <= this->envelope_.commands.size())
	{
		const rules::MatchCommand& prev_cmd = this->envelope_.commands[this->current_cmd_ - 1u];
		status_buf.push("S");
		status_buf.push_int(prev_cmd.player);
		status_buf.push(": ");
		status_buf.push(format_command_short(prev_cmd));
	}
	else if (this->current_cmd_ < this->envelope_.commands.size())
	{
		status_buf.push("NEXT: ");
		status_buf.push(format_command_short(this->envelope_.commands[this->current_cmd_]));
	}
	else
	{
		status_buf.push("START");
	}
	const std::string status(status_buf.view());
	draw_duel_center_bar(list, resources, mono_font, small_font, layout, pal,
						 DuelHudCenterBarModel{
							 this->current_match_.turn_number,
							 this->current_match_.active_player == 0,
							 this->current_match_.phase,
							 status,
							 false,
							 false,
							 this->current_match_.stack.size(),
							 cam_scale,
							 this->current_match_.priority_player == 0,
							 {},
							 true,
						 });

	// 5. Combat & Link Arrows
	for (const DuelLiveLinkArrow& lk : vc.live_links)
	{
		const labrador::Colour base_col =
			lk.is_stack ? (lk.is_harmful ? pal.danger : pal.accent) : pal.mana_colors[4];
		draw_pixel_arrow(list, lk.from, lk.to, base_col.premultiplied(0.75f),
						 lk.is_top_stack ? 1.5f : 1.0f);
	}

	// 6. Shared Player Land Strip & Player Status Bar
	draw_duel_land_strip(list, resources, small_font, layout, pal,
						 DuelHudLandStripModel{
							 vc.plr_lands,
							 &p0.mana_pool,
							 false,
							 vc.plr_land_totals.total,
							 vc.plr_land_totals.untapped,
							 vc.plr_land_totals.has_any_dual,
							 std::nullopt,
							 std::nullopt,
							 this->anim_time_,
							 reduce_motion,
							 vc.opp_emblem_count,
							 true,
						 });

	draw_duel_player_bar(list, resources, mono_font, small_font, layout, pal,
						 DuelHudPlayerBarModel{
							 p0.life,
							 static_cast<int>(p0.hand.size()),
							 static_cast<int>(p0.library.size()),
							 vc.player_support_count,
							 static_cast<int>(p0.exile.size()),
							 static_cast<int>(p0.graveyard.size()),
							 false,
							 false,
							 false,
							 false,
							 false,
							 false,
							 vc.projected_plr_delta,
							 vc.projected_plr_life,
							 vc.projected_plr_lethal,
							 this->anim_time_,
							 reduce_motion,
							 this->session_->save.equipped_card_back_id,
							 assets,
							 {},
							 "S0",
							 nullptr,
							 nullptr,
							 vc.plr_emblem_count,
							 true,
						 });

	// 7. Banner Strip: Seat 1 hand chips summary (compact peek view)
	draw_panel(list, layout.banner_strip, pal.accent, pal.panel_alt, 1.0f);
	FixedBuf<128> s1_buf;
	s1_buf.push("REPLAY S1 HAND (");
	s1_buf.push_int(p1.hand.size());
	s1_buf.push("): ");
	for (std::size_t i = 0; i < std::min<std::size_t>(p1.hand.size(), 3u); ++i)
	{
		if (i > 0u)
		{
			s1_buf.push(", ");
		}
		const rules::CardDef* hdef = this->catalog_.find(p1.hand[i]);
		s1_buf.push((hdef != nullptr) ? std::string_view(hdef->name)
									  : std::string_view(p1.hand[i]));
	}
	if (p1.hand.size() > 3u)
	{
		s1_buf.push(" +");
		s1_buf.push_int(p1.hand.size() - 3u);
	}
	draw_ui_text(list, eff_small,
				 truncate_text(resources, eff_small, s1_buf.view(), layout.banner_strip.width - 10.0f,
							   cam_scale),
				 labrador::Vector2F(layout.banner_strip.x + 5.0f, layout.banner_strip.y + 6.0f),
				 pal.accent);

	// 8. Seat 0 Hand Cards (clamped safely above scrubber dock)
	this->scratch_hand_batch_.clear();
	this->scratch_hand_batch_.reserve(vc.hand_items.size());
	for (const DuelCachedHandItem& item : vc.hand_items)
	{
		if (item.hand_index >= p0.hand.size())
		{
			continue;
		}
		const rules::CardDef* def = this->catalog_.find(p0.hand[item.hand_index]);
		if (def == nullptr)
		{
			continue;
		}
		this->scratch_hand_batch_.push_back(HandCardTileItem{
			this->dock_hand_rect(item.rect, layout, sr.panel.y),
			def,
			false,
			false,
			item.foiled,
			labrador::Vector2F::zero,
		});
	}
	draw_hand_card_tiles_batched(list, resources, small_font, this->scratch_hand_batch_, pal,
								 assets, this->anim_time_, reduce_motion);

	// 9. Anchored Bottom Scrubber Bar
	draw_panel(list, sr.panel, pal.accent, pal.panel, 1.5f);
	draw_button(list, resources, small_font, sr.list_btn,
				this->opened_directly_in_viewer_ ? "BACK" : "LIST", pal);
	FixedBuf<24> coach_buf;
	if (this->coach_analyzed_ && !this->blunders_.empty())
	{
		coach_buf.push("COACH:");
		coach_buf.push_int(this->blunders_.size());
	}
	else
	{
		coach_buf.push("COACH");
	}
	draw_button(list, resources, small_font, sr.coach_btn, coach_buf.view(), pal, true,
				this->coach_open_, !this->blunders_.empty());
	draw_button(list, resources, small_font, sr.what_if_btn, "WHAT-IF?", pal, true, false, true);

	FixedBuf<48> readout_buf;
	readout_buf.push("T");
	readout_buf.push_int(this->current_match_.turn_number);
	readout_buf.push(" ");
	readout_buf.push_int(this->current_cmd_);
	readout_buf.push("/");
	readout_buf.push_int(this->max_reachable_cmd_);
	draw_panel(list, sr.counter_rect, pal.border, pal.bg, 1.0f);
	draw_centered_text(list, resources, small_font, sr.counter_rect, readout_buf.view(), pal.accent);

	// Progress track + colored blunder tick markers
	draw_panel(list, sr.track_bar, pal.border, pal.bg, 1.0f);
	const float denom = std::max(1.0f, static_cast<float>(this->max_reachable_cmd_));
	const float prog =
		std::clamp(static_cast<float>(this->current_cmd_) / denom, 0.0f, 1.0f);
	const float fill_w = (sr.track_bar.width - 2.0f) * prog;
	if (fill_w > 0.0f)
	{
		list.draw_rect(labrador::RectangleF(sr.track_bar.x + 1.0f, sr.track_bar.y + 1.0f, fill_w,
											sr.track_bar.height - 2.0f),
					   pal.accent.premultiplied(0.75f));
	}
	for (const rules::BlunderMoment& m : this->blunders_)
	{
		const float mt = std::clamp(static_cast<float>(m.command_index) / denom, 0.0f, 1.0f);
		const float tx = std::floor(sr.track_bar.x + 1.0f + (sr.track_bar.width - 4.0f) * mt);
		list.draw_rect(labrador::RectangleF(tx, sr.track_bar.y - 2.0f, 3.0f,
											sr.track_bar.height + 4.0f),
					   this->blunder_colour(m.category, pal));
	}
	const float knob_x = std::floor(sr.track_bar.x + (sr.track_bar.width - 6.0f) * prog);
	list.draw_rect(labrador::RectangleF(knob_x, sr.track_bar.y - 2.0f, 6.0f,
										sr.track_bar.height + 4.0f),
				   pal.text);

	// Transport controls
	draw_button(list, resources, mono_font, sr.start_btn, "|<", pal, this->current_cmd_ > 0u);
	draw_button(list, resources, mono_font, sr.prev_btn, "<", pal, this->current_cmd_ > 0u);
	draw_button(list, resources, mono_font, sr.play_btn, this->playing_ ? "PAUSE" : "PLAY", pal,
				this->max_reachable_cmd_ > 0u, this->playing_, !this->playing_);
	draw_button(list, resources, mono_font, sr.next_btn, ">", pal,
				this->current_cmd_ < this->max_reachable_cmd_);
	draw_button(list, resources, mono_font, sr.end_btn, ">|", pal,
				this->current_cmd_ < this->max_reachable_cmd_);

	// 10. Coach Drawer overlay
	if (this->coach_open_)
	{
		this->draw_coach_drawer(list, resources, eh);
	}

	// 11. Card Inspector overlay
	if (this->inspected_card_id_.has_value())
	{
		const rules::CardDef* def = this->catalog_.find(*this->inspected_card_id_);
		const rules::Permanent* perm =
			(this->inspected_perm_id_ >= 0)
				? rules::find_permanent(this->current_match_, this->inspected_perm_id_)
				: nullptr;
		if (def != nullptr)
		{
			draw_card_inspector_overlay(list, resources, title_font, mono_font, small_font, *def,
										perm, this->wrapped_rules_, this->wrapped_flavor_, pal,
										true, "Tap anywhere / Esc to close", assets, {},
										&this->current_match_, &this->catalog_, {},
										this->view_height_, this->inspector_scroll_, true);
		}
	}
}

void ReplayState::draw_coach_drawer(labrador::DrawList& list,
									const labrador::RenderResources& resources, float eh) const
{
	const PaletteColours pal = this->session_->effective_palette();
	const labrador::FontHandle mono_font = this->session_->mono_font;
	const labrador::FontHandle small_font = this->session_->small_font;
	const labrador::FontHandle eff_small = route_accessible_font(small_font);
	const float cam_scale = this->camera_.scale;
	const float focus_pulse = this->session_->save.reduce_motion ? 0.0f : this->anim_time_;
	const labrador::RectangleF panel = coach_panel_rect(eh);

	list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				   labrador::Colour::black.premultiplied(0.55f));
	draw_panel(list, panel, pal.accent, pal.panel, 2.0f);
	draw_ui_text(list, mono_font, "COACH BLUNDERS (S0)",
				 labrador::Vector2F(panel.x + 10.0f, panel.y + 9.0f), pal.accent);
	draw_button(list, resources, small_font, coach_close_btn(eh), "CLOSE", pal);

	if (this->blunders_.empty())
	{
		draw_centered_text(list, resources, mono_font,
						   labrador::RectangleF(panel.x + 12.0f, panel.y + 130.0f,
												panel.width - 24.0f, 24.0f),
						   "CLEAN MATCH!", pal.success);
		draw_centered_text(list, resources, eff_small,
						   labrador::RectangleF(panel.x + 16.0f, panel.y + 160.0f,
												panel.width - 32.0f, 34.0f),
						   "No major blunders (>=120 swing).", pal.text_muted);
		return;
	}

	for (std::size_t i = 0; i < this->blunders_.size(); ++i)
	{
		const rules::BlunderMoment& m = this->blunders_[i];
		const labrador::RectangleF row = coach_row_rect(i, eh);
		const labrador::Colour cat_col = this->blunder_colour(m.category, pal);
		const bool selected = (i == this->coach_cursor_);
		draw_panel(list, row, selected ? pal.text : cat_col, pal.panel_alt, selected ? 1.5f : 1.0f);

		const labrador::RectangleF badge(row.x + 5.0f, row.y + 4.0f, 114.0f, 14.0f);
		list.draw_rect(badge, cat_col);
		draw_centered_text(list, resources, small_font, badge, m.category,
						   contrasting_ink(cat_col));

		FixedBuf<48> info_buf;
		info_buf.push("T");
		info_buf.push_int(m.turn_number);
		info_buf.push(" ");
		info_buf.push(duel_phase_short_label(m.phase));
		info_buf.push(" | -");
		info_buf.push_int(m.swing);
		draw_ui_text(list, eff_small, info_buf.view(),
					 labrador::Vector2F(row.x + 124.0f, row.y + 5.0f), cat_col);

		draw_ui_text(list, eff_small,
					 truncate_text(resources, eff_small, "Played: " + m.played_summary,
								   row.width - 12.0f, cam_scale),
					 labrador::Vector2F(row.x + 6.0f, row.y + 22.0f), pal.text_muted);
		draw_ui_text(list, eff_small,
					 truncate_text(resources, eff_small, "Better: " + m.recommended_summary,
								   row.width - 12.0f, cam_scale),
					 labrador::Vector2F(row.x + 6.0f, row.y + 38.0f), pal.success);

		if (selected && this->session_->last_ui_input().show_focus_ring())
		{
			draw_focus_ring(list, row, pal, focus_pulse);
		}
	}
}
} // namespace manaclub::game
