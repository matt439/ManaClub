#include "tests/game_test_helpers.h"
#include "game/fixed_text.h"
#include "game/glyph_atlas.h"

using namespace manaclub;
using namespace manaclub::game_test;

TEST_CASE("card_renderer pure formatting helpers handle MTG v2.5 keywords, ward, triggers, and "
		  "combat badges")
{
	CHECK(game::format_ward_label(0).empty());
	CHECK(game::format_ward_label(2) == "WARD 2");

	rules::CardDef ds;
	ds.type = rules::CardType::creature;
	ds.keywords.add(rules::Keyword::double_strike);
	CHECK(game::format_card_effect_hint(ds) == "2ST");

	rules::CardDef prw;
	prw.type = rules::CardType::creature;
	prw.keywords.add(rules::Keyword::prowess);
	CHECK(game::format_card_effect_hint(prw) == "PRW");

	rules::CardDef ca;
	ca.type = rules::CardType::creature;
	ca.keywords.add(rules::Keyword::cant_attack);
	CHECK(game::format_card_effect_hint(ca) == "!ATK");

	rules::CardDef cb;
	cb.type = rules::CardType::creature;
	cb.keywords.add(rules::Keyword::cant_block);
	CHECK(game::format_card_effect_hint(cb) == "!BLK");

	rules::CardDef warded;
	warded.type = rules::CardType::creature;
	warded.ward_cost = 3;
	CHECK(game::format_card_effect_hint(warded) == "WARD 3");

	rules::CardDef fight_spell;
	fight_spell.type = rules::CardType::sorcery;
	fight_spell.effects.push_back({rules::EffectKind::fight});
	CHECK(game::format_card_effect_hint(fight_spell) == "FGHT");

	rules::CardDef sac_spell;
	sac_spell.type = rules::CardType::sorcery;
	sac_spell.effects.push_back({rules::EffectKind::opponent_sacrifices, 1});
	CHECK(game::format_card_effect_hint(sac_spell) == "SAC 1");

	rules::CardDef drain_spell;
	drain_spell.type = rules::CardType::sorcery;
	drain_spell.effects.push_back({rules::EffectKind::drain_life, 3});
	CHECK(game::format_card_effect_hint(drain_spell) == "DRN 3");

	rules::CardDef fetch_spell;
	fetch_spell.type = rules::CardType::sorcery;
	fetch_spell.effects.push_back({rules::EffectKind::fetch_basic_land});
	CHECK(game::format_card_effect_hint(fetch_spell) == "LAND");

	rules::CardDef trg;
	trg.triggers.push_back({rules::TriggerEvent::when_deals_combat_damage, {}});
	CHECK(std::string(game::format_card_trigger_badge(trg)) == "HIT");
	trg.triggers[0].event = rules::TriggerEvent::at_upkeep;
	CHECK(std::string(game::format_card_trigger_badge(trg)) == "UPK");
	trg.triggers[0].event = rules::TriggerEvent::at_end_step;
	CHECK(std::string(game::format_card_trigger_badge(trg)) == "END");
	trg.triggers[0].event = rules::TriggerEvent::when_cast_noncreature;
	CHECK(std::string(game::format_card_trigger_badge(trg)) == "CST");
	trg.triggers[0].event = rules::TriggerEvent::when_gains_life;
	CHECK(std::string(game::format_card_trigger_badge(trg)) == "LFE");
	trg.triggers[0].event = rules::TriggerEvent::when_any_creature_dies;
	CHECK(std::string(game::format_card_trigger_badge(trg)) == "MORT");
	trg.triggers.push_back({rules::TriggerEvent::when_enters, {}});
	CHECK(std::string(game::format_card_trigger_badge(trg)) == "TRG");

	CHECK(game::format_combat_trade_badge(false, false, 0).empty());
	CHECK(game::format_combat_trade_badge(false, true, 0) == "KILL");
	CHECK(game::format_combat_trade_badge(true, true, 0) == "TRADE");
	CHECK(game::format_combat_trade_badge(true, false, 0) == "DIES");
	CHECK(game::format_combat_trade_badge(false, true, 4) == "TRMP 4");
}

TEST_CASE("PointerTracker arbitrates drag (>= 12 px), stationary tap, and stationary long-press")
{
	const labrador::Viewport viewport(0.0f, 0.0f, 288.0f, 512.0f);
	const labrador::Camera camera(0.0f, 0.0f, 1.0f);
	game::set_pointer_unwarp(nullptr, nullptr);

	SUBCASE("stationary short tap fires tap_released without drag or long-press")
	{
		labrador::Mouse mouse;
		labrador::Touch touch;
		game::PointerTracker tracker;

		mouse.set_focused(true);
		mouse.on_move(labrador::Vector2I(40, 40));
		mouse.poll();
		(void)tracker.update(0.016f, mouse, touch, camera, viewport);

		mouse.on_button_down(labrador::MouseButton::left);
		mouse.poll();
		const auto down = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(down.pressed);
		CHECK(down.held);
		CHECK_FALSE(down.dragging);

		mouse.on_move(labrador::Vector2I(43, 44));
		mouse.poll();
		const auto hold = tracker.update(0.10f, mouse, touch, camera, viewport);
		CHECK(hold.held);
		CHECK_FALSE(hold.drag_started);
		CHECK_FALSE(hold.dragging);
		CHECK_FALSE(hold.long_pressed);

		mouse.on_button_up(labrador::MouseButton::left);
		mouse.poll();
		const auto up = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(up.released);
		CHECK(up.tap_released);
		CHECK_FALSE(up.drag_released);
		CHECK_FALSE(up.long_pressed);
	}

	SUBCASE("stationary hold >= 0.35s fires long_pressed without drag or tap")
	{
		labrador::Mouse mouse;
		labrador::Touch touch;
		game::PointerTracker tracker;

		mouse.set_focused(true);
		mouse.on_move(labrador::Vector2I(50, 80));
		mouse.poll();
		(void)tracker.update(0.016f, mouse, touch, camera, viewport);

		mouse.on_button_down(labrador::MouseButton::left);
		mouse.poll();
		(void)tracker.update(0.016f, mouse, touch, camera, viewport);

		mouse.poll();
		const auto lp = tracker.update(0.36f, mouse, touch, camera, viewport);
		CHECK(lp.held);
		CHECK(lp.long_pressed);
		CHECK_FALSE(lp.drag_started);
		CHECK_FALSE(lp.dragging);

		// Moving >= 12 px after long_press_fired_ must not retroactively enter drag.
		mouse.on_move(labrador::Vector2I(80, 80));
		mouse.poll();
		const auto after = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK_FALSE(after.drag_started);
		CHECK_FALSE(after.dragging);

		mouse.on_button_up(labrador::MouseButton::left);
		mouse.poll();
		const auto up = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(up.released);
		CHECK_FALSE(up.tap_released);
		CHECK_FALSE(up.drag_released);
	}

	SUBCASE("mouse drag >= 12 px suppresses tap and long-press")
	{
		labrador::Mouse mouse;
		labrador::Touch touch;
		game::PointerTracker tracker;

		mouse.set_focused(true);
		mouse.on_move(labrador::Vector2I(100, 200));
		mouse.poll();
		(void)tracker.update(0.016f, mouse, touch, camera, viewport);

		mouse.on_button_down(labrador::MouseButton::left);
		mouse.poll();
		(void)tracker.update(0.016f, mouse, touch, camera, viewport);

		mouse.on_move(labrador::Vector2I(112, 200));
		mouse.poll();
		const auto d0 = tracker.update(0.05f, mouse, touch, camera, viewport);
		CHECK(d0.drag_started);
		CHECK(d0.dragging);
		CHECK(d0.drag_delta.x == doctest::Approx(12.0f));
		CHECK(d0.drag_delta.y == doctest::Approx(0.0f));
		CHECK_FALSE(d0.long_pressed);

		mouse.on_move(labrador::Vector2I(112, 160));
		mouse.poll();
		const auto d1 = tracker.update(0.50f, mouse, touch, camera, viewport);
		CHECK_FALSE(d1.drag_started);
		CHECK(d1.dragging);
		CHECK(d1.drag_delta.x == doctest::Approx(12.0f));
		CHECK(d1.drag_delta.y == doctest::Approx(-40.0f));
		CHECK_FALSE(d1.long_pressed);

		mouse.on_button_up(labrador::MouseButton::left);
		mouse.poll();
		const auto up = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(up.released);
		CHECK(up.drag_released);
		CHECK_FALSE(up.tap_released);
		CHECK_FALSE(up.long_pressed);
		CHECK(up.drag_delta.x == doctest::Approx(12.0f));
		CHECK(up.drag_delta.y == doctest::Approx(-40.0f));
	}

	SUBCASE("touch drag >= 12 px suppresses tap and long-press")
	{
		labrador::Mouse mouse;
		labrador::Touch touch;
		game::PointerTracker tracker;

		touch.set_focused(true);
		touch.poll();
		(void)tracker.update(0.016f, mouse, touch, camera, viewport);

		touch.on_down(99u, labrador::Vector2I(60, 400));
		touch.poll();
		const auto down = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(down.pressed);

		touch.on_move(99u, labrador::Vector2I(60, 388));
		touch.poll();
		const auto d0 = tracker.update(0.05f, mouse, touch, camera, viewport);
		CHECK(d0.drag_started);
		CHECK(d0.dragging);
		CHECK(d0.drag_delta.y == doctest::Approx(-12.0f));

		touch.poll();
		const auto d1 = tracker.update(0.45f, mouse, touch, camera, viewport);
		CHECK_FALSE(d1.long_pressed);
		CHECK(d1.dragging);

		touch.on_move(99u, labrador::Vector2I(60, 370));
		touch.poll();
		const auto d2 = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(d2.dragging);
		CHECK(d2.drag_delta.y == doctest::Approx(-30.0f));

		touch.on_up(99u, labrador::Vector2I(60, 370));
		touch.poll();
		const auto up = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(up.released);
		CHECK(up.drag_released);
		CHECK_FALSE(up.tap_released);
		CHECK_FALSE(up.long_pressed);
		CHECK(up.drag_delta.y == doctest::Approx(-30.0f));
	}
}

