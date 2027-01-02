#include "game/platform_transfer.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#if defined(__EMSCRIPTEN__)
#include <array>
#include <emscripten/em_js.h>
#include <emscripten/emscripten.h>
#else
#include "engine/app/content_root.h"
#include "engine/core/file_path.h"
#include "game/json_codec.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <exception>
#include <filesystem>
#include <random>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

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
#elif defined(__unix__) || defined(__APPLE__)
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#else
#include <cstdio>
#endif

#if !defined(_WIN32) && defined(MANACLUB_HAS_SDL3_CLIPBOARD)
#include <SDL3/SDL_clipboard.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_stdinc.h>
#define MANACLUB_PLATFORM_TRANSFER_HAS_SDL3 1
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

	bool is_stripped_accessibility_cp(std::uint32_t cp) noexcept
	{
		if (cp <= 0x20u || (cp >= 0x7Fu && cp <= 0x9Fu))
		{
			return true;
		}
		if (cp == 0x061Cu || cp == 0x200Eu || cp == 0x200Fu)
		{
			return true;
		}
		return (cp >= 0x202Au && cp <= 0x202Eu) ||
			(cp >= 0x2066u && cp <= 0x2069u);
	}

	bool is_valid_web_staged_pack_dir(std::string_view path) noexcept
	{
		constexpr std::string_view prefix = "/save/ManaClub/packs/.incoming_";
		if (path.size() <= prefix.size() || path.substr(0u, prefix.size()) != prefix)
		{
			return false;
		}
		for (const char ch : path.substr(prefix.size()))
		{
			const bool ok = (ch >= '0' && ch <= '9') ||
				(ch >= 'A' && ch <= 'Z') ||
				(ch >= 'a' && ch <= 'z') ||
				ch == '_' || ch == '-';
			if (!ok)
			{
				return false;
			}
		}
		return true;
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
		// Match shell.js sanitizeDownloadFilename(): prefix Windows reserved
		// device names (trimming trailing spaces before '.') and cap at 120 chars.
		const dotIdx = name.indexOf(".");
		const rawStem = (dotIdx >= 0 ? name.slice(0, dotIdx) : name).trim().toUpperCase();
		if (rawStem === "CON" || rawStem === "PRN" || rawStem === "AUX" || rawStem === "NUL" ||
			((rawStem.length === 4) &&
				(rawStem.slice(0, 3) === "COM" || rawStem.slice(0, 3) === "LPT") &&
				rawStem.charAt(3) >= "1" && rawStem.charAt(3) <= "9")) {
			name = "diag_" + name;
		}
		const endsWithTxt = name.length >= 4 && name.slice(-4).toLowerCase() === ".txt";
		if (name.length > 120) {
			const ext = endsWithTxt ? name.slice(-4) : "";
			let base = name.slice(0, 120 - ext.length);
			while (base.length > 0 &&
				(base.charAt(base.length - 1) === "." || base.charAt(base.length - 1) === " ")) {
				base = base.slice(0, -1);
			}
			name = (base || "manaclub_diagnostics") + ext;
		}
		if (!endsWithTxt) {
			if (name.length > 116) {
				name = name.slice(0, 116);
				while (name.length > 0 &&
					(name.charAt(name.length - 1) === "." || name.charAt(name.length - 1) === " ")) {
					name = name.slice(0, -1);
				}
				if (!name) {
					name = "manaclub_diagnostics";
				}
			}
			name += ".txt";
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
	const toWellFormedText = function (raw) {
		if (typeof raw.toWellFormed === 'function') {
			return raw.toWellFormed();
		}
		let out = "";
		let start = 0;
		for (let i = 0; i < raw.length; i += 1) {
			const code = raw.charCodeAt(i);
			if (code >= 0xD800 && code <= 0xDBFF) {
				if (i + 1 < raw.length) {
					const next = raw.charCodeAt(i + 1);
					if (next >= 0xDC00 && next <= 0xDFFF) {
						i += 1;
						continue;
					}
				}
				out += raw.slice(start, i) + String.fromCharCode(0xFFFD);
				start = i + 1;
			} else if (code >= 0xDC00 && code <= 0xDFFF) {
				out += raw.slice(start, i) + String.fromCharCode(0xFFFD);
				start = i + 1;
			}
		}
		return start === 0 ? raw : out + raw.slice(start);
	};
	const deliver = function (text) {
		if (typeof text !== 'string' || !on_done) {
			return false;
		}
		if (text.length > limit) {
			console.error('Imported save JSON exceeds byte limit:', text.length, '>', limit);
			return false;
		}
		const cleanText = toWellFormedText(text);
		const utf8Bytes = lengthBytesUTF8(cleanText);
		if (utf8Bytes > limit) {
			console.error('Imported save JSON exceeds byte limit:', utf8Bytes, '>', limit);
			return false;
		}
		const allocBytes = utf8Bytes + 1;
		const ptr = _malloc(allocBytes);
		if (!ptr) {
			return false;
		}
		const written = stringToUTF8(cleanText, ptr, allocBytes);
		try {
			getWasmTableEntry(on_done)(ptr, written);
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
	const toWellFormedText = function (raw) {
		if (typeof raw.toWellFormed === 'function') {
			return raw.toWellFormed();
		}
		let out = "";
		let start = 0;
		for (let i = 0; i < raw.length; i += 1) {
			const code = raw.charCodeAt(i);
			if (code >= 0xD800 && code <= 0xDBFF) {
				if (i + 1 < raw.length) {
					const next = raw.charCodeAt(i + 1);
					if (next >= 0xDC00 && next <= 0xDFFF) {
						i += 1;
						continue;
					}
				}
				out += raw.slice(start, i) + String.fromCharCode(0xFFFD);
				start = i + 1;
			} else if (code >= 0xDC00 && code <= 0xDFFF) {
				out += raw.slice(start, i) + String.fromCharCode(0xFFFD);
				start = i + 1;
			}
		}
		return start === 0 ? raw : out + raw.slice(start);
	};
	const deliver = function (text) {
		if (typeof text !== 'string' || !on_done) {
			return false;
		}
		if (text.length > limit) {
			console.error('Pasted text exceeds byte limit:', text.length, '>', limit);
			return false;
		}
		const cleanText = toWellFormedText(text);
		const utf8Bytes = lengthBytesUTF8(cleanText);
		if (utf8Bytes > limit) {
			console.error('Pasted text exceeds byte limit:', utf8Bytes, '>', limit);
			return false;
		}
		const allocBytes = utf8Bytes + 1;
		const ptr = _malloc(allocBytes);
		if (!ptr) {
			return false;
		}
		const written = stringToUTF8(cleanText, ptr, allocBytes);
		try {
			getWasmTableEntry(on_done)(ptr, written);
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

EM_JS(int, manaclub_bridge_poll_pack_zip, (char* out_buf, int out_cap), {
	if (!out_buf || out_cap <= 1) {
		return 0;
	}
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
	const isValidStagedDir = function (raw) {
		const prefix = "/save/ManaClub/packs/.incoming_";
		if (typeof raw !== "string" || raw.length <= prefix.length ||
			raw.slice(0, prefix.length) !== prefix) {
			return false;
		}
		for (let i = prefix.length; i < raw.length; i += 1) {
			const code = raw.charCodeAt(i);
			const ok = (code >= 0x30 && code <= 0x39) ||
				(code >= 0x41 && code <= 0x5A) ||
				(code >= 0x61 && code <= 0x7A) ||
				code === 0x5F || code === 0x2D;
			if (!ok) {
				return false;
			}
		}
		return true;
	};
	const toWellFormedText = function (raw) {
		if (typeof raw.toWellFormed === "function") {
			return raw.toWellFormed();
		}
		let out = "";
		let start = 0;
		for (let i = 0; i < raw.length; i += 1) {
			const code = raw.charCodeAt(i);
			if (code >= 0xD800 && code <= 0xDBFF) {
				if (i + 1 < raw.length) {
					const next = raw.charCodeAt(i + 1);
					if (next >= 0xDC00 && next <= 0xDFFF) {
						i += 1;
						continue;
					}
				}
				out += raw.slice(start, i) + String.fromCharCode(0xFFFD);
				start = i + 1;
			} else if (code >= 0xDC00 && code <= 0xDFFF) {
				out += raw.slice(start, i) + String.fromCharCode(0xFFFD);
				start = i + 1;
			}
		}
		return start === 0 ? raw : out + raw.slice(start);
	};
	let body = "";
	if (evt.ok) {
		if (!isValidStagedDir(evt.stagedDir)) {
			body = "EInvalid staged pack directory path.";
		} else {
			body = "D" + evt.stagedDir;
			if (lengthBytesUTF8(body) >= out_cap) {
				body = "EStaged pack directory path exceeds buffer limit.";
			}
		}
	} else {
		const rawErr = toWellFormedText(String(evt.error || "Pack ZIP import failed."));
		let cleanErr = "";
		for (let i = 0; i < rawErr.length; i += 1) {
			const code = rawErr.charCodeAt(i);
			cleanErr += (code < 0x20 || code === 0x7f) ? " " : rawErr.charAt(i);
		}
		body = (evt.announced === true ? "A" : "E") + cleanErr;
	}
	// Write directly into caller-owned memory so heap OOM cannot drop dequeued events.
	return stringToUTF8(body, out_buf, out_cap);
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

	bool is_not_found_error(const std::error_code& ec) noexcept
	{
		if (!ec)
		{
			return false;
		}
		if (ec == std::errc::no_such_file_or_directory)
		{
			return true;
		}
#if defined(_WIN32)
		if (ec.category() == std::system_category() &&
			(ec.value() == ERROR_FILE_NOT_FOUND || ec.value() == ERROR_PATH_NOT_FOUND))
		{
			return true;
		}
#endif
		return false;
	}

#if defined(_WIN32)
	std::string win32_error_message(DWORD error_code)
	{
		return std::error_code(static_cast<int>(error_code), std::system_category()).message();
	}

	struct WinHandleGuard
	{
		HANDLE handle = INVALID_HANDLE_VALUE;

		WinHandleGuard() = default;

		~WinHandleGuard()
		{
			this->reset();
		}

		WinHandleGuard(const WinHandleGuard&) = delete;
		WinHandleGuard& operator=(const WinHandleGuard&) = delete;

		void reset() noexcept
		{
			if (this->handle != INVALID_HANDLE_VALUE)
			{
				CloseHandle(this->handle);
				this->handle = INVALID_HANDLE_VALUE;
			}
		}
	};
#elif defined(__unix__) || defined(__APPLE__)
	struct PosixFdGuard
	{
		int fd = -1;

		PosixFdGuard() = default;

		~PosixFdGuard()
		{
			this->reset();
		}

		PosixFdGuard(const PosixFdGuard&) = delete;
		PosixFdGuard& operator=(const PosixFdGuard&) = delete;

		void reset() noexcept
		{
			if (this->fd >= 0)
			{
				::close(this->fd);
				this->fd = -1;
			}
		}
	};
#endif

	struct TempFileGuard
	{
		std::filesystem::path path;
		bool active = false;

		TempFileGuard() = default;

		~TempFileGuard()
		{
			if (this->active && !this->path.empty())
			{
				std::error_code remove_ec;
				std::filesystem::remove(this->path, remove_ec);
			}
		}

		TempFileGuard(const TempFileGuard&) = delete;
		TempFileGuard& operator=(const TempFileGuard&) = delete;

		void dismiss() noexcept
		{
			this->active = false;
		}
	};

	enum class DirCheckStatus
	{
		ok,
		not_found,
		error,
	};

	DirCheckStatus inspect_directory_nofollow(
		const std::filesystem::path& raw_dir,
		std::string_view label,
		std::string& out_error)
	{
		const std::filesystem::path dir =
			manaclub::game::codec::normalize_path_for_symlink_check(raw_dir);
		if (dir.empty())
		{
			return DirCheckStatus::not_found;
		}
		std::error_code ec;
		const std::filesystem::file_status st = std::filesystem::symlink_status(dir, ec);
		if (ec)
		{
			if (is_not_found_error(ec))
			{
				return DirCheckStatus::not_found;
			}
			out_error = "Failed to access " + std::string(label) + " directory: " + ec.message();
			return DirCheckStatus::error;
		}
		if (st.type() == std::filesystem::file_type::not_found)
		{
			return DirCheckStatus::not_found;
		}
		if (st.type() == std::filesystem::file_type::symlink)
		{
			out_error = std::string(label) + " directory must not be a symlink.";
			return DirCheckStatus::error;
		}
#if defined(_WIN32)
		const DWORD attrs = GetFileAttributesW(dir.c_str());
		if (attrs == INVALID_FILE_ATTRIBUTES)
		{
			const DWORD err = GetLastError();
			if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND)
			{
				return DirCheckStatus::not_found;
			}
			out_error = "Failed to inspect " + std::string(label) + " directory: " +
				win32_error_message(err);
			return DirCheckStatus::error;
		}
		if ((attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0u)
		{
			out_error = std::string(label) + " directory must not be a symlink or junction.";
			return DirCheckStatus::error;
		}
#endif
		if (st.type() != std::filesystem::file_type::directory)
		{
			out_error = std::string(label) + " path is not a directory.";
			return DirCheckStatus::error;
		}
		return DirCheckStatus::ok;
	}

	enum class TargetCheckStatus
	{
		ok,
		not_found,
		error,
	};

	TargetCheckStatus inspect_target_file_nofollow(
		const std::filesystem::path& raw_path,
		std::string_view dir_label,
		std::string& out_error)
	{
		const std::filesystem::path path =
			manaclub::game::codec::normalize_path_for_symlink_check(raw_path);
		if (path.empty())
		{
			return TargetCheckStatus::not_found;
		}
		std::error_code ec;
		const std::filesystem::file_status st = std::filesystem::symlink_status(path, ec);
		if (ec)
		{
			if (is_not_found_error(ec))
			{
				return TargetCheckStatus::not_found;
			}
			out_error = "Failed to inspect " + std::string(dir_label) + " target: " + ec.message();
			return TargetCheckStatus::error;
		}
		if (st.type() == std::filesystem::file_type::not_found)
		{
			return TargetCheckStatus::not_found;
		}
		if (st.type() == std::filesystem::file_type::symlink)
		{
			out_error = std::string(dir_label) + " target must not be a symlink.";
			return TargetCheckStatus::error;
		}
#if defined(_WIN32)
		const DWORD attrs = GetFileAttributesW(path.c_str());
		if (attrs == INVALID_FILE_ATTRIBUTES)
		{
			const DWORD err = GetLastError();
			if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND)
			{
				return TargetCheckStatus::not_found;
			}
			out_error = "Failed to inspect " + std::string(dir_label) + " target: " +
				win32_error_message(err);
			return TargetCheckStatus::error;
		}
		if ((attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0u)
		{
			out_error = std::string(dir_label) + " target must not be a symlink or junction.";
			return TargetCheckStatus::error;
		}
#endif
		if (st.type() != std::filesystem::file_type::regular)
		{
			out_error = std::string(dir_label) + " target is not a regular file.";
			return TargetCheckStatus::error;
		}
		return TargetCheckStatus::ok;
	}

	struct FileTimestamp
	{
		std::int64_t hi = 0;
		std::int64_t lo = 0;

		bool operator<(const FileTimestamp& other) const noexcept
		{
			if (this->hi != other.hi)
			{
				return this->hi < other.hi;
			}
			return this->lo < other.lo;
		}

		bool operator!=(const FileTimestamp& other) const noexcept
		{
			return this->hi != other.hi || this->lo != other.lo;
		}
	};

	bool get_regular_file_mtime_nofollow(
		const std::filesystem::path& path,
		FileTimestamp& out_mtime,
		std::error_code& out_ec) noexcept
	{
		out_ec.clear();
#if defined(_WIN32)
		WinHandleGuard fh;
		fh.handle = CreateFileW(
			path.c_str(),
			FILE_READ_ATTRIBUTES,
			FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
			nullptr,
			OPEN_EXISTING,
			FILE_FLAG_OPEN_REPARSE_POINT,
			nullptr);
		if (fh.handle == INVALID_HANDLE_VALUE)
		{
			const DWORD err = GetLastError();
			out_ec = std::error_code(static_cast<int>(err), std::system_category());
			return false;
		}
		if (GetFileType(fh.handle) != FILE_TYPE_DISK)
		{
			return false;
		}
		FILE_BASIC_INFO info{};
		if (!GetFileInformationByHandleEx(fh.handle, FileBasicInfo, &info, sizeof(info)))
		{
			const DWORD err = GetLastError();
			out_ec = std::error_code(static_cast<int>(err), std::system_category());
			return false;
		}
		if ((info.FileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) != 0u)
		{
			return false;
		}
		out_mtime = FileTimestamp{ static_cast<std::int64_t>(info.LastWriteTime.QuadPart), 0 };
		return true;
#elif defined(__unix__) || defined(__APPLE__)
		struct stat st{};
		if (::lstat(path.c_str(), &st) != 0)
		{
			out_ec = std::error_code(errno, std::generic_category());
			return false;
		}
		if (!S_ISREG(st.st_mode))
		{
			return false;
		}
#if defined(__APPLE__)
		out_mtime = FileTimestamp{
			static_cast<std::int64_t>(st.st_mtimespec.tv_sec),
			static_cast<std::int64_t>(st.st_mtimespec.tv_nsec),
		};
#else
		out_mtime = FileTimestamp{
			static_cast<std::int64_t>(st.st_mtim.tv_sec),
			static_cast<std::int64_t>(st.st_mtim.tv_nsec),
		};
#endif
		return true;
#else
		std::filesystem::file_status st = std::filesystem::symlink_status(path, out_ec);
		if (out_ec || st.type() != std::filesystem::file_type::regular)
		{
			return false;
		}
		const std::filesystem::file_time_type ft = std::filesystem::last_write_time(path, out_ec);
		if (out_ec)
		{
			return false;
		}
		out_mtime = FileTimestamp{ static_cast<std::int64_t>(ft.time_since_epoch().count()), 0 };
		return true;
#endif
	}

	bool read_regular_file_bounded_nofollow(
		const std::filesystem::path& path,
		std::size_t max_bytes,
		std::string& out_data,
		bool& out_too_large,
		std::string& out_error)
	{
		out_data.clear();
		out_too_large = false;
		out_error.clear();
		const std::string path_utf8 = path_to_utf8(path);
#if defined(_WIN32)
		WinHandleGuard fh;
		fh.handle = CreateFileW(
			path.c_str(),
			GENERIC_READ,
			FILE_SHARE_READ,
			nullptr,
			OPEN_EXISTING,
			FILE_FLAG_OPEN_REPARSE_POINT,
			nullptr);
		if (fh.handle == INVALID_HANDLE_VALUE)
		{
			out_error = "Could not open backup: " + path_utf8 + " (" +
				win32_error_message(GetLastError()) + ")";
			return false;
		}
		if (GetFileType(fh.handle) != FILE_TYPE_DISK)
		{
			out_error = "Could not open backup (not a regular file): " + path_utf8;
			return false;
		}
		FILE_BASIC_INFO info{};
		if (!GetFileInformationByHandleEx(fh.handle, FileBasicInfo, &info, sizeof(info)))
		{
			out_error = "Could not inspect backup: " + path_utf8 + " (" +
				win32_error_message(GetLastError()) + ")";
			return false;
		}
		if ((info.FileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) != 0u)
		{
			out_error = "Could not open backup (must be a regular file): " + path_utf8;
			return false;
		}
		LARGE_INTEGER file_size{};
		if (!GetFileSizeEx(fh.handle, &file_size) || file_size.QuadPart < 0)
		{
			out_error = "Could not inspect backup size: " + path_utf8;
			return false;
		}
		if (static_cast<std::uint64_t>(file_size.QuadPart) >
			static_cast<std::uint64_t>(max_bytes))
		{
			out_too_large = true;
			return false;
		}
		std::vector<char> chunk(64u * 1024u);
		for (;;)
		{
			const std::size_t allowance = (max_bytes - out_data.size()) + 1u;
			const DWORD to_read = static_cast<DWORD>(std::min<std::size_t>(chunk.size(), allowance));
			DWORD bytes_read = 0u;
			if (!ReadFile(fh.handle, chunk.data(), to_read, &bytes_read, nullptr))
			{
				out_error = "Failed to read backup: " + path_utf8 + " (" +
					win32_error_message(GetLastError()) + ")";
				return false;
			}
			if (bytes_read == 0u)
			{
				break;
			}
			const std::size_t got = static_cast<std::size_t>(bytes_read);
			if (got > max_bytes || out_data.size() > max_bytes - got)
			{
				out_too_large = true;
				return false;
			}
			out_data.append(chunk.data(), got);
		}
		return true;
#elif defined(__unix__) || defined(__APPLE__)
		int flags = O_RDONLY | O_NOFOLLOW;
#if defined(O_CLOEXEC)
		flags |= O_CLOEXEC;
#endif
#if defined(O_NONBLOCK)
		flags |= O_NONBLOCK;
#endif
		PosixFdGuard guard;
		guard.fd = ::open(path.c_str(), flags);
		if (guard.fd < 0)
		{
			const std::error_code open_ec(errno, std::generic_category());
			out_error = "Could not open backup: " + path_utf8 + " (" + open_ec.message() + ")";
			return false;
		}
		struct stat st{};
		if (::fstat(guard.fd, &st) != 0)
		{
			const std::error_code stat_ec(errno, std::generic_category());
			out_error = "Could not inspect backup: " + path_utf8 + " (" + stat_ec.message() + ")";
			return false;
		}
		if (!S_ISREG(st.st_mode))
		{
			out_error = "Could not open backup (must be a regular file): " + path_utf8;
			return false;
		}
		if (st.st_size > 0 && static_cast<std::uintmax_t>(st.st_size) > max_bytes)
		{
			out_too_large = true;
			return false;
		}
		std::vector<char> chunk(64u * 1024u);
		for (;;)
		{
			const std::size_t allowance = (max_bytes - out_data.size()) + 1u;
			const std::size_t to_read = std::min<std::size_t>(chunk.size(), allowance);
			const ssize_t got_signed = ::read(guard.fd, chunk.data(), to_read);
			if (got_signed < 0)
			{
				if (errno == EINTR)
				{
					continue;
				}
				const std::error_code read_ec(errno, std::generic_category());
				out_error = "Failed to read backup: " + path_utf8 + " (" + read_ec.message() + ")";
				return false;
			}
			if (got_signed == 0)
			{
				break;
			}
			const std::size_t got = static_cast<std::size_t>(got_signed);
			if (got > max_bytes || out_data.size() > max_bytes - got)
			{
				out_too_large = true;
				return false;
			}
			out_data.append(chunk.data(), got);
		}
		return true;
#else
		std::error_code ec;
		const std::filesystem::file_status st = std::filesystem::symlink_status(path, ec);
		if (ec || st.type() != std::filesystem::file_type::regular)
		{
			out_error = "Could not open backup: " + path_utf8;
			return false;
		}
		std::FILE* fp = std::fopen(path.c_str(), "rb");
		if (fp == nullptr)
		{
			out_error = "Could not open backup: " + path_utf8;
			return false;
		}
		struct FileCloser
		{
			std::FILE* handle = nullptr;
			~FileCloser()
			{
				if (this->handle != nullptr)
				{
					std::fclose(this->handle);
				}
			}
		} closer{ fp };
		std::vector<char> chunk(64u * 1024u);
		for (;;)
		{
			const std::size_t allowance = (max_bytes - out_data.size()) + 1u;
			const std::size_t to_read = std::min<std::size_t>(chunk.size(), allowance);
			const std::size_t got = std::fread(chunk.data(), 1u, to_read, fp);
			if (got > 0u)
			{
				if (got > max_bytes || out_data.size() > max_bytes - got)
				{
					out_too_large = true;
					return false;
				}
				out_data.append(chunk.data(), got);
			}
			if (got < to_read)
			{
				if (std::ferror(fp) != 0)
				{
					out_error = "Failed to read backup: " + path_utf8;
					return false;
				}
				break;
			}
		}
		return true;
#endif
	}

	std::string to_hex_u64(std::uint64_t value)
	{
		static constexpr char hex_digits[] = "0123456789abcdef";
		std::string out(16u, '0');
		for (std::size_t idx = 16u; idx > 0u; --idx)
		{
			out[idx - 1u] = hex_digits[value & 0xFu];
			value >>= 4u;
		}
		return out;
	}

	std::uint64_t current_process_id_u64() noexcept
	{
#if defined(_WIN32)
		return static_cast<std::uint64_t>(GetCurrentProcessId());
#elif defined(__unix__) || defined(__APPLE__)
		return static_cast<std::uint64_t>(::getpid());
#else
		return 0u;
#endif
	}

	std::uint64_t make_temp_salt(std::uint64_t stamp, std::uint64_t seq) noexcept
	{
		try
		{
			std::random_device rd;
			return (static_cast<std::uint64_t>(rd()) << 32u) ^
				static_cast<std::uint64_t>(rd());
		}
		catch (...)
		{
			const std::uint64_t tid = static_cast<std::uint64_t>(
				std::hash<std::thread::id>{}(std::this_thread::get_id()));
			return stamp ^ (seq * 0x9e3779b97f4a7c15ULL) ^ tid;
		}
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

	bool has_extension_ci(const std::filesystem::path& path, std::string_view expected_ext)
	{
		std::string ext = path_to_utf8(path.extension());
		std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char ch) {
			return static_cast<char>(std::tolower(ch));
		});
		return ext == expected_ext;
	}

	bool is_txt_filename(std::string_view name)
	{
		if (name.size() <= 4u)
		{
			return false;
		}
		std::string ext(name.substr(name.size() - 4u));
		std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char ch) {
			return static_cast<char>(std::tolower(ch));
		});
		return ext == ".txt";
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
		const std::optional<std::filesystem::path> raw_save_dir =
			utf8_to_path(manaclub::game::codec::trim_trailing_separators(save_dir_utf8));
		if (!raw_save_dir.has_value() || raw_save_dir->empty())
		{
			set_status(out_status, "Could not convert save directory path.");
			return std::nullopt;
		}
		const std::filesystem::path save_dir =
			manaclub::game::codec::normalize_path_for_symlink_check(*raw_save_dir);
		if (save_dir.empty())
		{
			set_status(out_status, "Could not convert save directory path.");
			return std::nullopt;
		}
		std::string dir_err;
		if (inspect_directory_nofollow(save_dir, "Save", dir_err) == DirCheckStatus::error)
		{
			set_status(out_status, dir_err);
			return std::nullopt;
		}
		const std::filesystem::path target_dir =
			manaclub::game::codec::normalize_path_for_symlink_check(save_dir / subdir_name);
		if (inspect_directory_nofollow(target_dir, label, dir_err) == DirCheckStatus::error)
		{
			set_status(out_status, dir_err);
			return std::nullopt;
		}
		return target_dir;
	}

	std::optional<std::filesystem::path> resolve_backups_directory(std::string* out_status)
	{
		return resolve_save_subdir("backups", "Backups", out_status);
	}

	bool find_newest_file_with_extension(
		const std::filesystem::path& dir,
		std::string_view dir_label_title,
		std::string_view dir_label_lower,
		std::string_view expected_ext,
		std::string_view not_found_prefix,
		std::string_view empty_prefix,
		std::filesystem::path& out_path,
		std::string* out_status)
	{
		std::string dir_err;
		const DirCheckStatus dir_status =
			inspect_directory_nofollow(dir, dir_label_title, dir_err);
		if (dir_status == DirCheckStatus::not_found)
		{
			set_status(out_status, std::string(not_found_prefix) + path_to_utf8(dir));
			return false;
		}
		if (dir_status == DirCheckStatus::error)
		{
			set_status(out_status, dir_err);
			return false;
		}

		struct Candidate
		{
			std::filesystem::path path;
			FileTimestamp mtime{};
			std::string name;
		};
		std::vector<Candidate> candidates;
		std::error_code ec;
		std::filesystem::directory_iterator it(dir, ec);
		if (ec)
		{
			set_status(
				out_status,
				"Failed to read " + std::string(dir_label_lower) + " directory (" +
					path_to_utf8(dir) + "): " + ec.message());
			return false;
		}

		std::error_code first_entry_ec;
		for (std::filesystem::directory_iterator end; !ec && it != end; it.increment(ec))
		{
			const std::filesystem::path entry_path = it->path();
			std::error_code entry_ec;
			const std::filesystem::file_status entry_st =
				std::filesystem::symlink_status(entry_path, entry_ec);
			if (entry_ec)
			{
				if (!is_not_found_error(entry_ec) && !first_entry_ec)
				{
					first_entry_ec = entry_ec;
				}
				continue;
			}
			if (entry_st.type() != std::filesystem::file_type::regular)
			{
				continue;
			}
			if (!has_extension_ci(entry_path, expected_ext))
			{
				continue;
			}
			FileTimestamp mtime{};
			if (!get_regular_file_mtime_nofollow(entry_path, mtime, entry_ec))
			{
				if (entry_ec && !is_not_found_error(entry_ec) && !first_entry_ec)
				{
					first_entry_ec = entry_ec;
				}
				continue;
			}
			candidates.push_back(Candidate{
				entry_path,
				mtime,
				path_to_utf8(entry_path.filename()),
			});
		}
		if (ec)
		{
			set_status(
				out_status,
				"Failed to read " + std::string(dir_label_lower) + " directory (" +
					path_to_utf8(dir) + "): " + ec.message());
			return false;
		}

		if (candidates.empty())
		{
			if (first_entry_ec)
			{
				set_status(
					out_status,
					"Failed to inspect " + std::string(dir_label_lower) + " directory (" +
						path_to_utf8(dir) + "): " + first_entry_ec.message());
				return false;
			}
			set_status(out_status, std::string(empty_prefix) + path_to_utf8(dir));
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
		return find_newest_file_with_extension(
			*imports_dir,
			"Imports",
			"imports",
			".zip",
			"No .zip packs found in ",
			"No .zip packs found in ",
			out_path,
			out_status);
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
		std::string dir_err;
		const std::filesystem::path parent_dir = target_dir.parent_path();
		if (!parent_dir.empty() &&
			inspect_directory_nofollow(parent_dir, "Save", dir_err) == DirCheckStatus::error)
		{
			set_status(out_status, dir_err);
			return false;
		}
		if (inspect_directory_nofollow(target_dir, dir_label, dir_err) == DirCheckStatus::error)
		{
			set_status(out_status, dir_err);
			return false;
		}

		std::error_code ec;
		std::filesystem::create_directories(target_dir, ec);
		if (ec)
		{
			set_status(
				out_status,
				"Could not create " + std::string(file_label) + " directory: " + ec.message());
			return false;
		}
		if (!parent_dir.empty() &&
			inspect_directory_nofollow(parent_dir, "Save", dir_err) != DirCheckStatus::ok)
		{
			set_status(
				out_status,
				dir_err.empty() ? "Save directory is unavailable." : dir_err);
			return false;
		}
		if (inspect_directory_nofollow(target_dir, dir_label, dir_err) != DirCheckStatus::ok)
		{
			set_status(
				out_status,
				dir_err.empty()
					? (std::string(dir_label) + " directory is unavailable.")
					: dir_err);
			return false;
		}

		const std::optional<std::filesystem::path> entry_name = utf8_to_path(filename);
		if (!entry_name.has_value())
		{
			set_status(out_status, "Could not convert " + std::string(file_label) + " filename.");
			return false;
		}

		const std::filesystem::path target_path = target_dir / *entry_name;
		std::string target_err;
		if (inspect_target_file_nofollow(target_path, dir_label, target_err) ==
			TargetCheckStatus::error)
		{
			set_status(out_status, target_err);
			return false;
		}

		static std::atomic<std::uint64_t> temp_counter{ 0u };
		const std::uint64_t pid = current_process_id_u64();
		std::filesystem::path temp_path;
		TempFileGuard temp_guard;

		constexpr int max_create_attempts = 16;
		bool opened = false;
#if defined(_WIN32)
		WinHandleGuard fh;
		for (int attempt = 0; attempt < max_create_attempts; ++attempt)
		{
			const std::uint64_t stamp = static_cast<std::uint64_t>(
				std::chrono::steady_clock::now().time_since_epoch().count());
			const std::uint64_t seq = temp_counter.fetch_add(1u, std::memory_order_relaxed) + 1u;
			const std::uint64_t salt = make_temp_salt(stamp, seq);
			temp_path = target_path;
			temp_path += "." + to_hex_u64(pid) + "." + to_hex_u64(stamp) + "." +
				to_hex_u64(seq) + "." + to_hex_u64(salt) + ".tmp";

			fh.handle = CreateFileW(
				temp_path.c_str(),
				GENERIC_WRITE,
				0u,
				nullptr,
				CREATE_NEW,
				FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT,
				nullptr);
			if (fh.handle != INVALID_HANDLE_VALUE)
			{
				opened = true;
				temp_guard.path = temp_path;
				temp_guard.active = true;
				break;
			}
			const DWORD create_err = GetLastError();
			if (create_err == ERROR_FILE_EXISTS || create_err == ERROR_ALREADY_EXISTS)
			{
				continue;
			}
			set_status(
				out_status,
				"Failed to create temporary " + std::string(file_label) + " file: " +
					win32_error_message(create_err));
			return false;
		}
		if (!opened)
		{
			set_status(out_status, "Failed to allocate unique temporary " + std::string(file_label) + " file.");
			return false;
		}
		if (GetFileType(fh.handle) != FILE_TYPE_DISK)
		{
			set_status(out_status, "Temporary " + std::string(file_label) + " path is not a disk file.");
			return false;
		}
		FILE_BASIC_INFO temp_info{};
		if (!GetFileInformationByHandleEx(fh.handle, FileBasicInfo, &temp_info, sizeof(temp_info)) ||
			(temp_info.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0u)
		{
			set_status(out_status, "Temporary " + std::string(file_label) + " file must not be a symlink or junction.");
			return false;
		}
		std::size_t offset = 0u;
		while (offset < content.size())
		{
			const DWORD chunk_len = static_cast<DWORD>(
				std::min<std::size_t>(content.size() - offset, 1024u * 1024u));
			DWORD bytes_written = 0u;
			if (!WriteFile(fh.handle, content.data() + offset, chunk_len, &bytes_written, nullptr) ||
				bytes_written == 0u)
			{
				set_status(
					out_status,
					"Failed to write " + std::string(file_label) + " file: " +
						path_to_utf8(target_path) + " (" + win32_error_message(GetLastError()) + ")");
				return false;
			}
			offset += static_cast<std::size_t>(bytes_written);
		}
		if (!FlushFileBuffers(fh.handle))
		{
			set_status(
				out_status,
				"Failed to flush " + std::string(file_label) + " file: " +
					win32_error_message(GetLastError()));
			return false;
		}
		fh.reset();

		// Atomic same-volume replace without deleting target_path on failure.
		bool moved = false;
		DWORD move_err = ERROR_SUCCESS;
		for (int attempt = 0; attempt < 5; ++attempt)
		{
			if (inspect_target_file_nofollow(target_path, dir_label, target_err) ==
				TargetCheckStatus::error)
			{
				set_status(out_status, target_err);
				return false;
			}
			if (MoveFileExW(
					temp_path.c_str(),
					target_path.c_str(),
					MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
			{
				moved = true;
				break;
			}
			move_err = GetLastError();
			if (move_err != ERROR_SHARING_VIOLATION && move_err != ERROR_LOCK_VIOLATION)
			{
				break;
			}
			Sleep(static_cast<DWORD>(10 * (attempt + 1)));
		}
		if (!moved)
		{
			set_status(
				out_status,
				"Failed to finalize " + std::string(file_label) + " file: " +
					win32_error_message(move_err));
			return false;
		}
		temp_guard.dismiss();
#elif defined(__unix__) || defined(__APPLE__)
		int open_flags = O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW;
#if defined(O_CLOEXEC)
		open_flags |= O_CLOEXEC;
#endif
		PosixFdGuard fd_guard;
		for (int attempt = 0; attempt < max_create_attempts; ++attempt)
		{
			const std::uint64_t stamp = static_cast<std::uint64_t>(
				std::chrono::steady_clock::now().time_since_epoch().count());
			const std::uint64_t seq = temp_counter.fetch_add(1u, std::memory_order_relaxed) + 1u;
			const std::uint64_t salt = make_temp_salt(stamp, seq);
			temp_path = target_path;
			temp_path += "." + to_hex_u64(pid) + "." + to_hex_u64(stamp) + "." +
				to_hex_u64(seq) + "." + to_hex_u64(salt) + ".tmp";

			fd_guard.fd = ::open(temp_path.c_str(), open_flags, 0600);
			if (fd_guard.fd >= 0)
			{
				opened = true;
				temp_guard.path = temp_path;
				temp_guard.active = true;
				break;
			}
			if (errno == EEXIST)
			{
				continue;
			}
			const std::error_code open_ec(errno, std::generic_category());
			set_status(
				out_status,
				"Failed to create temporary " + std::string(file_label) + " file: " +
					open_ec.message());
			return false;
		}
		if (!opened)
		{
			set_status(out_status, "Failed to allocate unique temporary " + std::string(file_label) + " file.");
			return false;
		}
		struct stat temp_st{};
		if (::fstat(fd_guard.fd, &temp_st) != 0 || !S_ISREG(temp_st.st_mode))
		{
			set_status(out_status, "Temporary " + std::string(file_label) + " path is not a regular file.");
			return false;
		}
		std::size_t offset = 0u;
		while (offset < content.size())
		{
			const ssize_t written = ::write(
				fd_guard.fd, content.data() + offset, content.size() - offset);
			if (written < 0)
			{
				if (errno == EINTR)
				{
					continue;
				}
				const std::error_code write_ec(errno, std::generic_category());
				set_status(
					out_status,
					"Failed to write " + std::string(file_label) + " file: " +
						path_to_utf8(target_path) + " (" + write_ec.message() + ")");
				return false;
			}
			if (written == 0)
			{
				set_status(
					out_status,
					"Failed to write " + std::string(file_label) + " file: " +
						path_to_utf8(target_path));
				return false;
			}
			offset += static_cast<std::size_t>(written);
		}
		while (::fsync(fd_guard.fd) != 0)
		{
			if (errno == EINTR)
			{
				continue;
			}
			const std::error_code sync_ec(errno, std::generic_category());
			set_status(
				out_status,
				"Failed to flush " + std::string(file_label) + " file: " + sync_ec.message());
			return false;
		}
		const int close_fd = fd_guard.fd;
		fd_guard.fd = -1;
		if (::close(close_fd) != 0)
		{
			const std::error_code close_ec(errno, std::generic_category());
			set_status(
				out_status,
				"Failed to close " + std::string(file_label) + " file: " + close_ec.message());
			return false;
		}
		if (inspect_target_file_nofollow(target_path, dir_label, target_err) ==
			TargetCheckStatus::error)
		{
			set_status(out_status, target_err);
			return false;
		}
		std::filesystem::rename(temp_path, target_path, ec);
		if (ec)
		{
			set_status(
				out_status,
				"Failed to finalize " + std::string(file_label) + " file: " + ec.message());
			return false;
		}
		temp_guard.dismiss();

		int dir_flags = O_RDONLY | O_NOFOLLOW;
#if defined(O_DIRECTORY)
		dir_flags |= O_DIRECTORY;
#endif
#if defined(O_CLOEXEC)
		dir_flags |= O_CLOEXEC;
#endif
		PosixFdGuard dir_guard;
		dir_guard.fd = ::open(target_dir.c_str(), dir_flags);
		if (dir_guard.fd >= 0)
		{
			while (::fsync(dir_guard.fd) != 0 && errno == EINTR)
			{
			}
		}
#else
		std::FILE* fp = nullptr;
		for (int attempt = 0; attempt < max_create_attempts; ++attempt)
		{
			const std::uint64_t stamp = static_cast<std::uint64_t>(
				std::chrono::steady_clock::now().time_since_epoch().count());
			const std::uint64_t seq = temp_counter.fetch_add(1u, std::memory_order_relaxed) + 1u;
			const std::uint64_t salt = make_temp_salt(stamp, seq);
			temp_path = target_path;
			temp_path += "." + to_hex_u64(pid) + "." + to_hex_u64(stamp) + "." +
				to_hex_u64(seq) + "." + to_hex_u64(salt) + ".tmp";

			fp = std::fopen(temp_path.c_str(), "wbx");
			if (fp != nullptr)
			{
				opened = true;
				temp_guard.path = temp_path;
				temp_guard.active = true;
				break;
			}
		}
		if (!opened)
		{
			set_status(out_status, "Failed to create temporary " + std::string(file_label) + " file.");
			return false;
		}
		const bool write_ok = content.empty() ||
			std::fwrite(content.data(), 1u, content.size(), fp) == content.size();
		const bool flush_ok = std::fflush(fp) == 0;
		const bool close_ok = std::fclose(fp) == 0;
		if (!write_ok || !flush_ok || !close_ok)
		{
			set_status(
				out_status,
				"Failed to write " + std::string(file_label) + " file: " +
					path_to_utf8(target_path));
			return false;
		}
		if (inspect_target_file_nofollow(target_path, dir_label, target_err) ==
			TargetCheckStatus::error)
		{
			set_status(out_status, target_err);
			return false;
		}
		std::filesystem::rename(temp_path, target_path, ec);
		if (ec)
		{
			set_status(
				out_status,
				"Failed to finalize " + std::string(file_label) + " file: " + ec.message());
			return false;
		}
		temp_guard.dismiss();
#endif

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
		const std::size_t max_bytes = manaclub::game::max_transfer_deck_code_bytes;
		// Each UTF-16 code unit maps to at least 1 UTF-8 byte, so scanning at
		// most max_bytes + 1 code units avoids huge transient allocations.
		const std::size_t scan_limit = std::min(max_wchars, max_bytes + 1u);
		std::size_t len = 0u;
		while (len < scan_limit && wide[len] != L'\0')
		{
			++len;
		}
		if (len == 0u)
		{
			GlobalUnlock(data);
			CloseClipboard();
			set_status(out_status, "Clipboard does not contain text.");
			return false;
		}
		if (len > max_bytes)
		{
			GlobalUnlock(data);
			CloseClipboard();
			set_status(out_status, "Clipboard text exceeds 64 KB limit.");
			return false;
		}

		const std::optional<std::string> converted = utf16_to_utf8(wide, len);
		GlobalUnlock(data);
		CloseClipboard();

		if (!converted.has_value())
		{
			set_status(out_status, "Could not decode clipboard text as UTF-8.");
			return false;
		}
		if (converted->size() > max_bytes)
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
		// Require a .txt extension so exports cannot overwrite manaclub.log or manaclub.log.1.
		if (!is_txt_filename(*safe_name))
		{
			set_status(out_status, "Diagnostics filename must end with .txt.");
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
		std::filesystem::path newest_backup;
		if (!find_newest_file_with_extension(
				*backups_dir,
				"Backups",
				"backups",
				".json",
				"No backups found in ",
				"No .json backups found in ",
				newest_backup,
				out_status))
		{
			return false;
		}

		std::string json;
		bool too_large = false;
		std::string read_err;
		if (!read_regular_file_bounded_nofollow(
				newest_backup,
				max_transfer_save_json_bytes,
				json,
				too_large,
				read_err))
		{
			if (too_large)
			{
				set_status(out_status, "Backup exceeds 1 MB limit: " + path_to_utf8(newest_backup));
			}
			else
			{
				set_status(
					out_status,
					read_err.empty()
						? ("Could not open backup: " + path_to_utf8(newest_backup))
						: read_err);
			}
			return false;
		}

		pending_import_slot() = std::move(json);
		set_status(out_status, "Loaded backup: " + path_to_utf8(newest_backup));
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
		if (text.size() > max_transfer_deck_code_bytes)
		{
			set_status(out_status, "Text exceeds 64 KB limit.");
			return false;
		}
		if (text.find('\0') != std::string::npos)
		{
			set_status(out_status, "Text contains an embedded NUL byte.");
			return false;
		}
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
				std::string dir_err;
				if (inspect_directory_nofollow(*imports_dir, "Imports", dir_err) ==
					DirCheckStatus::ok)
				{
					initial_dir_wide = imports_dir->wstring();
				}
			}

			OPENFILENAMEW ofn{};
			ofn.lStructSize = sizeof(ofn);
			ofn.hwndOwner = GetActiveWindow();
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
			false,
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
			false,
		};
		set_status(out_status, "Validating pack ZIP: " + path_to_utf8(fallback_zip.filename()));
		return true;
#endif
	}

	std::optional<PackZipImportEvent> poll_imported_pack_zip()
	{
#if defined(__EMSCRIPTEN__)
		std::array<char, 4096> buf{};
		const int written = manaclub_bridge_poll_pack_zip(
			buf.data(), static_cast<int>(buf.size()));
		if (written <= 0 || static_cast<std::size_t>(written) >= buf.size())
		{
			return std::nullopt;
		}
		const std::string payload(buf.data(), static_cast<std::size_t>(written));
		PackZipImportEvent evt;
		if (payload[0] == 'D')
		{
			const std::string_view staged = std::string_view(payload).substr(1u);
			if (!is_valid_web_staged_pack_dir(staged))
			{
				evt.ok = false;
				evt.is_staged_dir = false;
				evt.error = "Invalid staged pack directory path.";
				return evt;
			}
			evt.ok = true;
			evt.is_staged_dir = true;
			evt.path.assign(staged);
		}
		else
		{
			evt.ok = false;
			evt.is_staged_dir = false;
			evt.already_announced = (payload[0] == 'A');
			evt.error = (payload[0] == 'E' || payload[0] == 'A') ? payload.substr(1u) : payload;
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
			std::size_t i = 0u;
			while (i < text.size())
			{
				const unsigned char lead = static_cast<unsigned char>(text[i]);
				std::size_t seq_len = 0u;
				std::uint32_t cp = 0u;
				if (lead < 0x80u)
				{
					seq_len = 1u;
					cp = lead;
				}
				else if ((lead & 0xE0u) == 0xC0u && i + 1u < text.size())
				{
					const unsigned char b1 = static_cast<unsigned char>(text[i + 1u]);
					if ((b1 & 0xC0u) == 0x80u)
					{
						const std::uint32_t v =
							((static_cast<std::uint32_t>(lead & 0x1Fu) << 6u) |
							 static_cast<std::uint32_t>(b1 & 0x3Fu));
						if (v >= 0x80u)
						{
							seq_len = 2u;
							cp = v;
						}
					}
				}
				else if ((lead & 0xF0u) == 0xE0u && i + 2u < text.size())
				{
					const unsigned char b1 = static_cast<unsigned char>(text[i + 1u]);
					const unsigned char b2 = static_cast<unsigned char>(text[i + 2u]);
					if ((b1 & 0xC0u) == 0x80u && (b2 & 0xC0u) == 0x80u)
					{
						const std::uint32_t v =
							((static_cast<std::uint32_t>(lead & 0x0Fu) << 12u) |
							 (static_cast<std::uint32_t>(b1 & 0x3Fu) << 6u) |
							 static_cast<std::uint32_t>(b2 & 0x3Fu));
						if (v >= 0x800u && !(v >= 0xD800u && v <= 0xDFFFu))
						{
							seq_len = 3u;
							cp = v;
						}
					}
				}
				else if ((lead & 0xF8u) == 0xF0u && i + 3u < text.size())
				{
					const unsigned char b1 = static_cast<unsigned char>(text[i + 1u]);
					const unsigned char b2 = static_cast<unsigned char>(text[i + 2u]);
					const unsigned char b3 = static_cast<unsigned char>(text[i + 3u]);
					if ((b1 & 0xC0u) == 0x80u && (b2 & 0xC0u) == 0x80u && (b3 & 0xC0u) == 0x80u)
					{
						const std::uint32_t v =
							((static_cast<std::uint32_t>(lead & 0x07u) << 18u) |
							 (static_cast<std::uint32_t>(b1 & 0x3Fu) << 12u) |
							 (static_cast<std::uint32_t>(b2 & 0x3Fu) << 6u) |
							 static_cast<std::uint32_t>(b3 & 0x3Fu));
						if (v >= 0x10000u && v <= 0x10FFFFu)
						{
							seq_len = 4u;
							cp = v;
						}
					}
				}
				if (seq_len == 0u)
				{
					++i;
					continue;
				}
				if (is_stripped_accessibility_cp(cp))
				{
					if (!safe.empty() && safe.back() != ' ')
					{
						if (safe.size() >= max_aria_bytes)
						{
							break;
						}
						safe.push_back(' ');
					}
					i += seq_len;
					continue;
				}
				if (safe.size() + seq_len > max_aria_bytes)
				{
					break;
				}
				safe.append(text.data() + i, seq_len);
				i += seq_len;
			}
			while (!safe.empty() && safe.back() == ' ')
			{
				safe.pop_back();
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
