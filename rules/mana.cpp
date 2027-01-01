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

		int clamp_int64_to_int(std::int64_t value) noexcept
		{
			constexpr std::int64_t min_int = std::numeric_limits<int>::min();
			constexpr std::int64_t max_int = std::numeric_limits<int>::max();
			return static_cast<int>(std::clamp(value, min_int, max_int));
		}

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
		std::int64_t sum = static_cast<std::int64_t>(this->generic);
		for (const int count : this->colored)
		{
			sum += static_cast<std::int64_t>(count);
		}
		return clamp_int64_to_int(sum);
	}

	bool ManaCost::empty() const noexcept
	{
		if (this->generic != 0)
		{
			return false;
		}
		for (const int count : this->colored)
		{
			if (count != 0)
			{
				return false;
			}
		}
		return true;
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

		std::int64_t total_mana = static_cast<std::int64_t>(cost.generic);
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
			if (total_mana >= std::numeric_limits<int>::max())
			{
				throw std::invalid_argument(
					"Mana cost '" + std::string(text) + "' overflows total mana.");
			}
			++slot;
			++total_mana;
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
			if (cost.colored[i] > 0)
			{
				result.append(static_cast<std::size_t>(cost.colored[i]), color_chars[i]);
			}
		}
		return result;
	}

	void ManaPool::add(ManaColor color, int amount)
	{
		if (amount < 0)
		{
			throw std::invalid_argument("ManaPool::add amount must be non-negative.");
		}
		int& slot = this->colored[color_index(color)];
		slot = clamp_int64_to_int(
			static_cast<std::int64_t>(slot) + static_cast<std::int64_t>(amount));
	}

	void ManaPool::add_colorless(int amount)
	{
		if (amount < 0)
		{
			throw std::invalid_argument(
				"ManaPool::add_colorless amount must be non-negative.");
		}
		this->colorless = clamp_int64_to_int(
			static_cast<std::int64_t>(this->colorless) + static_cast<std::int64_t>(amount));
	}

	void ManaPool::clear() noexcept
	{
		this->colored.fill(0);
		this->colorless = 0;
	}

	int ManaPool::total() const noexcept
	{
		std::int64_t sum = static_cast<std::int64_t>(this->colorless);
		for (const int count : this->colored)
		{
			sum += static_cast<std::int64_t>(count);
		}
		return clamp_int64_to_int(sum);
	}

	bool ManaPool::can_pay(const ManaCost& cost) const noexcept
	{
		if (cost.generic < 0)
		{
			return false;
		}

		std::int64_t remaining = static_cast<std::int64_t>(this->colorless);
		for (std::size_t i = 0; i < mana_color_count; ++i)
		{
			if (cost.colored[i] < 0 || this->colored[i] < cost.colored[i])
			{
				return false;
			}
			remaining +=
				static_cast<std::int64_t>(this->colored[i]) -
				static_cast<std::int64_t>(cost.colored[i]);
		}
		return remaining >= static_cast<std::int64_t>(cost.generic);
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
			std::array<std::size_t, mana_color_count> tied{};
			std::size_t tied_count = 0;
			std::int64_t best_surplus = std::numeric_limits<std::int64_t>::min();
			std::int64_t second_surplus = std::numeric_limits<std::int64_t>::min();
			int min_colored = std::numeric_limits<int>::max();
			for (std::size_t i = 0; i < mana_color_count; ++i)
			{
				if (this->colored[i] <= 0)
				{
					continue;
				}
				const std::int64_t surplus =
					static_cast<std::int64_t>(this->colored[i]) -
					static_cast<std::int64_t>(preserve_demand[i]);
				if (tied_count == 0 || surplus > best_surplus)
				{
					if (tied_count > 0)
					{
						second_surplus = best_surplus;
					}
					best_surplus = surplus;
					tied[0] = i;
					tied_count = 1;
					min_colored = this->colored[i];
				}
				else if (surplus == best_surplus)
				{
					tied[tied_count++] = i;
					min_colored = std::min(min_colored, this->colored[i]);
				}
				else if (surplus > second_surplus)
				{
					second_surplus = surplus;
				}
			}
			if (tied_count == 0)
			{
				break;
			}
			const std::int64_t k = static_cast<std::int64_t>(tied_count);
			const std::int64_t gap =
				(second_surplus == std::numeric_limits<std::int64_t>::min())
					? static_cast<std::int64_t>(min_colored)
					: (best_surplus - second_surplus);
			const std::int64_t rounds_cap =
				std::min(gap, static_cast<std::int64_t>(min_colored));
			const std::int64_t full_rounds =
				std::min(rounds_cap, static_cast<std::int64_t>(generic_left) / k);
			if (full_rounds > 0)
			{
				const int take = static_cast<int>(full_rounds);
				for (std::size_t t = 0; t < tied_count; ++t)
				{
					this->colored[tied[t]] -= take;
				}
				generic_left -= static_cast<int>(full_rounds * k);
			}
			if (generic_left > 0 && full_rounds < rounds_cap)
			{
				for (std::size_t t = 0; t < tied_count && generic_left > 0; ++t)
				{
					--this->colored[tied[t]];
					--generic_left;
				}
			}
		}

		return true;
	}
}
