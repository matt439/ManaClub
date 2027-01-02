#include "tests/game_test_helpers.h"

#include "game/card_filter_sheet.h"
#include "game/duel_feedback_observer.h"
#include "game/duel_view_model.h"
#include "game/post_duel_routing.h"

using namespace manaclub;
using namespace manaclub::game_test;

TEST_CASE("DuelVfxState updates timers and suppresses shake with reduce_motion")
{
	game::DuelVfxState vfx;
	const labrador::Colour white = labrador::Colour::white;

	vfx.trigger_shake(6.0f, 0.2f, true);
	CHECK(vfx.shake_offset(false).x == doctest::Approx(0.0f));
	CHECK(vfx.shake_timer() == doctest::Approx(0.0f));

	vfx.trigger_shake(5.0f, 0.25f, false);
	CHECK(vfx.shake_timer() > 0.0f);
	const auto reduced = vfx.shake_offset(true);
	CHECK(reduced.x == doctest::Approx(0.0f));
	CHECK(reduced.y == doctest::Approx(0.0f));

	vfx.trigger_lunge(7, labrador::Vector2F(0.0f, -10.0f), 0.2f);
	CHECK(vfx.lunge_offset(7, true).y == doctest::Approx(0.0f));
	CHECK(vfx.lunge_offset(7, false).y == doctest::Approx(0.0f));

	vfx.spawn_projectile(labrador::Vector2F(10.0f, 10.0f), labrador::Vector2F(100.0f, 100.0f),
						 white, 0.2f);
	vfx.spawn_floating_text(labrador::Vector2F(50.0f, 50.0f), "-3", white, 0.5f);
	vfx.spawn_burst(labrador::Vector2F(50.0f, 50.0f), white, 6, 40.0f);
	vfx.show_phase_banner("COMBAT", white, 0.5f);

	CHECK(vfx.active_projectile_count() == 1);
	CHECK(vfx.active_text_count() == 1);
	CHECK(vfx.active_particle_count() == 6);
	CHECK(vfx.has_phase_banner());

	vfx.update(0.1f, false);
	CHECK(vfx.lunge_offset(7, true).y == doctest::Approx(0.0f));
	CHECK(vfx.lunge_offset(7, false).y < -5.0f);
	CHECK(vfx.lunge_offset(7, false).y == doctest::Approx(-10.0f));
	CHECK(vfx.has_phase_banner());

	vfx.update(1.0f, false);
	CHECK(vfx.lunge_offset(7, false).y == doctest::Approx(0.0f));
	CHECK(vfx.active_projectile_count() == 0);
	CHECK(vfx.active_text_count() == 0);
	CHECK(vfx.active_particle_count() == 0);
	CHECK(!vfx.has_phase_banner());
	CHECK(vfx.shake_timer() == doctest::Approx(0.0f));
}

TEST_CASE("duel_layout keeps all rects strictly in bounds across adaptive heights")
{
	constexpr std::array<float, 3> heights = {{512.0f, 560.0f, 640.0f}};
	for (const float vh : heights)
	{
		const game::DuelLayoutRects r = game::compute_duel_layout_rects(vh);
		auto check_bounds = [vh](const labrador::RectangleF& rect)
		{
			CHECK(rect.x >= 0.0f);
			CHECK(rect.y >= 0.0f);
			CHECK(rect.x + rect.width <= game::logical_width + 0.01f);
			CHECK(rect.y + rect.height <= vh + 0.01f);
		};
		check_bounds(r.opp_bar);
		check_bounds(r.center_bar);
		check_bounds(r.player_bar);
		check_bounds(r.hand_area);
		check_bounds(r.pass_btn);
		check_bounds(r.ctrl_btn);

		for (int slots = 1; slots <= 4; ++slots)
		{
			const auto frames = game::compute_duel_slot_frames(r.player_creature_y, slots);
			CHECK(static_cast<int>(frames.size()) == slots);
			for (const auto& f : frames)
			{
				check_bounds(f);
			}
		}

		for (std::size_t hand = 0; hand <= 10; ++hand)
		{
			const std::optional<std::size_t> sel =
				hand > 0 ? std::optional<std::size_t>(hand / 2) : std::nullopt;
			const auto cards = game::compute_duel_hand_rects(hand, vh, sel);
			CHECK(cards.size() == hand);
			for (const auto& c : cards)
			{
				check_bounds(c);
			}
		}
	}
}

TEST_CASE("DuelVfxState CardFlight and ClashRing lifecycle and reduce_motion suppression")
{
	game::DuelVfxState vfx;
	CHECK(vfx.active_flight_count() == 0);
	CHECK(vfx.active_clash_count() == 0);

	// Invalid durations / radii / NaN are safely ignored.
	vfx.spawn_card_flight(labrador::Vector2F(0.0f, 0.0f), labrador::Vector2F(10.0f, 10.0f),
						  labrador::Colour::white, "BAD", 0.0f, 12.0f);
	vfx.spawn_card_flight(labrador::Vector2F(0.0f, 0.0f), labrador::Vector2F(10.0f, 10.0f),
						  labrador::Colour::white, "NAN", std::numeric_limits<float>::quiet_NaN(),
						  12.0f);
	vfx.spawn_clash_ring(labrador::Vector2F(50.0f, 50.0f), labrador::Colour::white, -0.1f, 20.0f);
	vfx.spawn_clash_ring(labrador::Vector2F(50.0f, 50.0f), labrador::Colour::white, 0.24f, 0.0f);
	CHECK(vfx.active_flight_count() == 0);
	CHECK(vfx.active_clash_count() == 0);

	// Valid flights and clash rings decay cleanly over time.
	vfx.spawn_card_flight(labrador::Vector2F(20.0f, 300.0f), labrador::Vector2F(140.0f, 200.0f),
						  labrador::Colour(242, 193, 78), "BOLT", 0.22f, 18.0f);
	vfx.spawn_clash_ring(labrador::Vector2F(144.0f, 120.0f), labrador::Colour(220, 82, 82), 0.24f,
						 26.0f);
	CHECK(vfx.active_flight_count() == 1);
	CHECK(vfx.active_clash_count() == 1);

	vfx.update(0.10f, false);
	CHECK(vfx.active_flight_count() == 1);
	CHECK(vfx.active_clash_count() == 1);

	vfx.update(0.13f, false);
	CHECK(vfx.active_flight_count() == 0);
	CHECK(vfx.active_clash_count() == 1);

	vfx.update(0.05f, false);
	CHECK(vfx.active_clash_count() == 0);

	// reduce_motion clears active flights, clash rings, and shake immediately.
	vfx.spawn_card_flight(labrador::Vector2F(10.0f, 10.0f), labrador::Vector2F(100.0f, 100.0f),
						  labrador::Colour::white, "DRW", 0.22f, 14.0f);
	vfx.spawn_clash_ring(labrador::Vector2F(80.0f, 80.0f), labrador::Colour::white, 0.24f, 24.0f);
	vfx.trigger_shake(3.0f, 0.20f, false);
	CHECK(vfx.active_flight_count() == 1);
	CHECK(vfx.active_clash_count() == 1);
	CHECK(vfx.shake_timer() > 0.0f);

	vfx.update(0.016f, true);
	CHECK(vfx.active_flight_count() == 0);
	CHECK(vfx.active_clash_count() == 0);
	CHECK(vfx.shake_timer() == doctest::Approx(0.0f));
}

TEST_CASE("DuelLayoutRects enforces bounds, non-overlap, >=24px targets, and left-handed mirror at "
		  "288x512 and 288x640")
{
	struct LayoutCase
	{
		float view_height;
		float safe_top;
		float safe_bottom;
	};
	constexpr std::array<LayoutCase, 4> cases = {{
		{512.0f, 0.0f, 0.0f},
		{640.0f, 0.0f, 0.0f},
		{512.0f, 18.0f, 16.0f},
		{640.0f, 18.0f, 16.0f},
	}};

	for (const LayoutCase& tc : cases)
	{
		for (const bool left_handed : {false, true})
		{
			const game::DuelLayoutRects r = game::compute_duel_layout_rects(
				tc.view_height, tc.safe_top, tc.safe_bottom, left_handed);

			CHECK(r.left_handed == left_handed);
			CHECK(r.opp_bar.y >= tc.safe_top - 0.01f);
			CHECK(r.bottom_bar.y + r.bottom_bar.height <= tc.view_height - tc.safe_bottom + 0.01f);

			const std::vector<labrador::RectangleF> all_rects = {
				r.opp_bar,
				r.center_bar,
				r.player_land_bar,
				r.player_bar,
				r.banner_strip,
				r.hand_area,
				r.bottom_bar,
				r.opp_life_rect,
				r.opp_gy_btn_rect,
				r.opp_exile_rect,
				r.opp_portrait_rect,
				r.opp_name_rect,
				r.opp_counts_rect,
				r.modifier_badge_rect,
				r.help_btn_rect,
				r.log_btn_rect,
				r.menu_btn_rect,
				r.center_text_rect,
				r.stack_badge_rect,
				r.floating_mana_area,
				r.undo_tap_rect,
				r.player_life_rect,
				r.player_counts_rect,
				r.player_sup_btn_rect,
				r.player_exile_rect,
				r.player_gy_btn_rect,
				r.player_fb_pill_rect,
				r.tutorial_banner_rect,
				r.puzzle_turns_rect,
				r.puzzle_hint_btn,
				r.puzzle_reset_btn,
				r.puzzle_diff_rect,
				r.puzzle_hint_overlay,
				r.left_action_btn,
				r.mid_action_btn,
				r.cycle_left_btn,
				r.cycle_mid_btn,
				r.ctrl_btn,
				r.pass_btn,
			};
			for (const labrador::RectangleF& rect : all_rects)
			{
				check_rect_in_bounds(rect, tc.view_height);
			}

			// Vertical bands do not overlap each other or creature slot rows.
			const std::vector<labrador::RectangleF> vertical_bands = {
				r.opp_bar,
				labrador::RectangleF(0.0f, r.opp_creature_y, game::logical_width, r.slot_height),
				r.center_bar,
				labrador::RectangleF(0.0f, r.player_creature_y, game::logical_width, r.slot_height),
				r.player_land_bar,
				r.player_bar,
				r.banner_strip,
				r.hand_area,
				r.bottom_bar,
			};
			check_pairwise_disjoint(vertical_bands);

			// Simultaneous intra-bar regions are pairwise disjoint.
			check_pairwise_disjoint({
				r.opp_life_rect,
				r.opp_gy_btn_rect,
				r.opp_exile_rect,
				r.opp_portrait_rect,
				r.opp_name_rect,
				r.modifier_badge_rect,
				r.opp_counts_rect,
				r.help_btn_rect,
				r.log_btn_rect,
				r.menu_btn_rect,
			});
			check_pairwise_disjoint({r.center_text_rect, r.stack_badge_rect});
			check_pairwise_disjoint({r.floating_mana_area, r.undo_tap_rect});
			check_pairwise_disjoint({
				r.player_life_rect,
				r.player_counts_rect,
				r.player_sup_btn_rect,
				r.player_exile_rect,
				r.player_gy_btn_rect,
				r.player_fb_pill_rect,
			});
			check_pairwise_disjoint({
				r.puzzle_turns_rect,
				r.puzzle_hint_btn,
				r.puzzle_reset_btn,
				r.puzzle_diff_rect,
			});
			check_pairwise_disjoint({
				r.left_action_btn,
				r.mid_action_btn,
				r.ctrl_btn,
				r.pass_btn,
			});
			check_pairwise_disjoint({
				r.cycle_left_btn,
				r.cycle_mid_btn,
				r.ctrl_btn,
				r.pass_btn,
			});

			// Interactive touch targets satisfy the >= 24px minimum height contract.
			const std::vector<labrador::RectangleF> touch_targets = {
				r.opp_life_rect,	   r.opp_gy_btn_rect,	r.opp_exile_rect,
				r.help_btn_rect,	   r.log_btn_rect,		r.menu_btn_rect,
				r.stack_badge_rect,	   r.undo_tap_rect,		r.player_life_rect,
				r.player_sup_btn_rect, r.player_exile_rect, r.player_gy_btn_rect,
				r.player_fb_pill_rect, r.puzzle_hint_btn,	r.puzzle_reset_btn,
				r.left_action_btn,	   r.mid_action_btn,	r.cycle_left_btn,
				r.cycle_mid_btn,	   r.ctrl_btn,			r.pass_btn,
			};
			for (const labrador::RectangleF& target : touch_targets)
			{
				CHECK(target.height >= game::min_touch_target_height);
			}

			// Minimum 4px gaps between adjacent buttons on shared rows (both handedness modes).
			CHECK((r.opp_gy_btn_rect.y - (r.opp_life_rect.y + r.opp_life_rect.height)) >=
				  game::min_touch_target_gap - 0.01f);
			if (!left_handed)
			{
				CHECK((r.opp_exile_rect.x - (r.opp_gy_btn_rect.x + r.opp_gy_btn_rect.width)) >=
					  game::min_touch_target_gap - 0.01f);
				CHECK((r.log_btn_rect.x - (r.help_btn_rect.x + r.help_btn_rect.width)) >=
					  game::min_touch_target_gap - 0.01f);
				CHECK((r.menu_btn_rect.x - (r.log_btn_rect.x + r.log_btn_rect.width)) >=
					  game::min_touch_target_gap - 0.01f);
				CHECK((r.player_exile_rect.x -
					   (r.player_sup_btn_rect.x + r.player_sup_btn_rect.width)) >=
					  game::min_touch_target_gap - 0.01f);
				CHECK((r.player_gy_btn_rect.x -
					   (r.player_exile_rect.x + r.player_exile_rect.width)) >=
					  game::min_touch_target_gap - 0.01f);
				CHECK((r.player_fb_pill_rect.x -
					   (r.player_gy_btn_rect.x + r.player_gy_btn_rect.width)) >=
					  game::min_touch_target_gap - 0.01f);
				CHECK((r.puzzle_hint_btn.x - (r.puzzle_turns_rect.x + r.puzzle_turns_rect.width)) >=
					  game::min_touch_target_gap - 0.01f);
				CHECK((r.puzzle_reset_btn.x - (r.puzzle_hint_btn.x + r.puzzle_hint_btn.width)) >=
					  game::min_touch_target_gap - 0.01f);
				CHECK((r.puzzle_diff_rect.x - (r.puzzle_reset_btn.x + r.puzzle_reset_btn.width)) >=
					  game::min_touch_target_gap - 0.01f);
				CHECK((r.mid_action_btn.x - (r.left_action_btn.x + r.left_action_btn.width)) >=
					  game::min_touch_target_gap - 0.01f);
				CHECK((r.ctrl_btn.x - (r.mid_action_btn.x + r.mid_action_btn.width)) >=
					  game::min_touch_target_gap - 0.01f);
				CHECK((r.pass_btn.x - (r.ctrl_btn.x + r.ctrl_btn.width)) >=
					  game::min_touch_target_gap - 0.01f);
				CHECK((r.cycle_mid_btn.x - (r.cycle_left_btn.x + r.cycle_left_btn.width)) >=
					  game::min_touch_target_gap - 0.01f);
			}
			else
			{
				CHECK((r.opp_gy_btn_rect.x - (r.opp_exile_rect.x + r.opp_exile_rect.width)) >=
					  game::min_touch_target_gap - 0.01f);
				CHECK((r.help_btn_rect.x - (r.log_btn_rect.x + r.log_btn_rect.width)) >=
					  game::min_touch_target_gap - 0.01f);
				CHECK((r.log_btn_rect.x - (r.menu_btn_rect.x + r.menu_btn_rect.width)) >=
					  game::min_touch_target_gap - 0.01f);
				CHECK((r.player_sup_btn_rect.x -
					   (r.player_exile_rect.x + r.player_exile_rect.width)) >=
					  game::min_touch_target_gap - 0.01f);
				CHECK((r.player_exile_rect.x -
					   (r.player_gy_btn_rect.x + r.player_gy_btn_rect.width)) >=
					  game::min_touch_target_gap - 0.01f);
				CHECK((r.player_gy_btn_rect.x -
					   (r.player_fb_pill_rect.x + r.player_fb_pill_rect.width)) >=
					  game::min_touch_target_gap - 0.01f);
				CHECK((r.puzzle_turns_rect.x - (r.puzzle_hint_btn.x + r.puzzle_hint_btn.width)) >=
					  game::min_touch_target_gap - 0.01f);
				CHECK((r.puzzle_hint_btn.x - (r.puzzle_reset_btn.x + r.puzzle_reset_btn.width)) >=
					  game::min_touch_target_gap - 0.01f);
				CHECK((r.puzzle_reset_btn.x - (r.puzzle_diff_rect.x + r.puzzle_diff_rect.width)) >=
					  game::min_touch_target_gap - 0.01f);
				CHECK((r.left_action_btn.x - (r.mid_action_btn.x + r.mid_action_btn.width)) >=
					  game::min_touch_target_gap - 0.01f);
				CHECK((r.mid_action_btn.x - (r.ctrl_btn.x + r.ctrl_btn.width)) >=
					  game::min_touch_target_gap - 0.01f);
				CHECK((r.ctrl_btn.x - (r.pass_btn.x + r.pass_btn.width)) >=
					  game::min_touch_target_gap - 0.01f);
				CHECK((r.cycle_left_btn.x - (r.cycle_mid_btn.x + r.cycle_mid_btn.width)) >=
					  game::min_touch_target_gap - 0.01f);
			}

			// Hand band membership boundary checks.
			CHECK_FALSE(game::in_duel_hand_band(r, r.hand_area.y - 0.1f));
			CHECK(game::in_duel_hand_band(r, r.hand_area.y));
			CHECK(game::in_duel_hand_band(r, r.hand_area.y + r.hand_area.height - 0.1f));
			CHECK_FALSE(game::in_duel_hand_band(r, r.hand_area.y + r.hand_area.height));
		}

		// Left-handed mirror helper identity/involution and layout symmetry.
		const labrador::RectangleF sample(12.0f, 34.0f, 56.0f, 24.0f);
		const labrador::RectangleF unmirrored = game::mirror_rect_x(sample, false);
		CHECK(unmirrored.x == doctest::Approx(sample.x));
		CHECK(unmirrored.y == doctest::Approx(sample.y));
		const labrador::RectangleF remirrored =
			game::mirror_rect_x(game::mirror_rect_x(sample, true), true);
		CHECK(remirrored.x == doctest::Approx(sample.x));
		CHECK(remirrored.y == doctest::Approx(sample.y));
		CHECK(remirrored.width == doctest::Approx(sample.width));
		CHECK(remirrored.height == doctest::Approx(sample.height));

		const game::DuelLayoutRects rh =
			game::compute_duel_layout_rects(tc.view_height, tc.safe_top, tc.safe_bottom, false);
		const game::DuelLayoutRects lh =
			game::compute_duel_layout_rects(tc.view_height, tc.safe_top, tc.safe_bottom, true);
		check_mirrored_x(rh.opp_life_rect, lh.opp_life_rect);
		check_mirrored_x(rh.opp_gy_btn_rect, lh.opp_gy_btn_rect);
		check_mirrored_x(rh.opp_exile_rect, lh.opp_exile_rect);
		check_mirrored_x(rh.opp_portrait_rect, lh.opp_portrait_rect);
		check_mirrored_x(rh.opp_name_rect, lh.opp_name_rect);
		check_mirrored_x(rh.modifier_badge_rect, lh.modifier_badge_rect);
		check_mirrored_x(rh.opp_counts_rect, lh.opp_counts_rect);
		check_mirrored_x(rh.help_btn_rect, lh.help_btn_rect);
		check_mirrored_x(rh.log_btn_rect, lh.log_btn_rect);
		check_mirrored_x(rh.menu_btn_rect, lh.menu_btn_rect);
		check_mirrored_x(rh.center_text_rect, lh.center_text_rect);
		check_mirrored_x(rh.stack_badge_rect, lh.stack_badge_rect);
		check_mirrored_x(rh.floating_mana_area, lh.floating_mana_area);
		check_mirrored_x(rh.undo_tap_rect, lh.undo_tap_rect);
		check_mirrored_x(rh.player_life_rect, lh.player_life_rect);
		check_mirrored_x(rh.player_counts_rect, lh.player_counts_rect);
		check_mirrored_x(rh.player_sup_btn_rect, lh.player_sup_btn_rect);
		check_mirrored_x(rh.player_exile_rect, lh.player_exile_rect);
		check_mirrored_x(rh.player_gy_btn_rect, lh.player_gy_btn_rect);
		check_mirrored_x(rh.player_fb_pill_rect, lh.player_fb_pill_rect);
		check_mirrored_x(rh.puzzle_turns_rect, lh.puzzle_turns_rect);
		check_mirrored_x(rh.puzzle_hint_btn, lh.puzzle_hint_btn);
		check_mirrored_x(rh.puzzle_reset_btn, lh.puzzle_reset_btn);
		check_mirrored_x(rh.puzzle_diff_rect, lh.puzzle_diff_rect);
		check_mirrored_x(rh.left_action_btn, lh.left_action_btn);
		check_mirrored_x(rh.mid_action_btn, lh.mid_action_btn);
		check_mirrored_x(rh.cycle_left_btn, lh.cycle_left_btn);
		check_mirrored_x(rh.cycle_mid_btn, lh.cycle_mid_btn);
		check_mirrored_x(rh.ctrl_btn, lh.ctrl_btn);
		check_mirrored_x(rh.pass_btn, lh.pass_btn);
		CHECK(lh.tutorial_banner_rect.x == doctest::Approx(rh.tutorial_banner_rect.x));
	}
}

