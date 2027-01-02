#include "world/localization.h"

#include <array>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::world
{
namespace
{
	struct DefaultUiEntry
	{
		std::string_view key;
		std::string_view value;
	};

	constexpr std::array<DefaultUiEntry, 44> k_default_ui_strings = {{
		{"ui.title.new_game", "NEW GAME"},
		{"ui.title.continue", "CONTINUE"},
		{"ui.title.settings", "SETTINGS"},
		{"ui.title.packs", "PACKS"},
		{"ui.title.quit", "QUIT"},
		{"ui.common.back", "BACK"},
		{"ui.common.ok", "OK"},
		{"ui.common.cancel", "CANCEL"},
		{"ui.common.confirm", "CONFIRM"},
		{"ui.common.skip", "SKIP"},
		{"ui.common.yes", "YES"},
		{"ui.common.no", "NO"},
		{"ui.hub.clubs", "CLUBS"},
		{"ui.hub.deck", "DECK"},
		{"ui.hub.shop", "SHOP"},
		{"ui.hub.limited", "LIMITED"},
		{"ui.hub.spire", "SPIRE"},
		{"ui.hub.puzzles", "PUZZLES"},
		{"ui.hub.quests", "QUESTS"},
		{"ui.hub.cup", "CUP"},
		{"ui.hub.trophies", "TROPHIES"},
		{"ui.hub.cosmetics", "STYLE"},
		{"ui.spire.title", "RELIC SPIRE"},
		{"ui.spire.enter", "ENTER NODE"},
		{"ui.spire.camp_heal", "REST (+HP)"},
		{"ui.spire.camp_trim", "TRIM CARD"},
		{"ui.spire.merchant", "MERCHANT"},
		{"ui.spire.leave", "LEAVE"},
		{"ui.spire.pick_card", "PICK A CARD"},
		{"ui.spire.pick_relic", "PICK A RELIC"},
		{"ui.spire.victory", "SPIRE CLEARED"},
		{"ui.spire.defeat", "RUN ENDED"},
		{"ui.duel.pass", "PASS"},
		{"ui.duel.attack", "ATTACK"},
		{"ui.duel.block", "BLOCK"},
		{"ui.duel.resolve", "RESOLVE"},
		{"ui.duel.coach", "COACH"},
		{"ui.duel.victory", "VICTORY"},
		{"ui.duel.defeat", "DEFEAT"},
		{"ui.settings.language", "LANGUAGE"},
		{"ui.settings.mood", "COLOR MOOD"},
		{"ui.settings.adaptive_bgm", "ADAPTIVE BGM"},
		{"ui.settings.reduce_motion", "REDUCE MOTION"},
		{"ui.settings.rumble", "RUMBLE"},
	}};

	// Zero-allocation lookup when the map uses a transparent comparator (std::less<>), which
	// std::map::find(std::string_view) requires. Maps still declared with std::less<std::string>
	// fall back to a temporary key (no allocation for SSO-sized keys).
	template <typename Map>
	std::string_view lookup_map(const Map& map, std::string_view key) noexcept
	{
		typename Map::const_iterator it;
		if constexpr (requires { typename Map::key_compare::is_transparent; })
		{
			it = map.find(key);
		}
		else
		{
			it = map.find(typename Map::key_type(key));
		}
		if (it != map.end() && !it->second.empty())
		{
			return it->second;
		}
		return {};
	}

	template <typename Map>
	std::string_view lookup_or_fallback(const Map* map, std::string_view key,
										std::string_view fallback) noexcept
	{
		if (map != nullptr)
		{
			const std::string_view hit = lookup_map(*map, key);
			if (!hit.empty())
			{
				return hit;
			}
		}
		return fallback;
	}

	void append_map_values(const std::map<std::string, std::string, std::less<>>& map,
						   std::vector<std::string_view>& out)
	{
		for (const auto& [key, value] : map)
		{
			(void)key;
			if (!value.empty())
			{
				out.emplace_back(value);
			}
		}
	}
} // namespace

std::string_view default_ui_string(std::string_view key) noexcept
{
	for (const DefaultUiEntry& entry : k_default_ui_strings)
	{
		if (entry.key == key)
		{
			return entry.value;
		}
	}
	return {};
}

std::string_view localize_ui(const LocaleTable* table, std::string_view key,
							 std::string_view fallback) noexcept
{
	if (table != nullptr)
	{
		const std::string_view hit = lookup_map(table->ui_strings, key);
		if (!hit.empty())
		{
			return hit;
		}
	}
	if (!fallback.empty())
	{
		return fallback;
	}
	const std::string_view def = default_ui_string(key);
	if (!def.empty())
	{
		return def;
	}
	return key;
}

std::string_view localize_card_name(const LocaleTable* table, std::string_view card_id,
									std::string_view fallback) noexcept
{
	return lookup_or_fallback(table != nullptr ? &table->card_names : nullptr, card_id, fallback);
}

std::string_view localize_card_rules(const LocaleTable* table, std::string_view card_id,
									 std::string_view fallback) noexcept
{
	return lookup_or_fallback(table != nullptr ? &table->card_rules : nullptr, card_id, fallback);
}

std::string_view localize_card_flavor(const LocaleTable* table, std::string_view card_id,
									  std::string_view fallback) noexcept
{
	return lookup_or_fallback(table != nullptr ? &table->card_flavors : nullptr, card_id, fallback);
}

std::string_view localize_club_name(const LocaleTable* table, std::string_view club_id,
									std::string_view fallback) noexcept
{
	return lookup_or_fallback(table != nullptr ? &table->club_names : nullptr, club_id, fallback);
}

std::string_view localize_npc_name(const LocaleTable* table, std::string_view npc_id,
								   std::string_view fallback) noexcept
{
	return lookup_or_fallback(table != nullptr ? &table->npc_names : nullptr, npc_id, fallback);
}

std::string_view localize_npc_greeting(const LocaleTable* table, std::string_view npc_id,
									   std::string_view fallback) noexcept
{
	return lookup_or_fallback(table != nullptr ? &table->npc_greetings : nullptr, npc_id, fallback);
}

std::string_view localize_quest_title(const LocaleTable* table, std::string_view quest_id,
									  std::string_view fallback) noexcept
{
	return lookup_or_fallback(table != nullptr ? &table->quest_titles : nullptr, quest_id,
							  fallback);
}

std::string_view localize_quest_description(const LocaleTable* table, std::string_view quest_id,
											std::string_view fallback) noexcept
{
	return lookup_or_fallback(table != nullptr ? &table->quest_descriptions : nullptr, quest_id,
							  fallback);
}

std::string_view localize_beat_line(const LocaleTable* table, std::string_view beat_key,
									std::string_view fallback) noexcept
{
	return lookup_or_fallback(table != nullptr ? &table->beat_lines : nullptr, beat_key, fallback);
}

void collect_locale_strings(const LocaleTable& table, std::vector<std::string_view>& out)
{
	append_map_values(table.ui_strings, out);
	append_map_values(table.card_names, out);
	append_map_values(table.card_rules, out);
	append_map_values(table.card_flavors, out);
	append_map_values(table.club_names, out);
	append_map_values(table.npc_names, out);
	append_map_values(table.npc_greetings, out);
	append_map_values(table.quest_titles, out);
	append_map_values(table.quest_descriptions, out);
	append_map_values(table.beat_lines, out);
}
} // namespace manaclub::world
