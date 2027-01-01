#include "engine/app/run_app.h"
#include "engine/math/vector2i.h"
#include "game/desktop_prefs.h"
#include "game/diagnostics_log.h"
#include "game/game_session.h"
#include "game/golden_capture.h"
#include "game/states/title_state.h"

#if defined(_WIN32)
#include <Windows.h>
#endif

#include <cstddef>
#include <exception>
#include <memory>
#include <string>
#include <string_view>

namespace
{
#if defined(_WIN32) && !defined(__EMSCRIPTEN__)
	bool has_headless_flag(std::wstring_view command_line) noexcept
	{
		std::size_t i = 0;
		const std::size_t n = command_line.size();
		bool skip_next_value = false;
		while (i < n)
		{
			while (i < n && (command_line[i] == L' ' || command_line[i] == L'\t' ||
				command_line[i] == L'\r' || command_line[i] == L'\n'))
			{
				++i;
			}
			if (i >= n)
			{
				break;
			}
			const std::size_t start = i;
			bool in_quotes = false;
			while (i < n)
			{
				const wchar_t ch = command_line[i];
				if (ch == L'\\')
				{
					std::size_t backslashes = 0;
					while (i < n && command_line[i] == L'\\')
					{
						++backslashes;
						++i;
					}
					if (i < n && command_line[i] == L'"')
					{
						if ((backslashes % 2u) == 0u)
						{
							in_quotes = !in_quotes;
						}
						++i;
					}
					continue;
				}
				if (ch == L'"')
				{
					if (in_quotes && i + 1 < n && command_line[i + 1] == L'"')
					{
						i += 2;
					}
					else
					{
						in_quotes = !in_quotes;
						++i;
					}
					continue;
				}
				if (!in_quotes && (ch == L' ' || ch == L'\t' || ch == L'\r' || ch == L'\n'))
				{
					break;
				}
				++i;
			}
			std::wstring_view token = command_line.substr(start, i - start);
			if (skip_next_value)
			{
				skip_next_value = false;
				continue;
			}
			if (token.size() >= 2u && token.front() == L'"' && token.back() == L'"')
			{
				token = token.substr(1u, token.size() - 2u);
			}
			if (token == L"--packs-dir" || token == L"--golden-dir" || token == L"--golden-report")
			{
				skip_next_value = true;
				continue;
			}
			if (token == L"--smoke-test" || token == L"--golden-check" || token == L"--golden-update")
			{
				return true;
			}
		}
		return false;
	}
#else
	bool has_headless_flag(int argc, const char* const* argv) noexcept
	{
		if (argv == nullptr)
		{
			return false;
		}
		bool skip_next_value = false;
		for (int i = 1; i < argc; ++i)
		{
			if (argv[i] == nullptr)
			{
				continue;
			}
			if (skip_next_value)
			{
				skip_next_value = false;
				continue;
			}
			const std::string_view token(argv[i]);
			if (token == "--packs-dir" || token == "--golden-dir" || token == "--golden-report")
			{
				skip_next_value = true;
				continue;
			}
			if (token == "--smoke-test")
			{
				return true;
			}
#if !defined(__EMSCRIPTEN__)
			if (token == "--golden-check" || token == "--golden-update")
			{
				return true;
			}
#endif
		}
		return false;
	}
#endif

