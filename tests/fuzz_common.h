#pragma once

#include "game/pack_loader.h"
#include "game/resume_io.h"
#include "game/save_io.h"
#include "rules/ai.h"
#include "rules/match.h"
#include "world/campaign.h"
#include "world/deck_code.h"
#include "world/pack.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::fuzz
{
inline constexpr std::array<std::string_view, 12> k_pack_files = {
	"pack.json",	 "cards.json",	  "decks.json",	  "clubs.json",
	"palette.json",	 "boosters.json", "puzzles.json", "achievements.json",
	"bounties.json", "quests.json",	  "rivals.json",  "tutorial.json",
};

class TempPackDir
{
public:
	explicit TempPackDir(std::string_view label);
	~TempPackDir();

	TempPackDir(const TempPackDir&) = delete;
	TempPackDir& operator=(const TempPackDir&) = delete;
	TempPackDir(TempPackDir&&) = delete;
	TempPackDir& operator=(TempPackDir&&) = delete;

	const std::filesystem::path& path() const noexcept
	{
		return path_;
	}

	bool write_file(std::string_view rel_path, std::string_view content) const;
	void remove_entry(std::string_view rel_path) const noexcept;

private:
	std::filesystem::path path_;
};

std::uint32_t crc32_of(std::string_view data) noexcept;
std::uint32_t crc32_bytes(const std::vector<std::uint8_t>& bytes) noexcept;

void write_minimal_valid_pack(const TempPackDir& dir, std::string_view pack_id = "adv_pack");

bool try_parse_and_sanitize_save(std::string_view input, const world::PackData& pack,
								 world::CampaignSave* out_save = nullptr);

bool try_parse_and_validate_resume(std::string_view input, const world::PackData& pack);

bool try_load_pack(const std::string& dir);

void check_deck_code_no_throw(std::string_view code, const world::CampaignSave& save,
							  const world::PackData& pack);

std::vector<std::string> expand_pack_deck(const world::PackData& pack, std::string_view deck_id);

void fuzz_pack_loader(std::string_view payload, const TempPackDir& fuzz_pack_dir);

void fuzz_match_command_replay(std::string_view payload, const world::PackData& pack,
							   const rules::CardCatalog& catalog);

#if defined(MANACLUB_FUZZ_ZIP_IMPORT)
struct ZipFuzzEntry
{
	std::string name;
	std::vector<std::uint8_t> bytes;
	std::uint16_t method = 0u;
	bool use_raw_payload = false;
	std::vector<std::uint8_t> raw_payload{};
	bool override_uncomp_size = false;
	std::uint32_t uncomp_size_override = 0u;
};

std::vector<std::uint8_t> make_fuzz_png(std::string_view body);

std::vector<std::uint8_t> build_fuzz_zip_archive(const std::vector<ZipFuzzEntry>& entries);

std::vector<ZipFuzzEntry> make_minimal_zip_pack_entries(std::string_view pack_id,
														std::string_view display_name,
														std::string_view prefix, bool deflate_some);

void try_import_pack_zip(const std::vector<std::uint8_t>& zip_bytes,
						 const std::filesystem::path& packs_root);

void check_zip_relative_path(std::string_view raw_path);

void fuzz_zip_import(std::string_view payload, const std::filesystem::path& packs_root);
#endif
} // namespace manaclub::fuzz
