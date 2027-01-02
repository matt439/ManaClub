#include "game/states/limited_state.h"
#include "rules/compact_sort.h"

#include "engine/core/state_context.h"
#include "engine/input/keyboard.h"
#include "engine/render/render_resources.h"
#include "game/card_renderer.h"
#include "game/platform_transfer.h"
#include "game/resume_io.h"
#include "game/states/booster_open_state.h"
#include "game/states/duel_state.h"
#include "world/club.h"
#include "world/deck_code.h"
#include "world/pack.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace manaclub::game
{
	namespace
	{
		constexpr std::size_t draft_cards_per_page = 6;
		constexpr std::size_t draft_cols = 2;
		constexpr std::size_t draft_rows = 3;
		constexpr std::size_t deck_rows_per_page = 6;
		constexpr int max_basic_land_copies = 99;

		// Launcher layout
		const labrador::RectangleF launcher_header(8.0f, 8.0f, 272.0f, 68.0f);
		const labrador::RectangleF launcher_cube_btn(166.0f, 80.0f, 112.0f, 24.0f);
		const labrador::RectangleF launcher_sealed_card(10.0f, 108.0f, 268.0f, 122.0f);
		const labrador::RectangleF launcher_sealed_cta(20.0f, 194.0f, 248.0f, 28.0f);
		const labrador::RectangleF launcher_draft_card(10.0f, 236.0f, 268.0f, 122.0f);
		const labrador::RectangleF launcher_draft_cta(20.0f, 322.0f, 248.0f, 28.0f);
		const labrador::RectangleF launcher_reward_panel(10.0f, 366.0f, 268.0f, 84.0f);
		const labrador::RectangleF launcher_back_btn(10.0f, 462.0f, 78.0f, 40.0f);
		const labrador::RectangleF launcher_sealed_btn(96.0f, 462.0f, 90.0f, 40.0f);
		const labrador::RectangleF launcher_draft_btn(194.0f, 462.0f, 84.0f, 40.0f);

		labrador::RectangleF launcher_phantom_rect(bool has_cubes) noexcept
		{
			return labrador::RectangleF(10.0f, 80.0f, has_cubes ? 74.0f : 132.0f, 24.0f);
		}

		labrador::RectangleF launcher_keeper_rect(bool has_cubes) noexcept
		{
			return has_cubes
				? labrador::RectangleF(88.0f, 80.0f, 74.0f, 24.0f)
				: labrador::RectangleF(146.0f, 80.0f, 132.0f, 24.0f);
		}

		// Draft layout
		const labrador::RectangleF draft_header_box(6.0f, 4.0f, 154.0f, 36.0f);
		const labrador::RectangleF draft_drop_btn(164.0f, 4.0f, 56.0f, 36.0f);
		const labrador::RectangleF draft_back_btn(224.0f, 4.0f, 58.0f, 36.0f);
		const labrador::RectangleF draft_grid_panel(6.0f, 44.0f, 276.0f, 346.0f);
		const labrador::RectangleF draft_pool_strip(6.0f, 394.0f, 276.0f, 58.0f);
		const labrador::RectangleF draft_prev_btn(6.0f, 458.0f, 40.0f, 44.0f);
		const labrador::RectangleF draft_page_box(48.0f, 458.0f, 36.0f, 44.0f);
		const labrador::RectangleF draft_next_btn(86.0f, 458.0f, 40.0f, 44.0f);
		const labrador::RectangleF draft_info_btn(132.0f, 458.0f, 60.0f, 44.0f);
		const labrador::RectangleF draft_pick_btn(198.0f, 458.0f, 84.0f, 44.0f);

		// Limited deckbuilder layout
		const labrador::RectangleF deck_title_box(6.0f, 4.0f, 108.0f, 32.0f);
		const labrador::RectangleF deck_export_btn(117.0f, 4.0f, 48.0f, 32.0f);
		const labrador::RectangleF deck_drop_btn(168.0f, 4.0f, 52.0f, 32.0f);
		const labrador::RectangleF deck_back_btn(223.0f, 4.0f, 59.0f, 32.0f);
		const labrador::RectangleF deck_header_panel(6.0f, 38.0f, 276.0f, 36.0f);
		const labrador::RectangleF deck_curve_panel(6.0f, 76.0f, 276.0f, 34.0f);
		const labrador::RectangleF deck_stats_btn(158.0f, 80.0f, 44.0f, 26.0f);
		const labrador::RectangleF deck_auto_btn(205.0f, 80.0f, 72.0f, 26.0f);
		const labrador::RectangleF deck_tab_btn(6.0f, 150.0f, 136.0f, 22.0f);
		const labrador::RectangleF deck_pool_tab_btn(146.0f, 150.0f, 136.0f, 22.0f);
		const labrador::RectangleF deck_sort_btn(175.0f, 175.0f, 51.0f, 20.0f);
		const labrador::RectangleF deck_filter_sheet_btn(228.0f, 175.0f, 54.0f, 20.0f);
		const labrador::RectangleF deck_list_panel(6.0f, 198.0f, 276.0f, 254.0f);
		const labrador::RectangleF deck_list_clip(8.0f, 200.0f, 272.0f, 250.0f);
		const labrador::RectangleF deck_prev_btn(6.0f, 460.0f, 66.0f, 42.0f);
		const labrador::RectangleF deck_page_box(74.0f, 460.0f, 48.0f, 42.0f);
		const labrador::RectangleF deck_next_btn(124.0f, 460.0f, 66.0f, 42.0f);
		const labrador::RectangleF deck_play_btn(196.0f, 460.0f, 86.0f, 42.0f);

		// Stats modal
		const labrador::RectangleF stats_modal_rect(14.0f, 64.0f, 260.0f, 384.0f);
		const labrador::RectangleF stats_auto_btn(24.0f, 396.0f, 116.0f, 40.0f);
		const labrador::RectangleF stats_close_btn(148.0f, 396.0f, 116.0f, 40.0f);

		// Gauntlet layout
		const labrador::RectangleF gauntlet_header(8.0f, 8.0f, 272.0f, 78.0f);
		const labrador::RectangleF gauntlet_summary_panel(10.0f, 332.0f, 268.0f, 74.0f);
		const labrador::RectangleF gauntlet_edit_btn(161.0f, 338.0f, 52.0f, 22.0f);
		const labrador::RectangleF gauntlet_drop_btn(216.0f, 338.0f, 54.0f, 22.0f);
		const labrador::RectangleF gauntlet_prize_btn(14.0f, 412.0f, 260.0f, 38.0f);
		const labrador::RectangleF gauntlet_back_btn(10.0f, 462.0f, 104.0f, 40.0f);
		const labrador::RectangleF gauntlet_action_btn(122.0f, 462.0f, 156.0f, 40.0f);

		labrador::RectangleF gauntlet_export_rect(bool finished) noexcept
		{
			return finished
				? labrador::RectangleF(196.0f, 338.0f, 74.0f, 22.0f)
				: labrador::RectangleF(110.0f, 338.0f, 48.0f, 22.0f);
		}

		// Abandon modal
		const labrador::RectangleF abandon_modal_rect(22.0f, 170.0f, 244.0f, 158.0f);
		const labrador::RectangleF abandon_keep_btn(32.0f, 280.0f, 108.0f, 38.0f);
		const labrador::RectangleF abandon_confirm_btn(148.0f, 280.0f, 108.0f, 38.0f);

		// Export modal
		const labrador::RectangleF export_modal_rect(18.0f, 92.0f, 252.0f, 324.0f);
		const labrador::RectangleF export_slot_prev_btn(28.0f, 152.0f, 34.0f, 30.0f);
		const labrador::RectangleF export_slot_box(66.0f, 152.0f, 156.0f, 30.0f);
		const labrador::RectangleF export_slot_next_btn(226.0f, 152.0f, 34.0f, 30.0f);
		const labrador::RectangleF export_save_slot_btn(28.0f, 212.0f, 232.0f, 36.0f);
		const labrador::RectangleF export_copy_mc2_btn(28.0f, 294.0f, 232.0f, 36.0f);
		const labrador::RectangleF export_close_btn(28.0f, 366.0f, 232.0f, 36.0f);

		labrador::RectangleF draft_card_rect(std::size_t visual_idx, float eh) noexcept
		{
			const std::size_t col = visual_idx % draft_cols;
			const std::size_t row = visual_idx / draft_cols;
			const float row_h = 108.0f + std::floor(eh / static_cast<float>(draft_rows));
			const float col_w = 128.0f;
			const float gap_x = 8.0f;
			const float gap_y = 6.0f;
			const float x = 12.0f + static_cast<float>(col) * (col_w + gap_x);
			const float y = 50.0f + static_cast<float>(row) * (row_h + gap_y);
			return labrador::RectangleF(x, y, col_w, row_h);
		}

		// 0 = ALL, 1..5 = W/U/B/R/G, 6 = C, 7 = M
		labrador::RectangleF deck_color_filter_rect(std::size_t index) noexcept
		{
			if (index == 0)
			{
				return labrador::RectangleF(6.0f, 175.0f, 25.0f, 20.0f);
			}
			return labrador::RectangleF(
				33.0f + static_cast<float>(index - 1) * 20.0f,
				175.0f,
				19.0f,
				20.0f);
		}

		labrador::RectangleF deck_curve_bar_hit_rect(std::size_t bucket) noexcept
		{
			constexpr float base_x = 10.0f;
			constexpr float col_w = 19.0f;
			constexpr float col_gap = 2.0f;
			return labrador::RectangleF(
				base_x + static_cast<float>(bucket) * (col_w + col_gap),
				deck_curve_panel.y,
				col_w,
				deck_curve_panel.height);
		}

		labrador::RectangleF limited_stats_curve_bar_hit_rect(std::size_t bucket) noexcept
		{
			return labrador::RectangleF(
				34.0f + static_cast<float>(bucket) * 32.0f,
				158.0f,
				24.0f,
				90.0f);
		}

		labrador::RectangleF deck_row_rect(std::size_t visual_index) noexcept
		{
			constexpr float row_h = 39.0f;
			constexpr float row_gap = 2.0f;
			return labrador::RectangleF(
				10.0f,
				201.0f + static_cast<float>(visual_index) * (row_h + row_gap),
				268.0f,
				row_h);
		}

		labrador::RectangleF row_minus_rect(const labrador::RectangleF& row) noexcept
		{
			return labrador::RectangleF(row.x + 176.0f, row.y + 6.0f, 26.0f, 27.0f);
		}

		labrador::RectangleF row_count_rect(const labrador::RectangleF& row) noexcept
		{
			return labrador::RectangleF(row.x + 203.0f, row.y + 6.0f, 36.0f, 27.0f);
		}

		labrador::RectangleF row_plus_rect(const labrador::RectangleF& row) noexcept
		{
			return labrador::RectangleF(row.x + 240.0f, row.y + 6.0f, 26.0f, 27.0f);
		}

		labrador::RectangleF gauntlet_round_rect(int idx) noexcept
		{
			return labrador::RectangleF(
				10.0f,
				96.0f + static_cast<float>(idx) * 78.0f,
				268.0f,
				70.0f);
		}

		const char* rarity_letter(rules::CardRarity rarity) noexcept
		{
			switch (rarity)
			{
			case rules::CardRarity::common: return "C";
			case rules::CardRarity::uncommon: return "U";
			case rules::CardRarity::rare: return "R";
			}
			return "C";
		}

		std::string limited_filter_label(int active_count)
		{
			if (active_count <= 0)
			{
				return "FILT";
			}
			return "FILT(" + std::to_string(active_count) + ")";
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

		std::vector<std::string> expand_entries(const std::vector<world::DeckEntry>& entries)
		{
			std::vector<std::string> cards;
			for (const world::DeckEntry& entry : entries)
			{
				if (entry.count > 0)
				{
					cards.insert(
						cards.end(),
						static_cast<std::size_t>(entry.count),
						entry.card_id);
				}
			}
			return cards;
		}

		std::size_t utf8_sequence_length(std::uint8_t lead) noexcept
		{
			if (lead < 0x80u) return 1u;
			if (lead >= 0xC2u && lead <= 0xDFu) return 2u;
			if (lead >= 0xE0u && lead <= 0xEFu) return 3u;
			if (lead >= 0xF0u && lead <= 0xF4u) return 4u;
			return 0u;
		}

		bool utf8_valid_second(std::uint8_t lead, std::uint8_t byte) noexcept
		{
			switch (lead)
			{
			case 0xE0u: return byte >= 0xA0u && byte <= 0xBFu;
			case 0xEDu: return byte >= 0x80u && byte <= 0x9Fu;
			case 0xF0u: return byte >= 0x90u && byte <= 0xBFu;
			case 0xF4u: return byte >= 0x80u && byte <= 0x8Fu;
			default:    return byte >= 0x80u && byte <= 0xBFu;
			}
		}

		bool is_valid_utf8_char_at(
			std::string_view text,
			std::size_t pos,
			std::size_t& out_len) noexcept
		{
			if (pos >= text.size())
			{
				return false;
			}
			const std::uint8_t lead =
				static_cast<std::uint8_t>(static_cast<unsigned char>(text[pos]));
			const std::size_t len = utf8_sequence_length(lead);
			if (len == 0u || len > text.size() - pos)
			{
				return false;
			}
			if (len == 1u)
			{
				out_len = 1u;
				return true;
			}
			const std::uint8_t second =
				static_cast<std::uint8_t>(static_cast<unsigned char>(text[pos + 1u]));
			if (!utf8_valid_second(lead, second))
			{
				return false;
			}
			for (std::size_t i = 2u; i < len; ++i)
			{
				const std::uint8_t cont =
					static_cast<std::uint8_t>(static_cast<unsigned char>(text[pos + i]));
				if ((cont & 0xC0u) != 0x80u)
				{
					return false;
				}
			}
			out_len = len;
			return true;
		}

		// Validates UTF-8 strictly per RFC 3629, drops control characters and
		// invalid bytes, and truncates on a code-point boundary within max_bytes.
		std::string sanitize_and_truncate_utf8(
			std::string_view text,
			std::size_t max_bytes)
		{
			std::string out;
			out.reserve(std::min(text.size(), max_bytes));
			std::size_t pos = 0u;
			while (pos < text.size())
			{
				const std::uint8_t byte =
					static_cast<std::uint8_t>(static_cast<unsigned char>(text[pos]));
				if (byte < 0x20u || byte == 0x7Fu)
				{
					++pos;
					continue;
				}
				std::size_t seq_len = 0u;
				if (!is_valid_utf8_char_at(text, pos, seq_len))
				{
					++pos;
					continue;
				}
				if (out.size() + seq_len > max_bytes)
				{
					break;
				}
				out.append(text, pos, seq_len);
				pos += seq_len;
			}
			return out;
		}
	}

	LimitedState::LimitedState(std::shared_ptr<GameSession> session)
		: session_(std::move(session))
	{
		if (this->session_ == nullptr)
		{
			throw std::invalid_argument("LimitedState requires a non-null GameSession.");
		}
	}

	LimitedState::LimitedState(
		std::shared_ptr<GameSession> session,
		world::LimitedRunState resumed_run)
		: session_(std::move(session))
		, has_active_run_(true)
		, run_(std::move(resumed_run))
		, resumed_init_(true)
	{
		if (this->session_ == nullptr)
		{
			throw std::invalid_argument("LimitedState requires a non-null GameSession.");
		}
	}

	void LimitedState::init()
	{
		this->launcher_focus_ = 0;
		this->deck_focus_zone_ = 2;
		this->deck_header_focus_ = 0;
		this->deck_curve_focus_ = 0;
		this->deck_bar_focus_ = 0;
		this->deck_cursor_row_ = 0;
		this->gauntlet_focus_ = 0;
		this->stats_modal_focus_ = 0;
		this->abandon_modal_focus_ = 0;
		this->overwrite_modal_open_ = false;
		this->overwrite_modal_focus_ = 0;
		this->overwrite_is_keeper_ = false;
		this->overwrite_existing_fee_ = 0;
		this->overwrite_existing_summary_.clear();
		this->launcher_has_saved_resume_ = false;
		this->launcher_saved_resume_note_.clear();
		this->export_modal_open_ = false;
		this->export_modal_focus_ = 0;
		this->keeper_mode_ = false;
		this->selected_cube_id_.clear();
		this->last_aria_focus_.clear();
		this->seen_reload_generation_ = this->session_->reload_generation();
		this->search_index_.rebuild(this->session_->pack, this->seen_reload_generation_);
		this->last_large_text_mode_ = large_text_mode();
		this->filter_.reset(OwnershipFilter::all);
		this->sort_mode_ = DeckSortMode::mana_cost;
		this->filter_sheet_.close();
		this->session_->stop_rumble();
		this->refresh_view();
		this->session_->audio.request_bgm(BgmTrack::cup);
		this->rebuild_basic_lands();

		if (!this->resumed_init_ && !this->has_active_run_ && this->session_->enable_saves)
		{
			try
			{
				if (std::optional<ResumeSnapshot> snap = this->session_->model.load_resume())
				{
					if (snap->limited_run.has_value() &&
						!snap->limited_run->finished &&
						!snap->match_state.has_value() &&
						!snap->tournament.has_value())
					{
						this->has_active_run_ = true;
						this->run_ = std::move(*snap->limited_run);
						this->resumed_init_ = true;
					}
					else if ((snap->limited_run.has_value() && !snap->limited_run->finished) ||
						snap->match_state.has_value() ||
						(snap->tournament.has_value() && !snap->tournament->finished))
					{
						this->launcher_has_saved_resume_ = true;
						if (snap->limited_run.has_value() && !snap->limited_run->finished)
						{
							this->launcher_saved_resume_note_ = snap->limited_run->is_keeper
								? "Saved Keeper match! Resume via Title."
								: "Saved Limited match! Resume via Title.";
						}
						else if (snap->tournament.has_value() && !snap->tournament->finished)
						{
							this->launcher_saved_resume_note_ =
								"Saved Cup run! Resume via Title.";
						}
						else
						{
							this->launcher_saved_resume_note_ =
								"Saved duel! Resume via Title.";
						}
					}
				}
			}
			catch (...)
			{
				// Fall back to launcher if resume inspection fails.
			}
		}

		if (this->resumed_init_ && this->has_active_run_)
		{
			this->resumed_init_ = false;
			this->deck_entries_ = this->run_.player_deck;
			this->sync_view_from_run();
			this->rebuild_draft_pool_summary();
			this->rebuild_pool_counts();
			this->rebuild_deck_stats();
			this->rebuild_filtered_cards();
			this->clamp_draft_selection();
			if (this->view_ == View::gauntlet)
			{
				this->clamp_gauntlet_focus();
			}
			if (this->run_.finished)
			{
				this->clear_limited_resume();
			}
			else
			{
				this->show_toast("Limited run resumed", 1.8f);
			}
		}
		else
		{
			this->view_ = View::launcher;
		}
		this->session_->announce_accessibility("Limited Gauntlet", false);
	}

	void LimitedState::on_resume()
	{
		this->session_->stop_rumble();
		this->refresh_view();
		this->session_->audio.request_bgm(BgmTrack::cup);

		if (this->pending_resume_sync_)
		{
			this->pending_resume_sync_ = false;
			if (!this->has_active_run_ || this->run_.finished)
			{
				this->clear_limited_resume();
			}
			else
			{
				this->save_limited_resume();
			}
		}

		if (this->view_ == View::gauntlet)
		{
			this->clamp_gauntlet_focus();
		}

		if (this->pending_trophy_fanfare_)
		{
			this->pending_trophy_fanfare_ = false;
			this->session_->audio.play_sfx(SfxId::trophy_fanfare);
		}
	}

	void LimitedState::on_activated()
	{
		if (this->session_ != nullptr)
		{
			this->session_->set_focus_muted(false);
		}
	}

	void LimitedState::on_deactivated()
	{
		if (this->session_ != nullptr)
		{
			this->session_->set_focus_muted(true);
		}
	}

	void LimitedState::on_window_size_changed(int, int)
	{
		this->refresh_view();
		this->session_->sync_post_fx();
	}

	void LimitedState::refresh_view()
	{
		if (this->session_ == nullptr)
		{
			return;
		}
		const PortraitView view = this->session_->portrait_view();
		this->viewport_ = view.viewport;
		this->camera_ = view.camera;
		this->view_height_ = view.logical_h;
	}

	void LimitedState::sync_view_from_run()
	{
		if (!this->has_active_run_)
		{
			this->view_ = View::launcher;
			return;
		}
		switch (this->run_.stage)
		{
		case world::LimitedStage::drafting:
			this->view_ = View::drafting;
			break;
		case world::LimitedStage::deck_building:
			this->view_ = View::deck_building;
			break;
		case world::LimitedStage::gauntlet:
		case world::LimitedStage::finished:
			this->view_ = View::gauntlet;
			break;
		}
	}

	const world::LimitedCubeDef* LimitedState::selected_cube() const noexcept
	{
		if (this->selected_cube_id_.empty())
		{
			return nullptr;
		}
		return world::find_limited_cube(this->session_->pack, this->selected_cube_id_);
	}

	const world::LimitedCubeDef* LimitedState::active_run_cube() const noexcept
	{
		if (this->run_.cube_id.empty())
		{
			return nullptr;
		}
		return world::find_limited_cube(this->session_->pack, this->run_.cube_id);
	}

	int LimitedState::active_launcher_sealed_size() const noexcept
	{
		if (const world::LimitedCubeDef* cube = this->selected_cube())
		{
			return std::max(1, cube->sealed_pool_size);
		}
		return world::sealed_pool_size;
	}

	int LimitedState::active_launcher_pack_count() const noexcept
	{
		if (const world::LimitedCubeDef* cube = this->selected_cube())
		{
			return std::max(1, cube->pack_count);
		}
		return world::draft_pack_count;
	}

	int LimitedState::active_launcher_pack_size() const noexcept
	{
		if (const world::LimitedCubeDef* cube = this->selected_cube())
		{
			return std::max(1, cube->pack_size);
		}
		return world::draft_pack_size;
	}

	int LimitedState::active_run_pack_count() const noexcept
	{
		if (const world::LimitedCubeDef* cube = this->active_run_cube())
		{
			return std::max(1, cube->pack_count);
		}
		return world::draft_pack_count;
	}

	int LimitedState::active_run_pack_size() const noexcept
	{
		if (const world::LimitedCubeDef* cube = this->active_run_cube())
		{
			return std::max(1, cube->pack_size);
		}
		return world::draft_pack_size;
	}

	void LimitedState::set_keeper_mode(bool keeper)
	{
		if (this->keeper_mode_ == keeper)
		{
			return;
		}
		this->keeper_mode_ = keeper;
		this->session_->audio.play_sfx(SfxId::ui_tap);
	}

	void LimitedState::cycle_selected_cube(int delta)
	{
		const auto& cubes = this->session_->pack.limited_cubes;
		if (cubes.empty() || delta == 0)
		{
			return;
		}
		const int total = static_cast<int>(cubes.size()) + 1; // 0 = standard pool, 1..N = cubes
		int cur = 0;
		if (!this->selected_cube_id_.empty())
		{
			for (std::size_t i = 0; i < cubes.size(); ++i)
			{
				if (cubes[i].id == this->selected_cube_id_)
				{
					cur = static_cast<int>(i) + 1;
					break;
				}
			}
		}
		int next = (cur + delta) % total;
		if (next < 0)
		{
			next += total;
		}
		if (next == 0)
		{
			this->selected_cube_id_.clear();
			this->show_toast("Pool: Standard", 1.4f);
		}
		else
		{
			const world::LimitedCubeDef& cube = cubes[static_cast<std::size_t>(next - 1)];
			this->selected_cube_id_ = cube.id;
			this->show_toast("Cube: " + cube.name, 1.6f);
		}
		this->session_->audio.play_sfx(SfxId::ui_tap);
	}

	void LimitedState::start_new_run(world::LimitedFormat format, bool confirmed_overwrite)
	{
		const std::string cube_id = this->selected_cube() ? this->selected_cube_id_ : std::string{};
		if (this->keeper_mode_ &&
			!world::can_start_keeper_limited(this->session_->save, this->session_->pack, format))
		{
			const int fee = world::limited_keeper_entry_fee(this->session_->pack, format);
			this->show_toast(
				"Need " + std::to_string(fee) + " " + this->session_->pack.currency_name +
				" for Keeper",
				2.2f);
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}

		if (!confirmed_overwrite && this->session_->enable_saves)
		{
			bool should_confirm = false;
			try
			{
				const std::optional<ResumeSnapshot> existing =
					this->session_->model.load_resume();
				if (existing.has_value())
				{
					if (existing->limited_run.has_value() && !existing->limited_run->finished)
					{
						const world::LimitedRunState& saved_run = *existing->limited_run;
						const bool has_match = existing->match_state.has_value();
						const bool is_draft = (saved_run.format == world::LimitedFormat::draft);
						this->overwrite_existing_summary_ =
							std::string("Saved ") +
							(saved_run.is_keeper ? "Keeper " : "") +
							(is_draft ? "Draft" : "Sealed") +
							(has_match ? " match" : " run");
						this->overwrite_is_keeper_ =
							saved_run.is_keeper && !saved_run.pool_granted_to_collection;
						this->overwrite_existing_fee_ = this->overwrite_is_keeper_
							? world::limited_keeper_entry_fee(this->session_->pack, saved_run.format)
							: 0;
						should_confirm = true;
					}
					else if (existing->tournament.has_value() && !existing->tournament->finished)
					{
						this->overwrite_existing_summary_ = existing->match_state.has_value()
							? "Saved Cup match in progress"
							: "Saved Cup run in progress";
						this->overwrite_is_keeper_ = false;
						this->overwrite_existing_fee_ = 0;
						should_confirm = true;
					}
					else if (existing->match_state.has_value())
					{
						this->overwrite_existing_summary_ = "Saved duel in progress";
						this->overwrite_is_keeper_ = false;
						this->overwrite_existing_fee_ = 0;
						should_confirm = true;
					}
				}
			}
			catch (...)
			{
				if (this->session_->has_resume_snapshot || this->launcher_has_saved_resume_)
				{
					this->overwrite_existing_summary_ = "Existing saved session found";
					this->overwrite_is_keeper_ = false;
					this->overwrite_existing_fee_ = 0;
					should_confirm = true;
				}
			}
			if (should_confirm)
			{
				this->pending_start_format_ = format;
				this->overwrite_modal_focus_ = 0;
				this->overwrite_modal_open_ = true;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->session_->announce_accessibility("Replace saved run confirmation", true);
				return;
			}
		}

		const std::uint64_t seed = this->session_->next_rng_seed();
		std::optional<world::LimitedRunState> started = world::start_limited_run_with_entry(
			this->session_->save,
			this->session_->pack,
			format,
			seed,
			this->keeper_mode_,
			cube_id);
		if (!started.has_value())
		{
			this->show_toast("Unable to start Limited run", 2.0f);
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}

		this->run_ = std::move(*started);
		if (this->keeper_mode_)
		{
			this->session_->persist_save();
		}

		if (format == world::LimitedFormat::sealed)
		{
			if (this->keeper_mode_)
			{
				this->show_toast("Keeper Sealed pool! Finish run to keep.", 2.2f);
			}
			else
			{
				this->show_toast(
					"Opened " + std::to_string(this->run_.player_pool.size()) +
					"-card Sealed pool!",
					1.8f);
			}
		}
		else
		{
			this->show_toast(
				"Draft Pack 1/" + std::to_string(this->active_run_pack_count()) +
				(this->keeper_mode_ ? " (Keeper)!" : " started!"),
				1.8f);
		}

		this->has_active_run_ = true;
		this->draft_page_ = 0;
		this->draft_selected_index_.reset();
		this->deck_entries_.clear();
		this->deck_mode_ = DeckListMode::pool;
		this->sort_mode_ = DeckSortMode::mana_cost;
		this->filter_.reset(OwnershipFilter::all);
		this->filter_sheet_.close();
		this->deck_page_ = 0;
		this->deck_focus_zone_ = 2;
		this->deck_header_focus_ = 0;
		this->deck_curve_focus_ = 0;
		this->deck_bar_focus_ = 0;
		this->gauntlet_focus_ = 0;
		this->stats_modal_open_ = false;
		this->abandon_modal_open_ = false;
		this->overwrite_modal_open_ = false;
		this->overwrite_is_keeper_ = false;
		this->overwrite_existing_fee_ = 0;
		this->overwrite_existing_summary_.clear();
		this->launcher_has_saved_resume_ = false;
		this->launcher_saved_resume_note_.clear();
		this->export_modal_open_ = false;
		this->close_inspector();

		this->sync_view_from_run();
		this->rebuild_draft_pool_summary();
		this->rebuild_pool_counts();
		this->rebuild_deck_stats();
		this->rebuild_filtered_cards();
		this->clamp_draft_selection();
		this->save_limited_resume();
		this->session_->audio.play_sfx(SfxId::booster_tear);
		this->session_->announce_accessibility(
			(format == world::LimitedFormat::draft) ? "Draft started" : "Sealed pool opened",
			false);
	}

	void LimitedState::abandon_run()
	{
		this->abandon_modal_open_ = false;
		this->overwrite_modal_open_ = false;
		this->launcher_has_saved_resume_ = false;
		this->launcher_saved_resume_note_.clear();
		this->stats_modal_open_ = false;
		this->export_modal_open_ = false;
		this->filter_sheet_.close();
		this->close_inspector();
		this->has_active_run_ = false;
		this->run_ = world::LimitedRunState{};
		this->deck_entries_.clear();
		this->pool_counts_.clear();
		this->filtered_card_ids_.clear();
		this->view_ = View::launcher;
		this->clear_limited_resume();
		this->show_toast("Limited run abandoned", 1.8f);
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->session_->announce_accessibility("Limited run abandoned", false);
	}

	void LimitedState::save_limited_resume() const
	{
		if (this->session_ == nullptr || !this->session_->enable_saves ||
			!this->has_active_run_ || this->run_.finished)
		{
			return;
		}
		try
		{
			ResumeSnapshot snap;
			snap.schema_version = current_resume_schema_version;
			snap.pack_id = this->session_->pack.id;
			snap.limited_run = this->run_;
			this->session_->model.save_resume(snap);
		}
		catch (...)
		{
			// Never interrupt gameplay on transient checkpoint write failures.
		}
	}

	void LimitedState::clear_limited_resume() const
	{
		if (this->session_ == nullptr || !this->session_->enable_saves)
		{
			return;
		}
		try
		{
			this->session_->model.clear_resume();
		}
		catch (...)
		{
		}
	}

	void LimitedState::show_toast(const std::string& text, float duration)
	{
		this->toast_text_ = text;
		this->toast_timer_ = duration;
	}

	void LimitedState::clamp_draft_selection()
	{
		const std::size_t pack_size = this->run_.current_packs[0].size();
		if (pack_size == 0)
		{
			this->draft_page_ = 0;
			this->draft_selected_index_.reset();
			return;
		}
		const std::size_t pages = this->draft_page_count();
		if (this->draft_page_ >= pages)
		{
			this->draft_page_ = pages - 1;
		}
		if (!this->draft_selected_index_.has_value() ||
			*this->draft_selected_index_ >= pack_size)
		{
			this->draft_selected_index_ = std::min(
				this->draft_page_ * draft_cards_per_page,
				pack_size - 1);
		}
	}

	std::size_t LimitedState::draft_page_count() const noexcept
	{
		const std::size_t count = this->run_.current_packs[0].size();
		if (count == 0)
		{
			return 1;
		}
		return (count + draft_cards_per_page - 1) / draft_cards_per_page;
	}

	void LimitedState::step_draft_page(int delta)
	{
		const std::size_t pages = this->draft_page_count();
		if (pages <= 1)
		{
			return;
		}
		const int next = std::clamp(
			static_cast<int>(this->draft_page_) + delta,
			0,
			static_cast<int>(pages - 1));
		if (static_cast<std::size_t>(next) != this->draft_page_)
		{
			this->draft_page_ = static_cast<std::size_t>(next);
			this->draft_selected_index_ = this->draft_page_ * draft_cards_per_page;
			this->clamp_draft_selection();
			this->session_->audio.play_sfx(SfxId::ui_tap);
		}
	}

	void LimitedState::confirm_draft_pick()
	{
		if (this->run_.stage != world::LimitedStage::drafting)
		{
			return;
		}
		const std::size_t pack_size = this->run_.current_packs[0].size();
		if (pack_size == 0 || !this->draft_selected_index_.has_value() ||
			*this->draft_selected_index_ >= pack_size)
		{
			return;
		}

		const int prev_pack = this->run_.pack_index;
		const std::string picked_id = this->run_.current_packs[0][*this->draft_selected_index_];
		if (!world::make_draft_pick(this->run_, this->session_->pack, *this->draft_selected_index_))
		{
			return;
		}

		this->close_inspector();
		this->draft_page_ = 0;
		this->draft_selected_index_.reset();
		this->rebuild_draft_pool_summary();

		if (this->run_.stage == world::LimitedStage::deck_building)
		{
			this->view_ = View::deck_building;
			this->deck_entries_.clear();
			this->deck_mode_ = DeckListMode::pool;
			this->sort_mode_ = DeckSortMode::mana_cost;
			this->filter_.reset(OwnershipFilter::all);
			this->filter_sheet_.close();
			this->export_modal_open_ = false;
			this->deck_page_ = 0;
			this->deck_focus_zone_ = 2;
			this->deck_header_focus_ = 0;
			this->deck_curve_focus_ = 0;
			this->deck_bar_focus_ = 0;
			this->rebuild_pool_counts();
			this->rebuild_deck_stats();
			this->rebuild_filtered_cards();
			if (this->run_.is_keeper && !this->run_.pool_granted_to_collection)
			{
				this->show_toast("Draft complete! Finish run to keep.", 2.2f);
			}
			else
			{
				this->show_toast("Draft complete! Build your deck.", 2.2f);
			}
			this->session_->audio.play_sfx(SfxId::card_flip);
		}
		else
		{
			this->clamp_draft_selection();
			if (this->run_.pack_index != prev_pack)
			{
				this->show_toast(
					"Pack " + std::to_string(this->run_.pack_index + 1) +
					"/" + std::to_string(this->active_run_pack_count()) + " opened!",
					1.6f);
				this->session_->audio.play_sfx(SfxId::booster_tear);
			}
			else
			{
				if (const rules::CardDef* def = world::find_card(this->session_->pack, picked_id))
				{
					this->show_toast("Picked " + def->name, 1.2f);
				}
				this->session_->audio.play_sfx(SfxId::card_draw);
			}
		}

		this->save_limited_resume();
	}

	void LimitedState::rebuild_draft_pool_summary()
	{
		this->draft_color_counts_.fill(0);
		this->draft_curve_buckets_.fill(0);
		this->draft_creature_count_ = 0;
		this->draft_total_picked_ = 0;

		for (const std::string& id : this->run_.seat_pools[0])
		{
			const rules::CardDef* card = world::find_card(this->session_->pack, id);
			if (card == nullptr)
			{
				continue;
			}
			++this->draft_total_picked_;
			if (card->type == rules::CardType::creature)
			{
				++this->draft_creature_count_;
			}
			if (card->type != rules::CardType::land)
			{
				const int mv = std::clamp(card->cost.total(), 0, 5);
				++this->draft_curve_buckets_[static_cast<std::size_t>(mv)];
				for (std::size_t c = 0; c < rules::mana_color_count; ++c)
				{
					if (card->cost.colored[c] > 0)
					{
						++this->draft_color_counts_[c];
					}
				}
			}
			else
			{
				for (const rules::ManaColor mc : rules::card_mana_colors(*card))
				{
					++this->draft_color_counts_[rules::color_index(mc)];
				}
			}
		}
	}

	void LimitedState::rebuild_basic_lands()
	{
		this->land_tiles_.clear();
		const world::PackData& pack = this->session_->pack;
		this->search_index_.ensure_fresh(pack, this->session_->reload_generation());

		std::vector<const CardSearchEntry*> candidates;
		for (const CardSearchEntry& entry : this->search_index_.entries())
		{
			if (entry.is_unlimited_land)
			{
				candidates.push_back(&entry);
			}
		}
		rules::compact_sort(
			candidates.begin(),
			candidates.end(),
			[&pack](const CardSearchEntry* a, const CardSearchEntry* b)
			{
				const rules::CardDef& ca_def = pack.cards[a->card_index];
				const rules::CardDef& cb_def = pack.cards[b->card_index];
				const bool a_mono = (rules::card_mana_colors(ca_def).size() == 1u);
				const bool b_mono = (rules::card_mana_colors(cb_def).size() == 1u);
				if (a_mono != b_mono) return a_mono;
				if (a->primary_color != b->primary_color) return a->primary_color < b->primary_color;
				return ca_def.id < cb_def.id;
			});
		std::array<const rules::CardDef*, rules::mana_color_count> by_color{};
		for (const CardSearchEntry* entry : candidates)
		{
			const rules::CardDef& card = pack.cards[entry->card_index];
			const auto colors = rules::card_mana_colors(card);
			if (colors.empty())
			{
				continue;
			}
			const std::size_t idx = rules::color_index(colors.front());
			if (idx < by_color.size() && by_color[idx] == nullptr)
			{
				by_color[idx] = &card;
			}
		}
		std::vector<const rules::CardDef*> basics;
		for (const rules::CardDef* card : by_color)
		{
			if (card != nullptr)
			{
				basics.push_back(card);
			}
		}
		if (basics.empty())
		{
			return;
		}
		const float gap = 3.0f;
		const float total_w = 276.0f;
		const float tile_w = std::floor(
			(total_w - gap * static_cast<float>(basics.size() - 1)) /
			static_cast<float>(basics.size()));
		for (std::size_t i = 0; i < basics.size(); ++i)
		{
			const float x = 6.0f + static_cast<float>(i) * (tile_w + gap);
			const labrador::RectangleF tile(x, 114.0f, tile_w, 32.0f);
			LandTileLayout layout;
			layout.card_id = basics[i]->id;
			layout.tile_rect = tile;
			layout.minus_rect = labrador::RectangleF(tile.x + 2.0f, tile.y + 4.0f, 15.0f, 24.0f);
			layout.plus_rect = labrador::RectangleF(
				tile.x + tile.width - 17.0f, tile.y + 4.0f, 15.0f, 24.0f);
			this->land_tiles_.push_back(std::move(layout));
		}
	}

	void LimitedState::rebuild_pool_counts()
	{
		this->pool_counts_.clear();
		for (const std::string& id : this->run_.player_pool)
		{
			++this->pool_counts_[id];
		}
	}

	void LimitedState::rebuild_deck_stats()
	{
		this->run_.player_deck = this->deck_entries_;
		this->validation_ = world::validate_limited_deck(this->run_, this->session_->pack);
		world::CustomDeck temp;
		temp.name = "Limited";
		temp.entries = this->deck_entries_;
		this->deck_stats_ = world::compute_deck_stats(temp, this->session_->pack);
		this->total_deck_cards_ = this->deck_stats_.total_cards;
	}

	void LimitedState::rebuild_filtered_cards()
	{
		this->filtered_card_ids_.clear();
		const world::PackData& pack = this->session_->pack;
		this->search_index_.ensure_fresh(pack, this->session_->reload_generation());

		const auto& entries = this->search_index_.entries();
		const auto& order = this->search_index_.sorted_order();
		std::vector<const CardSearchEntry*> matches;
		matches.reserve(entries.size());

		for (const std::size_t entry_idx : order)
		{
			const CardSearchEntry& entry = entries[entry_idx];
			const rules::CardDef& def = pack.cards[entry.card_index];
			if (this->deck_mode_ == DeckListMode::deck)
			{
				if (this->count_in_deck(def.id) <= 0)
				{
					continue;
				}
			}
			else
			{
				if (!entry.is_unlimited_land && this->count_in_pool(def.id) <= 0)
				{
					continue;
				}
			}

			if (!this->search_index_.matches_facets(entry, this->filter_))
			{
				continue;
			}
			matches.push_back(&entry);
		}

		rules::compact_sort(
			matches.begin(),
			matches.end(),
			[this, &pack](const CardSearchEntry* a, const CardSearchEntry* b)
			{
				if (a->is_land != b->is_land)
				{
					return !a->is_land;
				}
				switch (this->sort_mode_)
				{
				case DeckSortMode::color:
					if (a->primary_color != b->primary_color) return a->primary_color < b->primary_color;
					if (a->mana_value != b->mana_value) return a->mana_value < b->mana_value;
					if (a->rarity_rank != b->rarity_rank) return a->rarity_rank < b->rarity_rank;
					break;
				case DeckSortMode::rarity:
					if (a->rarity_rank != b->rarity_rank) return a->rarity_rank < b->rarity_rank;
					if (a->mana_value != b->mana_value) return a->mana_value < b->mana_value;
					if (a->primary_color != b->primary_color) return a->primary_color < b->primary_color;
					break;
				case DeckSortMode::mana_cost:
					if (a->mana_value != b->mana_value) return a->mana_value < b->mana_value;
					if (a->primary_color != b->primary_color) return a->primary_color < b->primary_color;
					if (a->rarity_rank != b->rarity_rank) return a->rarity_rank < b->rarity_rank;
					break;
				}
				return pack.cards[a->card_index].name < pack.cards[b->card_index].name;
			});

		this->filtered_card_ids_.reserve(matches.size());
		for (const CardSearchEntry* entry : matches)
		{
			this->filtered_card_ids_.push_back(pack.cards[entry->card_index].id);
		}

		this->clamp_deck_page();
	}

	void LimitedState::clamp_deck_page()
	{
		const std::size_t pages = this->deck_page_count();
		if (this->deck_page_ >= pages)
		{
			this->deck_page_ = pages - 1;
		}
		const std::size_t start = this->deck_page_ * deck_rows_per_page;
		if (start >= this->filtered_card_ids_.size())
		{
			this->deck_cursor_row_ = 0;
		}
		else
		{
			const std::size_t visible = std::min(deck_rows_per_page, this->filtered_card_ids_.size() - start);
			if (this->deck_cursor_row_ >= visible)
			{
				this->deck_cursor_row_ = visible - 1;
			}
		}
	}

	std::size_t LimitedState::deck_page_count() const noexcept
	{
		if (this->filtered_card_ids_.empty())
		{
			return 1;
		}
		return (this->filtered_card_ids_.size() + deck_rows_per_page - 1) / deck_rows_per_page;
	}

	void LimitedState::step_deck_page(int delta)
	{
		const std::size_t pages = this->deck_page_count();
		if (pages <= 1)
		{
			return;
		}
		const int next = std::clamp(
			static_cast<int>(this->deck_page_) + delta,
			0,
			static_cast<int>(pages - 1));
		if (static_cast<std::size_t>(next) != this->deck_page_)
		{
			this->deck_page_ = static_cast<std::size_t>(next);
			this->clamp_deck_page();
			this->session_->audio.play_sfx(SfxId::ui_tap);
		}
	}

	int LimitedState::count_in_deck(const std::string& card_id) const noexcept
	{
		for (const world::DeckEntry& entry : this->deck_entries_)
		{
			if (entry.card_id == card_id)
			{
				return entry.count;
			}
		}
		return 0;
	}

	int LimitedState::count_in_pool(const std::string& card_id) const noexcept
	{
		const auto it = this->pool_counts_.find(card_id);
		return (it != this->pool_counts_.end()) ? it->second : 0;
	}

	void LimitedState::add_card_to_deck(const std::string& card_id)
	{
		const rules::CardDef* def = world::find_card(this->session_->pack, card_id);
		if (def == nullptr || def->is_token)
		{
			return;
		}
		const int cur = this->count_in_deck(card_id);
		const int cap = world::is_unlimited_land(*def)
			? max_basic_land_copies
			: this->count_in_pool(card_id);
		if (cur >= cap)
		{
			return;
		}

		for (world::DeckEntry& entry : this->deck_entries_)
		{
			if (entry.card_id == card_id)
			{
				++entry.count;
				this->rebuild_deck_stats();
				this->session_->audio.play_sfx(SfxId::ui_tap);
				return;
			}
		}
		this->deck_entries_.push_back(world::DeckEntry{ card_id, 1 });
		this->rebuild_deck_stats();
		if (this->deck_mode_ == DeckListMode::deck)
		{
			this->rebuild_filtered_cards();
		}
		this->session_->audio.play_sfx(SfxId::ui_tap);
	}

	void LimitedState::remove_card_from_deck(const std::string& card_id)
	{
		for (auto it = this->deck_entries_.begin(); it != this->deck_entries_.end(); ++it)
		{
			if (it->card_id != card_id)
			{
				continue;
			}
			--it->count;
			if (it->count <= 0)
			{
				this->deck_entries_.erase(it);
			}
			this->rebuild_deck_stats();
			if (this->deck_mode_ == DeckListMode::deck)
			{
				this->rebuild_filtered_cards();
			}
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}
	}

	void LimitedState::apply_auto_build()
	{
		this->deck_entries_ = world::auto_build_limited_deck(this->run_, this->session_->pack);
		this->deck_mode_ = DeckListMode::deck;
		this->deck_page_ = 0;
		this->rebuild_deck_stats();
		this->rebuild_filtered_cards();
		this->save_limited_resume();
		this->show_toast(
			"Auto-built " + std::to_string(this->total_deck_cards_) + "-card deck!",
			1.8f);
		this->session_->audio.play_sfx(SfxId::ui_tap);
	}

	void LimitedState::confirm_deck_and_enter_gauntlet()
	{
		// Between-round sideboarding: preserve existing run_.rounds, wins, losses, and current_round.
		if (!this->run_.rounds.empty() && !this->run_.finished)
		{
			const std::vector<world::DeckEntry> prev_deck = this->run_.player_deck;
			this->run_.player_deck = this->deck_entries_;
			const world::LimitedDeckValidationResult val =
				world::validate_limited_deck(this->run_, this->session_->pack);
			if (!val.valid)
			{
				this->run_.player_deck = prev_deck;
				this->show_toast(val.error.empty() ? "Invalid deck!" : val.error, 2.2f);
				this->session_->audio.play_sfx(SfxId::ui_back);
				return;
			}
			this->run_.stage = world::LimitedStage::gauntlet;
			this->stats_modal_open_ = false;
			this->export_modal_open_ = false;
			this->filter_sheet_.close();
			this->close_inspector();
			this->view_ = View::gauntlet;
			this->gauntlet_focus_ = 0;
			this->save_limited_resume();
			this->show_toast("Deck updated! Ready for round.", 1.8f);
			this->session_->audio.play_sfx(SfxId::card_flip);
			this->session_->announce_accessibility("Limited Gauntlet", false);
			return;
		}

		std::string err;
		if (!world::confirm_limited_deck(
			this->run_, this->session_->pack, this->deck_entries_, &err))
		{
			this->show_toast(err.empty() ? "Invalid deck!" : err, 2.2f);
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}
		this->stats_modal_open_ = false;
		this->export_modal_open_ = false;
		this->filter_sheet_.close();
		this->close_inspector();
		this->view_ = View::gauntlet;
		this->gauntlet_focus_ = 0;
		this->save_limited_resume();
		this->show_toast("Gauntlet ready! Good luck!", 1.8f);
		this->session_->audio.play_sfx(SfxId::card_flip);
		this->session_->announce_accessibility("Limited Gauntlet", false);
	}

	void LimitedState::enter_between_round_edit_deck()
	{
		if (!this->has_active_run_ || this->run_.finished)
		{
			return;
		}
		this->run_.stage = world::LimitedStage::deck_building;
		this->deck_entries_ = this->run_.player_deck;
		this->deck_mode_ = DeckListMode::deck;
		this->deck_page_ = 0;
		this->deck_focus_zone_ = 2;
		this->deck_header_focus_ = 0;
		this->deck_cursor_row_ = 0;
		this->stats_modal_open_ = false;
		this->abandon_modal_open_ = false;
		this->overwrite_modal_open_ = false;
		this->overwrite_is_keeper_ = false;
		this->overwrite_existing_fee_ = 0;
		this->overwrite_existing_summary_.clear();
		this->launcher_has_saved_resume_ = false;
		this->launcher_saved_resume_note_.clear();
		this->export_modal_open_ = false;
		this->filter_sheet_.close();
		this->close_inspector();
		this->view_ = View::deck_building;
		this->rebuild_pool_counts();
		this->rebuild_deck_stats();
		this->rebuild_filtered_cards();
		this->save_limited_resume();
		this->show_toast("Sideboard from your pool", 1.8f);
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->session_->announce_accessibility("Sideboarding Limited deck", false);
	}

	void LimitedState::set_deck_list_mode(DeckListMode mode)
	{
		if (this->deck_mode_ == mode)
		{
			return;
		}
		this->deck_mode_ = mode;
		this->deck_page_ = 0;
		this->rebuild_filtered_cards();
		this->session_->audio.play_sfx(SfxId::ui_tap);
	}

	void LimitedState::clear_color_filter()
	{
		if (this->filter_.color_mask == 0u)
		{
			return;
		}
		this->filter_.color_mask = 0u;
		this->deck_page_ = 0;
		this->rebuild_filtered_cards();
		this->session_->audio.play_sfx(SfxId::ui_tap);
	}

	void LimitedState::toggle_color_bit(std::uint8_t bit)
	{
		this->filter_.color_mask ^= bit;
		this->deck_page_ = 0;
		this->rebuild_filtered_cards();
		this->session_->audio.play_sfx(SfxId::ui_tap);
	}

	void LimitedState::toggle_mv_bucket(int bucket)
	{
		this->filter_.toggle_mv(bucket);
		this->deck_page_ = 0;
		this->rebuild_filtered_cards();
		this->session_->audio.play_sfx(SfxId::ui_tap);
	}

	void LimitedState::cycle_sort_mode()
	{
		switch (this->sort_mode_)
		{
		case DeckSortMode::mana_cost: this->sort_mode_ = DeckSortMode::color; break;
		case DeckSortMode::color: this->sort_mode_ = DeckSortMode::rarity; break;
		case DeckSortMode::rarity: this->sort_mode_ = DeckSortMode::mana_cost; break;
		}
		this->deck_page_ = 0;
		this->rebuild_filtered_cards();
		this->session_->audio.play_sfx(SfxId::ui_tap);
	}

	CardFilterSheetOptions LimitedState::filter_sheet_options() const noexcept
	{
		return CardFilterSheetOptions{
			false,
			OwnershipFilter::all,
			this->deck_mode_ == DeckListMode::deck ? "FILTER DECK" : "FILTER POOL",
		};
	}

	void LimitedState::open_filter_sheet()
	{
		this->filter_sheet_.open(this->session_->pack, this->filter_sheet_options());
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->session_->announce_accessibility("Filter cards sheet opened", false);
	}

	int LimitedState::total_run_currency_earned() const noexcept
	{
		int total = 0;
		for (const world::LimitedMatchup& m : this->run_.rounds)
		{
			if (m.completed && m.won)
			{
				total += std::max(0, m.reward_currency);
			}
		}
		return total;
	}

	int LimitedState::gauntlet_focus_count() const noexcept
	{
		const bool has_prize = this->run_.finished &&
			!this->session_->save.pending_bonus_boosters.empty();
		return this->run_.finished ? (has_prize ? 4 : 3) : 5;
	}

	void LimitedState::clamp_gauntlet_focus() noexcept
	{
		const int count = this->gauntlet_focus_count();
		if (this->gauntlet_focus_ < 0)
		{
			this->gauntlet_focus_ = 0;
		}
		else if (this->gauntlet_focus_ >= count)
		{
			this->gauntlet_focus_ = count - 1;
		}
	}

	void LimitedState::launch_current_round()
	{
		if (!this->has_active_run_ || this->run_.finished ||
			this->run_.stage != world::LimitedStage::gauntlet ||
			this->run_.current_round < 0 ||
			static_cast<std::size_t>(this->run_.current_round) >= this->run_.rounds.size())
		{
			return;
		}

		const world::LimitedMatchup& m =
			this->run_.rounds[static_cast<std::size_t>(this->run_.current_round)];
		const std::vector<std::string> player_cards = expand_entries(this->run_.player_deck);
		if (player_cards.empty() || m.deck.empty())
		{
			this->show_toast("Unable to start match: empty deck", 2.0f);
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}

		const std::uint64_t match_seed = this->session_->next_rng_seed();
		const bool is_final = (this->run_.current_round == world::limited_round_count - 1);

		world::NpcDef npc;
		npc.id = "limited_r" + std::to_string(m.round_index + 1);
		npc.name = m.opponent_name;
		npc.title = (this->run_.format == world::LimitedFormat::draft)
			? ("Draft R" + std::to_string(m.round_index + 1) + "/3")
			: ("Sealed R" + std::to_string(m.round_index + 1) + "/3");
		npc.greeting = "Round " + std::to_string(m.round_index + 1) + " of the Limited Gauntlet!";
		npc.victory_line = is_final ? "You conquered the pod!" : "Well played! On to the next round.";
		npc.defeat_line = "Tough match! Keep battling.";
		npc.reward_currency = m.reward_currency;
		npc.ai_tier = m.ai_tier;

		rules::MatchState match = rules::create_match_with_mulligan(
			player_cards,
			m.deck,
			match_seed,
			0,
			this->session_->pack.max_creature_slots,
			this->session_->pack.max_support_slots);

		ResumeSnapshot snap;
		snap.schema_version = current_resume_schema_version;
		snap.pack_id = this->session_->pack.id;
		DuelResumeContext ctx;
		ctx.kind = DuelResumeKind::limited;
		ctx.club_id = {};
		ctx.npc = npc;
		ctx.seed = match_seed;
		ctx.ai_tier = m.ai_tier;
		ctx.boss_bgm = is_final;
		ctx.rematch_mode = false;
		ctx.round_index = this->run_.current_round;
		ctx.player_deck_name =
			(this->run_.format == world::LimitedFormat::draft) ? "Draft Deck" : "Sealed Deck";
		ctx.player_deck_cards = player_cards;
		ctx.opp_deck_cards = m.deck;
		snap.duel_context = std::move(ctx);
		snap.match_state = std::move(match);
		snap.limited_run = this->run_;

		if (this->session_->enable_saves)
		{
			try
			{
				this->session_->model.save_resume(snap);
			}
			catch (...)
			{
			}
		}

		this->session_->stop_rumble();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		auto duel = DuelState::create_resumed(
			this->session_,
			std::move(snap),
			DuelState::MatchCompleteCallback{});
		duel->set_match_complete_with_telemetry_callback(
			[this](int outcome, const world::DuelTelemetry& tel) -> world::DuelRewardSummary
			{
				const int played_round = this->run_.current_round + 1;
				const world::LimitedRoundSummary res = world::apply_limited_round_result(
					this->session_->save,
					this->session_->pack,
					this->run_,
					outcome,
					tel);
				this->session_->persist_save();
				if (this->run_.finished)
				{
					this->clear_limited_resume();
				}
				else
				{
					this->save_limited_resume();
				}
				this->pending_resume_sync_ = false;

				if (res.run_won_now)
				{
					this->pending_trophy_fanfare_ = true;
					this->show_toast(
						"3-0 TROPHY! +" + std::to_string(res.currency_earned),
						3.0f);
				}
				else if (res.run_finished)
				{
					this->show_toast(
						"Run done (" + std::to_string(this->run_.wins) + "-" +
						std::to_string(this->run_.losses) + ")",
						2.4f);
				}
				else if (outcome > 0)
				{
					this->show_toast(
						"Won R" + std::to_string(played_round) + "! +" +
						std::to_string(res.currency_earned),
						2.0f);
				}
				else if (outcome < 0)
				{
					this->show_toast(
						"Lost R" + std::to_string(played_round) + ". Next round ready!",
						2.0f);
				}
				else
				{
					this->show_toast("Draw! Replay this round.", 2.0f);
				}

				world::DuelRewardSummary reward;
				reward.currency_earned = res.currency_earned;
				reward.bonus_booster_id = res.bonus_booster_id;
				return reward;
			});

		this->context()->push(std::move(duel));
	}

	void LimitedState::open_prize_pack()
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
		this->clamp_gauntlet_focus();
		this->session_->persist_save();
		this->session_->stop_rumble();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->context()->push(
			std::make_unique<BoosterOpenState>(this->session_, std::move(*result)));
	}

	void LimitedState::open_inspector(const std::string& card_id)
	{
		const rules::CardDef* def = world::find_card(this->session_->pack, card_id);
		if (def == nullptr)
		{
			return;
		}
		this->inspected_card_id_ = card_id;
		this->rewrap_inspector_text();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->session_->announce_accessibility("Inspecting " + def->name, false);
	}

	void LimitedState::close_inspector()
	{
		this->inspected_card_id_.reset();
		this->inspected_wrapped_rules_.clear();
		this->inspected_wrapped_flavor_.clear();
	}

	void LimitedState::rewrap_inspector_text()
	{
		if (!this->inspected_card_id_.has_value())
		{
			this->inspected_wrapped_rules_.clear();
			this->inspected_wrapped_flavor_.clear();
			return;
		}
		const rules::CardDef* def =
			world::find_card(this->session_->pack, *this->inspected_card_id_);
		if (def == nullptr)
		{
			this->close_inspector();
			return;
		}
		const labrador::RenderResources& resources = *this->session_->app->render_resources();
		const labrador::FontHandle body_font = route_accessible_font(this->session_->small_font);
		this->inspected_wrapped_rules_ = def->rules_text.empty()
			? std::string{}
			: wrap_utf8_text(resources, body_font, def->rules_text, 224.0f, this->camera_.scale);
		this->inspected_wrapped_flavor_ = def->flavor_text.empty()
			? std::string{}
			: wrap_utf8_text(resources, body_font, def->flavor_text, 224.0f, this->camera_.scale);
	}

	void LimitedState::handle_pack_reload_or_font_change()
	{
		if (this->session_ == nullptr)
		{
			return;
		}
		const std::uint64_t reload_gen = this->session_->reload_generation();
		const bool cur_large_text = large_text_mode();
		const bool reloaded = (reload_gen != this->seen_reload_generation_);
		const bool font_changed = (cur_large_text != this->last_large_text_mode_);
		if (!reloaded && !font_changed)
		{
			return;
		}
		this->last_large_text_mode_ = cur_large_text;
		if (reloaded)
		{
			this->seen_reload_generation_ = reload_gen;
			this->search_index_.rebuild(this->session_->pack, reload_gen);
			this->refresh_view();
			this->rebuild_basic_lands();
			if (!this->selected_cube_id_.empty() && this->selected_cube() == nullptr)
			{
				this->selected_cube_id_.clear();
			}
			const int launcher_count = this->session_->pack.limited_cubes.empty() ? 5 : 6;
			this->launcher_focus_ = std::clamp(this->launcher_focus_, 0, launcher_count - 1);
			if (this->export_slot_index_ >= world::max_custom_deck_slots)
			{
				this->export_slot_index_ = 0;
			}
			if (this->filter_sheet_.is_open())
			{
				this->filter_sheet_.close();
			}
			if (this->has_active_run_)
			{
				this->clamp_draft_selection();
				this->rebuild_draft_pool_summary();
				this->rebuild_pool_counts();
				this->rebuild_deck_stats();
				this->rebuild_filtered_cards();
			}
			this->clamp_gauntlet_focus();
		}
		this->rewrap_inspector_text();
	}

	std::vector<world::DeckEntry> LimitedState::current_export_entries() const
	{
		return (this->view_ == View::deck_building)
			? this->deck_entries_
			: this->run_.player_deck;
	}

	std::string LimitedState::export_deck_name() const
	{
		const char* fallback = (this->run_.format == world::LimitedFormat::draft)
			? "Limited Draft"
			: "Limited Sealed";
		std::string name;
		if (const world::LimitedCubeDef* cube = this->active_run_cube())
		{
			name = cube->name +
				((this->run_.format == world::LimitedFormat::draft) ? " Draft" : " Sealed");
		}
		else
		{
			name = fallback;
		}
		std::string sanitized = sanitize_and_truncate_utf8(name, world::max_deck_code_name_bytes);
		return sanitized.empty() ? std::string(fallback) : sanitized;
	}

	void LimitedState::open_export_modal()
	{
		if (this->current_export_entries().empty())
		{
			this->show_toast("Deck has no cards to export", 1.8f);
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}
		// Prefer first empty Constructed slot so existing decks are not accidentally overwritten.
		std::size_t chosen = 0;
		bool found_empty = false;
		for (std::size_t i = 0; i < world::max_custom_deck_slots; ++i)
		{
			if (i >= this->session_->save.custom_decks.size() ||
				(this->session_->save.custom_decks[i].entries.empty() &&
				 this->session_->save.custom_decks[i].sideboard.empty()))
			{
				chosen = i;
				found_empty = true;
				break;
			}
		}
		if (!found_empty)
		{
			chosen = static_cast<std::size_t>(std::clamp(
				this->session_->save.active_deck_slot,
				0,
				static_cast<int>(world::max_custom_deck_slots - 1)));
		}
		this->export_slot_index_ = chosen;
		this->export_modal_focus_ = 1;
		this->export_modal_open_ = true;
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->session_->announce_accessibility("Export Limited deck modal opened", false);
	}

	void LimitedState::close_export_modal()
	{
		this->export_modal_open_ = false;
		this->session_->audio.play_sfx(SfxId::ui_back);
	}

	void LimitedState::step_export_slot(int delta)
	{
		if (delta == 0)
		{
			return;
		}
		const int count = static_cast<int>(world::max_custom_deck_slots);
		int next = (static_cast<int>(this->export_slot_index_) + delta) % count;
		if (next < 0)
		{
			next += count;
		}
		this->export_slot_index_ = static_cast<std::size_t>(next);
		this->session_->audio.play_sfx(SfxId::ui_tap);
	}

	void LimitedState::export_to_constructed_slot()
	{
		world::LimitedRunState export_run = this->run_;
		export_run.player_deck = this->current_export_entries();
		const world::LimitedExportResult res = world::export_limited_deck_to_slot(
			this->session_->save,
			this->session_->pack,
			export_run,
			this->export_slot_index_,
			this->export_deck_name());
		if (!res.ok)
		{
			this->show_toast(res.error.empty() ? "Export failed" : res.error, 2.2f);
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}
		this->session_->persist_save();
		this->export_modal_open_ = false;
		std::string msg = "Saved to Slot " + std::to_string(res.slot_index + 1);
		if (res.missing_cards > 0)
		{
			msg += " (" + std::to_string(res.missing_cards) + " unowned)";
		}
		else
		{
			msg += "!";
		}
		this->show_toast(msg, 2.4f);
		this->session_->audio.play_sfx(SfxId::card_flip);
	}

	void LimitedState::export_to_mc2_code()
	{
		const std::vector<world::DeckEntry> entries = this->current_export_entries();
		world::DeckCodeMetadata meta;
		meta.name = this->export_deck_name();
		const std::string code = world::encode_deck_code_v2(
			this->session_->pack,
			entries,
			{},
			meta);
		if (code.empty())
		{
			this->show_toast("Deck has no exportable cards", 2.2f);
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}
		std::string status;
		if (copy_text_to_clipboard(code, &status))
		{
			this->export_modal_open_ = false;
			this->show_toast("MC2 deck code copied!", 2.4f);
			this->session_->audio.play_sfx(SfxId::ui_tap);
		}
		else
		{
			this->show_toast(status.empty() ? "Could not copy deck code" : status, 2.8f);
			this->session_->audio.play_sfx(SfxId::ui_back);
		}
	}

	std::string LimitedState::draft_card_id_at(const labrador::Vector2F& pos) const
	{
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const auto& pack_cards = this->run_.current_packs[0];
		const std::size_t start = this->draft_page_ * draft_cards_per_page;
		const std::size_t end = std::min(start + draft_cards_per_page, pack_cards.size());
		for (std::size_t i = start; i < end; ++i)
		{
			if (contains(draft_card_rect(i - start, eh), pos))
			{
				return pack_cards[i];
			}
		}
		return {};
	}

	std::string LimitedState::deck_card_id_at(const labrador::Vector2F& pos) const
	{
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		if (!contains(expand_rect_h(deck_list_clip, eh), pos))
		{
			return {};
		}
		const std::size_t start = this->deck_page_ * deck_rows_per_page;
		const std::size_t end = std::min(start + deck_rows_per_page, this->filtered_card_ids_.size());
		for (std::size_t i = start; i < end; ++i)
		{
			if (contains(deck_row_rect(i - start), pos))
			{
				return this->filtered_card_ids_[i];
			}
		}
		return {};
	}

	void LimitedState::update(float dt)
	{
		this->session_->poll_audio(dt);
		this->handle_pack_reload_or_font_change();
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
		const bool tap_rel =
			ptr.tap_released || (this->session_->save.tap_only_mode && ptr.drag_released);
		const bool pointer_active = ptr.pressed || ptr.held || ptr.released || ptr.right_pressed;
		const UiInputSnapshot ui = this->session_->poll_ui_input(dt, pointer_active);

		if (this->filter_sheet_.is_open())
		{
			if (ptr.right_pressed)
			{
				this->filter_sheet_.close();
				this->session_->audio.play_sfx(SfxId::ui_back);
				return;
			}
			if (ptr.wheel_delta != 0.0f)
			{
				this->filter_sheet_.handle_wheel(ptr.wheel_delta);
			}
			const FilterSheetAction nav_action = this->filter_sheet_.handle_nav(
				ui, this->filter_, this->filter_sheet_options());
			if (nav_action == FilterSheetAction::changed)
			{
				this->deck_page_ = 0;
				this->rebuild_filtered_cards();
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.75f);
				return;
			}
			if (nav_action == FilterSheetAction::closed)
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->last_aria_focus_.clear();
				return;
			}
			if (tap_rel)
			{
				this->handle_tap(ptr.pos);
			}
			return;
		}

		if (ptr.right_pressed)
		{
			if (this->inspected_card_id_.has_value())
			{
				this->close_inspector();
				this->session_->audio.play_sfx(SfxId::ui_back);
				return;
			}
			if (this->export_modal_open_)
			{
				this->close_export_modal();
				return;
			}
			if (this->abandon_modal_open_)
			{
				this->abandon_modal_open_ = false;
				this->session_->audio.play_sfx(SfxId::ui_back);
				return;
			}
			if (this->overwrite_modal_open_)
			{
				this->overwrite_modal_open_ = false;
				this->session_->audio.play_sfx(SfxId::ui_back);
				return;
			}
			if (this->stats_modal_open_)
			{
				this->stats_modal_open_ = false;
				this->session_->audio.play_sfx(SfxId::ui_back);
				return;
			}
		}

		if (!this->inspected_card_id_.has_value() && !this->abandon_modal_open_ &&
			!this->overwrite_modal_open_ && !this->export_modal_open_ &&
			!this->stats_modal_open_ && ptr.wheel_delta != 0.0f)
		{
			const int page_step = (ptr.wheel_delta > 0.0f) ? -1 : 1;
			if (this->view_ == View::drafting)
			{
				this->step_draft_page(page_step);
			}
			else if (this->view_ == View::deck_building)
			{
				this->step_deck_page(page_step);
			}
		}

		this->handle_keyboard(ui);

		if (ptr.long_pressed)
		{
			this->handle_long_press(ptr.pos);
			return;
		}
		if (tap_rel)
		{
			this->handle_tap(ptr.pos);
		}
	}

	void LimitedState::handle_keyboard(const UiInputSnapshot& ui)
	{
		struct FocusAnnounceGuard
		{
			LimitedState* self;
			bool show_ring;
			bool active = true;
			~FocusAnnounceGuard()
			{
				if (this->active)
				{
					this->self->announce_focus_if_changed(this->show_ring);
				}
			}
		} announce_guard{ this, ui.show_focus_ring() };

		if (ui.is_pressed(UiNavAction::cancel))
		{
			if (this->inspected_card_id_.has_value())
			{
				this->close_inspector();
				this->session_->audio.play_sfx(SfxId::ui_back);
				return;
			}
			if (this->export_modal_open_)
			{
				this->close_export_modal();
				return;
			}
			if (this->abandon_modal_open_)
			{
				this->abandon_modal_open_ = false;
				this->session_->audio.play_sfx(SfxId::ui_back);
				return;
			}
			if (this->overwrite_modal_open_)
			{
				this->overwrite_modal_open_ = false;
				this->session_->audio.play_sfx(SfxId::ui_back);
				return;
			}
			if (this->stats_modal_open_)
			{
				this->stats_modal_open_ = false;
				this->session_->audio.play_sfx(SfxId::ui_back);
				return;
			}
			if (this->has_active_run_ && !this->run_.finished)
			{
				if (this->view_ == View::deck_building)
				{
					this->run_.player_deck = this->deck_entries_;
				}
				this->save_limited_resume();
			}
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_back);
			announce_guard.active = false;
			this->context()->pop();
			return;
		}

		if (this->inspected_card_id_.has_value())
		{
			if (ui.is_pressed(UiNavAction::confirm) || ui.is_pressed(UiNavAction::alt_x) ||
				ui.is_pressed(UiNavAction::alt_y))
			{
				this->close_inspector();
				this->session_->audio.play_sfx(SfxId::ui_back);
			}
			return;
		}
		if (this->export_modal_open_)
		{
			if (ui.is_pressed(UiNavAction::up))
			{
				this->export_modal_focus_ = (this->export_modal_focus_ + 3) % 4;
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (ui.is_pressed(UiNavAction::down))
			{
				this->export_modal_focus_ = (this->export_modal_focus_ + 1) % 4;
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::tab_prev))
			{
				this->step_export_slot(-1);
			}
			else if (ui.is_pressed(UiNavAction::right) || ui.is_pressed(UiNavAction::tab_next))
			{
				this->step_export_slot(1);
			}
			else if (ui.is_pressed(UiNavAction::confirm))
			{
				if (this->export_modal_focus_ == 0 || this->export_modal_focus_ == 1)
				{
					this->export_to_constructed_slot();
				}
				else if (this->export_modal_focus_ == 2)
				{
					this->export_to_mc2_code();
				}
				else
				{
					this->close_export_modal();
				}
			}
			return;
		}
		if (this->abandon_modal_open_)
		{
			if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right) ||
				ui.is_pressed(UiNavAction::up) || ui.is_pressed(UiNavAction::down))
			{
				this->abandon_modal_focus_ = 1 - this->abandon_modal_focus_;
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (ui.is_pressed(UiNavAction::confirm))
			{
				if (this->abandon_modal_focus_ == 1)
				{
					this->abandon_run();
				}
				else
				{
					this->abandon_modal_open_ = false;
					this->session_->audio.play_sfx(SfxId::ui_back);
				}
			}
			return;
		}
		if (this->overwrite_modal_open_)
		{
			if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right) ||
				ui.is_pressed(UiNavAction::up) || ui.is_pressed(UiNavAction::down))
			{
				this->overwrite_modal_focus_ = 1 - this->overwrite_modal_focus_;
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (ui.is_pressed(UiNavAction::confirm))
			{
				if (this->overwrite_modal_focus_ == 1)
				{
					const world::LimitedFormat fmt = this->pending_start_format_;
					this->overwrite_modal_open_ = false;
					this->start_new_run(fmt, true);
				}
				else
				{
					this->overwrite_modal_open_ = false;
					this->session_->audio.play_sfx(SfxId::ui_back);
				}
			}
			return;
		}
		if (this->stats_modal_open_)
		{
			if (ui.is_pressed(UiNavAction::up))
			{
				this->stats_modal_focus_ = (this->stats_modal_focus_ < 2) ? 2 : 0;
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (ui.is_pressed(UiNavAction::down))
			{
				this->stats_modal_focus_ = (this->stats_modal_focus_ >= 2) ? 1 : 2;
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right))
			{
				const int lr = ui.is_pressed(UiNavAction::right) ? 1 : -1;
				if (this->stats_modal_focus_ < 2)
				{
					this->stats_modal_focus_ = 1 - this->stats_modal_focus_;
				}
				else
				{
					this->stats_modal_focus_ = 2 + (((this->stats_modal_focus_ - 2) + lr + 7) % 7);
				}
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (ui.is_pressed(UiNavAction::confirm))
			{
				if (this->stats_modal_focus_ == 0)
				{
					this->stats_modal_open_ = false;
					this->apply_auto_build();
				}
				else if (this->stats_modal_focus_ == 1)
				{
					this->stats_modal_open_ = false;
					this->session_->audio.play_sfx(SfxId::ui_back);
				}
				else
				{
					this->toggle_mv_bucket(this->stats_modal_focus_ - 2);
				}
			}
			return;
		}

		if (this->view_ == View::launcher)
		{
			const bool has_cubes = !this->session_->pack.limited_cubes.empty();
			const int focus_count = has_cubes ? 6 : 5;
			if (this->launcher_focus_ >= focus_count)
			{
				this->launcher_focus_ = 0;
			}
			if (ui.is_pressed(UiNavAction::tab_prev))
			{
				this->set_keeper_mode(false);
			}
			else if (ui.is_pressed(UiNavAction::tab_next))
			{
				this->set_keeper_mode(true);
			}
			else if (ui.is_pressed(UiNavAction::up) || ui.is_pressed(UiNavAction::left))
			{
				this->launcher_focus_ = (this->launcher_focus_ + focus_count - 1) % focus_count;
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (ui.is_pressed(UiNavAction::down) || ui.is_pressed(UiNavAction::right))
			{
				this->launcher_focus_ = (this->launcher_focus_ + 1) % focus_count;
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (ui.is_pressed(UiNavAction::confirm) || ui.is_pressed(UiNavAction::start))
			{
				if (this->launcher_focus_ == 0)
				{
					this->start_new_run(world::LimitedFormat::sealed);
				}
				else if (this->launcher_focus_ == 1)
				{
					this->start_new_run(world::LimitedFormat::draft);
				}
				else if (this->launcher_focus_ == 2)
				{
					this->session_->stop_rumble();
					this->session_->audio.play_sfx(SfxId::ui_back);
					announce_guard.active = false;
					this->context()->pop();
					return;
				}
				else if (this->launcher_focus_ == 3)
				{
					this->set_keeper_mode(false);
				}
				else if (this->launcher_focus_ == 4)
				{
					this->set_keeper_mode(true);
				}
				else if (has_cubes)
				{
					this->cycle_selected_cube(1);
				}
			}
		}
		else if (this->view_ == View::drafting)
		{
			const std::size_t pack_size = this->run_.current_packs[0].size();
			if (ui.is_pressed(UiNavAction::tab_prev))
			{
				this->step_draft_page(-1);
			}
			else if (ui.is_pressed(UiNavAction::tab_next))
			{
				this->step_draft_page(1);
			}
			else if (ui.is_pressed(UiNavAction::alt_y))
			{
				this->abandon_modal_focus_ = 0;
				this->abandon_modal_open_ = true;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->session_->announce_accessibility("Abandon run confirmation", true);
			}
			else if (pack_size > 0)
			{
				const std::size_t cur = this->draft_selected_index_.value_or(0);
				if (ui.is_pressed(UiNavAction::left) && cur > 0)
				{
					this->draft_selected_index_ = cur - 1;
					this->draft_page_ = *this->draft_selected_index_ / draft_cards_per_page;
					this->session_->audio.play_sfx(SfxId::ui_tap);
				}
				else if (ui.is_pressed(UiNavAction::right) && cur + 1 < pack_size)
				{
					this->draft_selected_index_ = cur + 1;
					this->draft_page_ = *this->draft_selected_index_ / draft_cards_per_page;
					this->session_->audio.play_sfx(SfxId::ui_tap);
				}
				else if (ui.is_pressed(UiNavAction::up) && cur >= draft_cols)
				{
					this->draft_selected_index_ = cur - draft_cols;
					this->draft_page_ = *this->draft_selected_index_ / draft_cards_per_page;
					this->session_->audio.play_sfx(SfxId::ui_tap);
				}
				else if (ui.is_pressed(UiNavAction::down) && cur + draft_cols < pack_size)
				{
					this->draft_selected_index_ = cur + draft_cols;
					this->draft_page_ = *this->draft_selected_index_ / draft_cards_per_page;
					this->session_->audio.play_sfx(SfxId::ui_tap);
				}
				else if (ui.is_pressed(UiNavAction::alt_x))
				{
					if (this->draft_selected_index_.has_value() && *this->draft_selected_index_ < pack_size)
					{
						this->open_inspector(this->run_.current_packs[0][*this->draft_selected_index_]);
					}
				}
				else if (ui.is_pressed(UiNavAction::confirm) || ui.is_pressed(UiNavAction::start))
				{
					this->confirm_draft_pick();
				}
			}
		}
		else if (this->view_ == View::deck_building)
		{
			const std::size_t start = this->deck_page_ * deck_rows_per_page;
			const std::size_t visible = (start < this->filtered_card_ids_.size())
				? std::min(deck_rows_per_page, this->filtered_card_ids_.size() - start)
				: 0u;
			if (this->deck_cursor_row_ >= visible)
			{
				this->deck_cursor_row_ = visible > 0 ? visible - 1 : 0;
			}

			if (ui.is_pressed(UiNavAction::tab_prev))
			{
				this->set_deck_list_mode(DeckListMode::deck);
			}
			else if (ui.is_pressed(UiNavAction::tab_next))
			{
				this->set_deck_list_mode(DeckListMode::pool);
			}
			else if (ui.is_pressed(UiNavAction::back))
			{
				this->cycle_sort_mode();
			}
			else if (ui.is_pressed(UiNavAction::alt_y))
			{
				this->open_filter_sheet();
			}
			else if (ui.is_pressed(UiNavAction::up))
			{
				if (this->deck_focus_zone_ == 3)
				{
					this->deck_focus_zone_ = 2;
					if (visible > 0) this->deck_cursor_row_ = visible - 1;
				}
				else if (this->deck_focus_zone_ == 0)
				{
					this->deck_focus_zone_ = 3;
				}
				else if (this->deck_focus_zone_ == 1)
				{
					this->deck_focus_zone_ = 0;
				}
				else if (visible > 0 && this->deck_cursor_row_ > 0)
				{
					--this->deck_cursor_row_;
				}
				else if (this->deck_page_ > 0)
				{
					this->step_deck_page(-1);
					this->deck_cursor_row_ = deck_rows_per_page - 1;
					this->clamp_deck_page();
				}
				else
				{
					this->deck_focus_zone_ = 1;
				}
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (ui.is_pressed(UiNavAction::down))
			{
				if (this->deck_focus_zone_ == 3)
				{
					this->deck_focus_zone_ = 0;
				}
				else if (this->deck_focus_zone_ == 0)
				{
					this->deck_focus_zone_ = 1;
				}
				else if (this->deck_focus_zone_ == 1)
				{
					this->deck_focus_zone_ = 2;
					this->deck_cursor_row_ = 0;
				}
				else if (visible > 0 && this->deck_cursor_row_ + 1 < visible)
				{
					++this->deck_cursor_row_;
				}
				else if (this->deck_page_ + 1 < this->deck_page_count())
				{
					this->step_deck_page(1);
					this->deck_cursor_row_ = 0;
				}
				else
				{
					this->deck_focus_zone_ = 3;
				}
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (ui.is_pressed(UiNavAction::left))
			{
				if (this->deck_focus_zone_ == 3)
				{
					this->deck_header_focus_ = (this->deck_header_focus_ + 2) % 3;
					this->session_->audio.play_sfx(SfxId::ui_tap);
				}
				else if (this->deck_focus_zone_ == 0)
				{
					this->deck_curve_focus_ = (this->deck_curve_focus_ + 8) % 9;
					this->session_->audio.play_sfx(SfxId::ui_tap);
				}
				else if (this->deck_focus_zone_ == 1)
				{
					this->deck_bar_focus_ = 1 - this->deck_bar_focus_;
					this->session_->audio.play_sfx(SfxId::ui_tap);
				}
				else if (visible > 0)
				{
					this->remove_card_from_deck(this->filtered_card_ids_[start + this->deck_cursor_row_]);
				}
				else
				{
					this->step_deck_page(-1);
				}
			}
			else if (ui.is_pressed(UiNavAction::right))
			{
				if (this->deck_focus_zone_ == 3)
				{
					this->deck_header_focus_ = (this->deck_header_focus_ + 1) % 3;
					this->session_->audio.play_sfx(SfxId::ui_tap);
				}
				else if (this->deck_focus_zone_ == 0)
				{
					this->deck_curve_focus_ = (this->deck_curve_focus_ + 1) % 9;
					this->session_->audio.play_sfx(SfxId::ui_tap);
				}
				else if (this->deck_focus_zone_ == 1)
				{
					this->deck_bar_focus_ = 1 - this->deck_bar_focus_;
					this->session_->audio.play_sfx(SfxId::ui_tap);
				}
				else if (visible > 0)
				{
					this->add_card_to_deck(this->filtered_card_ids_[start + this->deck_cursor_row_]);
				}
				else
				{
					this->step_deck_page(1);
				}
			}
			else if (ui.is_pressed(UiNavAction::alt_x) && visible > 0)
			{
				this->open_inspector(this->filtered_card_ids_[start + this->deck_cursor_row_]);
			}
			else if (ui.is_pressed(UiNavAction::start))
			{
				if (this->validation_.valid)
				{
					this->confirm_deck_and_enter_gauntlet();
				}
				else
				{
					this->apply_auto_build();
				}
			}
			else if (ui.is_pressed(UiNavAction::confirm))
			{
				if (this->deck_focus_zone_ == 3)
				{
					if (this->deck_header_focus_ == 0)
					{
						this->open_export_modal();
					}
					else if (this->deck_header_focus_ == 1)
					{
						this->abandon_modal_focus_ = 0;
						this->abandon_modal_open_ = true;
						this->session_->audio.play_sfx(SfxId::ui_tap);
						this->session_->announce_accessibility("Abandon run confirmation", true);
					}
					else
					{
						this->run_.player_deck = this->deck_entries_;
						this->save_limited_resume();
						this->session_->stop_rumble();
						this->session_->audio.play_sfx(SfxId::ui_back);
						announce_guard.active = false;
						this->context()->pop();
						return;
					}
				}
				else if (this->deck_focus_zone_ == 0)
				{
					if (this->deck_curve_focus_ < 7u)
					{
						this->toggle_mv_bucket(static_cast<int>(this->deck_curve_focus_));
					}
					else if (this->deck_curve_focus_ == 7u)
					{
						this->stats_modal_focus_ = 0;
						this->stats_modal_open_ = true;
						this->session_->audio.play_sfx(SfxId::ui_tap);
						this->session_->announce_accessibility("Limited Deck Stats modal opened", false);
					}
					else
					{
						this->apply_auto_build();
					}
				}
				else if (this->deck_focus_zone_ == 1)
				{
					if (this->deck_bar_focus_ == 0) this->cycle_sort_mode();
					else this->open_filter_sheet();
				}
				else if (visible > 0)
				{
					const std::string& cid = this->filtered_card_ids_[start + this->deck_cursor_row_];
					if (this->deck_mode_ == DeckListMode::deck)
					{
						this->remove_card_from_deck(cid);
					}
					else
					{
						this->add_card_to_deck(cid);
					}
				}
				else if (this->validation_.valid)
				{
					this->confirm_deck_and_enter_gauntlet();
				}
			}
		}
		else if (this->view_ == View::gauntlet)
		{
			const bool has_prize = this->run_.finished && !this->session_->save.pending_bonus_boosters.empty();
			const int count = this->gauntlet_focus_count();
			this->clamp_gauntlet_focus();

			if (ui.is_pressed(UiNavAction::up) || ui.is_pressed(UiNavAction::left))
			{
				this->gauntlet_focus_ = (this->gauntlet_focus_ + count - 1) % count;
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (ui.is_pressed(UiNavAction::down) || ui.is_pressed(UiNavAction::right))
			{
				this->gauntlet_focus_ = (this->gauntlet_focus_ + 1) % count;
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (ui.is_pressed(UiNavAction::start))
			{
				if (this->run_.finished)
				{
					this->clear_limited_resume();
					this->has_active_run_ = false;
					this->view_ = View::launcher;
					this->session_->audio.play_sfx(SfxId::ui_tap);
				}
				else
				{
					this->launch_current_round();
				}
			}
			else if (ui.is_pressed(UiNavAction::confirm))
			{
				if (this->gauntlet_focus_ == 0)
				{
					if (this->run_.finished)
					{
						this->clear_limited_resume();
						this->has_active_run_ = false;
						this->view_ = View::launcher;
						this->session_->audio.play_sfx(SfxId::ui_tap);
					}
					else
					{
						this->launch_current_round();
					}
				}
				else if (this->gauntlet_focus_ == 1)
				{
					this->open_export_modal();
				}
				else if (!this->run_.finished)
				{
					if (this->gauntlet_focus_ == 2)
					{
						this->enter_between_round_edit_deck();
					}
					else if (this->gauntlet_focus_ == 3)
					{
						this->abandon_modal_focus_ = 0;
						this->abandon_modal_open_ = true;
						this->session_->audio.play_sfx(SfxId::ui_tap);
						this->session_->announce_accessibility("Abandon run confirmation", true);
					}
					else
					{
						this->save_limited_resume();
						this->session_->stop_rumble();
						this->session_->audio.play_sfx(SfxId::ui_back);
						announce_guard.active = false;
						this->context()->pop();
						return;
					}
				}
				else if (has_prize && this->gauntlet_focus_ == 2)
				{
					this->open_prize_pack();
				}
				else
				{
					this->clear_limited_resume();
					this->session_->stop_rumble();
					this->session_->audio.play_sfx(SfxId::ui_back);
					announce_guard.active = false;
					this->context()->pop();
					return;
				}
			}
		}
	}

	std::string LimitedState::describe_current_focus() const
	{
		if (this->session_ == nullptr)
		{
			return {};
		}
		if (this->inspected_card_id_.has_value())
		{
			if (const rules::CardDef* def =
				world::find_card(this->session_->pack, *this->inspected_card_id_))
			{
				return "Inspecting " + def->name;
			}
			return "Card inspector";
		}
		if (this->export_modal_open_)
		{
			if (this->export_modal_focus_ == 0)
			{
				return "Slot " + std::to_string(this->export_slot_index_ + 1);
			}
			if (this->export_modal_focus_ == 1)
			{
				return "Save to Slot " + std::to_string(this->export_slot_index_ + 1);
			}
			if (this->export_modal_focus_ == 2) return "Copy MC2 Code";
			return "Close";
		}
		if (this->abandon_modal_open_)
		{
			return (this->abandon_modal_focus_ == 0) ? "Keep run" : "Drop run";
		}
		if (this->overwrite_modal_open_)
		{
			return (this->overwrite_modal_focus_ == 0) ? "Keep saved run" : "Replace saved run";
		}
		if (this->stats_modal_open_)
		{
			if (this->stats_modal_focus_ == 0) return "Auto-Build";
			if (this->stats_modal_focus_ == 1) return "Close stats";
			const int bucket = this->stats_modal_focus_ - 2;
			return (bucket < 6)
				? ("Mana curve " + std::to_string(bucket))
				: "Mana curve 6 plus";
		}

		switch (this->view_)
		{
		case View::launcher:
		{
			const bool has_cubes = !this->session_->pack.limited_cubes.empty();
			if (this->launcher_focus_ == 0) return "Play Sealed";
			if (this->launcher_focus_ == 1) return "Play Draft";
			if (this->launcher_focus_ == 2) return "Back";
			if (this->launcher_focus_ == 3) return "Phantom mode";
			if (this->launcher_focus_ == 4) return "Keeper mode";
			if (has_cubes)
			{
				const world::LimitedCubeDef* cube = this->selected_cube();
				return (cube != nullptr) ? ("Cube " + cube->name) : "Pool Standard";
			}
			return "Back";
		}
		case View::drafting:
		{
			const auto& pack_cards = this->run_.current_packs[0];
			if (this->draft_selected_index_.has_value() &&
				*this->draft_selected_index_ < pack_cards.size())
			{
				if (const rules::CardDef* def =
					world::find_card(this->session_->pack, pack_cards[*this->draft_selected_index_]))
				{
					return "Pick " + def->name;
				}
			}
			return "Draft pack";
		}
		case View::deck_building:
		{
			if (this->deck_focus_zone_ == 3)
			{
				if (this->deck_header_focus_ == 0) return "Export deck";
				if (this->deck_header_focus_ == 1) return "Drop run";
				return "Back";
			}
			if (this->deck_focus_zone_ == 0)
			{
				if (this->deck_curve_focus_ < 6u)
				{
					return "Mana curve " + std::to_string(this->deck_curve_focus_);
				}
				if (this->deck_curve_focus_ == 6u) return "Mana curve 6 plus";
				if (this->deck_curve_focus_ == 7u) return "Deck stats";
				return "Auto-Build";
			}
			if (this->deck_focus_zone_ == 1)
			{
				return (this->deck_bar_focus_ == 0) ? "Sort cards" : "Filter cards";
			}
			const std::size_t idx = this->deck_page_ * deck_rows_per_page + this->deck_cursor_row_;
			if (idx < this->filtered_card_ids_.size())
			{
				if (const rules::CardDef* def =
					world::find_card(this->session_->pack, this->filtered_card_ids_[idx]))
				{
					return def->name + " (" + std::to_string(this->count_in_deck(def->id)) + ")";
				}
			}
			return "Card list empty";
		}
		case View::gauntlet:
		{
			const bool has_prize = this->run_.finished &&
				!this->session_->save.pending_bonus_boosters.empty();
			const int gcount = this->gauntlet_focus_count();
			const int gfocus = std::clamp(this->gauntlet_focus_, 0, gcount - 1);
			if (gfocus == 0) return this->run_.finished ? "New Run" : "Play Match";
			if (gfocus == 1) return "Export deck";
			if (!this->run_.finished)
			{
				if (gfocus == 2) return "Edit deck";
				if (gfocus == 3) return "Drop run";
				return "Back";
			}
			if (has_prize && gfocus == 2) return "Open Prize Pack";
			return "Back";
		}
		}
		return {};
	}

	void LimitedState::announce_focus_if_changed(bool show_focus_ring) noexcept
	{
		if (this->session_ == nullptr)
		{
			return;
		}
		try
		{
			if (!show_focus_ring)
			{
				this->last_aria_focus_.clear();
				return;
			}
			const std::string desc = this->describe_current_focus();
			if (!desc.empty() && desc != this->last_aria_focus_)
			{
				this->last_aria_focus_ = desc;
				this->session_->announce_accessibility(desc, false);
			}
		}
		catch (...)
		{
		}
	}

	void LimitedState::handle_long_press(const labrador::Vector2F& pos)
	{
		if (this->inspected_card_id_.has_value() || this->abandon_modal_open_ ||
			this->overwrite_modal_open_ || this->export_modal_open_ || this->stats_modal_open_)
		{
			return;
		}
		if (this->view_ == View::drafting)
		{
			const std::string cid = this->draft_card_id_at(pos);
			if (!cid.empty())
			{
				this->open_inspector(cid);
			}
		}
		else if (this->view_ == View::deck_building)
		{
			const std::string cid = this->deck_card_id_at(pos);
			if (!cid.empty())
			{
				this->open_inspector(cid);
			}
		}
	}

	void LimitedState::handle_tap(const labrador::Vector2F& pos)
	{
		if (this->inspected_card_id_.has_value())
		{
			this->close_inspector();
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}
		if (this->export_modal_open_)
		{
			this->handle_export_tap(pos);
			return;
		}
		if (this->abandon_modal_open_)
		{
			this->handle_abandon_tap(pos);
			return;
		}
		if (this->overwrite_modal_open_)
		{
			this->handle_overwrite_tap(pos);
			return;
		}
		if (this->filter_sheet_.is_open())
		{
			const FilterSheetAction act = this->filter_sheet_.handle_tap(
				pos, this->view_height_, this->filter_, this->filter_sheet_options());
			if (act == FilterSheetAction::changed)
			{
				this->deck_page_ = 0;
				this->rebuild_filtered_cards();
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.75f);
			}
			else if (act == FilterSheetAction::closed)
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
			}
			return;
		}
		if (this->stats_modal_open_)
		{
			for (std::size_t i = 0; i < 7; ++i)
			{
				if (contains(limited_stats_curve_bar_hit_rect(i), pos))
				{
					this->toggle_mv_bucket(static_cast<int>(i));
					return;
				}
			}
			if (contains(stats_auto_btn, pos))
			{
				this->stats_modal_open_ = false;
				this->apply_auto_build();
				return;
			}
			if (contains(stats_close_btn, pos) || !contains(stats_modal_rect, pos))
			{
				this->stats_modal_open_ = false;
				this->session_->audio.play_sfx(SfxId::ui_back);
				return;
			}
			return;
		}

		switch (this->view_)
		{
		case View::launcher:
			this->handle_launcher_tap(pos);
			break;
		case View::drafting:
			this->handle_draft_tap(pos);
			break;
		case View::deck_building:
			this->handle_deck_tap(pos);
			break;
		case View::gauntlet:
			this->handle_gauntlet_tap(pos);
			break;
		}
	}

	void LimitedState::handle_abandon_tap(const labrador::Vector2F& pos)
	{
		if (contains(abandon_confirm_btn, pos))
		{
			this->abandon_run();
			return;
		}
		if (contains(abandon_keep_btn, pos) || !contains(abandon_modal_rect, pos))
		{
			this->abandon_modal_open_ = false;
			this->session_->audio.play_sfx(SfxId::ui_back);
		}
	}

	void LimitedState::handle_overwrite_tap(const labrador::Vector2F& pos)
	{
		if (contains(abandon_confirm_btn, pos))
		{
			const world::LimitedFormat fmt = this->pending_start_format_;
			this->overwrite_modal_open_ = false;
			this->start_new_run(fmt, true);
			return;
		}
		if (contains(abandon_keep_btn, pos) || !contains(abandon_modal_rect, pos))
		{
			this->overwrite_modal_open_ = false;
			this->session_->audio.play_sfx(SfxId::ui_back);
		}
	}

	void LimitedState::handle_export_tap(const labrador::Vector2F& pos)
	{
		if (contains(export_slot_prev_btn, pos))
		{
			this->step_export_slot(-1);
			return;
		}
		if (contains(export_slot_next_btn, pos))
		{
			this->step_export_slot(1);
			return;
		}
		if (contains(export_save_slot_btn, pos))
		{
			this->export_to_constructed_slot();
			return;
		}
		if (contains(export_copy_mc2_btn, pos))
		{
			this->export_to_mc2_code();
			return;
		}
		if (contains(export_close_btn, pos) || !contains(export_modal_rect, pos))
		{
			this->close_export_modal();
		}
	}

	void LimitedState::handle_launcher_tap(const labrador::Vector2F& pos)
	{
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const bool has_cubes = !this->session_->pack.limited_cubes.empty();
		if (contains(offset_rect_y(launcher_back_btn, eh), pos))
		{
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->context()->pop();
			return;
		}
		if (contains(launcher_phantom_rect(has_cubes), pos))
		{
			this->set_keeper_mode(false);
			return;
		}
		if (contains(launcher_keeper_rect(has_cubes), pos))
		{
			this->set_keeper_mode(true);
			return;
		}
		if (has_cubes && contains(launcher_cube_btn, pos))
		{
			this->cycle_selected_cube(1);
			return;
		}
		if (contains(offset_rect_y(launcher_sealed_btn, eh), pos) ||
			contains(launcher_sealed_card, pos))
		{
			this->start_new_run(world::LimitedFormat::sealed);
			return;
		}
		if (contains(offset_rect_y(launcher_draft_btn, eh), pos) ||
			contains(launcher_draft_card, pos))
		{
			this->start_new_run(world::LimitedFormat::draft);
		}
	}

	void LimitedState::handle_draft_tap(const labrador::Vector2F& pos)
	{
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		if (contains(draft_back_btn, pos))
		{
			this->save_limited_resume();
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->context()->pop();
			return;
		}
		if (contains(draft_drop_btn, pos))
		{
			this->abandon_modal_open_ = true;
			this->abandon_modal_focus_ = 0;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->session_->announce_accessibility("Abandon run confirmation", true);
			return;
		}
		if (contains(offset_rect_y(draft_prev_btn, eh), pos))
		{
			this->step_draft_page(-1);
			return;
		}
		if (contains(offset_rect_y(draft_next_btn, eh), pos))
		{
			this->step_draft_page(1);
			return;
		}
		if (contains(offset_rect_y(draft_info_btn, eh), pos))
		{
			if (this->draft_selected_index_.has_value() &&
				*this->draft_selected_index_ < this->run_.current_packs[0].size())
			{
				this->open_inspector(this->run_.current_packs[0][*this->draft_selected_index_]);
			}
			return;
		}
		if (contains(offset_rect_y(draft_pick_btn, eh), pos))
		{
			this->confirm_draft_pick();
			return;
		}

		const auto& pack_cards = this->run_.current_packs[0];
		const std::size_t start = this->draft_page_ * draft_cards_per_page;
		const std::size_t end = std::min(start + draft_cards_per_page, pack_cards.size());
		for (std::size_t i = start; i < end; ++i)
		{
			if (contains(draft_card_rect(i - start, eh), pos))
			{
				if (this->draft_selected_index_.has_value() &&
					*this->draft_selected_index_ == i)
				{
					this->open_inspector(pack_cards[i]);
				}
				else
				{
					this->draft_selected_index_ = i;
					this->session_->audio.play_sfx(SfxId::ui_tap);
				}
				return;
			}
		}
	}

	void LimitedState::handle_deck_tap(const labrador::Vector2F& pos)
	{
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		if (contains(deck_back_btn, pos))
		{
			this->run_.player_deck = this->deck_entries_;
			this->save_limited_resume();
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->context()->pop();
			return;
		}
		if (contains(deck_export_btn, pos))
		{
			this->open_export_modal();
			return;
		}
		if (contains(deck_drop_btn, pos))
		{
			this->abandon_modal_open_ = true;
			this->abandon_modal_focus_ = 0;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->session_->announce_accessibility("Abandon run confirmation", true);
			return;
		}
		if (contains(deck_stats_btn, pos))
		{
			this->stats_modal_focus_ = 0;
			this->stats_modal_open_ = true;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->session_->announce_accessibility("Limited Deck Stats modal opened", false);
			return;
		}
		if (contains(deck_auto_btn, pos))
		{
			this->apply_auto_build();
			return;
		}
		for (std::size_t i = 0; i < 7; ++i)
		{
			if (contains(deck_curve_bar_hit_rect(i), pos))
			{
				this->toggle_mv_bucket(static_cast<int>(i));
				return;
			}
		}
		for (const LandTileLayout& tile : this->land_tiles_)
		{
			if (contains(tile.minus_rect, pos))
			{
				this->remove_card_from_deck(tile.card_id);
				return;
			}
			if (contains(tile.plus_rect, pos))
			{
				this->add_card_to_deck(tile.card_id);
				return;
			}
		}
		if (contains(deck_tab_btn, pos))
		{
			this->set_deck_list_mode(DeckListMode::deck);
			return;
		}
		if (contains(deck_pool_tab_btn, pos))
		{
			this->set_deck_list_mode(DeckListMode::pool);
			return;
		}
		if (contains(deck_color_filter_rect(0), pos))
		{
			this->clear_color_filter();
			return;
		}
		for (std::size_t c = 0; c < 7; ++c)
		{
			if (contains(deck_color_filter_rect(c + 1), pos))
			{
				this->toggle_color_bit(static_cast<std::uint8_t>(1u << c));
				return;
			}
		}
		if (contains(deck_sort_btn, pos))
		{
			this->cycle_sort_mode();
			return;
		}
		if (contains(deck_filter_sheet_btn, pos))
		{
			this->open_filter_sheet();
			return;
		}
		if (contains(offset_rect_y(deck_prev_btn, eh), pos))
		{
			this->step_deck_page(-1);
			return;
		}
		if (contains(offset_rect_y(deck_next_btn, eh), pos))
		{
			this->step_deck_page(1);
			return;
		}
		if (contains(offset_rect_y(deck_play_btn, eh), pos))
		{
			this->confirm_deck_and_enter_gauntlet();
			return;
		}

		if (contains(expand_rect_h(deck_list_clip, eh), pos))
		{
			const std::size_t start = this->deck_page_ * deck_rows_per_page;
			const std::size_t end = std::min(start + deck_rows_per_page, this->filtered_card_ids_.size());
			for (std::size_t i = start; i < end; ++i)
			{
				const labrador::RectangleF row = deck_row_rect(i - start);
				if (!contains(row, pos))
				{
					continue;
				}
				const std::string& cid = this->filtered_card_ids_[i];
				if (contains(row_minus_rect(row), pos))
				{
					this->remove_card_from_deck(cid);
					return;
				}
				if (contains(row_plus_rect(row), pos))
				{
					this->add_card_to_deck(cid);
					return;
				}
				this->open_inspector(cid);
				return;
			}
		}
	}

	void LimitedState::handle_gauntlet_tap(const labrador::Vector2F& pos)
	{
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		if (contains(offset_rect_y(gauntlet_back_btn, eh), pos))
		{
			if (!this->run_.finished)
			{
				this->save_limited_resume();
			}
			else
			{
				this->clear_limited_resume();
			}
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->context()->pop();
			return;
		}
		if (contains(gauntlet_export_rect(this->run_.finished), pos))
		{
			this->open_export_modal();
			return;
		}
		if (!this->run_.finished && contains(gauntlet_edit_btn, pos))
		{
			this->enter_between_round_edit_deck();
			return;
		}
		if (!this->run_.finished && contains(gauntlet_drop_btn, pos))
		{
			this->abandon_modal_open_ = true;
			this->abandon_modal_focus_ = 0;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->session_->announce_accessibility("Abandon run confirmation", true);
			return;
		}
		if (this->run_.finished &&
			!this->session_->save.pending_bonus_boosters.empty() &&
			contains(offset_rect_y(gauntlet_prize_btn, eh), pos))
		{
			this->open_prize_pack();
			return;
		}
		if (contains(offset_rect_y(gauntlet_action_btn, eh), pos))
		{
			if (this->run_.finished)
			{
				this->clear_limited_resume();
				this->has_active_run_ = false;
				this->view_ = View::launcher;
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else
			{
				this->launch_current_round();
			}
		}
	}

	void LimitedState::draw(labrador::Renderer& renderer) const
	{
		renderer.set_view_count(1);
		labrador::DrawList list = renderer.view(0);
		if (!list.valid() || this->session_ == nullptr)
		{
			return;
		}
		const labrador::RenderResources& resources = *this->session_->app->render_resources();
		const PaletteColours pal = this->session_->effective_palette();
		const float ring_pulse = this->session_->save.reduce_motion ? 0.0f : this->anim_time_;

		list.set_viewport(this->viewport_);
		list.set_camera(this->camera_);
		list.set_filter(labrador::TextureFilter::point);
		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
			pal.bg);

		switch (this->view_)
		{
		case View::launcher:
			this->draw_launcher(list, resources);
			break;
		case View::drafting:
			this->draw_draft(list, resources);
			break;
		case View::deck_building:
			this->draw_deck_builder(list, resources);
			break;
		case View::gauntlet:
			this->draw_gauntlet(list, resources);
			break;
		}

		if (this->stats_modal_open_)
		{
			this->draw_stats_modal(list, resources);
		}
		if (this->filter_sheet_.is_open())
		{
			this->filter_sheet_.draw(
				list,
				resources,
				route_accessible_font(this->session_->mono_font),
				route_accessible_font(this->session_->small_font),
				pal,
				this->filter_,
				this->filter_sheet_options(),
				static_cast<int>(this->filtered_card_ids_.size()),
				this->view_height_,
				this->session_->last_ui_input().show_focus_ring(),
				ring_pulse);
		}
		if (this->abandon_modal_open_)
		{
			this->draw_abandon_modal(list, resources);
		}
		if (this->overwrite_modal_open_)
		{
			this->draw_overwrite_modal(list, resources);
		}
		if (this->export_modal_open_)
		{
			this->draw_export_modal(list, resources);
		}
		if (this->inspected_card_id_.has_value())
		{
			if (const rules::CardDef* def =
				world::find_card(this->session_->pack, *this->inspected_card_id_))
			{
				draw_card_inspector_overlay(
					list,
					resources,
					this->session_->title_font,
					this->session_->mono_font,
					this->session_->small_font,
					*def,
					nullptr,
					this->inspected_wrapped_rules_,
					this->inspected_wrapped_flavor_,
					pal,
					true,
					"Tap anywhere / Esc to close",
					&this->session_->assets,
					{},
					nullptr,
					nullptr,
					{},
					this->view_height_);
			}
		}

		this->draw_toast(list, resources);
	}

	void LimitedState::draw_launcher(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours pal = this->session_->effective_palette();
		const labrador::FontHandle title = this->session_->title_font;
		const labrador::FontHandle mono = this->session_->mono_font;
		const labrador::FontHandle small = this->session_->small_font;
		const labrador::FontHandle eff_small = route_accessible_font(small);
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const world::PackData& pack = this->session_->pack;
		const world::CampaignSave& save = this->session_->save;
		const float ring_pulse = save.reduce_motion ? 0.0f : this->anim_time_;
		const bool has_cubes = !pack.limited_cubes.empty();
		const world::LimitedCubeDef* cube = this->selected_cube();

		draw_panel(list, launcher_header, pal.accent, pal.panel, 2.0f);
		draw_foil_shimmer(list, launcher_header, this->anim_time_, save.reduce_motion);
		draw_centered_text(list, resources, title,
			labrador::RectangleF(12.0f, 12.0f, 264.0f, 22.0f),
			"LIMITED GAUNTLET", pal.accent);
		std::string subtitle = this->keeper_mode_
			? "KEEPER POD  |  KEEP ALL CARDS"
			: "FREE ENTRY  |  PHANTOM POD";
		if (cube != nullptr)
		{
			subtitle = std::string(this->keeper_mode_ ? "KEEPER  |  CUBE: " : "PHANTOM  |  CUBE: ") +
				cube->name;
		}
		draw_centered_text(list, resources, eff_small,
			labrador::RectangleF(12.0f, 35.0f, 264.0f, 14.0f),
			truncate_text(resources, eff_small, subtitle, 258.0f),
			this->keeper_mode_ ? pal.success : pal.text_muted);
		const std::string stats_line =
			"TROPHIES: " + std::to_string(save.limited_trophies) +
			"  |  BEST: " + std::to_string(save.best_limited_wins) + "/3" +
			"  |  RUNS: " + std::to_string(save.limited_runs_completed);
		draw_centered_text(list, resources, eff_small,
			labrador::RectangleF(12.0f, 52.0f, 264.0f, 16.0f),
			truncate_text(resources, eff_small, stats_line, 260.0f), pal.text);

		// PHANTOM / KEEPER toggle + optional Cube selector pill
		const labrador::RectangleF phantom_rect = launcher_phantom_rect(has_cubes);
		const labrador::RectangleF keeper_rect = launcher_keeper_rect(has_cubes);
		draw_button(list, resources, small, phantom_rect, "PHANTOM", pal,
			true, !this->keeper_mode_, !this->keeper_mode_);
		draw_button(list, resources, small, keeper_rect, "KEEPER", pal,
			true, this->keeper_mode_, this->keeper_mode_);
		if (has_cubes)
		{
			const std::string cube_lbl = (cube != nullptr) ? ("CUBE: " + cube->name) : "POOL: STD";
			draw_button(list, resources, small, launcher_cube_btn,
				truncate_text(resources, small, cube_lbl, launcher_cube_btn.width - 8.0f),
				pal, true, cube != nullptr, false);
		}

		const int sealed_cards = this->active_launcher_sealed_size();
		const int draft_packs = this->active_launcher_pack_count();
		const int draft_size = this->active_launcher_pack_size();
		const int sealed_fee = world::limited_keeper_entry_fee(pack, world::LimitedFormat::sealed);
		const int draft_fee = world::limited_keeper_entry_fee(pack, world::LimitedFormat::draft);
		const bool can_sealed = !this->keeper_mode_ ||
			world::can_start_keeper_limited(save, pack, world::LimitedFormat::sealed);
		const bool can_draft = !this->keeper_mode_ ||
			world::can_start_keeper_limited(save, pack, world::LimitedFormat::draft);

		// Sealed card
		draw_panel(list, launcher_sealed_card, this->keeper_mode_ ? pal.success : pal.accent, pal.panel, 2.0f);
		draw_ui_text(list, mono, "SEALED POOL",
			labrador::Vector2F(20.0f, 115.0f), this->keeper_mode_ ? pal.success : pal.accent);
		draw_panel(list, labrador::RectangleF(196.0f, 114.0f, 72.0f, 17.0f),
			pal.border, pal.panel_alt, 1.0f);
		draw_centered_text(list, resources, eff_small,
			labrador::RectangleF(196.0f, 114.0f, 72.0f, 17.0f),
			truncate_text(resources, eff_small, std::to_string(sealed_cards) + " CARDS", 68.0f),
			pal.text);
		const std::string sealed_line2 = this->keeper_mode_
			? (sealed_fee > 0
				? ("Keep all cards! Fee: " + std::to_string(sealed_fee) + " " + pack.currency_name)
				: "Keep all cards! Free keeper pool.")
			: ("Open a " + std::to_string(sealed_cards) + "-card phantom pool.");
		draw_ui_text(list, eff_small,
			truncate_text(resources, eff_small, sealed_line2, 248.0f),
			labrador::Vector2F(20.0f, 139.0f), pal.text);
		draw_ui_text(list, eff_small,
			truncate_text(resources, eff_small,
				"Build a " + std::to_string(pack.min_deck_size) + "+ card deck with unlimited", 248.0f),
			labrador::Vector2F(20.0f, 155.0f), pal.text_muted);
		draw_ui_text(list, eff_small,
			truncate_text(resources, eff_small,
				(cube != nullptr && cube->singleton)
					? "basic lands. Singleton cube!"
					: "basic lands. 3-round gauntlet.",
				248.0f),
			labrador::Vector2F(20.0f, 171.0f), pal.text_muted);
		const std::string sealed_cta = this->keeper_mode_
			? ("KEEPER SEALED (" + std::to_string(sealed_fee) + ")")
			: "PLAY SEALED (FREE)";
		draw_button(list, resources, mono, launcher_sealed_cta,
			truncate_text(resources, mono, sealed_cta, launcher_sealed_cta.width - 10.0f),
			pal, can_sealed, false, can_sealed);

		// Draft card
		draw_panel(list, launcher_draft_card, pal.border, pal.panel, 2.0f);
		draw_ui_text(list, mono, "4-SEAT DRAFT",
			labrador::Vector2F(20.0f, 243.0f), pal.text);
		draw_panel(list, labrador::RectangleF(196.0f, 242.0f, 72.0f, 17.0f),
			pal.border, pal.panel_alt, 1.0f);
		draw_centered_text(list, resources, eff_small,
			labrador::RectangleF(196.0f, 242.0f, 72.0f, 17.0f),
			truncate_text(resources, eff_small,
				std::to_string(draft_packs) + "x" + std::to_string(draft_size) + " PACKS", 68.0f),
			pal.accent);
		const std::string draft_line2 = this->keeper_mode_
			? (draft_fee > 0
				? ("Keep drafted cards! Fee: " + std::to_string(draft_fee) + " " + pack.currency_name)
				: "Keep drafted cards! Free entry.")
			: ("Draft " + std::to_string(draft_packs) + " packs of " +
				std::to_string(draft_size) + " vs 3 AI seats.");
		draw_ui_text(list, eff_small,
			truncate_text(resources, eff_small, draft_line2, 248.0f),
			labrador::Vector2F(20.0f, 267.0f), pal.text);
		const std::string draft_line3 = (cube != nullptr && !cube->description.empty())
			? cube->description
			: "3 color-aware AI seats (L/R/L).";
		draw_ui_text(list, eff_small,
			truncate_text(resources, eff_small, draft_line3, 248.0f),
			labrador::Vector2F(20.0f, 283.0f), pal.text_muted);
		draw_ui_text(list, eff_small,
			truncate_text(resources, eff_small, "Battle your pod in 3 rounds.", 248.0f),
			labrador::Vector2F(20.0f, 299.0f), pal.text_muted);
		const std::string draft_cta = this->keeper_mode_
			? ("KEEPER DRAFT (" + std::to_string(draft_fee) + ")")
			: "PLAY DRAFT (FREE)";
		draw_button(list, resources, mono, launcher_draft_cta,
			truncate_text(resources, mono, draft_cta, launcher_draft_cta.width - 10.0f),
			pal, can_draft, false, can_draft);

		// Rewards panel
		draw_panel(list, launcher_reward_panel, pal.border, pal.panel_alt, 1.5f);
		draw_centered_text(list, resources, mono,
			labrador::RectangleF(16.0f, 372.0f, 256.0f, 18.0f),
			this->keeper_mode_ ? "KEEPER REWARDS" : "GAUNTLET REWARDS", pal.accent);
		const std::string rwd_line =
			"R1: +" + std::to_string(world::limited_round_reward_currency(this->keeper_mode_, 0)) +
			"   R2: +" + std::to_string(world::limited_round_reward_currency(this->keeper_mode_, 1)) +
			"   R3: +" + std::to_string(world::limited_round_reward_currency(this->keeper_mode_, 2)) +
			" " + pack.currency_name;
		draw_centered_text(list, resources, eff_small,
			labrador::RectangleF(16.0f, 394.0f, 256.0f, 15.0f),
			truncate_text(resources, eff_small, rwd_line, 250.0f),
			pal.text);
		draw_centered_text(list, resources, eff_small,
			labrador::RectangleF(16.0f, 411.0f, 256.0f, 15.0f),
			truncate_text(resources, eff_small,
				this->keeper_mode_
					? "3-0 SWEEP: TROPHY + 2 PRIZE BOOSTERS"
					: "3-0 SWEEP: TROPHY + PRIZE BOOSTER",
				250.0f),
			pal.success);
		draw_centered_text(list, resources, eff_small,
			labrador::RectangleF(16.0f, 428.0f, 256.0f, 14.0f),
			truncate_text(resources, eff_small,
				this->launcher_has_saved_resume_
					? this->launcher_saved_resume_note_
					: (this->keeper_mode_
						? "DUPLICATES REFUND COINS + SHARDS"
						: "AUTO-SAVES BETWEEN PICKS & ROUNDS"),
				250.0f),
			this->launcher_has_saved_resume_ ? pal.accent : pal.text_muted);

		draw_button(list, resources, mono, offset_rect_y(launcher_back_btn, eh), "BACK", pal);
		draw_button(list, resources, mono, offset_rect_y(launcher_sealed_btn, eh),
			"SEALED", pal, can_sealed, false, can_sealed);
		draw_button(list, resources, mono, offset_rect_y(launcher_draft_btn, eh),
			"DRAFT", pal, can_draft, false, can_draft);

		if (this->session_->last_ui_input().show_focus_ring() &&
			!this->export_modal_open_ && !this->abandon_modal_open_ &&
			!this->overwrite_modal_open_)
		{
			if (this->launcher_focus_ == 0)
			{
				draw_focus_ring(list, launcher_sealed_card, pal, ring_pulse);
			}
			else if (this->launcher_focus_ == 1)
			{
				draw_focus_ring(list, launcher_draft_card, pal, ring_pulse);
			}
			else if (this->launcher_focus_ == 2)
			{
				draw_focus_ring(list, offset_rect_y(launcher_back_btn, eh), pal, ring_pulse);
			}
			else if (this->launcher_focus_ == 3)
			{
				draw_focus_ring(list, phantom_rect, pal, ring_pulse);
			}
			else if (this->launcher_focus_ == 4)
			{
				draw_focus_ring(list, keeper_rect, pal, ring_pulse);
			}
			else if (has_cubes)
			{
				draw_focus_ring(list, launcher_cube_btn, pal, ring_pulse);
			}
		}
	}

	void LimitedState::draw_draft(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours pal = this->session_->effective_palette();
		const labrador::FontHandle mono = this->session_->mono_font;
		const labrador::FontHandle small = this->session_->small_font;
		const labrador::FontHandle eff_small = route_accessible_font(small);
		const float ring_pulse = this->session_->save.reduce_motion ? 0.0f : this->anim_time_;
		const float eh = std::max(0.0f, this->view_height_ - logical_height);

		// Header bar
		draw_panel(list, draft_header_box, pal.accent, pal.panel, 1.5f);
		const std::string pack_label =
			"Pack " + std::to_string(this->run_.pack_index + 1) + "/" +
			std::to_string(this->active_run_pack_count()) +
			" Pick " + std::to_string(this->run_.pick_index + 1) + "/" +
			std::to_string(this->active_run_pack_size());
		draw_ui_text(list, mono,
			truncate_text(resources, mono, pack_label, 142.0f),
			labrador::Vector2F(12.0f, 8.0f), pal.accent);
		const bool pass_left = (this->run_.pack_index % 2) == 0;
		std::string pass_line =
			std::string(pass_left ? "PASS L" : "PASS R") + "  |  " +
			std::to_string(this->run_.current_packs[0].size()) + " LEFT";
		if (this->run_.is_keeper)
		{
			pass_line += " | KEEP";
		}
		draw_ui_text(list, eff_small,
			truncate_text(resources, eff_small, pass_line, 142.0f),
			labrador::Vector2F(12.0f, 25.0f),
			this->run_.is_keeper ? pal.success : pal.text_muted);

		draw_button(list, resources, small, draft_drop_btn, "DROP", pal);
		draw_button(list, resources, small, draft_back_btn, "BACK", pal);

		// Card grid panel
		draw_panel(list, expand_rect_h(draft_grid_panel, eh), pal.border, pal.panel_alt, 1.5f);
		const auto& pack_cards = this->run_.current_packs[0];
		if (pack_cards.empty())
		{
			draw_centered_text(list, resources, eff_small,
				expand_rect_h(draft_grid_panel, eh), "No cards in pack", pal.text_muted);
		}
		else
		{
			const std::size_t start = this->draft_page_ * draft_cards_per_page;
			const std::size_t end = std::min(start + draft_cards_per_page, pack_cards.size());
			for (std::size_t i = start; i < end; ++i)
			{
				const rules::CardDef* def = world::find_card(this->session_->pack, pack_cards[i]);
				if (def == nullptr)
				{
					continue;
				}
				const labrador::RectangleF rect = draft_card_rect(i - start, eh);
				const bool selected = this->draft_selected_index_.has_value() &&
					(*this->draft_selected_index_ == i);
				const labrador::Colour accent = card_accent_colour(*def, pal);
				const labrador::Colour rcol = rarity_colour(def->rarity, pal);
				const labrador::Colour border = selected ? pal.accent : rcol;

				draw_panel(list, rect, border, selected ? pal.panel_alt : pal.panel,
					selected ? 2.5f : 1.5f);

				// Top color strip + name + mana cost
				const labrador::RectangleF hdr(rect.x + 2.0f, rect.y + 2.0f, rect.width - 4.0f, 18.0f);
				list.draw_rect(hdr, accent.premultiplied(0.32f));
				const float name_max_w = (def->type == rules::CardType::land)
					? (rect.width - 12.0f)
					: (rect.width - 38.0f);
				draw_ui_text(list, eff_small,
					truncate_text(resources, eff_small, def->name, name_max_w),
					labrador::Vector2F(rect.x + 5.0f, rect.y + 5.0f), pal.text);
				if (def->type != rules::CardType::land)
				{
					draw_mana_cost(list, resources, small,
						rect.x + rect.width - 5.0f, rect.y + 11.0f,
						def->cost, pal, 4.0f);
				}

				// Art box
				const float art_h = std::max(44.0f, rect.height - 58.0f);
				const labrador::RectangleF art_box(rect.x + 4.0f, rect.y + 22.0f, rect.width - 8.0f, art_h);
				draw_panel(list, art_box, pal.border, pal.bg, 1.0f);
				const bool drew_art = this->session_->assets.draw_card_art(
					list, resources, def->art,
					labrador::RectangleF(art_box.x + 1.0f, art_box.y + 1.0f,
						art_box.width - 2.0f, art_box.height - 2.0f));
				if (!drew_art)
				{
					draw_centered_text(list, resources, eff_small, art_box,
						compact_card_meta_text(*def), accent);
				}

				// Meta & rarity strip
				const float meta_y = rect.y + 24.0f + art_h;
				draw_ui_text(list, eff_small,
					truncate_text(resources, eff_small, compact_card_meta_text(*def), rect.width - 24.0f),
					labrador::Vector2F(rect.x + 5.0f, meta_y), pal.text);
				const std::string r_tag = rarity_letter(def->rarity);
				draw_centered_text(list, resources, small,
					labrador::RectangleF(rect.x + rect.width - 18.0f, meta_y - 1.0f, 14.0f, 12.0f),
					r_tag, rcol);

				// Bottom hint / effect line
				const std::string hint = selected
					? "TAP AGAIN: INFO"
					: format_card_effect_hint(*def);
				draw_ui_text(list, eff_small,
					truncate_text(resources, eff_small, hint, rect.width - 10.0f),
					labrador::Vector2F(rect.x + 5.0f, meta_y + 15.0f),
					selected ? pal.accent : pal.text_muted);

				if (selected && this->session_->last_ui_input().show_focus_ring())
				{
					draw_focus_ring(list, rect, pal, ring_pulse);
				}
			}
		}

		this->draw_draft_pool_strip(list, resources);

		// Bottom navigation + confirm PICK bar
		const std::size_t pages = this->draft_page_count();
		draw_button(list, resources, mono, offset_rect_y(draft_prev_btn, eh),
			"<", pal, this->draft_page_ > 0);
		const labrador::RectangleF page_box = offset_rect_y(draft_page_box, eh);
		draw_panel(list, page_box, pal.border, pal.panel_alt, 1.5f);
		draw_centered_text(list, resources, eff_small, page_box,
			std::to_string(this->draft_page_ + 1) + "/" + std::to_string(pages), pal.accent);
		draw_button(list, resources, mono, offset_rect_y(draft_next_btn, eh),
			">", pal, this->draft_page_ + 1 < pages);

		const bool has_sel = this->draft_selected_index_.has_value() &&
			*this->draft_selected_index_ < pack_cards.size();
		draw_button(list, resources, small, offset_rect_y(draft_info_btn, eh),
			"INFO", pal, has_sel);
		draw_button(list, resources, mono, offset_rect_y(draft_pick_btn, eh),
			"PICK", pal, has_sel, false, has_sel);
	}

	void LimitedState::draw_draft_pool_strip(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours pal = this->session_->effective_palette();
		const labrador::FontHandle small = this->session_->small_font;
		const labrador::FontHandle eff_small = route_accessible_font(small);
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const labrador::RectangleF strip = offset_rect_y(draft_pool_strip, eh);

		draw_panel(list, strip, pal.border, pal.panel, 1.5f);
		const std::string header =
			"POOL: " + std::to_string(this->draft_total_picked_) +
			"  (" + std::to_string(this->draft_creature_count_) + " CRT)";
		draw_ui_text(list, eff_small,
			truncate_text(resources, eff_small, header, 140.0f),
			labrador::Vector2F(strip.x + 8.0f, strip.y + 5.0f), pal.text);

		// W/U/B/R/G counts on bottom left
		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			const float px = strip.x + 14.0f + static_cast<float>(c) * 26.0f;
			const float py = strip.y + 30.0f;
			const auto mc = static_cast<rules::ManaColor>(c);
			draw_mana_pip(list, resources, small, labrador::Vector2F(px, py),
				pal.mana_colors[c], std::string(1, rules::to_char(mc)), 5.0f);
			draw_centered_text(list, resources, eff_small,
				labrador::RectangleF(px - 10.0f, py + 7.0f, 20.0f, 12.0f),
				std::to_string(this->draft_color_counts_[c]),
				this->draft_color_counts_[c] > 0 ? pal.text : pal.text_muted);
		}

		// Mini curve on right
		draw_ui_text(list, eff_small, "CURVE",
			labrador::Vector2F(strip.x + 154.0f, strip.y + 5.0f), pal.text_muted);
		int max_bucket = 1;
		for (const int count : this->draft_curve_buckets_)
		{
			max_bucket = std::max(max_bucket, count);
		}
		constexpr std::array<const char*, 6> labels = {{ "0", "1", "2", "3", "4", "5+" }};
		const float bar_base = strip.y + 42.0f;
		const float bar_max_h = 18.0f;
		for (std::size_t i = 0; i < this->draft_curve_buckets_.size(); ++i)
		{
			const float bx = strip.x + 154.0f + static_cast<float>(i) * 19.0f;
			const int count = this->draft_curve_buckets_[i];
			list.draw_rect(labrador::RectangleF(bx + 1.0f, bar_base, 14.0f, 1.0f), pal.border);
			if (count > 0)
			{
				const float h = std::max(2.0f, std::round(
					(static_cast<float>(count) / static_cast<float>(max_bucket)) * bar_max_h));
				list.draw_rect(labrador::RectangleF(bx + 2.0f, bar_base - h, 12.0f, h), pal.accent);
			}
			draw_centered_text(list, resources, small,
				labrador::RectangleF(bx - 1.0f, bar_base + 2.0f, 18.0f, 10.0f),
				labels[i], pal.text_muted);
		}
	}

	void LimitedState::draw_deck_builder(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours pal = this->session_->effective_palette();
		const labrador::FontHandle mono = this->session_->mono_font;
		const labrador::FontHandle small = this->session_->small_font;
		const float ring_pulse = this->session_->save.reduce_motion ? 0.0f : this->anim_time_;
		const float eh = std::max(0.0f, this->view_height_ - logical_height);

		// Top bar
		draw_panel(list, deck_title_box, pal.accent, pal.panel, 1.5f);
		std::string title = (this->run_.format == world::LimitedFormat::draft)
			? (this->run_.is_keeper ? "KEEPER DRAFT" : "DRAFT DECK")
			: (this->run_.is_keeper ? "KEEPER SEALED" : "SEALED DECK");
		draw_centered_text(list, resources, mono, deck_title_box,
			truncate_text(resources, mono, title, deck_title_box.width - 8.0f), pal.accent);
		draw_button(list, resources, small, deck_export_btn, "EXPORT", pal,
			!this->deck_entries_.empty());
		draw_button(list, resources, small, deck_drop_btn, "DROP", pal);
		draw_button(list, resources, small, deck_back_btn, "BACK", pal);

		if (this->deck_focus_zone_ == 3 && !this->filter_sheet_.is_open() &&
			!this->stats_modal_open_ && !this->abandon_modal_open_ &&
			!this->export_modal_open_ && !this->inspected_card_id_.has_value() &&
			this->session_->last_ui_input().show_focus_ring())
		{
			labrador::RectangleF target = deck_back_btn;
			if (this->deck_header_focus_ == 0) target = deck_export_btn;
			else if (this->deck_header_focus_ == 1) target = deck_drop_btn;
			draw_focus_ring(list, target, pal, ring_pulse);
		}

		this->draw_deck_header(list, resources);
		this->draw_deck_curve_bar(list, resources);
		this->draw_deck_land_strip(list, resources);
		this->draw_deck_filter_bar(list, resources);
		this->draw_deck_card_list(list, resources);

		// Bottom bar
		const std::size_t pages = this->deck_page_count();
		draw_button(list, resources, small, offset_rect_y(deck_prev_btn, eh),
			"< PREV", pal, this->deck_page_ > 0);
		const labrador::RectangleF page_box = offset_rect_y(deck_page_box, eh);
		draw_panel(list, page_box, pal.border, pal.panel_alt, 1.5f);
		draw_centered_text(list, resources, mono, page_box,
			std::to_string(this->deck_page_ + 1) + "/" + std::to_string(pages), pal.accent);
		draw_button(list, resources, small, offset_rect_y(deck_next_btn, eh),
			"NEXT >", pal, this->deck_page_ + 1 < pages);
		const bool sideboarding = !this->run_.rounds.empty() && !this->run_.finished;
		draw_button(list, resources, mono, offset_rect_y(deck_play_btn, eh),
			sideboarding ? "SAVE" : "PLAY",
			pal, this->validation_.valid, false, this->validation_.valid);
	}

	void LimitedState::draw_deck_header(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours pal = this->session_->effective_palette();
		const labrador::FontHandle eff_small = route_accessible_font(this->session_->small_font);
		draw_panel(list, deck_header_panel, pal.border, pal.panel, 1.5f);

		const std::string counts =
			"CRT:" + std::to_string(this->deck_stats_.creatures) +
			"  SPL:" + std::to_string(this->deck_stats_.spells + this->deck_stats_.supports) +
			"  LND:" + std::to_string(this->deck_stats_.lands);
		draw_ui_text(list, eff_small,
			truncate_text(resources, eff_small, counts, 260.0f),
			labrador::Vector2F(12.0f, 43.0f), pal.text);

		if (this->validation_.valid)
		{
			const std::string legal =
				std::to_string(this->validation_.total_cards) + "/" +
				std::to_string(this->session_->pack.min_deck_size) + " LEGAL";
			draw_ui_text(list, eff_small,
				truncate_text(resources, eff_small, legal, 260.0f),
				labrador::Vector2F(12.0f, 57.0f), pal.success);
		}
		else
		{
			const std::string err = truncate_text(
				resources, eff_small, this->validation_.error, 260.0f);
			draw_ui_text(list, eff_small, err,
				labrador::Vector2F(12.0f, 57.0f), pal.danger);
		}
	}

	void LimitedState::draw_deck_curve_bar(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours pal = this->session_->effective_palette();
		const labrador::FontHandle small = this->session_->small_font;
		const float ring_pulse = this->session_->save.reduce_motion ? 0.0f : this->anim_time_;
		draw_panel(list, deck_curve_panel, pal.border, pal.panel_alt, 1.5f);

		int max_bucket = 1;
		for (const int count : this->deck_stats_.mana_curve)
		{
			max_bucket = std::max(max_bucket, count);
		}
		constexpr std::array<const char*, 7> labels = {{ "0", "1", "2", "3", "4", "5", "6+" }};
		constexpr float bar_bottom = 97.0f;
		constexpr float bar_max_h = 11.0f;
		for (std::size_t i = 0; i < this->deck_stats_.mana_curve.size(); ++i)
		{
			const labrador::RectangleF hit = deck_curve_bar_hit_rect(i);
			const bool active = this->filter_.has_mv(static_cast<int>(i));
			if (active)
			{
				draw_panel(
					list,
					labrador::RectangleF(hit.x, hit.y + 2.0f, hit.width, hit.height - 4.0f),
					pal.accent, pal.panel, 1.0f);
			}
			const int count = this->deck_stats_.mana_curve[i];
			draw_centered_text(list, resources, small,
				labrador::RectangleF(hit.x, 77.0f, hit.width, 9.0f),
				std::to_string(count),
				active ? pal.accent : (count > 0 ? pal.text : pal.text_muted));
			list.draw_rect(labrador::RectangleF(hit.x + 2.0f, bar_bottom - 1.0f, hit.width - 4.0f, 1.0f),
				active ? pal.accent : pal.border);
			if (count > 0)
			{
				const float h = std::max(2.0f, std::round(
					(static_cast<float>(count) / static_cast<float>(max_bucket)) * bar_max_h));
				list.draw_rect(labrador::RectangleF(hit.x + 3.0f, bar_bottom - h, hit.width - 6.0f, h),
					active ? pal.success : pal.accent);
			}
			draw_centered_text(list, resources, small,
				labrador::RectangleF(hit.x, 98.0f, hit.width, 9.0f),
				labels[i], active ? pal.accent : pal.text_muted);
		}

		draw_button(list, resources, small, deck_stats_btn, "STATS", pal);
		draw_button(list, resources, small, deck_auto_btn, "AUTO-BUILD", pal, true, false, true);

		if (this->deck_focus_zone_ == 0 && !this->filter_sheet_.is_open() &&
			!this->stats_modal_open_ && !this->abandon_modal_open_ &&
			!this->export_modal_open_ && !this->inspected_card_id_.has_value() &&
			this->session_->last_ui_input().show_focus_ring())
		{
			labrador::RectangleF target = deck_auto_btn;
			if (this->deck_curve_focus_ < 7u)
			{
				target = deck_curve_bar_hit_rect(this->deck_curve_focus_);
			}
			else if (this->deck_curve_focus_ == 7u)
			{
				target = deck_stats_btn;
			}
			draw_focus_ring(list, target, pal, ring_pulse);
		}
	}

	void LimitedState::draw_deck_land_strip(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours pal = this->session_->effective_palette();
		const labrador::FontHandle small = this->session_->small_font;
		const labrador::FontHandle eff_small = route_accessible_font(small);
		for (const LandTileLayout& tile : this->land_tiles_)
		{
			const rules::CardDef* card = world::find_card(this->session_->pack, tile.card_id);
			if (card == nullptr)
			{
				continue;
			}
			const int count = this->count_in_deck(tile.card_id);
			const labrador::Colour accent = card_accent_colour(*card, pal);
			draw_panel(list, tile.tile_rect, pal.border, pal.panel, 1.5f);
			draw_button(list, resources, small, tile.minus_rect, "-", pal, count > 0);
			draw_button(list, resources, small, tile.plus_rect, "+", pal, count < max_basic_land_copies);

			const float cx = tile.tile_rect.x + tile.tile_rect.width * 0.5f;
			const std::string sym = card->produces_colors.size() == 1
				? std::string(1, rules::to_char(card->produces_colors.front()))
				: "L";
			draw_mana_pip(list, resources, small,
				labrador::Vector2F(cx, tile.tile_rect.y + 9.0f), accent, sym, 4.5f);
			draw_centered_text(list, resources, eff_small,
				labrador::RectangleF(cx - 10.0f, tile.tile_rect.y + 16.0f, 20.0f, 12.0f),
				std::to_string(count), count > 0 ? pal.text : pal.text_muted);
		}
	}

	void LimitedState::draw_deck_filter_bar(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours pal = this->session_->effective_palette();
		const labrador::FontHandle small = this->session_->small_font;
		const float ring_pulse = this->session_->save.reduce_motion ? 0.0f : this->anim_time_;
		const std::string deck_lbl = "DECK (" + std::to_string(this->total_deck_cards_) + ")";
		const std::string pool_lbl = "POOL (" + std::to_string(this->run_.player_pool.size()) + ")";
		draw_button(list, resources, small, deck_tab_btn, deck_lbl, pal,
			true, this->deck_mode_ == DeckListMode::deck);
		draw_button(list, resources, small, deck_pool_tab_btn, pool_lbl, pal,
			true, this->deck_mode_ == DeckListMode::pool);

		draw_button(list, resources, small, deck_color_filter_rect(0), "ALL", pal,
			true, this->filter_.color_mask == 0u);
		constexpr std::array<const char*, 7> chip_chars = {{ "W", "U", "B", "R", "G", "C", "M" }};
		for (std::size_t c = 0; c < chip_chars.size(); ++c)
		{
			const labrador::RectangleF rect = deck_color_filter_rect(c + 1);
			const std::uint8_t bit = static_cast<std::uint8_t>(1u << c);
			const bool selected = (this->filter_.color_mask & bit) != 0u;
			labrador::Colour swatch = pal.accent;
			if (c < rules::mana_color_count)
			{
				swatch = pal.mana_colors[c];
			}
			else if (c == 5)
			{
				swatch = pal.mana_generic;
			}
			draw_panel(list, rect, selected ? pal.text : pal.border,
				selected ? swatch : pal.panel, selected ? 2.0f : 1.0f);
			draw_centered_text(list, resources, small, rect,
				chip_chars[c], selected ? contrasting_ink(swatch) : swatch);
		}

		const char* sort_lbl = "S:MC";
		if (this->sort_mode_ == DeckSortMode::color) sort_lbl = "S:CLR";
		else if (this->sort_mode_ == DeckSortMode::rarity) sort_lbl = "S:RAR";
		draw_button(list, resources, small, deck_sort_btn, sort_lbl, pal,
			true, this->sort_mode_ != DeckSortMode::mana_cost);

		const int active_filters = this->filter_.active_count(OwnershipFilter::all, false);
		draw_button(list, resources, small, deck_filter_sheet_btn,
			limited_filter_label(active_filters), pal,
			true, active_filters > 0);

		if (this->deck_focus_zone_ == 1 && !this->filter_sheet_.is_open() &&
			!this->stats_modal_open_ && !this->abandon_modal_open_ &&
			!this->export_modal_open_ && !this->inspected_card_id_.has_value() &&
			this->session_->last_ui_input().show_focus_ring())
		{
			draw_focus_ring(
				list,
				this->deck_bar_focus_ == 0 ? deck_sort_btn : deck_filter_sheet_btn,
				pal,
				ring_pulse);
		}
	}

	void LimitedState::draw_deck_card_list(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours pal = this->session_->effective_palette();
		const labrador::FontHandle mono = this->session_->mono_font;
		const labrador::FontHandle small = this->session_->small_font;
		const labrador::FontHandle eff_small = route_accessible_font(small);
		const float ring_pulse = this->session_->save.reduce_motion ? 0.0f : this->anim_time_;
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const labrador::RectangleF panel_rect = expand_rect_h(deck_list_panel, eh);
		const labrador::RectangleF clip_world = expand_rect_h(deck_list_clip, eh);
		draw_panel(list, panel_rect, pal.border, pal.panel_alt, 1.5f);

		const std::optional<labrador::RectangleI> prev_clip = list.clip_rect();
		labrador::RectangleI new_clip =
			world_rect_to_clip(clip_world, list.camera(), list.viewport());
		if (prev_clip.has_value())
		{
			const int cx0 = std::max(prev_clip->x, new_clip.x);
			const int cy0 = std::max(prev_clip->y, new_clip.y);
			const int cx1 = std::min(prev_clip->x + prev_clip->width, new_clip.x + new_clip.width);
			const int cy1 = std::min(prev_clip->y + prev_clip->height, new_clip.y + new_clip.height);
			new_clip = labrador::RectangleI(
				cx0, cy0, std::max(0, cx1 - cx0), std::max(0, cy1 - cy0));
		}
		list.set_clip_rect(new_clip);

		if (this->filtered_card_ids_.empty())
		{
			const int active_filters = this->filter_.active_count(OwnershipFilter::all, false);
			const std::string empty_msg = (active_filters > 0)
				? "No cards match filters"
				: ((this->deck_mode_ == DeckListMode::deck)
					? "Deck is empty - tap AUTO-BUILD or POOL"
					: "No matching cards in pool");
			draw_centered_text(list, resources, eff_small, clip_world,
				truncate_text(resources, eff_small, empty_msg, clip_world.width - 12.0f),
				pal.text_muted);
		}
		else
		{
			const std::size_t start = this->deck_page_ * deck_rows_per_page;
			const std::size_t end = std::min(start + deck_rows_per_page, this->filtered_card_ids_.size());
			for (std::size_t i = start; i < end; ++i)
			{
				const std::string& cid = this->filtered_card_ids_[i];
				const rules::CardDef* def = world::find_card(this->session_->pack, cid);
				if (def == nullptr)
				{
					continue;
				}
				const labrador::RectangleF row = deck_row_rect(i - start);
				draw_panel(list, row, pal.border, pal.panel, 1.0f);

				list.draw_rect(labrador::RectangleF(row.x + 2.0f, row.y + 2.0f, 5.0f, 24.0f),
					card_accent_colour(*def, pal));
				list.draw_rect(labrador::RectangleF(row.x + 2.0f, row.y + 26.0f, 5.0f, 11.0f),
					rarity_colour(def->rarity, pal));

				draw_ui_text(list, mono,
					truncate_text(resources, mono, def->name, 160.0f),
					labrador::Vector2F(std::floor(row.x + 11.0f), std::floor(row.y + 4.0f)),
					pal.text);
				draw_ui_text(list, eff_small,
					truncate_text(resources, eff_small, compact_card_meta_text(*def), 118.0f),
					labrador::Vector2F(std::floor(row.x + 11.0f), std::floor(row.y + 23.0f)),
					pal.text_muted);

				if (def->type != rules::CardType::land)
				{
					draw_mana_cost(list, resources, small,
						row.x + 171.0f, row.y + 28.0f, def->cost, pal, 4.0f);
				}
				else
				{
					const std::vector<rules::ManaColor> colors = rules::card_mana_colors(*def);
					float px = row.x + 166.0f;
					for (auto it = colors.rbegin(); it != colors.rend(); ++it)
					{
						draw_mana_pip(list, resources, small,
							labrador::Vector2F(px, row.y + 28.0f),
							pal.mana_colors[rules::color_index(*it)],
							std::string(1, rules::to_char(*it)), 4.0f);
						px -= 9.5f;
					}
				}

				const int in_deck = this->count_in_deck(cid);
				const bool is_basic = world::is_unlimited_land(*def);
				const int available = this->count_in_pool(cid);
				const bool can_add = is_basic
					? (in_deck < max_basic_land_copies)
					: (in_deck < available);
				const std::string count_label = is_basic
					? (std::to_string(in_deck) + "/INF")
					: (std::to_string(in_deck) + "/" + std::to_string(available));

				draw_button(list, resources, mono, row_minus_rect(row), "-", pal, in_deck > 0);
				draw_centered_text(list, resources, eff_small, row_count_rect(row),
					truncate_text(resources, eff_small, count_label, row_count_rect(row).width - 2.0f),
					in_deck > 0 ? pal.accent : pal.text_muted);
				draw_button(list, resources, mono, row_plus_rect(row), "+", pal, can_add);

				if (this->deck_focus_zone_ == 2 && !this->filter_sheet_.is_open() &&
					!this->stats_modal_open_ && !this->abandon_modal_open_ &&
					!this->export_modal_open_ && !this->inspected_card_id_.has_value() &&
					(i - start) == this->deck_cursor_row_ &&
					this->session_->last_ui_input().show_focus_ring())
				{
					draw_focus_ring(list, row, pal, ring_pulse);
				}
			}
		}

		if (prev_clip.has_value())
		{
			list.set_clip_rect(*prev_clip);
		}
		else
		{
			list.clear_clip_rect();
		}
	}

	void LimitedState::draw_gauntlet(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours pal = this->session_->effective_palette();
		const labrador::FontHandle title = this->session_->title_font;
		const labrador::FontHandle mono = this->session_->mono_font;
		const labrador::FontHandle small = this->session_->small_font;
		const labrador::FontHandle eff_small = route_accessible_font(small);
		const float ring_pulse = this->session_->save.reduce_motion ? 0.0f : this->anim_time_;
		const float eh = std::max(0.0f, this->view_height_ - logical_height);

		// Header panel
		draw_panel(list, gauntlet_header, pal.accent, pal.panel, 2.0f);
		draw_foil_shimmer(list, gauntlet_header, this->anim_time_,
			this->session_->save.reduce_motion);
		const std::string hdr_title = this->run_.won
			? "3-0 TROPHY!"
			: ((this->run_.format == world::LimitedFormat::draft)
				? "DRAFT GAUNTLET"
				: "SEALED GAUNTLET");
		draw_centered_text(list, resources, title,
			labrador::RectangleF(12.0f, 15.0f, 264.0f, 24.0f),
			hdr_title, this->run_.won ? pal.success : pal.accent);

		std::string stats_line = this->run_.is_keeper ? "KEEPER  |  " : "PHANTOM  |  ";
		if (const world::LimitedCubeDef* cube = this->active_run_cube())
		{
			stats_line += cube->name + "  |  ";
		}
		stats_line +=
			"TROPHIES: " + std::to_string(this->session_->save.limited_trophies) +
			"  |  BEST: " + std::to_string(this->session_->save.best_limited_wins) + "/3";
		draw_centered_text(list, resources, eff_small,
			labrador::RectangleF(12.0f, 41.0f, 264.0f, 14.0f),
			truncate_text(resources, eff_small, stats_line, 260.0f),
			this->run_.is_keeper ? pal.success : pal.text_muted);

		// Win / Loss pips row
		for (int i = 0; i < world::limited_round_count; ++i)
		{
			const labrador::RectangleF pip(18.0f + static_cast<float>(i) * 32.0f, 60.0f, 26.0f, 18.0f);
			labrador::Colour pborder = pal.border;
			labrador::Colour pfill = pal.panel_alt;
			const char* label = "-";
			if (i < static_cast<int>(this->run_.rounds.size()))
			{
				const world::LimitedMatchup& m = this->run_.rounds[static_cast<std::size_t>(i)];
				if (m.completed)
				{
					pborder = m.won ? pal.success : pal.danger;
					pfill = m.won ? pal.success.premultiplied(0.25f) : pal.danger.premultiplied(0.25f);
					label = m.won ? "W" : "L";
				}
				else if (!this->run_.finished && i == this->run_.current_round)
				{
					pborder = pal.accent;
					label = "!";
				}
			}
			draw_panel(list, pip, pborder, pfill, 1.5f);
			draw_centered_text(list, resources, small, pip, label, pborder);
		}
		const std::string rec =
			"RECORD: " + std::to_string(this->run_.wins) + "-" +
			std::to_string(this->run_.losses);
		draw_ui_text(list, mono, rec,
			labrador::Vector2F(158.0f, 61.0f), pal.text);

		// 3 Round cards
		for (int i = 0; i < static_cast<int>(this->run_.rounds.size()); ++i)
		{
			const world::LimitedMatchup& m = this->run_.rounds[static_cast<std::size_t>(i)];
			const labrador::RectangleF card = gauntlet_round_rect(i);
			const bool is_final = (i == world::limited_round_count - 1);
			const bool active = (!this->run_.finished && i == this->run_.current_round);
			const labrador::Colour border = m.completed
				? (m.won ? pal.success : pal.danger)
				: (active ? pal.accent : pal.border);

			draw_panel(list, card, border, active ? pal.panel_alt : pal.panel,
				active ? 2.0f : 1.5f);
			if (is_final)
			{
				draw_foil_shimmer(list, card, this->anim_time_ + 1.0f,
					this->session_->save.reduce_motion);
			}

			const labrador::RectangleF badge(card.x + 8.0f, card.y + 10.0f, 46.0f, 50.0f);
			draw_panel(list, badge, border, pal.bg, 1.5f);
			draw_centered_text(list, resources, mono,
				labrador::RectangleF(badge.x, badge.y + 6.0f, badge.width, 20.0f),
				"R" + std::to_string(i + 1), border);
			const char* status_lbl = m.completed
				? (m.won ? "WON" : "LOST")
				: (active ? "NEXT" : "WAIT");
			draw_centered_text(list, resources, small,
				labrador::RectangleF(badge.x, badge.y + 28.0f, badge.width, 16.0f),
				status_lbl, border);

			draw_ui_text(list, mono,
				truncate_text(resources, mono, m.opponent_name, 198.0f),
				labrador::Vector2F(card.x + 62.0f, card.y + 12.0f),
				m.completed ? border : (active ? pal.accent : pal.text));
			draw_ui_text(list, eff_small,
				truncate_text(resources, eff_small,
					"AI: " + ai_tier_label(m.ai_tier) + (is_final ? "  |  FINALS" : ""), 198.0f),
				labrador::Vector2F(card.x + 62.0f, card.y + 32.0f), pal.text_muted);

			const std::string reward_tag = m.completed
				? (m.won ? ("EARNED +" + std::to_string(m.reward_currency)) : "NO REWARD")
				: ("+" + std::to_string(m.reward_currency) + " " +
					this->session_->pack.currency_name +
					(is_final ? (this->run_.is_keeper ? " + 2 PACKS" : " + PACK") : ""));
			draw_ui_text(list, eff_small,
				truncate_text(resources, eff_small, reward_tag, 198.0f),
				labrador::Vector2F(card.x + 62.0f, card.y + 49.0f),
				m.completed ? border : pal.accent);
		}

		// Reward summary panel
		draw_panel(list, gauntlet_summary_panel,
			this->run_.won ? pal.success : pal.border, pal.panel_alt, 1.5f);
		draw_ui_text(list, mono,
			truncate_text(resources, mono,
				this->run_.won ? "CHAMPION!" : (this->run_.finished ? "RUN COMPLETE" : "REWARDS"),
				88.0f),
			labrador::Vector2F(18.0f, 340.0f),
			this->run_.won ? pal.success : pal.accent);
		const labrador::RectangleF export_btn = gauntlet_export_rect(this->run_.finished);
		draw_button(list, resources, small, export_btn, "EXPORT", pal,
			!this->run_.player_deck.empty());
		if (!this->run_.finished)
		{
			draw_button(list, resources, small, gauntlet_edit_btn, "EDIT", pal, true, false, true);
			draw_button(list, resources, small, gauntlet_drop_btn, "DROP", pal);
		}
		const std::string earned_line =
			"EARNED: +" + std::to_string(this->total_run_currency_earned()) + " " +
			this->session_->pack.currency_name;
		draw_ui_text(list, eff_small,
			truncate_text(resources, eff_small, earned_line, 250.0f),
			labrador::Vector2F(18.0f, 364.0f), pal.text);
		const std::string note_line = this->run_.won
			? (this->run_.is_keeper
				? "Trophy recorded! Claim 2 prize boosters."
				: "Trophy recorded! Claim prize booster.")
			: (this->run_.finished
				? "Finished " + std::to_string(this->run_.wins) + "-" +
					std::to_string(this->run_.losses) +
					(this->run_.is_keeper ? ". Kept cards saved." : ". Free re-entry!")
				: (this->run_.is_keeper
					? "3-0 sweep awards a Trophy & 2 Prize Packs."
					: "3-0 sweep awards a Trophy & Prize Pack."));
		draw_ui_text(list, eff_small,
			truncate_text(resources, eff_small, note_line, 250.0f),
			labrador::Vector2F(18.0f, 382.0f),
			this->run_.won ? pal.success : pal.text_muted);

		if (this->run_.finished && !this->session_->save.pending_bonus_boosters.empty())
		{
			draw_button(list, resources, mono, offset_rect_y(gauntlet_prize_btn, eh),
				"OPEN PRIZE PACK!", pal, true, false, true);
		}

		draw_button(list, resources, mono, offset_rect_y(gauntlet_back_btn, eh), "BACK", pal);
		draw_button(list, resources, mono, offset_rect_y(gauntlet_action_btn, eh),
			this->run_.finished ? "NEW RUN" : "PLAY MATCH",
			pal, true, false, !this->run_.finished);

		if (this->session_->last_ui_input().show_focus_ring() &&
			!this->export_modal_open_ && !this->abandon_modal_open_)
		{
			const bool has_prize = this->run_.finished && !this->session_->save.pending_bonus_boosters.empty();
			const int gcount = this->gauntlet_focus_count();
			const int gfocus = std::clamp(this->gauntlet_focus_, 0, gcount - 1);
			if (gfocus == 0)
			{
				draw_focus_ring(list, offset_rect_y(gauntlet_action_btn, eh), pal, ring_pulse);
			}
			else if (gfocus == 1)
			{
				draw_focus_ring(list, export_btn, pal, ring_pulse);
			}
			else if (!this->run_.finished)
			{
				if (gfocus == 2)
				{
					draw_focus_ring(list, gauntlet_edit_btn, pal, ring_pulse);
				}
				else if (gfocus == 3)
				{
					draw_focus_ring(list, gauntlet_drop_btn, pal, ring_pulse);
				}
				else
				{
					draw_focus_ring(list, offset_rect_y(gauntlet_back_btn, eh), pal, ring_pulse);
				}
			}
			else if (has_prize && gfocus == 2)
			{
				draw_focus_ring(list, offset_rect_y(gauntlet_prize_btn, eh), pal, ring_pulse);
			}
			else
			{
				draw_focus_ring(list, offset_rect_y(gauntlet_back_btn, eh), pal, ring_pulse);
			}
		}
	}

	void LimitedState::draw_stats_modal(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours pal = this->session_->effective_palette();
		const labrador::FontHandle mono = this->session_->mono_font;
		const labrador::FontHandle small = this->session_->small_font;
		const labrador::FontHandle eff_small = route_accessible_font(small);
		const float ring_pulse = this->session_->save.reduce_motion ? 0.0f : this->anim_time_;

		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
			labrador::Colour::black.premultiplied(0.76f));
		draw_panel(list, stats_modal_rect, pal.accent, pal.panel, 2.0f);
		draw_centered_text(list, resources, mono,
			labrador::RectangleF(stats_modal_rect.x, stats_modal_rect.y + 8.0f,
				stats_modal_rect.width, 20.0f),
			"LIMITED DECK STATS", pal.accent);

		const labrador::RectangleF type_box(24.0f, 96.0f, 240.0f, 32.0f);
		draw_panel(list, type_box, pal.border, pal.panel_alt, 1.0f);
		const std::string type_line =
			"TOT:" + std::to_string(this->deck_stats_.total_cards) +
			"  LND:" + std::to_string(this->deck_stats_.lands) +
			"  CRT:" + std::to_string(this->deck_stats_.creatures) +
			"  SPL:" + std::to_string(this->deck_stats_.spells) +
			"  SUP:" + std::to_string(this->deck_stats_.supports);
		draw_centered_text(list, resources, eff_small, type_box,
			truncate_text(resources, eff_small, type_line, type_box.width - 8.0f), pal.text);

		const labrador::RectangleF curve_box(24.0f, 136.0f, 240.0f, 118.0f);
		draw_panel(list, curve_box, pal.border, pal.panel_alt, 1.0f);
		int nonland = 0;
		int mv_sum = 0;
		int max_bucket = 1;
		for (std::size_t i = 0; i < this->deck_stats_.mana_curve.size(); ++i)
		{
			const int c = this->deck_stats_.mana_curve[i];
			nonland += c;
			mv_sum += static_cast<int>(i) * c;
			max_bucket = std::max(max_bucket, c);
		}
		const int avg_tenths = nonland > 0 ? ((mv_sum * 10) / nonland) : 0;
		const std::string avg_str =
			"AVG MV: " + std::to_string(avg_tenths / 10) + "." + std::to_string(avg_tenths % 10);
		draw_ui_text(list, eff_small, "MANA CURVE",
			labrador::Vector2F(32.0f, 142.0f), pal.text_muted);
		draw_ui_text(list, eff_small, avg_str,
			labrador::Vector2F(186.0f, 142.0f), pal.accent);

		constexpr std::array<const char*, 7> mv_labels = {{ "0", "1", "2", "3", "4", "5", "6+" }};
		const float bar_base = 232.0f;
		const float bar_max_h = 58.0f;
		for (std::size_t i = 0; i < this->deck_stats_.mana_curve.size(); ++i)
		{
			const int c = this->deck_stats_.mana_curve[i];
			const float bx = 34.0f + static_cast<float>(i) * 32.0f;
			const bool active = this->filter_.has_mv(static_cast<int>(i));
			if (active)
			{
				draw_panel(list, limited_stats_curve_bar_hit_rect(i), pal.accent, pal.panel, 1.0f);
			}
			draw_centered_text(list, resources, eff_small,
				labrador::RectangleF(bx, 158.0f, 24.0f, 14.0f),
				std::to_string(c), active ? pal.accent : (c > 0 ? pal.text : pal.text_muted));
			list.draw_rect(labrador::RectangleF(bx + 1.0f, bar_base, 22.0f, 1.0f),
				active ? pal.accent : pal.border);
			if (c > 0)
			{
				const float h = std::max(3.0f, std::round(
					(static_cast<float>(c) / static_cast<float>(max_bucket)) * bar_max_h));
				list.draw_rect(labrador::RectangleF(bx + 3.0f, bar_base - h, 18.0f, h),
					active ? pal.success : pal.accent);
			}
			draw_centered_text(list, resources, eff_small,
				labrador::RectangleF(bx, 234.0f, 24.0f, 14.0f),
				mv_labels[i], active ? pal.accent : pal.text_muted);
		}

		const labrador::RectangleF pip_box(24.0f, 262.0f, 240.0f, 126.0f);
		draw_panel(list, pip_box, pal.border, pal.panel_alt, 1.0f);
		draw_ui_text(list, eff_small, "COLOR PIP BREAKDOWN",
			labrador::Vector2F(32.0f, 268.0f), pal.text_muted);
		int max_pip = 1;
		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			max_pip = std::max(max_pip, this->deck_stats_.color_pips[c]);
		}
		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			const auto mc = static_cast<rules::ManaColor>(c);
			const int pips = this->deck_stats_.color_pips[c];
			const float py = 286.0f + static_cast<float>(c) * 19.0f;
			draw_mana_pip(list, resources, small,
				labrador::Vector2F(40.0f, py + 7.0f),
				pal.mana_colors[c], std::string(1, rules::to_char(mc)), 6.0f);
			const labrador::RectangleF track(54.0f, py + 2.0f, 162.0f, 10.0f);
			draw_panel(list, track, pal.border, pal.bg, 1.0f);
			if (pips > 0)
			{
				const float fw = std::max(3.0f, std::round(
					(static_cast<float>(pips) / static_cast<float>(max_pip)) * (track.width - 4.0f)));
				list.draw_rect(
					labrador::RectangleF(track.x + 2.0f, track.y + 2.0f, fw, track.height - 4.0f),
					pal.mana_colors[c]);
			}
			draw_ui_text(list, eff_small, std::to_string(pips),
				labrador::Vector2F(224.0f, py + 1.0f), pips > 0 ? pal.text : pal.text_muted);
		}

		draw_button(list, resources, mono, stats_auto_btn, "AUTO-BUILD", pal, true, false, true);
		draw_button(list, resources, mono, stats_close_btn, "CLOSE", pal);
		if (this->session_->last_ui_input().show_focus_ring())
		{
			labrador::RectangleF target = stats_close_btn;
			if (this->stats_modal_focus_ == 0) target = stats_auto_btn;
			else if (this->stats_modal_focus_ >= 2)
			{
				target = limited_stats_curve_bar_hit_rect(
					static_cast<std::size_t>(this->stats_modal_focus_ - 2));
			}
			draw_focus_ring(
				list,
				target,
				pal,
				ring_pulse);
		}
	}

	void LimitedState::draw_abandon_modal(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours pal = this->session_->effective_palette();
		const labrador::FontHandle mono = this->session_->mono_font;
		const labrador::FontHandle eff_small = route_accessible_font(this->session_->small_font);
		const float ring_pulse = this->session_->save.reduce_motion ? 0.0f : this->anim_time_;

		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
			labrador::Colour::black.premultiplied(0.76f));
		draw_panel(list, abandon_modal_rect, pal.danger, pal.panel, 2.0f);
		draw_centered_text(list, resources, mono,
			labrador::RectangleF(30.0f, 184.0f, 228.0f, 22.0f),
			"ABANDON RUN?", pal.danger);
		const bool mid_draft_keeper =
			this->run_.is_keeper &&
			this->run_.stage == world::LimitedStage::drafting &&
			!this->run_.pool_granted_to_collection;
		if (mid_draft_keeper)
		{
			const int fee = world::limited_keeper_entry_fee(
				this->session_->pack, this->run_.format);
			const std::string warn_line = fee > 0
				? ("Forfeits " + std::to_string(fee) + " " +
					this->session_->pack.currency_name + " Keeper entry fee")
				: std::string("Forfeits Keeper entry fee");
			draw_centered_text(list, resources, eff_small,
				labrador::RectangleF(28.0f, 214.0f, 232.0f, 16.0f),
				truncate_text(resources, eff_small, "WARNING: Abandoning mid-draft", 228.0f),
				pal.danger);
			draw_centered_text(list, resources, eff_small,
				labrador::RectangleF(28.0f, 232.0f, 232.0f, 16.0f),
				truncate_text(resources, eff_small, warn_line, 228.0f), pal.accent);
			draw_centered_text(list, resources, eff_small,
				labrador::RectangleF(28.0f, 250.0f, 232.0f, 16.0f),
				truncate_text(resources, eff_small, "before cards are added to collection!", 228.0f),
				pal.text_muted);
		}
		else
		{
			draw_centered_text(list, resources, eff_small,
				labrador::RectangleF(30.0f, 220.0f, 228.0f, 16.0f),
				truncate_text(resources, eff_small, "Current Limited progress", 224.0f),
				pal.text);
			const char* drop_note = this->run_.is_keeper
				? (this->run_.pool_granted_to_collection
					? "Kept cards stay in collection."
					: "Entry fee is not refunded.")
				: "will be cleared.";
			draw_centered_text(list, resources, eff_small,
				labrador::RectangleF(30.0f, 240.0f, 228.0f, 16.0f),
				truncate_text(resources, eff_small, drop_note, 224.0f), pal.text_muted);
		}

		draw_button(list, resources, mono, abandon_keep_btn, "KEEP", pal);
		draw_panel(list, abandon_confirm_btn, pal.danger, pal.panel_alt, 2.0f);
		draw_centered_text(list, resources, mono, abandon_confirm_btn, "DROP", pal.danger);
		if (this->session_->last_ui_input().show_focus_ring())
		{
			draw_focus_ring(
				list,
				this->abandon_modal_focus_ == 0 ? abandon_keep_btn : abandon_confirm_btn,
				pal,
				ring_pulse);
		}
	}

	void LimitedState::draw_overwrite_modal(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours pal = this->session_->effective_palette();
		const labrador::FontHandle mono = this->session_->mono_font;
		const labrador::FontHandle eff_small = route_accessible_font(this->session_->small_font);
		const float ring_pulse = this->session_->save.reduce_motion ? 0.0f : this->anim_time_;
		const labrador::Colour modal_border =
			this->overwrite_is_keeper_ ? pal.danger : pal.accent;

		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
			labrador::Colour::black.premultiplied(0.76f));
		draw_panel(list, abandon_modal_rect, modal_border, pal.panel, 2.0f);
		draw_centered_text(list, resources, mono,
			labrador::RectangleF(30.0f, 184.0f, 228.0f, 22.0f),
			"REPLACE SAVED RUN?", modal_border);

		draw_centered_text(list, resources, eff_small,
			labrador::RectangleF(28.0f, 214.0f, 232.0f, 16.0f),
			truncate_text(resources, eff_small, this->overwrite_existing_summary_, 228.0f),
			pal.text);
		if (this->overwrite_is_keeper_)
		{
			const std::string fee_line = this->overwrite_existing_fee_ > 0
				? ("Forfeits " + std::to_string(this->overwrite_existing_fee_) + " " +
					this->session_->pack.currency_name + " entry fee")
				: std::string("Forfeits Keeper entry fee");
			draw_centered_text(list, resources, eff_small,
				labrador::RectangleF(28.0f, 232.0f, 232.0f, 16.0f),
				truncate_text(resources, eff_small, fee_line, 228.0f), pal.danger);
			draw_centered_text(list, resources, eff_small,
				labrador::RectangleF(28.0f, 250.0f, 232.0f, 16.0f),
				truncate_text(resources, eff_small, "before cards are kept!", 228.0f),
				pal.text_muted);
		}
		else
		{
			draw_centered_text(list, resources, eff_small,
				labrador::RectangleF(28.0f, 232.0f, 232.0f, 16.0f),
				truncate_text(resources, eff_small, "Title -> Resume continues it.", 228.0f),
				pal.accent);
			draw_centered_text(list, resources, eff_small,
				labrador::RectangleF(28.0f, 250.0f, 232.0f, 16.0f),
				truncate_text(resources, eff_small, "New run replaces the saved state.", 228.0f),
				pal.text_muted);
		}

		draw_button(list, resources, mono, abandon_keep_btn, "KEEP", pal);
		draw_panel(list, abandon_confirm_btn, pal.danger, pal.panel_alt, 2.0f);
		draw_centered_text(list, resources, mono, abandon_confirm_btn, "REPLACE", pal.danger);
		if (this->session_->last_ui_input().show_focus_ring())
		{
			draw_focus_ring(
				list,
				this->overwrite_modal_focus_ == 0 ? abandon_keep_btn : abandon_confirm_btn,
				pal,
				ring_pulse);
		}
	}

	void LimitedState::draw_export_modal(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours pal = this->session_->effective_palette();
		const labrador::FontHandle mono = this->session_->mono_font;
		const labrador::FontHandle eff_small = route_accessible_font(this->session_->small_font);
		const float ring_pulse = this->session_->save.reduce_motion ? 0.0f : this->anim_time_;

		int card_total = 0;
		for (const world::DeckEntry& entry : this->current_export_entries())
		{
			if (entry.count > 0)
			{
				card_total += entry.count;
			}
		}

		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
			labrador::Colour::black.premultiplied(0.76f));
		draw_panel(list, export_modal_rect, pal.accent, pal.panel, 2.0f);
		draw_centered_text(list, resources, mono,
			labrador::RectangleF(export_modal_rect.x, export_modal_rect.y + 10.0f,
				export_modal_rect.width, 20.0f),
			"EXPORT LIMITED DECK", pal.accent);

		const std::string sub =
			std::to_string(card_total) + " CARDS  |  " +
			((this->run_.format == world::LimitedFormat::draft) ? "DRAFT" : "SEALED") +
			(this->run_.is_keeper ? " KEEP" : "");
		draw_centered_text(list, resources, eff_small,
			labrador::RectangleF(export_modal_rect.x + 8.0f, 122.0f,
				export_modal_rect.width - 16.0f, 16.0f),
			truncate_text(resources, eff_small, sub, export_modal_rect.width - 20.0f),
			pal.text_muted);

		// Section 1: Save to Constructed deck slot
		draw_ui_text(list, eff_small, "CONSTRUCTED DECK SLOT",
			labrador::Vector2F(28.0f, 138.0f), pal.text_muted);
		draw_button(list, resources, mono, export_slot_prev_btn, "<", pal);
		draw_button(list, resources, mono, export_slot_next_btn, ">", pal);
		draw_panel(list, export_slot_box, pal.border, pal.panel_alt, 1.5f);

		std::string slot_label = "SLOT " + std::to_string(this->export_slot_index_ + 1) + ": (EMPTY)";
		std::string slot_note = "Empty slot - ready to save";
		labrador::Colour slot_note_col = pal.success;
		if (this->export_slot_index_ < this->session_->save.custom_decks.size())
		{
			const world::CustomDeck& existing =
				this->session_->save.custom_decks[this->export_slot_index_];
			if (!existing.entries.empty() || !existing.sideboard.empty())
			{
				const std::string existing_name = existing.name.empty() ? "Unnamed" : existing.name;
				slot_label = "SLOT " + std::to_string(this->export_slot_index_ + 1) + ": " + existing_name;
				int existing_count = 0;
				for (const world::DeckEntry& e : existing.entries)
				{
					existing_count += std::max(0, e.count);
				}
				slot_note = "Overwrites " + std::to_string(existing_count) + "-card deck";
				slot_note_col = pal.accent;
			}
		}
		draw_centered_text(list, resources, eff_small, export_slot_box,
			truncate_text(resources, eff_small, slot_label, export_slot_box.width - 8.0f), pal.text);
		draw_centered_text(list, resources, eff_small,
			labrador::RectangleF(28.0f, 188.0f, 232.0f, 16.0f),
			truncate_text(resources, eff_small, slot_note, 228.0f), slot_note_col);

		draw_button(list, resources, mono, export_save_slot_btn,
			"SAVE TO SLOT " + std::to_string(this->export_slot_index_ + 1),
			pal, true, false, true);

		// Divider
		list.draw_rect(labrador::RectangleF(28.0f, 260.0f, 232.0f, 1.0f), pal.border);

		// Section 2: Copy MC2 share code
		draw_ui_text(list, eff_small, "SHARE CODE (MC2)",
			labrador::Vector2F(28.0f, 270.0f), pal.text_muted);
		draw_button(list, resources, mono, export_copy_mc2_btn,
			"COPY MC2 CODE", pal, true, false, true);
		draw_centered_text(list, resources, eff_small,
			labrador::RectangleF(28.0f, 336.0f, 232.0f, 16.0f),
			truncate_text(resources, eff_small, "Includes deck name & card list", 228.0f),
			pal.text_muted);

		draw_button(list, resources, mono, export_close_btn, "CLOSE", pal);

		if (this->session_->last_ui_input().show_focus_ring())
		{
			labrador::RectangleF target = export_close_btn;
			if (this->export_modal_focus_ == 0) target = export_slot_box;
			else if (this->export_modal_focus_ == 1) target = export_save_slot_btn;
			else if (this->export_modal_focus_ == 2) target = export_copy_mc2_btn;
			draw_focus_ring(list, target, pal, ring_pulse);
		}
	}

	void LimitedState::draw_toast(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		if (this->toast_timer_ <= 0.0f || this->toast_text_.empty())
		{
			return;
		}
		const PaletteColours pal = this->session_->effective_palette();
		const labrador::FontHandle eff_small = route_accessible_font(this->session_->small_font);
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const float y = (this->view_ == View::drafting) ? (364.0f + eh) : (420.0f + eh);
		const labrador::RectangleF rect(18.0f, y, 252.0f, 22.0f);
		draw_panel(list, rect, pal.accent, pal.bg, 1.5f);
		draw_centered_text(list, resources, eff_small, rect,
			truncate_text(resources, eff_small, this->toast_text_, rect.width - 12.0f),
			pal.accent);
	}
}