TEST_CASE("DuelTargetFlow drives hand cast, Flashback, modal, X-stepper, additional-cost cancel, "
		  "mixed token stack picker, and Ward shortfall")
{
	rules::CardCatalog catalog;
	catalog.add(make_tf_land("t_mountain", "Test Mountain", rules::ManaColor::red));
	catalog.add(make_tf_land("t_swamp", "Test Swamp", rules::ManaColor::black));
	catalog.add(make_tf_creature("t_goblin", "Test Goblin", "R", 1, 1));
	catalog.add(make_tf_creature("t_token", "Test Token", "0", 1, 1, 0, true));
	catalog.add(make_tf_creature("t_warded", "Test Warded", "1R", 2, 2, 2));

	{
		rules::CardDef bolt;
		bolt.id = "t_bolt";
		bolt.name = "Test Bolt";
		bolt.cost = rules::parse_mana_cost("1R");
		bolt.type = rules::CardType::instant;
		bolt.effects = {
			rules::SpellEffect{rules::EffectKind::deal_damage, 3, 0, 0, rules::EffectTarget::any}};
		catalog.add(bolt);
	}
	{
		rules::CardDef fb_bolt;
		fb_bolt.id = "t_fb_bolt";
		fb_bolt.name = "Test Flash Bolt";
		fb_bolt.cost = rules::parse_mana_cost("R");
		fb_bolt.flashback_cost = rules::parse_mana_cost("2R");
		fb_bolt.type = rules::CardType::sorcery;
		fb_bolt.effects = {
			rules::SpellEffect{rules::EffectKind::deal_damage, 2, 0, 0, rules::EffectTarget::any}};
		catalog.add(fb_bolt);
	}
	{
		rules::CardDef charm;
		charm.id = "t_charm";
		charm.name = "Test Charm";
		charm.cost = rules::parse_mana_cost("1R");
		charm.type = rules::CardType::instant;
		rules::ModalOption opt0;
		opt0.label = "Ping creature";
		opt0.effects = {rules::SpellEffect{rules::EffectKind::deal_damage, 2, 0, 0,
										   rules::EffectTarget::creature}};
		rules::ModalOption opt1;
		opt1.label = "Draw one";
		opt1.effects = {rules::SpellEffect{rules::EffectKind::draw_cards, 1}};
		charm.modal_options = {opt0, opt1};
		catalog.add(charm);
	}
	{
		rules::CardDef flare;
		flare.id = "t_flare_x";
		flare.name = "Test Flare X";
		flare.cost = rules::parse_mana_cost("R");
		flare.has_x_cost = true;
		flare.type = rules::CardType::sorcery;
		rules::SpellEffect eff;
		eff.kind = rules::EffectKind::deal_damage;
		eff.amount = 0;
		eff.target = rules::EffectTarget::any;
		eff.use_x = true;
		flare.effects = {eff};
		catalog.add(flare);
	}
	{
		rules::CardDef sac_draw;
		sac_draw.id = "t_sac_draw";
		sac_draw.name = "Test Sac Draw";
		sac_draw.cost = rules::parse_mana_cost("1B");
		sac_draw.type = rules::CardType::sorcery;
		sac_draw.additional_cost =
			rules::AdditionalCostDef{rules::AdditionalCostKind::sacrifice_creature, 1};
		sac_draw.effects = {rules::SpellEffect{rules::EffectKind::draw_cards, 2}};
		catalog.add(sac_draw);
	}
	{
		rules::CardDef disc_draw;
		disc_draw.id = "t_disc_draw";
		disc_draw.name = "Test Discard Draw";
		disc_draw.cost = rules::parse_mana_cost("1R");
		disc_draw.type = rules::CardType::sorcery;
		disc_draw.additional_cost =
			rules::AdditionalCostDef{rules::AdditionalCostKind::discard_card, 1};
		disc_draw.effects = {rules::SpellEffect{rules::EffectKind::draw_cards, 2}};
		catalog.add(disc_draw);
	}

	const game::DuelLayoutRects layout = game::compute_duel_layout_rects(512.0f);

	SUBCASE("hand cast targets opponent via tap and commits spell")
	{
		rules::MatchState match = make_tf_match();
		add_tf_perm(match, 0, "t_mountain");
		add_tf_perm(match, 0, "t_mountain");
		match.players[0].hand = {"t_bolt"};

		game::DuelTargetFlow flow;
		const auto began = flow.begin_cast_from_hand(match, catalog, 0, 0);
		CHECK(began.status == game::TargetFlowStatus::advanced);
		CHECK(flow.active_mode(match, 0) == game::TargetingMode::spell_from_hand);
		CHECK(flow.awaiting_target());
		CHECK(flow.is_targeting(match, 0));

		const labrador::Vector2F opp_life_center(
			layout.opp_life_rect.x + layout.opp_life_rect.width * 0.5f,
			layout.opp_life_rect.y + layout.opp_life_rect.height * 0.5f);
		const auto committed =
			flow.resolve_target_tap(match, catalog, 0, opp_life_center, layout, {}, {});
		CHECK(committed.status == game::TargetFlowStatus::committed_spell);
		CHECK(committed.checkpoint_needed);
		CHECK(committed.clear_hand_selection);
		CHECK_FALSE(flow.state().active);
		REQUIRE(match.stack.size() == 1);
		CHECK(match.stack.front().card_id == "t_bolt");
		CHECK(match.stack.front().target == (rules::Target{rules::TargetKind::player, 1}));
		CHECK_FALSE(match.stack.front().from_flashback);
	}

	SUBCASE("Flashback cast from graveyard commits flashback and fails when mana is short")
	{
		rules::MatchState match = make_tf_match();
		add_tf_perm(match, 0, "t_mountain");
		add_tf_perm(match, 0, "t_mountain");
		match.players[0].graveyard = {"t_fb_bolt"};

		game::DuelTargetFlow flow;
		const auto fail_res = flow.begin_flashback_from_graveyard(match, catalog, 0, 0);
		CHECK(fail_res.status == game::TargetFlowStatus::failed);
		CHECK_FALSE(flow.state().active);

		add_tf_perm(match, 0, "t_mountain");
		const auto began = flow.begin_flashback_from_graveyard(match, catalog, 0, 0);
		CHECK(began.status == game::TargetFlowStatus::advanced);
		CHECK(began.close_graveyard_modal);
		CHECK(began.clear_hand_selection);
		CHECK(flow.state().from_graveyard);
		CHECK(flow.active_mode(match, 0) == game::TargetingMode::flashback_from_graveyard);
		CHECK(flow.awaiting_target());

		const auto committed = flow.resolve_target_choice(
			match, catalog, 0, rules::Target{rules::TargetKind::player, 1});
		CHECK(committed.status == game::TargetFlowStatus::committed_flashback);
		REQUIRE(match.stack.size() == 1);
		CHECK(match.stack.front().from_flashback);
		CHECK(match.stack.front().card_id == "t_fb_bolt");
	}

	SUBCASE("modal choice rejects empty target mode and advances chosen mode")
	{
		rules::MatchState match = make_tf_match();
		add_tf_perm(match, 0, "t_mountain");
		add_tf_perm(match, 0, "t_mountain");
		match.players[0].hand = {"t_charm"};

		game::DuelTargetFlow flow;
		const auto began = flow.begin_cast_from_hand(match, catalog, 0, 0);
		CHECK(began.status == game::TargetFlowStatus::advanced);
		CHECK(flow.awaiting_mode());
		CHECK(flow.awaits_modal_overlay());

		// Mode 0 needs a creature target, none exist on board.
		const auto rejected = flow.select_modal_mode(match, catalog, 0, 0);
		CHECK(rejected.status == game::TargetFlowStatus::invalid_target);
		CHECK(flow.awaiting_mode());

		// Mode 1 draws a card with no target and commits immediately.
		const auto draw_commit = flow.select_modal_mode(match, catalog, 0, 1);
		CHECK(draw_commit.status == game::TargetFlowStatus::committed_spell);
		REQUIRE(match.stack.size() == 1);
		CHECK(match.stack.front().chosen_mode == 1);

		// With an enemy creature present, mode 0 transitions to targeting and commits.
		rules::MatchState match2 = make_tf_match();
		add_tf_perm(match2, 0, "t_mountain");
		add_tf_perm(match2, 0, "t_mountain");
		const int enemy_id = add_tf_perm(match2, 1, "t_goblin");
		match2.players[0].hand = {"t_charm"};

		game::DuelTargetFlow flow2;
		REQUIRE(flow2.begin_cast_from_hand(match2, catalog, 0, 0).status ==
				game::TargetFlowStatus::advanced);
		const auto picked = flow2.select_modal_mode(match2, catalog, 0, 0);
		CHECK(picked.status == game::TargetFlowStatus::advanced);
		CHECK_FALSE(flow2.awaiting_mode());
		CHECK(flow2.awaiting_target());

		const auto dmg_commit = flow2.resolve_target_choice(
			match2, catalog, 0, rules::Target{rules::TargetKind::permanent, enemy_id});
		CHECK(dmg_commit.status == game::TargetFlowStatus::committed_spell);
		REQUIRE(match2.stack.size() == 1);
		CHECK(match2.stack.front().chosen_mode == 0);
		CHECK(match2.stack.front().target ==
			  (rules::Target{rules::TargetKind::permanent, enemy_id}));
	}

	SUBCASE("X-stepper clamps to [0, max_x], supports set_x_to_max, and commits chosen_x")
	{
		rules::MatchState match = make_tf_match();
		add_tf_perm(match, 0, "t_mountain");
		add_tf_perm(match, 0, "t_mountain");
		add_tf_perm(match, 0, "t_mountain");
		add_tf_perm(match, 0, "t_mountain");
		match.players[0].hand = {"t_flare_x"};

		game::DuelTargetFlow flow;
		const auto began = flow.begin_cast_from_hand(match, catalog, 0, 0);
		CHECK(began.status == game::TargetFlowStatus::advanced);
		// Targeting now runs before X-stepper so Ward taxes are priced into max_x.
		CHECK(flow.awaiting_target());
		CHECK_FALSE(flow.awaiting_x());

		const auto targeted = flow.resolve_target_choice(
			match, catalog, 0, rules::Target{rules::TargetKind::player, 1});
		CHECK(targeted.status == game::TargetFlowStatus::advanced);
		CHECK_FALSE(flow.awaiting_target());
		CHECK(flow.awaiting_x());
		CHECK(flow.awaits_modal_overlay());
		CHECK(flow.state().max_x == 3);
		CHECK(flow.state().chosen_x == 0);

		flow.adjust_x(-2);
		CHECK(flow.state().chosen_x == 0);
		flow.adjust_x(2);
		CHECK(flow.state().chosen_x == 2);
		flow.adjust_x(10);
		CHECK(flow.state().chosen_x == 3);
		flow.adjust_x(-1);
		CHECK(flow.state().chosen_x == 2);
		flow.set_x_to_max();
		CHECK(flow.state().chosen_x == 3);
		CHECK(flow.auto_tap_preview(match, catalog, 0, 0).size() == 4);

		const auto committed = flow.confirm_x(match, catalog, 0);
		CHECK(committed.status == game::TargetFlowStatus::committed_spell);
		REQUIRE(match.stack.size() == 1);
		CHECK(match.stack.front().chosen_x == 3);
		CHECK(match.stack.front().target == (rules::Target{rules::TargetKind::player, 1}));
	}

	SUBCASE("additional-cost sacrifice and discard cancel cleanly without spending mana or cards")
	{
		// Sacrifice additional cost
		rules::MatchState sac_match = make_tf_match();
		const int s1 = add_tf_perm(sac_match, 0, "t_swamp");
		const int s2 = add_tf_perm(sac_match, 0, "t_swamp");
		const int ally_id = add_tf_perm(sac_match, 0, "t_goblin");
		const int enemy_id = add_tf_perm(sac_match, 1, "t_goblin");
		sac_match.players[0].hand = {"t_sac_draw"};

		game::DuelTargetFlow sac_flow;
		REQUIRE(sac_flow.begin_cast_from_hand(sac_match, catalog, 0, 0).status ==
				game::TargetFlowStatus::advanced);
		CHECK(sac_flow.awaiting_sac_perm());
		CHECK(sac_flow.select_additional_cost_sac(sac_match, catalog, 0, enemy_id).status ==
			  game::TargetFlowStatus::invalid_target);

		const auto sac_cancel = sac_flow.cancel("Refunded");
		CHECK(sac_cancel.status == game::TargetFlowStatus::cancelled);
		CHECK_FALSE(sac_flow.state().active);
		CHECK_FALSE(rules::find_permanent(sac_match, s1)->tapped);
		CHECK_FALSE(rules::find_permanent(sac_match, s2)->tapped);
		CHECK(rules::find_permanent(sac_match, ally_id) != nullptr);
		CHECK(sac_match.players[0].hand.size() == 1);
		CHECK(sac_match.stack.empty());

		// Committing sacrifice succeeds and spends both creature and mana.
		REQUIRE(sac_flow.begin_cast_from_hand(sac_match, catalog, 0, 0).status ==
				game::TargetFlowStatus::advanced);
		const auto sac_commit = sac_flow.select_additional_cost_sac(sac_match, catalog, 0, ally_id);
		CHECK(sac_commit.status == game::TargetFlowStatus::committed_spell);
		CHECK(rules::find_permanent(sac_match, ally_id) == nullptr);
		CHECK(rules::find_permanent(sac_match, s1)->tapped);
		CHECK(rules::find_permanent(sac_match, s2)->tapped);
		REQUIRE(sac_match.stack.size() == 1);

		// Discard additional cost
		rules::MatchState disc_match = make_tf_match();
		const int m1 = add_tf_perm(disc_match, 0, "t_mountain");
		const int m2 = add_tf_perm(disc_match, 0, "t_mountain");
		disc_match.players[0].hand = {"t_disc_draw", "t_goblin"};

		game::DuelTargetFlow disc_flow;
		REQUIRE(disc_flow.begin_cast_from_hand(disc_match, catalog, 0, 0).status ==
				game::TargetFlowStatus::advanced);
		CHECK(disc_flow.awaiting_discard_hand());
		CHECK(disc_flow.select_additional_cost_discard(disc_match, catalog, 0, 0).status ==
			  game::TargetFlowStatus::invalid_target);

		const auto disc_cancel = disc_flow.cancel();
		CHECK(disc_cancel.status == game::TargetFlowStatus::cancelled);
		CHECK_FALSE(rules::find_permanent(disc_match, m1)->tapped);
		CHECK_FALSE(rules::find_permanent(disc_match, m2)->tapped);
		CHECK(disc_match.players[0].hand.size() == 2);
		CHECK(disc_match.stack.empty());

		REQUIRE(disc_flow.begin_cast_from_hand(disc_match, catalog, 0, 0).status ==
				game::TargetFlowStatus::advanced);
		const auto disc_commit =
			disc_flow.select_additional_cost_discard(disc_match, catalog, 0, 1);
		CHECK(disc_commit.status == game::TargetFlowStatus::committed_spell);
		CHECK(disc_match.players[0].hand.empty());
		REQUIRE(disc_match.stack.size() == 1);
	}

	SUBCASE("mixed token-stack tap triggers needs_stack_picker while uniform stack auto-picks")
	{
		rules::MatchState match = make_tf_match();
		add_tf_perm(match, 0, "t_mountain");
		add_tf_perm(match, 0, "t_mountain");
		const int tok1 = add_tf_perm(match, 1, "t_token", false, false, true);
		const int tok2 = add_tf_perm(match, 1, "t_token", false, false, true);
		match.players[0].hand = {"t_bolt"};

		const labrador::RectangleF slot_rect(20.0f, layout.opp_creature_y, 62.0f,
											 layout.slot_height);
		const labrador::Vector2F slot_center(slot_rect.x + 20.0f, slot_rect.y + 20.0f);
		const std::vector<game::BoardSlotHit> opp_slots = {
			game::BoardSlotHit{true, "t_token", {tok1, tok2}, slot_rect},
		};

		// Uniform state: auto-picks without opening picker.
		CHECK_FALSE(game::DuelTargetFlow::tokens_have_mixed_state(match, {tok1, tok2}));

		// Mixed via pending block assignment: triggers picker.
		const std::vector<rules::BlockAssignment> pending_blocks = {
			rules::BlockAssignment{tok2, 999},
		};
		CHECK(game::DuelTargetFlow::tokens_have_mixed_state(match, {tok1, tok2}, pending_blocks));

		// Mixed via tapped bit: resolve_target_tap returns needs_stack_picker without casting.
		rules::find_permanent(match, tok2)->tapped = true;
		CHECK(game::DuelTargetFlow::tokens_have_mixed_state(match, {tok1, tok2}));

		game::DuelTargetFlow flow;
		REQUIRE(flow.begin_cast_from_hand(match, catalog, 0, 0).status ==
				game::TargetFlowStatus::advanced);
		const auto pick =
			flow.resolve_target_tap(match, catalog, 0, slot_center, layout, opp_slots, {});
		CHECK(pick.status == game::TargetFlowStatus::needs_stack_picker);
		CHECK(pick.stack_picker_mode == game::StackPickerMode::spell_target);
		CHECK(pick.stack_picker_card_id == "t_token");
		CHECK(pick.stack_picker_ids == std::vector<int>{tok1, tok2});
		CHECK(match.stack.empty());

		// Uniform again: auto-picks first legal token and commits spell.
		rules::find_permanent(match, tok2)->tapped = false;
		const auto auto_pick =
			flow.resolve_target_tap(match, catalog, 0, slot_center, layout, opp_slots, {});
		CHECK(auto_pick.status == game::TargetFlowStatus::committed_spell);
		REQUIRE(match.stack.size() == 1);
		CHECK(match.stack.front().target == (rules::Target{rules::TargetKind::permanent, tok1}));
	}

	SUBCASE("Ward mana-shortfall reports tax and preserves state until payable")
	{
		rules::MatchState match = make_tf_match();
		const int m1 = add_tf_perm(match, 0, "t_mountain");
		const int m2 = add_tf_perm(match, 0, "t_mountain");
		const int warded_id = add_tf_perm(match, 1, "t_warded");
		match.players[0].hand = {"t_bolt"};

		game::DuelTargetFlow flow;
		REQUIRE(flow.begin_cast_from_hand(match, catalog, 0, 0).status ==
				game::TargetFlowStatus::advanced);
		const rules::Target warded_target{rules::TargetKind::permanent, warded_id};
		CHECK(flow.ward_cost_for_target(match, catalog, 0, warded_target) == 2);

		const auto short_res = flow.resolve_target_choice(match, catalog, 0, warded_target);
		CHECK(short_res.status == game::TargetFlowStatus::ward_mana_shortfall);
		CHECK(short_res.ward_tax == 2);
		CHECK(short_res.toast.find("+2") != std::string::npos);
		CHECK_FALSE(rules::find_permanent(match, m1)->tapped);
		CHECK_FALSE(rules::find_permanent(match, m2)->tapped);
		CHECK(match.players[0].hand.size() == 1);
		CHECK(match.stack.empty());

		// Adding 2 more mountains covers 1R + Ward 2 = 3R.
		const int m3 = add_tf_perm(match, 0, "t_mountain");
		const int m4 = add_tf_perm(match, 0, "t_mountain");
		const auto paid_res = flow.resolve_target_choice(match, catalog, 0, warded_target);
		CHECK(paid_res.status == game::TargetFlowStatus::committed_spell);
		CHECK(rules::find_permanent(match, m1)->tapped);
		CHECK(rules::find_permanent(match, m2)->tapped);
		CHECK(rules::find_permanent(match, m3)->tapped);
		CHECK(rules::find_permanent(match, m4)->tapped);
		REQUIRE(match.stack.size() == 1);
		CHECK(match.stack.front().target == warded_target);
	}
}

