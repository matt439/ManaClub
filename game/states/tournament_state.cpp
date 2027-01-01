#include "game/states/tournament_state.h"

#include "engine/core/state_context.h"
#include "engine/input/keyboard.h"
#include "engine/render/render_resources.h"
#include "game/resume_io.h"
#include "game/states/booster_open_state.h"
#include "game/states/deck_builder_state.h"
#include "game/states/duel_state.h"
#include "world/campaign.h"
#include "world/modifiers.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <map>
#include <stdexcept>
#include <utility>

namespace manaclub::game
{
	namespace
	{
		const labrador::RectangleF header_panel(8.0f, 6.0f, 272.0f, 54.0f);
		const labrador::RectangleF mod_panel(8.0f, 64.0f, 272.0f, 34.0f);
		const labrador::RectangleF mod_toggle_btn(12.0f, 69.0f, 96.0f, 24.0f);
		const labrador::RectangleF mod_prev_btn(112.0f, 69.0f, 24.0f, 24.0f);
		const labrador::RectangleF mod_name_btn(140.0f, 69.0f, 108.0f, 24.0f);
		const labrador::RectangleF mod_next_btn(252.0f, 69.0f, 24.0f, 24.0f);

		const labrador::RectangleF legality_banner(12.0f, 404.0f, 264.0f, 26.0f);
		const labrador::RectangleF back_btn(12.0f, 462.0f, 126.0f, 40.0f);
		const labrador::RectangleF action_btn(150.0f, 462.0f, 126.0f, 40.0f);
		const labrador::RectangleF new_cup_btn(16.0f, 412.0f, 256.0f, 38.0f);

		labrador::RectangleF round_card_rect(int idx) noexcept
		{
			return labrador::RectangleF(12.0f, 104.0f + static_cast<float>(idx) * 73.0f, 264.0f, 66.0f);
		}

