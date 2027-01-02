#include "game/states/pack_select_state.h"
#include "rules/compact_sort.h"

#include "engine/app/content_root.h"
#include "engine/assets/json.h"
#include "engine/core/file_path.h"
#include "engine/core/state_context.h"
#include "engine/core/utf8.h"
#include "engine/render/render_resources.h"
#include "game/diagnostics_log.h"
#include "game/json_codec.h"
#include "game/pack_loader.h"
#include "game/platform_transfer.h"
#include "game/resume_io.h"
#include "game/save_io.h"
#include "game/zip_import.h"
#include "rules/card.h"
#include "rules/mana.h"
#include "world/campaign.h"
#include "world/pack.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_set>
#include <utility>
#include <vector>

namespace manaclub::game
{
	namespace
	{
		constexpr float header_y = 6.0f;
		constexpr float header_h = 34.0f;
		constexpr float list_panel_x = 10.0f;
		constexpr float list_panel_y = 44.0f;
		constexpr float list_panel_w = 268.0f;
		constexpr float base_list_panel_h = 286.0f;
		constexpr float card_x = 14.0f;
		constexpr float card_start_y = 48.0f;
		constexpr float card_w = 260.0f;
		constexpr float card_h = 60.0f;
		constexpr float card_gap = 4.0f;
		constexpr float card_stride = card_h + card_gap;
		constexpr float pager_reserve_h = 34.0f;
		constexpr float detail_base_y = 334.0f;
		constexpr float detail_h = 80.0f;
		constexpr float action_row_a_y = 420.0f;
		constexpr float action_row_b_y = 462.0f;
		constexpr float action_btn_h = 38.0f;
		constexpr float action_btn_w = 130.0f;
		constexpr float action_left_x = 10.0f;
		constexpr float action_right_x = 148.0f;

		constexpr std::array<std::string_view, 23> k_pack_manifest_keys = {
			"schema_version",
			"id",
			"display_name",
			"currency_name",
			"min_deck_size",
			"max_copies_per_card",
			"max_creature_slots",
			"max_support_slots",
			"starter_decks",
			"audio",
			"art_sheets",
			"duplicate_refund",
			"singles_pricing",
			"author",
			"version",
			"description",
			"icon",
			"crafting_shards",
			"shop_deals",
			"foil_pricing",
			"limited_entry_fees",
			"cosmetics",
			"limited_cubes",
		};

		constexpr std::array<std::string_view, 7> k_palette_keys = {
			"name",
			"max_colors",
			"bg_hex",
			"panel_hex",
			"border_hex",
			"accent_hex",
			"text_hex",
		};

		const labrador::RectangleF header_panel(10.0f, header_y, 268.0f, header_h);
		const labrador::RectangleF modal_panel_base(20.0f, 156.0f, 248.0f, 192.0f);
		const labrador::RectangleF modal_confirm_base(30.0f, 294.0f, 110.0f, 40.0f);
		const labrador::RectangleF modal_cancel_base(148.0f, 294.0f, 110.0f, 40.0f);

		std::filesystem::path resolve_canonical_like(const std::filesystem::path& path) noexcept
		{
			std::error_code ec;
			const std::filesystem::path canon = std::filesystem::canonical(path, ec);
			if (!ec && !canon.empty())
			{
				return canon;
			}
			ec.clear();
			const std::filesystem::path weak = std::filesystem::weakly_canonical(path, ec);
			if (!ec && !weak.empty())
			{
				return weak;
			}
			ec.clear();
			const std::filesystem::path abs = std::filesystem::absolute(path, ec);
			if (!ec && !abs.empty())
			{
				return abs.lexically_normal();
			}
			return path.lexically_normal();
		}

		bool is_path_contained_in(
			const std::filesystem::path& root,
			const std::filesystem::path& candidate,
			bool require_direct_child)
		{
			const std::filesystem::path root_norm = resolve_canonical_like(root);
			const std::filesystem::path cand_norm = resolve_canonical_like(candidate);
			auto r_it = root_norm.begin();
			auto c_it = cand_norm.begin();
			for (; r_it != root_norm.end(); ++r_it)
			{
				if (r_it->empty())
				{
					continue;
				}
				if (c_it == cand_norm.end() || *c_it != *r_it)
				{
					return false;
				}
				++c_it;
			}
			std::size_t extra_segments = 0;
			for (; c_it != cand_norm.end(); ++c_it)
			{
				if (!c_it->empty())
				{
					++extra_segments;
				}
			}
			return require_direct_child ? (extra_segments == 1u) : (extra_segments >= 1u);
		}

		std::filesystem::path user_packs_root_path()
		{
			const std::string save_dir = labrador::user_save_directory("ManaClub");
			if (save_dir.empty())
			{
				return {};
			}
			return labrador::path_from_utf8(save_dir) / "packs";
		}

		bool is_safe_user_pack_folder_name(std::string_view name) noexcept
		{
			if (name.empty() || name == "." || name == ".." || name.front() == '.')
			{
				return false;
			}
			return name.find('/') == std::string_view::npos &&
				name.find('\\') == std::string_view::npos &&
				name.find('\0') == std::string_view::npos;
		}

		bool paths_refer_to_same_dir(
			const std::string& a,
			const std::string& b) noexcept
		{
			if (a.empty() || b.empty())
			{
				return false;
			}
			try
			{
				const std::filesystem::path pa = resolve_canonical_like(
					codec::normalize_path_for_symlink_check(
						labrador::path_from_utf8(codec::trim_trailing_separators(a))));
				const std::filesystem::path pb = resolve_canonical_like(
					codec::normalize_path_for_symlink_check(
						labrador::path_from_utf8(codec::trim_trailing_separators(b))));
				return pa == pb;
			}
			catch (...)
			{
				return a == b;
			}
		}

		bool is_protected_active_pack(
			const std::string& entry_id,
			const std::string& entry_dir,
			const std::string& active_id,
			const std::string& active_dir) noexcept
		{
			if (!active_id.empty() && entry_id == active_id)
			{
				return true;
			}
			if (!active_dir.empty() && paths_refer_to_same_dir(entry_dir, active_dir))
			{
				return true;
			}
			return false;
		}

		bool is_safe_user_pack_directory(
			const std::string& dir,
			const std::string& pack_id) noexcept
		{
			if (dir.empty() || !is_safe_user_pack_folder_name(pack_id))
			{
				return false;
			}
			try
			{
				const std::filesystem::path root =
					codec::normalize_path_for_symlink_check(user_packs_root_path());
				if (root.empty() || !codec::is_real_directory_nofollow(root))
				{
					return false;
				}
				const std::filesystem::path target = codec::normalize_path_for_symlink_check(
					labrador::path_from_utf8(codec::trim_trailing_separators(dir)));
				if (!codec::is_real_directory_nofollow(target))
				{
					return false;
				}
				if (labrador::path_to_utf8(target.filename()) != pack_id)
				{
					return false;
				}
				return is_path_contained_in(root, target, true);
			}
			catch (...)
			{
				return false;
			}
		}

		struct SyncFeedback
		{
			bool completed_sync = false;
			bool succeeded = false;
			std::string error;
		};

		SyncFeedback sync_pack_change_with_feedback(
			const std::weak_ptr<GameSession>& weak_session,
			std::string diag_prefix,
			std::string done_msg,
			std::string warning_banner_msg)
		{
			auto in_call = std::make_shared<bool>(true);
			auto sync_done = std::make_shared<bool>(false);
			auto sync_ok = std::make_shared<bool>(false);
			auto sync_err = std::make_shared<std::string>();
			labrador::sync_user_save_directory(
				[in_call, sync_done, sync_ok, sync_err, weak_session,
					diag_prefix = std::move(diag_prefix),
					done_msg = std::move(done_msg),
					warning_banner_msg = std::move(warning_banner_msg)](
					bool succeeded, std::string_view error)
				{
					*sync_done = true;
					*sync_ok = succeeded;
					if (!succeeded)
					{
						const std::string err_msg = error.empty()
							? (diag_prefix + "storage sync failed (quota exceeded?).")
							: (diag_prefix + std::string(error));
						*sync_err = err_msg;
						record_diagnostics_line(err_msg);
						if (!*in_call)
						{
							if (const std::shared_ptr<GameSession> session = weak_session.lock())
							{
								session->audio.play_sfx(SfxId::ui_back);
								session->show_status_banner(err_msg, 6.0f, true);
								session->announce_accessibility(err_msg, true);
							}
						}
						return;
					}
					if (!*in_call)
					{
						if (const std::shared_ptr<GameSession> session = weak_session.lock())
						{
							if (!warning_banner_msg.empty())
							{
								session->show_status_banner(warning_banner_msg, 5.5f, false);
								session->announce_accessibility(
									done_msg + ". " + warning_banner_msg, false);
							}
							else
							{
								session->show_status_banner(done_msg, 3.0f, false);
								session->announce_accessibility(done_msg, false);
							}
						}
					}
				});
			*in_call = false;
			return SyncFeedback{ *sync_done, *sync_ok, *sync_err };
		}

		labrador::JsonDocument read_pack_json_safe(
			const std::filesystem::path& pack_root,
			std::string_view leaf)
		{
			const std::filesystem::path norm_root =
				codec::normalize_path_for_symlink_check(pack_root);
			if (!codec::is_real_directory_nofollow(norm_root))
			{
				throw std::runtime_error("Symlinked or invalid pack directory.");
			}
			const std::filesystem::path file_path =
				codec::normalize_path_for_symlink_check(norm_root / leaf);
			if (codec::is_symlink_entry(file_path))
			{
				throw std::runtime_error("Symlinked file: " + std::string(leaf));
			}
			if (!is_path_contained_in(norm_root, file_path, true))
			{
				throw std::runtime_error("Path escapes pack directory: " + std::string(leaf));
			}
			return codec::read_json_file_bounded(
				labrador::path_to_utf8(file_path),
				max_pack_json_bytes,
				max_json_nesting_depth,
				true);
		}

		std::string source_badge_label(std::string_view source)
		{
			if (source == "bundled") return "BUNDLED";
			if (source == "executable") return "LOCAL";
			if (source == "user") return "USER";
			if (source == "env") return "ENV";
			if (source == "extra") return "EXTRA";
			return "PACK";
		}

