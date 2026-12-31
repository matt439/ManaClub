#include "game/states/deck_builder_state.h"

#include "engine/core/state_context.h"
#include "engine/input/gamepads.h"
#include "engine/input/keyboard.h"
#include "engine/render/render_resources.h"
#include "game/card_renderer.h"
#include "game/platform_transfer.h"
#include "world/deck_code.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <string_view>

namespace manaclub::game
{
	namespace
	{
		constexpr std::size_t rows_per_page = 6;
		constexpr std::size_t max_deck_name_chars = 16;
		constexpr int max_basic_land_copies = 99;
		constexpr float row_height = 39.0f;
		constexpr float row_gap = 2.0f;
		constexpr float row_x = 10.0f;
		constexpr float row_width = 268.0f;
		constexpr float list_start_y = 201.0f;

		const labrador::RectangleF top_back_btn(200.0f, 4.0f, 82.0f, 32.0f);

		const labrador::RectangleF header_panel(6.0f, 38.0f, 276.0f, 46.0f);
		const labrador::RectangleF rename_btn(136.0f, 41.0f, 70.0f, 20.0f);
		const labrador::RectangleF use_deck_btn(209.0f, 41.0f, 69.0f, 20.0f);
		const labrador::RectangleF export_code_btn(136.0f, 63.0f, 70.0f, 18.0f);
		const labrador::RectangleF import_code_btn(209.0f, 63.0f, 69.0f, 18.0f);

		const labrador::RectangleF curve_panel(6.0f, 86.0f, 276.0f, 32.0f);
		const labrador::RectangleF stats_open_btn(160.0f, 90.0f, 54.0f, 24.0f);
		const labrador::RectangleF auto_lands_btn(218.0f, 90.0f, 58.0f, 24.0f);
		const labrador::RectangleF land_panel(6.0f, 120.0f, 276.0f, 30.0f);

		const labrador::RectangleF stats_modal_rect(14.0f, 56.0f, 260.0f, 396.0f);
		const labrador::RectangleF stats_auto_btn(24.0f, 404.0f, 116.0f, 38.0f);
		const labrador::RectangleF stats_close_btn(148.0f, 404.0f, 116.0f, 38.0f);

		const labrador::RectangleF deck_tab_btn(6.0f, 153.0f, 136.0f, 21.0f);
		const labrador::RectangleF collection_tab_btn(146.0f, 153.0f, 136.0f, 21.0f);
		const labrador::RectangleF type_filter_btn(184.0f, 176.0f, 98.0f, 19.0f);

		const labrador::RectangleF list_panel(6.0f, 198.0f, 276.0f, 254.0f);
		const labrador::RectangleF list_clip_world(8.0f, 200.0f, 272.0f, 250.0f);

		const labrador::RectangleF bottom_prev_btn(6.0f, 460.0f, 68.0f, 42.0f);
		const labrador::RectangleF bottom_page_box(76.0f, 460.0f, 52.0f, 42.0f);
		const labrador::RectangleF bottom_next_btn(130.0f, 460.0f, 68.0f, 42.0f);
		const labrador::RectangleF bottom_back_btn(204.0f, 460.0f, 78.0f, 42.0f);

		const labrador::RectangleF rename_modal_rect(8.0f, 34.0f, 272.0f, 444.0f);
		const labrador::RectangleF rename_preview_rect(16.0f, 64.0f, 256.0f, 32.0f);
		const labrador::RectangleF rename_cancel_btn(16.0f, 414.0f, 124.0f, 42.0f);
		const labrador::RectangleF rename_save_btn(148.0f, 414.0f, 124.0f, 42.0f);

		constexpr std::array<std::string_view, 6> name_presets = {{
			"Aggro",
			"Control",
			"Midrange",
			"Fliers",
			"Counters",
			"Vanguard",
		}};

		labrador::RectangleF slot_button_rect(std::size_t index) noexcept
		{
			return labrador::RectangleF(
				6.0f + static_cast<float>(index) * 48.0f,
				4.0f,
				45.0f,
				32.0f);
		}

		labrador::RectangleF color_filter_rect(std::size_t index) noexcept
		{
			if (index == 0)
			{
				return labrador::RectangleF(6.0f, 176.0f, 32.0f, 19.0f);
			}
			return labrador::RectangleF(
				40.0f + static_cast<float>(index - 1) * 28.0f,
				176.0f,
				26.0f,
				19.0f);
		}

		labrador::RectangleF preset_pill_rect(std::size_t index) noexcept
		{
			const std::size_t col = index % 3;
			const std::size_t row = index / 3;
			return labrador::RectangleF(
				16.0f + static_cast<float>(col) * 87.0f,
				102.0f + static_cast<float>(row) * 28.0f,
				82.0f,
				24.0f);
		}

		labrador::RectangleF list_row_rect(std::size_t visual_index) noexcept
		{
			return labrador::RectangleF(
				row_x,
				list_start_y + static_cast<float>(visual_index) * (row_height + row_gap),
				row_width,
				row_height);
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

		std::string trim_copy(std::string_view input)
		{
			std::size_t first = 0;
			while (first < input.size() &&
				std::isspace(static_cast<unsigned char>(input[first])) != 0)
			{
				++first;
			}
			std::size_t last = input.size();
			while (last > first &&
				std::isspace(static_cast<unsigned char>(input[last - 1])) != 0)
			{
				--last;
			}
			return std::string(input.substr(first, last - first));
		}

		int card_primary_color_sort(const rules::CardDef& card) noexcept
		{
			if (card.type == rules::CardType::land)
			{
				if (card.produces.has_value())
				{
					return static_cast<int>(rules::color_index(*card.produces));
				}
				if (!card.produces_colors.empty())
				{
					return static_cast<int>(rules::color_index(card.produces_colors.front()));
				}
				return 5;
			}
			for (std::size_t i = 0; i < rules::mana_color_count; ++i)
			{
				if (card.cost.colored[i] > 0)
				{
					return static_cast<int>(i);
				}
			}
			return 5;
		}

		bool card_matches_color(
			const rules::CardDef& card,
			std::optional<rules::ManaColor> filter) noexcept
		{
			if (!filter.has_value())
			{
				return true;
			}
			if (card.type == rules::CardType::land)
			{
				return rules::card_produces_color(card, *filter);
			}
			return card.cost.colored[rules::color_index(*filter)] > 0;
		}

		std::string compact_card_meta(const rules::CardDef& card)
		{
			switch (card.type)
			{
			case rules::CardType::land:
			{
				const std::vector<rules::ManaColor> colors = rules::card_mana_colors(card);
				if (colors.empty())
				{
					return "LND";
				}
				std::string out = "LND +";
				for (std::size_t i = 0; i < colors.size(); ++i)
				{
					if (i > 0) out.push_back('/');
					out.push_back(rules::to_char(colors[i]));
				}
				return out;
			}
			case rules::CardType::creature:
				return "CRT " + std::to_string(card.power) + "/" + std::to_string(card.toughness);
			case rules::CardType::sorcery:
				return "SORC";
			case rules::CardType::instant:
				return "INST";
			case rules::CardType::artifact:
				return card.is_equipment ? "EQP" : "ART";
			case rules::CardType::enchantment:
				return card.is_aura ? "AURA" : "ENCH";
			}
			return "";
		}

		const char* type_filter_label(bool is_all, bool is_creature, bool is_spell) noexcept
		{
			if (is_all) return "TYPE: ALL";
			if (is_creature) return "TYPE: CRTR";
			if (is_spell) return "TYPE: SPL";
			return "TYPE: LND";
		}
	}

	DeckBuilderState::DeckBuilderState(std::shared_ptr<GameSession> session)
		: session_(std::move(session))
	{
	}

	void DeckBuilderState::init()
	{
		if (this->session_ == nullptr || this->session_->app == nullptr)
		{
			return;
		}
		world::CampaignSave& save = this->session_->save;
		if (save.custom_decks.size() != world::max_custom_deck_slots)
		{
			world::sanitize_save(save, this->session_->pack);
		}
		if (save.active_deck_slot >= 0 &&
			static_cast<std::size_t>(save.active_deck_slot) < save.custom_decks.size())
		{
			this->selected_slot_ = static_cast<std::size_t>(save.active_deck_slot);
		}
		else
		{
			this->selected_slot_ = 0;
		}

		this->rebuild_basic_lands();
		this->rebuild_rename_keys();
		this->rebuild_deck_stats();
		this->rebuild_filtered_cards();
		this->list_focus_ = 0;
		this->stats_modal_focus_ = 1;
		this->rename_focus_ = 0;
		this->focus_pulse_ = 0.0f;
		this->session_->stop_rumble();
		this->refresh_view();
	}