	int run_manaclub(const manaclub::game::StartupArgs& args)
	{
		const bool smoke_test = args.smoke_test;
#if !defined(__EMSCRIPTEN__)
		const bool golden_mode = args.golden_check || args.golden_update;
#else
		const bool golden_mode = false;
#endif
		const bool headless = smoke_test || golden_mode;
		manaclub::game::set_startup_extra_packs_dir(args.packs_dir);

		labrador::ApplicationOptions options;
		options.window_class_name = L"ManaClubWindowClass";
		options.window_title = L"ManaClub";
		options.min_window_width = manaclub::game::min_desktop_client_width;
		options.min_window_height = manaclub::game::min_desktop_client_height;
		options.visible = !headless;
		options.view_capacity = 1;

#if !defined(__EMSCRIPTEN__)
		if (!headless)
		{
			std::string prefs_warning;
			const manaclub::game::DesktopPrefs prefs =
				manaclub::game::load_desktop_prefs(&prefs_warning);
			if (!prefs_warning.empty())
			{
				manaclub::game::record_diagnostics_line(prefs_warning);
			}
			options.client_size = labrador::Vector2I(prefs.client_width, prefs.client_height);
			options.fullscreen = prefs.fullscreen;
			options.vsync = prefs.vsync;
		}
		else if (golden_mode)
		{
			options.client_size = labrador::Vector2I(
				manaclub::game::min_desktop_client_width,
				manaclub::game::min_desktop_client_height);
			options.fullscreen = false;
			options.vsync = false;
		}
		else
		{
			options.client_size = labrador::Vector2I(
				manaclub::game::default_desktop_client_width,
				manaclub::game::default_desktop_client_height);
			options.fullscreen = false;
			options.vsync = false;
		}
#else
		options.client_size = labrador::Vector2I(
			manaclub::game::default_desktop_client_width,
			manaclub::game::default_desktop_client_height);
		options.fullscreen = false;
		options.vsync = !smoke_test;
#endif

		int golden_exit_code = 0;
		const bool show_dialog = options.visible;
		const int exit_code = labrador::run_app(
			std::move(options),
			[&args, smoke_test, golden_mode, &golden_exit_code](labrador::Application& app)
			{
#if !defined(__EMSCRIPTEN__)
				if (golden_mode)
				{
					manaclub::game::GoldenCaptureConfig config;
					config.update = args.golden_update;
					config.golden_dir = args.golden_dir.empty()
						? std::string("tests/golden")
						: args.golden_dir;
					config.report_path = args.golden_report;
					return manaclub::game::create_golden_capture_state(
						app, std::move(config), &golden_exit_code);
				}
#else
				static_cast<void>(args);
				static_cast<void>(golden_mode);
				static_cast<void>(golden_exit_code);
#endif
				std::unique_ptr<labrador::State> state =
					std::make_unique<manaclub::game::TitleState>(&app, !smoke_test);
				if (smoke_test)
				{
					return labrador::wrap_smoke_test_state(app, std::move(state), 10);
				}
				return state;
			},
			"./manifest.json",
			[show_dialog](std::string_view err)
			{
				manaclub::game::record_fatal_error(
					err, manaclub::game::diagnostics_active_pack());
				labrador::report_startup_error("Application failure", err, show_dialog);
			});
#if !defined(__EMSCRIPTEN__)
		manaclub::game::shutdown_diagnostics_log();
#endif
		return (exit_code != 0) ? exit_code : golden_exit_code;
	}
}

#if defined(_WIN32) && !defined(__EMSCRIPTEN__)
int WINAPI wWinMain(_In_ HINSTANCE, _In_opt_ HINSTANCE,
	_In_ LPWSTR command_line, _In_ int)
{
	const std::wstring_view raw_command_line = (command_line != nullptr) ? command_line : L"";
	const bool show_dialog = !has_headless_flag(raw_command_line);
	manaclub::game::init_diagnostics_log();
	try
	{
		const manaclub::game::StartupArgs args =
			manaclub::game::parse_startup_args(raw_command_line);
		return run_manaclub(args);
	}
	catch (const std::exception& err)
	{
		manaclub::game::record_fatal_error(
			err.what(), manaclub::game::diagnostics_active_pack());
		labrador::report_startup_error("Startup error", err.what(), show_dialog);
		manaclub::game::shutdown_diagnostics_log();
		return 1;
	}
	catch (...)
	{
		constexpr std::string_view unknown_message = "unknown non-standard exception";
		manaclub::game::record_fatal_error(
			unknown_message, manaclub::game::diagnostics_active_pack());
		labrador::report_startup_error("Startup error", unknown_message, show_dialog);
		manaclub::game::shutdown_diagnostics_log();
		return 1;
	}
}
#else
int main(int argc, char** argv)
{
	const bool show_dialog = !has_headless_flag(argc, argv);
	manaclub::game::init_diagnostics_log();
	try
	{
		return run_manaclub(manaclub::game::parse_startup_args(argc, argv));
	}
	catch (const std::exception& err)
	{
		manaclub::game::record_fatal_error(
			err.what(), manaclub::game::diagnostics_active_pack());
		labrador::report_startup_error("Startup error", err.what(), show_dialog);
#if !defined(__EMSCRIPTEN__)
		manaclub::game::shutdown_diagnostics_log();
#endif
		return 1;
	}
	catch (...)
	{
		constexpr std::string_view unknown_message = "unknown non-standard exception";
		manaclub::game::record_fatal_error(
			unknown_message, manaclub::game::diagnostics_active_pack());
		labrador::report_startup_error("Startup error", unknown_message, show_dialog);
#if !defined(__EMSCRIPTEN__)
		manaclub::game::shutdown_diagnostics_log();
#endif
		return 1;
	}
}
#endif
