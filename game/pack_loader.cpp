#include "game/pack_loader.h"

#include "engine/app/content_root.h"
#include "engine/assets/json.h"
#include "engine/core/file_path.h"
#include "game/json_codec.h"
#include "rules/ai.h"
#include "rules/card.h"
#include "rules/mana.h"
#include "rules/match.h"
#include "world/puzzle.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <limits>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#elif defined(__unix__) || defined(__APPLE__) || defined(__EMSCRIPTEN__)
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#else
#include <fstream>
#endif

namespace manaclub::game
{
	namespace
	{
		constexpr std::array<std::string_view, 23> k_pack_manifest_allowed = {
			"schema_version",
			"id",
			"display_name",
			"currency_name",
			"min_deck_size",
			"max_copies_per_card",
			"max_creature_slots",
			"max_support_slots",
			"starter_decks",
			"audio",
			"art_sheets",
			"duplicate_refund",
			"singles_pricing",
			"author",
			"version",
			"description",
			"icon",
			"crafting_shards",
			"shop_deals",
			"foil_pricing",
			"limited_entry_fees",
			"cosmetics",
			"limited_cubes",
		};

		// Mirrors world/pack.cpp limits to reject oversized untrusted packs before allocation.
		constexpr std::size_t k_max_booster_slots = 32u;
		constexpr int k_max_booster_slot_count = 64;
		constexpr int k_max_booster_total_cards = 64;
		constexpr int k_max_cube_pack_count = 24;
		constexpr int k_max_cube_pack_size = 64;
		constexpr int k_max_cube_total_draft_cards = 512;
		constexpr int k_max_cube_sealed_pool_size = 512;
		constexpr std::size_t k_max_puzzle_zone_cards = 256u;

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

		std::filesystem::path read_env_packs_dir()
		{
#if defined(_WIN32)
			struct FreeDeleter
			{
				void operator()(void* ptr) const noexcept
				{
					std::free(ptr);
				}
			};
			wchar_t* raw = nullptr;
			std::size_t len = 0u;
			if (_wdupenv_s(&raw, &len, L"MANACLUB_PACKS_DIR") != 0 || raw == nullptr)
			{
				return {};
			}
			const std::unique_ptr<wchar_t, FreeDeleter> guard(raw);
			return std::filesystem::path(guard.get());
#else
			const char* raw = std::getenv("MANACLUB_PACKS_DIR");
			if (raw == nullptr || *raw == '\0')
			{
				return {};
			}
			return labrador::path_from_utf8(raw);
#endif
		}

		// Strips trailing separators and "." components without collapsing "..",
		// preventing POSIX lstat() / symlink_status() from dereferencing a
		// symlink path ending in "/" or "/.".
		std::filesystem::path normalize_for_symlink_check(const std::filesystem::path& path)
		{
			if (path.empty())
			{
				return path;
			}
			const std::basic_string_view<std::filesystem::path::value_type> native_view(
				path.native());
			const std::basic_string_view<std::filesystem::path::value_type> trimmed =
				trim_trailing_separators_view(native_view);
			if (trimmed.empty() || trimmed.size() == native_view.size())
			{
				return path;
			}
			return std::filesystem::path(std::filesystem::path::string_type(trimmed));
		}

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

