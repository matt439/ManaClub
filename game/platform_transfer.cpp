#include "game/platform_transfer.h"

#include <cstddef>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#if defined(__EMSCRIPTEN__)
#include <cstdlib>
#include <emscripten/em_js.h>
#include <emscripten/emscripten.h>
#else
#include "engine/app/content_root.h"
#include "engine/core/file_path.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <string_view>
#include <vector>

#if !defined(_WIN32) && (defined(__unix__) || defined(__APPLE__))
#include <fcntl.h>
#include <unistd.h>
#endif

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <commdlg.h>

#include <cstring>
#elif defined(__has_include)
#if __has_include(<SDL3/SDL_clipboard.h>) && \
    __has_include(<SDL3/SDL_error.h>) && \
    __has_include(<SDL3/SDL_init.h>) && \
    __has_include(<SDL3/SDL_stdinc.h>)
#include <SDL3/SDL_clipboard.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_stdinc.h>
#define MANACLUB_PLATFORM_TRANSFER_HAS_SDL3 1
#endif
#endif
#endif

namespace
{
	std::optional<std::string>& pending_import_slot()
	{
		static std::optional<std::string> slot;
		return slot;
	}

	std::optional<std::string>& pending_paste_slot()
	{
		static std::optional<std::string> slot;
		return slot;
	}

	std::optional<manaclub::game::PackZipImportEvent>& pending_pack_zip_slot()
	{
		static std::optional<manaclub::game::PackZipImportEvent> slot;
		return slot;
	}

	void set_status(std::string* out_status, std::string message)
	{
		if (out_status != nullptr)
		{
			*out_status = std::move(message);
		}
	}

#if defined(__EMSCRIPTEN__)
	void on_web_save_imported(const char* utf8_json, int byte_len)
	{
		if (utf8_json == nullptr || byte_len < 0)
		{
			return;
		}
		const std::size_t size = static_cast<std::size_t>(byte_len);
		if (size > manaclub::game::max_transfer_save_json_bytes)
		{
			return;
		}
		pending_import_slot() = std::string(utf8_json, size);
	}

	void on_web_text_pasted(const char* utf8_text, int byte_len)
	{
		if (utf8_text == nullptr || byte_len < 0)
		{
			return;
		}
		const std::size_t size = static_cast<std::size_t>(byte_len);
		if (size > manaclub::game::max_transfer_deck_code_bytes)
		{
			return;
		}
		pending_paste_slot() = std::string(utf8_text, size);
	}
#endif
}

#if defined(__EMSCRIPTEN__)
static_assert(manaclub::game::max_transfer_save_json_bytes <=
	static_cast<std::size_t>(std::numeric_limits<int>::max()));
static_assert(manaclub::game::max_transfer_deck_code_bytes <=
	static_cast<std::size_t>(std::numeric_limits<int>::max()));
static_assert(manaclub::game::max_transfer_diagnostics_bytes <=
	static_cast<std::size_t>(std::numeric_limits<int>::max()));

// Global scope because EM_JS declares C-linkage functions.
EM_JS_DEPS(manaclub_platform_transfer,
	"$getWasmTableEntry,$UTF8ToString,$lengthBytesUTF8,$stringToUTF8");

using ManaclubTransferResultFn = void (*)(const char* utf8_text, int byte_len);

EM_JS(int, manaclub_bridge_has_modal_transfer, (), {
	return (typeof window !== 'undefined' &&
		window.ManaClubBridge &&
		typeof window.ManaClubBridge === 'object') ? 1 : 0;
});

EM_JS(void, manaclub_bridge_announce, (const char* text, int assertive), {
	if (typeof window === 'undefined' || !window.ManaClubBridge ||
		typeof window.ManaClubBridge.announce !== 'function') {
		return;
	}
	try {
		window.ManaClubBridge.announce(UTF8ToString(text), assertive !== 0);
	} catch (err) {
		console.warn('ManaClubBridge.announce failed:', err);
	}
});

EM_JS(int, manaclub_bridge_is_non_standalone_webkit, (), {
	if (typeof window !== 'undefined' &&
		window.ManaClubBridge &&
		typeof window.ManaClubBridge.isNonStandaloneWebKit === 'function') {
		try {
			return window.ManaClubBridge.isNonStandaloneWebKit() ? 1 : 0;
		} catch (_err) {
			return 0;
		}
	}
	if (typeof navigator === 'undefined' || typeof window === 'undefined') {
		return 0;
	}
	const ua = navigator.userAgent || "";
	const isAppleVendor = navigator.vendor === "Apple Computer, Inc.";
	const isIOS = /iP(hone|ad|od)/.test(ua) ||
		(/Macintosh/.test(ua) && navigator.maxTouchPoints > 1);
	const isSafari = /Safari/.test(ua) &&
		!/Chrome|Chromium|CriOS|FxiOS|EdgiOS|OPiOS|Android/.test(ua);
	if (!(isIOS || isAppleVendor || isSafari)) {
		return 0;
	}
	let standaloneMedia = false;
	try {
		standaloneMedia = Boolean(window.matchMedia &&
			window.matchMedia("(display-mode: standalone)").matches);
	} catch (_err) {
		standaloneMedia = false;
	}
	const iosStandalone = navigator.standalone === true;
	return (!standaloneMedia && !iosStandalone) ? 1 : 0;
});

EM_JS(int, manaclub_bridge_export_save_json, (const char* filename, const char* json), {
	if (typeof window === 'undefined' || !window.ManaClubBridge ||
		typeof window.ManaClubBridge.exportSaveJson !== 'function') {
		return -1;
	}
	try {
		const res = window.ManaClubBridge.exportSaveJson(
			UTF8ToString(filename),
			UTF8ToString(json));
		return res === false ? 0 : 1;
	} catch (err) {
		console.error('ManaClubBridge.exportSaveJson failed:', err);
		return 0;
	}
});

