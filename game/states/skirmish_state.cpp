#include "game/states/skirmish_state.h"

#include "engine/core/state_context.h"
#include "engine/input/keyboard.h"
#include "engine/render/render_resources.h"
#include "game/resume_io.h"
#include "game/states/duel_state.h"
#include "world/achievements.h"
#include "world/campaign.h"
#include "world/modifiers.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>
#include <utility>

namespace manaclub::game
{
	namespace
	{
		// Header panel: y=8..50
		const labrador::RectangleF header_panel(8.0f, 8.0f, 272.0f, 42.0f);

		// Opponent panel: y=56..160
		const labrador::RectangleF opponent_panel(8.0f, 56.0f, 272.0f, 104.0f);
		const labrador::RectangleF cat_mirror_btn(14.0f, 62.0f, 82.0f, 20.0f);
		const labrador::RectangleF cat_decks_btn(103.0f, 62.0f, 82.0f, 20.0f);
		const labrador::RectangleF cat_npcs_btn(192.0f, 62.0f, 82.0f, 20.0f);
		const labrador::RectangleF opp_prev_btn(14.0f, 88.0f, 28.0f, 64.0f);
		const labrador::RectangleF opp_card_rect(46.0f, 88.0f, 196.0f, 64.0f);
		const labrador::RectangleF opp_next_btn(246.0f, 88.0f, 28.0f, 64.0f);

		// AI tier panel: y=166..226
		const labrador::RectangleF ai_panel(8.0f, 166.0f, 272.0f, 60.0f);
		const labrador::RectangleF ai_rookie_btn(14.0f, 190.0f, 82.0f, 28.0f);
		const labrador::RectangleF ai_veteran_btn(103.0f, 190.0f, 82.0f, 28.0f);
		const labrador::RectangleF ai_master_btn(192.0f, 190.0f, 82.0f, 28.0f);

		// Duel Modifier panel: y=232..360
		const labrador::RectangleF mod_panel(8.0f, 232.0f, 272.0f, 128.0f);
		const labrador::RectangleF mod_tag_pill(226.0f, 237.0f, 46.0f, 14.0f);
		const labrador::RectangleF mod_prev_btn(14.0f, 256.0f, 32.0f, 30.0f);
		const labrador::RectangleF mod_name_btn(50.0f, 256.0f, 188.0f, 30.0f);
		const labrador::RectangleF mod_next_btn(242.0f, 256.0f, 32.0f, 30.0f);
		const labrador::RectangleF mod_desc_box(14.0f, 292.0f, 260.0f, 42.0f);

		// Deck & Legality panel: y=366..444
		const labrador::RectangleF deck_panel(8.0f, 366.0f, 272.0f, 78.0f);
		const labrador::RectangleF deck_slot_prev_btn(14.0f, 371.0f, 22.0f, 20.0f);
		const labrador::RectangleF deck_slot_box(38.0f, 371.0f, 76.0f, 20.0f);
		const labrador::RectangleF deck_slot_next_btn(116.0f, 371.0f, 22.0f, 20.0f);

		// Bottom action bar: y=462..502 (offset by extra height eh)
		const labrador::RectangleF back_btn(12.0f, 462.0f, 102.0f, 40.0f);
		const labrador::RectangleF start_btn(122.0f, 462.0f, 154.0f, 40.0f);

		void draw_wrapped_lines(
			labrador::DrawList& list,
			labrador::FontHandle font,
			std::string_view text,
			float x,
			float y,
			float line_height,
			int max_lines,
			const labrador::Colour& colour)
		{
			if (text.empty() || max_lines <= 0)
			{
				return;
			}
			std::size_t start = 0;
			int line_idx = 0;
			while (start <= text.size() && line_idx < max_lines)
			{
				const std::size_t nl = text.find('\n', start);
				const std::size_t end = (nl == std::string_view::npos) ? text.size() : nl;
				const std::string_view line = text.substr(start, end - start);
				if (!line.empty())
				{
					draw_ui_text(
						list,
						font,
						line,
						labrador::Vector2F(std::floor(x), std::floor(y + static_cast<float>(line_idx) * line_height)),
						colour);
				}
				if (nl == std::string_view::npos)
				{
					break;
				}
				start = nl + 1;
				++line_idx;
			}
		}

		std::vector<std::string> expand_deck_entries(const std::vector<world::DeckEntry>& entries)
		{
			std::vector<std::string> cards;
			for (const world::DeckEntry& entry : entries)
			{
				for (int i = 0; i < entry.count; ++i)
				{
					cards.push_back(entry.card_id);
				}
			}
			return cards;
		}

		int wrap_index(int current, int delta, int count) noexcept
		{
			if (count <= 0)
			{
				return 0;
			}
			const int shifted = (current + delta) % count;
			return shifted < 0 ? shifted + count : shifted;
		}

		bool contains_id(const std::vector<std::string>& ids, std::string_view target) noexcept
		{
			for (const std::string& id : ids)
			{
				if (id == target)
				{
					return true;
				}
			}
			return false;
		}
	}

