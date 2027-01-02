#pragma once

#include "rules/card.h"

#include <algorithm>
#include <cstdint>
#include <limits>

namespace manaclub::rules::internal
{
	inline SpellEffect apply_x_to_effect(SpellEffect eff, int chosen_x) noexcept
	{
		if (!eff.use_x)
		{
			return eff;
		}
		const int x = std::max(0, chosen_x);
		eff.amount = x;
		if (eff.kind == EffectKind::buff_until_eot)
		{
			if (eff.power_delta == 0 && eff.toughness_delta == 0)
			{
				eff.power_delta = x;
				eff.toughness_delta = x;
			}
			else
			{
				const std::int64_t x64 = static_cast<std::int64_t>(x);
				constexpr std::int64_t min_int =
					static_cast<std::int64_t>(std::numeric_limits<int>::min());
				constexpr std::int64_t max_int =
					static_cast<std::int64_t>(std::numeric_limits<int>::max());
				eff.power_delta = static_cast<int>(std::clamp(
					static_cast<std::int64_t>(eff.power_delta) * x64,
					min_int,
					max_int));
				eff.toughness_delta = static_cast<int>(std::clamp(
					static_cast<std::int64_t>(eff.toughness_delta) * x64,
					min_int,
					max_int));
			}
		}
		return eff;
	}
}
