#pragma once

#include <array>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace manaclub::rules::internal
{
	[[noreturn]] inline void throw_unknown_enum(
		std::string_view label,
		std::string_view text)
	{
		throw std::invalid_argument(
			"Unknown " + std::string(label) + " '" + std::string(text) + "'.");
	}

	template <typename Enum, std::size_t N>
	constexpr std::string_view enum_to_string(
		const std::array<std::pair<Enum, std::string_view>, N>& table,
		Enum value,
		std::string_view fallback = "unknown") noexcept
	{
		for (const auto& entry : table)
		{
			if (entry.first == value)
			{
				return entry.second;
			}
		}
		return fallback;
	}

	template <typename Enum, std::size_t N>
	Enum parse_enum(
		const std::array<std::pair<Enum, std::string_view>, N>& table,
		std::string_view text,
		std::string_view label)
	{
		for (const auto& entry : table)
		{
			if (entry.second == text)
			{
				return entry.first;
			}
		}
		throw_unknown_enum(label, text);
	}
}
