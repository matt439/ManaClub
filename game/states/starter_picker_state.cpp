#include "game/states/starter_picker_state.h"
#include "rules/compact_sort.h"

#include "engine/core/state_context.h"
#include "engine/input/keyboard.h"
#include "engine/math/rectanglef.h"
#include "engine/render/render_resources.h"
#include "game/card_renderer.h"
#include "game/states/club_overworld_state.h"
#include "game/states/title_state.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>

namespace manaclub::game
{
	namespace
	{
		constexpr std::size_t max_key_cards = 4;
		constexpr std::size_t deck_rows_per_page = 12;

		const labrador::RectangleF header_panel(12.0f, 4.0f, 264.0f, 31.0f);
		const labrador::RectangleF selector_panel(12.0f, 37.0f, 264.0f, 36.0f);
		const labrador::RectangleF prev_deck_btn(16.0f, 39.0f, 32.0f, 32.0f);
		const labrador::RectangleF next_deck_btn(240.0f, 39.0f, 32.0f, 32.0f);

		const labrador::RectangleF profile_panel(12.0f, 75.0f, 264.0f, 100.0f);
		const labrador::RectangleF archetype_badge_rect(92.0f, 79.0f, 86.0f, 14.0f);
		const labrador::RectangleF difficulty_badge_rect(182.0f, 79.0f, 86.0f, 14.0f);
		const labrador::RectangleF curve_panel(18.0f, 119.0f, 252.0f, 38.0f);

		const labrador::RectangleF key_panel(12.0f, 177.0f, 264.0f, 200.0f);
		const labrador::RectangleF full_deck_btn(178.0f, 181.0f, 90.0f, 18.0f);

		const labrador::RectangleF assist_btn_with_back(16.0f, 381.0f, 256.0f, 26.0f);
		const labrador::RectangleF assist_btn_solo(16.0f, 402.0f, 256.0f, 26.0f);

		// Preserve exact coordinates for automated E2E tap checks (center: 144, 433).
		const labrador::RectangleF start_btn_with_back(16.0f, 412.0f, 256.0f, 42.0f);
		const labrador::RectangleF back_btn(16.0f, 462.0f, 92.0f, 38.0f);
		const labrador::RectangleF quick_duel_btn_with_back(114.0f, 462.0f, 158.0f, 38.0f);
		const labrador::RectangleF start_btn_solo(16.0f, 434.0f, 256.0f, 44.0f);

		const labrador::RectangleF modal_panel_base(12.0f, 24.0f, 264.0f, 464.0f);
		const labrador::RectangleF modal_close_btn(240.0f, 30.0f, 28.0f, 22.0f);
		const labrador::RectangleF modal_prev_btn(20.0f, 444.0f, 64.0f, 34.0f);
		const labrador::RectangleF modal_page_rect(90.0f, 444.0f, 108.0f, 34.0f);
		const labrador::RectangleF modal_next_btn(204.0f, 444.0f, 64.0f, 34.0f);

		const labrador::RectangleF inspector_rem_btn(174.0f, 10.0f, 102.0f, 20.0f);

		labrador::RectangleF key_card_rect(std::size_t slot) noexcept
		{
			const float col = static_cast<float>(slot % 2);
			const float row = static_cast<float>(slot / 2);
			return labrador::RectangleF(18.0f + col * 132.0f, 203.0f + row * 87.0f, 120.0f, 81.0f);
		}

		labrador::RectangleF modal_row_rect(std::size_t slot) noexcept
		{
			return labrador::RectangleF(
				20.0f,
				80.0f + static_cast<float>(slot) * 29.0f,
				248.0f,
				26.0f);
		}

		std::string to_upper_ascii(std::string_view text)
		{
			std::string out(text);
			for (char& ch : out)
			{
				if (ch >= 'a' && ch <= 'z')
				{
					ch = static_cast<char>(ch - 'a' + 'A');
				}
			}
			return out;
		}

		std::string format_avg_mv(float avg_mv)
		{
			std::ostringstream oss;
			oss << std::fixed << std::setprecision(1) << avg_mv;
			return oss.str();
		}

		const char* short_card_type_label(rules::CardType type) noexcept
		{
			switch (type)
			{
			case rules::CardType::land: return "LND";
			case rules::CardType::creature: return "CRT";
			case rules::CardType::sorcery: return "SOR";
			case rules::CardType::instant: return "INS";
			case rules::CardType::artifact: return "ART";
			case rules::CardType::enchantment: return "ENC";
			}
			return "CRD";
		}

		labrador::Colour difficulty_colour(
			std::string_view label,
			const PaletteColours& palette) noexcept
		{
			if (label == "EASY" || label == "BEGINNER")
			{
				return palette.success;
			}
			if (label == "HARD" || label == "ADVANCED" || label == "EXPERT")
			{
				return palette.danger;
			}
			if (label == "NORMAL" || label == "INTERMEDIATE" || label == "MEDIUM")
			{
				return palette.accent;
			}
			return palette.mana_colors[1];
		}

		int type_sort_rank(rules::CardType type) noexcept
		{
			switch (type)
			{
			case rules::CardType::creature: return 0;
			case rules::CardType::instant: return 1;
			case rules::CardType::sorcery: return 2;
			case rules::CardType::artifact: return 3;
			case rules::CardType::enchantment: return 4;
			case rules::CardType::land: return 5;
			}
			return 6;
		}

		std::string compute_fallback_archetype(
			const world::DeckStats& stats,
			float avg_mv)
		{
			const int non_land = stats.creatures + stats.spells + stats.supports;
			if (non_land <= 0)
			{
				return "UTILITY";
			}
			if (static_cast<float>(stats.creatures) >= static_cast<float>(non_land) * 0.65f &&
				avg_mv <= 2.35f)
			{
				return "AGGRO";
			}
			if (stats.spells >= stats.creatures && avg_mv >= 2.6f)
			{
				return "CONTROL";
			}
			if (static_cast<float>(stats.spells) >= static_cast<float>(non_land) * 0.40f &&
				avg_mv <= 2.55f)
			{
				return "TEMPO";
			}
			if (stats.supports >= 4 &&
				static_cast<float>(stats.supports) >= static_cast<float>(stats.creatures) * 0.50f)
			{
				return "ENGINE";
			}
			if (avg_mv >= 3.2f)
			{
				return "RAMP";
			}
			return "MIDRANGE";
		}

		std::string compute_fallback_difficulty(
			const world::DeckStats& stats,
			int active_colors,
			int complex_cards)
		{
			int score = 0;
			if (active_colors >= 3)
			{
				score += 2;
			}
			else if (active_colors == 2)
			{
				score += 1;
			}
			if (stats.spells >= stats.creatures && stats.spells > 0)
			{
				score += 1;
			}
			if (complex_cards >= 10)
			{
				score += 1;
			}
			if (score <= 1)
			{
				return "EASY";
			}
			if (score == 2)
			{
				return "NORMAL";
			}
			return "ADVANCED";
		}

		std::string compute_fallback_summary(std::string_view archetype)
		{
			if (archetype == "AGGRO")
			{
				return "Low-curve creature pressure";
			}
			if (archetype == "CONTROL")
			{
				return "Patient answers & late power";
			}
			if (archetype == "TEMPO")
			{
				return "Efficient plays & disruption";
			}
			if (archetype == "ENGINE")
			{
				return "Multi-piece support synergy";
			}
			if (archetype == "RAMP")
			{
				return "Big late-game finishers";
			}
			if (archetype == "UTILITY")
			{
				return "Flexible utility deck";
			}
			return "Balanced threats & answers";
		}