		std::vector<rules::DuelModifier> non_none_modifiers()
		{
			std::vector<rules::DuelModifier> list;
			for (const world::ModifierInfo& info : world::all_modifiers())
			{
				if (info.modifier != rules::DuelModifier::none)
				{
					list.push_back(info.modifier);
				}
			}
			return list;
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

	TournamentState::TournamentState(
		std::shared_ptr<GameSession> session,
		world::TournamentBracket resumed_bracket,
		rules::DuelModifier cup_modifier)
		: session_(std::move(session))
		, has_active_cup_(!resumed_bracket.rounds.empty())
		, resumed_init_(true)
		, modifier_cup_enabled_(cup_modifier != rules::DuelModifier::none)
		, selected_modifier_(
			cup_modifier != rules::DuelModifier::none
				? cup_modifier
				: rules::DuelModifier::pauper)
		, bracket_(std::move(resumed_bracket))
	{
		if (this->session_ == nullptr)
		{
			throw std::invalid_argument("TournamentState requires a non-null GameSession.");
		}
	}

	void TournamentState::init()
	{
		this->focus_index_ = 0;
		this->pending_resume_sync_ = false;
		this->session_->stop_rumble();
		this->refresh_view();
		this->session_->audio.request_bgm(BgmTrack::cup);
		if (this->resumed_init_ && this->has_active_cup_)
		{
			this->resumed_init_ = false;
			if (this->bracket_.finished)
			{
				this->clear_tournament_resume();
			}
			else
			{
				this->show_toast("Cup resumed", 1.8f);
			}
		}
		else
		{
			this->resumed_init_ = false;
			const std::vector<rules::DuelModifier> mods = non_none_modifiers();
			if (!mods.empty())
			{
				this->selected_modifier_ = mods.front();
			}
			this->start_new_cup();
		}
	}

	void TournamentState::on_resume()
	{
		this->session_->stop_rumble();
		this->refresh_view();
		this->session_->audio.request_bgm(BgmTrack::cup);
		if (this->pending_resume_sync_)
		{
			this->pending_resume_sync_ = false;
			if (!this->has_active_cup_ || this->bracket_.finished)
			{
				this->clear_tournament_resume();
			}
			else
			{
				this->save_tournament_resume();
			}
		}
	}

	void TournamentState::save_tournament_resume() const
	{
		if (this->session_ == nullptr || !this->session_->enable_saves ||
			!this->has_active_cup_ || this->bracket_.finished)
		{
			return;
		}
		try
		{
			ResumeSnapshot snap;
			snap.schema_version = current_resume_schema_version;
			snap.pack_id = this->session_->pack.id;
			snap.tournament = this->bracket_;
			snap.cup_modifier = this->active_cup_modifier();
			this->session_->model.save_resume(snap);
		}
		catch (const std::exception&)
		{
			// Never interrupt gameplay on transient checkpoint write failures.
		}
	}

	void TournamentState::clear_tournament_resume() const
	{
		if (this->session_ == nullptr || !this->session_->enable_saves)
		{
			return;
		}
		try
		{
			this->session_->model.clear_resume();
		}
		catch (const std::exception&)
		{
		}
	}

	void TournamentState::show_toast(const std::string& text, float duration)
	{
		this->toast_text_ = text;
		this->toast_timer_ = duration;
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

	rules::DuelModifier TournamentState::active_cup_modifier() const noexcept
	{
		if (!this->modifier_cup_enabled_ ||
			this->selected_modifier_ == rules::DuelModifier::none)
		{
			return rules::DuelModifier::none;
		}
		return this->selected_modifier_;
	}

	std::vector<world::DeckEntry> TournamentState::active_player_deck_entries() const
	{
		const auto& save = this->session_->save;
		if (save.active_deck_slot >= 0 &&
			static_cast<std::size_t>(save.active_deck_slot) < save.custom_decks.size())
		{
			return save.custom_decks[static_cast<std::size_t>(save.active_deck_slot)].entries;
		}
		std::map<std::string, int> counts;
		const std::vector<std::string> cards =
			world::resolve_active_player_deck(save, this->session_->pack);
		for (const std::string& cid : cards)
		{
			++counts[cid];
		}
		std::vector<world::DeckEntry> entries;
		entries.reserve(counts.size());
		for (const auto& [cid, count] : counts)
		{
			entries.push_back(world::DeckEntry{ cid, count });
		}
		return entries;
	}

	void TournamentState::toggle_modifier_cup()
	{
		if (this->has_active_cup_ && !this->bracket_.finished && this->bracket_.current_round > 0)
		{
			this->toast_text_ = "Finish cup to switch modifier!";
			this->toast_timer_ = 2.0f;
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}
		this->modifier_cup_enabled_ = !this->modifier_cup_enabled_;
		if (this->modifier_cup_enabled_ && this->selected_modifier_ == rules::DuelModifier::none)
		{
			const std::vector<rules::DuelModifier> mods = non_none_modifiers();
			if (!mods.empty())
			{
				this->selected_modifier_ = mods.front();
			}
		}
		this->session_->audio.play_sfx(SfxId::ui_tap);
	}

	void TournamentState::cycle_modifier(int delta)
	{
		if (this->has_active_cup_ && !this->bracket_.finished && this->bracket_.current_round > 0)
		{
			this->toast_text_ = "Finish cup to switch modifier!";
			this->toast_timer_ = 2.0f;
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}
		const std::vector<rules::DuelModifier> mods = non_none_modifiers();
		if (mods.empty())
		{
			return;
		}
		int cur = 0;
		for (std::size_t i = 0; i < mods.size(); ++i)
		{
			if (mods[i] == this->selected_modifier_)
			{
				cur = static_cast<int>(i);
				break;
			}
		}
		const int n = static_cast<int>(mods.size());
		int next = (cur + delta) % n;
		if (next < 0)
		{
			next += n;
		}
		this->selected_modifier_ = mods[static_cast<std::size_t>(next)];
		this->modifier_cup_enabled_ = true;
		this->session_->audio.play_sfx(SfxId::ui_tap);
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

		const rules::DuelModifier cup_mod = this->active_cup_modifier();
		if (cup_mod == rules::DuelModifier::pauper ||
			cup_mod == rules::DuelModifier::singleton)
		{
			const world::ModifierLegalityResult mod_check = world::validate_deck_for_modifier(
				this->active_player_deck_entries(),
				this->session_->pack,
				cup_mod);
			if (!mod_check.legal)
			{
				const world::ModifierInfo& minfo = world::modifier_info(cup_mod);
				this->toast_text_ = "Deck illegal for " + minfo.label + "!";
				this->toast_timer_ = 2.4f;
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

		std::string player_deck_name;
		const std::vector<std::string> player_cards =
			world::resolve_active_player_deck(save, this->session_->pack, &player_deck_name);
		const world::DeckDef* npc_deck = world::find_deck(this->session_->pack, m.deck_id);
		const std::vector<std::string> opp_cards =
			npc_deck != nullptr ? world::expand_deck(*npc_deck) : std::vector<std::string>{};
		if (player_cards.empty() || opp_cards.empty())
		{
			this->show_toast("Unable to start match: empty deck", 2.0f);
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}

		const std::uint64_t match_seed = this->session_->next_rng_seed();
		rules::MatchState match = rules::create_match_with_mulligan(
			player_cards,
			opp_cards,
			match_seed,
			0,
			this->session_->pack.max_creature_slots,
			this->session_->pack.max_support_slots,
			cup_mod);

		ResumeSnapshot snap;
		snap.schema_version = current_resume_schema_version;
		snap.pack_id = this->session_->pack.id;
		DuelResumeContext ctx;
		ctx.kind = DuelResumeKind::tournament;
		ctx.club_id = m.club_id;
		ctx.npc = npc;
		ctx.seed = match_seed;
		ctx.ai_tier = m.ai_tier;
		ctx.boss_bgm = m.is_final;
		ctx.rematch_mode = false;
		ctx.round_index = this->bracket_.current_round;
		ctx.player_deck_name = player_deck_name;
		ctx.player_deck_cards = player_cards;
		ctx.opp_deck_cards = opp_cards;
		snap.duel_context = std::move(ctx);
		snap.match_state = std::move(match);
		snap.tournament = this->bracket_;
		snap.cup_modifier = cup_mod;

		if (this->session_->enable_saves)
		{
			try
			{
				this->session_->model.save_resume(snap);
			}
			catch (const std::exception&)
			{
				// Never interrupt cup launch on transient checkpoint write failures.
			}
		}

		this->pending_resume_sync_ = true;
		this->session_->stop_rumble();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		// DuelState::check_match_finished() invokes on_complete_, then on_telemetry_,
		// and then calls world::apply_post_duel_progression(...) once with full duel
		// telemetry so Bounties and Achievements advance cleanly without double-counting.
		// Using create_resumed preserves snapshot.tournament / snapshot.cup_modifier on
		// round entry (start_match() would otherwise overwrite the checkpoint immediately).
		auto duel = DuelState::create_resumed(
			this->session_,
			std::move(snap),
			[this, cup_mod](int outcome) -> world::DuelRewardSummary
			{
				const world::TournamentRoundSummary res = world::apply_tournament_round_result(
					this->session_->save,
					this->session_->pack,
					this->bracket_,
					outcome,
					world::DuelTelemetry{});
				if (res.tournament_won_now && cup_mod != rules::DuelModifier::none)
				{
					this->session_->save.modifier_cups_won += 1;
				}
				this->session_->persist_save();
				this->pending_resume_sync_ = true;
				if (this->bracket_.finished)
				{
					this->clear_tournament_resume();
				}
				else
				{
					this->save_tournament_resume();
				}
				if (res.tournament_won_now)
				{
					this->session_->audio.play_sfx(SfxId::trophy_fanfare);
					this->toast_text_ = (cup_mod != rules::DuelModifier::none
						? "MOD CUP CHAMP! +"
						: "CUP CHAMPION! +") + std::to_string(res.currency_earned);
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
			/*show_resumed_toast=*/false);
		duel->set_resume_context(DuelResumeKind::tournament, this->bracket_.current_round);
		duel->set_modifier(cup_mod);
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
		this->session_->stop_rumble();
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
		const PointerSnapshot ptr = this->pointer_.update(
			dt,
			*this->session_->app->mouse(),
			*this->session_->app->touch(),
			this->camera_,
			this->viewport_);
		const bool pointer_active = ptr.pressed || ptr.held || ptr.released;
		const UiInputSnapshot ui = this->session_->poll_ui_input(dt, pointer_active);

		// Focus items: 0 = Modifier Cup strip, [1 = Prize/Retry banner if finished], action_btn, back_btn
		const bool show_finish_banner = this->bracket_.finished;
		const std::size_t item_count = show_finish_banner ? 4u : 3u;
		const std::size_t idx_mod = 0u;
		const std::size_t idx_banner = show_finish_banner ? 1u : item_count;
		const std::size_t idx_action = show_finish_banner ? 2u : 1u;
		const std::size_t idx_back = show_finish_banner ? 3u : 2u;
		if (this->focus_index_ >= item_count)
		{
			this->focus_index_ = idx_action;
		}

		if (ui.is_pressed(UiNavAction::cancel))
		{
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->context()->pop();
			return;
		}
		if (kb.pressed(labrador::Key::m))
		{
			this->toggle_modifier_cup();
			return;
		}
		if (ui.is_pressed(UiNavAction::up))
		{
			this->focus_index_ = (this->focus_index_ == 0u) ? (item_count - 1u) : (this->focus_index_ - 1u);
			this->session_->audio.play_sfx(SfxId::ui_tap);
		}
		else if (ui.is_pressed(UiNavAction::down))
		{
			this->focus_index_ = (this->focus_index_ + 1u) % item_count;
			this->session_->audio.play_sfx(SfxId::ui_tap);
		}
		if (ui.is_pressed(UiNavAction::left))
		{
			if (this->focus_index_ == idx_mod || this->modifier_cup_enabled_)
			{
				this->cycle_modifier(-1);
				return;
			}
		}
		if (ui.is_pressed(UiNavAction::right))
		{
			if (this->focus_index_ == idx_mod || this->modifier_cup_enabled_)
			{
				this->cycle_modifier(1);
				return;
			}
		}
		if (ui.is_pressed(UiNavAction::start))
		{
			if (this->bracket_.finished)
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->start_new_cup();
			}
			else
			{
				this->launch_current_round();
			}
			return;
		}
		if (ui.is_pressed(UiNavAction::confirm))
		{
			if (this->focus_index_ == idx_mod)
			{
				this->toggle_modifier_cup();
			}
			else if (show_finish_banner && this->focus_index_ == idx_banner)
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
			}
			else if (this->focus_index_ == idx_action)
			{
				if (this->bracket_.finished)
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->start_new_cup();
				}
				else
				{
					this->launch_current_round();
				}
			}
			else if (this->focus_index_ == idx_back)
			{
				this->session_->stop_rumble();
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->context()->pop();
			}
			return;
		}

		if (!ptr.tap_released)
		{
			return;
		}
		if (contains(mod_toggle_btn, ptr.pos))
		{
			this->focus_index_ = idx_mod;
			this->toggle_modifier_cup();
			return;
		}
		if (this->modifier_cup_enabled_)
		{
			if (contains(mod_prev_btn, ptr.pos))
			{
				this->focus_index_ = idx_mod;
				this->cycle_modifier(-1);
				return;
			}
			if (contains(mod_next_btn, ptr.pos) || contains(mod_name_btn, ptr.pos))
			{
				this->focus_index_ = idx_mod;
				this->cycle_modifier(1);
				return;
			}
		}
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		if (contains(offset_rect_y(back_btn, eh), ptr.pos))
		{
			this->session_->stop_rumble();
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
		this->session_->sync_post_fx();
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
		const rules::DuelModifier cup_mod = this->active_cup_modifier();
		const bool mod_on = (cup_mod != rules::DuelModifier::none);
		const bool mod_locked = this->has_active_cup_ && !this->bracket_.finished &&
			this->bracket_.current_round > 0;

		list.set_viewport(this->viewport_);
		list.set_camera(this->camera_);
		list.set_filter(labrador::TextureFilter::point);
		list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_), pal.bg);

		draw_panel(list, header_panel, pal.accent, pal.panel, 2.0f);
		draw_foil_shimmer(list, header_panel, this->anim_time_, this->session_->save.reduce_motion);
		draw_centered_text(list, resources, title_font,
			labrador::RectangleF(12.0f, 10.0f, 264.0f, 22.0f),
			mod_on ? "MODIFIER CUP" : "KNOCKOUT CUP", pal.accent);
		const std::string stats_line =
			"CUPS: " + std::to_string(this->session_->save.tournaments_won) +
			"  |  MOD: " + std::to_string(this->session_->save.modifier_cups_won) +
			"  |  BEST: R" + std::to_string(this->session_->save.best_tournament_round) + "/4";
		draw_centered_text(list, resources, small_font,
			labrador::RectangleF(12.0f, 36.0f, 264.0f, 16.0f),
			stats_line, pal.text);

		// Modifier Cup toggle & picker strip
		draw_panel(list, mod_panel, mod_on ? pal.accent : pal.border, pal.panel_alt, 1.5f);
		draw_button(list, resources, small_font, mod_toggle_btn,
			mod_on ? "MOD CUP: ON" : "MOD CUP: OFF",
			pal, !mod_locked, mod_on, mod_on);
		if (mod_on)
		{
			const world::ModifierInfo& minfo = world::modifier_info(cup_mod);
			draw_button(list, resources, small_font, mod_prev_btn, "<", pal, !mod_locked);
			draw_button(list, resources, small_font, mod_name_btn,
				truncate_text(resources, small_font, minfo.label, mod_name_btn.width - 8.0f),
				pal, !mod_locked, true, false);
			draw_button(list, resources, small_font, mod_next_btn, ">", pal, !mod_locked);
		}
		else
		{
			draw_centered_text(list, resources, small_font,
				labrador::RectangleF(114.0f, 69.0f, 160.0f, 24.0f),
				"Standard rules (opt-in)", pal.text_muted);
		}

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
				labrador::RectangleF(card.x + 8.0f, card.y + 8.0f, 50.0f, 50.0f),
				pal, border);
			const std::string rtitle =
				"R" + std::to_string(i + 1) + (m.is_final ? " FINAL: " : ": ") + m.npc_name;
			draw_ui_text(list, mono_font,
				truncate_text(resources, mono_font, rtitle, 188.0f),
				labrador::Vector2F(card.x + 66.0f, card.y + 9.0f),
				cleared ? pal.success : (active ? pal.accent : pal.text));
			draw_ui_text(list, small_font,
				truncate_text(resources, small_font, m.npc_title, 188.0f),
				labrador::Vector2F(card.x + 66.0f, card.y + 29.0f), pal.text_muted);
			const std::string tag = cleared
				? "CLEARED"
				: ("+" + std::to_string(m.reward_currency) + " " + this->session_->pack.currency_name +
					(m.is_final ? " + PACK" : ""));
			draw_ui_text(list, small_font, tag,
				labrador::Vector2F(card.x + 66.0f, card.y + 46.0f),
				cleared ? pal.success : pal.accent);
		}

		bool mod_illegal = false;
		if (!this->bracket_.finished &&
			(cup_mod == rules::DuelModifier::pauper || cup_mod == rules::DuelModifier::singleton))
		{
			const world::ModifierLegalityResult mod_check = world::validate_deck_for_modifier(
				this->active_player_deck_entries(),
				this->session_->pack,
				cup_mod);
			if (!mod_check.legal)
			{
				mod_illegal = true;
				const labrador::RectangleF banner = offset_rect_y(legality_banner, eh);
				draw_panel(list, banner, pal.danger, pal.panel, 1.5f);
				draw_centered_text(list, resources, small_font, banner,
					truncate_text(resources, small_font, mod_check.error, banner.width - 10.0f),
					pal.danger);
			}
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
			pal, this->bracket_.finished || !mod_illegal, false,
			!this->bracket_.finished && !mod_illegal);

		if (this->session_->last_ui_input().show_focus_ring())
		{
			const bool show_finish_banner = this->bracket_.finished;
			const std::size_t idx_banner = show_finish_banner ? 1u : 99u;
			const std::size_t idx_action = show_finish_banner ? 2u : 1u;
			const std::size_t idx_back = show_finish_banner ? 3u : 2u;
			if (this->focus_index_ == 0u)
			{
				draw_focus_ring(list, mod_panel, pal, this->anim_time_);
			}
			else if (show_finish_banner && this->focus_index_ == idx_banner)
			{
				draw_focus_ring(list, offset_rect_y(new_cup_btn, eh), pal, this->anim_time_);
			}
			else if (this->focus_index_ == idx_action)
			{
				draw_focus_ring(list, offset_rect_y(action_btn, eh), pal, this->anim_time_);
			}
			else if (this->focus_index_ == idx_back)
			{
				draw_focus_ring(list, offset_rect_y(back_btn, eh), pal, this->anim_time_);
			}
		}

		if (this->toast_timer_ > 0.0f && !this->toast_text_.empty())
		{
			const labrador::RectangleF toast(16.0f, 38.0f, 256.0f, 24.0f);
			draw_panel(list, toast, pal.accent, pal.bg, 1.5f);
			draw_centered_text(list, resources, small_font, toast, this->toast_text_, pal.accent);
		}
	}
}
