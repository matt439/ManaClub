#include "game/states/bounty_board_state.h"

#include "engine/core/state_context.h"
#include "engine/input/gamepads.h"
#include "engine/input/keyboard.h"
#include "engine/math/rectanglef.h"
#include "engine/render/render_resources.h"
#include "world/bounties.h"
#include "world/campaign.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>

namespace manaclub::game
{
	namespace
	{
		constexpr float toast_duration_sec = 2.6f;

		constexpr float card_x = 12.0f;
		constexpr float card_w = 264.0f;
		constexpr float card_h = 84.0f;
		constexpr float card_gap = 6.0f;
		constexpr float cards_top_y = 104.0f;

		const labrador::RectangleF header_rect(10.0f, 8.0f, 268.0f, 54.0f);
		const labrador::RectangleF reroll_banner_rect(12.0f, 68.0f, 264.0f, 30.0f);
		const labrador::RectangleF claim_all_btn(186.0f, 71.0f, 86.0f, 24.0f);
		const labrador::RectangleF streak_meter_rect(12.0f, 374.0f, 264.0f, 40.0f);
		const labrador::RectangleF toast_rect(12.0f, 418.0f, 264.0f, 26.0f);
		const labrador::RectangleF hint_rect(12.0f, 424.0f, 264.0f, 16.0f);
		const labrador::RectangleF back_btn(12.0f, 456.0f, 264.0f, 42.0f);

		bool is_bounty_claimable(const world::ActiveBounty& bounty) noexcept
		{
			const int target = std::max(1, bounty.target_value);
			return bounty.completed || bounty.progress >= target;
		}

		labrador::RectangleF bounty_card_rect(std::size_t slot) noexcept
		{
			return labrador::RectangleF(
				card_x,
				cards_top_y + static_cast<float>(slot) * (card_h + card_gap),
				card_w,
				card_h);
		}

		labrador::RectangleF action_button_rect(const labrador::RectangleF& card) noexcept
		{
			return labrador::RectangleF(card.x + card.width - 112.0f, card.y + 48.0f, 102.0f, 28.0f);
		}

		labrador::Colour bounty_accent_colour(
			world::BountyKind kind,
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

		std::string format_reward_label(
			const labrador::RenderResources& resources,
			labrador::FontHandle font,
			int reward_currency,
			const std::string& currency_name,
			float max_width)
		{
			const int amount = std::max(0, reward_currency);
			const std::string full = "+" + std::to_string(amount) + " " + currency_name;
			if (resources.measure_text(font, full).x <= max_width)
			{
				return full;
			}
			return truncate_text(resources, font, "+" + std::to_string(amount), max_width);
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
	}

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
		this->selected_slot_ = 0;
		this->toast_text_.clear();
		this->toast_timer_ = 0.0f;
		this->toast_is_success_ = false;
		this->anim_time_ = 0.0f;
		this->session_->stop_rumble();
		this->ensure_bounties_ready();
		this->refresh_view();
		this->session_->audio.request_bgm(BgmTrack::club);
		for (const world::ActiveBounty& bounty : this->session_->save.active_bounties)
		{
			if (bounty.completed)
			{
				this->session_->audio.play_sfx(SfxId::bounty_complete);
				break;
			}
		}
	}

	void BountyBoardState::on_resume()
	{
		this->session_->stop_rumble();
		this->ensure_bounties_ready();
		this->refresh_view();
		this->session_->audio.request_bgm(BgmTrack::club);
		for (const world::ActiveBounty& bounty : this->session_->save.active_bounties)
		{
			if (bounty.completed)
			{
				this->session_->audio.play_sfx(SfxId::bounty_complete);
				break;
			}
		}
	}

	void BountyBoardState::refresh_view()
	{
		const labrador::Vector2F resolution =
			this->session_->app->resolution_manager()->resolution_vec();
		const PortraitView view = compute_portrait_view(resolution);
		this->viewport_ = view.viewport;
		this->camera_ = view.camera;
		this->view_height_ = view.logical_h;
		this->clamp_selection();
	}