EM_JS(int, manaclub_download_text_file, (const char* filename, const char* text), {
	if (typeof document === 'undefined' || typeof Blob === 'undefined' ||
		typeof URL === 'undefined' || typeof URL.createObjectURL !== 'function') {
		return 0;
	}
	try {
		const rawName = UTF8ToString(filename) || "manaclub_diagnostics.txt";
		// Avoid regex backslash literal inside EM_JS because C preprocessor
		// stringification turns unquoted \\ into a single \ in JS output.
		let name = rawName.split(String.fromCharCode(92)).join("/");
		const slashIdx = name.lastIndexOf("/");
		if (slashIdx >= 0) {
			name = name.slice(slashIdx + 1);
		}
		let clean = "";
		const forbidden = "<>:\"|?*";
		for (let i = 0; i < name.length; i += 1) {
			const ch = name.charAt(i);
			const code = name.charCodeAt(i);
			clean += (code < 0x20 || code === 0x7f || forbidden.indexOf(ch) !== -1) ? "_" : ch;
		}
		name = clean.trim();
		while (name.length > 0 && (name.charAt(0) === "." || name.charAt(0) === " ")) {
			name = name.slice(1);
		}
		while (name.length > 0 &&
			(name.charAt(name.length - 1) === "." || name.charAt(name.length - 1) === " ")) {
			name = name.slice(0, -1);
		}
		if (!name || name === "." || name === "..") {
			name = "manaclub_diagnostics.txt";
		}
		const blob = new Blob([UTF8ToString(text)], { type: "text/plain;charset=utf-8" });
		const url = URL.createObjectURL(blob);
		const link = document.createElement("a");
		link.href = url;
		link.download = name;
		link.rel = "noopener";
		link.hidden = true;
		document.body.appendChild(link);
		link.click();
		document.body.removeChild(link);
		window.setTimeout(function () {
			try {
				URL.revokeObjectURL(url);
			} catch (_err) {
			}
		}, 30000);
		return 1;
	} catch (err) {
		console.error("Diagnostics text download failed:", err);
		return 0;
	}
});

EM_JS(int, manaclub_bridge_request_import_save_json,
	(ManaclubTransferResultFn on_done, int max_bytes), {
	if (typeof window === 'undefined' || !window.ManaClubBridge ||
		typeof window.ManaClubBridge.requestImportSaveJson !== 'function') {
		return -1;
	}
	const limit = max_bytes > 0 ? max_bytes : 0;
	const deliver = function (text) {
		if (typeof text !== 'string' || !on_done) {
			return false;
		}
		if (text.length > limit) {
			console.error('Imported save JSON exceeds byte limit:', text.length, '>', limit);
			return false;
		}
		const utf8Bytes = lengthBytesUTF8(text);
		if (utf8Bytes > limit) {
			console.error('Imported save JSON exceeds byte limit:', utf8Bytes, '>', limit);
			return false;
		}
		const allocBytes = utf8Bytes + 1;
		const ptr = _malloc(allocBytes);
		if (!ptr) {
			return false;
		}
		stringToUTF8(text, ptr, allocBytes);
		try {
			getWasmTableEntry(on_done)(ptr, utf8Bytes);
		} finally {
			_free(ptr);
		}
		return true;
	};
	try {
		const res = window.ManaClubBridge.requestImportSaveJson(deliver);
		return res === false ? 0 : 1;
	} catch (err) {
		console.error('ManaClubBridge.requestImportSaveJson failed:', err);
		return 0;
	}
});

EM_JS(int, manaclub_bridge_copy_text, (const char* text), {
	if (typeof window === 'undefined' || !window.ManaClubBridge ||
		typeof window.ManaClubBridge.copyText !== 'function') {
		return -1;
	}
	try {
		const res = window.ManaClubBridge.copyText(UTF8ToString(text));
		return res === false ? 0 : 1;
	} catch (err) {
		console.error('ManaClubBridge.copyText failed:', err);
		return 0;
	}
});

EM_JS(int, manaclub_bridge_request_paste_text,
	(const char* title, const char* initial_text, ManaclubTransferResultFn on_done, int max_bytes), {
	if (typeof window === 'undefined' || !window.ManaClubBridge ||
		typeof window.ManaClubBridge.requestPasteText !== 'function') {
		return -1;
	}
	const limit = max_bytes > 0 ? max_bytes : 0;
	const deliver = function (text) {
		if (typeof text !== 'string' || !on_done) {
			return false;
		}
		if (text.length > limit) {
			console.error('Pasted text exceeds byte limit:', text.length, '>', limit);
			return false;
		}
		const utf8Bytes = lengthBytesUTF8(text);
		if (utf8Bytes > limit) {
			console.error('Pasted text exceeds byte limit:', utf8Bytes, '>', limit);
			return false;
		}
		const allocBytes = utf8Bytes + 1;
		const ptr = _malloc(allocBytes);
		if (!ptr) {
			return false;
		}
		stringToUTF8(text, ptr, allocBytes);
		try {
			getWasmTableEntry(on_done)(ptr, utf8Bytes);
		} finally {
			_free(ptr);
		}
		return true;
	};
	try {
		const res = window.ManaClubBridge.requestPasteText(
			UTF8ToString(title),
			UTF8ToString(initial_text),
			deliver);
		return res === false ? 0 : 1;
	} catch (err) {
		console.error('ManaClubBridge.requestPasteText failed:', err);
		return 0;
	}
});

EM_JS(int, manaclub_bridge_request_import_pack_zip, (), {
	if (typeof window === "undefined" || !window.ManaClubBridge ||
		typeof window.ManaClubBridge.requestImportPackZip !== "function") {
		return -1;
	}
	try {
		const res = window.ManaClubBridge.requestImportPackZip();
		return res === false ? 0 : 1;
	} catch (err) {
		console.error("ManaClubBridge.requestImportPackZip failed:", err);
		return 0;
	}
});