TEST_CASE("UiInput combines held-level edges, filters stick deadzone, flips InputVisualMode, and "
		  "gates rumble")
{
	labrador::ScriptedGamepadSource source;
	labrador::GamepadReader reader(source);
	labrador::Gamepads gamepads(&reader);
	labrador::Keyboard keyboard;
	game::UiInput ui_input;

	keyboard.set_focused(true);
	keyboard.poll();

	labrador::GamepadState pad0;
	pad0.connected = true;
	source.set_state(0, pad0);
	gamepads.poll();

	// Initial idle frame stays in pointer mode.
	auto s0 = ui_input.update(0.016f, &keyboard, &gamepads, false);
	CHECK(s0.visual_mode == game::InputVisualMode::pointer);
	CHECK_FALSE(s0.show_focus_ring());

	// Press A on gamepad -> confirm edge fires, mode flips to nav.
	pad0.buttons = labrador::gamepad_button_bit(labrador::GamepadButton::a);
	source.set_state(0, pad0);
	gamepads.poll();
	keyboard.poll();
	auto s1 = ui_input.update(0.016f, &keyboard, &gamepads, false);
	CHECK(s1.is_pressed(game::UiNavAction::confirm));
	CHECK(s1.is_held(game::UiNavAction::confirm));
	CHECK(s1.visual_mode == game::InputVisualMode::nav);
	CHECK(s1.show_focus_ring());
	CHECK(ui_input.last_active_gamepad_slot() == 0);

	// Press Enter on keyboard WHILE A is still held -> combined held level must NOT fire a second
	// edge.
	keyboard.on_key_down(labrador::Key::enter);
	keyboard.poll();
	gamepads.poll();
	auto s2 = ui_input.update(0.016f, &keyboard, &gamepads, false);
	CHECK_FALSE(s2.is_pressed(game::UiNavAction::confirm));
	CHECK(s2.is_held(game::UiNavAction::confirm));

	// Release A while Enter stays held -> still held, no new edge.
	pad0.buttons = 0;
	source.set_state(0, pad0);
	gamepads.poll();
	keyboard.poll();
	auto s3 = ui_input.update(0.016f, &keyboard, &gamepads, false);
	CHECK_FALSE(s3.is_pressed(game::UiNavAction::confirm));
	CHECK(s3.is_held(game::UiNavAction::confirm));

	// Release Enter -> returns to not held.
	keyboard.on_key_up(labrador::Key::enter);
	keyboard.poll();
	gamepads.poll();
	auto s4 = ui_input.update(0.016f, &keyboard, &gamepads, false);
	CHECK_FALSE(s4.is_held(game::UiNavAction::confirm));

	// Pointer activity flips visual mode back to pointer.
	auto s5 = ui_input.update(0.016f, &keyboard, &gamepads, true);
	CHECK(s5.visual_mode == game::InputVisualMode::pointer);
	CHECK_FALSE(s5.show_focus_ring());

	// Stick deflection inside deadzone (0.35f) emits no nav input.
	pad0.left_stick = labrador::Vector2F(0.25f, 0.15f);
	source.set_state(0, pad0);
	gamepads.poll();
	auto s6 = ui_input.update(0.016f, &keyboard, &gamepads, false);
	CHECK_FALSE(s6.is_held(game::UiNavAction::right));
	CHECK_FALSE(s6.is_pressed(game::UiNavAction::right));
	CHECK(s6.visual_mode == game::InputVisualMode::pointer);

	// Stick deflection beyond deadzone fires right edge, then auto-repeats after initial delay.
	pad0.left_stick = labrador::Vector2F(0.90f, 0.0f);
	source.set_state(0, pad0);
	gamepads.poll();
	auto s7 = ui_input.update(0.016f, &keyboard, &gamepads, false);
	CHECK(s7.is_pressed(game::UiNavAction::right));
	CHECK(s7.visual_mode == game::InputVisualMode::nav);

	gamepads.poll();
	auto s8 = ui_input.update(0.20f, &keyboard, &gamepads, false);
	CHECK_FALSE(s8.is_pressed(game::UiNavAction::right));
	auto s9 = ui_input.update(0.20f, &keyboard, &gamepads, false);
	CHECK(s9.is_pressed(game::UiNavAction::right));

	// Rumble gating: disabled or reduce_motion suppresses vibration; enabled submits & stop emits
	// stop.
	source.clear_records();
	CHECK_FALSE(game::trigger_gamepad_rumble(&gamepads, false, false, 0.5f, 0.3f, 0.12f, 0));
	CHECK_FALSE(game::trigger_gamepad_rumble(&gamepads, true, true, 0.5f, 0.3f, 0.12f, 0));
	CHECK(source.records().empty());

	CHECK(game::trigger_gamepad_rumble(&gamepads, true, false, 0.5f, 0.3f, 0.12f, 0));
	game::stop_all_gamepad_rumble(&gamepads);
	bool saw_vibrate = false;
	bool saw_stop = false;
	for (const labrador::ScriptedGamepadRecord& rec : source.records())
	{
		if (rec.event == labrador::ScriptedGamepadEvent::vibrate && rec.slot == 0 && rec.accepted)
		{
			saw_vibrate = true;
		}
		if (rec.event == labrador::ScriptedGamepadEvent::stop && rec.slot == 0)
		{
			saw_stop = true;
		}
	}
	CHECK(saw_vibrate);
	CHECK(saw_stop);
}

TEST_CASE(
	"ScreenTransition quantizes 4-step retro fade-in/fade-out and skips instantly on reduce_motion")
{
	game::ScreenTransition tr;
	CHECK_FALSE(tr.active());
	CHECK_FALSE(tr.is_fading_out());
	CHECK_FALSE(tr.finished_fade_out());
	CHECK(tr.alpha() == doctest::Approx(0.0f));

	// Quantized 4-step fade-in (1.0 -> 0.75 -> 0.5 -> 0.25 -> 0.0).
	tr.start_fade_in(labrador::Colour::black, 0.20f, false);
	CHECK(tr.active());
	CHECK_FALSE(tr.is_fading_out());
	CHECK(tr.alpha() == doctest::Approx(1.0f));

	tr.update(0.05f, false); // progress 0.25 -> raw 0.75
	CHECK(tr.alpha() == doctest::Approx(0.75f));

	tr.update(0.05f, false); // progress 0.50 -> raw 0.50
	CHECK(tr.alpha() == doctest::Approx(0.50f));

	tr.update(0.05f, false); // progress 0.75 -> raw 0.25
	CHECK(tr.alpha() == doctest::Approx(0.25f));

	tr.update(0.05f, false); // done
	CHECK_FALSE(tr.active());
	CHECK(tr.alpha() == doctest::Approx(0.0f));

	// Quantized 4-step fade-out holding at 1.0 until consumed.
	tr.start_fade_out(labrador::Colour::black, 0.20f, false);
	CHECK(tr.active());
	CHECK(tr.is_fading_out());
	CHECK_FALSE(tr.finished_fade_out());
	CHECK(tr.alpha() == doctest::Approx(0.0f));

	tr.update(0.05f, false);
	CHECK(tr.alpha() == doctest::Approx(0.25f));
	tr.update(0.05f, false);
	CHECK(tr.alpha() == doctest::Approx(0.50f));
	tr.update(0.05f, false);
	CHECK(tr.alpha() == doctest::Approx(0.75f));
	tr.update(0.06f, false);
	CHECK_FALSE(tr.active());
	CHECK(tr.finished_fade_out());
	CHECK(tr.alpha() == doctest::Approx(1.0f));
	CHECK(tr.consume_finished_fade_out());
	CHECK_FALSE(tr.finished_fade_out());
	CHECK(tr.alpha() == doctest::Approx(0.0f));

	// reduce_motion skips fade-in and fade-out instantaneously.
	tr.start_fade_in(labrador::Colour::black, 0.15f, true);
	CHECK_FALSE(tr.active());
	CHECK(tr.alpha() == doctest::Approx(0.0f));

	tr.start_fade_out(labrador::Colour::black, 0.15f, true);
	CHECK_FALSE(tr.active());
	CHECK(tr.finished_fade_out());
	CHECK(tr.consume_finished_fade_out());

	// Enabling reduce_motion mid fade-out completes immediately.
	tr.start_fade_out(labrador::Colour::black, 0.15f, false);
	CHECK(tr.active());
	tr.update(0.016f, true);
	CHECK_FALSE(tr.active());
	CHECK(tr.finished_fade_out());
	tr.clear();
	CHECK_FALSE(tr.finished_fade_out());
}

TEST_CASE("colorblind_mode toggles cleanly and resets back to default")
{
	const bool original = game::colorblind_mode();
	game::set_colorblind_mode(false);
	CHECK_FALSE(game::colorblind_mode());

	game::set_colorblind_mode(true);
	CHECK(game::colorblind_mode());

	game::set_colorblind_mode(true);
	CHECK(game::colorblind_mode());

	game::set_colorblind_mode(false);
	CHECK_FALSE(game::colorblind_mode());

	game::set_colorblind_mode(original);
}

TEST_CASE("trigger_gamepad_rumble suppresses when disabled or reduce_motion and stops all slots")
{
	labrador::ScriptedGamepadSource source;
	labrador::GamepadReader reader(source);
	labrador::Gamepads gamepads(&reader);

	labrador::GamepadState pad0;
	pad0.connected = true;
	labrador::GamepadState pad1;
	pad1.connected = true;
	source.set_state(0, pad0);
	source.set_state(1, pad1);
	gamepads.poll();

	// Suppressed when rumble disabled.
	source.clear_records();
	CHECK_FALSE(game::trigger_gamepad_rumble(&gamepads, false, false, 0.6f, 0.4f, 0.15f));
	CHECK(source.records().empty());

	// Suppressed when reduce_motion is enabled.
	CHECK_FALSE(game::trigger_gamepad_rumble(&gamepads, true, true, 0.6f, 0.4f, 0.15f));
	CHECK(source.records().empty());

	// Suppressed when both disabled and reduce_motion are true.
	CHECK_FALSE(game::trigger_gamepad_rumble(&gamepads, false, true, 0.6f, 0.4f, 0.15f));
	CHECK(source.records().empty());

	// Suppressed on zero duration or zero strength.
	CHECK_FALSE(game::trigger_gamepad_rumble(&gamepads, true, false, 0.6f, 0.4f, 0.0f));
	CHECK_FALSE(game::trigger_gamepad_rumble(&gamepads, true, false, 0.0f, 0.0f, 0.15f));
	CHECK(source.records().empty());

	// Enabled + no reduce_motion broadcasts to connected slots, then stop_all stops all slots.
	CHECK(game::trigger_gamepad_rumble(&gamepads, true, false, 0.5f, 0.25f, 0.12f));
	game::stop_all_gamepad_rumble(&gamepads);

	int vibrate_count = 0;
	bool saw_stop_0 = false;
	bool saw_stop_1 = false;
	for (const labrador::ScriptedGamepadRecord& rec : source.records())
	{
		if (rec.event == labrador::ScriptedGamepadEvent::vibrate && rec.accepted)
		{
			++vibrate_count;
		}
		else if (rec.event == labrador::ScriptedGamepadEvent::stop)
		{
			if (rec.slot == 0)
				saw_stop_0 = true;
			if (rec.slot == 1)
				saw_stop_1 = true;
		}
	}
	CHECK(vibrate_count == 2);
	CHECK(saw_stop_0);
	CHECK(saw_stop_1);

	// Null Gamepads pointer is a safe no-op.
	CHECK_FALSE(game::trigger_gamepad_rumble(nullptr, true, false, 0.5f, 0.5f, 0.1f));
	game::stop_all_gamepad_rumble(nullptr);
}

TEST_CASE("UiInput multi-frame gamepad navigation sequence and auto-hiding focus ring")
{
	labrador::ScriptedGamepadSource source;
	labrador::GamepadReader reader(source);
	labrador::Gamepads gamepads(&reader);
	labrador::Keyboard keyboard;
	keyboard.set_focused(true);

	game::UiInput ui_input;
	ui_input.reset();

	// Starts in pointer mode (focus ring hidden).
	auto s0 = ui_input.update(0.016f, &keyboard, &gamepads, false);
	CHECK(s0.visual_mode == game::InputVisualMode::pointer);
	CHECK_FALSE(s0.show_focus_ring());

	// Frame 1: Connect gamepad (idle) -> still pointer mode.
	labrador::GamepadState pad0;
	pad0.connected = true;
	source.set_state(0, pad0);
	gamepads.poll();
	auto s1 = ui_input.update(0.016f, &keyboard, &gamepads, false);
	CHECK_FALSE(s1.show_focus_ring());

	// Frame 2: D-pad down moves -> shows focus ring.
	pad0.buttons = labrador::gamepad_button_bit(labrador::GamepadButton::dpad_down);
	source.set_state(0, pad0);
	gamepads.poll();
	auto s2 = ui_input.update(0.016f, &keyboard, &gamepads, false);
	CHECK(s2.is_pressed(game::UiNavAction::down));
	CHECK(s2.show_focus_ring());

	// Frame 3: Release D-pad, press A -> confirms, focus ring remains visible.
	pad0.buttons = labrador::gamepad_button_bit(labrador::GamepadButton::a);
	source.set_state(0, pad0);
	gamepads.poll();
	auto s3 = ui_input.update(0.016f, &keyboard, &gamepads, false);
	CHECK_FALSE(s3.is_pressed(game::UiNavAction::down));
	CHECK(s3.is_pressed(game::UiNavAction::confirm));
	CHECK(s3.show_focus_ring());

	// Frame 4: Release A, press B -> cancels, focus ring remains visible.
	pad0.buttons = labrador::gamepad_button_bit(labrador::GamepadButton::b);
	source.set_state(0, pad0);
	gamepads.poll();
	auto s4 = ui_input.update(0.016f, &keyboard, &gamepads, false);
	CHECK(s4.is_pressed(game::UiNavAction::cancel));
	CHECK(s4.show_focus_ring());

	// Frame 5: Release B, simulate mouse/touch input -> hides focus ring.
	pad0.buttons = 0;
	source.set_state(0, pad0);
	gamepads.poll();
	auto s5 = ui_input.update(0.016f, &keyboard, &gamepads, true);
	CHECK(s5.visual_mode == game::InputVisualMode::pointer);
	CHECK_FALSE(s5.show_focus_ring());

	// Frame 6: Idle frame stays in pointer mode.
	auto s6 = ui_input.update(0.016f, &keyboard, &gamepads, false);
	CHECK_FALSE(s6.show_focus_ring());

	// Frame 7: D-pad right -> shows focus ring again.
	pad0.buttons = labrador::gamepad_button_bit(labrador::GamepadButton::dpad_right);
	source.set_state(0, pad0);
	gamepads.poll();
	auto s7 = ui_input.update(0.016f, &keyboard, &gamepads, false);
	CHECK(s7.is_pressed(game::UiNavAction::right));
	CHECK(s7.visual_mode == game::InputVisualMode::nav);
	CHECK(s7.show_focus_ring());
}