		std::array<labrador::Colour, 5> extract_raw_palette_swatches(
			const world::PaletteInfo& info)
		{
			const PaletteColours defaults;
			return {
				colour_from_hex_or(info.bg_hex, defaults.bg),
				colour_from_hex_or(info.panel_hex, defaults.panel),
				colour_from_hex_or(info.border_hex, defaults.border),
				colour_from_hex_or(info.accent_hex, defaults.accent),
				colour_from_hex_or(info.text_hex, defaults.text),
			};
		}

		int compute_completion_percent(
			bool has_save,
			bool has_total_clubs,
			int earned_badges,
			int total_clubs,
			bool has_total_cards,
			int owned_cards,
			int total_cards,
			bool has_total_puzzles,
			int solved_puzzles,
			int total_puzzles,
			bool has_champion,
			bool champion_defeated) noexcept
		{
			if (!has_save)
			{
				return 0;
			}
			float sum = 0.0f;
			int parts = 0;
			if (has_total_clubs && total_clubs > 0)
			{
				sum += std::clamp(
					static_cast<float>(earned_badges) / static_cast<float>(total_clubs),
					0.0f, 1.0f);
				++parts;
			}
			if (has_total_cards && total_cards > 0)
			{
				sum += std::clamp(
					static_cast<float>(owned_cards) / static_cast<float>(total_cards),
					0.0f, 1.0f);
				++parts;
			}
			if (has_total_puzzles && total_puzzles > 0)
			{
				sum += std::clamp(
					static_cast<float>(solved_puzzles) / static_cast<float>(total_puzzles),
					0.0f, 1.0f);
				++parts;
			}
			if (has_champion)
			{
				sum += champion_defeated ? 1.0f : 0.0f;
				++parts;
			}
			if (parts <= 0)
			{
				return 0;
			}
			return std::clamp(
				static_cast<int>(std::lround((sum / static_cast<float>(parts)) * 100.0f)),
				0, 100);
		}

		std::string first_uppercase_glyph(std::string_view text)
		{
			std::size_t idx = 0;
			while (idx < text.size())
			{
				const char32_t cp = labrador::next_utf8_code_point(text, idx);
				if (is_utf8_whitespace(cp))
				{
					continue;
				}
				std::string out;
				labrador::append_utf8(out, upper_utf8_code_point(cp));
				return out;
			}
			return "?";
		}

		void draw_pill(
			labrador::DrawList& list,
			const labrador::RenderResources& resources,
			labrador::FontHandle font,
			float right_x,
			float y,
			float h,
			std::string_view text,
			const labrador::Colour& border,
			const labrador::Colour& fill,
			const labrador::Colour& ink,
			float camera_scale,
			float* out_left_x = nullptr)
		{
			const float text_w = measure_ui_text(resources, font, text, camera_scale).x;
			const float pill_w = std::ceil(text_w + 6.0f);
			const float x = std::floor(right_x - pill_w);
			const labrador::RectangleF rect(x, y, pill_w, h);
			draw_panel(list, rect, border, fill, 1.0f);
			draw_centered_text(list, resources, font, rect, text, ink);
			if (out_left_x != nullptr)
			{
				*out_left_x = x;
			}
		}

		void draw_crown_mark(
			labrador::DrawList& list,
			float x,
			float y,
			const labrador::Colour& colour)
		{
			// Crisp 7x5 pixel crown icon.
			list.draw_rect(labrador::RectangleF(x, y + 4.0f, 7.0f, 1.0f), colour);
			list.draw_rect(labrador::RectangleF(x, y + 2.0f, 7.0f, 2.0f), colour);
			list.draw_rect(labrador::RectangleF(x, y + 1.0f, 1.0f, 1.0f), colour);
			list.draw_rect(labrador::RectangleF(x + 3.0f, y, 1.0f, 2.0f), colour);
			list.draw_rect(labrador::RectangleF(x + 6.0f, y + 1.0f, 1.0f, 1.0f), colour);
		}

		void draw_progress_bar(
			labrador::DrawList& list,
			const labrador::RectangleF& rect,
			int percent,
			const PaletteColours& palette,
			const labrador::Colour& fill)
		{
			draw_panel(list, rect, palette.border, palette.bg, 1.0f);
			const float inner_w = std::max(0.0f, rect.width - 2.0f);
			const float ratio = std::clamp(static_cast<float>(percent) / 100.0f, 0.0f, 1.0f);
			const float fill_w = std::floor(inner_w * ratio);
			if (fill_w > 0.0f)
			{
				list.draw_rect(
					labrador::RectangleF(rect.x + 1.0f, rect.y + 1.0f, fill_w, rect.height - 2.0f),
					fill);
			}
		}

		void read_save_header_into_entry(
			const std::string& pack_id,
			bool saves_enabled,
			const std::unordered_set<std::string>* collectible_card_ids,
			auto& entry)
		{
			if (!saves_enabled || !world::is_valid_slug(pack_id))
			{
				return;
			}
			try
			{
				entry.has_resume = resume_snapshot_exists(pack_id);
			}
			catch (const std::exception& err)
			{
				entry.has_resume = false;
				record_diagnostics_line(
					"PackSelectState: resume probe failed for '" + pack_id + "': " + err.what());
			}

			std::string save_path;
			try
			{
				save_path = campaign_save_path(pack_id);
			}
			catch (const std::exception& err)
			{
				entry.save_unreadable = true;
				record_diagnostics_line(
					"PackSelectState: save path lookup failed for '" + pack_id + "': " + err.what());
				return;
			}
			const std::string bak_path = codec::backup_path_for(save_path);

			enum class SaveProbeOutcome
			{
				missing,
				loaded,
				error,
			};

			auto try_parse = [&](const std::string& path) -> SaveProbeOutcome
			{
				try
				{
					std::string raw;
					const std::optional<labrador::JsonDocument> doc =
						codec::read_optional_json_file_bounded(
							path, max_save_json_bytes, max_save_json_nesting_depth, true, &raw);
					if (!doc.has_value())
					{
						return SaveProbeOutcome::missing;
					}
					const world::CampaignSave parsed = parse_campaign_save(raw, path);
					if (parsed.pack_id != pack_id)
					{
						return SaveProbeOutcome::error;
					}
					entry.has_save = true;
					entry.earned_badges = static_cast<int>(parsed.earned_badge_club_ids.size());
					int owned = 0;
					for (const auto& [cid, count] : parsed.collection)
					{
						if (count <= 0)
						{
							continue;
						}
						if (collectible_card_ids != nullptr &&
							collectible_card_ids->find(cid) == collectible_card_ids->end())
						{
							continue;
						}
						++owned;
					}
					entry.owned_cards = owned;
					entry.solved_puzzles = static_cast<int>(parsed.solved_puzzle_ids.size());
					entry.champion_defeated = parsed.champion_defeated;
					entry.wins = parsed.wins;
					entry.losses = parsed.losses;
					entry.draws = parsed.draws;
					return SaveProbeOutcome::loaded;
				}
				catch (const std::exception&)
				{
					return SaveProbeOutcome::error;
				}
			};

			const SaveProbeOutcome primary_outcome = try_parse(save_path);
			if (primary_outcome == SaveProbeOutcome::loaded)
			{
				return;
			}
			const SaveProbeOutcome backup_outcome = try_parse(bak_path);
			if (backup_outcome == SaveProbeOutcome::loaded)
			{
				return;
			}
			if (primary_outcome == SaveProbeOutcome::missing &&
				backup_outcome == SaveProbeOutcome::missing)
			{
				return;
			}
			entry.save_unreadable = true;
		}

		labrador::RectangleF card_rect_for_slot(std::size_t visual_slot) noexcept
		{
			return labrador::RectangleF(
				card_x,
				card_start_y + static_cast<float>(visual_slot) * card_stride,
				card_w,
				card_h);
		}

		labrador::RectangleF prev_page_rect(float eh) noexcept
		{
			return labrador::RectangleF(16.0f, 304.0f + eh, 64.0f, 22.0f);
		}

		labrador::RectangleF page_label_rect(float eh) noexcept
		{
			return labrador::RectangleF(84.0f, 304.0f + eh, 120.0f, 22.0f);
		}

		labrador::RectangleF next_page_rect(float eh) noexcept
		{
			return labrador::RectangleF(208.0f, 304.0f + eh, 64.0f, 22.0f);
		}

		labrador::RectangleF action_rect(int idx, float eh) noexcept
		{
			if (idx == 0)
			{
				return labrador::RectangleF(action_left_x, action_row_a_y + eh, action_btn_w, action_btn_h);
			}
			if (idx == 1)
			{
				return labrador::RectangleF(action_right_x, action_row_a_y + eh, action_btn_w, action_btn_h);
			}
			constexpr float row_b_gap = 4.0f;
			constexpr float row_b_w0 = 87.0f;
			constexpr float row_b_w1 = 87.0f;
			constexpr float row_b_w2 = 86.0f;
			if (idx == 2)
			{
				return labrador::RectangleF(action_left_x, action_row_b_y + eh, row_b_w0, action_btn_h);
			}
			if (idx == 3)
			{
				return labrador::RectangleF(
					action_left_x + row_b_w0 + row_b_gap, action_row_b_y + eh, row_b_w1, action_btn_h);
			}
			return labrador::RectangleF(
				action_left_x + row_b_w0 + row_b_gap + row_b_w1 + row_b_gap,
				action_row_b_y + eh, row_b_w2, action_btn_h);
		}

		labrador::RectangleF detail_panel_rect(float eh) noexcept
		{
			return labrador::RectangleF(10.0f, detail_base_y + eh, 268.0f, detail_h);
		}
	}

	PackSelectState::PackSelectState(
		std::shared_ptr<GameSession> session,
		std::function<void(bool pack_changed)> on_close)
		: session_(std::move(session))
		, on_close_(std::move(on_close))
	{
		if (this->session_ == nullptr)
		{
			throw std::invalid_argument("PackSelectState requires a non-null GameSession.");
		}
	}

	void PackSelectState::init()
	{
		this->confirm_delete_ = false;
		this->delete_modal_focus_ = 1;
		this->delete_raw_message_.clear();
		this->delete_message_.clear();
		this->pack_changed_ = false;
		this->last_reload_generation_ = this->session_->reload_generation();
		this->focus_zone_ = FocusZone::list;
		this->action_focus_ = 0;
		this->toast_text_.clear();
		this->toast_is_error_ = false;
		this->toast_timer_ = 0.0f;
		this->anim_time_ = 0.0f;
		this->session_->stop_rumble();
		this->refresh_view();
		this->rebuild_entries(false);
	}

