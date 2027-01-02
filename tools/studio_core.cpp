#include "tools/studio_core.h"

#include "engine/assets/json.h"
#include "engine/core/file_path.h"
#include "game/hardened_fs.h"
#include "game/pack_loader.h"
#include "rules/ai.h"
#include "rules/card.h"
#include "rules/catalog.h"
#include "rules/mana.h"
#include "rules/match.h"
#include "world/pack.h"
#include "world/puzzle.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <optional>
#include <queue>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__unix__) || defined(__APPLE__) || defined(__EMSCRIPTEN__)
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace
{
constexpr std::size_t k_max_files = 64u;
constexpr std::size_t k_max_file_bytes = 4u * 1024u * 1024u;
constexpr std::size_t k_max_total_bytes = 12u * 1024u * 1024u;
constexpr std::size_t k_max_input_json_bytes = 24u * 1024u * 1024u;
constexpr std::size_t k_max_json_depth = 32u;
constexpr std::size_t k_max_display_name_bytes = 128u;
constexpr int k_min_puzzle_nodes = 1;
constexpr int k_max_puzzle_nodes = 200000;
constexpr int k_max_puzzle_opp_steps = 128;
constexpr int k_min_games_per_pair = 1;
constexpr int k_max_games_per_pair = 4;
constexpr int k_min_decks = 2;
constexpr int k_max_decks = 8;
constexpr int k_max_balance_steps_per_game = 1500;

constexpr std::array<std::string_view, 14> k_allowed_root_files = {
	"pack.json",		 "palette.json",  "cards.json",	 "decks.json",	 "clubs.json",
	"boosters.json",	 "puzzles.json",  "achievements.json", "bounties.json",
	"quests.json",		 "rivals.json",	  "tutorial.json", "beats.json",	 "spire.json",
};

std::atomic<std::uint64_t> g_temp_dir_counter{1u};

// -------------------------------------------------------------------------
// Heap C-string helpers (allocated with std::malloc, freed by std::free)
// -------------------------------------------------------------------------

char* dup_c_string(std::string_view text) noexcept
{
	char* buf = static_cast<char*>(std::malloc(text.size() + 1u));
	if (buf == nullptr)
	{
		return nullptr;
	}
	if (!text.empty())
	{
		std::memcpy(buf, text.data(), text.size());
	}
	buf[text.size()] = '\0';
	return buf;
}

void append_i64(std::string& out, std::int64_t val)
{
	char buf[32];
	const auto [ptr, ec] = std::to_chars(buf, buf + sizeof(buf), val);
	if (ec == std::errc{})
	{
		out.append(buf, static_cast<std::size_t>(ptr - buf));
	}
}

void append_u64(std::string& out, std::uint64_t val)
{
	char buf[32];
	const auto [ptr, ec] = std::to_chars(buf, buf + sizeof(buf), val);
	if (ec == std::errc{})
	{
		out.append(buf, static_cast<std::size_t>(ptr - buf));
	}
}

std::string_view severity_name(manaclub::world::PackDiagnosticSeverity sev) noexcept
{
	switch (sev)
	{
	case manaclub::world::PackDiagnosticSeverity::warning:
		return "warning";
	case manaclub::world::PackDiagnosticSeverity::error:
		return "error";
	}
	return "error";
}

bool has_error_diagnostic(const std::vector<manaclub::world::PackDiagnostic>& diags) noexcept
{
	for (const auto& d : diags)
	{
		if (d.severity == manaclub::world::PackDiagnosticSeverity::error)
		{
			return true;
		}
	}
	return false;
}

void write_diagnostics_array(labrador::JsonWriter& w,
							 const std::vector<manaclub::world::PackDiagnostic>& diags)
{
	w.key("diagnostics");
	w.begin_array();
	for (const auto& d : diags)
	{
		w.begin_object();
		w.key("severity");
		w.string(severity_name(d.severity));
		w.key("file");
		w.string(d.file);
		w.key("entity_id");
		w.string(d.entity_id);
		w.key("field");
		w.string(d.field);
		w.key("message");
		w.string(d.message);
		w.key("suggestion");
		w.string(d.suggestion);
		w.end_object();
	}
	w.end_array();
}

manaclub::world::PackDiagnostic make_error_diag(std::string file, std::string message,
												std::string entity_id = {}, std::string field = {})
{
	return manaclub::world::PackDiagnostic{
		manaclub::world::PackDiagnosticSeverity::error,
		std::move(file),
		std::move(entity_id),
		std::move(field),
		std::move(message),
		{},
	};
}

manaclub::world::PackDiagnostic make_warning_diag(std::string file, std::string message,
												  std::string entity_id = {},
												  std::string field = {})
{
	return manaclub::world::PackDiagnostic{
		manaclub::world::PackDiagnosticSeverity::warning,
		std::move(file),
		std::move(entity_id),
		std::move(field),
		std::move(message),
		{},
	};
}

// -------------------------------------------------------------------------
// Virtual pack path validation & RAII temporary directory
// -------------------------------------------------------------------------

bool is_allowed_relative_pack_path(std::string_view rel_path, std::string& out_error)
{
	if (rel_path.empty())
	{
		out_error = "Empty pack file path is not allowed.";
		return false;
	}
	for (const char ch : rel_path)
	{
		const auto uch = static_cast<unsigned char>(ch);
		if (uch < 0x20u || uch == 0x7Fu)
		{
			out_error = "Pack file path contains control or NUL characters.";
			return false;
		}
		if (ch == '\\' || ch == ':')
		{
			out_error = "Pack file path '" + std::string(rel_path) +
						"' contains disallowed separator or drive specifier.";
			return false;
		}
	}
	if (rel_path.front() == '/' || rel_path.back() == '/')
	{
		out_error = "Pack file path '" + std::string(rel_path) +
					"' must be a relative file path without leading or trailing '/'.";
		return false;
	}
	// Reject '.' or '..' segments anywhere.
	std::size_t seg_start = 0u;
	while (seg_start <= rel_path.size())
	{
		const std::size_t slash = rel_path.find('/', seg_start);
		const std::size_t seg_end = (slash == std::string_view::npos) ? rel_path.size() : slash;
		const std::string_view seg = rel_path.substr(seg_start, seg_end - seg_start);
		if (seg.empty() || seg == "." || seg == "..")
		{
			out_error = "Pack file path '" + std::string(rel_path) +
						"' contains path traversal or empty segment.";
			return false;
		}
		if (slash == std::string_view::npos)
		{
			break;
		}
		seg_start = slash + 1u;
	}

	// Check root JSON allowlist.
	for (const std::string_view allowed : k_allowed_root_files)
	{
		if (rel_path == allowed)
		{
			return true;
		}
	}

	// Allow locales/<slug>.json (strictly one level under locales/).
	constexpr std::string_view k_locales_prefix = "locales/";
	constexpr std::string_view k_json_ext = ".json";
	if (rel_path.size() > k_locales_prefix.size() + k_json_ext.size() &&
		rel_path.compare(0u, k_locales_prefix.size(), k_locales_prefix) == 0 &&
		rel_path.compare(rel_path.size() - k_json_ext.size(), k_json_ext.size(), k_json_ext) == 0)
	{
		const std::string_view stem = rel_path.substr(
			k_locales_prefix.size(), rel_path.size() - k_locales_prefix.size() - k_json_ext.size());
		if (stem.find('/') == std::string_view::npos && manaclub::world::is_valid_slug(stem))
		{
			return true;
		}
		out_error = "Locale path '" + std::string(rel_path) +
					"' must be 'locales/<slug>.json' with a valid ASCII slug.";
		return false;
	}

	out_error = "Disallowed pack file path '" + std::string(rel_path) + "'.";
	return false;
}

void check_json_limits(std::string_view text, std::string_view source_name, std::size_t max_bytes,
					   std::size_t max_depth, std::string& out_error)
{
	if (text.size() > max_bytes)
	{
		out_error = "'" + std::string(source_name) + "': JSON size exceeds limit of " +
					std::to_string(max_bytes) + " bytes.";
		return;
	}
	std::size_t depth = 0u;
	bool in_string = false;
	bool escaped = false;
	for (const char ch : text)
	{
		if (in_string)
		{
			if (escaped)
			{
				escaped = false;
			}
			else if (ch == '\\')
			{
				escaped = true;
			}
			else if (ch == '"')
			{
				in_string = false;
			}
			continue;
		}
		if (ch == '"')
		{
			in_string = true;
		}
		else if (ch == '{' || ch == '[')
		{
			++depth;
			if (depth > max_depth)
			{
				out_error = "'" + std::string(source_name) + "': JSON nesting depth exceeds " +
							std::to_string(max_depth) + ".";
				return;
			}
		}
		else if (ch == '}' || ch == ']')
		{
			if (depth > 0u)
			{
				--depth;
			}
		}
	}
}

class ScopedTempDir
{
public:
	ScopedTempDir()
	{
		std::filesystem::path base;
#if defined(__EMSCRIPTEN__)
		base = std::filesystem::path("/tmp");
#else
		std::error_code tmp_ec;
		base = std::filesystem::temp_directory_path(tmp_ec);
		if (tmp_ec || base.empty())
		{
			base = std::filesystem::current_path(tmp_ec);
		}
#endif
		for (int attempt = 0; attempt < 16; ++attempt)
		{
			const std::string suffix =
				manaclub::game::fs_hardening::generate_temp_suffix(g_temp_dir_counter);
			const std::string leaf = "manaclub_studio" + suffix;
			std::filesystem::path candidate = base / leaf;
			std::error_code ec;
			if (std::filesystem::create_directory(candidate, ec) && !ec)
			{
				const auto st = manaclub::game::fs_hardening::inspect_entry_nofollow(candidate);
				if (st.kind != manaclub::game::fs_hardening::EntryKind::directory)
				{
					std::error_code rm_ec;
					std::filesystem::remove_all(candidate, rm_ec);
					continue;
				}
				this->path_ = std::move(candidate);
				return;
			}
		}
		throw std::runtime_error("Failed to create isolated temporary pack directory.");
	}

	~ScopedTempDir() noexcept
	{
		if (!this->path_.empty())
		{
			std::error_code ec;
			std::filesystem::remove_all(this->path_, ec);
		}
	}

	ScopedTempDir(const ScopedTempDir&) = delete;
	ScopedTempDir& operator=(const ScopedTempDir&) = delete;

	const std::filesystem::path& path() const noexcept
	{
		return this->path_;
	}

private:
	std::filesystem::path path_;
};

struct VirtualFile
{
	std::string rel_path;
	std::string content;
};

struct MaterializedPack
{
	bool loaded_ok = false;
	manaclub::world::PackData pack;
	std::vector<manaclub::world::PackDiagnostic> diagnostics;
};

bool parse_virtual_files_map(const char* files_map_json, std::vector<VirtualFile>& out_files,
							 std::vector<manaclub::world::PackDiagnostic>& diags)
{
	if (files_map_json == nullptr)
	{
		diags.push_back(make_error_diag("", "files_map_json must not be null."));
		return false;
	}
	const std::string_view input(files_map_json);
	if (input.empty())
	{
		diags.push_back(make_error_diag("", "files_map_json must not be empty."));
		return false;
	}
	std::string limit_err;
	check_json_limits(input, "files_map_json", k_max_input_json_bytes, k_max_json_depth, limit_err);
	if (!limit_err.empty())
	{
		diags.push_back(make_error_diag("", std::move(limit_err)));
		return false;
	}

	labrador::JsonDocument doc = labrador::parse_json(input, "files_map_json");
	const labrador::JsonValue root = doc.root();
	if (!root.is_object())
	{
		diags.push_back(make_error_diag("", "files_map_json root must be a JSON object."));
		return false;
	}

	const std::vector<std::string> keys = root.keys();
	if (keys.size() > k_max_files)
	{
		diags.push_back(make_error_diag("", "Virtual pack contains " +
												std::to_string(keys.size()) +
												" files, exceeding limit of " +
												std::to_string(k_max_files) + "."));
		return false;
	}

	std::set<std::string, std::less<>> seen_paths;
	std::size_t total_bytes = 0u;
	bool valid = true;
	out_files.reserve(keys.size());

	for (const std::string& key : keys)
	{
		std::string path_err;
		if (!is_allowed_relative_pack_path(key, path_err))
		{
			diags.push_back(make_error_diag(key, std::move(path_err)));
			valid = false;
			continue;
		}
		if (!seen_paths.insert(key).second)
		{
			diags.push_back(make_error_diag(key, "Duplicate file entry '" + key + "'."));
			valid = false;
			continue;
		}
		const std::string content = root.string(key.c_str());
		if (content.size() > k_max_file_bytes)
		{
			diags.push_back(make_error_diag(key, "File '" + key + "' size (" +
													 std::to_string(content.size()) +
													 " bytes) exceeds limit of " +
													 std::to_string(k_max_file_bytes) + " bytes."));
			valid = false;
			continue;
		}
		if (content.size() > k_max_total_bytes - total_bytes)
		{
			diags.push_back(make_error_diag(key, "Total virtual pack size exceeds limit of " +
													 std::to_string(k_max_total_bytes) +
													 " bytes."));
			valid = false;
			break;
		}
		total_bytes += content.size();
		out_files.push_back(VirtualFile{key, content});
	}

	return valid;
}

void write_virtual_files_to_dir(const std::filesystem::path& root_dir,
								const std::vector<VirtualFile>& files)
{
	for (const VirtualFile& vf : files)
	{
		const std::filesystem::path dest = root_dir / labrador::path_from_utf8(vf.rel_path);
		if (!manaclub::game::fs_hardening::is_path_contained(root_dir, dest))
		{
			throw std::runtime_error("Refusing to write path outside temp root: '" + vf.rel_path +
									 "'.");
		}
		const std::filesystem::path parent = dest.parent_path();
		if (!parent.empty() && parent != root_dir)
		{
			std::error_code mk_ec;
			std::filesystem::create_directories(parent, mk_ec);
			if (mk_ec)
			{
				throw std::runtime_error("Failed to create subdirectory for '" + vf.rel_path +
										 "': " + mk_ec.message());
			}
			const auto pst = manaclub::game::fs_hardening::inspect_entry_nofollow(parent);
			if (pst.kind != manaclub::game::fs_hardening::EntryKind::directory)
			{
				throw std::runtime_error("Refusing to write under non-directory/symlink '" +
										 vf.rel_path + "'.");
			}
		}
		const auto dst_st = manaclub::game::fs_hardening::inspect_entry_nofollow(dest);
		if (dst_st.kind == manaclub::game::fs_hardening::EntryKind::link_or_reparse)
		{
			throw std::runtime_error("Refusing to overwrite symlink '" + vf.rel_path + "'.");
		}
#if defined(_WIN32)
		const manaclub::game::fs_hardening::HandleGuard file_guard(
			CreateFileW(dest.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
						FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
		if (!file_guard.valid())
		{
			throw std::runtime_error("Failed to create temp file for '" + vf.rel_path + "'.");
		}
		std::size_t written = 0u;
		while (written < vf.content.size())
		{
			const std::size_t remaining = vf.content.size() - written;
			const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(remaining, 1u << 20));
			DWORD bytes_out = 0;
			if (!WriteFile(file_guard.get(), vf.content.data() + written, chunk, &bytes_out,
						   nullptr) ||
				bytes_out == 0)
			{
				throw std::runtime_error("Failed to write temp file for '" + vf.rel_path + "'.");
			}
			written += static_cast<std::size_t>(bytes_out);
		}
#elif defined(__unix__) || defined(__APPLE__) || defined(__EMSCRIPTEN__)
		int open_flags = O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW;
#ifdef O_CLOEXEC
		open_flags |= O_CLOEXEC;
#endif
		const manaclub::game::fs_hardening::FdGuard fd_guard(
			::open(dest.c_str(), open_flags, 0600));
		if (!fd_guard.valid())
		{
			throw std::runtime_error("Failed to create temp file for '" + vf.rel_path + "'.");
		}
		std::size_t written = 0u;
		while (written < vf.content.size())
		{
			const ssize_t bytes_out =
				::write(fd_guard.get(), vf.content.data() + written, vf.content.size() - written);
			if (bytes_out < 0)
			{
				if (errno == EINTR)
				{
					continue;
				}
				throw std::runtime_error("Failed to write temp file for '" + vf.rel_path + "'.");
			}
			if (bytes_out == 0)
			{
				throw std::runtime_error("Failed to write temp file for '" + vf.rel_path + "'.");
			}
			written += static_cast<std::size_t>(bytes_out);
		}
#else
		std::ofstream ofs(dest, std::ios::binary | std::ios::trunc);
		if (!ofs)
		{
			throw std::runtime_error("Failed to open temp file for '" + vf.rel_path + "'.");
		}
		if (!vf.content.empty())
		{
			ofs.write(vf.content.data(), static_cast<std::streamsize>(vf.content.size()));
		}
		ofs.close();
		if (!ofs)
		{
			throw std::runtime_error("Failed to write temp file for '" + vf.rel_path + "'.");
		}
#endif
	}
}

MaterializedPack load_and_lint_virtual_pack(const char* files_map_json)
{
	MaterializedPack out;
	std::vector<VirtualFile> files;
	try
	{
		if (!parse_virtual_files_map(files_map_json, files, out.diagnostics))
		{
			return out;
		}
		if (files.empty())
		{
			out.diagnostics.push_back(make_error_diag("", "Virtual pack contains no files."));
			return out;
		}

		ScopedTempDir temp_dir;
		write_virtual_files_to_dir(temp_dir.path(), files);

		manaclub::game::PackLoadResult load_res =
			manaclub::game::load_pack_from_directory_diagnosed(
				labrador::path_to_utf8(temp_dir.path()));
		out.pack = std::move(load_res.pack);
		for (auto& d : load_res.diagnostics)
		{
			out.diagnostics.push_back(std::move(d));
		}

		const bool had_load_errors = has_error_diagnostic(out.diagnostics);
		if (!had_load_errors)
		{
			std::vector<manaclub::world::PackDiagnostic> lint_diags =
				manaclub::world::lint_pack(out.pack);
			for (auto& d : lint_diags)
			{
				out.diagnostics.push_back(std::move(d));
			}
		}

		if (!has_error_diagnostic(out.diagnostics))
		{
			try
			{
				manaclub::world::validate_pack(out.pack);
			}
			catch (const std::exception& err)
			{
				out.diagnostics.push_back(make_error_diag("", err.what()));
			}
		}

		out.loaded_ok = !has_error_diagnostic(out.diagnostics);
		return out;
	}
	catch (const std::exception& err)
	{
		out.diagnostics.push_back(make_error_diag("", err.what()));
		out.loaded_ok = false;
		return out;
	}
}

// -------------------------------------------------------------------------
// Deterministic puzzle solver (concise port of tools/balance_sim.cpp)
// -------------------------------------------------------------------------

std::uint64_t mix_seed(std::uint64_t a, std::uint64_t b) noexcept
{
	std::uint64_t z = a ^ ((b + 0x9e3779b97f4a7c15ULL) * 0xbf58476d1ce4e5b9ULL);
	z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
	z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
	return z ^ (z >> 31);
}

int resolve_actor(const manaclub::rules::MatchState& match) noexcept
{
	if (match.phase == manaclub::rules::Phase::mulligan)
	{
		return (!match.players[0].mulligan_kept || match.players[0].bottom_cards_needed > 0) ? 0
																							 : 1;
	}
	if (const std::optional<int> choice_player = match.pending_choice_player();
		choice_player.has_value())
	{
		return *choice_player;
	}
	if (manaclub::rules::needs_trigger_target(match))
	{
		return match.pending_triggers.front().controller;
	}
	if (manaclub::rules::needs_attacker_declaration(match))
	{
		return match.active_player;
	}
	if (manaclub::rules::needs_blocker_declaration(match))
	{
		return 1 - match.active_player;
	}
	if (manaclub::rules::needs_blocker_order(match))
	{
		return match.active_player;
	}
	if (manaclub::rules::needs_cleanup_discard(match))
	{
		return match.active_player;
	}
	return match.priority_player;
}

bool contains_perm_id(const std::vector<int>& ids, int perm_id) noexcept
{
	return std::find(ids.begin(), ids.end(), perm_id) != ids.end();
}

struct StateHash
{
	std::uint64_t a = 0;
	std::uint64_t b = 0;
	bool operator==(const StateHash& other) const = default;
};

struct StateHashFn
{
	std::size_t operator()(const StateHash& h) const noexcept
	{
		return static_cast<std::size_t>(h.a ^ (h.b * 0x9e3779b97f4a7c15ULL));
	}
};

struct HashBuilder
{
	std::uint64_t a = 0xcbf29ce484222325ULL;
	std::uint64_t b = 0x9e3779b97f4a7c15ULL;

	void mix_u64(std::uint64_t v) noexcept
	{
		a ^= v;
		a *= 0x100000001b3ULL;
		b = mix_seed(b, v + 0x517cc1b727220a95ULL);
	}

	void mix_i64(std::int64_t v) noexcept
	{
		mix_u64(static_cast<std::uint64_t>(v));
	}

	void mix_str(std::string_view s) noexcept
	{
		mix_u64(static_cast<std::uint64_t>(s.size()));
		for (const char ch : s)
		{
			mix_u64(static_cast<unsigned char>(ch));
		}
	}

	StateHash finish() const noexcept
	{
		return StateHash{a, b};
	}
};

void append_permanent_base_sig(std::string& out, const manaclub::rules::MatchState& state,
							   const manaclub::rules::Permanent& p)
{
	append_i64(out, p.controller);
	out.push_back(':');
	out.append(p.card_id);
	out.append(":t");
	out.push_back(p.tapped ? '1' : '0');
	out.append(":s");
	out.push_back(p.summoning_sick ? '1' : '0');
	out.append(":k");
	out.push_back(p.is_token ? '1' : '0');
	out.append(":d");
	append_i64(out, p.damage);
	out.append(":p");
	append_i64(out, p.plus_one_counters);
	out.append(":m");
	append_i64(out, p.minus_one_counters);
	out.append(":tp");
	append_i64(out, p.temp_power);
	out.append(":tt");
	append_i64(out, p.temp_toughness);
	out.append(":tk");
	append_u64(out, p.temp_keywords.bits);
	out.append(":dt");
	out.push_back(p.dealt_deathtouch_damage ? '1' : '0');
	out.append(":sl");
	append_i64(out, p.saga_lore_counters);
	out.append(":sf");
	out.push_back(p.saga_final_chapter_queued ? '1' : '0');
	out.append(":sh");
	append_i64(out, p.shield_counters);
	out.append(":kc");
	append_u64(out, p.keyword_counters.bits);
	out.append(":st");
	append_i64(out, p.stun_counters);
	out.append(":ch");
	append_i64(out, p.charge_counters);
	out.append(":se");
	out.push_back(p.sacrifice_at_end_step ? '1' : '0');
	out.append(":am");
	append_u64(out, p.activated_mask_this_turn);
	if (!p.replacements.empty())
	{
		out.append(":rp[");
		for (std::size_t i = 0; i < p.replacements.size(); ++i)
		{
			if (i > 0)
			{
				out.push_back(',');
			}
			const auto& r = p.replacements[i];
			append_u64(out, static_cast<unsigned>(r.kind));
			out.push_back(':');
			append_i64(out, r.amount);
			out.push_back(':');
			out.push_back(r.controller_only ? '1' : '0');
			out.push_back(':');
			out.push_back(r.self_only ? '1' : '0');
		}
		out.push_back(']');
	}
	if (contains_perm_id(state.combat.attackers, p.instance_id))
		out.append(":ca1");
	if (contains_perm_id(state.combat.blocked_attackers, p.instance_id))
		out.append(":cb1");
	if (contains_perm_id(state.combat.dealt_first_strike, p.instance_id))
		out.append(":cfs1");
	if (contains_perm_id(state.combat.unordered_attackers, p.instance_id))
		out.append(":cu1");
}

void append_hosted_attachment_sigs(std::string& out, const manaclub::rules::MatchState& state,
								   int host_perm_id, std::string_view label)
{
	std::vector<std::string> hosted;
	for (const auto& att : state.battlefield)
	{
		if (att.attached_to == host_perm_id && att.instance_id != host_perm_id)
		{
			std::string s;
			append_permanent_base_sig(s, state, att);
			hosted.push_back(std::move(s));
		}
	}
	if (!hosted.empty())
	{
		std::sort(hosted.begin(), hosted.end());
		out.push_back(':');
		out.append(label);
		out.push_back('[');
		for (std::size_t i = 0; i < hosted.size(); ++i)
		{
			if (i > 0)
			{
				out.push_back(',');
			}
			out.append(hosted[i]);
		}
		out.push_back(']');
	}
}

std::string permanent_symmetry_sig(const manaclub::rules::MatchState& state,
								   const manaclub::rules::Permanent& p)
{
	std::string out;
	append_permanent_base_sig(out, state, p);
	append_hosted_attachment_sigs(out, state, p.instance_id, "hosted");
	return out;
}

std::string permanent_sig(const manaclub::rules::MatchState& state,
						  const manaclub::rules::Permanent& p, bool include_host = true)
{
	std::string out;
	append_permanent_base_sig(out, state, p);
	if (include_host)
	{
		if (p.attached_to > 0)
		{
			if (p.attached_to == p.instance_id)
			{
				out.append(":att[self]");
			}
			else if (const auto* host = manaclub::rules::find_permanent(state, p.attached_to))
			{
				out.append(":att[");
				out.append(permanent_sig(state, *host, false));
				append_hosted_attachment_sigs(out, state, host->instance_id, "hatt");
				out.push_back(']');
			}
			else
			{
				out.append(":att[missing]");
			}
		}
		append_hosted_attachment_sigs(out, state, p.instance_id, "hosted");

		std::vector<std::string> blocked_by;
		for (const auto& ba : state.combat.blocks)
		{
			if (ba.attacker_id != p.instance_id)
				continue;
			if (const auto* bp = manaclub::rules::find_permanent(state, ba.blocker_id))
			{
				blocked_by.push_back(permanent_symmetry_sig(state, *bp));
			}
			else
			{
				blocked_by.emplace_back("missing");
			}
		}
		if (!blocked_by.empty())
		{
			out.append(":blkdby[");
			for (std::size_t i = 0; i < blocked_by.size(); ++i)
			{
				if (i > 0)
					out.push_back(',');
				out.append(blocked_by[i]);
			}
			out.push_back(']');
		}

		std::vector<std::string> blocking;
		for (std::size_t bi = 0; bi < state.combat.blocks.size(); ++bi)
		{
			const auto& ba = state.combat.blocks[bi];
			if (ba.blocker_id != p.instance_id)
				continue;
			std::size_t slot_pos = 0;
			std::size_t slot_total = 0;
			for (std::size_t j = 0; j < state.combat.blocks.size(); ++j)
			{
				if (state.combat.blocks[j].attacker_id == ba.attacker_id)
				{
					if (j < bi)
						++slot_pos;
					++slot_total;
				}
			}
			std::string aentry;
			append_u64(aentry, slot_pos);
			aentry.push_back('/');
			append_u64(aentry, slot_total);
			aentry.push_back('@');
			if (const auto* ap = manaclub::rules::find_permanent(state, ba.attacker_id))
			{
				aentry.append(permanent_symmetry_sig(state, *ap));
			}
			else
			{
				aentry.append("missing");
			}
			blocking.push_back(std::move(aentry));
		}
		if (!blocking.empty())
		{
			std::sort(blocking.begin(), blocking.end());
			out.append(":blkg[");
			for (std::size_t i = 0; i < blocking.size(); ++i)
			{
				if (i > 0)
					out.push_back(',');
				out.append(blocking[i]);
			}
			out.push_back(']');
		}
	}
	return out;
}

void mix_spell_effect(HashBuilder& hb, const manaclub::rules::SpellEffect& eff) noexcept
{
	hb.mix_u64(static_cast<std::uint64_t>(eff.kind));
	hb.mix_i64(eff.amount);
	hb.mix_i64(eff.power_delta);
	hb.mix_i64(eff.toughness_delta);
	hb.mix_u64(static_cast<std::uint64_t>(eff.target));
	hb.mix_str(eff.token_card_id);
	hb.mix_u64(eff.mana_color.has_value() ? 1ULL : 0ULL);
	if (eff.mana_color.has_value())
	{
		hb.mix_u64(static_cast<std::uint64_t>(*eff.mana_color));
	}
	hb.mix_u64(eff.use_x ? 1ULL : 0ULL);
	hb.mix_u64(eff.enters_tapped ? 1ULL : 0ULL);
	hb.mix_u64(eff.haste ? 1ULL : 0ULL);
	hb.mix_u64(eff.sacrifice_at_end_step ? 1ULL : 0ULL);
	hb.mix_u64(eff.grants_keywords.bits);
}

void mix_source_permanent(HashBuilder& hb, const manaclub::rules::MatchState& state, int perm_id)
{
	if (perm_id <= 0)
	{
		hb.mix_str("none");
		return;
	}
	if (const auto* perm = manaclub::rules::find_permanent(state, perm_id))
	{
		hb.mix_str(permanent_sig(state, *perm, true));
	}
	else
	{
		hb.mix_str("missing");
	}
}

std::string target_sig(const manaclub::rules::MatchState& state, const manaclub::rules::Target& t,
					   int controller_hint = -1, int depth = 0)
{
	constexpr int k_max_target_sig_depth = 8;
	if (t.kind == manaclub::rules::TargetKind::none)
		return "none";
	if (t.kind == manaclub::rules::TargetKind::player)
		return "p" + std::to_string(t.id);
	if (t.kind == manaclub::rules::TargetKind::permanent)
	{
		if (const auto* p = manaclub::rules::find_permanent(state, t.id))
		{
			return "perm:" + permanent_sig(state, *p, true);
		}
		return "perm:missing";
	}
	if (t.kind == manaclub::rules::TargetKind::stack_item)
	{
		if (depth >= k_max_target_sig_depth)
		{
			return "stk:depth_cap";
		}
		for (std::size_t idx = 0; idx < state.stack.size(); ++idx)
		{
			const auto& si = state.stack[idx];
			if (si.stack_id == t.id)
			{
				return "stk:" + std::to_string(idx) + ":" + std::to_string(si.controller) + ":" +
					   std::to_string(static_cast<unsigned>(si.kind)) + ":" +
					   std::to_string(si.ability_index) + ":" + si.card_id + ":m" +
					   std::to_string(si.chosen_mode) + ":x" + std::to_string(si.chosen_x) + ":fb" +
					   (si.from_flashback ? "1" : "0") + ":sc" + std::to_string(si.saga_chapter) +
					   ":tc[" + si.target_card_id + "]:t1[" +
					   target_sig(state, si.target, si.controller, depth + 1) + "]:t2[" +
					   target_sig(state, si.secondary_target, si.controller, depth + 1) + "]";
			}
		}
		return "stk:missing";
	}
	if (controller_hint == 0 || controller_hint == 1)
	{
		if (const auto gy_idx =
				manaclub::rules::find_graveyard_target_index(state, controller_hint, t.id))
		{
			const auto& gy = state.players[static_cast<std::size_t>(controller_hint)].graveyard;
			return "gy:" + std::to_string(controller_hint) + ":" + gy[*gy_idx];
		}
	}
	for (int player_idx = 0; player_idx < 2; ++player_idx)
	{
		if (player_idx == controller_hint)
			continue;
		if (const auto gy_idx =
				manaclub::rules::find_graveyard_target_index(state, player_idx, t.id))
		{
			const auto& gy = state.players[static_cast<std::size_t>(player_idx)].graveyard;
			return "gy:" + std::to_string(player_idx) + ":" + gy[*gy_idx];
		}
	}
	return "gy:missing";
}

template <typename PendingT>
void mix_pending_continuation(HashBuilder& hb, const manaclub::rules::MatchState& state,
							  const PendingT& pending)
{
	hb.mix_u64(static_cast<std::uint64_t>(pending.after_effects.size()));
	for (const auto& eff : pending.after_effects)
	{
		mix_spell_effect(hb, eff);
	}
	hb.mix_str(target_sig(state, pending.after_target, pending.player));
	hb.mix_str(target_sig(state, pending.after_secondary_target, pending.player));
	mix_source_permanent(hb, state, pending.after_source_permanent_id);
	hb.mix_str(pending.after_source_label);
	hb.mix_str(pending.after_target_card_id);
}

StateHash hash_match_state(const manaclub::rules::MatchState& state)
{
	HashBuilder hb;
	hb.mix_u64(static_cast<std::uint64_t>(state.phase));
	hb.mix_i64(state.active_player);
	hb.mix_i64(state.priority_player);
	hb.mix_i64(state.consecutive_passes);
	hb.mix_i64(state.turn_number);
	hb.mix_i64(state.winner.has_value() ? *state.winner : -2);
	hb.mix_u64(state.is_draw ? 1ULL : 0ULL);
	hb.mix_i64(state.triggers_queued_this_turn);

	for (const auto& ps : state.players)
	{
		hb.mix_i64(ps.life);
		hb.mix_i64(ps.lands_played_this_turn);
		hb.mix_u64(ps.lost_by_empty_draw ? 1ULL : 0ULL);
		hb.mix_i64(ps.mana_pool.colorless);
		for (std::size_t c = 0; c < manaclub::rules::mana_color_count; ++c)
		{
			hb.mix_i64(ps.mana_pool.colored[c]);
		}
		std::vector<std::string> sorted_hand = ps.hand;
		std::sort(sorted_hand.begin(), sorted_hand.end());
		hb.mix_u64(static_cast<std::uint64_t>(sorted_hand.size()));
		for (const std::string& cid : sorted_hand)
			hb.mix_str(cid);

		std::vector<std::string> sorted_gy = ps.graveyard;
		std::sort(sorted_gy.begin(), sorted_gy.end());
		hb.mix_u64(static_cast<std::uint64_t>(sorted_gy.size()));
		for (const std::string& cid : sorted_gy)
			hb.mix_str(cid);

		std::vector<std::string> sorted_ex = ps.exile;
		std::sort(sorted_ex.begin(), sorted_ex.end());
		hb.mix_u64(static_cast<std::uint64_t>(sorted_ex.size()));
		for (const std::string& cid : sorted_ex)
			hb.mix_str(cid);

		hb.mix_u64(static_cast<std::uint64_t>(ps.library.size()));
		for (const std::string& cid : ps.library)
			hb.mix_str(cid);
	}

	std::vector<std::string> bf_sigs;
	bf_sigs.reserve(state.battlefield.size());
	for (const auto& p : state.battlefield)
	{
		bf_sigs.push_back(permanent_sig(state, p, true));
	}
	std::sort(bf_sigs.begin(), bf_sigs.end());
	hb.mix_u64(static_cast<std::uint64_t>(bf_sigs.size()));
	for (const std::string& s : bf_sigs)
		hb.mix_str(s);

	hb.mix_u64(static_cast<std::uint64_t>(state.stack.size()));
	for (const auto& si : state.stack)
	{
		hb.mix_u64(static_cast<std::uint64_t>(si.kind));
		hb.mix_i64(si.controller);
		hb.mix_str(si.card_id);
		hb.mix_u64(static_cast<std::uint64_t>(si.trigger_event));
		mix_spell_effect(hb, si.trigger_effect);
		mix_source_permanent(hb, state, si.source_permanent_id);
		hb.mix_i64(si.ability_index);
		hb.mix_str(si.target_card_id);
		hb.mix_u64(static_cast<std::uint64_t>(si.extra_effects.size()));
		for (const auto& eff : si.extra_effects)
		{
			mix_spell_effect(hb, eff);
		}
		hb.mix_str(target_sig(state, si.target, si.controller));
		hb.mix_str(target_sig(state, si.secondary_target, si.controller));
		hb.mix_i64(si.chosen_x);
		hb.mix_i64(si.chosen_mode);
		hb.mix_u64(si.from_flashback ? 1ULL : 0ULL);
		hb.mix_i64(si.saga_chapter);
	}

	hb.mix_u64(static_cast<std::uint64_t>(state.pending_triggers.size()));
	for (const auto& pt : state.pending_triggers)
	{
		hb.mix_i64(pt.controller);
		hb.mix_str(pt.source_card_id);
		mix_source_permanent(hb, state, pt.source_permanent_id);
		hb.mix_u64(static_cast<std::uint64_t>(pt.event));
		mix_spell_effect(hb, pt.effect);
		hb.mix_i64(pt.saga_chapter);
		hb.mix_u64(static_cast<std::uint64_t>(pt.extra_effects.size()));
		for (const auto& eff : pt.extra_effects)
		{
			mix_spell_effect(hb, eff);
		}
	}

	hb.mix_u64(state.has_pending_choice() ? 1ULL : 0ULL);
	if (const auto* scry = state.pending_scry())
	{
		hb.mix_u64(1ULL);
		hb.mix_i64(scry->player);
		hb.mix_u64(static_cast<std::uint64_t>(scry->cards.size()));
		for (const std::string& cid : scry->cards)
			hb.mix_str(cid);
		mix_pending_continuation(hb, state, *scry);
	}
	else if (const auto* disc = state.pending_discard())
	{
		hb.mix_u64(2ULL);
		hb.mix_i64(disc->player);
		hb.mix_i64(disc->remaining);
		mix_pending_continuation(hb, state, *disc);
	}
	else if (const auto* sac = state.pending_sacrifice())
	{
		hb.mix_u64(3ULL);
		hb.mix_i64(sac->player);
		hb.mix_i64(sac->remaining);
		mix_pending_continuation(hb, state, *sac);
	}
	else if (const auto* lf = state.pending_land_fetch())
	{
		hb.mix_u64(4ULL);
		hb.mix_i64(lf->player);
		hb.mix_u64(static_cast<std::uint64_t>(lf->available_colors.size()));
		for (const auto col : lf->available_colors)
			hb.mix_u64(static_cast<std::uint64_t>(col));
		mix_pending_continuation(hb, state, *lf);
	}
	else if (const auto* tt = state.pending_trigger_target())
	{
		hb.mix_u64(5ULL);
		hb.mix_i64(tt->player);
		hb.mix_u64(static_cast<std::uint64_t>(tt->trigger_index));
	}

	hb.mix_u64(state.combat.attackers_declared ? 1ULL : 0ULL);
	hb.mix_u64(state.combat.blockers_declared ? 1ULL : 0ULL);
	hb.mix_u64(state.combat.blocker_order_declared ? 1ULL : 0ULL);
	hb.mix_u64(state.combat.prevent_combat_damage ? 1ULL : 0ULL);
	auto mix_sorted_perm_ids = [&](const std::vector<int>& perm_ids)
	{
		std::vector<std::string> perm_sigs;
		perm_sigs.reserve(perm_ids.size());
		for (const int perm_id : perm_ids)
		{
			if (const auto* perm = manaclub::rules::find_permanent(state, perm_id))
			{
				perm_sigs.push_back(permanent_sig(state, *perm, true));
			}
			else
			{
				perm_sigs.emplace_back("missing");
			}
		}
		std::sort(perm_sigs.begin(), perm_sigs.end());
		hb.mix_u64(static_cast<std::uint64_t>(perm_sigs.size()));
		for (const std::string& sig : perm_sigs)
			hb.mix_str(sig);
	};
	mix_sorted_perm_ids(state.combat.attackers);
	mix_sorted_perm_ids(state.combat.blocked_attackers);
	mix_sorted_perm_ids(state.combat.dealt_first_strike);
	mix_sorted_perm_ids(state.combat.unordered_attackers);

	std::vector<int> blk_atk_ids;
	std::vector<std::vector<int>> blk_groups;
	for (const auto& ba : state.combat.blocks)
	{
		const auto it = std::find(blk_atk_ids.begin(), blk_atk_ids.end(), ba.attacker_id);
		if (it == blk_atk_ids.end())
		{
			blk_atk_ids.push_back(ba.attacker_id);
			blk_groups.push_back({ba.blocker_id});
		}
		else
		{
			blk_groups[static_cast<std::size_t>(it - blk_atk_ids.begin())].push_back(ba.blocker_id);
		}
	}
	std::vector<std::string> blk_group_sigs;
	blk_group_sigs.reserve(blk_groups.size());
	for (std::size_t gi = 0; gi < blk_groups.size(); ++gi)
	{
		const auto* ap = manaclub::rules::find_permanent(state, blk_atk_ids[gi]);
		std::string gsig = (ap ? permanent_sig(state, *ap, true) : std::string("missing")) + "<-[";
		for (std::size_t bi = 0; bi < blk_groups[gi].size(); ++bi)
		{
			if (bi > 0)
				gsig.push_back(',');
			const auto* bp = manaclub::rules::find_permanent(state, blk_groups[gi][bi]);
			gsig.append(bp ? permanent_sig(state, *bp, true) : std::string("missing"));
		}
		gsig.push_back(']');
		blk_group_sigs.push_back(std::move(gsig));
	}
	std::sort(blk_group_sigs.begin(), blk_group_sigs.end());
	hb.mix_u64(static_cast<std::uint64_t>(blk_group_sigs.size()));
	for (const std::string& s : blk_group_sigs)
		hb.mix_str(s);

	return hb.finish();
}

bool is_puzzle_win(const manaclub::rules::MatchState& state,
				   const manaclub::world::PuzzleDef& puzzle) noexcept
{
	if (puzzle.goal == manaclub::rules::PuzzleGoal::survive)
	{
		if (manaclub::rules::match_over(state))
		{
			return state.winner.has_value() && *state.winner == 0;
		}
		return state.turn_number > puzzle.turn_limit && state.players[0].life > 0;
	}
	return manaclub::rules::match_over(state) && state.winner.has_value() && *state.winner == 0 &&
		   state.turn_number <= puzzle.turn_limit;
}

bool is_puzzle_dead_end(const manaclub::rules::MatchState& state,
						const manaclub::world::PuzzleDef& puzzle) noexcept
{
	if (is_puzzle_win(state, puzzle))
	{
		return false;
	}
	if (manaclub::rules::match_over(state))
	{
		return true;
	}
	return state.turn_number > puzzle.turn_limit;
}

bool advance_opponent_and_forced(manaclub::rules::MatchState& state,
								 const manaclub::rules::CardCatalog& catalog,
								 const manaclub::world::PuzzleDef& puzzle)
{
	for (int step = 0; step < k_max_puzzle_opp_steps; ++step)
	{
		if (is_puzzle_win(state, puzzle) || is_puzzle_dead_end(state, puzzle))
		{
			return true;
		}
		if (resolve_actor(state) == 0)
		{
			return true;
		}
		const auto dec =
			manaclub::rules::choose_ai_action(state, catalog, 1, puzzle.opponent_ai_tier);
		if (!manaclub::rules::apply_ai_decision(state, catalog, 1, dec))
		{
			return false;
		}
	}
	return false;
}

std::string format_target_label(const manaclub::rules::MatchState& state,
								const manaclub::rules::Target& t)
{
	if (t.kind == manaclub::rules::TargetKind::none)
		return "";
	if (t.kind == manaclub::rules::TargetKind::player)
		return "p" + std::to_string(t.id);
	if (t.kind == manaclub::rules::TargetKind::permanent)
	{
		if (const auto* p = manaclub::rules::find_permanent(state, t.id))
		{
			return p->card_id + "#" + std::to_string(t.id);
		}
		return "perm#" + std::to_string(t.id);
	}
	if (t.kind == manaclub::rules::TargetKind::stack_item)
	{
		for (const auto& si : state.stack)
		{
			if (si.stack_id == t.id)
			{
				return "stack(" + si.card_id + ")";
			}
		}
		return "stack#" + std::to_string(t.id);
	}
	if (const auto gy_idx = manaclub::rules::find_graveyard_target_index(state, 0, t.id))
	{
		return "gy(" + state.players[0].graveyard[*gy_idx] + ")";
	}
	return "gy#" + std::to_string(t.id);
}

std::string format_puzzle_action_label(const manaclub::rules::MatchState& state,
									   const manaclub::rules::AiDecision& d)
{
	switch (d.kind)
	{
	case manaclub::rules::AiActionKind::pass:
		return "pass";
	case manaclub::rules::AiActionKind::play_land:
		return "play " + (d.hand_index < state.players[0].hand.size()
							  ? state.players[0].hand[d.hand_index]
							  : std::string("land"));
	case manaclub::rules::AiActionKind::cast_spell:
	case manaclub::rules::AiActionKind::cast_flashback:
	{
		const bool fb = (d.kind == manaclub::rules::AiActionKind::cast_flashback);
		const std::string cid =
			fb ? (d.graveyard_index < state.players[0].graveyard.size()
					  ? state.players[0].graveyard[d.graveyard_index]
					  : std::string("spell"))
			   : (d.hand_index < state.players[0].hand.size() ? state.players[0].hand[d.hand_index]
															  : std::string("spell"));
		std::string out = (fb ? "flashback " : "cast ") + cid;
		if (d.chosen_mode >= 0)
			out += "[m" + std::to_string(d.chosen_mode) + "]";
		if (d.chosen_x > 0)
			out += "[X=" + std::to_string(d.chosen_x) + "]";
		if (d.additional_cost_perm_id > 0)
		{
			if (const auto* p = manaclub::rules::find_permanent(state, d.additional_cost_perm_id))
			{
				out += "[sac:" + p->card_id + "]";
			}
		}
		if (d.additional_cost_hand_index.has_value() &&
			*d.additional_cost_hand_index < state.players[0].hand.size())
		{
			out += "[disc:" + state.players[0].hand[*d.additional_cost_hand_index] + "]";
		}
		if (d.target.kind != manaclub::rules::TargetKind::none)
		{
			out += "->" + format_target_label(state, d.target);
		}
		if (d.secondary_target.kind != manaclub::rules::TargetKind::none)
		{
			out += "," + format_target_label(state, d.secondary_target);
		}
		return out;
	}
	case manaclub::rules::AiActionKind::cycle_card:
		return "cycle " + (d.hand_index < state.players[0].hand.size()
							   ? state.players[0].hand[d.hand_index]
							   : std::string("card"));
	case manaclub::rules::AiActionKind::activate_equip:
	{
		const auto* eq = manaclub::rules::find_permanent(state, d.perm_id);
		return "equip " + (eq ? eq->card_id : std::string("eq")) + "->" +
			   format_target_label(state, d.target);
	}
	case manaclub::rules::AiActionKind::activate_ability:
	{
		const auto* perm = manaclub::rules::find_permanent(state, d.perm_id);
		std::string out = "activate " + (perm ? perm->card_id : std::string("perm")) + "[" +
						  std::to_string(d.ability_index) + "]";
		if (d.target.kind != manaclub::rules::TargetKind::none)
		{
			out += "->" + format_target_label(state, d.target);
		}
		return out;
	}
	case manaclub::rules::AiActionKind::declare_attackers:
	{
		std::string out = "attack[";
		for (std::size_t i = 0; i < d.attackers.size(); ++i)
		{
			if (i > 0)
				out.push_back(',');
			if (const auto* p = manaclub::rules::find_permanent(state, d.attackers[i]))
			{
				out.append(p->card_id);
			}
			else
			{
				append_i64(out, d.attackers[i]);
			}
		}
		out.push_back(']');
		return out;
	}
	case manaclub::rules::AiActionKind::declare_blockers:
	{
		std::string out = "block[";
		for (std::size_t i = 0; i < d.blocks.size(); ++i)
		{
			if (i > 0)
				out.push_back(',');
			const auto* bp = manaclub::rules::find_permanent(state, d.blocks[i].blocker_id);
			const auto* ap = manaclub::rules::find_permanent(state, d.blocks[i].attacker_id);
			out.append(bp ? bp->card_id : std::to_string(d.blocks[i].blocker_id));
			out.append("->");
			out.append(ap ? ap->card_id : std::to_string(d.blocks[i].attacker_id));
		}
		out.push_back(']');
		return out;
	}
	case manaclub::rules::AiActionKind::order_blockers:
		return "order_blockers";
	case manaclub::rules::AiActionKind::choose_trigger_target:
		return "trigger->" + format_target_label(state, d.target);
	case manaclub::rules::AiActionKind::scry_choice:
		return d.scry_put_on_bottom ? "scry_bottom" : "scry_keep";
	case manaclub::rules::AiActionKind::forced_discard:
	case manaclub::rules::AiActionKind::discard_card:
		return "discard " + (d.hand_index < state.players[0].hand.size()
								 ? state.players[0].hand[d.hand_index]
								 : std::string("card"));
	case manaclub::rules::AiActionKind::forced_sacrifice:
	{
		const auto* perm = manaclub::rules::find_permanent(state, d.perm_id);
		return "sacrifice " + (perm ? perm->card_id : std::to_string(d.perm_id));
	}
	case manaclub::rules::AiActionKind::land_fetch:
		return std::string("fetch ") + manaclub::rules::to_char(d.land_fetch_color);
	case manaclub::rules::AiActionKind::mulligan:
		return "mulligan";
	case manaclub::rules::AiActionKind::keep:
		return "keep";
	case manaclub::rules::AiActionKind::bottom_card:
		return "bottom";
	}
	return "pass";
}

bool is_auto_tappable_mana_ability(const manaclub::rules::CardDef& def,
								   const manaclub::rules::ActivatedAbilityDef& ab)
{
	if (def.type != manaclub::rules::CardType::land || !manaclub::rules::is_pure_mana_ability(ab) ||
		ab.sacrifice_self || !ab.tap || !ab.mana_cost.empty() || ab.charge_cost != 0 ||
		ab.once_per_turn)
	{
		return false;
	}
	if (ab.effects.size() != 1)
	{
		return false;
	}
	const auto& eff = ab.effects[0];
	if (eff.kind != manaclub::rules::EffectKind::add_mana || eff.amount != 1 || eff.use_x ||
		!eff.mana_color.has_value())
	{
		return false;
	}
	return manaclub::rules::card_produces_color(def, *eff.mana_color);
}

bool effects_require_any_target(const std::vector<manaclub::rules::SpellEffect>& effects) noexcept
{
	for (const auto& eff : effects)
	{
		if (manaclub::rules::effect_requires_target(eff))
		{
			return true;
		}
	}
	return false;
}

std::vector<int> build_x_candidates(int max_x)
{
	std::vector<int> xs;
	if (max_x <= 0)
	{
		xs.push_back(0);
		return xs;
	}
	std::set<int> uniq;
	if (max_x <= 5)
	{
		for (int x = max_x; x >= 1; --x)
		{
			if (uniq.insert(x).second)
				xs.push_back(x);
		}
	}
	else
	{
		for (const int x : {max_x, max_x - 1, max_x - 2, max_x / 2, 1})
		{
			if (x >= 1 && x <= max_x && uniq.insert(x).second)
			{
				xs.push_back(x);
			}
		}
	}
	return xs;
}

std::vector<manaclub::rules::AiDecision>
enumerate_player_actions(const manaclub::rules::MatchState& state,
						 const manaclub::rules::CardCatalog& catalog,
						 manaclub::rules::MatchState& scratch)
{
	std::vector<manaclub::rules::AiDecision> actions;

	auto push_if_legal = [&](manaclub::rules::AiDecision dec)
	{
		manaclub::rules::copy_for_sim(state, scratch);
		scratch.record_commands = false;
		if (manaclub::rules::apply_ai_decision(scratch, catalog, 0, dec))
		{
			actions.push_back(std::move(dec));
		}
	};

	if (manaclub::rules::needs_scry_choice(state))
	{
		manaclub::rules::AiDecision keep_d;
		keep_d.kind = manaclub::rules::AiActionKind::scry_choice;
		keep_d.scry_put_on_bottom = false;
		actions.push_back(keep_d);

		manaclub::rules::AiDecision bot_d;
		bot_d.kind = manaclub::rules::AiActionKind::scry_choice;
		bot_d.scry_put_on_bottom = true;
		actions.push_back(bot_d);
		return actions;
	}
	if (manaclub::rules::needs_forced_discard(state))
	{
		std::set<std::string> seen;
		for (std::size_t i = 0; i < state.players[0].hand.size(); ++i)
		{
			if (seen.insert(state.players[0].hand[i]).second)
			{
				manaclub::rules::AiDecision d;
				d.kind = manaclub::rules::AiActionKind::forced_discard;
				d.hand_index = i;
				push_if_legal(std::move(d));
			}
		}
		return actions;
	}
	if (manaclub::rules::needs_forced_sacrifice(state, catalog))
	{
		std::set<std::string> seen;
		for (const auto& perm : state.battlefield)
		{
			if (perm.controller != 0)
				continue;
			const auto* def = catalog.find(perm.card_id);
			if (def == nullptr || def->type != manaclub::rules::CardType::creature)
				continue;
			if (seen.insert(permanent_sig(state, perm, true)).second)
			{
				manaclub::rules::AiDecision d;
				d.kind = manaclub::rules::AiActionKind::forced_sacrifice;
				d.perm_id = perm.instance_id;
				push_if_legal(std::move(d));
			}
		}
		return actions;
	}
	if (manaclub::rules::needs_land_fetch(state))
	{
		std::set<manaclub::rules::ManaColor> seen;
		for (const auto col : state.pending_land_fetch()->available_colors)
		{
			if (seen.insert(col).second)
			{
				manaclub::rules::AiDecision d;
				d.kind = manaclub::rules::AiActionKind::land_fetch;
				d.land_fetch_color = col;
				push_if_legal(std::move(d));
			}
		}
		return actions;
	}
	if (manaclub::rules::needs_trigger_target(state))
	{
		const auto targets = manaclub::rules::legal_targets_for_pending_trigger(
			state, catalog, state.pending_triggers.front());
		if (targets.empty())
		{
			manaclub::rules::AiDecision d;
			d.kind = manaclub::rules::AiActionKind::choose_trigger_target;
			push_if_legal(std::move(d));
		}
		else
		{
			std::set<std::string> seen;
			for (const auto& t : targets)
			{
				if (seen.insert(target_sig(state, t, 0)).second)
				{
					manaclub::rules::AiDecision d;
					d.kind = manaclub::rules::AiActionKind::choose_trigger_target;
					d.target = t;
					push_if_legal(std::move(d));
				}
			}
		}
		return actions;
	}
	if (manaclub::rules::needs_cleanup_discard(state))
	{
		std::set<std::string> seen;
		for (std::size_t i = 0; i < state.players[0].hand.size(); ++i)
		{
			if (seen.insert(state.players[0].hand[i]).second)
			{
				manaclub::rules::AiDecision d;
				d.kind = manaclub::rules::AiActionKind::discard_card;
				d.hand_index = i;
				push_if_legal(std::move(d));
			}
		}
		return actions;
	}
	if (manaclub::rules::needs_blocker_order(state))
	{
		constexpr std::size_t k_max_blocker_order_actions = 48u;
		const bool can_dedup_sym = state.stack.empty() && state.pending_triggers.empty();

		struct BlockGroup
		{
			int attacker_id = 0;
			bool unordered = false;
			std::vector<int> blocker_ids;
		};
		std::vector<BlockGroup> groups;
		for (const auto& ba : state.combat.blocks)
		{
			auto git = std::find_if(groups.begin(), groups.end(), [&](const BlockGroup& g)
									{ return g.attacker_id == ba.attacker_id; });
			if (git == groups.end())
			{
				BlockGroup g;
				g.attacker_id = ba.attacker_id;
				g.unordered = contains_perm_id(state.combat.unordered_attackers, ba.attacker_id);
				g.blocker_ids.push_back(ba.blocker_id);
				groups.push_back(std::move(g));
			}
			else
			{
				git->blocker_ids.push_back(ba.blocker_id);
			}
		}

		auto build_order_key = [&](const std::vector<manaclub::rules::BlockAssignment>& blocks)
		{
			std::vector<int> g_atks;
			std::vector<std::string> gkeys;
			for (const auto& ba : blocks)
			{
				const auto it = std::find(g_atks.begin(), g_atks.end(), ba.attacker_id);
				const auto* bp = manaclub::rules::find_permanent(state, ba.blocker_id);
				const std::string bsig = can_dedup_sym
											 ? (bp ? permanent_symmetry_sig(state, *bp) : "missing")
											 : std::to_string(ba.blocker_id);
				if (it == g_atks.end())
				{
					g_atks.push_back(ba.attacker_id);
					const auto* ap = manaclub::rules::find_permanent(state, ba.attacker_id);
					const std::string asig =
						can_dedup_sym ? (ap ? permanent_symmetry_sig(state, *ap) : "missing")
									  : std::to_string(ba.attacker_id);
					gkeys.push_back(asig + "<-[" + bsig);
				}
				else
				{
					gkeys[static_cast<std::size_t>(it - g_atks.begin())] += "," + bsig;
				}
			}
			for (std::string& gk : gkeys)
				gk.push_back(']');
			std::sort(gkeys.begin(), gkeys.end());
			return gkeys;
		};

		std::set<std::vector<std::string>> seen_orders;
		auto add_order = [&](std::vector<manaclub::rules::BlockAssignment> ordered)
		{
			if (actions.size() >= k_max_blocker_order_actions)
				return;
			std::vector<std::string> key = build_order_key(ordered);
			if (!seen_orders.insert(std::move(key)).second)
				return;
			manaclub::rules::AiDecision dec;
			dec.kind = manaclub::rules::AiActionKind::order_blockers;
			dec.blocks = std::move(ordered);
			push_if_legal(std::move(dec));
		};

		const auto master_ord = manaclub::rules::choose_ai_action(
			state, catalog, 0, manaclub::rules::AiDifficulty::master);
		if (master_ord.kind == manaclub::rules::AiActionKind::order_blockers)
		{
			add_order(master_ord.blocks);
		}

		std::vector<std::vector<std::vector<int>>> group_perms(groups.size());
		for (std::size_t gi = 0; gi < groups.size(); ++gi)
		{
			const BlockGroup& g = groups[gi];
			if (!g.unordered || g.blocker_ids.size() < 2u)
			{
				group_perms[gi].push_back(g.blocker_ids);
				continue;
			}
			std::vector<std::pair<std::string, int>> items;
			items.reserve(g.blocker_ids.size());
			for (const int bid : g.blocker_ids)
			{
				const auto* bp = manaclub::rules::find_permanent(state, bid);
				std::string sig = can_dedup_sym
									  ? (bp ? permanent_symmetry_sig(state, *bp) : "missing")
									  : std::to_string(bid);
				items.emplace_back(std::move(sig), bid);
			}
			std::sort(items.begin(), items.end());
			std::vector<bool> used(items.size(), false);
			std::vector<int> cur;
			cur.reserve(items.size());
			std::function<void()> permute = [&]()
			{
				if (group_perms[gi].size() >= k_max_blocker_order_actions)
					return;
				if (cur.size() == items.size())
				{
					group_perms[gi].push_back(cur);
					return;
				}
				for (std::size_t idx = 0; idx < items.size(); ++idx)
				{
					if (used[idx])
						continue;
					if (idx > 0 && !used[idx - 1] && items[idx].first == items[idx - 1].first)
						continue;
					used[idx] = true;
					cur.push_back(items[idx].second);
					permute();
					cur.pop_back();
					used[idx] = false;
					if (group_perms[gi].size() >= k_max_blocker_order_actions)
						return;
				}
			};
			permute();
		}

		std::vector<manaclub::rules::BlockAssignment> assembled;
		assembled.reserve(state.combat.blocks.size());
		std::function<void(std::size_t)> combine = [&](std::size_t gi)
		{
			if (actions.size() >= k_max_blocker_order_actions)
				return;
			if (gi == groups.size())
			{
				add_order(assembled);
				return;
			}
			const std::size_t saved_size = assembled.size();
			for (const auto& perm : group_perms[gi])
			{
				for (const int bid : perm)
				{
					assembled.push_back(
						manaclub::rules::BlockAssignment{bid, groups[gi].attacker_id});
				}
				combine(gi + 1);
				assembled.resize(saved_size);
				if (actions.size() >= k_max_blocker_order_actions)
					return;
			}
		};
		combine(0);
		return actions;
	}
	if (manaclub::rules::needs_attacker_declaration(state))
	{
		struct AtkCand
		{
			int id = 0;
			int damage_potential = 0;
			bool evasive = false;
			bool has_attack_trigger = false;
		};
		std::vector<AtkCand> cands;
		for (const auto& perm : state.battlefield)
		{
			if (!manaclub::rules::can_attack(state, perm, catalog))
				continue;
			const auto es = manaclub::rules::effective_stats(state, perm, catalog);
			const auto* def = catalog.find(perm.card_id);
			const int mult = es.keywords.has(manaclub::rules::Keyword::double_strike) ? 2 : 1;
			bool atk_trig = false;
			if (def != nullptr)
			{
				for (const auto& tr : def->triggers)
				{
					if (tr.event == manaclub::rules::TriggerEvent::when_attacks ||
						tr.event == manaclub::rules::TriggerEvent::when_deals_combat_damage)
					{
						atk_trig = true;
						break;
					}
				}
			}
			const bool evasive = es.keywords.has(manaclub::rules::Keyword::flying) ||
								 es.keywords.has(manaclub::rules::Keyword::menace) ||
								 es.keywords.has(manaclub::rules::Keyword::trample);
			cands.push_back(
				AtkCand{perm.instance_id, std::max(0, es.power) * mult, evasive, atk_trig});
		}

		std::set<std::vector<int>> seen_sets;
		auto add_set = [&](std::vector<int> ids)
		{
			std::sort(ids.begin(), ids.end());
			if (seen_sets.insert(ids).second)
			{
				manaclub::rules::AiDecision d;
				d.kind = manaclub::rules::AiActionKind::declare_attackers;
				d.attackers = std::move(ids);
				actions.push_back(std::move(d));
			}
		};

		std::vector<int> all_ids;
		std::vector<int> pos_ids;
		std::vector<int> evasive_ids;
		for (const AtkCand& c : cands)
		{
			all_ids.push_back(c.id);
			if (c.damage_potential > 0 || c.has_attack_trigger)
				pos_ids.push_back(c.id);
			if (c.evasive && (c.damage_potential > 0 || c.has_attack_trigger))
				evasive_ids.push_back(c.id);
		}
		add_set(all_ids);
		add_set({});
		if (!pos_ids.empty())
			add_set(pos_ids);
		if (!evasive_ids.empty())
			add_set(evasive_ids);

		if (cands.size() <= 4u)
		{
			const std::size_t masks = std::size_t{1} << cands.size();
			for (std::size_t mask = 0; mask < masks; ++mask)
			{
				std::vector<int> sub;
				for (std::size_t b = 0; b < cands.size(); ++b)
				{
					if ((mask & (std::size_t{1} << b)) != 0u)
						sub.push_back(cands[b].id);
				}
				add_set(std::move(sub));
			}
		}
		else
		{
			std::sort(cands.begin(), cands.end(),
					  [](const AtkCand& a, const AtkCand& b)
					  {
						  if (a.damage_potential != b.damage_potential)
							  return a.damage_potential > b.damage_potential;
						  return a.id < b.id;
					  });
			std::vector<int> prefix;
			for (std::size_t i = 0; i < std::min<std::size_t>(4u, cands.size()); ++i)
			{
				prefix.push_back(cands[i].id);
				add_set(prefix);
			}
			for (std::size_t i = 0; i < std::min<std::size_t>(6u, cands.size()); ++i)
			{
				add_set({cands[i].id});
				std::vector<int> drop_one;
				for (std::size_t j = 0; j < cands.size(); ++j)
				{
					if (j != i)
						drop_one.push_back(cands[j].id);
				}
				add_set(std::move(drop_one));
			}
		}
		return actions;
	}
	if (manaclub::rules::needs_blocker_declaration(state))
	{
		constexpr std::size_t k_max_blocker_assignments = 96u;
		const bool can_dedup_sym = state.stack.empty() && state.pending_triggers.empty();

		struct AtkInfo
		{
			int id = 0;
			bool menace = false;
		};
		struct BlkInfo
		{
			int id = 0;
			std::uint64_t can_block_mask = 0u;
			std::string sym_sig;
		};
		std::vector<AtkInfo> atks;
		for (const int atk_id : state.combat.attackers)
		{
			const auto* atk = manaclub::rules::find_permanent(state, atk_id);
			if (atk == nullptr)
				continue;
			const auto atk_es = manaclub::rules::effective_stats(state, *atk, catalog);
			atks.push_back(AtkInfo{atk_id, atk_es.keywords.has(manaclub::rules::Keyword::menace)});
		}
		std::vector<BlkInfo> blks;
		for (const auto& perm : state.battlefield)
		{
			if (perm.controller != 0 || perm.tapped)
				continue;
			std::uint64_t mask = 0u;
			bool blocks_any = false;
			for (std::size_t ai = 0; ai < atks.size(); ++ai)
			{
				const auto* atk = manaclub::rules::find_permanent(state, atks[ai].id);
				if (atk != nullptr && manaclub::rules::can_block(state, perm, *atk, catalog))
				{
					blocks_any = true;
					if (ai < 64u)
						mask |= (std::uint64_t{1} << ai);
				}
			}
			if (!blocks_any)
				continue;
			blks.push_back(BlkInfo{perm.instance_id, mask,
								   can_dedup_sym ? permanent_symmetry_sig(state, perm)
												 : std::to_string(perm.instance_id)});
		}

		std::set<std::vector<std::string>> seen_blocks;
		auto add_blocks = [&](std::vector<manaclub::rules::BlockAssignment> blocks)
		{
			if (actions.size() >= k_max_blocker_assignments)
				return;
			std::vector<std::string> key;
			key.reserve(blocks.size());
			for (const auto& ba : blocks)
			{
				key.push_back(std::to_string(ba.blocker_id) + "->" +
							  std::to_string(ba.attacker_id));
			}
			std::sort(key.begin(), key.end());
			if (!seen_blocks.insert(std::move(key)).second)
				return;
			manaclub::rules::AiDecision dec;
			dec.kind = manaclub::rules::AiActionKind::declare_blockers;
			dec.blocks = std::move(blocks);
			push_if_legal(std::move(dec));
		};

		add_blocks({});
		const auto master_blk = manaclub::rules::choose_ai_action(
			state, catalog, 0, manaclub::rules::AiDifficulty::master);
		if (master_blk.kind == manaclub::rules::AiActionKind::declare_blockers)
		{
			add_blocks(master_blk.blocks);
		}
		for (std::size_t ai = 0; ai < atks.size() && actions.size() < k_max_blocker_assignments;
			 ++ai)
		{
			std::vector<std::size_t> legal_bi;
			for (std::size_t bi = 0; bi < blks.size(); ++bi)
			{
				if (ai < 64u && (blks[bi].can_block_mask & (std::uint64_t{1} << ai)) != 0u)
					legal_bi.push_back(bi);
			}
			if (!atks[ai].menace)
			{
				for (const std::size_t bi : legal_bi)
				{
					add_blocks({{blks[bi].id, atks[ai].id}});
				}
			}
			for (std::size_t i = 0;
				 i < legal_bi.size() && actions.size() < k_max_blocker_assignments; ++i)
			{
				for (std::size_t j = i + 1;
					 j < legal_bi.size() && actions.size() < k_max_blocker_assignments; ++j)
				{
					add_blocks({{blks[legal_bi[i]].id, atks[ai].id},
								{blks[legal_bi[j]].id, atks[ai].id}});
				}
			}
		}
		return actions;
	}

	const auto& p0 = state.players[0];

	// Play lands.
	{
		std::set<std::string> seen_lands;
		for (std::size_t i = 0; i < p0.hand.size(); ++i)
		{
			if (!manaclub::rules::can_play_land(state, catalog, 0, i))
				continue;
			if (seen_lands.insert(p0.hand[i]).second)
			{
				manaclub::rules::AiDecision d;
				d.kind = manaclub::rules::AiActionKind::play_land;
				d.hand_index = i;
				push_if_legal(std::move(d));
			}
		}
	}

	auto emit_cast_variants =
		[&](bool is_flashback, std::size_t zone_idx, const std::string& card_id)
	{
		const auto* def = catalog.find(card_id);
		if (def == nullptr)
			return;
		struct AddCostOpt
		{
			int perm_id = 0;
			std::optional<std::size_t> hand_idx;
		};
		std::vector<AddCostOpt> add_costs;
		if (def->additional_cost.kind == manaclub::rules::AdditionalCostKind::sacrifice_creature)
		{
			std::set<std::string> seen_sac;
			for (const auto& perm : state.battlefield)
			{
				if (perm.controller != 0)
					continue;
				const auto* pdef = catalog.find(perm.card_id);
				if (pdef == nullptr || pdef->type != manaclub::rules::CardType::creature)
					continue;
				if (seen_sac.insert(permanent_sig(state, perm, true)).second)
				{
					add_costs.push_back(AddCostOpt{perm.instance_id, std::nullopt});
				}
			}
			if (add_costs.empty())
				return;
		}
		else if (def->additional_cost.kind == manaclub::rules::AdditionalCostKind::discard_card)
		{
			std::set<std::string> seen_disc;
			for (std::size_t h = 0; h < p0.hand.size(); ++h)
			{
				if (!is_flashback && h == zone_idx)
					continue;
				if (seen_disc.insert(p0.hand[h]).second)
				{
					add_costs.push_back(AddCostOpt{0, h});
				}
			}
			if (add_costs.empty())
				return;
		}
		else
		{
			add_costs.push_back(AddCostOpt{});
		}

		const int mode_count = static_cast<int>(def->modal_options.size());
		const int mode_start = mode_count > 0 ? 0 : -1;
		const int mode_end = mode_count > 0 ? mode_count : 0;

		for (int mode = mode_start; mode < mode_end; ++mode)
		{
			std::vector<manaclub::rules::Target> targets;
			bool needs_target = false;
			if (mode >= 0)
			{
				const auto& opt = def->modal_options[static_cast<std::size_t>(mode)];
				targets = manaclub::rules::legal_targets_for_mode(state, catalog, 0, *def, mode);
				needs_target = effects_require_any_target(opt.effects);
			}
			else
			{
				targets = manaclub::rules::legal_targets_for_card(state, catalog, 0, *def);
				needs_target = def->is_aura || effects_require_any_target(def->effects);
			}
			if (targets.empty())
			{
				if (needs_target)
					continue;
				targets.push_back(manaclub::rules::Target{});
			}

			std::set<std::string> seen_prim;
			for (const auto& prim : targets)
			{
				if (!seen_prim.insert(target_sig(state, prim, 0)).second)
					continue;
				std::vector<manaclub::rules::Target> secondaries;
				if (mode >= 0)
				{
					if (manaclub::rules::mode_requires_secondary_target(*def, mode))
					{
						secondaries = manaclub::rules::legal_secondary_targets_for_mode(
							state, catalog, 0, *def, mode, prim);
						if (secondaries.empty())
							continue;
					}
					else
					{
						secondaries.push_back(manaclub::rules::Target{});
					}
				}
				else if (manaclub::rules::spell_requires_secondary_target(*def))
				{
					secondaries = manaclub::rules::legal_secondary_targets_for_card(state, catalog,
																					0, *def, prim);
					if (secondaries.empty())
						continue;
				}
				else
				{
					secondaries.push_back(manaclub::rules::Target{});
				}

				std::set<std::string> seen_sec;
				for (const auto& sec : secondaries)
				{
					if (!seen_sec.insert(target_sig(state, sec, 0)).second)
						continue;
					const std::vector<int> xs =
						def->has_x_cost ? build_x_candidates(manaclub::rules::max_affordable_x(
											  state, catalog, 0, zone_idx, prim, is_flashback, sec))
										: std::vector<int>{0};
					for (const int x_val : xs)
					{
						for (const AddCostOpt& ac : add_costs)
						{
							manaclub::rules::AiDecision d;
							d.kind = is_flashback ? manaclub::rules::AiActionKind::cast_flashback
												  : manaclub::rules::AiActionKind::cast_spell;
							if (is_flashback)
								d.graveyard_index = zone_idx;
							else
								d.hand_index = zone_idx;
							d.chosen_mode = mode;
							d.chosen_x = x_val;
							d.target = prim;
							d.secondary_target = sec;
							d.additional_cost_perm_id = ac.perm_id;
							d.additional_cost_hand_index = ac.hand_idx;
							push_if_legal(std::move(d));
						}
					}
				}
			}
		}
	};

	// Cast from hand.
	{
		std::set<std::string> seen_cast;
		for (std::size_t i = 0; i < p0.hand.size(); ++i)
		{
			if (!manaclub::rules::can_cast_card(state, catalog, 0, i))
				continue;
			if (seen_cast.insert(p0.hand[i]).second)
			{
				emit_cast_variants(false, i, p0.hand[i]);
			}
		}
	}
	// Cast flashback from graveyard.
	{
		std::set<std::string> seen_fb;
		for (std::size_t i = 0; i < p0.graveyard.size(); ++i)
		{
			if (!manaclub::rules::can_cast_flashback(state, catalog, 0, i))
				continue;
			if (seen_fb.insert(p0.graveyard[i]).second)
			{
				emit_cast_variants(true, i, p0.graveyard[i]);
			}
		}
	}
	// Activate equip.
	{
		std::set<std::string> seen_equip;
		for (const auto& eq : state.battlefield)
		{
			if (eq.controller != 0)
				continue;
			const auto* eq_def = catalog.find(eq.card_id);
			if (eq_def == nullptr || !eq_def->is_equipment)
				continue;
			for (const auto& host : state.battlefield)
			{
				if (host.controller != 0 || eq.attached_to == host.instance_id)
					continue;
				if (!manaclub::rules::can_activate_equip(state, catalog, 0, eq.instance_id,
														 host.instance_id))
					continue;
				const std::string key =
					permanent_sig(state, eq, true) + "->" + permanent_sig(state, host, true);
				if (seen_equip.insert(key).second)
				{
					manaclub::rules::AiDecision d;
					d.kind = manaclub::rules::AiActionKind::activate_equip;
					d.perm_id = eq.instance_id;
					d.target = manaclub::rules::Target{manaclub::rules::TargetKind::permanent,
													   host.instance_id};
					push_if_legal(std::move(d));
				}
			}
		}
	}
	// Activate non-trivial abilities.
	{
		for (const auto& perm : state.battlefield)
		{
			if (perm.controller != 0)
				continue;
			const auto* def = catalog.find(perm.card_id);
			if (def == nullptr)
				continue;
			for (std::size_t ab_idx = 0; ab_idx < def->activated_abilities.size(); ++ab_idx)
			{
				const auto& ab = def->activated_abilities[ab_idx];
				if (is_auto_tappable_mana_ability(*def, ab))
					continue;
				if (!manaclub::rules::can_activate_ability(state, catalog, 0, perm.instance_id,
														   ab_idx))
					continue;
				auto targets = manaclub::rules::legal_targets_for_ability(state, catalog, 0,
																		  perm.instance_id, ab_idx);
				if (targets.empty())
				{
					if (effects_require_any_target(ab.effects))
						continue;
					targets.push_back(manaclub::rules::Target{});
				}
				std::set<std::string> seen_tgt;
				for (const auto& t : targets)
				{
					if (seen_tgt.insert(target_sig(state, t, 0)).second)
					{
						manaclub::rules::AiDecision d;
						d.kind = manaclub::rules::AiActionKind::activate_ability;
						d.perm_id = perm.instance_id;
						d.ability_index = ab_idx;
						d.target = t;
						push_if_legal(std::move(d));
					}
				}
			}
		}
	}
	// Cycle cards.
	{
		std::set<std::string> seen_cyc;
		for (std::size_t i = 0; i < p0.hand.size(); ++i)
		{
			if (!manaclub::rules::can_cycle_card(state, catalog, 0, i))
				continue;
			if (seen_cyc.insert(p0.hand[i]).second)
			{
				manaclub::rules::AiDecision d;
				d.kind = manaclub::rules::AiActionKind::cycle_card;
				d.hand_index = i;
				push_if_legal(std::move(d));
			}
		}
	}

	manaclub::rules::AiDecision pass_d;
	pass_d.kind = manaclub::rules::AiActionKind::pass;
	actions.push_back(std::move(pass_d));
	return actions;
}

int score_puzzle_state(const manaclub::rules::MatchState& state,
					   const manaclub::rules::CardCatalog& catalog,
					   const manaclub::world::PuzzleDef& puzzle, int start_opp_life,
					   std::size_t start_opp_lib, int depth) noexcept
{
	if (is_puzzle_win(state, puzzle))
	{
		return 1000000 - depth * 10;
	}
	int score = 0;
	if (puzzle.goal == manaclub::rules::PuzzleGoal::survive)
	{
		score += state.players[0].life * 150;
		score += (state.turn_number - 1) * 200;
		if (state.combat.prevent_combat_damage)
			score += 500;
		for (const auto& si : state.stack)
		{
			if (si.controller == 1 && si.target.kind == manaclub::rules::TargetKind::player &&
				si.target.id == 0)
			{
				score -= 300;
			}
		}
		int opp_threat = 0;
		for (const auto& perm : state.battlefield)
		{
			const auto es = manaclub::rules::effective_stats(state, perm, catalog);
			const auto* def = catalog.find(perm.card_id);
			if (def == nullptr || def->type != manaclub::rules::CardType::creature)
				continue;
			if (perm.controller == 1)
			{
				const int mult = es.keywords.has(manaclub::rules::Keyword::double_strike) ? 2 : 1;
				const int eff_p = std::max(0, es.power) * mult;
				if (!state.combat.prevent_combat_damage && !perm.tapped)
					opp_threat += eff_p;
				score -= eff_p * 40;
			}
			else
			{
				score += perm.shield_counters * 60;
				if (!perm.tapped)
					score += 40;
				if (es.keywords.has(manaclub::rules::Keyword::indestructible))
					score += 30;
			}
		}
		score -= opp_threat * 80;
		score += static_cast<int>(state.players[0].hand.size()) * 15;
		score -= depth * 6;
		return score;
	}

	const int opp_life_drop = start_opp_life - state.players[1].life;
	const int opp_milled =
		static_cast<int>(start_opp_lib) - static_cast<int>(state.players[1].library.size());
	score += opp_life_drop * 120;
	score += opp_milled * 90;
	if (state.players[1].library.empty())
		score += 15000;

	int my_atk_power = 0;
	int opp_blockers = 0;
	int opp_blocker_tough = 0;
	for (const auto& perm : state.battlefield)
	{
		if (perm.controller == 0)
		{
			if (perm.saga_lore_counters > 0)
				score += 120;
			score += perm.plus_one_counters * 15;
			score += perm.shield_counters * 10;
			const auto* def = catalog.find(perm.card_id);
			if (def != nullptr && def->type == manaclub::rules::CardType::creature)
			{
				const auto es = manaclub::rules::effective_stats(state, perm, catalog);
				const int mult = es.keywords.has(manaclub::rules::Keyword::double_strike) ? 2 : 1;
				if (manaclub::rules::can_attack(state, perm, catalog) ||
					contains_perm_id(state.combat.attackers, perm.instance_id))
				{
					my_atk_power += std::max(0, es.power) * mult;
					if (es.keywords.has(manaclub::rules::Keyword::flying) ||
						es.keywords.has(manaclub::rules::Keyword::trample) ||
						es.keywords.has(manaclub::rules::Keyword::menace))
					{
						my_atk_power += 1;
					}
				}
			}
		}
		else
		{
			const auto* def = catalog.find(perm.card_id);
			if (def != nullptr && def->type == manaclub::rules::CardType::creature)
			{
				const auto es = manaclub::rules::effective_stats(state, perm, catalog);
				if (!perm.tapped && !es.keywords.has(manaclub::rules::Keyword::cant_block))
				{
					++opp_blockers;
					opp_blocker_tough += std::max(0, es.toughness);
				}
			}
		}
	}
	score += my_atk_power * 25;
	score -= opp_blockers * 30;
	score -= opp_blocker_tough * 6;
	score += std::min(state.players[0].life, 20) * 5;
	score += static_cast<int>(state.players[0].hand.size()) * 20;
	if (!state.stack.empty() && state.stack.back().controller == 0)
		score += 80;
	score -= (state.turn_number - 1) * 40;
	score += manaclub::rules::evaluate_board(state, catalog, 0) / 8;
	score -= depth * 8;
	return score;
}

std::vector<std::string> collapse_steps(const std::vector<std::string>& raw)
{
	std::vector<std::string> out;
	std::size_t i = 0;
	while (i < raw.size())
	{
		if (raw[i] == "pass")
		{
			std::size_t j = i + 1;
			while (j < raw.size() && raw[j] == "pass")
				++j;
			const std::size_t count = j - i;
			out.push_back(count > 1 ? ("pass x" + std::to_string(count)) : "pass");
			i = j;
		}
		else
		{
			out.push_back(raw[i]);
			++i;
		}
	}
	return out;
}

struct PuzzleOutcome
{
	std::string id;
	std::string name;
	std::string goal;
	bool solved = false;
	int par = 0;
	int nodes_explored = 0;
	std::vector<std::string> steps;
};

PuzzleOutcome solve_single_puzzle(const manaclub::world::PackData& pack,
								  const manaclub::world::PuzzleDef& puzzle,
								  const manaclub::rules::CardCatalog& catalog,
								  std::size_t max_nodes, std::uint64_t seed)
{
	PuzzleOutcome res;
	res.id = puzzle.id;
	res.name = puzzle.title;
	res.goal = std::string(manaclub::rules::to_string(puzzle.goal));
	res.par = puzzle.par_actions;

	manaclub::rules::PuzzleSpec spec = manaclub::world::to_rules_puzzle_spec(puzzle);
	spec.seed = seed;
	spec.max_creature_slots = std::max(1, pack.max_creature_slots);
	spec.max_support_slots = std::max(1, pack.max_support_slots);
	auto root = manaclub::rules::create_puzzle_match(spec, catalog);
	root.record_log = false;
	root.record_commands = false;

	if (!advance_opponent_and_forced(root, catalog, puzzle))
	{
		return res;
	}
	if (is_puzzle_win(root, puzzle))
	{
		res.solved = true;
		res.nodes_explored = 1;
		return res;
	}
	if (is_puzzle_dead_end(root, puzzle))
	{
		res.nodes_explored = 1;
		return res;
	}

	const int start_opp_life = root.players[1].life;
	const std::size_t start_opp_lib = root.players[1].library.size();
	const int clamped_turns = std::max(0, std::min(puzzle.turn_limit, 1024));
	const int max_depth = std::max(48, clamped_turns * 32);

	struct SearchNode
	{
		manaclub::rules::MatchState state;
		int score = 0;
		int depth = 0;
		int parent = -1;
		std::string action_label;
	};
	struct QueueEntry
	{
		int score = 0;
		int depth = 0;
		std::size_t node_id = 0;
	};
	struct QueueCmp
	{
		bool operator()(const QueueEntry& lhs, const QueueEntry& rhs) const noexcept
		{
			if (lhs.score != rhs.score)
				return lhs.score < rhs.score;
			if (lhs.depth != rhs.depth)
				return lhs.depth > rhs.depth;
			return lhs.node_id > rhs.node_id;
		}
	};

	const std::size_t max_stored_nodes =
		std::min<std::size_t>(std::max<std::size_t>(max_nodes, 1u) * 4u + 64u, 32768u);
	std::vector<SearchNode> nodes;
	nodes.reserve(std::min<std::size_t>(max_nodes, 2048u));
	std::priority_queue<QueueEntry, std::vector<QueueEntry>, QueueCmp> pq;
	std::unordered_map<StateHash, int, StateHashFn> visited;
	manaclub::rules::MatchState scratch;
	manaclub::rules::MatchState cur_state;
	manaclub::rules::MatchState next_state;

	SearchNode root_node;
	root_node.score = score_puzzle_state(root, catalog, puzzle, start_opp_life, start_opp_lib, 0);
	root_node.state = std::move(root);
	nodes.push_back(std::move(root_node));
	visited.emplace(hash_match_state(nodes[0].state), 0);
	pq.push(QueueEntry{nodes[0].score, 0, 0});

	std::size_t explored = 0u;
	while (!pq.empty() && explored < max_nodes)
	{
		const QueueEntry qe = pq.top();
		pq.pop();
		++explored;

		const std::size_t cur_idx = qe.node_id;
		const int cur_depth = nodes[cur_idx].depth;
		if (cur_depth >= max_depth)
			continue;

		manaclub::rules::copy_for_sim(nodes[cur_idx].state, cur_state);
		const auto legal = enumerate_player_actions(cur_state, catalog, scratch);

		for (const auto& dec : legal)
		{
			manaclub::rules::copy_for_sim(cur_state, next_state);
			next_state.record_commands = false;
			if (!manaclub::rules::apply_ai_decision(next_state, catalog, 0, dec))
				continue;
			if (!advance_opponent_and_forced(next_state, catalog, puzzle))
				continue;

			const std::string label = format_puzzle_action_label(cur_state, dec);
			if (is_puzzle_win(next_state, puzzle))
			{
				std::vector<std::string> raw;
				raw.push_back(label);
				int walk = static_cast<int>(cur_idx);
				while (walk >= 0 && nodes[static_cast<std::size_t>(walk)].parent >= 0)
				{
					raw.push_back(nodes[static_cast<std::size_t>(walk)].action_label);
					walk = nodes[static_cast<std::size_t>(walk)].parent;
				}
				std::reverse(raw.begin(), raw.end());
				res.solved = true;
				res.nodes_explored = static_cast<int>(explored);
				res.steps = collapse_steps(raw);
				return res;
			}
			if (is_puzzle_dead_end(next_state, puzzle))
				continue;

			if (nodes.size() >= max_stored_nodes)
				continue;

			const StateHash h = hash_match_state(next_state);
			const int next_depth = cur_depth + 1;
			const auto vit = visited.find(h);
			if (vit != visited.end() && vit->second <= next_depth)
				continue;
			visited[h] = next_depth;

			const int next_score = score_puzzle_state(next_state, catalog, puzzle, start_opp_life,
													  start_opp_lib, next_depth);
			const std::size_t new_idx = nodes.size();
			SearchNode child;
			manaclub::rules::copy_for_sim(next_state, child.state);
			child.score = next_score;
			child.depth = next_depth;
			child.parent = static_cast<int>(cur_idx);
			child.action_label = label;
			nodes.push_back(std::move(child));
			pq.push(QueueEntry{next_score, next_depth, new_idx});
		}
	}

	res.nodes_explored = static_cast<int>(explored);
	return res;
}

// -------------------------------------------------------------------------
// Quick balance simulator
// -------------------------------------------------------------------------

struct DeckBalanceEntry
{
	std::string id;
	std::string name;
	std::vector<std::string> expanded;
	int wins = 0;
	int losses = 0;
	int draws = 0;
};

std::vector<DeckBalanceEntry> select_balance_decks(const manaclub::world::PackData& pack,
												   const manaclub::rules::CardCatalog& catalog,
												   std::size_t max_decks)
{
	std::vector<DeckBalanceEntry> selected;
	std::set<std::string, std::less<>> used_ids;

	auto try_add = [&](const manaclub::world::DeckDef& deck)
	{
		if (selected.size() >= max_decks || !used_ids.insert(deck.id).second)
			return;
		std::vector<std::string> expanded = manaclub::world::expand_deck(deck);
		if (static_cast<int>(expanded.size()) < std::max(1, pack.min_deck_size))
			return;
		for (const std::string& cid : expanded)
		{
			if (catalog.find(cid) == nullptr)
				return;
		}
		DeckBalanceEntry entry;
		entry.id = deck.id;
		entry.name = deck.name;
		entry.expanded = std::move(expanded);
		selected.push_back(std::move(entry));
	};

	for (const std::string& sid : pack.starter_deck_ids)
	{
		if (const auto* d = manaclub::world::find_deck(pack, sid))
		{
			try_add(*d);
		}
	}
	for (const auto& d : pack.decks)
	{
		try_add(d);
	}
	return selected;
}

int play_single_balance_game(const std::vector<std::string>& deck0,
							 const std::vector<std::string>& deck1,
							 const manaclub::world::PackData& pack,
							 const manaclub::rules::CardCatalog& catalog, std::uint64_t seed)
{
	auto match = manaclub::rules::create_match(deck0, deck1, seed,
											   std::max(1, pack.max_creature_slots),
											   std::max(1, pack.max_support_slots));
	match.record_log = false;
	match.record_commands = false;

	const auto profile =
		manaclub::rules::AiProfile::from_difficulty(manaclub::rules::AiDifficulty::rookie);
	for (int step = 0; step < k_max_balance_steps_per_game; ++step)
	{
		if (manaclub::rules::match_over(match))
		{
			if (match.winner.has_value() && (*match.winner == 0 || *match.winner == 1))
			{
				return *match.winner;
			}
			return -1;
		}
		const int actor = resolve_actor(match);
		if (!manaclub::rules::step_ai(match, catalog, actor, nullptr,
									  manaclub::rules::AiDifficulty::rookie, &profile))
		{
			break;
		}
	}
	return -1;
}

// -------------------------------------------------------------------------
// Minimal starter pack scaffolder
// -------------------------------------------------------------------------

std::string title_case_slug(std::string_view slug)
{
	std::string out;
	out.reserve(slug.size());
	bool cap_next = true;
	for (const char ch : slug)
	{
		if (ch == '_' || ch == '-')
		{
			out.push_back(' ');
			cap_next = true;
			continue;
		}
		if (cap_next)
		{
			out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(ch))));
			cap_next = false;
		}
		else
		{
			out.push_back(ch);
		}
	}
	return out;
}