EM_JS(char*, manaclub_bridge_poll_pack_zip, (), {
	if (typeof window === "undefined" || !window.ManaClubBridge ||
		typeof window.ManaClubBridge.pollPackZipImport !== "function") {
		return 0;
	}
	let evt = null;
	try {
		evt = window.ManaClubBridge.pollPackZipImport();
	} catch (err) {
		console.error("ManaClubBridge.pollPackZipImport failed:", err);
		return 0;
	}
	if (!evt || typeof evt !== "object") {
		return 0;
	}
	const payload = evt.ok
		? ("D" + String(evt.stagedDir || ""))
		: ("E" + String(evt.error || "Pack ZIP import failed."));
	const utf8Bytes = lengthBytesUTF8(payload);
	const allocBytes = utf8Bytes + 1;
	const ptr = _malloc(allocBytes);
	if (!ptr) {
		return 0;
	}
	stringToUTF8(payload, ptr, allocBytes);
	return ptr;
});
#else
namespace
{
#if defined(_WIN32)
	std::optional<std::wstring> utf8_to_utf16(std::string_view utf8)
	{
		if (utf8.empty())
		{
			return std::wstring();
		}
		if (utf8.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
		{
			return std::nullopt;
		}
		const int src_len = static_cast<int>(utf8.size());
		const int wide_len = MultiByteToWideChar(
			CP_UTF8, 0, utf8.data(), src_len, nullptr, 0);
		if (wide_len <= 0)
		{
			return std::nullopt;
		}
		std::wstring wide(static_cast<std::size_t>(wide_len), L'\0');
		const int written = MultiByteToWideChar(
			CP_UTF8, 0, utf8.data(), src_len, wide.data(), wide_len);
		if (written <= 0)
		{
			return std::nullopt;
		}
		return wide;
	}

	std::optional<std::string> utf16_to_utf8(const wchar_t* wide, std::size_t max_chars)
	{
		std::size_t len = 0;
		while (len < max_chars && wide[len] != L'\0')
		{
			++len;
		}
		if (len == 0)
		{
			return std::string();
		}
		if (len > static_cast<std::size_t>(std::numeric_limits<int>::max()))
		{
			return std::nullopt;
		}
		const int src_len = static_cast<int>(len);
		const int utf8_len = WideCharToMultiByte(
			CP_UTF8, 0, wide, src_len, nullptr, 0, nullptr, nullptr);
		if (utf8_len <= 0)
		{
			return std::nullopt;
		}
		std::string utf8(static_cast<std::size_t>(utf8_len), '\0');
		const int written = WideCharToMultiByte(
			CP_UTF8, 0, wide, src_len, utf8.data(), utf8_len, nullptr, nullptr);
		if (written <= 0)
		{
			return std::nullopt;
		}
		return utf8;
	}
#endif

	std::string path_to_utf8(const std::filesystem::path& path)
	{
#if defined(_WIN32)
		const std::wstring wide = path.wstring();
		if (const std::optional<std::string> utf8 = utf16_to_utf8(wide.data(), wide.size()))
		{
			return *utf8;
		}
		return path.string();
#else
		try
		{
			return labrador::path_to_utf8(path);
		}
		catch (const std::exception&)
		{
			return path.string();
		}
#endif
	}

	std::optional<std::filesystem::path> utf8_to_path(std::string_view utf8)
	{
		try
		{
			return labrador::path_from_utf8(utf8);
		}
		catch (const std::exception&)
		{
			return std::nullopt;
		}
	}

	bool is_symlink_path(const std::filesystem::path& path) noexcept
	{
		std::error_code ec;
		const std::filesystem::file_status st = std::filesystem::symlink_status(path, ec);
		return !ec && st.type() == std::filesystem::file_type::symlink;
	}

	bool is_safe_backup_filename(std::string_view filename)
	{
		if (filename.empty() || filename == "." || filename == "..")
		{
			return false;
		}
		if (filename.back() == ' ' || filename.back() == '.')
		{
			return false;
		}
		for (const char ch : filename)
		{
			const unsigned char uch = static_cast<unsigned char>(ch);
			if (uch < 0x20u || uch == 0x7Fu || ch == '/' || ch == '\\' ||
				ch == '<' || ch == '>' || ch == ':' || ch == '"' ||
				ch == '|' || ch == '?' || ch == '*')
			{
				return false;
			}
		}
		// Reject Windows reserved device names (with or without extension, case-insensitive)
		// across all desktop platforms so backups remain portable.
		const std::size_t dot_pos = filename.find('.');
		std::string stem(filename.substr(0, dot_pos));
		std::transform(stem.begin(), stem.end(), stem.begin(), [](unsigned char ch) {
			return static_cast<char>(std::toupper(ch));
		});
		if (stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL")
		{
			return false;
		}
		if (stem.size() == 4 &&
			(stem.rfind("COM", 0) == 0 || stem.rfind("LPT", 0) == 0) &&
			stem[3] >= '1' && stem[3] <= '9')
		{
			return false;
		}
		return true;
	}

	bool has_json_extension(const std::filesystem::path& path)
	{
		std::string ext = path_to_utf8(path.extension());
		std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char ch) {
			return static_cast<char>(std::tolower(ch));
		});
		return ext == ".json";
	}

