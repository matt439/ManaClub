#include "game/states/tournament_state.h"

#include "engine/core/state_context.h"
#include "engine/input/keyboard.h"
#include "engine/render/render_resources.h"
#include "game/card_renderer.h"
#include "game/resume_io.h"
#include "game/states/booster_open_state.h"
#include "game/states/duel_state.h"
#include "world/campaign.h"
#include "world/modifiers.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <exception>
#include <map>
#include <stdexcept>
#include <utility>

namespace manaclub::game
{
	namespace
	{
		// Layout constants for 288x512 baseline (bottom anchored by +eh up to 288x640).
		const labrador::RectangleF header_panel(8.0f, 6.0f, 272.0f, 44.0f);
		const labrador::RectangleF mod_panel(8.0f, 80.0f, 272.0f, 44.0f);
		const labrador::RectangleF main_panel_base(8.0f, 128.0f, 272.0f, 272.0f);

		const labrador::RectangleF legality_banner_base(12.0f, 406.0f, 264.0f, 24.0f);
		const labrador::RectangleF deck_info_strip_base(12.0f, 434.0f, 264.0f, 22.0f);
		const labrador::RectangleF new_cup_btn_base(12.0f, 406.0f, 264.0f, 44.0f);

		const labrador::RectangleF back_btn_base(12.0f, 462.0f, 88.0f, 40.0f);
		const labrador::RectangleF scout_btn_base(106.0f, 462.0f, 68.0f, 40.0f);
		const labrador::RectangleF action_btn_base(180.0f, 462.0f, 96.0f, 40.0f);

		// Swiss sub-tabs and round selector (inside main panel).
		const labrador::RectangleF swiss_tab_standings(14.0f, 132.0f, 128.0f, 18.0f);
		const labrador::RectangleF swiss_tab_pairings(146.0f, 132.0f, 128.0f, 18.0f);
		const labrador::RectangleF swiss_round_prev_btn(14.0f, 153.0f, 26.0f, 19.0f);
		const labrador::RectangleF swiss_round_label_rect(44.0f, 153.0f, 200.0f, 19.0f);
		const labrador::RectangleF swiss_round_next_btn(248.0f, 153.0f, 26.0f, 19.0f);

		// Challenge Cup loaner toggle rects (inside mod_panel).
		const labrador::RectangleF challenge_locked_rect(12.0f, 84.0f, 264.0f, 17.0f);
		const labrador::RectangleF challenge_deck_label_rect(12.0f, 104.0f, 174.0f, 17.0f);
		const labrador::RectangleF challenge_loaner_btn(190.0f, 104.0f, 86.0f, 17.0f);

		// Scouting Modal geometry (264x472 centered vertically).
		const labrador::RectangleF scout_modal_base(12.0f, 20.0f, 264.0f, 472.0f);
		const labrador::RectangleF scout_prev_btn_base(20.0f, 442.0f, 58.0f, 38.0f);
		const labrador::RectangleF scout_close_btn_base(84.0f, 442.0f, 120.0f, 38.0f);
		const labrador::RectangleF scout_next_btn_base(210.0f, 442.0f, 58.0f, 38.0f);

		// Format switch confirmation modal.
		const labrador::RectangleF confirm_modal_base(28.0f, 190.0f, 232.0f, 124.0f);
		const labrador::RectangleF confirm_cancel_btn_base(38.0f, 266.0f, 100.0f, 34.0f);
		const labrador::RectangleF confirm_switch_btn_base(150.0f, 266.0f, 100.0f, 34.0f);

		constexpr std::array<world::TournamentFormat, 4> format_tab_order = {
			world::TournamentFormat::knockout_8,
			world::TournamentFormat::swiss_4,
			world::TournamentFormat::daily_cup,
			world::TournamentFormat::weekly_cup,
		};

		const char* format_tab_label(world::TournamentFormat fmt) noexcept
		{
			switch (fmt)
			{
			case world::TournamentFormat::knockout_8: return "KNOCKOUT";
			case world::TournamentFormat::swiss_4: return "SWISS (4R)";
			case world::TournamentFormat::daily_cup: return "DAILY CUP";
			case world::TournamentFormat::weekly_cup: return "WEEKLY CUP";
			case world::TournamentFormat::legacy_4: return "LEGACY";
			}
			return "KNOCKOUT";
		}

		const char* format_header_title(
			world::TournamentFormat fmt,
			bool has_mods) noexcept
		{
			switch (fmt)
			{
			case world::TournamentFormat::knockout_8:
				return has_mods ? "MODIFIER CUP" : "KNOCKOUT CUP";
			case world::TournamentFormat::swiss_4:
				return "SWISS LEAGUE";
			case world::TournamentFormat::daily_cup:
				return "DAILY CUP";
			case world::TournamentFormat::weekly_cup:
				return "WEEKLY CUP";
			case world::TournamentFormat::legacy_4:
				return has_mods ? "MODIFIER CUP" : "LEGACY CUP";
			}
			return "KNOCKOUT CUP";
		}

		labrador::RectangleF format_tab_rect(std::size_t idx) noexcept
		{
			return labrador::RectangleF(8.0f + static_cast<float>(idx) * 69.0f, 54.0f, 65.0f, 22.0f);
		}

		labrador::RectangleF modifier_chip_rect(std::size_t idx) noexcept
		{
			const std::size_t col = idx % 4u;
			const std::size_t row = idx / 4u;
			return labrador::RectangleF(
				12.0f + static_cast<float>(col) * 67.0f,
				84.0f + static_cast<float>(row) * 20.0f,
				63.0f,
				17.0f);
		}

		struct BracketLayout
		{
			std::array<labrador::RectangleF, 4> qf{};
			std::array<labrador::RectangleF, 2> sf{};
			labrador::RectangleF fin{};
			labrador::RectangleF champion_box{};
			labrador::RectangleF footer_strip{};
		};

		BracketLayout compute_bracket_layout(float eh) noexcept
		{
			BracketLayout l;
			constexpr float match_h = 46.0f;
			constexpr float tree_top = 147.0f;
			const float extra_gap = std::floor(eh / 3.0f);
			const float qf_gap = 10.0f + extra_gap;
			for (std::size_t i = 0; i < 4; ++i)
			{
				l.qf[i] = labrador::RectangleF(
					11.0f,
					tree_top + static_cast<float>(i) * (match_h + qf_gap),
					86.0f,
					match_h);
			}
			const float sf0_cy = 0.5f * ((l.qf[0].y + match_h * 0.5f) + (l.qf[1].y + match_h * 0.5f));
			const float sf1_cy = 0.5f * ((l.qf[2].y + match_h * 0.5f) + (l.qf[3].y + match_h * 0.5f));
			l.sf[0] = labrador::RectangleF(107.0f, std::floor(sf0_cy - match_h * 0.5f), 78.0f, match_h);
			l.sf[1] = labrador::RectangleF(107.0f, std::floor(sf1_cy - match_h * 0.5f), 78.0f, match_h);
			const float fin_cy = 0.5f * (sf0_cy + sf1_cy);
			l.fin = labrador::RectangleF(195.0f, std::floor(fin_cy - match_h * 0.5f), 82.0f, match_h);
			l.champion_box = labrador::RectangleF(195.0f, l.fin.y + match_h + 6.0f, 82.0f, 38.0f);
			l.footer_strip = labrador::RectangleF(12.0f, 366.0f + eh, 264.0f, 29.0f);
			return l;
		}

		labrador::RectangleF bracket_slot_rect(
			const labrador::RectangleF& match_rect,
			int half) noexcept
		{
			return labrador::RectangleF(
				match_rect.x + 1.0f,
				match_rect.y + 1.0f + static_cast<float>(half) * 22.0f,
				match_rect.width - 2.0f,
				22.0f);
		}

		labrador::RectangleF swiss_standing_row_rect(std::size_t idx, float eh) noexcept
		{
			const float row_pitch = 21.0f + std::floor(eh / 16.0f);
			return labrador::RectangleF(12.0f, 167.0f + static_cast<float>(idx) * row_pitch, 264.0f, 19.0f);
		}

		labrador::RectangleF swiss_pairing_card_rect(std::size_t idx, float eh) noexcept
		{
			const float pitch = 54.0f + std::floor(eh / 4.0f);
			return labrador::RectangleF(14.0f, 178.0f + static_cast<float>(idx) * pitch, 260.0f, 48.0f);
		}

		labrador::RectangleF legacy_round_card_rect(std::size_t idx, float eh) noexcept
		{
			const float pitch = 66.0f + std::floor(eh / 4.0f);
			return labrador::RectangleF(12.0f, 134.0f + static_cast<float>(idx) * pitch, 264.0f, 60.0f);
		}

		rules::DuelModifier single_legacy_modifier(rules::ModifierFlags flags) noexcept
		{
			if (flags.count() != 1)
			{
				return rules::DuelModifier::none;
			}
			if (flags.has(rules::ModifierFlag::pauper)) return rules::DuelModifier::pauper;
			if (flags.has(rules::ModifierFlag::singleton)) return rules::DuelModifier::singleton;
			if (flags.has(rules::ModifierFlag::turbo_mana)) return rules::DuelModifier::turbo_mana;
			if (flags.has(rules::ModifierFlag::fast_start)) return rules::DuelModifier::fast_start;
			if (flags.has(rules::ModifierFlag::emblem_power)) return rules::DuelModifier::emblem_power;
			if (flags.has(rules::ModifierFlag::emblem_draw)) return rules::DuelModifier::emblem_draw;
			return rules::DuelModifier::none;
		}

		std::string ai_tier_label(rules::AiDifficulty tier)
		{
			switch (tier)
			{
			case rules::AiDifficulty::rookie: return "ROOKIE";
			case rules::AiDifficulty::veteran: return "VETERAN";
			case rules::AiDifficulty::master: return "MASTER";
			}
			return "VETERAN";
		}

		std::string ai_tier_short(rules::AiDifficulty tier)
		{
			switch (tier)
			{
			case rules::AiDifficulty::rookie: return "R";
			case rules::AiDifficulty::veteran: return "V";
			case rules::AiDifficulty::master: return "M";
			}
			return "V";
		}

		labrador::Colour ai_tier_colour(rules::AiDifficulty tier, const PaletteColours& pal) noexcept
		{
			switch (tier)
			{
			case rules::AiDifficulty::rookie: return pal.text_muted;
			case rules::AiDifficulty::veteran: return pal.accent;
			case rules::AiDifficulty::master: return pal.danger;
			}
			return pal.accent;
		}

		std::string format_omw_pct(double omw_pct)
		{
			char buf[24];
			std::snprintf(buf, sizeof(buf), "%.1f%%", omw_pct * 100.0);
			return std::string(buf);
		}

		std::string format_record(const world::TournamentEntrant& e)
		{
			return std::to_string(e.match_wins) + "-" +
				std::to_string(e.match_draws) + "-" +
				std::to_string(e.match_losses);
		}

		std::string format_card_type_line(const rules::CardDef& card)
		{
			std::string line;
			switch (card.type)
			{
			case rules::CardType::land: line = "Land"; break;
			case rules::CardType::creature: line = "Creature"; break;
			case rules::CardType::sorcery: line = "Sorcery"; break;
			case rules::CardType::instant: line = "Instant"; break;
			case rules::CardType::artifact:
				line = card.is_equipment ? "Equipment" : "Artifact";
				break;
			case rules::CardType::enchantment:
				line = card.is_aura ? "Aura" : (rules::is_saga(card) ? "Saga" : "Enchant");
				break;
			}
			if (!card.subtypes.empty())
			{
				line += " - " + card.subtypes.front();
			}
			if (card.type == rules::CardType::creature)
			{
				line += " " + std::to_string(card.power) + "/" + std::to_string(card.toughness);
			}
			switch (card.rarity)
			{
			case rules::CardRarity::common: line += " [C]"; break;
			case rules::CardRarity::uncommon: line += " [U]"; break;
			case rules::CardRarity::rare: line += " [R]"; break;
			}
			return line;
		}

		std::string format_entrant_short_label(
			const world::TournamentBracket& bracket,
			int seat)
		{
			if (seat < 0)
			{
				return "TBD";
			}
			const world::TournamentEntrant* e = world::find_tournament_entrant(bracket, seat);
			if (e == nullptr)
			{
				return "TBD";
			}
			return e->name;
		}

		void draw_bracket_connector(
			labrador::DrawList& list,
			float x0,
			float y0,
			float x1,
			float y1,
			const labrador::Colour& colour,
			float thickness = 2.0f)
		{
			const float mid_x = std::floor((x0 + x1) * 0.5f);
			const float half_t = thickness * 0.5f;
			// Horizontal stub from source box to mid_x.
			list.draw_rect(
				labrador::RectangleF(x0, std::floor(y0 - half_t), mid_x - x0 + half_t, thickness),
				colour);
			// Vertical trunk between y0 and y1.
			const float y_min = std::min(y0, y1);
			const float y_max = std::max(y0, y1);
			list.draw_rect(
				labrador::RectangleF(std::floor(mid_x - half_t), std::floor(y_min - half_t), thickness, (y_max - y_min) + thickness),
				colour);
			// Horizontal stub from mid_x to destination box.
			list.draw_rect(
				labrador::RectangleF(mid_x - half_t, std::floor(y1 - half_t), x1 - mid_x + half_t, thickness),
				colour);
		}

