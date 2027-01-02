#pragma once

#include "rules/card.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace manaclub::rules
{
using CardDefId = std::uint32_t;
inline constexpr CardDefId invalid_card_def_id = ~std::uint32_t{0};

struct TransparentStringHash
{
	using is_transparent = void;

	std::size_t operator()(std::string_view sv) const noexcept
	{
		return std::hash<std::string_view>{}(sv);
	}

	std::size_t operator()(const std::string& s) const noexcept
	{
		return std::hash<std::string_view>{}(s);
	}

	std::size_t operator()(const char* s) const noexcept
	{
		return std::hash<std::string_view>{}(s);
	}
};

class CardCatalog
{
public:
	CardCatalog() = default;
	explicit CardCatalog(const std::vector<CardDef>& cards);

	void add(CardDef card);
	CardDefId find_id(std::string_view card_id) const noexcept;
	const CardDef* at(CardDefId id) const noexcept;
	const CardDef* find(std::string_view card_id) const noexcept;
	const CardDef& require(std::string_view card_id) const;
	std::span<const CardDef> all() const noexcept
	{
		return this->defs_;
	}

	std::size_t size() const noexcept
	{
		return this->defs_.size();
	}
	bool empty() const noexcept
	{
		return this->defs_.empty();
	}

private:
	std::vector<CardDef> defs_;
	std::unordered_map<std::string, CardDefId, TransparentStringHash, std::equal_to<>> index_;
};
} // namespace manaclub::rules
