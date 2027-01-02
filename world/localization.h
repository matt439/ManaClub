#pragma once

#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::world
{
struct LocaleManifestEntry
{
	std::string code;
	std::string display_name;
	std::string file;
	std::string font_file;
};

struct LocaleTable
{
	std::string code;
	std::string display_name;
	std::string font_file;
	std::map<std::string, std::string, std::less<>> ui_strings;
	std::map<std::string, std::string, std::less<>> card_names;
	std::map<std::string, std::string, std::less<>> card_rules;
	std::map<std::string, std::string, std::less<>> card_flavors;
	std::map<std::string, std::string, std::less<>> club_names;
	std::map<std::string, std::string, std::less<>> npc_names;
	std::map<std::string, std::string, std::less<>> npc_greetings;
	std::map<std::string, std::string, std::less<>> quest_titles;
	std::map<std::string, std::string, std::less<>> quest_descriptions;
	std::map<std::string, std::string, std::less<>> beat_lines;
};

std::string_view default_ui_string(std::string_view key) noexcept;

std::string_view localize_ui(const LocaleTable* table, std::string_view key,
							 std::string_view fallback = {}) noexcept;

std::string_view localize_card_name(const LocaleTable* table, std::string_view card_id,
									std::string_view fallback) noexcept;
std::string_view localize_card_rules(const LocaleTable* table, std::string_view card_id,
									 std::string_view fallback) noexcept;
std::string_view localize_card_flavor(const LocaleTable* table, std::string_view card_id,
									  std::string_view fallback) noexcept;

std::string_view localize_club_name(const LocaleTable* table, std::string_view club_id,
									std::string_view fallback) noexcept;
std::string_view localize_npc_name(const LocaleTable* table, std::string_view npc_id,
								   std::string_view fallback) noexcept;
std::string_view localize_npc_greeting(const LocaleTable* table, std::string_view npc_id,
									   std::string_view fallback) noexcept;
std::string_view localize_quest_title(const LocaleTable* table, std::string_view quest_id,
									  std::string_view fallback) noexcept;
std::string_view localize_quest_description(const LocaleTable* table, std::string_view quest_id,
											std::string_view fallback) noexcept;
std::string_view localize_beat_line(const LocaleTable* table, std::string_view beat_key,
									std::string_view fallback) noexcept;

void collect_locale_strings(const LocaleTable& table, std::vector<std::string_view>& out);
} // namespace manaclub::world