		bool is_complex_card(const rules::CardDef& card) noexcept
		{
			return !card.triggers.empty() ||
				card.has_x_cost ||
				card.additional_cost.kind != rules::AdditionalCostKind::none ||
				!card.modal_options.empty() ||
				!card.activated_abilities.empty() ||
				!card.saga_chapters.empty() ||
				card.cycling_cost.has_value() ||
				card.flashback_cost.has_value();
		}

		std::vector<std::string> split_wrapped_lines(
			std::string_view wrapped,
			std::size_t max_lines)
		{
			std::vector<std::string> lines;
			if (wrapped.empty() || max_lines == 0)
			{
				return lines;
			}
			std::size_t start = 0;
			while (start < wrapped.size())
			{
				const std::size_t nl = wrapped.find('\n', start);
				if (nl == std::string_view::npos)
				{
					lines.emplace_back(wrapped.substr(start));
					break;
				}
				if (lines.size() + 1 >= max_lines)
				{
					std::string tail(wrapped.substr(start));
					for (char& ch : tail)
					{
						if (ch == '\n')
						{
							ch = ' ';
						}
					}
					while (!tail.empty() && tail.back() == ' ')
					{
						tail.pop_back();
					}
					lines.push_back(std::move(tail));
					break;
				}
				lines.emplace_back(wrapped.substr(start, nl - start));
				start = nl + 1;
			}
			return lines;
		}
	}

	StarterPickerState::StarterPickerState(std::shared_ptr<GameSession> session, bool allow_back)
		: session_(std::move(session))
		, allow_back_(allow_back)
	{
		if (this->session_ == nullptr)
		{
			throw std::invalid_argument("StarterPickerState requires a non-null GameSession.");
		}
	}

	void StarterPickerState::init()
	{
		this->deck_index_ = 0;
		this->full_deck_open_ = false;
		this->full_deck_page_ = 0;
		this->full_deck_focus_index_ = 0;
		this->inspected_card_id_.reset();
		this->wrapped_rules_.clear();
		this->wrapped_flavor_.clear();
		this->inspector_scroll_ = 0.0f;
		this->inspector_scroll_dragging_ = false;
		this->inspector_scroll_drag_start_ = 0.0f;
		this->inspector_show_reminders_ = true;
		this->focus_index_ = 0;
		this->focus_pulse_ = 0.0f;
		this->pending_casual_assist_ = this->session_->save.casual_assist;
		this->seen_reload_generation_ = this->session_->reload_generation();
		this->session_->stop_rumble();
		this->rebuild_preview();
		this->refresh_view();
		this->announce_deck_summary();
	}

	void StarterPickerState::on_activated()
	{
		if (this->session_ != nullptr)
		{
			this->session_->set_focus_muted(false);
		}
	}

	void StarterPickerState::on_deactivated()
	{
		if (this->session_ != nullptr)
		{
			this->session_->set_focus_muted(true);
		}
	}

	void StarterPickerState::refresh_view()
	{
		if (this->session_->app == nullptr ||
			this->session_->app->resolution_manager() == nullptr)
		{
			return;
		}
		const float prev_scale = this->camera_.scale;
		const PortraitView view = this->session_->portrait_view();
		this->viewport_ = view.viewport;
		this->camera_ = view.camera;
		this->view_height_ = view.logical_h;
		if (this->inspected_card_id_.has_value() &&
			std::abs(this->camera_.scale - prev_scale) > 1e-4f)
		{
			this->rewrap_inspector_text();
		}
	}

	std::size_t StarterPickerState::main_focus_item_count() const noexcept
	{
		const std::size_t start_idx = 2 + this->key_card_ids_.size() + 1;
		return this->allow_back_ ? (start_idx + 3) : (start_idx + 1);
	}

	std::size_t StarterPickerState::full_deck_visible_count() const noexcept
	{
		const std::size_t pages = this->full_deck_total_pages();
		const std::size_t safe_page = std::min(this->full_deck_page_, pages - 1);
		const std::size_t start = safe_page * deck_rows_per_page;
		return std::min(
			deck_rows_per_page,
			this->full_deck_entries_.size() > start
				? (this->full_deck_entries_.size() - start)
				: std::size_t{ 0 });
	}

	void StarterPickerState::clamp_full_deck_focus() noexcept
	{
		const std::size_t pages = this->full_deck_total_pages();
		const std::size_t visible = this->full_deck_visible_count();
		const bool multi_page = pages > 1;
		const std::size_t item_count = 1 + visible + (multi_page ? 2 : 0);
		if (this->full_deck_focus_index_ >= item_count)
		{
			this->full_deck_focus_index_ = (visible > 0) ? visible : 0;
		}
	}

	void StarterPickerState::handle_pack_reloaded()
	{
		const std::string prev_deck_id = this->current_deck_id_;
		const auto& starters = this->session_->pack.starter_deck_ids;
		if (!prev_deck_id.empty())
		{
			const auto it = std::find(starters.begin(), starters.end(), prev_deck_id);
			if (it != starters.end())
			{
				this->deck_index_ = static_cast<std::size_t>(it - starters.begin());
			}
			else
			{
				this->deck_index_ = 0;
			}
		}
		else
		{
			this->deck_index_ = 0;
		}

		this->rebuild_preview();

		if (this->full_deck_entries_.empty())
		{
			this->full_deck_open_ = false;
			this->full_deck_page_ = 0;
			this->full_deck_focus_index_ = 0;
		}
		else
		{
			const std::size_t pages = this->full_deck_total_pages();
			this->full_deck_page_ = std::min(this->full_deck_page_, pages - 1);
			this->clamp_full_deck_focus();
		}

		if (this->inspected_card_id_.has_value())
		{
			const bool in_pack =
				world::find_card(this->session_->pack, *this->inspected_card_id_) != nullptr;
			const bool in_deck = std::any_of(
				this->full_deck_entries_.begin(),
				this->full_deck_entries_.end(),
				[this](const DeckListEntry& entry)
				{
					return entry.card_id == *this->inspected_card_id_;
				});
			if (in_pack && in_deck)
			{
				this->rewrap_inspector_text();
			}
			else
			{
				this->inspected_card_id_.reset();
				this->wrapped_rules_.clear();
				this->wrapped_flavor_.clear();
				this->inspector_scroll_ = 0.0f;
				this->inspector_scroll_dragging_ = false;
				this->inspector_scroll_drag_start_ = 0.0f;
			}
		}
	}

	std::string StarterPickerState::describe_main_focus() const
	{
		const std::size_t starter_count = this->session_->pack.starter_deck_ids.size();
		const std::size_t key_count = this->key_card_ids_.size();
		const std::size_t key_start_idx = 2;
		const std::size_t assist_idx = key_start_idx + key_count;
		const std::size_t start_idx = assist_idx + 1;

		if (this->focus_index_ == 0)
		{
			if (starter_count == 0)
			{
				return "No starter decks available";
			}
			std::string desc =
				"Starter deck " + std::to_string(this->deck_index_ + 1) +
				" of " + std::to_string(starter_count) + ": " + this->current_deck_name_;
			if (!this->archetype_label_.empty())
			{
				desc += ", " + this->archetype_label_;
			}
			if (!this->difficulty_label_.empty())
			{
				desc += ", " + this->difficulty_label_;
			}
			return desc;
		}
		if (this->focus_index_ == 1)
		{
			return "Full deck list";
		}
		if (this->focus_index_ < assist_idx)
		{
			const std::string& id = this->key_card_ids_[this->focus_index_ - key_start_idx];
			const rules::CardDef* card = world::find_card(this->session_->pack, id);
			return "Key card: " + (card != nullptr ? card->name : id);
		}
		if (this->focus_index_ == assist_idx)
		{
			return this->pending_casual_assist_ ? "Casual assist: on" : "Casual assist: off";
		}
		if (this->focus_index_ == start_idx)
		{
			return "Start adventure";
		}
		if (this->focus_index_ == start_idx + 1)
		{
			return "Back to title screen";
		}
		return "Play first duel";
	}