bool is_safe_display_name(std::string_view text) noexcept
{
	if (text.size() > k_max_display_name_bytes)
		return false;
	for (const char ch : text)
	{
		const auto uch = static_cast<unsigned char>(ch);
		if (uch < 0x20u || uch == 0x7Fu)
			return false;
	}
	return true;
}

std::string build_scaffold_pack_json(std::string_view pack_id, std::string_view display_name)
{
	labrador::JsonWriter w(true);
	w.begin_object();
	w.key("schema_version");
	w.integer(1);
	w.key("id");
	w.string(pack_id);
	w.key("display_name");
	w.string(display_name);
	w.key("author");
	w.string("Pack Author");
	w.key("version");
	w.string("0.1.0");
	w.key("description");
	w.string("Minimal starter pack scaffolded by ManaClub Studio.");
	w.key("icon");
	w.string("badge_hearth");
	w.key("currency_name");
	w.string("Coins");
	w.key("min_deck_size");
	w.integer(40);
	w.key("max_copies_per_card");
	w.integer(4);
	w.key("max_creature_slots");
	w.integer(4);
	w.key("max_support_slots");
	w.integer(4);
	w.key("starter_decks");
	w.begin_array();
	w.string("starter_vanguard");
	w.string("starter_ember");
	w.end_array();
	w.key("art_sheets");
	w.begin_object();
	w.key("card_art");
	w.string("card_art");
	w.key("portraits");
	w.string("portraits");
	w.key("badges");
	w.string("badges");
	w.key("overworld");
	w.string("overworld");
	w.end_object();
	w.end_object();
	return w.finish() + "\n";
}