TEST_CASE("UiInput uncollides Enter/Tab, filters diagonal stick with hysteresis, honors D-pad "
		  "precedence, and checks trigger threshold")
{
	labrador::ScriptedGamepadSource source;
	labrador::GamepadReader reader(source);
	labrador::Gamepads gamepads(&reader);
	labrador::Keyboard keyboard;
	keyboard.set_focused(true);

	labrador::GamepadState pad0;
	pad0.connected = true;
	source.set_state(0, pad0);
	gamepads.poll();

	game::UiInput ui_input;

	SUBCASE(
		"plain Enter emits confirm only; Ctrl+Enter emits start and latches until Enter release")
	{
		keyboard.on_key_down(labrador::Key::enter);
		keyboard.poll();
		auto s1 = ui_input.update(0.016f, &keyboard, &gamepads, false);
		CHECK(s1.is_pressed(game::UiNavAction::confirm));
		CHECK_FALSE(s1.is_pressed(game::UiNavAction::start));
		CHECK_FALSE(s1.is_held(game::UiNavAction::start));

		keyboard.on_key_up(labrador::Key::enter);
		keyboard.poll();
		(void)ui_input.update(0.016f, &keyboard, &gamepads, false);

		// Ctrl down + Enter down -> start only.
		keyboard.on_key_down(labrador::Key::control);
		keyboard.on_key_down(labrador::Key::enter);
		keyboard.poll();
		auto s2 = ui_input.update(0.016f, &keyboard, &gamepads, false);
		CHECK(s2.is_pressed(game::UiNavAction::start));
		CHECK_FALSE(s2.is_pressed(game::UiNavAction::confirm));
		CHECK_FALSE(s2.is_held(game::UiNavAction::confirm));

		// Releasing Ctrl BEFORE Enter must NOT emit confirm.
		keyboard.on_key_up(labrador::Key::control);
		keyboard.poll();
		auto s3 = ui_input.update(0.016f, &keyboard, &gamepads, false);
		CHECK_FALSE(s3.is_held(game::UiNavAction::start));
		CHECK_FALSE(s3.is_pressed(game::UiNavAction::confirm));
		CHECK_FALSE(s3.is_held(game::UiNavAction::confirm));

		// After releasing Enter, plain Enter emits confirm normally again.
		keyboard.on_key_up(labrador::Key::enter);
		keyboard.poll();
		(void)ui_input.update(0.016f, &keyboard, &gamepads, false);
		keyboard.on_key_down(labrador::Key::enter);
		keyboard.poll();
		auto s4 = ui_input.update(0.016f, &keyboard, &gamepads, false);
		CHECK(s4.is_pressed(game::UiNavAction::confirm));
		CHECK_FALSE(s4.is_pressed(game::UiNavAction::start));
	}

	SUBCASE(
		"Tab emits back exclusively; Q/E/[/]/PageUp/PageDown emit tab_prev/tab_next; P emits start")
	{
		keyboard.on_key_down(labrador::Key::tab);
		keyboard.poll();
		auto tab_only = ui_input.update(0.016f, &keyboard, &gamepads, false);
		CHECK(tab_only.is_pressed(game::UiNavAction::back));
		CHECK_FALSE(tab_only.is_pressed(game::UiNavAction::tab_prev));
		CHECK_FALSE(tab_only.is_pressed(game::UiNavAction::tab_next));

		keyboard.on_key_up(labrador::Key::tab);
		keyboard.poll();
		(void)ui_input.update(0.016f, &keyboard, &gamepads, false);

		// Shift+Tab no longer triggers tab_prev.
		keyboard.on_key_down(labrador::Key::shift);
		keyboard.on_key_down(labrador::Key::tab);
		keyboard.poll();
		auto shift_tab = ui_input.update(0.016f, &keyboard, &gamepads, false);
		CHECK(shift_tab.is_pressed(game::UiNavAction::back));
		CHECK_FALSE(shift_tab.is_pressed(game::UiNavAction::tab_prev));
		CHECK_FALSE(shift_tab.is_pressed(game::UiNavAction::tab_next));
		keyboard.on_key_up(labrador::Key::tab);
		keyboard.on_key_up(labrador::Key::shift);
		keyboard.poll();
		(void)ui_input.update(0.016f, &keyboard, &gamepads, false);

		for (const labrador::Key key :
			 {labrador::Key::q, labrador::Key::page_up, labrador::Key::left_bracket})
		{
			keyboard.on_key_down(key);
			keyboard.poll();
			auto s = ui_input.update(0.016f, &keyboard, &gamepads, false);
			CHECK(s.is_pressed(game::UiNavAction::tab_prev));
			CHECK_FALSE(s.is_pressed(game::UiNavAction::tab_next));
			CHECK_FALSE(s.is_pressed(game::UiNavAction::back));
			keyboard.on_key_up(key);
			keyboard.poll();
			(void)ui_input.update(0.016f, &keyboard, &gamepads, false);
		}

		for (const labrador::Key key :
			 {labrador::Key::e, labrador::Key::page_down, labrador::Key::right_bracket})
		{
			keyboard.on_key_down(key);
			keyboard.poll();
			auto s = ui_input.update(0.016f, &keyboard, &gamepads, false);
			CHECK(s.is_pressed(game::UiNavAction::tab_next));
			CHECK_FALSE(s.is_pressed(game::UiNavAction::tab_prev));
			CHECK_FALSE(s.is_pressed(game::UiNavAction::back));
			keyboard.on_key_up(key);
			keyboard.poll();
			(void)ui_input.update(0.016f, &keyboard, &gamepads, false);
		}

		keyboard.on_key_down(labrador::Key::p);
		keyboard.poll();
		auto p_s = ui_input.update(0.016f, &keyboard, &gamepads, false);
		CHECK(p_s.is_pressed(game::UiNavAction::start));
		CHECK_FALSE(p_s.is_pressed(game::UiNavAction::confirm));
	}

	SUBCASE(
		"dominant-axis analog stick filtering prevents diagonal double-fire and applies hysteresis")
	{
		// Tie resolves horizontal.
		pad0.left_stick = labrador::Vector2F(0.75f, 0.75f);
		source.set_state(0, pad0);
		gamepads.poll();
		auto tie = ui_input.update(0.016f, &keyboard, &gamepads, false);
		CHECK(tie.is_pressed(game::UiNavAction::right));
		CHECK(tie.is_held(game::UiNavAction::right));
		CHECK_FALSE(tie.is_held(game::UiNavAction::down));
		CHECK_FALSE(tie.is_pressed(game::UiNavAction::down));

		// Slight vertical lead stays latched on horizontal because delta < hysteresis (0.12).
		pad0.left_stick = labrador::Vector2F(0.68f, 0.74f);
		source.set_state(0, pad0);
		gamepads.poll();
		auto hyst = ui_input.update(0.016f, &keyboard, &gamepads, false);
		CHECK(hyst.is_held(game::UiNavAction::right));
		CHECK_FALSE(hyst.is_held(game::UiNavAction::down));

		// Strong vertical dominance overcomes hysteresis and switches cleanly to down.
		pad0.left_stick = labrador::Vector2F(0.30f, 0.95f);
		source.set_state(0, pad0);
		gamepads.poll();
		auto switched = ui_input.update(0.016f, &keyboard, &gamepads, false);
		CHECK(switched.is_held(game::UiNavAction::down));
		CHECK(switched.is_pressed(game::UiNavAction::down));
		CHECK_FALSE(switched.is_held(game::UiNavAction::right));

		// Non-finite stick values emit nothing and clear axis state.
		pad0.left_stick = labrador::Vector2F(std::numeric_limits<float>::quiet_NaN(),
											 std::numeric_limits<float>::infinity());
		source.set_state(0, pad0);
		gamepads.poll();
		auto nan_s = ui_input.update(0.016f, &keyboard, &gamepads, false);
		CHECK_FALSE(nan_s.is_held(game::UiNavAction::left));
		CHECK_FALSE(nan_s.is_held(game::UiNavAction::right));
		CHECK_FALSE(nan_s.is_held(game::UiNavAction::up));
		CHECK_FALSE(nan_s.is_held(game::UiNavAction::down));
	}

	SUBCASE("D-pad takes precedence over left stick")
	{
		pad0.left_stick = labrador::Vector2F(0.95f, 0.0f);
		pad0.buttons = labrador::gamepad_button_bit(labrador::GamepadButton::dpad_up);
		source.set_state(0, pad0);
		gamepads.poll();
		auto s1 = ui_input.update(0.016f, &keyboard, &gamepads, false);
		CHECK(s1.is_pressed(game::UiNavAction::up));
		CHECK(s1.is_held(game::UiNavAction::up));
		CHECK_FALSE(s1.is_held(game::UiNavAction::right));

		pad0.buttons = 0;
		source.set_state(0, pad0);
		gamepads.poll();
		auto s2 = ui_input.update(0.016f, &keyboard, &gamepads, false);
		CHECK_FALSE(s2.is_held(game::UiNavAction::up));
		CHECK(s2.is_pressed(game::UiNavAction::right));
		CHECK(s2.is_held(game::UiNavAction::right));
	}

	SUBCASE("trigger tab_prev/tab_next enforces inclusive 0.5f threshold and ignores NaN")
	{
		pad0.left_trigger = 0.49f;
		pad0.right_trigger = 0.49f;
		source.set_state(0, pad0);
		gamepads.poll();
		auto below = ui_input.update(0.016f, &keyboard, &gamepads, false);
		CHECK_FALSE(below.is_held(game::UiNavAction::tab_prev));
		CHECK_FALSE(below.is_held(game::UiNavAction::tab_next));

		pad0.left_trigger = 0.50f;
		pad0.right_trigger = 0.50f;
		source.set_state(0, pad0);
		gamepads.poll();
		auto at_thresh = ui_input.update(0.016f, &keyboard, &gamepads, false);
		CHECK(at_thresh.is_pressed(game::UiNavAction::tab_prev));
		CHECK(at_thresh.is_held(game::UiNavAction::tab_prev));
		CHECK(at_thresh.is_pressed(game::UiNavAction::tab_next));
		CHECK(at_thresh.is_held(game::UiNavAction::tab_next));

		pad0.left_trigger = std::numeric_limits<float>::quiet_NaN();
		pad0.right_trigger = 0.0f;
		source.set_state(0, pad0);
		gamepads.poll();
		auto nan_t = ui_input.update(0.016f, &keyboard, &gamepads, false);
		CHECK_FALSE(nan_t.is_held(game::UiNavAction::tab_prev));
		CHECK_FALSE(nan_t.is_held(game::UiNavAction::tab_next));
	}
}