		std::vector<world::DeckEntry> entries_from_card_list(
			const std::vector<std::string>& cards)
		{
			std::map<std::string, int> counts;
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

		world::EntrantScoutReport build_report_from_entries(
			const world::PackData& pack,
			const std::vector<world::DeckEntry>& entries,
			rules::AiDifficulty tier)
		{
			world::EntrantScoutReport report;
			report.ai_tier = tier;
			world::CustomDeck tmp;
			tmp.entries = entries;
			report.stats = world::compute_deck_stats(tmp, pack);

			std::vector<const rules::CardDef*> non_lands;
			for (const world::DeckEntry& entry : entries)
			{
				if (entry.count <= 0)
				{
					continue;
				}
				const rules::CardDef* card = world::find_card(pack, entry.card_id);
				if (card == nullptr || card->type == rules::CardType::land || card->is_token)
				{
					continue;
				}
				if (std::find(non_lands.begin(), non_lands.end(), card) == non_lands.end())
				{
					non_lands.push_back(card);
				}
			}
			std::sort(
				non_lands.begin(),
				non_lands.end(),
				[](const rules::CardDef* a, const rules::CardDef* b)
				{
					const int ra = static_cast<int>(a->rarity);
					const int rb = static_cast<int>(b->rarity);
					if (ra != rb) return ra > rb;
					const int mva = a->cost.total();
					const int mvb = b->cost.total();
					if (mva != mvb) return mva > mvb;
					return a->id < b->id;
				});
			const std::size_t take = std::min<std::size_t>(3, non_lands.size());
			for (std::size_t i = 0; i < take; ++i)
			{
				report.signature_card_ids.push_back(non_lands[i]->id);
			}
			return report;
		}

		world::TournamentEntrant legacy_entrant_from_matchup(
			const world::TournamentMatchup& m,
			int idx)
		{
			world::TournamentEntrant e;
			e.seat = idx;
			e.is_player = false;
			e.club_id = m.club_id;
			e.npc_id = m.npc_id;
			e.name = m.npc_name;
			e.title = m.is_final ? "Cup Finalist" : m.npc_title;
			e.portrait = m.portrait;
			e.deck_id = m.deck_id;
			e.ai_tier = m.ai_tier;
			return e;
		}

		rules::ManaColor mana_color_at(std::size_t index) noexcept
		{
			return static_cast<rules::ManaColor>(index);
		}
	}

	TournamentState::TournamentState(std::shared_ptr<GameSession> session)
		: session_(std::move(session))
	{
		if (this->session_ == nullptr)
		{
			throw std::invalid_argument("TournamentState requires a non-null GameSession.");
		}
		this->last_reload_generation_ = this->session_->reload_generation();
	}

	TournamentState::TournamentState(
		std::shared_ptr<GameSession> session,
		world::TournamentBracket resumed_bracket,
		rules::DuelModifier cup_modifier,
		rules::ModifierFlags cup_modifiers)
		: session_(std::move(session))
		, has_active_cup_(
			!resumed_bracket.rounds.empty() || !resumed_bracket.bracket_matches.empty())
		, resumed_init_(true)
		, selected_format_(resumed_bracket.format)
		, use_loaner_deck_(!resumed_bracket.loaner_deck_id.empty())
		, bracket_(std::move(resumed_bracket))
	{
		if (this->session_ == nullptr)
		{
			throw std::invalid_argument("TournamentState requires a non-null GameSession.");
		}
		this->owns_resume_checkpoint_ = this->has_active_cup_;
		this->last_reload_generation_ = this->session_->reload_generation();

		this->apply_resumed_modifiers(cup_modifier, cup_modifiers);
		this->swiss_round_view_ = std::clamp(
			this->bracket_.current_round,
			0,
			std::max(0, this->bracket_.total_rounds - 1));
	}

	void TournamentState::init()
	{
		this->focus_zone_ = FocusZone::bottom_bar;
		this->focus_index_ = 2u; // PLAY!
		this->pending_resume_sync_ = false;
		this->scout_open_ = false;
		this->confirm_switch_open_ = false;
		this->last_reload_generation_ = this->session_->reload_generation();
		this->session_->stop_rumble();
		this->refresh_view();
		this->session_->audio.request_bgm(BgmTrack::cup);
		const bool was_resumed_ctor = this->resumed_init_;
		this->resumed_init_ = false;
		if (was_resumed_ctor && this->has_active_cup_)
		{
			if (this->bracket_.finished)
			{
				this->clear_tournament_resume();
			}
			else
			{
				this->show_toast("Cup resumed", 1.8f);
			}
		}
		else if (!was_resumed_ctor && this->try_restore_tournament_resume())
		{
			this->show_toast("Cup resumed", 1.8f);
		}
		else
		{
			this->start_cup_for_format(this->selected_format_);
		}
		this->announce(
			std::string(format_header_title(
				this->bracket_.format, !this->active_cup_modifiers().empty())) +
			". Round " + std::to_string(this->bracket_.current_round + 1) +
			" of " + std::to_string(std::max(1, this->bracket_.total_rounds)) + ".",
			false);
	}

	void TournamentState::on_activated()
	{
		if (this->session_ != nullptr)
		{
			this->session_->set_focus_muted(false);
		}
	}

	void TournamentState::on_deactivated()
	{
		if (this->session_ != nullptr)
		{
			this->session_->set_focus_muted(true);
		}
	}

	void TournamentState::on_resume()
	{
		this->session_->stop_rumble();
		this->refresh_view();
		this->sync_reload_generation();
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
		if (this->bracket_.format == world::TournamentFormat::swiss_4)
		{
			this->swiss_round_view_ = std::clamp(
				this->bracket_.current_round,
				0,
				std::max(0, this->bracket_.total_rounds - 1));
		}
		this->clamp_focus();
	}

	void TournamentState::apply_resumed_modifiers(
		rules::DuelModifier cup_modifier,
		rules::ModifierFlags cup_modifiers)
	{
		if (this->is_challenge_cup())
		{
			return;
		}
		rules::ModifierFlags merged = this->bracket_.locked_modifiers;
		if (!cup_modifiers.empty())
		{
			rules::ModifierFlags candidate = merged;
			candidate.bits |= cup_modifiers.bits;
			if (!world::modifiers_conflict(candidate))
			{
				merged = candidate;
			}
		}
		if (cup_modifier != rules::DuelModifier::none)
		{
			rules::ModifierFlags candidate = merged;
			candidate.add(cup_modifier);
			if (!world::modifiers_conflict(candidate))
			{
				merged = candidate;
			}
		}
		this->bracket_.locked_modifiers = merged;
		this->custom_modifiers_ = merged;
	}

	bool TournamentState::try_restore_tournament_resume()
	{
		if (this->session_ == nullptr || !this->session_->enable_saves)
		{
			return false;
		}
		try
		{
			if (!resume_snapshot_exists(this->session_->pack.id))
			{
				return false;
			}
			std::optional<ResumeSnapshot> snap = this->session_->model.load_resume();
			if (!snap.has_value() ||
				!snap->tournament.has_value() ||
				snap->tournament->finished ||
				snap->duel_context.has_value() ||
				snap->limited_run.has_value())
			{
				return false;
			}
			if (snap->tournament->rounds.empty() &&
				snap->tournament->bracket_matches.empty())
			{
				return false;
			}
			this->bracket_ = std::move(*snap->tournament);
			this->selected_format_ = this->bracket_.format;
			this->use_loaner_deck_ = !this->bracket_.loaner_deck_id.empty();
			this->has_active_cup_ = true;
			this->owns_resume_checkpoint_ = true;
			this->apply_resumed_modifiers(snap->cup_modifier, snap->cup_modifiers);
			this->swiss_round_view_ = std::clamp(
				this->bracket_.current_round,
				0,
				std::max(0, this->bracket_.total_rounds - 1));
			this->clamp_focus();
			return true;
		}
		catch (const std::exception&)
		{
			return false;
		}
	}

	void TournamentState::save_tournament_resume()
	{
		if (this->session_ == nullptr || !this->session_->enable_saves ||
			!this->has_active_cup_ || this->bracket_.finished)
		{
			return;
		}
		try
		{
			const rules::ModifierFlags mods = this->active_cup_modifiers();
			world::TournamentBracket saved_bracket = this->bracket_;
			if (this->is_challenge_cup() && !this->use_loaner_deck_)
			{
				saved_bracket.loaner_deck_id.clear();
				if (!saved_bracket.entrants.empty() && saved_bracket.entrants.front().is_player)
				{
					saved_bracket.entrants.front().deck_id.clear();
				}
			}
			ResumeSnapshot snap;
			snap.schema_version = current_resume_schema_version;
			snap.pack_id = this->session_->pack.id;
			snap.tournament = std::move(saved_bracket);
			snap.cup_modifier = single_legacy_modifier(mods);
			snap.cup_modifiers = mods;
			this->session_->model.save_resume(snap);
			this->owns_resume_checkpoint_ = true;
		}
		catch (const std::exception&)
		{
			// Never interrupt gameplay on transient checkpoint write failures.
		}
	}