std::string build_scaffold_palette_json()
{
	labrador::JsonWriter w(true);
	w.begin_object();
	w.key("name");
	w.string("Starter Dusk 256");
	w.key("max_colors");
	w.integer(256);
	w.key("bg_hex");
	w.string("141824");
	w.key("panel_hex");
	w.string("22293b");
	w.key("border_hex");
	w.string("687a9c");
	w.key("accent_hex");
	w.string("f2c14e");
	w.key("text_hex");
	w.string("f4f1ea");
	w.end_object();
	return w.finish() + "\n";
}

std::string build_scaffold_cards_json()
{
	struct StarterCard
	{
		const char* id;
		const char* name;
		const char* cost;
		const char* type;
		const char* rarity;
		const char* subtype;
		const char* produces;
		int power;
		int toughness;
		const char* rules_text;
		const char* flavor_text;
		bool is_buff_instant;
	};
	constexpr StarterCard k_cards[] = {
		{"starter_plains", "Sunfield", "", "land", "common", "Plains", "W", 0, 0, "Tap: Add W.",
		 "Quiet golden grass beneath a bright sky.", false},
		{"starter_mountain", "Cinderpeak", "", "land", "common", "Mountain", "R", 0, 0,
		 "Tap: Add R.", "Warm embers curl above the red ridge.", false},
		{"starter_lantern_scout", "Lantern Scout", "1W", "creature", "common", "Soldier", "", 2, 1,
		 "", "First at the doorway when dusk settles.", false},
		{"starter_hearth_guard", "Hearth Guard", "1W", "creature", "common", "Guard", "", 1, 3, "",
		 "Steady shield beside the club table.", false},
		{"starter_cinder_runner", "Cinder Runner", "R", "creature", "common", "Scout", "", 1, 1, "",
		 "Quick footsteps across warm stone.", false},
		{"starter_banner_bearer", "Banner Bearer", "2W", "creature", "uncommon", "Knight", "", 2, 3,
		 "", "Raises the crest before the first draw.", false},
		{"starter_forge_adept", "Forge Adept", "1R", "creature", "uncommon", "Smith", "", 2, 2, "",
		 "Tempers simple steel into lasting craft.", false},
		{"starter_dawn_captain", "Dawn Captain", "2WR", "creature", "rare", "Captain", "", 4, 4, "",
		 "Leads every table match with calm resolve.", false},
		{"starter_rally_spark", "Rally Spark", "W", "instant", "common", "Tactic", "", 0, 0,
		 "Target creature gets +2/+0 until end of turn.", "One bright call turns a skirmish.",
		 true},
	};

	labrador::JsonWriter w(true);
	w.begin_object();
	w.key("cards");
	w.begin_array();
	for (const StarterCard& c : k_cards)
	{
		w.begin_object();
		w.key("id");
		w.string(c.id);
		w.key("name");
		w.string(c.name);
		w.key("cost");
		w.string(c.cost);
		w.key("type");
		w.string(c.type);
		w.key("rarity");
		w.string(c.rarity);
		w.key("subtypes");
		w.begin_array();
		if (c.produces[0] != '\0')
		{
			w.string("Basic");
		}
		w.string(c.subtype);
		w.end_array();
		if (c.produces[0] != '\0')
		{
			w.key("produces");
			w.string(c.produces);
		}
		else if (!c.is_buff_instant)
		{
			w.key("power");
			w.integer(c.power);
			w.key("toughness");
			w.integer(c.toughness);
		}
		else
		{
			w.key("effect");
			w.begin_object();
			w.key("kind");
			w.string("buff_until_eot");
			w.key("power_delta");
			w.integer(2);
			w.key("toughness_delta");
			w.integer(0);
			w.key("target");
			w.string("creature");
			w.end_object();
		}
		if (c.rules_text[0] != '\0')
		{
			w.key("rules_text");
			w.string(c.rules_text);
		}
		w.key("flavor_text");
		w.string(c.flavor_text);
		w.key("art");
		w.string(c.id);
		w.end_object();
	}
	w.end_array();
	w.end_object();
	return w.finish() + "\n";
}