	void PackSelectState::on_activated()
	{
		if (this->session_ != nullptr)
		{
			this->session_->set_focus_muted(false);
			this->session_->sync_post_fx();
			if (this->session_->reload_generation() != this->last_reload_generation_)
			{
				this->rebuild_entries(true);
				this->confirm_delete_ = false;
				this->delete_raw_message_.clear();
				this->delete_message_.clear();
				if (this->entries_.empty())
				{
					this->focus_zone_ = FocusZone::actions;
				}
			}
			this->refresh_view();
		}
	}

	void PackSelectState::on_deactivated()
	{
		if (this->session_ != nullptr)
		{
			this->session_->set_focus_muted(true);
		}
	}

	void PackSelectState::refresh_view()
	{
		if (this->session_ == nullptr)
		{
			return;
		}
		const PortraitView view = this->session_->portrait_view();
		this->viewport_ = view.viewport;
		this->camera_ = view.camera;
		this->view_height_ = view.logical_h;
		this->ensure_selected_visible();
		if (this->confirm_delete_)
		{
			this->rewrap_delete_message();
		}
	}

	std::size_t PackSelectState::rows_per_page() const noexcept
	{
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const float usable_h = (base_list_panel_h + eh) - 8.0f - pager_reserve_h;
		const int rows = static_cast<int>(std::floor((usable_h + card_gap) / card_stride));
		return static_cast<std::size_t>(std::max(3, rows));
	}

	std::size_t PackSelectState::page_count() const noexcept
	{
		if (this->entries_.empty())
		{
			return 1u;
		}
		const std::size_t rpp = this->rows_per_page();
		return (this->entries_.size() + rpp - 1u) / rpp;
	}

	void PackSelectState::ensure_selected_visible() noexcept
	{
		if (this->entries_.empty())
		{
			this->selected_index_ = 0;
			this->page_index_ = 0;
			return;
		}
		if (this->selected_index_ >= this->entries_.size())
		{
			this->selected_index_ = this->entries_.size() - 1u;
		}
		const std::size_t rpp = this->rows_per_page();
		this->page_index_ = this->selected_index_ / rpp;
	}

	void PackSelectState::rebuild_entries(bool preserve_selection)
	{
		std::string prev_id;
		std::string prev_dir;
		if (preserve_selection && this->selected_index_ < this->entries_.size())
		{
			prev_id = this->entries_[this->selected_index_].id;
			prev_dir = this->entries_[this->selected_index_].dir;
		}

		this->entries_.clear();
		this->entries_.reserve(this->session_->available_packs.size());

		for (const StagedPackInfo& info : this->session_->available_packs)
		{
			PackSummaryEntry entry;
			entry.id = info.id;
			entry.display_name = !info.display_name.empty() ? info.display_name : info.id;
			entry.dir = info.dir;
			entry.source = !info.source.empty() ? info.source : "bundled";
			entry.valid = info.valid;
			entry.error_summary = info.error_summary;
			entry.is_active =
				info.valid &&
				info.id == this->session_->active_pack_id &&
				(this->session_->pack_dir.empty() ||
					paths_refer_to_same_dir(info.dir, this->session_->pack_dir));
			entry.shadows_active_id =
				info.valid &&
				!entry.is_active &&
				!this->session_->active_pack_id.empty() &&
				info.id == this->session_->active_pack_id;
			const bool active_protected = is_protected_active_pack(
				entry.id, entry.dir,
				this->session_->active_pack_id, this->session_->pack_dir);
			entry.is_user_installed =
				entry.source == "user" &&
				is_safe_user_pack_directory(entry.dir, entry.id);
			entry.can_delete = entry.is_user_installed && !active_protected;

			if (entry.is_active)
			{
				const world::PackData& active = this->session_->pack;
				entry.display_name = !active.display_name.empty() ? active.display_name : entry.display_name;
				entry.author = active.author;
				entry.version = active.version;
				entry.description = active.description;
				entry.icon = active.icon;
				entry.currency_name = active.currency_name;
				entry.swatches = extract_raw_palette_swatches(active.palette);
				entry.has_palette = true;

				entry.has_total_clubs = true;
				entry.total_clubs = static_cast<int>(active.clubs.size());
				for (const world::ClubDef& club : active.clubs)
				{
					for (const world::NpcDef& npc : club.npcs)
					{
						if (npc.role == world::NpcRole::champion)
						{
							entry.has_champion = true;
							break;
						}
					}
					if (entry.has_champion)
					{
						break;
					}
				}
				entry.has_total_cards = true;
				entry.total_cards = world::collection_total_unique(active);
				entry.has_total_puzzles = true;
				entry.total_puzzles = static_cast<int>(active.puzzles.size());

				entry.has_save = this->session_->has_existing_save;
				entry.has_resume =
					this->session_->enable_saves && this->session_->has_resume_snapshot;
				if (entry.has_save)
				{
					const world::CampaignSave& save = this->session_->save;
					entry.earned_badges = static_cast<int>(save.earned_badge_club_ids.size());
					entry.owned_cards = world::collection_unique_owned(save, active);
					entry.solved_puzzles = static_cast<int>(save.solved_puzzle_ids.size());
					entry.champion_defeated = save.champion_defeated;
					entry.wins = save.wins;
					entry.losses = save.losses;
					entry.draws = save.draws;
				}
			}
			else
			{
				const std::filesystem::path pack_root = labrador::path_from_utf8(info.dir);
				if (info.valid && !info.dir.empty())
				{
					try
					{
						const labrador::JsonDocument doc = read_pack_json_safe(pack_root, "pack.json");
						const labrador::JsonValue root = doc.root();
						root.reject_unknown_keys(k_pack_manifest_keys);
						entry.display_name = root.string_or("display_name", entry.display_name);
						entry.currency_name = root.string_or("currency_name", "");
						entry.author = root.string_or("author", "");
						entry.version = root.string_or("version", "");
						entry.description = root.string_or("description", "");
						entry.icon = root.string_or("icon", "");
					}
					catch (const std::exception&)
					{
						// Keep staged manifest fields already captured by discover_staged_packs().
					}
				}

				if (!info.dir.empty())
				{
					try
					{
						const std::filesystem::path pal_path = pack_root / "palette.json";
						std::error_code ec;
						if (std::filesystem::exists(pal_path, ec) && !ec)
						{
							const labrador::JsonDocument doc = read_pack_json_safe(pack_root, "palette.json");
							const labrador::JsonValue root = doc.root();
							root.reject_unknown_keys(k_palette_keys);
							world::PaletteInfo pinfo;
							pinfo.name = root.string("name");
							pinfo.max_colors = root.integer("max_colors");
							pinfo.bg_hex = root.string("bg_hex");
							pinfo.panel_hex = root.string("panel_hex");
							pinfo.border_hex = root.string("border_hex");
							pinfo.accent_hex = root.string("accent_hex");
							pinfo.text_hex = root.string("text_hex");
							entry.swatches = extract_raw_palette_swatches(pinfo);
							entry.has_palette = true;
						}
					}
					catch (const std::exception&)
					{
					}
				}

				std::unordered_set<std::string> collectible_card_ids;
				bool has_collectible_card_ids = false;
				if (info.valid && !info.dir.empty())
				{
					try
					{
						const std::filesystem::path clubs_path = pack_root / "clubs.json";
						std::error_code ec;
						if (std::filesystem::exists(clubs_path, ec) && !ec)
						{
							const labrador::JsonDocument doc = read_pack_json_safe(pack_root, "clubs.json");
							const labrador::JsonValue root = doc.root();
							constexpr std::array<std::string_view, 1> allowed = { "clubs" };
							root.reject_unknown_keys(allowed);
							const labrador::JsonValue clubs_node = root.array("clubs");
							entry.total_clubs = static_cast<int>(clubs_node.size());
							entry.has_total_clubs = true;
							codec::require_element_limit(
								clubs_node, clubs_node.size(), codec::k_max_array_items, "clubs");
							for (std::size_t ci = 0; ci < clubs_node.size() && !entry.has_champion; ++ci)
							{
								const labrador::JsonValue club_node = clubs_node.at(ci);
								if (!club_node.has("npcs"))
								{
									continue;
								}
								const labrador::JsonValue npcs_node = club_node.array("npcs");
								codec::require_element_limit(
									npcs_node, npcs_node.size(), codec::k_max_array_items, "npcs");
								for (std::size_t ni = 0; ni < npcs_node.size(); ++ni)
								{
									const labrador::JsonValue npc_node = npcs_node.at(ni);
									if (npc_node.has("role") &&
										npc_node.string("role") == "champion")
									{
										entry.has_champion = true;
										break;
									}
								}
							}
						}
					}
					catch (const std::exception&)
					{
					}

					try
					{
						const std::filesystem::path cards_path = pack_root / "cards.json";
						std::error_code ec;
						if (std::filesystem::exists(cards_path, ec) && !ec)
						{
							const labrador::JsonDocument doc = read_pack_json_safe(pack_root, "cards.json");
							const labrador::JsonValue root = doc.root();
							constexpr std::array<std::string_view, 1> allowed = { "cards" };
							root.reject_unknown_keys(allowed);
							const labrador::JsonValue cards_node = root.array("cards");
							codec::require_element_limit(
								cards_node, cards_node.size(), codec::k_max_array_items, "cards");
							for (std::size_t ci = 0; ci < cards_node.size(); ++ci)
							{
								const labrador::JsonValue node = cards_node.at(ci);
								rules::CardDef card;
								card.id = node.identifier("id");
								card.type = codec::parse_enum_field(
									node, "type", rules::parse_card_type);
								card.is_token = node.boolean_or("is_token", false);
								card.enters_tapped = node.boolean_or("enters_tapped", false);
								if (node.has("subtypes"))
								{
									card.subtypes = codec::read_string_array(node, "subtypes");
								}
								auto push_unique_color = [&](rules::ManaColor c) noexcept
								{
									if (!card.produces_colors.contains(c))
									{
										card.produces_colors.push_back(c);
									}
								};
								if (node.has("produces"))
								{
									push_unique_color(codec::parse_enum_field(
										node, "produces", rules::parse_mana_color));
								}
								if (node.has("produces_colors"))
								{
									for (const rules::ManaColor c : codec::read_color_array(
										node, "produces_colors"))
									{
										push_unique_color(c);
									}
								}
								if (!card.is_token && !world::is_basic_land(card))
								{
									collectible_card_ids.insert(std::move(card.id));
								}
							}
							entry.total_cards = static_cast<int>(collectible_card_ids.size());
							entry.has_total_cards = true;
							has_collectible_card_ids = true;
						}
					}
					catch (const std::exception&)
					{
					}

					try
					{
						const std::filesystem::path puzzles_path = pack_root / "puzzles.json";
						std::error_code ec;
						if (std::filesystem::exists(puzzles_path, ec) && !ec)
						{
							const labrador::JsonDocument doc = read_pack_json_safe(pack_root, "puzzles.json");
							const labrador::JsonValue root = doc.root();
							constexpr std::array<std::string_view, 1> allowed = { "puzzles" };
							root.reject_unknown_keys(allowed);
							entry.total_puzzles = static_cast<int>(root.array("puzzles").size());
							entry.has_total_puzzles = true;
						}
						else
						{
							entry.total_puzzles = 0;
							entry.has_total_puzzles = true;
						}
					}
					catch (const std::exception&)
					{
					}
				}

				if (info.valid)
				{
					read_save_header_into_entry(
						entry.id,
						this->session_->enable_saves,
						has_collectible_card_ids ? &collectible_card_ids : nullptr,
						entry);
				}
			}

			entry.completion_percent = compute_completion_percent(
				entry.has_save,
				entry.has_total_clubs,
				entry.earned_badges,
				entry.total_clubs,
				entry.has_total_cards,
				entry.owned_cards,
				entry.total_cards,
				entry.has_total_puzzles,
				entry.solved_puzzles,
				entry.total_puzzles,
				entry.has_champion,
				entry.champion_defeated);
			this->entries_.push_back(std::move(entry));
		}

		// Sort active pack first (then valid before quarantined, alphabetical by display name/id).
		rules::compact_sort(
			this->entries_.begin(),
			this->entries_.end(),
			[](const PackSummaryEntry& a, const PackSummaryEntry& b)
			{
				if (a.is_active != b.is_active) return a.is_active;
				if (a.valid != b.valid) return a.valid;
				if (a.display_name != b.display_name) return a.display_name < b.display_name;
				if (a.id != b.id) return a.id < b.id;
				return a.source < b.source;
			});

		this->selected_index_ = 0;
		if (preserve_selection && !prev_id.empty())
		{
			for (std::size_t i = 0; i < this->entries_.size(); ++i)
			{
				if (this->entries_[i].id == prev_id &&
					(prev_dir.empty() || this->entries_[i].dir == prev_dir))
				{
					this->selected_index_ = i;
					break;
				}
			}
		}
		else
		{
			for (std::size_t i = 0; i < this->entries_.size(); ++i)
			{
				if (this->entries_[i].is_active)
				{
					this->selected_index_ = i;
					break;
				}
			}
		}
		this->ensure_selected_visible();
		this->last_reload_generation_ = this->session_->reload_generation();
	}

