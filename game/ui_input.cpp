#include "game/ui_input.h"

#include "engine/input/gamepad.h"
#include "engine/input/gamepads.h"
#include "engine/input/keyboard.h"

#include <algorithm>
#include <cmath>

namespace manaclub::game
{
	namespace
	{
		constexpr std::size_t action_index(UiNavAction action) noexcept
		{
			return static_cast<std::size_t>(action);
		}

		bool is_directional(UiNavAction action) noexcept
		{
			return action_index(action) < 4u;
		}

		static_assert(labrador::Gamepads::max_count == 4,
			"UiInput per-slot state arrays assume 4 gamepad slots.");

		// Threshold applied to the already deadzone-filtered left stick vector
		// to convert radial deflection into a single cardinal nav bit.
		// Not a second deadzone call: apply_deadzone() is invoked exactly once
		// per connected slot.
		constexpr float stick_axis_threshold = 0.20f;
		// Extra dominance margin required to switch between horizontal and
		// vertical while the stick stays deflected past stick_axis_threshold.
		constexpr float stick_axis_hysteresis = 0.12f;

		constexpr std::uint8_t stick_axis_none = 0;
		constexpr std::uint8_t stick_axis_horizontal = 1;
		constexpr std::uint8_t stick_axis_vertical = 2;

		void merge_keyboard_held(
			const labrador::Keyboard& keyboard,
			std::array<bool, ui_nav_action_count>& held,
			bool& enter_used_as_start) noexcept
		{
			if (!keyboard.focused())
			{
				enter_used_as_start = false;
				return;
			}

			const labrador::KeyboardState& state = keyboard.state();
			auto down = [&state](labrador::Key key) noexcept {
				return state.is_down(key);
			};

			if (down(labrador::Key::up) || down(labrador::Key::w))
			{
				held[action_index(UiNavAction::up)] = true;
			}
			if (down(labrador::Key::down) || down(labrador::Key::s))
			{
				held[action_index(UiNavAction::down)] = true;
			}
			if (down(labrador::Key::left) || down(labrador::Key::a))
			{
				held[action_index(UiNavAction::left)] = true;
			}
			if (down(labrador::Key::right) || down(labrador::Key::d))
			{
				held[action_index(UiNavAction::right)] = true;
			}

			// Plain Enter triggers confirm only; Ctrl+Enter latches start until
			// Enter is released so releasing Ctrl first cannot emit confirm.
			const bool ctrl = down(labrador::Key::control);
			const bool enter = down(labrador::Key::enter);
			if (!enter)
			{
				enter_used_as_start = false;
			}
			else if (ctrl)
			{
				enter_used_as_start = true;
			}

			if ((enter && !enter_used_as_start) || down(labrador::Key::space))
			{
				held[action_index(UiNavAction::confirm)] = true;
			}
			if (down(labrador::Key::escape) || down(labrador::Key::backspace))
			{
				held[action_index(UiNavAction::cancel)] = true;
			}
			if (down(labrador::Key::z))
			{
				held[action_index(UiNavAction::alt_x)] = true;
			}
			if (down(labrador::Key::x))
			{
				held[action_index(UiNavAction::alt_y)] = true;
			}

			if (down(labrador::Key::q) || down(labrador::Key::page_up) || down(labrador::Key::left_bracket))
			{
				held[action_index(UiNavAction::tab_prev)] = true;
			}
			if (down(labrador::Key::e) || down(labrador::Key::page_down) || down(labrador::Key::right_bracket))
			{
				held[action_index(UiNavAction::tab_next)] = true;
			}
			if (down(labrador::Key::p) || (ctrl && enter))
			{
				held[action_index(UiNavAction::start)] = true;
			}
			if (down(labrador::Key::tab))
			{
				held[action_index(UiNavAction::back)] = true;
			}
		}

