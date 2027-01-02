#include "game/states/skirmish_state.h"

#include "engine/core/state_context.h"
#include "engine/render/render_resources.h"
#include "game/resume_io.h"
#include "game/states/duel_state.h"
#include "rules/catalog.h"
#include "world/achievements.h"
#include "world/campaign.h"
#include "world/modifiers.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <stdexcept>
#include <utility>

namespace manaclub::game
{
	namespace
	{
		// Header panel: y=6..36
		const labrador::RectangleF header_panel(8.0f, 6.0f, 272.0f, 30.0f);

		// Mode & Seed bar: y=40..62
		const labrador::RectangleF mode_solo_btn(8.0f, 40.0f, 52.0f, 22.0f);
		const labrador::RectangleF mode_spec_btn(62.0f, 40.0f, 70.0f, 22.0f);
		const labrador::RectangleF seed_toggle_btn(136.0f, 40.0f, 110.0f, 22.0f);
		const labrador::RectangleF seed_reroll_btn(248.0f, 40.0f, 32.0f, 22.0f);

		// Seat 0 panel: y=66..138 (h=72)
		const labrador::RectangleF seat0_panel(8.0f, 66.0f, 272.0f, 72.0f);
		const labrador::RectangleF s0_cat_deck_btn(30.0f, 70.0f, 42.0f, 18.0f);
		const labrador::RectangleF s0_cat_npc_btn(74.0f, 70.0f, 38.0f, 18.0f);
		const labrador::RectangleF s0_side_btn(114.0f, 70.0f, 42.0f, 18.0f);
		const labrador::RectangleF s0_ai_rok_btn(160.0f, 70.0f, 36.0f, 18.0f);
		const labrador::RectangleF s0_ai_vet_btn(198.0f, 70.0f, 36.0f, 18.0f);
		const labrador::RectangleF s0_ai_mst_btn(236.0f, 70.0f, 36.0f, 18.0f);
		const labrador::RectangleF s0_prev_btn(14.0f, 92.0f, 26.0f, 40.0f);
		const labrador::RectangleF s0_card_rect(44.0f, 92.0f, 200.0f, 40.0f);
		const labrador::RectangleF s0_next_btn(248.0f, 92.0f, 26.0f, 40.0f);

		// Seat 1 panel: y=142..220 (h=78)
		const labrador::RectangleF seat1_panel(8.0f, 142.0f, 272.0f, 78.0f);
		const labrador::RectangleF s1_cat_mir_btn(30.0f, 146.0f, 40.0f, 18.0f);
		const labrador::RectangleF s1_cat_deck_btn(72.0f, 146.0f, 42.0f, 18.0f);
		const labrador::RectangleF s1_cat_npc_btn(116.0f, 146.0f, 38.0f, 18.0f);
		const labrador::RectangleF s1_ai_rok_btn(160.0f, 146.0f, 36.0f, 18.0f);
		const labrador::RectangleF s1_ai_vet_btn(198.0f, 146.0f, 36.0f, 18.0f);
		const labrador::RectangleF s1_ai_mst_btn(236.0f, 146.0f, 36.0f, 18.0f);
		const labrador::RectangleF opp_prev_btn(14.0f, 168.0f, 26.0f, 46.0f);
		const labrador::RectangleF opp_card_rect(44.0f, 168.0f, 200.0f, 46.0f);
		const labrador::RectangleF opp_next_btn(248.0f, 168.0f, 26.0f, 46.0f);

		// Combinable ModifierFlags panel: y=224..332 (h=108)
		const labrador::RectangleF mod_panel(8.0f, 224.0f, 272.0f, 108.0f);
		const labrador::RectangleF mod_clear_btn(236.0f, 228.0f, 38.0f, 16.0f);
		const labrador::RectangleF mod_desc_box(14.0f, 297.0f, 260.0f, 30.0f);

		labrador::RectangleF mod_flag_chip_rect(std::size_t index) noexcept
		{
			const std::size_t col = index % 4u;
			const std::size_t row = index / 4u;
			return labrador::RectangleF(
				14.0f + static_cast<float>(col) * 66.0f,
				247.0f + static_cast<float>(row) * 24.0f,
				62.0f,
				21.0f);
		}

		// Sandbox preset drawer toggle & legality panel: y=336..448 (h=112)
		const labrador::RectangleF sandbox_panel(8.0f, 336.0f, 272.0f, 112.0f);
		const labrador::RectangleF sandbox_open_btn(14.0f, 342.0f, 114.0f, 24.0f);
		const labrador::RectangleF sandbox_summary_box(132.0f, 342.0f, 142.0f, 24.0f);

		// Bottom action bar: y=462..502 (offset by extra height eh)
		const labrador::RectangleF back_btn(12.0f, 462.0f, 102.0f, 40.0f);
		const labrador::RectangleF start_btn(122.0f, 462.0f, 154.0f, 40.0f);

		// Sideboard swap modal
		constexpr std::size_t sb_rows_per_page = 6;
		const labrador::RectangleF sb_modal_panel_base(8.0f, 26.0f, 272.0f, 460.0f);
		const labrador::RectangleF sb_main_prev_base(16.0f, 376.0f, 38.0f, 22.0f);
		const labrador::RectangleF sb_main_next_base(98.0f, 376.0f, 38.0f, 22.0f);
		const labrador::RectangleF sb_side_prev_base(152.0f, 376.0f, 38.0f, 22.0f);
		const labrador::RectangleF sb_side_next_base(234.0f, 376.0f, 38.0f, 22.0f);
		const labrador::RectangleF sb_swap_btn_base(16.0f, 406.0f, 90.0f, 38.0f);
		const labrador::RectangleF sb_reset_btn_base(110.0f, 406.0f, 74.0f, 38.0f);
		const labrador::RectangleF sb_done_btn_base(188.0f, 406.0f, 84.0f, 38.0f);

		// SandboxConfig preset drawer modal
		constexpr std::array<int, 5> k_life_presets = {{ 10, 15, 20, 30, 40 }};
		constexpr std::array<const char*, 4> k_sandbox_preset_labels = {{
			"STD", "GOLDFISH", "MIDGAME", "BLITZ",
		}};
		const labrador::RectangleF sbx_modal_panel_base(8.0f, 36.0f, 272.0f, 440.0f);
		const labrador::RectangleF sbx_lands0_minus_base(156.0f, 180.0f, 32.0f, 26.0f);
		const labrador::RectangleF sbx_lands0_val_base(191.0f, 180.0f, 44.0f, 26.0f);
		const labrador::RectangleF sbx_lands0_plus_base(238.0f, 180.0f, 32.0f, 26.0f);
		const labrador::RectangleF sbx_lands1_minus_base(156.0f, 214.0f, 32.0f, 26.0f);
		const labrador::RectangleF sbx_lands1_val_base(191.0f, 214.0f, 44.0f, 26.0f);
		const labrador::RectangleF sbx_lands1_plus_base(238.0f, 214.0f, 32.0f, 26.0f);
		const labrador::RectangleF sbx_skip_mull_btn_base(18.0f, 256.0f, 80.0f, 32.0f);
		const labrador::RectangleF sbx_goldfish_btn_base(104.0f, 256.0f, 80.0f, 32.0f);
		const labrador::RectangleF sbx_starter_btn_base(190.0f, 256.0f, 80.0f, 32.0f);
		const labrador::RectangleF sbx_reset_btn_base(18.0f, 422.0f, 120.0f, 40.0f);
		const labrador::RectangleF sbx_done_btn_base(150.0f, 422.0f, 120.0f, 40.0f);

		labrador::RectangleF sbx_life_chip_rect(std::size_t idx, float mid_eh) noexcept
		{
			return labrador::RectangleF(18.0f + static_cast<float>(idx) * 51.0f, 84.0f + mid_eh, 47.0f, 26.0f);
		}

		labrador::RectangleF sbx_hand_chip_rect(std::size_t idx, float mid_eh) noexcept
		{
			return labrador::RectangleF(18.0f + static_cast<float>(idx) * 32.0f, 134.0f + mid_eh, 29.0f, 26.0f);
		}

		labrador::RectangleF sbx_preset_chip_rect(std::size_t idx, float mid_eh) noexcept
		{
			return labrador::RectangleF(18.0f + static_cast<float>(idx) * 64.0f, 324.0f + mid_eh, 60.0f, 30.0f);
		}

		labrador::RectangleF sb_row_rect(int col, std::size_t vis_idx, float mid_eh) noexcept
		{
			const float x = (col == 0) ? 16.0f : 152.0f;
			return labrador::RectangleF(
				x,
				96.0f + mid_eh + static_cast<float>(vis_idx) * 45.0f,
				120.0f,
				41.0f);
		}

		void adjust_entry_count(std::vector<world::DeckEntry>& entries, const std::string& card_id, int delta)
		{
			for (auto it = entries.begin(); it != entries.end(); ++it)
			{
				if (it->card_id == card_id)
				{
					it->count += delta;
					if (it->count <= 0)
					{
						entries.erase(it);
					}
					return;
				}
			}
			if (delta > 0)
			{
				entries.push_back(world::DeckEntry{ card_id, delta });
			}
		}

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