std::string build_scaffold_decks_json()
{
	auto write_deck = [](labrador::JsonWriter& w, const char* id, const char* name,
						 const char* archetype, const char* summary,
						 std::initializer_list<std::pair<const char*, int>> cards)
	{
		w.begin_object();
		w.key("id");
		w.string(id);
		w.key("name");
		w.string(name);
		w.key("archetype_tag");
		w.string(archetype);
		w.key("difficulty_tag");
		w.string("Beginner");
		w.key("summary");
		w.string(summary);
		w.key("cards");
		w.begin_array();
		for (const auto& [cid, count] : cards)
		{
			w.begin_object();
			w.key("card_id");
			w.string(cid);
			w.key("count");
			w.integer(count);
			w.end_object();
		}
		w.end_array();
		w.end_object();
	};

	labrador::JsonWriter w(true);
	w.begin_object();
	w.key("decks");
	w.begin_array();
	write_deck(w, "starter_vanguard", "Starter Vanguard", "WR Midrange",
			   "Balanced starter deck of steady defenders and brisk attackers.",
			   {{"starter_plains", 9},
				{"starter_mountain", 7},
				{"starter_lantern_scout", 4},
				{"starter_hearth_guard", 4},
				{"starter_banner_bearer", 4},
				{"starter_forge_adept", 4},
				{"starter_dawn_captain", 4},
				{"starter_rally_spark", 4}});
	write_deck(w, "starter_ember", "Starter Ember", "RW Tempo",
			   "Faster starter deck leaning into early pressure and combat buffs.",
			   {{"starter_plains", 7},
				{"starter_mountain", 9},
				{"starter_cinder_runner", 4},
				{"starter_lantern_scout", 4},
				{"starter_forge_adept", 4},
				{"starter_banner_bearer", 4},
				{"starter_dawn_captain", 4},
				{"starter_rally_spark", 4}});
	w.end_array();
	w.end_object();
	return w.finish() + "\n";
}