	std::string StarterPickerState::describe_full_deck_focus() const
	{
		const std::size_t pages = this->full_deck_total_pages();
		const std::size_t safe_page = std::min(this->full_deck_page_, pages - 1);
		const std::size_t start = safe_page * deck_rows_per_page;
		const std::size_t visible = this->full_deck_visible_count();
		const bool multi_page = pages > 1;

		if (this->full_deck_focus_index_ == 0)
		{
			return "Close full deck list";
		}
		if (this->full_deck_focus_index_ <= visible)
		{
			const DeckListEntry& entry =
				this->full_deck_entries_[start + this->full_deck_focus_index_ - 1];
			const rules::CardDef* card = world::find_card(this->session_->pack, entry.card_id);
			return std::to_string(entry.count) + "x " +
				(card != nullptr ? card->name : entry.card_id);
		}
		if (multi_page && this->full_deck_focus_index_ == 1 + visible)
		{
			return "Previous page";
		}
		if (multi_page)
		{
			return "Next page";
		}
		return "Close full deck list";
	}

	void StarterPickerState::announce_deck_summary() const
	{
		const std::size_t starter_count = this->session_->pack.starter_deck_ids.size();
		if (starter_count == 0)
		{
			this->session_->announce_accessibility("Choose starter. No starter decks available.", false);
			return;
		}
		std::string msg =
			"Choose starter. Deck " + std::to_string(this->deck_index_ + 1) +
			" of " + std::to_string(starter_count) + ": " + this->current_deck_name_;
		if (!this->archetype_label_.empty())
		{
			msg += ", " + this->archetype_label_;
		}
		if (!this->difficulty_label_.empty())
		{
			msg += ", " + this->difficulty_label_;
		}
		if (!this->summary_line_.empty())
		{
			msg += ". " + this->summary_line_;
		}
		this->session_->announce_accessibility(msg, false);
	}

	void StarterPickerState::step_deck(int delta)
	{
		const auto& starters = this->session_->pack.starter_deck_ids;
		if (starters.empty())
		{
			return;
		}
		const int count = static_cast<int>(starters.size());
		int next = (static_cast<int>(this->deck_index_) + delta) % count;
		if (next < 0)
		{
			next += count;
		}
		this->deck_index_ = static_cast<std::size_t>(next);
		this->full_deck_open_ = false;
		this->full_deck_page_ = 0;
		this->full_deck_focus_index_ = 0;
		this->inspected_card_id_.reset();
		this->wrapped_rules_.clear();
		this->wrapped_flavor_.clear();
		this->inspector_scroll_ = 0.0f;
		this->inspector_scroll_dragging_ = false;
		this->inspector_scroll_drag_start_ = 0.0f;
		this->rebuild_preview();
		this->announce_deck_summary();
	}

	void StarterPickerState::rebuild_preview()
	{
		this->current_deck_id_.clear();
		this->current_deck_name_.clear();
		this->deck_stats_ = world::DeckStats{};
		this->avg_mana_value_ = 0.0f;
		this->archetype_label_.clear();
		this->difficulty_label_.clear();
		this->summary_line_.clear();
		this->key_card_ids_.clear();
		this->full_deck_entries_.clear();

		const auto& pack = this->session_->pack;
		if (pack.starter_deck_ids.empty())
		{
			return;
		}
		if (this->deck_index_ >= pack.starter_deck_ids.size())
		{
			this->deck_index_ = 0;
		}

		this->current_deck_id_ = pack.starter_deck_ids[this->deck_index_];
		const world::DeckDef* deck = world::find_deck(pack, this->current_deck_id_);
		if (deck == nullptr)
		{
			this->current_deck_name_ = this->current_deck_id_;
			return;
		}
		this->current_deck_name_ = deck->name;

		world::CustomDeck temp_deck;
		temp_deck.name = deck->name;
		temp_deck.entries = deck->entries;
		this->deck_stats_ = world::compute_deck_stats(temp_deck, pack);

		std::array<bool, rules::mana_color_count> present_colors{};
		int non_land_count = 0;
		int total_mv = 0;
		int complex_cards = 0;

		struct Candidate
		{
			std::string id;
			int rarity_rank = 0;
			int mana_value = 0;
			std::size_t order = 0;
		};
		std::vector<Candidate> candidates;

		for (std::size_t i = 0; i < deck->entries.size(); ++i)
		{
			const world::DeckEntry& entry = deck->entries[i];
			if (entry.count <= 0)
			{
				continue;
			}
			const rules::CardDef* card = world::find_card(pack, entry.card_id);
			if (card == nullptr)
			{
				continue;
			}

			auto existing = std::find_if(
				this->full_deck_entries_.begin(), this->full_deck_entries_.end(),
				[&](const DeckListEntry& item) { return item.card_id == card->id; });
			if (existing != this->full_deck_entries_.end())
			{
				existing->count += entry.count;
			}
			else
			{
				this->full_deck_entries_.push_back(DeckListEntry{ card->id, entry.count });
			}

			if (card->type == rules::CardType::land)
			{
				for (const rules::ManaColor mc : rules::card_mana_colors(*card))
				{
					present_colors[rules::color_index(mc)] = true;
				}
				continue;
			}

			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				if (card->cost.colored[c] > 0)
				{
					present_colors[c] = true;
				}
			}

			const int mv = card->cost.total();
			non_land_count += entry.count;
			total_mv += mv * entry.count;
			if (is_complex_card(*card))
			{
				complex_cards += entry.count;
			}

			const bool already_added = std::any_of(
				candidates.begin(), candidates.end(),
				[&](const Candidate& cand) { return cand.id == card->id; });
			if (!already_added)
			{
				int rank = 0;
				switch (card->rarity)
				{
				case rules::CardRarity::rare: rank = 2; break;
				case rules::CardRarity::uncommon: rank = 1; break;
				case rules::CardRarity::common: rank = 0; break;
				}
				candidates.push_back(Candidate{ card->id, rank, mv, i });
			}
		}

		if (non_land_count > 0)
		{
			this->avg_mana_value_ =
				static_cast<float>(total_mv) / static_cast<float>(non_land_count);
		}

		int active_color_count = 0;
		for (const bool present : present_colors)
		{
			if (present)
			{
				++active_color_count;
			}
		}

		const std::string fallback_archetype =
			compute_fallback_archetype(this->deck_stats_, this->avg_mana_value_);
		this->archetype_label_ = deck->archetype_tag.empty()
			? fallback_archetype
			: to_upper_ascii(deck->archetype_tag);
		this->difficulty_label_ = deck->difficulty_tag.empty()
			? compute_fallback_difficulty(this->deck_stats_, active_color_count, complex_cards)
			: to_upper_ascii(deck->difficulty_tag);
		this->summary_line_ = deck->summary.empty()
			? compute_fallback_summary(fallback_archetype)
			: deck->summary;

		rules::compact_sort(
			candidates.begin(), candidates.end(),
			[](const Candidate& a, const Candidate& b)
			{
				if (a.rarity_rank != b.rarity_rank) return a.rarity_rank > b.rarity_rank;
				if (a.mana_value != b.mana_value) return a.mana_value > b.mana_value;
				return a.order < b.order;
			});

		const std::size_t pick_count = std::min(max_key_cards, candidates.size());
		this->key_card_ids_.reserve(pick_count);
		for (std::size_t i = 0; i < pick_count; ++i)
		{
			this->key_card_ids_.push_back(std::move(candidates[i].id));
		}