		bool sample_gamepad_slot(
			const labrador::GamepadState& state,
			std::array<bool, ui_nav_action_count>& held,
			std::uint8_t& dominant_axis) noexcept
		{
			if (!state.connected)
			{
				dominant_axis = stick_axis_none;
				return false;
			}

			bool slot_active = false;
			auto set = [&held, &slot_active](UiNavAction action) noexcept {
				held[action_index(action)] = true;
				slot_active = true;
			};

			// Single deadzone pass on the raw analogue stick.
			const labrador::Vector2F stick =
				labrador::apply_deadzone(state.left_stick, ui_input_stick_deadzone);

			const bool finite_stick = std::isfinite(stick.x) && std::isfinite(stick.y);
			const float abs_x = finite_stick ? std::fabs(stick.x) : 0.0f;
			const float abs_y = finite_stick ? std::fabs(stick.y) : 0.0f;

			// Dominant-axis gating with hysteresis prevents slight diagonal
			// drift from emitting two cardinal directions or chattering near 45 deg.
			if (abs_x <= stick_axis_threshold && abs_y <= stick_axis_threshold)
			{
				dominant_axis = stick_axis_none;
			}
			else if (dominant_axis == stick_axis_none)
			{
				dominant_axis = (abs_x >= abs_y)
					? stick_axis_horizontal
					: stick_axis_vertical;
			}
			else if (dominant_axis == stick_axis_horizontal)
			{
				if (abs_y > stick_axis_threshold &&
					(abs_x <= stick_axis_threshold || abs_y > abs_x + stick_axis_hysteresis))
				{
					dominant_axis = stick_axis_vertical;
				}
			}
			else
			{
				if (abs_x > stick_axis_threshold &&
					(abs_y <= stick_axis_threshold || abs_x > abs_y + stick_axis_hysteresis))
				{
					dominant_axis = stick_axis_horizontal;
				}
			}

			const bool dpad_up = state.is_down(labrador::GamepadButton::dpad_up);
			const bool dpad_down = state.is_down(labrador::GamepadButton::dpad_down);
			const bool dpad_left = state.is_down(labrador::GamepadButton::dpad_left);
			const bool dpad_right = state.is_down(labrador::GamepadButton::dpad_right);
			const bool any_dpad = dpad_up || dpad_down || dpad_left || dpad_right;

			if (any_dpad)
			{
				if (dpad_up)
				{
					set(UiNavAction::up);
				}
				if (dpad_down)
				{
					set(UiNavAction::down);
				}
				if (dpad_left)
				{
					set(UiNavAction::left);
				}
				if (dpad_right)
				{
					set(UiNavAction::right);
				}
			}
			else if (dominant_axis == stick_axis_horizontal)
			{
				if (stick.x < -stick_axis_threshold)
				{
					set(UiNavAction::left);
				}
				else if (stick.x > stick_axis_threshold)
				{
					set(UiNavAction::right);
				}
			}
			else if (dominant_axis == stick_axis_vertical)
			{
				if (stick.y < -stick_axis_threshold)
				{
					set(UiNavAction::up);
				}
				else if (stick.y > stick_axis_threshold)
				{
					set(UiNavAction::down);
				}
			}

			if (state.is_down(labrador::GamepadButton::a))
			{
				set(UiNavAction::confirm);
			}
			if (state.is_down(labrador::GamepadButton::b))
			{
				set(UiNavAction::cancel);
			}
			if (state.is_down(labrador::GamepadButton::x))
			{
				set(UiNavAction::alt_x);
			}
			if (state.is_down(labrador::GamepadButton::y))
			{
				set(UiNavAction::alt_y);
			}

			const float left_trigger = state.trigger(labrador::GamepadTrigger::left);
			const float right_trigger = state.trigger(labrador::GamepadTrigger::right);
			if (state.is_down(labrador::GamepadButton::left_shoulder) ||
				(std::isfinite(left_trigger) && left_trigger >= ui_input_trigger_threshold))
			{
				set(UiNavAction::tab_prev);
			}
			if (state.is_down(labrador::GamepadButton::right_shoulder) ||
				(std::isfinite(right_trigger) && right_trigger >= ui_input_trigger_threshold))
			{
				set(UiNavAction::tab_next);
			}
			if (state.is_down(labrador::GamepadButton::start))
			{
				set(UiNavAction::start);
			}
			if (state.is_down(labrador::GamepadButton::back))
			{
				set(UiNavAction::back);
			}

			return slot_active;
		}
	} // namespace

	void UiInput::reset() noexcept
	{
		// Preserve held-edge tracking, stick hysteresis, Enter/Ctrl latch,
		// visual mode, and last active gamepad slot across mid-session resets
		// (e.g. SessionModel::switch_pack()) so held buttons cannot emit phantom
		// rising edges or drop the focus ring; delay held directional repeats.
		this->dir_repeat_timer_.fill(ui_input_repeat_initial_delay);
	}