TEST_CASE("ui_theme truncate_text respects UTF-8 codepoint boundaries and measure_ui_text uses "
		  "scale-aware font tiers")
{
	labrador::RenderResources resources;
	// Distinct advance/tier ratios (6.0, 5.5, 5.667, 5.75) prove tier selection.
	resources.add_font("f1", make_fixed_width_test_font(6, 8));
	resources.add_font("f2", make_fixed_width_test_font(11, 16));
	resources.add_font("f3", make_fixed_width_test_font(17, 24));
	resources.add_font("f4", make_fixed_width_test_font(23, 32));

	game::UiFontScaleMap map;
	map.small_fonts = {{
		resources.resolve_sprite_font("f1"),
		resources.resolve_sprite_font("f2"),
		resources.resolve_sprite_font("f3"),
		resources.resolve_sprite_font("f4"),
	}};
	ScopedFontScaleMap scoped_map(map);
	const labrador::FontHandle base = map.small_fonts[0];

	// Fractional scales > 1.0 ceil-select up to tier 4; exact > 4 picks largest divisor <= 4.
	CHECK(game::select_scaled_font(base, 1.0f).font == map.small_fonts[0]);
	CHECK(game::select_scaled_font(base, 1.5f).font == map.small_fonts[1]);
	CHECK(game::select_scaled_font(base, 1.5f).draw_scale == doctest::Approx(0.5f));
	CHECK(game::select_scaled_font(base, 2.25f).font == map.small_fonts[2]);
	CHECK(game::select_scaled_font(base, 2.25f).draw_scale == doctest::Approx(1.0f / 3.0f));
	CHECK(game::select_scaled_font(base, 3.1f).font == map.small_fonts[3]);
	CHECK(game::select_scaled_font(base, 5.25f).font == map.small_fonts[3]);
	CHECK(game::select_scaled_font(base, 6.0f).font == map.small_fonts[2]);
	CHECK(game::select_scaled_font(base, 8.0f).font == map.small_fonts[3]);
	CHECK(game::select_scaled_font(base, 0.75f).font == map.small_fonts[0]);
	CHECK(game::select_scaled_font(base, std::numeric_limits<float>::quiet_NaN()).font ==
		  map.small_fonts[0]);

	// measure_ui_text returns unscaled logical width using the selected tier.
	CHECK(game::measure_ui_text(resources, base, "ABCD", 1.0f).x == doctest::Approx(24.0f));
	CHECK(game::measure_ui_text(resources, base, "ABCD", 1.5f).x == doctest::Approx(22.0f));
	CHECK(game::measure_ui_text(resources, base, "ABCD", 2.25f).x == doctest::Approx(68.0f / 3.0f));
	CHECK(game::measure_ui_text(resources, base, "ABCD", 3.5f).x == doctest::Approx(23.0f));

	// Scale-aware truncation: "ABCD" fits in 22.5px at scale 1.5f (22px) but truncates at 1.0f
	// (24px).
	CHECK(game::truncate_text(resources, base, "ABCD", 22.5f, 1.5f) == "ABCD");
	CHECK(game::truncate_text(resources, base, "ABCD", 22.5f, 1.0f) == "A..");

	// Empty / non-positive width edge cases.
	CHECK(game::truncate_text(resources, base, "", 20.0f, 1.0f).empty());
	CHECK(game::truncate_text(resources, base, "ABC", 0.0f, 1.0f).empty());
	CHECK(game::truncate_text(resources, base, "ABC", -5.0f, 1.0f).empty());

	// Mixed 1-, 2-, 3-, and 4-byte UTF-8 string (4 code points, 10 bytes, width 24.0f at 1x).
	const std::string utf8_mixed = "A\xC3\xA9\xE2\x98\x85\xF0\x9F\x98\x80";
	CHECK(game::measure_ui_text(resources, base, utf8_mixed, 1.0f).x == doctest::Approx(24.0f));
	CHECK(game::truncate_text(resources, base, utf8_mixed, 24.0f, 1.0f) == utf8_mixed);
	CHECK(game::truncate_text(resources, base, utf8_mixed, 23.0f, 1.0f) == "A..");
	CHECK(game::truncate_text(resources, base, utf8_mixed, 12.0f, 1.0f) == "A.");

	const std::array<std::string, 3> samples = {{
		"Caf\xC3\xA9\xC3\xA9",
		"A\xE2\x98\x85\xE2\x98\x85\xE2\x98\x85",
		"X\xF0\x9F\x98\x80\xF0\x9F\x98\x80Y",
	}};
	for (const std::string& sample : samples)
	{
		for (const float scale : {1.0f, 1.5f, 2.25f})
		{
			for (float w = 0.0f; w <= 40.0f; w += 1.0f)
			{
				const std::string out = game::truncate_text(resources, base, sample, w, scale);
				CHECK(is_valid_utf8_prefix_of_codepoints(out));
				CHECK(game::measure_ui_text(resources, base, out, scale).x <= w + 0.001f);
			}
		}
	}
}

TEST_CASE("ui_theme high-contrast palette override, large_text tier routing, and wrap_utf8_text "
		  "overflow wrapping")
{
	ScopedAccessibilityFlags scoped_a11y;

	SUBCASE("high-contrast mode overrides build_palette and maximizes text/background contrast")
	{
		world::PaletteInfo info;
		info.bg_hex = "404858";
		info.panel_hex = "505868";
		info.border_hex = "606878";
		info.accent_hex = "808898";
		info.text_hex = "707888";

		game::set_high_contrast_mode(false);
		const game::PaletteColours normal = game::build_palette(info);
		const float normal_sep =
			std::abs(approx_luminance(normal.text) - approx_luminance(normal.bg));

		game::set_high_contrast_mode(true);
		CHECK(game::high_contrast_mode());
		const game::PaletteColours hc_built = game::build_palette(info);
		const game::PaletteColours hc_direct = game::apply_high_contrast(normal);
		CHECK(same_colour(hc_built.bg, hc_direct.bg));
		CHECK(same_colour(hc_built.panel, hc_direct.panel));
		CHECK(same_colour(hc_built.border, hc_direct.border));
		CHECK(same_colour(hc_built.accent, hc_direct.accent));
		CHECK(same_colour(hc_built.text, hc_direct.text));
		CHECK(same_colour(hc_built.danger, hc_direct.danger));
		CHECK(same_colour(hc_built.success, hc_direct.success));

		const float hc_sep =
			std::abs(approx_luminance(hc_built.text) - approx_luminance(hc_built.bg));
		CHECK(hc_sep > normal_sep + 0.5f);

		game::set_high_contrast_mode(false);
		const game::PaletteColours restored = game::build_palette(info);
		CHECK(same_colour(restored.bg, normal.bg));
		CHECK(same_colour(restored.text, normal.text));
	}

	SUBCASE("large_text mode routes small -> mono -> title while leaving title and unknown handles "
			"unchanged")
	{
		labrador::RenderResources resources;
		resources.add_font("s1", make_fixed_width_test_font(6, 8));
		resources.add_font("m1", make_fixed_width_test_font(8, 10));
		resources.add_font("t1", make_fixed_width_test_font(10, 12));
		resources.add_font("other", make_fixed_width_test_font(7, 9));

		game::UiFontScaleMap map;
		map.small_fonts[0] = resources.resolve_sprite_font("s1");
		map.mono_fonts[0] = resources.resolve_sprite_font("m1");
		map.title_fonts[0] = resources.resolve_sprite_font("t1");
		const labrador::FontHandle other = resources.resolve_sprite_font("other");
		ScopedFontScaleMap scoped_map(map);

		game::set_large_text_mode(false);
		CHECK_FALSE(game::large_text_mode());
		CHECK(game::route_accessible_font(map.small_fonts[0]) == map.small_fonts[0]);
		CHECK(game::route_accessible_font(map.mono_fonts[0]) == map.mono_fonts[0]);
		CHECK(game::route_accessible_font(map.title_fonts[0]) == map.title_fonts[0]);

		game::set_large_text_mode(true);
		CHECK(game::large_text_mode());
		CHECK(game::route_accessible_font(map.small_fonts[0]) == map.mono_fonts[0]);
		CHECK(game::route_accessible_font(map.mono_fonts[0]) == map.title_fonts[0]);
		CHECK(game::route_accessible_font(map.title_fonts[0]) == map.title_fonts[0]);
		CHECK(game::route_accessible_font(other) == other);
		CHECK_FALSE(game::route_accessible_font(labrador::FontHandle{}).valid());

		// Missing target tier falls back cleanly to base_font.
		game::UiFontScaleMap partial_map;
		partial_map.small_fonts[0] = map.small_fonts[0];
		partial_map.mono_fonts[0] = map.mono_fonts[0];
		game::set_ui_font_scale_map(partial_map);
		CHECK(game::route_accessible_font(map.small_fonts[0]) == map.mono_fonts[0]);
		CHECK(game::route_accessible_font(map.mono_fonts[0]) == map.mono_fonts[0]);
	}

	SUBCASE(
		"wrap_utf8_text breaks long words and multi-byte UTF-8 safely without slicing code points")
	{
		labrador::RenderResources resources;
		resources.add_font("w1", make_fixed_width_test_font(6, 8));
		resources.add_font("w2", make_fixed_width_test_font(11, 16));
		resources.add_font("w3", make_fixed_width_test_font(17, 24));
		resources.add_font("w4", make_fixed_width_test_font(23, 32));

		game::UiFontScaleMap map;
		map.small_fonts = {{
			resources.resolve_sprite_font("w1"),
			resources.resolve_sprite_font("w2"),
			resources.resolve_sprite_font("w3"),
			resources.resolve_sprite_font("w4"),
		}};
		ScopedFontScaleMap scoped_map(map);
		const labrador::FontHandle base = map.small_fonts[0];

		CHECK(game::wrap_utf8_text(resources, base, "", 30.0f).empty());
		CHECK(game::wrap_utf8_text(resources, base, "abc", 0.0f) == "abc");
		CHECK(game::wrap_utf8_text(resources, base, "abc",
								   std::numeric_limits<float>::quiet_NaN()) == "abc");

		const std::string unspaced_utf8 = "A\xC3\xA9\xCE\xA9\xE2\x98\x85\xF0\x9F\x98\x80"
										  "B\xC3\xA9\xCE\xA9\xE2\x98\x85\xF0\x9F\x98\x80";
		const std::string wrapped_mixed = "Hi\xC2\xA0" + unspaced_utf8 + "\nEnd\xE3\x80\x80word";

		for (const float scale : {1.0f, 1.5f, 2.25f})
		{
			const std::string wrapped =
				game::wrap_utf8_text(resources, base, wrapped_mixed, 24.0f, scale);
			CHECK(is_valid_utf8_prefix_of_codepoints(wrapped));
			CHECK(strip_whitespace_and_newlines(wrapped) ==
				  strip_whitespace_and_newlines(wrapped_mixed));
			for (const std::string& line : split_lines(wrapped))
			{
				CHECK(game::measure_ui_text(resources, base, line, scale).x <= 24.001f);
			}
		}

		// Max width smaller than a single glyph still advances one code point per line.
		const std::string tight_in = "A\xC3\xA9\xE2\x98\x85\xF0\x9F\x98\x80";
		const std::string tight_out = game::wrap_utf8_text(resources, base, tight_in, 2.0f, 1.0f);
		CHECK(is_valid_utf8_prefix_of_codepoints(tight_out));
		CHECK(split_lines(tight_out).size() == 4u);
		CHECK(strip_whitespace_and_newlines(tight_out) == tight_in);
	}
}

