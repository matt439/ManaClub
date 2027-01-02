#include "game/card_filter_sheet.h"
#include "rules/compact_sort.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace manaclub::game
{
	namespace
	{
		constexpr std::size_t kw_cols = 5;
		constexpr float kw_chip_w = 49.0f;
		constexpr float kw_chip_h = 26.0f;
		constexpr float kw_gap_x = 3.0f;
		constexpr float kw_gap_y = 4.0f;
		constexpr std::size_t kw_visible_rows_with_own = 4;
		constexpr std::size_t kw_visible_rows_no_own = 5;
		constexpr std::size_t invalid_entry_index = std::numeric_limits<std::size_t>::max();

		const labrador::RectangleF filter_sheet_rect(8.0f, 18.0f, 272.0f, 476.0f);
		const labrador::RectangleF filter_sheet_reset_btn(16.0f, 442.0f, 124.0f, 42.0f);
		const labrador::RectangleF filter_sheet_done_btn(148.0f, 442.0f, 124.0f, 42.0f);

		struct KeywordLabelEntry
		{
			rules::Keyword keyword;
			const char* label;
		};

		constexpr std::array<KeywordLabelEntry, 17> k_keyword_labels = {{
			{ rules::Keyword::flying, "FLY" },
			{ rules::Keyword::haste, "HST" },
			{ rules::Keyword::first_strike, "1ST" },
			{ rules::Keyword::vigilance, "VIG" },
			{ rules::Keyword::deathtouch, "DTH" },
			{ rules::Keyword::trample, "TRM" },
			{ rules::Keyword::lifelink, "LFK" },
			{ rules::Keyword::reach, "RCH" },
			{ rules::Keyword::menace, "MEN" },
			{ rules::Keyword::hexproof, "HEX" },
			{ rules::Keyword::indestructible, "IND" },
			{ rules::Keyword::defender, "DEF" },
			{ rules::Keyword::flash, "FLS" },
			{ rules::Keyword::double_strike, "2ST" },
			{ rules::Keyword::prowess, "PRW" },
			{ rules::Keyword::cant_attack, "!ATK" },
			{ rules::Keyword::cant_block, "!BLK" },
		}};

		int count_bits_u32(std::uint32_t value) noexcept
		{
			int count = 0;
			while (value != 0u)
			{
				value &= (value - 1u);
				++count;
			}
			return count;
		}

		std::size_t card_colored_pip_kinds(const rules::CardDef& card) noexcept
		{
			if (card.type == rules::CardType::land)
			{
				return rules::card_mana_colors(card).size();
			}
			std::size_t count = 0;
			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				if (card.cost.colored[c] > 0)
				{
					++count;
				}
			}
			if (count == 0 && card.color.has_value())
			{
				return 1;
			}
			return count;
		}

		std::uint8_t compute_card_color_mask(const rules::CardDef& card) noexcept
		{
			std::uint8_t mask = 0u;
			const bool is_land = (card.type == rules::CardType::land);
			if (is_land)
			{
				for (const rules::ManaColor mc : rules::card_mana_colors(card))
				{
					mask |= static_cast<std::uint8_t>(1u << rules::color_index(mc));
				}
			}
			else
			{
				bool has_cost_color = false;
				for (std::size_t c = 0; c < rules::mana_color_count; ++c)
				{
					if (card.cost.colored[c] > 0)
					{
						mask |= static_cast<std::uint8_t>(1u << c);
						has_cost_color = true;
					}
				}
				if (!has_cost_color && card.color.has_value())
				{
					mask |= static_cast<std::uint8_t>(1u << rules::color_index(*card.color));
				}
			}

			const std::size_t pip_kinds = card_colored_pip_kinds(card);
			if (pip_kinds == 0u)
			{
				mask |= static_cast<std::uint8_t>(CardColorFilterBit::colorless);
			}
			else if (pip_kinds >= 2u)
			{
				mask |= static_cast<std::uint8_t>(CardColorFilterBit::multicolor);
			}
			return mask;
		}

		void append_ascii_lower(std::string& dst, std::string_view src)
		{
			dst.reserve(dst.size() + src.size());
			for (char ch : src)
			{
				if (ch >= 'A' && ch <= 'Z')
				{
					ch = static_cast<char>(ch - 'A' + 'a');
				}
				dst.push_back(ch);
			}
		}

		std::string to_ascii_lower(std::string_view src)
		{
			std::string out;
			append_ascii_lower(out, src);
			return out;
		}

		std::vector<rules::Keyword> keywords_from_mask(std::uint32_t present)
		{
			std::vector<rules::Keyword> out;
			for (const KeywordLabelEntry& entry : k_keyword_labels)
			{
				if ((present & rules::KeywordFlags::mask(entry.keyword)) != 0u)
				{
					out.push_back(entry.keyword);
				}
			}
			return out;
		}

		bool passes_ownership(
			const world::PackData& pack,
			const world::CampaignSave& save,
			const rules::CardDef& card,
			bool is_unlimited,
			OwnershipFilter ownership,
			bool include_unlimited_in_ownership) noexcept
		{
			if (ownership == OwnershipFilter::all)
			{
				return true;
			}
			if (is_unlimited)
			{
				if (!include_unlimited_in_ownership)
				{
					return false;
				}
				return ownership == OwnershipFilter::owned;
			}
			const int owned = world::owned_card_count(save, pack, card.id);
			return (ownership == OwnershipFilter::owned) ? (owned > 0) : (owned == 0);
		}
	}

	void CardFilterState::reset(OwnershipFilter default_ownership) noexcept
	{
		this->color_mask = 0;
		this->mv_mask = 0;
		this->rarity_mask = 0;
		this->type_mask = 0;
		this->ownership = default_ownership;
		this->keyword_mask = 0;
	}

	int CardFilterState::active_count(
		OwnershipFilter default_ownership,
		bool count_ownership) const noexcept
	{
		int count = count_bits_u32(this->color_mask)
			+ count_bits_u32(this->mv_mask)
			+ count_bits_u32(this->rarity_mask)
			+ count_bits_u32(this->type_mask)
			+ count_bits_u32(this->keyword_mask);
		if (count_ownership && this->ownership != default_ownership)
		{
			++count;
		}
		return count;
	}

	bool CardFilterState::has_mv(int bucket) const noexcept
	{
		if (bucket < 0 || bucket > 6)
		{
			return false;
		}
		return (this->mv_mask & static_cast<std::uint8_t>(1u << bucket)) != 0u;
	}

	void CardFilterState::toggle_mv(int bucket) noexcept
	{
		if (bucket < 0 || bucket > 6)
		{
			return;
		}
		this->mv_mask ^= static_cast<std::uint8_t>(1u << bucket);
	}

	bool card_is_colorless(const rules::CardDef& card) noexcept
	{
		return card_colored_pip_kinds(card) == 0;
	}

	bool card_is_multicolor(const rules::CardDef& card) noexcept
	{
		return card_colored_pip_kinds(card) >= 2;
	}

	bool card_matches_color_mask(
		const rules::CardDef& card,
		std::uint8_t color_mask) noexcept
	{
		if (color_mask == 0u)
		{
			return true;
		}

		const bool is_land = (card.type == rules::CardType::land);
		bool has_any_cost_color = false;
		if (!is_land)
		{
			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				if (card.cost.colored[c] > 0)
				{
					has_any_cost_color = true;
					break;
				}
			}
		}

		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			const std::uint8_t bit = static_cast<std::uint8_t>(1u << c);
			if ((color_mask & bit) == 0u)
			{
				continue;
			}
			const auto mc = static_cast<rules::ManaColor>(c);
			if (is_land)
			{
				if (rules::card_produces_color(card, mc))
				{
					return true;
				}
			}
			else if (card.cost.colored[c] > 0 ||
				(!has_any_cost_color && card.color.has_value() && *card.color == mc))
			{
				return true;
			}
		}

		if ((color_mask & static_cast<std::uint8_t>(CardColorFilterBit::colorless)) != 0u &&
			card_is_colorless(card))
		{
			return true;
		}
		if ((color_mask & static_cast<std::uint8_t>(CardColorFilterBit::multicolor)) != 0u &&
			card_is_multicolor(card))
		{
			return true;
		}
		return false;
	}

	std::uint8_t card_type_filter_bit(rules::CardType type) noexcept
	{
		switch (type)
		{
		case rules::CardType::creature: return static_cast<std::uint8_t>(CardTypeFilterBit::creature);
		case rules::CardType::instant: return static_cast<std::uint8_t>(CardTypeFilterBit::instant);
		case rules::CardType::sorcery: return static_cast<std::uint8_t>(CardTypeFilterBit::sorcery);
		case rules::CardType::artifact: return static_cast<std::uint8_t>(CardTypeFilterBit::artifact);
		case rules::CardType::enchantment: return static_cast<std::uint8_t>(CardTypeFilterBit::enchantment);
		case rules::CardType::land: return static_cast<std::uint8_t>(CardTypeFilterBit::land);
		}
		return 0u;
	}

	std::uint32_t card_effective_keyword_bits(const rules::CardDef& card) noexcept
	{
		std::uint32_t bits = card.keywords.bits | card.grants_keywords.bits;
		for (const rules::StaticBuffDef& buff : card.static_buffs)
		{
			bits |= buff.keywords.bits;
		}
		return bits;
	}

	bool card_matches_facets(
		const rules::CardDef& card,
		const CardFilterState& filter) noexcept
	{
		if (!card_matches_color_mask(card, filter.color_mask))
		{
			return false;
		}
		if (filter.mv_mask != 0u)
		{
			if (card.type == rules::CardType::land)
			{
				return false;
			}
			const int bucket = std::clamp(card.cost.total(), 0, 6);
			if (!filter.has_mv(bucket))
			{
				return false;
			}
		}
		if (filter.rarity_mask != 0u)
		{
			const std::uint8_t rbit = static_cast<std::uint8_t>(
				1u << static_cast<std::uint8_t>(card.rarity));
			if ((filter.rarity_mask & rbit) == 0u)
			{
				return false;
			}
		}
		if (filter.type_mask != 0u)
		{
			if ((filter.type_mask & card_type_filter_bit(card.type)) == 0u)
			{
				return false;
			}
		}
		if (filter.keyword_mask != 0u)
		{
			if ((card_effective_keyword_bits(card) & filter.keyword_mask) == 0u)
			{
				return false;
			}
		}
		return true;
	}

	std::vector<rules::Keyword> collect_pack_keywords(const world::PackData& pack)
	{
		std::uint32_t present = 0u;
		for (const rules::CardDef& card : pack.cards)
		{
			if (card.is_token)
			{
				continue;
			}
			present |= card_effective_keyword_bits(card);
		}
		return keywords_from_mask(present);
	}

	const char* short_keyword_label(rules::Keyword keyword) noexcept
	{
		for (const KeywordLabelEntry& entry : k_keyword_labels)
		{
			if (entry.keyword == keyword)
			{
				return entry.label;
			}
		}
		return "KW";
	}

	// Canonical color sort bucket: W=0, U=1, B=2, R=3, G=4, Multi=5, Colorless=6.
	int card_primary_color_index(const rules::CardDef& card) noexcept
	{
		if (card.type == rules::CardType::land)
		{
			const auto colors = rules::card_mana_colors(card);
			if (colors.empty()) return 6;
			if (colors.size() >= 2) return 5;
			return static_cast<int>(rules::color_index(colors.front()));
		}
		std::size_t color_count = 0;
		int first_color = 6;
		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			if (card.cost.colored[c] > 0)
			{
				if (color_count == 0)
				{
					first_color = static_cast<int>(c);
				}
				++color_count;
			}
		}
		if (color_count >= 2) return 5;
		if (color_count == 1) return first_color;
		if (card.color.has_value())
		{
			return static_cast<int>(rules::color_index(*card.color));
		}
		return 6;
	}

	int card_rarity_sort_rank(rules::CardRarity rarity) noexcept
	{
		switch (rarity)
		{
		case rules::CardRarity::rare: return 0;
		case rules::CardRarity::uncommon: return 1;
		case rules::CardRarity::common: return 2;
		}
		return 2;
	}

	std::string compact_card_meta_text(const rules::CardDef& card)
	{
		switch (card.type)
		{
		case rules::CardType::land:
		{
			const auto colors = rules::card_mana_colors(card);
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

	void CardSearchIndex::clear() noexcept
	{
		this->entries_.clear();
		this->entry_by_card_index_.clear();
		this->sorted_order_.clear();
		this->pack_keywords_.clear();
		this->pack_ptr_ = nullptr;
		this->pack_card_count_ = 0;
		this->generation_ = 0;
		this->built_ = false;
	}

	bool CardSearchIndex::is_compatible(const world::PackData& pack) const noexcept
	{
		return this->built_ &&
			this->pack_ptr_ == &pack &&
			this->pack_card_count_ == pack.cards.size();
	}

	void CardSearchIndex::rebuild(const world::PackData& pack, std::uint64_t generation)
	{
		this->entries_.clear();
		this->entry_by_card_index_.assign(pack.cards.size(), invalid_entry_index);
		this->sorted_order_.clear();
		this->pack_keywords_.clear();
		this->entries_.reserve(pack.cards.size());
		this->sorted_order_.reserve(pack.cards.size());

		std::uint32_t present_keywords = 0u;
		for (std::size_t i = 0; i < pack.cards.size(); ++i)
		{
			const rules::CardDef& card = pack.cards[i];
			if (card.is_token)
			{
				continue;
			}
			CardSearchEntry entry;
			entry.card_index = i;
			entry.color_mask = compute_card_color_mask(card);
			entry.type_bit = card_type_filter_bit(card.type);
			entry.is_land = (card.type == rules::CardType::land);
			entry.is_unlimited_land = world::is_unlimited_land(card);
			entry.mana_value = card.cost.total();
			entry.mv_bucket = static_cast<std::uint8_t>(std::clamp(entry.mana_value, 0, 6));
			entry.rarity_bit = static_cast<std::uint8_t>(1u << static_cast<std::uint8_t>(card.rarity));
			entry.rarity_rank = static_cast<std::uint8_t>(card_rarity_sort_rank(card.rarity));
			entry.primary_color = static_cast<std::uint8_t>(card_primary_color_index(card));
			entry.keyword_bits = card_effective_keyword_bits(card);
			entry.name_lower = to_ascii_lower(card.name);
			for (std::size_t s = 0; s < card.subtypes.size(); ++s)
			{
				if (s > 0u)
				{
					entry.subtype_lower.push_back(' ');
				}
				append_ascii_lower(entry.subtype_lower, card.subtypes[s]);
			}
			entry.id_lower = to_ascii_lower(card.id);

			present_keywords |= entry.keyword_bits;

			const std::size_t entry_idx = this->entries_.size();
			this->entry_by_card_index_[i] = entry_idx;
			this->sorted_order_.push_back(entry_idx);
			this->entries_.push_back(std::move(entry));
		}

		rules::compact_sort(
			this->sorted_order_.begin(),
			this->sorted_order_.end(),
			[this, &pack](std::size_t lhs_idx, std::size_t rhs_idx)
			{
				const CardSearchEntry& a = this->entries_[lhs_idx];
				const CardSearchEntry& b = this->entries_[rhs_idx];
				if (a.is_land != b.is_land)
				{
					return !a.is_land;
				}
				if (!a.is_land && a.mana_value != b.mana_value)
				{
					return a.mana_value < b.mana_value;
				}
				if (a.primary_color != b.primary_color)
				{
					return a.primary_color < b.primary_color;
				}
				return pack.cards[a.card_index].name < pack.cards[b.card_index].name;
			});

		this->pack_keywords_ = keywords_from_mask(present_keywords);
		this->pack_ptr_ = &pack;
		this->pack_card_count_ = pack.cards.size();
		this->generation_ = generation;
		this->built_ = true;
	}

	void CardSearchIndex::ensure_fresh(const world::PackData& pack, std::uint64_t generation)
	{
		if (!this->is_compatible(pack) || this->generation_ != generation)
		{
			this->rebuild(pack, generation);
		}
	}

	const CardSearchEntry* CardSearchIndex::find_by_card_index(std::size_t card_index) const noexcept
	{
		if (card_index >= this->entry_by_card_index_.size())
		{
			return nullptr;
		}
		const std::size_t entry_idx = this->entry_by_card_index_[card_index];
		if (entry_idx >= this->entries_.size())
		{
			return nullptr;
		}
		return &this->entries_[entry_idx];
	}

	bool CardSearchIndex::matches_facets(
		const CardSearchEntry& entry,
		const CardFilterState& filter) const noexcept
	{
		if (filter.color_mask != 0u && (entry.color_mask & filter.color_mask) == 0u)
		{
			return false;
		}
		if (filter.mv_mask != 0u)
		{
			if (entry.is_land || !filter.has_mv(static_cast<int>(entry.mv_bucket)))
			{
				return false;
			}
		}
		if (filter.rarity_mask != 0u && (filter.rarity_mask & entry.rarity_bit) == 0u)
		{
			return false;
		}
		if (filter.type_mask != 0u && (filter.type_mask & entry.type_bit) == 0u)
		{
			return false;
		}
		if (filter.keyword_mask != 0u && (entry.keyword_bits & filter.keyword_mask) == 0u)
		{
			return false;
		}
		return true;
	}

	bool CardSearchIndex::matches_text(
		const CardSearchEntry& entry,
		std::string_view lower_query) const noexcept
	{
		if (lower_query.empty())
		{
			return true;
		}
		return entry.name_lower.find(lower_query) != std::string::npos ||
			entry.subtype_lower.find(lower_query) != std::string::npos ||
			entry.id_lower.find(lower_query) != std::string::npos;
	}

	std::vector<std::size_t> CardSearchIndex::query_indices(
		const world::PackData& pack,
		const CardFilterState& filter,
		const world::CampaignSave* save,
		bool include_unlimited_in_ownership,
		bool pack_order) const
	{
		std::vector<std::size_t> out;
		if (this->is_compatible(pack))
		{
			out.reserve(this->entries_.size());
			const std::size_t count = pack_order ? this->entries_.size() : this->sorted_order_.size();
			for (std::size_t i = 0; i < count; ++i)
			{
				const std::size_t entry_idx = pack_order ? i : this->sorted_order_[i];
				const CardSearchEntry& entry = this->entries_[entry_idx];
				const rules::CardDef& card = pack.cards[entry.card_index];
				if (save != nullptr &&
					!passes_ownership(
						pack,
						*save,
						card,
						entry.is_unlimited_land,
						filter.ownership,
						include_unlimited_in_ownership))
				{
					continue;
				}
				if (!this->matches_facets(entry, filter))
				{
					continue;
				}
				out.push_back(entry.card_index);
			}
			return out;
		}

		out.reserve(pack.cards.size());
		for (std::size_t i = 0; i < pack.cards.size(); ++i)
		{
			const rules::CardDef& card = pack.cards[i];
			if (card.is_token)
			{
				continue;
			}
			if (save != nullptr &&
				!passes_ownership(
					pack,
					*save,
					card,
					world::is_unlimited_land(card),
					filter.ownership,
					include_unlimited_in_ownership))
			{
				continue;
			}
			if (!card_matches_facets(card, filter))
			{
				continue;
			}
			out.push_back(i);
		}
		if (!pack_order)
		{
			rules::compact_sort(
				out.begin(),
				out.end(),
				[&pack](std::size_t lhs, std::size_t rhs)
				{
					const rules::CardDef& a = pack.cards[lhs];
					const rules::CardDef& b = pack.cards[rhs];
					const bool a_land = (a.type == rules::CardType::land);
					const bool b_land = (b.type == rules::CardType::land);
					if (a_land != b_land)
					{
						return !a_land;
					}
					if (!a_land)
					{
						const int ca = a.cost.total();
						const int cb = b.cost.total();
						if (ca != cb) return ca < cb;
					}
					const int col_a = card_primary_color_index(a);
					const int col_b = card_primary_color_index(b);
					if (col_a != col_b) return col_a < col_b;
					return a.name < b.name;
				});
		}
		return out;
	}

	std::vector<const rules::CardDef*> CardSearchIndex::query(
		const world::PackData& pack,
		const CardFilterState& filter,
		const world::CampaignSave* save) const
	{
		const std::vector<std::size_t> indices = this->query_indices(
			pack, filter, save, false, false);
		std::vector<const rules::CardDef*> out;
		out.reserve(indices.size());
		for (const std::size_t idx : indices)
		{
			out.push_back(&pack.cards[idx]);
		}
		return out;
	}

	void CardFilterSheet::open(
		const world::PackData& pack,
		const CardFilterSheetOptions& options)
	{
		this->pack_keywords_ = collect_pack_keywords(pack);
		this->keyword_scroll_row_ = 0;
		this->rebuild_layout(options);
		this->focus_index_ = this->chips_.empty() ? 0 : (this->chips_.size() - 1);
		this->open_ = true;
	}

	void CardFilterSheet::rebuild_layout(const CardFilterSheetOptions& options)
	{
		this->chips_.clear();
		std::size_t row = 0;

		// Row 0: Color (W, U, B, R, G, C, M)
		constexpr std::array<const char*, 7> color_labels = {{ "W", "U", "B", "R", "G", "C", "M" }};
		for (std::size_t i = 0; i < color_labels.size(); ++i)
		{
			this->chips_.push_back(Chip{
				ChipKind::color,
				static_cast<std::uint32_t>(1u << i),
				color_labels[i],
				labrador::RectangleF(16.0f + static_cast<float>(i) * 37.0f, 60.0f, 34.0f, 24.0f),
				row,
				0,
				false,
			});
		}
		++row;

		// Row 1: Mana Value (0..6+)
		constexpr std::array<const char*, 7> mv_labels = {{ "0", "1", "2", "3", "4", "5", "6+" }};
		for (std::size_t i = 0; i < mv_labels.size(); ++i)
		{
			this->chips_.push_back(Chip{
				ChipKind::mv,
				static_cast<std::uint32_t>(i),
				mv_labels[i],
				labrador::RectangleF(16.0f + static_cast<float>(i) * 37.0f, 102.0f, 34.0f, 24.0f),
				row,
				0,
				false,
			});
		}
		++row;

		// Row 2: Rarity (C, U, R)
		constexpr std::array<const char*, 3> rarity_labels = {{ "COMMON", "UNCOM", "RARE" }};
		for (std::size_t i = 0; i < rarity_labels.size(); ++i)
		{
			this->chips_.push_back(Chip{
				ChipKind::rarity,
				static_cast<std::uint32_t>(1u << i),
				rarity_labels[i],
				labrador::RectangleF(16.0f + static_cast<float>(i) * 86.0f, 144.0f, 83.0f, 24.0f),
				row,
				0,
				false,
			});
		}
		++row;

		// Rows 3-4: Granular CardType (CRT/INST/SORC, ART/ENCH/LND)
		struct TypeChipDef
		{
			const char* label;
			CardTypeFilterBit bit;
		};
		constexpr std::array<TypeChipDef, 6> type_defs = {{
			{ "CRT", CardTypeFilterBit::creature },
			{ "INST", CardTypeFilterBit::instant },
			{ "SORC", CardTypeFilterBit::sorcery },
			{ "ART", CardTypeFilterBit::artifact },
			{ "ENCH", CardTypeFilterBit::enchantment },
			{ "LND", CardTypeFilterBit::land },
		}};
		for (std::size_t i = 0; i < type_defs.size(); ++i)
		{
			const std::size_t col = i % 3;
			const std::size_t tr = i / 3;
			this->chips_.push_back(Chip{
				ChipKind::type,
				static_cast<std::uint32_t>(type_defs[i].bit),
				type_defs[i].label,
				labrador::RectangleF(
					16.0f + static_cast<float>(col) * 86.0f,
					186.0f + static_cast<float>(tr) * 25.0f,
					83.0f,
					22.0f),
				row + tr,
				0,
				false,
			});
		}
		row += 2;

		// Optional Ownership row
		if (options.show_ownership)
		{
			constexpr std::array<const char*, 3> own_labels = {{ "ALL", "OWNED", "MISSING" }};
			for (std::size_t i = 0; i < own_labels.size(); ++i)
			{
				this->chips_.push_back(Chip{
					ChipKind::ownership,
					static_cast<std::uint32_t>(i),
					own_labels[i],
					labrador::RectangleF(16.0f + static_cast<float>(i) * 86.0f, 252.0f, 83.0f, 24.0f),
					row,
					0,
					false,
				});
			}
			++row;
			this->kw_section_top_ = 284.0f;
		}
		else
		{
			this->kw_section_top_ = 244.0f;
		}

		// Pack Keywords grid
		const std::size_t visible_kw_rows = options.show_ownership
			? kw_visible_rows_with_own
			: kw_visible_rows_no_own;
		this->keyword_total_rows_ = this->pack_keywords_.empty()
			? 0
			: ((this->pack_keywords_.size() + kw_cols - 1) / kw_cols);
		if (this->keyword_total_rows_ > visible_kw_rows)
		{
			this->chips_.push_back(Chip{
				ChipKind::kw_up,
				0,
				"UP",
				labrador::RectangleF(204.0f, this->kw_section_top_ - 2.0f, 32.0f, 16.0f),
				row,
				0,
				false,
			});
			this->chips_.push_back(Chip{
				ChipKind::kw_down,
				0,
				"DN",
				labrador::RectangleF(239.0f, this->kw_section_top_ - 2.0f, 32.0f, 16.0f),
				row,
				0,
				false,
			});
			++row;
		}

		const float kw_grid_y = this->kw_section_top_ + 18.0f;
		for (std::size_t i = 0; i < this->pack_keywords_.size(); ++i)
		{
			const rules::Keyword kw = this->pack_keywords_[i];
			const std::size_t kr = i / kw_cols;
			const std::size_t kc = i % kw_cols;
			this->chips_.push_back(Chip{
				ChipKind::keyword,
				rules::KeywordFlags::mask(kw),
				short_keyword_label(kw),
				labrador::RectangleF(
					16.0f + static_cast<float>(kc) * (kw_chip_w + kw_gap_x),
					kw_grid_y + static_cast<float>(kr) * (kw_chip_h + kw_gap_y),
					kw_chip_w,
					kw_chip_h),
				row + kr,
				kr,
				true,
			});
		}
		row += this->keyword_total_rows_;

		// Bottom action buttons (RESET / DONE)
		this->chips_.push_back(Chip{
			ChipKind::reset,
			0,
			"RESET",
			filter_sheet_reset_btn,
			row,
			0,
			false,
		});
		this->chips_.push_back(Chip{
			ChipKind::close,
			0,
			"DONE",
			filter_sheet_done_btn,
			row,
			0,
			false,
		});
		this->clamp_scroll();
	}

	bool CardFilterSheet::is_chip_selected(
		const Chip& chip,
		const CardFilterState& filter) const noexcept
	{
		switch (chip.kind)
		{
		case ChipKind::color:
			return (filter.color_mask & static_cast<std::uint8_t>(chip.value)) != 0u;
		case ChipKind::mv:
			return filter.has_mv(static_cast<int>(chip.value));
		case ChipKind::rarity:
			return (filter.rarity_mask & static_cast<std::uint8_t>(chip.value)) != 0u;
		case ChipKind::type:
			return (filter.type_mask & static_cast<std::uint8_t>(chip.value)) != 0u;
		case ChipKind::ownership:
			return static_cast<std::uint32_t>(filter.ownership) == chip.value;
		case ChipKind::keyword:
			return (filter.keyword_mask & chip.value) != 0u;
		case ChipKind::kw_up:
		case ChipKind::kw_down:
		case ChipKind::reset:
		case ChipKind::close:
			return false;
		}
		return false;
	}

	bool CardFilterSheet::is_chip_visible(const Chip& chip) const noexcept
	{
		if (!chip.is_keyword_cell)
		{
			return true;
		}
		const std::size_t vis_rows = (this->kw_section_top_ > 260.0f)
			? kw_visible_rows_with_own
			: kw_visible_rows_no_own;
		return chip.kw_row >= this->keyword_scroll_row_ &&
			chip.kw_row < this->keyword_scroll_row_ + vis_rows;
	}

	labrador::RectangleF CardFilterSheet::visual_chip_rect(
		const Chip& chip,
		float mid_eh) const noexcept
	{
		float dy = mid_eh;
		if (chip.is_keyword_cell)
		{
			dy -= static_cast<float>(this->keyword_scroll_row_) * (kw_chip_h + kw_gap_y);
		}
		return offset_rect_y(chip.rect, dy);
	}

	void CardFilterSheet::clamp_scroll() noexcept
	{
		const std::size_t vis_rows = (this->kw_section_top_ > 260.0f)
			? kw_visible_rows_with_own
			: kw_visible_rows_no_own;
		if (this->keyword_total_rows_ <= vis_rows)
		{
			this->keyword_scroll_row_ = 0;
			return;
		}
		const std::size_t max_scroll = this->keyword_total_rows_ - vis_rows;
		if (this->keyword_scroll_row_ > max_scroll)
		{
			this->keyword_scroll_row_ = max_scroll;
		}
	}

	void CardFilterSheet::ensure_focus_visible() noexcept
	{
		if (this->focus_index_ >= this->chips_.size())
		{
			return;
		}
		const Chip& chip = this->chips_[this->focus_index_];
		if (!chip.is_keyword_cell)
		{
			return;
		}
		const std::size_t vis_rows = (this->kw_section_top_ > 260.0f)
			? kw_visible_rows_with_own
			: kw_visible_rows_no_own;
		if (chip.kw_row < this->keyword_scroll_row_)
		{
			this->keyword_scroll_row_ = chip.kw_row;
		}
		else if (chip.kw_row >= this->keyword_scroll_row_ + vis_rows)
		{
			this->keyword_scroll_row_ = chip.kw_row + 1 - vis_rows;
		}
		this->clamp_scroll();
	}

	void CardFilterSheet::move_focus_horizontal(int dir) noexcept
	{
		if (this->chips_.empty())
		{
			return;
		}
		const std::size_t cur_row = this->chips_[this->focus_index_].row;
		std::vector<std::size_t> row_indices;
		std::size_t pos_in_row = 0;
		for (std::size_t i = 0; i < this->chips_.size(); ++i)
		{
			if (this->chips_[i].row == cur_row)
			{
				if (i == this->focus_index_)
				{
					pos_in_row = row_indices.size();
				}
				row_indices.push_back(i);
			}
		}
		if (row_indices.size() <= 1)
		{
			return;
		}
		const int n = static_cast<int>(row_indices.size());
		const int next_pos = (static_cast<int>(pos_in_row) + dir + n) % n;
		this->focus_index_ = row_indices[static_cast<std::size_t>(next_pos)];
		this->ensure_focus_visible();
	}

	void CardFilterSheet::move_focus_vertical(int dir) noexcept
	{
		if (this->chips_.empty())
		{
			return;
		}
		const Chip& cur = this->chips_[this->focus_index_];
		const float cur_cx = cur.rect.x + cur.rect.width * 0.5f;
		std::size_t max_row = 0;
		for (const Chip& c : this->chips_)
		{
			max_row = std::max(max_row, c.row);
		}
		const std::size_t row_count = max_row + 1;
		const std::size_t target_row = static_cast<std::size_t>(
			(static_cast<int>(cur.row) + dir + static_cast<int>(row_count)) %
			static_cast<int>(row_count));

		std::size_t best_idx = this->focus_index_;
		float best_dist = 1e9f;
		for (std::size_t i = 0; i < this->chips_.size(); ++i)
		{
			if (this->chips_[i].row != target_row)
			{
				continue;
			}
			const float cx = this->chips_[i].rect.x + this->chips_[i].rect.width * 0.5f;
			const float dist = std::fabs(cx - cur_cx);
			if (dist < best_dist)
			{
				best_dist = dist;
				best_idx = i;
			}
		}
		this->focus_index_ = best_idx;
		this->ensure_focus_visible();
	}

	FilterSheetAction CardFilterSheet::activate_chip(
		const Chip& chip,
		CardFilterState& filter,
		const CardFilterSheetOptions& options)
	{
		switch (chip.kind)
		{
		case ChipKind::color:
			filter.color_mask ^= static_cast<std::uint8_t>(chip.value);
			return FilterSheetAction::changed;
		case ChipKind::mv:
			filter.toggle_mv(static_cast<int>(chip.value));
			return FilterSheetAction::changed;
		case ChipKind::rarity:
			filter.rarity_mask ^= static_cast<std::uint8_t>(chip.value);
			return FilterSheetAction::changed;
		case ChipKind::type:
			filter.type_mask ^= static_cast<std::uint8_t>(chip.value);
			return FilterSheetAction::changed;
		case ChipKind::ownership:
			filter.ownership = static_cast<OwnershipFilter>(chip.value);
			return FilterSheetAction::changed;
		case ChipKind::keyword:
			filter.keyword_mask ^= chip.value;
			return FilterSheetAction::changed;
		case ChipKind::kw_up:
			if (this->keyword_scroll_row_ > 0)
			{
				--this->keyword_scroll_row_;
			}
			return FilterSheetAction::none;
		case ChipKind::kw_down:
			++this->keyword_scroll_row_;
			this->clamp_scroll();
			return FilterSheetAction::none;
		case ChipKind::reset:
			filter.reset(options.default_ownership);
			return FilterSheetAction::changed;
		case ChipKind::close:
			this->open_ = false;
			return FilterSheetAction::closed;
		}
		return FilterSheetAction::none;
	}

	FilterSheetAction CardFilterSheet::handle_tap(
		const labrador::Vector2F& pos,
		float view_height,
		CardFilterState& filter,
		const CardFilterSheetOptions& options)
	{
		if (!this->open_)
		{
			return FilterSheetAction::none;
		}
		const float mid_eh = std::floor(std::max(0.0f, view_height - logical_height) * 0.5f);
		const labrador::RectangleF sheet = offset_rect_y(filter_sheet_rect, mid_eh);
		if (!contains(sheet, pos))
		{
			this->open_ = false;
			return FilterSheetAction::closed;
		}

		for (std::size_t i = 0; i < this->chips_.size(); ++i)
		{
			const Chip& chip = this->chips_[i];
			if (!this->is_chip_visible(chip))
			{
				continue;
			}
			if (contains(this->visual_chip_rect(chip, mid_eh), pos))
			{
				this->focus_index_ = i;
				return this->activate_chip(chip, filter, options);
			}
		}
		return FilterSheetAction::none;
	}

	FilterSheetAction CardFilterSheet::handle_wheel(float wheel_delta) noexcept
	{
		if (!this->open_ || wheel_delta == 0.0f)
		{
			return FilterSheetAction::none;
		}
		if (wheel_delta > 0.0f && this->keyword_scroll_row_ > 0)
		{
			--this->keyword_scroll_row_;
		}
		else if (wheel_delta < 0.0f)
		{
			++this->keyword_scroll_row_;
			this->clamp_scroll();
		}
		return FilterSheetAction::none;
	}

	FilterSheetAction CardFilterSheet::handle_nav(
		const UiInputSnapshot& ui,
		CardFilterState& filter,
		const CardFilterSheetOptions& options)
	{
		if (!this->open_)
		{
			return FilterSheetAction::none;
		}
		if (ui.is_pressed(UiNavAction::cancel) || ui.is_pressed(UiNavAction::alt_x))
		{
			this->open_ = false;
			return FilterSheetAction::closed;
		}
		if (ui.is_pressed(UiNavAction::alt_y))
		{
			filter.reset(options.default_ownership);
			return FilterSheetAction::changed;
		}
		if (ui.is_pressed(UiNavAction::left))
		{
			this->move_focus_horizontal(-1);
			return FilterSheetAction::none;
		}
		if (ui.is_pressed(UiNavAction::right))
		{
			this->move_focus_horizontal(1);
			return FilterSheetAction::none;
		}
		if (ui.is_pressed(UiNavAction::up))
		{
			this->move_focus_vertical(-1);
			return FilterSheetAction::none;
		}
		if (ui.is_pressed(UiNavAction::down))
		{
			this->move_focus_vertical(1);
			return FilterSheetAction::none;
		}
		if (ui.is_pressed(UiNavAction::confirm) && this->focus_index_ < this->chips_.size())
		{
			return this->activate_chip(this->chips_[this->focus_index_], filter, options);
		}
		return FilterSheetAction::none;
	}

	void CardFilterSheet::draw(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		labrador::FontHandle mono_font,
		labrador::FontHandle small_font,
		const PaletteColours& palette,
		const CardFilterState& filter,
		const CardFilterSheetOptions& options,
		int match_count,
		float view_height,
		bool show_focus,
		float pulse_time) const
	{
		if (!this->open_)
		{
			return;
		}
		const float mid_eh = std::floor(std::max(0.0f, view_height - logical_height) * 0.5f);

		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, view_height),
			labrador::Colour::black.premultiplied(0.78f));
		draw_panel(list, offset_rect_y(filter_sheet_rect, mid_eh), palette.accent, palette.panel, 2.0f);

		// Title + live match count
		draw_ui_text(list, mono_font, options.title != nullptr ? options.title : "FILTER CARDS",
			labrador::Vector2F(18.0f, 26.0f + mid_eh), palette.accent);
		const std::string count_lbl = std::to_string(match_count) + " CARDS";
		const float count_w = measure_ui_text(resources, small_font, count_lbl, list.camera().scale).x;
		draw_ui_text(list, small_font, count_lbl,
			labrador::Vector2F(std::floor(270.0f - count_w), 29.0f + mid_eh),
			match_count > 0 ? palette.success : palette.danger);

		// Section labels
		draw_ui_text(list, small_font, "COLOR / COLORLESS / MULTI",
			labrador::Vector2F(16.0f, 46.0f + mid_eh), palette.text_muted);
		draw_ui_text(list, small_font, "MANA VALUE",
			labrador::Vector2F(16.0f, 88.0f + mid_eh), palette.text_muted);
		draw_ui_text(list, small_font, "RARITY",
			labrador::Vector2F(16.0f, 130.0f + mid_eh), palette.text_muted);
		draw_ui_text(list, small_font, "CARD TYPE",
			labrador::Vector2F(16.0f, 172.0f + mid_eh), palette.text_muted);
		if (options.show_ownership)
		{
			draw_ui_text(list, small_font, "OWNERSHIP",
				labrador::Vector2F(16.0f, 238.0f + mid_eh), palette.text_muted);
		}
		draw_ui_text(list, small_font, "KEYWORDS",
			labrador::Vector2F(16.0f, this->kw_section_top_ + mid_eh), palette.text_muted);

		if (this->pack_keywords_.empty())
		{
			draw_centered_text(list, resources, small_font,
				labrador::RectangleF(16.0f, this->kw_section_top_ + 20.0f + mid_eh, 256.0f, 64.0f),
				"No keywords in this pack", palette.text_muted);
		}

		const int active = filter.active_count(options.default_ownership, true);
		const std::size_t vis_kw_rows = (this->kw_section_top_ > 260.0f)
			? kw_visible_rows_with_own
			: kw_visible_rows_no_own;
		const std::size_t max_scroll = (this->keyword_total_rows_ > vis_kw_rows)
			? (this->keyword_total_rows_ - vis_kw_rows)
			: 0u;

		for (const Chip& chip : this->chips_)
		{
			if (!this->is_chip_visible(chip))
			{
				continue;
			}
			const labrador::RectangleF r = this->visual_chip_rect(chip, mid_eh);
			const bool selected = this->is_chip_selected(chip, filter);

			if (chip.kind == ChipKind::color)
			{
				labrador::Colour swatch = palette.accent;
				if (chip.value < (1u << 5))
				{
					for (std::size_t c = 0; c < rules::mana_color_count; ++c)
					{
						if (chip.value == (1u << c))
						{
							swatch = palette.mana_colors[c];
							break;
						}
					}
				}
				else if (chip.value == static_cast<std::uint32_t>(CardColorFilterBit::colorless))
				{
					swatch = palette.mana_generic;
				}
				draw_panel(
					list, r,
					selected ? palette.text : palette.border,
					selected ? swatch : palette.panel_alt,
					selected ? 2.0f : 1.0f);
				draw_centered_text(
					list, resources, small_font, r, chip.label,
					selected ? contrasting_ink(swatch) : swatch);
			}
			else if (chip.kind == ChipKind::rarity)
			{
				rules::CardRarity rar = rules::CardRarity::common;
				if (chip.value == (1u << 1)) rar = rules::CardRarity::uncommon;
				else if (chip.value == (1u << 2)) rar = rules::CardRarity::rare;
				const labrador::Colour rcol = rarity_colour(rar, palette);
				draw_panel(
					list, r,
					selected ? palette.text : rcol,
					selected ? rcol : palette.panel_alt,
					selected ? 2.0f : 1.0f);
				draw_centered_text(
					list, resources, small_font, r, chip.label,
					selected ? contrasting_ink(rcol) : palette.text);
			}
			else if (chip.kind == ChipKind::reset)
			{
				draw_button(list, resources, mono_font, r, chip.label, palette, active > 0);
			}
			else if (chip.kind == ChipKind::close)
			{
				draw_button(list, resources, mono_font, r, chip.label, palette, true, false, true);
			}
			else if (chip.kind == ChipKind::kw_up)
			{
				draw_button(list, resources, small_font, r, chip.label, palette,
					this->keyword_scroll_row_ > 0);
			}
			else if (chip.kind == ChipKind::kw_down)
			{
				draw_button(list, resources, small_font, r, chip.label, palette,
					this->keyword_scroll_row_ < max_scroll);
			}
			else
			{
				draw_button(
					list, resources, small_font, r, chip.label, palette,
					true, selected, selected);
			}
		}

		if (show_focus && this->focus_index_ < this->chips_.size())
		{
			const Chip& focused = this->chips_[this->focus_index_];
			if (this->is_chip_visible(focused))
			{
				draw_focus_ring(
					list, this->visual_chip_rect(focused, mid_eh), palette, pulse_time);
			}
		}
	}
}
