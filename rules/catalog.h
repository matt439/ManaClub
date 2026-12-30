#pragma once

#include "rules/card.h"

#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::rules
{
	class CardCatalog
	{
	public:
		CardCatalog() = default;
		explicit CardCatalog(const std::vector<CardDef>& cards);

		void add(CardDef card);
		const CardDef* find(std::string_view card_id) const noexcept;
		const CardDef& require(std::string_view card_id) const;

		std::size_t size() const noexcept { return this->cards_.size(); }
		bool empty() const noexcept { return this->cards_.empty(); }

	private:
		std::map<std::string, CardDef, std::less<>> cards_;
	};
}
