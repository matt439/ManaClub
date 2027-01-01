#include "game/diagnostics_log.h"

#include "engine/app/content_root.h"
#include "engine/core/diagnostic.h"
#include "engine/core/file_path.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <locale>
#include <mutex>
#include <new>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace manaclub::game
{
	namespace
	{
		constexpr std::size_t max_diagnostic_line_bytes = 4096u;
		constexpr std::string_view log_filename = "manaclub.log";
		constexpr std::string_view rotated_log_filename = "manaclub.log.1";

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

		std::string normalize_line_text(std::string_view raw)
		{
			while (!raw.empty() && (raw.back() == '\n' || raw.back() == '\r'))
			{
				raw.remove_suffix(1u);
			}
			std::string out;
			const bool truncated = raw.size() > max_diagnostic_line_bytes;
			const std::size_t copy_len = truncated ? max_diagnostic_line_bytes : raw.size();
			out.reserve(copy_len + (truncated ? 3u : 0u));
			for (std::size_t i = 0u; i < copy_len; ++i)
			{
				const char ch = raw[i];
				if (ch == '\r')
				{
					continue;
				}
				out.push_back(ch == '\0' ? ' ' : ch);
			}
			if (truncated)
			{
				out.append("...");
			}
			return out;
		}

		std::string format_tagged_entry(
			std::string_view tag,
			std::string_view message,
			std::string_view pack_id = {})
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
				entry.append(normalize_line_text(pack_id));
				entry.push_back(']');
			}
			const std::string body = normalize_line_text(message);
			if (!body.empty())
			{
				entry.push_back(' ');
				entry.append(body);
			}
			return entry;
		}

		bool is_symlink_or_non_regular(const std::filesystem::path& path) noexcept
		{
			std::error_code ec;
			const std::filesystem::file_status st = std::filesystem::symlink_status(path, ec);
			if (ec || st.type() == std::filesystem::file_type::not_found)
			{
				return false;
			}
			return st.type() != std::filesystem::file_type::regular;
		}

		bool is_symlink_path(const std::filesystem::path& path) noexcept
		{
			std::error_code ec;
			const std::filesystem::file_status st = std::filesystem::symlink_status(path, ec);
			return !ec && st.type() == std::filesystem::file_type::symlink;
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

		struct DiagnosticsLogger
		{
			std::mutex mutex;
			std::array<std::string, diagnostics_ring_capacity> ring{};
			std::size_t ring_write_index = 0u;
			std::size_t ring_count = 0u;
			std::ofstream log_file;
			std::string log_path;
			std::string active_pack_id;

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

			void write_file_locked(std::string_view entry, bool flush_now) noexcept
			{
				if (!this->log_file.is_open())
				{
					return;
				}
				try
				{
					this->log_file.write(
						entry.data(), static_cast<std::streamsize>(entry.size()));
					this->log_file.put('\n');
					if (flush_now)
					{
						this->log_file.flush();
					}
				}
				catch (...)
				{
					// File sink failures must never escape into engine callbacks.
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
					std::string entry = format_tagged_entry(tag, message, pack_label);
					this->write_file_locked(entry, true);
					this->push_ring_locked(std::move(entry));
				}
				catch (...)
				{
					// Strictly noexcept; drop line on allocation or I/O failure.
				}
			}

			void open_log_file_locked(const std::filesystem::path& log_dir) noexcept
			{
				try
				{
					if (log_dir.empty() || is_symlink_path(log_dir))
					{
						return;
					}
					std::error_code ec;
					const std::filesystem::file_status dir_st =
						std::filesystem::symlink_status(log_dir, ec);
					if (!ec && dir_st.type() != std::filesystem::file_type::not_found &&
						dir_st.type() != std::filesystem::file_type::directory)
					{
						return;
					}
					ec.clear();
					std::filesystem::create_directories(log_dir, ec);
					if (ec || is_symlink_path(log_dir))
					{
						return;
					}

					const std::filesystem::path current_path =
						log_dir / std::filesystem::path(log_filename);
					const std::filesystem::path backup_path =
						log_dir / std::filesystem::path(rotated_log_filename);

					if (is_symlink_or_non_regular(current_path))
					{
						return;
					}

					ec.clear();
					const std::filesystem::file_status cur_st =
						std::filesystem::symlink_status(current_path, ec);
					if (!ec && cur_st.type() == std::filesystem::file_type::regular)
					{
						std::error_code size_ec;
						const std::uintmax_t cur_size =
							std::filesystem::file_size(current_path, size_ec);
						if (!size_ec && cur_size > 0u && !is_symlink_or_non_regular(backup_path))
						{
							std::error_code rot_ec;
							std::filesystem::rename(current_path, backup_path, rot_ec);
							if (rot_ec)
							{
								std::error_code rm_ec;
								std::filesystem::remove(backup_path, rm_ec);
								rot_ec.clear();
								std::filesystem::rename(current_path, backup_path, rot_ec);
							}
						}
					}

					this->log_file.open(
						current_path, std::ios::binary | std::ios::out | std::ios::trunc);
					if (!this->log_file.is_open())
					{
						return;
					}
					this->log_path = path_to_utf8_safe(current_path);
					const std::string header = format_tagged_entry(
						"INFO", "ManaClub diagnostics log started");
					this->write_file_locked(header, true);
				}
				catch (...)
				{
					this->log_file.close();
					this->log_path.clear();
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
			std::filesystem::path log_dir;
			if (!log_dir_override.empty())
			{
				log_dir = labrador::path_from_utf8(log_dir_override);
			}
			else
			{
				const std::string save_dir_utf8 = labrador::user_save_directory("ManaClub");
				log_dir = labrador::path_from_utf8(save_dir_utf8) / "logs";
			}

			{
				std::lock_guard<std::mutex> lock(logger.mutex);
				if (logger.log_file.is_open())
				{
					logger.log_file.flush();
					logger.log_file.close();
				}
				logger.log_path.clear();
				logger.clear_ring_locked();
				logger.open_log_file_locked(log_dir);
			}
		}
		catch (...)
		{
			std::lock_guard<std::mutex> lock(logger.mutex);
			if (logger.log_file.is_open())
			{
				logger.log_file.flush();
				logger.log_file.close();
			}
			logger.log_path.clear();
			logger.clear_ring_locked();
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
			if (logger.log_file.is_open())
			{
				logger.log_file.flush();
#if !defined(__EMSCRIPTEN__)
				logger.log_file.close();
#endif
			}
#if !defined(__EMSCRIPTEN__)
			logger.log_path.clear();
			logger.active_pack_id.clear();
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
			logger.active_pack_id = normalize_line_text(pack_id);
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
		std::ostringstream out;
		out.imbue(std::locale::classic());
		out << "ManaClub Diagnostics Report\n";
		out << "Platform: "
			<< (snapshot.platform_label.empty() ? "unknown" : snapshot.platform_label)
			<< '\n';
		out << "Active Pack: "
			<< (snapshot.active_pack_id.empty() ? "<none>" : snapshot.active_pack_id)
			<< '\n';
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
		if (snapshot.lines.empty())
		{
			out << "(none)\n";
		}
		else
		{
			for (const std::string& line : snapshot.lines)
			{
				out << line << '\n';
			}
		}
		return out.str();
	}
}