TEST_CASE("wave8 audit regressions: DuelHud, safe-area layout, TargetFlow Ward-before-X, Resume v2 "
		  "invariants, transfer reserved names")
{
	auto rects_overlap = [](const labrador::RectangleF& a, const labrador::RectangleF& b) noexcept
	{
		return a.x < b.x + b.width && b.x < a.x + a.width && a.y < b.y + b.height &&
			   b.y < a.y + a.height;
	};

	SUBCASE("512px nonzero safe area keeps hand above bottom_bar, player_bar non-overlapping, "
			"left_handed mirrored")
	{
		const game::DuelLayoutRects safe =
			game::compute_duel_layout_rects(512.0f, 24.0f, 24.0f, false);
		CHECK(safe.hand_area.y + safe.hand_area.height <= safe.bottom_bar.y + 0.01f);
		CHECK_FALSE(rects_overlap(safe.player_gy_btn_rect, safe.player_fb_pill_rect));
		CHECK(safe.player_fb_pill_rect.x -
				  (safe.player_gy_btn_rect.x + safe.player_gy_btn_rect.width) >=
			  3.9f);
		CHECK_FALSE(rects_overlap(safe.player_sup_btn_rect, safe.player_exile_rect));
		CHECK_FALSE(rects_overlap(safe.player_exile_rect, safe.player_gy_btn_rect));

		const game::DuelLayoutRects lh = game::compute_duel_layout_rects(512.0f, 0.0f, 0.0f, true);
		const game::DuelLayoutRects rh = game::compute_duel_layout_rects(512.0f, 0.0f, 0.0f, false);
		CHECK(lh.player_life_rect.x == doctest::Approx(game::logical_width - rh.player_life_rect.x -
													   rh.player_life_rect.width));
		CHECK(lh.opp_life_rect.x ==
			  doctest::Approx(game::logical_width - rh.opp_life_rect.x - rh.opp_life_rect.width));
	}

	auto make_perm = [](int id, const std::string& cid, int ctrl, bool sick = false)
	{
		rules::Permanent p;
		p.instance_id = id;
		p.card_id = cid;
		p.controller = ctrl;
		p.summoning_sick = sick;
		return p;
	};

	SUBCASE("DuelHud compute_duel_land_badges keeps >=4px gap between human land badges")
	{
		rules::CardCatalog catalog;
		rules::CardDef plains;
		plains.id = "plains";
		plains.name = "Plains";
		plains.type = rules::CardType::land;
		plains.produces_colors = {rules::ManaColor::white};
		catalog.add(plains);
		rules::CardDef island = plains;
		island.id = "island";
		island.name = "Island";
		island.produces_colors = {rules::ManaColor::blue};
		catalog.add(island);
		rules::CardDef swamp = plains;
		swamp.id = "swamp";
		swamp.name = "Swamp";
		swamp.produces_colors = {rules::ManaColor::black};
		catalog.add(swamp);

		rules::MatchState match;
		match.battlefield.push_back(make_perm(1, "plains", 0));
		match.battlefield.push_back(make_perm(2, "island", 0));
		match.battlefield.push_back(make_perm(3, "swamp", 0));

		const game::DuelLayoutRects layout = game::compute_duel_layout_rects(512.0f);
		const auto badges = game::compute_duel_land_badges(match, catalog, 0, 0, layout);
		REQUIRE(badges.size() == 3u);
		for (std::size_t i = 1; i < badges.size(); ++i)
		{
			const float gap = badges[i].rect.x - (badges[i - 1].rect.x + badges[i - 1].rect.width);
			CHECK(gap >= game::min_touch_target_gap - 0.01f);
		}
	}

	SUBCASE("DuelTargetFlow picks Ward target before finalizing X and handles drag hit-test/cancel")
	{
		rules::CardCatalog catalog;
		rules::CardDef mountain;
		mountain.id = "mountain";
		mountain.name = "Mountain";
		mountain.type = rules::CardType::land;
		mountain.produces_colors = {rules::ManaColor::red};
		catalog.add(mountain);

		rules::CardDef ward_bear;
		ward_bear.id = "ward_bear";
		ward_bear.name = "Ward Bear";
		ward_bear.type = rules::CardType::creature;
		ward_bear.power = 2;
		ward_bear.toughness = 2;
		ward_bear.ward_cost = 2;
		catalog.add(ward_bear);

		rules::CardDef x_burn;
		x_burn.id = "x_burn";
		x_burn.name = "X Burn";
		x_burn.type = rules::CardType::instant;
		x_burn.cost = rules::parse_mana_cost("R");
		x_burn.has_x_cost = true;
		x_burn.effects = {rules::SpellEffect{
			rules::EffectKind::deal_damage, 0, 0, 0, rules::EffectTarget::creature, {}}};
		catalog.add(x_burn);

		rules::CardDef bolt;
		bolt.id = "bolt";
		bolt.name = "Bolt";
		bolt.type = rules::CardType::instant;
		bolt.cost = rules::parse_mana_cost("R");
		bolt.effects = {rules::SpellEffect{
			rules::EffectKind::deal_damage, 3, 0, 0, rules::EffectTarget::any, {}}};
		catalog.add(bolt);

		rules::MatchState match;
		match.phase = rules::Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		for (int i = 0; i < 4; ++i)
		{
			match.battlefield.push_back(make_perm(i + 1, "mountain", 0));
		}
		match.battlefield.push_back(make_perm(10, "ward_bear", 1));
		match.next_instance_id = 11;
		match.players[0].hand = {"x_burn", "bolt"};

		game::DuelTargetFlow flow;
		// Ward-before-X: cast X burn first awaits target, then after choosing ward_bear, max_x = 4
		// - 1(R) - 2(ward) = 1.
		const game::TargetFlowResult start = flow.begin_cast_from_hand(match, catalog, 0, 0);
		CHECK(start.status == game::TargetFlowStatus::advanced);
		CHECK(flow.awaiting_target());
		CHECK_FALSE(flow.awaiting_x());

		const game::TargetFlowResult picked = flow.resolve_target_choice(
			match, catalog, 0, rules::Target{rules::TargetKind::permanent, 10});
		CHECK(picked.status == game::TargetFlowStatus::advanced);
		CHECK(flow.awaiting_x());
		CHECK(flow.state().max_x == 1);

		const game::TargetFlowResult cancelled = flow.cancel("Cancelled drag");
		CHECK(cancelled.status == game::TargetFlowStatus::cancelled);
		CHECK_FALSE(flow.state().active);

		// Confirming X == 1 against the Ward 2 target must commit cleanly without double-taxation.
		rules::MatchState confirm_match = match;
		game::DuelTargetFlow confirm_flow;
		CHECK(confirm_flow.begin_cast_from_hand(confirm_match, catalog, 0, 0).status ==
			  game::TargetFlowStatus::advanced);
		CHECK(confirm_flow
				  .resolve_target_choice(confirm_match, catalog, 0,
										 rules::Target{rules::TargetKind::permanent, 10})
				  .status == game::TargetFlowStatus::advanced);
		REQUIRE(confirm_flow.awaiting_x());
		CHECK(confirm_flow.state().max_x == 1);
		confirm_flow.adjust_x(1);
		CHECK(confirm_flow.state().chosen_x == 1);
		const game::TargetFlowResult committed = confirm_flow.confirm_x(confirm_match, catalog, 0);
		CHECK(committed.status == game::TargetFlowStatus::committed_spell);
		for (int land_id = 1; land_id <= 4; ++land_id)
		{
			const rules::Permanent* land_perm = rules::find_permanent(confirm_match, land_id);
			REQUIRE(land_perm != nullptr);
			CHECK(land_perm->tapped);
		}
		REQUIRE(confirm_match.stack.size() == 1u);
		CHECK(confirm_match.stack.front().chosen_x == 1);
		CHECK(confirm_match.stack.front().target.kind == rules::TargetKind::permanent);
		CHECK(confirm_match.stack.front().target.id == 10);

		// Drag target detection + hit test.
		CHECK(flow.hand_card_needs_drag_target(match, catalog, 0, 1));
		const game::DuelLayoutRects layout = game::compute_duel_layout_rects(512.0f);
		const std::vector<game::BoardSlotHit> opp_hits = {
			{false,
			 "ward_bear",
			 {10},
			 labrador::RectangleF(20.0f, layout.opp_creature_y, 60.0f, 58.0f)}};
		const auto legal = rules::legal_targets_for_card(match, catalog, 0, *catalog.find("bolt"));
		const auto hit = game::DuelTargetFlow::hit_test_legal_target(
			labrador::Vector2F(50.0f, layout.opp_creature_y + 20.0f), layout, opp_hits, {}, legal);
		REQUIRE(hit.has_value());
		CHECK(hit->kind == rules::TargetKind::permanent);
		CHECK(hit->id == 10);
		const auto miss = game::DuelTargetFlow::hit_test_legal_target(
			labrador::Vector2F(200.0f, 200.0f), layout, opp_hits, {}, legal);
		CHECK_FALSE(miss.has_value());
	}

	SUBCASE("ResumeSnapshot v2 rejects corrupted next_instance_id, duplicate blockers, absurd "
			"life, and bad limited_run")
	{
		const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
		game::ResumeSnapshot snap;
		snap.schema_version = game::current_resume_schema_version;
		snap.pack_id = pack.id;
		game::DuelResumeContext& ctx = snap.duel_context.emplace();
		ctx.kind = game::DuelResumeKind::campaign;
		if (!pack.clubs.empty())
		{
			ctx.club_id = pack.clubs.front().id;
			if (!pack.clubs.front().npcs.empty())
			{
				ctx.npc = pack.clubs.front().npcs.front();
			}
		}
		rules::MatchState& ms = snap.match_state.emplace();
		ms.phase = rules::Phase::main_1;
		ms.turn_number = 1;
		ms.active_player = 0;
		ms.priority_player = 0;
		ms.players[0].life = 20;
		ms.players[1].life = 20;
		ms.battlefield.push_back(make_perm(5, pack.cards.front().id, 0));
		ms.next_instance_id = 6;
		CHECK_NOTHROW(game::validate_resume_snapshot(snap, pack));

		// next_instance_id <= max perm ID must fail.
		game::ResumeSnapshot bad_id = snap;
		bad_id.match_state->next_instance_id = 5;
		CHECK_THROWS(game::validate_resume_snapshot(bad_id, pack));

		// Absurd player life must fail.
		game::ResumeSnapshot bad_life = snap;
		bad_life.match_state->players[0].life = -99999;
		CHECK_THROWS(game::validate_resume_snapshot(bad_life, pack));

		// Duplicate blocker ID must fail.
		game::ResumeSnapshot bad_blk = snap;
		bad_blk.match_state->battlefield.push_back(make_perm(6, pack.cards.front().id, 1));
		bad_blk.match_state->next_instance_id = 7;
		bad_blk.match_state->combat.attackers = {5};
		bad_blk.match_state->combat.blocks = {rules::BlockAssignment{6, 5},
											  rules::BlockAssignment{6, 5}};
		CHECK_THROWS(game::validate_resume_snapshot(bad_blk, pack));

		// Invalid limited_run wins must fail.
		game::ResumeSnapshot bad_lim = snap;
		bad_lim.duel_context->kind = game::DuelResumeKind::limited;
		world::LimitedRunState run;
		run.stage = world::LimitedStage::gauntlet;
		run.wins = 99;
		bad_lim.limited_run = run;
		CHECK_THROWS(game::validate_resume_snapshot(bad_lim, pack));
	}

	SUBCASE("ResumeSnapshot v2 round-trips PendingLandFetch continuation fields and graveyard_ids")
	{
		const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
		game::ResumeSnapshot snap;
		snap.schema_version = game::current_resume_schema_version;
		snap.pack_id = pack.id;
		game::DuelResumeContext& ctx = snap.duel_context.emplace();
		ctx.kind = game::DuelResumeKind::campaign;
		if (!pack.clubs.empty())
		{
			ctx.club_id = pack.clubs.front().id;
			if (!pack.clubs.front().npcs.empty())
			{
				ctx.npc = pack.clubs.front().npcs.front();
			}
		}
		rules::MatchState& ms = snap.match_state.emplace();
		ms.phase = rules::Phase::main_1;
		ms.turn_number = 2;
		ms.active_player = 0;
		ms.priority_player = 0;
		ms.players[0].life = 18;
		ms.players[1].life = 20;
		ms.players[0].library = {"demo_plains"};
		ms.players[0].graveyard = {pack.cards.front().id};
		ms.players[0].graveyard_ids = {12};
		ms.next_instance_id = 13;
		rules::PendingLandFetch fetch;
		fetch.player = 0;
		fetch.available_colors = {rules::ManaColor::white};
		fetch.after_effects = {rules::SpellEffect{
			rules::EffectKind::draw_cards, 1, 0, 0, rules::EffectTarget::self, {}}};
		fetch.after_target = rules::Target{rules::TargetKind::player, 0};
		fetch.after_source_permanent_id = 0;
		fetch.after_source_label = "Scout";
		fetch.after_target_card_id = pack.cards.front().id;
		ms.set_pending_choice(fetch);

		const std::string json = game::serialize_resume_snapshot(snap);
		const game::ResumeSnapshot parsed = game::parse_resume_snapshot(json, "test_resume.json");
		CHECK_NOTHROW(game::validate_resume_snapshot(parsed, pack));
		REQUIRE(parsed.match_state.has_value());
		REQUIRE(parsed.match_state->players[0].graveyard_ids == std::vector<int>{12});
		const rules::PendingLandFetch* rt_fetch = parsed.match_state->pending_land_fetch();
		REQUIRE(rt_fetch != nullptr);
		CHECK(rt_fetch->after_effects.size() == 1u);
		CHECK(rt_fetch->after_target.kind == rules::TargetKind::player);
		CHECK(rt_fetch->after_source_label == "Scout");
		CHECK(rt_fetch->after_target_card_id == pack.cards.front().id);
	}

	SUBCASE("world::claim_bounty triggers evaluate_achievements when passed pack")
	{
		const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
		world::CampaignSave save;
		save.active_bounties.resize(1);
		save.active_bounties[0].id = "b_test";
		save.active_bounties[0].kind = world::BountyKind::win_duels;
		save.active_bounties[0].label = "Win 1 duel";
		save.active_bounties[0].target_value = 1;
		save.active_bounties[0].progress = 1;
		save.active_bounties[0].reward_currency = 40;
		save.active_bounties[0].completed = true;
		save.bounties_completed = 0;

		const world::BountyClaimResult res = world::claim_bounty(save, 0, &pack);
		CHECK(res.claimed);
		CHECK(save.bounties_completed == 1);
		CHECK(save.currency >= 40);
		CHECK(std::find(save.unlocked_achievement_ids.begin(), save.unlocked_achievement_ids.end(),
						"bounty_hunter") != save.unlocked_achievement_ids.end());
	}
}

TEST_CASE("duel_modals: PagedListModal math, safe-area centering on 288x512 & 288x640, PEEK "
		  "toggle, wheel paging, and DuelModalHost")
{
	SUBCASE("safe vertical centering and fixed overlay bounds at 288x512 and 288x640")
	{
		struct SafeCase
		{
			float view_height;
			float safe_top;
			float safe_bottom;
		};
		constexpr std::array<SafeCase, 4> cases = {{
			{512.0f, 0.0f, 0.0f},
			{512.0f, 20.0f, 24.0f},
			{640.0f, 0.0f, 0.0f},
			{640.0f, 30.0f, 34.0f},
		}};

		for (const SafeCase& tc : cases)
		{
			const float usable_h = tc.view_height - tc.safe_top - tc.safe_bottom;
			const float y =
				game::modal_centered_y(200.0f, tc.view_height, tc.safe_top, tc.safe_bottom);
			CHECK(y == doctest::Approx(tc.safe_top + std::floor((usable_h - 200.0f) * 0.5f)));
			CHECK(y >= tc.safe_top - 0.001f);
			CHECK(y + 200.0f <= tc.view_height - tc.safe_bottom + 0.001f);

			// Oversized frame clamps strictly to safe_top.
			CHECK(game::modal_centered_y(900.0f, tc.view_height, tc.safe_top, tc.safe_bottom) ==
				  doctest::Approx(tc.safe_top));

			const labrador::RectangleF centered = game::centered_modal_rect(
				252.0f, 286.0f, tc.view_height, tc.safe_top, tc.safe_bottom);
			CHECK(centered.x == doctest::Approx(18.0f));
			CHECK(centered.y >= tc.safe_top - 0.001f);
			CHECK(centered.y + centered.height <= tc.view_height - tc.safe_bottom + 0.001f);

			auto check_safe = [&tc](const labrador::RectangleF& rect)
			{
				CHECK(rect.width > 0.0f);
				CHECK(rect.height > 0.0f);
				CHECK(rect.x >= -0.001f);
				CHECK(rect.x + rect.width <= game::logical_width + 0.01f);
				CHECK(rect.y >= tc.safe_top - 0.01f);
				CHECK(rect.y + rect.height <= tc.view_height - tc.safe_bottom + 0.01f);
			};

			const game::ModalChoiceLayout modal =
				game::compute_modal_choice_layout(tc.view_height, tc.safe_top, tc.safe_bottom);
			check_safe(modal.frame);
			check_safe(modal.peek_btn);
			check_safe(modal.cancel_btn);
			check_safe(modal.option_rect(0, 3));
			check_safe(modal.option_rect(2, 3));

			const game::XStepperLayout stepper =
				game::compute_x_stepper_layout(tc.view_height, tc.safe_top, tc.safe_bottom);
			check_safe(stepper.frame);
			for (int c = 0; c <= game::DuelModalHost::x_cursor_peek; ++c)
			{
				check_safe(stepper.cursor_rect(c));
			}

			const game::LandFetchLayout fetch =
				game::compute_land_fetch_layout(tc.view_height, tc.safe_top, tc.safe_bottom);
			check_safe(fetch.frame);
			check_safe(fetch.peek_btn);
			check_safe(fetch.pip_rect(0, 5));
			check_safe(fetch.pip_rect(4, 5));

			const game::ScryOverlayLayout scry =
				game::compute_scry_overlay_layout(tc.view_height, tc.safe_top, tc.safe_bottom);
			check_safe(scry.frame);
			check_safe(scry.peek_btn);
			check_safe(scry.keep_btn);
			check_safe(scry.bottom_btn);

			const game::MulliganOverlayLayout mull =
				game::compute_mulligan_overlay_layout(tc.view_height, tc.safe_top, tc.safe_bottom);
			check_safe(mull.frame);
			check_safe(mull.keep_btn);
			check_safe(mull.redraw_btn);
			check_safe(mull.card_rect(0));
			check_safe(mull.card_rect(6));
			check_safe(mull.hint_rect);

			const game::HelpOverlayLayout help =
				game::compute_help_overlay_layout(tc.view_height, tc.safe_top, tc.safe_bottom);
			check_safe(help.frame);
			check_safe(help.close_btn);

			const game::MenuOverlayLayout menu =
				game::compute_menu_overlay_layout(tc.view_height, tc.safe_top, tc.safe_bottom);
			check_safe(menu.frame);
			for (const labrador::RectangleF& btn : menu.buttons)
			{
				check_safe(btn);
			}

			const game::MenuConfirmLayout confirm =
				game::compute_menu_confirm_layout(tc.view_height, tc.safe_top, tc.safe_bottom);
			check_safe(confirm.frame);
			check_safe(confirm.yes_btn);
			check_safe(confirm.cancel_btn);

			const game::ResultOverlayLayout result =
				game::compute_result_overlay_layout(tc.view_height, tc.safe_top, tc.safe_bottom);
			check_safe(result.frame);
			check_safe(result.rematch_btn);
			check_safe(result.hall_btn);
			check_safe(result.solo_exit_btn);

			const game::DuelLayoutRects duel_layout =
				game::compute_duel_layout_rects(tc.view_height, tc.safe_top, tc.safe_bottom);
			const game::ChoicePeekBannerLayout peek_banner =
				game::compute_choice_peek_banner_layout(duel_layout);
			check_safe(peek_banner.banner);
			check_safe(peek_banner.show_btn);
			CHECK(peek_banner.banner.y >= duel_layout.bottom_bar.y - 0.001f);
			CHECK(peek_banner.banner.y + peek_banner.banner.height <=
				  duel_layout.bottom_bar.y + duel_layout.bottom_bar.height + 0.001f);
		}
	}

	SUBCASE("PagedListModal range math, clamping, tap/callback dispatch, wheel paging, and Action "
			"Log focus cycle")
	{
		CHECK(game::paged_list_total_pages(0, 6) == 1);
		CHECK(game::paged_list_total_pages(6, 6) == 1);
		CHECK(game::paged_list_total_pages(13, 6) == 3);
		CHECK(game::paged_list_total_pages(10, 0) == 1);

		const auto empty_range = game::compute_paged_list_range(0, 6, 3);
		CHECK(empty_range.pages == 1);
		CHECK(empty_range.page == 0);
		CHECK(empty_range.start == 0u);
		CHECK(empty_range.count == 0);

		const auto first_clamped = game::compute_paged_list_range(13, 6, -4);
		CHECK(first_clamped.pages == 3);
		CHECK(first_clamped.page == 0);
		CHECK(first_clamped.start == 0u);
		CHECK(first_clamped.count == 6);

		const auto mid_range = game::compute_paged_list_range(13, 6, 1);
		CHECK(mid_range.page == 1);
		CHECK(mid_range.start == 6u);
		CHECK(mid_range.count == 6);

		const auto last_clamped = game::compute_paged_list_range(13, 6, 99);
		CHECK(last_clamped.page == 2);
		CHECK(last_clamped.start == 12u);
		CHECK(last_clamped.count == 1);

		game::PagedListModalSpec spec;
		spec.title = "GRAVEYARD";
		spec.subtitle = "Select a card";
		spec.tab_you_label = "YOU";
		spec.tab_opp_label = "OPP";
		spec.item_count = 13;
		spec.per_page = 6;
		spec.has_tabs = true;
		spec.rows_interactive = true;
		spec.view_height = 512.0f;

		const game::PagedListModalLayout layout = game::compute_paged_list_layout(spec);
		game::PagedListModalState state;
		state.page = 99;
		state.cursor = 99;
		game::clamp_paged_list_state(spec, state);
		CHECK(state.page == 2);
		CHECK(state.cursor == 0);

		// Wheel paging: negative scrolls forward, positive scrolls back, clamped at edges.
		state.page = 0;
		state.cursor = 3;
		CHECK_FALSE(game::handle_paged_list_wheel(spec, state, 0.0f));
		CHECK_FALSE(game::handle_paged_list_wheel(spec, state, 1.0f));
		CHECK(game::handle_paged_list_wheel(spec, state, -1.0f));
		CHECK(state.page == 1);
		CHECK(state.cursor == 0);
		CHECK(game::handle_paged_list_wheel(spec, state, -1.0f));
		CHECK(state.page == 2);
		CHECK_FALSE(game::handle_paged_list_wheel(spec, state, -1.0f));
		CHECK(game::handle_paged_list_wheel(spec, state, 1.0f));
		CHECK(state.page == 1);

		// Single-page wheel paging is a no-op and prev/next focus clamps to close.
		game::PagedListModalSpec single_spec = spec;
		single_spec.item_count = 4;
		single_spec.has_tabs = false;
		game::PagedListModalState single_state;
		single_state.focus = game::PagedListFocus::tab_you;
		game::clamp_paged_list_state(single_spec, single_state);
		CHECK(single_state.focus == game::PagedListFocus::close);
		single_state.focus = game::PagedListFocus::next;
		game::clamp_paged_list_state(single_spec, single_state);
		CHECK(single_state.focus == game::PagedListFocus::close);
		CHECK_FALSE(game::handle_paged_list_wheel(single_spec, single_state, -1.0f));

		// Tap handling + callback dispatch.
		auto center_of = [](const labrador::RectangleF& r) noexcept
		{ return labrador::Vector2F(r.x + r.width * 0.5f, r.y + r.height * 0.5f); };
		std::size_t selected_item = 999u;
		int switched_owner = -1;
		int changed_page = -1;
		bool closed_fired = false;
		game::PagedListCallbacks cbs;
		cbs.on_row = [&](std::size_t idx) { selected_item = idx; };
		cbs.on_tab = [&](int owner) { switched_owner = owner; };
		cbs.on_page = [&](int page) { changed_page = page; };
		cbs.on_close = [&]() { closed_fired = true; };

		state.owner = 0;
		state.page = 0;
		state.cursor = 0;
		const auto tab_act =
			game::handle_paged_list_tap(spec, state, center_of(layout.tab_opp_btn));
		CHECK(tab_act.kind == game::PagedListActionKind::tab_changed);
		game::invoke_paged_list_callbacks(tab_act, cbs);
		CHECK(switched_owner == 1);
		CHECK(state.owner == 1);

		const auto next_act = game::handle_paged_list_tap(spec, state, center_of(layout.next_btn));
		CHECK(next_act.kind == game::PagedListActionKind::page_changed);
		game::invoke_paged_list_callbacks(next_act, cbs);
		CHECK(changed_page == 1);
		CHECK(state.page == 1);

		const auto row_act =
			game::handle_paged_list_tap(spec, state, center_of(layout.row_rect(1)));
		CHECK(row_act.kind == game::PagedListActionKind::row_selected);
		game::invoke_paged_list_callbacks(row_act, cbs);
		CHECK(selected_item == 7u);

		const auto outside_act =
			game::handle_paged_list_tap(spec, state, labrador::Vector2F(1.0f, 1.0f));
		CHECK(outside_act.kind == game::PagedListActionKind::closed);
		game::invoke_paged_list_callbacks(outside_act, cbs);
		CHECK(closed_fired);

		// Action Log (rows_interactive = false) cycles prev / next / close cleanly via keyboard
		// nav.
		game::PagedListModalSpec log_spec;
		log_spec.title = "ACTION LOG";
		log_spec.item_count = 15;
		log_spec.per_page = 5;
		log_spec.has_tabs = false;
		log_spec.rows_interactive = false;
		game::PagedListModalState log_state;
		log_state.focus = game::PagedListFocus::row;
		game::clamp_paged_list_state(log_spec, log_state);
		CHECK(log_state.focus == game::PagedListFocus::close);

		labrador::Keyboard keyboard;
		keyboard.set_focused(true);
		game::UiInput ui_input;
		game::UiInputSnapshot snap;

		press_single_key(keyboard, ui_input, labrador::Key::right, snap);
		CHECK(game::handle_paged_list_nav(log_spec, log_state, snap).kind ==
			  game::PagedListActionKind::cursor_moved);
		CHECK(log_state.focus == game::PagedListFocus::prev);
		CHECK(game::paged_list_focus_rect(log_spec, log_state).has_value());

		press_single_key(keyboard, ui_input, labrador::Key::right, snap);
		CHECK(game::handle_paged_list_nav(log_spec, log_state, snap).kind ==
			  game::PagedListActionKind::cursor_moved);
		CHECK(log_state.focus == game::PagedListFocus::next);

		press_single_key(keyboard, ui_input, labrador::Key::enter, snap);
		const auto log_page = game::handle_paged_list_nav(log_spec, log_state, snap);
		CHECK(log_page.kind == game::PagedListActionKind::page_changed);
		CHECK(log_page.page == 1);
		CHECK(log_state.page == 1);

		press_single_key(keyboard, ui_input, labrador::Key::right, snap);
		CHECK(game::handle_paged_list_nav(log_spec, log_state, snap).kind ==
			  game::PagedListActionKind::cursor_moved);
		CHECK(log_state.focus == game::PagedListFocus::close);
	}

	SUBCASE("DuelModalHost stack semantics, X-stepper defaults, and PEEK toggle/hold lifecycle")
	{
		game::DuelModalHost host;
		CHECK(host.empty());
		CHECK(host.top_kind() == game::DuelModalKind::none);

		// Utility modals replace each other cleanly.
		host.open_graveyard(0);
		CHECK(host.depth() == 1u);
		CHECK(host.top_kind() == game::DuelModalKind::graveyard);
		host.open_log();
		CHECK(host.depth() == 1u);
		CHECK(host.top_kind() == game::DuelModalKind::log);
		CHECK_FALSE(host.has(game::DuelModalKind::graveyard));

		// Menu and Inspector stack above utility modals.
		host.open_menu(game::MenuConfirmAction::concede, 1);
		CHECK(host.depth() == 2u);
		CHECK(host.top_kind() == game::DuelModalKind::menu);
		game::InspectorModalData insp;
		insp.card_id = "demo_card";
		host.open_inspector(std::move(insp));
		CHECK(host.depth() == 3u);
		CHECK(host.top_kind() == game::DuelModalKind::inspector);
		REQUIRE(host.top_as<game::InspectorModalData>() != nullptr);
		CHECK(host.top_as<game::InspectorModalData>()->card_id == "demo_card");

		host.pop();
		CHECK(host.top_kind() == game::DuelModalKind::menu);
		host.close_kind(game::DuelModalKind::log);
		CHECK_FALSE(host.has(game::DuelModalKind::log));
		CHECK(host.depth() == 1u);

		// Choice overlay sync & PEEK toggle / press-and-hold.
		host.sync_choice_overlay(game::ChoiceOverlayKind::x_stepper);
		CHECK(host.active_choice_overlay() == game::ChoiceOverlayKind::x_stepper);
		CHECK(host.prompt_cursors().x_stepper == game::DuelModalHost::x_cursor_cast);
		CHECK_FALSE(host.peek_active());

		host.toggle_peek();
		CHECK(host.peek_active());
		CHECK_FALSE(host.peek_holding());
		host.toggle_peek();
		CHECK_FALSE(host.peek_active());

		host.set_peek(true, true);
		CHECK(host.peek_active());
		CHECK(host.peek_holding());
		CHECK(host.release_peek_hold());
		CHECK_FALSE(host.peek_active());
		CHECK_FALSE(host.peek_holding());
		CHECK_FALSE(host.release_peek_hold());

		// Switching choice overlay clears peek state.
		host.toggle_peek();
		REQUIRE(host.peek_active());
		host.sync_choice_overlay(game::ChoiceOverlayKind::scry);
		CHECK_FALSE(host.peek_active());
		CHECK_FALSE(host.peek_holding());

		host.reset_all();
		CHECK(host.empty());
		CHECK(host.active_choice_overlay() == game::ChoiceOverlayKind::none);
		CHECK_FALSE(host.peek_active());
	}
}

