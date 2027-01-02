#include "game/diagnostics_log.h"
#include "rules/compact_sort.h"

#include "engine/app/content_root.h"
#include "engine/core/diagnostic.h"
#include "engine/core/file_path.h"
#include "game/json_codec.h"
#include "game/platform_transfer.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <exception>
#include <filesystem>
#include <iomanip>
#include <limits>
#include <locale>
#include <mutex>
#include <new>
#include <sstream>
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
#else
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace manaclub::game
{
	namespace
	{
		constexpr std::size_t max_diagnostic_line_bytes = 4096u;
		constexpr std::size_t max_diagnostic_report_line_bytes =
			max_diagnostic_line_bytes * 2u + 128u;
		constexpr std::size_t redaction_lookahead_bytes = 512u;
		constexpr std::uint64_t max_log_file_bytes = 2u * 1024u * 1024u;
		constexpr std::string_view log_filename = "manaclub.log";
		constexpr std::string_view rotated_log_filename = "manaclub.log.1";
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
		constexpr const char* log_filename_cstr = "manaclub.log";
		constexpr const char* rotated_log_filename_cstr = "manaclub.log.1";
#endif

		struct RedactionRule
		{
			std::string prefix;
			std::string_view replacement;
		};

		enum class PathCheck
		{
			missing,
			regular_file,
			directory,
			unsafe_or_error
		};

		bool is_path_sep(char ch) noexcept
		{
			return ch == '/' || ch == '\\';
		}

		char ascii_lower(char ch) noexcept
		{
			if (ch >= 'A' && ch <= 'Z')
			{
				return static_cast<char>(ch - 'A' + 'a');
			}
			return ch;
		}

		bool is_ascii_alpha(char ch) noexcept
		{
			return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
		}

		bool is_ascii_alnum(char ch) noexcept
		{
			return is_ascii_alpha(ch) || (ch >= '0' && ch <= '9');
		}

		bool is_path_end_boundary(char ch) noexcept
		{
			const unsigned char u = static_cast<unsigned char>(ch);
			return u < 0x20u || u == 0x7Fu || is_path_sep(ch) || ch == ' ' ||
				ch == '"' || ch == '\'' || ch == '`' || ch == ')' || ch == ']' ||
				ch == '}' || ch == '>' || ch == ',' || ch == ';' || ch == ':';
		}

		bool is_unix_root_start_boundary(std::string_view text, std::size_t pos) noexcept
		{
			if (pos == 0u)
			{
				return true;
			}
			const char prev = text[pos - 1u];
			if (prev == '/')
			{
				constexpr std::string_view file_scheme = "file://";
				if (pos >= file_scheme.size())
				{
					std::size_t matched = 0u;
					while (matched < file_scheme.size() &&
						ascii_lower(text[pos - file_scheme.size() + matched]) ==
							file_scheme[matched])
					{
						++matched;
					}
					if (matched == file_scheme.size())
					{
						return true;
					}
				}
				return false;
			}
			return !is_ascii_alnum(prev) && prev != '.' && prev != '_' &&
				prev != '-' && prev != '\\';
		}

		bool consume_separator(std::string_view text, std::size_t& idx) noexcept
		{
			if (idx >= text.size())
			{
				return false;
			}
			if (text[idx] == '/')
			{
				++idx;
				return true;
			}
			if (text[idx] == '\\')
			{
				++idx;
				if (idx < text.size() && text[idx] == '\\')
				{
					++idx;
				}
				return true;
			}
			return false;
		}

		std::size_t match_dir_prefix_at(
			std::string_view text,
			std::size_t pos,
			std::string_view prefix) noexcept
		{
			if (prefix.empty() || pos >= text.size())
			{
				return 0u;
			}
			if (prefix[0] == '/')
			{
				if (!is_unix_root_start_boundary(text, pos))
				{
					return 0u;
				}
			}
			else if (pos > 0u && is_ascii_alnum(text[pos - 1u]))
			{
				return 0u;
			}

			std::size_t ti = pos;
			for (std::size_t pi = 0u; pi < prefix.size(); ++pi)
			{
				const char pch = prefix[pi];
				if (pch == '/')
				{
					if (!consume_separator(text, ti))
					{
						return 0u;
					}
				}
				else
				{
					if (ti >= text.size() || ascii_lower(text[ti]) != ascii_lower(pch))
					{
						return 0u;
					}
					++ti;
				}
			}
			if (ti < text.size() && !is_path_end_boundary(text[ti]))
			{
				return 0u;
			}
			return ti;
		}

		std::size_t match_windows_drive_users(
			std::string_view text,
			std::size_t pos) noexcept
		{
			if (text.size() - pos < 3u || !is_ascii_alpha(text[pos]) ||
				text[pos + 1u] != ':')
			{
				return 0u;
			}
			if (pos > 0u && is_ascii_alnum(text[pos - 1u]))
			{
				return 0u;
			}
			std::size_t idx = pos + 2u;
			if (!consume_separator(text, idx))
			{
				return 0u;
			}
			constexpr std::string_view users_seg = "users";
			if (text.size() - idx <= users_seg.size())
			{
				return 0u;
			}
			for (std::size_t k = 0u; k < users_seg.size(); ++k)
			{
				if (ascii_lower(text[idx + k]) != users_seg[k])
				{
					return 0u;
				}
			}
			idx += users_seg.size();
			if (!consume_separator(text, idx))
			{
				return 0u;
			}
			const std::size_t user_start = idx;
			while (idx < text.size() && !is_path_end_boundary(text[idx]))
			{
				++idx;
			}
			return (idx > user_start) ? idx : 0u;
		}

		std::size_t match_posix_home_dir(
			std::string_view text,
			std::size_t pos) noexcept
		{
			if (pos >= text.size() || text[pos] != '/' ||
				!is_unix_root_start_boundary(text, pos))
			{
				return 0u;
			}
			constexpr std::array<std::string_view, 2> roots = { "/users/", "/home/" };
			for (const std::string_view root : roots)
			{
				if (text.size() - pos <= root.size())
				{
					continue;
				}
				bool matched = true;
				for (std::size_t k = 0u; k < root.size(); ++k)
				{
					if (ascii_lower(text[pos + k]) != root[k])
					{
						matched = false;
						break;
					}
				}
				if (!matched)
				{
					continue;
				}
				std::size_t idx = pos + root.size();
				const std::size_t user_start = idx;
				while (idx < text.size() && !is_path_end_boundary(text[idx]))
				{
					++idx;
				}
				if (idx > user_start)
				{
					return idx;
				}
			}
			return 0u;
		}

		std::string normalize_prefix_for_redaction(std::string_view raw)
		{
			std::string out;
			out.reserve(raw.size());
			for (std::size_t i = 0u; i < raw.size(); ++i)
			{
				const char ch = raw[i];
				if (is_path_sep(ch))
				{
					if (out.empty() || out.back() != '/')
					{
						out.push_back('/');
					}
					continue;
				}
				out.push_back(ch);
			}
			while (!out.empty() && out.back() == '/')
			{
				out.pop_back();
			}
			if (out.size() < 4u || out.find('/') == std::string::npos)
			{
				return {};
			}
			return out;
		}

		std::string redact_sensitive_paths(
			std::string_view text,
			const std::vector<RedactionRule>& rules)
		{
			std::string out;
			out.reserve(text.size());
			std::size_t pos = 0u;
			while (pos < text.size())
			{
				bool replaced = false;
				for (const RedactionRule& rule : rules)
				{
					const std::size_t end = match_dir_prefix_at(text, pos, rule.prefix);
					if (end > pos)
					{
						out.append(rule.replacement);
						pos = end;
						replaced = true;
						break;
					}
				}
				if (replaced)
				{
					continue;
				}
				const std::size_t win_end = match_windows_drive_users(text, pos);
				if (win_end > pos)
				{
					out.append("<HOME>");
					pos = win_end;
					continue;
				}
				const std::size_t posix_end = match_posix_home_dir(text, pos);
				if (posix_end > pos)
				{
					out.append("<HOME>");
					pos = posix_end;
					continue;
				}
				out.push_back(text[pos]);
				++pos;
			}
			return out;
		}

		std::size_t utf8_safe_prefix_len(std::string_view text, std::size_t max_bytes) noexcept
		{
			if (text.size() <= max_bytes)
			{
				return text.size();
			}
			std::size_t len = max_bytes;
			std::size_t backed = 0u;
			while (len > 0u && backed < 3u &&
				(static_cast<unsigned char>(text[len]) & 0xC0u) == 0x80u)
			{
				--len;
				++backed;
			}
			return (len > 0u) ? len : max_bytes;
		}

		void append_hex_escape(
			std::string& out,
			std::string_view prefix,
			unsigned char value)
		{
			constexpr std::string_view hex_digits = "0123456789abcdef";
			out.append(prefix);
			out.push_back(hex_digits[(value >> 4u) & 0x0Fu]);
			out.push_back(hex_digits[value & 0x0Fu]);
		}

		std::string sanitize_line_text(
			std::string_view raw,
			const std::vector<RedactionRule>& rules,
			std::size_t max_bytes = max_diagnostic_line_bytes)
		{
			while (!raw.empty() && (raw.back() == '\n' || raw.back() == '\r'))
			{
				raw.remove_suffix(1u);
			}
			const std::size_t lookahead_cap = (max_bytes <=
				(std::numeric_limits<std::size_t>::max() - redaction_lookahead_bytes))
				? (max_bytes + redaction_lookahead_bytes)
				: max_bytes;
			bool truncated = raw.size() > lookahead_cap;
			const std::string_view bounded_raw =
				raw.substr(0u, utf8_safe_prefix_len(raw, lookahead_cap));

			const std::string redacted = redact_sensitive_paths(bounded_raw, rules);
			if (redacted.size() > max_bytes)
			{
				truncated = true;
			}
			const std::size_t copy_len = utf8_safe_prefix_len(redacted, max_bytes);

			std::string out;
			out.reserve(std::min<std::size_t>(copy_len + (truncated ? 3u : 0u), max_bytes));
			const std::size_t ellipsis_budget = (max_bytes >= 3u) ? (max_bytes - 3u) : 0u;
			std::size_t truncated_cut_len = 0u;
			std::string chunk;
			chunk.reserve(6u);
			for (std::size_t i = 0u; i < copy_len; ++i)
			{
				chunk.clear();
				const unsigned char byte = static_cast<unsigned char>(redacted[i]);
				if (byte == 0x00u)
				{
					chunk.push_back(' ');
				}
				else if (byte == '\r')
				{
					if ((i + 1u) < copy_len && redacted[i + 1u] == '\n')
					{
						continue;
					}
					chunk.append("\\r");
				}
				else if (byte == '\n')
				{
					chunk.append("\\n");
				}
				else if (byte == '\t')
				{
					chunk.append("\\t");
				}
				else if (byte < 0x20u || byte == 0x7Fu)
				{
					append_hex_escape(chunk, "\\x", byte);
				}
				else if (byte == 0xC2u && (i + 1u) < copy_len)
				{
					const unsigned char next =
						static_cast<unsigned char>(redacted[i + 1u]);
					if (next >= 0x80u && next <= 0x9Fu)
					{
						append_hex_escape(chunk, "\\u00", next);
						++i;
					}
					else
					{
						chunk.push_back(static_cast<char>(byte));
					}
				}
				else
				{
					chunk.push_back(static_cast<char>(byte));
				}

				if (chunk.size() > max_bytes || out.size() > (max_bytes - chunk.size()))
				{
					truncated = true;
					break;
				}
				out.append(chunk);
				if (out.size() <= ellipsis_budget)
				{
					truncated_cut_len = out.size();
				}
			}
			if (truncated)
			{
				if (max_bytes < 3u)
				{
					return std::string(max_bytes, '.');
				}
				if (out.size() > ellipsis_budget)
				{
					out.resize(utf8_safe_prefix_len(out, truncated_cut_len));
				}
				out.append("...");
			}
			return out;
		}

		std::string format_utc_timestamp()
		{
			const auto now = std::chrono::system_clock::now();
			const std::time_t now_time = std::chrono::system_clock::to_time_t(now);
			std::tm utc_tm{};
#if defined(_WIN32)
			if (gmtime_s(&utc_tm, &now_time) != 0)
			{
				return "0000-00-00T00:00:00Z";
			}
#else
			if (gmtime_r(&now_time, &utc_tm) == nullptr)
			{
				return "0000-00-00T00:00:00Z";
			}
#endif
			char buffer[32] = {};
			const std::size_t written = std::strftime(
				buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%SZ", &utc_tm);
			if (written == 0u)
			{
				return "0000-00-00T00:00:00Z";
			}
			return std::string(buffer, written);
		}

		std::string format_tagged_entry(
			std::string_view tag,
			std::string_view message,
			std::string_view pack_id,
			const std::vector<RedactionRule>& rules)
		{
			std::string entry;
			entry.reserve(message.size() + pack_id.size() + 48u);
			entry.push_back('[');
			entry.append(format_utc_timestamp());
			entry.append("] [");
			entry.append(tag);
			entry.push_back(']');
			if (!pack_id.empty())
			{
				entry.append(" [pack=");
				entry.append(sanitize_line_text(pack_id, rules));
				entry.push_back(']');
			}
			const std::string body = sanitize_line_text(message, rules);
			if (!body.empty())
			{
				entry.push_back(' ');
				entry.append(body);
			}
			return entry;
		}

		std::string path_to_utf8_safe(const std::filesystem::path& path)
		{
			try
			{
				return labrador::path_to_utf8(path);
			}
			catch (const std::exception&)
			{
				return path.string();
			}
		}

#if defined(_WIN32)
		std::string read_env_utf8(const wchar_t* name)
		{
			const DWORD needed = GetEnvironmentVariableW(name, nullptr, 0u);
			if (needed == 0u || needed > 32768u)
			{
				return {};
			}
			std::wstring buf(needed, L'\0');
			const DWORD written = GetEnvironmentVariableW(name, buf.data(), needed);
			if (written == 0u || written >= needed)
			{
				return {};
			}
			buf.resize(written);
			return path_to_utf8_safe(std::filesystem::path(buf));
		}
#endif

		void add_redaction_rule(
			std::vector<RedactionRule>& rules,
			std::string_view raw_dir,
			std::string_view replacement)
		{
			std::string normalized = normalize_prefix_for_redaction(raw_dir);
			if (normalized.empty())
			{
				return;
			}
			for (const RedactionRule& existing : rules)
			{
				if (existing.prefix.size() == normalized.size())
				{
					bool equal = true;
					for (std::size_t i = 0u; i < existing.prefix.size(); ++i)
					{
						if (ascii_lower(existing.prefix[i]) != ascii_lower(normalized[i]))
						{
							equal = false;
							break;
						}
					}
					if (equal)
					{
						return;
					}
				}
			}
			rules.push_back(RedactionRule{ std::move(normalized), replacement });
		}

		std::vector<RedactionRule> build_redaction_rules()
		{
			std::vector<RedactionRule> rules;
			rules.reserve(3u);
			try
			{
				const std::string save_dir_utf8 = labrador::user_save_directory("ManaClub");
				add_redaction_rule(rules, save_dir_utf8, "<USER_SAVE>");
			}
			catch (...)
			{
			}
			try
			{
#if defined(_WIN32)
				const std::string user_profile = read_env_utf8(L"USERPROFILE");
				add_redaction_rule(rules, user_profile, "<HOME>");
				const std::string home_drive = read_env_utf8(L"HOMEDRIVE");
				const std::string home_path = read_env_utf8(L"HOMEPATH");
				if (!home_drive.empty() && !home_path.empty())
				{
					add_redaction_rule(rules, home_drive + home_path, "<HOME>");
				}
#else
				if (const char* home_env = std::getenv("HOME"); home_env != nullptr)
				{
					add_redaction_rule(rules, home_env, "<HOME>");
				}
#endif
			}
			catch (...)
			{
			}
			rules::compact_stable_sort(
				rules.begin(),
				rules.end(),
				[](const RedactionRule& a, const RedactionRule& b) noexcept
				{
					return a.prefix.size() > b.prefix.size();
				});
			return rules;
		}

		PathCheck inspect_path_no_follow(const std::filesystem::path& raw_path) noexcept
		{
			if (raw_path.empty())
			{
				return PathCheck::unsafe_or_error;
			}
			std::filesystem::path path;
			try
			{
				path = codec::normalize_path_for_symlink_check(raw_path);
			}
			catch (...)
			{
				return PathCheck::unsafe_or_error;
			}
#if defined(_WIN32)
			const DWORD attrs = GetFileAttributesW(path.c_str());
			if (attrs == INVALID_FILE_ATTRIBUTES)
			{
				const DWORD err = GetLastError();
				if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND)
				{
					return PathCheck::missing;
				}
				return PathCheck::unsafe_or_error;
			}
			if ((attrs & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE)) != 0u)
			{
				return PathCheck::unsafe_or_error;
			}
			if ((attrs & FILE_ATTRIBUTE_DIRECTORY) != 0u)
			{
				return PathCheck::directory;
			}
			return PathCheck::regular_file;
#else
			struct stat st{};
			if (::lstat(path.c_str(), &st) != 0)
			{
				if (errno == ENOENT)
				{
					return PathCheck::missing;
				}
				return PathCheck::unsafe_or_error;
			}
			if (S_ISLNK(st.st_mode))
			{
				return PathCheck::unsafe_or_error;
			}
			if (S_ISDIR(st.st_mode))
			{
				return PathCheck::directory;
			}
			if (S_ISREG(st.st_mode))
			{
				return PathCheck::regular_file;
			}
			return PathCheck::unsafe_or_error;
#endif
		}

		bool ensure_safe_directory(const std::filesystem::path& raw_log_dir) noexcept
		{
			std::filesystem::path log_dir;
			try
			{
				log_dir = codec::normalize_path_for_symlink_check(raw_log_dir);
			}
			catch (...)
			{
				return false;
			}
			const PathCheck pre_check = inspect_path_no_follow(log_dir);
			if (pre_check == PathCheck::missing)
			{
				std::error_code ec;
				std::filesystem::create_directories(log_dir, ec);
				if (ec)
				{
					return false;
				}
			}
			else if (pre_check != PathCheck::directory)
			{
				return false;
			}
			return inspect_path_no_follow(log_dir) == PathCheck::directory;
		}

#if defined(_WIN32)
		bool verify_regular_handle_win32(HANDLE handle, std::uint64_t& out_size) noexcept
		{
			if (handle == INVALID_HANDLE_VALUE)
			{
				return false;
			}
			if (GetFileType(handle) != FILE_TYPE_DISK)
			{
				return false;
			}
			BY_HANDLE_FILE_INFORMATION info{};
			if (!GetFileInformationByHandle(handle, &info))
			{
				return false;
			}
			if ((info.dwFileAttributes &
					(FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) != 0u)
			{
				return false;
			}
			if (info.nNumberOfLinks > 1u)
			{
				return false;
			}
			LARGE_INTEGER file_size{};
			if (!GetFileSizeEx(handle, &file_size) || file_size.QuadPart < 0)
			{
				return false;
			}
			out_size = static_cast<std::uint64_t>(file_size.QuadPart);
			return true;
		}

		HANDLE open_new_log_handle_win32(
			const std::filesystem::path& current_path,
			DWORD& out_error) noexcept
		{
			out_error = ERROR_SUCCESS;
			HANDLE handle = CreateFileW(
				current_path.c_str(),
				GENERIC_WRITE,
				FILE_SHARE_READ,
				nullptr,
				CREATE_NEW,
				FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT,
				nullptr);
			if (handle == INVALID_HANDLE_VALUE)
			{
				out_error = GetLastError();
				return INVALID_HANDLE_VALUE;
			}
			std::uint64_t file_bytes = 0u;
			if (!verify_regular_handle_win32(handle, file_bytes))
			{
				CloseHandle(handle);
				out_error = ERROR_ACCESS_DENIED;
				return INVALID_HANDLE_VALUE;
			}
			return handle;
		}

		bool rotate_files_win32(
			const std::filesystem::path& current_path,
			const std::filesystem::path& backup_path) noexcept
		{
			if (inspect_path_no_follow(current_path) != PathCheck::regular_file)
			{
				return false;
			}
			const PathCheck backup_check = inspect_path_no_follow(backup_path);
			if (backup_check != PathCheck::missing &&
				backup_check != PathCheck::regular_file)
			{
				return false;
			}
			return MoveFileExW(
				current_path.c_str(),
				backup_path.c_str(),
				MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
		}
#else
		void clear_nonblock_fd(int fd) noexcept
		{
#ifdef O_NONBLOCK
			const int flags = ::fcntl(fd, F_GETFL);
			if (flags >= 0 && (flags & O_NONBLOCK) != 0)
			{
				static_cast<void>(::fcntl(fd, F_SETFL, flags & ~O_NONBLOCK));
			}
#else
			static_cast<void>(fd);
#endif
		}

		bool verify_regular_fd_posix(int fd, std::uint64_t& out_size) noexcept
		{
			if (fd < 0)
			{
				return false;
			}
			struct stat st{};
			if (::fstat(fd, &st) != 0)
			{
				return false;
			}
			if (!S_ISREG(st.st_mode) ||
				static_cast<std::uint64_t>(st.st_nlink) > 1u ||
				st.st_size < 0)
			{
				return false;
			}
			out_size = static_cast<std::uint64_t>(st.st_size);
			return true;
		}

		bool write_all_fd(int fd, const char* data, std::size_t len) noexcept
		{
			std::size_t offset = 0u;
			while (offset < len)
			{
				const ssize_t written = ::write(fd, data + offset, len - offset);
				if (written < 0)
				{
					if (errno == EINTR)
					{
						continue;
					}
					return false;
				}
				if (written == 0)
				{
					return false;
				}
				offset += static_cast<std::size_t>(written);
			}
			return true;
		}

#if !defined(__EMSCRIPTEN__)
		PathCheck inspect_entry_at_no_follow(int dir_fd, const char* name) noexcept
		{
			struct stat st{};
			if (::fstatat(dir_fd, name, &st, AT_SYMLINK_NOFOLLOW) != 0)
			{
				return (errno == ENOENT) ? PathCheck::missing : PathCheck::unsafe_or_error;
			}
			if (S_ISLNK(st.st_mode))
			{
				return PathCheck::unsafe_or_error;
			}
			if (S_ISDIR(st.st_mode))
			{
				return PathCheck::directory;
			}
			if (S_ISREG(st.st_mode))
			{
				return PathCheck::regular_file;
			}
			return PathCheck::unsafe_or_error;
		}

		int open_new_log_fd_at(int dir_fd, const char* name, int& out_errno) noexcept
		{
			out_errno = 0;
			const int fd = ::openat(
				dir_fd,
				name,
				O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC,
				S_IRUSR | S_IWUSR);
			if (fd < 0)
			{
				out_errno = errno;
				return -1;
			}
			std::uint64_t file_bytes = 0u;
			if (!verify_regular_fd_posix(fd, file_bytes))
			{
				::close(fd);
				out_errno = EPERM;
				return -1;
			}
			return fd;
		}
#else
		int open_new_log_fd_path(
			const std::filesystem::path& current_path,
			int& out_errno) noexcept
		{
			out_errno = 0;
			const int fd = ::open(
				current_path.c_str(),
				O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC,
				S_IRUSR | S_IWUSR);
			if (fd < 0)
			{
				out_errno = errno;
				return -1;
			}
			std::uint64_t file_bytes = 0u;
			if (!verify_regular_fd_posix(fd, file_bytes))
			{
				::close(fd);
				out_errno = EPERM;
				return -1;
			}
			return fd;
		}
#endif
#endif

		struct DiagnosticsLogger
		{
			std::mutex mutex;
			std::array<std::string, diagnostics_ring_capacity> ring{};
			std::size_t ring_write_index = 0u;
			std::size_t ring_count = 0u;
#if defined(_WIN32)
			HANDLE log_handle = INVALID_HANDLE_VALUE;
#else
#if !defined(__EMSCRIPTEN__)
			int dir_fd = -1;
#endif
			int log_fd = -1;
#endif
			std::uint64_t log_bytes_written = 0u;
			std::filesystem::path log_dir;
			std::filesystem::path current_log_path;
			std::filesystem::path backup_log_path;
			std::string log_path;
			std::string active_pack_id;
			std::vector<RedactionRule> redaction_rules;
			bool redaction_initialized = false;

			bool is_file_open_locked() const noexcept
			{
#if defined(_WIN32)
				return this->log_handle != INVALID_HANDLE_VALUE;
#else
				return this->log_fd >= 0;
#endif
			}

			void flush_file_locked() noexcept
			{
#if defined(_WIN32)
				if (this->log_handle != INVALID_HANDLE_VALUE)
				{
					static_cast<void>(FlushFileBuffers(this->log_handle));
				}
#else
				if (this->log_fd >= 0)
				{
					static_cast<void>(::fsync(this->log_fd));
				}
#endif
			}

			void close_file_only_locked() noexcept
			{
				this->flush_file_locked();
#if defined(_WIN32)
				if (this->log_handle != INVALID_HANDLE_VALUE)
				{
					static_cast<void>(CloseHandle(this->log_handle));
					this->log_handle = INVALID_HANDLE_VALUE;
				}
#else
				if (this->log_fd >= 0)
				{
					::close(this->log_fd);
					this->log_fd = -1;
				}
#endif
				this->log_bytes_written = 0u;
			}

			void close_log_file_locked() noexcept
			{
				this->close_file_only_locked();
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
				if (this->dir_fd >= 0)
				{
					::close(this->dir_fd);
					this->dir_fd = -1;
				}
#endif
			}

			void clear_paths_locked() noexcept
			{
				this->log_dir.clear();
				this->current_log_path.clear();
				this->backup_log_path.clear();
				this->log_path.clear();
			}

			void ensure_redaction_rules_locked() noexcept
			{
				if (this->redaction_initialized)
				{
					return;
				}
				this->refresh_redaction_rules_locked();
			}

			void refresh_redaction_rules_locked() noexcept
			{
				try
				{
					this->redaction_rules = build_redaction_rules();
					this->redaction_initialized = true;
				}
				catch (...)
				{
					this->redaction_rules.clear();
					this->redaction_initialized = true;
				}
			}

			void clear_ring_locked() noexcept
			{
				for (std::string& slot : this->ring)
				{
					slot.clear();
				}
				this->ring_write_index = 0u;
				this->ring_count = 0u;
			}

			void push_ring_locked(std::string entry) noexcept
			{
				this->ring[this->ring_write_index] = std::move(entry);
				this->ring_write_index =
					(this->ring_write_index + 1u) % diagnostics_ring_capacity;
				if (this->ring_count < diagnostics_ring_capacity)
				{
					++this->ring_count;
				}
			}

			bool write_raw_locked(const char* data, std::size_t len) noexcept
			{
#if defined(_WIN32)
				if (this->log_handle == INVALID_HANDLE_VALUE)
				{
					return false;
				}
				std::size_t offset = 0u;
				while (offset < len)
				{
					const std::size_t remaining = len - offset;
					const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(
						remaining,
						static_cast<std::size_t>(std::numeric_limits<DWORD>::max())));
					DWORD written = 0u;
					if (!WriteFile(
							this->log_handle, data + offset, chunk, &written, nullptr) ||
						written == 0u)
					{
						return false;
					}
					offset += static_cast<std::size_t>(written);
				}
				return true;
#else
				if (this->log_fd < 0)
				{
					return false;
				}
				return write_all_fd(this->log_fd, data, len);
#endif
			}

			bool rotate_runtime_log_locked() noexcept
			{
				try
				{
					this->close_file_only_locked();
#if defined(_WIN32)
					if (inspect_path_no_follow(this->log_dir) != PathCheck::directory ||
						!rotate_files_win32(this->current_log_path, this->backup_log_path))
					{
						this->clear_paths_locked();
						return false;
					}
					DWORD open_err = ERROR_SUCCESS;
					HANDLE fresh = open_new_log_handle_win32(
						this->current_log_path, open_err);
					if (fresh == INVALID_HANDLE_VALUE)
					{
						this->clear_paths_locked();
						return false;
					}
					this->log_handle = fresh;
					this->log_bytes_written = 0u;
#elif !defined(__EMSCRIPTEN__)
					if (this->dir_fd < 0 ||
						inspect_entry_at_no_follow(this->dir_fd, log_filename_cstr) !=
							PathCheck::regular_file)
					{
						this->close_log_file_locked();
						this->clear_paths_locked();
						return false;
					}
					const PathCheck backup_check = inspect_entry_at_no_follow(
						this->dir_fd, rotated_log_filename_cstr);
					if (backup_check != PathCheck::missing &&
						backup_check != PathCheck::regular_file)
					{
						this->close_log_file_locked();
						this->clear_paths_locked();
						return false;
					}
					if (::renameat(
							this->dir_fd,
							log_filename_cstr,
							this->dir_fd,
							rotated_log_filename_cstr) != 0)
					{
						this->close_log_file_locked();
						this->clear_paths_locked();
						return false;
					}
					int open_err = 0;
					const int fresh = open_new_log_fd_at(
						this->dir_fd, log_filename_cstr, open_err);
					if (fresh < 0)
					{
						this->close_log_file_locked();
						this->clear_paths_locked();
						return false;
					}
					this->log_fd = fresh;
					this->log_bytes_written = 0u;
#else
					if (inspect_path_no_follow(this->log_dir) != PathCheck::directory ||
						inspect_path_no_follow(this->current_log_path) !=
							PathCheck::regular_file)
					{
						this->clear_paths_locked();
						return false;
					}
					const PathCheck backup_check =
						inspect_path_no_follow(this->backup_log_path);
					if (backup_check != PathCheck::missing &&
						backup_check != PathCheck::regular_file)
					{
						this->clear_paths_locked();
						return false;
					}
					if (::rename(
							this->current_log_path.c_str(),
							this->backup_log_path.c_str()) != 0)
					{
						this->clear_paths_locked();
						return false;
					}
					int open_err = 0;
					const int fresh = open_new_log_fd_path(
						this->current_log_path, open_err);
					if (fresh < 0)
					{
						this->clear_paths_locked();
						return false;
					}
					this->log_fd = fresh;
					this->log_bytes_written = 0u;
#endif
					const std::string marker = format_tagged_entry(
						"INFO",
						"ManaClub diagnostics log rotated",
						{},
						this->redaction_rules);
					const std::uint64_t marker_bytes =
						static_cast<std::uint64_t>(marker.size()) + 1u;
					if (marker_bytes <= max_log_file_bytes &&
						this->write_raw_locked(marker.data(), marker.size()) &&
						this->write_raw_locked("\n", 1u))
					{
						this->log_bytes_written = marker_bytes;
					}
					return true;
				}
				catch (...)
				{
					this->close_log_file_locked();
					this->clear_paths_locked();
					return false;
				}
			}

			void write_file_locked(std::string_view entry) noexcept
			{
				if (!this->is_file_open_locked())
				{
					return;
				}
				try
				{
					const std::uint64_t record_bytes =
						static_cast<std::uint64_t>(entry.size()) + 1u;
					if (record_bytes > max_log_file_bytes)
					{
						return;
					}
					if (this->log_bytes_written > 0u &&
						this->log_bytes_written > (max_log_file_bytes - record_bytes))
					{
						if (!this->rotate_runtime_log_locked())
						{
							return;
						}
						if (this->log_bytes_written > (max_log_file_bytes - record_bytes))
						{
							return;
						}
					}
					if (!this->write_raw_locked(entry.data(), entry.size()) ||
						!this->write_raw_locked("\n", 1u))
					{
						this->close_log_file_locked();
						this->clear_paths_locked();
						return;
					}
					this->log_bytes_written += record_bytes;
				}
				catch (...)
				{
					// File sink failures must never escape into engine callbacks.
					this->close_log_file_locked();
					this->clear_paths_locked();
				}
			}

			void record_entry_with_tag(
				std::string_view tag,
				std::string_view message,
				bool include_pack,
				std::string_view pack_override) noexcept
			{
				try
				{
					std::lock_guard<std::mutex> lock(this->mutex);
					this->ensure_redaction_rules_locked();
					std::string pack_label;
					if (include_pack)
					{
						if (!pack_override.empty())
						{
							pack_label.assign(pack_override);
						}
						else if (!this->active_pack_id.empty())
						{
							pack_label = this->active_pack_id;
						}
						else
						{
							pack_label = "<unknown>";
						}
					}
					std::string entry = format_tagged_entry(
						tag, message, pack_label, this->redaction_rules);
					this->write_file_locked(entry);
					this->push_ring_locked(std::move(entry));
				}
				catch (...)
				{
					// Strictly noexcept; drop line on allocation or I/O failure.
				}
			}

			void open_log_file_locked(const std::filesystem::path& raw_target_dir) noexcept
			{
				try
				{
					const std::filesystem::path target_dir =
						codec::normalize_path_for_symlink_check(raw_target_dir);
					if (!ensure_safe_directory(target_dir))
					{
						return;
					}
					const std::filesystem::path current_path =
						target_dir / std::filesystem::path(log_filename);
					const std::filesystem::path backup_path =
						target_dir / std::filesystem::path(rotated_log_filename);

#if defined(_WIN32)
					DWORD open_err = ERROR_SUCCESS;
					HANDLE handle = open_new_log_handle_win32(current_path, open_err);
					if (handle == INVALID_HANDLE_VALUE)
					{
						if (open_err != ERROR_FILE_EXISTS)
						{
							return;
						}
						HANDLE existing = CreateFileW(
							current_path.c_str(),
							GENERIC_WRITE,
							FILE_SHARE_READ,
							nullptr,
							OPEN_EXISTING,
							FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT,
							nullptr);
						std::uint64_t cur_size = 0u;
						if (!verify_regular_handle_win32(existing, cur_size))
						{
							if (existing != INVALID_HANDLE_VALUE)
							{
								CloseHandle(existing);
							}
							return;
						}
						if (cur_size == 0u)
						{
							handle = existing;
						}
						else
						{
							CloseHandle(existing);
							if (!rotate_files_win32(current_path, backup_path))
							{
								return;
							}
							handle = open_new_log_handle_win32(current_path, open_err);
							if (handle == INVALID_HANDLE_VALUE)
							{
								return;
							}
						}
					}
					this->log_handle = handle;
					this->log_bytes_written = 0u;
#elif !defined(__EMSCRIPTEN__)
					const int opened_dir_fd = ::open(
						target_dir.c_str(),
						O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
					if (opened_dir_fd < 0)
					{
						return;
					}
					int open_err = 0;
					int fd = open_new_log_fd_at(
						opened_dir_fd, log_filename_cstr, open_err);
					if (fd < 0)
					{
						if (open_err != EEXIST)
						{
							::close(opened_dir_fd);
							return;
						}
						int existing_open_flags = O_WRONLY | O_NOFOLLOW | O_CLOEXEC;
#ifdef O_NONBLOCK
						existing_open_flags |= O_NONBLOCK;
#endif
						const int existing_fd = ::openat(
							opened_dir_fd,
							log_filename_cstr,
							existing_open_flags);
						std::uint64_t cur_size = 0u;
						if (!verify_regular_fd_posix(existing_fd, cur_size))
						{
							if (existing_fd >= 0)
							{
								::close(existing_fd);
							}
							::close(opened_dir_fd);
							return;
						}
						if (cur_size == 0u)
						{
							clear_nonblock_fd(existing_fd);
							fd = existing_fd;
						}
						else
						{
							::close(existing_fd);
							if (inspect_entry_at_no_follow(
									opened_dir_fd, log_filename_cstr) !=
								PathCheck::regular_file)
							{
								::close(opened_dir_fd);
								return;
							}
							const PathCheck backup_check = inspect_entry_at_no_follow(
								opened_dir_fd, rotated_log_filename_cstr);
							if (backup_check != PathCheck::missing &&
								backup_check != PathCheck::regular_file)
							{
								::close(opened_dir_fd);
								return;
							}
							if (::renameat(
									opened_dir_fd,
									log_filename_cstr,
									opened_dir_fd,
									rotated_log_filename_cstr) != 0)
							{
								::close(opened_dir_fd);
								return;
							}
							fd = open_new_log_fd_at(
								opened_dir_fd, log_filename_cstr, open_err);
							if (fd < 0)
							{
								::close(opened_dir_fd);
								return;
							}
						}
					}
					this->dir_fd = opened_dir_fd;
					this->log_fd = fd;
					this->log_bytes_written = 0u;
#else
					int open_err = 0;
					int fd = open_new_log_fd_path(current_path, open_err);
					if (fd < 0)
					{
						if (open_err != EEXIST)
						{
							return;
						}
						int existing_open_flags = O_WRONLY | O_NOFOLLOW | O_CLOEXEC;
#ifdef O_NONBLOCK
						existing_open_flags |= O_NONBLOCK;
#endif
						const int existing_fd = ::open(
							current_path.c_str(),
							existing_open_flags);
						std::uint64_t cur_size = 0u;
						if (!verify_regular_fd_posix(existing_fd, cur_size))
						{
							if (existing_fd >= 0)
							{
								::close(existing_fd);
							}
							return;
						}
						if (cur_size == 0u)
						{
							clear_nonblock_fd(existing_fd);
							fd = existing_fd;
						}
						else
						{
							::close(existing_fd);
							if (inspect_path_no_follow(current_path) !=
								PathCheck::regular_file)
							{
								return;
							}
							const PathCheck backup_check =
								inspect_path_no_follow(backup_path);
							if (backup_check != PathCheck::missing &&
								backup_check != PathCheck::regular_file)
							{
								return;
							}
							if (::rename(current_path.c_str(), backup_path.c_str()) != 0)
							{
								return;
							}
							fd = open_new_log_fd_path(current_path, open_err);
							if (fd < 0)
							{
								return;
							}
						}
					}
					this->log_fd = fd;
					this->log_bytes_written = 0u;
#endif
					this->log_dir = target_dir;
					this->current_log_path = current_path;
					this->backup_log_path = backup_path;
					this->log_path = path_to_utf8_safe(current_path);
					const std::string header = format_tagged_entry(
						"INFO",
						"ManaClub diagnostics log started",
						{},
						this->redaction_rules);
					this->write_file_locked(header);
				}
				catch (...)
				{
					this->close_log_file_locked();
					this->clear_paths_locked();
				}
			}
		};

		// Immortal placement-new logger: never destroyed before process exit so
		// the callback context passed to labrador::set_diagnostic_callback() can
		// never dangle (including browser frame callbacks that outlive main()),
		// while avoiding heap allocations reported by leak sanitizers.
		DiagnosticsLogger& global_logger() noexcept
		{
			alignas(DiagnosticsLogger) static unsigned char storage[sizeof(DiagnosticsLogger)];
			static DiagnosticsLogger* const instance =
				::new (static_cast<void*>(storage)) DiagnosticsLogger();
			return *instance;
		}

		std::vector<RedactionRule> current_redaction_rules()
		{
			DiagnosticsLogger& logger = global_logger();
			std::lock_guard<std::mutex> lock(logger.mutex);
			logger.ensure_redaction_rules_locked();
			return logger.redaction_rules;
		}

		void diagnostic_callback_trampoline(
			std::string_view message,
			void* context) noexcept
		{
			if (context == nullptr)
			{
				return;
			}
			auto* logger = static_cast<DiagnosticsLogger*>(context);
			logger->record_entry_with_tag("DIAG", message, false, {});
		}
	}

	void init_diagnostics_log(std::string log_dir_override) noexcept
	{
		DiagnosticsLogger& logger = global_logger();
		try
		{
			std::filesystem::path target_dir;
			if (!log_dir_override.empty())
			{
				target_dir = codec::normalize_path_for_symlink_check(
					labrador::path_from_utf8(
						codec::trim_trailing_separators(log_dir_override)));
			}
			else
			{
				const std::string save_dir_utf8 = labrador::user_save_directory("ManaClub");
				target_dir = codec::normalize_path_for_symlink_check(
					labrador::path_from_utf8(save_dir_utf8) / "logs");
			}

			{
				std::lock_guard<std::mutex> lock(logger.mutex);
				logger.close_log_file_locked();
				logger.clear_paths_locked();
				logger.clear_ring_locked();
				logger.refresh_redaction_rules_locked();
				logger.open_log_file_locked(target_dir);
			}
		}
		catch (...)
		{
			std::lock_guard<std::mutex> lock(logger.mutex);
			logger.close_log_file_locked();
			logger.clear_paths_locked();
			logger.clear_ring_locked();
			logger.refresh_redaction_rules_locked();
		}

		labrador::set_diagnostic_callback(&diagnostic_callback_trampoline, &logger);
	}

	void shutdown_diagnostics_log() noexcept
	{
		DiagnosticsLogger& logger = global_logger();
#if !defined(__EMSCRIPTEN__)
		labrador::set_diagnostic_callback(nullptr, nullptr);
#endif
		try
		{
			std::lock_guard<std::mutex> lock(logger.mutex);
#if defined(__EMSCRIPTEN__)
			logger.flush_file_locked();
#else
			logger.close_log_file_locked();
			logger.clear_paths_locked();
			logger.active_pack_id.clear();
			logger.redaction_rules.clear();
			logger.redaction_initialized = false;
			logger.clear_ring_locked();
#endif
		}
		catch (...)
		{
		}
	}

	void set_diagnostics_active_pack(std::string_view pack_id) noexcept
	{
		try
		{
			DiagnosticsLogger& logger = global_logger();
			std::lock_guard<std::mutex> lock(logger.mutex);
			logger.ensure_redaction_rules_locked();
			logger.active_pack_id = sanitize_line_text(pack_id, logger.redaction_rules);
		}
		catch (...)
		{
		}
	}

	std::string diagnostics_active_pack()
	{
		DiagnosticsLogger& logger = global_logger();
		std::lock_guard<std::mutex> lock(logger.mutex);
		return logger.active_pack_id;
	}

	void record_diagnostics_line(std::string_view line) noexcept
	{
		global_logger().record_entry_with_tag("INFO", line, false, {});
	}

	void record_fatal_error(
		std::string_view error,
		std::string_view pack_id) noexcept
	{
		global_logger().record_entry_with_tag("FATAL", error, true, pack_id);
	}

	std::vector<std::string> recent_diagnostics_lines()
	{
		DiagnosticsLogger& logger = global_logger();
		std::lock_guard<std::mutex> lock(logger.mutex);
		std::vector<std::string> result;
		result.reserve(logger.ring_count);
		const std::size_t start = (logger.ring_count < diagnostics_ring_capacity)
			? 0u
			: logger.ring_write_index;
		for (std::size_t i = 0u; i < logger.ring_count; ++i)
		{
			const std::size_t idx = (start + i) % diagnostics_ring_capacity;
			result.push_back(logger.ring[idx]);
		}
		return result;
	}

	std::string diagnostics_log_path()
	{
		DiagnosticsLogger& logger = global_logger();
		std::lock_guard<std::mutex> lock(logger.mutex);
		return logger.log_path;
	}

	std::string format_diagnostics_report(const DiagnosticsSnapshot& snapshot)
	{
		const std::vector<RedactionRule> rules = current_redaction_rules();
		const std::string platform = snapshot.platform_label.empty()
			? "unknown"
			: sanitize_line_text(snapshot.platform_label, rules);
		const std::string pack_id = snapshot.active_pack_id.empty()
			? "<none>"
			: sanitize_line_text(snapshot.active_pack_id, rules);

		std::ostringstream out;
		out.imbue(std::locale::classic());
		out << "ManaClub Diagnostics Report\n";
		out << "Platform: " << (platform.empty() ? "unknown" : platform) << '\n';
		out << "Active Pack: " << (pack_id.empty() ? "<none>" : pack_id) << '\n';
		out << "Save Schema Version: v" << snapshot.save_schema_version << '\n';
		out << "Resume Schema Version: v" << snapshot.resume_schema_version << '\n';
		out << "Display: ";
		if (snapshot.display_width > 0 && snapshot.display_height > 0)
		{
			out << snapshot.display_width << 'x' << snapshot.display_height;
		}
		else
		{
			out << "unknown";
		}
		out << " (scale=";
		if (snapshot.content_scale > 0.0f)
		{
			out << std::fixed << std::setprecision(2) << snapshot.content_scale;
		}
		else
		{
			out << "unknown";
		}
		out << ", refresh=";
		if (snapshot.refresh_hz > 0)
		{
			out << snapshot.refresh_hz << " Hz";
		}
		else
		{
			out << "unknown";
		}
		out << ")\n";
		out << std::fixed << std::setprecision(2)
			<< "Frame Timings (ms): frame=" << snapshot.frame_time_ms
			<< " update=" << snapshot.update_time_ms
			<< " draw=" << snapshot.draw_time_ms << '\n';
		out << "Recent Log Lines (" << snapshot.lines.size() << "):\n";
		const std::string header = out.str();
		if (header.size() >= max_transfer_diagnostics_bytes)
		{
			return header.substr(
				0u, utf8_safe_prefix_len(header, max_transfer_diagnostics_bytes));
		}
		const std::size_t remaining = max_transfer_diagnostics_bytes - header.size();
		if (snapshot.lines.empty())
		{
			constexpr std::string_view none_line = "(none)\n";
			std::string report = header;
			if (none_line.size() <= remaining)
			{
				report.append(none_line);
			}
			return report;
		}

		std::vector<std::string> kept_reversed;
		std::size_t kept_bytes = 0u;
		std::size_t idx = snapshot.lines.size();
		while (idx > 0u)
		{
			--idx;
			std::string sanitized = sanitize_line_text(
				snapshot.lines[idx], rules, max_diagnostic_report_line_bytes);
			sanitized.push_back('\n');
			if (sanitized.size() > (remaining - kept_bytes))
			{
				break;
			}
			kept_bytes += sanitized.size();
			kept_reversed.push_back(std::move(sanitized));
		}

		const auto make_truncation_notice = [](std::size_t dropped_count) -> std::string
		{
			return "[...truncated " + std::to_string(dropped_count) +
				" older log line(s) to fit 2 MB export limit...]\n";
		};

		std::size_t dropped = snapshot.lines.size() - kept_reversed.size();
		std::string notice;
		if (dropped > 0u)
		{
			notice = make_truncation_notice(dropped);
			while (!kept_reversed.empty() &&
				(notice.size() > remaining || kept_bytes > (remaining - notice.size())))
			{
				kept_bytes -= kept_reversed.back().size();
				kept_reversed.pop_back();
				++dropped;
				notice = make_truncation_notice(dropped);
			}
			if (notice.size() > remaining)
			{
				notice.clear();
			}
		}

		std::string report;
		report.reserve(header.size() + notice.size() + kept_bytes);
		report.append(header);
		report.append(notice);
		for (auto it = kept_reversed.rbegin(); it != kept_reversed.rend(); ++it)
		{
			report.append(*it);
		}
		return report;
	}
}