	void TournamentState::clear_tournament_resume()
	{
		if (this->session_ == nullptr || !this->session_->enable_saves ||
			!this->owns_resume_checkpoint_)
		{
			return;
		}
		try
		{
			if (resume_snapshot_exists(this->session_->pack.id))
			{
				const std::optional<ResumeSnapshot> snap = this->session_->model.load_resume();
				if (snap.has_value())
				{
					const bool is_tournament =
						snap->tournament.has_value() &&
						!snap->limited_run.has_value() &&
						(!snap->duel_context.has_value() ||
							snap->duel_context->kind == DuelResumeKind::tournament);
					if (!is_tournament)
					{
						this->owns_resume_checkpoint_ = false;
						return;
					}
					this->session_->model.clear_resume();
				}
			}
			this->owns_resume_checkpoint_ = false;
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

	void TournamentState::announce(std::string_view text, bool assertive) const noexcept
	{
		if (this->session_ != nullptr)
		{
			this->session_->announce_accessibility(text, assertive);
		}
	}

	void TournamentState::refresh_view()
	{
		if (this->session_->app == nullptr)
		{
			return;
		}
		const PortraitView view = this->session_->portrait_view();
		this->viewport_ = view.viewport;
		this->camera_ = view.camera;
		this->view_height_ = view.logical_h;
	}

	void TournamentState::sync_reload_generation()
	{
		if (this->session_ == nullptr)
		{
			return;
		}
		const std::uint64_t gen = this->session_->reload_generation();
		if (gen == this->last_reload_generation_)
		{
			return;
		}
		this->last_reload_generation_ = gen;
		if (!this->bracket_.loaner_deck_id.empty() &&
			world::find_deck(this->session_->pack, this->bracket_.loaner_deck_id) == nullptr)
		{
			this->bracket_.loaner_deck_id.clear();
			this->use_loaner_deck_ = false;
		}
		if (this->scout_open_)
		{
			if (this->scout_is_legacy_)
			{
				if (this->scout_legacy_index_ >= this->bracket_.rounds.size())
				{
					this->scout_open_ = false;
				}
				else
				{
					this->scout_entrant_ = legacy_entrant_from_matchup(
						this->bracket_.rounds[this->scout_legacy_index_],
						static_cast<int>(this->scout_legacy_index_));
					this->scout_report_ = this->build_scout_report_for_entrant(
						this->scout_entrant_, &this->scout_deck_name_);
				}
			}
			else if (const world::TournamentEntrant* e =
				world::find_tournament_entrant(this->bracket_, this->scout_entrant_.seat))
			{
				this->scout_entrant_ = *e;
				this->scout_report_ = this->build_scout_report_for_entrant(
					this->scout_entrant_, &this->scout_deck_name_);
			}
			else
			{
				this->scout_open_ = false;
			}
		}
		this->swiss_round_view_ = std::clamp(
			this->swiss_round_view_,
			0,
			std::max(0, this->bracket_.total_rounds - 1));
		this->clamp_focus();
	}

	bool TournamentState::is_format_locked() const noexcept
	{
		return this->has_active_cup_ && !this->bracket_.finished && this->bracket_.current_round > 0;
	}

	bool TournamentState::is_challenge_cup() const noexcept
	{
		return this->bracket_.format == world::TournamentFormat::daily_cup ||
			this->bracket_.format == world::TournamentFormat::weekly_cup;
	}

	bool TournamentState::using_loaner_deck() const noexcept
	{
		return this->is_challenge_cup() &&
			this->use_loaner_deck_ &&
			!this->bracket_.loaner_deck_id.empty();
	}

	rules::ModifierFlags TournamentState::active_cup_modifiers() const noexcept
	{
		if (this->is_challenge_cup() ||
			this->bracket_.format == world::TournamentFormat::legacy_4)
		{
			return this->bracket_.locked_modifiers;
		}
		if (this->is_format_locked())
		{
			return this->bracket_.locked_modifiers;
		}
		return this->custom_modifiers_;
	}

	void TournamentState::start_cup_for_format(world::TournamentFormat format)
	{
		const world::TournamentFormat target =
			(format == world::TournamentFormat::legacy_4)
				? world::TournamentFormat::knockout_8
				: format;
		this->selected_format_ = target;
		this->scout_open_ = false;
		this->confirm_switch_open_ = false;

		switch (target)
		{
		case world::TournamentFormat::knockout_8:
			this->bracket_ = world::generate_knockout_cup(
				this->session_->pack,
				this->session_->next_rng_seed(),
				this->custom_modifiers_);
			this->use_loaner_deck_ = false;
			break;
		case world::TournamentFormat::swiss_4:
			this->bracket_ = world::generate_swiss_league(
				this->session_->pack,
				this->session_->next_rng_seed(),
				this->custom_modifiers_);
			this->use_loaner_deck_ = false;
			this->swiss_sub_tab_ = SwissSubTab::standings;
			this->swiss_round_view_ = 0;
			break;
		case world::TournamentFormat::daily_cup:
			this->bracket_ = world::generate_daily_cup(
				this->session_->pack,
				world::current_utc_day_seed());
			this->use_loaner_deck_ = !this->bracket_.loaner_deck_id.empty();
			break;
		case world::TournamentFormat::weekly_cup:
			this->bracket_ = world::generate_weekly_cup(
				this->session_->pack,
				world::current_utc_week_seed());
			this->use_loaner_deck_ = !this->bracket_.loaner_deck_id.empty();
			break;
		case world::TournamentFormat::legacy_4:
			break;
		}
		this->has_active_cup_ =
			!this->bracket_.rounds.empty() || !this->bracket_.bracket_matches.empty();
		this->clamp_focus();
	}

	void TournamentState::request_format_switch(world::TournamentFormat format)
	{
		if (format == this->bracket_.format && !this->bracket_.finished)
		{
			return;
		}
		if (this->is_format_locked())
		{
			this->confirm_switch_open_ = true;
			this->pending_format_ = format;
			this->confirm_switch_focus_ = 0;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->announce("Switch format? Current cup progress will be lost.", true);
			return;
		}
		this->clear_tournament_resume();
		this->start_cup_for_format(format);
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->announce(std::string(format_tab_label(format)) + " selected.", false);
	}

	void TournamentState::toggle_modifier_flag_at(std::size_t index)
	{
		if (this->is_challenge_cup() || this->bracket_.format == world::TournamentFormat::legacy_4)
		{
			this->show_toast(
				world::format_modifiers_label(this->active_cup_modifiers()), 2.2f);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (this->is_format_locked())
		{
			this->show_toast("Finish cup to change mods!", 2.0f);
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->announce("Modifiers are locked while a cup is in progress.", true);
			return;
		}
		const auto& all_flags = world::all_modifier_flags();
		if (index >= all_flags.size() || !all_flags[index].flag.has_value())
		{
			return;
		}
		const rules::ModifierFlag flag = *all_flags[index].flag;
		const rules::ModifierFlags before = this->custom_modifiers_;
		const rules::ModifierFlags after = world::toggle_modifier_flag(before, flag);
		const bool was_enabled = before.has(flag);
		const bool replaced_conflict =
			!was_enabled && ((before.bits & world::modifier_conflicts_mask(flag)) != 0);

		this->custom_modifiers_ = after;
		this->bracket_.locked_modifiers = after;
		this->session_->audio.play_sfx(SfxId::ui_tap);

		if (replaced_conflict)
		{
			this->show_toast(all_flags[index].label + " replaced conflicting mod", 2.0f);
		}
		else
		{
			this->show_toast(
				all_flags[index].label + (was_enabled ? " OFF" : " ON"), 1.6f);
		}
		this->announce(
			all_flags[index].label + (was_enabled ? " disabled." : " enabled.") +
			" Active: " + world::format_modifiers_label(after) + ".",
			false);
	}

	void TournamentState::toggle_loaner_deck()
	{
		if (!this->is_challenge_cup() || this->bracket_.loaner_deck_id.empty())
		{
			return;
		}
		if (this->is_format_locked())
		{
			this->show_toast("Finish cup to swap deck!", 2.0f);
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}
		this->use_loaner_deck_ = !this->use_loaner_deck_;
		this->session_->audio.play_sfx(SfxId::ui_tap);
		std::string name;
		(void)this->active_player_deck_cards(&name);
		this->show_toast(
			this->use_loaner_deck_ ? ("Loaner: " + name) : ("My deck: " + name), 2.0f);
		this->announce(
			this->use_loaner_deck_ ? ("Using loaner deck " + name) : ("Using personal deck " + name),
			false);
	}

	std::vector<world::DeckEntry> TournamentState::active_player_deck_entries() const
	{
		if (this->using_loaner_deck())
		{
			if (const world::DeckDef* loaner =
				world::find_deck(this->session_->pack, this->bracket_.loaner_deck_id))
			{
				return loaner->entries;
			}
		}
		const auto& save = this->session_->save;
		if (save.active_deck_slot >= 0 &&
			static_cast<std::size_t>(save.active_deck_slot) < save.custom_decks.size())
		{
			const world::CustomDeck& custom =
				save.custom_decks[static_cast<std::size_t>(save.active_deck_slot)];
			if (world::validate_custom_deck(custom, save, this->session_->pack).valid)
			{
				return custom.entries;
			}
		}
		return entries_from_card_list(
			world::resolve_active_player_deck(save, this->session_->pack));
	}

	std::vector<std::string> TournamentState::active_player_deck_cards(
		std::string* out_name) const
	{
		if (this->using_loaner_deck())
		{
			if (const world::DeckDef* loaner =
				world::find_deck(this->session_->pack, this->bracket_.loaner_deck_id))
			{
				if (out_name != nullptr)
				{
					*out_name = loaner->name;
				}
				return world::expand_deck(*loaner);
			}
		}
		return world::resolve_active_player_deck(
			this->session_->save, this->session_->pack, out_name);
	}

	TournamentState::DeckLegalityCheck TournamentState::check_player_deck_legality() const
	{
		DeckLegalityCheck check;
		if (this->using_loaner_deck())
		{
			return check;
		}
		const auto& save = this->session_->save;
		const world::CustomDeck* active_custom = nullptr;
		if (save.active_deck_slot >= 0 &&
			static_cast<std::size_t>(save.active_deck_slot) < save.custom_decks.size())
		{
			active_custom = &save.custom_decks[static_cast<std::size_t>(save.active_deck_slot)];
			const auto custom_check = world::validate_custom_deck(
				*active_custom,
				save,
				this->session_->pack);
			if (!custom_check.valid)
			{
				check.legal = false;
				check.error = "Fix deck in DECKS first!";
				check.errors.push_back(custom_check.error);
				return check;
			}
		}
		const rules::ModifierFlags mods = this->active_cup_modifiers();
		if (!mods.empty())
		{
			const world::ModifierLegalityResult mod_check = active_custom != nullptr
				? world::validate_deck_for_modifiers(
					active_custom->entries,
					active_custom->sideboard,
					this->session_->pack,
					mods)
				: world::validate_deck_for_modifiers(
					this->active_player_deck_entries(),
					{},
					this->session_->pack,
					mods);
			if (!mod_check.legal)
			{
				check.legal = false;
				check.error = mod_check.error;
				check.errors = mod_check.errors;
			}
		}
		return check;
	}

	int TournamentState::next_opponent_seat() const noexcept
	{
		if (this->bracket_.finished)
		{
			return -1;
		}
		for (const world::BracketMatchNode& node : this->bracket_.bracket_matches)
		{
			if (node.round_index == this->bracket_.current_round &&
				!node.completed &&
				node.is_player_match)
			{
				return (node.seat_a == 0) ? node.seat_b : node.seat_a;
			}
		}
		return -1;
	}

	std::vector<TournamentState::EntrantSlotHit> TournamentState::collect_entrant_hits(
		float eh) const
	{
		std::vector<EntrantSlotHit> hits;
		if (this->bracket_.format == world::TournamentFormat::legacy_4)
		{
			hits.reserve(this->bracket_.rounds.size());
			for (std::size_t i = 0; i < this->bracket_.rounds.size(); ++i)
			{
				hits.push_back(EntrantSlotHit{
					legacy_round_card_rect(i, eh),
					static_cast<int>(i),
					i,
					true,
				});
			}
			return hits;
		}

		if (this->bracket_.format == world::TournamentFormat::swiss_4)
		{
			if (this->swiss_sub_tab_ == SwissSubTab::standings)
			{
				const std::vector<world::TournamentStanding> standings =
					world::compute_tournament_standings(this->bracket_);
				hits.reserve(standings.size());
				for (std::size_t i = 0; i < standings.size(); ++i)
				{
					hits.push_back(EntrantSlotHit{
						swiss_standing_row_rect(i, eh),
						standings[i].seat,
						0,
						false,
					});
				}
			}
			else
			{
				std::size_t vis = 0;
				for (const world::BracketMatchNode& node : this->bracket_.bracket_matches)
				{
					if (node.round_index != this->swiss_round_view_)
					{
						continue;
					}
					const labrador::RectangleF card = swiss_pairing_card_rect(vis++, eh);
					if (node.seat_a >= 0)
					{
						hits.push_back(EntrantSlotHit{
							labrador::RectangleF(card.x + 4.0f, card.y + 13.0f, 112.0f, 31.0f),
							node.seat_a,
							0,
							false,
						});
					}
					if (node.seat_b >= 0)
					{
						hits.push_back(EntrantSlotHit{
							labrador::RectangleF(card.x + 144.0f, card.y + 13.0f, 112.0f, 31.0f),
							node.seat_b,
							0,
							false,
						});
					}
				}
			}
			return hits;
		}

		// Knockout 8 / Daily Cup / Weekly Cup bracket tree.
		const BracketLayout layout = compute_bracket_layout(eh);
		for (const world::BracketMatchNode& node : this->bracket_.bracket_matches)
		{
			labrador::RectangleF box{};
			if (node.round_index == 0 && node.slot_in_round >= 0 && node.slot_in_round < 4)
			{
				box = layout.qf[static_cast<std::size_t>(node.slot_in_round)];
			}
			else if (node.round_index == 1 && node.slot_in_round >= 0 && node.slot_in_round < 2)
			{
				box = layout.sf[static_cast<std::size_t>(node.slot_in_round)];
			}
			else if (node.round_index == 2 && node.slot_in_round == 0)
			{
				box = layout.fin;
			}
			else
			{
				continue;
			}
			if (node.seat_a >= 0)
			{
				hits.push_back(EntrantSlotHit{
					bracket_slot_rect(box, 0),
					node.seat_a,
					0,
					false,
				});
			}
			if (node.seat_b >= 0)
			{
				hits.push_back(EntrantSlotHit{
					bracket_slot_rect(box, 1),
					node.seat_b,
					0,
					false,
				});
			}
		}
		return hits;
	}

	world::EntrantScoutReport TournamentState::build_scout_report_for_entrant(
		const world::TournamentEntrant& entrant,
		std::string* out_deck_name) const
	{
		if (entrant.is_player)
		{
			std::string deck_name;
			(void)this->active_player_deck_cards(&deck_name);
			if (out_deck_name != nullptr)
			{
				*out_deck_name = this->using_loaner_deck()
					? ("Loaner: " + deck_name)
					: deck_name;
			}
			return build_report_from_entries(
				this->session_->pack,
				this->active_player_deck_entries(),
				entrant.ai_tier);
		}
		if (out_deck_name != nullptr)
		{
			if (const world::DeckDef* deck =
				world::find_deck(this->session_->pack, entrant.deck_id))
			{
				*out_deck_name = deck->name;
			}
			else
			{
				*out_deck_name = entrant.deck_id;
			}
		}
		return world::scout_tournament_entrant(this->session_->pack, entrant);
	}

	void TournamentState::open_scout_for_seat(int seat)
	{
		const world::TournamentEntrant* e = world::find_tournament_entrant(this->bracket_, seat);
		if (e == nullptr)
		{
			return;
		}
		this->scout_is_legacy_ = false;
		this->scout_entrant_ = *e;
		this->scout_report_ = this->build_scout_report_for_entrant(
			this->scout_entrant_, &this->scout_deck_name_);
		this->scout_open_ = true;
		this->scout_focus_ = 1; // CLOSE
		this->session_->audio.play_sfx(SfxId::ui_tap);

		std::string msg = "Scout " + e->name;
		if (!e->is_player)
		{
			msg += ", " + ai_tier_label(e->ai_tier) + " AI";
		}
		msg += ", deck " + this->scout_deck_name_ +
			", " + std::to_string(this->scout_report_.stats.total_cards) + " cards.";
		this->announce(msg, false);
	}

	void TournamentState::open_scout_for_legacy_round(std::size_t round_index)
	{
		if (round_index >= this->bracket_.rounds.size())
		{
			return;
		}
		this->scout_is_legacy_ = true;
		this->scout_legacy_index_ = round_index;
		this->scout_entrant_ = legacy_entrant_from_matchup(
			this->bracket_.rounds[round_index], static_cast<int>(round_index));
		this->scout_report_ = this->build_scout_report_for_entrant(
			this->scout_entrant_, &this->scout_deck_name_);
		this->scout_open_ = true;
		this->scout_focus_ = 1;
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->announce(
			"Scout " + this->scout_entrant_.name + ", " +
			ai_tier_label(this->scout_entrant_.ai_tier) + " AI, deck " +
			this->scout_deck_name_ + ".",
			false);
	}

	void TournamentState::open_scout_for_next_opponent()
	{
		if (this->bracket_.format == world::TournamentFormat::legacy_4)
		{
			if (!this->bracket_.rounds.empty())
			{
				const std::size_t idx = std::min<std::size_t>(
					static_cast<std::size_t>(std::max(0, this->bracket_.current_round)),
					this->bracket_.rounds.size() - 1u);
				this->open_scout_for_legacy_round(idx);
			}
			return;
		}
		const int opp_seat = this->next_opponent_seat();
		if (opp_seat >= 0)
		{
			this->open_scout_for_seat(opp_seat);
			return;
		}
		if (!this->bracket_.entrants.empty())
		{
			const int fallback = (this->bracket_.entrants.size() > 1u)
				? this->bracket_.entrants[1].seat
				: this->bracket_.entrants.front().seat;
			this->open_scout_for_seat(fallback);
		}
	}

	void TournamentState::cycle_scout_entrant(int delta)
	{
		const int saved_focus = std::clamp(this->scout_focus_, 0, 2);
		if (this->scout_is_legacy_)
		{
			const int n = static_cast<int>(this->bracket_.rounds.size());
			if (n <= 0)
			{
				return;
			}
			int next = (static_cast<int>(this->scout_legacy_index_) + delta) % n;
			if (next < 0) next += n;
			this->open_scout_for_legacy_round(static_cast<std::size_t>(next));
			this->scout_focus_ = saved_focus;
			return;
		}
		const int n = static_cast<int>(this->bracket_.entrants.size());
		if (n <= 0)
		{
			return;
		}
		int cur = 0;
		for (int i = 0; i < n; ++i)
		{
			if (this->bracket_.entrants[static_cast<std::size_t>(i)].seat == this->scout_entrant_.seat)
			{
				cur = i;
				break;
			}
		}
		int next = (cur + delta) % n;
		if (next < 0) next += n;
		this->open_scout_for_seat(this->bracket_.entrants[static_cast<std::size_t>(next)].seat);
		this->scout_focus_ = saved_focus;
	}

	void TournamentState::close_scout_modal()
	{
		this->scout_open_ = false;
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->announce("Scout modal closed.", false);
	}

	void TournamentState::clamp_focus()
	{
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const bool has_mod_controls =
			!this->is_format_locked() &&
			this->bracket_.format != world::TournamentFormat::legacy_4 &&
			(!this->is_challenge_cup() || !this->bracket_.loaner_deck_id.empty());
		const bool has_content_sub =
			this->bracket_.format == world::TournamentFormat::swiss_4;
		const std::vector<EntrantSlotHit> hits = this->collect_entrant_hits(eh);

		if (this->focus_zone_ == FocusZone::modifiers && !has_mod_controls)
		{
			this->focus_zone_ = FocusZone::bottom_bar;
			this->focus_index_ = 2u;
		}
		if (this->focus_zone_ == FocusZone::content_sub && !has_content_sub)
		{
			this->focus_zone_ = FocusZone::entrants;
			this->focus_index_ = 0u;
		}
		if (this->focus_zone_ == FocusZone::banner && !this->bracket_.finished)
		{
			this->focus_zone_ = FocusZone::bottom_bar;
			this->focus_index_ = 2u;
		}
		if (this->focus_zone_ == FocusZone::entrants && hits.empty())
		{
			this->focus_zone_ = FocusZone::bottom_bar;
			this->focus_index_ = 2u;
		}

		switch (this->focus_zone_)
		{
		case FocusZone::format_tabs:
			this->focus_index_ = std::min<std::size_t>(this->focus_index_, 3u);
			break;
		case FocusZone::modifiers:
			if (this->is_challenge_cup())
			{
				this->focus_index_ = 0u;
			}
			else
			{
				const std::size_t count = world::all_modifier_flags().size();
				this->focus_index_ = (count > 0) ? std::min(this->focus_index_, count - 1u) : 0u;
			}
			break;
		case FocusZone::content_sub:
		{
			const std::size_t max_sub = (this->swiss_sub_tab_ == SwissSubTab::pairings) ? 3u : 1u;
			this->focus_index_ = std::min(this->focus_index_, max_sub);
			break;
		}
		case FocusZone::entrants:
			this->focus_index_ = hits.empty() ? 0u : std::min(this->focus_index_, hits.size() - 1u);
			break;
		case FocusZone::banner:
			this->focus_index_ = 0u;
			break;
		case FocusZone::bottom_bar:
			this->focus_index_ = std::min<std::size_t>(this->focus_index_, 2u);
			break;
		}
	}

	void TournamentState::move_focus_vertical(int delta)
	{
		if (delta == 0)
		{
			return;
		}
		// Inside the 2x4 modifier chip grid, move between row 0 and row 1 first.
		if (this->focus_zone_ == FocusZone::modifiers && !this->is_challenge_cup())
		{
			if (delta > 0 && this->focus_index_ < 4u)
			{
				this->focus_index_ = std::min(this->focus_index_ + 4u, world::all_modifier_flags().size() - 1u);
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->announce_current_focus();
				return;
			}
			if (delta < 0 && this->focus_index_ >= 4u)
			{
				this->focus_index_ -= 4u;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->announce_current_focus();
				return;
			}
		}

		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		std::vector<FocusZone> zones;
		zones.push_back(FocusZone::format_tabs);
		if (!this->is_format_locked() &&
			this->bracket_.format != world::TournamentFormat::legacy_4 &&
			(!this->is_challenge_cup() || !this->bracket_.loaner_deck_id.empty()))
		{
			zones.push_back(FocusZone::modifiers);
		}
		if (this->bracket_.format == world::TournamentFormat::swiss_4)
		{
			zones.push_back(FocusZone::content_sub);
		}
		if (!this->collect_entrant_hits(eh).empty())
		{
			zones.push_back(FocusZone::entrants);
		}
		if (this->bracket_.finished)
		{
			zones.push_back(FocusZone::banner);
		}
		zones.push_back(FocusZone::bottom_bar);

		std::size_t pos = 0;
		for (std::size_t i = 0; i < zones.size(); ++i)
		{
			if (zones[i] == this->focus_zone_)
			{
				pos = i;
				break;
			}
		}
		const int n = static_cast<int>(zones.size());
		int next = (static_cast<int>(pos) + (delta > 0 ? 1 : -1)) % n;
		if (next < 0) next += n;
		this->focus_zone_ = zones[static_cast<std::size_t>(next)];
		this->focus_index_ = (this->focus_zone_ == FocusZone::bottom_bar) ? 2u : 0u;
		this->clamp_focus();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->announce_current_focus();
	}

	void TournamentState::move_focus_horizontal(int delta)
	{
		if (delta == 0)
		{
			return;
		}
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		switch (this->focus_zone_)
		{
		case FocusZone::format_tabs:
		{
			int next = (static_cast<int>(this->focus_index_) + delta) % 4;
			if (next < 0) next += 4;
			this->focus_index_ = static_cast<std::size_t>(next);
			break;
		}
		case FocusZone::modifiers:
			if (!this->is_challenge_cup())
			{
				const std::size_t row = this->focus_index_ / 4u;
				int col = static_cast<int>(this->focus_index_ % 4u) + delta;
				col = (col % 4 + 4) % 4;
				const std::size_t target = row * 4u + static_cast<std::size_t>(col);
				if (target < world::all_modifier_flags().size())
				{
					this->focus_index_ = target;
				}
			}
			break;
		case FocusZone::content_sub:
		{
			const int count = (this->swiss_sub_tab_ == SwissSubTab::pairings) ? 4 : 2;
			int next = (static_cast<int>(this->focus_index_) + delta) % count;
			if (next < 0) next += count;
			this->focus_index_ = static_cast<std::size_t>(next);
			break;
		}
		case FocusZone::entrants:
		{
			const auto hits = this->collect_entrant_hits(eh);
			if (!hits.empty())
			{
				const int n = static_cast<int>(hits.size());
				int next = (static_cast<int>(this->focus_index_) + delta) % n;
				if (next < 0) next += n;
				this->focus_index_ = static_cast<std::size_t>(next);
			}
			break;
		}
		case FocusZone::banner:
			break;
		case FocusZone::bottom_bar:
		{
			int next = (static_cast<int>(this->focus_index_) + delta) % 3;
			if (next < 0) next += 3;
			this->focus_index_ = static_cast<std::size_t>(next);
			break;
		}
		}
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->announce_current_focus();
	}

	void TournamentState::activate_focus()
	{
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		switch (this->focus_zone_)
		{
		case FocusZone::format_tabs:
			if (this->focus_index_ < format_tab_order.size())
			{
				this->request_format_switch(format_tab_order[this->focus_index_]);
			}
			break;
		case FocusZone::modifiers:
			if (this->is_challenge_cup())
			{
				this->toggle_loaner_deck();
			}
			else
			{
				this->toggle_modifier_flag_at(this->focus_index_);
			}
			break;
		case FocusZone::content_sub:
			if (this->focus_index_ == 0u)
			{
				this->swiss_sub_tab_ = SwissSubTab::standings;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->announce("Standings view.", false);
			}
			else if (this->focus_index_ == 1u)
			{
				this->swiss_sub_tab_ = SwissSubTab::pairings;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->announce("Pairings view, Round " + std::to_string(this->swiss_round_view_ + 1) + ".", false);
			}
			else if (this->focus_index_ == 2u)
			{
				const int total = std::max(1, this->bracket_.total_rounds);
				this->swiss_round_view_ = (this->swiss_round_view_ - 1 + total) % total;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->announce("Round " + std::to_string(this->swiss_round_view_ + 1) + ".", false);
			}
			else if (this->focus_index_ == 3u)
			{
				const int total = std::max(1, this->bracket_.total_rounds);
				this->swiss_round_view_ = (this->swiss_round_view_ + 1) % total;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->announce("Round " + std::to_string(this->swiss_round_view_ + 1) + ".", false);
			}
			break;
		case FocusZone::entrants:
		{
			const auto hits = this->collect_entrant_hits(eh);
			if (this->focus_index_ < hits.size())
			{
				const EntrantSlotHit& h = hits[this->focus_index_];
				if (h.is_legacy)
				{
					this->open_scout_for_legacy_round(h.legacy_round_index);
				}
				else
				{
					this->open_scout_for_seat(h.seat);
				}
			}
			break;
		}
		case FocusZone::banner:
			if (!this->session_->save.pending_bonus_boosters.empty())
			{
				this->open_prize_pack();
			}
			else
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->start_cup_for_format(this->selected_format_);
			}
			break;
		case FocusZone::bottom_bar:
			if (this->focus_index_ == 0u)
			{
				this->session_->stop_rumble();
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->context()->pop();
			}
			else if (this->focus_index_ == 1u)
			{
				this->open_scout_for_next_opponent();
			}
			else
			{
				if (this->bracket_.finished)
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->start_cup_for_format(this->selected_format_);
				}
				else
				{
					this->launch_current_round();
				}
			}
			break;
		}
	}

	void TournamentState::announce_current_focus() const noexcept
	{
		switch (this->focus_zone_)
		{
		case FocusZone::format_tabs:
			if (this->focus_index_ < format_tab_order.size())
			{
				this->announce(std::string(format_tab_label(format_tab_order[this->focus_index_])) + " tab.", false);
			}
			break;
		case FocusZone::modifiers:
			if (this->is_challenge_cup())
			{
				this->announce(
					this->use_loaner_deck_ ? "Switch to personal deck." : "Switch to loaner deck.",
					false);
			}
			else
			{
				const auto& flags = world::all_modifier_flags();
				if (this->focus_index_ < flags.size() && flags[this->focus_index_].flag.has_value())
				{
					const bool on = this->custom_modifiers_.has(*flags[this->focus_index_].flag);
					this->announce(
						flags[this->focus_index_].label + (on ? " active" : " off") + ".", false);
				}
			}
			break;
		case FocusZone::content_sub:
			if (this->focus_index_ == 0u) this->announce("Standings tab.", false);
			else if (this->focus_index_ == 1u) this->announce("Pairings tab.", false);
			else if (this->focus_index_ == 2u) this->announce("Previous round.", false);
			else this->announce("Next round.", false);
			break;
		case FocusZone::entrants:
		{
			const float eh = std::max(0.0f, this->view_height_ - logical_height);
			const auto hits = this->collect_entrant_hits(eh);
			if (this->focus_index_ < hits.size())
			{
				const EntrantSlotHit& h = hits[this->focus_index_];
				if (h.is_legacy && h.legacy_round_index < this->bracket_.rounds.size())
				{
					this->announce(
						"Scout " + this->bracket_.rounds[h.legacy_round_index].npc_name + ".", false);
				}
				else if (const world::TournamentEntrant* e =
					world::find_tournament_entrant(this->bracket_, h.seat))
				{
					this->announce("Scout " + e->name + ".", false);
				}
			}
			break;
		}
		case FocusZone::banner:
			this->announce(
				!this->session_->save.pending_bonus_boosters.empty()
					? "Open prize pack."
					: "Play new cup.",
				false);
			break;
		case FocusZone::bottom_bar:
			if (this->focus_index_ == 0u) this->announce("Back.", false);
			else if (this->focus_index_ == 1u) this->announce("Scout opponent.", false);
			else this->announce(this->bracket_.finished ? "New cup." : "Play round.", false);
			break;
		}
	}

	void TournamentState::launch_current_round()
	{
		if (!this->has_active_cup_ || this->bracket_.finished ||
			this->bracket_.current_round < 0 ||
			static_cast<std::size_t>(this->bracket_.current_round) >= this->bracket_.rounds.size())
		{
			return;
		}

		const DeckLegalityCheck check = this->check_player_deck_legality();
		if (!check.legal)
		{
			this->show_toast(check.error, 2.5f);
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->announce(check.error, true);
			return;
		}

		const rules::ModifierFlags active_mods = this->active_cup_modifiers();
		const rules::DuelModifier compat_mod = single_legacy_modifier(active_mods);
		if (!this->is_challenge_cup() &&
			this->bracket_.format != world::TournamentFormat::legacy_4)
		{
			this->bracket_.locked_modifiers = active_mods;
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
			this->active_player_deck_cards(&player_deck_name);
		const world::DeckDef* npc_deck = world::find_deck(this->session_->pack, m.deck_id);
		const std::vector<std::string> opp_cards =
			npc_deck != nullptr ? world::expand_deck(*npc_deck) : std::vector<std::string>{};
		if (player_cards.empty() || opp_cards.empty())
		{
			this->show_toast("Unable to start match: empty deck", 2.0f);
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->announce("Unable to start match: empty deck.", true);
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
			active_mods);
		match.config.modifier = compat_mod;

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
		world::TournamentBracket saved_bracket = this->bracket_;
		if (this->is_challenge_cup() && !this->use_loaner_deck_)
		{
			saved_bracket.loaner_deck_id.clear();
			if (!saved_bracket.entrants.empty() && saved_bracket.entrants.front().is_player)
			{
				saved_bracket.entrants.front().deck_id.clear();
			}
		}
		snap.duel_context = std::move(ctx);
		snap.match_state = std::move(match);
		snap.tournament = std::move(saved_bracket);
		snap.cup_modifier = compat_mod;
		snap.cup_modifiers = active_mods;

		if (this->session_->enable_saves)
		{
			try
			{
				this->session_->model.save_resume(snap);
				this->owns_resume_checkpoint_ = true;
			}
			catch (const std::exception&)
			{
				// Never interrupt cup launch on transient checkpoint write failures.
			}
		}

		this->pending_resume_sync_ = true;
		this->session_->stop_rumble();
		this->session_->audio.play_sfx(SfxId::ui_tap);

		auto finished_challenge_win = std::make_shared<bool>(false);
		auto duel = DuelState::create_resumed(
			this->session_,
			std::move(snap),
			DuelState::MatchCompleteCallback{},
			/*show_resumed_toast=*/false);
		duel->set_match_complete_with_telemetry_callback(
			[this, active_mods, finished_challenge_win](
				int outcome,
				const world::DuelTelemetry& tel) -> world::DuelRewardSummary
			{
				const bool is_legacy =
					this->bracket_.format == world::TournamentFormat::legacy_4;
				const world::TournamentRoundSummary res = world::apply_tournament_round_result(
					this->session_->save,
					this->session_->pack,
					this->bracket_,
					outcome,
					tel);
				// Non-legacy formats already increment modifier_cups_won inside
				// world::apply_tournament_round_result().
				if (is_legacy && res.tournament_won_now && !active_mods.empty())
				{
					this->session_->save.modifier_cups_won += 1;
				}
				*finished_challenge_win =
					this->bracket_.finished && this->bracket_.won && this->is_challenge_cup();
				if (*finished_challenge_win)
				{
					*finished_challenge_win = false;
					this->bracket_.challenge_score = world::compute_challenge_cup_score(
						this->bracket_, std::max(0, tel.final_player_life));
					if (this->bracket_.format == world::TournamentFormat::daily_cup)
					{
						this->session_->save.daily_cup_best_score = std::max(
							this->session_->save.daily_cup_best_score,
							this->bracket_.challenge_score);
					}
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
					this->toast_text_ = (!active_mods.empty()
						? "MOD CUP CHAMP! +"
						: "CUP CHAMPION! +") + std::to_string(res.currency_earned);
					this->toast_timer_ = 3.0f;
					this->announce(this->toast_text_, true);
				}
				else if (outcome > 0)
				{
					this->toast_text_ = "Won! +" + std::to_string(res.currency_earned);
					this->toast_timer_ = 2.0f;
					this->announce(this->toast_text_, false);
				}
				else if (outcome < 0)
				{
					this->toast_text_ =
						this->bracket_.format == world::TournamentFormat::swiss_4
							? "Round lost. Next pairing ready!"
							: "Eliminated! Check bracket results.";
					this->toast_timer_ = 2.4f;
					this->announce(this->toast_text_, true);
				}
				world::DuelRewardSummary reward;
				reward.currency_earned = res.currency_earned;
				reward.bonus_booster_id = res.bonus_booster_id;
				return reward;
			});
		duel->set_resume_context(DuelResumeKind::tournament, this->bracket_.current_round);
		duel->set_modifiers(active_mods);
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
		this->sync_reload_generation();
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
		const bool tap_only_mode = this->session_->save.tap_only_mode;
		const bool tap_rel = effective_tap_released(ptr, tap_only_mode);
		const labrador::Vector2F tap_pos = effective_tap_pos(ptr, tap_only_mode);
		const UiInputSnapshot ui = this->session_->poll_ui_input(dt, pointer_active);
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const float mid_eh = std::floor(eh * 0.5f);

		// Confirm Format-Switch modal input.
		if (this->confirm_switch_open_)
		{
			if (ui.is_pressed(UiNavAction::cancel))
			{
				this->confirm_switch_open_ = false;
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->announce("Format switch cancelled.", false);
				return;
			}
			if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right) ||
				ui.is_pressed(UiNavAction::up) || ui.is_pressed(UiNavAction::down))
			{
				this->confirm_switch_focus_ = 1 - this->confirm_switch_focus_;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->announce(this->confirm_switch_focus_ == 0 ? "Cancel." : "Switch format.", false);
				return;
			}
			if (ui.is_pressed(UiNavAction::confirm))
			{
				if (this->confirm_switch_focus_ == 1)
				{
					const world::TournamentFormat target = this->pending_format_;
					this->clear_tournament_resume();
					this->start_cup_for_format(target);
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->announce(std::string(format_tab_label(target)) + " selected.", false);
				}
				else
				{
					this->confirm_switch_open_ = false;
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->announce("Format switch cancelled.", false);
				}
				return;
			}
			if (tap_rel)
			{
				if (contains(offset_rect_y(confirm_switch_btn_base, mid_eh), tap_pos))
				{
					const world::TournamentFormat target = this->pending_format_;
					this->clear_tournament_resume();
					this->start_cup_for_format(target);
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->announce(std::string(format_tab_label(target)) + " selected.", false);
				}
				else if (contains(offset_rect_y(confirm_cancel_btn_base, mid_eh), tap_pos) ||
					!contains(offset_rect_y(confirm_modal_base, mid_eh), tap_pos))
				{
					this->confirm_switch_open_ = false;
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->announce("Format switch cancelled.", false);
				}
			}
			return;
		}

		// Opponent Scouting Modal input.
		if (this->scout_open_)
		{
			if (ui.is_pressed(UiNavAction::cancel) || ui.is_pressed(UiNavAction::alt_y))
			{
				this->close_scout_modal();
				return;
			}
			if (ui.is_pressed(UiNavAction::tab_prev))
			{
				this->cycle_scout_entrant(-1);
				return;
			}
			if (ui.is_pressed(UiNavAction::tab_next))
			{
				this->cycle_scout_entrant(1);
				return;
			}
			if (ui.is_pressed(UiNavAction::left))
			{
				this->scout_focus_ = (this->scout_focus_ + 2) % 3;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->announce(
					this->scout_focus_ == 0 ? "Previous entrant."
						: (this->scout_focus_ == 1 ? "Close." : "Next entrant."),
					false);
				return;
			}
			if (ui.is_pressed(UiNavAction::right))
			{
				this->scout_focus_ = (this->scout_focus_ + 1) % 3;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->announce(
					this->scout_focus_ == 0 ? "Previous entrant."
						: (this->scout_focus_ == 1 ? "Close." : "Next entrant."),
					false);
				return;
			}
			if (ui.is_pressed(UiNavAction::confirm))
			{
				if (this->scout_focus_ == 0) this->cycle_scout_entrant(-1);
				else if (this->scout_focus_ == 2) this->cycle_scout_entrant(1);
				else this->close_scout_modal();
				return;
			}
			if (tap_rel)
			{
				if (contains(offset_rect_y(scout_prev_btn_base, mid_eh), tap_pos))
				{
					this->cycle_scout_entrant(-1);
				}
				else if (contains(offset_rect_y(scout_next_btn_base, mid_eh), tap_pos))
				{
					this->cycle_scout_entrant(1);
				}
				else if (contains(offset_rect_y(scout_close_btn_base, mid_eh), tap_pos) ||
					!contains(offset_rect_y(scout_modal_base, mid_eh), tap_pos))
				{
					this->close_scout_modal();
				}
			}
			return;
		}

		// Standard screen input.
		if (ui.is_pressed(UiNavAction::cancel))
		{
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->context()->pop();
			return;
		}
		if (ui.is_pressed(UiNavAction::alt_y))
		{
			this->open_scout_for_next_opponent();
			return;
		}
		if (kb.pressed(labrador::Key::m) || ui.is_pressed(UiNavAction::alt_x))
		{
			if (this->is_challenge_cup() || this->bracket_.format == world::TournamentFormat::legacy_4)
			{
				const std::string mods_label =
					world::format_modifiers_label(this->active_cup_modifiers());
				this->show_toast(mods_label, 2.2f);
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->announce("Active modifiers: " + mods_label + ".", false);
			}
			else if (this->is_format_locked())
			{
				this->show_toast("Finish cup to change mods!", 2.0f);
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->announce("Modifiers are locked while a cup is in progress.", true);
			}
			else if (this->focus_zone_ == FocusZone::modifiers)
			{
				this->toggle_modifier_flag_at(this->focus_index_);
			}
			else
			{
				this->focus_zone_ = FocusZone::modifiers;
				this->focus_index_ = 0u;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->announce_current_focus();
			}
			return;
		}
		if (ui.is_pressed(UiNavAction::tab_prev) || ui.is_pressed(UiNavAction::tab_next))
		{
			const int delta = ui.is_pressed(UiNavAction::tab_next) ? 1 : -1;
			int cur = 0;
			for (int i = 0; i < static_cast<int>(format_tab_order.size()); ++i)
			{
				if (format_tab_order[static_cast<std::size_t>(i)] == this->selected_format_)
				{
					cur = i;
					break;
				}
			}
			const int next = (cur + delta + 4) % 4;
			this->request_format_switch(format_tab_order[static_cast<std::size_t>(next)]);
			return;
		}
		if (ui.is_pressed(UiNavAction::up))
		{
			this->move_focus_vertical(-1);
			return;
		}
		if (ui.is_pressed(UiNavAction::down))
		{
			this->move_focus_vertical(1);
			return;
		}
		if (ui.is_pressed(UiNavAction::left))
		{
			this->move_focus_horizontal(-1);
			return;
		}
		if (ui.is_pressed(UiNavAction::right))
		{
			this->move_focus_horizontal(1);
			return;
		}
		if (ui.is_pressed(UiNavAction::start))
		{
			if (this->bracket_.finished)
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->start_cup_for_format(this->selected_format_);
			}
			else
			{
				this->launch_current_round();
			}
			return;
		}
		if (ui.is_pressed(UiNavAction::confirm))
		{
			this->activate_focus();
			return;
		}