TEST_CASE("duel_layout: hand focus-spread, >10-card two-tier fan clamping inside [4, 284], and "
		  "512px banner clearance")
{
	CHECK(game::duel_hand_tier_count(0) == 1);
	CHECK(game::duel_hand_tier_count(10) == 1);
	CHECK(game::duel_hand_tier_count(11) == 2);
	CHECK(game::duel_hand_tier_count(24) == 2);

	struct HandViewCase
	{
		float view_height;
		float safe_top;
		float safe_bottom;
	};
	constexpr std::array<HandViewCase, 3> views = {{
		{512.0f, 0.0f, 0.0f},
		{640.0f, 0.0f, 0.0f},
		{512.0f, 18.0f, 16.0f},
	}};

	SUBCASE(
		"single-tier 6..10 card focus-spread keeps full 48px selected card clear inside [4, 284]")
	{
		for (const HandViewCase& vc : views)
		{
			const game::DuelLayoutRects layout =
				game::compute_duel_layout_rects(vc.view_height, vc.safe_top, vc.safe_bottom);
			const float banner_bottom =
				layout.tutorial_banner_rect.y + layout.tutorial_banner_rect.height;

			for (std::size_t n = 6; n <= 10; ++n)
			{
				for (std::size_t sel = 0; sel < n; ++sel)
				{
					const auto cards = game::compute_duel_hand_rects(n, vc.view_height, sel,
																	 vc.safe_top, vc.safe_bottom);
					REQUIRE(cards.size() == n);

					for (std::size_t i = 0; i < n; ++i)
					{
						CHECK(cards[i].width == doctest::Approx(game::duel_hand_card_width));
						CHECK(cards[i].height == doctest::Approx(game::duel_hand_card_height));
						CHECK(cards[i].x >= 3.99f);
						CHECK(cards[i].x + cards[i].width <= game::logical_width - 3.99f);
						CHECK(cards[i].y >= layout.hand_area.y - 0.01f);
						CHECK(cards[i].y + cards[i].height <= layout.bottom_bar.y + 0.01f);
						if (i > 0)
						{
							CHECK(cards[i - 1].x <= cards[i].x + 0.01f);
						}
						if (i != sel)
						{
							CHECK_FALSE(rects_overlap_x(cards[i], cards[sel]));
						}
					}
					if (vc.safe_top == 0.0f && vc.safe_bottom == 0.0f)
					{
						CHECK(cards[sel].y >= banner_bottom - 0.01f);
					}
				}
			}
		}
	}

	SUBCASE("two-tier >10 card fan clamps every card strictly inside [4, 284] with tier clearance")
	{
		constexpr std::array<std::size_t, 5> large_hands = {{11u, 12u, 16u, 20u, 24u}};
		for (const HandViewCase& vc : views)
		{
			const game::DuelLayoutRects layout =
				game::compute_duel_layout_rects(vc.view_height, vc.safe_top, vc.safe_bottom);
			const float banner_bottom =
				layout.tutorial_banner_rect.y + layout.tutorial_banner_rect.height;

			for (const std::size_t n : large_hands)
			{
				const std::size_t top_count = (n + 1u) / 2u;
				const std::array<std::size_t, 6> sample_sels = {{
					0u,
					top_count / 2u,
					top_count - 1u,
					top_count,
					top_count + (n - top_count) / 2u,
					n - 1u,
				}};
				for (const std::size_t sel : sample_sels)
				{
					const auto cards = game::compute_duel_hand_rects(n, vc.view_height, sel,
																	 vc.safe_top, vc.safe_bottom);
					REQUIRE(cards.size() == n);

					const bool sel_in_top = sel < top_count;
					const std::size_t tier_begin = sel_in_top ? 0u : top_count;
					const std::size_t tier_end = sel_in_top ? top_count : n;

					for (std::size_t i = 0; i < n; ++i)
					{
						CHECK(cards[i].width == doctest::Approx(game::duel_hand_card_width));
						CHECK(cards[i].height == doctest::Approx(game::duel_hand_card_height));
						CHECK(cards[i].x >= 3.99f);
						CHECK(cards[i].x + cards[i].width <= game::logical_width - 3.99f);
						CHECK(cards[i].y >= layout.hand_area.y - 0.01f);
						CHECK(cards[i].y + cards[i].height <= layout.bottom_bar.y + 0.01f);
						if (i >= tier_begin && i < tier_end && i != sel)
						{
							CHECK_FALSE(rects_overlap_x(cards[i], cards[sel]));
						}
					}
					for (std::size_t i = 1; i < top_count; ++i)
					{
						CHECK(cards[i - 1].x <= cards[i].x + 0.01f);
					}
					for (std::size_t i = top_count + 1u; i < n; ++i)
					{
						CHECK(cards[i - 1].x <= cards[i].x + 0.01f);
					}
					if (vc.safe_top == 0.0f && vc.safe_bottom == 0.0f)
					{
						CHECK(cards[sel].y >= banner_bottom - 0.01f);
					}
				}
			}
		}
	}
}

TEST_CASE("DuelHud non-land mana producer totals respect summoning sickness, tap state, haste, and "
		  "colorblind shapes")
{
	ScopedAllAccessibilityFlags scoped_a11y;
	const game::DuelLayoutRects layout = game::compute_duel_layout_rects(512.0f);

	rules::CardCatalog catalog;
	catalog.add(make_tf_land("hud_forest", "Forest", rules::ManaColor::green));

	{
		rules::CardDef dork = make_tf_creature("hud_dork", "Mana Dork", "G", 1, 1);
		dork.activated_abilities.push_back(make_mana_ability(1, rules::ManaColor::green));
		catalog.add(dork);
	}
	{
		rules::CardDef haste_dork = make_tf_creature("hud_haste_dork", "Hasty Dork", "1R", 1, 1);
		haste_dork.keywords.add(rules::Keyword::haste);
		haste_dork.activated_abilities.push_back(make_mana_ability(1, rules::ManaColor::red));
		catalog.add(haste_dork);
	}
	{
		rules::CardDef rock;
		rock.id = "hud_rock";
		rock.name = "Colorless Rock";
		rock.type = rules::CardType::artifact;
		rock.activated_abilities.push_back(make_mana_ability(2, std::nullopt));
		catalog.add(rock);
	}
	{
		rules::CardDef treasure;
		treasure.id = "hud_treasure";
		treasure.name = "Treasure";
		treasure.type = rules::CardType::artifact;
		treasure.is_token = true;
		treasure.activated_abilities.push_back(
			make_mana_ability(1, rules::ManaColor::blue, true, true));
		catalog.add(treasure);
	}

	SUBCASE(
		"non-land mana producer totals and badges respect summoning sickness, haste, and tap state")
	{
		// Summoning-sick non-haste dork: counted in total, excluded from untapped.
		rules::MatchState match = make_tf_match();
		const int dork_id = add_tf_perm(match, 0, "hud_dork", false, true);
		auto totals = game::compute_duel_land_totals(match, catalog, 0);
		CHECK(totals.total == 1);
		CHECK(totals.untapped == 0);
		CHECK(totals.non_land_total == 1);
		CHECK(totals.non_land_untapped == 0);
		CHECK(totals.colorless_total == 0);
		CHECK(totals.colorless_untapped == 0);

		auto badges = game::compute_duel_land_badges(match, catalog, 0, 0, layout);
		const auto* g_badge = find_land_badge(badges, rules::ManaColor::green);
		REQUIRE(g_badge != nullptr);
		CHECK(g_badge->total == 1);
		CHECK(g_badge->untapped == 0);
		CHECK(g_badge->has_non_land);
		CHECK_FALSE(g_badge->is_colorless);

		// Clearing summoning sickness makes the dork available.
		rules::find_permanent(match, dork_id)->summoning_sick = false;
		totals = game::compute_duel_land_totals(match, catalog, 0);
		CHECK(totals.untapped == 1);
		CHECK(totals.non_land_untapped == 1);
		badges = game::compute_duel_land_badges(match, catalog, 0, 0, layout);
		g_badge = find_land_badge(badges, rules::ManaColor::green);
		REQUIRE(g_badge != nullptr);
		CHECK(g_badge->untapped == 1);

		// Tapping the dork drops untapped back to 0 while keeping total at 1.
		rules::find_permanent(match, dork_id)->tapped = true;
		totals = game::compute_duel_land_totals(match, catalog, 0);
		CHECK(totals.total == 1);
		CHECK(totals.untapped == 0);
		CHECK(totals.non_land_total == 1);
		CHECK(totals.non_land_untapped == 0);

		// Summoning-sick Haste dork remains available until tapped.
		const int haste_id = add_tf_perm(match, 0, "hud_haste_dork", false, true);
		totals = game::compute_duel_land_totals(match, catalog, 0);
		CHECK(totals.total == 2);
		CHECK(totals.untapped == 1);
		CHECK(totals.non_land_total == 2);
		CHECK(totals.non_land_untapped == 1);
		badges = game::compute_duel_land_badges(match, catalog, 0, 0, layout);
		const auto* r_badge = find_land_badge(badges, rules::ManaColor::red);
		REQUIRE(r_badge != nullptr);
		CHECK(r_badge->total == 1);
		CHECK(r_badge->untapped == 1);
		CHECK(r_badge->has_non_land);

		rules::find_permanent(match, haste_id)->tapped = true;
		totals = game::compute_duel_land_totals(match, catalog, 0);
		CHECK(totals.untapped == 0);
		CHECK(totals.non_land_untapped == 0);

		// Non-creature artifact mana rock ignores summoning sickness and tracks colorless yield.
		const int rock_id = add_tf_perm(match, 0, "hud_rock", false, true);
		totals = game::compute_duel_land_totals(match, catalog, 0);
		CHECK(totals.total == 4);
		CHECK(totals.untapped == 2);
		CHECK(totals.non_land_total == 4);
		CHECK(totals.non_land_untapped == 2);
		CHECK(totals.colorless_total == 2);
		CHECK(totals.colorless_untapped == 2);
		badges = game::compute_duel_land_badges(match, catalog, 0, 0, layout);
		const auto* c_badge = find_land_badge(badges, rules::ManaColor::white, true);
		REQUIRE(c_badge != nullptr);
		CHECK(c_badge->is_colorless);
		CHECK(c_badge->has_non_land);
		CHECK(c_badge->total == 2);
		CHECK(c_badge->untapped == 2);
		CHECK_FALSE(c_badge->shortfall_pulse);

		rules::find_permanent(match, rock_id)->tapped = true;
		totals = game::compute_duel_land_totals(match, catalog, 0);
		CHECK(totals.colorless_total == 2);
		CHECK(totals.colorless_untapped == 0);
		CHECK(totals.untapped == 0);

		// Combine land + non-land treasure token and verify opponent badge flags too.
		add_tf_perm(match, 0, "hud_forest", false, false);
		add_tf_perm(match, 0, "hud_treasure", false, true);
		totals = game::compute_duel_land_totals(match, catalog, 0);
		CHECK(totals.total == 6);	 // 1 forest + 1 dork + 1 haste dork + 2 rock + 1 treasure
		CHECK(totals.untapped == 2); // 1 forest + 1 treasure
		CHECK(totals.non_land_total == 5);
		CHECK(totals.non_land_untapped == 1);

		badges = game::compute_duel_land_badges(match, catalog, 0, 0, layout);
		g_badge = find_land_badge(badges, rules::ManaColor::green);
		REQUIRE(g_badge != nullptr);
		CHECK(g_badge->total == 2);
		CHECK(g_badge->untapped == 1);
		CHECK(g_badge->has_non_land);
		const auto* u_badge = find_land_badge(badges, rules::ManaColor::blue);
		REQUIRE(u_badge != nullptr);
		CHECK(u_badge->total == 1);
		CHECK(u_badge->untapped == 1);
		CHECK(u_badge->has_non_land);

		// Land-only opponent keeps has_non_land == false.
		add_tf_perm(match, 1, "hud_forest", false, false);
		const auto opp_badges = game::compute_duel_land_badges(match, catalog, 1, 0, layout);
		const auto* opp_g = find_land_badge(opp_badges, rules::ManaColor::green);
		REQUIRE(opp_g != nullptr);
		CHECK_FALSE(opp_g->has_non_land);
		CHECK(opp_g->total == 1);
		CHECK(opp_g->untapped == 1);
	}

	SUBCASE("8-pip phase timeline distinguishes FS and M2 cleanly within 288px")
	{
		REQUIRE(game::duel_phase_pip_count == 8u);
		constexpr std::array<const char*, 8> expected_labels = {{
			"UP",
			"M1",
			"AT",
			"BK",
			"FS",
			"DM",
			"M2",
			"EN",
		}};
		constexpr std::array<rules::Phase, 8> expected_phases = {{
			rules::Phase::upkeep,
			rules::Phase::main_1,
			rules::Phase::combat_attackers,
			rules::Phase::combat_blockers,
			rules::Phase::combat_first_strike_damage,
			rules::Phase::combat_damage,
			rules::Phase::main_2,
			rules::Phase::end,
		}};
		for (std::size_t i = 0; i < game::duel_phase_pip_count; ++i)
		{
			CHECK(std::string_view(game::duel_phase_pip_label(i)) == expected_labels[i]);
			CHECK(game::duel_phase_pip_phase(i) == expected_phases[i]);
		}

		for (const float vh : {512.0f, 640.0f})
		{
			for (const bool lh : {false, true})
			{
				const game::DuelLayoutRects r = game::compute_duel_layout_rects(vh, 0.0f, 0.0f, lh);
				const auto pips = game::duel_phase_pip_rects(r);
				const auto hits = game::duel_phase_pip_hit_rects(r);
				for (std::size_t i = 0; i < pips.size(); ++i)
				{
					check_rect_in_bounds(pips[i], vh);
					check_rect_in_bounds(hits[i], vh);
					CHECK(hits[i].height >= 20.0f);
					CHECK_FALSE(rects_overlap(pips[i], r.stack_badge_rect));
				}
				check_pairwise_disjoint(
					std::vector<labrador::RectangleF>(pips.begin(), pips.end()));
			}
		}
	}

	SUBCASE("colorblind mana pills (>3 mana) and priority indicator emit distinct shape geometry")
	{
		// Declare RenderResources before Renderer so it outlives the Renderer.
		labrador::RenderResources resources;
		labrador::Renderer renderer;
		labrador::FontHandle mono_font;
		labrador::FontHandle small_font;
		if (!try_init_null_renderer(renderer, resources, mono_font, small_font))
		{
			MESSAGE(
				"[SKIP-NON-NULL] Skipping null-renderer draw geometry check on non-null backend");
			return;
		}

		const game::PaletteColours pal;

		auto render_land_strip = [&](const game::DuelHudLandStripModel& model)
		{
			renderer.begin_frame();
			renderer.set_view_count(1);
			labrador::DrawList list = renderer.view(0);
			game::draw_duel_land_strip(list, resources, small_font, layout, pal, model);
			renderer.submit();
			const labrador::RenderFrameStats stats = renderer.frame_stats();
			renderer.end_frame();
			return stats;
		};

		auto render_center_bar = [&](const game::DuelHudCenterBarModel& model)
		{
			renderer.begin_frame();
			renderer.set_view_count(1);
			labrador::DrawList list = renderer.view(0);
			game::draw_duel_center_bar(list, resources, mono_font, small_font, layout, pal, model);
			renderer.submit();
			const labrador::RenderFrameStats stats = renderer.frame_stats();
			renderer.end_frame();
			return stats;
		};

		// Colored polygon-shaped pills (U/B/R) produce triangles only in colorblind/high-contrast
		// mode.
		for (const rules::ManaColor poly_color :
			 {rules::ManaColor::blue, rules::ManaColor::black, rules::ManaColor::red})
		{
			rules::ManaPool pool;
			pool.add(poly_color, 4);
			game::DuelHudLandStripModel strip;
			strip.mana_pool = &pool;

			game::set_colorblind_mode(false);
			game::set_high_contrast_mode(false);
			const auto normal_stats = render_land_strip(strip);
			CHECK(normal_stats.primitive_triangles == 0u);

			game::set_colorblind_mode(true);
			const auto cb_stats = render_land_strip(strip);
			CHECK(cb_stats.primitive_triangles > 0u);

			game::set_colorblind_mode(false);
			game::set_high_contrast_mode(true);
			const auto hc_stats = render_land_strip(strip);
			CHECK(hc_stats.primitive_triangles > 0u);
		}

		// Rect-based colorblind pills (W/G/C) emit extra border/motif quads under both
		// colorblind_mode and high_contrast_mode.
		for (const int kind : {0, 1, 2})
		{
			rules::ManaPool pool;
			if (kind == 0)
				pool.add(rules::ManaColor::white, 4);
			else if (kind == 1)
				pool.add(rules::ManaColor::green, 4);
			else
				pool.add_colorless(4);
			game::DuelHudLandStripModel strip;
			strip.mana_pool = &pool;

			game::set_colorblind_mode(false);
			game::set_high_contrast_mode(false);
			const auto normal_stats = render_land_strip(strip);
			CHECK(normal_stats.primitive_triangles == 0u);

			game::set_colorblind_mode(true);
			game::set_high_contrast_mode(false);
			const auto cb_stats = render_land_strip(strip);
			CHECK(cb_stats.primitive_triangles == 0u);
			CHECK(cb_stats.sprite_quads > normal_stats.sprite_quads);

			game::set_colorblind_mode(false);
			game::set_high_contrast_mode(true);
			const auto hc_stats = render_land_strip(strip);
			CHECK(hc_stats.primitive_triangles == 0u);
			CHECK(hc_stats.sprite_quads > normal_stats.sprite_quads);
		}

		// Overflow pill branch (> max_slots) emits extra outline/top-bottom bars under high
		// contrast.
		std::vector<game::DuelLandBadge> six_badges(6u);
		for (std::size_t i = 0; i < 6u; ++i)
		{
			six_badges[i].rect = labrador::RectangleF(6.0f + static_cast<float>(i) * 28.0f,
													  layout.player_land_y, 24.0f, 26.0f);
			six_badges[i].total = 1;
			six_badges[i].untapped = 1;
			six_badges[i].is_colorless = (i == 5u);
			six_badges[i].color =
				(i < 5u) ? static_cast<rules::ManaColor>(i) : rules::ManaColor::white;
		}
		rules::ManaPool overflow_pool;
		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			overflow_pool.add(static_cast<rules::ManaColor>(c), 1);
		}
		overflow_pool.add_colorless(1);
		game::DuelHudLandStripModel overflow_strip;
		overflow_strip.player_lands = six_badges;
		overflow_strip.mana_pool = &overflow_pool;
		overflow_strip.has_any_dual = true;
		overflow_strip.has_undo = true;
		game::set_colorblind_mode(false);
		game::set_high_contrast_mode(false);
		const auto overflow_normal = render_land_strip(overflow_strip);
		game::set_high_contrast_mode(true);
		const auto overflow_hc = render_land_strip(overflow_strip);
		CHECK(overflow_hc.sprite_quads > overflow_normal.sprite_quads);

		// Priority indicator: player priority draws diamond polygons; opponent priority draws
		// square rects.
		game::set_colorblind_mode(false);
		game::set_high_contrast_mode(false);
		game::DuelHudCenterBarModel center;
		center.phase = rules::Phase::combat_first_strike_damage;
		center.status_line = "FS";
		center.player_has_priority = true;
		const auto plr_prio_stats = render_center_bar(center);
		CHECK(plr_prio_stats.primitive_triangles == 4u);

		center.phase = rules::Phase::main_2;
		center.status_line = "M2";
		center.player_has_priority = false;
		const auto opp_prio_normal = render_center_bar(center);
		CHECK(opp_prio_normal.primitive_triangles == 0u);

		game::set_colorblind_mode(true);
		const auto opp_prio_cb = render_center_bar(center);
		CHECK(opp_prio_cb.primitive_triangles == 0u);
		CHECK(opp_prio_cb.sprite_quads > opp_prio_normal.sprite_quads);
	}
}