TEST_CASE("CardFrameDescriptor and CardFrameStyle grammar cover multicolor, dual, artifact, "
		  "enchantment, Saga, and rarity")
{
	ScopedAllAccessibilityFlags scoped_a11y;
	game::set_colorblind_mode(false);
	game::set_high_contrast_mode(false);
	const game::PaletteColours pal;

	auto make_card = [](std::string id, rules::CardType type,
						rules::CardRarity rarity = rules::CardRarity::common)
	{
		rules::CardDef def;
		def.id = std::move(id);
		def.name = def.id;
		def.type = type;
		def.rarity = rarity;
		if (type == rules::CardType::creature)
		{
			def.power = 2;
			def.toughness = 2;
		}
		return def;
	};

	rules::CardDef mono_creature =
		make_card("mono", rules::CardType::creature, rules::CardRarity::common);
	mono_creature.color = rules::ManaColor::red;
	mono_creature.cost.colored[rules::color_index(rules::ManaColor::red)] = 1;

	rules::CardDef multi_spell =
		make_card("multi", rules::CardType::sorcery, rules::CardRarity::rare);
	multi_spell.cost.colored[rules::color_index(rules::ManaColor::white)] = 1;
	multi_spell.cost.colored[rules::color_index(rules::ManaColor::blue)] = 1;

	rules::CardDef dual_land =
		make_card("dual", rules::CardType::land, rules::CardRarity::uncommon);
	dual_land.produces_colors = {rules::ManaColor::blue, rules::ManaColor::black};

	rules::CardDef generic_land =
		make_card("wastes", rules::CardType::land, rules::CardRarity::common);

	rules::CardDef artifact_card =
		make_card("artifact", rules::CardType::artifact, rules::CardRarity::uncommon);
	artifact_card.is_equipment = true;
	artifact_card.cost.generic = 2;

	rules::CardDef enchant_card =
		make_card("enchant", rules::CardType::enchantment, rules::CardRarity::common);
	enchant_card.color = rules::ManaColor::green;
	enchant_card.cost.colored[rules::color_index(rules::ManaColor::green)] = 1;

	rules::CardDef aura_card =
		make_card("aura", rules::CardType::enchantment, rules::CardRarity::uncommon);
	aura_card.is_aura = true;
	aura_card.color = rules::ManaColor::white;
	aura_card.cost.colored[rules::color_index(rules::ManaColor::white)] = 1;

	rules::CardDef saga_card =
		make_card("saga", rules::CardType::enchantment, rules::CardRarity::rare);
	saga_card.color = rules::ManaColor::black;
	saga_card.cost.colored[rules::color_index(rules::ManaColor::black)] = 2;
	saga_card.saga_chapters.push_back(rules::SagaChapterDef{});
	saga_card.saga_chapters.push_back(rules::SagaChapterDef{});

	rules::CardDef plain_common =
		make_card("plain_c", rules::CardType::creature, rules::CardRarity::common);
	rules::CardDef plain_uncommon =
		make_card("plain_u", rules::CardType::creature, rules::CardRarity::uncommon);
	rules::CardDef plain_rare =
		make_card("plain_r", rules::CardType::creature, rules::CardRarity::rare);

	SUBCASE("build_card_frame_descriptor classifies WUBRG, dual, artifact, enchantment, Saga, and "
			"rarity")
	{
		const auto mono_desc = game::build_card_frame_descriptor(mono_creature, pal);
		CHECK(mono_desc.color_count == 1u);
		CHECK(mono_desc.is_creature);
		CHECK_FALSE(mono_desc.is_multicolor);
		CHECK_FALSE(mono_desc.is_dual_land);
		CHECK(mono_desc.primary_colour == mono_desc.secondary_colour);

		const auto multi_desc = game::build_card_frame_descriptor(multi_spell, pal);
		CHECK(multi_desc.color_count == 2u);
		CHECK(multi_desc.is_multicolor);
		CHECK(multi_desc.is_instant_or_sorcery);
		CHECK_FALSE(multi_desc.is_dual_land);
		CHECK(multi_desc.primary_colour != multi_desc.secondary_colour);
		CHECK(multi_desc.rarity == rules::CardRarity::rare);

		game::set_high_contrast_mode(true);
		CHECK(game::card_accent_colour(multi_spell, pal) == pal.accent);
		game::set_high_contrast_mode(false);

		const auto dual_desc = game::build_card_frame_descriptor(dual_land, pal);
		CHECK(dual_desc.is_land);
		CHECK(dual_desc.is_dual_land);
		CHECK_FALSE(dual_desc.is_multicolor);
		CHECK_FALSE(dual_desc.is_generic_land);
		CHECK(dual_desc.color_count == 2u);
		CHECK(dual_desc.primary_colour != dual_desc.secondary_colour);

		const auto gen_desc = game::build_card_frame_descriptor(generic_land, pal);
		CHECK(gen_desc.is_land);
		CHECK(gen_desc.is_generic_land);
		CHECK(gen_desc.color_count == 0u);

		const auto art_desc = game::build_card_frame_descriptor(artifact_card, pal);
		CHECK(art_desc.is_artifact);
		CHECK(art_desc.is_equipment);
		CHECK(art_desc.color_count == 0u);

		const auto ench_desc = game::build_card_frame_descriptor(enchant_card, pal);
		CHECK(ench_desc.is_enchantment);
		CHECK_FALSE(ench_desc.is_aura);
		CHECK_FALSE(ench_desc.is_saga);

		const auto aura_desc = game::build_card_frame_descriptor(aura_card, pal);
		CHECK(aura_desc.is_enchantment);
		CHECK(aura_desc.is_aura);
		CHECK_FALSE(aura_desc.is_saga);

		const auto saga_desc = game::build_card_frame_descriptor(saga_card, pal);
		CHECK(saga_desc.is_enchantment);
		CHECK(saga_desc.is_saga);
		CHECK_FALSE(saga_desc.is_aura);

		CHECK(game::rarity_colour(rules::CardRarity::common, pal) !=
			  game::rarity_colour(rules::CardRarity::uncommon, pal));
		CHECK(game::rarity_colour(rules::CardRarity::uncommon, pal) !=
			  game::rarity_colour(rules::CardRarity::rare, pal));
	}

	SUBCASE("CardFrameStyle hooks and grammar draw geometry differ across types, rarities, and "
			"foil tilt")
	{
		labrador::RenderResources resources;
		labrador::Renderer renderer;
		labrador::FontHandle mono_font;
		labrador::FontHandle small_font;
		if (!try_init_null_renderer(renderer, resources, mono_font, small_font))
		{
			MESSAGE("[SKIP-NON-NULL] Skipping null-renderer CardFrameStyle draw check on non-null "
					"backend");
			return;
		}

		rules::Permanent perm;
		perm.instance_id = 1;
		perm.card_id = plain_common.id;
		perm.controller = 0;

		const labrador::RectangleF compact_rect(8.0f, 100.0f, 56.0f, 56.0f);
		const labrador::RectangleF hand_rect(8.0f, 360.0f, 64.0f, 92.0f);

		struct HookGuard
		{
			game::CardVisualHooks prev;
			~HookGuard()
			{
				game::set_card_visual_hooks(prev);
			}
		} hook_guard{game::card_visual_hooks()};

		std::vector<game::CardFrameStyle> seen_styles;
		auto capture_frame = [](labrador::DrawList&, const labrador::RenderResources&,
								const labrador::RectangleF&, const rules::CardDef&,
								game::CardFrameStyle style, const labrador::Colour&,
								const labrador::Colour&, const void* ctx) -> bool
		{
			static_cast<std::vector<game::CardFrameStyle>*>(const_cast<void*>(ctx))
				->push_back(style);
			return false;
		};
		game::CardVisualHooks hooks;
		hooks.draw_card_frame = capture_frame;
		hooks.card_frame_ctx = &seen_styles;
		game::set_card_visual_hooks(hooks);

		renderer.begin_frame();
		renderer.set_view_count(1);
		{
			labrador::DrawList list = renderer.view(0);
			game::draw_compact_creature_tile(list, resources, small_font, compact_rect, perm,
											 plain_common, pal, game::TileHighlight::normal);
			game::draw_hand_card_tile(list, resources, small_font, hand_rect, plain_common, pal,
									  false, false);
			game::draw_card_inspector_overlay(list, resources, mono_font, mono_font, small_font,
											  plain_common, &perm, "", "", pal);
		}
		renderer.submit();
		renderer.end_frame();

		REQUIRE(seen_styles.size() == 3u);
		CHECK(seen_styles[0] == game::CardFrameStyle::compact_tile);
		CHECK(seen_styles[1] == game::CardFrameStyle::hand_tile);
		CHECK(seen_styles[2] == game::CardFrameStyle::inspector);

		game::set_card_visual_hooks(hook_guard.prev);

		auto draw_inspector = [&](const rules::CardDef& def, const rules::Permanent* p = nullptr,
								  bool foiled = false, const labrador::Vector2F& tilt = {})
		{
			renderer.begin_frame();
			renderer.set_view_count(1);
			{
				labrador::DrawList list = renderer.view(0);
				game::draw_card_inspector_overlay(
					list, resources, mono_font, mono_font, small_font, def, p, "Rules text.", "",
					pal, false, "Close", nullptr, {}, nullptr, nullptr, {}, game::logical_height,
					0.0f, true, foiled, 0.6f, false, tilt);
			}
			renderer.submit();
			const labrador::RenderFrameStats stats = renderer.frame_stats();
			renderer.end_frame();
			return stats;
		};

		auto draw_hand = [&](const rules::CardDef& def)
		{
			renderer.begin_frame();
			renderer.set_view_count(1);
			{
				labrador::DrawList list = renderer.view(0);
				game::draw_hand_card_tile(list, resources, small_font, hand_rect, def, pal, false,
										  false);
			}
			renderer.submit();
			const labrador::RenderFrameStats stats = renderer.frame_stats();
			renderer.end_frame();
			return stats;
		};

		// Uncommon rivets and Rare filigree + inspector crest diamonds add measurable geometry.
		// Rarity gems emit 16 tris (common 10-gons), 4 tris (uncommon diamonds), and 4+4=8 tris
		// (rare stars + 2 gold crests).
		const auto insp_c = draw_inspector(plain_common);
		const auto insp_u = draw_inspector(plain_uncommon);
		const auto insp_r = draw_inspector(plain_rare);
		CHECK(insp_u.sprite_quads > insp_c.sprite_quads);
		CHECK(insp_r.sprite_quads > insp_c.sprite_quads);
		CHECK(insp_c.primitive_triangles == 16u);
		CHECK(insp_u.primitive_triangles == 4u);
		CHECK(insp_r.primitive_triangles == 8u);

		// Artifact double-bezel, Enchantment dotted inner border, and Saga chapter rail add quads.
		const auto insp_art = draw_inspector(artifact_card);
		const auto insp_ench = draw_inspector(enchant_card);
		rules::Permanent saga_perm;
		saga_perm.instance_id = 2;
		saga_perm.card_id = saga_card.id;
		saga_perm.saga_lore_counters = 1;
		const auto insp_saga = draw_inspector(saga_card, &saga_perm);
		CHECK(insp_art.sprite_quads > insp_c.sprite_quads);
		CHECK(insp_ench.sprite_quads > insp_c.sprite_quads);
		CHECK(insp_saga.sprite_quads > insp_c.sprite_quads);

		// Multicolor & dual-land split header bars emit extra quads compared to mono-color tiles.
		rules::CardDef mono_land =
			make_card("mono_l", rules::CardType::land, rules::CardRarity::uncommon);
		mono_land.name = dual_land.name;
		mono_land.produces_colors = {rules::ManaColor::blue};
		CHECK(draw_hand(multi_spell).sprite_quads > draw_hand(plain_common).sprite_quads);
		CHECK(draw_hand(dual_land).sprite_quads > draw_hand(mono_land).sprite_quads);
		CHECK(draw_hand(saga_card).sprite_quads > draw_hand(plain_common).sprite_quads);

		// Reactive foil shimmer: reduce_motion emits static trim (0 triangles); tilted & NaN/Inf
		// inputs verify finite clamping and tilt-dependent band clipping.
		auto draw_foil = [&](bool reduce_motion, const labrador::Vector2F& tilt)
		{
			renderer.begin_frame();
			renderer.set_view_count(1);
			{
				labrador::DrawList list = renderer.view(0);
				game::draw_foil_shimmer(list, hand_rect, 0.8f, reduce_motion, tilt);
			}
			renderer.submit();
			const labrador::RenderFrameStats stats = renderer.frame_stats();
			renderer.end_frame();
			return stats;
		};
		const auto foil_reduced = draw_foil(true, labrador::Vector2F(0.6f, -0.4f));
		const auto foil_normal = draw_foil(false, labrador::Vector2F(0.0f, 0.0f));
		const auto foil_tilted = draw_foil(false, labrador::Vector2F(0.75f, -0.5f));
		const auto foil_nan =
			draw_foil(false, labrador::Vector2F(std::numeric_limits<float>::quiet_NaN(),
												std::numeric_limits<float>::infinity()));
		CHECK(foil_reduced.primitive_triangles == 0u);
		CHECK(foil_reduced.sprite_quads == 2u);
		CHECK(foil_normal.primitive_triangles == 2u);
		CHECK(foil_normal.sprite_quads == 2u);
		CHECK(foil_tilted.primitive_triangles == 4u);
		CHECK(foil_tilted.sprite_quads == 2u);
		CHECK(foil_tilted.primitive_triangles != foil_normal.primitive_triangles);
		CHECK(foil_nan.primitive_triangles == foil_normal.primitive_triangles);
		CHECK(foil_nan.sprite_quads == foil_normal.sprite_quads);
	}
}

