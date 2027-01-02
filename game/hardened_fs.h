#pragma once

#include "engine/assets/json.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>

namespace manaclub::game::fs_hardening
{
	template <typename CharT>
	bool is_path_sep(CharT ch) noexcept
	{
#if defined(_WIN32)
		return ch == static_cast<CharT>('/') || ch == static_cast<CharT>('\\');
#else
		return ch == static_cast<CharT>('/');
#endif
	}

#if defined(_WIN32)
	template <typename CharT>
	bool is_ascii_alpha_char(CharT ch) noexcept
	{
		return (ch >= static_cast<CharT>('a') && ch <= static_cast<CharT>('z')) ||
			(ch >= static_cast<CharT>('A') && ch <= static_cast<CharT>('Z'));
	}

	template <typename CharT>
	bool equals_ascii_ci(CharT ch, char lower_target) noexcept
	{
		if (ch >= static_cast<CharT>('A') && ch <= static_cast<CharT>('Z'))
		{
			ch = static_cast<CharT>(
				ch + (static_cast<CharT>('a') - static_cast<CharT>('A')));
		}
		return ch == static_cast<CharT>(lower_target);
	}

	template <typename CharT>
	std::size_t unc_root_prefix_length(
		std::basic_string_view<CharT> raw,
		std::size_t start) noexcept
	{
		std::size_t pos = start;
		while (pos < raw.size() && is_path_sep(raw[pos]))
		{
			++pos;
		}
		const std::size_t server_start = pos;
		while (pos < raw.size() && !is_path_sep(raw[pos]))
		{
			++pos;
		}
		if (pos > server_start && pos < raw.size())
		{
			while (pos < raw.size() && is_path_sep(raw[pos]))
			{
				++pos;
			}
			const std::size_t share_start = pos;
			while (pos < raw.size() && !is_path_sep(raw[pos]))
			{
				++pos;
			}
			if (pos > share_start && pos < raw.size() && is_path_sep(raw[pos]))
			{
				return pos + 1u;
			}
			return pos;
		}
		return start;
	}
#endif

	// Computes the protected root prefix length so trailing separator trimming
	// preserves Windows roots including X:\, \\?\X:\, \\.\X:\, \\server\share\,
	// and \\?\UNC\server\share\ (MSVC path::root_path() truncates some of these).
	template <typename CharT>
	std::size_t root_prefix_length(std::basic_string_view<CharT> raw) noexcept
	{
#if defined(_WIN32)
		if (raw.size() >= 8u &&
			is_path_sep(raw[0]) && is_path_sep(raw[1]) &&
			(raw[2] == static_cast<CharT>('?') || raw[2] == static_cast<CharT>('.')) &&
			is_path_sep(raw[3]) &&
			equals_ascii_ci(raw[4], 'u') &&
			equals_ascii_ci(raw[5], 'n') &&
			equals_ascii_ci(raw[6], 'c') &&
			is_path_sep(raw[7]))
		{
			return unc_root_prefix_length(raw, 8u);
		}
		if (raw.size() >= 7u &&
			is_path_sep(raw[0]) && is_path_sep(raw[1]) &&
			(raw[2] == static_cast<CharT>('?') || raw[2] == static_cast<CharT>('.')) &&
			is_path_sep(raw[3]) &&
			is_ascii_alpha_char(raw[4]) && raw[5] == static_cast<CharT>(':') &&
			is_path_sep(raw[6]))
		{
			return 7u;
		}
		if (raw.size() >= 3u &&
			is_ascii_alpha_char(raw[0]) && raw[1] == static_cast<CharT>(':') &&
			is_path_sep(raw[2]))
		{
			return 3u;
		}
		if (raw.size() >= 2u && is_path_sep(raw[0]) && is_path_sep(raw[1]))
		{
			return unc_root_prefix_length(raw, 2u);
		}
		if (!raw.empty() && is_path_sep(raw[0]))
		{
			return 1u;
		}
		return 0u;
#else
		if (!raw.empty() && is_path_sep(raw[0]))
		{
			return 1u;
		}
		return 0u;
#endif
	}

