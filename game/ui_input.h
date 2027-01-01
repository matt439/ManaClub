#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace labrador
{
	class Gamepads;
	class Keyboard;
}

namespace manaclub::game
{
	enum class InputVisualMode : std::uint8_t
	{
		pointer,
		nav,
	};

	enum class UiNavAction : std::uint8_t
	{
		up,
		down,
		left,
		right,
		confirm,
		cancel,
		alt_x,
		alt_y,
		tab_prev,
		tab_next,
		start,
		back,
		count,
	};

	inline constexpr std::size_t ui_nav_action_count =
		static_cast<std::size_t>(UiNavAction::count);

	inline constexpr float ui_input_stick_deadzone = 0.35f;
	inline constexpr float ui_input_trigger_threshold = 0.5f;
	inline constexpr float ui_input_repeat_initial_delay = 0.36f;
	inline constexpr float ui_input_repeat_interval = 0.11f;

	struct UiInputSnapshot
	{
		// Single-frame rising edge (combined across all sources) OR directional
		// auto-repeat while a direction remains held.
		std::array<bool, ui_nav_action_count> pressed{};
		std::array<bool, ui_nav_action_count> held{};
		bool any_nav_input = false;
		bool any_pointer_input = false;
		InputVisualMode visual_mode = InputVisualMode::pointer;

		bool is_pressed(UiNavAction a) const noexcept
		{
			const auto idx = static_cast<std::size_t>(a);
			return idx < this->pressed.size() && this->pressed[idx];
		}

		bool is_held(UiNavAction a) const noexcept
		{
			const auto idx = static_cast<std::size_t>(a);
			return idx < this->held.size() && this->held[idx];
		}

		bool show_focus_ring() const noexcept
		{
			return this->visual_mode == InputVisualMode::nav;
		}
	};

	// Combines Keyboard and all 4 Gamepads slots using combined held-level edge
	// detection (matching labrador/engine/input/gamepad.h so two held sources
	// never emit double edges), directional auto-repeat, and pointer/nav
	// visual-mode tracking for auto-hiding focus rings.
	class UiInput
	{
	public:
		void reset() noexcept;

		UiInputSnapshot update(
			float dt,
			const labrador::Keyboard* keyboard,
			const labrador::Gamepads* gamepads,
			bool pointer_active);

		InputVisualMode visual_mode() const noexcept { return this->visual_mode_; }
		int last_active_gamepad_slot() const noexcept { return this->last_active_gamepad_slot_; }

	private:
		std::array<bool, ui_nav_action_count> prev_held_{};
		std::array<float, 4> dir_repeat_timer_{};
		std::array<std::uint8_t, 4> stick_dominant_axis_{};
		bool enter_used_as_start_ = false;
		InputVisualMode visual_mode_ = InputVisualMode::pointer;
		int last_active_gamepad_slot_ = -1;
	};

	// Clamps/validates strengths to [0, 1] and seconds to
	// (0, labrador::max_vibration_seconds]. No-op when disabled, reduce_motion
	// is true, gamepads is null, values are non-finite, duration <= 0, or both
	// motor strengths are 0. When preferred_slot names a connected slot in
	// [0, Gamepads::max_count), only that slot is rumbled; otherwise all
	// connected slots are submitted. Returns true if at least one request was
	// submitted.
	bool trigger_gamepad_rumble(
		labrador::Gamepads* gamepads,
		bool rumble_enabled,
		bool reduce_motion,
		float low_freq,
		float high_freq,
		float seconds,
		int preferred_slot = -1) noexcept;

	// Stops vibration on every slot [0, labrador::Gamepads::max_count).
	void stop_all_gamepad_rumble(labrador::Gamepads* gamepads) noexcept;
}