		EntryStatus inspect_entry_nofollow(const std::filesystem::path& raw_path)
		{
			const std::filesystem::path path = normalize_for_symlink_check(raw_path);
			if (path.empty())
			{
				return { EntryKind::not_found, {} };
			}
#if defined(_WIN32)
			const DWORD attrs = GetFileAttributesW(path.c_str());
			if (attrs == INVALID_FILE_ATTRIBUTES)
			{
				const DWORD win_err = GetLastError();
				if (win_err == ERROR_FILE_NOT_FOUND || win_err == ERROR_PATH_NOT_FOUND)
				{
					return { EntryKind::not_found, {} };
				}
				return { EntryKind::error,
					std::system_category().message(static_cast<int>(win_err)) };
			}
			if ((attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0u)
			{
				return { EntryKind::link_or_reparse, {} };
			}
			if ((attrs & FILE_ATTRIBUTE_DIRECTORY) != 0u)
			{
				return { EntryKind::directory, {} };
			}
			if ((attrs & FILE_ATTRIBUTE_DEVICE) != 0u)
			{
				return { EntryKind::other, {} };
			}
			return { EntryKind::regular, {} };
#else
			std::error_code status_ec;
			const std::filesystem::file_status status =
				std::filesystem::symlink_status(path, status_ec);
			if (status_ec)
			{
				if (status_ec == std::errc::no_such_file_or_directory)
				{
					return { EntryKind::not_found, {} };
				}
				return { EntryKind::error, status_ec.message() };
			}
			switch (status.type())
			{
			case std::filesystem::file_type::not_found:
				return { EntryKind::not_found, {} };
			case std::filesystem::file_type::regular:
				return { EntryKind::regular, {} };
			case std::filesystem::file_type::directory:
				return { EntryKind::directory, {} };
			case std::filesystem::file_type::symlink:
				return { EntryKind::link_or_reparse, {} };
			default:
				return { EntryKind::other, {} };
			}
#endif
		}

#if defined(_WIN32)
		class HandleGuard
		{
		public:
			explicit HandleGuard(HANDLE handle = INVALID_HANDLE_VALUE) noexcept
				: handle_(handle)
			{
			}

			~HandleGuard() noexcept
			{
				static_cast<void>(this->close());
			}

			HandleGuard(const HandleGuard&) = delete;
			HandleGuard& operator=(const HandleGuard&) = delete;

			HANDLE get() const noexcept { return this->handle_; }
			bool valid() const noexcept { return this->handle_ != INVALID_HANDLE_VALUE; }

			void reset(HANDLE handle = INVALID_HANDLE_VALUE) noexcept
			{
				static_cast<void>(this->close());
				this->handle_ = handle;
			}

			bool close() noexcept
			{
				if (this->handle_ == INVALID_HANDLE_VALUE)
				{
					return true;
				}
				const bool ok = CloseHandle(this->handle_) != 0;
				this->handle_ = INVALID_HANDLE_VALUE;
				return ok;
			}

		private:
			HANDLE handle_ = INVALID_HANDLE_VALUE;
		};

		void validate_regular_file_handle(
			HANDLE handle,
			const std::string& display_path,
			bool reject_symlink)
		{
			BY_HANDLE_FILE_INFORMATION file_info{};
			if (!GetFileInformationByHandle(handle, &file_info))
			{
				throw std::runtime_error(
					"read_json_file - unable to inspect '" + display_path + "'");
			}
			if (reject_symlink && (file_info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0u)
			{
				throw std::runtime_error(
					"read_json_file - symlink is not permitted: '" + display_path + "'");
			}
			if ((file_info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0u)
			{
				throw std::runtime_error(
					"read_json_file - '" + display_path + "' is a directory");
			}
			if (GetFileType(handle) != FILE_TYPE_DISK)
			{
				throw std::runtime_error(
					"read_json_file - '" + display_path + "' is not a regular file");
			}
		}

		std::string read_handle_bytes_bounded(
			HANDLE handle,
			const std::string& display_path,
			std::size_t max_bytes)
		{
			std::string text;
			std::vector<char> chunk(codec::k_read_chunk_size);
			for (;;)
			{
				DWORD bytes_read = 0u;
				if (!ReadFile(
						handle,
						chunk.data(),
						static_cast<DWORD>(chunk.size()),
						&bytes_read,
						nullptr))
				{
					throw std::runtime_error(
						"read_json_file - read error in '" + display_path + "'");
				}
				if (bytes_read == 0u)
				{
					break;
				}
				const std::size_t got = static_cast<std::size_t>(bytes_read);
				if (got > max_bytes || text.size() > max_bytes - got)
				{
					throw std::runtime_error(
						"'" + display_path + "': JSON size exceeds limit of " +
						std::to_string(max_bytes) + " bytes.");
				}
				text.append(chunk.data(), got);
			}
			return text;
		}

		std::string read_handle_bounded(
			HANDLE handle,
			const std::string& display_path,
			std::size_t max_bytes,
			bool reject_symlink = true)
		{
			validate_regular_file_handle(handle, display_path, reject_symlink);
			return read_handle_bytes_bounded(handle, display_path, max_bytes);
		}

		std::wstring get_final_path_by_handle(
			HANDLE handle,
			const std::string& display_path)
		{
			constexpr DWORD k_flags = FILE_NAME_NORMALIZED | VOLUME_NAME_NT;
			constexpr DWORD k_max_chars = 32768u;
			std::wstring buffer(260u, L'\0');
			for (int attempt = 0; attempt < 4; ++attempt)
			{
				const DWORD needed = GetFinalPathNameByHandleW(
					handle,
					buffer.data(),
					static_cast<DWORD>(buffer.size()),
					k_flags);
				if (needed == 0u)
				{
					const DWORD win_err = GetLastError();
					throw std::runtime_error(
						"read_json_file - unable to resolve handle path for '" +
						display_path + "': " +
						std::system_category().message(static_cast<int>(win_err)));
				}
				if (needed < buffer.size())
				{
					buffer.resize(static_cast<std::size_t>(needed));
					return buffer;
				}
				if (needed >= k_max_chars)
				{
					throw std::runtime_error(
						"read_json_file - resolved path too long for '" +
						display_path + "'.");
				}
				buffer.resize(static_cast<std::size_t>(needed) + 1u);
			}
			throw std::runtime_error(
				"read_json_file - resolved path changed repeatedly for '" +
				display_path + "'.");
		}

		bool is_direct_child_final_path(
			std::wstring_view dir_final_path,
			std::wstring_view file_final_path,
			std::wstring_view leaf) noexcept
		{
			constexpr std::size_t k_max_compare_chars = 32768u;
			if (dir_final_path.empty() || file_final_path.empty() || leaf.empty() ||
				dir_final_path.size() > k_max_compare_chars ||
				file_final_path.size() > k_max_compare_chars ||
				leaf.size() > k_max_compare_chars)
			{
				return false;
			}
			const std::size_t dir_len = dir_final_path.size();
			if (file_final_path.size() <= dir_len)
			{
				return false;
			}
			if (CompareStringOrdinal(
					file_final_path.data(),
					static_cast<int>(dir_len),
					dir_final_path.data(),
					static_cast<int>(dir_len),
					TRUE) != CSTR_EQUAL)
			{
				return false;
			}
			std::size_t leaf_start = dir_len;
			if (!is_path_sep(dir_final_path.back()))
			{
				if (!is_path_sep(file_final_path[leaf_start]))
				{
					return false;
				}
				++leaf_start;
			}
			const std::wstring_view actual_leaf = file_final_path.substr(leaf_start);
			if (actual_leaf.empty() ||
				actual_leaf.find(L'\\') != std::wstring_view::npos ||
				actual_leaf.find(L'/') != std::wstring_view::npos)
			{
				return false;
			}
			return CompareStringOrdinal(
				actual_leaf.data(),
				static_cast<int>(actual_leaf.size()),
				leaf.data(),
				static_cast<int>(leaf.size()),
				TRUE) == CSTR_EQUAL;
		}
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

			int close() noexcept
			{
				if (this->fd_ < 0)
				{
					return 0;
				}
				const int rc = ::close(this->fd_);
				this->fd_ = -1;
				return rc;
			}

		private:
			int fd_ = -1;
		};

		std::string read_fd_bounded(
			int fd,
			const std::string& display_path,
			std::size_t max_bytes,
			bool reject_symlink = true)
		{
			struct stat file_stat{};
			if (::fstat(fd, &file_stat) != 0)
			{
				throw std::runtime_error(
					"read_json_file - unable to inspect '" + display_path + "'");
			}
			if (reject_symlink && S_ISLNK(file_stat.st_mode))
			{
				throw std::runtime_error(
					"read_json_file - symlink is not permitted: '" + display_path + "'");
			}
			if (S_ISDIR(file_stat.st_mode))
			{
				throw std::runtime_error(
					"read_json_file - '" + display_path + "' is a directory");
			}
			if (!S_ISREG(file_stat.st_mode))
			{
				throw std::runtime_error(
					"read_json_file - '" + display_path + "' is not a regular file");
			}

			std::string text;
			std::vector<char> chunk(codec::k_read_chunk_size);
			for (;;)
			{
				const ssize_t bytes_read = ::read(fd, chunk.data(), chunk.size());
				if (bytes_read < 0)
				{
					if (errno == EINTR)
					{
						continue;
					}
					throw std::runtime_error(
						"read_json_file - read error in '" + display_path + "'");
				}
				if (bytes_read == 0)
				{
					break;
				}
				const std::size_t got = static_cast<std::size_t>(bytes_read);
				if (got > max_bytes || text.size() > max_bytes - got)
				{
					throw std::runtime_error(
						"'" + display_path + "': JSON size exceeds limit of " +
						std::to_string(max_bytes) + " bytes.");
				}
				text.append(chunk.data(), got);
			}
			return text;
		}
#endif

		void require_real_directory(
			const std::filesystem::path& dir_path,
			const std::string& label,
			const std::string& kind_label)
		{
			const EntryStatus status = inspect_entry_nofollow(dir_path);
			if (status.kind == EntryKind::error)
			{
				throw std::runtime_error(
					label + ": unable to inspect " + kind_label + " (" +
					status.error_message + ").");
			}
			if (status.kind == EntryKind::link_or_reparse)
			{
				throw std::runtime_error(
					label + ": symlinked " + kind_label + " is not permitted.");
			}
			if (status.kind != EntryKind::directory)
			{
				throw std::runtime_error(
					label + ": " + kind_label + " is not a directory.");
			}
		}

		class PinnedDirectory
		{
		public:
			PinnedDirectory(
				const std::filesystem::path& raw_dir,
				const std::string& label,
				const std::string& kind_label)
				: dir_(normalize_for_symlink_check(raw_dir))
			{
				require_real_directory(this->dir_, label, kind_label);
#if defined(_WIN32)
				this->handle_.reset(CreateFileW(
					this->dir_.c_str(),
					FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES,
					FILE_SHARE_READ | FILE_SHARE_WRITE,
					nullptr,
					OPEN_EXISTING,
					FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
					nullptr));
				if (!this->handle_.valid())
				{
					const DWORD win_err = GetLastError();
					if (win_err == ERROR_FILE_NOT_FOUND || win_err == ERROR_PATH_NOT_FOUND)
					{
						throw std::runtime_error(
							label + ": " + kind_label + " is not a directory.");
					}
					throw std::runtime_error(
						label + ": unable to open " + kind_label + " (" +
						std::system_category().message(static_cast<int>(win_err)) + ").");
				}
				BY_HANDLE_FILE_INFORMATION dir_info{};
				if (!GetFileInformationByHandle(this->handle_.get(), &dir_info))
				{
					throw std::runtime_error(
						label + ": unable to inspect " + kind_label + ".");
				}
				if ((dir_info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0u)
				{
					throw std::runtime_error(
						label + ": symlinked " + kind_label + " is not permitted.");
				}
				if ((dir_info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0u)
				{
					throw std::runtime_error(
						label + ": " + kind_label + " is not a directory.");
				}
#elif defined(__unix__) || defined(__APPLE__) || defined(__EMSCRIPTEN__)
				int open_flags = O_RDONLY | O_NOFOLLOW;
#ifdef O_DIRECTORY
				open_flags |= O_DIRECTORY;
#endif
#ifdef O_CLOEXEC
				open_flags |= O_CLOEXEC;
#endif
				this->fd_.reset(::open(this->dir_.c_str(), open_flags));
				if (!this->fd_.valid())
				{
					const int open_err = errno;
					if (open_err == ELOOP)
					{
						throw std::runtime_error(
							label + ": symlinked " + kind_label + " is not permitted.");
					}
					if (open_err == ENOENT || open_err == ENOTDIR)
					{
						throw std::runtime_error(
							label + ": " + kind_label + " is not a directory.");
					}
					throw std::runtime_error(
						label + ": unable to open " + kind_label + " (" +
						std::error_code(open_err, std::generic_category()).message() + ").");
				}
				struct stat dir_stat{};
				if (::fstat(this->fd_.get(), &dir_stat) != 0)
				{
					const int stat_err = errno;
					throw std::runtime_error(
						label + ": unable to inspect " + kind_label + " (" +
						std::error_code(stat_err, std::generic_category()).message() + ").");
				}
				if (!S_ISDIR(dir_stat.st_mode))
				{
					throw std::runtime_error(
						label + ": " + kind_label + " is not a directory.");
				}
#endif
			}

			PinnedDirectory(const PinnedDirectory&) = delete;
			PinnedDirectory& operator=(const PinnedDirectory&) = delete;

			const std::filesystem::path& path() const noexcept { return this->dir_; }
#if defined(_WIN32)
			HANDLE handle() const noexcept { return this->handle_.get(); }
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
			std::string* out_raw = nullptr)
		{
			const std::filesystem::path normalized = normalize_for_symlink_check(raw_path);
			std::string text;
#if defined(_WIN32)
			DWORD flags = FILE_ATTRIBUTE_NORMAL | FILE_FLAG_BACKUP_SEMANTICS;
			if (reject_symlink)
			{
				flags |= FILE_FLAG_OPEN_REPARSE_POINT;
			}
			const HandleGuard file_guard(CreateFileW(
				normalized.c_str(),
				GENERIC_READ,
				FILE_SHARE_READ,
				nullptr,
				OPEN_EXISTING,
				flags,
				nullptr));
			if (!file_guard.valid())
			{
				const DWORD win_err = GetLastError();
				if (!required &&
					(win_err == ERROR_FILE_NOT_FOUND || win_err == ERROR_PATH_NOT_FOUND))
				{
					return std::nullopt;
				}
				throw std::runtime_error(
					"read_json_file - cannot open '" + display_path + "': " +
					std::system_category().message(static_cast<int>(win_err)));
			}
			text = read_handle_bounded(file_guard.get(), display_path, max_bytes, reject_symlink);
#elif defined(__unix__) || defined(__APPLE__) || defined(__EMSCRIPTEN__)
			int open_flags = O_RDONLY;
			if (reject_symlink)
			{
				open_flags |= O_NOFOLLOW;
			}
#ifdef O_CLOEXEC
			open_flags |= O_CLOEXEC;
#endif
#ifdef O_NONBLOCK
			open_flags |= O_NONBLOCK;
#endif
			const FdGuard fd_guard(::open(normalized.c_str(), open_flags));
			if (!fd_guard.valid())
			{
				const int open_err = errno;
				if (!required && open_err == ENOENT)
				{
					return std::nullopt;
				}
				if (reject_symlink && open_err == ELOOP)
				{
					throw std::runtime_error(
						"read_json_file - symlink is not permitted: '" + display_path + "'");
				}
				throw std::runtime_error(
					"read_json_file - cannot open '" + display_path + "': " +
					std::error_code(open_err, std::generic_category()).message());
			}
			text = read_fd_bounded(fd_guard.get(), display_path, max_bytes, reject_symlink);
#else
			EntryStatus status;
			if (reject_symlink)
			{
				status = inspect_entry_nofollow(normalized);
			}
			else
			{
				std::error_code status_ec;
				const std::filesystem::file_status st =
					std::filesystem::status(normalized, status_ec);
				if (status_ec)
				{
					status = (status_ec == std::errc::no_such_file_or_directory)
						? EntryStatus{ EntryKind::not_found, {} }
						: EntryStatus{ EntryKind::error, status_ec.message() };
				}
				else if (st.type() == std::filesystem::file_type::not_found)
				{
					status = { EntryKind::not_found, {} };
				}
				else if (st.type() == std::filesystem::file_type::directory)
				{
					status = { EntryKind::directory, {} };
				}
				else if (st.type() == std::filesystem::file_type::regular)
				{
					status = { EntryKind::regular, {} };
				}
				else
				{
					status = { EntryKind::other, {} };
				}
			}
			if (status.kind == EntryKind::not_found && !required)
			{
				return std::nullopt;
			}
			if (status.kind == EntryKind::error)
			{
				throw std::runtime_error(
					"read_json_file - cannot inspect '" + display_path + "': " +
					status.error_message);
			}
			if (reject_symlink && status.kind == EntryKind::link_or_reparse)
			{
				throw std::runtime_error(
					"read_json_file - symlink is not permitted: '" + display_path + "'");
			}
			if (status.kind == EntryKind::directory)
			{
				throw std::runtime_error(
					"read_json_file - '" + display_path + "' is a directory");
			}
			if (status.kind != EntryKind::regular)
			{
				throw std::runtime_error(
					"read_json_file - cannot open '" + display_path + "'");
			}
			std::ifstream file(normalized, std::ios::binary);
			if (!file)
			{
				throw std::runtime_error(
					"read_json_file - cannot open '" + display_path + "'");
			}
			std::vector<char> chunk(codec::k_read_chunk_size);
			while (file.read(chunk.data(), static_cast<std::streamsize>(chunk.size())) ||
				file.gcount() > 0)
			{
				const std::size_t got = static_cast<std::size_t>(file.gcount());
				if (got > max_bytes || text.size() > max_bytes - got)
				{
					throw std::runtime_error(
						"'" + display_path + "': JSON size exceeds limit of " +
						std::to_string(max_bytes) + " bytes.");
				}
				text.append(chunk.data(), got);
			}
			if (file.bad() || !file.eof())
			{
				throw std::runtime_error(
					"read_json_file - read error in '" + display_path + "'");
			}
#endif
			codec::check_json_depth_and_size(text, display_path, max_bytes, max_depth);
			labrador::JsonDocument doc = labrador::parse_json(text, display_path);
			if (out_raw != nullptr)
			{
				*out_raw = std::move(text);
			}
			return doc;
		}

		std::optional<labrador::JsonDocument> read_json_file_bounded_from_dir(
			const PinnedDirectory& pinned_dir,
			std::string_view leaf,
			const std::string& display_path,
			std::size_t max_bytes,
			std::size_t max_depth,
			bool required)
		{
			if (leaf.empty() || leaf == "." || leaf == ".." ||
				leaf.find('/') != std::string_view::npos ||
				leaf.find('\\') != std::string_view::npos ||
				leaf.find('\0') != std::string_view::npos)
			{
				throw std::runtime_error(
					display_path + ": invalid pack file leaf name.");
			}
#if defined(_WIN32)
			if (leaf.find(':') != std::string_view::npos)
			{
				throw std::runtime_error(
					display_path + ": invalid pack file leaf name.");
			}
			const std::filesystem::path leaf_path = labrador::path_from_utf8(leaf);
			const std::filesystem::path full_path =
				normalize_for_symlink_check(pinned_dir.path() / leaf_path);
			const HandleGuard file_guard(CreateFileW(
				full_path.c_str(),
				GENERIC_READ,
				FILE_SHARE_READ,
				nullptr,
				OPEN_EXISTING,
				FILE_ATTRIBUTE_NORMAL | FILE_FLAG_BACKUP_SEMANTICS |
					FILE_FLAG_OPEN_REPARSE_POINT,
				nullptr));
			if (!file_guard.valid())
			{
				const DWORD win_err = GetLastError();
				if (!required &&
					(win_err == ERROR_FILE_NOT_FOUND || win_err == ERROR_PATH_NOT_FOUND))
				{
					return std::nullopt;
				}
				throw std::runtime_error(
					"read_json_file - cannot open '" + display_path + "': " +
					std::system_category().message(static_cast<int>(win_err)));
			}
			validate_regular_file_handle(file_guard.get(), display_path, true);
			const std::wstring dir_final_path =
				get_final_path_by_handle(pinned_dir.handle(), display_path);
			const std::wstring file_final_path =
				get_final_path_by_handle(file_guard.get(), display_path);
			if (!is_direct_child_final_path(dir_final_path, file_final_path, leaf_path.native()))
			{
				throw std::runtime_error(
					display_path + ": file path escapes pinned pack directory.");
			}
			const std::string text =
				read_handle_bytes_bounded(file_guard.get(), display_path, max_bytes);
			codec::check_json_depth_and_size(text, display_path, max_bytes, max_depth);
			return labrador::parse_json(text, display_path);
#elif defined(__unix__) || defined(__APPLE__) || defined(__EMSCRIPTEN__)
			const std::string leaf_name(leaf);
			int open_flags = O_RDONLY | O_NOFOLLOW;
#ifdef O_CLOEXEC
			open_flags |= O_CLOEXEC;
#endif
#ifdef O_NONBLOCK
			open_flags |= O_NONBLOCK;
#endif
			const FdGuard fd_guard(::openat(pinned_dir.fd(), leaf_name.c_str(), open_flags));
			if (!fd_guard.valid())
			{
				const int open_err = errno;
				if (!required && open_err == ENOENT)
				{
					return std::nullopt;
				}
				if (open_err == ELOOP)
				{
					throw std::runtime_error(
						"read_json_file - symlink is not permitted: '" + display_path + "'");
				}
				throw std::runtime_error(
					"read_json_file - cannot open '" + display_path + "': " +
					std::error_code(open_err, std::generic_category()).message());
			}
			const std::string text = read_fd_bounded(fd_guard.get(), display_path, max_bytes);
			codec::check_json_depth_and_size(text, display_path, max_bytes, max_depth);
			return labrador::parse_json(text, display_path);
#else
			const std::filesystem::path full_path =
				pinned_dir.path() / labrador::path_from_utf8(leaf);
			return read_json_file_bounded_nofollow(
				full_path, display_path, max_bytes, max_depth, required);
#endif
		}

		std::string generate_temp_suffix(std::atomic<std::uint64_t>& counter)
		{
			static const std::string process_salt = []()
			{
				std::random_device device;
				std::uint64_t value =
					(static_cast<std::uint64_t>(device()) << 32u) ^
					static_cast<std::uint64_t>(device());
				value ^= static_cast<std::uint64_t>(
					std::chrono::steady_clock::now().time_since_epoch().count());
				constexpr char hex[] = "0123456789abcdef";
				std::string text(16u, '0');
				for (std::size_t i = 0u; i < 16u; ++i)
				{
					text[15u - i] = hex[(value >> (i * 4u)) & 0xFu];
				}
				return text;
			}();
			const std::uint64_t token = counter.fetch_add(1u, std::memory_order_relaxed);
			return ".tmp." + process_salt + "." + std::to_string(token);
		}

		void require_writable_json_target(
			const std::filesystem::path& target,
			const std::string& path)
		{
			const EntryStatus target_status = inspect_entry_nofollow(target);
			if (target_status.kind == EntryKind::error)
			{
				throw std::runtime_error(
					"write_json_file - unable to inspect '" + path + "': " +
					target_status.error_message);
			}
			if (target_status.kind == EntryKind::link_or_reparse)
			{
				throw std::runtime_error(
					"write_json_file - symlink target is not permitted: '" + path + "'");
			}
			if (target_status.kind != EntryKind::not_found &&
				target_status.kind != EntryKind::regular)
			{
				throw std::runtime_error(
					"write_json_file - target is not a regular file: '" + path + "'");
			}
		}

		void write_json_file_atomic_hardened(const std::string& path, std::string_view json)
		{
			if (path.empty())
			{
				throw std::invalid_argument("write_json_file - path must not be empty.");
			}
			const std::filesystem::path target = labrador::path_from_utf8(path);
			const std::filesystem::path filename = target.filename();
			if (filename.empty() || filename == "." || filename == "..")
			{
				throw std::invalid_argument(
					"write_json_file - path '" + path + "' has no valid filename.");
			}
			const std::filesystem::path parent = target.parent_path();
			if (!parent.empty())
			{
				const EntryStatus parent_status = inspect_entry_nofollow(parent);
				if (parent_status.kind == EntryKind::not_found)
				{
					std::error_code mkdir_ec;
					std::filesystem::create_directories(parent, mkdir_ec);
					if (mkdir_ec)
					{
						throw std::runtime_error(
							"write_json_file - could not create directory for '" + path +
							"': " + mkdir_ec.message());
					}
					require_real_directory(parent, path, "parent directory");
				}
				else
				{
					require_real_directory(parent, path, "parent directory");
				}
			}
			require_writable_json_target(target, path);

			struct TempFileGuard
			{
				std::filesystem::path temp_path;
				bool active = true;

				~TempFileGuard() noexcept
				{
					if (this->active)
					{
						std::error_code ignored;
						std::filesystem::remove(this->temp_path, ignored);
					}
				}
			};

			static std::atomic<std::uint64_t> temp_counter{ 0u };
			constexpr int k_max_temp_attempts = 16;
			for (int attempt = 0; attempt < k_max_temp_attempts; ++attempt)
			{
				const std::filesystem::path temp = parent / (
					filename.native() +
					labrador::path_from_utf8(generate_temp_suffix(temp_counter)).native());
#if defined(_WIN32)
				HANDLE raw_handle = CreateFileW(
					temp.c_str(),
					GENERIC_WRITE,
					0,
					nullptr,
					CREATE_NEW,
					FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT,
					nullptr);
				if (raw_handle == INVALID_HANDLE_VALUE)
				{
					const DWORD win_err = GetLastError();
					if (win_err == ERROR_FILE_EXISTS || win_err == ERROR_ALREADY_EXISTS)
					{
						continue;
					}
					throw std::runtime_error(
						"write_json_file - could not create temporary file for '" + path +
						"': " + std::system_category().message(static_cast<int>(win_err)));
				}
				TempFileGuard temp_guard{ temp, true };
				HandleGuard file_guard(raw_handle);
				BY_HANDLE_FILE_INFORMATION temp_info{};
				if (!GetFileInformationByHandle(file_guard.get(), &temp_info) ||
					(temp_info.dwFileAttributes &
						(FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) != 0u ||
					GetFileType(file_guard.get()) != FILE_TYPE_DISK)
				{
					throw std::runtime_error(
						"write_json_file - temporary file validation failed for '" + path + "'.");
				}
				std::size_t written_total = 0u;
				while (written_total < json.size())
				{
					const std::size_t remaining = json.size() - written_total;
					const DWORD to_write = static_cast<DWORD>(std::min<std::size_t>(
						remaining, static_cast<std::size_t>(std::numeric_limits<DWORD>::max())));
					DWORD written_now = 0u;
					if (!WriteFile(
							file_guard.get(),
							json.data() + written_total,
							to_write,
							&written_now,
							nullptr) ||
						written_now == 0u)
					{
						throw std::runtime_error(
							"write_json_file - failed while writing '" + path + "'.");
					}
					written_total += static_cast<std::size_t>(written_now);
				}
				if (!FlushFileBuffers(file_guard.get()))
				{
					throw std::runtime_error(
						"write_json_file - failed to flush '" + path + "'.");
				}
				if (!file_guard.close())
				{
					throw std::runtime_error(
						"write_json_file - failed to close temporary file for '" + path + "'.");
				}
				require_writable_json_target(target, path);
				if (!MoveFileExW(
						temp.c_str(),
						target.c_str(),
						MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
				{
					const DWORD move_err = GetLastError();
					throw std::runtime_error(
						"write_json_file - could not replace '" + path + "': " +
						std::system_category().message(static_cast<int>(move_err)));
				}
				temp_guard.active = false;
				return;
#elif defined(__unix__) || defined(__APPLE__) || defined(__EMSCRIPTEN__)
				int open_flags = O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW;
#ifdef O_CLOEXEC
				open_flags |= O_CLOEXEC;
#endif
				const int raw_fd = ::open(temp.c_str(), open_flags, 0600);
				if (raw_fd < 0)
				{
					const int open_err = errno;
					if (open_err == EEXIST)
					{
						continue;
					}
					throw std::runtime_error(
						"write_json_file - could not create temporary file for '" + path +
						"': " + std::error_code(open_err, std::generic_category()).message());
				}
				TempFileGuard temp_guard{ temp, true };
				FdGuard fd_guard(raw_fd);
				struct stat temp_stat{};
				if (::fstat(fd_guard.get(), &temp_stat) != 0 || !S_ISREG(temp_stat.st_mode))
				{
					throw std::runtime_error(
						"write_json_file - temporary file validation failed for '" + path + "'.");
				}
				std::size_t written_total = 0u;
				while (written_total < json.size())
				{
					const std::size_t remaining = json.size() - written_total;
					const ssize_t written_now =
						::write(fd_guard.get(), json.data() + written_total, remaining);
					if (written_now < 0)
					{
						if (errno == EINTR)
						{
							continue;
						}
						throw std::runtime_error(
							"write_json_file - failed while writing '" + path + "'.");
					}
					if (written_now == 0)
					{
						throw std::runtime_error(
							"write_json_file - short write while writing '" + path + "'.");
					}
					written_total += static_cast<std::size_t>(written_now);
				}
				if (::fsync(fd_guard.get()) != 0)
				{
					const int sync_err = errno;
					if (sync_err != EINVAL && sync_err != ENOSYS && sync_err != ENOTSUP)
					{
						throw std::runtime_error(
							"write_json_file - failed to fsync '" + path + "': " +
							std::error_code(sync_err, std::generic_category()).message());
					}
				}
				if (fd_guard.close() != 0)
				{
					throw std::runtime_error(
						"write_json_file - failed to close temporary file for '" + path + "'.");
				}
				require_writable_json_target(target, path);
				std::error_code rename_ec;
				std::filesystem::rename(temp, target, rename_ec);
				if (rename_ec)
				{
					throw std::runtime_error(
						"write_json_file - could not replace '" + path + "': " +
						rename_ec.message());
				}
				temp_guard.active = false;
				const std::filesystem::path sync_dir =
					parent.empty() ? std::filesystem::path(".") : parent;
				int dir_flags = O_RDONLY | O_NOFOLLOW;
#ifdef O_DIRECTORY
				dir_flags |= O_DIRECTORY;
#endif
#ifdef O_CLOEXEC
				dir_flags |= O_CLOEXEC;
#endif
				const int dir_fd = ::open(sync_dir.c_str(), dir_flags);
				if (dir_fd >= 0)
				{
					static_cast<void>(::fsync(dir_fd));
					static_cast<void>(::close(dir_fd));
				}
				return;
#else
				labrador::write_json_file(path.c_str(), json);
				return;
#endif
			}
			throw std::runtime_error(
				"write_json_file - exhausted unique temporary filenames for '" + path + "'.");
		}

		std::filesystem::path resolve_canonical_like(const std::filesystem::path& path) noexcept
		{
			std::error_code ec;
			std::filesystem::path canon = std::filesystem::canonical(path, ec);
			if (!ec && !canon.empty())
			{
				return canon;
			}
			ec.clear();
			std::filesystem::path weak = std::filesystem::weakly_canonical(path, ec);
			if (!ec && !weak.empty())
			{
				return weak;
			}
			ec.clear();
			std::filesystem::path abs = std::filesystem::absolute(path, ec);
			if (!ec && !abs.empty())
			{
				return abs.lexically_normal();
			}
			return path.lexically_normal();
		}

		bool is_path_contained(
			const std::filesystem::path& root,
			const std::filesystem::path& candidate)
		{
			const std::filesystem::path root_norm = resolve_canonical_like(root);
			const std::filesystem::path cand_norm = resolve_canonical_like(candidate);
			auto r_it = root_norm.begin();
			auto c_it = cand_norm.begin();
			for (; r_it != root_norm.end(); ++r_it)
			{
				if (r_it->empty())
				{
					continue;
				}
				if (c_it == cand_norm.end() || *c_it != *r_it)
				{
					return false;
				}
				++c_it;
			}
			while (c_it != cand_norm.end() && c_it->empty())
			{
				++c_it;
			}
			return c_it != cand_norm.end();
		}

		void require_contained_regular_file(
			const std::filesystem::path& root_dir,
			const std::filesystem::path& file_path,
			const std::string& label)
		{
			const EntryStatus status = inspect_entry_nofollow(file_path);
			if (status.kind == EntryKind::error)
			{
				throw std::runtime_error(
					label + ": unable to inspect file (" + status.error_message + ").");
			}
			if (status.kind == EntryKind::link_or_reparse)
			{
				throw std::runtime_error(label + ": symlinked file is not permitted.");
			}
			if (status.kind != EntryKind::not_found && status.kind != EntryKind::regular)
			{
				throw std::runtime_error(label + ": path is not a regular file.");
			}
			if (!is_path_contained(root_dir, file_path))
			{
				throw std::runtime_error(label + ": file path escapes pack directory.");
			}
		}

		void require_valid_slug(
			std::string_view value,
			const std::string& where,
			std::string_view field_name)
		{
			if (!world::is_valid_slug(value))
			{
				throw std::runtime_error(
					where + " field '" + std::string(field_name) + "' value '" +
					std::string(value) + "' must be a valid ASCII slug ([a-z0-9_-]+, 1.." +
					std::to_string(world::max_slug_length) + " chars).");
			}
		}

		void validate_optional_asset_slug(
			std::string_view value,
			const std::string& where,
			std::string_view field_name)
		{
			if (!value.empty())
			{
				require_valid_slug(value, where, field_name);
			}
		}

		std::string join_path(const std::string& dir, std::string_view file)
		{
			if (dir.empty() || dir.back() == '/' || dir.back() == '\\')
			{
				return dir + std::string(file);
			}
			return dir + "/" + std::string(file);
		}

		std::string read_active_pack_file(const std::string& path)
		{
			const std::optional<labrador::JsonDocument> doc_opt = read_json_file_bounded_nofollow(
				labrador::path_from_utf8(path),
				path,
				max_pack_json_bytes,
				max_json_nesting_depth,
				true);
			const labrador::JsonValue root = doc_opt->root();
			constexpr std::array<std::string_view, 1> allowed = { "active_pack" };
			root.reject_unknown_keys(allowed);

			const std::string active_pack = root.identifier("active_pack");
			require_valid_slug(active_pack, root.where(), "active_pack");
			return active_pack;
		}

		world::PackAudioConfig load_audio_config(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 6> allowed = {
				"club_bgm",
				"duel_bgm",
				"boss_bgm",
				"cup_bgm",
				"puzzle_bgm",
				"victory_bgm",
			};
			node.reject_unknown_keys(allowed);

			world::PackAudioConfig audio;
			audio.club_bgm = node.string_or("club_bgm", "");
			audio.duel_bgm = node.string_or("duel_bgm", "");
			audio.boss_bgm = node.string_or("boss_bgm", "");
			audio.cup_bgm = node.string_or("cup_bgm", "");
			audio.puzzle_bgm = node.string_or("puzzle_bgm", "");
			audio.victory_bgm = node.string_or("victory_bgm", "");
			return audio;
		}

		world::PackArtSheets load_art_sheets(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 6> allowed = {
				"card_art",
				"portraits",
				"badges",
				"overworld",
				"card_back",
				"card_frames",
			};
			node.reject_unknown_keys(allowed);

			world::PackArtSheets sheets;
			sheets.card_art = node.string_or("card_art", "");
			sheets.portraits = node.string_or("portraits", "");
			sheets.badges = node.string_or("badges", "");
			sheets.overworld = node.string_or("overworld", "");
			sheets.card_back = node.string_or("card_back", "");
			sheets.card_frames = node.string_or("card_frames", "");
			return sheets;
		}

		world::DuplicateRefundConfig load_duplicate_refund(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 3> allowed = {
				"common",
				"uncommon",
				"rare",
			};
			node.reject_unknown_keys(allowed);

			world::DuplicateRefundConfig refund;
			refund.common = node.integer_or("common", refund.common);
			refund.uncommon = node.integer_or("uncommon", refund.uncommon);
			refund.rare = node.integer_or("rare", refund.rare);
			return refund;
		}

		world::SinglesPricing load_singles_pricing(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 3> allowed = {
				"common",
				"uncommon",
				"rare",
			};
			node.reject_unknown_keys(allowed);

			world::SinglesPricing pricing;
			pricing.common = node.integer_or("common", pricing.common);
			pricing.uncommon = node.integer_or("uncommon", pricing.uncommon);
			pricing.rare = node.integer_or("rare", pricing.rare);
			return pricing;
		}

		world::CraftingShardsConfig load_crafting_shards(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 6> allowed = {
				"refund_common",
				"refund_uncommon",
				"refund_rare",
				"cost_common",
				"cost_uncommon",
				"cost_rare",
			};
			node.reject_unknown_keys(allowed);

			world::CraftingShardsConfig cfg;
			cfg.refund_common = node.integer_or("refund_common", cfg.refund_common);
			cfg.refund_uncommon = node.integer_or("refund_uncommon", cfg.refund_uncommon);
			cfg.refund_rare = node.integer_or("refund_rare", cfg.refund_rare);
			cfg.cost_common = node.integer_or("cost_common", cfg.cost_common);
			cfg.cost_uncommon = node.integer_or("cost_uncommon", cfg.cost_uncommon);
			cfg.cost_rare = node.integer_or("cost_rare", cfg.cost_rare);
			return cfg;
		}

		world::ShopDealsConfig load_shop_deals(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 4> allowed = {
				"deal_count",
				"discount_percent",
				"refresh_interval_duels",
				"reroll_cost",
			};
			node.reject_unknown_keys(allowed);

			world::ShopDealsConfig cfg;
			cfg.deal_count = node.integer_or("deal_count", cfg.deal_count);
			cfg.discount_percent = node.integer_or("discount_percent", cfg.discount_percent);
			cfg.refresh_interval_duels =
				node.integer_or("refresh_interval_duels", cfg.refresh_interval_duels);
			cfg.reroll_cost = node.integer_or("reroll_cost", cfg.reroll_cost);
			return cfg;
		}

		world::FoilPricingConfig load_foil_pricing(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 3> allowed = {
				"common",
				"uncommon",
				"rare",
			};
			node.reject_unknown_keys(allowed);

			world::FoilPricingConfig cfg;
			cfg.common = node.integer_or("common", cfg.common);
			cfg.uncommon = node.integer_or("uncommon", cfg.uncommon);
			cfg.rare = node.integer_or("rare", cfg.rare);
			return cfg;
		}

		world::LimitedEntryFeesConfig load_limited_entry_fees(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 2> allowed = {
				"keeper_draft_fee",
				"keeper_sealed_fee",
			};
			node.reject_unknown_keys(allowed);

			world::LimitedEntryFeesConfig cfg;
			cfg.keeper_draft_fee = node.integer_or("keeper_draft_fee", cfg.keeper_draft_fee);
			cfg.keeper_sealed_fee = node.integer_or("keeper_sealed_fee", cfg.keeper_sealed_fee);
			return cfg;
		}

		std::vector<world::CosmeticDef> load_cosmetics(const labrador::JsonValue& arr)
		{
			constexpr std::array<std::string_view, 13> allowed = {
				"id",
				"name",
				"description",
				"kind",
				"price",
				"required_badges",
				"art_key",
				"primary_hex",
				"secondary_hex",
				"accent_hex",
				"default_unlocked",
				"target_card_id",
				"quest_only",
			};
			codec::require_element_limit(arr, arr.size(), codec::k_max_array_items, "cosmetics");
			std::vector<world::CosmeticDef> items;
			items.reserve(arr.size());
			for (std::size_t i = 0; i < arr.size(); ++i)
			{
				const labrador::JsonValue node = arr.at(i);
				node.reject_unknown_keys(allowed);

				world::CosmeticDef c;
				c.id = node.identifier("id");
				c.name = node.string("name");
				c.description = node.string_or("description", "");
				c.kind = codec::parse_enum_field(node, "kind", world::parse_cosmetic_kind);
				c.price = node.integer_or("price", c.price);
				c.required_badges = node.integer_or("required_badges", 0);
				c.art_key = node.string_or("art_key", "");
				c.primary_hex = node.string_or("primary_hex", "");
				c.secondary_hex = node.string_or("secondary_hex", "");
				c.accent_hex = node.string_or("accent_hex", "");
				c.default_unlocked = node.boolean_or("default_unlocked", false);
				c.target_card_id = node.string_or("target_card_id", "");
				c.quest_only = node.boolean_or("quest_only", false);
				items.push_back(std::move(c));
			}
			return items;
		}

		std::vector<world::LimitedCubeDef> load_limited_cubes(const labrador::JsonValue& arr)
		{
			constexpr std::array<std::string_view, 8> allowed = {
				"id",
				"name",
				"description",
				"singleton",
				"pack_count",
				"pack_size",
				"sealed_pool_size",
				"card_ids",
			};
			codec::require_element_limit(arr, arr.size(), 64u, "limited_cubes");
			std::vector<world::LimitedCubeDef> cubes;
			cubes.reserve(arr.size());
			for (std::size_t i = 0; i < arr.size(); ++i)
			{
				const labrador::JsonValue node = arr.at(i);
				node.reject_unknown_keys(allowed);

				world::LimitedCubeDef cube;
				cube.id = node.identifier("id");
				cube.name = node.string("name");
				cube.description = node.string_or("description", "");
				cube.singleton = node.boolean_or("singleton", cube.singleton);
				cube.pack_count = node.integer_or("pack_count", cube.pack_count);
				cube.pack_size = node.integer_or("pack_size", cube.pack_size);
				cube.sealed_pool_size = node.integer_or("sealed_pool_size", cube.sealed_pool_size);
				if (cube.pack_count > k_max_cube_pack_count)
				{
					throw std::runtime_error(
						node.where() + ": limited cube '" + cube.id +
						"' field 'pack_count' (" + std::to_string(cube.pack_count) +
						") exceeds max (" + std::to_string(k_max_cube_pack_count) + ").");
				}
				if (cube.pack_size > k_max_cube_pack_size)
				{
					throw std::runtime_error(
						node.where() + ": limited cube '" + cube.id +
						"' field 'pack_size' (" + std::to_string(cube.pack_size) +
						") exceeds max (" + std::to_string(k_max_cube_pack_size) + ").");
				}
				if (cube.pack_count > 0 && cube.pack_size > 0)
				{
					const std::int64_t draft_total_cards =
						static_cast<std::int64_t>(cube.pack_count) *
						static_cast<std::int64_t>(cube.pack_size);
					if (draft_total_cards > static_cast<std::int64_t>(k_max_cube_total_draft_cards))
					{
						throw std::runtime_error(
							node.where() + ": limited cube '" + cube.id +
							"' total draft cards (" + std::to_string(draft_total_cards) +
							") exceeds max (" + std::to_string(k_max_cube_total_draft_cards) + ").");
					}
				}
				if (cube.sealed_pool_size > k_max_cube_sealed_pool_size)
				{
					throw std::runtime_error(
						node.where() + ": limited cube '" + cube.id +
						"' field 'sealed_pool_size' (" + std::to_string(cube.sealed_pool_size) +
						") exceeds max (" + std::to_string(k_max_cube_sealed_pool_size) + ").");
				}
				const labrador::JsonValue cids = node.array("card_ids");
				codec::require_element_limit(cids, cids.size(), codec::k_max_array_items, "card_ids");
				cube.card_ids.reserve(cids.size());
				for (std::size_t j = 0; j < cids.size(); ++j)
				{
					cube.card_ids.push_back(cids.at(j).as_identifier());
				}
				cubes.push_back(std::move(cube));
			}
			return cubes;
		}

		world::PaletteInfo load_palette(const labrador::JsonDocument& doc)
		{
			const labrador::JsonValue root = doc.root();
			constexpr std::array<std::string_view, 7> allowed = {
				"name",
				"max_colors",
				"bg_hex",
				"panel_hex",
				"border_hex",
				"accent_hex",
				"text_hex",
			};
			root.reject_unknown_keys(allowed);

			world::PaletteInfo palette;
			palette.name = root.string("name");
			palette.max_colors = root.integer("max_colors");
			palette.bg_hex = root.string("bg_hex");
			palette.panel_hex = root.string("panel_hex");
			palette.border_hex = root.string("border_hex");
			palette.accent_hex = root.string("accent_hex");
			palette.text_hex = root.string("text_hex");
			return palette;
		}

		rules::SpellEffect load_effect(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 12> allowed = {
				"kind",
				"amount",
				"power_delta",
				"toughness_delta",
				"target",
				"token_id",
				"mana_color",
				"use_x",
				"enters_tapped",
				"haste",
				"sacrifice_at_end_step",
				"grants_keywords",
			};
			node.reject_unknown_keys(allowed);

			rules::SpellEffect effect;
			effect.kind = codec::parse_enum_field(node, "kind", rules::parse_effect_kind);
			effect.amount = node.integer_or("amount", 0);
			effect.power_delta = node.integer_or("power_delta", 0);
			effect.toughness_delta = node.integer_or("toughness_delta", 0);
			effect.use_x = node.boolean_or("use_x", false);
			effect.enters_tapped = node.boolean_or("enters_tapped", false);
			effect.haste = node.boolean_or("haste", false);
			effect.sacrifice_at_end_step = node.boolean_or("sacrifice_at_end_step", false);
			if (node.has("grants_keywords"))
			{
				effect.grants_keywords = codec::read_keyword_array(
					node.array("grants_keywords"), "grants_keywords");
			}
			if (node.has("target"))
			{
				effect.target = codec::parse_enum_field(node, "target", rules::parse_effect_target);
			}
			if (node.has("token_id"))
			{
				effect.token_card_id = node.identifier("token_id");
			}
			if (node.has("mana_color"))
			{
				effect.mana_color = codec::parse_enum_field(
					node, "mana_color", rules::parse_mana_color);
			}
			return effect;
		}

		rules::ModalOption load_modal_option(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 3> allowed = {
				"label",
				"effect",
				"effects",
			};
			node.reject_unknown_keys(allowed);

			rules::ModalOption opt;
			opt.label = node.string("label");
			if (node.has("effect") && node.has("effects"))
			{
				throw std::runtime_error(
					node.where() + ": cannot specify both 'effect' and 'effects'.");
			}
			if (node.has("effect"))
			{
				rules::SpellEffect eff = load_effect(node.object("effect"));
				if (eff.kind != rules::EffectKind::none)
				{
					opt.effects.push_back(std::move(eff));
				}
			}
			if (node.has("effects"))
			{
				const labrador::JsonValue effs = node.array("effects");
				codec::require_element_limit(effs, effs.size(), codec::k_max_array_items, "effects");
				opt.effects.reserve(effs.size());
				for (std::size_t i = 0; i < effs.size(); ++i)
				{
					opt.effects.push_back(load_effect(effs.at(i)));
				}
			}
			return opt;
		}

		rules::AdditionalCostDef load_additional_cost(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 2> allowed = {
				"kind",
				"count",
			};
			node.reject_unknown_keys(allowed);

			rules::AdditionalCostDef cost;
			cost.kind = codec::parse_enum_field(node, "kind", rules::parse_additional_cost_kind);
			cost.count = node.integer_or("count", 1);
			return cost;
		}

		rules::SagaChapterDef load_saga_chapter(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 4> allowed = {
				"chapter",
				"label",
				"effect",
				"effects",
			};
			node.reject_unknown_keys(allowed);

			rules::SagaChapterDef ch;
			ch.chapter = node.integer("chapter");
			ch.label = node.string("label");
			if (node.has("effect") && node.has("effects"))
			{
				throw std::runtime_error(
					node.where() + ": cannot specify both 'effect' and 'effects'.");
			}
			if (node.has("effect"))
			{
				rules::SpellEffect eff = load_effect(node.object("effect"));
				if (eff.kind != rules::EffectKind::none)
				{
					ch.effects.push_back(std::move(eff));
				}
			}
			if (node.has("effects"))
			{
				const labrador::JsonValue effs = node.array("effects");
				codec::require_element_limit(effs, effs.size(), codec::k_max_array_items, "effects");
				ch.effects.reserve(effs.size());
				for (std::size_t i = 0; i < effs.size(); ++i)
				{
					ch.effects.push_back(load_effect(effs.at(i)));
				}
			}
			return ch;
		}

		rules::ActivatedAbilityDef load_activated_ability(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 9> allowed = {
				"label",
				"mana_cost",
				"tap",
				"sacrifice_self",
				"sorcery_speed",
				"once_per_turn",
				"effect",
				"effects",
				"charge_cost",
			};
			node.reject_unknown_keys(allowed);

			rules::ActivatedAbilityDef ab;
			ab.label = node.string("label");
			if (node.has("mana_cost"))
			{
				ab.mana_cost = codec::parse_enum_field(node, "mana_cost", rules::parse_mana_cost);
			}
			ab.tap = node.boolean_or("tap", false);
			ab.sacrifice_self = node.boolean_or("sacrifice_self", false);
			ab.sorcery_speed = node.boolean_or("sorcery_speed", false);
			ab.once_per_turn = node.boolean_or("once_per_turn", false);
			ab.charge_cost = node.integer_or("charge_cost", 0);
			if (node.has("effect") && node.has("effects"))
			{
				throw std::runtime_error(
					node.where() + ": cannot specify both 'effect' and 'effects'.");
			}
			if (node.has("effect"))
			{
				rules::SpellEffect eff = load_effect(node.object("effect"));
				if (eff.kind != rules::EffectKind::none)
				{
					ab.effects.push_back(std::move(eff));
				}
			}
			if (node.has("effects"))
			{
				const labrador::JsonValue effs = node.array("effects");
				codec::require_element_limit(effs, effs.size(), codec::k_max_array_items, "effects");
				ab.effects.reserve(effs.size());
				for (std::size_t i = 0; i < effs.size(); ++i)
				{
					ab.effects.push_back(load_effect(effs.at(i)));
				}
			}
			return ab;
		}

		rules::StaticBuffDef load_static_buff(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 7> allowed = {
				"scope",
				"subtype",
				"power_delta",
				"toughness_delta",
				"keywords",
				"ward_delta",
				"protection_colors",
			};
			node.reject_unknown_keys(allowed);

			rules::StaticBuffDef buff;
			if (node.has("scope"))
			{
				buff.scope = codec::parse_enum_field(node, "scope", rules::parse_static_buff_scope);
			}
			buff.subtype = node.string_or("subtype", "");
			buff.power_delta = node.integer_or("power_delta", 0);
			buff.toughness_delta = node.integer_or("toughness_delta", 0);
			buff.ward_delta = node.integer_or("ward_delta", 0);
			if (node.has("keywords"))
			{
				buff.keywords = codec::read_keyword_array(node.array("keywords"), "keywords");
			}
			if (node.has("protection_colors"))
			{
				buff.protection_colors = codec::read_mana_color_flags(
					node.array("protection_colors"), "protection_colors");
			}
			return buff;
		}

		rules::CostModifierDef load_cost_modifier(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 9> allowed = {
				"scope",
				"generic_delta",
				"card_type",
				"subtype",
				"noncreature_only",
				"scale_per_matching_permanent",
				"scale_card_type",
				"scale_subtype",
				"scale_controller_only",
			};
			node.reject_unknown_keys(allowed);

			rules::CostModifierDef mod;
			if (node.has("scope"))
			{
				mod.scope = codec::parse_enum_field(node, "scope", rules::parse_cost_modifier_scope);
			}
			mod.generic_delta = node.integer("generic_delta");
			if (node.has("card_type"))
			{
				mod.card_type = codec::parse_enum_field(node, "card_type", rules::parse_card_type);
			}
			mod.subtype = node.string_or("subtype", "");
			mod.noncreature_only = node.boolean_or("noncreature_only", false);
			mod.scale_per_matching_permanent =
				node.boolean_or("scale_per_matching_permanent", false);
			if (node.has("scale_card_type"))
			{
				mod.scale_card_type =
					codec::parse_enum_field(node, "scale_card_type", rules::parse_card_type);
			}
			mod.scale_subtype = node.string_or("scale_subtype", "");
			mod.scale_controller_only = node.boolean_or("scale_controller_only", true);
			return mod;
		}

		rules::StaticRuleDef load_static_rule(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 2> allowed = {
				"enters_tapped_scope",
				"prevent_opponent_lifegain",
			};
			node.reject_unknown_keys(allowed);

			rules::StaticRuleDef rule;
			if (node.has("enters_tapped_scope"))
			{
				rule.enters_tapped_scope = codec::parse_enum_field(
					node, "enters_tapped_scope", rules::parse_permanent_scope);
			}
			rule.prevent_opponent_lifegain = node.boolean_or("prevent_opponent_lifegain", false);
			return rule;
		}

		rules::TriggerDef load_trigger(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 3> allowed = {
				"event",
				"effect",
				"effects",
			};
			node.reject_unknown_keys(allowed);

			rules::TriggerDef trigger;
			trigger.event = codec::parse_enum_field(node, "event", rules::parse_trigger_event);
			if (node.has("effect") && node.has("effects"))
			{
				throw std::runtime_error(
					node.where() + ": cannot specify both 'effect' and 'effects'.");
			}
			if (node.has("effect"))
			{
				rules::SpellEffect eff = load_effect(node.object("effect"));
				if (eff.kind != rules::EffectKind::none)
				{
					trigger.effects.push_back(std::move(eff));
				}
			}
			if (node.has("effects"))
			{
				const labrador::JsonValue effs = node.array("effects");
				codec::require_element_limit(effs, effs.size(), codec::k_max_array_items, "effects");
				trigger.effects.reserve(effs.size());
				for (std::size_t i = 0; i < effs.size(); ++i)
				{
					trigger.effects.push_back(load_effect(effs.at(i)));
				}
			}
			return trigger;
		}

		std::vector<rules::CardDef> load_cards(const labrador::JsonDocument& doc)
		{
			const labrador::JsonValue root = doc.root();
			constexpr std::array<std::string_view, 1> root_allowed = { "cards" };
			root.reject_unknown_keys(root_allowed);

			const labrador::JsonValue cards_node = root.array("cards");
			constexpr std::array<std::string_view, 43> card_allowed = {
				"id",
				"name",
				"cost",
				"type",
				"rarity",
				"subtypes",
				"produces",
				"produces_colors",
				"enters_tapped",
				"color",
				"is_token",
				"is_equipment",
				"is_aura",
				"equip_cost",
				"grants_power",
				"grants_toughness",
				"grants_keywords",
				"grants_ward_cost",
				"grants_protection_colors",
				"power",
				"toughness",
				"ward_cost",
				"protection_colors",
				"keywords",
				"effect",
				"effects",
				"has_x_cost",
				"cycling_cost",
				"flashback_cost",
				"modal_options",
				"additional_cost",
				"saga_chapters",
				"activated_abilities",
				"static_buffs",
				"cost_modifiers",
				"static_rules",
				"replacements",
				"triggers",
				"rules_text",
				"flavor_text",
				"art",
				"single_price",
				"purchasable_single",
			};

			codec::require_element_limit(cards_node, cards_node.size(), codec::k_max_array_items, "cards");
			std::vector<rules::CardDef> cards;
			cards.reserve(cards_node.size());
			for (std::size_t i = 0; i < cards_node.size(); ++i)
			{
				const labrador::JsonValue node = cards_node.at(i);
				node.reject_unknown_keys(card_allowed);

				rules::CardDef card;
				card.id = node.identifier("id");
				card.name = node.string("name");
				card.cost = codec::parse_enum_field(node, "cost", rules::parse_mana_cost);
				card.type = codec::parse_enum_field(node, "type", rules::parse_card_type);

				if (node.has("rarity"))
				{
					card.rarity = codec::parse_enum_field(node, "rarity", rules::parse_card_rarity);
				}

				if (node.has("subtypes"))
				{
					card.subtypes = codec::read_string_array(node, "subtypes");
				}

				auto push_unique_color = [&](rules::ManaColor c) noexcept
				{
					if (!card.produces_colors.contains(c))
					{
						card.produces_colors.push_back(c);
					}
				};
				if (node.has("produces"))
				{
					push_unique_color(
						codec::parse_enum_field(node, "produces", rules::parse_mana_color));
				}
				if (node.has("produces_colors"))
				{
					for (const rules::ManaColor c : codec::read_color_array(node, "produces_colors"))
					{
						push_unique_color(c);
					}
				}

				card.enters_tapped = node.boolean_or("enters_tapped", false);

				if (node.has("color"))
				{
					card.color = codec::parse_enum_field(node, "color", rules::parse_mana_color);
				}

				card.is_token = node.boolean_or("is_token", false);
				card.is_equipment = node.boolean_or("is_equipment", false);
				card.is_aura = node.boolean_or("is_aura", false);
				if (node.has("equip_cost"))
				{
					card.equip_cost = codec::parse_enum_field(
						node, "equip_cost", rules::parse_mana_cost);
				}
				card.grants_power = node.integer_or("grants_power", 0);
				card.grants_toughness = node.integer_or("grants_toughness", 0);
				if (node.has("grants_keywords"))
				{
					card.grants_keywords = codec::read_keyword_array(
						node.array("grants_keywords"), "grants_keywords");
				}
				if (node.has("grants_protection_colors"))
				{
					card.grants_protection_colors = codec::read_mana_color_flags(
						node.array("grants_protection_colors"), "grants_protection_colors");
				}
				card.grants_ward_cost = node.integer_or("grants_ward_cost", 0);
				if (card.grants_ward_cost < 0)
				{
					throw std::runtime_error(
						node.where() + ": card '" + card.id +
						"' field 'grants_ward_cost' must be >= 0 (got " +
						std::to_string(card.grants_ward_cost) + ").");
				}
				card.power = node.integer_or("power", 0);
				card.toughness = node.integer_or("toughness", 0);
				card.ward_cost = node.integer_or("ward_cost", 0);
				if (card.ward_cost < 0)
				{
					throw std::runtime_error(
						node.where() + ": card '" + card.id +
						"' field 'ward_cost' must be >= 0 (got " +
						std::to_string(card.ward_cost) + ").");
				}
				if (node.has("protection_colors"))
				{
					card.protection_colors = codec::read_mana_color_flags(
						node.array("protection_colors"), "protection_colors");
				}

				if (node.has("keywords"))
				{
					card.keywords = codec::read_keyword_array(node.array("keywords"), "keywords");
				}

				if (node.has("effect") && node.has("effects"))
				{
					throw std::runtime_error(
						node.where() + ": card '" + card.id +
						"' cannot specify both 'effect' and 'effects'.");
				}
				if (node.has("effect"))
				{
					rules::SpellEffect eff = load_effect(node.object("effect"));
					if (eff.kind == rules::EffectKind::none)
					{
						if (card.is_aura)
						{
							card.aura_target = eff.target;
						}
					}
					else
					{
						card.effects.push_back(std::move(eff));
					}
				}
				if (node.has("effects"))
				{
					const labrador::JsonValue effs = node.array("effects");
					codec::require_element_limit(effs, effs.size(), codec::k_max_array_items, "effects");
					card.effects.reserve(effs.size());
					for (std::size_t j = 0; j < effs.size(); ++j)
					{
						card.effects.push_back(load_effect(effs.at(j)));
					}
				}

				card.has_x_cost = node.boolean_or("has_x_cost", false);
				if (node.has("cycling_cost"))
				{
					const std::string text = node.string("cycling_cost");
					if (!text.empty())
					{
						try
						{
							card.cycling_cost = rules::parse_mana_cost(text);
						}
						catch (const std::invalid_argument& err)
						{
							throw std::runtime_error(
								node.where() + ": card '" + card.id +
								"' field 'cycling_cost': " + err.what());
						}
					}
				}
				if (node.has("flashback_cost"))
				{
					const std::string text = node.string("flashback_cost");
					if (!text.empty())
					{
						try
						{
							card.flashback_cost = rules::parse_mana_cost(text);
						}
						catch (const std::invalid_argument& err)
						{
							throw std::runtime_error(
								node.where() + ": card '" + card.id +
								"' field 'flashback_cost': " + err.what());
						}
					}
				}
				if (node.has("modal_options"))
				{
					const labrador::JsonValue opts = node.array("modal_options");
					codec::require_element_limit(opts, opts.size(), codec::k_max_array_items, "modal_options");
					card.modal_options.reserve(opts.size());
					for (std::size_t j = 0; j < opts.size(); ++j)
					{
						card.modal_options.push_back(load_modal_option(opts.at(j)));
					}
				}
				if (node.has("additional_cost"))
				{
					card.additional_cost = load_additional_cost(node.object("additional_cost"));
				}
				if (node.has("saga_chapters"))
				{
					const labrador::JsonValue chs = node.array("saga_chapters");
					codec::require_element_limit(chs, chs.size(), codec::k_max_array_items, "saga_chapters");
					card.saga_chapters.reserve(chs.size());
					for (std::size_t j = 0; j < chs.size(); ++j)
					{
						card.saga_chapters.push_back(load_saga_chapter(chs.at(j)));
					}
				}

				if (node.has("activated_abilities"))
				{
					const labrador::JsonValue abs = node.array("activated_abilities");
					codec::require_element_limit(abs, abs.size(), codec::k_max_array_items, "activated_abilities");
					card.activated_abilities.reserve(abs.size());
					for (std::size_t j = 0; j < abs.size(); ++j)
					{
						card.activated_abilities.push_back(load_activated_ability(abs.at(j)));
					}
				}

				if (node.has("static_buffs"))
				{
					const labrador::JsonValue buffs = node.array("static_buffs");
					codec::require_element_limit(buffs, buffs.size(), codec::k_max_array_items, "static_buffs");
					card.static_buffs.reserve(buffs.size());
					for (std::size_t j = 0; j < buffs.size(); ++j)
					{
						card.static_buffs.push_back(load_static_buff(buffs.at(j)));
					}
				}

				if (node.has("cost_modifiers"))
				{
					const labrador::JsonValue mods = node.array("cost_modifiers");
					codec::require_element_limit(mods, mods.size(), codec::k_max_array_items, "cost_modifiers");
					card.cost_modifiers.reserve(mods.size());
					for (std::size_t j = 0; j < mods.size(); ++j)
					{
						card.cost_modifiers.push_back(load_cost_modifier(mods.at(j)));
					}
				}

				if (node.has("static_rules"))
				{
					const labrador::JsonValue srules = node.array("static_rules");
					codec::require_element_limit(srules, srules.size(), codec::k_max_array_items, "static_rules");
					card.static_rules.reserve(srules.size());
					for (std::size_t j = 0; j < srules.size(); ++j)
					{
						card.static_rules.push_back(load_static_rule(srules.at(j)));
					}
				}

				if (node.has("replacements"))
				{
					card.replacements = codec::read_replacement_defs(
						node.array("replacements"), "replacements");
				}

				if (node.has("triggers"))
				{
					const labrador::JsonValue triggers = node.array("triggers");
					codec::require_element_limit(triggers, triggers.size(), codec::k_max_array_items, "triggers");
					card.triggers.reserve(triggers.size());
					for (std::size_t j = 0; j < triggers.size(); ++j)
					{
						card.triggers.push_back(load_trigger(triggers.at(j)));
					}
				}

				card.rules_text = node.string_or("rules_text", "");
				card.flavor_text = node.string_or("flavor_text", "");
				card.art = node.string_or("art", "");
				if (node.has("single_price"))
				{
					const int price = node.integer("single_price");
					if (price < 0)
					{
						throw std::runtime_error(
							node.where() + ": card '" + card.id +
							"' field 'single_price' must be >= 0 (got " +
							std::to_string(price) + ").");
					}
					card.single_price = price;
				}
				card.purchasable_single = node.boolean_or("purchasable_single", true);
				cards.push_back(std::move(card));
			}

			return cards;
		}

		std::vector<world::DeckDef> load_decks(const labrador::JsonDocument& doc)
		{
			const labrador::JsonValue root = doc.root();
			constexpr std::array<std::string_view, 1> root_allowed = { "decks" };
			root.reject_unknown_keys(root_allowed);

			const labrador::JsonValue decks_node = root.array("decks");
			constexpr std::array<std::string_view, 6> deck_allowed = {
				"id",
				"name",
				"cards",
				"archetype_tag",
				"difficulty_tag",
				"summary",
			};

			codec::require_element_limit(decks_node, decks_node.size(), codec::k_max_array_items, "decks");
			std::vector<world::DeckDef> decks;
			decks.reserve(decks_node.size());
			for (std::size_t i = 0; i < decks_node.size(); ++i)
			{
				const labrador::JsonValue node = decks_node.at(i);
				node.reject_unknown_keys(deck_allowed);

				world::DeckDef deck;
				deck.id = node.identifier("id");
				deck.name = node.string("name");
				deck.entries = codec::read_deck_entries(node, "cards", "decks.cards");
				deck.archetype_tag = node.string_or("archetype_tag", "");
				deck.difficulty_tag = node.string_or("difficulty_tag", "");
				deck.summary = node.string_or("summary", "");
				decks.push_back(std::move(deck));
			}
			return decks;
		}

		std::vector<world::BoosterDef> load_boosters(const labrador::JsonDocument& doc)
		{
			const labrador::JsonValue root = doc.root();
			constexpr std::array<std::string_view, 1> root_allowed = { "boosters" };
			root.reject_unknown_keys(root_allowed);

			const labrador::JsonValue boosters_node = root.array("boosters");
			constexpr std::array<std::string_view, 5> booster_allowed = {
				"id",
				"name",
				"price",
				"required_badges",
				"slots",
			};
			constexpr std::array<std::string_view, 5> slot_allowed = {
				"rarity",
				"count",
				"colors",
				"allow_colorless",
				"allow_dual_lands",
			};

			codec::require_element_limit(boosters_node, boosters_node.size(), codec::k_max_array_items, "boosters");
			std::vector<world::BoosterDef> boosters;
			boosters.reserve(boosters_node.size());
			for (std::size_t i = 0; i < boosters_node.size(); ++i)
			{
				const labrador::JsonValue node = boosters_node.at(i);
				node.reject_unknown_keys(booster_allowed);

				world::BoosterDef booster;
				booster.id = node.identifier("id");
				booster.name = node.string("name");
				booster.price = node.integer("price");
				booster.required_badges = node.integer_or("required_badges", 0);

				const labrador::JsonValue slots_node = node.array("slots");
				codec::require_element_limit(slots_node, slots_node.size(), k_max_booster_slots, "slots");
				booster.slots.reserve(slots_node.size());
				std::int64_t total_slot_cards = 0;
				for (std::size_t j = 0; j < slots_node.size(); ++j)
				{
					const labrador::JsonValue slot_node = slots_node.at(j);
					slot_node.reject_unknown_keys(slot_allowed);

					world::BoosterSlot slot;
					slot.rarity = codec::parse_enum_field(
						slot_node, "rarity", rules::parse_card_rarity);
					slot.count = slot_node.integer("count");
					if (slot.count > k_max_booster_slot_count)
					{
						throw std::runtime_error(
							slot_node.where() + ": booster '" + booster.id + "' slot " +
							std::to_string(j) + " field 'count' (" +
							std::to_string(slot.count) + ") exceeds max (" +
							std::to_string(k_max_booster_slot_count) + ").");
					}
					if (slot.count > 0)
					{
						total_slot_cards += static_cast<std::int64_t>(slot.count);
					}
					if (slot_node.has("colors"))
					{
						slot.colors = codec::read_color_array(slot_node, "colors");
					}
					slot.allow_colorless = slot_node.boolean_or("allow_colorless", false);
					slot.allow_dual_lands = slot_node.boolean_or("allow_dual_lands", false);
					booster.slots.push_back(std::move(slot));
				}
				if (total_slot_cards > static_cast<std::int64_t>(k_max_booster_total_cards))
				{
					throw std::runtime_error(
						node.where() + ": booster '" + booster.id +
						"' total slot cards (" + std::to_string(total_slot_cards) +
						") exceeds max (" + std::to_string(k_max_booster_total_cards) + ").");
				}
				boosters.push_back(std::move(booster));
			}
			return boosters;
		}

		world::RoomNpcSlotDef load_room_npc_slot(const labrador::JsonValue& snode)
		{
			constexpr std::array<std::string_view, 3> slot_allowed = {
				"x",
				"y",
				"facing",
			};
			snode.reject_unknown_keys(slot_allowed);
			world::RoomNpcSlotDef slot;
			slot.x = snode.integer("x");
			slot.y = snode.integer("y");
			if (snode.has("facing"))
			{
				slot.facing = codec::parse_enum_field(
					snode, "facing", world::parse_facing_direction);
			}
			return slot;
		}

		world::RoomLayoutDef load_room_layout(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 7> allowed = {
				"theme_hex",
				"carpet_hex",
				"felt_hex",
				"floor_tile_key",
				"table_tile_key",
				"grid",
				"npc_slots",
			};
			node.reject_unknown_keys(allowed);

			world::RoomLayoutDef room;
			room.theme_hex = node.string_or("theme_hex", "");
			room.carpet_hex = node.string_or("carpet_hex", "");
			room.felt_hex = node.string_or("felt_hex", "");
			room.floor_tile_key = node.string_or("floor_tile_key", "");
			room.table_tile_key = node.string_or("table_tile_key", "");
			if (node.has("grid"))
			{
				room.grid = codec::read_string_array(node, "grid");
			}
			if (node.has("npc_slots"))
			{
				const labrador::JsonValue slots = node.array("npc_slots");
				codec::require_element_limit(slots, slots.size(), 64u, "npc_slots");
				room.npc_slots.reserve(slots.size());
				for (std::size_t i = 0; i < slots.size(); ++i)
				{
					room.npc_slots.push_back(load_room_npc_slot(slots.at(i)));
				}
			}
			return room;
		}

		world::ClubProp load_club_prop(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 8> allowed = {
				"id",
				"kind",
				"x",
				"y",
				"label",
				"tip_line",
				"sprite_key",
				"solid",
			};
			node.reject_unknown_keys(allowed);

			world::ClubProp prop;
			prop.id = node.identifier("id");
			prop.kind = codec::parse_enum_field(node, "kind", world::parse_club_prop_kind);
			prop.x = node.integer("x");
			prop.y = node.integer("y");
			prop.label = node.string_or("label", "");
			prop.tip_line = node.string_or("tip_line", "");
			prop.sprite_key = node.string_or("sprite_key", "");
			prop.solid = node.boolean_or("solid", true);
			return prop;
		}

		world::NpcUnlockCondition load_unlock_condition(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 6> allowed = {
				"min_badges",
				"require_champion",
				"min_tournaments_won",
				"min_win_streak",
				"min_collection_pct",
				"hidden_until_unlocked",
			};
			node.reject_unknown_keys(allowed);

			world::NpcUnlockCondition cond;
			cond.min_badges = node.integer_or("min_badges", 0);
			cond.require_champion = node.boolean_or("require_champion", false);
			cond.min_tournaments_won = node.integer_or("min_tournaments_won", 0);
			cond.min_win_streak = node.integer_or("min_win_streak", 0);
			cond.min_collection_pct = node.integer_or("min_collection_pct", 0);
			cond.hidden_until_unlocked = node.boolean_or("hidden_until_unlocked", false);
			return cond;
		}

		rules::EmblemDef load_emblem(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 4> allowed = {
				"id",
				"label",
				"static_buffs",
				"triggers",
			};
			node.reject_unknown_keys(allowed);

			rules::EmblemDef emb;
			emb.id = node.string_or("id", "");
			emb.label = node.string_or("label", "");
			if (node.has("static_buffs"))
			{
				const labrador::JsonValue buffs = node.array("static_buffs");
				codec::require_element_limit(buffs, buffs.size(), 64u, "static_buffs");
				emb.static_buffs.reserve(buffs.size());
				for (std::size_t i = 0; i < buffs.size(); ++i)
				{
					emb.static_buffs.push_back(load_static_buff(buffs.at(i)));
				}
			}
			if (node.has("triggers"))
			{
				const labrador::JsonValue triggers = node.array("triggers");
				codec::require_element_limit(triggers, triggers.size(), 64u, "triggers");
				emb.triggers.reserve(triggers.size());
				for (std::size_t i = 0; i < triggers.size(); ++i)
				{
					emb.triggers.push_back(load_trigger(triggers.at(i)));
				}
			}
			return emb;
		}

		rules::MatchSideOverrides load_match_side_overrides(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 3> allowed = {
				"starting_life",
				"starting_hand_size",
				"emblems",
			};
			node.reject_unknown_keys(allowed);

			rules::MatchSideOverrides side;
			if (node.has("starting_life"))
			{
				side.starting_life = node.integer("starting_life");
			}
			if (node.has("starting_hand_size"))
			{
				side.starting_hand_size = node.integer("starting_hand_size");
			}
			if (node.has("emblems"))
			{
				const labrador::JsonValue emblems = node.array("emblems");
				codec::require_element_limit(emblems, emblems.size(), 64u, "emblems");
				side.emblems.reserve(emblems.size());
				for (std::size_t i = 0; i < emblems.size(); ++i)
				{
					side.emblems.push_back(load_emblem(emblems.at(i)));
				}
			}
			return side;
		}

		rules::MatchRuleOverrides load_match_rule_overrides(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 1> allowed = { "sides" };
			node.reject_unknown_keys(allowed);

			rules::MatchRuleOverrides ov;
			const labrador::JsonValue sides = node.array("sides");
			if (sides.size() != 2u)
			{
				throw std::runtime_error(
					sides.where() + ": field 'sides' must be an array of size 2 (got " +
					std::to_string(sides.size()) + ").");
			}
			for (std::size_t i = 0; i < 2u; ++i)
			{
				ov.sides[i] = load_match_side_overrides(sides.at(i));
			}
			return ov;
		}

		std::vector<world::ClubDef> load_clubs(const labrador::JsonDocument& doc)
		{
			const labrador::JsonValue root = doc.root();
			constexpr std::array<std::string_view, 1> root_allowed = { "clubs" };
			root.reject_unknown_keys(root_allowed);

			const labrador::JsonValue clubs_node = root.array("clubs");
			constexpr std::array<std::string_view, 15> club_allowed = {
				"id",
				"name",
				"badge_name",
				"required_badges",
				"is_champion",
				"badge_art",
				"modifier",
				"modifiers",
				"master_modifier",
				"master_modifiers",
				"room",
				"props",
				"room_bgm",
				"duel_bgm",
				"npcs",
			};
			constexpr std::array<std::string_view, 23> npc_allowed = {
				"id",
				"name",
				"title",
				"role",
				"portrait",
				"deck_id",
				"greeting",
				"victory_line",
				"defeat_line",
				"reward_currency",
				"reward_booster_id",
				"rematch_deck_id",
				"ai_tier",
				"rematch_greeting",
				"dialogue_variants",
				"duel_bgm",
				"post_defeat_greeting",
				"ambient_lines",
				"unlock_condition",
				"rule_overrides",
				"secret_slot",
				"master_deck_id",
				"master_ai_tier",
			};

			codec::require_element_limit(clubs_node, clubs_node.size(), codec::k_max_array_items, "clubs");
			std::vector<world::ClubDef> clubs;
			clubs.reserve(clubs_node.size());
			for (std::size_t i = 0; i < clubs_node.size(); ++i)
			{
				const labrador::JsonValue node = clubs_node.at(i);
				node.reject_unknown_keys(club_allowed);

				world::ClubDef club;
				club.id = node.identifier("id");
				club.name = node.string("name");
				club.badge_name = node.string("badge_name");
				club.required_badges = node.integer_or("required_badges", 0);
				club.is_champion = node.boolean_or("is_champion", false);
				club.badge_art = node.string_or("badge_art", "");
				if (node.has("modifier"))
				{
					club.modifier = codec::parse_enum_field(
						node, "modifier", rules::parse_duel_modifier);
				}
				if (node.has("modifiers"))
				{
					club.modifiers = codec::read_modifier_flags(
						node.array("modifiers"), "modifiers");
				}
				if (node.has("master_modifier"))
				{
					club.master_modifier = codec::parse_enum_field(
						node, "master_modifier", rules::parse_duel_modifier);
				}
				if (node.has("master_modifiers"))
				{
					club.master_modifiers = codec::read_modifier_flags(
						node.array("master_modifiers"), "master_modifiers");
				}
				if (node.has("room"))
				{
					club.room = load_room_layout(node.object("room"));
				}
				if (node.has("props"))
				{
					const labrador::JsonValue props_node = node.array("props");
					codec::require_element_limit(props_node, props_node.size(), 64u, "props");
					club.props.reserve(props_node.size());
					for (std::size_t p = 0; p < props_node.size(); ++p)
					{
						club.props.push_back(load_club_prop(props_node.at(p)));
					}
				}
				club.room_bgm = node.string_or("room_bgm", "");
				club.duel_bgm = node.string_or("duel_bgm", "");

				const labrador::JsonValue npcs_node = node.array("npcs");
				codec::require_element_limit(npcs_node, npcs_node.size(), codec::k_max_array_items, "npcs");
				club.npcs.reserve(npcs_node.size());
				for (std::size_t j = 0; j < npcs_node.size(); ++j)
				{
					const labrador::JsonValue npc_node = npcs_node.at(j);
					npc_node.reject_unknown_keys(npc_allowed);
					world::NpcDef npc;
					npc.id = npc_node.identifier("id");
					npc.name = npc_node.string("name");
					npc.title = npc_node.string("title");
					if (npc_node.has("role"))
					{
						npc.role = codec::parse_enum_field(
							npc_node, "role", world::parse_npc_role);
					}
					npc.portrait = npc_node.string_or("portrait", "");
					npc.deck_id = npc_node.identifier("deck_id");
					npc.greeting = npc_node.string("greeting");
					npc.victory_line = npc_node.string_or("victory_line", "");
					npc.defeat_line = npc_node.string_or("defeat_line", "");
					npc.reward_currency = npc_node.integer("reward_currency");
					npc.reward_booster_id = npc_node.string_or("reward_booster_id", "");
					npc.rematch_deck_id = npc_node.string_or("rematch_deck_id", "");
					if (npc_node.has("ai_tier"))
					{
						npc.ai_tier = codec::parse_enum_field(
							npc_node, "ai_tier", rules::parse_ai_difficulty);
					}
					npc.rematch_greeting = npc_node.string_or("rematch_greeting", "");
					if (npc_node.has("dialogue_variants"))
					{
						npc.dialogue_variants = codec::read_dialogue_variants(
							npc_node.array("dialogue_variants"));
					}
					npc.duel_bgm = npc_node.string_or("duel_bgm", "");
					npc.post_defeat_greeting = npc_node.string_or("post_defeat_greeting", "");
					if (npc_node.has("ambient_lines"))
					{
						npc.ambient_lines = codec::read_string_array(npc_node, "ambient_lines");
					}
					if (npc_node.has("unlock_condition"))
					{
						npc.unlock_condition = load_unlock_condition(
							npc_node.object("unlock_condition"));
					}
					if (npc_node.has("rule_overrides"))
					{
						npc.rule_overrides = load_match_rule_overrides(
							npc_node.object("rule_overrides"));
					}
					if (npc_node.has("secret_slot"))
					{
						npc.secret_slot = load_room_npc_slot(npc_node.object("secret_slot"));
					}
					npc.master_deck_id = npc_node.string_or("master_deck_id", "");
					if (npc_node.has("master_ai_tier"))
					{
						npc.master_ai_tier = codec::parse_enum_field(
							npc_node, "master_ai_tier", rules::parse_ai_difficulty);
					}
					club.npcs.push_back(std::move(npc));
				}
				clubs.push_back(std::move(club));
			}
			return clubs;
		}

		std::vector<std::string> load_card_id_array_or_empty(
			const labrador::JsonValue& node,
			const char* key_name)
		{
			std::vector<std::string> result;
			if (!node.has(key_name))
			{
				return result;
			}
			const labrador::JsonValue arr = node.array(key_name);
			codec::require_element_limit(arr, arr.size(), k_max_puzzle_zone_cards, key_name);
			result.reserve(arr.size());
			for (std::size_t i = 0; i < arr.size(); ++i)
			{
				result.push_back(arr.at(i).as_identifier());
			}
			return result;
		}

		rules::Target load_puzzle_target(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 2> allowed = { "kind", "id" };
			node.reject_unknown_keys(allowed);

			rules::Target target;
			target.kind = codec::parse_enum_field(node, "kind", codec::parse_target_kind);
			target.id = node.integer_or("id", -1);
			return target;
		}

		world::PuzzleStackItemSetup load_puzzle_stack_item(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 7> allowed = {
				"card_id",
				"controller",
				"target",
				"secondary_target",
				"chosen_x",
				"chosen_mode",
				"from_flashback",
			};
			node.reject_unknown_keys(allowed);

			world::PuzzleStackItemSetup item;
			item.card_id = node.identifier("card_id");
			item.controller = node.integer_or("controller", 0);
			if (node.has("target"))
			{
				item.target = load_puzzle_target(node.object("target"));
			}
			if (node.has("secondary_target"))
			{
				item.secondary_target = load_puzzle_target(node.object("secondary_target"));
			}
			item.chosen_x = node.integer_or("chosen_x", 0);
			item.chosen_mode = node.integer_or("chosen_mode", -1);
			item.from_flashback = node.boolean_or("from_flashback", false);
			return item;
		}

		world::PuzzlePermanentSetup load_puzzle_permanent(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 13> perm_allowed = {
				"card_id",
				"tapped",
				"summoning_sick",
				"plus_one_counters",
				"damage",
				"attached_to_index",
				"is_token",
				"minus_one_counters",
				"saga_lore_counters",
				"shield_counters",
				"keyword_counters",
				"stun_counters",
				"charge_counters",
			};
			node.reject_unknown_keys(perm_allowed);

			world::PuzzlePermanentSetup perm;
			perm.card_id = node.identifier("card_id");
			perm.tapped = node.boolean_or("tapped", false);
			perm.summoning_sick = node.boolean_or("summoning_sick", false);
			perm.plus_one_counters = node.integer_or("plus_one_counters", 0);
			perm.damage = node.integer_or("damage", 0);
			perm.attached_to_index = node.integer_or("attached_to_index", -1);
			perm.is_token = node.boolean_or("is_token", false);
			perm.minus_one_counters = node.integer_or("minus_one_counters", 0);
			perm.saga_lore_counters = node.integer_or("saga_lore_counters", 0);
			perm.shield_counters = node.integer_or("shield_counters", 0);
			if (node.has("keyword_counters"))
			{
				perm.keyword_counters = codec::read_keyword_array(
					node.array("keyword_counters"), "keyword_counters");
			}
			perm.stun_counters = node.integer_or("stun_counters", 0);
			perm.charge_counters = node.integer_or("charge_counters", 0);
			return perm;
		}

		world::PuzzleSideSetup load_puzzle_side(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 6> side_allowed = {
				"life",
				"hand",
				"battlefield",
				"graveyard",
				"library",
				"exile",
			};
			node.reject_unknown_keys(side_allowed);

			world::PuzzleSideSetup side;
			side.life = node.integer_or("life", 20);
			side.hand = load_card_id_array_or_empty(node, "hand");
			side.graveyard = load_card_id_array_or_empty(node, "graveyard");
			side.library = load_card_id_array_or_empty(node, "library");
			side.exile = load_card_id_array_or_empty(node, "exile");
			if (node.has("battlefield"))
			{
				const labrador::JsonValue bf = node.array("battlefield");
				codec::require_element_limit(bf, bf.size(), codec::k_max_battlefield_parse_items, "battlefield");
				side.battlefield.reserve(bf.size());
				for (std::size_t i = 0; i < bf.size(); ++i)
				{
					side.battlefield.push_back(load_puzzle_permanent(bf.at(i)));
				}
			}
			return side;
		}

		std::vector<world::PuzzleDef> load_puzzles(const labrador::JsonDocument& doc)
		{
			const labrador::JsonValue root = doc.root();
			constexpr std::array<std::string_view, 1> root_allowed = { "puzzles" };
			root.reject_unknown_keys(root_allowed);

			const labrador::JsonValue puzzles_node = root.array("puzzles");
			constexpr std::array<std::string_view, 19> puzzle_allowed = {
				"id",
				"title",
				"difficulty",
				"description",
				"hint",
				"hints",
				"par_actions",
				"reward_currency",
				"turn_limit",
				"starting_phase",
				"opponent_ai_tier",
				"goal",
				"starting_active_player",
				"starting_stack",
				"modifiers",
				"overrides",
				"is_lesson",
				"player",
				"opponent",
			};

			codec::require_element_limit(puzzles_node, puzzles_node.size(), codec::k_max_array_items, "puzzles");
			std::vector<world::PuzzleDef> puzzles;
			puzzles.reserve(puzzles_node.size());
			for (std::size_t i = 0; i < puzzles_node.size(); ++i)
			{
				const labrador::JsonValue node = puzzles_node.at(i);
				node.reject_unknown_keys(puzzle_allowed);

				world::PuzzleDef puzzle;
				puzzle.id = node.identifier("id");
				puzzle.title = node.string("title");
				puzzle.difficulty = codec::parse_enum_field(
					node, "difficulty", world::parse_puzzle_difficulty);
				puzzle.description = node.string_or("description", "");
				puzzle.hint = node.string_or("hint", "");
				if (node.has("hints"))
				{
					puzzle.hints = codec::read_string_array(node, "hints");
				}
				puzzle.par_actions = node.integer_or("par_actions", 0);
				puzzle.reward_currency = node.integer_or("reward_currency", 25);
				puzzle.turn_limit = node.integer_or("turn_limit", 1);
				if (node.has("starting_phase"))
				{
					puzzle.starting_phase = codec::parse_enum_field(
						node, "starting_phase", codec::parse_phase);
				}
				if (node.has("opponent_ai_tier"))
				{
					puzzle.opponent_ai_tier = codec::parse_enum_field(
						node, "opponent_ai_tier", rules::parse_ai_difficulty);
				}
				if (node.has("goal"))
				{
					puzzle.goal = codec::parse_enum_field(
						node, "goal", rules::parse_puzzle_goal);
				}
				if (node.has("starting_active_player"))
				{
					puzzle.starting_active_player = node.integer("starting_active_player");
				}
				if (node.has("starting_stack"))
				{
					const labrador::JsonValue stack_node = node.array("starting_stack");
					codec::require_element_limit(stack_node, stack_node.size(), 64u, "starting_stack");
					puzzle.starting_stack.reserve(stack_node.size());
					for (std::size_t s = 0; s < stack_node.size(); ++s)
					{
						puzzle.starting_stack.push_back(load_puzzle_stack_item(stack_node.at(s)));
					}
				}
				if (node.has("modifiers"))
				{
					puzzle.modifiers = codec::read_modifier_flags(
						node.array("modifiers"), "modifiers");
				}
				if (node.has("overrides"))
				{
					puzzle.overrides = load_match_rule_overrides(node.object("overrides"));
				}
				puzzle.is_lesson = node.boolean_or("is_lesson", false);
				puzzle.player = load_puzzle_side(node.object("player"));
				puzzle.opponent = load_puzzle_side(node.object("opponent"));
				puzzles.push_back(std::move(puzzle));
			}
			return puzzles;
		}

		std::vector<world::AchievementDef> load_achievements(const labrador::JsonDocument& doc)
		{
			const labrador::JsonValue root = doc.root();
			constexpr std::array<std::string_view, 1> root_allowed = { "achievements" };
			root.reject_unknown_keys(root_allowed);

			const labrador::JsonValue arr = root.array("achievements");
			codec::require_element_limit(arr, arr.size(), codec::k_max_array_items, "achievements");
			constexpr std::array<std::string_view, 5> allowed = {
				"id",
				"name",
				"description",
				"reward_currency",
				"predicate",
			};

			std::vector<world::AchievementDef> items;
			items.reserve(arr.size());
			for (std::size_t i = 0; i < arr.size(); ++i)
			{
				const labrador::JsonValue node = arr.at(i);
				node.reject_unknown_keys(allowed);

				world::AchievementDef ach;
				ach.id = node.identifier("id");
				ach.name = node.string("name");
				ach.description = node.string_or("description", "");
				ach.reward_currency = node.integer_or("reward_currency", ach.reward_currency);
				if (node.has("predicate"))
				{
					ach.predicate = codec::read_progression_predicate(node.object("predicate"));
				}
				items.push_back(std::move(ach));
			}
			return items;
		}

		std::vector<world::BountyTemplateDef> load_bounties(const labrador::JsonDocument& doc)
		{
			const labrador::JsonValue root = doc.root();
			constexpr std::array<std::string_view, 1> root_allowed = { "bounties" };
			root.reject_unknown_keys(root_allowed);

			const labrador::JsonValue arr = root.array("bounties");
			codec::require_element_limit(arr, arr.size(), codec::k_max_array_items, "bounties");
			constexpr std::array<std::string_view, 6> allowed = {
				"id",
				"kind",
				"label",
				"target_value",
				"reward_currency",
				"predicate",
			};

			std::vector<world::BountyTemplateDef> items;
			items.reserve(arr.size());
			for (std::size_t i = 0; i < arr.size(); ++i)
			{
				const labrador::JsonValue node = arr.at(i);
				node.reject_unknown_keys(allowed);

				world::BountyTemplateDef tpl;
				tpl.id = node.identifier("id");
				tpl.kind = codec::parse_enum_field(node, "kind", world::parse_bounty_kind);
				tpl.label = node.string_or("label", "");
				tpl.target_value = node.integer_or("target_value", tpl.target_value);
				tpl.reward_currency = node.integer_or("reward_currency", tpl.reward_currency);
				if (node.has("predicate"))
				{
					tpl.predicate = codec::read_progression_predicate(node.object("predicate"));
				}
				items.push_back(std::move(tpl));
			}
			return items;
		}

		std::vector<world::QuestDef> load_quests(const labrador::JsonDocument& doc)
		{
			const labrador::JsonValue root = doc.root();
			constexpr std::array<std::string_view, 1> root_allowed = { "quests" };
			root.reject_unknown_keys(root_allowed);

			const labrador::JsonValue arr = root.array("quests");
			codec::require_element_limit(arr, arr.size(), codec::k_max_array_items, "quests");
			constexpr std::array<std::string_view, 10> allowed = {
				"id",
				"title",
				"description",
				"club_id",
				"required_badges",
				"objective",
				"reward_currency",
				"reward_booster_id",
				"reward_cosmetic_id",
				"unlocks_npc_id",
			};

			std::vector<world::QuestDef> items;
			items.reserve(arr.size());
			for (std::size_t i = 0; i < arr.size(); ++i)
			{
				const labrador::JsonValue node = arr.at(i);
				node.reject_unknown_keys(allowed);

				world::QuestDef quest;
				quest.id = node.identifier("id");
				quest.title = node.string("title");
				quest.description = node.string_or("description", "");
				quest.club_id = node.string_or("club_id", "");
				quest.required_badges = node.integer_or("required_badges", 0);
				quest.objective = codec::read_progression_predicate(node.object("objective"));
				quest.reward_currency = node.integer_or("reward_currency", quest.reward_currency);
				quest.reward_booster_id = node.string_or("reward_booster_id", "");
				quest.reward_cosmetic_id = node.string_or("reward_cosmetic_id", "");
				quest.unlocks_npc_id = node.string_or("unlocks_npc_id", "");
				items.push_back(std::move(quest));
			}
			return items;
		}

		std::vector<world::RivalArcDef> load_rivals(const labrador::JsonDocument& doc)
		{
			const labrador::JsonValue root = doc.root();
			constexpr std::array<std::string_view, 1> root_allowed = { "rivals" };
			root.reject_unknown_keys(root_allowed);

			const labrador::JsonValue arr = root.array("rivals");
			codec::require_element_limit(arr, arr.size(), codec::k_max_array_items, "rivals");
			constexpr std::array<std::string_view, 5> arc_allowed = {
				"id",
				"name",
				"title",
				"portrait",
				"stages",
			};
			constexpr std::array<std::string_view, 14> stage_allowed = {
				"id",
				"stage_index",
				"min_badges",
				"required_prev_stage_won",
				"club_id",
				"deck_id",
				"ai_tier",
				"reward_currency",
				"reward_booster_id",
				"greeting",
				"victory_line",
				"defeat_line",
				"dialogue_variants",
				"duel_bgm",
			};

			std::vector<world::RivalArcDef> arcs;
			arcs.reserve(arr.size());
			for (std::size_t i = 0; i < arr.size(); ++i)
			{
				const labrador::JsonValue node = arr.at(i);
				node.reject_unknown_keys(arc_allowed);

				world::RivalArcDef arc;
				arc.id = node.identifier("id");
				arc.name = node.string("name");
				arc.title = node.string("title");
				arc.portrait = node.string_or("portrait", "");

				const labrador::JsonValue stages_node = node.array("stages");
				codec::require_element_limit(stages_node, stages_node.size(), codec::k_max_array_items, "stages");
				arc.stages.reserve(stages_node.size());
				for (std::size_t j = 0; j < stages_node.size(); ++j)
				{
					const labrador::JsonValue snode = stages_node.at(j);
					snode.reject_unknown_keys(stage_allowed);

					world::RivalStageDef stage;
					stage.id = snode.identifier("id");
					stage.stage_index = snode.integer_or("stage_index", static_cast<int>(j));
					stage.min_badges = snode.integer_or("min_badges", 0);
					stage.required_prev_stage_won =
						snode.boolean_or("required_prev_stage_won", false);
					stage.club_id = snode.identifier("club_id");
					stage.deck_id = snode.identifier("deck_id");
					if (snode.has("ai_tier"))
					{
						stage.ai_tier = codec::parse_enum_field(
							snode, "ai_tier", rules::parse_ai_difficulty);
					}
					stage.reward_currency = snode.integer_or("reward_currency", 0);
					stage.reward_booster_id = snode.string_or("reward_booster_id", "");
					stage.greeting = snode.string("greeting");
					stage.victory_line = snode.string_or("victory_line", "");
					stage.defeat_line = snode.string_or("defeat_line", "");
					if (snode.has("dialogue_variants"))
					{
						stage.dialogue_variants = codec::read_dialogue_variants(
							snode.array("dialogue_variants"));
					}
					stage.duel_bgm = snode.string_or("duel_bgm", "");
					arc.stages.push_back(std::move(stage));
				}
				arcs.push_back(std::move(arc));
			}
			return arcs;
		}

		world::NpcDef load_tutorial_npc(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 10> allowed = {
				"id",
				"name",
				"title",
				"role",
				"portrait",
				"greeting",
				"victory_line",
				"defeat_line",
				"ai_tier",
				"duel_bgm",
			};
			node.reject_unknown_keys(allowed);

			world::NpcDef npc;
			npc.id = node.identifier("id");
			npc.name = node.string("name");
			npc.title = node.string_or("title", "Club Tutor");
			if (node.has("role"))
			{
				npc.role = codec::parse_enum_field(
					node, "role", world::parse_npc_role);
			}
			npc.portrait = node.string_or("portrait", "");
			npc.greeting = node.string_or(
				"greeting", "Let's practice the basics in a quick duel!");
			npc.victory_line = node.string_or(
				"victory_line", "Nice win! You're ready for the Club Hall.");
			npc.defeat_line = node.string_or(
				"defeat_line", "Good practice! Challenge Coach anytime.");
			if (node.has("ai_tier"))
			{
				npc.ai_tier = codec::parse_enum_field(
					node, "ai_tier", rules::parse_ai_difficulty);
			}
			npc.duel_bgm = node.string_or("duel_bgm", "");
			npc.reward_currency = 0;
			return npc;
		}

		world::TutorialHintRule load_tutorial_hint_rule(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 10> allowed = {
				"phase",
				"min_turn",
				"max_turn",
				"targeting",
				"has_selected_hand",
				"stack_nonempty",
				"has_playable_land",
				"has_castable_spell",
				"has_attackers",
				"text",
			};
			node.reject_unknown_keys(allowed);

			world::TutorialHintRule rule;
			if (node.has("phase"))
			{
				rule.phase = codec::parse_enum_field(node, "phase", codec::parse_phase);
			}
			if (node.has("min_turn"))
			{
				rule.min_turn = node.integer("min_turn");
			}
			if (node.has("max_turn"))
			{
				rule.max_turn = node.integer("max_turn");
			}
			if (node.has("targeting"))
			{
				rule.targeting = node.boolean("targeting");
			}
			if (node.has("has_selected_hand"))
			{
				rule.has_selected_hand = node.boolean("has_selected_hand");
			}
			if (node.has("stack_nonempty"))
			{
				rule.stack_nonempty = node.boolean("stack_nonempty");
			}
			if (node.has("has_playable_land"))
			{
				rule.has_playable_land = node.boolean("has_playable_land");
			}
			if (node.has("has_castable_spell"))
			{
				rule.has_castable_spell = node.boolean("has_castable_spell");
			}
			if (node.has("has_attackers"))
			{
				rule.has_attackers = node.boolean("has_attackers");
			}
			rule.text = node.string("text");
			return rule;
		}

		world::TutorialDef load_tutorial(const labrador::JsonDocument& doc)
		{
			const labrador::JsonValue root = doc.root();
			constexpr std::array<std::string_view, 5> allowed = {
				"seed",
				"tutor_npc",
				"player",
				"opponent",
				"hints",
			};
			root.reject_unknown_keys(allowed);

			world::TutorialDef tutorial;
			if (root.has("seed"))
			{
				tutorial.seed = root.uinteger64("seed");
			}
			tutorial.tutor_npc = load_tutorial_npc(root.object("tutor_npc"));
			tutorial.player = load_puzzle_side(root.object("player"));
			tutorial.opponent = load_puzzle_side(root.object("opponent"));
			if (root.has("hints"))
			{
				const labrador::JsonValue hints_node = root.array("hints");
				codec::require_element_limit(
					hints_node, hints_node.size(), codec::k_max_array_items, "hints");
				tutorial.hints.reserve(hints_node.size());
				for (std::size_t i = 0; i < hints_node.size(); ++i)
				{
					tutorial.hints.push_back(load_tutorial_hint_rule(hints_node.at(i)));
				}
			}
			return tutorial;
		}

		struct PackScanRoot
		{
			std::filesystem::path dir;
			std::string source;
		};

		void append_scan_root(
			std::vector<PackScanRoot>& roots,
			std::set<std::string>& seen_root_paths,
			const std::filesystem::path& raw_candidate,
			std::string source,
			bool reject_symlink_root)
		{
			if (raw_candidate.empty())
			{
				return;
			}
			const std::filesystem::path candidate = normalize_for_symlink_check(raw_candidate);
			if (reject_symlink_root)
			{
				const EntryStatus status = inspect_entry_nofollow(candidate);
				if (status.kind != EntryKind::directory)
				{
					return;
				}
			}
			else
			{
				std::error_code ec;
				if (!std::filesystem::exists(candidate, ec) || ec ||
					!std::filesystem::is_directory(candidate, ec) || ec)
				{
					return;
				}
			}
			const std::string key = labrador::path_to_utf8(resolve_canonical_like(candidate));
			if (seen_root_paths.insert(key).second)
			{
				roots.push_back(PackScanRoot{ candidate, std::move(source) });
			}
		}

		void scan_packs_root(
			const PackScanRoot& root_entry,
			std::set<std::string>& seen_ids,
			std::vector<StagedPackInfo>& out_packs)
		{
			const std::filesystem::path& packs_dir = root_entry.dir;
			std::error_code dir_ec;
			std::filesystem::directory_iterator it(
				packs_dir,
				std::filesystem::directory_options::skip_permission_denied,
				dir_ec);
			if (dir_ec)
			{
				return;
			}
			const std::filesystem::directory_iterator end;
			for (; !dir_ec && it != end; it.increment(dir_ec))
			{
				const std::filesystem::path entry_path = normalize_for_symlink_check(it->path());
				const std::filesystem::path filename_path = entry_path.filename();
				const auto& native_name = filename_path.native();
				if (!native_name.empty() &&
					native_name[0] == static_cast<std::filesystem::path::value_type>('.'))
				{
					continue;
				}
				const EntryStatus entry_status = inspect_entry_nofollow(entry_path);
				if (entry_status.kind == EntryKind::not_found ||
					entry_status.kind == EntryKind::regular ||
					entry_status.kind == EntryKind::other)
				{
					continue;
				}
				const std::filesystem::path manifest_path = entry_path / "pack.json";
				if (entry_status.kind == EntryKind::directory)
				{
					const EntryStatus manifest_status = inspect_entry_nofollow(manifest_path);
					if (manifest_status.kind == EntryKind::not_found)
					{
						continue;
					}
				}

				std::string folder_name;
				std::string entry_dir_str;
				std::string parsed_display;
				try
				{
					entry_dir_str = labrador::path_to_utf8(entry_path);
					folder_name = labrador::path_to_utf8(filename_path);
					const std::string manifest_str = labrador::path_to_utf8(manifest_path);
					if (entry_status.kind == EntryKind::link_or_reparse)
					{
						throw std::runtime_error(
							manifest_str + ": symlinked pack directory is not permitted.");
					}
					if (entry_status.kind == EntryKind::error)
					{
						throw std::runtime_error(
							manifest_str + ": unable to inspect pack directory (" +
							entry_status.error_message + ").");
					}
					const PinnedDirectory pinned_pack(entry_path, manifest_str, "pack directory");
					if (!is_path_contained(packs_dir, entry_path))
					{
						throw std::runtime_error(
							manifest_str + ": pack directory escapes packs root.");
					}
					require_contained_regular_file(entry_path, manifest_path, manifest_str);
					require_valid_slug(folder_name, manifest_str, "directory");

					const std::optional<labrador::JsonDocument> doc_opt =
						read_json_file_bounded_from_dir(
							pinned_pack,
							"pack.json",
							manifest_str,
							max_pack_json_bytes,
							max_json_nesting_depth,
							true);
					const labrador::JsonValue root = doc_opt->root();
					root.reject_unknown_keys(k_pack_manifest_allowed);

					StagedPackInfo info;
					info.id = root.identifier("id");
					info.display_name = root.string("display_name");
					parsed_display = info.display_name;
					info.dir = entry_dir_str;
					info.source = root_entry.source;

					require_valid_slug(info.id, root.where(), "id");
					if (info.id != folder_name)
					{
						throw std::runtime_error(
							root.where() + " field 'id' value '" + info.id +
							"' does not match folder name '" + folder_name + "'.");
					}
					validate_optional_asset_slug(
						root.string_or("icon", ""), root.where(), "icon");
					if (root.has("audio"))
					{
						const world::PackAudioConfig audio = load_audio_config(root.object("audio"));
						validate_optional_asset_slug(audio.club_bgm, root.where(), "audio.club_bgm");
						validate_optional_asset_slug(audio.duel_bgm, root.where(), "audio.duel_bgm");
						validate_optional_asset_slug(audio.boss_bgm, root.where(), "audio.boss_bgm");
						validate_optional_asset_slug(audio.cup_bgm, root.where(), "audio.cup_bgm");
						validate_optional_asset_slug(audio.puzzle_bgm, root.where(), "audio.puzzle_bgm");
						validate_optional_asset_slug(audio.victory_bgm, root.where(), "audio.victory_bgm");
					}
					if (root.has("art_sheets"))
					{
						const world::PackArtSheets sheets = load_art_sheets(root.object("art_sheets"));
						validate_optional_asset_slug(sheets.card_art, root.where(), "art_sheets.card_art");
						validate_optional_asset_slug(sheets.portraits, root.where(), "art_sheets.portraits");
						validate_optional_asset_slug(sheets.badges, root.where(), "art_sheets.badges");
						validate_optional_asset_slug(sheets.overworld, root.where(), "art_sheets.overworld");
						validate_optional_asset_slug(sheets.card_back, root.where(), "art_sheets.card_back");
						validate_optional_asset_slug(sheets.card_frames, root.where(), "art_sheets.card_frames");
					}
					if (!seen_ids.insert(info.id).second)
					{
						info.valid = false;
						info.error_summary =
							manifest_str + ": duplicate staged pack id '" + info.id +
							"' (source: " + root_entry.source + ").";
					}
					out_packs.push_back(std::move(info));
				}
				catch (const std::exception& err)
				{
					StagedPackInfo quarantined;
					std::string safe_name = folder_name;
					std::string safe_dir = entry_dir_str;
					try
					{
						if (safe_name.empty())
						{
							safe_name = labrador::path_to_utf8(filename_path);
						}
						if (safe_dir.empty())
						{
							safe_dir = labrador::path_to_utf8(entry_path);
						}
					}
					catch (const std::exception&)
					{
						if (safe_name.empty())
						{
							safe_name = "<invalid-path>";
						}
					}
					quarantined.id = safe_name;
					quarantined.display_name = !parsed_display.empty() ? parsed_display : safe_name;
					quarantined.dir = std::move(safe_dir);
					quarantined.valid = false;
					quarantined.error_summary = err.what();
					quarantined.source = root_entry.source;
					out_packs.push_back(std::move(quarantined));
				}
			}
		}
	}

	std::string read_active_pack_id(const std::string& content_root)
	{
		return read_active_pack_file(join_path(content_root, "active_pack.json"));
	}

	namespace
	{
		void write_persisted_active_pack_to_path(
			std::string_view pack_id,
			const std::string& path,
			bool sync_user_dir)
		{
			if (!world::is_valid_slug(pack_id))
			{
				throw std::runtime_error(
					"Invalid active_pack id '" + std::string(pack_id) +
					"': must be a valid ASCII slug ([a-z0-9_-]+, 1.." +
					std::to_string(world::max_slug_length) + " chars).");
			}
			labrador::JsonWriter writer(true);
			writer.begin_object();
			writer.key("active_pack");
			writer.string(pack_id);
			writer.end_object();
			write_json_file_atomic_hardened(path, writer.finish());
			if (sync_user_dir)
			{
				labrador::sync_user_save_directory();
			}
		}
	}

	std::string persisted_active_pack_path()
	{
		return persisted_active_pack_path(labrador::user_save_directory("ManaClub"));
	}

	std::string persisted_active_pack_path(std::string_view dir)
	{
		if (dir.empty() || dir.find('\0') != std::string_view::npos)
		{
			throw std::invalid_argument(
				"persisted_active_pack directory must be non-empty without NUL bytes.");
		}
		return join_path(std::string(dir), "active_pack.json");
	}

	std::string read_persisted_active_pack_id()
	{
		return read_active_pack_file(persisted_active_pack_path());
	}

	std::string read_persisted_active_pack_id(std::string_view dir)
	{
		return read_active_pack_file(persisted_active_pack_path(dir));
	}

	void write_persisted_active_pack_id(std::string_view pack_id)
	{
		write_persisted_active_pack_to_path(
			pack_id, persisted_active_pack_path(), true);
	}

	void write_persisted_active_pack_id(
		std::string_view pack_id,
		std::string_view dir)
	{
		write_persisted_active_pack_to_path(
			pack_id, persisted_active_pack_path(dir), false);
	}

	std::vector<StagedPackInfo> discover_staged_packs(
		const std::string& content_root,
		const std::string& extra_packs_dir,
		bool include_default_roots)
	{
		std::vector<PackScanRoot> roots;
		std::set<std::string> seen_root_paths;

		if (!content_root.empty())
		{
			append_scan_root(
				roots,
				seen_root_paths,
				labrador::path_from_utf8(content_root) / "packs",
				"bundled",
				false);
		}

		if (include_default_roots)
		{
			try
			{
				const std::string exe_dir = labrador::executable_directory();
				if (!exe_dir.empty())
				{
					append_scan_root(
						roots,
						seen_root_paths,
						labrador::path_from_utf8(exe_dir) / "packs",
						"executable",
						false);
				}
			}
			catch (const std::exception&)
			{
			}

			try
			{
				const std::string save_dir = labrador::user_save_directory("ManaClub");
				if (!save_dir.empty())
				{
					append_scan_root(
						roots,
						seen_root_paths,
						labrador::path_from_utf8(save_dir) / "packs",
						"user",
						true);
				}
			}
			catch (const std::exception&)
			{
			}

			const std::filesystem::path env_dir = read_env_packs_dir();
			if (!env_dir.empty())
			{
				append_scan_root(
					roots,
					seen_root_paths,
					env_dir,
					"env",
					false);
			}
		}

		if (!extra_packs_dir.empty())
		{
			append_scan_root(
				roots,
				seen_root_paths,
				labrador::path_from_utf8(extra_packs_dir),
				"extra",
				false);
		}

		std::vector<StagedPackInfo> packs;
		std::set<std::string> seen_ids;
		for (const PackScanRoot& root_entry : roots)
		{
			scan_packs_root(root_entry, seen_ids, packs);
		}

		std::sort(packs.begin(), packs.end(),
			[](const StagedPackInfo& a, const StagedPackInfo& b)
			{
				if (a.id != b.id)
				{
					return a.id < b.id;
				}
				if (a.valid != b.valid)
				{
					return a.valid;
				}
				if (a.source != b.source)
				{
					return a.source < b.source;
				}
				return a.dir < b.dir;
			});
		return packs;
	}

	namespace codec
	{
		std::string trim_trailing_separators(std::string_view raw)
		{
			return std::string(trim_trailing_separators_view(raw));
		}

		std::filesystem::path normalize_path_for_symlink_check(const std::filesystem::path& path)
		{
			return normalize_for_symlink_check(path);
		}

		bool is_real_directory_nofollow(const std::filesystem::path& path) noexcept
		{
			try
			{
				return inspect_entry_nofollow(path).kind == EntryKind::directory;
			}
			catch (...)
			{
				return false;
			}
		}

		bool is_symlink_entry(const std::filesystem::path& path) noexcept
		{
			try
			{
				const EntryStatus status = inspect_entry_nofollow(path);
				return status.kind == EntryKind::link_or_reparse ||
					status.kind == EntryKind::error;
			}
			catch (...)
			{
				return true;
			}
		}

		std::optional<labrador::JsonDocument> read_optional_json_file_bounded(
			const std::string& path,
			std::size_t max_bytes,
			std::size_t max_depth,
			bool reject_symlink,
			std::string* out_raw)
		{
			const std::filesystem::path native =
				normalize_for_symlink_check(labrador::path_from_utf8(trim_trailing_separators(path)));
			return read_json_file_bounded_nofollow(
				native, path, max_bytes, max_depth, false, reject_symlink, out_raw);
		}

		labrador::JsonDocument read_json_file_bounded(
			const std::string& path,
			std::size_t max_bytes,
			std::size_t max_depth,
			bool reject_symlink,
			std::string* out_raw)
		{
			const std::filesystem::path native =
				normalize_for_symlink_check(labrador::path_from_utf8(trim_trailing_separators(path)));
			std::optional<labrador::JsonDocument> doc = read_json_file_bounded_nofollow(
				native, path, max_bytes, max_depth, true, reject_symlink, out_raw);
			return std::move(*doc);
		}
	}

	world::PackData load_pack_from_directory_unvalidated(const std::string& pack_dir)
	{
		const std::filesystem::path pack_root = normalize_for_symlink_check(
			labrador::path_from_utf8(codec::trim_trailing_separators(pack_dir)));
		const PinnedDirectory pinned_root(pack_root, pack_dir, "pack directory");
		auto read_pack_json =
			[&](std::string_view leaf, bool required) -> std::optional<labrador::JsonDocument>
		{
			const std::filesystem::path sub = pack_root / labrador::path_from_utf8(leaf);
			const std::string sub_str = labrador::path_to_utf8(sub);
			require_contained_regular_file(pack_root, sub, sub_str);
			return read_json_file_bounded_from_dir(
				pinned_root,
				leaf,
				sub_str,
				max_pack_json_bytes,
				max_json_nesting_depth,
				required);
		};

		const std::optional<labrador::JsonDocument> pack_doc = read_pack_json("pack.json", true);
		const labrador::JsonValue root = pack_doc->root();
		root.reject_unknown_keys(k_pack_manifest_allowed);

		world::PackData pack;
		pack.schema_version = root.integer("schema_version");
		pack.id = root.identifier("id");
		require_valid_slug(pack.id, root.where(), "id");
		pack.display_name = root.string("display_name");
		pack.currency_name = root.string("currency_name");
		pack.min_deck_size = root.integer("min_deck_size");
		pack.max_copies_per_card = root.integer("max_copies_per_card");
		pack.max_creature_slots = root.integer_or("max_creature_slots", pack.max_creature_slots);
		pack.max_support_slots = root.integer_or("max_support_slots", pack.max_support_slots);
		pack.author = root.string_or("author", "");
		pack.version = root.string_or("version", "");
		pack.description = root.string_or("description", "");
		pack.icon = root.string_or("icon", "");

		const labrador::JsonValue starters = root.array("starter_decks");
		codec::require_element_limit(starters, starters.size(), codec::k_max_array_items, "starter_decks");
		pack.starter_deck_ids.reserve(starters.size());
		for (std::size_t i = 0; i < starters.size(); ++i)
		{
			pack.starter_deck_ids.push_back(starters.at(i).as_identifier());
		}

		if (root.has("audio"))
		{
			pack.audio = load_audio_config(root.object("audio"));
		}
		if (root.has("art_sheets"))
		{
			pack.art_sheets = load_art_sheets(root.object("art_sheets"));
		}
		if (root.has("duplicate_refund"))
		{
			pack.duplicate_refund = load_duplicate_refund(root.object("duplicate_refund"));
		}
		if (root.has("singles_pricing"))
		{
			pack.singles_pricing = load_singles_pricing(root.object("singles_pricing"));
		}
		if (root.has("crafting_shards"))
		{
			pack.crafting_shards = load_crafting_shards(root.object("crafting_shards"));
		}
		if (root.has("shop_deals"))
		{
			pack.shop_deals = load_shop_deals(root.object("shop_deals"));
		}
		if (root.has("foil_pricing"))
		{
			pack.foil_pricing = load_foil_pricing(root.object("foil_pricing"));
		}
		if (root.has("limited_entry_fees"))
		{
			pack.limited_entry_fees = load_limited_entry_fees(root.object("limited_entry_fees"));
		}
		if (root.has("cosmetics"))
		{
			pack.cosmetics = load_cosmetics(root.array("cosmetics"));
		}
		if (root.has("limited_cubes"))
		{
			pack.limited_cubes = load_limited_cubes(root.array("limited_cubes"));
		}

		std::vector<std::string> parse_errors;
		auto try_load_section = [&](auto&& fn)
		{
			try
			{
				fn();
			}
			catch (const std::exception& err)
			{
				parse_errors.emplace_back(err.what());
			}
		};

		try_load_section([&]()
		{
			pack.palette = load_palette(*read_pack_json("palette.json", true));
		});
		try_load_section([&]()
		{
			pack.cards = load_cards(*read_pack_json("cards.json", true));
		});
		try_load_section([&]()
		{
			pack.decks = load_decks(*read_pack_json("decks.json", true));
		});
		try_load_section([&]()
		{
			pack.clubs = load_clubs(*read_pack_json("clubs.json", true));
		});

		try_load_section([&]()
		{
			const std::optional<labrador::JsonDocument> boosters_doc =
				read_pack_json("boosters.json", false);
			if (boosters_doc.has_value())
			{
				pack.boosters = load_boosters(*boosters_doc);
			}
			else if (!pack.cards.empty())
			{
				world::synthesize_default_boosters(pack);
			}
		});

		try_load_section([&]()
		{
			const std::optional<labrador::JsonDocument> puzzles_doc =
				read_pack_json("puzzles.json", false);
			if (puzzles_doc.has_value())
			{
				pack.puzzles = load_puzzles(*puzzles_doc);
			}
		});

		try_load_section([&]()
		{
			const std::optional<labrador::JsonDocument> achievements_doc =
				read_pack_json("achievements.json", false);
			if (achievements_doc.has_value())
			{
				pack.pack_achievements = load_achievements(*achievements_doc);
			}
		});

		try_load_section([&]()
		{
			const std::optional<labrador::JsonDocument> bounties_doc =
				read_pack_json("bounties.json", false);
			if (bounties_doc.has_value())
			{
				pack.pack_bounties = load_bounties(*bounties_doc);
			}
		});

		try_load_section([&]()
		{
			const std::optional<labrador::JsonDocument> quests_doc =
				read_pack_json("quests.json", false);
			if (quests_doc.has_value())
			{
				pack.quests = load_quests(*quests_doc);
			}
		});

		try_load_section([&]()
		{
			const std::optional<labrador::JsonDocument> rivals_doc =
				read_pack_json("rivals.json", false);
			if (rivals_doc.has_value())
			{
				pack.rival_arcs = load_rivals(*rivals_doc);
			}
		});

		try_load_section([&]()
		{
			const std::optional<labrador::JsonDocument> tutorial_doc =
				read_pack_json("tutorial.json", false);
			if (tutorial_doc.has_value())
			{
				pack.tutorial = load_tutorial(*tutorial_doc);
				pack.has_tutorial = true;
			}
		});

		if (!parse_errors.empty())
		{
			std::string combined;
			for (std::size_t i = 0; i < parse_errors.size(); ++i)
			{
				if (i > 0u)
				{
					combined.push_back('\n');
				}
				combined += parse_errors[i];
			}
			throw std::runtime_error(combined);
		}

		return pack;
	}

	world::PackData load_pack_from_directory(const std::string& pack_dir)
	{
		world::PackData pack = load_pack_from_directory_unvalidated(pack_dir);
		const std::vector<world::PackDiagnostic> diags = world::lint_pack(pack);
		std::string combined_errors;
		std::size_t error_count = 0;
		for (const world::PackDiagnostic& diag : diags)
		{
			if (diag.severity != world::PackDiagnosticSeverity::error)
			{
				continue;
			}
			if (error_count == 0)
			{
				combined_errors = diag.message;
			}
			else
			{
				combined_errors += "\n- " + diag.message;
			}
			++error_count;
		}
		if (error_count > 0)
		{
			if (error_count > 1)
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' has " + std::to_string(error_count) +
					" validation errors:\n- " + combined_errors);
			}
			throw std::runtime_error(combined_errors);
		}
		return pack;
	}
}