	void DeckBuilderState::refresh_view()
	{
		const labrador::Vector2F resolution =
			this->session_->app->resolution_manager()->resolution_vec();
		const PortraitView view = compute_portrait_view(resolution);
		this->viewport_ = view.viewport;
		this->camera_ = view.camera;
		this->view_height_ = view.logical_h;
	}

	void DeckBuilderState::rebuild_basic_lands()
	{
		this->land_tiles_.clear();
		std::vector<const rules::CardDef*> lands;
		for (const rules::CardDef& card : this->session_->pack.cards)
		{
			if (world::is_unlimited_land(card) &&
				card.produces.has_value() &&
				card.produces_colors.empty())
			{
				lands.push_back(&card);
			}
		}
		std::sort(lands.begin(), lands.end(),
			[](const rules::CardDef* a, const rules::CardDef* b)
			{
				const int ca = card_primary_color_sort(*a);
				const int cb = card_primary_color_sort(*b);
				if (ca != cb) return ca < cb;
				return a->name < b->name;
			});

		const std::size_t count = std::min<std::size_t>(lands.size(), 5);
		if (count == 0)
		{
			return;
		}
		const float gap = 4.0f;
		const float avail_w = land_panel.width - gap * static_cast<float>(count - 1);
		const float tile_w = std::floor(avail_w / static_cast<float>(count));
		const float total_w = tile_w * static_cast<float>(count) + gap * static_cast<float>(count - 1);
		const float start_x = land_panel.x + std::floor((land_panel.width - total_w) * 0.5f);

		for (std::size_t i = 0; i < count; ++i)
		{
			const float x = start_x + static_cast<float>(i) * (tile_w + gap);
			const float y = land_panel.y;
			const float h = land_panel.height;
			const float btn_w = std::min(16.0f, std::floor((tile_w - 18.0f) * 0.5f));
			LandTileLayout tile;
			tile.card_id = lands[i]->id;
			tile.tile_rect = labrador::RectangleF(x, y, tile_w, h);
			tile.minus_rect = labrador::RectangleF(x + 1.0f, y + 2.0f, btn_w, h - 4.0f);
			tile.plus_rect = labrador::RectangleF(x + tile_w - 1.0f - btn_w, y + 2.0f, btn_w, h - 4.0f);
			this->land_tiles_.push_back(std::move(tile));
		}
	}

	void DeckBuilderState::rebuild_rename_keys()
	{
		this->rename_keys_.clear();
		constexpr std::array<char, 36> chars = {{
			'A', 'B', 'C', 'D', 'E', 'F', 'G',
			'H', 'I', 'J', 'K', 'L', 'M', 'N',
			'O', 'P', 'Q', 'R', 'S', 'T', 'U',
			'V', 'W', 'X', 'Y', 'Z', '0', '1',
			'2', '3', '4', '5', '6', '7', '8',
			'9',
		}};

		constexpr float start_x = 16.0f;
		constexpr float start_y = 166.0f;
		constexpr float key_w = 34.0f;
		constexpr float key_h = 34.0f;
		constexpr float gap_x = 3.0f;
		constexpr float gap_y = 4.0f;

		for (std::size_t i = 0; i < chars.size(); ++i)
		{
			const std::size_t col = i % 7;
			const std::size_t row = i / 7;
			const std::string label(1, chars[i]);
			this->rename_keys_.push_back(RenameKey{
				label,
				label,
				labrador::RectangleF(
					start_x + static_cast<float>(col) * (key_w + gap_x),
					start_y + static_cast<float>(row) * (key_h + gap_y),
					key_w,
					key_h),
			});
		}

		const float util_y = start_y + 5.0f * (key_h + gap_y);
		this->rename_keys_.push_back(RenameKey{
			"SPC",
			"SPC",
			labrador::RectangleF(53.0f, util_y, 71.0f, key_h),
		});
		this->rename_keys_.push_back(RenameKey{
			"DEL",
			"DEL",
			labrador::RectangleF(127.0f, util_y, 71.0f, key_h),
		});
		this->rename_keys_.push_back(RenameKey{
			"CLR",
			"CLR",
			labrador::RectangleF(201.0f, util_y, 71.0f, key_h),
		});
	}

	world::CustomDeck* DeckBuilderState::current_deck() noexcept
	{
		if (this->session_ == nullptr ||
			this->selected_slot_ >= this->session_->save.custom_decks.size())
		{
			return nullptr;
		}
		return &this->session_->save.custom_decks[this->selected_slot_];
	}

	const world::CustomDeck* DeckBuilderState::current_deck() const noexcept
	{
		if (this->session_ == nullptr ||
			this->selected_slot_ >= this->session_->save.custom_decks.size())
		{
			return nullptr;
		}
		return &this->session_->save.custom_decks[this->selected_slot_];
	}

	int DeckBuilderState::count_in_deck(const std::string& card_id) const noexcept
	{
		const world::CustomDeck* deck = this->current_deck();
		if (deck == nullptr)
		{
			return 0;
		}
		int total = 0;
		for (const world::DeckEntry& entry : deck->entries)
		{
			if (entry.card_id == card_id && entry.count > 0)
			{
				total += entry.count;
			}
		}
		return total;
	}

	void DeckBuilderState::rebuild_deck_stats()
	{
		this->curve_buckets_.fill(0);
		this->land_count_ = 0;
		this->creature_count_ = 0;
		this->spell_count_ = 0;
		this->total_count_ = 0;

		const world::CustomDeck* deck = this->current_deck();
		if (deck == nullptr)
		{
			this->validation_ = world::DeckValidationResult{ false, 0, "No deck slot" };
			this->pauper_legality_ = world::ModifierLegalityResult{};
			this->singleton_legality_ = world::ModifierLegalityResult{};
			return;
		}

		this->validation_ = world::validate_custom_deck(
			*deck, this->session_->save, this->session_->pack);
		this->pauper_legality_ = world::validate_deck_for_modifier(
			deck->entries, this->session_->pack, rules::DuelModifier::pauper);
		this->singleton_legality_ = world::validate_deck_for_modifier(
			deck->entries, this->session_->pack, rules::DuelModifier::singleton);
		this->deck_stats_ = world::compute_deck_stats(*deck, this->session_->pack);

		for (const world::DeckEntry& entry : deck->entries)
		{
			if (entry.count <= 0)
			{
				continue;
			}
			const rules::CardDef* card = world::find_card(this->session_->pack, entry.card_id);
			if (card == nullptr)
			{
				continue;
			}
			this->total_count_ += entry.count;
			if (card->type == rules::CardType::land)
			{
				this->land_count_ += entry.count;
				continue;
			}
			if (card->type == rules::CardType::creature)
			{
				this->creature_count_ += entry.count;
			}
			else
			{
				this->spell_count_ += entry.count;
			}
			const int bucket = std::clamp(card->cost.total(), 0, 5);
			this->curve_buckets_[static_cast<std::size_t>(bucket)] += entry.count;
		}
	}

	void DeckBuilderState::rebuild_filtered_cards()
	{
		this->filtered_card_ids_.clear();
		const world::PackData& pack = this->session_->pack;
		const world::CampaignSave& save = this->session_->save;

		std::vector<const rules::CardDef*> matches;
		for (const rules::CardDef& card : pack.cards)
		{
			if (card.is_token)
			{
				continue;
			}
			if (this->mode_ == ListMode::deck)
			{
				if (this->count_in_deck(card.id) <= 0)
				{
					continue;
				}
			}
			else
			{
				if (!world::is_unlimited_land(card) &&
					world::owned_card_count(save, pack, card.id) <= 0)
				{
					continue;
				}
			}

			if (!card_matches_color(card, this->color_filter_))
			{
				continue;
			}

			bool type_ok = true;
			switch (this->type_filter_)
			{
			case TypeFilter::all:
				type_ok = true;
				break;
			case TypeFilter::creature:
				type_ok = (card.type == rules::CardType::creature);
				break;
			case TypeFilter::spell:
				type_ok = (card.type == rules::CardType::sorcery ||
					card.type == rules::CardType::instant ||
					card.type == rules::CardType::artifact ||
					card.type == rules::CardType::enchantment);
				break;
			case TypeFilter::land:
				type_ok = (card.type == rules::CardType::land);
				break;
			}
			if (!type_ok)
			{
				continue;
			}

			matches.push_back(&card);
		}

		std::sort(matches.begin(), matches.end(),
			[](const rules::CardDef* a, const rules::CardDef* b)
			{
				const bool a_land = (a->type == rules::CardType::land);
				const bool b_land = (b->type == rules::CardType::land);
				if (a_land != b_land)
				{
					return !a_land;
				}
				if (!a_land)
				{
					const int ca = a->cost.total();
					const int cb = b->cost.total();
					if (ca != cb) return ca < cb;
				}
				const int col_a = card_primary_color_sort(*a);
				const int col_b = card_primary_color_sort(*b);
				if (col_a != col_b) return col_a < col_b;
				return a->name < b->name;
			});

		this->filtered_card_ids_.reserve(matches.size());
		for (const rules::CardDef* card : matches)
		{
			this->filtered_card_ids_.push_back(card->id);
		}
		this->clamp_page();
	}

