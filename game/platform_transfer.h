#pragma once

#include <optional>
#include <string>

namespace manaclub::game
{
	// Exports save JSON text as a downloadable file (Web) or under
	// <user_save_directory("ManaClub")>/backups/<filename> (Windows).
	bool export_save_json_file(
		const std::string& filename,
		const std::string& json,
		std::string* out_status = nullptr);

	// Begins an import flow (Web file/modal picker) or immediately loads the
	// newest .json backup from <user_save_directory("ManaClub")>/backups/
	// (Windows) into the pending slot polled by poll_imported_save_json().
	bool request_import_save_json(std::string* out_status = nullptr);

	// Returns and clears the most recently imported save JSON, if any.
	std::optional<std::string> poll_imported_save_json();

	// Copies UTF-8 text to the platform clipboard (or Web bridge fallback).
	bool copy_text_to_clipboard(
		const std::string& text,
		std::string* out_status = nullptr);

	// Opens a paste dialog (Web) or immediately reads the Windows clipboard
	// into the pending slot polled by poll_pasted_text().
	bool request_paste_text(
		const std::string& title,
		const std::string& initial_text,
		std::string* out_status = nullptr);

	// Returns and clears the most recently pasted text, if any.
	std::optional<std::string> poll_pasted_text();

	// True when the active platform delivers imported/pasted text asynchronously
	// through an external modal UI (browser builds with window.ManaClubBridge).
	bool supports_async_modal_transfer() noexcept;
}
