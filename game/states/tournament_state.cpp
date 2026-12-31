#include "game/states/tournament_state.h"

#include "engine/core/state_context.h"
#include "engine/input/keyboard.h"
#include "engine/render/render_resources.h"
#include "game/states/booster_open_state.h"
#include "game/states/deck_builder_state.h"
#include "game/states/duel_state.h"
#include "world/campaign.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace manaclub::game
{
	namespace
	{
		const labrador::RectangleF back_btn(12.0f, 462.0f, 126.0f, 40.0f);
		const labrador::RectangleF action_btn(150.0f, 462.0f, 126.0f, 40.0f);
		const labrador::RectangleF new_cup_btn(16.0f, 412.0f, 256.0f, 38.0f);

		labrador::RectangleF round_card_rect(int idx) noexcept
		{
			return labrador::RectangleF(12.0f, 92.0f + static_cast<float>(idx) * 76.0f, 264.0f, 68.0f);
		}
	}

	TournamentState::TournamentState(std::shared_ptr<GameSession> session)
		: session_(std::move(session))
	{
		if (this->session_ == nullptr)
		{
			throw std::invalid_argument("TournamentState requires a non-null GameSession.");
		}
	}

	void TournamentState::init()
	{
		this->refresh_view();
		this->session_->audio.request_bgm(BgmTrack::club);
		this->start_new_cup();
	}

	void TournamentState::on_resume()
	{
		this->refresh_view();
		this->session_->audio.request_bgm(BgmTrack::club);
	}

	void TournamentState::refresh_view()
	{
		if (this->session_->app == nullptr)
		{
			return;
		}
		const PortraitView view = compute_portrait_view(
			this->session_->app->resolution_manager()->resolution_vec());
		this->viewport_ = view.viewport;
		this->camera_ = view.camera;
		this->view_height_ = view.logical_h;
	}

	void TournamentState::start_new_cup()
	{
		this->bracket_ = world::generate_tournament_bracket(
			this->session_->pack,
			this->session_->next_rng_seed());
		this->has_active_cup_ = !this->bracket_.rounds.empty();
	}

	void TournamentState::launch_current_round()
	{
		if (!this->has_active_cup_ || this->bracket_.finished ||
			this->bracket_.current_round < 0 ||
			static_cast<std::size_t>(this->bracket_.current_round) >= this->bracket_.rounds.size())
		{
			return;
		}
		const auto& save = this->session_->save;
		if (save.active_deck_slot >= 0 &&
			static_cast<std::size_t>(save.active_deck_slot) < save.custom_decks.size())
		{
			const auto check = world::validate_custom_deck(
				save.custom_decks[static_cast<std::size_t>(save.active_deck_slot)],
				save,
				this->session_->pack);
			if (!check.valid)
			{
				this->toast_text_ = "Fix deck in DECKS first!";
				this->toast_timer_ = 2.0f;
				this->session_->audio.play_sfx(SfxId::ui_back);
				return;
			}
		}

		const world::TournamentMatchup& m =
			this->bracket_.rounds[static_cast<std::size_t>(this->bracket_.current_round)];
		world::NpcDef npc;
		npc.id = m.npc_id;
		npc.name = m.npc_name;
		npc.title = m.is_final ? "Cup Finalist" : m.npc_title;
		npc.portrait = m.portrait;
		npc.deck_id = m.deck_id;
		npc.greeting = "Welcome to Round " + std::to_string(m.round_index + 1) + " of the Cup!";
		npc.victory_line = m.is_final ? "Champion of the ManaClub Cup!" : "On to the next round!";
		npc.defeat_line = "Good run! Tune your deck and try again.";
		npc.reward_currency = m.reward_currency;

		this->session_->audio.play_sfx(SfxId::ui_tap);
		auto duel = std::make_unique<DuelState>(
			this->session_,
			m.club_id,
			npc,
			this->session_->next_rng_seed(),
			[this](int outcome) -> world::DuelRewardSummary
			{
				const world::TournamentRoundSummary res = world::apply_tournament_round_result(
					this->session_->save,
					this->session_->pack,
					this->bracket_,
					outcome,
					world::DuelTelemetry{});
				this->session_->persist_save();
				if (res.tournament_won_now)
				{
					this->session_->audio.play_sfx(SfxId::trophy_fanfare);
					this->toast_text_ = "CUP CHAMPION! +" + std::to_string(res.currency_earned);
					this->toast_timer_ = 3.0f;
				}
				else if (outcome > 0)
				{
					this->toast_text_ = "Won! +" + std::to_string(res.currency_earned);
					this->toast_timer_ = 2.0f;
				}
				else if (outcome < 0)
				{
					this->toast_text_ = "Eliminated! Start a new cup.";
					this->toast_timer_ = 2.2f;
				}
				world::DuelRewardSummary reward;
				reward.currency_earned = res.currency_earned;
				reward.bonus_booster_id = res.bonus_booster_id;
				return reward;
			},
			false,
			m.ai_tier,
			m.is_final,
			false);
		duel->set_telemetry_callback([this](const world::DuelTelemetry& tel)
		{
			this->session_->save.total_damage_dealt += std::max(0, tel.damage_dealt);
			this->session_->save.total_spells_cast += std::max(0, tel.spells_cast);
			this->session_->save.total_creatures_summoned += std::max(0, tel.creatures_summoned);
			this->session_->persist_save();
		});
		this->context()->push(std::move(duel));
	}

	void TournamentState::open_prize_pack()
	{
		auto& pending = this->session_->save.pending_bonus_boosters;
		if (pending.empty())
		{
			return;
		}
		const std::string booster_id = pending.front();
		std::optional<world::BoosterOpenResult> result = world::open_booster(
			this->session_->save,
			this->session_->pack,
			booster_id,
			this->session_->next_rng_seed(),
			false);
		if (!result.has_value())
		{
			return;
		}
		pending.erase(pending.begin());
		this->session_->persist_save();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->context()->push(
			std::make_unique<BoosterOpenState>(this->session_, std::move(*result)));
	}

	void TournamentState::update(float dt)
	{
		this->session_->poll_audio(dt);
		this->anim_time_ += dt;
		if (this->toast_timer_ > 0.0f)
		{
			this->toast_timer_ = std::max(0.0f, this->toast_timer_ - dt);
		}
		const labrador::Keyboard& kb = *this->session_->app->keyboard();
		if (kb.pressed(labrador::Key::escape))
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->context()->pop();
			return;
		}
		const PointerSnapshot ptr = this->pointer_.update(
			dt,
			*this->session_->app->mouse(),
			*this->session_->app->touch(),
			this->camera_,
			this->viewport_);
		if (!ptr.tap_released)
		{
			return;
		}
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		if (contains(offset_rect_y(back_btn, eh), ptr.pos))
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->context()->pop();
			return;
		}
		if (this->bracket_.finished && contains(offset_rect_y(new_cup_btn, eh), ptr.pos))
		{
			if (!this->session_->save.pending_bonus_boosters.empty())
			{
				this->open_prize_pack();
			}
			else
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->start_new_cup();
			}
			return;
		}
		if (contains(offset_rect_y(action_btn, eh), ptr.pos))
		{
			if (this->bracket_.finished)
			{
				this->start_new_cup();
			}
			else
			{
				this->launch_current_round();
			}
		}
	}

	void TournamentState::on_window_size_changed(int, int)
	{
		this->refresh_view();
	}

	void TournamentState::draw(labrador::Renderer& renderer) const
	{
		renderer.set_view_count(1);
		labrador::DrawList list = renderer.view(0);
		if (!list.valid())
		{
			return;
		}
		const labrador::RenderResources& resources = *this->session_->app->render_resources();
		const PaletteColours& pal = this->session_->palette;
		const labrador::FontHandle title_font = this->session_->title_font;
		const labrador::FontHandle mono_font = this->session_->mono_font;
		const labrador::FontHandle small_font = this->session_->small_font;
		const float eh = std::max(0.0f, this->view_height_ - logical_height);

		list.set_viewport(this->viewport_);
		list.set_camera(this->camera_);
		list.set_filter(labrador::TextureFilter::point);
		list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_), pal.bg);

		draw_panel(list, labrador::RectangleF(8.0f, 8.0f, 272.0f, 74.0f), pal.accent, pal.panel, 2.0f);
		draw_foil_shimmer(list, labrador::RectangleF(8.0f, 8.0f, 272.0f, 74.0f),
			this->anim_time_, this->session_->save.reduce_motion);
		draw_centered_text(list, resources, title_font,
			labrador::RectangleF(12.0f, 16.0f, 264.0f, 24.0f),
			"KNOCKOUT CUP", pal.accent);
		const std::string stats_line =
			"TROPHIES: " + std::to_string(this->session_->save.tournaments_won) +
			"  |  BEST: R" + std::to_string(this->session_->save.best_tournament_round) + "/4";
		draw_centered_text(list, resources, small_font,
			labrador::RectangleF(12.0f, 48.0f, 264.0f, 18.0f),
			stats_line, pal.text);

		for (int i = 0; i < static_cast<int>(this->bracket_.rounds.size()); ++i)
		{
			const world::TournamentMatchup& m = this->bracket_.rounds[static_cast<std::size_t>(i)];
			const labrador::RectangleF card = round_card_rect(i);
			const bool cleared = (i < this->bracket_.current_round);
			const bool active = (!this->bracket_.finished && i == this->bracket_.current_round);
			const labrador::Colour border = cleared
				? pal.success
				: (active ? pal.accent : pal.border);
			draw_panel(list, card, border, active ? pal.panel_alt : pal.panel, active ? 2.0f : 1.5f);
			if (m.is_final)
			{
				draw_foil_shimmer(list, card, this->anim_time_ + 1.0f, this->session_->save.reduce_motion);
			}
			draw_portrait_box(list, resources, small_font, &this->session_->assets,
				m.portrait, m.npc_name,
				labrador::RectangleF(card.x + 8.0f, card.y + 8.0f, 52.0f, 52.0f),
				pal, border);
			const std::string rtitle =
				"R" + std::to_string(i + 1) + (m.is_final ? " FINAL: " : ": ") + m.npc_name;
			draw_ui_text(list, mono_font,
				truncate_text(resources, mono_font, rtitle, 188.0f),
				labrador::Vector2F(card.x + 68.0f, card.y + 10.0f),
				cleared ? pal.success : (active ? pal.accent : pal.text));
			draw_ui_text(list, small_font,
				truncate_text(resources, small_font, m.npc_title, 188.0f),
				labrador::Vector2F(card.x + 68.0f, card.y + 30.0f), pal.text_muted);
			const std::string tag = cleared
				? "CLEARED"
				: ("+" + std::to_string(m.reward_currency) + " " + this->session_->pack.currency_name +
					(m.is_final ? " + PACK" : ""));
			draw_ui_text(list, small_font, tag,
				labrador::Vector2F(card.x + 68.0f, card.y + 48.0f),
				cleared ? pal.success : pal.accent);
		}

		if (this->bracket_.finished)
		{
			const bool has_prize = !this->session_->save.pending_bonus_boosters.empty();
			draw_button(list, resources, mono_font, offset_rect_y(new_cup_btn, eh),
				has_prize ? "OPEN PRIZE PACK!" : (this->bracket_.won ? "PLAY NEW CUP!" : "RETRY CUP"),
				pal, true, false, true);
		}

		draw_button(list, resources, mono_font, offset_rect_y(back_btn, eh), "BACK", pal);
		draw_button(list, resources, mono_font, offset_rect_y(action_btn, eh),
			this->bracket_.finished ? "NEW CUP" : "PLAY!",
			pal, true, false, !this->bracket_.finished);

		if (this->toast_timer_ > 0.0f && !this->toast_text_.empty())
		{
			const labrador::RectangleF toast(16.0f, 38.0f, 256.0f, 24.0f);
			draw_panel(list, toast, pal.accent, pal.bg, 1.5f);
			draw_centered_text(list, resources, small_font, toast, this->toast_text_, pal.accent);
		}
	}
}
