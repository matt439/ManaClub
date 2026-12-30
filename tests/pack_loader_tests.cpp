#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include "game/pack_loader.h"
#include "rules/match.h"

#include <filesystem>
#include <string>
#include <vector>

using namespace manaclub;

namespace
{
	void check_pack_and_starters(const std::filesystem::path& pack_dir)
	{
		const world::PackData pack = game::load_pack_from_directory(pack_dir.string());
		CHECK_FALSE(pack.cards.empty());
		CHECK_FALSE(pack.starter_deck_ids.empty());
		CHECK_FALSE(pack.clubs.empty());

		const world::DeckDef* deck_0 = world::find_deck(pack, pack.starter_deck_ids[0]);
		const world::DeckDef* deck_1 = world::find_deck(
			pack, pack.starter_deck_ids.size() > 1
				? pack.starter_deck_ids[1]
				: pack.starter_deck_ids[0]);
		REQUIRE(deck_0 != nullptr);
		REQUIRE(deck_1 != nullptr);

		const std::vector<std::string> expanded_0 = world::expand_deck(*deck_0);
		const std::vector<std::string> expanded_1 = world::expand_deck(*deck_1);
		CHECK(static_cast<int>(expanded_0.size()) >= pack.min_deck_size);
		CHECK(static_cast<int>(expanded_1.size()) >= pack.min_deck_size);

		const rules::MatchState match = rules::create_match(expanded_0, expanded_1, 42);
		CHECK(match.players[0].hand.size() == 7);
		CHECK(match.players[1].hand.size() == 7);
	}
}

TEST_CASE("built-in demo pack loads and starts a match")
{
	const std::filesystem::path demo_dir(MANACLUB_DEMO_PACK_DIR);
	check_pack_and_starters(demo_dir);
}

TEST_CASE("configured external packs load and validate when present")
{
	const std::string extra_dir_text(MANACLUB_EXTRA_PACKS_DIR);
	if (extra_dir_text.empty())
	{
		return;
	}

	const std::filesystem::path extra_dir(extra_dir_text);
	REQUIRE(std::filesystem::exists(extra_dir));
	REQUIRE(std::filesystem::is_directory(extra_dir));

	int validated_count = 0;
	for (const std::filesystem::directory_entry& entry :
		std::filesystem::directory_iterator(extra_dir))
	{
		if (!entry.is_directory())
		{
			continue;
		}
		const std::string folder_name = entry.path().filename().string();
		if (!folder_name.empty() && folder_name[0] == '.')
		{
			continue;
		}
		if (std::filesystem::exists(entry.path() / "pack.json"))
		{
			MESSAGE("Validating external pack: ", folder_name);
			check_pack_and_starters(entry.path());
			++validated_count;
		}
	}
	CHECK(validated_count > 0);
}