		if (!tap_rel)
		{
			return;
		}

		// Format selector tabs.
		for (std::size_t i = 0; i < format_tab_order.size(); ++i)
		{
			if (contains(format_tab_rect(i), tap_pos))
			{
				this->focus_zone_ = FocusZone::format_tabs;
				this->focus_index_ = i;
				this->request_format_switch(format_tab_order[i]);
				return;
			}
		}

		// Modifier chips OR Challenge Cup info/loaner strip.
		if (this->is_challenge_cup())
		{
			if (contains(challenge_loaner_btn, tap_pos) ||
				contains(challenge_deck_label_rect, tap_pos))
			{
				this->toggle_loaner_deck();
				return;
			}
			if (contains(challenge_locked_rect, tap_pos))
			{
				this->show_toast(
					world::format_modifiers_label(this->active_cup_modifiers()), 2.4f);
				this->session_->audio.play_sfx(SfxId::ui_tap);
				return;
			}
		}
		else if (this->bracket_.format != world::TournamentFormat::legacy_4)
		{
			const auto& flags = world::all_modifier_flags();
			for (std::size_t i = 0; i < flags.size(); ++i)
			{
				if (contains(modifier_chip_rect(i), tap_pos))
				{
					this->focus_zone_ = FocusZone::modifiers;
					this->focus_index_ = i;
					this->toggle_modifier_flag_at(i);
					return;
				}
			}
		}

