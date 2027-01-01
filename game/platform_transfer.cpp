#include "game/platform_transfer.h"

#include <cstddef>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#if defined(__EMSCRIPTEN__)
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

	std::optional<std::filesystem::path> resolve_backups_directory(std::string* out_status)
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
		const std::filesystem::path backups_dir = *save_dir / "backups";
		if (is_symlink_path(backups_dir))
		{
			set_status(out_status, "Backups directory must not be a symlink.");
			return std::nullopt;
		}
		return backups_dir;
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
		std::error_code ec;
		const std::filesystem::file_status dir_st =
			std::filesystem::symlink_status(*backups_dir, ec);
		if (!ec && dir_st.type() == std::filesystem::file_type::symlink)
		{
			set_status(out_status, "Backups directory must not be a symlink.");
			return false;
		}
		if (!ec && dir_st.type() != std::filesystem::file_type::not_found &&
			dir_st.type() != std::filesystem::file_type::directory)
		{
			set_status(out_status, "Backups path is not a directory.");
			return false;
		}
		ec.clear();
		std::filesystem::create_directories(*backups_dir, ec);
		if (ec)
		{
			set_status(
				out_status,
				"Could not create backups directory: " + ec.message());
			return false;
		}
		if (is_symlink_path(*backups_dir))
		{
			set_status(out_status, "Backups directory must not be a symlink.");
			return false;
		}
		const std::optional<std::filesystem::path> entry_name = utf8_to_path(filename);
		if (!entry_name.has_value())
		{
			set_status(out_status, "Could not convert backup filename.");
			return false;
		}

		const std::filesystem::path target_path = *backups_dir / *entry_name;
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
			set_status(out_status, "Backup target must not be a symlink.");
			return false;
		}
		if (!status_ec && target_st.type() == std::filesystem::file_type::directory)
		{
			set_status(out_status, "Backup target is a directory.");
			return false;
		}
		status_ec.clear();
		const std::filesystem::file_status temp_st =
			std::filesystem::symlink_status(temp_path, status_ec);
		if (!status_ec && temp_st.type() == std::filesystem::file_type::symlink)
		{
			set_status(out_status, "Temporary backup file must not be a symlink.");
			return false;
		}
		if (!status_ec && temp_st.type() == std::filesystem::file_type::directory)
		{
			set_status(out_status, "Temporary backup path is a directory.");
			return false;
		}

		{
			std::ofstream out(temp_path, std::ios::binary | std::ios::trunc);
			if (!out.is_open())
			{
				set_status(out_status, "Failed to open backup file: " + path_to_utf8(target_path));
				return false;
			}
			if (!json.empty())
			{
				out.write(json.data(), static_cast<std::streamsize>(json.size()));
			}
			out.flush();
			out.close();
			if (!out.good())
			{
				std::error_code remove_ec;
				std::filesystem::remove(temp_path, remove_ec);
				set_status(out_status, "Failed to write backup file: " + path_to_utf8(target_path));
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
				"Failed to finalize backup file: " + ec.message());
			return false;
		}

		set_status(out_status, "Saved backup: " + path_to_utf8(target_path));
		return true;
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