	template <typename CharT>
	std::basic_string_view<CharT> trim_trailing_separators_view(
		std::basic_string_view<CharT> raw) noexcept
	{
		const std::size_t min_len = root_prefix_length(raw);
		for (;;)
		{
			while (raw.size() > min_len && is_path_sep(raw.back()))
			{
				raw.remove_suffix(1u);
			}
			if (raw.size() >= min_len + 2u &&
				raw.back() == static_cast<CharT>('.') &&
				is_path_sep(raw[raw.size() - 2u]))
			{
				raw.remove_suffix(1u);
				continue;
			}
			if (min_len > 0u &&
				raw.size() == min_len + 1u &&
				raw.back() == static_cast<CharT>('.') &&
				is_path_sep(raw[min_len - 1u]))
			{
				raw.remove_suffix(1u);
				continue;
			}
			break;
		}
		return raw;
	}

	// Strips trailing separators and "." components without collapsing "..",
	// preventing POSIX lstat() / symlink_status() from dereferencing a
	// symlink path ending in "/" or "/.".
	std::filesystem::path normalize_for_symlink_check(const std::filesystem::path& path);

	enum class EntryKind
	{
		not_found,
		regular,
		directory,
		link_or_reparse,
		other,
		error,
	};

	struct EntryStatus
	{
		EntryKind kind = EntryKind::error;
		std::string error_message;
	};

	EntryStatus inspect_entry_nofollow(const std::filesystem::path& raw_path);

#if defined(_WIN32)
	using NativeHandle = void*;

	class HandleGuard
	{
	public:
		HandleGuard() noexcept;
		explicit HandleGuard(NativeHandle handle) noexcept;
		~HandleGuard() noexcept;

		HandleGuard(const HandleGuard&) = delete;
		HandleGuard& operator=(const HandleGuard&) = delete;

		NativeHandle get() const noexcept { return this->handle_; }
		bool valid() const noexcept;
		void reset() noexcept;
		void reset(NativeHandle handle) noexcept;
		bool close() noexcept;

	private:
		NativeHandle handle_ = nullptr;
	};

	void validate_regular_file_handle(
		NativeHandle handle,
		const std::string& display_path,
		bool reject_symlink);

	std::string read_handle_bytes_bounded(
		NativeHandle handle,
		const std::string& display_path,
		std::size_t max_bytes);

	std::string read_handle_bounded(
		NativeHandle handle,
		const std::string& display_path,
		std::size_t max_bytes,
		bool reject_symlink = true);

	std::wstring get_final_path_by_handle(
		NativeHandle handle,
		const std::string& display_path);

	bool is_direct_child_final_path(
		std::wstring_view dir_final_path,
		std::wstring_view file_final_path,
		std::wstring_view leaf) noexcept;
#elif defined(__unix__) || defined(__APPLE__) || defined(__EMSCRIPTEN__)
	class FdGuard
	{
	public:
		explicit FdGuard(int fd = -1) noexcept
			: fd_(fd)
		{
		}

		~FdGuard() noexcept
		{
			static_cast<void>(this->close());
		}

		FdGuard(const FdGuard&) = delete;
		FdGuard& operator=(const FdGuard&) = delete;

		int get() const noexcept { return this->fd_; }
		bool valid() const noexcept { return this->fd_ >= 0; }

		void reset(int fd = -1) noexcept
		{
			static_cast<void>(this->close());
			this->fd_ = fd;
		}

		int close() noexcept;

	private:
		int fd_ = -1;
	};

	std::string read_fd_bounded(
		int fd,
		const std::string& display_path,
		std::size_t max_bytes,
		bool reject_symlink = true);
#endif

	void require_real_directory(
		const std::filesystem::path& dir_path,
		const std::string& label,
		const std::string& kind_label);