std::string build_scaffold_boosters_json()
{
	labrador::JsonWriter w(true);
	w.begin_object();
	w.key("boosters");
	w.begin_array();
	w.begin_object();
	w.key("id");
	w.string("core_booster");
	w.key("name");
	w.string("Core Starter Pack");
	w.key("price");
	w.integer(100);
	w.key("required_badges");
	w.integer(0);
	w.key("slots");
	w.begin_array();
	constexpr std::pair<const char*, int> k_slots[] = {
		{"common", 3}, {"uncommon", 1}, {"rare", 1}};
	for (const auto& [rarity, count] : k_slots)
	{
		w.begin_object();
		w.key("rarity");
		w.string(rarity);
		w.key("count");
		w.integer(count);
		w.key("colors");
		w.begin_array();
		w.string("W");
		w.string("R");
		w.end_array();
		w.key("allow_colorless");
		w.boolean(false);
		w.key("allow_dual_lands");
		w.boolean(false);
		w.end_object();
	}
	w.end_array();
	w.end_object();
	w.end_array();
	w.end_object();
	return w.finish() + "\n";
}

std::string build_scaffold_clubs_json()
{
	labrador::JsonWriter w(true);
	w.begin_object();
	w.key("clubs");
	w.begin_array();
	w.begin_object();
	w.key("id");
	w.string("hearth_hall");
	w.key("name");
	w.string("Hearth Hall");
	w.key("badge_name");
	w.string("Hearth Crest");
	w.key("required_badges");
	w.integer(0);
	w.key("is_champion");
	w.boolean(false);
	w.key("badge_art");
	w.string("badge_hearth");
	w.key("npcs");
	w.begin_array();
	w.begin_object();
	w.key("id");
	w.string("host_arin");
	w.key("name");
	w.string("Arin");
	w.key("title");
	w.string("Hall Lead");
	w.key("role");
	w.string("leader");
	w.key("ai_tier");
	w.string("rookie");
	w.key("portrait");
	w.string("npc_arin");
	w.key("deck_id");
	w.string("starter_vanguard");
	w.key("greeting");
	w.string("Welcome! Take a seat for a friendly opening duel.");
	w.key("victory_line");
	w.string("Well played! Take the Hearth Crest.");
	w.key("defeat_line");
	w.string("Good match. Come back anytime for another round.");
	w.key("reward_currency");
	w.integer(50);
	w.key("reward_booster_id");
	w.string("core_booster");
	w.end_object();
	w.end_array();
	w.end_object();
	w.end_array();
	w.end_object();
	return w.finish() + "\n";
}

