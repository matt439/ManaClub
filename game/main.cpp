#include "engine/app/run_app.h"
#include "engine/math/vector2i.h"
#include "game/states/club_hall_state.h"

#if defined(_WIN32)
#include <Windows.h>
#endif

#include <memory>

namespace
{
	int run_manaclub(bool smoke_test)
	{
		labrador::ApplicationOptions options;
		options.window_class_name = L"ManaClubWindowClass";
		options.window_title = L"ManaClub";
		options.client_size = labrador::Vector2I(432, 768);
		options.min_window_width = 288;
		options.min_window_height = 512;
		options.visible = !smoke_test;
		options.vsync = !smoke_test;
		options.view_capacity = 1;

		return labrador::run_app(
			std::move(options),
			[smoke_test](labrador::Application& app)
			{
				std::unique_ptr<labrador::State> state =
					std::make_unique<manaclub::game::ClubHallState>(&app, !smoke_test);
				if (smoke_test)
				{
					return labrador::wrap_smoke_test_state(app, std::move(state), 10);
				}
				return state;
			},
			"./manifest.json");
	}
}

#if defined(_WIN32) && !defined(__EMSCRIPTEN__)
int WINAPI wWinMain(_In_ HINSTANCE, _In_opt_ HINSTANCE,
	_In_ LPWSTR command_line, _In_ int)
{
	const bool smoke_test = labrador::has_smoke_test_flag(
		command_line != nullptr ? command_line : L"");
	return run_manaclub(smoke_test);
}
#else
int main(int argc, char** argv)
{
	return run_manaclub(labrador::has_smoke_test_flag(argc, argv));
}
#endif