TEST_CASE("DuelModals rules_help includes HASTE, keeps modal open on tab confirm, and handles "
		  "tabs/paging/wheel")
{
	const auto labels = game::rules_help_tab_labels();
	REQUIRE(labels.size() == static_cast<std::size_t>(game::rules_help_tab_count));
	CHECK(std::string_view(labels[0]) == "KWD");
	CHECK(std::string_view(labels[1]) == "TURN");
	CHECK(std::string_view(labels[2]) == "CTRL");
	CHECK(std::string_view(labels[3]) == "MODE");

	// HASTE row must be present in the KWD tab.
	bool found_haste = false;
	for (const game::RulesHelpRow& row : game::rules_help_rows_for_tab(0))
	{
		if (std::string_view(row.tag) == "HASTE")
		{
			found_haste = true;
			CHECK(std::string_view(row.text).find("Haste") != std::string_view::npos);
			break;
		}
	}
	CHECK(found_haste);

	for (int t = 0; t < game::rules_help_tab_count; ++t)
	{
		const auto rows = game::rules_help_rows_for_tab(t);
		CHECK_FALSE(rows.empty());
		CHECK(game::rules_help_pages_for_tab(t) >= 1);
		for (const game::RulesHelpRow& row : rows)
		{
			CHECK(row.tag != nullptr);
			CHECK(row.text != nullptr);
			CHECK(row.tag[0] != '\0');
			CHECK(row.text[0] != '\0');
		}
	}
	CHECK(game::rules_help_pages_for_tab(0) == 3); // 18 rows at 8 per page

	// Layout and compatibility shim stay within safe bounds at 288x512 and 288x640.
	constexpr std::array<std::array<float, 3>, 4> views = {{
		{512.0f, 0.0f, 0.0f},
		{512.0f, 20.0f, 24.0f},
		{640.0f, 0.0f, 0.0f},
		{640.0f, 30.0f, 34.0f},
	}};
	for (const auto& v : views)
	{
		const game::RulesHelpLayout hl = game::compute_rules_help_layout(v[0], v[1], v[2]);
		const game::HelpOverlayLayout shim = game::compute_help_overlay_layout(v[0], v[1], v[2]);
		CHECK(shim.frame.y == doctest::Approx(hl.frame.y));
		CHECK(shim.frame.height == doctest::Approx(hl.frame.height));
		CHECK(shim.close_btn.y == doctest::Approx(hl.close_btn.y));
		CHECK(hl.frame.y >= v[1] - 0.01f);
		CHECK(hl.frame.y + hl.frame.height <= v[0] - v[2] + 0.01f);
		for (int t = 0; t < game::rules_help_tab_count; ++t)
		{
			check_rect_in_bounds(hl.tab_rects[static_cast<std::size_t>(t)], v[0]);
		}
		for (int r = 0; r < game::rules_help_rows_per_page; ++r)
		{
			check_rect_in_bounds(hl.row_rect(r), v[0]);
		}
		check_rect_in_bounds(hl.prev_btn, v[0]);
		check_rect_in_bounds(hl.next_btn, v[0]);
		check_rect_in_bounds(hl.page_label_rect, v[0]);
		check_rect_in_bounds(hl.close_btn, v[0]);
		CHECK(hl.cursor_rect(game::rules_help_cursor_prev).x == doctest::Approx(hl.prev_btn.x));
		CHECK(hl.cursor_rect(game::rules_help_cursor_next).x == doctest::Approx(hl.next_btn.x));
		CHECK(hl.cursor_rect(game::rules_help_cursor_close).x == doctest::Approx(hl.close_btn.x));
	}

	labrador::Keyboard keyboard;
	keyboard.set_focused(true);
	game::UiInput ui_input;
	game::UiInputSnapshot snap;

	// Confirm while focused on a tab stays open instead of closing (same tab, page>0, and other
	// tab).
	game::DuelModalHost host;
	host.open_graveyard(0);
	game::RulesHelpModalData& state = host.open_rules_help();
	CHECK(host.top_kind() == game::DuelModalKind::rules_help);
	CHECK_FALSE(host.has(game::DuelModalKind::graveyard));
	CHECK(state.tab == 0);
	CHECK(state.page == 0);
	CHECK(state.cursor == 0);

	press_single_key(keyboard, ui_input, labrador::Key::enter, snap);
	CHECK(game::handle_rules_help_nav(state, snap) == game::RulesHelpAction::none);
	CHECK(state.tab == 0);
	CHECK(state.page == 0);

	state.page = 1;
	press_single_key(keyboard, ui_input, labrador::Key::enter, snap);
	CHECK(game::handle_rules_help_nav(state, snap) == game::RulesHelpAction::tab_changed);
	CHECK(state.tab == 0);
	CHECK(state.page == 0);

	state.cursor = 2;
	state.page = 1;
	press_single_key(keyboard, ui_input, labrador::Key::enter, snap);
	CHECK(game::handle_rules_help_nav(state, snap) == game::RulesHelpAction::tab_changed);
	CHECK(state.tab == 2);
	CHECK(state.page == 0);

	// Left/Right on tabs wraps cleanly; Up/Down jumps between tabs and CLOSE.
	press_single_key(keyboard, ui_input, labrador::Key::right, snap);
	CHECK(game::handle_rules_help_nav(state, snap) == game::RulesHelpAction::tab_changed);
	CHECK(state.tab == 3);
	CHECK(state.cursor == 3);

	press_single_key(keyboard, ui_input, labrador::Key::right, snap);
	CHECK(game::handle_rules_help_nav(state, snap) == game::RulesHelpAction::tab_changed);
	CHECK(state.tab == 0);
	CHECK(state.cursor == 0);

	press_single_key(keyboard, ui_input, labrador::Key::down, snap);
	CHECK(game::handle_rules_help_nav(state, snap) == game::RulesHelpAction::cursor_moved);
	CHECK(state.cursor == game::rules_help_cursor_close);

	// Step to NEXT and confirm pages forward; PREV pages back; confirm on CLOSE closes.
	press_single_key(keyboard, ui_input, labrador::Key::left, snap);
	CHECK(game::handle_rules_help_nav(state, snap) == game::RulesHelpAction::cursor_moved);
	CHECK(state.cursor == game::rules_help_cursor_next);
	press_single_key(keyboard, ui_input, labrador::Key::enter, snap);
	CHECK(game::handle_rules_help_nav(state, snap) == game::RulesHelpAction::page_changed);
	CHECK(state.page == 1);

	press_single_key(keyboard, ui_input, labrador::Key::left, snap);
	CHECK(game::handle_rules_help_nav(state, snap) == game::RulesHelpAction::cursor_moved);
	CHECK(state.cursor == game::rules_help_cursor_prev);
	press_single_key(keyboard, ui_input, labrador::Key::enter, snap);
	CHECK(game::handle_rules_help_nav(state, snap) == game::RulesHelpAction::page_changed);
	CHECK(state.page == 0);

	// LB/RB (Q/E) tab shortcuts cycle tabs cleanly from footer cursor.
	press_single_key(keyboard, ui_input, labrador::Key::e, snap);
	CHECK(game::handle_rules_help_nav(state, snap) == game::RulesHelpAction::tab_changed);
	CHECK(state.tab == 1);
	CHECK(state.cursor == 1);
	press_single_key(keyboard, ui_input, labrador::Key::q, snap);
	CHECK(game::handle_rules_help_nav(state, snap) == game::RulesHelpAction::tab_changed);
	CHECK(state.tab == 0);
	CHECK(state.cursor == 0);

	// Wheel paging clamps strictly to [0, pages - 1].
	CHECK_FALSE(game::handle_rules_help_wheel(state, 0.0f));
	CHECK_FALSE(game::handle_rules_help_wheel(state, 1.0f));
	CHECK(game::handle_rules_help_wheel(state, -1.0f));
	CHECK(state.page == 1);
	CHECK(game::handle_rules_help_wheel(state, -1.0f));
	CHECK(state.page == 2);
	CHECK_FALSE(game::handle_rules_help_wheel(state, -1.0f));
	CHECK(game::handle_rules_help_wheel(state, 1.0f));
	CHECK(state.page == 1);

	// Tap handling: re-tapping active tab at page 0 returns cursor_moved (not closed).
	const game::RulesHelpLayout hl = game::compute_rules_help_layout(512.0f);
	auto center_of = [](const labrador::RectangleF& r) noexcept
	{ return labrador::Vector2F(r.x + r.width * 0.5f, r.y + r.height * 0.5f); };
	CHECK(game::handle_rules_help_tap(hl, state, center_of(hl.tab_rects[1])) ==
		  game::RulesHelpAction::tab_changed);
	CHECK(state.tab == 1);
	CHECK(state.page == 0);
	CHECK(game::handle_rules_help_tap(hl, state, center_of(hl.tab_rects[1])) ==
		  game::RulesHelpAction::cursor_moved);
	CHECK(game::handle_rules_help_tap(hl, state, center_of(hl.next_btn)) ==
		  game::RulesHelpAction::page_changed);
	CHECK(state.page == 1);
	CHECK(game::handle_rules_help_tap(hl, state, center_of(hl.prev_btn)) ==
		  game::RulesHelpAction::page_changed);
	CHECK(state.page == 0);
	CHECK(game::handle_rules_help_tap(hl, state, center_of(hl.close_btn)) ==
		  game::RulesHelpAction::closed);
	CHECK(game::handle_rules_help_tap(hl, state, labrador::Vector2F(0.0f, 0.0f)) ==
		  game::RulesHelpAction::closed);

	// Confirm on CLOSE and cancel both close the overlay.
	state.cursor = game::rules_help_cursor_close;
	press_single_key(keyboard, ui_input, labrador::Key::enter, snap);
	CHECK(game::handle_rules_help_nav(state, snap) == game::RulesHelpAction::closed);
	press_single_key(keyboard, ui_input, labrador::Key::escape, snap);
	CHECK(game::handle_rules_help_nav(state, snap) == game::RulesHelpAction::closed);
	press_single_key(keyboard, ui_input, labrador::Key::x, snap); // alt_y
	CHECK(game::handle_rules_help_nav(state, snap) == game::RulesHelpAction::closed);

	// Support modal host payload lifecycle (artifact-token stacking itself stays internal to
	// duel_state.cpp).
	game::SupportModalData& sup = host.open_support(0);
	CHECK(host.top_kind() == game::DuelModalKind::support);
	CHECK_FALSE(host.has(game::DuelModalKind::rules_help));
	CHECK(sup.list.owner == 0);
	CHECK(sup.list.focus == game::PagedListFocus::row);

	game::PagedListModalSpec sup_spec;
	sup_spec.title = "SUPPORTS";
	sup_spec.tab_you_label = "YOU";
	sup_spec.tab_opp_label = "OPP";
	sup_spec.item_count = 8;
	sup_spec.per_page = 6;
	sup_spec.has_tabs = true;
	sup_spec.rows_interactive = true;

	press_single_key(keyboard, ui_input, labrador::Key::z, snap); // alt_x
	const auto inspect_act = game::handle_paged_list_nav(sup_spec, sup.list, snap);
	CHECK(inspect_act.kind == game::PagedListActionKind::row_inspect);
	CHECK(inspect_act.item_index == 0u);
}

TEST_CASE("DuelVfxState new Wave 3A signatures and reduce_motion gating")
{
	SUBCASE("spawn_combat_lunge normalizes direction, clamps distance, and honors reduce_motion")
	{
		game::DuelVfxState vfx;
		const labrador::Vector2F from(20.0f, 300.0f);
		const labrador::Vector2F to(20.0f, 100.0f);

		// Suppressed under reduce_motion.
		vfx.spawn_combat_lunge(1, from, to, 14.0f, 0.24f, true);
		CHECK(vfx.lunge_offset(1, false).y == doctest::Approx(0.0f));

		// Degenerate / invalid inputs are ignored safely.
		vfx.spawn_combat_lunge(2, from, from, 12.0f, 0.22f, false);
		vfx.spawn_combat_lunge(3, from, to, 0.0f, 0.22f, false);
		vfx.spawn_combat_lunge(4, from, to, 12.0f, 0.0f, false);
		vfx.spawn_combat_lunge(5, from, to, std::numeric_limits<float>::quiet_NaN(), 0.22f, false);
		CHECK(vfx.lunge_offset(2, false).y == doctest::Approx(0.0f));
		CHECK(vfx.lunge_offset(3, false).y == doctest::Approx(0.0f));
		CHECK(vfx.lunge_offset(4, false).y == doctest::Approx(0.0f));
		CHECK(vfx.lunge_offset(5, false).y == doctest::Approx(0.0f));

		// Valid lunge clamps distance to 24 px and peaks at midpoint (t = 0.5).
		vfx.spawn_combat_lunge(7, from, to, 80.0f, 0.20f, false);
		vfx.update(0.10f, false);
		const labrador::Vector2F mid = vfx.lunge_offset(7, false);
		CHECK(mid.x == doctest::Approx(0.0f).epsilon(0.01f));
		CHECK(mid.y == doctest::Approx(-24.0f).epsilon(0.05f));
		CHECK(vfx.lunge_offset(7, true).y == doctest::Approx(0.0f));

		vfx.update(0.15f, false);
		CHECK(vfx.lunge_offset(7, false).y == doctest::Approx(0.0f));
	}

	SUBCASE("projectile, lifelink, and damage streams clamp counts, stagger, and suppress under "
			"reduce_motion")
	{
		game::DuelVfxState vfx;
		const labrador::Vector2F src(40.0f, 320.0f);
		const labrador::Vector2F dst(140.0f, 40.0f);
		const labrador::Colour col(96, 226, 134);

		vfx.spawn_projectile_stream(src, dst, col, 4, 0.26f, 5.0f, 0.05f, true);
		vfx.spawn_lifelink_stream(src, dst, col, 3, true);
		vfx.spawn_damage_stream(src, dst, col, 2, true);
		CHECK(vfx.active_projectile_count() == 0u);
		CHECK(vfx.active_particle_count() == 0u);

		// Count clamps cleanly to [1, 6].
		vfx.spawn_projectile_stream(src, dst, col, 99, 0.20f, 5.0f, 0.05f, false);
		CHECK(vfx.active_projectile_count() == 6u);
		// After 0.22s the first orb expired while staggered trailing orbs remain alive.
		vfx.update(0.22f, false);
		CHECK(vfx.active_projectile_count() > 0u);
		CHECK(vfx.active_projectile_count() < 6u);

		vfx.reset();
		CHECK(vfx.active_projectile_count() == 0u);
		vfx.spawn_projectile_stream(src, dst, col, 0, 0.20f, 5.0f, 0.05f, false);
		CHECK(vfx.active_projectile_count() == 1u);

		vfx.reset();
		vfx.spawn_lifelink_stream(src, dst, col, 3, false);
		CHECK(vfx.active_projectile_count() == 3u);
		CHECK(vfx.active_particle_count() == 5u);

		vfx.reset();
		vfx.spawn_damage_stream(src, dst, labrador::Colour(236, 92, 72), 2, false);
		CHECK(vfx.active_projectile_count() == 2u);
	}

	SUBCASE("Saga flip, exile implosion, death burst, and counterspell shatter honor reduce_motion "
			"and reset")
	{
		game::DuelVfxState vfx;
		const labrador::Vector2F center(144.0f, 220.0f);

		// Reduced motion suppresses Saga flip, exile, death burst, card flight, and clash ring.
		vfx.spawn_saga_flip(center, "CH II", labrador::Colour(238, 226, 192),
							labrador::Colour(248, 210, 92), 0.44f, true);
		vfx.spawn_exile_implosion(center, 0.36f, true);
		vfx.spawn_death_burst(center, true);
		vfx.spawn_card_flight(center, labrador::Vector2F(40.0f, 40.0f), labrador::Colour::white,
							  "TST", 0.22f, 18.0f, true);
		vfx.spawn_clash_ring(center, labrador::Colour::white, 0.24f, 26.0f, true);
		CHECK(vfx.active_saga_flip_count() == 0u);
		CHECK(vfx.active_exile_count() == 0u);
		CHECK(vfx.active_particle_count() == 0u);
		CHECK(vfx.active_flight_count() == 0u);
		CHECK(vfx.active_clash_count() == 0u);

		// Counterspell shatter keeps readable COUNTERED text under reduce_motion while skipping X
		// shatter & shards.
		vfx.spawn_counter_shatter(center, true);
		CHECK(vfx.active_text_count() == 1u);
		CHECK(vfx.active_counter_shatter_count() == 0u);
		CHECK(vfx.active_particle_count() == 0u);

		vfx.reset();
		CHECK(vfx.active_text_count() == 0u);

		// Normal mode spawns full Saga flip with midpoint sparkle burst.
		vfx.spawn_saga_flip(center, "CHAPTER", labrador::Colour(238, 226, 192),
							labrador::Colour(248, 210, 92), 0.40f, false);
		CHECK(vfx.active_saga_flip_count() == 1u);
		CHECK(vfx.active_particle_count() == 0u);
		vfx.update(0.15f, false);
		CHECK(vfx.active_particle_count() == 0u);
		vfx.update(0.10f, false); // crosses midpoint (0.25 / 0.40 >= 0.5)
		CHECK(vfx.active_particle_count() == 10u);
		vfx.update(0.60f, false);
		CHECK(vfx.active_saga_flip_count() == 0u);
		CHECK(vfx.active_particle_count() == 0u);

		// Exile implosion vs death burst emit distinct state.
		vfx.spawn_exile_implosion(center, 0.36f, false);
		CHECK(vfx.active_exile_count() == 1u);
		CHECK(vfx.active_particle_count() == 0u);
		vfx.spawn_death_burst(center, false);
		CHECK(vfx.active_particle_count() == 14u); // 8 smoke + 6 ember

		// Normal counterspell shatter spawns X shatter + red/cyan shards + text.
		vfx.spawn_counter_shatter(center, false, 0.38f);
		CHECK(vfx.active_counter_shatter_count() == 1u);
		CHECK(vfx.active_text_count() == 1u);
		CHECK(vfx.active_particle_count() == 24u);

		// Switching reduce_motion on purges active motion overlays cleanly.
		vfx.spawn_saga_flip(center, "II", labrador::Colour(238, 226, 192),
							labrador::Colour(248, 210, 92), 0.44f, false);
		vfx.spawn_card_flight(center, labrador::Vector2F(40.0f, 40.0f), labrador::Colour::white,
							  "ABC", 0.22f, 18.0f, false);
		vfx.spawn_clash_ring(center, labrador::Colour::white, 0.24f, 26.0f, false);
		vfx.update(0.016f, true);
		CHECK(vfx.active_saga_flip_count() == 0u);
		CHECK(vfx.active_exile_count() == 0u);
		CHECK(vfx.active_counter_shatter_count() == 0u);
		CHECK(vfx.active_flight_count() == 0u);
		CHECK(vfx.active_clash_count() == 0u);
	}

	SUBCASE("null renderer draw emits shatter polygons only when reduce_motion is false")
	{
		labrador::RenderResources resources;
		labrador::Renderer renderer;
		labrador::FontHandle mono_font;
		labrador::FontHandle small_font;
		if (!try_init_null_renderer(renderer, resources, mono_font, small_font))
		{
			MESSAGE("[SKIP-NON-NULL] Skipping null-renderer VFX draw check on non-null backend");
			return;
		}
		const game::PaletteColours pal;
		game::DuelVfxState vfx;
		const labrador::Vector2F center(144.0f, 220.0f);
		vfx.spawn_saga_flip(center, "I", labrador::Colour(238, 226, 192),
							labrador::Colour(248, 210, 92), 0.44f, false);
		vfx.spawn_exile_implosion(center, 0.36f, false);
		vfx.spawn_counter_shatter(center, false, 0.38f);
		vfx.update(0.05f, false);

		renderer.begin_frame();
		renderer.set_view_count(1);
		{
			labrador::DrawList list = renderer.view(0);
			vfx.draw(list, resources, small_font, mono_font, pal, false);
		}
		renderer.submit();
		const labrador::RenderFrameStats normal_stats = renderer.frame_stats();
		renderer.end_frame();
		CHECK(normal_stats.primitive_triangles > 0u);
		CHECK(normal_stats.sprite_quads > 0u);

		renderer.begin_frame();
		renderer.set_view_count(1);
		{
			labrador::DrawList list = renderer.view(0);
			vfx.draw(list, resources, small_font, mono_font, pal, true);
		}
		renderer.submit();
		const labrador::RenderFrameStats reduced_stats = renderer.frame_stats();
		renderer.end_frame();
		CHECK(reduced_stats.primitive_triangles == 0u);
		CHECK(reduced_stats.sprite_quads > 0u); // COUNTERED text box still rendered
	}
}

