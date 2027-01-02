#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace manaclub::game
{
inline constexpr std::size_t max_transfer_save_json_bytes = 1u * 1024u * 1024u;
inline constexpr std::size_t max_transfer_deck_code_bytes = 64u * 1024u;
inline constexpr std::size_t max_transfer_diagnostics_bytes = 2u * 1024u * 1024u;

// Exports save JSON text as a downloadable file (Web) or under
// <user_save_directory("ManaClub")>/backups/<filename> (Windows).
bool export_save_json_file(const std::string& filename, const std::string& json,
						   std::string* out_status = nullptr);

// Exports a plain-text diagnostics report as a downloadable file (Web,
// text/plain;charset=utf-8) or under <user_save_directory("ManaClub")>/logs/<filename>
// (desktop, sanitizing filename to a safe basename).
bool export_diagnostics_text_file(const std::string& filename, const std::string& text,
								  std::string* out_status = nullptr);

// Begins an import flow (Web file/modal picker) or immediately loads the
// newest .json backup from <user_save_directory("ManaClub")>/backups/
// (Windows) into the pending slot polled by poll_imported_save_json().
bool request_import_save_json(std::string* out_status = nullptr);

// Returns and clears the most recently imported save JSON, if any.
std::optional<std::string> poll_imported_save_json();

// Copies UTF-8 text to the platform clipboard (or Web bridge fallback).
bool copy_text_to_clipboard(const std::string& text, std::string* out_status = nullptr);

// Opens a paste dialog (Web) or immediately reads the Windows clipboard
// into the pending slot polled by poll_pasted_text().
bool request_paste_text(const std::string& title, const std::string& initial_text,
						std::string* out_status = nullptr);

// Returns and clears the most recently pasted text, if any.
std::optional<std::string> poll_pasted_text();

struct PackZipImportEvent
{
	bool ok = false;
	bool is_staged_dir = false;
	std::string path;
	std::string error;
	bool already_announced = false;
};

// Begins a .zip pack import flow (Web file picker via ManaClubBridge, or
// Desktop native GetOpenFileNameW picker with <user_save_directory>/imports/
// fallback for non-interactive/non-Windows environments).
bool request_import_pack_zip(std::string* out_status = nullptr);

// Returns and clears the next queued pack ZIP import event (either a
// staged IDBFS directory on Web, a selected .zip path on Desktop, or an
// error diagnostic).
std::optional<PackZipImportEvent> poll_imported_pack_zip();

// True when the active platform delivers imported/pasted text asynchronously
// through an external modal UI (browser builds with window.ManaClubBridge).
bool supports_async_modal_transfer() noexcept;

// True on WebKit browsers (Safari / iOS) not running in standalone PWA mode,
// where ITP may evict IndexedDB saves after inactivity.
bool is_non_standalone_webkit() noexcept;

// Announces UTF-8 text to Web screen readers via
// window.ManaClubBridge.announce(text, assertive) backed by visually hidden
// aria-live polite/assertive regions. No-op on desktop builds.
void announce_aria(std::string_view text, bool assertive = false) noexcept;

// Triggers a short Web haptic pulse via window.ManaClubBridge.vibrate(duration_ms, intensity).
// No-op on desktop builds or when unsupported.
void trigger_web_haptic(int duration_ms, float intensity = 0.5f) noexcept;

// Cancels any active Web vibration via window.ManaClubBridge.stopVibrate().
// No-op on desktop builds.
void stop_web_haptic() noexcept;
} // namespace manaclub::game
