#include "engine/app/run_app.h"
#include "engine/math/vector2i.h"
#include "game/desktop_prefs.h"
#include "game/diagnostics_log.h"
#include "game/game_session.h"
#include "game/states/title_state.h"

#if defined(_WIN32)
#include <Windows.h>
#endif

#include <exception>
#include <memory>
#include <string>
#include <string_view>

namespace
{
	int run_manaclub(const manaclub::game::StartupArgs& args)
	{
		const bool smoke_test = args.smoke_test;
		manaclub::game::set_startup_extra_packs_dir(args.packs_dir);

		labrador::ApplicationOptions options;
		options.window_class_name = L"ManaClubWindowClass";
		options.window_title = L"ManaClub";
		options.min_window_width = manaclub::game::min_desktop_client_width;
		options.min_window_height = manaclub::game::min_desktop_client_height;
		options.visible = !smoke_test;
		options.view_capacity = 1;

#if !defined(__EMSCRIPTEN__)
		if (!smoke_test)
		{
			std::string prefs_warning;
			const manaclub::game::DesktopPrefs prefs =
				manaclub::game::load_desktop_prefs(&prefs_warning);
			options.client_size = labrador::Vector2I(prefs.client_width, prefs.client_height);
			options.fullscreen = prefs.fullscreen;
			options.vsync = prefs.vsync;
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

		const bool show_dialog = options.visible;
		const int exit_code = labrador::run_app(
			std::move(options),
			[smoke_test](labrador::Application& app)
			{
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
		return exit_code;
	}
}

#if defined(_WIN32) && !defined(__EMSCRIPTEN__)
int WINAPI wWinMain(_In_ HINSTANCE, _In_opt_ HINSTANCE,
	_In_ LPWSTR command_line, _In_ int)
{
	manaclub::game::init_diagnostics_log();
	try
	{
		const manaclub::game::StartupArgs args = manaclub::game::parse_startup_args(
			command_line != nullptr ? command_line : L"");
		return run_manaclub(args);
	}
	catch (const std::exception& err)
	{
		manaclub::game::record_fatal_error(
			err.what(), manaclub::game::diagnostics_active_pack());
		labrador::report_startup_error("Startup error", err.what(), true);
		manaclub::game::shutdown_diagnostics_log();
		return 1;
	}
	catch (...)
	{
		constexpr std::string_view unknown_message = "unknown non-standard exception";
		manaclub::game::record_fatal_error(
			unknown_message, manaclub::game::diagnostics_active_pack());
		labrador::report_startup_error("Startup error", unknown_message, true);
		manaclub::game::shutdown_diagnostics_log();
		return 1;
	}
}
#else
int main(int argc, char** argv)
{
	manaclub::game::init_diagnostics_log();
	try
	{
		return run_manaclub(manaclub::game::parse_startup_args(argc, argv));
	}
	catch (const std::exception& err)
	{
		manaclub::game::record_fatal_error(
			err.what(), manaclub::game::diagnostics_active_pack());
		labrador::report_startup_error("Startup error", err.what(), true);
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
		labrador::report_startup_error("Startup error", unknown_message, true);
#if !defined(__EMSCRIPTEN__)
		manaclub::game::shutdown_diagnostics_log();
#endif
		return 1;
	}
}
#endif