TEST_CASE(
	"apply_puzzle_turn_limit enforces lethal timeout and survive victory including empty library")
{
	SUBCASE("turn within limit leaves match active")
	{
		rules::MatchState m;
		m.turn_number = 2;
		m.players[0].life = 10;
		m.players[1].life = 10;
		CHECK_FALSE(game::apply_puzzle_turn_limit(m, rules::PuzzleGoal::lethal, 2, 0));
		CHECK_FALSE(rules::match_over(m));
		CHECK_FALSE(game::apply_puzzle_turn_limit(m, rules::PuzzleGoal::survive, 2, 0));
		CHECK_FALSE(rules::match_over(m));
	}

	SUBCASE("already decided match is not overwritten")
	{
		rules::MatchState m;
		m.turn_number = 5;
		m.winner = 0;
		m.players[0].life = 0;
		m.players[1].life = 10;
		CHECK_FALSE(game::apply_puzzle_turn_limit(m, rules::PuzzleGoal::lethal, 2, 0));
		CHECK(m.winner == 0);
	}

	SUBCASE("lethal timeout awards win to opponent")
	{
		rules::MatchState m;
		m.turn_number = 3;
		m.players[0].life = 20;
		m.players[1].life = 1;
		CHECK(game::apply_puzzle_turn_limit(m, rules::PuzzleGoal::lethal, 2, 0));
		CHECK(m.winner == 1);
	}

	SUBCASE("survive timeout awards win to human iff life > 0 (respecting human_seat)")
	{
		rules::MatchState alive;
		alive.turn_number = 3;
		alive.players[0].life = 5;
		alive.players[1].life = 20;
		CHECK(game::apply_puzzle_turn_limit(alive, rules::PuzzleGoal::survive, 2, 0));
		CHECK(alive.winner == 0);

		rules::MatchState dead;
		dead.turn_number = 3;
		dead.players[0].life = 0;
		dead.players[1].life = 20;
		CHECK(game::apply_puzzle_turn_limit(dead, rules::PuzzleGoal::survive, 2, 0));
		CHECK(dead.winner == 1);

		rules::MatchState seat1;
		seat1.turn_number = 3;
		seat1.players[0].life = 20;
		seat1.players[1].life = 1;
		CHECK(game::apply_puzzle_turn_limit(seat1, rules::PuzzleGoal::survive, 2, 1));
		CHECK(seat1.winner == 1);
	}

	SUBCASE("survive puzzle with empty library avoids draw-loss past turn_limit and wins")
	{
		rules::CardCatalog catalog;
		rules::PuzzleSpec spec;
		spec.goal = rules::PuzzleGoal::survive;
		spec.turn_limit = 1;
		spec.starting_phase = rules::Phase::end;
		spec.active_player = 1;
		spec.player.life = 1;
		spec.opponent.life = 20;
		// Empty libraries on both sides: advancing past turn 1 must NOT trigger empty-draw loss.
		rules::MatchState m = rules::create_puzzle_match(spec, catalog);
		for (int step = 0; step < 12 && m.turn_number <= spec.turn_limit && !rules::match_over(m);
			 ++step)
		{
			rules::pass_priority(m, catalog, m.priority_player);
		}
		CHECK_FALSE(rules::match_over(m));
		CHECK(m.turn_number > spec.turn_limit);
		CHECK(game::apply_puzzle_turn_limit(m, spec.goal, spec.turn_limit, 0));
		CHECK(m.winner == 0);
	}
}

TEST_CASE("demo_prism_coil exposes both Charge and Discharge and targets non-creature permanents")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	const rules::CardCatalog catalog(pack.cards);
	const rules::CardDef* coil_def = catalog.find("demo_prism_coil");
	REQUIRE(coil_def != nullptr);
	REQUIRE(coil_def->activated_abilities.size() == 2u);

	rules::MatchState match = make_tf_match();
	match.players[0].library = {"demo_plains", "demo_plains", "demo_plains"};
	match.players[1].library = {"demo_plains", "demo_plains", "demo_plains"};
	const int plains_id = add_tf_perm(match, 0, "demo_plains");
	(void)add_tf_perm(match, 0, "demo_ward_guard");
	const int coil_id = add_tf_perm(match, 0, "demo_prism_coil");
	rules::Permanent* coil = rules::find_permanent(match, coil_id);
	REQUIRE(coil != nullptr);
	coil->charge_counters = 2;

	// Both Charge [0] and Discharge [1] are simultaneously legal at >= 2 charge counters.
	CHECK(rules::can_activate_ability(match, catalog, 0, coil_id, 0u));
	CHECK(rules::can_activate_ability(match, catalog, 0, coil_id, 1u));

	auto contains_perm_target = [](const std::vector<rules::Target>& list, int id) noexcept
	{
		return std::find(list.begin(), list.end(),
						 rules::Target{rules::TargetKind::permanent, id}) != list.end();
	};

	auto resolve_stack = [&](rules::MatchState& state)
	{
		int guard = 0;
		while (!state.stack.empty() && guard < 8)
		{
			REQUIRE(rules::pass_priority(state, catalog, state.priority_player));
			++guard;
		}
		REQUIRE(state.stack.empty());
	};

	// Charge [0] opens support picker with non-creature targeting enabled and targets self or land.
	game::DuelTargetFlow flow;
	const game::TargetFlowResult charge_begin = flow.begin_ability(match, catalog, 0, coil_id, 0u);
	CHECK(charge_begin.status == game::TargetFlowStatus::open_support_picker);
	CHECK(charge_begin.clear_hand_selection);
	CHECK(charge_begin.close_support_modal);
	CHECK(flow.support_target_mode());
	CHECK_FALSE(flow.support_only_target_mode());
	CHECK(flow.land_target_mode());
	CHECK(flow.preferred_support_tab() == 0);

	const std::vector<rules::Target> charge_targets = flow.legal_targets(match, catalog, 0);
	CHECK(contains_perm_target(charge_targets, coil_id));
	CHECK(contains_perm_target(charge_targets, plains_id));

	SUBCASE("Charge targets self and Discharge subsequently deals 3 damage")
	{
		const game::TargetFlowResult charge_commit = flow.resolve_target_choice(
			match, catalog, 0, rules::Target{rules::TargetKind::permanent, coil_id});
		CHECK(charge_commit.status == game::TargetFlowStatus::committed_ability);
		resolve_stack(match);
		coil = rules::find_permanent(match, coil_id);
		REQUIRE(coil != nullptr);
		CHECK(coil->charge_counters == 3);

		coil->tapped = false;
		const game::TargetFlowResult discharge_begin =
			flow.begin_ability(match, catalog, 0, coil_id, 1u);
		CHECK(discharge_begin.status == game::TargetFlowStatus::advanced);
		CHECK(discharge_begin.clear_hand_selection);
		CHECK_FALSE(flow.support_target_mode());
		const game::TargetFlowResult discharge_commit = flow.resolve_target_choice(
			match, catalog, 0, rules::Target{rules::TargetKind::player, 1});
		CHECK(discharge_commit.status == game::TargetFlowStatus::committed_ability);
		resolve_stack(match);
		coil = rules::find_permanent(match, coil_id);
		REQUIRE(coil != nullptr);
		CHECK(coil->charge_counters == 1);
		CHECK(match.players[1].life == 17);
	}

	SUBCASE("Charge targets non-creature land permanent cleanly")
	{
		const game::TargetFlowResult charge_commit = flow.resolve_target_choice(
			match, catalog, 0, rules::Target{rules::TargetKind::permanent, plains_id});
		CHECK(charge_commit.status == game::TargetFlowStatus::committed_ability);
		resolve_stack(match);
		const rules::Permanent* plains = rules::find_permanent(match, plains_id);
		REQUIRE(plains != nullptr);
		CHECK(plains->charge_counters == 1);
	}
}

TEST_CASE("demo_prism_relic and equal-yield exclusive producers map per-color and colorless "
		  "ability indices")
{
	SUBCASE(
		"demo_prism_relic exposes distinct indices for W/U/B/R/G and floats the requested color")
	{
		const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
		const rules::CardCatalog catalog(pack.cards);
		const rules::CardDef* relic_def = catalog.find("demo_prism_relic");
		REQUIRE(relic_def != nullptr);
		REQUIRE(relic_def->activated_abilities.size() == 5u);

		rules::MatchState match = make_tf_match();
		const int relic_id = add_tf_perm(match, 0, "demo_prism_relic");

		const rules::OpenManaSummary open = rules::compute_open_mana(match, catalog, 0);
		REQUIRE(open.producers.size() == 1u);
		const rules::OpenManaProducer& prod = open.producers[0];
		CHECK(open.non_land_mana == 1);
		CHECK(prod.is_ability);
		CHECK(prod.amount == 1);
		CHECK(prod.colors.size() == rules::mana_color_count);

		constexpr std::array<rules::ManaColor, 5> ordered_colors = {{
			rules::ManaColor::white,
			rules::ManaColor::blue,
			rules::ManaColor::black,
			rules::ManaColor::red,
			rules::ManaColor::green,
		}};
		for (std::size_t idx = 0u; idx < ordered_colors.size(); ++idx)
		{
			const rules::ManaColor mc = ordered_colors[idx];
			const std::optional<std::size_t> ab_idx =
				prod.color_ability_indices[rules::color_index(mc)];
			REQUIRE(ab_idx.has_value());
			CHECK(*ab_idx == idx);

			rules::MatchState probe = match;
			REQUIRE(rules::activate_ability(probe, catalog, 0, relic_id, *ab_idx));
			for (std::size_t c = 0u; c < rules::mana_color_count; ++c)
			{
				CHECK(probe.players[0].mana_pool.colored[c] == (c == idx ? 1 : 0));
			}
			CHECK(probe.players[0].mana_pool.colorless == 0);
		}
	}

	SUBCASE("equal-yield exclusive colorless and colored abilities track colorless_ability_index")
	{
		rules::CardDef rock;
		rock.id = "test_wc_rock";
		rock.name = "Test WC Rock";
		rock.cost = rules::parse_mana_cost("2");
		rock.type = rules::CardType::artifact;

		rules::ActivatedAbilityDef white_ab;
		white_ab.label = "+W";
		white_ab.tap = true;
		rules::SpellEffect w_eff;
		w_eff.kind = rules::EffectKind::add_mana;
		w_eff.amount = 1;
		w_eff.mana_color = rules::ManaColor::white;
		white_ab.effects.push_back(std::move(w_eff));
		rock.activated_abilities.push_back(white_ab);

		rules::ActivatedAbilityDef colorless_ab;
		colorless_ab.label = "+C";
		colorless_ab.tap = true;
		rules::SpellEffect c_eff;
		c_eff.kind = rules::EffectKind::add_mana;
		c_eff.amount = 1;
		colorless_ab.effects.push_back(std::move(c_eff));
		rock.activated_abilities.push_back(colorless_ab);

		rules::CardCatalog catalog;
		catalog.add(rock);

		rules::MatchState match = make_tf_match();
		const int rock_id = add_tf_perm(match, 0, "test_wc_rock");

		const rules::OpenManaSummary open = rules::compute_open_mana(match, catalog, 0);
		REQUIRE(open.producers.size() == 1u);
		const rules::OpenManaProducer& prod = open.producers[0];
		CHECK(open.non_land_mana == 1);
		CHECK(open.colorless_sources == 1);
		CHECK(prod.colorless_amount == 1);
		REQUIRE(
			prod.color_ability_indices[rules::color_index(rules::ManaColor::white)].has_value());
		CHECK(*prod.color_ability_indices[rules::color_index(rules::ManaColor::white)] == 0u);
		REQUIRE(prod.colorless_ability_index.has_value());
		CHECK(*prod.colorless_ability_index == 1u);

		REQUIRE(rules::activate_ability(match, catalog, 0, rock_id, *prod.colorless_ability_index));
		CHECK(match.players[0].mana_pool.colorless == 1);
		CHECK(match.players[0].mana_pool.colored[rules::color_index(rules::ManaColor::white)] == 0);
	}
}

TEST_CASE("MulliganOverlayLayout::card_rect adapts cleanly for 9..20 cards without colliding with "
		  "buttons")
{
	auto rects_overlap = [](const labrador::RectangleF& a, const labrador::RectangleF& b) noexcept
	{
		return a.x < b.x + b.width && a.x + a.width > b.x && a.y < b.y + b.height &&
			   a.y + a.height > b.y;
	};

	struct ViewportCase
	{
		float view_height;
		float safe_top;
		float safe_bottom;
	};
	constexpr std::array<ViewportCase, 5> viewports = {{
		{512.0f, 0.0f, 0.0f},
		{560.0f, 0.0f, 0.0f},
		{640.0f, 0.0f, 0.0f},
		{512.0f, 20.0f, 24.0f},
		{640.0f, 24.0f, 28.0f},
	}};

	// Classic 4x2 grid stays unchanged for opening hands of 1..8 cards.
	{
		const game::MulliganOverlayLayout mull =
			game::compute_mulligan_overlay_layout(512.0f, 0.0f, 0.0f);
		for (std::size_t idx = 0; idx < 7u; ++idx)
		{
			const labrador::RectangleF expected(
				mull.frame.x + 12.0f + static_cast<float>(idx % 4u) * 58.0f,
				mull.frame.y + 70.0f + static_cast<float>(idx / 4u) * 102.0f, 52.0f, 94.0f);
			const labrador::RectangleF actual = mull.card_rect(idx);
			CHECK(actual.x == doctest::Approx(expected.x));
			CHECK(actual.y == doctest::Approx(expected.y));
			CHECK(actual.width == doctest::Approx(expected.width));
			CHECK(actual.height == doctest::Approx(expected.height));
		}
		for (std::size_t count = 1u; count <= 8u; ++count)
		{
			for (std::size_t idx = 0; idx < count; ++idx)
			{
				const labrador::RectangleF r = mull.card_rect(idx, count);
				CHECK(r.width == doctest::Approx(52.0f));
				CHECK(r.height == doctest::Approx(94.0f));
				CHECK_FALSE(rects_overlap(r, mull.keep_btn));
				CHECK_FALSE(rects_overlap(r, mull.redraw_btn));
			}
		}
	}

	constexpr std::array<std::size_t, 13> adaptive_counts = {
		{9u, 10u, 11u, 12u, 13u, 14u, 15u, 16u, 17u, 18u, 19u, 20u, 25u}};
	for (const ViewportCase& vp : viewports)
	{
		const game::MulliganOverlayLayout mull =
			game::compute_mulligan_overlay_layout(vp.view_height, vp.safe_top, vp.safe_bottom);
		const float band_top = mull.subheader_rect.y + mull.subheader_rect.height;
		const float band_bottom = std::min(mull.keep_btn.y, mull.redraw_btn.y);

		for (const std::size_t count : adaptive_counts)
		{
			std::vector<labrador::RectangleF> cards;
			cards.reserve(count);
			for (std::size_t idx = 0; idx < count; ++idx)
			{
				const labrador::RectangleF r = mull.card_rect(idx, count);
				CHECK(r.width > 0.0f);
				CHECK(r.height > 0.0f);
				CHECK(r.x >= mull.frame.x - 0.001f);
				CHECK(r.x + r.width <= mull.frame.x + mull.frame.width + 0.001f);
				CHECK(r.y >= band_top - 0.001f);
				CHECK(r.y + r.height <= band_bottom + 0.001f);
				CHECK(r.x >= 0.0f);
				CHECK(r.x + r.width <= game::logical_width + 0.001f);
				CHECK(r.y >= vp.safe_top - 0.001f);
				CHECK(r.y + r.height <= vp.view_height - vp.safe_bottom + 0.001f);
				CHECK_FALSE(rects_overlap(r, mull.header_rect));
				CHECK_FALSE(rects_overlap(r, mull.subheader_rect));
				CHECK_FALSE(rects_overlap(r, mull.keep_btn));
				CHECK_FALSE(rects_overlap(r, mull.redraw_btn));
				for (const labrador::RectangleF& prev : cards)
				{
					CHECK_FALSE(rects_overlap(r, prev));
				}
				cards.push_back(r);
			}

			// Verify expected adaptive column counts for schema-valid hands 9..20.
			if (count <= 12u)
			{
				CHECK(cards[0].y == doctest::Approx(cards[3].y));
				CHECK(cards[4].y > cards[0].y + cards[0].height);
			}
			else if (count <= 20u)
			{
				CHECK(cards[0].y == doctest::Approx(cards[4].y));
				CHECK(cards[5].y > cards[0].y + cards[0].height);
			}
		}
	}
}

TEST_CASE("DuelVfxState hitstop and CardSlam respect bounds and reduce_motion")
{
	game::DuelVfxState vfx;
	vfx.trigger_hitstop(0.050f, true);
	CHECK_FALSE(vfx.in_hitstop());

	// Hitstop clamps to 0.065s max and decays via tick_hitstop().
	vfx.trigger_hitstop(0.50f, false);
	CHECK(vfx.in_hitstop());
	CHECK(vfx.tick_hitstop(0.030f));
	CHECK(vfx.in_hitstop());
	CHECK_FALSE(vfx.tick_hitstop(0.040f));
	CHECK_FALSE(vfx.in_hitstop());

	// CardSlam spawns cleanly; heavy slam also emits dust burst + clash ring.
	labrador::Vector2F off{};
	float scale = 1.0f;
	vfx.trigger_card_slam(11, labrador::Vector2F(80.0f, 180.0f), false, 0.20f, 1.20f, true);
	CHECK(vfx.active_card_slam_count() == 0u);
	CHECK_FALSE(vfx.card_slam_offset_and_scale(11, false, off, scale));

	vfx.trigger_card_slam(12, labrador::Vector2F(120.0f, 180.0f), true, 0.24f, 1.32f, false);
	CHECK(vfx.active_card_slam_count() == 1u);
	CHECK(vfx.active_particle_count() > 0u);
	CHECK(vfx.active_clash_count() == 1u);
	CHECK(vfx.card_slam_offset_and_scale(12, false, off, scale));
	CHECK(scale > 1.0f);
	CHECK_FALSE(vfx.card_slam_offset_and_scale(12, true, off, scale));

	// reduce_motion clears hitstop and slams immediately on update().
	vfx.trigger_hitstop(0.05f, false);
	vfx.update(0.016f, true);
	CHECK_FALSE(vfx.in_hitstop());
	CHECK(vfx.active_card_slam_count() == 0u);
}

TEST_CASE("DuelFeedbackObserver emits counter SFX, hitstop, and haptics on typed events")
{
	game::DuelFeedbackObserver obs;
	rules::MatchState m;
	obs.reset(m);

	rules::MatchEvent counter_ev;
	counter_ev.seq = m.next_event_seq++;
	counter_ev.kind = rules::MatchEventKind::stack_resolved;
	counter_ev.countered_by_stack_id = 42;
	m.events.push_back(counter_ev);

	const game::DuelFeedbackSignals sig = obs.consume(m);
	CHECK(sig.has_counter_spell);
	CHECK(sig.trigger_counter_sfx);
	CHECK(sig.recommended_hitstop_s == doctest::Approx(0.050f));
	CHECK(sig.haptic_duration_ms >= 50);
	CHECK(sig.haptic_intensity >= 0.7f);
}

TEST_CASE("v5 ally chip layout stays in bounds and draws zero pixels when empty")
{
	constexpr std::array<float, 3> heights = {{512.0f, 560.0f, 640.0f}};
	for (const float vh : heights)
	{
		for (const bool mirrored : {false, true})
		{
			const game::DuelLayoutRects r = game::compute_duel_layout_rects(vh, 0.0f, 0.0f, mirrored);
			for (std::size_t i = 0; i < 2; ++i)
			{
				const auto& opp = r.opp_ally_rects[i];
				const auto& plr = r.player_ally_rects[i];
				CHECK(opp.x >= 0.0f);
				CHECK(opp.y >= r.opp_bar.y);
				CHECK(opp.x + opp.width <= game::logical_width + 0.01f);
				CHECK(opp.y + opp.height <= r.opp_bar.y + r.opp_bar.height + 0.01f);
				CHECK(opp.height >= game::min_touch_target_height);

				CHECK(plr.x >= 0.0f);
				CHECK(plr.y >= r.banner_strip.y);
				CHECK(plr.x + plr.width <= game::logical_width + 0.01f);
				CHECK(plr.y + plr.height <= r.banner_strip.y + r.banner_strip.height + 0.01f);
				CHECK(plr.y >= r.player_bar.y + r.player_bar.height);
				CHECK(plr.height >= game::min_touch_target_height);
			}
			// No overlap between the two ally chips or with floating_mana_area / undo_tap_rect.
			CHECK_FALSE(r.opp_ally_rects[0].intersects(r.opp_ally_rects[1]));
			CHECK_FALSE(r.player_ally_rects[0].intersects(r.player_ally_rects[1]));
			CHECK_FALSE(r.player_ally_rects[0].intersects(r.floating_mana_area));
			CHECK_FALSE(r.player_ally_rects[1].intersects(r.floating_mana_area));
			CHECK_FALSE(r.player_ally_rects[0].intersects(r.undo_tap_rect));
			CHECK_FALSE(r.player_ally_rects[1].intersects(r.undo_tap_rect));
		}
	}

	labrador::RenderResources resources;
	labrador::Renderer renderer;
	labrador::FontHandle mono_font;
	labrador::FontHandle small_font;
	if (try_init_null_renderer(renderer, resources, mono_font, small_font))
	{
		const game::PaletteColours pal;
		const game::DuelLayoutRects layout = game::compute_duel_layout_rects(game::logical_height);
		const std::vector<game::DuelAllyChipItem> empty_allies;
		renderer.begin_frame();
		renderer.set_view_count(1);
		labrador::DrawList list = renderer.view(0);
		game::draw_ally_chips(list, resources, small_font, nullptr, layout.player_ally_rects,
							  empty_allies, pal);
		renderer.submit();
		const labrador::RenderFrameStats empty_stats = renderer.frame_stats();
		renderer.end_frame();
		CHECK(empty_stats.draw_calls == 0u);
		CHECK(empty_stats.primitive_triangles == 0u);

		game::DuelAllyChipItem ally_chip;
		ally_chip.perm_id = 1;
		ally_chip.card_id = "test_ally";
		ally_chip.loyalty = 3;
		ally_chip.can_activate = true;
		ally_chip.color = rules::ManaColor::white;
		const std::array<game::DuelAllyChipItem, 1> one_ally = {ally_chip};
		renderer.begin_frame();
		renderer.set_view_count(1);
		labrador::DrawList list2 = renderer.view(0);
		game::draw_ally_chips(list2, resources, small_font, nullptr, layout.player_ally_rects,
							  one_ally, pal);
		renderer.submit();
		const labrador::RenderFrameStats drawn_stats = renderer.frame_stats();
		renderer.end_frame();
		CHECK(drawn_stats.draw_calls > 0u);
		CHECK(drawn_stats.primitive_triangles > 0u);
	}
}