	bool PackSelectState::can_activate_selected() const noexcept
	{
		if (this->selected_index_ >= this->entries_.size())
		{
			return false;
		}
		const PackSummaryEntry& entry = this->entries_[this->selected_index_];
		return entry.valid && !entry.is_active && !entry.shadows_active_id;
	}

	bool PackSelectState::can_delete_selected() const noexcept
	{
		if (this->selected_index_ >= this->entries_.size())
		{
			return false;
		}
		return this->entries_[this->selected_index_].can_delete;
	}

	void PackSelectState::show_toast(const std::string& text, bool is_error, float duration)
	{
		// Keep toast text single-line to fit the 24px toast banner without overflowing;
		// full multi-line diagnostics remain in GameSession::show_status_banner().
		std::string sanitized;
		sanitized.reserve(text.size());
		bool prev_space = false;
		for (const char ch : text)
		{
			if (ch == '\r' || ch == '\n' || ch == '\t')
			{
				if (!sanitized.empty() && !prev_space)
				{
					sanitized.push_back(' ');
					prev_space = true;
				}
				continue;
			}
			sanitized.push_back(ch);
			prev_space = (ch == ' ');
		}
		this->toast_text_ = trim_utf8(sanitized);
		this->toast_is_error_ = is_error;
		this->toast_timer_ = duration;
	}

	void PackSelectState::rewrap_delete_message()
	{
		if (this->session_ == nullptr || this->session_->app == nullptr ||
			this->delete_raw_message_.empty())
		{
			return;
		}
		const labrador::RenderResources* resources = this->session_->app->render_resources();
		if (resources == nullptr)
		{
			return;
		}
		const labrador::FontHandle msg_font = route_accessible_font(this->session_->small_font);
		this->delete_message_ = wrap_utf8_text(
			*resources, msg_font, this->delete_raw_message_, 212.0f, this->camera_.scale);
	}

	void PackSelectState::announce_list_focus()
	{
		if (this->selected_index_ >= this->entries_.size())
		{
			return;
		}
		const PackSummaryEntry& entry = this->entries_[this->selected_index_];
		std::string text = entry.display_name;
		if (!entry.valid)
		{
			text += ", invalid";
		}
		else if (entry.is_active)
		{
			text += ", active";
		}
		else if (entry.shadows_active_id)
		{
			text += ", same ID as active pack";
		}
		text += ", " + source_badge_label(entry.source);
		if (entry.valid && entry.has_save)
		{
			text += ", " + std::to_string(entry.completion_percent) + "% complete";
		}
		this->session_->announce_accessibility(text, false);
	}

	void PackSelectState::announce_action_focus()
	{
		std::string text;
		switch (this->action_focus_)
		{
		case 0:
			if (this->selected_index_ < this->entries_.size() &&
				this->entries_[this->selected_index_].is_active)
			{
				text = "Active, disabled";
			}
			else if (this->selected_index_ < this->entries_.size() &&
				!this->entries_[this->selected_index_].valid)
			{
				text = "Invalid, disabled";
			}
			else if (this->selected_index_ < this->entries_.size() &&
				this->entries_[this->selected_index_].shadows_active_id)
			{
				text = "Same ID active, disabled";
			}
			else
			{
				text = this->can_activate_selected() ? "Activate" : "Activate, disabled";
			}
			break;
		case 1:
			text = "Import zip";
			break;
		case 2:
			text = "Rescan";
			break;
		case 3:
			text = this->can_delete_selected() ? "Delete" : "Delete, disabled";
			break;
		case 4:
			text = "Back";
			break;
		default:
			return;
		}
		this->session_->announce_accessibility(text, false);
	}

	void PackSelectState::activate_selected()
	{
		if (this->selected_index_ >= this->entries_.size())
		{
			return;
		}
		const PackSummaryEntry& entry = this->entries_[this->selected_index_];
		if (!entry.valid)
		{
			const std::string msg = "Pack is quarantined and cannot be loaded";
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast(msg, true, 3.0f);
			this->session_->announce_accessibility(msg, true);
			return;
		}
		if (entry.is_active)
		{
			const std::string msg = "Already active";
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.55f);
			this->show_toast(msg, false, 1.8f);
			this->session_->announce_accessibility(msg, false);
			return;
		}
		if (entry.shadows_active_id ||
			(!this->session_->active_pack_id.empty() &&
				entry.id == this->session_->active_pack_id))
		{
			const std::string msg =
				"Same pack ID '" + entry.id + "' is already active from another folder";
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast(msg, true, 3.6f);
			this->session_->show_status_banner(msg, 4.0f, true);
			this->session_->announce_accessibility(msg, true);
			return;
		}
		this->session_->stop_rumble();
		try
		{
			this->session_->switch_pack(entry.id);
		}
		catch (const std::exception& err)
		{
			const std::string warning = this->session_->take_warning();
			const std::string msg = warning.empty() ? std::string(err.what()) : warning;
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast(msg, true, 3.6f);
			this->session_->announce_accessibility(msg, true);
			return;
		}