	SkirmishState::SkirmishState(std::shared_ptr<GameSession> session)
		: session_(std::move(session))
	{
		if (this->session_ == nullptr)
		{
			throw std::invalid_argument("SkirmishState requires a non-null GameSession.");
		}
	}

	void SkirmishState::init()
	{
		this->focus_row_ = 0;
		this->session_->stop_rumble();
		this->refresh_view();
		const auto& save = this->session_->save;
		if (!save.custom_decks.empty() && save.active_deck_slot >= 0 &&
			static_cast<std::size_t>(save.active_deck_slot) < save.custom_decks.size())
		{
			this->player_slot_ = static_cast<std::size_t>(save.active_deck_slot);
		}
		else
		{
			this->player_slot_ = 0;
		}
		this->session_->audio.request_bgm(BgmTrack::club);
		this->rebuild_opponents();
		this->refresh_validation();
	}

	void SkirmishState::on_resume()
	{
		this->session_->stop_rumble();
		this->refresh_view();
		const auto& save = this->session_->save;
		if (this->player_slot_ >= save.custom_decks.size())
		{
			this->player_slot_ = (!save.custom_decks.empty() && save.active_deck_slot >= 0 &&
				static_cast<std::size_t>(save.active_deck_slot) < save.custom_decks.size())
				? static_cast<std::size_t>(save.active_deck_slot)
				: 0;
		}
		this->session_->audio.request_bgm(BgmTrack::club);
		this->rebuild_opponents();
		this->refresh_validation();
		this->check_return_notifications();
	}

	void SkirmishState::refresh_view()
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

	void SkirmishState::rebuild_opponents()
	{
		const auto& save = this->session_->save;
		const auto& pack = this->session_->pack;

		std::string prev_npc_id;
		if (this->npc_index_ < this->npc_opponents_.size())
		{
			prev_npc_id = this->npc_opponents_[this->npc_index_].npc.id;
		}

		this->custom_deck_opponents_.clear();
		const std::size_t slot_count = std::min(save.custom_decks.size(), world::max_custom_deck_slots);
		for (std::size_t i = 0; i < slot_count; ++i)
		{
			const world::CustomDeck& deck = save.custom_decks[i];
			const world::DeckValidationResult check = world::validate_custom_deck(deck, save, pack);
			CustomDeckOpponentEntry entry;
			entry.slot_index = i;
			entry.name = deck.name.empty()
				? ("Deck Slot " + std::to_string(i + 1))
				: deck.name;
			entry.card_count = check.total_cards;
			entry.sideboard_count = check.sideboard_cards;
			entry.valid = check.valid && check.total_cards > 0;
			entry.error = check.error;
			this->custom_deck_opponents_.push_back(std::move(entry));
		}
		if (this->custom_deck_index_ >= this->custom_deck_opponents_.size())
		{
			this->custom_deck_index_ = 0;
		}

		this->npc_opponents_.clear();
		for (const world::ClubDef& club : pack.clubs)
		{
			for (const world::NpcDef& npc : club.npcs)
			{
				if (!world::is_npc_unlocked(save, pack, club.id, npc.id))
				{
					continue;
				}
				NpcOpponentEntry entry;
				entry.club_id = club.id;
				entry.club_name = club.name;
				entry.npc = npc;
				this->npc_opponents_.push_back(std::move(entry));
			}
		}

		this->npc_index_ = 0;
		if (!prev_npc_id.empty())
		{
			for (std::size_t i = 0; i < this->npc_opponents_.size(); ++i)
			{
				if (this->npc_opponents_[i].npc.id == prev_npc_id)
				{
					this->npc_index_ = i;
					break;
				}
			}
		}
	}