		// Swiss sub-tabs and round selector.
		if (this->bracket_.format == world::TournamentFormat::swiss_4)
		{
			if (contains(swiss_tab_standings, tap_pos))
			{
				this->swiss_sub_tab_ = SwissSubTab::standings;
				this->focus_zone_ = FocusZone::content_sub;
				this->focus_index_ = 0u;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				return;
			}
			if (contains(swiss_tab_pairings, tap_pos))
			{
				this->swiss_sub_tab_ = SwissSubTab::pairings;
				this->focus_zone_ = FocusZone::content_sub;
				this->focus_index_ = 1u;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				return;
			}
			if (this->swiss_sub_tab_ == SwissSubTab::pairings)
			{
				const int total = std::max(1, this->bracket_.total_rounds);
				if (contains(swiss_round_prev_btn, tap_pos))
				{
					this->swiss_round_view_ = (this->swiss_round_view_ - 1 + total) % total;
					this->clamp_focus();
					this->session_->audio.play_sfx(SfxId::ui_tap);
					return;
				}
				if (contains(swiss_round_next_btn, tap_pos))
				{
					this->swiss_round_view_ = (this->swiss_round_view_ + 1) % total;
					this->clamp_focus();
					this->session_->audio.play_sfx(SfxId::ui_tap);
					return;
				}
			}
		}

		// Scoutable entrant hits (bracket nodes, standings rows, pairings, or legacy rounds).
		const std::vector<EntrantSlotHit> hits = this->collect_entrant_hits(eh);
		for (std::size_t i = 0; i < hits.size(); ++i)
		{
			if (contains(hits[i].rect, tap_pos))
			{
				this->focus_zone_ = FocusZone::entrants;
				this->focus_index_ = i;
				if (hits[i].is_legacy)
				{
					this->open_scout_for_legacy_round(hits[i].legacy_round_index);
				}
				else
				{
					this->open_scout_for_seat(hits[i].seat);
				}
				return;
			}
		}

		// Legality banner tap reveals full error text.
		if (!this->bracket_.finished &&
			contains(offset_rect_y(legality_banner_base, eh), tap_pos))
		{
			const DeckLegalityCheck check = this->check_player_deck_legality();
			if (!check.legal)
			{
				this->show_toast(check.error, 2.8f);
				this->session_->audio.play_sfx(SfxId::ui_back);
				return;
			}
		}

		// Finished banner (Prize pack / New Cup).
		if (this->bracket_.finished &&
			contains(offset_rect_y(new_cup_btn_base, eh), tap_pos))
		{
			if (!this->session_->save.pending_bonus_boosters.empty())
			{
				this->open_prize_pack();
			}
			else
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->start_cup_for_format(this->selected_format_);
			}
			return;
		}

		// Bottom action bar.
		if (contains(offset_rect_y(back_btn_base, eh), tap_pos))
		{
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->context()->pop();
			return;
		}
		if (contains(offset_rect_y(scout_btn_base, eh), tap_pos))
		{
			this->open_scout_for_next_opponent();
			return;
		}
		if (contains(offset_rect_y(action_btn_base, eh), tap_pos))
		{
			if (this->bracket_.finished)
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->start_cup_for_format(this->selected_format_);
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
		const PaletteColours pal = this->session_->effective_palette();
		const labrador::FontHandle title_font = route_accessible_font(this->session_->title_font);
		const labrador::FontHandle mono_font = route_accessible_font(this->session_->mono_font);
		const labrador::FontHandle small_font = route_accessible_font(this->session_->small_font);
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const float mid_eh = std::floor(eh * 0.5f);
		const float focus_pulse = this->session_->save.reduce_motion ? 0.0f : this->anim_time_;
		const rules::ModifierFlags active_mods = this->active_cup_modifiers();
		const bool mod_on = !active_mods.empty();
		const bool locked = this->is_format_locked();
		const bool challenge = this->is_challenge_cup();
		const bool show_ring =
			this->session_->last_ui_input().show_focus_ring() &&
			!this->scout_open_ &&
			!this->confirm_switch_open_;

		list.set_viewport(this->viewport_);
		list.set_camera(this->camera_);
		list.set_filter(labrador::TextureFilter::point);
		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
			pal.bg);