		std::vector<world::DeckEntry> entries_from_card_ids(const std::vector<std::string>& ids)
		{
			std::map<std::string, int> counts;
			for (const std::string& id : ids)
			{
				++counts[id];
			}
			std::vector<world::DeckEntry> out;
			out.reserve(counts.size());
			for (const auto& [id, count] : counts)
			{
				out.push_back(world::DeckEntry{ id, count });
			}
			return out;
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

		std::string format_seed_short(std::uint64_t seed)
		{
			constexpr char hex[] = "0123456789ABCDEF";
			const std::uint32_t low = static_cast<std::uint32_t>(seed & 0xFFFFFFu);
			std::string out = "LOCK #";
			for (int i = 5; i >= 0; --i)
			{
				out.push_back(hex[(low >> (i * 4)) & 0xFu]);
			}
			return out;
		}

		std::vector<world::DeckEntry> resolve_seat0_sideboard(
			bool seat0_is_npc,
			const world::CampaignSave& save,
			std::size_t player_slot,
			const std::vector<world::DeckEntry>& session_main,
			const std::vector<world::DeckEntry>& session_sideboard)
		{
			if (seat0_is_npc)
			{
				return {};
			}
			if (player_slot < save.custom_decks.size())
			{
				if (!session_main.empty() || !session_sideboard.empty())
				{
					return session_sideboard;
				}
				return save.custom_decks[player_slot].sideboard;
			}
			if (save.active_deck_slot >= 0 &&
				static_cast<std::size_t>(save.active_deck_slot) < save.custom_decks.size())
			{
				return save.custom_decks[static_cast<std::size_t>(save.active_deck_slot)].sideboard;
			}
			return {};
		}

		std::optional<rules::DuelModifier> single_legacy_modifier(rules::ModifierFlags flags) noexcept
		{
			if (flags.empty())
			{
				return rules::DuelModifier::none;
			}
			if (flags.count() != 1)
			{
				return std::nullopt;
			}
			if (flags.has(rules::ModifierFlag::pauper)) return rules::DuelModifier::pauper;
			if (flags.has(rules::ModifierFlag::singleton)) return rules::DuelModifier::singleton;
			if (flags.has(rules::ModifierFlag::turbo_mana)) return rules::DuelModifier::turbo_mana;
			if (flags.has(rules::ModifierFlag::fast_start)) return rules::DuelModifier::fast_start;
			if (flags.has(rules::ModifierFlag::emblem_power)) return rules::DuelModifier::emblem_power;
			if (flags.has(rules::ModifierFlag::emblem_draw)) return rules::DuelModifier::emblem_draw;
			return std::nullopt;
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
		this->focus_col_ = 0;
		this->sandbox_modal_open_ = false;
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
		if (this->locked_seed_ <= 1)
		{
			this->locked_seed_ = this->session_->next_rng_seed();
		}
		this->session_->audio.request_bgm(BgmTrack::club);
		this->reset_session_deck_from_slot();
		this->rebuild_opponents();
		this->last_reload_gen_ = this->session_->reload_generation();
		this->last_large_text_mode_ = large_text_mode();
		this->refresh_validation();
		this->session_->announce_accessibility("Playtest Lab", false);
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
		this->reset_session_deck_from_slot();
		if (this->sb_modal_open_ && this->session_sideboard_entries_.empty())
		{
			this->sb_modal_open_ = false;
		}
		this->rebuild_opponents();
		this->last_reload_gen_ = this->session_->reload_generation();
		this->last_large_text_mode_ = large_text_mode();
		this->refresh_validation();
		this->check_return_notifications();
	}

	void SkirmishState::on_activated()
	{
		if (this->session_ != nullptr)
		{
			this->session_->set_focus_muted(false);
			this->session_->sync_post_fx();
		}
	}

	void SkirmishState::on_deactivated()
	{
		if (this->session_ != nullptr)
		{
			this->session_->set_focus_muted(true);
		}
	}

	void SkirmishState::refresh_view()
	{
		const PortraitView view = this->session_->portrait_view();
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
		std::string prev_s0_npc_id;
		if (this->seat0_npc_index_ < this->npc_opponents_.size())
		{
			prev_s0_npc_id = this->npc_opponents_[this->seat0_npc_index_].npc.id;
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
		this->seat0_npc_index_ = 0;
		for (std::size_t i = 0; i < this->npc_opponents_.size(); ++i)
		{
			if (!prev_npc_id.empty() && this->npc_opponents_[i].npc.id == prev_npc_id)
			{
				this->npc_index_ = i;
			}
			if (!prev_s0_npc_id.empty() && this->npc_opponents_[i].npc.id == prev_s0_npc_id)
			{
				this->seat0_npc_index_ = i;
			}
		}
	}

	std::vector<world::DeckEntry> SkirmishState::active_player_deck_entries() const
	{
		if (this->seat0_category_ == Seat0Category::npc &&
			this->seat0_npc_index_ < this->npc_opponents_.size())
		{
			const world::DeckDef* npc_deck =
				world::find_deck(this->session_->pack, this->npc_opponents_[this->seat0_npc_index_].npc.deck_id);
			if (npc_deck != nullptr)
			{
				return entries_from_card_ids(world::expand_deck(*npc_deck));
			}
			return {};
		}

		const auto& save = this->session_->save;
		if (this->player_slot_ < save.custom_decks.size())
		{
			if (!this->session_main_entries_.empty() || !this->session_sideboard_entries_.empty())
			{
				return this->session_main_entries_;
			}
			return save.custom_decks[this->player_slot_].entries;
		}
		if (save.active_deck_slot >= 0 &&
			static_cast<std::size_t>(save.active_deck_slot) < save.custom_decks.size())
		{
			return save.custom_decks[static_cast<std::size_t>(save.active_deck_slot)].entries;
		}
		return entries_from_card_ids(world::resolve_active_player_deck(save, this->session_->pack));
	}

	std::vector<world::DeckEntry> SkirmishState::seat1_deck_entries() const
	{
		if (this->opponent_category_ == OpponentCategory::mirror)
		{
			return this->active_player_deck_entries();
		}
		if (this->opponent_category_ == OpponentCategory::custom_deck &&
			this->custom_deck_index_ < this->custom_deck_opponents_.size())
		{
			const std::size_t slot = this->custom_deck_opponents_[this->custom_deck_index_].slot_index;
			if (slot < this->session_->save.custom_decks.size())
			{
				return this->session_->save.custom_decks[slot].entries;
			}
		}
		if (this->opponent_category_ == OpponentCategory::npc &&
			this->npc_index_ < this->npc_opponents_.size())
		{
			const world::DeckDef* npc_deck =
				world::find_deck(this->session_->pack, this->npc_opponents_[this->npc_index_].npc.deck_id);
			if (npc_deck != nullptr)
			{
				return entries_from_card_ids(world::expand_deck(*npc_deck));
			}
		}
		return {};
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
		this->reset_session_deck_from_slot();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->refresh_validation();
	}

	void SkirmishState::cycle_seat0(int delta)
	{
		if (this->seat0_category_ == Seat0Category::npc)
		{
			if (!this->npc_opponents_.empty())
			{
				this->seat0_npc_index_ = static_cast<std::size_t>(wrap_index(
					static_cast<int>(this->seat0_npc_index_),
					delta,
					static_cast<int>(this->npc_opponents_.size())));
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->refresh_validation();
			}
		}
		else
		{
			this->step_player_slot(delta);
		}
	}

	void SkirmishState::reset_session_deck_from_slot()
	{
		this->session_main_entries_.clear();
		this->session_sideboard_entries_.clear();
		this->session_swaps_made_ = 0;
		this->sb_selected_main_id_.reset();
		this->sb_selected_side_id_.reset();
		this->sb_main_page_ = 0;
		this->sb_side_page_ = 0;
		this->sb_main_cursor_ = 0;
		this->sb_side_cursor_ = 0;
		const auto& save = this->session_->save;
		if (this->player_slot_ < save.custom_decks.size())
		{
			this->session_main_entries_ = save.custom_decks[this->player_slot_].entries;
			this->session_sideboard_entries_ = save.custom_decks[this->player_slot_].sideboard;
		}
	}

	void SkirmishState::open_sideboard_modal()
	{
		if (this->seat0_category_ != Seat0Category::custom_deck)
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Sideboard is for custom decks", 1.6f);
			return;
		}
		if (this->active_deck_sideboard_count_ <= 0 && this->session_sideboard_entries_.empty())
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Selected deck has no sideboard", 1.8f);
			return;
		}
		this->sb_modal_open_ = true;
		this->sb_focus_col_ = 0;
		this->sb_btn_focus_ = 2;
		this->sb_main_cursor_ = 0;
		this->sb_side_cursor_ = 0;
		this->sb_selected_main_id_.reset();
		this->sb_selected_side_id_.reset();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->session_->announce_accessibility(
			"Sideboard swap opened. " + this->describe_sideboard_focus(), false);
	}

	void SkirmishState::close_sideboard_modal()
	{
		this->sb_modal_open_ = false;
		this->sb_selected_main_id_.reset();
		this->sb_selected_side_id_.reset();
		this->refresh_validation();
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->session_->announce_accessibility(
			"Sideboard swap closed. " + this->describe_main_focus(), false);
	}

	void SkirmishState::open_sandbox_modal()
	{
		this->sandbox_modal_open_ = true;
		this->sbx_focus_row_ = 6;
		this->sbx_focus_col_ = 1;
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->session_->announce_accessibility(
			"Sandbox Presets opened. " + this->describe_sandbox_focus(), false);
	}

	void SkirmishState::close_sandbox_modal()
	{
		this->sandbox_modal_open_ = false;
		this->refresh_validation();
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->session_->announce_accessibility(
			"Sandbox Presets closed. " + this->describe_main_focus(), false);
	}

	void SkirmishState::perform_sideboard_swap()
	{
		if (!this->sb_selected_main_id_.has_value() || !this->sb_selected_side_id_.has_value())
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Pick 1 main + 1 side card", 1.6f);
			return;
		}
		const std::string out_id = *this->sb_selected_main_id_;
		const std::string in_id = *this->sb_selected_side_id_;
		if (out_id == in_id)
		{
			this->sb_selected_main_id_.reset();
			this->sb_selected_side_id_.reset();
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		adjust_entry_count(this->session_main_entries_, out_id, -1);
		adjust_entry_count(this->session_sideboard_entries_, out_id, 1);
		adjust_entry_count(this->session_sideboard_entries_, in_id, -1);
		adjust_entry_count(this->session_main_entries_, in_id, 1);
		++this->session_swaps_made_;

		const auto has_entry = [](const std::vector<world::DeckEntry>& entries, const std::string& id)
		{
			for (const world::DeckEntry& e : entries)
			{
				if (e.card_id == id && e.count > 0) return true;
			}
			return false;
		};
		if (!has_entry(this->session_main_entries_, out_id))
		{
			this->sb_selected_main_id_.reset();
		}
		if (!has_entry(this->session_sideboard_entries_, in_id))
		{
			this->sb_selected_side_id_.reset();
		}
		const std::size_t main_pages = std::max<std::size_t>(
			1u, (this->session_main_entries_.size() + sb_rows_per_page - 1u) / sb_rows_per_page);
		const std::size_t side_pages = std::max<std::size_t>(
			1u, (this->session_sideboard_entries_.size() + sb_rows_per_page - 1u) / sb_rows_per_page);
		if (this->sb_main_page_ >= main_pages) this->sb_main_page_ = main_pages - 1u;
		if (this->sb_side_page_ >= side_pages) this->sb_side_page_ = side_pages - 1u;
		this->refresh_validation();
		this->session_->audio.play_sfx(SfxId::card_flip);
		this->show_toast("Swapped 1-for-1 (temp only)", 1.5f);
	}

	int SkirmishState::effective_sandbox_life() const noexcept
	{
		if (this->modifiers_.has(rules::ModifierFlag::fast_start) && this->sandbox_life_ == 20)
		{
			return 15;
		}
		return this->sandbox_life_;
	}

	bool SkirmishState::is_nonstandard_sandbox() const noexcept
	{
		const int default_life = this->modifiers_.has(rules::ModifierFlag::fast_start) ? 15 : 20;
		return this->sandbox_goldfish_ai_ ||
			this->sandbox_lands_0_ != 0 ||
			this->sandbox_lands_1_ != 0 ||
			this->effective_sandbox_life() != default_life ||
			this->sandbox_hand_size_ != 7 ||
			this->sandbox_starting_player_ != 0 ||
			this->seat0_category_ == Seat0Category::npc;
	}

	void SkirmishState::sync_sandbox_focus_col() noexcept
	{
		if (this->sbx_focus_row_ == 0)
		{
			int idx = 2; // 20 HP default preset
			for (std::size_t i = 0; i < k_life_presets.size(); ++i)
			{
				if (k_life_presets[i] == this->sandbox_life_)
				{
					idx = static_cast<int>(i);
					break;
				}
			}
			this->sbx_focus_col_ = idx;
		}
		else if (this->sbx_focus_row_ == 1)
		{
			this->sbx_focus_col_ = std::clamp(this->sandbox_hand_size_, 0, 7);
		}
		else if (this->sbx_focus_row_ == 6)
		{
			this->sbx_focus_col_ = 1; // Default to DONE instead of RESET
		}
		else
		{
			this->sbx_focus_col_ = 0;
		}
	}

	std::string SkirmishState::describe_main_focus() const
	{
		const auto ai_label = [](rules::AiDifficulty tier) noexcept -> const char*
		{
			switch (tier)
			{
			case rules::AiDifficulty::rookie: return "Rookie";
			case rules::AiDifficulty::veteran: return "Veteran";
			case rules::AiDifficulty::master: return "Master";
			}
			return "Veteran";
		};
		switch (this->focus_row_)
		{
		case 0:
			if (this->focus_col_ == 0)
			{
				return std::string("Mode Solo") + (this->playtest_mode_ == PlaytestMode::solo ? ", selected" : "");
			}
			if (this->focus_col_ == 1)
			{
				return std::string("Mode Spectate") + (this->playtest_mode_ == PlaytestMode::spectate ? ", selected" : "");
			}
			if (this->focus_col_ == 2)
			{
				return this->seed_locked_ ? format_seed_short(this->locked_seed_) : "Seed: Auto random";
			}
			return "Reroll locked seed";
		case 1:
			if (this->seat0_category_ == Seat0Category::npc)
			{
				if (this->seat0_npc_index_ < this->npc_opponents_.size())
				{
					return "Seat 0 NPC: " + this->npc_opponents_[this->seat0_npc_index_].npc.name;
				}
				return "Seat 0 NPC: none unlocked";
			}
			return "Seat 0 deck: " + this->active_deck_name_ + ", " +
				std::to_string(this->active_deck_card_count_) + " cards";
		case 2:
			return std::string("Seat 0 AI: ") + ai_label(this->seat0_ai_tier_);
		case 3:
			if (this->opponent_category_ == OpponentCategory::mirror) return "Seat 1 category: Mirror";
			if (this->opponent_category_ == OpponentCategory::custom_deck) return "Seat 1 category: Custom deck";
			return "Seat 1 category: NPC";
		case 4:
			if (this->opponent_category_ == OpponentCategory::mirror)
			{
				return this->sandbox_goldfish_ai_ ? "Seat 1: Goldfish Mirror" : "Seat 1: Mirror Match";
			}
			if (this->opponent_category_ == OpponentCategory::custom_deck)
			{
				if (this->custom_deck_index_ < this->custom_deck_opponents_.size())
				{
					const CustomDeckOpponentEntry& entry = this->custom_deck_opponents_[this->custom_deck_index_];
					return "Seat 1 deck: " + entry.name + (entry.valid ? "" : ", invalid");
				}
				return "Seat 1 deck: none available";
			}
			if (this->npc_index_ < this->npc_opponents_.size())
			{
				return "Seat 1 NPC: " + this->npc_opponents_[this->npc_index_].npc.name;
			}
			return "Seat 1 NPC: none unlocked";
		case 5:
			return std::string("Seat 1 AI: ") + ai_label(this->ai_tier_);
		case 6:
		{
			const auto& flags = world::all_modifier_flags();
			if (this->focus_col_ >= static_cast<int>(flags.size()) || flags.empty())
			{
				return this->modifiers_.empty() ? "Clear modifiers, none active" : "Clear modifiers";
			}
			const std::size_t idx = static_cast<std::size_t>(std::clamp(this->focus_col_, 0, static_cast<int>(flags.size()) - 1));
			const world::ModifierInfo& info = flags[idx];
			const bool active = info.flag.has_value() && this->modifiers_.has(*info.flag);
			return "Modifier " + info.label + (active ? ", active" : ", off");
		}
		case 7:
			return "Sandbox Lab: " + this->format_sandbox_summary();
		case 8:
			if (this->focus_col_ == 1)
			{
				return "Back";
			}
			return (this->playtest_mode_ == PlaytestMode::spectate ? "Launch Test" : "Start Skirmish") +
				std::string(this->can_launch_ ? "" : ", unavailable");
		default:
			return "Playtest Lab";
		}
	}

