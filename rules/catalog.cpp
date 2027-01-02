#include "rules/catalog.h"

#include <limits>
#include <stdexcept>
#include <string>
#include <utility>

namespace manaclub::rules
{
	CardCatalog::CardCatalog(const std::vector<CardDef>& cards)
	{
		this->defs_.reserve(cards.size());
		this->index_.reserve(cards.size());
		for (const CardDef& card : cards)
		{
			this->add(card);
		}
	}

	void CardCatalog::add(CardDef card)
	{
		if (card.id.empty())
		{
			throw std::invalid_argument("CardCatalog::add requires a non-empty card id.");
		}
		const auto it = this->index_.find(card.id);
		if (it != this->index_.end())
		{
			this->defs_[it->second] = std::move(card);
			return;
		}
		if (this->defs_.size() >= static_cast<std::size_t>(std::numeric_limits<CardDefId>::max()))
		{
			throw std::length_error("CardCatalog exceeded maximum CardDefId capacity.");
		}
		const CardDefId id = static_cast<CardDefId>(this->defs_.size());
		std::string key = card.id;
		this->defs_.push_back(std::move(card));
		try
		{
			this->index_.emplace(std::move(key), id);
		}
		catch (...)
		{
			this->defs_.pop_back();
			throw;
		}
	}

	CardDefId CardCatalog::find_id(std::string_view card_id) const noexcept
	{
		const auto it = this->index_.find(card_id);
		return it != this->index_.end() ? it->second : invalid_card_def_id;
	}

	const CardDef* CardCatalog::at(CardDefId id) const noexcept
	{
		return id < this->defs_.size() ? &this->defs_[id] : nullptr;
	}

	const CardDef* CardCatalog::find(std::string_view card_id) const noexcept
	{
		const CardDefId id = this->find_id(card_id);
		return id != invalid_card_def_id ? &this->defs_[id] : nullptr;
	}

	const CardDef& CardCatalog::require(std::string_view card_id) const
	{
		const CardDef* card = this->find(card_id);
		if (card == nullptr)
		{
			throw std::out_of_range(
				"CardCatalog: unknown card id '" + std::string(card_id) + "'.");
		}
		return *card;
	}
}
