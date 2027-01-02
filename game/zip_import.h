#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::game
{
inline constexpr std::size_t max_zip_archive_bytes = 24u * 1024u * 1024u;
inline constexpr std::size_t max_zip_entries = 1024u;
inline constexpr std::size_t max_zip_entry_uncompressed_bytes = 8u * 1024u * 1024u;
inline constexpr std::size_t max_zip_total_uncompressed_bytes = 32u * 1024u * 1024u;

struct ZipImportResult
{
	bool ok = false;
	std::string pack_id;
	std::string error;
	std::vector<std::string> warnings;
	std::size_t file_count = 0;
};

// Validates a relative archive path for pack extraction:
// rejects empty paths, NUL/control bytes, leading '/' or '\\', drive letters
// or colons, traversal segments ('.' / '..'), empty segments, Windows
// reserved device names, and illegal filename characters. Internal '\\'
// separators are normalized to '/' in `*out_normalized`.
bool is_safe_pack_relative_path(std::string_view raw_path, std::string* out_normalized = nullptr);

// Case-sensitive lowercase extension allowlist: permits only .json, .png,
// and .ogg files with a non-empty stem.
bool is_allowed_pack_extension(std::string_view rel_path);

// Validates a staged pack directory (direct dot-prefixed child of
// `packs_root`) against path safety, lowercase extension/manifest/asset-dir
// allowlist, size/entry/pixel caps, single root pack.json, <=256-color PNG
// decode via hardened lodepng_decode, load_pack_from_directory(),
// world::validate_pack(), world::lint_pack(), slug rules, Windows reserved
// device names, and reserved/built-in pack ID collisions ("demo" is always
// rejected). On success, atomically replaces `<packs_root>/<pack_id>/`.
// On any error, removes the staging directory (when safely inside
// `packs_root` and dot-prefixed) and leaves any existing pack intact.
ZipImportResult
validate_and_commit_staged_pack(const std::string& staging_dir, const std::string& packs_root,
								const std::vector<std::string>& builtin_pack_ids = {});

// Parses an in-memory ZIP archive (STORE/DEFLATE with CRC-32 checks,
// symlink/traversal/encryption/zip64 rejection, single wrapper stripping),
// stages files under `<packs_root>/.staging_<nonce>/`, and commits via
// validate_and_commit_staged_pack().
ZipImportResult import_pack_zip_bytes(const std::vector<std::uint8_t>& zip_bytes,
									  const std::string& packs_root,
									  const std::vector<std::string>& builtin_pack_ids = {});

// Reads a non-symlink regular ZIP file up to max_zip_archive_bytes and
// imports it via import_pack_zip_bytes().
ZipImportResult import_pack_zip_file(const std::string& zip_path, const std::string& packs_root,
									 const std::vector<std::string>& builtin_pack_ids = {});
} // namespace manaclub::game