	std::string SkirmishState::describe_sandbox_focus() const
	{
		switch (this->sbx_focus_row_)
		{
		case 0:
		{
			const std::size_t idx = static_cast<std::size_t>(std::clamp(this->sbx_focus_col_, 0, 4));
			const int preset = k_life_presets[idx];
			return "Starting life " + std::to_string(preset) +
				(this->sandbox_life_ == preset ? ", selected" : "");
		}
		case 1:
			return "Opening hand size " + std::to_string(this->sandbox_hand_size_);
		case 2:
			return "Seat 0 starting lands " + std::to_string(this->sandbox_lands_0_);
		case 3:
			return "Seat 1 starting lands " + std::to_string(this->sandbox_lands_1_);
		case 4:
			if (this->sbx_focus_col_ == 0)
			{
				return std::string("Mulligan: ") + (this->sandbox_skip_mulligan_ ? "Skip" : "On");
			}
			if (this->sbx_focus_col_ == 1)
			{
				return std::string("Goldfish AI: ") + (this->sandbox_goldfish_ai_ ? "On" : "Off");
			}
			return std::string("Starting player: ") + (this->sandbox_starting_player_ == 0 ? "Seat 0" : "Seat 1");
		case 5:
		{
			const std::size_t idx = static_cast<std::size_t>(std::clamp(this->sbx_focus_col_, 0, 3));
			return std::string("Quick preset: ") + k_sandbox_preset_labels[idx];
		}
		case 6:
			return (this->sbx_focus_col_ == 0) ? "Reset sandbox settings" : "Done";
		default:
			return "Sandbox Presets";
		}
	}

	std::string SkirmishState::describe_sideboard_focus() const
	{
		if (this->sb_focus_col_ == 0)
		{
			const std::size_t idx = this->sb_main_page_ * sb_rows_per_page + this->sb_main_cursor_;
			if (idx < this->session_main_entries_.size())
			{
				const world::DeckEntry& entry = this->session_main_entries_[idx];
				const rules::CardDef* def = world::find_card(this->session_->pack, entry.card_id);
				const bool selected = this->sb_selected_main_id_.has_value() &&
					*this->sb_selected_main_id_ == entry.card_id;
				return "Main deck: " + (def != nullptr ? def->name : entry.card_id) +
					" times " + std::to_string(entry.count) + (selected ? ", selected" : "");
			}
			return "Main deck empty";
		}
		if (this->sb_focus_col_ == 1)
		{
			const std::size_t idx = this->sb_side_page_ * sb_rows_per_page + this->sb_side_cursor_;
			if (idx < this->session_sideboard_entries_.size())
			{
				const world::DeckEntry& entry = this->session_sideboard_entries_[idx];
				const rules::CardDef* def = world::find_card(this->session_->pack, entry.card_id);
				const bool selected = this->sb_selected_side_id_.has_value() &&
					*this->sb_selected_side_id_ == entry.card_id;
				return "Sideboard: " + (def != nullptr ? def->name : entry.card_id) +
					" times " + std::to_string(entry.count) + (selected ? ", selected" : "");
			}
			return "Sideboard empty";
		}
		if (this->sb_btn_focus_ == 0) return "Swap 1 for 1";
		if (this->sb_btn_focus_ == 1) return "Reset temp swaps";
		return "Done";
	}

	void SkirmishState::announce_focus(bool assertive) const
	{
		if (this->session_ == nullptr)
		{
			return;
		}
		if (this->sandbox_modal_open_)
		{
			this->session_->announce_accessibility(this->describe_sandbox_focus(), assertive);
		}
		else if (this->sb_modal_open_)
		{
			this->session_->announce_accessibility(this->describe_sideboard_focus(), assertive);
		}
		else
		{
			this->session_->announce_accessibility(this->describe_main_focus(), assertive);
		}
	}

	std::string SkirmishState::format_sandbox_summary() const
	{
		std::string s = std::to_string(this->effective_sandbox_life()) + "HP H" +
			std::to_string(this->sandbox_hand_size_) + " L" +
			std::to_string(this->sandbox_lands_0_) + "/" +
			std::to_string(this->sandbox_lands_1_);
		if (!this->sandbox_skip_mulligan_) s += " M";
		if (this->sandbox_goldfish_ai_) s += " GF";
		if (this->sandbox_starting_player_ == 1) s += " P1";
		return s;
	}

	void SkirmishState::apply_sandbox_preset(int preset_index)
	{
		switch (preset_index)
		{
		case 0: // STD
			this->sandbox_life_ = 20;
			this->sandbox_hand_size_ = 7;
			this->sandbox_lands_0_ = 0;
			this->sandbox_lands_1_ = 0;
			this->sandbox_skip_mulligan_ = true;
			this->sandbox_goldfish_ai_ = false;
			this->sandbox_starting_player_ = 0;
			break;
		case 1: // GOLDFISH
			this->sandbox_life_ = 20;
			this->sandbox_hand_size_ = 7;
			this->sandbox_lands_0_ = 0;
			this->sandbox_lands_1_ = 0;
			this->sandbox_skip_mulligan_ = false;
			this->sandbox_goldfish_ai_ = true;
			this->sandbox_starting_player_ = 0;
			break;
		case 2: // MIDGAME
			this->sandbox_life_ = 20;
			this->sandbox_hand_size_ = 5;
			this->sandbox_lands_0_ = 3;
			this->sandbox_lands_1_ = 3;
			this->sandbox_skip_mulligan_ = true;
			this->sandbox_goldfish_ai_ = false;
			this->sandbox_starting_player_ = 0;
			break;
		case 3: // BLITZ
			this->sandbox_life_ = 10;
			this->sandbox_hand_size_ = 7;
			this->sandbox_lands_0_ = 1;
			this->sandbox_lands_1_ = 1;
			this->sandbox_skip_mulligan_ = true;
			this->sandbox_goldfish_ai_ = false;
			this->sandbox_starting_player_ = 0;
			break;
		default:
			break;
		}
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->show_toast("Preset: " + std::string(k_sandbox_preset_labels[std::clamp(preset_index, 0, 3)]), 1.4f);
	}

	void SkirmishState::reset_sandbox_config()
	{
		this->apply_sandbox_preset(0);
	}

	void SkirmishState::toggle_modifier_flag(rules::ModifierFlag flag)
	{
		const bool had_pauper = this->modifiers_.has(rules::ModifierFlag::pauper);
		const bool had_peasant = this->modifiers_.has(rules::ModifierFlag::peasant);
		this->modifiers_ = world::toggle_modifier_flag(this->modifiers_, flag);
		this->last_focused_mod_flag_ = flag;
		this->session_->audio.play_sfx(SfxId::ui_tap);
		if (flag == rules::ModifierFlag::pauper && had_peasant &&
			this->modifiers_.has(rules::ModifierFlag::pauper))
		{
			this->show_toast("Peasant cleared (conflicts w/ Pauper)", 1.9f);
		}
		else if (flag == rules::ModifierFlag::peasant && had_pauper &&
			this->modifiers_.has(rules::ModifierFlag::peasant))
		{
			this->show_toast("Pauper cleared (conflicts w/ Peasant)", 1.9f);
		}
		this->refresh_validation();
	}

	void SkirmishState::clear_modifiers()
	{
		if (this->modifiers_.empty())
		{
			return;
		}
		this->modifiers_.clear();
		this->last_focused_mod_flag_.reset();
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->refresh_validation();
	}

	void SkirmishState::toggle_seed_lock()
	{
		this->seed_locked_ = !this->seed_locked_;
		if (this->seed_locked_ && this->locked_seed_ == 0)
		{
			this->locked_seed_ = this->session_->next_rng_seed();
		}
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->show_toast(this->seed_locked_ ? format_seed_short(this->locked_seed_) : "Seed: AUTO random", 1.5f);
	}

	void SkirmishState::reroll_locked_seed()
	{
		this->locked_seed_ = this->session_->next_rng_seed();
		this->seed_locked_ = true;
		this->session_->audio.play_sfx(SfxId::card_flip);
		this->show_toast("Rolled " + format_seed_short(this->locked_seed_), 1.5f);
	}

	void SkirmishState::refresh_validation()
	{
		const auto& save = this->session_->save;
		const auto& pack = this->session_->pack;

		this->active_deck_name_.clear();
		this->active_deck_card_count_ = 0;
		this->active_deck_sideboard_count_ = 0;
		this->seat1_mod_warning_ = false;

		const std::vector<world::DeckEntry> s0_entries = this->active_player_deck_entries();
		const std::string mod_label = world::format_modifiers_label(this->modifiers_);

		bool ok = true;
		std::string error_msg;

		if (this->seat0_category_ == Seat0Category::npc)
		{
			if (this->npc_opponents_.empty())
			{
				ok = false;
				error_msg = "Seat 0: No unlocked NPCs yet.";
			}
			else if (this->seat0_npc_index_ < this->npc_opponents_.size())
			{
				const NpcOpponentEntry& entry = this->npc_opponents_[this->seat0_npc_index_];
				this->active_deck_name_ = entry.npc.name;
				const world::DeckDef* npc_deck = world::find_deck(pack, entry.npc.deck_id);
				const std::vector<std::string> cards =
					npc_deck != nullptr ? world::expand_deck(*npc_deck) : std::vector<std::string>{};
				this->active_deck_card_count_ = static_cast<int>(cards.size());
				if (cards.empty())
				{
					ok = false;
					error_msg = "Seat 0 NPC deck is unavailable.";
				}
			}
		}
		else if (this->player_slot_ < save.custom_decks.size())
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

		if (ok && !this->modifiers_.empty())
		{
			const std::vector<world::DeckEntry> s0_sideboard = resolve_seat0_sideboard(
				this->seat0_category_ == Seat0Category::npc,
				save,
				this->player_slot_,
				this->session_main_entries_,
				this->session_sideboard_entries_);
			const world::ModifierLegalityResult mod_check =
				world::validate_deck_for_modifiers(s0_entries, s0_sideboard, pack, this->modifiers_);
			if (!mod_check.legal)
			{
				ok = false;
				error_msg = mod_check.error;
			}
		}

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

		if (!this->modifiers_.empty() && this->opponent_category_ != OpponentCategory::mirror)
		{
			const std::vector<world::DeckEntry> s1_entries = this->seat1_deck_entries();
			if (!s1_entries.empty())
			{
				std::vector<world::DeckEntry> s1_sideboard;
				if (this->opponent_category_ == OpponentCategory::custom_deck &&
					this->custom_deck_index_ < this->custom_deck_opponents_.size())
				{
					const std::size_t slot =
						this->custom_deck_opponents_[this->custom_deck_index_].slot_index;
					if (slot < save.custom_decks.size())
					{
						s1_sideboard = save.custom_decks[slot].sideboard;
					}
				}
				this->seat1_mod_warning_ =
					!world::validate_deck_for_modifiers(
						s1_entries, s1_sideboard, pack, this->modifiers_).legal;
			}
		}

		this->can_launch_ = ok;
		this->legality_is_error_ = !ok;
		if (ok)
		{
			this->legality_status_ = "S0 OK (" + mod_label + ")";
			if (this->seat1_mod_warning_)
			{
				this->legality_status_ += " | S1 ignores mod rules";
			}
		}
		else
		{
			this->legality_status_ = error_msg;
		}

		std::string mod_desc;
		if (this->modifiers_.empty())
		{
			mod_desc = "Standard rules - tap chips above to combine.";
		}
		else if (this->last_focused_mod_flag_.has_value() &&
			this->modifiers_.has(*this->last_focused_mod_flag_))
		{
			const world::ModifierInfo& info = world::modifier_flag_info(*this->last_focused_mod_flag_);
			mod_desc = info.label + ": " + info.description;
		}
		else
		{
			mod_desc = mod_label + " active.";
		}

		if (this->session_->app != nullptr && this->session_->app->render_resources() != nullptr)
		{
			const labrador::RenderResources* resources = this->session_->app->render_resources();
			this->wrapped_mod_desc_ = wrap_utf8_text(
				*resources, route_accessible_font(this->session_->small_font),
				mod_desc, mod_desc_box.width - 10.0f, this->camera_.scale);
			this->wrapped_legality_status_ = wrap_utf8_text(
				*resources, route_accessible_font(this->session_->small_font),
				this->legality_status_, sandbox_panel.width - 16.0f, this->camera_.scale);
			this->last_camera_scale_ = this->camera_.scale;
		}
		else
		{
			this->wrapped_mod_desc_ = mod_desc;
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

	void SkirmishState::cycle_ai_tier(rules::AiDifficulty& tier, int delta)
	{
		const int cur = static_cast<int>(tier);
		const int next = wrap_index(cur, delta, 3);
		tier = static_cast<rules::AiDifficulty>(next);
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
			const world::AchievementDef* def = world::find_achievement(
				newly_unlocked_id, this->session_->pack.pack_achievements);
			const std::string label = def != nullptr ? def->name : newly_unlocked_id;
			this->session_->audio.play_sfx(SfxId::achievement_fanfare);
			this->show_toast("Achievement: " + label, 3.2f);
			this->session_->announce_accessibility("Achievement unlocked: " + label, true);
		}
		else if (claimable_delta > 0)
		{
			this->session_->audio.play_sfx(SfxId::bounty_complete);
			this->show_toast("Bounty ready! Claim at Bounty Board", 3.4f);
			this->session_->announce_accessibility("Bounty ready! Claim at Bounty Board", true);
		}
		else if (bounty_delta > 0)
		{
			this->session_->audio.play_sfx(SfxId::bounty_complete);
			const std::string bonus = currency_delta > 0
				? (" +" + std::to_string(currency_delta))
				: std::string{};
			this->show_toast("Bounty complete!" + bonus, 3.0f);
			this->session_->announce_accessibility("Bounty complete!" + bonus, true);
		}
	}

	void SkirmishState::launch_skirmish()
	{
		this->refresh_validation();
		if (!this->can_launch_)
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			const std::vector<world::DeckEntry> s0_sideboard = resolve_seat0_sideboard(
				this->seat0_category_ == Seat0Category::npc,
				this->session_->save,
				this->player_slot_,
				this->session_main_entries_,
				this->session_sideboard_entries_);
			const bool mod_blocked = !this->modifiers_.empty() &&
				!world::validate_deck_for_modifiers(
					this->active_player_deck_entries(),
					s0_sideboard,
					this->session_->pack,
					this->modifiers_).legal;
			this->show_toast(
				mod_blocked ? ("Illegal for " + world::format_modifiers_short(this->modifiers_) + "!") : "Fix deck before launch!",
				2.2f);
			return;
		}

		const auto& save = this->session_->save;
		const auto& pack = this->session_->pack;

		std::string player_deck_name = this->active_deck_name_;
		std::vector<std::string> player_cards = expand_deck_entries(this->active_player_deck_entries());
		if (player_deck_name.empty())
		{
			player_deck_name = "Seat 0 Deck";
		}

		std::string opp_club_id;
		world::NpcDef opp_npc;
		std::vector<std::string> opp_cards;

		if (this->opponent_category_ == OpponentCategory::mirror)
		{
			opp_npc.id = "skirmish_mirror";
			opp_npc.name = this->sandbox_goldfish_ai_ ? "Goldfish Bot" : "Mirror Bot";
			opp_npc.title = "Mirror: " + player_deck_name;
			opp_npc.greeting = this->sandbox_goldfish_ai_
				? "Goldfish mode active: Seat 1 passes cleanly."
				: "Mirror match! Show me your sharpest lines.";
			opp_npc.victory_line = "Clean mirror victory!";
			opp_npc.defeat_line = "Good practice. Tune and run it back!";
			opp_npc.reward_currency = 0;
			opp_cards = player_cards;
		}
		else if (this->opponent_category_ == OpponentCategory::custom_deck)
		{
			if (this->custom_deck_index_ >= this->custom_deck_opponents_.size())
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->show_toast("Opponent deck unavailable!", 2.0f);
				return;
			}
			const CustomDeckOpponentEntry& entry = this->custom_deck_opponents_[this->custom_deck_index_];
			if (entry.slot_index >= save.custom_decks.size())
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->show_toast("Opponent deck unavailable!", 2.0f);
				return;
			}
			const world::CustomDeck& deck = save.custom_decks[entry.slot_index];
			opp_npc.id = "skirmish_slot_" + std::to_string(entry.slot_index + 1);
			opp_npc.name = entry.name;
			opp_npc.title = this->sandbox_goldfish_ai_
				? ("Goldfish Slot " + std::to_string(entry.slot_index + 1))
				: ("Custom Slot " + std::to_string(entry.slot_index + 1));
			opp_npc.greeting = "Testing your brew! Let's see how it plays.";
			opp_npc.victory_line = "You outplayed your own brew!";
			opp_npc.defeat_line = "Your brew put up a tough fight!";
			opp_npc.reward_currency = 0;
			opp_cards = expand_deck_entries(deck.entries);
		}
		else
		{
			if (this->npc_index_ >= this->npc_opponents_.size())
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->show_toast("Opponent NPC unavailable!", 2.0f);
				return;
			}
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