	bool has_zip_extension(const std::filesystem::path& path)
	{
		std::string ext = path_to_utf8(path.extension());
		std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char ch) {
			return static_cast<char>(std::tolower(ch));
		});
		return ext == ".zip";
	}

	std::optional<std::string> sanitize_diagnostics_basename(std::string_view raw)
	{
		const std::size_t slash_pos = raw.find_last_of("/\\");
		const std::string_view base =
			(slash_pos == std::string_view::npos) ? raw : raw.substr(slash_pos + 1u);
		if (!is_safe_backup_filename(base))
		{
			return std::nullopt;
		}
		return std::string(base);
	}

	std::optional<std::filesystem::path> resolve_save_subdir(
		std::string_view subdir_name,
		std::string_view label,
		std::string* out_status)
	{
		std::string save_dir_utf8;
		try
		{
			save_dir_utf8 = labrador::user_save_directory("ManaClub");
		}
		catch (const std::exception& err)
		{
			set_status(out_status, std::string("Could not resolve save directory: ") + err.what());
			return std::nullopt;
		}
		const std::optional<std::filesystem::path> save_dir = utf8_to_path(save_dir_utf8);
		if (!save_dir.has_value())
		{
			set_status(out_status, "Could not convert save directory path.");
			return std::nullopt;
		}
		const std::filesystem::path target_dir = *save_dir / subdir_name;
		if (is_symlink_path(target_dir))
		{
			set_status(out_status, std::string(label) + " directory must not be a symlink.");
			return std::nullopt;
		}
		return target_dir;
	}

	std::optional<std::filesystem::path> resolve_backups_directory(std::string* out_status)
	{
		return resolve_save_subdir("backups", "Backups", out_status);
	}

	bool find_newest_zip_in_imports(
		std::filesystem::path& out_path,
		std::string* out_status)
	{
		const std::optional<std::filesystem::path> imports_dir =
			resolve_save_subdir("imports", "Imports", out_status);
		if (!imports_dir.has_value())
		{
			return false;
		}
		std::error_code ec;
		const std::filesystem::file_status dir_st =
			std::filesystem::symlink_status(*imports_dir, ec);
		if (ec || dir_st.type() != std::filesystem::file_type::directory)
		{
			set_status(out_status, "No .zip packs found in " + path_to_utf8(*imports_dir));
			return false;
		}

		struct Candidate
		{
			std::filesystem::path path;
			std::filesystem::file_time_type mtime{};
			std::string name;
		};
		std::vector<Candidate> candidates;
		for (std::filesystem::directory_iterator it(*imports_dir, ec), end;
			!ec && it != end;
			it.increment(ec))
		{
			const std::filesystem::path entry_path = it->path();
			std::error_code entry_ec;
			const std::filesystem::file_status entry_st =
				std::filesystem::symlink_status(entry_path, entry_ec);
			if (entry_ec || entry_st.type() != std::filesystem::file_type::regular)
			{
				continue;
			}
			if (!has_zip_extension(entry_path))
			{
				continue;
			}
			const std::filesystem::file_time_type mtime =
				std::filesystem::last_write_time(entry_path, entry_ec);
			if (entry_ec)
			{
				continue;
			}
			candidates.push_back(Candidate{
				entry_path,
				mtime,
				path_to_utf8(entry_path.filename()),
			});
		}

		if (candidates.empty())
		{
			set_status(out_status, "No .zip packs found in " + path_to_utf8(*imports_dir));
			return false;
		}

		const auto newest_it = std::max_element(
			candidates.begin(),
			candidates.end(),
			[](const Candidate& a, const Candidate& b) {
				if (a.mtime != b.mtime)
				{
					return a.mtime < b.mtime;
				}
				return a.name < b.name;
			});
		out_path = newest_it->path;
		return true;
	}

#if defined(_WIN32)
	bool is_interactive_windows_session() noexcept
	{
		HWINSTA winsta = GetProcessWindowStation();
		if (winsta == nullptr)
		{
			return false;
		}
		USEROBJECTFLAGS flags{};
		DWORD needed = 0;
		if (!GetUserObjectInformationW(
			winsta, UOI_FLAGS, &flags, sizeof(flags), &needed))
		{
			return false;
		}
		return (flags.dwFlags & WSF_VISIBLE) != 0;
	}
#endif

	bool write_text_file_atomically(
		const std::filesystem::path& target_dir,
		const std::string& filename,
		const std::string& content,
		std::string_view dir_label,
		std::string_view file_label,
		std::string_view saved_prefix,
		std::string* out_status)
	{
		std::error_code ec;
		const std::filesystem::file_status dir_st =
			std::filesystem::symlink_status(target_dir, ec);
		if (!ec && dir_st.type() == std::filesystem::file_type::symlink)
		{
			set_status(out_status, std::string(dir_label) + " directory must not be a symlink.");
			return false;
		}
		if (!ec && dir_st.type() != std::filesystem::file_type::not_found &&
			dir_st.type() != std::filesystem::file_type::directory)
		{
			set_status(out_status, std::string(dir_label) + " path is not a directory.");
			return false;
		}
		ec.clear();
		std::filesystem::create_directories(target_dir, ec);
		if (ec)
		{
			set_status(
				out_status,
				"Could not create " + std::string(file_label) + " directory: " + ec.message());
			return false;
		}
		if (is_symlink_path(target_dir))
		{
			set_status(out_status, std::string(dir_label) + " directory must not be a symlink.");
			return false;
		}
		const std::optional<std::filesystem::path> entry_name = utf8_to_path(filename);
		if (!entry_name.has_value())
		{
			set_status(out_status, "Could not convert " + std::string(file_label) + " filename.");
			return false;
		}

		const std::filesystem::path target_path = target_dir / *entry_name;
		static std::uint64_t temp_counter = 0;
		const std::uint64_t stamp = static_cast<std::uint64_t>(
			std::chrono::steady_clock::now().time_since_epoch().count());
		std::filesystem::path temp_path = target_path;
		temp_path += "." + std::to_string(stamp) + "." +
			std::to_string(++temp_counter) + ".tmp";

		std::error_code status_ec;
		const std::filesystem::file_status target_st =
			std::filesystem::symlink_status(target_path, status_ec);
		if (!status_ec && target_st.type() == std::filesystem::file_type::symlink)
		{
			set_status(out_status, std::string(dir_label) + " target must not be a symlink.");
			return false;
		}
		if (!status_ec && target_st.type() == std::filesystem::file_type::directory)
		{
			set_status(out_status, std::string(dir_label) + " target is a directory.");
			return false;
		}
		status_ec.clear();
		const std::filesystem::file_status temp_st =
			std::filesystem::symlink_status(temp_path, status_ec);
		if (!status_ec && temp_st.type() == std::filesystem::file_type::symlink)
		{
			set_status(out_status, "Temporary " + std::string(file_label) + " file must not be a symlink.");
			return false;
		}
		if (!status_ec && temp_st.type() == std::filesystem::file_type::directory)
		{
			set_status(out_status, "Temporary " + std::string(file_label) + " path is a directory.");
			return false;
		}

		{
			std::ofstream out(temp_path, std::ios::binary | std::ios::trunc);
			if (!out.is_open())
			{
				set_status(out_status, "Failed to open " + std::string(file_label) + " file: " + path_to_utf8(target_path));
				return false;
			}
			if (!content.empty())
			{
				out.write(content.data(), static_cast<std::streamsize>(content.size()));
			}
			out.flush();
			out.close();
			if (!out.good())
			{
				std::error_code remove_ec;
				std::filesystem::remove(temp_path, remove_ec);
				set_status(out_status, "Failed to write " + std::string(file_label) + " file: " + path_to_utf8(target_path));
				return false;
			}
		}
#if defined(_WIN32)
		{
			HANDLE fh = CreateFileW(
				temp_path.c_str(),
				GENERIC_WRITE,
				FILE_SHARE_READ | FILE_SHARE_WRITE,
				nullptr,
				OPEN_EXISTING,
				FILE_ATTRIBUTE_NORMAL,
				nullptr);
			if (fh != INVALID_HANDLE_VALUE)
			{
				FlushFileBuffers(fh);
				CloseHandle(fh);
			}
		}
#elif defined(__unix__) || defined(__APPLE__)
		{
			const int fd = ::open(temp_path.c_str(), O_RDONLY);
			if (fd >= 0)
			{
				static_cast<void>(::fsync(fd));
				::close(fd);
			}
		}
#endif

		std::filesystem::rename(temp_path, target_path, ec);
#if defined(_WIN32)
		if (ec)
		{
			std::error_code remove_ec;
			if (!is_symlink_path(target_path))
			{
				std::filesystem::remove(target_path, remove_ec);
			}
			ec.clear();
			std::filesystem::rename(temp_path, target_path, ec);
		}
#endif
		if (ec)
		{
			std::error_code remove_ec;
			std::filesystem::remove(temp_path, remove_ec);
			set_status(
				out_status,
				"Failed to finalize " + std::string(file_label) + " file: " + ec.message());
			return false;
		}

		set_status(out_status, std::string(saved_prefix) + path_to_utf8(target_path));
		return true;
	}