std::string build_scaffold_puzzles_json()
{
	labrador::JsonWriter w(true);
	w.begin_object();
	w.key("puzzles");
	w.begin_array();
	w.begin_object();
	w.key("id");
	w.string("pz_opening_spark");
	w.key("title");
	w.string("Opening Spark");
	w.key("difficulty");
	w.string("easy");
	w.key("description");
	w.string("Boost your Lantern Scout and swing for exact lethal.");
	w.key("hint");
	w.string("Cast Rally Spark on Lantern Scout before declaring attackers.");
	w.key("reward_currency");
	w.integer(25);
	w.key("turn_limit");
	w.integer(1);
	w.key("starting_phase");
	w.string("main_1");
	w.key("opponent_ai_tier");
	w.string("master");
	w.key("par_actions");
	w.integer(2);
	w.key("player");
	w.begin_object();
	w.key("life");
	w.integer(20);
	w.key("hand");
	w.begin_array();
	w.string("starter_rally_spark");
	w.end_array();
	w.key("battlefield");
	w.begin_array();
	w.begin_object();
	w.key("card_id");
	w.string("starter_plains");
	w.end_object();
	w.begin_object();
	w.key("card_id");
	w.string("starter_lantern_scout");
	w.end_object();
	w.end_array();
	w.key("graveyard");
	w.begin_array();
	w.end_array();
	w.key("library");
	w.begin_array();
	w.string("starter_plains");
	w.end_array();
	w.end_object();
	w.key("opponent");
	w.begin_object();
	w.key("life");
	w.integer(4);
	w.key("hand");
	w.begin_array();
	w.end_array();
	w.key("battlefield");
	w.begin_array();
	w.end_array();
	w.key("graveyard");
	w.begin_array();
	w.end_array();
	w.key("library");
	w.begin_array();
	w.string("starter_plains");
	w.end_array();
	w.end_object();
	w.end_object();
	w.end_array();
	w.end_object();
	return w.finish() + "\n";
}

} // namespace