		const bool is_spectate = (this->playtest_mode_ == PlaytestMode::spectate);
		const bool nonstandard_sandbox = this->is_nonstandard_sandbox();
		const bool suppress_tracking = is_spectate || nonstandard_sandbox;
		if (!suppress_tracking)
		{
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
		}
		else
		{
			this->awaiting_duel_return_ = false;
		}

		const std::uint64_t seed = this->seed_locked_
			? this->locked_seed_
			: this->session_->next_rng_seed();

		rules::CardCatalog catalog(pack.cards);
		rules::SandboxConfig cfg;
		cfg.deck_0 = player_cards;
		cfg.deck_1 = opp_cards;
		cfg.seed = seed;
		cfg.starting_life = this->effective_sandbox_life();
		cfg.opening_hand_size = this->sandbox_hand_size_;
		cfg.starting_lands_0 = this->sandbox_lands_0_;
		cfg.starting_lands_1 = this->sandbox_lands_1_;
		cfg.skip_mulligan = this->sandbox_skip_mulligan_;
		cfg.goldfish_ai = this->sandbox_goldfish_ai_;
		cfg.starting_player = this->sandbox_starting_player_;
		cfg.max_creature_slots = pack.max_creature_slots;
		cfg.max_support_slots = pack.max_support_slots;
		cfg.modifiers = this->modifiers_;

		rules::MatchState match = rules::create_sandbox_match(cfg, catalog);
		if (const std::optional<rules::DuelModifier> legacy = single_legacy_modifier(this->modifiers_))
		{
			match.config.modifier = *legacy;
		}

		ResumeSnapshot snap;
		snap.schema_version = current_resume_schema_version;
		snap.pack_id = pack.id;
		snap.cup_modifiers = this->modifiers_;
		if (const std::optional<rules::DuelModifier> legacy = single_legacy_modifier(this->modifiers_))
		{
			snap.cup_modifier = *legacy;
		}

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
		snap.match_state = std::move(match);

		auto duel = DuelState::create_resumed(
			this->session_,
			std::move(snap),
			[session = this->session_, suppress_tracking](int /*outcome*/) -> world::DuelRewardSummary
			{
				if (!suppress_tracking)
				{
					session->save.skirmishes_played += 1;
					session->persist_save();
				}
				return world::DuelRewardSummary{};
			},
			false);
		duel->set_skirmish_mode(true);
		if (nonstandard_sandbox)
		{
			duel->set_skirmish_custom_sandbox(true);
		}

		if (is_spectate)
		{
			duel->set_spectator_mode(true);
			duel->set_seat_ai_tier(0, this->seat0_ai_tier_);
			duel->set_seat_ai_tier(1, this->ai_tier_);
		}