#if defined(_WIN32)
	bool read_win32_clipboard_text(std::string& out_text, std::string* out_status)
	{
		if (!IsClipboardFormatAvailable(CF_UNICODETEXT))
		{
			set_status(out_status, "Clipboard does not contain text.");
			return false;
		}
		if (!OpenClipboard(nullptr))
		{
			set_status(out_status, "Could not open clipboard.");
			return false;
		}

		HANDLE data = GetClipboardData(CF_UNICODETEXT);
		if (data == nullptr)
		{
			CloseClipboard();
			set_status(out_status, "Could not read clipboard text.");
			return false;
		}

		const std::size_t byte_size = GlobalSize(data);
		const auto* wide = static_cast<const wchar_t*>(GlobalLock(data));
		if (wide == nullptr)
		{
			CloseClipboard();
			set_status(out_status, "Could not lock clipboard memory.");
			return false;
		}

		const std::size_t max_wchars = byte_size / sizeof(wchar_t);
		const std::optional<std::string> converted = utf16_to_utf8(wide, max_wchars);
		GlobalUnlock(data);
		CloseClipboard();

		if (!converted.has_value())
		{
			set_status(out_status, "Could not decode clipboard text as UTF-8.");
			return false;
		}
		if (converted->size() > manaclub::game::max_transfer_deck_code_bytes)
		{
			set_status(out_status, "Clipboard text exceeds 64 KB limit.");
			return false;
		}
		out_text = *converted;
		return true;
	}
#elif defined(MANACLUB_PLATFORM_TRANSFER_HAS_SDL3)
	bool read_sdl_clipboard_text(std::string& out_text, std::string* out_status)
	{
		if ((SDL_WasInit(SDL_INIT_VIDEO) & SDL_INIT_VIDEO) == 0u)
		{
			set_status(out_status, "Clipboard unavailable (video subsystem is not initialized).");
			return false;
		}
		SDL_ClearError();
		if (!SDL_HasClipboardText())
		{
			const char* err = SDL_GetError();
			set_status(
				out_status,
				(err != nullptr && *err != '\0')
					? std::string("Could not read clipboard text: ") + err
					: "Clipboard does not contain text.");
			return false;
		}
		SDL_ClearError();
		char* raw = SDL_GetClipboardText();
		struct SdlFreeGuard
		{
			char* ptr = nullptr;
			~SdlFreeGuard()
			{
				if (this->ptr != nullptr)
				{
					SDL_free(this->ptr);
				}
			}
		} guard{ raw };
		if (raw == nullptr)
		{
			const char* err = SDL_GetError();
			set_status(
				out_status,
				(err != nullptr && *err != '\0')
					? std::string("Could not read clipboard text: ") + err
					: "Could not read clipboard text.");
			return false;
		}
		const std::size_t max_len = manaclub::game::max_transfer_deck_code_bytes;
		std::size_t len = 0u;
		while (len <= max_len && raw[len] != '\0')
		{
			++len;
		}
		if (len == 0u)
		{
			const char* err = SDL_GetError();
			if (err != nullptr && *err != '\0')
			{
				set_status(out_status, std::string("Could not read clipboard text: ") + err);
				return false;
			}
			set_status(out_status, "Clipboard does not contain text.");
			return false;
		}
		if (len > max_len)
		{
			set_status(out_status, "Clipboard text exceeds 64 KB limit.");
			return false;
		}
		out_text.assign(raw, len);
		return true;
	}
#endif
}
#endif