	void BountyBoardState::ensure_bounties_ready()
	{
		world::CampaignSave& save = this->session_->save;
		const std::size_t before = save.active_bounties.size();
		world::ensure_active_bounties(save.active_bounties, save.bounty_rotation_seed);
		if (before != save.active_bounties.size())
		{
			this->session_->persist_save();
		}
		this->clamp_selection();
	}

	void BountyBoardState::clamp_selection() noexcept
	{
		const std::size_t count = std::min(
			world::active_bounty_count,
			this->session_->save.active_bounties.size());
		if (count == 0)
		{
			this->selected_slot_ = 0;
		}
		else if (this->selected_slot_ >= count)
		{
			this->selected_slot_ = count - 1;
		}
	}

	void BountyBoardState::step_selection(int delta)
	{
		const std::size_t count = std::min(
			world::active_bounty_count,
			this->session_->save.active_bounties.size());
		if (count == 0 || delta == 0)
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
		std::string message = "Claimed " + std::to_string(res.claimed_count) +
			": +" + std::to_string(res.total_reward_currency);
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
		const bool rerolled = world::reroll_bounty(
			save.active_bounties,
			slot_index,
			save.bounty_rotation_seed,
			save.bounty_reroll_available);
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

	void BountyBoardState::show_toast(std::string message, bool is_success)
	{
		this->toast_text_ = std::move(message);
		this->toast_timer_ = toast_duration_sec;
		this->toast_is_success_ = is_success;
	}

	void BountyBoardState::update(float dt)
	{
		this->session_->poll_audio(dt);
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

		this->clamp_selection();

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
		if (kb.pressed(labrador::Key::digit_1))
		{
			this->selected_slot_ = 0;
			this->clamp_selection();
			this->session_->audio.play_sfx(SfxId::ui_tap);
		}
		else if (kb.pressed(labrador::Key::digit_2))
		{
			this->selected_slot_ = 1;
			this->clamp_selection();
			this->session_->audio.play_sfx(SfxId::ui_tap);
		}
		else if (kb.pressed(labrador::Key::digit_3))
		{
			this->selected_slot_ = 2;
			this->clamp_selection();
			this->session_->audio.play_sfx(SfxId::ui_tap);
		}

		const int claimable_count = world::claimable_bounty_count(this->session_->save.active_bounties);
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		if (ptr.tap_released)
		{
			if (contains(offset_rect_y(back_btn, eh), ptr.pos))
			{
				back_requested = true;
			}
			else if (claimable_count >= 2 && contains(claim_all_btn, ptr.pos))
			{
				this->claim_all();
				return;
			}
			else
			{
				const std::size_t visible_count = std::min(
					world::active_bounty_count,
					this->session_->save.active_bounties.size());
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

	void BountyBoardState::on_window_size_changed(int, int)
	{
		this->refresh_view();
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
		const PaletteColours& pal = this->session_->palette;
		const world::PackData& pack = this->session_->pack;
		const world::CampaignSave& save = this->session_->save;
		const labrador::FontHandle title_font = this->session_->title_font;
		const labrador::FontHandle mono_font = this->session_->mono_font;
		const labrador::FontHandle small_font = this->session_->small_font;
		const float eh = std::max(0.0f, this->view_height_ - logical_height);

		list.set_viewport(this->viewport_);
		list.set_camera(this->camera_);
		list.set_filter(labrador::TextureFilter::point);
		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
			pal.bg);

		// Header panel with lifetime bounties completed counter.
		draw_panel(list, header_rect, pal.accent, pal.panel, 2.0f);
		draw_foil_shimmer(list, header_rect, this->anim_time_, save.reduce_motion);
		draw_centered_text(
			list,
			resources,
			title_font,
			labrador::RectangleF(14.0f, 11.0f, 260.0f, 24.0f),
			"CLUB BOUNTIES",
			pal.accent);
		draw_centered_text(
			list,
			resources,
			small_font,
			labrador::RectangleF(16.0f, 37.0f, 256.0f, 16.0f),
			"LIFETIME COMPLETED: " + std::to_string(std::max(0, save.bounties_completed)),
			save.bounties_completed > 0 ? pal.success : pal.text);

		// Status banner: claim-all shortcut when 2+ bounties are ready, else reroll status.
		const int claimable_count = world::claimable_bounty_count(save.active_bounties);
		const bool reroll_ready = save.bounty_reroll_available;
		draw_panel(
			list,
			reroll_banner_rect,
			claimable_count > 0 ? pal.success : (reroll_ready ? pal.accent : pal.border),
			pal.panel_alt,
			1.5f);
		if (claimable_count >= 2)
		{
			draw_centered_text(
				list,
				resources,
				small_font,
				labrador::RectangleF(
					reroll_banner_rect.x + 6.0f,
					reroll_banner_rect.y,
					166.0f,
					reroll_banner_rect.height),
				std::to_string(claimable_count) + " READY TO CLAIM!",
				pal.success);
			draw_button(
				list,
				resources,
				small_font,
				claim_all_btn,
				"CLAIM ALL",
				pal,
				true,
				false,
				true);
		}
		else if (claimable_count == 1)
		{
			draw_centered_text(
				list,
				resources,
				small_font,
				reroll_banner_rect,
				"1 BOUNTY READY - TAP CLAIM!",
				pal.success);
		}
		else
		{
			draw_centered_text(
				list,
				resources,
				small_font,
				reroll_banner_rect,
				reroll_ready ? "1 FREE REROLL READY" : "Play a duel to unlock reroll",
				reroll_ready ? pal.accent : pal.text_muted);
		}

		// Active bounty cards (3 slots).
		const std::size_t visible_count = std::min(
			world::active_bounty_count,
			save.active_bounties.size());
		for (std::size_t i = 0; i < visible_count; ++i)
		{
			const world::ActiveBounty& bounty = save.active_bounties[i];
			const bool selected = (i == this->selected_slot_);
			const int target = std::max(1, bounty.target_value);
			const int progress = std::clamp(bounty.progress, 0, target);
			const bool completed = is_bounty_claimable(bounty);

			const labrador::RectangleF card = bounty_card_rect(i);
			const labrador::Colour accent = bounty_accent_colour(bounty.kind, pal);
			const labrador::Colour border = selected
				? pal.accent
				: (completed ? pal.success : pal.border);
			const labrador::Colour fill = selected ? pal.panel_alt : pal.panel;

			draw_panel(list, card, border, fill, selected ? 2.0f : 1.5f);
			list.draw_rect(
				labrador::RectangleF(card.x + 2.0f, card.y + 2.0f, 3.0f, card.height - 4.0f),
				completed ? pal.success : accent);

			// Row 1: Slot index pill + bounty objective label + optional DONE badge.
			const labrador::RectangleF slot_pill(card.x + 10.0f, card.y + 6.0f, 24.0f, 16.0f);
			draw_panel(list, slot_pill, selected ? pal.accent : accent, pal.bg, 1.0f);
			draw_centered_text(
				list,
				resources,
				small_font,
				slot_pill,
				"#" + std::to_string(i + 1),
				selected ? pal.accent : accent);

			const std::string label = bounty.label.empty()
				? world::bounty_label(bounty.kind, target)
				: bounty.label;
			const float label_max_w = completed ? 150.0f : 214.0f;
			draw_ui_text(
				list,
				small_font,
				truncate_text(resources, small_font, label, label_max_w),
				labrador::Vector2F(card.x + 40.0f, card.y + 8.0f),
				completed ? pal.success : pal.text);

			if (completed)
			{
				const labrador::RectangleF done_badge(
					card.x + card.width - 62.0f,
					card.y + 6.0f,
					52.0f,
					16.0f);
				draw_panel(list, done_badge, pal.success, pal.panel_alt, 1.0f);
				draw_checkmark(
					list,
					labrador::Vector2F(done_badge.x + 5.0f, done_badge.y + 5.0f),
					1.0f,
					pal.success);
				draw_centered_text(
					list,
					resources,
					small_font,
					labrador::RectangleF(
						done_badge.x + 14.0f,
						done_badge.y,
						done_badge.width - 16.0f,
						done_badge.height),
					"DONE",
					pal.success);
			}

			// Row 2: Progress bar (progress / target_value) + numeric readout.
			const labrador::RectangleF bar_bg(card.x + 10.0f, card.y + 29.0f, 174.0f, 12.0f);
			draw_panel(list, bar_bg, pal.border, pal.bg, 1.0f);
			if (progress > 0)
			{
				const float ratio = std::clamp(
					static_cast<float>(progress) / static_cast<float>(target),
					0.0f,
					1.0f);
				const float fill_w = std::max(2.0f, std::round((bar_bg.width - 2.0f) * ratio));
				const labrador::Colour fill_col = completed ? pal.success : accent;
				list.draw_rect(
					labrador::RectangleF(
						bar_bg.x + 1.0f,
						bar_bg.y + 1.0f,
						fill_w,
						bar_bg.height - 2.0f),
					fill_col);
				list.draw_rect(
					labrador::RectangleF(bar_bg.x + 1.0f, bar_bg.y + 1.0f, fill_w, 2.0f),
					labrador::Colour::white.premultiplied(0.28f));
			}

			const std::string prog_text =
				std::to_string(progress) + " / " + std::to_string(target);
			draw_centered_text(
				list,
				resources,
				small_font,
				labrador::RectangleF(card.x + 188.0f, card.y + 27.0f, 66.0f, 16.0f),
				prog_text,
				completed ? pal.success : pal.text);

			// Row 3: Reward currency badge + 1-tap CLAIM (when completed) or REROLL button.
			const labrador::RectangleF reward_badge(card.x + 10.0f, card.y + 50.0f, 128.0f, 24.0f);
			const labrador::Colour reward_col = completed ? pal.success : pal.accent;
			draw_panel(list, reward_badge, reward_col, pal.bg, 1.0f);
			const std::string reward_text = format_reward_label(
				resources,
				small_font,
				bounty.reward_currency,
				pack.currency_name,
				reward_badge.width - 10.0f);
			draw_centered_text(list, resources, small_font, reward_badge, reward_text, reward_col);

			const labrador::RectangleF action_rect = action_button_rect(card);
			draw_button(
				list,
				resources,
				mono_font,
				action_rect,
				completed ? "CLAIM" : "REROLL",
				pal,
				completed || reroll_ready,
				false,
				completed || reroll_ready);

			if (selected && this->session_->last_ui_input().show_focus_ring())
			{
				draw_focus_ring(list, card, pal, this->anim_time_);
			}
		}

		// Compact 3/6/10 Bounty Streak Milestone meter anchored above hint_rect.
		{
			const labrador::RectangleF meter_panel = offset_rect_y(streak_meter_rect, eh);
			const int total_streak = std::max(0, save.bounty_streak);
			const int meter = world::bounty_streak_meter_value(total_streak);
			const bool at_cap = (meter >= 10);
			draw_panel(
				list,
				meter_panel,
				at_cap ? pal.success : pal.border,
				pal.panel,
				1.5f);

			const std::string streak_left =
				"STREAK " + std::to_string(total_streak) +
				" (" + std::to_string(meter) + "/10)";
			draw_ui_text(
				list,
				small_font,
				streak_left,
				labrador::Vector2F(std::floor(meter_panel.x + 8.0f), std::floor(meter_panel.y + 4.0f)),
				at_cap ? pal.success : pal.text);

			std::string next_text = "10/10 HIT!";
			labrador::Colour next_col = pal.success;
			for (std::size_t m = 0; m < world::bounty_streak_milestones.size(); ++m)
			{
				if (meter < world::bounty_streak_milestones[m])
				{
					next_text = "NEXT " + std::to_string(world::bounty_streak_milestones[m]) +
						": +" + std::to_string(world::bounty_streak_milestone_rewards[m]);
					next_col = pal.accent;
					break;
				}
			}
			const float next_w = resources.measure_text(small_font, next_text).x;
			draw_ui_text(
				list,
				small_font,
				next_text,
				labrador::Vector2F(
					std::floor(meter_panel.x + meter_panel.width - 8.0f - next_w),
					std::floor(meter_panel.y + 4.0f)),
				next_col);

			const labrador::RectangleF bar_rect(
				meter_panel.x + 8.0f,
				meter_panel.y + 17.0f,
				meter_panel.width - 16.0f,
				8.0f);
			draw_panel(list, bar_rect, pal.border, pal.bg, 1.0f);
			const float inner_w = bar_rect.width - 2.0f;
			if (meter > 0)
			{
				const float fill_w = std::max(
					2.0f,
					std::round(inner_w * (static_cast<float>(meter) / 10.0f)));
				list.draw_rect(
					labrador::RectangleF(bar_rect.x + 1.0f, bar_rect.y + 1.0f, fill_w, bar_rect.height - 2.0f),
					at_cap ? pal.success : pal.accent);
				list.draw_rect(
					labrador::RectangleF(bar_rect.x + 1.0f, bar_rect.y + 1.0f, fill_w, 2.0f),
					labrador::Colour::white.premultiplied(0.25f));
			}

			for (std::size_t m = 0; m < world::bounty_streak_milestones.size(); ++m)
			{
				const int step = world::bounty_streak_milestones[m];
				const int bonus = world::bounty_streak_milestone_rewards[m];
				const bool reached = (meter >= step);
				const float raw_mx = bar_rect.x + 1.0f + inner_w * (static_cast<float>(step) / 10.0f);
				const float mx = std::clamp(std::floor(raw_mx), bar_rect.x + 1.0f, bar_rect.x + bar_rect.width - 2.0f);
				list.draw_rect(
					labrador::RectangleF(mx - 1.0f, bar_rect.y - 1.0f, 3.0f, bar_rect.height + 2.0f),
					reached ? pal.success : pal.text_muted);

				const std::string tick = std::to_string(step) + ":+" + std::to_string(bonus);
				const float tick_w = resources.measure_text(small_font, tick).x;
				const float lx = std::clamp(
					std::floor(mx - tick_w * 0.5f),
					meter_panel.x + 6.0f,
					meter_panel.x + meter_panel.width - 6.0f - tick_w);
				draw_ui_text(
					list,
					small_font,
					tick,
					labrador::Vector2F(lx, std::floor(meter_panel.y + 27.0f)),
					reached ? pal.success : pal.text_muted);
			}
		}

		// Optional toast feedback or compact key hint anchored to adaptive bottom.
		if (this->toast_timer_ > 0.0f && !this->toast_text_.empty())
		{
			const labrador::RectangleF toast = offset_rect_y(toast_rect, eh);
			const labrador::Colour toast_col = this->toast_is_success_ ? pal.success : pal.accent;
			draw_panel(list, toast, toast_col, pal.bg, 1.5f);
			draw_centered_text(
				list,
				resources,
				small_font,
				toast,
				truncate_text(resources, small_font, this->toast_text_, toast.width - 12.0f),
				toast_col);
		}
		else
		{
			const char* hint_text = claimable_count > 0
				? "ENTER: CLAIM  C: CLAIM ALL  ESC: BACK"
				: "UP/DN: SELECT  R: REROLL  ESC: BACK";
			draw_centered_text(
				list,
				resources,
				small_font,
				offset_rect_y(hint_rect, eh),
				truncate_text(resources, small_font, hint_text, hint_rect.width),
				pal.text_muted);
		}

		draw_button(
			list,
			resources,
			mono_font,
			offset_rect_y(back_btn, eh),
			"BACK",
			pal);
	}
}
