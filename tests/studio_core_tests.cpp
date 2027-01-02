#include "tools/studio_core.h"

#include "engine/assets/json.h"

#include <doctest/doctest.h>

#include <array>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

namespace
{
struct StudioStr
{
	char* ptr = nullptr;

	explicit StudioStr(char* p) noexcept : ptr(p) {}
	~StudioStr() noexcept
	{
		studio_free_string(this->ptr);
	}
	StudioStr(const StudioStr&) = delete;
	StudioStr& operator=(const StudioStr&) = delete;

	std::string_view view() const noexcept
	{
		return this->ptr != nullptr ? std::string_view(this->ptr) : std::string_view{};
	}
};

std::string read_text_file(const std::filesystem::path& path)
{
	std::ifstream ifs(path, std::ios::binary);
	REQUIRE(static_cast<bool>(ifs));
	return std::string(std::istreambuf_iterator<char>(ifs), std::istreambuf_iterator<char>());
}

std::string load_demo_files_map_json()
{
	const std::filesystem::path root(MANACLUB_DEMO_PACK_DIR);
	constexpr std::array<const char*, 17> k_files = {
		"pack.json",	   "palette.json",	"cards.json",	   "decks.json",
		"clubs.json",	   "boosters.json", "puzzles.json",	   "achievements.json",
		"bounties.json",   "quests.json",	"rivals.json",	   "tutorial.json",
		"beats.json",	   "spire.json",	"locales/en.json", "locales/es.json",
		"locales/ja.json",
	};

	labrador::JsonWriter w(false);
	w.begin_object();
	for (const char* rel : k_files)
	{
		const std::filesystem::path p = root / rel;
		if (std::filesystem::exists(p))
		{
			w.key(rel);
			w.string(read_text_file(p));
		}
	}
	w.end_object();
	return w.finish();
}

std::string extract_files_object_json(const labrador::JsonValue& files_obj)
{
	labrador::JsonWriter w(false);
	w.begin_object();
	for (const std::string& key : files_obj.keys())
	{
		w.key(key);
		w.string(files_obj.string(key.c_str()));
	}
	w.end_object();
	return w.finish();
}
} // namespace

TEST_CASE("studio_core validates demo pack and returns accurate stats")
{
	const std::string demo_map = load_demo_files_map_json();
	const StudioStr res_str(studio_validate_pack_json(demo_map.c_str()));
	REQUIRE(res_str.ptr != nullptr);

	const labrador::JsonDocument doc = labrador::parse_json(res_str.view(), "validate_demo");
	const labrador::JsonValue root = doc.root();
	CHECK(root.boolean("ok"));
	CHECK(root.string("pack_id") == "demo");
	CHECK_FALSE(root.string("display_name").empty());

	const labrador::JsonValue stats = root.object("stats");
	CHECK(stats.integer("cards") == 208);
	CHECK(stats.integer("decks") == 50);
	CHECK(stats.integer("clubs") == 6);
	CHECK(stats.integer("puzzles") == 35);
	CHECK(stats.integer("boosters") == 9);

	const labrador::JsonValue diags = root.array("diagnostics");
	for (std::size_t i = 0; i < diags.size(); ++i)
	{
		CHECK(diags.at(i).string("severity") != "error");
	}
}

TEST_CASE("studio_core solves demo puzzles deterministically")
{
	const std::string demo_map = load_demo_files_map_json();
	const StudioStr res_str(studio_solve_puzzles_json(demo_map.c_str(), 10000));
	REQUIRE(res_str.ptr != nullptr);

	const labrador::JsonDocument doc = labrador::parse_json(res_str.view(), "solve_demo");
	const labrador::JsonValue root = doc.root();
	CHECK(root.boolean("ok"));
	CHECK(root.boolean("all_solved"));

	const labrador::JsonValue results = root.array("results");
	CHECK(results.size() == 35u);
	for (std::size_t i = 0; i < results.size(); ++i)
	{
		const labrador::JsonValue item = results.at(i);
		CHECK(item.boolean("solved"));
		CHECK_FALSE(item.string("id").empty());
		CHECK_FALSE(item.string("name").empty());
		const std::string goal = item.string("goal");
		CHECK((goal == "lethal" || goal == "survive"));
		CHECK(item.integer("nodes_explored") > 0);
		CHECK(item.integer("actions_found") == static_cast<int>(item.array("steps").size()));
	}
}