extern "C"
{
	MANACLUB_STUDIO_API char* studio_validate_pack_json(const char* files_map_json)
	{
		try
		{
			const MaterializedPack mat = load_and_lint_virtual_pack(files_map_json);
			labrador::JsonWriter w(false);
			w.begin_object();
			w.key("ok");
			w.boolean(mat.loaded_ok);
			w.key("pack_id");
			w.string(mat.pack.id);
			w.key("display_name");
			w.string(mat.pack.display_name);
			w.key("stats");
			w.begin_object();
			w.key("cards");
			w.integer(static_cast<std::int64_t>(mat.pack.cards.size()));
			w.key("decks");
			w.integer(static_cast<std::int64_t>(mat.pack.decks.size()));
			w.key("clubs");
			w.integer(static_cast<std::int64_t>(mat.pack.clubs.size()));
			w.key("puzzles");
			w.integer(static_cast<std::int64_t>(mat.pack.puzzles.size()));
			w.key("boosters");
			w.integer(static_cast<std::int64_t>(mat.pack.boosters.size()));
			w.end_object();
			write_diagnostics_array(w, mat.diagnostics);
			w.end_object();
			return dup_c_string(w.finish());
		}
		catch (const std::exception& err)
		{
			labrador::JsonWriter w(false);
			w.begin_object();
			w.key("ok");
			w.boolean(false);
			w.key("pack_id");
			w.string("");
			w.key("display_name");
			w.string("");
			w.key("stats");
			w.begin_object();
			w.key("cards");
			w.integer(0);
			w.key("decks");
			w.integer(0);
			w.key("clubs");
			w.integer(0);
			w.key("puzzles");
			w.integer(0);
			w.key("boosters");
			w.integer(0);
			w.end_object();
			write_diagnostics_array(w, {make_error_diag("", err.what())});
			w.end_object();
			return dup_c_string(w.finish());
		}
	}

	MANACLUB_STUDIO_API char* studio_solve_puzzles_json(const char* files_map_json, int max_nodes)
	{
		try
		{
			const int clamped_nodes = std::clamp(max_nodes, k_min_puzzle_nodes, k_max_puzzle_nodes);
			const MaterializedPack mat = load_and_lint_virtual_pack(files_map_json);
			if (!mat.loaded_ok)
			{
				labrador::JsonWriter w(false);
				w.begin_object();
				w.key("ok");
				w.boolean(false);
				w.key("all_solved");
				w.boolean(false);
				w.key("results");
				w.begin_array();
				w.end_array();
				write_diagnostics_array(w, mat.diagnostics);
				w.end_object();
				return dup_c_string(w.finish());
			}

			const manaclub::rules::CardCatalog catalog(mat.pack.cards);
			bool all_solved = true;
			std::vector<PuzzleOutcome> outcomes;
			outcomes.reserve(mat.pack.puzzles.size());
			for (std::size_t i = 0; i < mat.pack.puzzles.size(); ++i)
			{
				const std::uint64_t seed =
					mix_seed(1337ULL, static_cast<std::uint64_t>(i + 1u));
				PuzzleOutcome po = solve_single_puzzle(
					mat.pack, mat.pack.puzzles[i], catalog,
					static_cast<std::size_t>(clamped_nodes), seed);
				if (!po.solved)
				{
					all_solved = false;
				}
				outcomes.push_back(std::move(po));
			}

			labrador::JsonWriter w(false);
			w.begin_object();
			w.key("ok");
			w.boolean(true);
			w.key("all_solved");
			w.boolean(all_solved);
			w.key("results");
			w.begin_array();
			for (const auto& po : outcomes)
			{
				w.begin_object();
				w.key("id");
				w.string(po.id);
				w.key("name");
				w.string(po.name);
				w.key("goal");
				w.string(po.goal);
				w.key("solved");
				w.boolean(po.solved);
				w.key("par");
				w.integer(po.par);
				w.key("actions_found");
				w.integer(static_cast<std::int64_t>(po.steps.size()));
				w.key("nodes_explored");
				w.integer(po.nodes_explored);
				w.key("steps");
				w.begin_array();
				for (const std::string& step : po.steps)
				{
					w.string(step);
				}
				w.end_array();
				w.end_object();
			}
			w.end_array();
			write_diagnostics_array(w, mat.diagnostics);
			w.end_object();
			return dup_c_string(w.finish());
		}
		catch (const std::exception& err)
		{
			labrador::JsonWriter w(false);
			w.begin_object();
			w.key("ok");
			w.boolean(false);
			w.key("all_solved");
			w.boolean(false);
			w.key("results");
			w.begin_array();
			w.end_array();
			write_diagnostics_array(w, {make_error_diag("", err.what())});
			w.end_object();
			return dup_c_string(w.finish());
		}
	}

	MANACLUB_STUDIO_API char* studio_run_quick_balance_json(const char* files_map_json,
															int games_per_pair, int max_decks)
	{
		try
		{
			const int clamped_games =
				std::clamp(games_per_pair, k_min_games_per_pair, k_max_games_per_pair);
			const int clamped_decks = std::clamp(max_decks, k_min_decks, k_max_decks);

			MaterializedPack mat = load_and_lint_virtual_pack(files_map_json);
			if (!mat.loaded_ok)
			{
				labrador::JsonWriter w(false);
				w.begin_object();
				w.key("ok");
				w.boolean(false);
				w.key("games_played");
				w.integer(0);
				w.key("decks");
				w.begin_array();
				w.end_array();
				write_diagnostics_array(w, mat.diagnostics);
				w.end_object();
				return dup_c_string(w.finish());
			}

			const manaclub::rules::CardCatalog catalog(mat.pack.cards);
			std::vector<DeckBalanceEntry> decks =
				select_balance_decks(mat.pack, catalog, static_cast<std::size_t>(clamped_decks));

			int games_played = 0;
			if (decks.size() < 2u)
			{
				mat.diagnostics.push_back(make_warning_diag(
					"decks.json", "At least 2 legal decks are required to run quick balance."));
			}
			else
			{
				std::uint64_t pair_idx = 0u;
				for (std::size_t i = 0; i < decks.size(); ++i)
				{
					for (std::size_t j = i + 1u; j < decks.size(); ++j)
					{
						for (int g = 0; g < clamped_games; ++g)
						{
							const bool swap = (g & 1) != 0;
							const std::size_t s0 = swap ? j : i;
							const std::size_t s1 = swap ? i : j;
							const std::uint64_t seed =
								mix_seed(0x51A7B001ULL + pair_idx, static_cast<std::uint64_t>(g));
							const int winner = play_single_balance_game(
								decks[s0].expanded, decks[s1].expanded, mat.pack, catalog, seed);
							++games_played;
							if (winner == 0)
							{
								++decks[s0].wins;
								++decks[s1].losses;
							}
							else if (winner == 1)
							{
								++decks[s1].wins;
								++decks[s0].losses;
							}
							else
							{
								++decks[s0].draws;
								++decks[s1].draws;
							}
						}
						++pair_idx;
					}
				}
			}

			labrador::JsonWriter w(false);
			w.begin_object();
			w.key("ok");
			w.boolean(true);
			w.key("games_played");
			w.integer(games_played);
			w.key("decks");
			w.begin_array();
			for (const auto& d : decks)
			{
				const int total = d.wins + d.losses + d.draws;
				const double wr = total > 0 ? static_cast<double>(d.wins) /
												  static_cast<double>(total)
											: 0.0;
				w.begin_object();
				w.key("id");
				w.string(d.id);
				w.key("name");
				w.string(d.name);
				w.key("wins");
				w.integer(d.wins);
				w.key("losses");
				w.integer(d.losses);
				w.key("draws");
				w.integer(d.draws);
				w.key("win_rate");
				w.number(wr);
				w.end_object();
			}
			w.end_array();
			write_diagnostics_array(w, mat.diagnostics);
			w.end_object();
			return dup_c_string(w.finish());
		}
		catch (const std::exception& err)
		{
			labrador::JsonWriter w(false);
			w.begin_object();
			w.key("ok");
			w.boolean(false);
			w.key("games_played");
			w.integer(0);
			w.key("decks");
			w.begin_array();
			w.end_array();
			write_diagnostics_array(w, {make_error_diag("", err.what())});
			w.end_object();
			return dup_c_string(w.finish());
		}
	}

	MANACLUB_STUDIO_API char* studio_scaffold_starter_pack_json(const char* pack_id,
																const char* display_name)
	{
		try
		{
			const std::string_view id = (pack_id != nullptr) ? std::string_view(pack_id) : "";
			if (!manaclub::world::is_valid_slug(id))
			{
				labrador::JsonWriter w(false);
				w.begin_object();
				w.key("ok");
				w.boolean(false);
				w.key("error");
				w.string("pack_id must be a valid ASCII slug ([a-z0-9_-]+, 1..64 chars).");
				w.key("files");
				w.begin_object();
				w.end_object();
				w.end_object();
				return dup_c_string(w.finish());
			}

			std::string resolved_name;
			if (display_name != nullptr && display_name[0] != '\0')
			{
				const std::string_view raw_name(display_name);
				if (!is_safe_display_name(raw_name))
				{
					labrador::JsonWriter w(false);
					w.begin_object();
					w.key("ok");
					w.boolean(false);
					w.key("error");
					w.string("display_name contains control characters or exceeds 128 bytes.");
					w.key("files");
					w.begin_object();
					w.end_object();
					w.end_object();
					return dup_c_string(w.finish());
				}
				resolved_name.assign(raw_name);
			}
			else
			{
				resolved_name = title_case_slug(id);
			}

			labrador::JsonWriter w(false);
			w.begin_object();
			w.key("ok");
			w.boolean(true);
			w.key("error");
			w.string("");
			w.key("files");
			w.begin_object();
			w.key("pack.json");
			w.string(build_scaffold_pack_json(id, resolved_name));
			w.key("palette.json");
			w.string(build_scaffold_palette_json());
			w.key("cards.json");
			w.string(build_scaffold_cards_json());
			w.key("decks.json");
			w.string(build_scaffold_decks_json());
			w.key("clubs.json");
			w.string(build_scaffold_clubs_json());
			w.key("boosters.json");
			w.string(build_scaffold_boosters_json());
			w.key("puzzles.json");
			w.string(build_scaffold_puzzles_json());
			w.end_object();
			w.end_object();
			return dup_c_string(w.finish());
		}
		catch (const std::exception& err)
		{
			labrador::JsonWriter w(false);
			w.begin_object();
			w.key("ok");
			w.boolean(false);
			w.key("error");
			w.string(err.what());
			w.key("files");
			w.begin_object();
			w.end_object();
			w.end_object();
			return dup_c_string(w.finish());
		}
	}

	MANACLUB_STUDIO_API void studio_free_string(char* ptr)
	{
		std::free(ptr);
	}
}