		rules::compact_sort(
			this->full_deck_entries_.begin(), this->full_deck_entries_.end(),
			[&pack](const DeckListEntry& a, const DeckListEntry& b)
			{
				const rules::CardDef* ca = world::find_card(pack, a.card_id);
				const rules::CardDef* cb = world::find_card(pack, b.card_id);
				if (ca == nullptr || cb == nullptr)
				{
					return a.card_id < b.card_id;
				}
				const bool la = (ca->type == rules::CardType::land);
				const bool lb = (cb->type == rules::CardType::land);
				if (la != lb) return !la;
				if (!la)
				{
					const int ma = ca->cost.total();
					const int mb = cb->cost.total();
					if (ma != mb) return ma < mb;
					const int ta = type_sort_rank(ca->type);
					const int tb = type_sort_rank(cb->type);
					if (ta != tb) return ta < tb;
				}
				return ca->name < cb->name;
			});

		const std::size_t main_items = this->main_focus_item_count();
		if (this->focus_index_ >= main_items)
		{
			this->focus_index_ = 0;
		}
	}

	std::size_t StarterPickerState::full_deck_total_pages() const noexcept
	{
		if (this->full_deck_entries_.empty())
		{
			return 1;
		}
		return (this->full_deck_entries_.size() + deck_rows_per_page - 1) / deck_rows_per_page;
	}

	void StarterPickerState::open_full_deck()
	{
		if (this->full_deck_entries_.empty())
		{
			return;
		}
		this->full_deck_open_ = true;
		this->full_deck_page_ = 0;
		this->full_deck_focus_index_ = 1; // first entry row
		const std::size_t pages = this->full_deck_total_pages();
		this->session_->announce_accessibility(
			"Full deck list, " + this->current_deck_name_ + ", " +
			std::to_string(this->deck_stats_.total_cards) + " cards, page 1 of " +
			std::to_string(pages) + ". Focus: " + this->describe_full_deck_focus(),
			false);
	}

	void StarterPickerState::close_full_deck()
	{
		this->full_deck_open_ = false;
		this->session_->announce_accessibility(
			"Closed full deck list. Focus: " + this->describe_main_focus(), false);
	}

	void StarterPickerState::step_full_deck_page(int delta)
	{
		const std::size_t pages = this->full_deck_total_pages();
		if (pages <= 1 || delta == 0)
		{
			return;
		}
		const std::size_t prev_visible = this->full_deck_visible_count();
		const bool was_prev_btn = (this->full_deck_focus_index_ == 1 + prev_visible);
		const bool was_next_btn = (this->full_deck_focus_index_ == 2 + prev_visible);
		const int count = static_cast<int>(pages);
		int next = (static_cast<int>(this->full_deck_page_) + delta) % count;
		if (next < 0)
		{
			next += count;
		}
		this->full_deck_page_ = static_cast<std::size_t>(next);
		const std::size_t new_visible = this->full_deck_visible_count();
		if (was_prev_btn)
		{
			this->full_deck_focus_index_ = 1 + new_visible;
		}
		else if (was_next_btn)
		{
			this->full_deck_focus_index_ = 2 + new_visible;
		}
		else if (this->full_deck_focus_index_ > new_visible)
		{
			this->full_deck_focus_index_ = (new_visible > 0) ? new_visible : 0;
		}
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->session_->announce_accessibility(
			"Page " + std::to_string(this->full_deck_page_ + 1) + " of " +
			std::to_string(pages) + ". Focus: " + this->describe_full_deck_focus(),
			false);
	}

	void StarterPickerState::open_inspector(const std::string& card_id)
	{
		if (this->session_->app == nullptr ||
			this->session_->app->render_resources() == nullptr)
		{
			return;
		}
		const rules::CardDef* card = world::find_card(this->session_->pack, card_id);
		if (card == nullptr)
		{
			return;
		}
		this->inspected_card_id_ = card_id;
		this->inspector_scroll_ = 0.0f;
		this->inspector_scroll_dragging_ = false;
		this->inspector_scroll_drag_start_ = 0.0f;
		this->inspector_show_reminders_ = true;
		this->rewrap_inspector_text();
		this->session_->announce_accessibility("Inspecting " + card->name, false);
	}

	void StarterPickerState::rewrap_inspector_text()
	{
		if (!this->inspected_card_id_.has_value() ||
			this->session_->app == nullptr ||
			this->session_->app->render_resources() == nullptr)
		{
			return;
		}
		const rules::CardDef* card =
			world::find_card(this->session_->pack, *this->inspected_card_id_);
		if (card == nullptr)
		{
			this->inspected_card_id_.reset();
			this->wrapped_rules_.clear();
			this->wrapped_flavor_.clear();
			this->inspector_scroll_ = 0.0f;
			this->inspector_scroll_dragging_ = false;
			this->inspector_scroll_drag_start_ = 0.0f;
			return;
		}
		const labrador::RenderResources& resources = *this->session_->app->render_resources();
		this->wrapped_rules_ = wrap_utf8_text(
			resources, route_accessible_font(this->session_->mono_font),
			card->rules_text, 218.0f, this->camera_.scale);
		this->wrapped_flavor_ = wrap_utf8_text(
			resources, route_accessible_font(this->session_->small_font),
			card->flavor_text, 218.0f, this->camera_.scale);
		this->clamp_inspector_scroll();
	}

	void StarterPickerState::clamp_inspector_scroll()
	{
		if (!this->inspected_card_id_.has_value() ||
			this->session_->app == nullptr ||
			this->session_->app->render_resources() == nullptr)
		{
			this->inspector_scroll_ = 0.0f;
			return;
		}
		const rules::CardDef* card =
			world::find_card(this->session_->pack, *this->inspected_card_id_);
		if (card == nullptr)
		{
			this->inspector_scroll_ = 0.0f;
			return;
		}
		const labrador::RenderResources& resources = *this->session_->app->render_resources();
		const float max_scroll = compute_inspector_rules_max_scroll(
			resources,
			this->session_->mono_font,
			this->session_->small_font,
			*card,
			nullptr,
			this->wrapped_rules_,
			this->wrapped_flavor_,
			nullptr,
			nullptr,
			this->inspector_show_reminders_,
			this->camera_.scale,
			this->view_height_);
		this->inspector_scroll_ = std::clamp(this->inspector_scroll_, 0.0f, max_scroll);
	}

	void StarterPickerState::toggle_casual_assist()
	{
		// Keep Casual Assist as a local draft until start_adventure() commits it so
		// backing out leaves an existing campaign's setting untouched.
		this->pending_casual_assist_ = !this->pending_casual_assist_;
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->session_->announce_accessibility(
			this->pending_casual_assist_ ? "Casual assist: on" : "Casual assist: off",
			false);
	}

	void StarterPickerState::start_adventure()
	{
		if (this->current_deck_id_.empty())
		{
			return;
		}
		this->session_->save.casual_assist = this->pending_casual_assist_;
		this->session_->stop_rumble();
		this->session_->start_new_game_with_starter(this->current_deck_id_);
		this->context()->transition_to(std::make_unique<ClubOverworldState>(this->session_));
	}

	void StarterPickerState::play_first_duel()
	{
		if (this->current_deck_id_.empty())
		{
			return;
		}
		this->session_->save.casual_assist = this->pending_casual_assist_;
		this->session_->stop_rumble();
		this->session_->start_new_game_with_starter(this->current_deck_id_);
		this->context()->transition_to(
			std::make_unique<ClubOverworldState>(this->session_, true));
	}

	void StarterPickerState::update(float dt)
	{
		this->session_->poll_audio(dt);
		const std::uint64_t reload_gen = this->session_->reload_generation();
		if (reload_gen != this->seen_reload_generation_)
		{
			this->seen_reload_generation_ = reload_gen;
			this->refresh_view();
			this->handle_pack_reloaded();
		}
		if (this->session_->save.reduce_motion)
		{
			this->focus_pulse_ = 0.0f;
		}
		else
		{
			this->focus_pulse_ += dt;
		}

		const PointerSnapshot ptr = this->pointer_.update(
			dt, *this->session_->app->mouse(), *this->session_->app->touch(),
			this->camera_, this->viewport_);
		const bool tap_only = this->session_->save.tap_only_mode;
		const bool tap_rel = effective_tap_released(ptr, tap_only);
		const labrador::Vector2F tap_pos = effective_tap_pos(ptr, tap_only);
		const bool pointer_active = ptr.pressed || ptr.held || ptr.released;
		const UiInputSnapshot ui = this->session_->poll_ui_input(dt, pointer_active);
		const labrador::Keyboard& kb = *this->session_->app->keyboard();
		const float eh = std::max(0.0f, this->view_height_ - logical_height);

		if (this->inspected_card_id_.has_value())
		{
			if (ui.is_pressed(UiNavAction::cancel))
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->inspected_card_id_.reset();
				this->wrapped_rules_.clear();
				this->wrapped_flavor_.clear();
				this->inspector_scroll_ = 0.0f;
				this->inspector_scroll_dragging_ = false;
				this->inspector_scroll_drag_start_ = 0.0f;
				this->session_->announce_accessibility("Closed card inspector", false);
				return;
			}
			if (ui.is_pressed(UiNavAction::alt_y) || kb.pressed(labrador::Key::r))
			{
				this->inspector_show_reminders_ = !this->inspector_show_reminders_;
				this->clamp_inspector_scroll();
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->session_->announce_accessibility(
					this->inspector_show_reminders_ ? "Reminder tips on" : "Reminder tips off",
					false);
				return;
			}
			if (ui.is_pressed(UiNavAction::up))
			{
				this->inspector_scroll_ -= 24.0f;
				this->clamp_inspector_scroll();
				return;
			}
			if (ui.is_pressed(UiNavAction::down))
			{
				this->inspector_scroll_ += 24.0f;
				this->clamp_inspector_scroll();
				return;
			}
			if (std::abs(ptr.wheel_delta) > 0.001f)
			{
				this->inspector_scroll_ -= ptr.wheel_delta * 20.0f;
				this->clamp_inspector_scroll();
				return;
			}
			if (tap_only)
			{
				this->inspector_scroll_dragging_ = false;
			}
			else
			{
				if (ptr.drag_started)
				{
					this->inspector_scroll_dragging_ = true;
					this->inspector_scroll_drag_start_ = this->inspector_scroll_;
				}
				if (this->inspector_scroll_dragging_)
				{
					if (ptr.dragging)
					{
						this->inspector_scroll_ =
							this->inspector_scroll_drag_start_ - ptr.drag_delta.y;
						this->clamp_inspector_scroll();
					}
					if (ptr.drag_released || !ptr.held)
					{
						this->inspector_scroll_dragging_ = false;
					}
					return;
				}
			}
			if (tap_rel && contains(inspector_rem_btn, tap_pos))
			{
				this->inspector_show_reminders_ = !this->inspector_show_reminders_;
				this->clamp_inspector_scroll();
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->session_->announce_accessibility(
					this->inspector_show_reminders_ ? "Reminder tips on" : "Reminder tips off",
					false);
				return;
			}
			if (ui.is_pressed(UiNavAction::confirm) || tap_rel)
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->inspected_card_id_.reset();
				this->wrapped_rules_.clear();
				this->wrapped_flavor_.clear();
				this->inspector_scroll_ = 0.0f;
				this->inspector_scroll_dragging_ = false;
				this->inspector_scroll_drag_start_ = 0.0f;
				this->session_->announce_accessibility("Closed card inspector", false);
			}
			return;
		}

		if (this->full_deck_open_)
		{
			if (ui.is_pressed(UiNavAction::cancel))
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->close_full_deck();
				return;
			}

			const std::size_t pages = this->full_deck_total_pages();
			const std::size_t safe_page = std::min(this->full_deck_page_, pages - 1);
			const std::size_t start = safe_page * deck_rows_per_page;
			const std::size_t visible = std::min(
				deck_rows_per_page,
				this->full_deck_entries_.size() > start
					? (this->full_deck_entries_.size() - start)
					: std::size_t{ 0 });
			const bool multi_page = pages > 1;
			// Focus order: 0 = close, 1..visible = rows, (visible+1 = prev, visible+2 = next if multi_page)
			const std::size_t item_count = 1 + visible + (multi_page ? 2 : 0);
			if (this->full_deck_focus_index_ >= item_count)
			{
				this->full_deck_focus_index_ = 0;
			}

			if (multi_page && ui.is_pressed(UiNavAction::tab_prev))
			{
				this->step_full_deck_page(-1);
				return;
			}
			if (multi_page && ui.is_pressed(UiNavAction::tab_next))
			{
				this->step_full_deck_page(1);
				return;
			}
			if (multi_page && std::abs(ptr.wheel_delta) > 0.001f)
			{
				this->step_full_deck_page(ptr.wheel_delta > 0.0f ? -1 : 1);
				return;
			}
			if (ui.is_pressed(UiNavAction::up))
			{
				this->full_deck_focus_index_ =
					(this->full_deck_focus_index_ + item_count - 1) % item_count;
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				this->session_->announce_accessibility(this->describe_full_deck_focus(), false);
				return;
			}
			if (ui.is_pressed(UiNavAction::down))
			{
				this->full_deck_focus_index_ = (this->full_deck_focus_index_ + 1) % item_count;
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				this->session_->announce_accessibility(this->describe_full_deck_focus(), false);
				return;
			}
			if (multi_page && (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right)))
			{
				this->step_full_deck_page(ui.is_pressed(UiNavAction::right) ? 1 : -1);
				return;
			}
			if (ui.is_pressed(UiNavAction::confirm))
			{
				if (this->full_deck_focus_index_ == 0)
				{
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->close_full_deck();
				}
				else if (this->full_deck_focus_index_ <= visible)
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->open_inspector(
						this->full_deck_entries_[start + this->full_deck_focus_index_ - 1].card_id);
				}
				else if (multi_page && this->full_deck_focus_index_ == 1 + visible)
				{
					this->step_full_deck_page(-1);
				}
				else if (multi_page)
				{
					this->step_full_deck_page(1);
				}
				return;
			}

			if (!tap_rel)
			{
				return;
			}

			const labrador::RectangleF panel_rect = expand_rect_h(modal_panel_base, eh);
			if (!contains(panel_rect, tap_pos) || contains(modal_close_btn, tap_pos))
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->close_full_deck();
				return;
			}
			if (multi_page)
			{
				if (contains(offset_rect_y(modal_prev_btn, eh), tap_pos))
				{
					this->full_deck_focus_index_ = 1 + visible;
					this->step_full_deck_page(-1);
					return;
				}
				if (contains(offset_rect_y(modal_next_btn, eh), tap_pos))
				{
					this->full_deck_focus_index_ = 2 + visible;
					this->step_full_deck_page(1);
					return;
				}
			}
			for (std::size_t slot = 0; slot < visible; ++slot)
			{
				if (contains(modal_row_rect(slot), tap_pos))
				{
					this->full_deck_focus_index_ = 1 + slot;
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->open_inspector(this->full_deck_entries_[start + slot].card_id);
					return;
				}
			}
			return;
		}

		if (ui.is_pressed(UiNavAction::cancel))
		{
			if (this->allow_back_)
			{
				this->session_->stop_rumble();
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->context()->transition_to(std::make_unique<TitleState>(this->session_));
			}
			return;
		}

		const bool can_cycle = this->session_->pack.starter_deck_ids.size() > 1;
		const std::size_t key_count = this->key_card_ids_.size();
		const std::size_t full_deck_idx = 1;
		const std::size_t key_start_idx = 2;
		const std::size_t assist_idx = key_start_idx + key_count;
		const std::size_t start_idx = assist_idx + 1;
		const std::size_t back_idx = start_idx + 1;
		const std::size_t quick_duel_idx = back_idx + 1;
		const std::size_t item_count = this->allow_back_ ? (quick_duel_idx + 1) : (start_idx + 1);
		if (this->focus_index_ >= item_count)
		{
			this->focus_index_ = 0;
		}

		if (can_cycle && ui.is_pressed(UiNavAction::tab_prev))
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->step_deck(-1);
			return;
		}
		if (can_cycle && ui.is_pressed(UiNavAction::tab_next))
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->step_deck(1);
			return;
		}

		if (ui.is_pressed(UiNavAction::up))
		{
			this->focus_index_ = (this->focus_index_ + item_count - 1) % item_count;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			this->session_->announce_accessibility(this->describe_main_focus(), false);
			return;
		}
		if (ui.is_pressed(UiNavAction::down))
		{
			this->focus_index_ = (this->focus_index_ + 1) % item_count;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			this->session_->announce_accessibility(this->describe_main_focus(), false);
			return;
		}

		if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right))
		{
			const int lr = ui.is_pressed(UiNavAction::right) ? 1 : -1;
			if (this->allow_back_ &&
				(this->focus_index_ == back_idx || this->focus_index_ == quick_duel_idx))
			{
				this->focus_index_ = (this->focus_index_ == back_idx) ? quick_duel_idx : back_idx;
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				this->session_->announce_accessibility(this->describe_main_focus(), false);
				return;
			}
			if (this->focus_index_ >= key_start_idx && this->focus_index_ < assist_idx && key_count > 0)
			{
				const std::size_t cur = this->focus_index_ - key_start_idx;
				const std::size_t next =
					(cur + key_count + static_cast<std::size_t>(lr > 0 ? 1 : -1)) % key_count;
				this->focus_index_ = key_start_idx + next;
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				this->session_->announce_accessibility(this->describe_main_focus(), false);
				return;
			}
			if (can_cycle)
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->step_deck(lr);
				return;
			}
		}

		if (ui.is_pressed(UiNavAction::confirm))
		{
			if (this->focus_index_ == 0)
			{
				if (!this->current_deck_id_.empty())
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->start_adventure();
				}
			}
			else if (this->focus_index_ == full_deck_idx)
			{
				if (!this->full_deck_entries_.empty())
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->open_full_deck();
				}
			}
			else if (this->focus_index_ < assist_idx)
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->open_inspector(this->key_card_ids_[this->focus_index_ - key_start_idx]);
			}
			else if (this->focus_index_ == assist_idx)
			{
				this->toggle_casual_assist();
			}
			else if (this->focus_index_ == start_idx)
			{
				if (!this->current_deck_id_.empty())
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->start_adventure();
				}
			}
			else if (this->allow_back_ && this->focus_index_ == back_idx)
			{
				this->session_->stop_rumble();
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->context()->transition_to(std::make_unique<TitleState>(this->session_));
			}
			else if (this->allow_back_ && this->focus_index_ == quick_duel_idx)
			{
				if (!this->current_deck_id_.empty())
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->play_first_duel();
				}
			}
			return;
		}

		if (!tap_rel)
		{
			return;
		}

		if (can_cycle && contains(prev_deck_btn, tap_pos))
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->step_deck(-1);
			return;
		}
		if (can_cycle && contains(next_deck_btn, tap_pos))
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->step_deck(1);
			return;
		}
		if (!this->full_deck_entries_.empty() && contains(full_deck_btn, tap_pos))
		{
			this->focus_index_ = full_deck_idx;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->open_full_deck();
			return;
		}

		for (std::size_t i = 0; i < this->key_card_ids_.size(); ++i)
		{
			if (contains(key_card_rect(i), tap_pos))
			{
				this->focus_index_ = key_start_idx + i;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->open_inspector(this->key_card_ids_[i]);
				return;
			}
		}

		const labrador::RectangleF assist_rect = offset_rect_y(
			this->allow_back_ ? assist_btn_with_back : assist_btn_solo, eh);
		if (contains(assist_rect, tap_pos))
		{
			this->focus_index_ = assist_idx;
			this->toggle_casual_assist();
			return;
		}

		const labrador::RectangleF start_rect = offset_rect_y(
			this->allow_back_ ? start_btn_with_back : start_btn_solo, eh);
		if (!this->current_deck_id_.empty() && contains(start_rect, tap_pos))
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->start_adventure();
			return;
		}

		if (this->allow_back_ && contains(offset_rect_y(back_btn, eh), tap_pos))
		{
			this->focus_index_ = back_idx;
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->context()->transition_to(std::make_unique<TitleState>(this->session_));
			return;
		}
		if (this->allow_back_ && !this->current_deck_id_.empty() &&
			contains(offset_rect_y(quick_duel_btn_with_back, eh), tap_pos))
		{
			this->focus_index_ = quick_duel_idx;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->play_first_duel();
		}
	}

	void StarterPickerState::on_window_size_changed(int width, int height)
	{
		this->session_->on_window_size_changed(width, height);
		this->refresh_view();
	}

	void StarterPickerState::draw_full_deck_modal(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		float eh) const
	{
		const GameSession& session = *this->session_;
		const PaletteColours palette = session.effective_palette();
		const world::PackData& pack = session.pack;

		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
			labrador::Colour::black.premultiplied(0.76f));

		const labrador::RectangleF panel_rect = expand_rect_h(modal_panel_base, eh);
		draw_panel(list, panel_rect, palette.accent, palette.panel, 2.0f);

		const std::string title =
			this->current_deck_name_ + " (" + std::to_string(this->deck_stats_.total_cards) + ")";
		draw_ui_text(
			list,
			session.mono_font,
			truncate_text(resources, session.mono_font, title, 212.0f),
			labrador::Vector2F(20.0f, 34.0f),
			palette.accent);
		draw_button(list, resources, session.mono_font, modal_close_btn, "X", palette, true, false, false);

		const std::string subtitle =
			this->archetype_label_ + "  |  " +
			"L:" + std::to_string(this->deck_stats_.lands) +
			" C:" + std::to_string(this->deck_stats_.creatures) +
			" S:" + std::to_string(this->deck_stats_.spells + this->deck_stats_.supports) +
			"  AVG:" + format_avg_mv(this->avg_mana_value_);
		draw_centered_text(
			list, resources, session.small_font,
			labrador::RectangleF(18.0f, 57.0f, 252.0f, 16.0f),
			truncate_text(resources, session.small_font, subtitle, 248.0f),
			palette.text_muted);

		const std::size_t pages = this->full_deck_total_pages();
		const std::size_t safe_page = std::min(this->full_deck_page_, pages - 1);
		const std::size_t start = safe_page * deck_rows_per_page;
		const std::size_t visible = std::min(
			deck_rows_per_page,
			this->full_deck_entries_.size() > start
				? (this->full_deck_entries_.size() - start)
				: std::size_t{ 0 });

		for (std::size_t slot = 0; slot < visible; ++slot)
		{
			const DeckListEntry& entry = this->full_deck_entries_[start + slot];
			const rules::CardDef* card = world::find_card(pack, entry.card_id);
			if (card == nullptr)
			{
				continue;
			}
			const labrador::RectangleF row = modal_row_rect(slot);
			const labrador::Colour accent = card_accent_colour(*card, palette);
			draw_panel(list, row, palette.border, palette.panel_alt, 1.0f);
			list.draw_rect(labrador::RectangleF(row.x + 2.0f, row.y + 2.0f, 3.0f, row.height - 4.0f), accent);

			const labrador::RectangleF count_box(row.x + 8.0f, row.y + 4.0f, 24.0f, row.height - 8.0f);
			draw_panel(list, count_box, accent, palette.bg, 1.0f);
			draw_centered_text(
				list, resources, session.small_font, count_box,
				std::to_string(entry.count) + "x", palette.accent);

			const float text_x = row.x + 36.0f;
			const std::vector<rules::ManaColor> land_colors = (card->type == rules::CardType::land)
				? rules::card_mana_colors(*card)
				: std::vector<rules::ManaColor>{};
			const float max_name_w = (card->type == rules::CardType::land && land_colors.size() <= 2)
				? 146.0f
				: 126.0f;
			draw_ui_text(
				list, session.small_font,
				truncate_text(resources, session.small_font, card->name, max_name_w),
				labrador::Vector2F(text_x, row.y + 4.0f),
				palette.text);
			draw_ui_text(
				list, session.small_font,
				short_card_type_label(card->type),
				labrador::Vector2F(text_x, row.y + 14.0f),
				palette.text_muted);

			if (card->type != rules::CardType::land)
			{
				draw_mana_cost(
					list, resources, session.small_font,
					row.x + row.width - 5.0f, row.y + row.height * 0.5f,
					card->cost, palette, 4.0f, 76.0f, card->has_x_cost);
			}
			else if (!land_colors.empty())
			{
				float px = row.x + row.width - 10.0f;
				const float py = row.y + row.height * 0.5f;
				for (auto it = land_colors.rbegin(); it != land_colors.rend(); ++it)
				{
					draw_mana_pip(
						list, resources, session.small_font,
						labrador::Vector2F(px, py),
						palette.mana_colors[rules::color_index(*it)],
						std::string(1, rules::to_char(*it)),
						4.0f);
					px -= 9.5f;
				}
			}
			else
			{
				draw_mana_pip(
					list, resources, session.small_font,
					labrador::Vector2F(row.x + row.width - 10.0f, row.y + row.height * 0.5f),
					palette.mana_generic,
					"C",
					4.0f);
			}
		}

		const bool multi = pages > 1;
		draw_button(list, resources, session.mono_font, offset_rect_y(modal_prev_btn, eh), "<", palette, multi);
		draw_centered_text(
			list, resources, session.small_font, offset_rect_y(modal_page_rect, eh),
			"PAGE " + std::to_string(safe_page + 1) + " / " + std::to_string(pages),
			palette.text);
		draw_button(list, resources, session.mono_font, offset_rect_y(modal_next_btn, eh), ">", palette, multi);

		if (session.last_ui_input().show_focus_ring() && !this->inspected_card_id_.has_value())
		{
			labrador::RectangleF target = modal_close_btn;
			if (this->full_deck_focus_index_ == 0)
			{
				target = modal_close_btn;
			}
			else if (this->full_deck_focus_index_ <= visible)
			{
				target = modal_row_rect(this->full_deck_focus_index_ - 1);
			}
			else if (multi && this->full_deck_focus_index_ == 1 + visible)
			{
				target = offset_rect_y(modal_prev_btn, eh);
			}
			else if (multi)
			{
				target = offset_rect_y(modal_next_btn, eh);
			}
			draw_focus_ring(list, target, palette, this->focus_pulse_);
		}
	}

	void StarterPickerState::draw(labrador::Renderer& renderer) const
	{
		renderer.set_view_count(1);
		labrador::DrawList list = renderer.view(0);
		if (!list.valid())
		{
			return;
		}

		const GameSession& session = *this->session_;
		const PaletteColours palette = session.effective_palette();
		const labrador::RenderResources& resources = *this->session_->app->render_resources();

		list.set_viewport(this->viewport_);
		list.set_camera(this->camera_);
		list.set_filter(labrador::TextureFilter::point);

		const float eh = std::max(0.0f, this->view_height_ - logical_height);

		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
			palette.bg);

		// Header
		draw_panel(list, header_panel, palette.border, palette.panel, 1.5f);
		draw_centered_text(
			list, resources, session.title_font,
			labrador::RectangleF(12.0f, 4.0f, 264.0f, 18.0f),
			"CHOOSE STARTER", palette.accent);
		draw_centered_text(
			list, resources, session.small_font,
			labrador::RectangleF(12.0f, 22.0f, 264.0f, 12.0f),
			truncate_text(resources, session.small_font, session.pack.display_name, 250.0f),
			palette.text_muted);

		// Deck selector row
		const std::size_t starter_count = session.pack.starter_deck_ids.size();
		const bool can_cycle = starter_count > 1;
		draw_panel(list, selector_panel, palette.accent, palette.panel, 2.0f);
		draw_button(list, resources, session.mono_font, prev_deck_btn, "<", palette, can_cycle);
		draw_button(list, resources, session.mono_font, next_deck_btn, ">", palette, can_cycle);

		draw_centered_text(
			list, resources, session.mono_font,
			labrador::RectangleF(52.0f, 39.0f, 184.0f, 17.0f),
			truncate_text(resources, session.mono_font, this->current_deck_name_, 178.0f),
			palette.text);
		const std::string index_label = starter_count > 0
			? ("Deck " + std::to_string(this->deck_index_ + 1) + " / " + std::to_string(starter_count))
			: "No Starter Decks";
		draw_centered_text(
			list, resources, session.small_font,
			labrador::RectangleF(52.0f, 57.0f, 184.0f, 13.0f),
			index_label, palette.text_muted);

		// Deck profile: color pips, archetype/difficulty tags, 2-line summary, 0-6+ curve histogram
		draw_panel(list, profile_panel, palette.border, palette.panel_alt, 1.5f);

		std::size_t active_color_count = 0;
		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			if (this->deck_stats_.color_pips[c] > 0)
			{
				++active_color_count;
			}
		}
		if (active_color_count > 0)
		{
			const float step = (active_color_count > 4) ? 13.0f : 15.0f;
			float cx = 24.0f;
			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				if (this->deck_stats_.color_pips[c] <= 0)
				{
					continue;
				}
				const char sym = rules::to_char(static_cast<rules::ManaColor>(c));
				draw_mana_pip(
					list, resources, session.small_font,
					labrador::Vector2F(cx, 86.0f),
					palette.mana_colors[c],
					std::string(1, sym),
					5.5f);
				cx += step;
			}
		}

		if (!this->archetype_label_.empty())
		{
			draw_panel(list, archetype_badge_rect, palette.accent, palette.panel, 1.0f);
			draw_centered_text(
				list, resources, session.small_font, archetype_badge_rect,
				truncate_text(resources, session.small_font, this->archetype_label_, archetype_badge_rect.width - 6.0f),
				palette.accent);
		}
		if (!this->difficulty_label_.empty())
		{
			const labrador::Colour diff_col = difficulty_colour(this->difficulty_label_, palette);
			draw_panel(list, difficulty_badge_rect, diff_col, palette.panel, 1.0f);
			draw_centered_text(
				list, resources, session.small_font, difficulty_badge_rect,
				truncate_text(resources, session.small_font, this->difficulty_label_, difficulty_badge_rect.width - 6.0f),
				diff_col);
		}

		const float cam_scale = list.camera().scale;
		const std::string wrapped_summary = wrap_utf8_text(
			resources, session.small_font, this->summary_line_, 248.0f, cam_scale);
		const std::vector<std::string> summary_lines =
			split_wrapped_lines(wrapped_summary, 2);
		if (summary_lines.size() == 1)
		{
			draw_centered_text(
				list, resources, session.small_font,
				labrador::RectangleF(18.0f, 95.0f, 252.0f, 22.0f),
				truncate_text(resources, session.small_font, summary_lines[0], 248.0f, cam_scale),
				palette.text_muted);
		}
		else if (summary_lines.size() >= 2)
		{
			draw_centered_text(
				list, resources, session.small_font,
				labrador::RectangleF(18.0f, 96.0f, 252.0f, 10.0f),
				truncate_text(resources, session.small_font, summary_lines[0], 248.0f, cam_scale),
				palette.text_muted);
			draw_centered_text(
				list, resources, session.small_font,
				labrador::RectangleF(18.0f, 107.0f, 252.0f, 10.0f),
				truncate_text(resources, session.small_font, summary_lines[1], 248.0f, cam_scale),
				palette.text_muted);
		}

		// Compact 0-6+ mana curve histogram
		draw_panel(list, curve_panel, palette.border, palette.bg, 1.0f);
		int max_bucket = 1;
		for (const int count : this->deck_stats_.mana_curve)
		{
			max_bucket = std::max(max_bucket, count);
		}
		constexpr std::array<const char*, 7> curve_labels = {{ "0", "1", "2", "3", "4", "5", "6+" }};
		constexpr float col_w = 34.0f;
		constexpr float curve_start_x = 25.0f;
		constexpr float bar_bottom_y = 145.0f;
		constexpr float bar_max_h = 16.0f;
		for (std::size_t i = 0; i < this->deck_stats_.mana_curve.size(); ++i)
		{
			const float bx = curve_start_x + static_cast<float>(i) * col_w;
			const int count = this->deck_stats_.mana_curve[i];
			draw_centered_text(
				list, resources, session.small_font,
				labrador::RectangleF(bx, 120.0f, col_w, 9.0f),
				std::to_string(count),
				count > 0 ? palette.text : palette.text_muted);
			list.draw_rect(
				labrador::RectangleF(bx + 4.0f, bar_bottom_y - 1.0f, col_w - 8.0f, 1.0f),
				palette.border);
			if (count > 0)
			{
				const float h = std::max(
					2.0f,
					std::round((static_cast<float>(count) / static_cast<float>(max_bucket)) * bar_max_h));
				list.draw_rect(
					labrador::RectangleF(bx + 6.0f, bar_bottom_y - h, col_w - 12.0f, h),
					palette.accent);
			}
			draw_centered_text(
				list, resources, session.small_font,
				labrador::RectangleF(bx, 146.0f, col_w, 10.0f),
				curve_labels[i],
				palette.text_muted);
		}

		const std::string breakdown =
			"L:" + std::to_string(this->deck_stats_.lands) +
			"  C:" + std::to_string(this->deck_stats_.creatures) +
			"  S:" + std::to_string(this->deck_stats_.spells + this->deck_stats_.supports) +
			"  AVG:" + format_avg_mv(this->avg_mana_value_);
		draw_centered_text(
			list, resources, session.small_font,
			labrador::RectangleF(18.0f, 159.0f, 252.0f, 13.0f),
			breakdown, palette.text);

		// Key cards 2x2 showcase + FULL DECK button
		draw_panel(list, key_panel, palette.border, palette.panel_alt, 1.5f);
		draw_ui_text(
			list, session.small_font, "KEY CARDS (TAP)",
			labrador::Vector2F(18.0f, 185.0f), palette.accent);
		draw_button(
			list, resources, session.small_font, full_deck_btn,
			"FULL DECK", palette, !this->full_deck_entries_.empty(), false, false);

		for (std::size_t i = 0; i < this->key_card_ids_.size(); ++i)
		{
			const rules::CardDef* card = world::find_card(session.pack, this->key_card_ids_[i]);
			if (card == nullptr)
			{
				continue;
			}
			draw_hand_card_tile(
				list,
				resources,
				session.small_font,
				key_card_rect(i),
				*card,
				palette,
				false,
				false,
				&session.assets,
				false,
				0.0f,
				session.save.reduce_motion);
		}

		// Casual assist toggle
		const labrador::RectangleF assist_rect = offset_rect_y(
			this->allow_back_ ? assist_btn_with_back : assist_btn_solo, eh);
		const bool assist_on = this->pending_casual_assist_;
		draw_button(
			list, resources, session.small_font, assist_rect,
			assist_on ? "CASUAL ASSIST: ON" : "CASUAL ASSIST: OFF",
			palette, true, assist_on, false);

		// Footer buttons
		const labrador::RectangleF start_rect = offset_rect_y(
			this->allow_back_ ? start_btn_with_back : start_btn_solo, eh);
		draw_button(
			list, resources, session.mono_font, start_rect,
			"START ADVENTURE", palette,
			!this->current_deck_id_.empty(), false, !this->current_deck_id_.empty());
		if (this->allow_back_)
		{
			draw_button(list, resources, session.mono_font, offset_rect_y(back_btn, eh), "BACK", palette);
			draw_button(
				list, resources, session.mono_font, offset_rect_y(quick_duel_btn_with_back, eh),
				"PLAY FIRST DUEL", palette,
				!this->current_deck_id_.empty(), !this->current_deck_id_.empty(), false);
		}

		if (session.last_ui_input().show_focus_ring() &&
			!this->full_deck_open_ &&
			!this->inspected_card_id_.has_value())
		{
			const std::size_t key_count = this->key_card_ids_.size();
			const std::size_t assist_idx = 2 + key_count;
			const std::size_t start_idx = assist_idx + 1;
			const std::size_t back_idx = start_idx + 1;
			labrador::RectangleF target = selector_panel;
			if (this->focus_index_ == 0)
			{
				target = selector_panel;
			}
			else if (this->focus_index_ == 1)
			{
				target = full_deck_btn;
			}
			else if (this->focus_index_ < assist_idx)
			{
				target = key_card_rect(this->focus_index_ - 2);
			}
			else if (this->focus_index_ == assist_idx)
			{
				target = assist_rect;
			}
			else if (this->focus_index_ == start_idx)
			{
				target = start_rect;
			}
			else if (this->focus_index_ == back_idx)
			{
				target = offset_rect_y(back_btn, eh);
			}
			else
			{
				target = offset_rect_y(quick_duel_btn_with_back, eh);
			}
			draw_focus_ring(list, target, palette, this->focus_pulse_);
		}

		if (this->full_deck_open_)
		{
			this->draw_full_deck_modal(list, resources, eh);
		}

		// Card inspector overlay (scroll + reminders toggle)
		if (this->inspected_card_id_.has_value())
		{
			const rules::CardDef* card = world::find_card(session.pack, *this->inspected_card_id_);
			if (card != nullptr)
			{
				draw_card_inspector_overlay(
					list,
					resources,
					session.title_font,
					session.mono_font,
					session.small_font,
					*card,
					nullptr,
					this->wrapped_rules_,
					this->wrapped_flavor_,
					palette,
					true,
					"Drag/Up-Down scroll | R/Y tips | Tap close",
					&session.assets,
					{},
					nullptr,
					nullptr,
					{},
					this->view_height_,
					this->inspector_scroll_,
					this->inspector_show_reminders_,
					false,
					0.0f,
					session.save.reduce_motion);
				draw_button(
					list, resources, session.small_font, inspector_rem_btn,
					this->inspector_show_reminders_ ? "TIPS: ON" : "TIPS: OFF",
					palette, true, this->inspector_show_reminders_, false);
			}
		}

		session.draw_status_banner(list, resources, this->view_height_);
	}
}