		// 1. Header panel.
		draw_panel(list, header_panel, pal.accent, pal.panel, 2.0f);
		draw_foil_shimmer(
			list, header_panel, this->anim_time_, this->session_->save.reduce_motion);
		draw_centered_text(
			list, resources, title_font,
			labrador::RectangleF(12.0f, 8.0f, 264.0f, 20.0f),
			format_header_title(this->bracket_.format, mod_on),
			pal.accent);

		std::string stats_line;
		if (this->bracket_.format == world::TournamentFormat::swiss_4)
		{
			stats_line =
				"SWISS: " + std::to_string(this->session_->save.swiss_leagues_won) +
				"  |  R" + std::to_string(std::min(this->bracket_.current_round + 1, std::max(1, this->bracket_.total_rounds))) +
				"/" + std::to_string(std::max(1, this->bracket_.total_rounds)) +
				"  |  CUPS: " + std::to_string(this->session_->save.tournaments_won);
		}
		else if (this->bracket_.format == world::TournamentFormat::daily_cup)
		{
			const bool done_today =
				this->bracket_.challenge_seed != 0 &&
				this->session_->save.completed_daily_seed == this->bracket_.challenge_seed;
			stats_line =
				"BEST: " + std::to_string(this->session_->save.daily_cup_best_score) +
				"  |  " + (done_today ? "CLEARED TODAY" : "UTC DAILY SEED");
		}
		else if (this->bracket_.format == world::TournamentFormat::weekly_cup)
		{
			const bool done_week =
				this->bracket_.challenge_seed != 0 &&
				this->session_->save.completed_weekly_seed == this->bracket_.challenge_seed;
			stats_line =
				std::string(done_week ? "CLEARED WEEK" : "UTC WEEKLY SEED") +
				"  |  MOD: " + std::to_string(this->session_->save.modifier_cups_won);
		}
		else
		{
			const int total_rounds = std::max(1, this->bracket_.total_rounds);
			const int best_round_display =
				std::min(std::max(0, this->session_->save.best_tournament_round), total_rounds);
			stats_line =
				"CUPS: " + std::to_string(this->session_->save.tournaments_won) +
				"  |  MOD: " + std::to_string(this->session_->save.modifier_cups_won) +
				"  |  BEST: R" + std::to_string(best_round_display) +
				"/" + std::to_string(total_rounds);
		}
		draw_centered_text(
			list, resources, small_font,
			labrador::RectangleF(12.0f, 30.0f, 264.0f, 16.0f),
			truncate_text(resources, small_font, stats_line, 256.0f), pal.text);

		// 2. Format selector tabs.
		for (std::size_t i = 0; i < format_tab_order.size(); ++i)
		{
			const world::TournamentFormat fmt = format_tab_order[i];
			const bool is_sel = (this->bracket_.format == fmt);
			const labrador::RectangleF tab = format_tab_rect(i);
			draw_button(
				list, resources, small_font, tab,
				truncate_text(resources, small_font, format_tab_label(fmt), tab.width - 4.0f),
				pal, true, is_sel, is_sel);
			if (show_ring && this->focus_zone_ == FocusZone::format_tabs && this->focus_index_ == i)
			{
				draw_focus_ring(list, tab, pal, focus_pulse);
			}
		}

		// 3. Combinable ModifierFlags chips OR UTC Challenge Cup info/loaner bar.
		draw_panel(list, mod_panel, mod_on ? pal.accent : pal.border, pal.panel_alt, 1.5f);
		if (challenge)
		{
			const std::string locked_str =
				"LOCKED: " + world::format_modifiers_short(active_mods);
			draw_centered_text(
				list, resources, small_font, challenge_locked_rect,
				truncate_text(resources, small_font, locked_str, challenge_locked_rect.width - 8.0f),
				mod_on ? pal.accent : pal.text_muted);

			std::string active_deck_name;
			(void)this->active_player_deck_cards(&active_deck_name);
			const std::string deck_lbl =
				(this->using_loaner_deck() ? "LOANER: " : "DECK: ") + active_deck_name;
			draw_ui_text(
				list, small_font,
				truncate_text(resources, small_font, deck_lbl, challenge_deck_label_rect.width - 4.0f),
				labrador::Vector2F(challenge_deck_label_rect.x + 2.0f, challenge_deck_label_rect.y + 3.0f),
				this->using_loaner_deck() ? pal.accent : pal.text);

			const bool can_swap = !locked && !this->bracket_.loaner_deck_id.empty();
			draw_button(
				list, resources, small_font, challenge_loaner_btn,
				truncate_text(
					resources, small_font,
					this->using_loaner_deck() ? "USE MY DECK" : "USE LOANER",
					challenge_loaner_btn.width - 4.0f),
				pal, can_swap, this->using_loaner_deck(), false);
			if (show_ring && this->focus_zone_ == FocusZone::modifiers)
			{
				draw_focus_ring(list, challenge_loaner_btn, pal, focus_pulse);
			}
		}
		else if (this->bracket_.format == world::TournamentFormat::legacy_4)
		{
			draw_centered_text(
				list, resources, small_font,
				labrador::RectangleF(12.0f, 88.0f, 264.0f, 28.0f),
				"LEGACY 4-ROUND CUP  |  " + world::format_modifiers_short(active_mods),
				pal.text_muted);
		}
		else
		{
			const auto& flags = world::all_modifier_flags();
			for (std::size_t i = 0; i < flags.size(); ++i)
			{
				const world::ModifierInfo& info = flags[i];
				const bool active = info.flag.has_value() && active_mods.has(*info.flag);
				const labrador::RectangleF chip = modifier_chip_rect(i);
				draw_button(
					list, resources, small_font, chip,
					info.short_tag, pal, !locked, active, active);
				if (show_ring && this->focus_zone_ == FocusZone::modifiers && this->focus_index_ == i)
				{
					draw_focus_ring(list, chip, pal, focus_pulse);
				}
			}
		}

		// 4. Main Content Panel.
		const labrador::RectangleF main_panel = expand_rect_h(main_panel_base, eh);
		draw_panel(list, main_panel, pal.border, pal.panel, 1.5f);

