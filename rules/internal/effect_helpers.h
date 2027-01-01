#pragma once

#include "rules/card.h"

#include <algorithm>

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
				eff.power_delta *= x;
				eff.toughness_delta *= x;
			}
		}
		return eff;
	}
}
