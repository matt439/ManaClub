#include "rules/mana.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>

namespace manaclub::rules
{
	namespace
	{
		constexpr std::array<char, mana_color_count> color_chars = {
			'W', 'U', 'B', 'R', 'G'
		};

		int parse_symbol_index(char ch)
		{
			switch (ch)
			{
			case 'W': return 0;
			case 'U': return 1;
			case 'B': return 2;
			case 'R': return 3;
			case 'G': return 4;
			default: return -1;
			}
		}
	}

	char to_char(ManaColor color) noexcept
	{
		return color_chars[color_index(color)];
	}

	ManaColor parse_mana_color(std::string_view text)
	{
		if (text.size() != 1)
		{
			throw std::invalid_argument(
				"Invalid mana color '" + std::string(text) +
				"': expected one of W, U, B, R, G.");
		}
		const int index = parse_symbol_index(text[0]);
		if (index < 0)
		{
			throw std::invalid_argument(
				"Invalid mana color '" + std::string(text) +
				"': expected one of W, U, B, R, G.");
		}
		return static_cast<ManaColor>(index);
	}

	int ManaCost::total() const noexcept
	{
		int sum = this->generic;
		for (const int count : this->colored)
		{
			sum += count;
		}
		return sum;
	}

	bool ManaCost::empty() const noexcept
	{
		return this->total() == 0;
	}

	ManaCost parse_mana_cost(std::string_view text)
	{
		ManaCost cost;
		std::size_t index = 0;

		if (index < text.size() && text[index] >= '0' && text[index] <= '9')
		{
			int value = 0;
			while (index < text.size() && text[index] >= '0' && text[index] <= '9')
			{
				const int digit = text[index] - '0';
				if (value > (std::numeric_limits<int>::max() - digit) / 10)
				{
					throw std::invalid_argument(
						"Mana cost '" + std::string(text) + "' overflows generic mana.");
				}
				value = value * 10 + digit;
				++index;
			}
			cost.generic = value;
		}

		while (index < text.size())
		{
			const int symbol_index = parse_symbol_index(text[index]);
			if (symbol_index < 0)
			{
				throw std::invalid_argument(
					"Invalid mana cost '" + std::string(text) +
					"': unexpected symbol '" + std::string(1, text[index]) + "'.");
			}
			int& slot = cost.colored[static_cast<std::size_t>(symbol_index)];
			if (slot == std::numeric_limits<int>::max())
			{
				throw std::invalid_argument(
					"Mana cost '" + std::string(text) + "' overflows colored mana.");
			}
			++slot;
			++index;
		}

		return cost;
	}

	std::string format_mana_cost(const ManaCost& cost)
	{
		if (cost.empty())
		{
			return "0";
		}

		std::string result;
		if (cost.generic > 0)
		{
			result += std::to_string(cost.generic);
		}
		for (std::size_t i = 0; i < mana_color_count; ++i)
		{
			result.append(static_cast<std::size_t>(cost.colored[i]), color_chars[i]);
		}
		return result;
	}

	void ManaPool::add(ManaColor color, int amount)
	{
		if (amount < 0)
		{
			throw std::invalid_argument("ManaPool::add amount must be non-negative.");
		}
		this->colored[color_index(color)] += amount;
	}

	void ManaPool::add_colorless(int amount)
	{
		if (amount < 0)
		{
			throw std::invalid_argument(
				"ManaPool::add_colorless amount must be non-negative.");
		}
		this->colorless += amount;
	}

	void ManaPool::clear() noexcept
	{
		this->colored.fill(0);
		this->colorless = 0;
	}

	int ManaPool::total() const noexcept
	{
		int sum = this->colorless;
		for (const int count : this->colored)
		{
			sum += count;
		}
		return sum;
	}

	bool ManaPool::can_pay(const ManaCost& cost) const noexcept
	{
		if (cost.generic < 0)
		{
			return false;
		}

		int remaining = this->colorless;
		for (std::size_t i = 0; i < mana_color_count; ++i)
		{
			if (cost.colored[i] < 0 || this->colored[i] < cost.colored[i])
			{
				return false;
			}
			remaining += (this->colored[i] - cost.colored[i]);
		}
		return remaining >= cost.generic;
	}

	bool ManaPool::pay(const ManaCost& cost) noexcept
	{
		if (!this->can_pay(cost))
		{
			return false;
		}

		for (std::size_t i = 0; i < mana_color_count; ++i)
		{
			this->colored[i] -= cost.colored[i];
		}

		int generic_left = cost.generic;
		const int from_colorless =
			this->colorless < generic_left ? this->colorless : generic_left;
		this->colorless -= from_colorless;
		generic_left -= from_colorless;

		for (std::size_t i = 0; i < mana_color_count && generic_left > 0; ++i)
		{
			const int take =
				this->colored[i] < generic_left ? this->colored[i] : generic_left;
			this->colored[i] -= take;
			generic_left -= take;
		}

		return true;
	}

	bool ManaPool::pay(
		const ManaCost& cost,
		const std::array<int, mana_color_count>& preserve_demand) noexcept
	{
		if (!this->can_pay(cost))
		{
			return false;
		}

		for (std::size_t i = 0; i < mana_color_count; ++i)
		{
			this->colored[i] -= cost.colored[i];
		}

		int generic_left = cost.generic;
		const int from_colorless =
			this->colorless < generic_left ? this->colorless : generic_left;
		this->colorless -= from_colorless;
		generic_left -= from_colorless;

		while (generic_left > 0)
		{
			int best = -1;
			std::int64_t best_surplus = 0;
			std::int64_t second_surplus = std::numeric_limits<std::int64_t>::min();
			for (std::size_t i = 0; i < mana_color_count; ++i)
			{
				if (this->colored[i] <= 0)
				{
					continue;
				}
				const std::int64_t surplus =
					static_cast<std::int64_t>(this->colored[i]) -
					static_cast<std::int64_t>(preserve_demand[i]);
				if (best < 0 || surplus > best_surplus)
				{
					if (best >= 0)
					{
						second_surplus = best_surplus;
					}
					best = static_cast<int>(i);
					best_surplus = surplus;
				}
				else if (surplus > second_surplus)
				{
					second_surplus = surplus;
				}
			}
			if (best < 0)
			{
				break;
			}
			const auto bi = static_cast<std::size_t>(best);
			int take = 1;
			if (second_surplus == std::numeric_limits<std::int64_t>::min())
			{
				take = std::min(this->colored[bi], generic_left);
			}
			else if (best_surplus > second_surplus)
			{
				const std::int64_t gap = best_surplus - second_surplus;
				take = static_cast<int>(std::min<std::int64_t>(
					gap,
					std::min<std::int64_t>(this->colored[bi], generic_left)));
			}
			this->colored[bi] -= take;
			generic_left -= take;
		}

		return true;
	}
}