	class PinnedDirectory
	{
	public:
		PinnedDirectory(
			const std::filesystem::path& raw_dir,
			const std::string& label,
			const std::string& kind_label);

		PinnedDirectory(const PinnedDirectory&) = delete;
		PinnedDirectory& operator=(const PinnedDirectory&) = delete;

		const std::filesystem::path& path() const noexcept { return this->dir_; }
#if defined(_WIN32)
		NativeHandle handle() const noexcept { return this->handle_.get(); }
#elif defined(__unix__) || defined(__APPLE__) || defined(__EMSCRIPTEN__)
		int fd() const noexcept { return this->fd_.get(); }
#endif

	private:
		std::filesystem::path dir_;
#if defined(_WIN32)
		HandleGuard handle_;
#elif defined(__unix__) || defined(__APPLE__) || defined(__EMSCRIPTEN__)
		FdGuard fd_;
#endif
	};

	std::optional<labrador::JsonDocument> read_json_file_bounded_nofollow(
		const std::filesystem::path& raw_path,
		const std::string& display_path,
		std::size_t max_bytes,
		std::size_t max_depth,
		bool required,
		bool reject_symlink = true,
		std::string* out_raw = nullptr);

	std::optional<labrador::JsonDocument> read_json_file_bounded_from_dir(
		const PinnedDirectory& pinned_dir,
		std::string_view leaf,
		const std::string& display_path,
		std::size_t max_bytes,
		std::size_t max_depth,
		bool required);

	std::string generate_temp_suffix(std::atomic<std::uint64_t>& counter);

	void require_writable_json_target(
		const std::filesystem::path& target,
		const std::string& path);

	void write_json_file_atomic_hardened(const std::string& path, std::string_view json);

	std::filesystem::path resolve_canonical_like(const std::filesystem::path& path) noexcept;

	bool is_path_contained(
		const std::filesystem::path& root,
		const std::filesystem::path& candidate);

	void require_contained_regular_file(
		const std::filesystem::path& root_dir,
		const std::filesystem::path& file_path,
		const std::string& label);

	inline bool is_not_found_error(const std::error_code& ec) noexcept
	{
		return ec == std::errc::no_such_file_or_directory;
	}

	struct QuarantineResult
	{
		bool quarantined = false;
		std::string path;
		std::string error;
	};

	inline std::string corrupt_path_for(const std::string& path)
	{
		return path + ".corrupt";
	}

	QuarantineResult quarantine_corrupt_file(
		const std::string& path,
		std::size_t max_copy_bytes);
}

namespace manaclub::game::codec
{
	// Strips trailing separators and "." components without collapsing "..",
	// preventing POSIX lstat() / symlink_status() from dereferencing a
	// symlink path ending in "/" or "/.".
	std::string trim_trailing_separators(std::string_view raw);
	std::filesystem::path normalize_path_for_symlink_check(const std::filesystem::path& path);

	// Fail-closed directory check: returns true only when the normalized path
	// exists as a real directory (not a symlink, NTFS junction, or reparse
	// point). Returns false on not_found, non-directory, link/reparse, or any
	// inspection error.
	bool is_real_directory_nofollow(const std::filesystem::path& path) noexcept;

	// Fail-closed symlink/reparse/junction check: returns true for symlinks,
	// NTFS junctions/reparse points, and any inspection error other than
	// not_found. Returns false only when the entry is absent or verified not
	// to be a link/reparse point.
	bool is_symlink_entry(const std::filesystem::path& path) noexcept;

	std::optional<labrador::JsonDocument> read_optional_json_file_bounded(
		const std::string& path,
		std::size_t max_bytes,
		std::size_t max_depth,
		bool reject_symlink = true,
		std::string* out_raw = nullptr);

	labrador::JsonDocument read_json_file_bounded(
		const std::string& path,
		std::size_t max_bytes,
		std::size_t max_depth,
		bool reject_symlink = true,
		std::string* out_raw = nullptr);
}