namespace manaclub::game
{
	bool export_save_json_file(
		const std::string& filename,
		const std::string& json,
		std::string* out_status)
	{
		if (json.size() > max_transfer_save_json_bytes)
		{
			set_status(out_status, "Save JSON exceeds 1 MB limit.");
			return false;
		}
#if defined(__EMSCRIPTEN__)
		const int result = manaclub_bridge_export_save_json(filename.c_str(), json.c_str());
		if (result < 0)
		{
			set_status(out_status, "Web export bridge unavailable.");
			return false;
		}
		if (result == 0)
		{
			set_status(out_status, "Failed to export save JSON.");
			return false;
		}
		set_status(out_status, "Exported " + filename + ".");
		return true;
#else
		if (!is_safe_backup_filename(filename))
		{
			set_status(out_status, "Invalid backup filename.");
			return false;
		}
		const std::optional<std::filesystem::path> backups_dir =
			resolve_backups_directory(out_status);
		if (!backups_dir.has_value())
		{
			return false;
		}
		return write_text_file_atomically(
			*backups_dir,
			filename,
			json,
			"Backups",
			"backup",
			"Saved backup: ",
			out_status);
#endif
	}

	bool export_diagnostics_text_file(
		const std::string& filename,
		const std::string& text,
		std::string* out_status)
	{
		if (text.size() > max_transfer_diagnostics_bytes)
		{
			set_status(out_status, "Diagnostics report exceeds 2 MB limit.");
			return false;
		}
#if defined(__EMSCRIPTEN__)
		const int result = manaclub_download_text_file(filename.c_str(), text.c_str());
		if (result == 0)
		{
			set_status(out_status, "Failed to export diagnostics.");
			return false;
		}
		set_status(out_status, "Exported " + filename + ".");
		return true;
#else
		const std::optional<std::string> safe_name = sanitize_diagnostics_basename(filename);
		if (!safe_name.has_value())
		{
			set_status(out_status, "Invalid diagnostics filename.");
			return false;
		}
		const std::optional<std::filesystem::path> logs_dir =
			resolve_save_subdir("logs", "Logs", out_status);
		if (!logs_dir.has_value())
		{
			return false;
		}
		return write_text_file_atomically(
			*logs_dir,
			*safe_name,
			text,
			"Logs",
			"diagnostics",
			"Saved diagnostics: ",
			out_status);
#endif
	}

	bool request_import_save_json(std::string* out_status)
	{
		pending_import_slot().reset();

#if defined(__EMSCRIPTEN__)
		const int result = manaclub_bridge_request_import_save_json(
			&on_web_save_imported,
			static_cast<int>(max_transfer_save_json_bytes));
		if (result < 0)
		{
			set_status(out_status, "Web import bridge unavailable.");
			return false;
		}
		if (result == 0)
		{
			set_status(out_status, "Could not open save import picker.");
			return false;
		}
		set_status(out_status, "Choose a save JSON file.");
		return true;
#else
		const std::optional<std::filesystem::path> backups_dir =
			resolve_backups_directory(out_status);
		if (!backups_dir.has_value())
		{
			return false;
		}
		std::error_code ec;
		const std::filesystem::file_status dir_st =
			std::filesystem::symlink_status(*backups_dir, ec);
		if (ec || dir_st.type() != std::filesystem::file_type::directory)
		{
			set_status(out_status, "No backups found in " + path_to_utf8(*backups_dir));
			return false;
		}

		struct Candidate
		{
			std::filesystem::path path;
			std::filesystem::file_time_type mtime{};
			std::string name;
		};
		std::vector<Candidate> candidates;
		for (std::filesystem::directory_iterator it(*backups_dir, ec), end;
			!ec && it != end;
			it.increment(ec))
		{
			const std::filesystem::path entry_path = it->path();
			std::error_code entry_ec;
			const std::filesystem::file_status entry_st =
				std::filesystem::symlink_status(entry_path, entry_ec);
			if (entry_ec || entry_st.type() != std::filesystem::file_type::regular)
			{
				continue;
			}
			if (!has_json_extension(entry_path))
			{
				continue;
			}
			const std::filesystem::file_time_type mtime =
				std::filesystem::last_write_time(entry_path, entry_ec);
			if (entry_ec)
			{
				continue;
			}
			candidates.push_back(Candidate{
				entry_path,
				mtime,
				path_to_utf8(entry_path.filename()),
			});
		}

		if (candidates.empty())
		{
			set_status(out_status, "No .json backups found in " + path_to_utf8(*backups_dir));
			return false;
		}

		const auto newest_it = std::max_element(
			candidates.begin(),
			candidates.end(),
			[](const Candidate& a, const Candidate& b) {
				if (a.mtime != b.mtime)
				{
					return a.mtime < b.mtime;
				}
				return a.name < b.name;
			});

		std::error_code selected_ec;
		const std::filesystem::file_status selected_st =
			std::filesystem::symlink_status(newest_it->path, selected_ec);
		if (selected_ec || selected_st.type() != std::filesystem::file_type::regular)
		{
			set_status(out_status, "Could not open backup: " + path_to_utf8(newest_it->path));
			return false;
		}

		std::ifstream in(newest_it->path, std::ios::binary);
		if (!in.is_open())
		{
			set_status(out_status, "Could not open backup: " + path_to_utf8(newest_it->path));
			return false;
		}
		std::string json;
		std::vector<char> chunk(64u * 1024u);
		while (in.read(chunk.data(), static_cast<std::streamsize>(chunk.size())) ||
			in.gcount() > 0)
		{
			const std::size_t got = static_cast<std::size_t>(in.gcount());
			if (got > max_transfer_save_json_bytes ||
				json.size() > max_transfer_save_json_bytes - got)
			{
				set_status(out_status, "Backup exceeds 1 MB limit: " + path_to_utf8(newest_it->path));
				return false;
			}
			json.append(chunk.data(), got);
		}
		if (in.bad())
		{
			set_status(out_status, "Failed to read backup: " + path_to_utf8(newest_it->path));
			return false;
		}

		pending_import_slot() = std::move(json);
		set_status(out_status, "Loaded backup: " + path_to_utf8(newest_it->path));
		return true;
#endif
	}