TEST_CASE("PointerTracker delivers sub-frame mouse clicks and same-frame up+down transitions")
{
	const labrador::Viewport viewport(0.0f, 0.0f, 288.0f, 512.0f);
	const labrador::Camera camera(0.0f, 0.0f, 1.0f);
	game::set_pointer_unwarp(nullptr, nullptr);

	SUBCASE("down and up between polls emits press then tap_released pinned to press_pos")
	{
		labrador::Mouse mouse;
		labrador::Touch touch;
		game::PointerTracker tracker;

		mouse.set_focused(true);
		mouse.on_move(labrador::Vector2I(80, 120));
		mouse.poll();
		(void)tracker.update(0.016f, mouse, touch, camera, viewport);

		mouse.on_button_down(labrador::MouseButton::left);
		mouse.on_button_up(labrador::MouseButton::left);
		mouse.poll();
		const auto frame_press = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(frame_press.pressed);
		CHECK(frame_press.held);
		CHECK_FALSE(frame_press.released);
		CHECK_FALSE(frame_press.tap_released);
		CHECK(frame_press.pos.x == doctest::Approx(80.0f));
		CHECK(frame_press.pos.y == doctest::Approx(120.0f));
		CHECK(frame_press.press_pos.x == doctest::Approx(80.0f));
		CHECK(frame_press.press_pos.y == doctest::Approx(120.0f));

		// Post-release cursor motion must not shift or cancel the sub-frame tap.
		mouse.on_move(labrador::Vector2I(250, 480));
		mouse.poll();
		const auto frame_rel = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK_FALSE(frame_rel.pressed);
		CHECK_FALSE(frame_rel.held);
		CHECK(frame_rel.released);
		CHECK(frame_rel.tap_released);
		CHECK_FALSE(frame_rel.drag_released);
		CHECK(frame_rel.pos.x == doctest::Approx(80.0f));
		CHECK(frame_rel.pos.y == doctest::Approx(120.0f));
		CHECK(frame_rel.drag_step.x == doctest::Approx(0.0f));
		CHECK(frame_rel.drag_step.y == doctest::Approx(0.0f));

		mouse.poll();
		const auto frame_idle = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK_FALSE(frame_idle.pressed);
		CHECK_FALSE(frame_idle.held);
		CHECK_FALSE(frame_idle.released);
		CHECK_FALSE(frame_idle.tap_released);
		CHECK(frame_idle.pos.x == doctest::Approx(250.0f));
		CHECK(frame_idle.pos.y == doctest::Approx(480.0f));
	}

	SUBCASE("same-frame up+down while active finishes release then delivers deferred press")
	{
		labrador::Mouse mouse;
		labrador::Touch touch;
		game::PointerTracker tracker;

		mouse.set_focused(true);
		mouse.on_move(labrador::Vector2I(50, 60));
		mouse.poll();
		(void)tracker.update(0.016f, mouse, touch, camera, viewport);

		mouse.on_button_down(labrador::MouseButton::left);
		mouse.poll();
		const auto first_down = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(first_down.pressed);

		mouse.on_button_up(labrador::MouseButton::left);
		mouse.on_move(labrador::Vector2I(140, 200));
		mouse.on_button_down(labrador::MouseButton::left);
		mouse.poll();
		const auto frame_rel = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(frame_rel.released);
		CHECK(frame_rel.tap_released);
		CHECK_FALSE(frame_rel.pressed);
		CHECK(frame_rel.pos.x == doctest::Approx(50.0f));
		CHECK(frame_rel.pos.y == doctest::Approx(60.0f));

		mouse.poll();
		const auto frame_next_down = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(frame_next_down.pressed);
		CHECK(frame_next_down.held);
		CHECK_FALSE(frame_next_down.released);
		CHECK(frame_next_down.pos.x == doctest::Approx(140.0f));
		CHECK(frame_next_down.pos.y == doctest::Approx(200.0f));
		CHECK(frame_next_down.press_pos.x == doctest::Approx(140.0f));
		CHECK(frame_next_down.press_pos.y == doctest::Approx(200.0f));

		mouse.on_button_up(labrador::MouseButton::left);
		mouse.poll();
		const auto frame_next_rel = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(frame_next_rel.released);
		CHECK(frame_next_rel.tap_released);
		CHECK(frame_next_rel.pos.x == doctest::Approx(140.0f));
		CHECK(frame_next_rel.pos.y == doctest::Approx(200.0f));
	}

	SUBCASE(
		"same-frame up+down+up while active delivers release, deferred press, and deferred release")
	{
		labrador::Mouse mouse;
		labrador::Touch touch;
		game::PointerTracker tracker;

		mouse.set_focused(true);
		mouse.on_move(labrador::Vector2I(30, 40));
		mouse.poll();
		(void)tracker.update(0.016f, mouse, touch, camera, viewport);

		mouse.on_button_down(labrador::MouseButton::left);
		mouse.poll();
		(void)tracker.update(0.016f, mouse, touch, camera, viewport);

		mouse.on_button_up(labrador::MouseButton::left);
		mouse.on_move(labrador::Vector2I(160, 240));
		mouse.on_button_down(labrador::MouseButton::left);
		mouse.on_button_up(labrador::MouseButton::left);
		mouse.poll();
		const auto frame_rel = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(frame_rel.released);
		CHECK(frame_rel.tap_released);
		CHECK_FALSE(frame_rel.pressed);
		CHECK(frame_rel.pos.x == doctest::Approx(30.0f));
		CHECK(frame_rel.pos.y == doctest::Approx(40.0f));

		mouse.poll();
		const auto frame_sub_press = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(frame_sub_press.pressed);
		CHECK(frame_sub_press.held);
		CHECK_FALSE(frame_sub_press.released);
		CHECK(frame_sub_press.pos.x == doctest::Approx(160.0f));
		CHECK(frame_sub_press.pos.y == doctest::Approx(240.0f));

		mouse.poll();
		const auto frame_sub_rel = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(frame_sub_rel.released);
		CHECK(frame_sub_rel.tap_released);
		CHECK(frame_sub_rel.pos.x == doctest::Approx(160.0f));
		CHECK(frame_sub_rel.pos.y == doctest::Approx(240.0f));

		mouse.poll();
		const auto frame_idle = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK_FALSE(frame_idle.pressed);
		CHECK_FALSE(frame_idle.held);
		CHECK_FALSE(frame_idle.released);
	}

	SUBCASE("deferred press followed immediately by release still completes tap")
	{
		labrador::Mouse mouse;
		labrador::Touch touch;
		game::PointerTracker tracker;

		mouse.set_focused(true);
		mouse.on_move(labrador::Vector2I(50, 60));
		mouse.poll();
		(void)tracker.update(0.016f, mouse, touch, camera, viewport);

		mouse.on_button_down(labrador::MouseButton::left);
		mouse.poll();
		(void)tracker.update(0.016f, mouse, touch, camera, viewport);

		mouse.on_button_up(labrador::MouseButton::left);
		mouse.on_move(labrador::Vector2I(120, 180));
		mouse.on_button_down(labrador::MouseButton::left);
		mouse.poll();
		const auto frame_rel = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(frame_rel.released);
		CHECK(frame_rel.tap_released);

		mouse.on_button_up(labrador::MouseButton::left);
		mouse.poll();
		const auto frame_press = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(frame_press.pressed);
		CHECK(frame_press.held);
		CHECK_FALSE(frame_press.released);
		CHECK(frame_press.pos.x == doctest::Approx(120.0f));
		CHECK(frame_press.pos.y == doctest::Approx(180.0f));

		mouse.poll();
		const auto frame_tap = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(frame_tap.released);
		CHECK(frame_tap.tap_released);
		CHECK(frame_tap.pos.x == doctest::Approx(120.0f));
		CHECK(frame_tap.pos.y == doctest::Approx(180.0f));
	}
}

TEST_CASE("PointerSnapshot::drag_step tracks per-frame delta separately from cumulative drag_delta")
{
	const labrador::Viewport viewport(0.0f, 0.0f, 288.0f, 512.0f);
	const labrador::Camera camera(0.0f, 0.0f, 1.0f);
	game::set_pointer_unwarp(nullptr, nullptr);

	SUBCASE("mouse drag keeps drag_step zero while held stationary past threshold")
	{
		labrador::Mouse mouse;
		labrador::Touch touch;
		game::PointerTracker tracker;

		mouse.set_focused(true);
		mouse.on_move(labrador::Vector2I(100, 200));
		mouse.poll();
		(void)tracker.update(0.016f, mouse, touch, camera, viewport);

		mouse.on_button_down(labrador::MouseButton::left);
		mouse.poll();
		const auto down = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(down.drag_step.x == doctest::Approx(0.0f));
		CHECK(down.drag_step.y == doctest::Approx(0.0f));

		mouse.on_move(labrador::Vector2I(112, 200));
		mouse.poll();
		const auto d0 = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(d0.drag_started);
		CHECK(d0.dragging);
		CHECK(d0.drag_delta.x == doctest::Approx(12.0f));
		CHECK(d0.drag_delta.y == doctest::Approx(0.0f));
		CHECK(d0.drag_step.x == doctest::Approx(12.0f));
		CHECK(d0.drag_step.y == doctest::Approx(0.0f));

		mouse.on_move(labrador::Vector2I(112, 175));
		mouse.poll();
		const auto d1 = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK_FALSE(d1.drag_started);
		CHECK(d1.dragging);
		CHECK(d1.drag_delta.x == doctest::Approx(12.0f));
		CHECK(d1.drag_delta.y == doctest::Approx(-25.0f));
		CHECK(d1.drag_step.x == doctest::Approx(0.0f));
		CHECK(d1.drag_step.y == doctest::Approx(-25.0f));

		mouse.poll();
		const auto still = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(still.dragging);
		CHECK(still.drag_delta.x == doctest::Approx(12.0f));
		CHECK(still.drag_delta.y == doctest::Approx(-25.0f));
		CHECK(still.drag_step.x == doctest::Approx(0.0f));
		CHECK(still.drag_step.y == doctest::Approx(0.0f));

		mouse.on_move(labrador::Vector2I(118, 170));
		mouse.on_button_up(labrador::MouseButton::left);
		mouse.poll();
		const auto rel = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(rel.drag_released);
		CHECK(rel.drag_delta.x == doctest::Approx(18.0f));
		CHECK(rel.drag_delta.y == doctest::Approx(-30.0f));
		CHECK(rel.drag_step.x == doctest::Approx(6.0f));
		CHECK(rel.drag_step.y == doctest::Approx(-5.0f));
	}

	SUBCASE("touch drag reports per-frame drag_step and cumulative drag_delta")
	{
		labrador::Mouse mouse;
		labrador::Touch touch;
		game::PointerTracker tracker;

		touch.set_focused(true);
		touch.poll();
		(void)tracker.update(0.016f, mouse, touch, camera, viewport);

		touch.on_down(7u, labrador::Vector2I(60, 400));
		touch.poll();
		(void)tracker.update(0.016f, mouse, touch, camera, viewport);

		touch.on_move(7u, labrador::Vector2I(60, 388));
		touch.poll();
		const auto t0 = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(t0.drag_started);
		CHECK(t0.drag_delta.y == doctest::Approx(-12.0f));
		CHECK(t0.drag_step.y == doctest::Approx(-12.0f));

		touch.poll();
		const auto t_still = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(t_still.dragging);
		CHECK(t_still.drag_delta.y == doctest::Approx(-12.0f));
		CHECK(t_still.drag_step.x == doctest::Approx(0.0f));
		CHECK(t_still.drag_step.y == doctest::Approx(0.0f));

		touch.on_move(7u, labrador::Vector2I(70, 370));
		touch.poll();
		const auto t1 = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(t1.dragging);
		CHECK(t1.drag_delta.x == doctest::Approx(10.0f));
		CHECK(t1.drag_delta.y == doctest::Approx(-30.0f));
		CHECK(t1.drag_step.x == doctest::Approx(10.0f));
		CHECK(t1.drag_step.y == doctest::Approx(-18.0f));

		touch.on_up(7u, labrador::Vector2I(70, 370));
		touch.poll();
		const auto t_rel = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(t_rel.drag_released);
		CHECK(t_rel.drag_delta.x == doctest::Approx(10.0f));
		CHECK(t_rel.drag_delta.y == doctest::Approx(-30.0f));
		CHECK(t_rel.drag_step.x == doctest::Approx(0.0f));
		CHECK(t_rel.drag_step.y == doctest::Approx(0.0f));
	}
}