		if (this->bracket_.format == world::TournamentFormat::legacy_4)
		{
			for (std::size_t i = 0; i < this->bracket_.rounds.size(); ++i)
			{
				const world::TournamentMatchup& m = this->bracket_.rounds[i];
				const labrador::RectangleF card = legacy_round_card_rect(i, eh);
				const bool cleared = (static_cast<int>(i) < this->bracket_.current_round);
				const bool active = (!this->bracket_.finished && static_cast<int>(i) == this->bracket_.current_round);
				const labrador::Colour border = cleared
					? pal.success
					: (active ? pal.accent : pal.border);
				draw_panel(list, card, border, active ? pal.panel_alt : pal.panel, active ? 2.0f : 1.5f);
				draw_portrait_box(
					list, resources, small_font, &this->session_->assets,
					m.portrait, m.npc_name,
					labrador::RectangleF(card.x + 6.0f, card.y + 6.0f, 48.0f, 48.0f),
					pal, border);
				draw_ui_text(
					list, mono_font,
					truncate_text(
						resources, mono_font,
						"R" + std::to_string(i + 1) + (m.is_final ? " FINAL: " : ": ") + m.npc_name,
						194.0f),
					labrador::Vector2F(card.x + 60.0f, card.y + 6.0f),
					cleared ? pal.success : (active ? pal.accent : pal.text));
				draw_ui_text(
					list, small_font,
					truncate_text(resources, small_font, m.npc_title, 194.0f),
					labrador::Vector2F(card.x + 60.0f, card.y + 24.0f),
					pal.text_muted);
				const std::string tag = cleared
					? "CLEARED"
					: ("+" + std::to_string(m.reward_currency) + " " +
						this->session_->pack.currency_name + (m.is_final ? " + PACK" : ""));
				draw_ui_text(
					list, small_font, tag,
					labrador::Vector2F(card.x + 60.0f, card.y + 40.0f),
					cleared ? pal.success : pal.accent);
				if (show_ring && this->focus_zone_ == FocusZone::entrants && this->focus_index_ == i)
				{
					draw_focus_ring(list, card, pal, focus_pulse);
				}
			}
		}
		else if (this->bracket_.format == world::TournamentFormat::swiss_4)
		{
			// Sub-tabs: STANDINGS | PAIRINGS.
			draw_button(
				list, resources, small_font, swiss_tab_standings, "STANDINGS", pal,
				true, this->swiss_sub_tab_ == SwissSubTab::standings,
				this->swiss_sub_tab_ == SwissSubTab::standings);
			draw_button(
				list, resources, small_font, swiss_tab_pairings, "PAIRINGS", pal,
				true, this->swiss_sub_tab_ == SwissSubTab::pairings,
				this->swiss_sub_tab_ == SwissSubTab::pairings);
			if (show_ring && this->focus_zone_ == FocusZone::content_sub)
			{
				if (this->focus_index_ == 0u) draw_focus_ring(list, swiss_tab_standings, pal, focus_pulse);
				else if (this->focus_index_ == 1u) draw_focus_ring(list, swiss_tab_pairings, pal, focus_pulse);
			}

			if (this->swiss_sub_tab_ == SwissSubTab::standings)
			{
				draw_ui_text(list, small_font, "RK", labrador::Vector2F(15.0f, 154.0f), pal.text_muted);
				draw_ui_text(list, small_font, "ENTRANT", labrador::Vector2F(34.0f, 154.0f), pal.text_muted);
				draw_ui_text(list, small_font, "W-D-L", labrador::Vector2F(146.0f, 154.0f), pal.text_muted);
				draw_ui_text(list, small_font, "PT", labrador::Vector2F(192.0f, 154.0f), pal.text_muted);
				draw_ui_text(list, small_font, "OMW%", labrador::Vector2F(224.0f, 154.0f), pal.text_muted);

				const std::vector<world::TournamentStanding> standings =
					world::compute_tournament_standings(this->bracket_);
				for (std::size_t i = 0; i < standings.size(); ++i)
				{
					const world::TournamentStanding& s = standings[i];
					const labrador::RectangleF row = swiss_standing_row_rect(i, eh);
					const labrador::Colour border = s.is_player
						? pal.accent
						: (s.rank == 1 && this->bracket_.finished ? pal.success : pal.border);
					draw_panel(
						list, row, border,
						s.is_player ? pal.panel_alt : pal.bg,
						s.is_player ? 1.5f : 1.0f);
					draw_ui_text(
						list, small_font,
						"#" + std::to_string(s.rank),
						labrador::Vector2F(row.x + 3.0f, row.y + 4.0f),
						s.rank == 1 ? pal.accent : pal.text_muted);
					draw_ui_text(
						list, small_font,
						truncate_text(resources, small_font, s.name, 108.0f),
						labrador::Vector2F(row.x + 22.0f, row.y + 4.0f),
						s.is_player ? pal.accent : pal.text);
					draw_ui_text(
						list, small_font,
						std::to_string(s.wins) + "-" + std::to_string(s.draws) + "-" + std::to_string(s.losses),
						labrador::Vector2F(row.x + 134.0f, row.y + 4.0f),
						pal.text);
					draw_ui_text(
						list, small_font,
						std::to_string(s.match_points),
						labrador::Vector2F(row.x + 182.0f, row.y + 4.0f),
						s.is_player ? pal.accent : pal.success);
					draw_ui_text(
						list, small_font,
						format_omw_pct(s.omw_pct),
						labrador::Vector2F(row.x + 210.0f, row.y + 4.0f),
						pal.text_muted);
					if (show_ring && this->focus_zone_ == FocusZone::entrants && this->focus_index_ == i)
					{
						draw_focus_ring(list, row, pal, focus_pulse);
					}
				}

				const labrador::RectangleF footer(12.0f, 342.0f + eh, 264.0f, 52.0f);
				draw_panel(list, footer, this->bracket_.won ? pal.success : pal.accent, pal.panel_alt, 1.5f);
				if (this->bracket_.finished)
				{
					int player_rank = 1;
					for (const auto& s : standings)
					{
						if (s.is_player) { player_rank = s.rank; break; }
					}
					draw_centered_text(
						list, resources, mono_font,
						labrador::RectangleF(footer.x + 4.0f, footer.y + 6.0f, footer.width - 8.0f, 18.0f),
						this->bracket_.won ? "SWISS CHAMPION (#1)!" : ("FINISHED #" + std::to_string(player_rank) + " OF 8"),
						this->bracket_.won ? pal.success : pal.accent);
					draw_centered_text(
						list, resources, small_font,
						labrador::RectangleF(footer.x + 4.0f, footer.y + 28.0f, footer.width - 8.0f, 16.0f),
						"W=3 / D=1 / L=0  |  OMW% tiebreaker",
						pal.text_muted);
				}
				else
				{
					const int opp_seat = this->next_opponent_seat();
					const world::TournamentEntrant* opp =
						world::find_tournament_entrant(this->bracket_, opp_seat);
					const std::string line1 = opp != nullptr
						? ("R" + std::to_string(this->bracket_.current_round + 1) + " VS " + opp->name)
						: ("ROUND " + std::to_string(this->bracket_.current_round + 1));
					const std::string line2 = opp != nullptr
						? ("AI: " + ai_tier_label(opp->ai_tier) + "  |  Tap any row to scout")
						: "Tap any row to scout";
					draw_centered_text(
						list, resources, mono_font,
						labrador::RectangleF(footer.x + 4.0f, footer.y + 6.0f, footer.width - 8.0f, 18.0f),
						truncate_text(resources, mono_font, line1, footer.width - 12.0f),
						pal.accent);
					draw_centered_text(
						list, resources, small_font,
						labrador::RectangleF(footer.x + 4.0f, footer.y + 28.0f, footer.width - 8.0f, 16.0f),
						line2, pal.text_muted);
				}
			}
			else
			{
				// PAIRINGS view: round navigator + 4 pairing cards.
				draw_button(list, resources, small_font, swiss_round_prev_btn, "<", pal);
				draw_centered_text(
					list, resources, small_font, swiss_round_label_rect,
					"ROUND " + std::to_string(this->swiss_round_view_ + 1) + " / " +
						std::to_string(std::max(1, this->bracket_.total_rounds)) +
						(this->swiss_round_view_ == this->bracket_.current_round && !this->bracket_.finished
							? " (CURRENT)" : ""),
					pal.accent);
				draw_button(list, resources, small_font, swiss_round_next_btn, ">", pal);
				if (show_ring && this->focus_zone_ == FocusZone::content_sub)
				{
					if (this->focus_index_ == 2u) draw_focus_ring(list, swiss_round_prev_btn, pal, focus_pulse);
					else if (this->focus_index_ == 3u) draw_focus_ring(list, swiss_round_next_btn, pal, focus_pulse);
				}

				std::size_t vis = 0;
				std::size_t hit_cursor = 0;
				for (const world::BracketMatchNode& node : this->bracket_.bracket_matches)
				{
					if (node.round_index != this->swiss_round_view_)
					{
						continue;
					}
					const labrador::RectangleF card = swiss_pairing_card_rect(vis++, eh);
					const labrador::Colour border = node.is_player_match
						? pal.accent
						: (node.completed ? pal.success : pal.border);
					draw_panel(list, card, border, node.is_player_match ? pal.panel_alt : pal.bg, node.is_player_match ? 1.5f : 1.0f);
					const std::string tag = node.is_player_match ? "YOUR MATCH" : ("TABLE " + std::to_string(vis) + " (AI)");
					const std::string status = node.completed
						? (node.winner_seat == -2 ? "DRAW" : "DONE")
						: (node.round_index == this->bracket_.current_round ? "LIVE" : "WAIT");
					draw_ui_text(list, small_font, tag, labrador::Vector2F(card.x + 5.0f, card.y + 1.0f),
						node.is_player_match ? pal.accent : pal.text_muted);
					draw_ui_text(list, small_font, status, labrador::Vector2F(card.x + card.width - 36.0f, card.y + 1.0f),
						node.completed ? pal.success : pal.text_muted);

					const labrador::RectangleF box_a(card.x + 4.0f, card.y + 13.0f, 112.0f, 31.0f);
					const labrador::RectangleF box_b(card.x + 144.0f, card.y + 13.0f, 112.0f, 31.0f);
					const bool a_won = node.completed && node.winner_seat == node.seat_a;
					const bool b_won = node.completed && node.winner_seat == node.seat_b;
					draw_panel(list, box_a, a_won ? pal.success : pal.border, pal.panel, 1.0f);
					draw_panel(list, box_b, b_won ? pal.success : pal.border, pal.panel, 1.0f);
					draw_centered_text(
						list, resources, small_font, box_a,
						truncate_text(resources, small_font, format_entrant_short_label(this->bracket_, node.seat_a), box_a.width - 8.0f),
						a_won ? pal.success : (node.seat_a == 0 ? pal.accent : pal.text));
					draw_centered_text(
						list, resources, small_font,
						labrador::RectangleF(card.x + 118.0f, card.y + 13.0f, 24.0f, 31.0f),
						"VS", pal.text_muted);
					draw_centered_text(
						list, resources, small_font, box_b,
						truncate_text(resources, small_font, format_entrant_short_label(this->bracket_, node.seat_b), box_b.width - 8.0f),
						b_won ? pal.success : (node.seat_b == 0 ? pal.accent : pal.text));

					if (node.seat_a >= 0)
					{
						if (show_ring && this->focus_zone_ == FocusZone::entrants && this->focus_index_ == hit_cursor)
						{
							draw_focus_ring(list, box_a, pal, focus_pulse);
						}
						++hit_cursor;
					}
					if (node.seat_b >= 0)
					{
						if (show_ring && this->focus_zone_ == FocusZone::entrants && this->focus_index_ == hit_cursor)
						{
							draw_focus_ring(list, box_b, pal, focus_pulse);
						}
						++hit_cursor;
					}
				}
				if (vis == 0)
				{
					draw_centered_text(
						list, resources, small_font,
						labrador::RectangleF(20.0f, 240.0f + mid_eh, 248.0f, 40.0f),
						"Pairings generate after Round " + std::to_string(this->swiss_round_view_),
						pal.text_muted);
				}
			}
		}
		else
		{
			// 8-Entrant Visual Bracket (QF / SF / FINAL + deterministic AI-vs-AI connectors).
			const BracketLayout layout = compute_bracket_layout(eh);
			draw_centered_text(list, resources, small_font, labrador::RectangleF(11.0f, 131.0f, 86.0f, 13.0f), "QF", pal.text_muted);
			draw_centered_text(list, resources, small_font, labrador::RectangleF(107.0f, 131.0f, 78.0f, 13.0f), "SF", pal.text_muted);
			draw_centered_text(list, resources, small_font, labrador::RectangleF(195.0f, 131.0f, 82.0f, 13.0f), "FINAL", pal.accent);

			// Connectors QF -> SF.
			for (std::size_t q = 0; q < 4 && q < this->bracket_.bracket_matches.size(); ++q)
			{
				const world::BracketMatchNode& node = this->bracket_.bracket_matches[q];
				const std::size_t sf_idx = q / 2u;
				const float x0 = layout.qf[q].x + layout.qf[q].width;
				const float y0 = layout.qf[q].y + layout.qf[q].height * 0.5f;
				const float x1 = layout.sf[sf_idx].x;
				const float y1 = layout.sf[sf_idx].y + layout.sf[sf_idx].height * 0.5f;
				const labrador::Colour wire = node.completed
					? (node.winner_seat == 0 ? pal.accent : pal.success)
					: (node.is_player_match ? pal.accent : pal.border);
				draw_bracket_connector(list, x0, y0, x1, y1, wire, 2.0f);
			}
			// Connectors SF -> FINAL.
			for (std::size_t s = 0; s < 2 && (4u + s) < this->bracket_.bracket_matches.size(); ++s)
			{
				const world::BracketMatchNode& node = this->bracket_.bracket_matches[4u + s];
				const float x0 = layout.sf[s].x + layout.sf[s].width;
				const float y0 = layout.sf[s].y + layout.sf[s].height * 0.5f;
				const float x1 = layout.fin.x;
				const float y1 = layout.fin.y + layout.fin.height * 0.5f;
				const labrador::Colour wire = node.completed
					? (node.winner_seat == 0 ? pal.accent : pal.success)
					: (node.is_player_match ? pal.accent : pal.border);
				draw_bracket_connector(list, x0, y0, x1, y1, wire, 2.0f);
			}

			// Draw every bracket node and entrant slot.
			std::size_t hit_cursor = 0;
			for (const world::BracketMatchNode& node : this->bracket_.bracket_matches)
			{
				labrador::RectangleF box{};
				if (node.round_index == 0 && node.slot_in_round >= 0 && node.slot_in_round < 4)
				{
					box = layout.qf[static_cast<std::size_t>(node.slot_in_round)];
				}
				else if (node.round_index == 1 && node.slot_in_round >= 0 && node.slot_in_round < 2)
				{
					box = layout.sf[static_cast<std::size_t>(node.slot_in_round)];
				}
				else if (node.round_index == 2 && node.slot_in_round == 0)
				{
					box = layout.fin;
				}
				else
				{
					continue;
				}

				const bool is_active_player =
					!node.completed && node.is_player_match &&
					node.round_index == this->bracket_.current_round &&
					!this->bracket_.finished;
				const labrador::Colour box_border = is_active_player
					? pal.accent
					: (node.completed ? pal.success : (node.is_final ? pal.accent : pal.border));
				draw_panel(
					list, box, box_border,
					is_active_player ? pal.panel_alt : pal.bg,
					is_active_player ? 2.0f : 1.0f);
				if (node.is_final)
				{
					draw_foil_shimmer(list, box, this->anim_time_ + 0.8f, this->session_->save.reduce_motion);
				}

				for (int half = 0; half < 2; ++half)
				{
					const int seat = (half == 0) ? node.seat_a : node.seat_b;
					const labrador::RectangleF sr = bracket_slot_rect(box, half);
					const bool won = node.completed && seat >= 0 && node.winner_seat == seat;
					const bool lost = node.completed && seat >= 0 && node.winner_seat != seat;
					const world::TournamentEntrant* e =
						seat >= 0 ? world::find_tournament_entrant(this->bracket_, seat) : nullptr;
					const bool is_plr = e != nullptr && e->is_player;

					if (half == 1)
					{
						list.draw_rect(
							labrador::RectangleF(box.x + 2.0f, box.y + 22.5f, box.width - 4.0f, 1.0f),
							pal.border);
					}
					const labrador::Colour stripe = won
						? pal.success
						: (is_plr ? pal.accent : (lost ? pal.danger : pal.border));
					list.draw_rect(labrador::RectangleF(sr.x, sr.y + 2.0f, 2.5f, sr.height - 4.0f), stripe);

					const std::string name = e != nullptr ? e->name : "TBD";
					const labrador::Colour text_col = won
						? pal.success
						: (lost ? pal.text_muted : (is_plr ? pal.accent : (e != nullptr ? pal.text : pal.text_muted)));
					draw_ui_text(
						list, small_font,
						truncate_text(resources, small_font, name, sr.width - 17.0f),
						labrador::Vector2F(sr.x + 4.5f, sr.y + 5.0f),
						text_col);
					if (e != nullptr && !e->is_player)
					{
						draw_ui_text(
							list, small_font,
							ai_tier_short(e->ai_tier),
							labrador::Vector2F(sr.x + sr.width - 10.0f, sr.y + 5.0f),
							ai_tier_colour(e->ai_tier, pal));
					}

					if (seat >= 0)
					{
						if (show_ring && this->focus_zone_ == FocusZone::entrants && this->focus_index_ == hit_cursor)
						{
							draw_focus_ring(list, sr, pal, focus_pulse);
						}
						++hit_cursor;
					}
				}
			}

			// Champion / Prize box underneath FINAL.
			int champ_seat = -1;
			if (this->bracket_.bracket_matches.size() >= 7u &&
				this->bracket_.bracket_matches[6].completed)
			{
				champ_seat = this->bracket_.bracket_matches[6].winner_seat;
			}
			draw_panel(
				list, layout.champion_box,
				champ_seat >= 0 ? pal.success : pal.accent,
				pal.panel_alt, 1.5f);
			draw_centered_text(
				list, resources, small_font,
				labrador::RectangleF(layout.champion_box.x + 2.0f, layout.champion_box.y + 4.0f, layout.champion_box.width - 4.0f, 12.0f),
				champ_seat >= 0 ? "CHAMPION" : "PRIZE",
				champ_seat >= 0 ? pal.success : pal.accent);
			const std::string champ_line = champ_seat >= 0
				? format_entrant_short_label(this->bracket_, champ_seat)
				: ("+" + std::to_string(
					this->bracket_.format == world::TournamentFormat::daily_cup ? 180 :
					(this->bracket_.format == world::TournamentFormat::weekly_cup ? 250 : 220)) + " + PACK");
			draw_centered_text(
				list, resources, small_font,
				labrador::RectangleF(layout.champion_box.x + 2.0f, layout.champion_box.y + 19.0f, layout.champion_box.width - 4.0f, 14.0f),
				truncate_text(resources, small_font, champ_line, layout.champion_box.width - 6.0f),
				champ_seat == 0 ? pal.accent : pal.text);

			// Footer strip inside main panel.
			draw_panel(
				list, layout.footer_strip,
				this->bracket_.finished
					? (this->bracket_.won ? pal.success : pal.danger)
					: pal.border,
				pal.panel_alt, 1.0f);
			std::string foot_txt;
			labrador::Colour foot_col = pal.text;
			if (this->bracket_.finished)
			{
				if (this->bracket_.won)
				{
					foot_txt = challenge
						? ("CHAMPION! SCORE: " + std::to_string(this->bracket_.challenge_score))
						: "CUP CHAMPION! OPEN PRIZE OR REPLAY";
					foot_col = pal.success;
				}
				else
				{
					foot_txt = "OUT  |  CHAMP: " + format_entrant_short_label(this->bracket_, champ_seat);
					foot_col = pal.text;
				}
			}
			else
			{
				const int opp_seat = this->next_opponent_seat();
				if (const world::TournamentEntrant* opp =
					world::find_tournament_entrant(this->bracket_, opp_seat))
				{
					foot_txt = "NEXT R" + std::to_string(this->bracket_.current_round + 1) +
						": " + opp->name + " [" + ai_tier_label(opp->ai_tier) + "]";
					foot_col = pal.accent;
				}
				else
				{
					foot_txt = "Tap any entrant box to scout";
					foot_col = pal.text_muted;
				}
			}
			draw_centered_text(
				list, resources, small_font, layout.footer_strip,
				truncate_text(resources, small_font, foot_txt, layout.footer_strip.width - 10.0f),
				foot_col);
		}