TEST_CASE("studio_core runs quick balance on demo pack deterministically")
{
	const std::string demo_map = load_demo_files_map_json();
	const StudioStr res1(studio_run_quick_balance_json(demo_map.c_str(), 1, 3));
	const StudioStr res2(studio_run_quick_balance_json(demo_map.c_str(), 1, 3));
	REQUIRE(res1.ptr != nullptr);
	REQUIRE(res2.ptr != nullptr);
	CHECK(res1.view() == res2.view());

	const labrador::JsonDocument doc = labrador::parse_json(res1.view(), "balance_demo");
	const labrador::JsonValue root = doc.root();
	CHECK(root.boolean("ok"));
	CHECK(root.integer("games_played") == 3); // C(3, 2) * 1

	const labrador::JsonValue decks = root.array("decks");
	CHECK(decks.size() == 3u);
	int total_records = 0;
	for (std::size_t i = 0; i < decks.size(); ++i)
	{
		const labrador::JsonValue d = decks.at(i);
		const int wins = d.integer("wins");
		const int losses = d.integer("losses");
		const int draws = d.integer("draws");
		CHECK(wins + losses + draws == 2);
		total_records += wins + losses + draws;
		const double wr = d.number_double("win_rate");
		CHECK(wr >= 0.0);
		CHECK(wr <= 1.0);
	}
	CHECK(total_records == 6);
}

TEST_CASE("studio_core starter scaffold roundtrips through validate, solve, and balance")
{
	const StudioStr scaffold_str(studio_scaffold_starter_pack_json("my_first_pack", "My Pack"));
	REQUIRE(scaffold_str.ptr != nullptr);

	const labrador::JsonDocument sdoc = labrador::parse_json(scaffold_str.view(), "scaffold");
	const labrador::JsonValue sroot = sdoc.root();
	REQUIRE(sroot.boolean("ok"));
	CHECK(sroot.string("error").empty());

	const labrador::JsonValue files_obj = sroot.object("files");
	CHECK(files_obj.has("pack.json"));
	CHECK(files_obj.has("palette.json"));
	CHECK(files_obj.has("cards.json"));
	CHECK(files_obj.has("decks.json"));
	CHECK(files_obj.has("clubs.json"));
	CHECK(files_obj.has("boosters.json"));
	CHECK(files_obj.has("puzzles.json"));

	const std::string files_map = extract_files_object_json(files_obj);

	// Validate
	{
		const StudioStr vstr(studio_validate_pack_json(files_map.c_str()));
		const labrador::JsonDocument vdoc = labrador::parse_json(vstr.view(), "scaffold_validate");
		const labrador::JsonValue vroot = vdoc.root();
		CHECK(vroot.boolean("ok"));
		CHECK(vroot.string("pack_id") == "my_first_pack");
		CHECK(vroot.string("display_name") == "My Pack");
		CHECK(vroot.array("diagnostics").size() == 0u);
	}

	// Solve puzzles
	{
		const StudioStr pstr(studio_solve_puzzles_json(files_map.c_str(), 5000));
		const labrador::JsonDocument pdoc = labrador::parse_json(pstr.view(), "scaffold_puzzles");
		const labrador::JsonValue proot = pdoc.root();
		CHECK(proot.boolean("ok"));
		CHECK(proot.boolean("all_solved"));
		CHECK(proot.array("results").size() == 1u);
		CHECK(proot.array("results").at(0).boolean("solved"));
	}

	// Quick balance
	{
		const StudioStr bstr(studio_run_quick_balance_json(files_map.c_str(), 1, 2));
		const labrador::JsonDocument bdoc = labrador::parse_json(bstr.view(), "scaffold_balance");
		const labrador::JsonValue broot = bdoc.root();
		CHECK(broot.boolean("ok"));
		CHECK(broot.integer("games_played") == 1);
		CHECK(broot.array("decks").size() == 2u);
	}

	// Invalid slug rejected
	{
		const StudioStr bad(studio_scaffold_starter_pack_json("../Bad Slug!", "Nope"));
		const labrador::JsonDocument bdoc = labrador::parse_json(bad.view(), "bad_slug");
		CHECK_FALSE(bdoc.root().boolean("ok"));
		CHECK_FALSE(bdoc.root().string("error").empty());
	}
}