TEST_CASE("effective_tap_released and effective_tap_pos honor tap_only_mode")
{
	game::PointerSnapshot idle;
	idle.pos = labrador::Vector2F(40.0f, 50.0f);
	idle.press_pos = labrador::Vector2F(10.0f, 20.0f);
	CHECK_FALSE(game::effective_tap_released(idle, false));
	CHECK_FALSE(game::effective_tap_released(idle, true));
	CHECK(game::effective_tap_pos(idle, false).x == doctest::Approx(40.0f));
	CHECK(game::effective_tap_pos(idle, true).x == doctest::Approx(40.0f));

	game::PointerSnapshot clean_tap;
	clean_tap.released = true;
	clean_tap.tap_released = true;
	clean_tap.pos = labrador::Vector2F(22.0f, 33.0f);
	clean_tap.press_pos = labrador::Vector2F(19.0f, 30.0f);
	CHECK(game::effective_tap_released(clean_tap, false));
	CHECK(game::effective_tap_released(clean_tap, true));
	CHECK(game::effective_tap_pos(clean_tap, false).x == doctest::Approx(22.0f));
	CHECK(game::effective_tap_pos(clean_tap, false).y == doctest::Approx(33.0f));
	CHECK(game::effective_tap_pos(clean_tap, true).x == doctest::Approx(22.0f));
	CHECK(game::effective_tap_pos(clean_tap, true).y == doctest::Approx(33.0f));

	game::PointerSnapshot drifted_drag;
	drifted_drag.released = true;
	drifted_drag.drag_released = true;
	drifted_drag.tap_released = false;
	drifted_drag.pos = labrador::Vector2F(90.0f, 140.0f);
	drifted_drag.press_pos = labrador::Vector2F(20.0f, 30.0f);
	CHECK_FALSE(game::effective_tap_released(drifted_drag, false));
	CHECK(game::effective_tap_released(drifted_drag, true));
	CHECK(game::effective_tap_pos(drifted_drag, false).x == doctest::Approx(90.0f));
	CHECK(game::effective_tap_pos(drifted_drag, false).y == doctest::Approx(140.0f));
	CHECK(game::effective_tap_pos(drifted_drag, true).x == doctest::Approx(20.0f));
	CHECK(game::effective_tap_pos(drifted_drag, true).y == doctest::Approx(30.0f));
}

TEST_CASE("ScreenTransition Bayer dither mode transitions cleanly and respects reduce_motion")
{
	game::ScreenTransition tr;
	CHECK(tr.style() == game::TransitionStyle::bayer_dither);

	tr.start_fade_out(labrador::Colour::black, 0.20f, false, game::TransitionStyle::bayer_dither);
	CHECK(tr.active());
	CHECK(tr.style() == game::TransitionStyle::bayer_dither);
	tr.update(0.10f, false);
	CHECK(tr.alpha() == doctest::Approx(0.50f));

	labrador::RenderResources resources;
	labrador::Renderer renderer;
	labrador::FontHandle mono_font;
	labrador::FontHandle small_font;
	if (try_init_null_renderer(renderer, resources, mono_font, small_font))
	{
		renderer.begin_frame();
		renderer.set_view_count(1);
		{
			labrador::DrawList list = renderer.view(0);
			tr.draw(list, 288.0f, 512.0f, false);
			tr.draw(list, 288.0f, 512.0f, true);
		}
		renderer.submit();
		renderer.end_frame();
	}

	tr.set_style(game::TransitionStyle::fade);
	CHECK(tr.style() == game::TransitionStyle::fade);
	tr.update(0.10f, true);
	CHECK_FALSE(tr.active());
	CHECK(tr.finished_fade_out());
}

TEST_CASE("AudioManager PolyBLEP synthesis bank and combo pitch escalation bounds")
{
	labrador::AudioDevice device;
	labrador::AudioResources resources;
	game::AudioManager audio;
	audio.init(&device, &resources);
	audio.apply_settings(0.8f, 0.5f, false, false);
	audio.notify_user_gesture();

	// Rapid combo-eligible SFX should escalate pitch safely within bounds without throwing.
	for (int i = 0; i < 12; ++i)
	{
		CHECK_NOTHROW(audio.play_sfx(game::SfxId::card_draw, 0.6f, 0.0f));
		audio.update(0.05f);
	}
	CHECK_NOTHROW(audio.play_sfx(game::SfxId::counter_shatter, 0.9f, 0.0f));
	audio.reset_sfx_combo();
	audio.update(1.3f);
	CHECK_NOTHROW(audio.play_sfx(game::SfxId::card_draw, 0.6f, 0.0f));
}

TEST_CASE("DynamicGlyphAtlas seeds 102 baseline glyphs, bakes >150 code points, handles fallback "
		  "gracefully, and respects max_dynamic_glyphs")
{
	game::DynamicGlyphAtlas atlas;
	CHECK(atlas.glyph_count() == 102u);
	CHECK_FALSE(atlas.needs_rebake());
	CHECK(atlas.contains_requested(U' '));
	CHECK(atlas.contains_requested(U'~'));
	CHECK(atlas.contains_requested(160u));
	CHECK(atlas.contains_requested(168u));
	CHECK(atlas.contains_requested(176u));
	CHECK(atlas.contains_requested(184u));
	CHECK(atlas.contains_requested(305u));
	CHECK(atlas.contains_requested(0x2018u));
	CHECK(atlas.contains_requested(0x2019u));

	// Record Latin Extended, Greek, Cyrillic, Kana, and CJK (>150 total code points).
	atlas.record_codepoints("\xC3\x80\xC3\x89\xC3\x8E\xC3\x95\xC3\x9C\xC3\xB1\xC3\x9F\xC3\xA7"
							"\xC4\x9F\xC4\xB1\xC5\x9F\xC5\xBE");				 // ÀÉÎÕÜñßçğışž
	atlas.record_codepoints("\xCE\x91\xCE\x92\xCE\x93\xCE\x94\xCE\x95\xCE\xA9"); // ΑΒΓΔΕΩ
	atlas.record_codepoints("\xD0\x90\xD0\x91\xD0\x92\xD0\x93\xD0\x94\xD0\x95\xD0\x96\xD0\xAF");
	atlas.record_codepoints("\xE3\x81\x82\xE3\x81\x84\xE3\x81\x86\xE3\x81\x88\xE3\x81\x8A");
	atlas.record_codepoints("\xE6\xBC\xA2\xE5\xAD\x97\xE4\xB8\x96\xE7\x95\x8C");
	// Control chars and non-BMP scalars must be ignored without corrupting count.
	const std::size_t before_ignored = atlas.glyph_count();
	atlas.record_codepoints("\n\r\t\xF0\x9F\x98\x80");
	CHECK(atlas.glyph_count() == before_ignored);
	CHECK(atlas.glyph_count() > 130u);
	// Add extra distinct BMP code points so total exceeds 150.
	for (char32_t cp = 0x00C0u; cp < 0x00E0u; ++cp)
	{
		std::string s;
		labrador::append_utf8(s, cp);
		atlas.record_codepoints(s);
	}
	CHECK(atlas.glyph_count() > 150u);
	CHECK(atlas.needs_rebake());

	// Also verify collect_pack_codepoints pulls unseen code points from PackData.
	world::PackData pack;
	pack.display_name = "Pack \xCE\x9B";
	rules::CardDef card;
	card.id = "c1";
	card.name = "Rune \xCE\xA3";
	card.rules_text = "Draw \xCE\x94";
	pack.cards.push_back(card);
	atlas.collect_pack_codepoints(pack);
	CHECK(atlas.contains_requested(0x039Bu)); // Λ
	CHECK(atlas.contains_requested(0x03A3u)); // Σ
	CHECK(atlas.contains_requested(0x0394u)); // Δ

	SUBCASE("max_dynamic_glyphs cap is enforced at 2048")
	{
		game::DynamicGlyphAtlas capped;
		std::string many;
		for (char32_t cp = 0x0400u; cp < 0x0E00u; ++cp)
		{
			labrador::append_utf8(many, cp);
		}
		capped.record_codepoints(many);
		CHECK(capped.glyph_count() == game::DynamicGlyphAtlas::max_dynamic_glyphs);
	}

	SUBCASE("rebake_if_dirty bakes bundled ui_mono.ttf into standard and custom slots")
	{
		labrador::RenderResources resources;
		labrador::Renderer renderer;
		labrador::FontHandle mono_font;
		labrador::FontHandle small_font;
		if (!try_init_null_renderer(renderer, resources, mono_font, small_font))
		{
			MESSAGE("[SKIP-NON-NULL] Skipping null-renderer DynamicGlyphAtlas bake check");
			return;
		}

		const std::filesystem::path ttf_path =
			std::filesystem::path(MANACLUB_DEMO_PACK_DIR).parent_path().parent_path() / "fonts" /
			"ui_mono.ttf";
		REQUIRE(atlas.load_primary_font(labrador::path_to_utf8(ttf_path)));
		CHECK(atlas.has_primary_font());

		// Corrupt fallback buffer must fail gracefully without aborting primary bake.
		CHECK(atlas.load_fallback_bytes({0x00u, 0x01u, 0x02u, 0x03u}));
		CHECK(atlas.has_fallback_font());

		resources.add_font("ui_mono", make_drawable_test_font(resources.white_texture(), 6, 10));
		const labrador::FontHandle ui_mono_handle = resources.resolve_sprite_font("ui_mono");
		game::UiFontScaleMap map;
		map.mono_fonts[0] = ui_mono_handle;

		CHECK(atlas.rebake_if_dirty(renderer, resources, map, 12.0f));
		CHECK_FALSE(atlas.needs_rebake());
		CHECK(atlas.last_baked_glyph_count() >= 95u);

		const labrador::Font* baked = resources.font(ui_mono_handle);
		REQUIRE(baked != nullptr);
		CHECK(baked->contains(U'A'));
		CHECK(baked->contains(U'?'));
		CHECK(baked->contains(U'\u2018'));
		CHECK(baked->contains(U'\u2019'));
		// ui_mono.ttf does not contain CJK glyphs; stand-in '?' must prevent throws.
		CHECK_FALSE(baked->contains(0x6F22u));
		CHECK(baked->drawn(0x6F22u).character == U'?');

		// Calling again while clean is a no-op.
		CHECK_FALSE(atlas.rebake_if_dirty(renderer, resources, map, 12.0f));

		// Custom handle->name override rebakes under non-standard resource name.
		atlas.set_font_slot_name(small_font, "w3c_small");
		atlas.clear_fallback_font();
		atlas.record_codepoints("\xC3\xB6"); // ö
		CHECK(atlas.needs_rebake());
		game::UiFontScaleMap custom_map;
		custom_map.small_fonts[0] = small_font;
		CHECK(atlas.rebake_if_dirty(renderer, resources, custom_map, 12.0f));
		CHECK_FALSE(atlas.needs_rebake());
		REQUIRE(resources.font(small_font) != nullptr);
		CHECK(resources.font(small_font)->contains(U'A'));
		CHECK(resources.font(small_font)->contains(U'?'));
	}
}