		// 5. Legality / Deck info / Finished Banner.
		const DeckLegalityCheck deck_check = this->check_player_deck_legality();
		if (this->bracket_.finished)
		{
			const bool has_prize = !this->session_->save.pending_bonus_boosters.empty();
			const labrador::RectangleF banner = offset_rect_y(new_cup_btn_base, eh);
			draw_button(
				list, resources, mono_font, banner,
				has_prize ? "OPEN PRIZE PACK!" : (this->bracket_.won ? "PLAY NEW CUP!" : "RETRY CUP"),
				pal, true, false, true);
			if (show_ring && this->focus_zone_ == FocusZone::banner)
			{
				draw_focus_ring(list, banner, pal, focus_pulse);
			}
		}
		else
		{
			const labrador::RectangleF leg_rect = offset_rect_y(legality_banner_base, eh);
			if (!deck_check.legal)
			{
				draw_panel(list, leg_rect, pal.danger, pal.panel, 1.5f);
				draw_centered_text(
					list, resources, small_font, leg_rect,
					truncate_text(resources, small_font, deck_check.error, leg_rect.width - 10.0f),
					pal.danger);
			}
			else
			{
				std::string deck_name;
				const std::size_t card_count = this->active_player_deck_cards(&deck_name).size();
				const std::string ready_line =
					(this->using_loaner_deck() ? "LOANER: " : "DECK: ") + deck_name +
					" (" + std::to_string(card_count) + ")  |  " +
					world::format_modifiers_short(active_mods);
				draw_panel(list, leg_rect, pal.border, pal.panel_alt, 1.0f);
				draw_centered_text(
					list, resources, small_font, leg_rect,
					truncate_text(resources, small_font, ready_line, leg_rect.width - 10.0f),
					this->using_loaner_deck() ? pal.accent : pal.text);
			}

			const labrador::RectangleF hint_rect = offset_rect_y(deck_info_strip_base, eh);
			draw_centered_text(
				list, resources, small_font, hint_rect,
				truncate_text(
					resources, small_font,
					challenge
						? "Tap entrant to scout  |  Y: Scout  |  Q/E: Format"
						: "Tap entrant to scout  |  M: Mods  |  Q/E: Format",
					hint_rect.width - 6.0f),
				pal.text_muted);
		}

		// 6. Bottom Action Bar.
		const labrador::RectangleF back_r = offset_rect_y(back_btn_base, eh);
		const labrador::RectangleF scout_r = offset_rect_y(scout_btn_base, eh);
		const labrador::RectangleF act_r = offset_rect_y(action_btn_base, eh);
		const bool can_play = this->bracket_.finished || deck_check.legal;
		draw_button(list, resources, mono_font, back_r, "BACK", pal);
		draw_button(list, resources, mono_font, scout_r, "SCOUT", pal, this->has_active_cup_);
		draw_button(
			list, resources, mono_font, act_r,
			this->bracket_.finished ? "NEW CUP" : "PLAY!",
			pal, can_play, false, !this->bracket_.finished && can_play);

		if (show_ring && this->focus_zone_ == FocusZone::bottom_bar)
		{
			if (this->focus_index_ == 0u) draw_focus_ring(list, back_r, pal, focus_pulse);
			else if (this->focus_index_ == 1u) draw_focus_ring(list, scout_r, pal, focus_pulse);
			else draw_focus_ring(list, act_r, pal, focus_pulse);
		}

		// 7. Opponent Scouting Modal overlay.
		if (this->scout_open_)
		{
			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				pal.bg.with_alpha(0.86f));
			const labrador::RectangleF modal = offset_rect_y(scout_modal_base, mid_eh);
			draw_panel(list, modal, pal.accent, pal.panel, 2.0f);

			const world::TournamentEntrant& e = this->scout_entrant_;
			const labrador::Colour tier_col = e.is_player
				? pal.accent
				: ai_tier_colour(this->scout_report_.ai_tier, pal);
			draw_portrait_box(
				list, resources, small_font, &this->session_->assets,
				e.portrait, e.name,
				labrador::RectangleF(20.0f, 28.0f + mid_eh, 50.0f, 50.0f),
				pal, tier_col);
			draw_ui_text(
				list, mono_font,
				truncate_text(resources, mono_font, e.name, 190.0f),
				labrador::Vector2F(78.0f, 29.0f + mid_eh),
				e.is_player ? pal.accent : pal.text);
			draw_ui_text(
				list, small_font,
				truncate_text(resources, small_font, e.title, 190.0f),
				labrador::Vector2F(78.0f, 47.0f + mid_eh),
				pal.text_muted);

			const labrador::RectangleF seat_pill(78.0f, 64.0f + mid_eh, 90.0f, 15.0f);
			draw_panel(list, seat_pill, pal.border, pal.panel_alt, 1.0f);
			draw_centered_text(
				list, resources, small_font, seat_pill,
				this->scout_is_legacy_
					? ("ROUND " + std::to_string(e.seat + 1))
					: ("#" + std::to_string(e.seat + 1) + "  " + format_record(e)),
				pal.text);

			const labrador::RectangleF ai_pill(172.0f, 64.0f + mid_eh, 96.0f, 15.0f);
			draw_panel(list, ai_pill, tier_col, pal.panel_alt, 1.0f);
			draw_centered_text(
				list, resources, small_font, ai_pill,
				e.is_player ? "PLAYER" : ("AI: " + ai_tier_label(this->scout_report_.ai_tier)),
				tier_col);

			// Deck summary.
			const labrador::RectangleF deck_box(20.0f, 86.0f + mid_eh, 248.0f, 28.0f);
			draw_panel(list, deck_box, pal.border, pal.panel_alt, 1.0f);
			draw_centered_text(
				list, resources, small_font,
				labrador::RectangleF(deck_box.x + 4.0f, deck_box.y + 2.0f, deck_box.width - 8.0f, 12.0f),
				truncate_text(resources, small_font, this->scout_deck_name_, deck_box.width - 10.0f),
				pal.accent);
			const world::DeckStats& st = this->scout_report_.stats;
			const std::string breakdown =
				std::to_string(st.total_cards) + " cards  |  " +
				std::to_string(st.lands) + "L " +
				std::to_string(st.creatures) + "C " +
				std::to_string(st.spells) + "S " +
				std::to_string(st.supports) + "E";
			draw_centered_text(
				list, resources, small_font,
				labrador::RectangleF(deck_box.x + 4.0f, deck_box.y + 14.0f, deck_box.width - 8.0f, 12.0f),
				breakdown, pal.text_muted);

			// Color pips row.
			const labrador::RectangleF pip_box(20.0f, 118.0f + mid_eh, 248.0f, 28.0f);
			draw_panel(list, pip_box, pal.border, pal.bg, 1.0f);
			int active_colors = 0;
			for (const int p : st.color_pips)
			{
				if (p > 0) ++active_colors;
			}
			if (active_colors == 0)
			{
				draw_centered_text(list, resources, small_font, pip_box, "COLORLESS", pal.text_muted);
			}
			else
			{
				const float slot_w = 44.0f;
				float cur_x = pip_box.x + (pip_box.width - slot_w * static_cast<float>(active_colors)) * 0.5f;
				const float cy = pip_box.y + pip_box.height * 0.5f;
				for (std::size_t c = 0; c < rules::mana_color_count; ++c)
				{
					if (st.color_pips[c] <= 0)
					{
						continue;
					}
					const rules::ManaColor mc = mana_color_at(c);
					const std::string sym(1, rules::to_char(mc));
					draw_mana_pip(
						list, resources, small_font,
						labrador::Vector2F(cur_x + 10.0f, cy),
						pal.mana_colors[c], sym, 6.0f, mc);
					draw_ui_text(
						list, small_font,
						std::to_string(st.color_pips[c]),
						labrador::Vector2F(cur_x + 20.0f, cy - 5.0f),
						pal.text);
					cur_x += slot_w;
				}
			}

			// Mana curve histogram (0..6+).
			const labrador::RectangleF curve_box(20.0f, 150.0f + mid_eh, 248.0f, 68.0f);
			draw_panel(list, curve_box, pal.border, pal.panel_alt, 1.0f);
			draw_ui_text(
				list, small_font, "MANA CURVE",
				labrador::Vector2F(curve_box.x + 6.0f, curve_box.y + 3.0f),
				pal.text_muted);
			int max_bucket = 1;
			for (const int count : st.mana_curve)
			{
				max_bucket = std::max(max_bucket, count);
			}
			constexpr std::array<const char*, 7> bucket_labels = { "0", "1", "2", "3", "4", "5", "6+" };
			const float bar_w = 24.0f;
			const float bar_gap = 10.0f;
			const float curve_x0 = curve_box.x + 10.0f;
			const float bar_bottom = curve_box.y + 52.0f;
			const float bar_max_h = 24.0f;
			for (std::size_t i = 0; i < st.mana_curve.size(); ++i)
			{
				const float bx = curve_x0 + static_cast<float>(i) * (bar_w + bar_gap);
				const int cnt = st.mana_curve[i];
				draw_centered_text(
					list, resources, small_font,
					labrador::RectangleF(bx, curve_box.y + 15.0f, bar_w, 11.0f),
					std::to_string(cnt), cnt > 0 ? pal.text : pal.text_muted);
				list.draw_rect(
					labrador::RectangleF(bx, bar_bottom - 1.0f, bar_w, 1.0f),
					pal.border);
				if (cnt > 0)
				{
					const float bh = std::max(
						2.0f,
						std::round((static_cast<float>(cnt) / static_cast<float>(max_bucket)) * bar_max_h));
					list.draw_rect(
						labrador::RectangleF(bx + 3.0f, bar_bottom - bh, bar_w - 6.0f, bh),
						pal.accent);
				}
				draw_centered_text(
					list, resources, small_font,
					labrador::RectangleF(bx, curve_box.y + 54.0f, bar_w, 11.0f),
					bucket_labels[i], pal.text_muted);
			}

			// Signature cards (up to 3).
			draw_ui_text(
				list, small_font, "SIGNATURE CARDS",
				labrador::Vector2F(22.0f, 224.0f + mid_eh),
				pal.accent);
			if (this->scout_report_.signature_card_ids.empty())
			{
				draw_centered_text(
					list, resources, small_font,
					labrador::RectangleF(20.0f, 250.0f + mid_eh, 248.0f, 60.0f),
					"No deck cards available", pal.text_muted);
			}
			else
			{
				for (std::size_t i = 0; i < this->scout_report_.signature_card_ids.size() && i < 3u; ++i)
				{
					const rules::CardDef* card = world::find_card(
						this->session_->pack, this->scout_report_.signature_card_ids[i]);
					const labrador::RectangleF row(20.0f, 240.0f + mid_eh + static_cast<float>(i) * 63.0f, 248.0f, 59.0f);
					if (card == nullptr)
					{
						draw_panel(list, row, pal.border, pal.bg, 1.0f);
						draw_centered_text(
							list, resources, small_font, row,
							this->scout_report_.signature_card_ids[i], pal.text_muted);
						continue;
					}
					const labrador::Colour r_col = rarity_colour(card->rarity, pal);
					const labrador::Colour a_col = card_accent_colour(*card, pal);
					draw_panel(list, row, r_col, pal.bg, 1.5f);
					list.draw_rect(labrador::RectangleF(row.x + 1.0f, row.y + 1.0f, 4.0f, row.height - 2.0f), a_col);

					draw_ui_text(
						list, mono_font,
						truncate_text(resources, mono_font, card->name, 166.0f),
						labrador::Vector2F(row.x + 9.0f, row.y + 5.0f),
						pal.text);
					draw_mana_cost(
						list, resources, small_font,
						row.x + row.width - 7.0f, row.y + 12.0f,
						card->cost, pal, 4.5f, 64.0f, card->has_x_cost);

					draw_ui_text(
						list, small_font,
						truncate_text(resources, small_font, format_card_type_line(*card), row.width - 16.0f),
						labrador::Vector2F(row.x + 9.0f, row.y + 23.0f),
						r_col);
					const std::string hint = format_card_effect_hint(*card);
					draw_ui_text(
						list, small_font,
						truncate_text(
							resources, small_font,
							hint.empty() ? card->rules_text : hint,
							row.width - 16.0f),
						labrador::Vector2F(row.x + 9.0f, row.y + 39.0f),
						pal.text_muted);
				}
			}

			// Footer controls.
			const labrador::RectangleF prev_r = offset_rect_y(scout_prev_btn_base, mid_eh);
			const labrador::RectangleF close_r = offset_rect_y(scout_close_btn_base, mid_eh);
			const labrador::RectangleF next_r = offset_rect_y(scout_next_btn_base, mid_eh);
			draw_button(list, resources, mono_font, prev_r, "PREV", pal);
			draw_button(list, resources, mono_font, close_r, "CLOSE", pal, true, false, true);
			draw_button(list, resources, mono_font, next_r, "NEXT", pal);
			if (this->session_->last_ui_input().show_focus_ring())
			{
				if (this->scout_focus_ == 0) draw_focus_ring(list, prev_r, pal, focus_pulse);
				else if (this->scout_focus_ == 1) draw_focus_ring(list, close_r, pal, focus_pulse);
				else draw_focus_ring(list, next_r, pal, focus_pulse);
			}
		}

		// 8. Format-switch confirmation modal.
		if (this->confirm_switch_open_)
		{
			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				pal.bg.with_alpha(0.84f));
			const labrador::RectangleF modal = offset_rect_y(confirm_modal_base, mid_eh);
			draw_panel(list, modal, pal.danger, pal.panel, 2.0f);
			draw_centered_text(
				list, resources, mono_font,
				labrador::RectangleF(modal.x + 8.0f, modal.y + 16.0f, modal.width - 16.0f, 20.0f),
				"SWITCH FORMAT?", pal.accent);
			draw_centered_text(
				list, resources, small_font,
				labrador::RectangleF(modal.x + 12.0f, modal.y + 42.0f, modal.width - 24.0f, 26.0f),
				"Current cup progress will be lost.", pal.text);
			const labrador::RectangleF cancel_r = offset_rect_y(confirm_cancel_btn_base, mid_eh);
			const labrador::RectangleF switch_r = offset_rect_y(confirm_switch_btn_base, mid_eh);
			draw_button(list, resources, mono_font, cancel_r, "CANCEL", pal);
			draw_button(list, resources, mono_font, switch_r, "SWITCH", pal, true, false, true);
			if (this->session_->last_ui_input().show_focus_ring())
			{
				draw_focus_ring(
					list,
					this->confirm_switch_focus_ == 0 ? cancel_r : switch_r,
					pal, focus_pulse);
			}
		}

		// Toast notification.
		if (this->toast_timer_ > 0.0f && !this->toast_text_.empty())
		{
			const labrador::RectangleF toast(16.0f, 34.0f, 256.0f, 24.0f);
			draw_panel(list, toast, pal.accent, pal.bg, 1.5f);
			draw_centered_text(
				list, resources, small_font, toast,
				truncate_text(resources, small_font, this->toast_text_, toast.width - 12.0f),
				pal.accent);
		}
	}
}