	std::vector<world::DeckEntry> SkirmishState::active_player_deck_entries() const
	{
		const auto& save = this->session_->save;
		if (this->player_slot_ < save.custom_decks.size())
		{
			return save.custom_decks[this->player_slot_].entries;
		}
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
			entries.push_back(world::DeckEntry{cid, count});
		}
		return entries;
	}

	void SkirmishState::step_player_slot(int delta)
	{
		const std::size_t slot_count = std::min(
			this->session_->save.custom_decks.size(), world::max_custom_deck_slots);
		if (slot_count <= 1)
		{
			return;
		}
		this->player_slot_ = static_cast<std::size_t>(
			wrap_index(static_cast<int>(this->player_slot_), delta, static_cast<int>(slot_count)));
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->refresh_validation();
	}

	std::size_t SkirmishState::current_modifier_index() const noexcept
	{
		const std::vector<world::ModifierInfo>& all = world::all_modifiers();
		for (std::size_t i = 0; i < all.size(); ++i)
		{
			if (all[i].modifier == this->modifier_)
			{
				return i;
			}
		}
		return 0;
	}

	void SkirmishState::refresh_validation()
	{
		const auto& save = this->session_->save;
		const auto& pack = this->session_->pack;

		this->active_deck_name_.clear();
		this->active_deck_card_count_ = 0;
		this->active_deck_sideboard_count_ = 0;

		const bool has_custom_slot = (this->player_slot_ < save.custom_decks.size());
		const std::vector<world::DeckEntry> player_entries = this->active_player_deck_entries();
		const world::ModifierInfo& minfo = world::modifier_info(this->modifier_);

		bool ok = true;
		std::string error_msg;

		// Check player's selected deck validity (including joint maindeck + sideboard caps).
		if (has_custom_slot)
		{
			const world::CustomDeck& deck = save.custom_decks[this->player_slot_];
			this->active_deck_name_ = deck.name.empty()
				? ("Deck " + std::to_string(this->player_slot_ + 1))
				: deck.name;
			const world::DeckValidationResult deck_check =
				world::validate_custom_deck(deck, save, pack);
			this->active_deck_card_count_ = deck_check.total_cards;
			this->active_deck_sideboard_count_ = deck_check.sideboard_cards;
			if (!deck_check.valid)
			{
				ok = false;
				error_msg = deck_check.error.empty()
					? "Selected deck is invalid. Fix it in DECK PC."
					: deck_check.error;
			}
		}
		else
		{
			const std::vector<std::string> resolved_cards =
				world::resolve_active_player_deck(save, pack, &this->active_deck_name_);
			if (this->active_deck_name_.empty())
			{
				this->active_deck_name_ = "Active Deck";
			}
			this->active_deck_card_count_ = static_cast<int>(resolved_cards.size());
			if (resolved_cards.empty())
			{
				ok = false;
				error_msg = "Active deck is empty. Build a deck in DECK PC.";
			}
		}

		// Check player's deck legality against selected Duel Modifier (e.g. pauper / singleton).
		if (ok)
		{
			const world::ModifierLegalityResult mod_check =
				world::validate_deck_for_modifier(player_entries, pack, this->modifier_);
			if (!mod_check.legal)
			{
				ok = false;
				error_msg = mod_check.error;
			}
		}

		// Check selected opponent availability / validity.
		if (ok && this->opponent_category_ == OpponentCategory::custom_deck)
		{
			if (this->custom_deck_opponents_.empty())
			{
				ok = false;
				error_msg = "No custom deck slots available.";
			}
			else if (this->custom_deck_index_ < this->custom_deck_opponents_.size())
			{
				const CustomDeckOpponentEntry& opp = this->custom_deck_opponents_[this->custom_deck_index_];
				if (!opp.valid)
				{
					ok = false;
					error_msg = "Opp slot " + std::to_string(opp.slot_index + 1) +
						" invalid: " + (opp.error.empty() ? "incomplete deck." : opp.error);
				}
			}
		}
		else if (ok && this->opponent_category_ == OpponentCategory::npc)
		{
			if (this->npc_opponents_.empty())
			{
				ok = false;
				error_msg = "No unlocked NPC opponents yet.";
			}
			else if (this->npc_index_ < this->npc_opponents_.size())
			{
				const world::DeckDef* npc_deck =
					world::find_deck(pack, this->npc_opponents_[this->npc_index_].npc.deck_id);
				if (npc_deck == nullptr || world::expand_deck(*npc_deck).empty())
				{
					ok = false;
					error_msg = "Selected NPC deck is unavailable.";
				}
			}
		}

		this->can_launch_ = ok;
		this->legality_is_error_ = !ok;
		this->legality_status_ = ok
			? ("OK: Legal for " + minfo.label + ".")
			: error_msg;

		if (this->session_->app != nullptr && this->session_->app->render_resources() != nullptr)
		{
			const labrador::RenderResources* resources = this->session_->app->render_resources();
			this->wrapped_mod_desc_ = wrap_utf8_text(
				*resources, route_accessible_font(this->session_->small_font),
				minfo.description, mod_desc_box.width - 12.0f, this->camera_.scale);
			this->wrapped_legality_status_ = wrap_utf8_text(
				*resources, route_accessible_font(this->session_->small_font),
				this->legality_status_, deck_panel.width - 16.0f, this->camera_.scale);
		}
		else
		{
			this->wrapped_mod_desc_ = minfo.description;
			this->wrapped_legality_status_ = this->legality_status_;
		}
	}

	void SkirmishState::cycle_opponent(int delta)
	{
		if (this->opponent_category_ == OpponentCategory::custom_deck &&
			!this->custom_deck_opponents_.empty())
		{
			this->custom_deck_index_ = static_cast<std::size_t>(wrap_index(
				static_cast<int>(this->custom_deck_index_),
				delta,
				static_cast<int>(this->custom_deck_opponents_.size())));
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->refresh_validation();
		}
		else if (this->opponent_category_ == OpponentCategory::npc &&
			!this->npc_opponents_.empty())
		{
			this->npc_index_ = static_cast<std::size_t>(wrap_index(
				static_cast<int>(this->npc_index_),
				delta,
				static_cast<int>(this->npc_opponents_.size())));
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->refresh_validation();
		}
	}

	void SkirmishState::cycle_modifier(int delta)
	{
		const std::vector<world::ModifierInfo>& all = world::all_modifiers();
		if (all.empty())
		{
			return;
		}
		const int next_idx = wrap_index(
			static_cast<int>(this->current_modifier_index()),
			delta,
			static_cast<int>(all.size()));
		this->modifier_ = all[static_cast<std::size_t>(next_idx)].modifier;
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->refresh_validation();
	}

	void SkirmishState::cycle_ai_tier(int delta)
	{
		const int cur = static_cast<int>(this->ai_tier_);
		const int next = wrap_index(cur, delta, 3);
		this->ai_tier_ = static_cast<rules::AiDifficulty>(next);
		this->session_->audio.play_sfx(SfxId::ui_tap);
	}

	void SkirmishState::show_toast(const std::string& text, float duration)
	{
		this->toast_text_ = text;
		this->toast_timer_ = duration;
	}

	void SkirmishState::check_return_notifications()
	{
		if (!this->awaiting_duel_return_)
		{
			return;
		}
		this->awaiting_duel_return_ = false;

		const auto& save = this->session_->save;
		std::string newly_unlocked_id;
		for (const std::string& id : save.unlocked_achievement_ids)
		{
			if (!contains_id(this->pre_duel_achievement_ids_, id))
			{
				newly_unlocked_id = id;
				break;
			}
		}

		int claimable_now = 0;
		for (const world::ActiveBounty& slot : save.active_bounties)
		{
			if (slot.completed)
			{
				++claimable_now;
			}
		}
		const int claimable_delta = claimable_now - this->pre_duel_claimable_bounties_;
		const int bounty_delta = save.bounties_completed - this->pre_duel_bounties_completed_;
		const int currency_delta = save.currency - this->pre_duel_currency_;

		if (!newly_unlocked_id.empty())
		{
			const world::AchievementDef* def = world::find_achievement(newly_unlocked_id);
			const std::string label = def != nullptr ? def->name : newly_unlocked_id;
			this->session_->audio.play_sfx(SfxId::achievement_fanfare);
			this->show_toast("Achievement: " + label, 3.2f);
		}
		else if (claimable_delta > 0)
		{
			this->session_->audio.play_sfx(SfxId::bounty_complete);
			this->show_toast("Bounty ready! Claim at Bounty Board", 3.4f);
		}
		else if (bounty_delta > 0)
		{
			this->session_->audio.play_sfx(SfxId::bounty_complete);
			const std::string bonus = currency_delta > 0
				? (" +" + std::to_string(currency_delta))
				: std::string{};
			this->show_toast("Bounty complete!" + bonus, 3.0f);
		}
	}

	void SkirmishState::launch_skirmish()
	{
		this->refresh_validation();
		if (!this->can_launch_)
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			const world::ModifierInfo& minfo = world::modifier_info(this->modifier_);
			const bool mod_blocked =
				(this->modifier_ == rules::DuelModifier::pauper ||
					this->modifier_ == rules::DuelModifier::singleton) &&
				!world::validate_deck_for_modifier(
					this->active_player_deck_entries(), this->session_->pack, this->modifier_).legal;
			this->show_toast(
				mod_blocked ? ("Illegal for " + minfo.label + "!") : "Fix deck before launch!",
				2.2f);
			return;
		}

		const auto& save = this->session_->save;
		const auto& pack = this->session_->pack;

		std::string player_deck_name;
		std::vector<std::string> player_cards;
		if (this->player_slot_ < save.custom_decks.size())
		{
			const world::CustomDeck& deck = save.custom_decks[this->player_slot_];
			player_deck_name = deck.name.empty()
				? ("Deck " + std::to_string(this->player_slot_ + 1))
				: deck.name;
			player_cards = expand_deck_entries(deck.entries);
		}
		else
		{
			player_cards = world::resolve_active_player_deck(save, pack, &player_deck_name);
		}
		if (player_deck_name.empty())
		{
			player_deck_name = "Active Deck";
		}

		std::string opp_club_id;
		world::NpcDef opp_npc;
		std::vector<std::string> opp_cards;

		if (this->opponent_category_ == OpponentCategory::mirror)
		{
			opp_npc.id = "skirmish_mirror";
			opp_npc.name = "Mirror Bot";
			opp_npc.title = "Mirror: " + player_deck_name;
			opp_npc.greeting = "Mirror match! Show me your sharpest lines.";
			opp_npc.victory_line = "Clean mirror victory!";
			opp_npc.defeat_line = "Good practice. Tune and run it back!";
			opp_npc.reward_currency = 0;
			opp_cards = player_cards;
		}
		else if (this->opponent_category_ == OpponentCategory::custom_deck)
		{
			const CustomDeckOpponentEntry& entry = this->custom_deck_opponents_[this->custom_deck_index_];
			const world::CustomDeck& deck = save.custom_decks[entry.slot_index];
			opp_npc.id = "skirmish_slot_" + std::to_string(entry.slot_index + 1);
			opp_npc.name = entry.name;
			opp_npc.title = "Custom Slot " + std::to_string(entry.slot_index + 1);
			opp_npc.greeting = "Testing your brew! Let's see how it plays.";
			opp_npc.victory_line = "You outplayed your own brew!";
			opp_npc.defeat_line = "Your brew put up a tough fight!";
			opp_npc.reward_currency = 0;
			opp_cards = expand_deck_entries(deck.entries);
		}
		else
		{
			const NpcOpponentEntry& entry = this->npc_opponents_[this->npc_index_];
			opp_club_id = entry.club_id;
			opp_npc = entry.npc;
			opp_npc.reward_currency = 0;
			if (const world::DeckDef* npc_deck = world::find_deck(pack, opp_npc.deck_id))
			{
				opp_cards = world::expand_deck(*npc_deck);
			}
		}

		if (player_cards.empty() || opp_cards.empty())
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Deck data unavailable!", 2.0f);
			return;
		}

		// Record baseline for post-duel achievement/bounty toast & jingle on return.
		this->awaiting_duel_return_ = true;
		this->pre_duel_achievement_ids_ = save.unlocked_achievement_ids;
		this->pre_duel_bounties_completed_ = save.bounties_completed;
		this->pre_duel_claimable_bounties_ = 0;
		for (const world::ActiveBounty& slot : save.active_bounties)
		{
			if (slot.completed)
			{
				++this->pre_duel_claimable_bounties_;
			}
		}
		this->pre_duel_currency_ = save.currency;

		const std::uint64_t seed = this->session_->next_rng_seed();

		// Build an in-memory snapshot solely to pass custom/mirror opponent cards
		// into DuelState. No resume file is written to disk, and skirmish mode
		// suppresses all checkpoint writes inside DuelState.
		ResumeSnapshot snap;
		snap.schema_version = current_resume_schema_version;
		snap.pack_id = pack.id;

		DuelResumeContext ctx;
		ctx.kind = DuelResumeKind::campaign;
		ctx.club_id = std::move(opp_club_id);
		ctx.npc = std::move(opp_npc);
		ctx.seed = seed;
		ctx.ai_tier = this->ai_tier_;
		ctx.boss_bgm = (this->ai_tier_ == rules::AiDifficulty::master);
		ctx.rematch_mode = false;
		ctx.round_index = 0;
		ctx.player_deck_name = std::move(player_deck_name);
		ctx.player_deck_cards = player_cards;
		ctx.opp_deck_cards = opp_cards;

		snap.duel_context = std::move(ctx);
		snap.match_state = rules::create_match_with_mulligan(
			player_cards,
			opp_cards,
			seed,
			0,
			pack.max_creature_slots,
			pack.max_support_slots,
			this->modifier_);

		auto duel = DuelState::create_resumed(
			this->session_,
			std::move(snap),
			[this](int /*outcome*/) -> world::DuelRewardSummary
			{
				// Zero base currency reward, zero badge/NPC/win-loss campaign progress.
				// Increment skirmishes_played before DuelState runs
				// world::apply_post_duel_progression(...) so Bounties and eligible
				// Achievements advance cleanly.
				this->session_->save.skirmishes_played += 1;
				this->session_->persist_save();
				return world::DuelRewardSummary{};
			});
		duel->set_skirmish_mode(true);

		this->session_->stop_rumble();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->context()->push(std::move(duel));
	}

	void SkirmishState::update(float dt)
	{
		this->session_->poll_audio(dt);
		this->anim_time_ += dt;
		if (this->toast_timer_ > 0.0f)
		{
			this->toast_timer_ = std::max(0.0f, this->toast_timer_ - dt);
		}

		const PointerSnapshot ptr = this->pointer_.update(
			dt,
			*this->session_->app->mouse(),
			*this->session_->app->touch(),
			this->camera_,
			this->viewport_);
		const bool pointer_active = ptr.pressed || ptr.held || ptr.released;
		const UiInputSnapshot ui = this->session_->poll_ui_input(dt, pointer_active);

		if (ui.is_pressed(UiNavAction::cancel))
		{
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->context()->pop();
			return;
		}
		if (ui.is_pressed(UiNavAction::start))
		{
			this->launch_skirmish();
			return;
		}
		if (ui.is_pressed(UiNavAction::up))
		{
			this->focus_row_ = wrap_index(this->focus_row_, -1, 7);
			this->session_->audio.play_sfx(SfxId::ui_tap);
		}
		else if (ui.is_pressed(UiNavAction::down))
		{
			this->focus_row_ = wrap_index(this->focus_row_, 1, 7);
			this->session_->audio.play_sfx(SfxId::ui_tap);
		}
		const int lr_delta = (ui.is_pressed(UiNavAction::right) ? 1 : 0) -
			(ui.is_pressed(UiNavAction::left) ? 1 : 0);
		if (lr_delta != 0)
		{
			switch (this->focus_row_)
			{
			case 0:
			{
				const int next_cat = wrap_index(
					static_cast<int>(this->opponent_category_), lr_delta, 3);
				this->opponent_category_ = static_cast<OpponentCategory>(next_cat);
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->refresh_validation();
				break;
			}
			case 1:
				this->cycle_opponent(lr_delta);
				break;
			case 2:
				this->cycle_ai_tier(lr_delta);
				break;
			case 3:
				this->cycle_modifier(lr_delta);
				break;
			case 4:
				this->step_player_slot(lr_delta);
				break;
			case 5:
				this->focus_row_ = 6;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				break;
			case 6:
				this->focus_row_ = 5;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				break;
			default:
				break;
			}
		}
		if (ui.is_pressed(UiNavAction::tab_prev))
		{
			this->cycle_ai_tier(-1);
		}
		else if (ui.is_pressed(UiNavAction::tab_next))
		{
			this->cycle_ai_tier(1);
		}
		if (ui.is_pressed(UiNavAction::confirm))
		{
			if (this->focus_row_ == 6)
			{
				this->session_->stop_rumble();
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->context()->pop();
			}
			else if (this->focus_row_ == 4)
			{
				this->step_player_slot(1);
			}
			else
			{
				this->launch_skirmish();
			}
			return;
		}

		if (!ptr.tap_released)
		{
			return;
		}

		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		if (contains(offset_rect_y(back_btn, eh), ptr.pos))
		{
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->context()->pop();
			return;
		}
		if (contains(offset_rect_y(start_btn, eh), ptr.pos))
		{
			this->launch_skirmish();
			return;
		}

		if (contains(cat_mirror_btn, ptr.pos))
		{
			if (this->opponent_category_ != OpponentCategory::mirror)
			{
				this->opponent_category_ = OpponentCategory::mirror;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->refresh_validation();
			}
			return;
		}
		if (contains(cat_decks_btn, ptr.pos))
		{
			if (this->opponent_category_ != OpponentCategory::custom_deck)
			{
				this->opponent_category_ = OpponentCategory::custom_deck;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->refresh_validation();
			}
			return;
		}
		if (contains(cat_npcs_btn, ptr.pos))
		{
			if (this->opponent_category_ != OpponentCategory::npc)
			{
				this->opponent_category_ = OpponentCategory::npc;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->refresh_validation();
			}
			return;
		}

		if (contains(opp_prev_btn, ptr.pos))
		{
			this->cycle_opponent(-1);
			return;
		}
		if (contains(opp_next_btn, ptr.pos) || contains(opp_card_rect, ptr.pos))
		{
			this->cycle_opponent(1);
			return;
		}

		if (contains(ai_rookie_btn, ptr.pos))
		{
			this->ai_tier_ = rules::AiDifficulty::rookie;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (contains(ai_veteran_btn, ptr.pos))
		{
			this->ai_tier_ = rules::AiDifficulty::veteran;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (contains(ai_master_btn, ptr.pos))
		{
			this->ai_tier_ = rules::AiDifficulty::master;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}

		if (contains(mod_prev_btn, ptr.pos))
		{
			this->cycle_modifier(-1);
			return;
		}
		if (contains(mod_next_btn, ptr.pos) || contains(mod_name_btn, ptr.pos))
		{
			this->cycle_modifier(1);
			return;
		}

		if (contains(deck_slot_prev_btn, ptr.pos))
		{
			this->step_player_slot(-1);
			return;
		}
		if (contains(deck_slot_next_btn, ptr.pos) || contains(deck_slot_box, ptr.pos))
		{
			this->step_player_slot(1);
			return;
		}
	}

	void SkirmishState::on_window_size_changed(int, int)
	{
		this->refresh_view();
	}

	void SkirmishState::draw(labrador::Renderer& renderer) const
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

		// Header
		draw_panel(list, header_panel, pal.accent, pal.panel, 2.0f);
		draw_foil_shimmer(list, header_panel, this->anim_time_, this->session_->save.reduce_motion);
		draw_centered_text(list, resources, title_font,
			labrador::RectangleF(12.0f, 11.0f, 264.0f, 20.0f),
			"CUSTOM SKIRMISH", pal.accent);
		const std::string header_sub =
			"PLAYED: " + std::to_string(this->session_->save.skirmishes_played) +
			"  |  0 BASE REWARD";
		draw_centered_text(list, resources, small_font,
			labrador::RectangleF(12.0f, 32.0f, 264.0f, 14.0f),
			header_sub, pal.text_muted);

		// Opponent selector panel
		draw_panel(list, opponent_panel, pal.border, pal.panel, 1.5f);
		draw_button(list, resources, small_font, cat_mirror_btn, "MIRROR", pal,
			true, this->opponent_category_ == OpponentCategory::mirror, false);
		draw_button(list, resources, small_font, cat_decks_btn,
			"DECKS (" + std::to_string(this->custom_deck_opponents_.size()) + ")", pal,
			true, this->opponent_category_ == OpponentCategory::custom_deck, false);
		draw_button(list, resources, small_font, cat_npcs_btn,
			"NPCS (" + std::to_string(this->npc_opponents_.size()) + ")", pal,
			true, this->opponent_category_ == OpponentCategory::npc, false);

		bool can_cycle_opp = false;
		std::string opp_portrait;
		std::string opp_name = "None";
		std::string opp_subtitle;
		std::string opp_meta;
		labrador::Colour opp_border = pal.border;
		bool opp_is_error = false;

		if (this->opponent_category_ == OpponentCategory::mirror)
		{
			opp_name = "Mirror Match";
			opp_subtitle = "Your active deck";
			opp_meta = std::to_string(this->active_deck_card_count_) + " cards - AI piloted";
			opp_border = pal.accent;
		}
		else if (this->opponent_category_ == OpponentCategory::custom_deck)
		{
			can_cycle_opp = this->custom_deck_opponents_.size() > 1;
			if (!this->custom_deck_opponents_.empty() &&
				this->custom_deck_index_ < this->custom_deck_opponents_.size())
			{
				const CustomDeckOpponentEntry& entry = this->custom_deck_opponents_[this->custom_deck_index_];
				opp_name = entry.name;
				opp_subtitle = "Slot " + std::to_string(entry.slot_index + 1) +
					"/" + std::to_string(this->custom_deck_opponents_.size());
				const std::string sb_note = entry.sideboard_count > 0
					? (" SB:" + std::to_string(entry.sideboard_count))
					: std::string{};
				opp_meta = entry.valid
					? (std::to_string(entry.card_count) + " cards" + sb_note)
					: (std::to_string(entry.card_count) + " cards" + sb_note + " - INVALID");
				opp_is_error = !entry.valid;
				opp_border = entry.valid ? pal.accent : pal.danger;
			}
			else
			{
				opp_name = "No Slots";
				opp_subtitle = "Create a deck in DECK PC";
				opp_is_error = true;
				opp_border = pal.danger;
			}
		}
		else
		{
			can_cycle_opp = this->npc_opponents_.size() > 1;
			if (!this->npc_opponents_.empty() &&
				this->npc_index_ < this->npc_opponents_.size())
			{
				const NpcOpponentEntry& entry = this->npc_opponents_[this->npc_index_];
				opp_portrait = entry.npc.portrait;
				opp_name = entry.npc.name;
				opp_subtitle = entry.npc.title;
				opp_meta = entry.club_name + " (" +
					std::to_string(this->npc_index_ + 1) + "/" +
					std::to_string(this->npc_opponents_.size()) + ")";
				opp_border = pal.accent;
			}
			else
			{
				opp_name = "Locked";
				opp_subtitle = "Unlock NPCs in Clubs";
				opp_is_error = true;
				opp_border = pal.danger;
			}
		}

		draw_button(list, resources, mono_font, opp_prev_btn, "<", pal, can_cycle_opp);
		draw_panel(list, opp_card_rect, opp_border, pal.panel_alt, 1.5f);
		draw_portrait_box(list, resources, small_font, &this->session_->assets,
			opp_portrait, opp_name,
			labrador::RectangleF(opp_card_rect.x + 7.0f, opp_card_rect.y + 8.0f, 48.0f, 48.0f),
			pal, opp_border);
		draw_ui_text(list, mono_font,
			truncate_text(resources, mono_font, opp_name, 128.0f),
			labrador::Vector2F(opp_card_rect.x + 61.0f, opp_card_rect.y + 9.0f),
			pal.text);
		draw_ui_text(list, small_font,
			truncate_text(resources, small_font, opp_subtitle, 128.0f),
			labrador::Vector2F(opp_card_rect.x + 61.0f, opp_card_rect.y + 28.0f),
			pal.text_muted);
		draw_ui_text(list, small_font,
			truncate_text(resources, small_font, opp_meta, 128.0f),
			labrador::Vector2F(opp_card_rect.x + 61.0f, opp_card_rect.y + 44.0f),
			opp_is_error ? pal.danger : pal.accent);
		draw_button(list, resources, mono_font, opp_next_btn, ">", pal, can_cycle_opp);

		// AI Difficulty panel
		draw_panel(list, ai_panel, pal.border, pal.panel, 1.5f);
		draw_centered_text(list, resources, small_font,
			labrador::RectangleF(14.0f, 171.0f, 260.0f, 14.0f),
			"AI DIFFICULTY", pal.text_muted);
		draw_button(list, resources, small_font, ai_rookie_btn, "ROOKIE", pal,
			true, this->ai_tier_ == rules::AiDifficulty::rookie, false);
		draw_button(list, resources, small_font, ai_veteran_btn, "VETERAN", pal,
			true, this->ai_tier_ == rules::AiDifficulty::veteran, false);
		draw_button(list, resources, small_font, ai_master_btn, "MASTER", pal,
			true, this->ai_tier_ == rules::AiDifficulty::master, false);

		// Duel Modifier panel
		const world::ModifierInfo& minfo = world::modifier_info(this->modifier_);
		const std::vector<world::ModifierInfo>& all_mods = world::all_modifiers();
		const std::size_t mod_idx = this->current_modifier_index();
		const bool has_mod = (this->modifier_ != rules::DuelModifier::none);

		draw_panel(list, mod_panel, has_mod ? pal.accent : pal.border, pal.panel, 1.5f);
		draw_ui_text(list, small_font, "DUEL MODIFIER",
			labrador::Vector2F(16.0f, 239.0f), pal.text_muted);
		draw_panel(list, mod_tag_pill, has_mod ? pal.accent : pal.border, pal.bg, 1.0f);
		draw_centered_text(list, resources, small_font, mod_tag_pill,
			truncate_text(resources, small_font, minfo.short_tag, mod_tag_pill.width - 4.0f),
			has_mod ? pal.accent : pal.text_muted);

		draw_button(list, resources, mono_font, mod_prev_btn, "<", pal, all_mods.size() > 1);
		draw_button(list, resources, mono_font, mod_name_btn,
			truncate_text(resources, mono_font, minfo.label, mod_name_btn.width - 10.0f),
			pal, true, has_mod, false);
		draw_button(list, resources, mono_font, mod_next_btn, ">", pal, all_mods.size() > 1);

		draw_panel(list, mod_desc_box, pal.border, pal.panel_alt, 1.0f);
		draw_wrapped_lines(list, small_font, this->wrapped_mod_desc_,
			mod_desc_box.x + 6.0f, mod_desc_box.y + 5.0f, 12.0f, 3, pal.text);

		// Modifier carousel pips
		if (!all_mods.empty())
		{
			const float pip_w = 10.0f;
			const float pip_gap = 6.0f;
			const float total_w = static_cast<float>(all_mods.size()) * pip_w +
				static_cast<float>(all_mods.size() - 1) * pip_gap;
			const float start_x = std::floor(mod_panel.x + (mod_panel.width - total_w) * 0.5f);
			for (std::size_t i = 0; i < all_mods.size(); ++i)
			{
				const bool active = (i == mod_idx);
				const labrador::RectangleF pip(
					start_x + static_cast<float>(i) * (pip_w + pip_gap),
					343.0f, pip_w, 6.0f);
				list.draw_rect(pip, active ? pal.accent : pal.border);
			}
		}

		// Deck & legality status panel (with paged < Slot N/12 > switcher)
		draw_panel(list, deck_panel,
			this->legality_is_error_ ? pal.danger : pal.success,
			pal.panel, 1.5f);
		const std::size_t slot_count = std::min(
			this->session_->save.custom_decks.size(), world::max_custom_deck_slots);
		const bool can_cycle_slot = slot_count > 1;
		draw_button(list, resources, small_font, deck_slot_prev_btn, "<", pal, can_cycle_slot);
		draw_panel(list, deck_slot_box, pal.border, pal.panel_alt, 1.0f);
		const std::string slot_label = slot_count > 0
			? ("Slot " + std::to_string(this->player_slot_ + 1) + "/" + std::to_string(slot_count))
			: std::string("Slot -/-");
		draw_centered_text(list, resources, small_font, deck_slot_box, slot_label, pal.accent);
		draw_button(list, resources, small_font, deck_slot_next_btn, ">", pal, can_cycle_slot);

		const std::string sb_tag = this->active_deck_sideboard_count_ > 0
			? (" SB" + std::to_string(this->active_deck_sideboard_count_))
			: std::string{};
		const std::string deck_line = this->active_deck_name_ +
			" (" + std::to_string(this->active_deck_card_count_) + sb_tag + ")";
		draw_ui_text(list, small_font,
			truncate_text(resources, small_font, deck_line, 132.0f),
			labrador::Vector2F(142.0f, deck_panel.y + 10.0f), pal.text);
		draw_wrapped_lines(list, small_font, this->wrapped_legality_status_,
			deck_panel.x + 8.0f, deck_panel.y + 30.0f, 12.0f, 2,
			this->legality_is_error_ ? pal.danger : pal.success);
		draw_ui_text(list, small_font,
			"Bounties & Achievements advance",
			labrador::Vector2F(deck_panel.x + 8.0f, deck_panel.y + 62.0f),
			pal.text_muted);

		// Bottom bar
		draw_button(list, resources, mono_font, offset_rect_y(back_btn, eh), "BACK", pal);
		draw_button(list, resources, mono_font, offset_rect_y(start_btn, eh),
			"START SKIRMISH", pal, this->can_launch_, false, this->can_launch_);

		if (this->session_->last_ui_input().show_focus_ring())
		{
			switch (this->focus_row_)
			{
			case 0:
				draw_focus_ring(list, labrador::RectangleF(12.0f, 60.0f, 264.0f, 24.0f), pal, this->anim_time_);
				break;
			case 1:
				draw_focus_ring(list, opp_card_rect, pal, this->anim_time_);
				break;
			case 2:
				draw_focus_ring(list, ai_panel, pal, this->anim_time_);
				break;
			case 3:
				draw_focus_ring(list, labrador::RectangleF(12.0f, 254.0f, 264.0f, 34.0f), pal, this->anim_time_);
				break;
			case 4:
				draw_focus_ring(list, labrador::RectangleF(12.0f, 369.0f, 128.0f, 24.0f), pal, this->anim_time_);
				break;
			case 5:
				draw_focus_ring(list, offset_rect_y(start_btn, eh), pal, this->anim_time_);
				break;
			case 6:
				draw_focus_ring(list, offset_rect_y(back_btn, eh), pal, this->anim_time_);
				break;
			default:
				break;
			}
		}

		if (this->toast_timer_ > 0.0f && !this->toast_text_.empty())
		{
			const labrador::RectangleF toast(14.0f, 34.0f, 260.0f, 26.0f);
			draw_panel(list, toast, pal.accent, pal.bg, 1.5f);
			draw_centered_text(list, resources, small_font, toast,
				truncate_text(resources, small_font, this->toast_text_, toast.width - 12.0f),
				pal.accent);
		}
	}
}