TEST_CASE("studio_core rejects malformed JSON, unknown keys, and path traversal")
{
	studio_free_string(nullptr);

	// Null input
	{
		const StudioStr r(studio_validate_pack_json(nullptr));
		const labrador::JsonDocument doc = labrador::parse_json(r.view(), "null_in");
		CHECK_FALSE(doc.root().boolean("ok"));
		CHECK(doc.root().array("diagnostics").size() > 0u);
	}

	// Malformed JSON
	{
		const StudioStr r(studio_validate_pack_json("{not valid json"));
		const labrador::JsonDocument doc = labrador::parse_json(r.view(), "malformed");
		CHECK_FALSE(doc.root().boolean("ok"));
		CHECK(doc.root().array("diagnostics").size() > 0u);
	}

	// Non-object root
	{
		const StudioStr r(studio_validate_pack_json("[\"pack.json\"]"));
		const labrador::JsonDocument doc = labrador::parse_json(r.view(), "array_root");
		CHECK_FALSE(doc.root().boolean("ok"));
	}

	// Path traversal
	for (const char* payload : {
			 R"({"../evil.json":"{}"})",
			 R"({"locales/../pack.json":"{}"})",
			 R"({"/etc/passwd":"{}"})",
			 R"({"C:/Windows/win.ini":"{}"})",
			 R"({"foo\\bar.json":"{}"})",
			 R"({"locales/sub/en.json":"{}"})",
			 R"({"unknown_file.json":"{}"})",
		 })
	{
		const StudioStr r(studio_validate_pack_json(payload));
		const labrador::JsonDocument doc = labrador::parse_json(r.view(), "traversal");
		CAPTURE(payload);
		CHECK_FALSE(doc.root().boolean("ok"));
		CHECK(doc.root().array("diagnostics").size() > 0u);
	}

	// Unknown keys in pack.json
	{
		const StudioStr s(studio_scaffold_starter_pack_json("key_test", "Key Test"));
		const labrador::JsonDocument sdoc = labrador::parse_json(s.view(), "scaffold_key");
		const labrador::JsonValue files_obj = sdoc.root().object("files");

		labrador::JsonWriter w(false);
		w.begin_object();
		for (const std::string& key : files_obj.keys())
		{
			w.key(key);
			if (key == "pack.json")
			{
				std::string content = files_obj.string(key.c_str());
				const std::size_t pos = content.find('{');
				REQUIRE(pos != std::string::npos);
				content.insert(pos + 1u, R"( "bogus_unknown_key": 42,)");
				w.string(content);
			}
			else
			{
				w.string(files_obj.string(key.c_str()));
			}
		}
		w.end_object();
		const std::string mutated = w.finish();

		const StudioStr r(studio_validate_pack_json(mutated.c_str()));
		const labrador::JsonDocument vdoc = labrador::parse_json(r.view(), "unknown_key");
		CHECK_FALSE(vdoc.root().boolean("ok"));
		const labrador::JsonValue diags = vdoc.root().array("diagnostics");
		bool found_unknown = false;
		for (std::size_t i = 0; i < diags.size(); ++i)
		{
			if (diags.at(i).string("message").find("bogus_unknown_key") != std::string::npos)
			{
				found_unknown = true;
			}
		}
		CHECK(found_unknown);
	}

	// Clamping checks on out-of-range parameters
	{
		const StudioStr s(studio_scaffold_starter_pack_json("clamp_test", "Clamp Test"));
		const labrador::JsonDocument sdoc = labrador::parse_json(s.view(), "scaffold_clamp");
		const std::string files_map = extract_files_object_json(sdoc.root().object("files"));

		const StudioStr pstr(studio_solve_puzzles_json(files_map.c_str(), -50));
		const labrador::JsonDocument pdoc = labrador::parse_json(pstr.view(), "clamp_nodes");
		CHECK(pdoc.root().boolean("ok"));
		CHECK(pdoc.root().array("results").at(0).integer("nodes_explored") <= 1);

		const StudioStr bstr(studio_run_quick_balance_json(files_map.c_str(), 99, 99));
		const labrador::JsonDocument bdoc = labrador::parse_json(bstr.view(), "clamp_bal");
		CHECK(bdoc.root().boolean("ok"));
		CHECK(bdoc.root().integer("games_played") ==
			  4); // clamped to 4 games/pair, 2 decks available
	}
}