TEST_CASE("wrap_utf8_text wraps unspaced CJK safely on code point boundaries")
{
	std::vector<labrador::Glyph> glyphs;
	auto push_glyph = [&](char32_t cp, int w)
	{
		labrador::Glyph g;
		g.character = cp;
		g.subrect = labrador::RectangleI(0, 0, w, 12);
		glyphs.push_back(g);
	};
	for (char32_t cp = 32; cp <= 126; ++cp)
	{
		push_glyph(cp, 6);
	}
	const std::array<char32_t, 9> cjk_cps = {
		0x6F22u, 0x5B57u, 0x30C6u, 0x30B9u, 0x30C8u, 0x4E16u, 0x754Cu, 0x65E5u, 0x672Cu,
	};
	for (const char32_t cp : cjk_cps)
	{
		push_glyph(cp, 10);
	}
	auto font =
		std::make_unique<labrador::Font>(labrador::TextureHandle{}, std::move(glyphs), 12.0f);
	font->set_stand_in('?');

	labrador::RenderResources resources;
	resources.add_font("cjk_test", std::move(font));
	const labrador::FontHandle fh = resources.resolve_sprite_font("cjk_test");

	const std::string cjk_text =
		"\xE6\xBC\xA2\xE5\xAD\x97\xE3\x83\x86\xE3\x82\xB9\xE3\x83\x88\xE4\xB8\x96\xE7\x95\x8C"
		"\xE6\x97\xA5\xE6\x9C\xAC";
	const std::string wrapped = game::wrap_utf8_text(resources, fh, cjk_text, 30.0f, 1.0f);
	CHECK(is_valid_utf8_prefix_of_codepoints(wrapped));
	CHECK(strip_whitespace_and_newlines(wrapped) == cjk_text);
	const std::vector<std::string> lines = split_lines(wrapped);
	REQUIRE(lines.size() == 3u);
	for (const std::string& line : lines)
	{
		CHECK(game::measure_ui_text(resources, fh, line, 1.0f).x <= 30.001f);
	}

	const std::string mixed = "Hi " + cjk_text;
	const std::string wrapped_mixed = game::wrap_utf8_text(resources, fh, mixed, 30.0f, 1.0f);
	CHECK(is_valid_utf8_prefix_of_codepoints(wrapped_mixed));
	CHECK(strip_whitespace_and_newlines(wrapped_mixed) == strip_whitespace_and_newlines(mixed));
	for (const std::string& line : split_lines(wrapped_mixed))
	{
		CHECK(game::measure_ui_text(resources, fh, line, 1.0f).x <= 30.001f);
	}
}

TEST_CASE("normalize_ui_punctuation preserves native glyphs when active font contains them")
{
	std::vector<labrador::Glyph> glyphs;
	for (char32_t cp : {U'A', U'?', U'\u2018', U'\u2019', U'\u2014', U'\u2026'})
	{
		labrador::Glyph g;
		g.character = cp;
		g.subrect = labrador::RectangleI(0, 0, 6, 10);
		glyphs.push_back(g);
	}
	labrador::Font rich_font(labrador::TextureHandle{}, std::move(glyphs), 10.0f);
	rich_font.set_stand_in('?');

	const std::string input = "\xE2\x80\x98"
							  "A"
							  "\xE2\x80\x99"
							  "\xE2\x80\x94"
							  "\xE2\x80\xA6";
	std::string scratch;
	CHECK(game::normalize_ui_punctuation(input, scratch, &rich_font) == input);
	CHECK(game::normalize_ui_punctuation(input, scratch, nullptr) == "'A'--...");
}

TEST_CASE("UiThemeContext and ScopedUiThemeContext isolate state, restore cleanly, and delegate "
		  "legacy accessors")
{
	ScopedAllAccessibilityFlags scoped_a11y;
	game::set_colorblind_mode(false);
	game::set_high_contrast_mode(false);
	game::set_large_text_mode(false);

	const auto lookup = [](const world::LocaleTable*, std::string_view key,
						   std::string_view fallback) -> std::string_view
	{
		if (key == "ui.ok")
		{
			return "OK!";
		}
		return fallback;
	};

	auto unwarp = [](const labrador::Vector2F& pt, const void*) -> labrador::Vector2F
	{ return labrador::Vector2F(pt.x + 5.0f, pt.y + 7.0f); };

	CHECK_FALSE(game::get_ui_theme_context().colorblind);
	CHECK_FALSE(game::get_ui_theme_context().high_contrast);
	CHECK_FALSE(game::get_ui_theme_context().large_text);
	CHECK(game::get_ui_theme_context().tr("ui.ok", "Fallback") == "Fallback");

	{
		game::UiThemeContext inner = game::get_ui_theme_context();
		inner.colorblind = true;
		inner.high_contrast = true;
		inner.large_text = true;
		inner.reduce_motion = true;
		inner.active_mood_id = "ember";
		inner.string_lookup = lookup;
		inner.pointer_unwarp = unwarp;

		game::ScopedUiThemeContext guard(inner);
		CHECK(game::colorblind_mode());
		CHECK(game::high_contrast_mode());
		CHECK(game::large_text_mode());
		CHECK(game::get_ui_theme_context().reduce_motion);
		CHECK(game::get_ui_theme_context().active_mood_id == "ember");
		CHECK(game::get_ui_theme_context().tr("ui.ok", "Fallback") == "OK!");
		CHECK(game::get_ui_theme_context().tr("ui.missing", "Fallback") == "Fallback");

		const labrador::Viewport vp(0.0f, 0.0f, 288.0f, 512.0f);
		const labrador::Camera cam(0.0f, 0.0f, 1.0f);
		const labrador::Vector2F pt =
			game::screen_to_world(labrador::Vector2F(10.0f, 20.0f), cam, vp);
		CHECK(pt.x == doctest::Approx(15.0f));
		CHECK(pt.y == doctest::Approx(27.0f));

		// Nested scope overrides and restores back to inner.
		{
			game::UiThemeContext nested = game::get_ui_theme_context();
			nested.active_mood_id = "frost";
			game::ScopedUiThemeContext nested_guard(nested);
			game::set_colorblind_mode(false);
			CHECK_FALSE(game::get_ui_theme_context().colorblind);
			CHECK(game::get_ui_theme_context().active_mood_id == "frost");
		}
		CHECK(game::colorblind_mode());
		CHECK(game::get_ui_theme_context().active_mood_id == "ember");
	}

	CHECK_FALSE(game::colorblind_mode());
	CHECK_FALSE(game::high_contrast_mode());
	CHECK_FALSE(game::large_text_mode());
	CHECK_FALSE(game::get_ui_theme_context().reduce_motion);
	CHECK(game::get_ui_theme_context().active_mood_id.empty());
	CHECK(game::get_ui_theme_context().tr("ui.ok", "Fallback") == "Fallback");

	// Legacy setter delegates into active context.
	game::set_high_contrast_mode(true);
	CHECK(game::get_ui_theme_context().high_contrast);
	game::set_high_contrast_mode(false);
}

TEST_CASE("FixedText formats strings and integers without heap allocation and truncates safely")
{
	game::FixedText<16> ft;
	CHECK(ft.empty());
	CHECK(ft.size() == 0u);
	CHECK(ft.capacity() == 15u);
	CHECK(std::string_view(ft.c_str()).empty());

	CHECK(ft.append("HP:"));
	CHECK(ft.append_int(-42));
	CHECK(ft.append('/'));
	CHECK(ft.append_uint(123u));
	CHECK(ft.view() == "HP:-42/123");
	CHECK(std::string_view(ft.c_str()) == "HP:-42/123");

	// Truncation leaves buffer safely NUL-terminated.
	CHECK_FALSE(ft.append("0123456789"));
	CHECK(ft.size() == 15u);
	CHECK(ft.c_str()[15] == '\0');
	CHECK(ft.view() == "HP:-42/12301234");

	// Failed integer append leaves existing content intact.
	CHECK_FALSE(ft.append_uint(999u));
	CHECK(ft.view() == "HP:-42/12301234");

	ft.clear();
	CHECK(ft.empty());
	CHECK(game::FixedText<64>::from_int(-7).view() == "-7");
	CHECK(game::FixedText<64>::from_uint(987654u).view() == "987654");
}

TEST_CASE("DynamicGlyphAtlas scans M13 fields and replaces codepoints without monotonic growth")
{
	game::DynamicGlyphAtlas atlas;
	world::PackData pack_a;
	pack_a.display_name = "Pack A";

	rules::CardDef card;
	card.id = "dfc_test";
	card.name = "Front";
	rules::CardFaceDef back;
	back.name = "\xCE\xB1"
				"Back";
	back.rules_text = "\xCE\xB2"
					  "Rules";
	back.flavor_text = "\xCE\xB3"
					   "Flavor";
	back.subtypes.push_back("\xCE\xB4"
							"Type");
	rules::ActivatedAbilityDef ab;
	ab.label = "\xCE\xB5"
			   "Ability";
	back.activated_abilities.push_back(ab);
	card.back_face = back;
	pack_a.cards.push_back(card);

	world::QuestDef quest;
	world::QuestChoiceDef qc;
	qc.label = "\xCE\xB6"
			   "Choice";
	qc.summary = "\xCE\xB7"
				 "Summary";
	quest.choices.push_back(qc);
	pack_a.quests.push_back(quest);

	world::SpireRelicDef relic;
	relic.name = "\xCE\xB8"
				 "Relic";
	relic.description = "\xCE\xB9"
						"Desc";
	pack_a.spire_relics.push_back(relic);

	world::SpireEncounterDef enc;
	enc.name = "\xCE\xBA"
			   "Enc";
	enc.title = "\xCE\xBB"
				"Title";
	pack_a.spire_encounters.push_back(enc);

	world::BeatSheetDef sheet;
	world::BeatStepDef step;
	step.speaker_name = "\xCE\xBC"
						"Speaker";
	step.line = "\xCE\xBD"
				"Line";
	world::BeatChoiceDef bc;
	bc.label = "\xCE\xBE"
			   "Label";
	bc.response_line = "\xCE\xBF"
					   "Reply";
	step.choices.push_back(bc);
	sheet.steps.push_back(step);
	pack_a.beat_sheets.push_back(sheet);

	world::LocaleManifestEntry loc_entry;
	loc_entry.code = "el";
	loc_entry.display_name = "\xCF\x80"
							 "Locale";
	pack_a.locale_entries.push_back(loc_entry);

	atlas.replace_pack_codepoints(pack_a);
	for (char32_t cp = 0x03B1u; cp <= 0x03C0u; ++cp)
	{
		CHECK(atlas.contains_requested(cp));
	}

	// Switching to a pack without Greek codepoints must prune stale glyphs.
	world::PackData pack_b;
	pack_b.display_name = "Pack B";
	atlas.replace_pack_codepoints(pack_b);
	CHECK_FALSE(atlas.contains_requested(static_cast<char32_t>(0x03B1u)));
	CHECK_FALSE(atlas.contains_requested(static_cast<char32_t>(0x03C0u)));
	CHECK(atlas.glyph_count() == game::DynamicGlyphAtlas::baseline_codepoints().size());
}