	std::size_t DeckBuilderState::total_pages() const noexcept
	{
		if (this->filtered_card_ids_.empty())
		{
			return 1;
		}
		return (this->filtered_card_ids_.size() + rows_per_page - 1) / rows_per_page;
	}

	void DeckBuilderState::clamp_page()
	{
		const std::size_t pages = this->total_pages();
		if (this->page_ >= pages)
		{
			this->page_ = pages - 1;
		}
	}

	void DeckBuilderState::select_slot(std::size_t slot_index)
	{
		if (slot_index >= this->session_->save.custom_decks.size() ||
			slot_index == this->selected_slot_)
		{
			return;
		}
		this->selected_slot_ = slot_index;
		this->page_ = 0;
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->rebuild_deck_stats();
		this->rebuild_filtered_cards();
	}

	void DeckBuilderState::try_activate_selected_slot()
	{
		const int slot_int = static_cast<int>(this->selected_slot_);
		if (this->session_->save.active_deck_slot == slot_int)
		{
			return;
		}
		this->rebuild_deck_stats();
		if (!this->validation_.valid)
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast(
				this->validation_.error.empty()
					? "Deck is not legal"
					: this->validation_.error,
				2.4f);
			return;
		}
		this->session_->save.active_deck_slot = slot_int;
		this->session_->persist_save();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->show_toast("Active deck updated!", 1.4f);
	}

