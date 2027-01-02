#include "game/hardened_fs.h"

#include "engine/core/file_path.h"
#include "game/json_codec.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <limits>
#include <optional>
#include <random>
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

namespace manaclub::game::fs_hardening
{
#if defined(__unix__) || defined(__APPLE__) || defined(__EMSCRIPTEN__)
namespace
{
	// Durable flush: macOS fsync() only reaches the drive cache, so prefer F_FULLFSYNC and
	// fall back to fsync() when the filesystem does not support it (e.g. network volumes).
	int sync_fd_durable(int fd) noexcept
	{
#if defined(__APPLE__) && defined(F_FULLFSYNC)
		if (::fcntl(fd, F_FULLFSYNC) == 0)
		{
			return 0;
		}
#endif
		return ::fsync(fd);
	}
} // namespace
#endif

std::filesystem::path normalize_for_symlink_check(const std::filesystem::path& path)
{
	if (path.empty())
	{
		return path;
	}
	const std::basic_string_view<std::filesystem::path::value_type> native_view(path.native());
	const std::basic_string_view<std::filesystem::path::value_type> trimmed =
		trim_trailing_separators_view(native_view);
	if (trimmed.empty() || trimmed.size() == native_view.size())
	{
		return path;
	}
	return std::filesystem::path(std::filesystem::path::string_type(trimmed));
}

EntryStatus inspect_entry_nofollow(const std::filesystem::path& raw_path)
{
	const std::filesystem::path path = normalize_for_symlink_check(raw_path);
	if (path.empty())
	{
		return {EntryKind::not_found, {}};
	}
#if defined(_WIN32)
	const DWORD attrs = GetFileAttributesW(path.c_str());
	if (attrs == INVALID_FILE_ATTRIBUTES)
	{
		const DWORD win_err = GetLastError();
		if (win_err == ERROR_FILE_NOT_FOUND || win_err == ERROR_PATH_NOT_FOUND)
		{
			return {EntryKind::not_found, {}};
		}
		return {EntryKind::error, std::system_category().message(static_cast<int>(win_err))};
	}
	if ((attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0u)
	{
		return {EntryKind::link_or_reparse, {}};
	}
	if ((attrs & FILE_ATTRIBUTE_DIRECTORY) != 0u)
	{
		return {EntryKind::directory, {}};
	}
	if ((attrs & FILE_ATTRIBUTE_DEVICE) != 0u)
	{
		return {EntryKind::other, {}};
	}
	return {EntryKind::regular, {}};
#else
	std::error_code status_ec;
	const std::filesystem::file_status status = std::filesystem::symlink_status(path, status_ec);
	if (status_ec)
	{
		if (status_ec == std::errc::no_such_file_or_directory)
		{
			return {EntryKind::not_found, {}};
		}
		return {EntryKind::error, status_ec.message()};
	}
	switch (status.type())
	{
	case std::filesystem::file_type::not_found:
		return {EntryKind::not_found, {}};
	case std::filesystem::file_type::regular:
		return {EntryKind::regular, {}};
	case std::filesystem::file_type::directory:
		return {EntryKind::directory, {}};
	case std::filesystem::file_type::symlink:
		return {EntryKind::link_or_reparse, {}};
	default:
		return {EntryKind::other, {}};
	}
#endif
}

#if defined(_WIN32)
HandleGuard::HandleGuard() noexcept : handle_(INVALID_HANDLE_VALUE) {}

HandleGuard::HandleGuard(NativeHandle handle) noexcept : handle_(handle) {}

HandleGuard::~HandleGuard() noexcept
{
	static_cast<void>(this->close());
}

bool HandleGuard::valid() const noexcept
{
	return static_cast<HANDLE>(this->handle_) != INVALID_HANDLE_VALUE;
}

void HandleGuard::reset() noexcept
{
	this->reset(INVALID_HANDLE_VALUE);
}

void HandleGuard::reset(NativeHandle handle) noexcept
{
	static_cast<void>(this->close());
	this->handle_ = handle;
}

bool HandleGuard::close() noexcept
{
	if (static_cast<HANDLE>(this->handle_) == INVALID_HANDLE_VALUE)
	{
		return true;
	}
	const bool ok = CloseHandle(static_cast<HANDLE>(this->handle_)) != 0;
	this->handle_ = INVALID_HANDLE_VALUE;
	return ok;
}

void validate_regular_file_handle(NativeHandle handle, const std::string& display_path,
								  bool reject_symlink)
{
	HANDLE win_handle = static_cast<HANDLE>(handle);
	BY_HANDLE_FILE_INFORMATION file_info{};
	if (!GetFileInformationByHandle(win_handle, &file_info))
	{
		throw std::runtime_error("read_json_file - unable to inspect '" + display_path + "'");
	}
	if (reject_symlink && (file_info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0u)
	{
		throw std::runtime_error("read_json_file - symlink is not permitted: '" + display_path +
								 "'");
	}
	if ((file_info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0u)
	{
		throw std::runtime_error("read_json_file - '" + display_path + "' is a directory");
	}
	if (GetFileType(win_handle) != FILE_TYPE_DISK)
	{
		throw std::runtime_error("read_json_file - '" + display_path + "' is not a regular file");
	}
}

std::string read_handle_bytes_bounded(NativeHandle handle, const std::string& display_path,
									  std::size_t max_bytes)
{
	HANDLE win_handle = static_cast<HANDLE>(handle);
	std::string text;
	std::vector<char> chunk(codec::k_read_chunk_size);
	for (;;)
	{
		DWORD bytes_read = 0u;
		if (!ReadFile(win_handle, chunk.data(), static_cast<DWORD>(chunk.size()), &bytes_read,
					  nullptr))
		{
			throw std::runtime_error("read_json_file - read error in '" + display_path + "'");
		}
		if (bytes_read == 0u)
		{
			break;
		}
		const std::size_t got = static_cast<std::size_t>(bytes_read);
		if (got > max_bytes || text.size() > max_bytes - got)
		{
			throw std::runtime_error("'" + display_path + "': JSON size exceeds limit of " +
									 std::to_string(max_bytes) + " bytes.");
		}
		text.append(chunk.data(), got);
	}
	return text;
}

std::string read_handle_bounded(NativeHandle handle, const std::string& display_path,
								std::size_t max_bytes, bool reject_symlink)
{
	validate_regular_file_handle(handle, display_path, reject_symlink);
	return read_handle_bytes_bounded(handle, display_path, max_bytes);
}

std::wstring get_final_path_by_handle(NativeHandle handle, const std::string& display_path)
{
	HANDLE win_handle = static_cast<HANDLE>(handle);
	constexpr DWORD k_flags = FILE_NAME_NORMALIZED | VOLUME_NAME_NT;
	constexpr DWORD k_max_chars = 32768u;
	std::wstring buffer(260u, L'\0');
	for (int attempt = 0; attempt < 4; ++attempt)
	{
		const DWORD needed = GetFinalPathNameByHandleW(win_handle, buffer.data(),
													   static_cast<DWORD>(buffer.size()), k_flags);
		if (needed == 0u)
		{
			const DWORD win_err = GetLastError();
			throw std::runtime_error(
				"read_json_file - unable to resolve handle path for '" + display_path +
				"': " + std::system_category().message(static_cast<int>(win_err)));
		}
		if (needed < buffer.size())
		{
			buffer.resize(static_cast<std::size_t>(needed));
			return buffer;
		}
		if (needed >= k_max_chars)
		{
			throw std::runtime_error("read_json_file - resolved path too long for '" +
									 display_path + "'.");
		}
		buffer.resize(static_cast<std::size_t>(needed) + 1u);
	}
	throw std::runtime_error("read_json_file - resolved path changed repeatedly for '" +
							 display_path + "'.");
}

bool is_direct_child_final_path(std::wstring_view dir_final_path, std::wstring_view file_final_path,
								std::wstring_view leaf) noexcept
{
	constexpr std::size_t k_max_compare_chars = 32768u;
	if (dir_final_path.empty() || file_final_path.empty() || leaf.empty() ||
		dir_final_path.size() > k_max_compare_chars ||
		file_final_path.size() > k_max_compare_chars || leaf.size() > k_max_compare_chars)
	{
		return false;
	}
	const std::size_t dir_len = dir_final_path.size();
	if (file_final_path.size() <= dir_len)
	{
		return false;
	}
	if (CompareStringOrdinal(file_final_path.data(), static_cast<int>(dir_len),
							 dir_final_path.data(), static_cast<int>(dir_len), TRUE) != CSTR_EQUAL)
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
	if (actual_leaf.empty() || actual_leaf.find(L'\\') != std::wstring_view::npos ||
		actual_leaf.find(L'/') != std::wstring_view::npos)
	{
		return false;
	}
	return CompareStringOrdinal(actual_leaf.data(), static_cast<int>(actual_leaf.size()),
								leaf.data(), static_cast<int>(leaf.size()), TRUE) == CSTR_EQUAL;
}
#elif defined(__unix__) || defined(__APPLE__) || defined(__EMSCRIPTEN__)
int FdGuard::close() noexcept
{
	if (this->fd_ < 0)
	{
		return 0;
	}
	const int rc = ::close(this->fd_);
	this->fd_ = -1;
	return rc;
}

std::string read_fd_bounded(int fd, const std::string& display_path, std::size_t max_bytes,
							bool reject_symlink)
{
	struct stat file_stat{};
	if (::fstat(fd, &file_stat) != 0)
	{
		throw std::runtime_error("read_json_file - unable to inspect '" + display_path + "'");
	}
	if (reject_symlink && S_ISLNK(file_stat.st_mode))
	{
		throw std::runtime_error("read_json_file - symlink is not permitted: '" + display_path +
								 "'");
	}
	if (S_ISDIR(file_stat.st_mode))
	{
		throw std::runtime_error("read_json_file - '" + display_path + "' is a directory");
	}
	if (!S_ISREG(file_stat.st_mode))
	{
		throw std::runtime_error("read_json_file - '" + display_path + "' is not a regular file");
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
			throw std::runtime_error("read_json_file - read error in '" + display_path + "'");
		}
		if (bytes_read == 0)
		{
			break;
		}
		const std::size_t got = static_cast<std::size_t>(bytes_read);
		if (got > max_bytes || text.size() > max_bytes - got)
		{
			throw std::runtime_error("'" + display_path + "': JSON size exceeds limit of " +
									 std::to_string(max_bytes) + " bytes.");
		}
		text.append(chunk.data(), got);
	}
	return text;
}
#endif

void require_real_directory(const std::filesystem::path& dir_path, const std::string& label,
							const std::string& kind_label)
{
	const EntryStatus status = inspect_entry_nofollow(dir_path);
	if (status.kind == EntryKind::error)
	{
		throw std::runtime_error(label + ": unable to inspect " + kind_label + " (" +
								 status.error_message + ").");
	}
	if (status.kind == EntryKind::link_or_reparse)
	{
		throw std::runtime_error(label + ": symlinked " + kind_label + " is not permitted.");
	}
	if (status.kind != EntryKind::directory)
	{
		throw std::runtime_error(label + ": " + kind_label + " is not a directory.");
	}
}

PinnedDirectory::PinnedDirectory(const std::filesystem::path& raw_dir, const std::string& label,
								 const std::string& kind_label)
	: dir_(normalize_for_symlink_check(raw_dir))
{
	require_real_directory(this->dir_, label, kind_label);
#if defined(_WIN32)
	this->handle_.reset(CreateFileW(this->dir_.c_str(), FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES,
									FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
									FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
									nullptr));
	if (!this->handle_.valid())
	{
		const DWORD win_err = GetLastError();
		if (win_err == ERROR_FILE_NOT_FOUND || win_err == ERROR_PATH_NOT_FOUND)
		{
			throw std::runtime_error(label + ": " + kind_label + " is not a directory.");
		}
		throw std::runtime_error(label + ": unable to open " + kind_label + " (" +
								 std::system_category().message(static_cast<int>(win_err)) + ").");
	}
	BY_HANDLE_FILE_INFORMATION dir_info{};
	if (!GetFileInformationByHandle(static_cast<HANDLE>(this->handle_.get()), &dir_info))
	{
		throw std::runtime_error(label + ": unable to inspect " + kind_label + ".");
	}
	if ((dir_info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0u)
	{
		throw std::runtime_error(label + ": symlinked " + kind_label + " is not permitted.");
	}
	if ((dir_info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0u)
	{
		throw std::runtime_error(label + ": " + kind_label + " is not a directory.");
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
			throw std::runtime_error(label + ": symlinked " + kind_label + " is not permitted.");
		}
		if (open_err == ENOENT || open_err == ENOTDIR)
		{
			throw std::runtime_error(label + ": " + kind_label + " is not a directory.");
		}
		throw std::runtime_error(label + ": unable to open " + kind_label + " (" +
								 std::error_code(open_err, std::generic_category()).message() +
								 ").");
	}
	struct stat dir_stat{};
	if (::fstat(this->fd_.get(), &dir_stat) != 0)
	{
		const int stat_err = errno;
		throw std::runtime_error(label + ": unable to inspect " + kind_label + " (" +
								 std::error_code(stat_err, std::generic_category()).message() +
								 ").");
	}
	if (!S_ISDIR(dir_stat.st_mode))
	{
		throw std::runtime_error(label + ": " + kind_label + " is not a directory.");
	}
#endif
}

std::optional<labrador::JsonDocument> read_json_file_bounded_nofollow(
	const std::filesystem::path& raw_path, const std::string& display_path, std::size_t max_bytes,
	std::size_t max_depth, bool required, bool reject_symlink, std::string* out_raw)
{
	const std::filesystem::path normalized = normalize_for_symlink_check(raw_path);
	std::string text;
#if defined(_WIN32)
	DWORD flags = FILE_ATTRIBUTE_NORMAL | FILE_FLAG_BACKUP_SEMANTICS;
	if (reject_symlink)
	{
		flags |= FILE_FLAG_OPEN_REPARSE_POINT;
	}
	const HandleGuard file_guard(CreateFileW(normalized.c_str(), GENERIC_READ, FILE_SHARE_READ,
											 nullptr, OPEN_EXISTING, flags, nullptr));
	if (!file_guard.valid())
	{
		const DWORD win_err = GetLastError();
		if (!required && (win_err == ERROR_FILE_NOT_FOUND || win_err == ERROR_PATH_NOT_FOUND))
		{
			return std::nullopt;
		}
		throw std::runtime_error("read_json_file - cannot open '" + display_path +
								 "': " + std::system_category().message(static_cast<int>(win_err)));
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
			throw std::runtime_error("read_json_file - symlink is not permitted: '" + display_path +
									 "'");
		}
		throw std::runtime_error("read_json_file - cannot open '" + display_path + "': " +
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
		const std::filesystem::file_status st = std::filesystem::status(normalized, status_ec);
		if (status_ec)
		{
			status = (status_ec == std::errc::no_such_file_or_directory)
						 ? EntryStatus{EntryKind::not_found, {}}
						 : EntryStatus{EntryKind::error, status_ec.message()};
		}
		else if (st.type() == std::filesystem::file_type::not_found)
		{
			status = {EntryKind::not_found, {}};
		}
		else if (st.type() == std::filesystem::file_type::directory)
		{
			status = {EntryKind::directory, {}};
		}
		else if (st.type() == std::filesystem::file_type::regular)
		{
			status = {EntryKind::regular, {}};
		}
		else
		{
			status = {EntryKind::other, {}};
		}
	}
	if (status.kind == EntryKind::not_found && !required)
	{
		return std::nullopt;
	}
	if (status.kind == EntryKind::error)
	{
		throw std::runtime_error("read_json_file - cannot inspect '" + display_path +
								 "': " + status.error_message);
	}
	if (reject_symlink && status.kind == EntryKind::link_or_reparse)
	{
		throw std::runtime_error("read_json_file - symlink is not permitted: '" + display_path +
								 "'");
	}
	if (status.kind == EntryKind::directory)
	{
		throw std::runtime_error("read_json_file - '" + display_path + "' is a directory");
	}
	if (status.kind != EntryKind::regular)
	{
		throw std::runtime_error("read_json_file - cannot open '" + display_path + "'");
	}
	std::ifstream file(normalized, std::ios::binary);
	if (!file)
	{
		throw std::runtime_error("read_json_file - cannot open '" + display_path + "'");
	}
	std::vector<char> chunk(codec::k_read_chunk_size);
	while (file.read(chunk.data(), static_cast<std::streamsize>(chunk.size())) || file.gcount() > 0)
	{
		const std::size_t got = static_cast<std::size_t>(file.gcount());
		if (got > max_bytes || text.size() > max_bytes - got)
		{
			throw std::runtime_error("'" + display_path + "': JSON size exceeds limit of " +
									 std::to_string(max_bytes) + " bytes.");
		}
		text.append(chunk.data(), got);
	}
	if (file.bad() || !file.eof())
	{
		throw std::runtime_error("read_json_file - read error in '" + display_path + "'");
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

std::optional<labrador::JsonDocument>
read_json_file_bounded_from_dir(const PinnedDirectory& pinned_dir, std::string_view leaf,
								const std::string& display_path, std::size_t max_bytes,
								std::size_t max_depth, bool required)
{
	if (leaf.empty() || leaf == "." || leaf == ".." || leaf.find('/') != std::string_view::npos ||
		leaf.find('\\') != std::string_view::npos || leaf.find('\0') != std::string_view::npos)
	{
		throw std::runtime_error(display_path + ": invalid pack file leaf name.");
	}
#if defined(_WIN32)
	if (leaf.find(':') != std::string_view::npos)
	{
		throw std::runtime_error(display_path + ": invalid pack file leaf name.");
	}
	const std::filesystem::path leaf_path = labrador::path_from_utf8(leaf);
	const std::filesystem::path full_path =
		normalize_for_symlink_check(pinned_dir.path() / leaf_path);
	const HandleGuard file_guard(CreateFileW(
		full_path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
		FILE_ATTRIBUTE_NORMAL | FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
		nullptr));
	if (!file_guard.valid())
	{
		const DWORD win_err = GetLastError();
		if (!required && (win_err == ERROR_FILE_NOT_FOUND || win_err == ERROR_PATH_NOT_FOUND))
		{
			return std::nullopt;
		}
		throw std::runtime_error("read_json_file - cannot open '" + display_path +
								 "': " + std::system_category().message(static_cast<int>(win_err)));
	}
	validate_regular_file_handle(file_guard.get(), display_path, true);
	const std::wstring dir_final_path = get_final_path_by_handle(pinned_dir.handle(), display_path);
	const std::wstring file_final_path = get_final_path_by_handle(file_guard.get(), display_path);
	if (!is_direct_child_final_path(dir_final_path, file_final_path, leaf_path.native()))
	{
		throw std::runtime_error(display_path + ": file path escapes pinned pack directory.");
	}
	const std::string text = read_handle_bytes_bounded(file_guard.get(), display_path, max_bytes);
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
			throw std::runtime_error("read_json_file - symlink is not permitted: '" + display_path +
									 "'");
		}
		throw std::runtime_error("read_json_file - cannot open '" + display_path + "': " +
								 std::error_code(open_err, std::generic_category()).message());
	}
	const std::string text = read_fd_bounded(fd_guard.get(), display_path, max_bytes);
	codec::check_json_depth_and_size(text, display_path, max_bytes, max_depth);
	return labrador::parse_json(text, display_path);
#else
	const std::filesystem::path full_path = pinned_dir.path() / labrador::path_from_utf8(leaf);
	return read_json_file_bounded_nofollow(full_path, display_path, max_bytes, max_depth, required);
#endif
}

std::string generate_temp_suffix(std::atomic<std::uint64_t>& counter)
{
	static const std::string process_salt = []()
	{
		std::random_device device;
		std::uint64_t value =
			(static_cast<std::uint64_t>(device()) << 32u) ^ static_cast<std::uint64_t>(device());
		value ^=
			static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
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

void require_writable_json_target(const std::filesystem::path& target, const std::string& path)
{
	const EntryStatus target_status = inspect_entry_nofollow(target);
	if (target_status.kind == EntryKind::error)
	{
		throw std::runtime_error("write_json_file - unable to inspect '" + path +
								 "': " + target_status.error_message);
	}
	if (target_status.kind == EntryKind::link_or_reparse)
	{
		throw std::runtime_error("write_json_file - symlink target is not permitted: '" + path +
								 "'");
	}
	if (target_status.kind != EntryKind::not_found && target_status.kind != EntryKind::regular)
	{
		throw std::runtime_error("write_json_file - target is not a regular file: '" + path + "'");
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
		throw std::invalid_argument("write_json_file - path '" + path + "' has no valid filename.");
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
				throw std::runtime_error("write_json_file - could not create directory for '" +
										 path + "': " + mkdir_ec.message());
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

	static std::atomic<std::uint64_t> temp_counter{0u};
	constexpr int k_max_temp_attempts = 16;
	for (int attempt = 0; attempt < k_max_temp_attempts; ++attempt)
	{
		const std::filesystem::path temp =
			parent / (filename.native() +
					  labrador::path_from_utf8(generate_temp_suffix(temp_counter)).native());
#if defined(_WIN32)
		HANDLE raw_handle =
			CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
						FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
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
		TempFileGuard temp_guard{temp, true};
		HandleGuard file_guard(raw_handle);
		BY_HANDLE_FILE_INFORMATION temp_info{};
		if (!GetFileInformationByHandle(static_cast<HANDLE>(file_guard.get()), &temp_info) ||
			(temp_info.dwFileAttributes &
			 (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) != 0u ||
			GetFileType(static_cast<HANDLE>(file_guard.get())) != FILE_TYPE_DISK)
		{
			throw std::runtime_error("write_json_file - temporary file validation failed for '" +
									 path + "'.");
		}
		std::size_t written_total = 0u;
		while (written_total < json.size())
		{
			const std::size_t remaining = json.size() - written_total;
			const DWORD to_write = static_cast<DWORD>(std::min<std::size_t>(
				remaining, static_cast<std::size_t>(std::numeric_limits<DWORD>::max())));
			DWORD written_now = 0u;
			if (!WriteFile(static_cast<HANDLE>(file_guard.get()), json.data() + written_total,
						   to_write, &written_now, nullptr) ||
				written_now == 0u)
			{
				throw std::runtime_error("write_json_file - failed while writing '" + path + "'.");
			}
			written_total += static_cast<std::size_t>(written_now);
		}
		if (!FlushFileBuffers(static_cast<HANDLE>(file_guard.get())))
		{
			throw std::runtime_error("write_json_file - failed to flush '" + path + "'.");
		}
		if (!file_guard.close())
		{
			throw std::runtime_error("write_json_file - failed to close temporary file for '" +
									 path + "'.");
		}
		require_writable_json_target(target, path);
		if (!MoveFileExW(temp.c_str(), target.c_str(),
						 MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
		{
			const DWORD move_err = GetLastError();
			throw std::runtime_error("write_json_file - could not replace '" + path + "': " +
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
		TempFileGuard temp_guard{temp, true};
		FdGuard fd_guard(raw_fd);
		struct stat temp_stat{};
		if (::fstat(fd_guard.get(), &temp_stat) != 0 || !S_ISREG(temp_stat.st_mode))
		{
			throw std::runtime_error("write_json_file - temporary file validation failed for '" +
									 path + "'.");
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
				throw std::runtime_error("write_json_file - failed while writing '" + path + "'.");
			}
			if (written_now == 0)
			{
				throw std::runtime_error("write_json_file - short write while writing '" + path +
										 "'.");
			}
			written_total += static_cast<std::size_t>(written_now);
		}
		if (sync_fd_durable(fd_guard.get()) != 0)
		{
			const int sync_err = errno;
			if (sync_err != EINVAL && sync_err != ENOSYS && sync_err != ENOTSUP)
			{
				throw std::runtime_error(
					"write_json_file - failed to fsync '" + path +
					"': " + std::error_code(sync_err, std::generic_category()).message());
			}
		}
		if (fd_guard.close() != 0)
		{
			throw std::runtime_error("write_json_file - failed to close temporary file for '" +
									 path + "'.");
		}
		require_writable_json_target(target, path);
		std::error_code rename_ec;
		std::filesystem::rename(temp, target, rename_ec);
		if (rename_ec)
		{
			throw std::runtime_error("write_json_file - could not replace '" + path +
									 "': " + rename_ec.message());
		}
		temp_guard.active = false;
		const std::filesystem::path sync_dir = parent.empty() ? std::filesystem::path(".") : parent;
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
			static_cast<void>(sync_fd_durable(dir_fd));
			static_cast<void>(::close(dir_fd));
		}
		return;
#else
		labrador::write_json_file(path.c_str(), json);
		return;
#endif
	}
	throw std::runtime_error("write_json_file - exhausted unique temporary filenames for '" + path +
							 "'.");
}

// Fail closed: returns an empty path when the path cannot be resolved to an absolute
// canonical form (symlinks resolved for the existing prefix). The previous lexical
// fallback let an unresolvable path masquerade as a normal one, which defeated
// containment checks; callers must treat an empty result as "not contained".
std::filesystem::path resolve_canonical_like(const std::filesystem::path& path) noexcept
{
	try
	{
		if (path.empty())
		{
			return {};
		}
		std::error_code ec;
		const std::filesystem::path abs = std::filesystem::absolute(path, ec);
		if (ec || abs.empty())
		{
			return {};
		}
		std::filesystem::path canon = std::filesystem::canonical(abs, ec);
		if (!ec && !canon.empty())
		{
			return canon;
		}
		ec.clear();
		std::filesystem::path weak = std::filesystem::weakly_canonical(abs, ec);
		if (!ec && !weak.empty())
		{
			return weak;
		}
	}
	catch (...)
	{
	}
	return {};
}

bool is_path_contained(const std::filesystem::path& root, const std::filesystem::path& candidate)
{
	const std::filesystem::path root_norm = resolve_canonical_like(root);
	const std::filesystem::path cand_norm = resolve_canonical_like(candidate);
	if (root_norm.empty() || cand_norm.empty())
	{
		return false;
	}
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

void require_contained_regular_file(const std::filesystem::path& root_dir,
									const std::filesystem::path& file_path,
									const std::string& label)
{
	const EntryStatus status = inspect_entry_nofollow(file_path);
	if (status.kind == EntryKind::error)
	{
		throw std::runtime_error(label + ": unable to inspect file (" + status.error_message +
								 ").");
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

namespace
{
	enum class QuarantineRead
	{
		ok,
		too_large,
		error,
	};

	// Opens `native` without following a final symlink, verifies through the open handle that
	// it is a regular file and reads it when it fits within `max_bytes`. Reading from the
	// verified handle (instead of re-resolving the path) closes the check-then-copy race.
	QuarantineRead read_regular_nofollow_bounded(const std::filesystem::path& native,
												 std::size_t max_bytes, std::string& out_bytes,
												 std::string& out_error)
	{
		try
		{
#if defined(_WIN32)
			const HandleGuard file_guard(
				CreateFileW(native.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
							FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
			if (!file_guard.valid())
			{
				out_error = std::system_category().message(static_cast<int>(GetLastError()));
				return QuarantineRead::error;
			}
			validate_regular_file_handle(file_guard.get(), "quarantine source", true);
			LARGE_INTEGER size{};
			if (!GetFileSizeEx(static_cast<HANDLE>(file_guard.get()), &size) || size.QuadPart < 0)
			{
				out_error = "unable to determine file size";
				return QuarantineRead::error;
			}
			if (static_cast<std::uint64_t>(size.QuadPart) > static_cast<std::uint64_t>(max_bytes))
			{
				return QuarantineRead::too_large;
			}
			out_bytes = read_handle_bytes_bounded(file_guard.get(), "quarantine source", max_bytes);
			return QuarantineRead::ok;
#elif defined(__unix__) || defined(__APPLE__) || defined(__EMSCRIPTEN__)
			int open_flags = O_RDONLY | O_NOFOLLOW;
#ifdef O_CLOEXEC
			open_flags |= O_CLOEXEC;
#endif
#ifdef O_NONBLOCK
			open_flags |= O_NONBLOCK;
#endif
			const FdGuard fd_guard(::open(native.c_str(), open_flags));
			if (!fd_guard.valid())
			{
				out_error = std::error_code(errno, std::generic_category()).message();
				return QuarantineRead::error;
			}
			struct stat file_stat{};
			if (::fstat(fd_guard.get(), &file_stat) != 0 || !S_ISREG(file_stat.st_mode))
			{
				out_error = "not a regular file";
				return QuarantineRead::error;
			}
			if (file_stat.st_size < 0 ||
				static_cast<std::uintmax_t>(file_stat.st_size) >
					static_cast<std::uintmax_t>(max_bytes))
			{
				return QuarantineRead::too_large;
			}
			out_bytes = read_fd_bounded(fd_guard.get(), "quarantine source", max_bytes);
			return QuarantineRead::ok;
#else
			std::error_code size_ec;
			const std::uintmax_t file_bytes = std::filesystem::file_size(native, size_ec);
			if (size_ec)
			{
				return QuarantineRead::too_large;
			}
			if (file_bytes > static_cast<std::uintmax_t>(max_bytes))
			{
				return QuarantineRead::too_large;
			}
			std::ifstream in(native, std::ios::binary);
			if (!in)
			{
				out_error = "unable to open file";
				return QuarantineRead::error;
			}
			out_bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
			if (in.bad() || out_bytes.size() > max_bytes)
			{
				out_error = "read error";
				return QuarantineRead::error;
			}
			return QuarantineRead::ok;
#endif
		}
		catch (const std::exception& err)
		{
			out_error = err.what();
			return QuarantineRead::error;
		}
	}
} // namespace

QuarantineResult quarantine_corrupt_file(const std::string& path, std::size_t max_copy_bytes)
{
	QuarantineResult result;
	const std::filesystem::path native = codec::normalize_path_for_symlink_check(
		labrador::path_from_utf8(codec::trim_trailing_separators(path)));
	std::error_code st_ec;
	const std::filesystem::file_status st = std::filesystem::symlink_status(native, st_ec);
	if (st_ec)
	{
		if (!is_not_found_error(st_ec))
		{
			result.error = "failed to inspect '" + path + "': " + st_ec.message();
		}
		return result;
	}
	if (st.type() == std::filesystem::file_type::not_found && !codec::is_symlink_entry(native))
	{
		return result;
	}
	if (codec::is_symlink_entry(native) || st.type() != std::filesystem::file_type::regular)
	{
		result.error = "'" + path + "' is not a regular file";
		return result;
	}

	const std::string dst_path = corrupt_path_for(path);
	const std::filesystem::path dst_native = codec::normalize_path_for_symlink_check(
		labrador::path_from_utf8(codec::trim_trailing_separators(dst_path)));
	std::error_code dst_ec;
	const std::filesystem::file_status dst_st = std::filesystem::symlink_status(dst_native, dst_ec);
	if (dst_ec && !is_not_found_error(dst_ec))
	{
		result.error = "failed to inspect quarantine path '" + dst_path + "': " + dst_ec.message();
		return result;
	}
	if (codec::is_symlink_entry(dst_native) ||
		(!dst_ec && dst_st.type() != std::filesystem::file_type::not_found &&
		 dst_st.type() != std::filesystem::file_type::regular))
	{
		result.error = "quarantine path '" + dst_path + "' is not a regular file";
		return result;
	}

	std::string bytes;
	std::string read_error;
	const QuarantineRead read_status =
		read_regular_nofollow_bounded(native, max_copy_bytes, bytes, read_error);
	std::error_code op_ec;
	if (read_status == QuarantineRead::error)
	{
		result.error = "failed to read '" + path + "': " + read_error;
		return result;
	}
	if (read_status == QuarantineRead::ok)
	{
		// Copy via an exclusive, no-follow temp file and an atomic rename over the quarantine
		// path: a symlink planted at '<path>.corrupt' after the checks above is replaced, never
		// followed, and readers never observe a half-written quarantine file.
		try
		{
			write_json_file_atomic_hardened(dst_path, bytes);
		}
		catch (const std::exception& err)
		{
			result.error =
				"failed to copy '" + path + "' to '" + dst_path + "': " + err.what();
			return result;
		}
	}
	else
	{
		// Avoid doubling disk usage when quarantining oversized or unsized corrupt files.
		std::filesystem::rename(native, dst_native, op_ec);
		if (op_ec)
		{
			result.error =
				"failed to move '" + path + "' to '" + dst_path + "': " + op_ec.message();
			return result;
		}
		// rename() moves whatever entry sat at the source path; if it was swapped for a
		// symlink or special file after the checks above, do not leave it masquerading as a
		// quarantined save.
		if (inspect_entry_nofollow(dst_native).kind != EntryKind::regular)
		{
			std::error_code rm_ec;
			std::filesystem::remove(dst_native, rm_ec);
			result.error = "'" + path + "' changed type during quarantine";
			return result;
		}
	}

	result.quarantined = true;
	result.path = dst_path;
	return result;
}
} // namespace manaclub::game::fs_hardening

namespace manaclub::game::codec
{
std::string trim_trailing_separators(std::string_view raw)
{
	return std::string(fs_hardening::trim_trailing_separators_view(raw));
}

std::filesystem::path normalize_path_for_symlink_check(const std::filesystem::path& path)
{
	return fs_hardening::normalize_for_symlink_check(path);
}

bool is_real_directory_nofollow(const std::filesystem::path& path) noexcept
{
	try
	{
		return fs_hardening::inspect_entry_nofollow(path).kind ==
			   fs_hardening::EntryKind::directory;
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
		const fs_hardening::EntryStatus status = fs_hardening::inspect_entry_nofollow(path);
		return status.kind == fs_hardening::EntryKind::link_or_reparse ||
			   status.kind == fs_hardening::EntryKind::error;
	}
	catch (...)
	{
		return true;
	}
}

std::optional<labrador::JsonDocument>
read_optional_json_file_bounded(const std::string& path, std::size_t max_bytes,
								std::size_t max_depth, bool reject_symlink, std::string* out_raw)
{
	const std::filesystem::path native = fs_hardening::normalize_for_symlink_check(
		labrador::path_from_utf8(trim_trailing_separators(path)));
	return fs_hardening::read_json_file_bounded_nofollow(native, path, max_bytes, max_depth, false,
														 reject_symlink, out_raw);
}

labrador::JsonDocument read_json_file_bounded(const std::string& path, std::size_t max_bytes,
											  std::size_t max_depth, bool reject_symlink,
											  std::string* out_raw)
{
	const std::filesystem::path native = fs_hardening::normalize_for_symlink_check(
		labrador::path_from_utf8(trim_trailing_separators(path)));
	std::optional<labrador::JsonDocument> doc = fs_hardening::read_json_file_bounded_nofollow(
		native, path, max_bytes, max_depth, true, reject_symlink, out_raw);
	return std::move(*doc);
}
} // namespace manaclub::game::codec