		this->pack_changed_ = true;
		this->session_->audio.play_sfx(SfxId::ui_tap);
		const std::string msg = "Active pack: " + this->session_->pack.display_name;
		this->session_->announce_accessibility(msg, false);
		if (!this->session_->has_warning())
		{
			this->session_->show_status_banner(msg, 2.2f, false);
		}
		this->close_state();
	}

	void PackSelectState::import_pack_zip()
	{
		std::string status;
		if (!request_import_pack_zip(&status))
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			if (!status.empty())
			{
				const bool is_err = (status != "Pack import canceled.");
				this->show_toast(status, is_err, 3.6f);
				this->session_->announce_accessibility(status, is_err);
			}
			return;
		}
		this->session_->audio.play_sfx(SfxId::ui_tap);
		if (!status.empty())
		{
			this->show_toast(status, false, 2.2f);
			this->session_->announce_accessibility(status, false);
		}
	}

	void PackSelectState::poll_pack_zip_import()
	{
		const std::optional<PackZipImportEvent> event = poll_imported_pack_zip();
		if (!event.has_value())
		{
			return;
		}
		if (!event->ok)
		{
			const std::string err = event->error.empty()
				? std::string("Pack ZIP import failed.")
				: event->error;
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast(err, true, 5.0f);
			this->session_->show_status_banner(err, 5.5f, true);
			if (!event->already_announced)
			{
				this->session_->announce_accessibility(err, true);
			}
			return;
		}

		const auto cleanup_staged_dir = [&event]() noexcept
		{
			if (!event->is_staged_dir || event->path.empty())
			{
				return;
			}
			try
			{
				const std::filesystem::path staged = labrador::path_from_utf8(event->path);
				const std::string name = labrador::path_to_utf8(staged.filename());
				if (name.empty() || name.front() != '.' || name == "." || name == "..")
				{
					return;
				}
				std::error_code rm_ec;
				const std::filesystem::file_status st = std::filesystem::symlink_status(staged, rm_ec);
				if (!rm_ec && st.type() == std::filesystem::file_type::directory)
				{
					std::filesystem::remove_all(staged, rm_ec);
				}
			}
			catch (...)
			{
			}
		};

		std::string packs_root_utf8;
		try
		{
			const std::filesystem::path root = user_packs_root_path();
			if (root.empty())
			{
				throw std::runtime_error("Could not resolve user packs directory.");
			}
			std::error_code ec;
			std::filesystem::create_directories(root, ec);
			if (ec)
			{
				throw std::runtime_error("Could not create user packs directory: " + ec.message());
			}
			packs_root_utf8 = labrador::path_to_utf8(root);
		}
		catch (const std::exception& err)
		{
			cleanup_staged_dir();
#if defined(__EMSCRIPTEN__)
			if (event->is_staged_dir)
			{
				labrador::sync_user_save_directory();
			}
#endif
			const std::string msg = err.what();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast(msg, true, 5.0f);
			this->session_->show_status_banner(msg, 5.5f, true);
			this->session_->announce_accessibility(msg, true);
			return;
		}

		std::vector<std::string> builtin_ids;
		bool active_is_non_user = false;
		const std::string& active_id = this->session_->active_pack_id;
		for (const StagedPackInfo& info : this->session_->available_packs)
		{
			if (!world::is_valid_slug(info.id))
			{
				continue;
			}
			if (info.source != "user")
			{
				builtin_ids.push_back(info.id);
				if (info.id == active_id)
				{
					active_is_non_user = true;
				}
			}
		}
		// Prevent overwriting the currently active pack on disk (matching open_delete_modal()).
		if (world::is_valid_slug(active_id) &&
			std::find(builtin_ids.begin(), builtin_ids.end(), active_id) == builtin_ids.end())
		{
			builtin_ids.push_back(active_id);
		}

		ZipImportResult result;
		if (event->is_staged_dir)
		{
			result = validate_and_commit_staged_pack(
				event->path, packs_root_utf8, builtin_ids);
		}
#if !defined(__EMSCRIPTEN__)
		else
		{
			result = import_pack_zip_file(event->path, packs_root_utf8, builtin_ids);
		}
#else
		else
		{
			result.ok = false;
			result.error = "Direct ZIP file import is unavailable on web builds.";
		}
#endif

		if (!result.ok)
		{
#if defined(__EMSCRIPTEN__)
			if (event->is_staged_dir)
			{
				// DirCleanupGuard inside validate_and_commit_staged_pack has removed
				// the .incoming_ staging directory from MEMFS; flush to IDBFS so
				// persistent storage stays consistent on validation failure.
				labrador::sync_user_save_directory();
			}
#endif
			std::string err = result.error.empty()
				? std::string("Pack ZIP validation failed.")
				: result.error;
			if (!active_is_non_user && active_id != "demo" &&
				err == ("Pack ID '" + active_id +
					"' collides with a reserved or built-in pack and cannot be imported."))
			{
				err = "Switch to another pack before re-importing '" + active_id + "'.";
			}
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast(err, true, 5.0f);
			this->session_->show_status_banner(err, 5.5f, true);
			this->session_->announce_accessibility(err, true);
			return;
		}

		this->session_->refresh_available_packs();
		this->rebuild_entries(false);
		for (std::size_t i = 0; i < this->entries_.size(); ++i)
		{
			if (this->entries_[i].id == result.pack_id)
			{
				this->selected_index_ = i;
				this->ensure_selected_visible();
				if (this->entries_[i].source == "user")
				{
					break;
				}
			}
		}
		this->focus_zone_ = FocusZone::list;

		std::string msg = "Installed pack: " + result.pack_id +
			" (" + std::to_string(result.file_count) +
			(result.file_count == 1u ? " file)" : " files)");
		std::string warning_banner_msg;
		if (!result.warnings.empty())
		{
			msg += " [" + std::to_string(result.warnings.size()) + " warn]";
			for (const std::string& warning : result.warnings)
			{
				record_diagnostics_line(
					"Pack import warning (" + result.pack_id + "): " + warning);
			}
			warning_banner_msg = "Import warning: " + result.warnings.front();
			if (result.warnings.size() > 1u)
			{
				warning_banner_msg +=
					" (+" + std::to_string(result.warnings.size() - 1u) + " more)";
			}
		}

		const SyncFeedback sync = sync_pack_change_with_feedback(
			this->session_,
			"Pack install sync failed for '" + result.pack_id + "': ",
			msg,
			warning_banner_msg);
		if (sync.completed_sync)
		{
			if (!sync.succeeded)
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->show_toast(sync.error, true, 5.0f);
				this->session_->show_status_banner(sync.error, 6.0f, true);
				this->session_->announce_accessibility(sync.error, true);
			}
			else
			{
				if (!warning_banner_msg.empty())
				{
					this->session_->show_status_banner(warning_banner_msg, 5.5f, false);
				}
				else
				{
					this->session_->clear_status_banner();
				}
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->show_toast(msg, false, 3.8f);
				this->session_->announce_accessibility(
					warning_banner_msg.empty() ? msg : (msg + ". " + warning_banner_msg),
					false);
			}
		}
		else
		{
			const std::string pending_msg = "Saving pack: " + result.pack_id + "...";
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->show_toast(pending_msg, false, 3.0f);
			this->session_->show_status_banner(pending_msg, 4.0f, false);
			this->session_->announce_accessibility(pending_msg, false);
		}
	}

	void PackSelectState::rescan_packs()
	{
		try
		{
			this->session_->refresh_available_packs();
			this->rebuild_entries(true);
			std::size_t invalid_count = 0;
			for (const PackSummaryEntry& entry : this->entries_)
			{
				if (!entry.valid)
				{
					++invalid_count;
				}
			}
			std::string msg = "Found " + std::to_string(this->entries_.size()) + " pack(s)";
			if (invalid_count > 0)
			{
				msg += " (" + std::to_string(invalid_count) + " invalid)";
			}
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->show_toast(msg, invalid_count > 0, 2.6f);
			this->session_->announce_accessibility(msg, invalid_count > 0);
		}
		catch (const std::exception& err)
		{
			const std::string msg = std::string("Rescan failed: ") + err.what();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast(msg, true, 3.4f);
			this->session_->announce_accessibility(msg, true);
		}
	}

	void PackSelectState::open_delete_modal()
	{
		if (this->selected_index_ >= this->entries_.size())
		{
			return;
		}
		const PackSummaryEntry& entry = this->entries_[this->selected_index_];
		if (!entry.is_user_installed)
		{
			const std::string msg = "Only user-installed packs can be deleted";
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast(msg, true, 2.6f);
			this->session_->announce_accessibility(msg, true);
			return;
		}
		if (entry.is_active ||
			is_protected_active_pack(
				entry.id, entry.dir,
				this->session_->active_pack_id, this->session_->pack_dir))
		{
			const std::string msg = "Switch to another pack before deleting";
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast(msg, true, 2.8f);
			this->session_->announce_accessibility(msg, true);
			return;
		}
		this->delete_raw_message_ =
			"Delete '" + entry.display_name + "' (" + entry.id +
			") from your user packs folder? Saved progress stays intact.";
		this->rewrap_delete_message();
		this->delete_modal_focus_ = 1; // Default CANCEL
		this->confirm_delete_ = true;
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->session_->announce_accessibility(
			"Delete pack? " + this->delete_raw_message_ + " Cancel focused.", true);
	}

	void PackSelectState::confirm_delete_selected()
	{
		this->confirm_delete_ = false;
		this->delete_raw_message_.clear();
		this->delete_message_.clear();
		if (this->selected_index_ >= this->entries_.size())
		{
			return;
		}
		const PackSummaryEntry entry = this->entries_[this->selected_index_];
		if (!entry.can_delete ||
			entry.is_active ||
			is_protected_active_pack(
				entry.id, entry.dir,
				this->session_->active_pack_id, this->session_->pack_dir) ||
			!is_safe_user_pack_directory(entry.dir, entry.id))
		{
			const std::string msg = "Refused to delete non-user or active pack";
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast(msg, true, 3.0f);
			this->session_->announce_accessibility(msg, true);
			return;
		}

		std::error_code ec;
		const std::filesystem::path target = labrador::path_from_utf8(entry.dir);
		std::filesystem::remove_all(target, ec);
		if (ec)
		{
			const std::string msg = "Delete failed: " + ec.message();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast(msg, true, 3.4f);
			this->session_->announce_accessibility(msg, true);
			return;
		}
		this->session_->refresh_available_packs();
		this->rebuild_entries(false);
		const std::string msg = "Deleted pack: " + entry.display_name;
		const SyncFeedback sync = sync_pack_change_with_feedback(
			this->session_,
			"Pack delete sync failed for '" + entry.id + "': ",
			msg,
			{});
		this->session_->audio.play_sfx(SfxId::ui_back);
		if (sync.completed_sync)
		{
			if (!sync.succeeded)
			{
				this->show_toast(sync.error, true, 5.0f);
				this->session_->show_status_banner(sync.error, 6.0f, true);
				this->session_->announce_accessibility(sync.error, true);
			}
			else
			{
				this->show_toast(msg, false, 2.6f);
				this->session_->announce_accessibility(msg, false);
			}
		}
		else
		{
			const std::string pending_msg = "Deleting pack: " + entry.display_name + "...";
			this->show_toast(pending_msg, false, 3.0f);
			this->session_->show_status_banner(pending_msg, 4.0f, false);
			this->session_->announce_accessibility(pending_msg, false);
		}
	}

	void PackSelectState::close_state()
	{
		this->session_->stop_rumble();
		auto cb = std::move(this->on_close_);
		const bool changed = this->pack_changed_;
		this->context()->pop();
		if (cb)
		{
			cb(changed);
		}
	}

	void PackSelectState::update(float dt)
	{
		this->session_->poll_audio(dt);
		if (this->session_->reload_generation() != this->last_reload_generation_)
		{
			this->rebuild_entries(true);
			this->confirm_delete_ = false;
			this->delete_raw_message_.clear();
			this->delete_message_.clear();
			if (this->entries_.empty())
			{
				this->focus_zone_ = FocusZone::actions;
			}
			this->refresh_view();
		}
		this->anim_time_ += dt;
		if (this->toast_timer_ > 0.0f)
		{
			this->toast_timer_ = std::max(0.0f, this->toast_timer_ - dt);
		}
		if (!this->confirm_delete_)
		{
			this->poll_pack_zip_import();
		}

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
		const float modal_dy = std::floor(eh * 0.5f);
		const labrador::RectangleF modal_rect = offset_rect_y(modal_panel_base, modal_dy);
		const labrador::RectangleF confirm_rect = offset_rect_y(modal_confirm_base, modal_dy);
		const labrador::RectangleF cancel_rect = offset_rect_y(modal_cancel_base, modal_dy);

		if (ui.is_pressed(UiNavAction::cancel))
		{
			if (this->confirm_delete_)
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->confirm_delete_ = false;
				this->delete_raw_message_.clear();
				this->delete_message_.clear();
				this->session_->announce_accessibility("Delete canceled", false);
			}
			else
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->close_state();
			}
			return;
		}

		if (this->confirm_delete_)
		{
			if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right) ||
				ui.is_pressed(UiNavAction::up) || ui.is_pressed(UiNavAction::down))
			{
				this->delete_modal_focus_ = 1 - this->delete_modal_focus_;
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.55f);
				this->session_->announce_accessibility(
					this->delete_modal_focus_ == 0 ? "Delete pack" : "Cancel", false);
				return;
			}
			if (ui.is_pressed(UiNavAction::confirm))
			{
				if (this->delete_modal_focus_ == 0)
				{
					this->confirm_delete_selected();
				}
				else
				{
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->confirm_delete_ = false;
					this->delete_raw_message_.clear();
					this->delete_message_.clear();
					this->session_->announce_accessibility("Delete canceled", false);
				}
				return;
			}
			if (!tap_rel)
			{
				return;
			}
			if (contains(confirm_rect, tap_pos))
			{
				this->confirm_delete_selected();
			}
			else if (contains(cancel_rect, tap_pos) || !contains(modal_rect, tap_pos))
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->confirm_delete_ = false;
				this->delete_raw_message_.clear();
				this->delete_message_.clear();
				this->session_->announce_accessibility("Delete canceled", false);
			}
			return;
		}

		const std::size_t rpp = this->rows_per_page();
		const std::size_t pages = this->page_count();
		auto flip_page = [&](int delta)
		{
			if (pages <= 1u || this->entries_.empty())
			{
				return;
			}
			const std::size_t next_page = static_cast<std::size_t>(
				(static_cast<int>(this->page_index_) + delta + static_cast<int>(pages)) %
				static_cast<int>(pages));
			this->page_index_ = next_page;
			const std::size_t offset = this->selected_index_ % rpp;
			this->selected_index_ = std::min(
				next_page * rpp + offset,
				this->entries_.size() - 1u);
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			this->announce_list_focus();
		};

		if (std::abs(ptr.wheel_delta) > 0.1f && pages > 1u)
		{
			flip_page(ptr.wheel_delta > 0.0f ? -1 : 1);
			return;
		}
		if (ui.is_pressed(UiNavAction::alt_x))
		{
			this->rescan_packs();
			return;
		}
		if (ui.is_pressed(UiNavAction::tab_prev))
		{
			flip_page(-1);
			return;
		}
		if (ui.is_pressed(UiNavAction::tab_next))
		{
			flip_page(1);
			return;
		}

		if (this->entries_.empty())
		{
			this->focus_zone_ = FocusZone::actions;
		}

		if (this->focus_zone_ == FocusZone::list)
		{
			if (ui.is_pressed(UiNavAction::up))
			{
				if (this->selected_index_ > 0)
				{
					--this->selected_index_;
					this->ensure_selected_visible();
					this->announce_list_focus();
				}
				else
				{
					this->focus_zone_ = FocusZone::actions;
					this->action_focus_ = 4;
					this->announce_action_focus();
				}
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				return;
			}
			if (ui.is_pressed(UiNavAction::down))
			{
				if (this->selected_index_ + 1u < this->entries_.size())
				{
					++this->selected_index_;
					this->ensure_selected_visible();
					this->announce_list_focus();
				}
				else
				{
					this->focus_zone_ = FocusZone::actions;
					this->action_focus_ = this->can_activate_selected() ? 0 : 1;
					this->announce_action_focus();
				}
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				return;
			}
			if (ui.is_pressed(UiNavAction::left))
			{
				flip_page(-1);
				return;
			}
			if (ui.is_pressed(UiNavAction::right))
			{
				flip_page(1);
				return;
			}
			if (ui.is_pressed(UiNavAction::confirm))
			{
				if (this->can_activate_selected())
				{
					this->activate_selected();
				}
				else
				{
					this->focus_zone_ = FocusZone::actions;
					this->action_focus_ = 1; // Import Zip
					this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
					this->announce_action_focus();
				}
				return;
			}
		}
		else
		{
			if (ui.is_pressed(UiNavAction::left))
			{
				if (this->action_focus_ < 2)
				{
					this->action_focus_ ^= 1;
				}
				else
				{
					this->action_focus_ = 2 + ((this->action_focus_ - 2 + 2) % 3);
				}
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				this->announce_action_focus();
				return;
			}
			if (ui.is_pressed(UiNavAction::right))
			{
				if (this->action_focus_ < 2)
				{
					this->action_focus_ ^= 1;
				}
				else
				{
					this->action_focus_ = 2 + ((this->action_focus_ - 2 + 1) % 3);
				}
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				this->announce_action_focus();
				return;
			}
			if (ui.is_pressed(UiNavAction::up))
			{
				if (this->action_focus_ >= 2)
				{
					this->action_focus_ = (this->action_focus_ == 4) ? 1 : 0;
					this->announce_action_focus();
				}
				else if (!this->entries_.empty())
				{
					this->focus_zone_ = FocusZone::list;
					const std::size_t page_end = std::min(
						(this->page_index_ + 1u) * rpp,
						this->entries_.size());
					this->selected_index_ = page_end - 1u;
					this->announce_list_focus();
				}
				else
				{
					this->action_focus_ = (this->action_focus_ == 0) ? 2 : 4;
					this->announce_action_focus();
				}
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				return;
			}
			if (ui.is_pressed(UiNavAction::down))
			{
				if (this->action_focus_ < 2)
				{
					this->action_focus_ = (this->action_focus_ == 0) ? 2 : 4;
					this->announce_action_focus();
				}
				else if (!this->entries_.empty())
				{
					this->focus_zone_ = FocusZone::list;
					this->selected_index_ = this->page_index_ * rpp;
					this->announce_list_focus();
				}
				else
				{
					this->action_focus_ = (this->action_focus_ == 4) ? 1 : 0;
					this->announce_action_focus();
				}
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				return;
			}
			if (ui.is_pressed(UiNavAction::confirm))
			{
				switch (this->action_focus_)
				{
				case 0: this->activate_selected(); return;
				case 1: this->import_pack_zip(); return;
				case 2: this->rescan_packs(); return;
				case 3: this->open_delete_modal(); return;
				case 4:
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->close_state();
					return;
				default:
					return;
				}
			}
		}

		if (!tap_rel)
		{
			return;
		}

		if (pages > 1u)
		{
			if (contains(prev_page_rect(eh), tap_pos))
			{
				flip_page(-1);
				return;
			}
			if (contains(next_page_rect(eh), tap_pos))
			{
				flip_page(1);
				return;
			}
		}

		const std::size_t page_start = this->page_index_ * rpp;
		const std::size_t page_end = std::min(page_start + rpp, this->entries_.size());
		for (std::size_t i = page_start; i < page_end; ++i)
		{
			const std::size_t slot = i - page_start;
			if (contains(card_rect_for_slot(slot), tap_pos))
			{
				this->selected_index_ = i;
				this->focus_zone_ = FocusZone::list;
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.55f);
				this->announce_list_focus();
				return;
			}
		}

		if (contains(action_rect(0, eh), tap_pos))
		{
			this->activate_selected();
			return;
		}
		if (contains(action_rect(1, eh), tap_pos))
		{
			this->import_pack_zip();
			return;
		}
		if (contains(action_rect(2, eh), tap_pos))
		{
			this->rescan_packs();
			return;
		}
		if (contains(action_rect(3, eh), tap_pos))
		{
			this->open_delete_modal();
			return;
		}
		if (contains(action_rect(4, eh), tap_pos))
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->close_state();
		}
	}

	void PackSelectState::on_window_size_changed(int width, int height)
	{
		this->session_->on_window_size_changed(width, height);
		this->refresh_view();
	}

	void PackSelectState::draw(labrador::Renderer& renderer) const
	{
		renderer.set_view_count(1);
		labrador::DrawList list = renderer.view(0);
		if (!list.valid())
		{
			return;
		}

		const GameSession& session = *this->session_;
		const PaletteColours palette = session.effective_palette();
		const labrador::RenderResources& resources = *session.app->render_resources();

		list.set_viewport(this->viewport_);
		list.set_camera(this->camera_);
		list.set_filter(labrador::TextureFilter::point);

		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const float cam_scale = this->camera_.scale;

		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
			palette.bg);

		// Header
		std::size_t invalid_count = 0;
		for (const PackSummaryEntry& entry : this->entries_)
		{
			if (!entry.valid)
			{
				++invalid_count;
			}
		}
		draw_panel(list, header_panel, palette.border, palette.panel, 1.5f);
		draw_centered_text(
			list, resources, session.title_font,
			labrador::RectangleF(header_panel.x, header_panel.y + 1.0f, header_panel.width, 19.0f),
			"PACK SELECT", palette.accent);
		std::string sub = std::to_string(this->entries_.size()) +
			(this->entries_.size() == 1u ? " pack" : " packs");
		if (invalid_count > 0)
		{
			sub += "  |  " + std::to_string(invalid_count) + " invalid";
		}
		draw_centered_text(
			list, resources, session.small_font,
			labrador::RectangleF(header_panel.x, header_panel.y + 20.0f, header_panel.width, 12.0f),
			sub, invalid_count > 0 ? palette.danger : palette.text_muted);

		// Pack list panel
		const labrador::RectangleF list_panel(
			list_panel_x, list_panel_y, list_panel_w, base_list_panel_h + eh);
		draw_panel(list, list_panel, palette.border, palette.panel_alt, 1.5f);

		const std::size_t rpp = this->rows_per_page();
		const std::size_t pages = this->page_count();
		const std::size_t page_start = this->page_index_ * rpp;
		const std::size_t page_end = std::min(page_start + rpp, this->entries_.size());

		if (this->entries_.empty())
		{
			draw_centered_text(
				list, resources, session.mono_font,
				labrador::RectangleF(list_panel.x + 8.0f, list_panel.y + 92.0f,
					list_panel.width - 16.0f, 24.0f),
				"NO PACKS FOUND", palette.danger);
			draw_centered_text(
				list, resources, route_accessible_font(session.small_font),
				labrador::RectangleF(list_panel.x + 8.0f, list_panel.y + 118.0f,
					list_panel.width - 16.0f, 18.0f),
				"Press RESCAN to search pack roots.", palette.text_muted);
		}
		else
		{
			for (std::size_t i = page_start; i < page_end; ++i)
			{
				const PackSummaryEntry& entry = this->entries_[i];
				const std::size_t slot = i - page_start;
				const labrador::RectangleF rect = card_rect_for_slot(slot);
				const bool selected = (i == this->selected_index_);

				const labrador::Colour card_border = !entry.valid
					? palette.danger
					: (entry.is_active
						? palette.accent
						: (selected ? palette.text : palette.border));
				const labrador::Colour card_fill = selected ? palette.panel : palette.bg;
				draw_panel(list, rect, card_border, card_fill, selected ? 2.0f : 1.0f);
				if (entry.is_active || !entry.valid)
				{
					list.draw_rect(
						labrador::RectangleF(rect.x + 2.0f, rect.y + 2.0f, 2.0f, rect.height - 4.0f),
						!entry.valid ? palette.danger : palette.accent);
				}

				// Icon box (active pack draws real badge/overworld frame if present;
				// inactive packs stay lightweight using palette crest + monogram).
				const labrador::RectangleF icon_box(rect.x + 6.0f, rect.y + 6.0f, 30.0f, 30.0f);
				const labrador::Colour icon_bg = entry.has_palette ? entry.swatches[0] : palette.panel_alt;
				const labrador::Colour icon_border = !entry.valid
					? palette.danger
					: (entry.has_palette ? entry.swatches[2] : palette.border);
				const labrador::Colour icon_accent = !entry.valid
					? palette.danger
					: (entry.has_palette ? entry.swatches[3] : palette.accent);
				draw_panel(list, icon_box, icon_border, icon_bg, 1.0f);

				bool drew_sprite = false;
				if (entry.is_active && !entry.icon.empty())
				{
					const labrador::RectangleF sprite_dst(
						icon_box.x + 2.0f, icon_box.y + 2.0f,
						icon_box.width - 4.0f, icon_box.height - 4.0f);
					drew_sprite = session.assets.draw_badge(list, resources, entry.icon, sprite_dst);
					if (!drew_sprite)
					{
						drew_sprite = session.assets.draw_overworld_sprite(
							list, resources, entry.icon, sprite_dst);
					}
				}
				if (!drew_sprite)
				{
					const labrador::Colour panel_sw = entry.has_palette ? entry.swatches[1] : icon_bg;
					const labrador::Colour ink_sw = !entry.valid
						? palette.danger
						: (high_contrast_mode()
							? contrasting_ink(panel_sw)
							: (entry.has_palette ? entry.swatches[4] : icon_accent));
					const labrador::RectangleF inner_emblem(
						icon_box.x + 4.0f, icon_box.y + 4.0f,
						icon_box.width - 8.0f, icon_box.height - 8.0f);
					draw_panel(list, inner_emblem, icon_accent, panel_sw, 1.0f);
					if (entry.valid && entry.has_palette)
					{
						list.draw_rect(
							labrador::RectangleF(
								inner_emblem.x + 2.0f, inner_emblem.y + 2.0f,
								inner_emblem.width - 4.0f, 3.0f),
							icon_accent);
					}
					const std::string glyph = !entry.valid
						? std::string("!")
						: first_uppercase_glyph(entry.display_name);
					draw_centered_text(list, resources, session.mono_font, inner_emblem, glyph, ink_sw);
				}

				// 5-color palette swatch strip beneath icon (for both active and inactive valid packs)
				const labrador::RectangleF swatch_frame(rect.x + 6.0f, rect.y + 40.0f, 30.0f, 12.0f);
				list.draw_rect(
					swatch_frame,
					high_contrast_mode()
						? palette.border
						: (entry.has_palette ? entry.swatches[2] : palette.border));
				for (std::size_t s = 0; s < entry.swatches.size(); ++s)
				{
					const labrador::Colour sw = entry.has_palette
						? entry.swatches[s]
						: (s % 2 == 0 ? palette.panel_alt : palette.border);
					list.draw_rect(
						labrador::RectangleF(
							swatch_frame.x + 1.0f + static_cast<float>(s) * 5.6f,
							swatch_frame.y + 1.0f,
							5.6f,
							10.0f),
						sw);
				}

				// Row 1: Display name + Source/Invalid badge
				const float content_x = rect.x + 41.0f;
				const float content_right = rect.x + rect.width - 5.0f;
				float row1_left_bound = content_right;
				if (!entry.valid)
				{
					draw_pill(
						list, resources, session.small_font,
						row1_left_bound, rect.y + 4.0f, 12.0f,
						"INVALID", palette.text, palette.danger, contrasting_ink(palette.danger),
						cam_scale, &row1_left_bound);
					row1_left_bound -= 3.0f;
				}
				const std::string src_label = source_badge_label(entry.source);
				const labrador::Colour src_fill = (entry.source == "user")
					? palette.mana_colors[1]
					: palette.panel_alt;
				const labrador::Colour src_ink = (entry.source == "user")
					? contrasting_ink(palette.mana_colors[1])
					: palette.text_muted;
				draw_pill(
					list, resources, session.small_font,
					row1_left_bound, rect.y + 4.0f, 12.0f,
					src_label, palette.border, src_fill, src_ink,
					cam_scale, &row1_left_bound);

				const float name_budget = std::max(40.0f, row1_left_bound - content_x - 4.0f);
				draw_ui_text(
					list, session.mono_font,
					truncate_text(resources, session.mono_font, entry.display_name, name_budget, cam_scale),
					labrador::Vector2F(content_x, rect.y + 2.0f),
					!entry.valid ? palette.danger : (entry.is_active ? palette.accent : palette.text));

				// Row 2: Author/Version + Active/Resume pills
				float row2_left_bound = content_right;
				if (entry.valid && entry.has_resume)
				{
					draw_pill(
						list, resources, session.small_font,
						row2_left_bound, rect.y + 19.0f, 11.0f,
						"RESUME", palette.success, palette.bg, palette.success,
						cam_scale, &row2_left_bound);
					row2_left_bound -= 3.0f;
				}
				if (entry.is_active)
				{
					draw_pill(
						list, resources, session.small_font,
						row2_left_bound, rect.y + 19.0f, 11.0f,
						"ACTIVE", palette.text, palette.accent, contrasting_ink(palette.accent),
						cam_scale, &row2_left_bound);
				}

				std::string meta_line;
				if (!entry.author.empty())
				{
					meta_line = entry.author;
				}
				if (!entry.version.empty())
				{
					if (!meta_line.empty())
					{
						meta_line += " ";
					}
					meta_line += "v" + entry.version;
				}
				if (meta_line.empty())
				{
					meta_line = entry.id;
				}
				const float meta_budget = std::max(36.0f, row2_left_bound - content_x - 4.0f);
				draw_ui_text(
					list, session.small_font,
					truncate_text(resources, session.small_font, meta_line, meta_budget, cam_scale),
					labrador::Vector2F(content_x, rect.y + 18.0f),
					palette.text_muted);

				// Row 3: Metrics or error summary
				if (!entry.valid)
				{
					const std::string err = !entry.error_summary.empty()
						? entry.error_summary
						: std::string("Malformed pack manifest");
					draw_ui_text(
						list, session.small_font,
						truncate_text(resources, session.small_font, err, content_right - content_x, cam_scale),
						labrador::Vector2F(content_x, rect.y + 32.0f),
						palette.danger);
					draw_ui_text(
						list, session.small_font,
						"Quarantined - see details below",
						labrador::Vector2F(content_x, rect.y + 45.0f),
						palette.text_muted);
				}
				else
				{
					std::string metrics;
					labrador::Colour metrics_col = palette.text_muted;
					if (entry.has_save)
					{
						metrics = "B:" + std::to_string(entry.earned_badges);
						if (entry.has_total_clubs)
						{
							metrics += "/" + std::to_string(entry.total_clubs);
						}
						metrics += " C:" + std::to_string(entry.owned_cards);
						if (entry.has_total_cards)
						{
							metrics += "/" + std::to_string(entry.total_cards);
						}
						if (entry.has_total_puzzles && entry.total_puzzles > 0)
						{
							metrics += " P:" + std::to_string(entry.solved_puzzles) +
								"/" + std::to_string(entry.total_puzzles);
						}
						metrics_col = entry.champion_defeated ? palette.accent : palette.text;
					}
					else if (entry.save_unreadable)
					{
						metrics = "Save unreadable";
						metrics_col = palette.danger;
					}
					else
					{
						metrics = "No save yet";
					}
					const float metrics_max_w = entry.champion_defeated
						? (content_right - content_x - 11.0f)
						: (content_right - content_x);
					draw_ui_text(
						list, session.small_font,
						truncate_text(resources, session.small_font, metrics, metrics_max_w, cam_scale),
						labrador::Vector2F(content_x, rect.y + 32.0f),
						metrics_col);
					if (entry.champion_defeated)
					{
						draw_crown_mark(list, content_right - 8.0f, rect.y + 34.0f, palette.accent);
					}

					// Row 4: Completion % progress bar
					const std::string pct_text = std::to_string(entry.completion_percent) + "%";
					const float pct_w = 28.0f;
					draw_progress_bar(
						list,
						labrador::RectangleF(content_x, rect.y + 46.0f,
							content_right - content_x - pct_w - 4.0f, 7.0f),
						entry.completion_percent,
						palette,
						entry.champion_defeated ? palette.accent : palette.success);
					draw_centered_text(
						list, resources, session.small_font,
						labrador::RectangleF(content_right - pct_w, rect.y + 43.0f, pct_w, 12.0f),
						pct_text,
						entry.champion_defeated ? palette.accent : palette.text_muted);
				}
			}
		}

		// Paging bar inside bottom of list panel
		draw_button(
			list, resources, session.small_font, prev_page_rect(eh),
			"< PREV", palette, pages > 1u);
		draw_centered_text(
			list, resources, session.small_font, page_label_rect(eh),
			"PAGE " + std::to_string(this->page_index_ + 1u) + "/" + std::to_string(pages),
			palette.text_muted);
		draw_button(
			list, resources, session.small_font, next_page_rect(eh),
			"NEXT >", palette, pages > 1u);

		// Selected pack details / quarantined error details panel
		const labrador::RectangleF d_rect = detail_panel_rect(eh);
		if (this->selected_index_ < this->entries_.size())
		{
			const PackSummaryEntry& sel = this->entries_[this->selected_index_];
			draw_panel(
				list, d_rect,
				!sel.valid ? palette.danger : (sel.is_active ? palette.accent : palette.border),
				palette.panel, 1.5f);

			const std::string heading = !sel.valid
				? ("QUARANTINED: " + sel.id)
				: (sel.display_name + " (" + sel.id + ")");
			const float detail_head_w = sel.has_palette ? (d_rect.width - 48.0f) : (d_rect.width - 14.0f);
			draw_ui_text(
				list, session.small_font,
				truncate_text(resources, session.small_font, heading, detail_head_w, cam_scale),
				labrador::Vector2F(d_rect.x + 7.0f, d_rect.y + 5.0f),
				!sel.valid ? palette.danger : palette.accent);
			if (sel.has_palette)
			{
				const labrador::RectangleF d_swatch(d_rect.x + d_rect.width - 37.0f, d_rect.y + 5.0f, 30.0f, 10.0f);
				list.draw_rect(d_swatch, high_contrast_mode() ? palette.border : sel.swatches[2]);
				for (std::size_t s = 0; s < sel.swatches.size(); ++s)
				{
					list.draw_rect(
						labrador::RectangleF(
							d_swatch.x + 1.0f + static_cast<float>(s) * 5.6f,
							d_swatch.y + 1.0f,
							5.6f,
							8.0f),
						sel.swatches[s]);
				}
			}

			std::string body;
			labrador::Colour body_col = palette.text;
			if (!sel.valid)
			{
				body = !sel.error_summary.empty()
					? sel.error_summary
					: std::string("Manifest failed validation.");
				body_col = palette.danger;
			}
			else if (!sel.description.empty())
			{
				body = sel.description;
			}
			else
			{
				body = "Source: " + source_badge_label(sel.source);
				if (sel.has_total_clubs)
				{
					body += " | Clubs: " + std::to_string(sel.total_clubs);
				}
				if (sel.has_total_cards)
				{
					body += " | Cards: " + std::to_string(sel.total_cards);
				}
				if (sel.has_total_puzzles)
				{
					body += " | Puzzles: " + std::to_string(sel.total_puzzles);
				}
				body_col = palette.text_muted;
			}
			const labrador::FontHandle body_font = route_accessible_font(session.small_font);
			const std::string wrapped = wrap_utf8_text(
				resources, body_font, body, d_rect.width - 14.0f, cam_scale);
			// Clamp rendered lines to keep text neatly inside the detail panel.
			std::string clamped_body;
			int lines = 0;
			std::size_t pos = 0;
			while (pos < wrapped.size() && lines < 3)
			{
				const std::size_t nl = wrapped.find('\n', pos);
				if (nl == std::string::npos)
				{
					clamped_body += wrapped.substr(pos);
					break;
				}
				if (lines == 2)
				{
					const std::string_view line = std::string_view(wrapped).substr(pos, nl - pos);
					const std::string trimmed = trim_utf8(line);
					const bool has_more = (nl + 1u < wrapped.size());
					const bool ends_dots = trimmed.size() >= 2u &&
						trimmed[trimmed.size() - 2u] == '.' && trimmed[trimmed.size() - 1u] == '.';
					const std::string_view suffix = (!has_more || ends_dots)
						? std::string_view{}
						: ((!trimmed.empty() && trimmed.back() == '.') ? std::string_view(".") : std::string_view(".."));
					const std::string with_suffix = suffix.empty() ? trimmed : (trimmed + std::string(suffix));
					if (measure_ui_text(resources, body_font, with_suffix, cam_scale).x <=
						d_rect.width - 14.0f)
					{
						clamped_body += with_suffix;
					}
					else
					{
						clamped_body += truncate_text(
							resources, body_font, line,
							d_rect.width - 14.0f, cam_scale);
					}
					break;
				}
				clamped_body += wrapped.substr(pos, nl - pos + 1u);
				pos = nl + 1u;
				++lines;
			}
			draw_ui_text(
				list, body_font, clamped_body,
				labrador::Vector2F(d_rect.x + 7.0f, d_rect.y + 19.0f),
				body_col);

			// Footer line inside detail panel
			std::string foot;
			if (!sel.valid)
			{
				if (sel.is_user_installed)
				{
					foot = sel.can_delete
						? "User pack: press DELETE to remove files."
						: "Active pack: switch pack before deleting.";
				}
				else
				{
					foot = "Source: " + source_badge_label(sel.source) + " (read-only)";
				}
			}
			else if (sel.shadows_active_id)
			{
				foot = "Same ID active in another folder";
			}
			else if (sel.has_save)
			{
				foot = "Record: " + std::to_string(sel.wins) + "W-" +
					std::to_string(sel.losses) + "L";
				if (sel.draws > 0)
				{
					foot += "-" + std::to_string(sel.draws) + "D";
				}
				if (sel.has_resume)
				{
					foot += "  |  Resume ready";
				}
			}
			else if (sel.has_resume)
			{
				foot = "Resume checkpoint ready";
			}
			else if (!sel.is_user_installed)
			{
				foot = "Source: " + source_badge_label(sel.source) + " (read-only)";
			}
			else
			{
				foot = !sel.can_delete ? "Switch pack before deleting" : "User pack (removable)";
			}
			const labrador::Colour foot_colour = sel.shadows_active_id
				? palette.danger
				: ((sel.valid && sel.has_resume) ? palette.success : palette.text_muted);
			draw_ui_text(
				list, session.small_font,
				truncate_text(resources, session.small_font, foot, d_rect.width - 14.0f, cam_scale),
				labrador::Vector2F(d_rect.x + 7.0f, d_rect.y + d_rect.height - 15.0f),
				foot_colour);
		}
		else
		{
			draw_panel(list, d_rect, palette.border, palette.panel, 1.5f);
			draw_centered_text(
				list, resources, route_accessible_font(session.small_font), d_rect,
				"Select a pack to inspect details.", palette.text_muted);
		}

		// Action buttons (row A: Activate + Import Zip; row B: Rescan + Delete + Back)
		const bool can_act = this->can_activate_selected();
		const bool can_del = this->can_delete_selected();
		const bool sel_active = this->selected_index_ < this->entries_.size() &&
			this->entries_[this->selected_index_].is_active;
		const bool sel_invalid = this->selected_index_ < this->entries_.size() &&
			!this->entries_[this->selected_index_].valid;
		const bool sel_same_id = this->selected_index_ < this->entries_.size() &&
			this->entries_[this->selected_index_].shadows_active_id;
		const char* act_label = sel_active
			? "ACTIVE"
			: (sel_invalid ? "INVALID" : (sel_same_id ? "SAME ID" : "ACTIVATE"));

		draw_button(
			list, resources, session.mono_font, action_rect(0, eh),
			act_label, palette, can_act, false, can_act);
		draw_button(
			list, resources, session.mono_font, action_rect(1, eh),
			"IMPORT ZIP", palette);
		draw_button(
			list, resources, session.mono_font, action_rect(2, eh),
			"RESCAN", palette);

		const labrador::RectangleF del_rect = action_rect(3, eh);
		if (can_del)
		{
			draw_panel(list, del_rect, palette.danger, palette.panel, 1.5f);
			draw_centered_text(list, resources, session.mono_font, del_rect, "DELETE", palette.danger);
		}
		else
		{
			draw_button(list, resources, session.mono_font, del_rect, "DELETE", palette, false);
		}

		draw_button(
			list, resources, session.mono_font, action_rect(4, eh),
			"BACK", palette, true, false, !can_act);

		// Focus ring parity
		const bool show_focus = session.last_ui_input().show_focus_ring();
		const float focus_pulse_time = session.save.reduce_motion ? 0.0f : this->anim_time_;
		if (show_focus && !this->confirm_delete_)
		{
			if (this->focus_zone_ == FocusZone::list &&
				this->selected_index_ >= page_start &&
				this->selected_index_ < page_end)
			{
				draw_focus_ring(
					list,
					card_rect_for_slot(this->selected_index_ - page_start),
					palette,
					focus_pulse_time);
			}
			else if (this->focus_zone_ == FocusZone::actions)
			{
				draw_focus_ring(
					list,
					action_rect(this->action_focus_, eh),
					palette,
					focus_pulse_time);
			}
		}

		// Toast banner
		if (this->toast_timer_ > 0.0f && !this->toast_text_.empty())
		{
			const labrador::RectangleF toast_rect(14.0f, 14.0f, 260.0f, 24.0f);
			const labrador::Colour toast_col = this->toast_is_error_ ? palette.danger : palette.accent;
			const labrador::FontHandle toast_font = route_accessible_font(session.small_font);
			draw_panel(list, toast_rect, toast_col, palette.bg, 1.5f);
			draw_centered_text(
				list, resources, toast_font, toast_rect,
				truncate_text(resources, toast_font, this->toast_text_, 248.0f, cam_scale),
				toast_col);
		}

		// Delete confirmation modal
		if (this->confirm_delete_)
		{
			const float modal_dy = std::floor(eh * 0.5f);
			const labrador::RectangleF modal_rect = offset_rect_y(modal_panel_base, modal_dy);
			const labrador::RectangleF confirm_rect = offset_rect_y(modal_confirm_base, modal_dy);
			const labrador::RectangleF cancel_rect = offset_rect_y(modal_cancel_base, modal_dy);

			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				labrador::Colour::black.premultiplied(0.78f));
			draw_panel(list, modal_rect, palette.danger, palette.panel, 2.5f);
			draw_centered_text(
				list, resources, session.title_font,
				labrador::RectangleF(modal_rect.x, modal_rect.y + 12.0f, modal_rect.width, 24.0f),
				"DELETE PACK?", palette.danger);
			draw_panel(
				list,
				labrador::RectangleF(modal_rect.x + 12.0f, modal_rect.y + 42.0f,
					modal_rect.width - 24.0f, 84.0f),
				palette.border, palette.panel_alt, 1.0f);
			draw_ui_text(
				list, route_accessible_font(session.small_font), this->delete_message_,
				labrador::Vector2F(modal_rect.x + 18.0f, modal_rect.y + 50.0f),
				palette.text);
			draw_panel(list, confirm_rect, palette.text, palette.danger, 1.5f);
			draw_centered_text(
				list, resources, session.mono_font, confirm_rect,
				"DELETE", contrasting_ink(palette.danger));
			draw_button(list, resources, session.mono_font, cancel_rect, "CANCEL", palette);
			if (show_focus)
			{
				draw_focus_ring(
					list,
					this->delete_modal_focus_ == 0 ? confirm_rect : cancel_rect,
					palette,
					focus_pulse_time);
			}
		}

		session.draw_status_banner(list, resources, this->view_height_);
	}
}
