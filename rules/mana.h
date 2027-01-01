#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace manaclub::rules
{
	enum class ManaColor : std::uint8_t
	{
		white,
		blue,
		black,
		red,
		green,
	};

	constexpr std::size_t mana_color_count = 5;

	constexpr std::size_t color_index(ManaColor color) noexcept
	{
		return static_cast<std::size_t>(color);
	}

	char to_char(ManaColor color) noexcept;
	ManaColor parse_mana_color(std::string_view text);

	struct ManaCost
	{
		int generic = 0;
		std::array<int, mana_color_count> colored{};

		int total() const noexcept;
		bool empty() const noexcept;

		bool operator==(const ManaCost& other) const = default;
	};

	// Parses a mana cost string such as "", "R", "1U", "2BB", or "10G".
	// Color symbols follow canonical W/U/B/R/G order. Throws
	// std::invalid_argument on unexpected characters or overflow.
	ManaCost parse_mana_cost(std::string_view text);

	// Formats a mana cost in canonical generic-then-WUBRG order.
	// An empty cost formats as "0".
	std::string format_mana_cost(const ManaCost& cost);

	struct ManaPool
	{
		std::array<int, mana_color_count> colored{};
		int colorless = 0;

		void add(ManaColor color, int amount = 1);
		void add_colorless(int amount = 1);
		void clear() noexcept;
		int total() const noexcept;

		bool can_pay(const ManaCost& cost) const noexcept;
		// Pays colored requirements first, then generic from colorless before
		// drawing from remaining colored mana. Returns false without mutation
		// if the pool cannot cover the cost.
		bool pay(const ManaCost& cost) noexcept;
		// Pays colored requirements first, then generic from colorless before
		// drawing from remaining colored mana in descending surplus order
		// (colored[c] - preserve_demand[c], WUBRG order on ties).
		// Returns false without mutation if the pool cannot cover the cost.
		bool pay(
			const ManaCost& cost,
			const std::array<int, mana_color_count>& preserve_demand) noexcept;
	};
}