	std::optional<std::string> poll_imported_save_json()
	{
		return std::exchange(pending_import_slot(), std::nullopt);
	}

	bool copy_text_to_clipboard(
		const std::string& text,
		std::string* out_status)
	{
#if defined(__EMSCRIPTEN__)
		const int result = manaclub_bridge_copy_text(text.c_str());
		if (result < 0)
		{
			set_status(out_status, "Web clipboard bridge unavailable.");
			return false;
		}
		if (result == 0)
		{
			set_status(out_status, "Could not copy text to clipboard.");
			return false;
		}
		set_status(out_status, "Copied to clipboard.");
		return true;
#elif defined(_WIN32)
		const std::optional<std::wstring> wide = utf8_to_utf16(text);
		if (!wide.has_value())
		{
			set_status(out_status, "Could not encode text for clipboard.");
			return false;
		}
		if (wide->size() >= (std::numeric_limits<std::size_t>::max() / sizeof(wchar_t)))
		{
			set_status(out_status, "Text is too large for clipboard.");
			return false;
		}

		const std::size_t bytes = (wide->size() + 1) * sizeof(wchar_t);
		HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
		if (mem == nullptr)
		{
			set_status(out_status, "Could not allocate clipboard memory.");
			return false;
		}

		void* locked = GlobalLock(mem);
		if (locked == nullptr)
		{
			GlobalFree(mem);
			set_status(out_status, "Could not lock clipboard memory.");
			return false;
		}
		std::memcpy(locked, wide->c_str(), bytes);
		GlobalUnlock(mem);

		if (!OpenClipboard(nullptr))
		{
			GlobalFree(mem);
			set_status(out_status, "Could not open clipboard.");
			return false;
		}
		if (!EmptyClipboard())
		{
			CloseClipboard();
			GlobalFree(mem);
			set_status(out_status, "Could not clear clipboard.");
			return false;
		}
		if (SetClipboardData(CF_UNICODETEXT, mem) == nullptr)
		{
			CloseClipboard();
			GlobalFree(mem);
			set_status(out_status, "Could not write text to clipboard.");
			return false;
		}

		// Clipboard owns `mem` after SetClipboardData succeeds.
		CloseClipboard();
		set_status(out_status, "Copied to clipboard.");
		return true;
#elif defined(MANACLUB_PLATFORM_TRANSFER_HAS_SDL3)
		if (text.find('\0') != std::string::npos)
		{
			set_status(out_status, "Text contains an embedded NUL byte.");
			return false;
		}
		if ((SDL_WasInit(SDL_INIT_VIDEO) & SDL_INIT_VIDEO) == 0u)
		{
			set_status(out_status, "Clipboard unavailable (video subsystem is not initialized).");
			return false;
		}
		SDL_ClearError();
		if (!SDL_SetClipboardText(text.c_str()))
		{
			const char* err = SDL_GetError();
			set_status(
				out_status,
				(err != nullptr && *err != '\0')
					? std::string("Could not copy text to clipboard: ") + err
					: "Could not copy text to clipboard.");
			return false;
		}
		set_status(out_status, "Copied to clipboard.");
		return true;
#else
		static_cast<void>(text);
		set_status(out_status, "Clipboard copy is unavailable in this build.");
		return false;
#endif
	}

	bool request_paste_text(
		const std::string& title,
		const std::string& initial_text,
		std::string* out_status)
	{
		pending_paste_slot().reset();

#if defined(__EMSCRIPTEN__)
		const int result = manaclub_bridge_request_paste_text(
			title.c_str(),
			initial_text.c_str(),
			&on_web_text_pasted,
			static_cast<int>(max_transfer_deck_code_bytes));
		if (result < 0)
		{
			set_status(out_status, "Web paste bridge unavailable.");
			return false;
		}
		if (result == 0)
		{
			set_status(out_status, "Could not open paste dialog.");
			return false;
		}
		set_status(out_status, "Paste text in the dialog.");
		return true;
#elif defined(_WIN32)
		static_cast<void>(title);
		static_cast<void>(initial_text);
		std::string pasted;
		if (!read_win32_clipboard_text(pasted, out_status))
		{
			return false;
		}
		pending_paste_slot() = std::move(pasted);
		set_status(out_status, "Pasted text from clipboard.");
		return true;
#elif defined(MANACLUB_PLATFORM_TRANSFER_HAS_SDL3)
		static_cast<void>(title);
		static_cast<void>(initial_text);
		std::string pasted;
		if (!read_sdl_clipboard_text(pasted, out_status))
		{
			return false;
		}
		pending_paste_slot() = std::move(pasted);
		set_status(out_status, "Pasted text from clipboard.");
		return true;
#else
		static_cast<void>(title);
		static_cast<void>(initial_text);
		set_status(out_status, "Clipboard paste is unavailable in this build.");
		return false;
#endif
	}

	std::optional<std::string> poll_pasted_text()
	{
		return std::exchange(pending_paste_slot(), std::nullopt);
	}