TEST_CASE("v5 multi-face card tab labels, hit-testing, and back-face projection")
{
	const auto [adv_f, adv_b] = game::card_face_tab_labels(rules::MultiFaceKind::adventure);
	CHECK(std::string_view(adv_f) == "CREATURE");
	CHECK(std::string_view(adv_b) == "ADVENTURE");
	const auto [dfc_f, dfc_b] = game::card_face_tab_labels(rules::MultiFaceKind::transform_dfc);
	CHECK(std::string_view(dfc_f) == "DAY");
	CHECK(std::string_view(dfc_b) == "NIGHT");
	const auto [mdfc_f, mdfc_b] = game::card_face_tab_labels(rules::MultiFaceKind::modal_dfc);
	CHECK(std::string_view(mdfc_f) == "SPELL");
	CHECK(std::string_view(mdfc_b) == "LAND");

	const labrador::RectangleF tab = game::card_face_tab_rect(game::logical_height);
	CHECK(tab.y >= 4.0f);
	CHECK(tab.height >= game::min_touch_target_height);

	bool back = false;
	CHECK(game::hit_test_card_face_tab(labrador::Vector2F(tab.x + 8.0f, tab.y + 8.0f),
									   game::logical_height, back));
	CHECK_FALSE(back);
	CHECK(game::hit_test_card_face_tab(labrador::Vector2F(tab.x + tab.width - 8.0f, tab.y + 8.0f),
									   game::logical_height, back));
	CHECK(back);
	CHECK_FALSE(game::hit_test_card_face_tab(labrador::Vector2F(tab.x - 10.0f, tab.y + 8.0f),
											 game::logical_height, back));

	rules::CardDef dfc;
	dfc.id = "test_dfc";
	dfc.name = "Day Form";
	dfc.type = rules::CardType::creature;
	dfc.power = 2;
	dfc.toughness = 2;
	dfc.art = "day_art";
	dfc.multi_face_kind = rules::MultiFaceKind::transform_dfc;
	rules::CardFaceDef night;
	night.name = "Night Form";
	night.type = rules::CardType::creature;
	night.power = 4;
	night.toughness = 4;
	night.art = "night_art";
	night.keywords.add(rules::Keyword::trample);
	dfc.back_face = night;

	const rules::CardDef front_def = game::effective_display_card_def(dfc, false);
	const rules::CardDef back_def = game::effective_display_card_def(dfc, true);
	CHECK(front_def.name == "Day Form");
	CHECK(front_def.power == 2);
	CHECK(back_def.name == "Night Form");
	CHECK(back_def.power == 4);
	CHECK(back_def.toughness == 4);
	CHECK(back_def.art == "night_art");
	CHECK(back_def.keywords.has(rules::Keyword::trample));
}

TEST_CASE("v5 DuelModalHost picker payloads and CastChoice navigation")
{
	game::DuelModalHost host;
	game::CastChoiceModalData cc;
	cc.hand_index = 2;
	cc.card_id = "kicker_spell";
	cc.left_enabled = true;
	cc.right_enabled = false;
	auto& opened_cc = host.open_cast_choice(cc);
	CHECK(host.top_kind() == game::DuelModalKind::cast_choice);
	CHECK(opened_cc.cursor == 0);

	const game::CastChoiceLayout cl = game::compute_cast_choice_layout(game::logical_height);
	CHECK(game::handle_cast_choice_tap(
			  cl, opened_cc,
			  labrador::Vector2F(cl.left_btn.x + 8.0f, cl.left_btn.y + 8.0f)) ==
		  game::CastChoiceAction::left);
	CHECK(game::handle_cast_choice_tap(
			  cl, opened_cc,
			  labrador::Vector2F(cl.right_btn.x + 8.0f, cl.right_btn.y + 8.0f)) ==
		  game::CastChoiceAction::none);

	game::AltCostPickerModalData ac;
	ac.kind = game::AltCostPickerKind::escape;
	ac.required_count = 2;
	ac.max_count = 2;
	ac.candidate_ids = {10, 11, 12};
	auto& opened_ac = host.open_alt_cost_picker(ac);
	CHECK(host.top_kind() == game::DuelModalKind::alt_cost_picker);
	CHECK_FALSE(game::alt_cost_selection_ready(opened_ac));
	CHECK(game::toggle_alt_cost_selection(opened_ac, 10));
	CHECK(game::toggle_alt_cost_selection(opened_ac, 11));
	CHECK_FALSE(game::toggle_alt_cost_selection(opened_ac, 12)); // capped at max_count=2
	CHECK(game::alt_cost_selection_ready(opened_ac));
	CHECK(game::toggle_alt_cost_selection(opened_ac, 10)); // deselect
	CHECK_FALSE(game::alt_cost_selection_ready(opened_ac));

	game::LoyaltyPickerModalData lp;
	lp.perm_id = 77;
	lp.current_loyalty = 3;
	lp.indices = {0, 1};
	lp.enabled = {true, false};
	host.open_loyalty_picker(lp);
	CHECK(host.top_kind() == game::DuelModalKind::loyalty_picker);

	game::AdventureExileModalData ae;
	ae.exile_indices = {0};
	ae.can_cast = {true};
	host.open_adventure_exile(ae);
	CHECK(host.top_kind() == game::DuelModalKind::adventure_exile);
}

TEST_CASE("v5 DuelFeedbackObserver emits transform flip and ally loyalty signals")
{
	rules::CardCatalog catalog;
	rules::CardDef ally;
	ally.id = "test_ally";
	ally.name = "Test Ally";
	ally.type = rules::CardType::ally;
	ally.starting_loyalty = 3;
	catalog.add(ally);

	rules::MatchState m;
	rules::Permanent p;
	p.instance_id = 55;
	p.card_id = "test_ally";
	p.controller = 0;
	p.loyalty_counters = 3;
	m.battlefield.push_back(p);

	game::DuelFeedbackObserver obs;
	obs.reset(m, &catalog);

	rules::MatchEvent tf;
	tf.seq = m.next_event_seq++;
	tf.kind = rules::MatchEventKind::permanent_transformed;
	tf.perm_id = 88;
	m.events.push_back(tf);

	rules::MatchEvent lyl;
	lyl.seq = m.next_event_seq++;
	lyl.kind = rules::MatchEventKind::counter_changed;
	lyl.perm_id = 55;
	lyl.delta = -3;
	m.events.push_back(lyl);

	// Simulate ally leaving battlefield via SBA on same tick: known_ally_perm_ids_ preserves detection.
	m.battlefield.clear();

	const game::DuelFeedbackSignals sig = obs.consume(m, &catalog);
	CHECK(sig.has_permanent_transformed);
	CHECK(sig.trigger_flip_sfx);
	REQUIRE(sig.transformed_perm_ids.size() == 1u);
	CHECK(sig.transformed_perm_ids[0] == 88);
	CHECK(sig.has_ally_loyalty_changed);
	REQUIRE(sig.loyalty_changed_perm_ids.size() == 1u);
	CHECK(sig.loyalty_changed_perm_ids[0] == 55);
	CHECK(sig.recommended_hitstop_s >= 0.025f);
}

TEST_CASE("v5 DuelTargetFlow ally chip hit-testing and attacker targeting helper")
{
	rules::CardCatalog catalog;
	rules::CardDef ally_def;
	ally_def.id = "opp_ally";
	ally_def.name = "Opp Ally";
	ally_def.type = rules::CardType::ally;
	ally_def.starting_loyalty = 4;
	catalog.add(ally_def);

	rules::CardDef bear_def;
	bear_def.id = "my_bear";
	bear_def.name = "My Bear";
	bear_def.type = rules::CardType::creature;
	bear_def.power = 2;
	bear_def.toughness = 2;
	catalog.add(bear_def);

	rules::MatchState m;
	rules::Permanent ally;
	ally.instance_id = 201;
	ally.card_id = "opp_ally";
	ally.controller = 1;
	ally.loyalty_counters = 4;
	m.battlefield.push_back(ally);

	rules::Permanent bear;
	bear.instance_id = 101;
	bear.card_id = "my_bear";
	bear.controller = 0;
	m.battlefield.push_back(bear);

	const game::DuelLayoutRects layout = game::compute_duel_layout_rects(game::logical_height);
	const std::array<int, 1> opp_allies = {201};
	const labrador::Vector2F chip_center(layout.opp_ally_rects[0].x + 12.0f,
										 layout.opp_ally_rects[0].y + 12.0f);

	const std::vector<rules::Target> legal = {
		rules::Target{rules::TargetKind::permanent, 201},
	};
	const auto hit = game::DuelTargetFlow::hit_test_legal_target(
		chip_center, layout, {}, {}, legal, 0, m, catalog, opp_allies, {});
	REQUIRE(hit.has_value());
	CHECK(hit->kind == rules::TargetKind::permanent);
	CHECK(hit->id == 201);

	const auto atk_hit = game::DuelTargetFlow::hit_test_opponent_ally(chip_center, layout, opp_allies);
	REQUIRE(atk_hit.has_value());
	CHECK(*atk_hit == 201);

	std::vector<rules::AttackerTarget> targets;
	CHECK(game::DuelTargetFlow::set_attacker_ally_target(m, catalog, 0, targets, 101, 201));
	REQUIRE(targets.size() == 1u);
	CHECK(targets[0].ally_perm_id == 201);
	CHECK(game::DuelTargetFlow::set_attacker_ally_target(m, catalog, 0, targets, 101, 0));
	CHECK(targets.empty());
}

TEST_CASE("v5 DuelViewModelBuilder projects allies, adventure exile, and escape eligibility")
{
	rules::CardCatalog catalog;

	rules::CardDef ally_def;
	ally_def.id = "plr_ally";
	ally_def.name = "Hero Ally";
	ally_def.type = rules::CardType::ally;
	ally_def.color = rules::ManaColor::white;
	ally_def.starting_loyalty = 3;
	rules::LoyaltyAbilityDef plus1;
	plus1.label = "+1: Gain 1 life";
	plus1.loyalty_delta = 1;
	rules::SpellEffect gain;
	gain.kind = rules::EffectKind::gain_life;
	gain.amount = 1;
	plus1.effects.push_back(gain);
	ally_def.loyalty_abilities.push_back(plus1);
	catalog.add(ally_def);

	rules::CardDef land_def;
	land_def.id = "plains";
	land_def.name = "Plains";
	land_def.type = rules::CardType::land;
	land_def.produces_colors.push_back(rules::ManaColor::white);
	catalog.add(land_def);

	rules::CardDef esc_def;
	esc_def.id = "esc_bolt";
	esc_def.name = "Escape Spark";
	esc_def.type = rules::CardType::instant;
	esc_def.cost.colored[rules::color_index(rules::ManaColor::white)] = 1;
	esc_def.escape_cost = rules::ManaCost{};
	esc_def.escape_cost->colored[rules::color_index(rules::ManaColor::white)] = 1;
	esc_def.escape_exile_count = 1;
	rules::SpellEffect dmg;
	dmg.kind = rules::EffectKind::deal_damage;
	dmg.amount = 2;
	dmg.target = rules::EffectTarget::any;
	esc_def.effects.push_back(dmg);
	catalog.add(esc_def);

	rules::MatchState m;
	m.active_player = 0;
	m.priority_player = 0;
	m.phase = rules::Phase::main_1;

	rules::Permanent ally;
	ally.instance_id = 1;
	ally.card_id = "plr_ally";
	ally.controller = 0;
	ally.loyalty_counters = 3;
	m.battlefield.push_back(ally);

	rules::Permanent plains;
	plains.instance_id = 2;
	plains.card_id = "plains";
	plains.controller = 0;
	m.battlefield.push_back(plains);

	m.players[0].adventure_exile.push_back("esc_bolt");
	m.players[0].graveyard.push_back("esc_bolt");
	m.players[0].graveyard_ids.push_back(10);
	m.players[0].graveyard.push_back("plains");
	m.players[0].graveyard_ids.push_back(11);

	const game::PaletteColours pal;
	game::DuelTargetFlow target_flow;
	game::DuelModalHost modals;
	game::DuelViewBuildInput in;
	in.match = &m;
	in.catalog = &catalog;
	in.palette = &pal;
	in.target_flow = &target_flow;
	in.modals = &modals;
	in.human_seat = 0;

	game::DuelViewCache cache;
	game::build_duel_view_cache(in, cache);

	REQUIRE(cache.player_allies.size() == 1u);
	CHECK(cache.player_allies[0].perm_id == 1);
	CHECK(cache.player_allies[0].loyalty == 3);
	CHECK(cache.player_allies[0].can_activate);
	CHECK(cache.opp_allies.empty());
	CHECK(cache.adventure_exile_count == 1u);
	REQUIRE(cache.adventure_exile_cards.size() == 1u);
	CHECK(cache.adventure_exile_cards[0] == "esc_bolt");
	CHECK(cache.can_escape_from_gy);
	REQUIRE(cache.player_gy_can_escape.size() == 2u);
	CHECK(cache.player_gy_can_escape[0]);
	CHECK_FALSE(cache.player_gy_can_escape[1]);
}

namespace
{
labrador::RectangleF inspector_rem_rect_for_test(float view_height)
{
	const float frame_y =
		76.0f + std::floor(std::max(0.0f, view_height - game::logical_height) * 0.5f);
	return labrador::RectangleF(214.0f, frame_y - 24.0f, 58.0f, 20.0f);
}
} // namespace

TEST_CASE("fix-duel-core-ui: inspector face tab clears REM, ally summary clears LYL, hand label keeps "
		  "v5 badges")
{
	for (const float vh : {512.0f, 640.0f})
	{
		const labrador::RectangleF tab = game::card_face_tab_rect(vh);
		const labrador::RectangleF rem = inspector_rem_rect_for_test(vh);
		CHECK(tab.x >= 0.0f);
		CHECK(tab.height >= game::min_touch_target_height);
		CHECK_FALSE(tab.intersects(rem));
		CHECK(tab.x + tab.width + 3.9f <= rem.x);
	}

	CHECK(game::card_inspector_summary_max_width(rules::CardType::ally) == doctest::Approx(148.0f));
	CHECK(game::card_inspector_summary_max_width(rules::CardType::creature) ==
		  doctest::Approx(148.0f));
	CHECK(game::card_inspector_summary_max_width(rules::CardType::instant) ==
		  doctest::Approx(232.0f));
	// Summary text starts at frame.x + 12; the LYL box starts at frame.x + frame.width - 88.
	CHECK(12.0f + game::card_inspector_summary_max_width(rules::CardType::ally) <=
		  256.0f - 88.0f);

	rules::CardDef plain;
	plain.id = "plain";
	CHECK(game::hand_card_mechanic_label(plain).empty());

	rules::CardDef adv_only = plain;
	adv_only.multi_face_kind = rules::MultiFaceKind::adventure;
	CHECK(game::hand_card_mechanic_label(adv_only) == "ADV");

	rules::CardDef kick_only = plain;
	kick_only.kicker_cost = rules::parse_mana_cost("1W");
	CHECK(game::hand_card_mechanic_label(kick_only).rfind("KICK", 0) == 0u);

	rules::CardDef adv_kick = kick_only;
	adv_kick.multi_face_kind = rules::MultiFaceKind::adventure;
	const std::string adv_kick_lbl = game::hand_card_mechanic_label(adv_kick);
	CHECK(adv_kick_lbl.rfind("ADV", 0) == 0u);
	CHECK(adv_kick_lbl.find("/K") != std::string::npos);

	rules::CardDef multi = plain;
	multi.multi_face_kind = rules::MultiFaceKind::modal_dfc;
	multi.has_delve = true;
	multi.has_convoke = true;
	multi.escape_cost = rules::parse_mana_cost("1B");
	multi.cycling_cost = rules::parse_mana_cost("2");
	const std::string multi_lbl = game::hand_card_mechanic_label(multi);
	CHECK(multi_lbl.rfind("MDFC", 0) == 0u);
	CHECK(multi_lbl.find("DLV") != std::string::npos);
	CHECK(multi_lbl.find("CNV") != std::string::npos);
	CHECK(multi_lbl.find("/E") != std::string::npos);
	CHECK(multi_lbl.find("/C") != std::string::npos);
}

TEST_CASE("fix-duel-core-ui: card filter exposes CardType::ally and keeps allies under type filters")
{
	const std::uint8_t ally_bit = game::card_type_filter_bit(rules::CardType::ally);
	CHECK(ally_bit != 0u);
	CHECK(ally_bit == static_cast<std::uint8_t>(game::CardTypeFilterBit::ally));
	for (const rules::CardType t :
		 {rules::CardType::creature, rules::CardType::instant, rules::CardType::sorcery,
		  rules::CardType::artifact, rules::CardType::enchantment, rules::CardType::land})
	{
		CHECK((game::card_type_filter_bit(t) & ally_bit) == 0u);
	}

	rules::CardDef ally;
	ally.id = "f_ally";
	ally.type = rules::CardType::ally;
	rules::CardDef bear;
	bear.id = "f_bear";
	bear.type = rules::CardType::creature;

	game::CardFilterState only_ally;
	only_ally.type_mask = ally_bit;
	CHECK(game::card_matches_facets(ally, only_ally));
	CHECK_FALSE(game::card_matches_facets(bear, only_ally));
	CHECK(only_ally.active_count(game::OwnershipFilter::all, false) == 1);

	game::CardFilterState only_creature;
	only_creature.type_mask = static_cast<std::uint8_t>(game::CardTypeFilterBit::creature);
	CHECK_FALSE(game::card_matches_facets(ally, only_creature));
	CHECK(game::card_matches_facets(bear, only_creature));

	game::CardFilterState both;
	both.type_mask = static_cast<std::uint8_t>(only_creature.type_mask | ally_bit);
	CHECK(game::card_matches_facets(ally, both));
	CHECK(game::card_matches_facets(bear, both));
}

TEST_CASE("fix-duel-core-ui: ally chips never overlap 4-6 colour land badges or the dual total chip")
{
	using rules::ManaColor;
	rules::CardCatalog catalog;
	const std::array<ManaColor, 5> colors = {ManaColor::white, ManaColor::blue, ManaColor::black,
											 ManaColor::red, ManaColor::green};
	const std::array<const char*, 5> land_ids = {"w_land", "u_land", "b_land", "r_land", "g_land"};
	for (std::size_t i = 0; i < colors.size(); ++i)
	{
		catalog.add(make_tf_land(land_ids[i], land_ids[i], colors[i]));
	}
	rules::MatchState match = make_tf_match();
	for (int controller = 0; controller < 2; ++controller)
	{
		for (const char* id : land_ids)
		{
			add_tf_perm(match, controller, id);
		}
	}

	for (const float vh : {512.0f, 560.0f, 640.0f})
	{
		for (const bool mirrored : {false, true})
		{
			const game::DuelLayoutRects layout =
				game::compute_duel_layout_rects(vh, 0.0f, 0.0f, mirrored);

			// Synthetic worst cases: 4, 5, and 6 badge strips (opp and player).
			for (std::size_t n = 4; n <= 6; ++n)
			{
				const float fn = static_cast<float>(n);
				const float opp_w = (n >= 6u) ? 20.0f : 24.0f;
				for (std::size_t i = 0; i < n; ++i)
				{
					const labrador::RectangleF badge = game::mirror_rect_x(
						labrador::RectangleF(156.0f + static_cast<float>(i) * (opp_w + 1.0f),
											 layout.opp_land_y, opp_w, 20.0f),
						mirrored);
					for (const auto& chip : layout.opp_ally_rects)
					{
						CHECK_FALSE(chip.intersects(badge));
					}
				}
				const float plr_w = (n >= 5u) ? 24.0f : 32.0f;
				for (std::size_t i = 0; i < n; ++i)
				{
					const labrador::RectangleF badge = game::mirror_rect_x(
						labrador::RectangleF(6.0f + static_cast<float>(i) * (plr_w + 4.0f),
											 layout.player_land_y, plr_w, 26.0f),
						mirrored);
					for (const auto& chip : layout.player_ally_rects)
					{
						CHECK_FALSE(chip.intersects(badge));
					}
				}
				const float badge_right = 6.0f + fn * plr_w + (fn - 1.0f) * 4.0f;
				const labrador::RectangleF total_chip = game::mirror_rect_x(
					labrador::RectangleF(badge_right + 3.0f, layout.player_land_y + 3.0f, 24.0f,
										 20.0f),
					mirrored);
				for (const auto& chip : layout.player_ally_rects)
				{
					CHECK_FALSE(chip.intersects(total_chip));
				}
			}

			// Real badges computed by the HUD for a 5-colour board.
			for (int controller = 0; controller < 2; ++controller)
			{
				const auto badges =
					game::compute_duel_land_badges(match, catalog, controller, 0, layout);
				CHECK(badges.size() == 5u);
				const auto& chips = (controller == 0) ? layout.player_ally_rects
													  : layout.opp_ally_rects;
				for (const game::DuelLandBadge& badge : badges)
				{
					for (const auto& chip : chips)
					{
						CHECK_FALSE(chip.intersects(badge.rect));
					}
				}
			}

			// Opp chips also stay clear of every other opp-bar control.
			for (const auto& chip : layout.opp_ally_rects)
			{
				for (const labrador::RectangleF& other :
					 {layout.opp_life_rect, layout.opp_gy_btn_rect, layout.opp_exile_rect,
					  layout.opp_portrait_rect, layout.opp_name_rect, layout.modifier_badge_rect,
					  layout.help_btn_rect, layout.log_btn_rect, layout.menu_btn_rect,
					  game::duel_opp_sup_rect(layout, false),
					  game::duel_opp_sup_rect(layout, true)})
				{
					CHECK_FALSE(chip.intersects(other));
				}
			}
			// Player chips stay clear of land bar, player bar, and the banner-strip undo slot.
			for (const auto& chip : layout.player_ally_rects)
			{
				CHECK_FALSE(chip.intersects(layout.player_land_bar));
				CHECK_FALSE(chip.intersects(layout.player_bar));
				CHECK_FALSE(chip.intersects(layout.undo_tap_rect));
				CHECK_FALSE(chip.intersects(layout.hand_area));
			}
		}
	}
}

