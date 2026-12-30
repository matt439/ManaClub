#include "rules/catalog.h"

#include <stdexcept>
#include <string>
#include <utility>

namespace manaclub::rules
{
	CardCatalog::CardCatalog(const std::vector<CardDef>& cards)
	{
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
		std::string key = card.id;
		this->cards_.insert_or_assign(std::move(key), std::move(card));
	}

	const CardDef* CardCatalog::find(std::string_view card_id) const noexcept
	{
		const auto it = this->cards_.find(card_id);
		return it != this->cards_.end() ? &it->second : nullptr;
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