	bool request_import_pack_zip(std::string* out_status)
	{
		pending_pack_zip_slot().reset();

#if defined(__EMSCRIPTEN__)
		const int result = manaclub_bridge_request_import_pack_zip();
		if (result < 0)
		{
			set_status(out_status, "Web ZIP import bridge unavailable.");
			return false;
		}
		if (result == 0)
		{
			set_status(out_status, "Could not open ZIP pack picker.");
			return false;
		}
		set_status(out_status, "Choose a .zip pack file.");
		return true;
#elif defined(_WIN32)
		if (is_interactive_windows_session())
		{
			std::vector<wchar_t> file_buf(32768u, L'\0');
			std::wstring initial_dir_wide;
			std::string ignored_status;
			const std::optional<std::filesystem::path> imports_dir =
				resolve_save_subdir("imports", "Imports", &ignored_status);
			if (imports_dir.has_value())
			{
				std::error_code ec;
				if (std::filesystem::is_directory(*imports_dir, ec) && !ec)
				{
					initial_dir_wide = imports_dir->wstring();
				}
			}

			OPENFILENAMEW ofn{};
			ofn.lStructSize = sizeof(ofn);
			ofn.hwndOwner = GetForegroundWindow();
			ofn.lpstrFilter = L"ManaClub Pack ZIP (*.zip)\0*.zip\0All Files (*.*)\0*.*\0";
			ofn.lpstrFile = file_buf.data();
			ofn.nMaxFile = static_cast<DWORD>(file_buf.size());
			ofn.lpstrInitialDir = initial_dir_wide.empty() ? nullptr : initial_dir_wide.c_str();
			ofn.lpstrTitle = L"Import ManaClub Pack ZIP";
			ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_HIDEREADONLY;

			if (GetOpenFileNameW(&ofn))
			{
				const std::optional<std::string> utf8_path =
					utf16_to_utf8(file_buf.data(), file_buf.size());
				if (!utf8_path.has_value() || utf8_path->empty())
				{
					set_status(out_status, "Could not decode selected ZIP path as UTF-8.");
					return false;
				}
				pending_pack_zip_slot() = PackZipImportEvent{
					true,
					false,
					*utf8_path,
					{},
				};
				set_status(out_status, "Validating selected pack ZIP...");
				return true;
			}

			const DWORD dlg_err = CommDlgExtendedError();
			if (dlg_err == 0u)
			{
				set_status(out_status, "Pack import canceled.");
				return false;
			}
			// Fall through to imports/ folder if the dialog could not open.
		}

		std::filesystem::path fallback_zip;
		if (!find_newest_zip_in_imports(fallback_zip, out_status))
		{
			return false;
		}
		const std::string utf8_path = path_to_utf8(fallback_zip);
		pending_pack_zip_slot() = PackZipImportEvent{
			true,
			false,
			utf8_path,
			{},
		};
		set_status(out_status, "Validating pack ZIP: " + path_to_utf8(fallback_zip.filename()));
		return true;
#else
		std::filesystem::path fallback_zip;
		if (!find_newest_zip_in_imports(fallback_zip, out_status))
		{
			return false;
		}
		const std::string utf8_path = path_to_utf8(fallback_zip);
		pending_pack_zip_slot() = PackZipImportEvent{
			true,
			false,
			utf8_path,
			{},
		};
		set_status(out_status, "Validating pack ZIP: " + path_to_utf8(fallback_zip.filename()));
		return true;
#endif
	}

	std::optional<PackZipImportEvent> poll_imported_pack_zip()
	{
#if defined(__EMSCRIPTEN__)
		char* raw = manaclub_bridge_poll_pack_zip();
		if (raw == nullptr)
		{
			return std::nullopt;
		}
		std::string payload(raw);
		std::free(raw);
		if (payload.empty())
		{
			return std::nullopt;
		}
		PackZipImportEvent evt;
		if (payload[0] == 'D')
		{
			evt.ok = true;
			evt.is_staged_dir = true;
			evt.path = payload.substr(1u);
		}
		else
		{
			evt.ok = false;
			evt.is_staged_dir = false;
			evt.error = (payload[0] == 'E') ? payload.substr(1u) : payload;
		}
		return evt;
#else
		return std::exchange(pending_pack_zip_slot(), std::nullopt);
#endif
	}

	bool supports_async_modal_transfer() noexcept
	{
#if defined(__EMSCRIPTEN__)
		return manaclub_bridge_has_modal_transfer() != 0;
#else
		return false;
#endif
	}

	bool is_non_standalone_webkit() noexcept
	{
#if defined(__EMSCRIPTEN__)
		return manaclub_bridge_is_non_standalone_webkit() != 0;
#else
		return false;
#endif
	}

	void announce_aria(std::string_view text, bool assertive) noexcept
	{
#if defined(__EMSCRIPTEN__)
		if (text.empty())
		{
			return;
		}
		try
		{
			constexpr std::size_t max_aria_bytes = 1024u;
			std::string safe;
			safe.reserve(text.size() < max_aria_bytes ? text.size() : max_aria_bytes);
			bool truncated = false;
			for (const char ch : text)
			{
				if (safe.size() >= max_aria_bytes)
				{
					truncated = true;
					break;
				}
				const unsigned char uch = static_cast<unsigned char>(ch);
				if (uch <= 0x20u || uch == 0x7Fu)
				{
					if (!safe.empty() && safe.back() != ' ')
					{
						safe.push_back(' ');
					}
					continue;
				}
				safe.push_back(ch);
			}
			while (!safe.empty() && safe.back() == ' ')
			{
				safe.pop_back();
			}
			if (truncated && !safe.empty())
			{
				std::size_t end = safe.size();
				std::size_t cont = 0u;
				while (end > 0u &&
					(static_cast<unsigned char>(safe[end - 1u]) & 0xC0u) == 0x80u)
				{
					--end;
					++cont;
				}
				if (end > 0u)
				{
					const unsigned char lead = static_cast<unsigned char>(safe[end - 1u]);
					std::size_t seq_len = 1u;
					if ((lead & 0xE0u) == 0xC0u) { seq_len = 2u; }
					else if ((lead & 0xF0u) == 0xE0u) { seq_len = 3u; }
					else if ((lead & 0xF8u) == 0xF0u) { seq_len = 4u; }
					if (seq_len > 1u && cont + 1u < seq_len)
					{
						safe.resize(end - 1u);
					}
				}
				else
				{
					safe.clear();
				}
				while (!safe.empty() && safe.back() == ' ')
				{
					safe.pop_back();
				}
			}
			if (safe.empty())
			{
				return;
			}
			manaclub_bridge_announce(safe.c_str(), assertive ? 1 : 0);
		}
		catch (...)
		{
		}
#else
		static_cast<void>(text);
		static_cast<void>(assertive);
#endif
	}
}