	UiInputSnapshot UiInput::update(
		float dt,
		const labrador::Keyboard* keyboard,
		const labrador::Gamepads* gamepads,
		bool pointer_active)
	{
		const float safe_dt = (std::isfinite(dt) && dt > 0.0f) ? dt : 0.0f;

		UiInputSnapshot snapshot;
		snapshot.any_pointer_input = pointer_active;

		if (keyboard != nullptr)
		{
			merge_keyboard_held(*keyboard, snapshot.held, this->enter_used_as_start_);
		}
		else
		{
			this->enter_used_as_start_ = false;
		}

		if (gamepads != nullptr)
		{
			if (this->last_active_gamepad_slot_ >= 0 &&
				this->last_active_gamepad_slot_ < labrador::Gamepads::max_count &&
				!gamepads->connected(this->last_active_gamepad_slot_))
			{
				this->last_active_gamepad_slot_ = -1;
			}

			for (int slot = 0; slot < labrador::Gamepads::max_count; ++slot)
			{
				const labrador::GamepadState& state = gamepads->state(slot);
				if (sample_gamepad_slot(
						state,
						snapshot.held,
						this->stick_dominant_axis_[static_cast<std::size_t>(slot)]))
				{
					this->last_active_gamepad_slot_ = slot;
				}
			}
		}
		else
		{
			this->stick_dominant_axis_.fill(stick_axis_none);
			this->last_active_gamepad_slot_ = -1;
		}

		bool any_nav_edge = false;
		for (std::size_t i = 0; i < ui_nav_action_count; ++i)
		{
			const auto action = static_cast<UiNavAction>(i);
			const bool now_held = snapshot.held[i];
			const bool rising_edge = now_held && !this->prev_held_[i];

			if (now_held)
			{
				snapshot.any_nav_input = true;
			}

			if (is_directional(action))
			{
				if (!now_held)
				{
					this->dir_repeat_timer_[i] = 0.0f;
					snapshot.pressed[i] = false;
				}
				else if (rising_edge)
				{
					snapshot.pressed[i] = true;
					this->dir_repeat_timer_[i] = ui_input_repeat_initial_delay;
				}
				else
				{
					this->dir_repeat_timer_[i] -= safe_dt;
					if (this->dir_repeat_timer_[i] <= 0.0f)
					{
						snapshot.pressed[i] = true;
						this->dir_repeat_timer_[i] = ui_input_repeat_interval;
					}
				}
			}
			else
			{
				snapshot.pressed[i] = rising_edge;
			}

			if (snapshot.pressed[i])
			{
				any_nav_edge = true;
			}

			this->prev_held_[i] = now_held;
		}

		if (any_nav_edge)
		{
			this->visual_mode_ = InputVisualMode::nav;
		}
		else if (pointer_active)
		{
			this->visual_mode_ = InputVisualMode::pointer;
		}
		else if (snapshot.any_nav_input)
		{
			this->visual_mode_ = InputVisualMode::nav;
		}

		snapshot.visual_mode = this->visual_mode_;
		return snapshot;
	}

	bool trigger_gamepad_rumble(
		labrador::Gamepads* gamepads,
		bool rumble_enabled,
		bool reduce_motion,
		float low_freq,
		float high_freq,
		float seconds,
		int preferred_slot) noexcept
	{
		if (gamepads == nullptr || !rumble_enabled || reduce_motion)
		{
			return false;
		}
		if (!std::isfinite(low_freq) || !std::isfinite(high_freq) || !std::isfinite(seconds))
		{
			return false;
		}
		if (seconds <= 0.0f)
		{
			return false;
		}

		labrador::Vibration request;
		request.low_frequency = std::clamp(low_freq, 0.0f, 1.0f);
		request.high_frequency = std::clamp(high_freq, 0.0f, 1.0f);
		request.seconds = std::min(seconds, labrador::max_vibration_seconds);

		if (request.low_frequency == 0.0f && request.high_frequency == 0.0f)
		{
			return false;
		}

		if (preferred_slot >= 0 &&
			preferred_slot < labrador::Gamepads::max_count &&
			gamepads->connected(preferred_slot))
		{
			return gamepads->vibrate(preferred_slot, request) ==
				labrador::VibrationResult::submitted;
		}

		bool any_submitted = false;
		for (int slot = 0; slot < labrador::Gamepads::max_count; ++slot)
		{
			if (!gamepads->connected(slot))
			{
				continue;
			}
			if (gamepads->vibrate(slot, request) ==
				labrador::VibrationResult::submitted)
			{
				any_submitted = true;
			}
		}
		return any_submitted;
	}

	void stop_all_gamepad_rumble(labrador::Gamepads* gamepads) noexcept
	{
		if (gamepads == nullptr)
		{
			return;
		}

		for (int slot = 0; slot < labrador::Gamepads::max_count; ++slot)
		{
			gamepads->stop_vibration(slot);
		}
	}
}