		this->session_->stop_rumble();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->context()->push(std::move(duel));
	}

	void SkirmishState::update_sideboard_modal(const PointerSnapshot& ptr, const UiInputSnapshot& ui)
	{
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const float mid_eh = std::floor(eh * 0.5f);
		const std::size_t main_pages = std::max<std::size_t>(
			1u, (this->session_main_entries_.size() + sb_rows_per_page - 1u) / sb_rows_per_page);
		const std::size_t side_pages = std::max<std::size_t>(
			1u, (this->session_sideboard_entries_.size() + sb_rows_per_page - 1u) / sb_rows_per_page);
		const std::size_t main_start = this->sb_main_page_ * sb_rows_per_page;
		const std::size_t side_start = this->sb_side_page_ * sb_rows_per_page;
		const std::size_t main_vis = (this->session_main_entries_.size() > main_start)
			? std::min(sb_rows_per_page, this->session_main_entries_.size() - main_start)
			: 0u;
		const std::size_t side_vis = (this->session_sideboard_entries_.size() > side_start)
			? std::min(sb_rows_per_page, this->session_sideboard_entries_.size() - side_start)
			: 0u;
		if (main_vis > 0 && this->sb_main_cursor_ >= main_vis) this->sb_main_cursor_ = main_vis - 1u;
		if (side_vis > 0 && this->sb_side_cursor_ >= side_vis) this->sb_side_cursor_ = side_vis - 1u;

		if (ui.is_pressed(UiNavAction::cancel))
		{
			this->close_sideboard_modal();
			return;
		}
		if (ui.is_pressed(UiNavAction::tab_prev))
		{
			if (this->sb_focus_col_ == 0 && main_pages > 1u)
			{
				this->sb_main_page_ = static_cast<std::size_t>(
					wrap_index(static_cast<int>(this->sb_main_page_), -1, static_cast<int>(main_pages)));
				this->sb_main_cursor_ = 0;
			}
			else if (this->sb_focus_col_ == 1 && side_pages > 1u)
			{
				this->sb_side_page_ = static_cast<std::size_t>(
					wrap_index(static_cast<int>(this->sb_side_page_), -1, static_cast<int>(side_pages)));
				this->sb_side_cursor_ = 0;
			}
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			this->announce_focus(false);
			return;
		}
		if (ui.is_pressed(UiNavAction::tab_next))
		{
			if (this->sb_focus_col_ == 0 && main_pages > 1u)
			{
				this->sb_main_page_ = static_cast<std::size_t>(
					wrap_index(static_cast<int>(this->sb_main_page_), 1, static_cast<int>(main_pages)));
				this->sb_main_cursor_ = 0;
			}
			else if (this->sb_focus_col_ == 1 && side_pages > 1u)
			{
				this->sb_side_page_ = static_cast<std::size_t>(
					wrap_index(static_cast<int>(this->sb_side_page_), 1, static_cast<int>(side_pages)));
				this->sb_side_cursor_ = 0;
			}
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			this->announce_focus(false);
			return;
		}
		if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right))
		{
			const int lr = ui.is_pressed(UiNavAction::right) ? 1 : -1;
			if (this->sb_focus_col_ == 2)
			{
				this->sb_btn_focus_ = wrap_index(this->sb_btn_focus_, lr, 3);
			}
			else
			{
				this->sb_focus_col_ = (this->sb_focus_col_ == 0) ? 1 : 0;
			}
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			this->announce_focus(false);
			return;
		}
		if (ui.is_pressed(UiNavAction::up))
		{
			if (this->sb_focus_col_ == 0)
			{
				if (this->sb_main_cursor_ > 0) --this->sb_main_cursor_;
				else this->sb_focus_col_ = 2;
			}
			else if (this->sb_focus_col_ == 1)
			{
				if (this->sb_side_cursor_ > 0) --this->sb_side_cursor_;
				else this->sb_focus_col_ = 2;
			}
			else
			{
				this->sb_focus_col_ = 0;
				if (main_vis > 0) this->sb_main_cursor_ = main_vis - 1u;
			}
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			this->announce_focus(false);
			return;
		}
		if (ui.is_pressed(UiNavAction::down))
		{
			if (this->sb_focus_col_ == 0)
			{
				if (this->sb_main_cursor_ + 1u < main_vis) ++this->sb_main_cursor_;
				else this->sb_focus_col_ = 2;
			}
			else if (this->sb_focus_col_ == 1)
			{
				if (this->sb_side_cursor_ + 1u < side_vis) ++this->sb_side_cursor_;
				else this->sb_focus_col_ = 2;
			}
			else
			{
				this->sb_focus_col_ = 0;
				this->sb_main_cursor_ = 0;
			}
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			this->announce_focus(false);
			return;
		}
		if (ui.is_pressed(UiNavAction::confirm))
		{
			if (this->sb_focus_col_ == 0 && this->sb_main_cursor_ < main_vis)
			{
				this->sb_selected_main_id_ = this->session_main_entries_[main_start + this->sb_main_cursor_].card_id;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->announce_focus(false);
			}
			else if (this->sb_focus_col_ == 1 && this->sb_side_cursor_ < side_vis)
			{
				this->sb_selected_side_id_ = this->session_sideboard_entries_[side_start + this->sb_side_cursor_].card_id;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->announce_focus(false);
			}
			else if (this->sb_focus_col_ == 2)
			{
				if (this->sb_btn_focus_ == 0) this->perform_sideboard_swap();
				else if (this->sb_btn_focus_ == 1)
				{
					this->reset_session_deck_from_slot();
					this->refresh_validation();
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->show_toast("Restored saved deck", 1.5f);
					this->session_->announce_accessibility("Restored saved deck", false);
				}
				else
				{
					this->close_sideboard_modal();
				}
			}
			return;
		}
		const bool tap_rel = ptr.tap_released ||
			(this->session_->save.tap_only_mode && ptr.drag_released);
		if (!tap_rel)
		{
			return;
		}
		if (contains(offset_rect_y(sb_done_btn_base, mid_eh), ptr.pos) ||
			!contains(offset_rect_y(sb_modal_panel_base, mid_eh), ptr.pos))
		{
			this->close_sideboard_modal();
			return;
		}
		if (contains(offset_rect_y(sb_swap_btn_base, mid_eh), ptr.pos))
		{
			this->perform_sideboard_swap();
			return;
		}
		if (contains(offset_rect_y(sb_reset_btn_base, mid_eh), ptr.pos))
		{
			this->reset_session_deck_from_slot();
			this->refresh_validation();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Restored saved deck", 1.5f);
			return;
		}
		if (main_pages > 1u && contains(offset_rect_y(sb_main_prev_base, mid_eh), ptr.pos))
		{
			this->sb_main_page_ = static_cast<std::size_t>(
				wrap_index(static_cast<int>(this->sb_main_page_), -1, static_cast<int>(main_pages)));
			this->sb_main_cursor_ = 0;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			return;
		}
		if (main_pages > 1u && contains(offset_rect_y(sb_main_next_base, mid_eh), ptr.pos))
		{
			this->sb_main_page_ = static_cast<std::size_t>(
				wrap_index(static_cast<int>(this->sb_main_page_), 1, static_cast<int>(main_pages)));
			this->sb_main_cursor_ = 0;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			return;
		}
		if (side_pages > 1u && contains(offset_rect_y(sb_side_prev_base, mid_eh), ptr.pos))
		{
			this->sb_side_page_ = static_cast<std::size_t>(
				wrap_index(static_cast<int>(this->sb_side_page_), -1, static_cast<int>(side_pages)));
			this->sb_side_cursor_ = 0;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			return;
		}
		if (side_pages > 1u && contains(offset_rect_y(sb_side_next_base, mid_eh), ptr.pos))
		{
			this->sb_side_page_ = static_cast<std::size_t>(
				wrap_index(static_cast<int>(this->sb_side_page_), 1, static_cast<int>(side_pages)));
			this->sb_side_cursor_ = 0;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			return;
		}
		for (std::size_t r = 0; r < main_vis; ++r)
		{
			if (contains(sb_row_rect(0, r, mid_eh), ptr.pos))
			{
				this->sb_main_cursor_ = r;
				this->sb_focus_col_ = 0;
				this->sb_selected_main_id_ = this->session_main_entries_[main_start + r].card_id;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				return;
			}
		}
		for (std::size_t r = 0; r < side_vis; ++r)
		{
			if (contains(sb_row_rect(1, r, mid_eh), ptr.pos))
			{
				this->sb_side_cursor_ = r;
				this->sb_focus_col_ = 1;
				this->sb_selected_side_id_ = this->session_sideboard_entries_[side_start + r].card_id;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				return;
			}
		}
	}

	void SkirmishState::update_sandbox_modal(const PointerSnapshot& ptr, const UiInputSnapshot& ui)
	{
		const float mid_eh = std::floor(std::max(0.0f, this->view_height_ - logical_height) * 0.5f);
		if (ui.is_pressed(UiNavAction::cancel))
		{
			this->close_sandbox_modal();
			return;
		}
		if (ui.is_pressed(UiNavAction::up))
		{
			this->sbx_focus_row_ = wrap_index(this->sbx_focus_row_, -1, 7);
			this->sync_sandbox_focus_col();
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			this->announce_focus(false);
			return;
		}
		if (ui.is_pressed(UiNavAction::down))
		{
			this->sbx_focus_row_ = wrap_index(this->sbx_focus_row_, 1, 7);
			this->sync_sandbox_focus_col();
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			this->announce_focus(false);
			return;
		}
		const int lr = (ui.is_pressed(UiNavAction::right) ? 1 : 0) -
			(ui.is_pressed(UiNavAction::left) ? 1 : 0);
		if (lr != 0)
		{
			switch (this->sbx_focus_row_)
			{
			case 0:
				this->sbx_focus_col_ = wrap_index(this->sbx_focus_col_, lr, 5);
				this->sandbox_life_ = k_life_presets[static_cast<std::size_t>(this->sbx_focus_col_)];
				break;
			case 1:
				this->sandbox_hand_size_ = std::clamp(this->sandbox_hand_size_ + lr, 0, 7);
				this->sbx_focus_col_ = this->sandbox_hand_size_;
				break;
			case 2:
				this->sandbox_lands_0_ = std::clamp(this->sandbox_lands_0_ + lr, 0, 5);
				break;
			case 3:
				this->sandbox_lands_1_ = std::clamp(this->sandbox_lands_1_ + lr, 0, 5);
				break;
			case 4:
				this->sbx_focus_col_ = wrap_index(this->sbx_focus_col_, lr, 3);
				break;
			case 5:
				this->sbx_focus_col_ = wrap_index(this->sbx_focus_col_, lr, 4);
				break;
			case 6:
				this->sbx_focus_col_ = wrap_index(this->sbx_focus_col_, lr, 2);
				break;
			default:
				break;
			}
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			this->announce_focus(false);
			return;
		}
		if (ui.is_pressed(UiNavAction::confirm))
		{
			switch (this->sbx_focus_row_)
			{
			case 0:
				this->sandbox_life_ = k_life_presets[static_cast<std::size_t>(std::clamp(this->sbx_focus_col_, 0, 4))];
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->announce_focus(false);
				break;
			case 1:
				this->sandbox_hand_size_ = (this->sandbox_hand_size_ + 1) % 8;
				this->sbx_focus_col_ = this->sandbox_hand_size_;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->announce_focus(false);
				break;
			case 2:
				this->sandbox_lands_0_ = (this->sandbox_lands_0_ + 1) % 6;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->announce_focus(false);
				break;
			case 3:
				this->sandbox_lands_1_ = (this->sandbox_lands_1_ + 1) % 6;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->announce_focus(false);
				break;
			case 4:
				if (this->sbx_focus_col_ == 0) this->sandbox_skip_mulligan_ = !this->sandbox_skip_mulligan_;
				else if (this->sbx_focus_col_ == 1) this->sandbox_goldfish_ai_ = !this->sandbox_goldfish_ai_;
				else this->sandbox_starting_player_ = 1 - this->sandbox_starting_player_;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->announce_focus(false);
				break;
			case 5:
			{
				const int p_idx = std::clamp(this->sbx_focus_col_, 0, 3);
				this->apply_sandbox_preset(p_idx);
				this->session_->announce_accessibility(
					"Applied preset " + std::string(k_sandbox_preset_labels[static_cast<std::size_t>(p_idx)]), false);
				break;
			}
			case 6:
				if (this->sbx_focus_col_ == 0)
				{
					this->reset_sandbox_config();
					this->session_->announce_accessibility("Reset sandbox settings to standard", false);
				}
				else
				{
					this->close_sandbox_modal();
				}
				break;
			default:
				break;
			}
			return;
		}
		const bool tap_rel = ptr.tap_released ||
			(this->session_->save.tap_only_mode && ptr.drag_released);
		if (!tap_rel)
		{
			return;
		}
		if (contains(offset_rect_y(sbx_done_btn_base, mid_eh), ptr.pos) ||
			!contains(offset_rect_y(sbx_modal_panel_base, mid_eh), ptr.pos))
		{
			this->close_sandbox_modal();
			return;
		}
		if (contains(offset_rect_y(sbx_reset_btn_base, mid_eh), ptr.pos))
		{
			this->reset_sandbox_config();
			return;
		}
		for (std::size_t i = 0; i < k_life_presets.size(); ++i)
		{
			if (contains(sbx_life_chip_rect(i, mid_eh), ptr.pos))
			{
				this->sandbox_life_ = k_life_presets[i];
				this->sbx_focus_row_ = 0;
				this->sbx_focus_col_ = static_cast<int>(i);
				this->session_->audio.play_sfx(SfxId::ui_tap);
				return;
			}
		}
		for (std::size_t i = 0; i < 8u; ++i)
		{
			if (contains(sbx_hand_chip_rect(i, mid_eh), ptr.pos))
			{
				this->sandbox_hand_size_ = static_cast<int>(i);
				this->sbx_focus_row_ = 1;
				this->sbx_focus_col_ = static_cast<int>(i);
				this->session_->audio.play_sfx(SfxId::ui_tap);
				return;
			}
		}
		if (contains(offset_rect_y(sbx_lands0_minus_base, mid_eh), ptr.pos))
		{
			this->sandbox_lands_0_ = std::max(0, this->sandbox_lands_0_ - 1);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (contains(offset_rect_y(sbx_lands0_plus_base, mid_eh), ptr.pos))
		{
			this->sandbox_lands_0_ = std::min(5, this->sandbox_lands_0_ + 1);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (contains(offset_rect_y(sbx_lands1_minus_base, mid_eh), ptr.pos))
		{
			this->sandbox_lands_1_ = std::max(0, this->sandbox_lands_1_ - 1);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (contains(offset_rect_y(sbx_lands1_plus_base, mid_eh), ptr.pos))
		{
			this->sandbox_lands_1_ = std::min(5, this->sandbox_lands_1_ + 1);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (contains(offset_rect_y(sbx_skip_mull_btn_base, mid_eh), ptr.pos))
		{
			this->sandbox_skip_mulligan_ = !this->sandbox_skip_mulligan_;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (contains(offset_rect_y(sbx_goldfish_btn_base, mid_eh), ptr.pos))
		{
			this->sandbox_goldfish_ai_ = !this->sandbox_goldfish_ai_;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (contains(offset_rect_y(sbx_starter_btn_base, mid_eh), ptr.pos))
		{
			this->sandbox_starting_player_ = 1 - this->sandbox_starting_player_;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		for (std::size_t i = 0; i < k_sandbox_preset_labels.size(); ++i)
		{
			if (contains(sbx_preset_chip_rect(i, mid_eh), ptr.pos))
			{
				this->apply_sandbox_preset(static_cast<int>(i));
				return;
			}
		}
	}

	void SkirmishState::update(float dt)
	{
		this->session_->poll_audio(dt);
		const std::uint64_t reload_gen = this->session_->reload_generation();
		const bool cur_large_text = large_text_mode();
		if (reload_gen != this->last_reload_gen_ || cur_large_text != this->last_large_text_mode_)
		{
			const bool pack_reloaded = (reload_gen != this->last_reload_gen_);
			this->last_reload_gen_ = reload_gen;
			this->last_large_text_mode_ = cur_large_text;
			this->refresh_view();
			if (pack_reloaded)
			{
				const auto& save = this->session_->save;
				if (this->player_slot_ >= save.custom_decks.size())
				{
					this->player_slot_ = (!save.custom_decks.empty() && save.active_deck_slot >= 0 &&
						static_cast<std::size_t>(save.active_deck_slot) < save.custom_decks.size())
						? static_cast<std::size_t>(save.active_deck_slot)
						: 0;
				}
				this->reset_session_deck_from_slot();
				this->rebuild_opponents();
				if (this->sb_selected_main_id_.has_value() &&
					world::find_card(this->session_->pack, *this->sb_selected_main_id_) == nullptr)
				{
					this->sb_selected_main_id_.reset();
				}
				if (this->sb_selected_side_id_.has_value() &&
					world::find_card(this->session_->pack, *this->sb_selected_side_id_) == nullptr)
				{
					this->sb_selected_side_id_.reset();
				}
				if (this->sb_modal_open_ && this->session_sideboard_entries_.empty())
				{
					this->sb_modal_open_ = false;
				}
				if (this->custom_deck_index_ >= this->custom_deck_opponents_.size())
				{
					this->custom_deck_index_ = 0;
				}
				if (this->npc_index_ >= this->npc_opponents_.size())
				{
					this->npc_index_ = 0;
				}
				if (this->seat0_npc_index_ >= this->npc_opponents_.size())
				{
					this->seat0_npc_index_ = 0;
				}
				const int mod_stops = static_cast<int>(world::all_modifier_flags().size()) + 1;
				if (this->focus_row_ == 6)
				{
					this->focus_col_ = std::clamp(this->focus_col_, 0, std::max(0, mod_stops - 1));
				}
			}
			this->refresh_validation();
		}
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
		const float eh = std::max(0.0f, this->view_height_ - logical_height);

		if (this->sandbox_modal_open_)
		{
			this->update_sandbox_modal(ptr, ui);
			return;
		}
		if (this->sb_modal_open_)
		{
			this->update_sideboard_modal(ptr, ui);
			return;
		}

		if (ui.is_pressed(UiNavAction::alt_x) &&
			this->seat0_category_ == Seat0Category::custom_deck &&
			this->active_deck_sideboard_count_ > 0)
		{
			this->open_sideboard_modal();
			return;
		}
		if (ui.is_pressed(UiNavAction::alt_y))
		{
			this->open_sandbox_modal();
			return;
		}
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
		bool focus_changed = false;
		if (ui.is_pressed(UiNavAction::up))
		{
			this->focus_row_ = wrap_index(this->focus_row_, -1, 9);
			this->focus_col_ = 0;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			focus_changed = true;
		}
		else if (ui.is_pressed(UiNavAction::down))
		{
			this->focus_row_ = wrap_index(this->focus_row_, 1, 9);
			this->focus_col_ = 0;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			focus_changed = true;
		}
		const int lr_delta = (ui.is_pressed(UiNavAction::right) ? 1 : 0) -
			(ui.is_pressed(UiNavAction::left) ? 1 : 0);
		if (lr_delta != 0)
		{
			switch (this->focus_row_)
			{
			case 0:
				this->focus_col_ = wrap_index(this->focus_col_, lr_delta, 4);
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				focus_changed = true;
				break;
			case 1:
				this->cycle_seat0(lr_delta);
				focus_changed = true;
				break;
			case 2:
				this->cycle_ai_tier(this->seat0_ai_tier_, lr_delta);
				focus_changed = true;
				break;
			case 3:
			{
				const int next_cat = wrap_index(static_cast<int>(this->opponent_category_), lr_delta, 3);
				this->opponent_category_ = static_cast<OpponentCategory>(next_cat);
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->refresh_validation();
				focus_changed = true;
				break;
			}
			case 4:
				this->cycle_opponent(lr_delta);
				focus_changed = true;
				break;
			case 5:
				this->cycle_ai_tier(this->ai_tier_, lr_delta);
				focus_changed = true;
				break;
			case 6:
			{
				const int mod_stops = static_cast<int>(world::all_modifier_flags().size()) + 1;
				this->focus_col_ = wrap_index(this->focus_col_, lr_delta, mod_stops);
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				focus_changed = true;
				break;
			}
			case 7:
				// Open SANDBOX LAB only via confirm / alt_y so Left/Right never
				// opens the modal mid-update.
				break;
			case 8:
				this->focus_col_ = wrap_index(this->focus_col_, lr_delta, 2);
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				focus_changed = true;
				break;
			default:
				break;
			}
		}
		if (ui.is_pressed(UiNavAction::tab_prev))
		{
			this->cycle_ai_tier(this->ai_tier_, -1);
			this->session_->announce_accessibility(
				std::string("Seat 1 AI: ") +
					(this->ai_tier_ == rules::AiDifficulty::rookie ? "Rookie" :
						(this->ai_tier_ == rules::AiDifficulty::veteran ? "Veteran" : "Master")),
				false);
			focus_changed = false;
		}
		else if (ui.is_pressed(UiNavAction::tab_next))
		{
			this->cycle_ai_tier(this->ai_tier_, 1);
			this->session_->announce_accessibility(
				std::string("Seat 1 AI: ") +
					(this->ai_tier_ == rules::AiDifficulty::rookie ? "Rookie" :
						(this->ai_tier_ == rules::AiDifficulty::veteran ? "Veteran" : "Master")),
				false);
			focus_changed = false;
		}
		if (focus_changed)
		{
			this->announce_focus(false);
		}
		if (ui.is_pressed(UiNavAction::confirm))
		{
			switch (this->focus_row_)
			{
			case 0:
				if (this->focus_col_ == 0) this->playtest_mode_ = PlaytestMode::solo;
				else if (this->focus_col_ == 1) this->playtest_mode_ = PlaytestMode::spectate;
				else if (this->focus_col_ == 2) this->toggle_seed_lock();
				else this->reroll_locked_seed();
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->announce_focus(false);
				break;
			case 1:
				this->seat0_category_ = (this->seat0_category_ == Seat0Category::custom_deck)
					? Seat0Category::npc
					: Seat0Category::custom_deck;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->refresh_validation();
				this->announce_focus(false);
				break;
			case 2:
				this->cycle_ai_tier(this->seat0_ai_tier_, 1);
				this->announce_focus(false);
				break;
			case 3:
			{
				const int next_cat = wrap_index(static_cast<int>(this->opponent_category_), 1, 3);
				this->opponent_category_ = static_cast<OpponentCategory>(next_cat);
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->refresh_validation();
				this->announce_focus(false);
				break;
			}
			case 4:
				this->cycle_opponent(1);
				this->announce_focus(false);
				break;
			case 5:
				this->cycle_ai_tier(this->ai_tier_, 1);
				this->announce_focus(false);
				break;
			case 6:
			{
				const auto& flags = world::all_modifier_flags();
				if (this->focus_col_ >= static_cast<int>(flags.size()) || flags.empty())
				{
					if (this->modifiers_.empty())
					{
						this->session_->audio.play_sfx(SfxId::ui_back);
						this->session_->announce_accessibility("No active modifiers", false);
					}
					else
					{
						this->clear_modifiers();
						this->session_->announce_accessibility("Modifiers cleared", false);
					}
				}
				else
				{
					const std::size_t idx = static_cast<std::size_t>(
						std::clamp(this->focus_col_, 0, static_cast<int>(flags.size()) - 1));
					if (flags[idx].flag.has_value())
					{
						this->toggle_modifier_flag(*flags[idx].flag);
					}
					this->announce_focus(false);
				}
				break;
			}
			case 7:
				this->open_sandbox_modal();
				break;
			case 8:
				if (this->focus_col_ == 1)
				{
					this->session_->stop_rumble();
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->context()->pop();
				}
				else
				{
					this->launch_skirmish();
				}
				break;
			default:
				break;
			}
			return;
		}

		const bool tap_rel = ptr.tap_released ||
			(this->session_->save.tap_only_mode && ptr.drag_released);
		if (!tap_rel)
		{
			return;
		}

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

		// Mode & Seed bar
		if (contains(mode_solo_btn, ptr.pos))
		{
			this->playtest_mode_ = PlaytestMode::solo;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (contains(mode_spec_btn, ptr.pos))
		{
			this->playtest_mode_ = PlaytestMode::spectate;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (contains(seed_toggle_btn, ptr.pos))
		{
			this->toggle_seed_lock();
			return;
		}
		if (contains(seed_reroll_btn, ptr.pos))
		{
			this->reroll_locked_seed();
			return;
		}

		// Seat 0 controls
		if (contains(s0_cat_deck_btn, ptr.pos))
		{
			if (this->seat0_category_ != Seat0Category::custom_deck)
			{
				this->seat0_category_ = Seat0Category::custom_deck;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->refresh_validation();
			}
			return;
		}
		if (contains(s0_cat_npc_btn, ptr.pos))
		{
			if (this->seat0_category_ != Seat0Category::npc)
			{
				this->seat0_category_ = Seat0Category::npc;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->refresh_validation();
			}
			return;
		}
		if (this->seat0_category_ == Seat0Category::custom_deck &&
			this->active_deck_sideboard_count_ > 0 &&
			contains(s0_side_btn, ptr.pos))
		{
			this->open_sideboard_modal();
			return;
		}
		if (contains(s0_ai_rok_btn, ptr.pos))
		{
			this->seat0_ai_tier_ = rules::AiDifficulty::rookie;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (contains(s0_ai_vet_btn, ptr.pos))
		{
			this->seat0_ai_tier_ = rules::AiDifficulty::veteran;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (contains(s0_ai_mst_btn, ptr.pos))
		{
			this->seat0_ai_tier_ = rules::AiDifficulty::master;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (contains(s0_prev_btn, ptr.pos))
		{
			this->cycle_seat0(-1);
			return;
		}
		if (contains(s0_next_btn, ptr.pos) || contains(s0_card_rect, ptr.pos))
		{
			this->cycle_seat0(1);
			return;
		}

		// Seat 1 controls
		if (contains(s1_cat_mir_btn, ptr.pos))
		{
			if (this->opponent_category_ != OpponentCategory::mirror)
			{
				this->opponent_category_ = OpponentCategory::mirror;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->refresh_validation();
			}
			return;
		}
		if (contains(s1_cat_deck_btn, ptr.pos))
		{
			if (this->opponent_category_ != OpponentCategory::custom_deck)
			{
				this->opponent_category_ = OpponentCategory::custom_deck;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->refresh_validation();
			}
			return;
		}
		if (contains(s1_cat_npc_btn, ptr.pos))
		{
			if (this->opponent_category_ != OpponentCategory::npc)
			{
				this->opponent_category_ = OpponentCategory::npc;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->refresh_validation();
			}
			return;
		}
		if (contains(s1_ai_rok_btn, ptr.pos))
		{
			this->ai_tier_ = rules::AiDifficulty::rookie;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (contains(s1_ai_vet_btn, ptr.pos))
		{
			this->ai_tier_ = rules::AiDifficulty::veteran;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (contains(s1_ai_mst_btn, ptr.pos))
		{
			this->ai_tier_ = rules::AiDifficulty::master;
			this->session_->audio.play_sfx(SfxId::ui_tap);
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

		// Modifier chips
		if (contains(mod_clear_btn, ptr.pos))
		{
			this->clear_modifiers();
			return;
		}
		const auto& all_flags = world::all_modifier_flags();
		for (std::size_t i = 0; i < all_flags.size(); ++i)
		{
			if (all_flags[i].flag.has_value() && contains(mod_flag_chip_rect(i), ptr.pos))
			{
				this->toggle_modifier_flag(*all_flags[i].flag);
				return;
			}
		}

		// Sandbox drawer toggle
		if (contains(sandbox_open_btn, ptr.pos) || contains(sandbox_summary_box, ptr.pos))
		{
			this->open_sandbox_modal();
			return;
		}
	}

	void SkirmishState::draw_sandbox_modal(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours pal = this->session_->effective_palette();
		const labrador::FontHandle mono = this->session_->mono_font;
		const labrador::FontHandle small = this->session_->small_font;
		const labrador::FontHandle eff_small = route_accessible_font(small);
		const float focus_pulse = this->session_->save.reduce_motion ? 0.0f : this->anim_time_;
		const float mid_eh = std::floor(std::max(0.0f, this->view_height_ - logical_height) * 0.5f);
		const labrador::RectangleF panel = offset_rect_y(sbx_modal_panel_base, mid_eh);

		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
			labrador::Colour::black.premultiplied(0.78f));
		draw_panel(list, panel, pal.accent, pal.panel, 2.0f);
		draw_centered_text(list, resources, mono,
			labrador::RectangleF(panel.x + 8.0f, panel.y + 8.0f, panel.width - 16.0f, 18.0f),
			"SANDBOX PRESETS", pal.accent);

		// Starting life chips
		draw_ui_text(list, eff_small, "STARTING LIFE" + std::string(
			this->modifiers_.has(rules::ModifierFlag::fast_start) && this->sandbox_life_ == 20
				? " (FAST->15)" : ""),
			labrador::Vector2F(18.0f, 68.0f + mid_eh), pal.text_muted);
		for (std::size_t i = 0; i < k_life_presets.size(); ++i)
		{
			const bool active = (this->sandbox_life_ == k_life_presets[i]);
			draw_button(list, resources, small, sbx_life_chip_rect(i, mid_eh),
				std::to_string(k_life_presets[i]), pal, true, active, active);
		}

		// Opening hand chips 0..7
		draw_ui_text(list, eff_small, "OPENING HAND SIZE (0..7)",
			labrador::Vector2F(18.0f, 118.0f + mid_eh), pal.text_muted);
		for (std::size_t i = 0; i < 8u; ++i)
		{
			const bool active = (this->sandbox_hand_size_ == static_cast<int>(i));
			draw_button(list, resources, small, sbx_hand_chip_rect(i, mid_eh),
				std::to_string(i), pal, true, active, active);
		}

		// Starting lands S0 / S1
		draw_ui_text(list, eff_small, "STARTING LANDS (SEAT 0)",
			labrador::Vector2F(18.0f, 186.0f + mid_eh), pal.text);
		draw_button(list, resources, mono, offset_rect_y(sbx_lands0_minus_base, mid_eh), "-", pal, this->sandbox_lands_0_ > 0);
		draw_panel(list, offset_rect_y(sbx_lands0_val_base, mid_eh), pal.border, pal.panel_alt, 1.0f);
		draw_centered_text(list, resources, mono, offset_rect_y(sbx_lands0_val_base, mid_eh),
			std::to_string(this->sandbox_lands_0_), pal.accent);
		draw_button(list, resources, mono, offset_rect_y(sbx_lands0_plus_base, mid_eh), "+", pal, this->sandbox_lands_0_ < 5);

		draw_ui_text(list, eff_small, "STARTING LANDS (SEAT 1)",
			labrador::Vector2F(18.0f, 220.0f + mid_eh), pal.text);
		draw_button(list, resources, mono, offset_rect_y(sbx_lands1_minus_base, mid_eh), "-", pal, this->sandbox_lands_1_ > 0);
		draw_panel(list, offset_rect_y(sbx_lands1_val_base, mid_eh), pal.border, pal.panel_alt, 1.0f);
		draw_centered_text(list, resources, mono, offset_rect_y(sbx_lands1_val_base, mid_eh),
			std::to_string(this->sandbox_lands_1_), pal.accent);
		draw_button(list, resources, mono, offset_rect_y(sbx_lands1_plus_base, mid_eh), "+", pal, this->sandbox_lands_1_ < 5);

		// Flags row: Skip Mull, Goldfish AI, Starting Player
		draw_button(list, resources, small, offset_rect_y(sbx_skip_mull_btn_base, mid_eh),
			this->sandbox_skip_mulligan_ ? "MULL: SKIP" : "MULL: ON", pal, true,
			!this->sandbox_skip_mulligan_, false);
		draw_button(list, resources, small, offset_rect_y(sbx_goldfish_btn_base, mid_eh),
			this->sandbox_goldfish_ai_ ? "GF: ON" : "GF: OFF", pal, true,
			this->sandbox_goldfish_ai_, this->sandbox_goldfish_ai_);
		draw_button(list, resources, small, offset_rect_y(sbx_starter_btn_base, mid_eh),
			this->sandbox_starting_player_ == 0 ? "FIRST: S0" : "FIRST: S1", pal, true,
			this->sandbox_starting_player_ == 1, false);

		// Quick presets
		draw_ui_text(list, eff_small, "QUICK PRESETS",
			labrador::Vector2F(18.0f, 306.0f + mid_eh), pal.text_muted);
		for (std::size_t i = 0; i < k_sandbox_preset_labels.size(); ++i)
		{
			draw_button(list, resources, small, sbx_preset_chip_rect(i, mid_eh),
				k_sandbox_preset_labels[i], pal, true, false, false);
		}

		// Summary preview line
		const labrador::RectangleF preview_box(18.0f, 366.0f + mid_eh, 252.0f, 44.0f);
		draw_panel(list, preview_box, pal.border, pal.panel_alt, 1.0f);
		draw_centered_text(list, resources, eff_small,
			labrador::RectangleF(preview_box.x + 6.0f, preview_box.y + 6.0f, preview_box.width - 12.0f, 14.0f),
			"ACTIVE: " + this->format_sandbox_summary(), pal.accent);
		draw_centered_text(list, resources, eff_small,
			labrador::RectangleF(preview_box.x + 6.0f, preview_box.y + 23.0f, preview_box.width - 12.0f, 14.0f),
			this->sandbox_goldfish_ai_ ? "Goldfish: S1 skips combat & passes" : "Normal S1 AI decisions",
			pal.text_muted);

		draw_button(list, resources, mono, offset_rect_y(sbx_reset_btn_base, mid_eh), "RESET", pal);
		draw_button(list, resources, mono, offset_rect_y(sbx_done_btn_base, mid_eh), "DONE", pal, true, false, true);

		if (this->session_->last_ui_input().show_focus_ring())
		{
			labrador::RectangleF target = offset_rect_y(sbx_done_btn_base, mid_eh);
			switch (this->sbx_focus_row_)
			{
			case 0: target = sbx_life_chip_rect(static_cast<std::size_t>(std::clamp(this->sbx_focus_col_, 0, 4)), mid_eh); break;
			case 1: target = sbx_hand_chip_rect(static_cast<std::size_t>(std::clamp(this->sandbox_hand_size_, 0, 7)), mid_eh); break;
			case 2: target = offset_rect_y(sbx_lands0_val_base, mid_eh); break;
			case 3: target = offset_rect_y(sbx_lands1_val_base, mid_eh); break;
			case 4:
				if (this->sbx_focus_col_ == 0) target = offset_rect_y(sbx_skip_mull_btn_base, mid_eh);
				else if (this->sbx_focus_col_ == 1) target = offset_rect_y(sbx_goldfish_btn_base, mid_eh);
				else target = offset_rect_y(sbx_starter_btn_base, mid_eh);
				break;
			case 5: target = sbx_preset_chip_rect(static_cast<std::size_t>(std::clamp(this->sbx_focus_col_, 0, 3)), mid_eh); break;
			case 6: target = offset_rect_y(this->sbx_focus_col_ == 0 ? sbx_reset_btn_base : sbx_done_btn_base, mid_eh); break;
			default: break;
			}
			draw_focus_ring(list, target, pal, focus_pulse);
		}
	}

	void SkirmishState::draw_sideboard_modal(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours pal = this->session_->effective_palette();
		const labrador::FontHandle mono = this->session_->mono_font;
		const labrador::FontHandle small = this->session_->small_font;
		const labrador::FontHandle eff_small = route_accessible_font(small);
		const float cam_scale = this->camera_.scale;
		const float focus_pulse = this->session_->save.reduce_motion ? 0.0f : this->anim_time_;
		const float mid_eh = std::floor(std::max(0.0f, this->view_height_ - logical_height) * 0.5f);
		const labrador::RectangleF panel = offset_rect_y(sb_modal_panel_base, mid_eh);

		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
			labrador::Colour::black.premultiplied(0.78f));
		draw_panel(list, panel, pal.accent, pal.panel, 2.0f);
		draw_centered_text(list, resources, mono,
			labrador::RectangleF(panel.x + 8.0f, panel.y + 8.0f, panel.width - 16.0f, 18.0f),
			"SIDEBOARD SWAP (TEMP)", pal.accent);
		draw_centered_text(list, resources, eff_small,
			labrador::RectangleF(panel.x + 8.0f, panel.y + 27.0f, panel.width - 16.0f, 14.0f),
			"1-for-1 | Saved deck unchanged", pal.text_muted);

		draw_centered_text(list, resources, eff_small,
			labrador::RectangleF(16.0f, 76.0f + mid_eh, 120.0f, 16.0f),
			"MAIN (OUT)", pal.text);
		draw_centered_text(list, resources, eff_small,
			labrador::RectangleF(152.0f, 76.0f + mid_eh, 120.0f, 16.0f),
			"SIDE (IN)", pal.accent);

		const std::size_t main_pages = std::max<std::size_t>(
			1u, (this->session_main_entries_.size() + sb_rows_per_page - 1u) / sb_rows_per_page);
		const std::size_t side_pages = std::max<std::size_t>(
			1u, (this->session_sideboard_entries_.size() + sb_rows_per_page - 1u) / sb_rows_per_page);
		const std::size_t main_start = this->sb_main_page_ * sb_rows_per_page;
		const std::size_t side_start = this->sb_side_page_ * sb_rows_per_page;
		const std::size_t main_vis = (this->session_main_entries_.size() > main_start)
			? std::min(sb_rows_per_page, this->session_main_entries_.size() - main_start)
			: 0u;
		const std::size_t side_vis = (this->session_sideboard_entries_.size() > side_start)
			? std::min(sb_rows_per_page, this->session_sideboard_entries_.size() - side_start)
			: 0u;

		for (std::size_t r = 0; r < main_vis; ++r)
		{
			const world::DeckEntry& entry = this->session_main_entries_[main_start + r];
			const rules::CardDef* def = world::find_card(this->session_->pack, entry.card_id);
			const std::string name = def != nullptr ? def->name : entry.card_id;
			const bool selected = this->sb_selected_main_id_.has_value() &&
				*this->sb_selected_main_id_ == entry.card_id;
			const labrador::RectangleF rect = sb_row_rect(0, r, mid_eh);
			draw_panel(list, rect, selected ? pal.danger : pal.border,
				selected ? pal.panel_alt : pal.bg, selected ? 2.0f : 1.0f);
			draw_ui_text(list, eff_small,
				truncate_text(resources, eff_small, name, rect.width - 10.0f, cam_scale),
				labrador::Vector2F(rect.x + 5.0f, rect.y + 5.0f),
				selected ? pal.danger : pal.text);
			draw_ui_text(list, eff_small, "x" + std::to_string(entry.count),
				labrador::Vector2F(rect.x + 5.0f, rect.y + 22.0f),
				pal.text_muted);
		}
		for (std::size_t r = 0; r < side_vis; ++r)
		{
			const world::DeckEntry& entry = this->session_sideboard_entries_[side_start + r];
			const rules::CardDef* def = world::find_card(this->session_->pack, entry.card_id);
			const std::string name = def != nullptr ? def->name : entry.card_id;
			const bool selected = this->sb_selected_side_id_.has_value() &&
				*this->sb_selected_side_id_ == entry.card_id;
			const labrador::RectangleF rect = sb_row_rect(1, r, mid_eh);
			draw_panel(list, rect, selected ? pal.success : pal.border,
				selected ? pal.panel_alt : pal.bg, selected ? 2.0f : 1.0f);
			draw_ui_text(list, eff_small,
				truncate_text(resources, eff_small, name, rect.width - 10.0f, cam_scale),
				labrador::Vector2F(rect.x + 5.0f, rect.y + 5.0f),
				selected ? pal.success : pal.text);
			draw_ui_text(list, eff_small, "x" + std::to_string(entry.count),
				labrador::Vector2F(rect.x + 5.0f, rect.y + 22.0f),
				pal.accent);
		}

		draw_button(list, resources, small, offset_rect_y(sb_main_prev_base, mid_eh), "<", pal, main_pages > 1u);
		draw_centered_text(list, resources, eff_small,
			labrador::RectangleF(56.0f, 376.0f + mid_eh, 40.0f, 22.0f),
			std::to_string(this->sb_main_page_ + 1u) + "/" + std::to_string(main_pages), pal.text_muted);
		draw_button(list, resources, small, offset_rect_y(sb_main_next_base, mid_eh), ">", pal, main_pages > 1u);

		draw_button(list, resources, small, offset_rect_y(sb_side_prev_base, mid_eh), "<", pal, side_pages > 1u);
		draw_centered_text(list, resources, eff_small,
			labrador::RectangleF(192.0f, 376.0f + mid_eh, 40.0f, 22.0f),
			std::to_string(this->sb_side_page_ + 1u) + "/" + std::to_string(side_pages), pal.text_muted);
		draw_button(list, resources, small, offset_rect_y(sb_side_next_base, mid_eh), ">", pal, side_pages > 1u);

		const bool can_swap = this->sb_selected_main_id_.has_value() && this->sb_selected_side_id_.has_value();
		draw_button(list, resources, small, offset_rect_y(sb_swap_btn_base, mid_eh), "SWAP 1-1", pal,
			can_swap, false, can_swap);
		draw_button(list, resources, small, offset_rect_y(sb_reset_btn_base, mid_eh), "RESET", pal,
			this->session_swaps_made_ > 0);
		draw_button(list, resources, mono, offset_rect_y(sb_done_btn_base, mid_eh), "DONE", pal, true, false, true);

		draw_centered_text(list, resources, eff_small,
			labrador::RectangleF(panel.x + 8.0f, 452.0f + mid_eh, panel.width - 16.0f, 18.0f),
			"Temp swaps: " + std::to_string(this->session_swaps_made_),
			this->session_swaps_made_ > 0 ? pal.accent : pal.text_muted);

		if (this->session_->last_ui_input().show_focus_ring())
		{
			labrador::RectangleF target = offset_rect_y(sb_done_btn_base, mid_eh);
			if (this->sb_focus_col_ == 0 && main_vis > 0)
			{
				target = sb_row_rect(0, std::min(this->sb_main_cursor_, main_vis - 1u), mid_eh);
			}
			else if (this->sb_focus_col_ == 1 && side_vis > 0)
			{
				target = sb_row_rect(1, std::min(this->sb_side_cursor_, side_vis - 1u), mid_eh);
			}
			else if (this->sb_btn_focus_ == 0)
			{
				target = offset_rect_y(sb_swap_btn_base, mid_eh);
			}
			else if (this->sb_btn_focus_ == 1)
			{
				target = offset_rect_y(sb_reset_btn_base, mid_eh);
			}
			draw_focus_ring(list, target, pal, focus_pulse);
		}
	}

	void SkirmishState::on_window_size_changed(int width, int height)
	{
		if (this->session_ != nullptr)
		{
			this->session_->on_window_size_changed(width, height);
		}
		this->refresh_view();
		if (std::abs(this->camera_.scale - this->last_camera_scale_) > 0.001f)
		{
			this->refresh_validation();
		}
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
		const PaletteColours pal = this->session_->effective_palette();
		const labrador::FontHandle title_font = this->session_->title_font;
		const labrador::FontHandle mono_font = this->session_->mono_font;
		const labrador::FontHandle small_font = this->session_->small_font;
		const labrador::FontHandle eff_small = route_accessible_font(small_font);
		const float cam_scale = this->camera_.scale;
		const float focus_pulse = this->session_->save.reduce_motion ? 0.0f : this->anim_time_;
		const float eh = std::max(0.0f, this->view_height_ - logical_height);

		list.set_viewport(this->viewport_);
		list.set_camera(this->camera_);
		list.set_filter(labrador::TextureFilter::point);
		list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_), pal.bg);

		// Header
		draw_panel(list, header_panel, pal.accent, pal.panel, 2.0f);
		draw_foil_shimmer(list, header_panel, this->anim_time_, this->session_->save.reduce_motion);
		draw_ui_text(list, title_font, "PLAYTEST LAB",
			labrador::Vector2F(16.0f, 12.0f), pal.accent);
		const std::string played_txt = "PLAYED: " + std::to_string(this->session_->save.skirmishes_played);
		const float pw = measure_ui_text(resources, eff_small, played_txt, cam_scale).x;
		draw_ui_text(list, eff_small, played_txt,
			labrador::Vector2F(std::floor(header_panel.x + header_panel.width - pw - 8.0f), 16.0f),
			pal.text_muted);

		// Mode & Seed bar
		draw_button(list, resources, small_font, mode_solo_btn, "SOLO", pal,
			true, this->playtest_mode_ == PlaytestMode::solo, this->playtest_mode_ == PlaytestMode::solo);
		draw_button(list, resources, small_font, mode_spec_btn, "SPECTATE", pal,
			true, this->playtest_mode_ == PlaytestMode::spectate, false);
		draw_button(list, resources, small_font, seed_toggle_btn,
			this->seed_locked_ ? format_seed_short(this->locked_seed_) : "SEED: AUTO",
			pal, true, this->seed_locked_, false);
		draw_button(list, resources, small_font, seed_reroll_btn, "RND", pal);

		// Seat 0 panel
		const bool s0_custom = (this->seat0_category_ == Seat0Category::custom_deck);
		const std::size_t slot_count = std::min(
			this->session_->save.custom_decks.size(), world::max_custom_deck_slots);
		const bool can_cycle_s0 = s0_custom ? (slot_count > 1) : (this->npc_opponents_.size() > 1);
		const bool s0_spec = (this->playtest_mode_ == PlaytestMode::spectate);

		draw_panel(list, seat0_panel, s0_spec ? pal.accent : pal.border, pal.panel, 1.5f);
		draw_ui_text(list, eff_small, "S0", labrador::Vector2F(14.0f, 75.0f), pal.accent);
		draw_button(list, resources, small_font, s0_cat_deck_btn, "DECK", pal, true, s0_custom, false);
		draw_button(list, resources, small_font, s0_cat_npc_btn, "NPC", pal, true, !s0_custom, false);
		const bool show_sb_btn = s0_custom && (this->active_deck_sideboard_count_ > 0);
		draw_button(list, resources, small_font, s0_side_btn,
			this->session_swaps_made_ > 0 ? ("SB*" + std::to_string(this->session_swaps_made_)) : "SIDE",
			pal, show_sb_btn, this->session_swaps_made_ > 0, this->session_swaps_made_ > 0);
		draw_button(list, resources, small_font, s0_ai_rok_btn, "ROK", pal, true,
			this->seat0_ai_tier_ == rules::AiDifficulty::rookie, false);
		draw_button(list, resources, small_font, s0_ai_vet_btn, "VET", pal, true,
			this->seat0_ai_tier_ == rules::AiDifficulty::veteran, false);
		draw_button(list, resources, small_font, s0_ai_mst_btn, "MST", pal, true,
			this->seat0_ai_tier_ == rules::AiDifficulty::master, false);

		draw_button(list, resources, mono_font, s0_prev_btn, "<", pal, can_cycle_s0);
		draw_panel(list, s0_card_rect, this->legality_is_error_ ? pal.danger : pal.success, pal.panel_alt, 1.5f);
		if (s0_custom)
		{
			const std::string slot_prefix = slot_count > 0
				? ("[" + std::to_string(this->player_slot_ + 1) + "/" + std::to_string(slot_count) + "] ")
				: "";
			const std::string s0_title = slot_prefix + this->active_deck_name_;
			const std::string s0_meta = std::to_string(this->active_deck_card_count_) + " cards" +
				(this->active_deck_sideboard_count_ > 0 ? (" | SB:" + std::to_string(this->active_deck_sideboard_count_)) : "") +
				(s0_spec ? " | AI" : " | YOU");
			draw_ui_text(list, mono_font,
				truncate_text(resources, mono_font, s0_title, s0_card_rect.width - 12.0f, cam_scale),
				labrador::Vector2F(s0_card_rect.x + 6.0f, s0_card_rect.y + 4.0f), pal.text);
			draw_ui_text(list, eff_small,
				truncate_text(resources, eff_small, s0_meta, s0_card_rect.width - 12.0f, cam_scale),
				labrador::Vector2F(s0_card_rect.x + 6.0f, s0_card_rect.y + 23.0f),
				s0_spec ? pal.accent : pal.text_muted);
		}
		else if (!this->npc_opponents_.empty() && this->seat0_npc_index_ < this->npc_opponents_.size())
		{
			const NpcOpponentEntry& entry = this->npc_opponents_[this->seat0_npc_index_];
			draw_ui_text(list, mono_font,
				truncate_text(resources, mono_font, entry.npc.name, s0_card_rect.width - 12.0f, cam_scale),
				labrador::Vector2F(s0_card_rect.x + 6.0f, s0_card_rect.y + 4.0f), pal.text);
			const std::string meta = entry.club_name + " (" +
				std::to_string(this->seat0_npc_index_ + 1) + "/" +
				std::to_string(this->npc_opponents_.size()) + ")" +
				(s0_spec ? " | AI" : " | YOU");
			draw_ui_text(list, eff_small,
				truncate_text(resources, eff_small, meta, s0_card_rect.width - 12.0f, cam_scale),
				labrador::Vector2F(s0_card_rect.x + 6.0f, s0_card_rect.y + 23.0f), pal.accent);
		}
		else
		{
			draw_centered_text(list, resources, eff_small, s0_card_rect, "No unlocked NPCs", pal.danger);
		}
		draw_button(list, resources, mono_font, s0_next_btn, ">", pal, can_cycle_s0);

		// Seat 1 panel
		draw_panel(list, seat1_panel, pal.border, pal.panel, 1.5f);
		draw_ui_text(list, eff_small, "S1", labrador::Vector2F(14.0f, 151.0f), pal.accent);
		draw_button(list, resources, small_font, s1_cat_mir_btn, "MIR", pal,
			true, this->opponent_category_ == OpponentCategory::mirror, false);
		draw_button(list, resources, small_font, s1_cat_deck_btn, "DECK", pal,
			true, this->opponent_category_ == OpponentCategory::custom_deck, false);
		draw_button(list, resources, small_font, s1_cat_npc_btn, "NPC", pal,
			true, this->opponent_category_ == OpponentCategory::npc, false);
		draw_button(list, resources, small_font, s1_ai_rok_btn, "ROK", pal, true,
			this->ai_tier_ == rules::AiDifficulty::rookie, false);
		draw_button(list, resources, small_font, s1_ai_vet_btn, "VET", pal, true,
			this->ai_tier_ == rules::AiDifficulty::veteran, false);
		draw_button(list, resources, small_font, s1_ai_mst_btn, "MST", pal, true,
			this->ai_tier_ == rules::AiDifficulty::master, false);

		bool can_cycle_opp = false;
		std::string opp_portrait;
		std::string opp_name = "None";
		std::string opp_meta;
		labrador::Colour opp_border = pal.border;
		bool opp_is_error = false;

		if (this->opponent_category_ == OpponentCategory::mirror)
		{
			opp_name = this->sandbox_goldfish_ai_ ? "Goldfish Mirror" : "Mirror Match";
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
				opp_meta = "Slot " + std::to_string(entry.slot_index + 1) + " - " +
					std::to_string(entry.card_count) + " cards" +
					(entry.valid ? "" : " INVALID");
				opp_is_error = !entry.valid;
				opp_border = entry.valid ? pal.accent : pal.danger;
			}
			else
			{
				opp_name = "No Slots";
				opp_meta = "Create a deck in DECK PC";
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
				opp_meta = entry.club_name + " (" +
					std::to_string(this->npc_index_ + 1) + "/" +
					std::to_string(this->npc_opponents_.size()) + ")";
				opp_border = pal.accent;
			}
			else
			{
				opp_name = "Locked";
				opp_meta = "Unlock NPCs in Clubs";
				opp_is_error = true;
				opp_border = pal.danger;
			}
		}

		draw_button(list, resources, mono_font, opp_prev_btn, "<", pal, can_cycle_opp);
		draw_panel(list, opp_card_rect, opp_border, pal.panel_alt, 1.5f);
		draw_portrait_box(list, resources, eff_small, &this->session_->assets,
			opp_portrait, opp_name,
			labrador::RectangleF(opp_card_rect.x + 5.0f, opp_card_rect.y + 5.0f, 36.0f, 36.0f),
			pal, opp_border);
		draw_ui_text(list, mono_font,
			truncate_text(resources, mono_font, opp_name, 148.0f, cam_scale),
			labrador::Vector2F(opp_card_rect.x + 46.0f, opp_card_rect.y + 6.0f),
			pal.text);
		draw_ui_text(list, eff_small,
			truncate_text(resources, eff_small, opp_meta, 148.0f, cam_scale),
			labrador::Vector2F(opp_card_rect.x + 46.0f, opp_card_rect.y + 26.0f),
			opp_is_error ? pal.danger : (this->sandbox_goldfish_ai_ ? pal.success : pal.accent));
		draw_button(list, resources, mono_font, opp_next_btn, ">", pal, can_cycle_opp);

		// Combinable ModifierFlags panel
		const bool has_mods = !this->modifiers_.empty();
		draw_panel(list, mod_panel, has_mods ? pal.accent : pal.border, pal.panel, 1.5f);
		draw_ui_text(list, eff_small, "MODIFIERS:", labrador::Vector2F(14.0f, 231.0f), pal.text_muted);
		draw_ui_text(list, eff_small,
			truncate_text(resources, eff_small, world::format_modifiers_short(this->modifiers_), 154.0f, cam_scale),
			labrador::Vector2F(76.0f, 231.0f), has_mods ? pal.accent : pal.text_muted);
		draw_button(list, resources, small_font, mod_clear_btn, "CLR", pal, has_mods);

		const auto& all_flags = world::all_modifier_flags();
		for (std::size_t i = 0; i < all_flags.size(); ++i)
		{
			const world::ModifierInfo& info = all_flags[i];
			const bool active = info.flag.has_value() && this->modifiers_.has(*info.flag);
			draw_button(list, resources, small_font, mod_flag_chip_rect(i),
				truncate_text(resources, small_font, info.short_tag, 54.0f, cam_scale),
				pal, true, active, active);
		}
		draw_panel(list, mod_desc_box, pal.border, pal.panel_alt, 1.0f);
		draw_wrapped_lines(list, eff_small, this->wrapped_mod_desc_,
			mod_desc_box.x + 5.0f, mod_desc_box.y + 4.0f,
			eff_small != small_font ? 12.0f : 11.0f, 2, pal.text);

		// Sandbox preset drawer & legality panel
		const bool nonstandard_sandbox = this->is_nonstandard_sandbox();
		draw_panel(list, sandbox_panel,
			this->legality_is_error_ ? pal.danger : pal.success,
			pal.panel, 1.5f);
		draw_button(list, resources, small_font, sandbox_open_btn, "SANDBOX LAB", pal,
			true, this->sandbox_goldfish_ai_ || this->sandbox_lands_0_ > 0 || this->sandbox_lands_1_ > 0 ||
				this->sandbox_life_ != 20 || this->sandbox_hand_size_ != 7 || !this->sandbox_skip_mulligan_,
			false);
		draw_panel(list, sandbox_summary_box, pal.border, pal.panel_alt, 1.0f);
		draw_centered_text(list, resources, eff_small, sandbox_summary_box,
			truncate_text(resources, eff_small, this->format_sandbox_summary(), sandbox_summary_box.width - 6.0f, cam_scale),
			pal.accent);

		draw_wrapped_lines(list, eff_small, this->wrapped_legality_status_,
			sandbox_panel.x + 8.0f, sandbox_panel.y + 37.0f,
			eff_small != small_font ? 13.0f : 12.0f, 4,
			this->legality_is_error_ ? pal.danger : pal.success);
		const std::string foot_note = (this->playtest_mode_ == PlaytestMode::spectate)
			? "Spectate: AI vs AI (no rewards)"
			: (nonstandard_sandbox
				? (this->seat0_category_ == Seat0Category::npc
					? "Borrowed NPC: no rewards or stats"
					: "Sandbox/Goldfish: no rewards or stats")
				: (this->session_swaps_made_ > 0
					? ("Temp swaps: " + std::to_string(this->session_swaps_made_) + " (saved unchanged)")
					: "Practice mode: no rewards or progress"));
		draw_ui_text(list, eff_small,
			truncate_text(resources, eff_small, foot_note, sandbox_panel.width - 16.0f, cam_scale),
			labrador::Vector2F(sandbox_panel.x + 8.0f, sandbox_panel.y + 92.0f),
			(this->playtest_mode_ == PlaytestMode::spectate || nonstandard_sandbox) ? pal.accent :
				(this->session_swaps_made_ > 0 ? pal.accent : pal.text_muted));

		// Bottom bar
		draw_button(list, resources, mono_font, offset_rect_y(back_btn, eh), "BACK", pal);
		draw_button(list, resources, mono_font, offset_rect_y(start_btn, eh),
			this->playtest_mode_ == PlaytestMode::spectate ? "LAUNCH TEST" : "START SKIRMISH",
			pal, this->can_launch_, false, this->can_launch_);

		if (!this->sb_modal_open_ && !this->sandbox_modal_open_ &&
			this->session_->last_ui_input().show_focus_ring())
		{
			switch (this->focus_row_)
			{
			case 0:
			{
				const std::array<labrador::RectangleF, 4> row0 = {{
					mode_solo_btn, mode_spec_btn, seed_toggle_btn, seed_reroll_btn,
				}};
				draw_focus_ring(list, row0[static_cast<std::size_t>(std::clamp(this->focus_col_, 0, 3))], pal, focus_pulse);
				break;
			}
			case 1: draw_focus_ring(list, s0_card_rect, pal, focus_pulse); break;
			case 2: draw_focus_ring(list, labrador::RectangleF(158.0f, 68.0f, 116.0f, 22.0f), pal, focus_pulse); break;
			case 3: draw_focus_ring(list, labrador::RectangleF(28.0f, 144.0f, 128.0f, 22.0f), pal, focus_pulse); break;
			case 4: draw_focus_ring(list, opp_card_rect, pal, focus_pulse); break;
			case 5: draw_focus_ring(list, labrador::RectangleF(158.0f, 144.0f, 116.0f, 22.0f), pal, focus_pulse); break;
			case 6:
			{
				if (this->focus_col_ >= static_cast<int>(all_flags.size()) || all_flags.empty())
				{
					draw_focus_ring(list, mod_clear_btn, pal, focus_pulse);
				}
				else
				{
					const std::size_t idx = static_cast<std::size_t>(
						std::clamp(this->focus_col_, 0, static_cast<int>(all_flags.size()) - 1));
					draw_focus_ring(list, mod_flag_chip_rect(idx), pal, focus_pulse);
				}
				break;
			}
			case 7: draw_focus_ring(list, sandbox_open_btn, pal, focus_pulse); break;
			case 8:
				draw_focus_ring(list, offset_rect_y(this->focus_col_ == 1 ? back_btn : start_btn, eh), pal, focus_pulse);
				break;
			default:
				break;
			}
		}

		if (this->sandbox_modal_open_)
		{
			this->draw_sandbox_modal(list, resources);
		}
		else if (this->sb_modal_open_)
		{
			this->draw_sideboard_modal(list, resources);
		}

		if (this->toast_timer_ > 0.0f && !this->toast_text_.empty())
		{
			const labrador::RectangleF toast(14.0f, 34.0f, 260.0f, 24.0f);
			draw_panel(list, toast, pal.accent, pal.bg, 1.5f);
			draw_centered_text(list, resources, eff_small, toast,
				truncate_text(resources, eff_small, this->toast_text_, toast.width - 12.0f, cam_scale),
				pal.accent);
		}
	}
}