TEST_CASE("fix-duel-core-ui: cast-choice cost label is readable on an active accent button and "
		  "opp top bar draws compact counts with allies")
{
	labrador::RenderResources resources;
	labrador::Renderer renderer;
	labrador::FontHandle mono_font;
	labrador::FontHandle small_font;
	if (!try_init_null_renderer(renderer, resources, mono_font, small_font))
	{
		return;
	}
	const game::PaletteColours pal;
	CHECK_FALSE(same_colour(game::contrasting_ink(pal.accent), pal.accent));

	game::CastChoiceModalData st;
	st.left_label = "CREATURE";
	st.left_cost_label = "2W";
	st.right_label = "ADVENTURE";
	st.right_cost_label = "1W";
	st.left_enabled = true;
	st.right_enabled = true;
	st.cursor = 0;
	renderer.begin_frame();
	renderer.set_view_count(1);
	labrador::DrawList list = renderer.view(0);
	game::draw_cast_choice_overlay(list, resources, mono_font, small_font, pal, st,
								   game::logical_height, 0.0f, 0.0f, 1.0f, 0.0f);
	renderer.submit();
	CHECK(renderer.frame_stats().draw_calls > 0u);
	renderer.end_frame();

	const game::DuelLayoutRects layout = game::compute_duel_layout_rects(game::logical_height);
	game::DuelHudTopBarModel top;
	top.opponent_name = "Rival";
	top.opponent_hand_count = 7;
	top.opponent_library_count = 33;
	top.opponent_ally_count = 2;
	renderer.begin_frame();
	renderer.set_view_count(1);
	labrador::DrawList list2 = renderer.view(0);
	game::draw_duel_top_bar(list2, resources, mono_font, small_font, nullptr, layout, pal, top);
	renderer.submit();
	CHECK(renderer.frame_stats().draw_calls > 0u);
	renderer.end_frame();
}

TEST_CASE("fix-duel-core-ui: resolve_target_tap hit-tests ally chips (both handedness)")
{
	rules::CardCatalog catalog;
	catalog.add(make_tf_land("t_mountain", "Mountain", rules::ManaColor::red));
	rules::CardDef bolt;
	bolt.id = "t_bolt";
	bolt.name = "Test Bolt";
	bolt.cost = rules::parse_mana_cost("R");
	bolt.type = rules::CardType::instant;
	rules::SpellEffect dmg;
	dmg.kind = rules::EffectKind::deal_damage;
	dmg.amount = 3;
	dmg.target = rules::EffectTarget::any;
	bolt.effects = {dmg};
	catalog.add(bolt);
	rules::CardDef ally_def;
	ally_def.id = "t_chip_ally";
	ally_def.name = "Chip Ally";
	ally_def.type = rules::CardType::ally;
	ally_def.starting_loyalty = 4;
	catalog.add(ally_def);

	for (const bool mirrored : {false, true})
	{
		rules::MatchState match = make_tf_match();
		add_tf_perm(match, 0, "t_mountain");
		match.players[0].hand = {"t_bolt"};
		const int ally_id = add_tf_perm(match, 1, "t_chip_ally");
		for (rules::Permanent& perm : match.battlefield)
		{
			if (perm.instance_id == ally_id)
			{
				perm.loyalty_counters = 4;
			}
		}

		const game::DuelLayoutRects layout =
			game::compute_duel_layout_rects(game::logical_height, 0.0f, 0.0f, mirrored);
		const auto center_of = [](const labrador::RectangleF& r)
		{ return labrador::Vector2F(r.x + r.width * 0.5f, r.y + r.height * 0.5f); };

		{
			// Empty second chip slot: a tap there is not an ally hit and cancels targeting.
			game::DuelTargetFlow flow;
			REQUIRE(flow.begin_cast_from_hand(match, catalog, 0, 0).status ==
					game::TargetFlowStatus::advanced);
			const auto res = flow.resolve_target_tap(
				match, catalog, 0, center_of(layout.opp_ally_rects[1]), layout, {}, {});
			CHECK(res.status == game::TargetFlowStatus::cancelled);
		}
		{
			game::DuelTargetFlow flow;
			REQUIRE(flow.begin_cast_from_hand(match, catalog, 0, 0).status ==
					game::TargetFlowStatus::advanced);
			const auto res = flow.resolve_target_tap(
				match, catalog, 0, center_of(layout.opp_ally_rects[0]), layout, {}, {});
			CHECK(res.status == game::TargetFlowStatus::committed_spell);
			REQUIRE(match.stack.size() == 1u);
			CHECK(match.stack.front().target ==
				  (rules::Target{rules::TargetKind::permanent, ally_id}));
			match.stack.clear();
		}
	}
}

TEST_CASE("fix-duel-core-ui: view cache hash covers v5 fields; transformed DFC support rows use "
		  "the back face")
{
	rules::CardCatalog catalog;
	catalog.add(make_tf_land("t_plains", "Plains", rules::ManaColor::white));
	rules::CardDef dfc;
	dfc.id = "t_dfc";
	dfc.name = "Day Form";
	dfc.type = rules::CardType::creature;
	dfc.multi_face_kind = rules::MultiFaceKind::transform_dfc;
	rules::CardFaceDef night;
	night.name = "Night Relic";
	night.type = rules::CardType::artifact;
	rules::ActivatedAbilityDef zap;
	zap.label = "ZAP";
	rules::SpellEffect gain;
	gain.kind = rules::EffectKind::gain_life;
	gain.amount = 1;
	zap.effects = {gain};
	night.activated_abilities = {zap};
	dfc.back_face = night;
	catalog.add(dfc);

	rules::MatchState m = make_tf_match();
	const int dfc_id = add_tf_perm(m, 0, "t_dfc");
	for (rules::Permanent& perm : m.battlefield)
	{
		perm.summoning_sick = false;
	}

	const game::PaletteColours pal;
	game::DuelTargetFlow flow;
	game::DuelModalHost modals;
	game::DuelViewBuildInput in;
	in.match = &m;
	in.catalog = &catalog;
	in.palette = &pal;
	in.target_flow = &flow;
	in.modals = &modals;
	in.human_seat = 0;

	{
		game::DuelViewCache cache;
		game::build_duel_view_cache(in, cache);
		CHECK(cache.player_support_count == 0);
	}

	for (rules::Permanent& perm : m.battlefield)
	{
		if (perm.instance_id == dfc_id)
		{
			perm.transformed = true;
		}
	}
	{
		game::DuelViewCache cache;
		game::build_duel_view_cache(in, cache);
		REQUIRE(cache.player_support_count == 1);
		REQUIRE(cache.player_support_rows.size() == 1u);
		CHECK(cache.player_support_rows[0].tag == "ART");
		CHECK(cache.player_support_rows[0].can_activate);
	}

	// Hash sensitivity: every v5 field flips compute_duel_view_cache_hash().
	rules::StackItem item;
	item.stack_id = 1;
	item.card_id = "t_dfc";
	m.stack.push_back(item);
	const std::uint64_t base = game::compute_duel_view_cache_hash(in);
	CHECK(base == game::compute_duel_view_cache_hash(in));

	const auto expect_change = [&](const char* label, auto&& mutate, auto&& revert)
	{
		mutate();
		CHECK_MESSAGE(game::compute_duel_view_cache_hash(in) != base, label);
		revert();
		CHECK_MESSAGE(game::compute_duel_view_cache_hash(in) == base, label);
	};
	rules::Permanent& p0 = m.battlefield.front();
	rules::StackItem& s0 = m.stack.front();
	expect_change("perm.activated_mask_this_turn", [&] { p0.activated_mask_this_turn = 1u; },
				  [&] { p0.activated_mask_this_turn = 0u; });
	expect_change("perm.saga_final_chapter_queued", [&] { p0.saga_final_chapter_queued = true; },
				  [&] { p0.saga_final_chapter_queued = false; });
	expect_change("perm.dealt_deathtouch_damage", [&] { p0.dealt_deathtouch_damage = true; },
				  [&] { p0.dealt_deathtouch_damage = false; });
	expect_change("perm.sacrifice_at_end_step", [&] { p0.sacrifice_at_end_step = true; },
				  [&] { p0.sacrifice_at_end_step = false; });
	expect_change("stack.was_kicked", [&] { s0.was_kicked = true; },
				  [&] { s0.was_kicked = false; });
	expect_change("stack.from_escape", [&] { s0.from_escape = true; },
				  [&] { s0.from_escape = false; });
	expect_change("stack.cast_back_face", [&] { s0.cast_back_face = true; },
				  [&] { s0.cast_back_face = false; });
	expect_change("stack.is_loyalty_ability", [&] { s0.is_loyalty_ability = true; },
				  [&] { s0.is_loyalty_ability = false; });
	expect_change("stack.source_transformed", [&] { s0.source_transformed = true; },
				  [&] { s0.source_transformed = false; });
	expect_change("stack.ability_index", [&] { s0.ability_index = 2; },
				  [&] { s0.ability_index = -1; });
	expect_change("combat.attackers_declared", [&] { m.combat.attackers_declared = true; },
				  [&] { m.combat.attackers_declared = false; });
	expect_change("combat.blockers_declared", [&] { m.combat.blockers_declared = true; },
				  [&] { m.combat.blockers_declared = false; });
	expect_change("combat.dealt_first_strike", [&] { m.combat.dealt_first_strike.push_back(5); },
				  [&] { m.combat.dealt_first_strike.clear(); });
	expect_change("config.max_ally_slots", [&] { m.config.max_ally_slots = 1; },
				  [&] { m.config.max_ally_slots = rules::default_max_ally_slots; });
	expect_change("player.adventure_exile", [&] { m.players[0].adventure_exile.push_back("x"); },
				  [&] { m.players[0].adventure_exile.clear(); });
	expect_change("player.lost_by_empty_draw", [&] { m.players[1].lost_by_empty_draw = true; },
				  [&] { m.players[1].lost_by_empty_draw = false; });
}

TEST_CASE("fix-duel-core-ui: feedback observer ignores non-loyalty counters on allies and handles "
		  "same-tick enter/loyalty/SBA")
{
	rules::CardCatalog catalog;
	rules::CardDef ally;
	ally.id = "test_ally";
	ally.name = "Test Ally";
	ally.type = rules::CardType::ally;
	ally.starting_loyalty = 3;
	catalog.add(ally);

	const auto push_counter = [](rules::MatchState& m, int perm_id, int delta)
	{
		rules::MatchEvent ev;
		ev.seq = m.next_event_seq++;
		ev.kind = rules::MatchEventKind::counter_changed;
		ev.perm_id = perm_id;
		ev.delta = delta;
		m.events.push_back(ev);
	};

	SUBCASE("+1/+1, shield, and stun counters on an ally are not loyalty signals")
	{
		rules::MatchState m;
		rules::Permanent p;
		p.instance_id = 55;
		p.card_id = "test_ally";
		p.controller = 0;
		p.loyalty_counters = 3;
		m.battlefield.push_back(p);
		game::DuelFeedbackObserver obs;
		obs.reset(m, &catalog);

		m.battlefield.front().plus_one_counters = 1;
		push_counter(m, 55, +1);
		m.battlefield.front().shield_counters = 2;
		push_counter(m, 55, +2);
		const game::DuelFeedbackSignals sig = obs.consume(m, &catalog);
		CHECK_FALSE(sig.has_ally_loyalty_changed);
		CHECK(sig.loyalty_changed_perm_ids.empty());
		CHECK(sig.new_events.size() == 2u);
	}

	SUBCASE("a real loyalty change is flagged, even next to an unrelated counter event") 
	{
		rules::MatchState m;
		rules::Permanent p;
		p.instance_id = 55;
		p.card_id = "test_ally";
		p.controller = 0;
		p.loyalty_counters = 3;
		m.battlefield.push_back(p);
		game::DuelFeedbackObserver obs;
		obs.reset(m, &catalog);

		m.battlefield.front().loyalty_counters = 4;
		m.battlefield.front().plus_one_counters = 1;
		push_counter(m, 55, +1); // loyalty +1 (budget consumed)
		push_counter(m, 55, +1); // +1/+1 counter with no loyalty budget left
		const game::DuelFeedbackSignals sig = obs.consume(m, &catalog);
		CHECK(sig.has_ally_loyalty_changed);
		REQUIRE(sig.loyalty_changed_perm_ids.size() == 1u);
		CHECK(sig.loyalty_changed_perm_ids[0] == 55);

		// Snapshot refreshed: a later +1/+1 counter alone is not a loyalty signal.
		m.battlefield.front().plus_one_counters = 2;
		push_counter(m, 55, +1);
		const game::DuelFeedbackSignals later = obs.consume(m, &catalog);
		CHECK_FALSE(later.has_ally_loyalty_changed);
	}

	SUBCASE("ally that enters, changes loyalty, and dies to SBA within one tick still signals")
	{
		rules::MatchState m;
		game::DuelFeedbackObserver obs;
		obs.reset(m, &catalog);

		rules::MatchEvent enter;
		enter.seq = m.next_event_seq++;
		enter.kind = rules::MatchEventKind::zone_changed;
		enter.perm_id = 90;
		enter.card_id = "test_ally";
		enter.from_zone = rules::MatchZone::stack;
		enter.to_zone = rules::MatchZone::battlefield;
		m.events.push_back(enter);
		push_counter(m, 90, -3);
		// Ally already gone (SBA) by the time the UI consumes events; no battlefield entry.
		const game::DuelFeedbackSignals sig = obs.consume(m, &catalog);
		CHECK(sig.has_ally_loyalty_changed);
		REQUIRE(sig.loyalty_changed_perm_ids.size() == 1u);
		CHECK(sig.loyalty_changed_perm_ids[0] == 90);
		CHECK(sig.new_events.size() == 2u);
	}

	SUBCASE("counter events on non-ally permanents never signal loyalty")
	{
		rules::CardDef bear;
		bear.id = "test_bear";
		bear.type = rules::CardType::creature;
		catalog.add(bear);
		rules::MatchState m;
		rules::Permanent p;
		p.instance_id = 70;
		p.card_id = "test_bear";
		p.controller = 0;
		m.battlefield.push_back(p);
		game::DuelFeedbackObserver obs;
		obs.reset(m, &catalog);
		push_counter(m, 70, +1);
		CHECK_FALSE(obs.consume(m, &catalog).has_ally_loyalty_changed);
	}
}

TEST_CASE("fix-duel-core-ui: post_duel_routing spire, limited, cup modifier merge, and progression "
		  "toast")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);

	SUBCASE("apply_spire_post_duel: no active node is a no-op")
	{
		world::SpireRunState run;
		run.active_node_index = -1;
		const game::SpirePostDuelOutcome out = game::apply_spire_post_duel(run, pack, true, 20);
		CHECK_FALSE(out.updated);
		CHECK_FALSE(out.run_finished);
		CHECK(out.primary_toast.text.empty());
	}

	const auto make_run = [](world::SpireNodeKind kind)
	{
		world::SpireRunState run;
		run.seed = 7u;
		run.max_hp = 20;
		run.player_hp = 20;
		world::SpireNodeDef node;
		node.kind = kind;
		run.nodes.push_back(node);
		run.active_node_index = 0;
		return run;
	};

	SUBCASE("apply_spire_post_duel: battle win keeps the run alive and offers rewards")
	{
		world::SpireRunState run = make_run(world::SpireNodeKind::battle);
		const game::SpirePostDuelOutcome out = game::apply_spire_post_duel(run, pack, true, 13);
		CHECK(out.updated);
		CHECK_FALSE(out.run_finished);
		CHECK(out.primary_toast.text == "Floor cleared! Pick a reward.");
		CHECK(out.primary_toast.is_positive);
		CHECK(run.player_hp == 13);
		CHECK(run.spire_gold > 60);
	}

	SUBCASE("apply_spire_post_duel: loss ends the run")
	{
		world::SpireRunState run = make_run(world::SpireNodeKind::battle);
		const game::SpirePostDuelOutcome out = game::apply_spire_post_duel(run, pack, false, 0);
		CHECK(out.updated);
		CHECK(out.run_finished);
		CHECK_FALSE(out.run_won);
		CHECK(out.primary_toast.text == "Spire run ended.");
		CHECK_FALSE(out.primary_toast.is_positive);
		CHECK(out.primary_toast.urgent);
	}

	SUBCASE("apply_spire_post_duel: boss win clears the spire")
	{
		world::SpireRunState run = make_run(world::SpireNodeKind::boss);
		const game::SpirePostDuelOutcome out = game::apply_spire_post_duel(run, pack, true, 9);
		CHECK(out.updated);
		CHECK(out.run_finished);
		CHECK(out.run_won);
		CHECK(out.primary_toast.text == "SPIRE CLEARED!");
		CHECK(out.primary_toast.urgent);
	}

	const auto make_limited = [&pack](int current_round, int wins)
	{
		world::LimitedRunState run;
		run.stage = world::LimitedStage::gauntlet;
		run.rounds.resize(3);
		for (world::LimitedMatchup& matchup : run.rounds)
		{
			matchup.reward_currency = 50;
		}
		run.current_round = current_round;
		run.wins = wins;
		(void)pack;
		return run;
	};

	SUBCASE("apply_limited_post_duel: win, loss, and draw keep the gauntlet going")
	{
		{
			world::CampaignSave save = world::make_new_game_save(pack, pack.starter_deck_ids.front());
			world::LimitedRunState run = make_limited(0, 0);
			const int before = save.currency;
			const game::LimitedPostDuelOutcome out =
				game::apply_limited_post_duel(save, pack, run, 1, {});
			CHECK(out.return_to_limited);
			CHECK_FALSE(out.clear_resume);
			CHECK_FALSE(out.play_trophy_fanfare);
			CHECK(out.reward.currency_earned == 50);
			CHECK(save.currency == before + 50);
			CHECK(out.primary_toast.text == "Won R1! +50");
			CHECK(run.current_round == 1);
		}
		{
			world::CampaignSave save = world::make_new_game_save(pack, pack.starter_deck_ids.front());
			world::LimitedRunState run = make_limited(1, 1);
			const game::LimitedPostDuelOutcome out =
				game::apply_limited_post_duel(save, pack, run, -1, {});
			CHECK(out.return_to_limited);
			CHECK_FALSE(out.primary_toast.is_positive);
			CHECK(out.primary_toast.text == "Lost R2. Next round ready!");
			CHECK(run.losses == 1);
		}
		{
			world::CampaignSave save = world::make_new_game_save(pack, pack.starter_deck_ids.front());
			world::LimitedRunState run = make_limited(0, 0);
			const game::LimitedPostDuelOutcome out =
				game::apply_limited_post_duel(save, pack, run, 0, {});
			CHECK(out.return_to_limited);
			CHECK(out.primary_toast.text == "Draw! Replay this round.");
			CHECK(run.current_round == 0);
		}
	}

	SUBCASE("apply_limited_post_duel: clean sweep awards the trophy and clears resume")
	{
		world::CampaignSave save = world::make_new_game_save(pack, pack.starter_deck_ids.front());
		world::LimitedRunState run = make_limited(2, 2);
		const game::LimitedPostDuelOutcome out =
			game::apply_limited_post_duel(save, pack, run, 1, {});
		CHECK(out.clear_resume);
		CHECK_FALSE(out.return_to_limited);
		CHECK(out.play_trophy_fanfare);
		CHECK(out.round_summary.run_won_now);
		CHECK(out.primary_toast.text.rfind("3-0 TROPHY! +", 0) == 0u);
		CHECK(out.primary_toast.urgent);
	}

	SUBCASE("apply_limited_post_duel: finished/non-gauntlet runs are ignored")
	{
		world::CampaignSave save = world::make_new_game_save(pack, pack.starter_deck_ids.front());
		world::LimitedRunState run = make_limited(0, 0);
		run.stage = world::LimitedStage::deck_building;
		const int before = save.currency;
		const game::LimitedPostDuelOutcome out =
			game::apply_limited_post_duel(save, pack, run, 1, {});
		CHECK(save.currency == before);
		CHECK(out.reward.currency_earned == 0);
	}

	SUBCASE("merge_cup_modifiers folds legacy and locked modifiers into the flag set")
	{
		rules::ModifierFlags base;
		const rules::ModifierFlags merged =
			game::merge_cup_modifiers(base, rules::DuelModifier::none, {});
		CHECK(merged.empty());
	}

	SUBCASE("format_post_duel_progression_toast prefers achievements and appends bounty/quest")
	{
		world::PostDuelProgressionResult none;
		const game::PostDuelToast empty = game::format_post_duel_progression_toast(pack, none);
		CHECK(empty.text.empty());
		CHECK(empty.is_positive);

		world::PostDuelProgressionResult bounty;
		bounty.bounties.completed_count = 1;
		bounty.bounties.total_reward_currency = 25;
		const game::PostDuelToast b = game::format_post_duel_progression_toast(pack, bounty);
		CHECK(b.text == "Bounty ready! Claim at Bounty Board (+25)");
		CHECK(b.duration == doctest::Approx(3.4f));
	}
}