	void DeckBuilderState::add_card(const std::string& card_id)
	{
		world::CustomDeck* deck = this->current_deck();
		const rules::CardDef* card = world::find_card(this->session_->pack, card_id);
		if (deck == nullptr || card == nullptr)
		{
			return;
		}

		const int in_deck = this->count_in_deck(card_id);
		const bool is_land = world::is_unlimited_land(*card);
		if (is_land)
		{
			if (in_deck >= max_basic_land_copies)
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->show_toast("Max 99 copies of a land");
				return;
			}
		}
		else
		{
			const int max_copies = std::max(1, this->session_->pack.max_copies_per_card);
			const int owned = world::owned_card_count(
				this->session_->save, this->session_->pack, card_id);
			const int limit = std::min(owned, max_copies);
			if (in_deck >= limit)
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				if (owned < max_copies)
				{
					this->show_toast("Own only " + std::to_string(owned));
				}
				else
				{
					this->show_toast("Max " + std::to_string(max_copies) + " copies");
				}
				return;
			}
		}

		bool updated = false;
		for (world::DeckEntry& entry : deck->entries)
		{
			if (entry.card_id == card_id)
			{
				entry.count += 1;
				updated = true;
				break;
			}
		}
		if (!updated)
		{
			deck->entries.push_back(world::DeckEntry{ card_id, 1 });
		}

		this->session_->persist_save();
		this->session_->audio.play_sfx(SfxId::ui_tap, 0.85f);
		this->rebuild_deck_stats();
		this->rebuild_filtered_cards();
	}

	void DeckBuilderState::remove_card(const std::string& card_id)
	{
		world::CustomDeck* deck = this->current_deck();
		if (deck == nullptr)
		{
			return;
		}
		bool changed = false;
		for (auto it = deck->entries.begin(); it != deck->entries.end(); ++it)
		{
			if (it->card_id != card_id)
			{
				continue;
			}
			it->count -= 1;
			if (it->count <= 0)
			{
				deck->entries.erase(it);
			}
			changed = true;
			break;
		}
		if (!changed)
		{
			return;
		}

		this->session_->persist_save();
		this->session_->audio.play_sfx(SfxId::ui_back, 0.75f);
		this->rebuild_deck_stats();
		this->rebuild_filtered_cards();
	}

	void DeckBuilderState::set_mode(ListMode mode)
	{
		if (this->mode_ == mode)
		{
			return;
		}
		this->mode_ = mode;
		this->page_ = 0;
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->rebuild_filtered_cards();
	}

	void DeckBuilderState::set_color_filter(std::optional<rules::ManaColor> color)
	{
		if (this->color_filter_ == color)
		{
			return;
		}
		this->color_filter_ = color;
		this->page_ = 0;
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->rebuild_filtered_cards();
	}

	void DeckBuilderState::cycle_type_filter()
	{
		switch (this->type_filter_)
		{
		case TypeFilter::all: this->type_filter_ = TypeFilter::creature; break;
		case TypeFilter::creature: this->type_filter_ = TypeFilter::spell; break;
		case TypeFilter::spell: this->type_filter_ = TypeFilter::land; break;
		case TypeFilter::land: this->type_filter_ = TypeFilter::all; break;
		}
		this->page_ = 0;
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->rebuild_filtered_cards();
	}

	void DeckBuilderState::step_page(int delta)
	{
		const std::size_t pages = this->total_pages();
		if (pages <= 1)
		{
			return;
		}
		int next = static_cast<int>(this->page_) + delta;
		const int max_idx = static_cast<int>(pages) - 1;
		next = std::clamp(next, 0, max_idx);
		if (static_cast<std::size_t>(next) != this->page_)
		{
			this->page_ = static_cast<std::size_t>(next);
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.7f);
		}
	}

	void DeckBuilderState::open_rename_modal()
	{
		const world::CustomDeck* deck = this->current_deck();
		if (deck == nullptr)
		{
			return;
		}
		this->rename_draft_ = deck->name.substr(0, max_deck_name_chars);
		this->cursor_timer_ = 0.0f;
		this->rename_open_ = true;
		this->session_->audio.play_sfx(SfxId::ui_tap);
	}

	void DeckBuilderState::close_rename_modal()
	{
		this->rename_open_ = false;
		this->session_->audio.play_sfx(SfxId::ui_back);
	}

	void DeckBuilderState::confirm_rename()
	{
		world::CustomDeck* deck = this->current_deck();
		if (deck == nullptr)
		{
			this->rename_open_ = false;
			return;
		}
		const std::string trimmed = trim_copy(this->rename_draft_);
		if (trimmed.empty())
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Name cannot be empty");
			return;
		}
		deck->name = trimmed.substr(0, max_deck_name_chars);
		this->session_->persist_save();
		this->rename_open_ = false;
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->show_toast("Deck renamed!", 1.2f);
	}

	void DeckBuilderState::handle_rename_tap(const labrador::Vector2F& pos)
	{
		if (contains(rename_cancel_btn, pos))
		{
			this->close_rename_modal();
			return;
		}
		if (contains(rename_save_btn, pos))
		{
			this->confirm_rename();
			return;
		}

		for (std::size_t i = 0; i < name_presets.size(); ++i)
		{
			if (contains(preset_pill_rect(i), pos))
			{
				this->rename_draft_ = std::string(name_presets[i]).substr(0, max_deck_name_chars);
				this->session_->audio.play_sfx(SfxId::ui_tap);
				return;
			}
		}

		for (const RenameKey& key : this->rename_keys_)
		{
			if (!contains(key.rect, pos))
			{
				continue;
			}
			if (key.token == "CLR")
			{
				this->rename_draft_.clear();
				this->session_->audio.play_sfx(SfxId::ui_back, 0.7f);
			}
			else if (key.token == "DEL")
			{
				if (!this->rename_draft_.empty())
				{
					this->rename_draft_.pop_back();
				}
				this->session_->audio.play_sfx(SfxId::ui_back, 0.7f);
			}
			else if (key.token == "SPC")
			{
				if (this->rename_draft_.size() < max_deck_name_chars &&
					!this->rename_draft_.empty() &&
					this->rename_draft_.back() != ' ')
				{
					this->rename_draft_.push_back(' ');
					this->session_->audio.play_sfx(SfxId::ui_tap, 0.65f);
				}
			}
			else if (!key.token.empty())
			{
				if (this->rename_draft_.size() < max_deck_name_chars)
				{
					this->rename_draft_.push_back(key.token[0]);
					this->session_->audio.play_sfx(SfxId::ui_tap, 0.65f);
				}
				else
				{
					this->session_->audio.play_sfx(SfxId::ui_back, 0.6f);
					this->show_toast("Max 16 characters", 1.1f);
				}
			}
			return;
		}
	}

	void DeckBuilderState::open_inspector(const std::string& card_id)
	{
		const rules::CardDef* card = world::find_card(this->session_->pack, card_id);
		if (card == nullptr)
		{
			return;
		}
		const labrador::RenderResources* resources = this->session_->app->render_resources();
		this->inspected_card_id_ = card_id;
		this->inspected_wrapped_rules_ = resources->wrap_text(
			this->session_->mono_font, card->rules_text, 218.0f);
		this->inspected_wrapped_flavor_ = resources->wrap_text(
			this->session_->small_font, card->flavor_text, 218.0f);
		this->session_->audio.play_sfx(SfxId::ui_tap, 0.8f);
	}

	void DeckBuilderState::close_inspector()
	{
		this->inspected_card_id_.reset();
		this->inspected_wrapped_rules_.clear();
		this->inspected_wrapped_flavor_.clear();
		this->session_->audio.play_sfx(SfxId::ui_back, 0.7f);
	}

	void DeckBuilderState::show_toast(const std::string& text, float duration)
	{
		this->toast_text_ = text;
		this->toast_timer_ = duration;
	}

	std::string DeckBuilderState::card_id_at(const labrador::Vector2F& pos) const
	{
		for (const LandTileLayout& tile : this->land_tiles_)
		{
			if (contains(tile.tile_rect, pos))
			{
				return tile.card_id;
			}
		}

		if (!contains(list_clip_world, pos))
		{
			return {};
		}

		const std::size_t start = this->page_ * rows_per_page;
		const std::size_t end = std::min(start + rows_per_page, this->filtered_card_ids_.size());
		for (std::size_t i = start; i < end; ++i)
		{
			const labrador::RectangleF row = list_row_rect(i - start);
			if (contains(row, pos))
			{
				return this->filtered_card_ids_[i];
			}
		}
		return {};
	}

	void DeckBuilderState::handle_long_press(const labrador::Vector2F& pos)
	{
		if (this->inspected_card_id_.has_value() || this->rename_open_)
		{
			return;
		}
		const std::string card_id = this->card_id_at(pos);
		if (!card_id.empty())
		{
			this->open_inspector(card_id);
		}
	}

	void DeckBuilderState::apply_auto_lands()
	{
		world::CustomDeck* deck = this->current_deck();
		if (deck == nullptr)
		{
			return;
		}
		const int added = world::auto_fill_lands(*deck, this->session_->save, this->session_->pack);
		this->rebuild_deck_stats();
		this->rebuild_filtered_cards();
		this->session_->persist_save();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		if (added > 0)
		{
			this->show_toast("Added " + std::to_string(added) + " land(s) (" + std::to_string(this->total_count_) + ")");
		}
		else
		{
			this->show_toast("Lands already balanced (" + std::to_string(this->total_count_) + ")");
		}
	}

	void DeckBuilderState::export_deck_code()
	{
		const world::CustomDeck* deck = this->current_deck();
		if (deck == nullptr)
		{
			return;
		}
		const std::string code = world::encode_deck_code(this->session_->pack, deck->entries);
		if (code.empty())
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Deck has no exportable cards", 2.2f);
			return;
		}
		std::string status;
		if (copy_text_to_clipboard(code, &status))
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->show_toast("Deck code copied!", 2.4f);
		}
		else
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast(status.empty() ? "Could not copy deck code" : status, 2.8f);
		}
	}

	void DeckBuilderState::request_import_deck_code()
	{
		if (this->current_deck() == nullptr)
		{
			return;
		}
		std::string status;
		if (!request_paste_text("Import Deck Code", "", &status))
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast(status.empty() ? "Import unavailable" : status, 2.8f);
			return;
		}
		this->session_->audio.play_sfx(SfxId::ui_tap);
		if (supports_async_modal_transfer())
		{
			this->show_toast("Paste MC1 code in dialog", 2.2f);
		}
	}

	void DeckBuilderState::apply_imported_deck_code(const std::string& raw_text)
	{
		world::CustomDeck* deck = this->current_deck();
		if (deck == nullptr)
		{
			return;
		}
		const std::string trimmed = trim_copy(raw_text);
		if (trimmed.empty())
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("No deck code pasted", 2.4f);
			return;
		}
		const world::DeckCodeImportSummary summary =
			world::import_deck_code_clamped(trimmed, this->session_->save, this->session_->pack);
		if (!summary.ok)
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast(
				summary.error.empty() ? "Invalid deck code" : summary.error,
				3.0f);
			return;
		}
		deck->entries = summary.entries;
		this->page_ = 0;
		this->rebuild_deck_stats();
		this->rebuild_filtered_cards();
		this->session_->persist_save();
		this->session_->audio.play_sfx(SfxId::ui_tap);

		std::string msg = "Imported " + std::to_string(summary.total_imported);
		if (summary.clamped_copies > 0)
		{
			msg += ", " + std::to_string(summary.clamped_copies) + " clamped";
		}
		if (summary.missing_cards > 0)
		{
			msg += ", " + std::to_string(summary.missing_cards) + " missing";
		}
		this->show_toast(msg, 3.2f);
	}

	void DeckBuilderState::handle_tap(const labrador::Vector2F& pos)
	{
		if (this->inspected_card_id_.has_value())
		{
			this->close_inspector();
			return;
		}
		if (this->stats_modal_open_)
		{
			if (contains(stats_auto_btn, pos))
			{
				this->apply_auto_lands();
			}
			else if (contains(stats_close_btn, pos) || !contains(stats_modal_rect, pos))
			{
				this->stats_modal_open_ = false;
				this->session_->audio.play_sfx(SfxId::ui_back);
			}
			return;
		}
		if (this->rename_open_)
		{
			this->handle_rename_tap(pos);
			return;
		}

		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		// Top slot bar.
		if (contains(top_back_btn, pos) || contains(offset_rect_y(bottom_back_btn, eh), pos))
		{
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->context()->pop();
			return;
		}
		for (std::size_t i = 0; i < this->session_->save.custom_decks.size(); ++i)
		{
			if (contains(slot_button_rect(i), pos))
			{
				this->select_slot(i);
				return;
			}
		}

		// Header actions.
		if (contains(rename_btn, pos))
		{
			this->open_rename_modal();
			return;
		}
		if (contains(use_deck_btn, pos))
		{
			if (this->session_->save.active_deck_slot != static_cast<int>(this->selected_slot_))
			{
				this->try_activate_selected_slot();
			}
			return;
		}
		if (contains(export_code_btn, pos))
		{
			this->export_deck_code();
			return;
		}
		if (contains(import_code_btn, pos))
		{
			this->request_import_deck_code();
			return;
		}

		// Curve panel buttons (STATS / AUTO-LANDS).
		if (contains(stats_open_btn, pos))
		{
			this->stats_modal_open_ = true;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (contains(auto_lands_btn, pos))
		{
			this->apply_auto_lands();
			return;
		}

		// Quick basic land strip.
		for (const LandTileLayout& tile : this->land_tiles_)
		{
			if (!contains(tile.tile_rect, pos))
			{
				continue;
			}
			if (contains(tile.minus_rect, pos))
			{
				this->remove_card(tile.card_id);
				return;
			}
			if (contains(tile.plus_rect, pos))
			{
				this->add_card(tile.card_id);
				return;
			}
			this->open_inspector(tile.card_id);
			return;
		}

		// Mode tabs & filters.
		if (contains(deck_tab_btn, pos))
		{
			this->set_mode(ListMode::deck);
			return;
		}
		if (contains(collection_tab_btn, pos))
		{
			this->set_mode(ListMode::collection);
			return;
		}
		if (contains(color_filter_rect(0), pos))
		{
			this->set_color_filter(std::nullopt);
			return;
		}
		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			if (contains(color_filter_rect(c + 1), pos))
			{
				this->set_color_filter(static_cast<rules::ManaColor>(c));
				return;
			}
		}
		if (contains(type_filter_btn, pos))
		{
			this->cycle_type_filter();
			return;
		}

		// Paged card list rows.
		if (contains(expand_rect_h(list_clip_world, eh), pos))
		{
			const std::size_t start = this->page_ * rows_per_page;
			const std::size_t end = std::min(start + rows_per_page, this->filtered_card_ids_.size());
			for (std::size_t i = start; i < end; ++i)
			{
				const labrador::RectangleF row = list_row_rect(i - start);
				if (!contains(row, pos))
				{
					continue;
				}
				const std::string card_id = this->filtered_card_ids_[i];
				if (contains(row_minus_rect(row), pos))
				{
					this->remove_card(card_id);
					return;
				}
				if (contains(row_plus_rect(row), pos))
				{
					this->add_card(card_id);
					return;
				}
				this->open_inspector(card_id);
				return;
			}
		}

		// Bottom paging bar.
		if (contains(offset_rect_y(bottom_prev_btn, eh), pos))
		{
			this->step_page(-1);
			return;
		}
		if (contains(offset_rect_y(bottom_next_btn, eh), pos))
		{
			this->step_page(1);
			return;
		}
	}

	void DeckBuilderState::update(float dt)
	{
		this->session_->poll_audio(dt);
		this->focus_pulse_ += dt;

		if (this->toast_timer_ > 0.0f)
		{
			this->toast_timer_ = std::max(0.0f, this->toast_timer_ - dt);
		}
		if (const std::optional<std::string> pasted = poll_pasted_text())
		{
			this->apply_imported_deck_code(*pasted);
		}
		if (this->rename_open_)
		{
			this->cursor_timer_ += dt;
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
			if (this->inspected_card_id_.has_value())
			{
				this->close_inspector();
			}
			else if (this->stats_modal_open_)
			{
				this->stats_modal_open_ = false;
				this->session_->audio.play_sfx(SfxId::ui_back);
			}
			else if (this->rename_open_)
			{
				this->close_rename_modal();
			}
			else
			{
				this->session_->stop_rumble();
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->context()->pop();
			}
			return;
		}

		if (this->inspected_card_id_.has_value())
		{
			if (ui.is_pressed(UiNavAction::confirm))
			{
				this->close_inspector();
				return;
			}
			if (ptr.tap_released)
			{
				this->handle_tap(ptr.pos);
			}
			return;
		}

		if (this->stats_modal_open_)
		{
			if (ui.is_pressed(UiNavAction::alt_x))
			{
				this->stats_modal_open_ = false;
				this->session_->audio.play_sfx(SfxId::ui_back);
				return;
			}
			if (ui.is_pressed(UiNavAction::alt_y))
			{
				this->apply_auto_lands();
				return;
			}
			if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right))
			{
				this->stats_modal_focus_ = 1 - this->stats_modal_focus_;
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				return;
			}
			if (ui.is_pressed(UiNavAction::confirm))
			{
				if (this->stats_modal_focus_ == 0)
				{
					this->apply_auto_lands();
				}
				else
				{
					this->stats_modal_open_ = false;
					this->session_->audio.play_sfx(SfxId::ui_back);
				}
				return;
			}
			if (ptr.tap_released)
			{
				this->handle_tap(ptr.pos);
			}
			return;
		}

		if (this->rename_open_)
		{
			const std::size_t key_count = this->rename_keys_.size();
			const std::size_t total_focus = key_count + 2u; // + CANCEL, SAVE
			if (this->rename_focus_ >= total_focus)
			{
				this->rename_focus_ = 0;
			}
			if (ui.is_pressed(UiNavAction::left))
			{
				this->rename_focus_ = (this->rename_focus_ + total_focus - 1) % total_focus;
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.4f);
				return;
			}
			if (ui.is_pressed(UiNavAction::right))
			{
				this->rename_focus_ = (this->rename_focus_ + 1) % total_focus;
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.4f);
				return;
			}
			if (ui.is_pressed(UiNavAction::up))
			{
				if (this->rename_focus_ >= 7) this->rename_focus_ -= 7;
				else this->rename_focus_ = total_focus - 1;
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.4f);
				return;
			}
			if (ui.is_pressed(UiNavAction::down))
			{
				if (this->rename_focus_ + 7 < total_focus) this->rename_focus_ += 7;
				else this->rename_focus_ = total_focus - 1;
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.4f);
				return;
			}
			if (ui.is_pressed(UiNavAction::confirm))
			{
				if (this->rename_focus_ < key_count)
				{
					const labrador::RectangleF r = this->rename_keys_[this->rename_focus_].rect;
					this->handle_rename_tap(labrador::Vector2F(r.x + r.width * 0.5f, r.y + r.height * 0.5f));
				}
				else if (this->rename_focus_ == key_count)
				{
					this->close_rename_modal();
				}
				else
				{
					this->confirm_rename();
				}
				return;
			}
			if (ptr.tap_released)
			{
				this->handle_tap(ptr.pos);
			}
			return;
		}

		// LB / RB cycles deck slots 0..3.
		const std::size_t slot_count = this->session_->save.custom_decks.size();
		if (slot_count > 1)
		{
			if (ui.is_pressed(UiNavAction::tab_prev))
			{
				this->select_slot((this->selected_slot_ + slot_count - 1) % slot_count);
				this->list_focus_ = 0;
				return;
			}
			if (ui.is_pressed(UiNavAction::tab_next))
			{
				this->select_slot((this->selected_slot_ + 1) % slot_count);
				this->list_focus_ = 0;
				return;
			}
		}

		// Back button toggles DECK / COLLECTION tab.
		if (ui.is_pressed(UiNavAction::back))
		{
			this->set_mode(this->mode_ == ListMode::deck ? ListMode::collection : ListMode::deck);
			this->list_focus_ = 0;
			return;
		}

		// X opens Stats modal, Y runs Auto-Lands, Start activates current deck slot.
		if (ui.is_pressed(UiNavAction::alt_x))
		{
			this->stats_modal_focus_ = 1;
			this->stats_modal_open_ = true;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (ui.is_pressed(UiNavAction::alt_y))
		{
			this->apply_auto_lands();
			return;
		}
		if (ui.is_pressed(UiNavAction::start))
		{
			this->try_activate_selected_slot();
			return;
		}

		const std::size_t start = this->page_ * rows_per_page;
		const std::size_t vis_rows = (this->filtered_card_ids_.size() > start)
			? std::min(rows_per_page, this->filtered_card_ids_.size() - start)
			: 0;
		const std::size_t nav_count = vis_rows + 1u; // last item = BACK button
		if (this->list_focus_ >= nav_count)
		{
			this->list_focus_ = 0;
		}

		if (ui.is_pressed(UiNavAction::up))
		{
			if (this->list_focus_ > 0)
			{
				this->list_focus_ -= 1;
			}
			else if (this->page_ > 0)
			{
				this->step_page(-1);
				this->list_focus_ = rows_per_page - 1;
			}
			else
			{
				this->list_focus_ = nav_count - 1;
			}
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.4f);
			return;
		}
		if (ui.is_pressed(UiNavAction::down))
		{
			if (this->list_focus_ + 1 < nav_count)
			{
				this->list_focus_ += 1;
			}
			else if (this->page_ + 1 < this->total_pages())
			{
				this->step_page(1);
				this->list_focus_ = 0;
			}
			else
			{
				this->list_focus_ = 0;
			}
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.4f);
			return;
		}

		if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right))
		{
			const int lr = ui.is_pressed(UiNavAction::right) ? 1 : -1;
			if (this->list_focus_ < vis_rows)
			{
				const std::string card_id = this->filtered_card_ids_[start + this->list_focus_];
				if (lr < 0) this->remove_card(card_id);
				else this->add_card(card_id);
			}
			else
			{
				this->step_page(lr);
			}
			return;
		}

		if (ui.is_pressed(UiNavAction::confirm))
		{
			if (this->list_focus_ < vis_rows)
			{
				const std::string card_id = this->filtered_card_ids_[start + this->list_focus_];
				if (this->mode_ == ListMode::collection)
				{
					this->add_card(card_id);
				}
				else
				{
					this->remove_card(card_id);
				}
			}
			else
			{
				this->session_->stop_rumble();
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->context()->pop();
			}
			return;
		}

		if (ptr.long_pressed)
		{
			this->handle_long_press(ptr.pos);
			return;
		}
		if (ptr.tap_released)
		{
			this->handle_tap(ptr.pos);
		}
	}

	void DeckBuilderState::on_window_size_changed(int, int)
	{
		this->refresh_view();
	}

	void DeckBuilderState::draw_top_slot_bar(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours& pal = this->session_->palette;
		const std::size_t slot_count = this->session_->save.custom_decks.size();
		for (std::size_t i = 0; i < slot_count; ++i)
		{
			const labrador::RectangleF rect = slot_button_rect(i);
			const bool is_selected = (i == this->selected_slot_);
			const bool is_active = (static_cast<int>(i) == this->session_->save.active_deck_slot);
			draw_button(
				list,
				resources,
				this->session_->mono_font,
				rect,
				std::to_string(i + 1),
				pal,
				true,
				is_selected,
				false);
			if (is_active)
			{
				const labrador::RectangleF dot(
					rect.x + rect.width - 9.0f, rect.y + 4.0f, 5.0f, 5.0f);
				list.draw_rect(dot, pal.success);
			}
		}

		draw_button(
			list,
			resources,
			this->session_->mono_font,
			top_back_btn,
			"BACK",
			pal);
	}

	void DeckBuilderState::draw_deck_header(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours& pal = this->session_->palette;
		draw_panel(list, header_panel, pal.border, pal.panel, 1.5f);

		const world::CustomDeck* deck = this->current_deck();
		const std::string name_text = deck != nullptr ? deck->name : "Deck";
		const std::string clipped_name = truncate_text(
			resources, this->session_->mono_font, name_text, 120.0f);
		draw_ui_text(
			list,
			this->session_->mono_font,
			clipped_name,
			labrador::Vector2F(12.0f, 44.0f),
			pal.text);

		draw_button(
			list,
			resources,
			this->session_->small_font,
			rename_btn,
			"RENAME",
			pal);

		const bool is_active =
			(static_cast<int>(this->selected_slot_) == this->session_->save.active_deck_slot);
		if (is_active)
		{
			draw_panel(list, use_deck_btn, pal.success, pal.panel_alt, 1.5f);
			draw_centered_text(
				list, resources, this->session_->small_font,
				use_deck_btn, "ACTIVE", pal.success);
		}
		else
		{
			draw_button(
				list,
				resources,
				this->session_->small_font,
				use_deck_btn,
				"USE DECK",
				pal,
				true,
				false,
				this->validation_.valid);
		}

		draw_button(
			list,
			resources,
			this->session_->small_font,
			export_code_btn,
			"EXPORT CODE",
			pal);
		draw_button(
			list,
			resources,
			this->session_->small_font,
			import_code_btn,
			"IMPORT CODE",
			pal);

		// Live legality line + compact modifier legality chips.
		const labrador::RectangleF status_area(12.0f, 65.0f, 120.0f, 14.0f);
		if (this->validation_.valid)
		{
			const std::string legal_line =
				std::to_string(this->validation_.total_cards) + "/" +
				std::to_string(this->session_->pack.min_deck_size) + " OK";
			draw_ui_text(
				list,
				this->session_->small_font,
				legal_line,
				labrador::Vector2F(status_area.x, status_area.y + 1.0f),
				pal.success);

			const bool p_ok = this->pauper_legality_.legal;
			const bool s_ok = this->singleton_legality_.legal;
			const labrador::RectangleF p_chip(74.0f, 65.0f, 32.0f, 13.0f);
			const labrador::RectangleF s_chip(108.0f, 65.0f, 24.0f, 13.0f);
			draw_panel(list, p_chip, p_ok ? pal.success : pal.border,
				p_ok ? pal.panel_alt : pal.bg, 1.0f);
			draw_centered_text(list, resources, this->session_->small_font,
				p_chip, "PAUP", p_ok ? pal.success : pal.text_muted);
			draw_panel(list, s_chip, s_ok ? pal.success : pal.border,
				s_ok ? pal.panel_alt : pal.bg, 1.0f);
			draw_centered_text(list, resources, this->session_->small_font,
				s_chip, "1X", s_ok ? pal.success : pal.text_muted);
		}
		else
		{
			const std::string err_line = truncate_text(
				resources, this->session_->small_font,
				this->validation_.error, status_area.width);
			draw_ui_text(
				list,
				this->session_->small_font,
				err_line,
				labrador::Vector2F(status_area.x, status_area.y + 1.0f),
				pal.danger);
		}
	}

	void DeckBuilderState::draw_mana_curve(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours& pal = this->session_->palette;
		draw_panel(list, curve_panel, pal.border, pal.panel_alt, 1.5f);

		int max_bucket = 1;
		for (const int count : this->curve_buckets_)
		{
			max_bucket = std::max(max_bucket, count);
		}

		constexpr std::array<const char*, 6> labels = {{ "0", "1", "2", "3", "4", "5+" }};
		constexpr float col_w = 21.0f;
		constexpr float col_gap = 2.0f;
		constexpr float base_x = 12.0f;
		constexpr float bar_bottom = 107.0f;
		constexpr float bar_max_h = 11.0f;

		for (std::size_t i = 0; i < this->curve_buckets_.size(); ++i)
		{
			const float x = base_x + static_cast<float>(i) * (col_w + col_gap);
			const int count = this->curve_buckets_[i];
			const labrador::RectangleF count_box(x, 87.0f, col_w, 9.0f);
			draw_centered_text(
				list,
				resources,
				this->session_->small_font,
				count_box,
				std::to_string(count),
				count > 0 ? pal.text : pal.text_muted);

			list.draw_rect(
				labrador::RectangleF(x + 2.0f, bar_bottom - 1.0f, col_w - 4.0f, 1.0f),
				pal.border);
			if (count > 0)
			{
				const float h = std::max(
					2.0f,
					std::round((static_cast<float>(count) / static_cast<float>(max_bucket)) * bar_max_h));
				list.draw_rect(
					labrador::RectangleF(x + 3.0f, bar_bottom - h, col_w - 6.0f, h),
					pal.accent);
			}

			const labrador::RectangleF lbl_box(x, 108.0f, col_w, 9.0f);
			draw_centered_text(
				list, resources, this->session_->small_font,
				lbl_box, labels[i], pal.text_muted);
		}

		draw_button(list, resources, this->session_->small_font,
			stats_open_btn, "STATS", pal);
		draw_button(list, resources, this->session_->small_font,
			auto_lands_btn, "AUTO-L", pal, true, false, true);
	}

	void DeckBuilderState::draw_land_strip(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours& pal = this->session_->palette;
		for (const LandTileLayout& tile : this->land_tiles_)
		{
			const rules::CardDef* card =
				world::find_card(this->session_->pack, tile.card_id);
			if (card == nullptr)
			{
				continue;
			}
			const int count = this->count_in_deck(tile.card_id);
			const labrador::Colour accent = card_accent_colour(*card, pal);
			draw_panel(list, tile.tile_rect, pal.border, pal.panel, 1.5f);

			draw_button(
				list, resources, this->session_->small_font,
				tile.minus_rect, "-", pal, count > 0);
			draw_button(
				list, resources, this->session_->small_font,
				tile.plus_rect, "+", pal, count < max_basic_land_copies);

			const float cx = tile.tile_rect.x + tile.tile_rect.width * 0.5f;
			const std::string sym = card->produces.has_value()
				? std::string(1, rules::to_char(*card->produces))
				: "L";
			draw_mana_pip(
				list, resources, this->session_->small_font,
				labrador::Vector2F(cx, tile.tile_rect.y + 8.5f),
				accent, sym, 4.5f);
			draw_centered_text(
				list,
				resources,
				this->session_->small_font,
				labrador::RectangleF(cx - 10.0f, tile.tile_rect.y + 15.0f, 20.0f, 12.0f),
				std::to_string(count),
				count > 0 ? pal.text : pal.text_muted);
		}
	}

	void DeckBuilderState::draw_filter_bar(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours& pal = this->session_->palette;
		const std::string deck_label = "DECK (" + std::to_string(this->total_count_) + ")";
		draw_button(
			list, resources, this->session_->small_font,
			deck_tab_btn, deck_label, pal,
			true, this->mode_ == ListMode::deck);
		draw_button(
			list, resources, this->session_->small_font,
			collection_tab_btn, "COLLECTION", pal,
			true, this->mode_ == ListMode::collection);

		draw_button(
			list, resources, this->session_->small_font,
			color_filter_rect(0), "ALL", pal,
			true, !this->color_filter_.has_value());

		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			const auto mana_color = static_cast<rules::ManaColor>(c);
			const labrador::RectangleF rect = color_filter_rect(c + 1);
			const bool selected = this->color_filter_.has_value() &&
				(*this->color_filter_ == mana_color);
			const labrador::Colour swatch = pal.mana_colors[c];
			draw_panel(
				list,
				rect,
				selected ? pal.accent : pal.border,
				selected ? swatch : pal.panel,
				selected ? 2.0f : 1.0f);
			draw_centered_text(
				list,
				resources,
				this->session_->small_font,
				rect,
				std::string(1, rules::to_char(mana_color)),
				selected ? contrasting_ink(swatch) : swatch);
		}

		draw_button(
			list,
			resources,
			this->session_->small_font,
			type_filter_btn,
			type_filter_label(
				this->type_filter_ == TypeFilter::all,
				this->type_filter_ == TypeFilter::creature,
				this->type_filter_ == TypeFilter::spell),
			pal,
			true,
			this->type_filter_ != TypeFilter::all);
	}

	void DeckBuilderState::draw_card_list(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours& pal = this->session_->palette;
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const labrador::RectangleF panel_rect = expand_rect_h(list_panel, eh);
		const labrador::RectangleF clip_world = expand_rect_h(list_clip_world, eh);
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
			const std::string empty_msg = this->mode_ == ListMode::deck
				? "No matching cards in deck"
				: "No matching cards owned";
			draw_centered_text(
				list, resources, this->session_->small_font,
				clip_world, empty_msg, pal.text_muted);
		}
		else
		{
			const std::size_t start = this->page_ * rows_per_page;
			const std::size_t end = std::min(start + rows_per_page, this->filtered_card_ids_.size());
			const int max_copies = std::max(1, this->session_->pack.max_copies_per_card);

			for (std::size_t i = start; i < end; ++i)
			{
				const std::string& card_id = this->filtered_card_ids_[i];
				const rules::CardDef* card = world::find_card(this->session_->pack, card_id);
				if (card == nullptr)
				{
					continue;
				}
				const labrador::RectangleF row = list_row_rect(i - start);
				draw_panel(list, row, pal.border, pal.panel, 1.0f);

				// Left color + rarity pip bar.
				const labrador::Colour accent = card_accent_colour(*card, pal);
				list.draw_rect(
					labrador::RectangleF(row.x + 2.0f, row.y + 2.0f, 5.0f, 24.0f),
					accent);
				list.draw_rect(
					labrador::RectangleF(row.x + 2.0f, row.y + 26.0f, 5.0f, 11.0f),
					rarity_colour(card->rarity, pal));

				// Name + compact type/P/T + mana pips.
				const std::string name_text = truncate_text(
					resources, this->session_->mono_font, card->name, 160.0f);
				draw_ui_text(
					list,
					this->session_->mono_font,
					name_text,
					labrador::Vector2F(std::floor(row.x + 11.0f), std::floor(row.y + 4.0f)),
					pal.text);

				draw_ui_text(
					list,
					this->session_->small_font,
					compact_card_meta(*card),
					labrador::Vector2F(std::floor(row.x + 11.0f), std::floor(row.y + 23.0f)),
					pal.text_muted);

				if (card->type != rules::CardType::land)
				{
					draw_mana_cost(
						list, resources, this->session_->small_font,
						row.x + 171.0f, row.y + 28.0f,
						card->cost, pal, 4.0f);
				}
				else
				{
					const std::vector<rules::ManaColor> colors = rules::card_mana_colors(*card);
					float px = row.x + 166.0f;
					for (auto it = colors.rbegin(); it != colors.rend(); ++it)
					{
						draw_mana_pip(
							list, resources, this->session_->small_font,
							labrador::Vector2F(px, row.y + 28.0f),
							pal.mana_colors[rules::color_index(*it)],
							std::string(1, rules::to_char(*it)),
							4.0f);
						px -= 9.5f;
					}
				}

				const int in_deck = this->count_in_deck(card_id);
				const bool is_land = world::is_unlimited_land(*card);
				const int owned = world::owned_card_count(
					this->session_->save, this->session_->pack, card_id);
				const bool can_add = is_land
					? (in_deck < max_basic_land_copies)
					: (in_deck < std::min(owned, max_copies));

				const std::string count_label = is_land
					? (std::to_string(in_deck) + "/INF")
					: (std::to_string(in_deck) + "/" + std::to_string(owned));

				draw_button(
					list, resources, this->session_->mono_font,
					row_minus_rect(row), "-", pal, in_deck > 0);
				draw_centered_text(
					list, resources, this->session_->small_font,
					row_count_rect(row), count_label,
					in_deck > 0 ? pal.accent : pal.text_muted);
				draw_button(
					list, resources, this->session_->mono_font,
					row_plus_rect(row), "+", pal, can_add);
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

	void DeckBuilderState::draw_bottom_bar(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours& pal = this->session_->palette;
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const std::size_t pages = this->total_pages();
		const labrador::RectangleF page_box = offset_rect_y(bottom_page_box, eh);
		draw_button(
			list, resources, this->session_->small_font,
			offset_rect_y(bottom_prev_btn, eh), "< PREV", pal, this->page_ > 0);
		draw_panel(list, page_box, pal.border, pal.panel_alt, 1.5f);
		draw_centered_text(
			list,
			resources,
			this->session_->mono_font,
			page_box,
			std::to_string(this->page_ + 1) + "/" + std::to_string(pages),
			pal.accent);
		draw_button(
			list, resources, this->session_->small_font,
			offset_rect_y(bottom_next_btn, eh), "NEXT >", pal, this->page_ + 1 < pages);
		draw_button(
			list, resources, this->session_->mono_font,
			offset_rect_y(bottom_back_btn, eh), "BACK", pal, true, true);
	}

	void DeckBuilderState::draw_rename_modal(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours& pal = this->session_->palette;
		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
			labrador::Colour::black.premultiplied(0.76f));

		draw_panel(list, rename_modal_rect, pal.accent, pal.panel, 2.0f);
		draw_centered_text(
			list, resources, this->session_->mono_font,
			labrador::RectangleF(16.0f, 40.0f, 256.0f, 20.0f),
			"RENAME DECK", pal.accent);

		// Name preview box with blinking cursor.
		draw_panel(list, rename_preview_rect, pal.border, pal.bg, 1.5f);
		const bool show_cursor = (static_cast<int>(this->cursor_timer_ * 2.0f) % 2) == 0;
		const std::string preview = this->rename_draft_ + (show_cursor ? "_" : "");
		draw_ui_text(
			list,
			this->session_->mono_font,
			preview,
			labrador::Vector2F(24.0f, 72.0f),
			pal.text);
		const std::string len_label =
			std::to_string(this->rename_draft_.size()) + "/" +
			std::to_string(max_deck_name_chars);
		draw_centered_text(
			list, resources, this->session_->small_font,
			labrador::RectangleF(228.0f, 70.0f, 40.0f, 20.0f),
			len_label, pal.text_muted);

		// Preset name pills.
		for (std::size_t i = 0; i < name_presets.size(); ++i)
		{
			const bool matches = (this->rename_draft_ == name_presets[i]);
			draw_button(
				list, resources, this->session_->small_font,
				preset_pill_rect(i), name_presets[i], pal, true, matches);
		}

		// Retro key grid.
		for (const RenameKey& key : this->rename_keys_)
		{
			const bool is_util = (key.token == "CLR" || key.token == "DEL");
			draw_button(
				list,
				resources,
				this->session_->mono_font,
				key.rect,
				key.label,
				pal,
				true,
				false,
				false);
			if (is_util)
			{
				list.draw_rect(
					labrador::RectangleF(key.rect.x + 3.0f, key.rect.y + key.rect.height - 4.0f,
						key.rect.width - 6.0f, 2.0f),
					key.token == "CLR" ? pal.danger : pal.accent);
			}
		}

		draw_button(
			list, resources, this->session_->mono_font,
			rename_cancel_btn, "CANCEL", pal);
		const bool can_save = !trim_copy(this->rename_draft_).empty();
		draw_button(
			list, resources, this->session_->mono_font,
			rename_save_btn, "SAVE", pal, true, false, can_save);
	}

	void DeckBuilderState::draw_stats_modal(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours& pal = this->session_->palette;
		const labrador::FontHandle mono = this->session_->mono_font;
		const labrador::FontHandle small = this->session_->small_font;

		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
			labrador::Colour::black.premultiplied(0.76f));
		draw_panel(list, stats_modal_rect, pal.accent, pal.panel, 2.0f);
		draw_centered_text(list, resources, mono,
			labrador::RectangleF(stats_modal_rect.x, stats_modal_rect.y + 8.0f, stats_modal_rect.width, 20.0f),
			"DECK STATS & CURVE", pal.accent);

		// Card type breakdown row
		const labrador::RectangleF type_box(24.0f, 88.0f, 240.0f, 30.0f);
		draw_panel(list, type_box, pal.border, pal.panel_alt, 1.0f);
		const std::string type_line =
			"TOT:" + std::to_string(this->deck_stats_.total_cards) +
			"  LND:" + std::to_string(this->deck_stats_.lands) +
			"  CRT:" + std::to_string(this->deck_stats_.creatures) +
			"  SPL:" + std::to_string(this->deck_stats_.spells) +
			"  SUP:" + std::to_string(this->deck_stats_.supports);
		draw_centered_text(list, resources, small, type_box, type_line, pal.text);

		// Mana curve bar chart (0..6+)
		const labrador::RectangleF curve_box(24.0f, 124.0f, 240.0f, 114.0f);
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
		const std::string avg_str = "AVG MV: " + std::to_string(avg_tenths / 10) + "." + std::to_string(avg_tenths % 10);
		draw_ui_text(list, small, "MANA CURVE",
			labrador::Vector2F(32.0f, 130.0f), pal.text_muted);
		draw_ui_text(list, small, avg_str,
			labrador::Vector2F(186.0f, 130.0f), pal.accent);

		constexpr std::array<const char*, 7> mv_labels = {{ "0", "1", "2", "3", "4", "5", "6+" }};
		const float bar_base = 216.0f;
		const float bar_max_h = 54.0f;
		for (std::size_t i = 0; i < this->deck_stats_.mana_curve.size(); ++i)
		{
			const int c = this->deck_stats_.mana_curve[i];
			const float bx = 34.0f + static_cast<float>(i) * 32.0f;
			draw_centered_text(list, resources, small,
				labrador::RectangleF(bx, 146.0f, 24.0f, 14.0f),
				std::to_string(c), c > 0 ? pal.text : pal.text_muted);
			list.draw_rect(labrador::RectangleF(bx + 1.0f, bar_base, 22.0f, 1.0f), pal.border);
			if (c > 0)
			{
				const float h = std::max(3.0f, std::round((static_cast<float>(c) / static_cast<float>(max_bucket)) * bar_max_h));
				list.draw_rect(labrador::RectangleF(bx + 3.0f, bar_base - h, 18.0f, h), pal.accent);
			}
			draw_centered_text(list, resources, small,
				labrador::RectangleF(bx, 218.0f, 24.0f, 14.0f),
				mv_labels[i], pal.text_muted);
		}

		// Color pip breakdown bars
		const labrador::RectangleF pip_box(24.0f, 244.0f, 240.0f, 124.0f);
		draw_panel(list, pip_box, pal.border, pal.panel_alt, 1.0f);
		draw_ui_text(list, small, "COLOR PIP BREAKDOWN",
			labrador::Vector2F(32.0f, 250.0f), pal.text_muted);
		int max_pip = 1;
		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			max_pip = std::max(max_pip, this->deck_stats_.color_pips[c]);
		}
		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			const auto mc = static_cast<rules::ManaColor>(c);
			const int pips = this->deck_stats_.color_pips[c];
			const float py = 268.0f + static_cast<float>(c) * 19.0f;
			draw_mana_pip(list, resources, small,
				labrador::Vector2F(40.0f, py + 7.0f),
				pal.mana_colors[c], std::string(1, rules::to_char(mc)), 6.0f);
			const labrador::RectangleF track(54.0f, py + 2.0f, 162.0f, 10.0f);
			draw_panel(list, track, pal.border, pal.bg, 1.0f);
			if (pips > 0)
			{
				const float fw = std::max(3.0f, std::round((static_cast<float>(pips) / static_cast<float>(max_pip)) * (track.width - 4.0f)));
				list.draw_rect(labrador::RectangleF(track.x + 2.0f, track.y + 2.0f, fw, track.height - 4.0f),
					pal.mana_colors[c]);
			}
			draw_ui_text(list, small, std::to_string(pips),
				labrador::Vector2F(224.0f, py + 1.0f), pips > 0 ? pal.text : pal.text_muted);
		}

		// Modifier legality chips
		const bool p_ok = this->validation_.valid && this->pauper_legality_.legal;
		const bool s_ok = this->validation_.valid && this->singleton_legality_.legal;
		const labrador::RectangleF pauper_chip(24.0f, 376.0f, 116.0f, 20.0f);
		const labrador::RectangleF singleton_chip(148.0f, 376.0f, 116.0f, 20.0f);
		draw_panel(list, pauper_chip, p_ok ? pal.success : pal.border,
			p_ok ? pal.panel_alt : pal.bg, 1.0f);
		draw_centered_text(list, resources, small, pauper_chip,
			p_ok ? "PAUPER OK" : "PAUPER: NO",
			p_ok ? pal.success : pal.text_muted);
		draw_panel(list, singleton_chip, s_ok ? pal.success : pal.border,
			s_ok ? pal.panel_alt : pal.bg, 1.0f);
		draw_centered_text(list, resources, small, singleton_chip,
			s_ok ? "SINGLETON OK" : "SINGLETON: NO",
			s_ok ? pal.success : pal.text_muted);

		draw_button(list, resources, mono, stats_auto_btn, "AUTO-LANDS", pal, true, false, true);
		draw_button(list, resources, mono, stats_close_btn, "CLOSE", pal);
	}

	void DeckBuilderState::draw_toast(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		if (this->toast_timer_ <= 0.0f || this->toast_text_.empty())
		{
			return;
		}
		const PaletteColours& pal = this->session_->palette;
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const float y = this->rename_open_ ? 393.0f : (422.0f + eh);
		const labrador::RectangleF rect(18.0f, y, 252.0f, 20.0f);
		draw_panel(list, rect, pal.accent, pal.bg, 1.5f);
		const std::string msg = truncate_text(
			resources, this->session_->small_font, this->toast_text_, rect.width - 12.0f);
		draw_centered_text(list, resources, this->session_->small_font, rect, msg, pal.accent);
	}

	void DeckBuilderState::draw(labrador::Renderer& renderer) const
	{
		renderer.set_view_count(1);
		labrador::DrawList list = renderer.view(0);
		if (!list.valid() || this->session_ == nullptr)
		{
			return;
		}
		const labrador::RenderResources& resources = *this->session_->app->render_resources();

		list.set_viewport(this->viewport_);
		list.set_camera(this->camera_);
		list.set_filter(labrador::TextureFilter::point);

		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
			this->session_->palette.bg);

		this->draw_top_slot_bar(list, resources);
		this->draw_deck_header(list, resources);
		this->draw_mana_curve(list, resources);
		this->draw_land_strip(list, resources);
		this->draw_filter_bar(list, resources);
		this->draw_card_list(list, resources);
		this->draw_bottom_bar(list, resources);

		if (this->rename_open_)
		{
			this->draw_rename_modal(list, resources);
			if (this->session_->last_ui_input().show_focus_ring())
			{
				const std::size_t key_count = this->rename_keys_.size();
				labrador::RectangleF target = rename_save_btn;
				if (this->rename_focus_ < key_count)
				{
					target = this->rename_keys_[this->rename_focus_].rect;
				}
				else if (this->rename_focus_ == key_count)
				{
					target = rename_cancel_btn;
				}
				draw_focus_ring(list, target, this->session_->palette, this->focus_pulse_);
			}
		}
		if (this->stats_modal_open_)
		{
			this->draw_stats_modal(list, resources);
			if (this->session_->last_ui_input().show_focus_ring())
			{
				draw_focus_ring(
					list,
					this->stats_modal_focus_ == 0 ? stats_auto_btn : stats_close_btn,
					this->session_->palette,
					this->focus_pulse_);
			}
		}
		if (!this->rename_open_ && !this->stats_modal_open_ &&
			!this->inspected_card_id_.has_value() &&
			this->session_->last_ui_input().show_focus_ring())
		{
			const float eh = std::max(0.0f, this->view_height_ - logical_height);
			const std::size_t start = this->page_ * rows_per_page;
			const std::size_t vis_rows = (this->filtered_card_ids_.size() > start)
				? std::min(rows_per_page, this->filtered_card_ids_.size() - start)
				: 0;
			const labrador::RectangleF target = (this->list_focus_ < vis_rows)
				? list_row_rect(this->list_focus_)
				: offset_rect_y(bottom_back_btn, eh);
			draw_focus_ring(list, target, this->session_->palette, this->focus_pulse_);
		}
		if (this->inspected_card_id_.has_value())
		{
			if (const rules::CardDef* card =
				world::find_card(this->session_->pack, *this->inspected_card_id_))
			{
				draw_card_inspector_overlay(
					list,
					resources,
					this->session_->title_font,
					this->session_->mono_font,
					this->session_->small_font,
					*card,
					nullptr,
					this->inspected_wrapped_rules_,
					this->inspected_wrapped_flavor_,
					this->session_->palette,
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
}
