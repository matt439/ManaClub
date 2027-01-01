"""Milestone 5 (v2.0) card art builders for ManaClub's original demo pack."""

from __future__ import annotations

from typing import Callable

from .canvas import PixelCanvas


def make_v2_card_art(canvas_cls: type[PixelCanvas] = PixelCanvas) -> list[tuple[str, Callable[[], PixelCanvas]]]:
    def dual_scene(sky_ramp, left_col, right_col, accent_col, horizon=19, variant=0):
        def draw():
            c = canvas_cls(48, 32)
            c.grad_v(sky_ramp, 0, horizon)
            c.stars(100 + variant * 17, 10, horizon - 4, "cream", accent_col)
            # Left landform
            c.poly(
                [(0, horizon), (14, horizon - 6 - (variant % 3)), (26, horizon), (26, 31), (0, 31)],
                left_col[0],
            )
            c.poly(
                [(0, horizon + 1), (13, horizon - 3), (23, horizon + 2), (23, 31), (0, 31)],
                left_col[1],
            )
            # Right landform
            c.poly(
                [(21, horizon), (35, horizon - 7 + (variant % 2)), (47, horizon - 1), (47, 31), (21, 31)],
                right_col[0],
            )
            c.poly(
                [(24, horizon + 2), (35, horizon - 3), (47, horizon + 3), (47, 31), (24, 31)],
                right_col[1],
            )
            # Shared shimmering stream / border down the middle
            c.poly([(20, horizon), (27, horizon), (31, 31), (17, 31)], accent_col)
            for y in range(horizon + 2, 31, 3):
                c.line(21 + (y % 2), y, 26 - (y % 2), y, "white")
            # Twin mana sun/orb in the sky
            c.ellipse(20, 4, 28, 12, accent_col, left_col[1])
            c.dot(24, 8, "white")
            c.bevel_frame(accent_col, "ink")
            return c

        return draw

    def emblem_card(bg_ramp, core_hi, core_mid, core_dk, kind="shield", frame_hi="border"):
        def draw():
            c = canvas_cls(48, 32)
            c.grad_v(bg_ramp, 0, 31)
            c.ellipse(10, 2, 38, 29, core_dk)
            c.ellipse(14, 5, 34, 26, core_mid)
            if kind == "wall":
                c.rect(10, 8, 37, 31, core_mid, "ink")
                for bx in range(10, 36, 7):
                    c.rect(bx, 5, bx + 4, 9, core_hi, "ink")
                for y in range(12, 31, 6):
                    c.line(11, y, 36, y, core_dk)
                    for x in range(14 + (y % 12), 36, 8):
                        c.line(x, y, x, y + 5, core_dk)
            elif kind == "sword":
                c.line(12, 26, 36, 5, "steel_br", 4)
                c.line(13, 25, 36, 5, "white", 1)
                c.line(16, 17, 25, 25, core_hi, 3)
                c.ellipse(20, 10, 28, 18, core_hi, core_dk)
                c.dot(24, 14, "white")
            elif kind == "wrath":
                for x in range(8, 41, 6):
                    c.line(x, 0, 24, 28, core_hi, 2)
                c.ellipse(16, 8, 32, 24, "white", core_hi)
                c.rect(0, 26, 47, 31, core_dk)
            elif kind == "eye":
                c.poly([(8, 16), (24, 6), (40, 16), (24, 26)], core_hi, "ink")
                c.ellipse(18, 10, 30, 22, core_mid, core_dk)
                c.ellipse(21, 13, 27, 19, "white", "ink")
                c.dot(24, 16, "ink")
            elif kind == "scroll":
                c.rect(13, 6, 35, 26, "cream", "ink")
                c.rect(11, 5, 37, 8, core_hi, "ink")
                c.rect(11, 24, 37, 27, core_hi, "ink")
                for y in range(11, 23, 3):
                    c.line(16, y, 31, y, core_dk)
            elif kind == "skull":
                c.ellipse(15, 6, 33, 22, "bone_hi", "ink")
                c.rect(18, 19, 30, 26, "bone", "ink")
                c.rect(18, 12, 22, 16, core_dk)
                c.rect(26, 12, 30, 16, core_dk)
                c.dot(20, 14, core_hi)
                c.dot(28, 14, core_hi)
                for tx in (20, 23, 26, 29):
                    c.line(tx, 21, tx, 25, "ink")
            elif kind == "burst":
                c.poly(
                    [(24, 3), (29, 12), (41, 10), (32, 18), (39, 27), (26, 22), (18, 29), (19, 19), (8, 15), (19, 12)],
                    core_hi,
                    "ink",
                )
                c.ellipse(19, 11, 29, 21, "white", core_mid)
            elif kind == "relic":
                c.poly([(24, 4), (35, 16), (24, 27), (13, 16)], core_hi, "ink")
                c.poly([(24, 8), (31, 16), (24, 23), (17, 16)], "white", core_mid)
                c.line(11, 28, 37, 28, "gold", 2)
            elif kind == "banner":
                c.line(16, 4, 16, 30, "gold_hi", 2)
                c.poly([(17, 5), (38, 9), (33, 16), (38, 22), (17, 21)], core_mid, "ink")
                c.poly([(22, 10), (30, 13), (22, 17)], core_hi)
            elif kind == "creature":
                c.poly([(10, 28), (15, 14), (24, 6), (33, 14), (38, 28)], core_mid, "ink")
                c.ellipse(18, 8, 30, 18, core_hi, "ink")
                c.dot(21, 12, "white")
                c.dot(27, 12, "white")
                c.line(12, 20, 6, 12, core_hi, 2)
                c.line(36, 20, 42, 12, core_hi, 2)
                c.rect(18, 22, 30, 29, core_dk, "ink")
            elif kind == "gear":
                c.ellipse(13, 6, 35, 27, core_hi, "ink")
                c.ellipse(18, 11, 30, 22, core_mid, core_dk)
                c.ellipse(21, 14, 27, 19, bg_ramp[0], "ink")
                for dx, dy in [(0, -11), (0, 11), (-11, 0), (11, 0), (-8, -8), (8, -8), (-8, 8), (8, 8)]:
                    c.rect(22 + dx, 14 + dy, 26 + dx, 18 + dy, core_hi, "ink")
            elif kind == "lantern":
                c.line(24, 2, 24, 8, "gold_hi", 2)
                c.rect(17, 8, 31, 25, core_mid, "ink")
                c.rect(20, 11, 28, 22, core_hi)
                c.ellipse(22, 13, 26, 19, "white")
                c.rect(15, 25, 33, 28, "gold_lo", "ink")
            elif kind == "leaf":
                c.poly([(11, 25), (16, 10), (35, 6), (34, 21), (21, 27)], core_mid, "ink")
                c.line(12, 25, 33, 8, core_hi, 2)
                c.line(20, 18, 18, 12, core_hi)
                c.line(25, 15, 31, 17, core_hi)
            c.bevel_frame(frame_hi, "ink")
            return c

        return draw

    return [
        # 8 Dual Lands
        ("demo_sky_citadel", dual_scene(["u_dk", "u_mid", "w_hi"], ("w_lo", "w_hi"), ("u_lo", "u_hi"), "white", 18, 1)),
        ("demo_dawn_cloister", dual_scene(["b_dk", "w_lo", "w_hi"], ("w_lo", "w_br"), ("b_dk", "b_mid"), "gold_hi", 18, 2)),
        ("demo_sunforge_ridge", dual_scene(["r_dk", "r_mid", "gold"], ("w_lo", "w_hi"), ("r_lo", "r_hi"), "gold_hi", 19, 3)),
        ("demo_tide_crypt", dual_scene(["b_void", "u_dk", "u_lo"], ("u_dk", "u_mid"), ("b_dk", "b_hi"), "teal_hi", 18, 4)),
        ("demo_mist_canopy", dual_scene(["u_dk", "teal_mid", "g_br"], ("u_lo", "u_hi"), ("g_lo", "g_hi"), "u_br", 18, 5)),
        ("demo_cinder_mire", dual_scene(["b_void", "r_dk", "r_lo"], ("b_dk", "b_mid"), ("r_lo", "r_hi"), "r_br", 19, 6)),
        ("demo_briar_crypt", dual_scene(["b_void", "bog_dk", "g_lo"], ("b_dk", "b_mid"), ("g_dk", "g_mid"), "g_br", 19, 7)),
        ("demo_pyre_glade", dual_scene(["r_dk", "r_mid", "g_hi"], ("r_lo", "r_hi"), ("g_lo", "g_hi"), "gold", 19, 8)),
        # 2 Tokens
        ("demo_token_automaton", emblem_card(["bg", "st_dk", "wd_dk"], "gold_hi", "st_mid", "st_dk", "gear", "gold")),
        ("demo_token_wisp", emblem_card(["u_void", "u_dk", "u_lo"], "white", "u_hi", "u_mid", "lantern", "u_br")),
        # White (6)
        ("demo_bastion_wall", emblem_card(["u_dk", "w_lo", "w_mid"], "w_br", "w_mid", "w_dk", "wall", "w_br")),
        ("demo_shield_captain", emblem_card(["w_dk", "w_lo", "w_mid"], "gold_hi", "w_hi", "w_dk", "creature", "gold")),
        ("demo_dawn_wrath", emblem_card(["w_lo", "w_hi", "gold_hi"], "white", "gold_hi", "w_mid", "wrath", "gold_hi")),
        ("demo_radiant_anthem", emblem_card(["w_dk", "w_mid", "gold"], "white", "gold", "w_lo", "banner", "gold_hi")),
        ("demo_valiant_paladin", emblem_card(["bg", "w_lo", "w_hi"], "white", "gold_hi", "w_dk", "sword", "gold_hi")),
        ("demo_sun_priest", emblem_card(["w_dk", "w_lo", "panel"], "white", "w_br", "w_mid", "relic", "w_br")),
        # Blue (6)
        ("demo_blink_sprite", emblem_card(["u_void", "u_dk", "u_mid"], "white", "u_br", "u_lo", "creature", "u_br")),
        ("demo_gale_return", emblem_card(["u_dk", "u_mid", "teal_hi"], "white", "u_hi", "u_lo", "burst", "u_br")),
        ("demo_aether_opt", emblem_card(["u_void", "u_dk", "b_dk"], "u_br", "u_hi", "u_lo", "eye", "u_br")),
        ("demo_chronicle_mill", emblem_card(["u_void", "panel", "u_dk"], "u_br", "u_mid", "u_void", "scroll", "u_hi")),
        ("demo_frost_sentinel", emblem_card(["u_void", "u_lo", "u_hi"], "white", "u_br", "u_dk", "wall", "u_br")),
        ("demo_spire_archon", emblem_card(["u_void", "u_mid", "steel_hi"], "white", "u_br", "u_dk", "creature", "steel_br")),
        # Black (6)
        ("demo_alley_stalker", emblem_card(["b_void", "b_dk", "bg"], "b_br", "b_mid", "b_void", "creature", "b_hi")),
        ("demo_mind_fray", emblem_card(["b_void", "b_dk", "b_lo"], "b_br", "b_hi", "b_void", "eye", "b_hi")),
        ("demo_grave_revival", emblem_card(["b_void", "bog_dk", "b_dk"], "g_lime", "b_hi", "b_dk", "skull", "b_br")),
        ("demo_dusk_reclaim", emblem_card(["b_void", "b_dk", "panel"], "bone_hi", "b_mid", "b_void", "relic", "b_hi")),
        ("demo_crypt_baron", emblem_card(["b_void", "b_lo", "r_dk"], "gold_hi", "b_hi", "b_void", "skull", "gold")),
        ("demo_ash_harvester", emblem_card(["b_void", "r_dk", "b_dk"], "r_br", "b_mid", "r_dk", "lantern", "b_hi")),
        # Red (6)
        ("demo_spark_archer", emblem_card(["r_dk", "r_lo", "bg"], "r_core", "r_hi", "r_dk", "creature", "r_br")),
        ("demo_cinder_wave", emblem_card(["r_dk", "r_mid", "r_hi"], "r_core", "r_br", "r_lo", "wrath", "r_br")),
        ("demo_brutal_ogre", emblem_card(["r_dk", "wd_dk", "r_lo"], "r_br", "r_mid", "r_dk", "creature", "r_hi")),
        ("demo_forge_vanguard", emblem_card(["r_dk", "r_lo", "gold_dk"], "gold_hi", "r_hi", "r_dk", "sword", "gold_hi")),
        ("demo_pyre_charm", emblem_card(["r_dk", "r_mid", "gold"], "white", "r_br", "r_lo", "burst", "gold_hi")),
        ("demo_slag_crush", emblem_card(["r_dk", "st_dk", "r_lo"], "r_core", "r_hi", "st_dk", "gear", "r_br")),
        # Green (6)
        ("demo_petal_mystic", emblem_card(["g_dk", "g_lo", "g_mid"], "g_lime", "g_hi", "g_dk", "leaf", "g_br")),
        ("demo_briar_warden", emblem_card(["g_dk", "bog_dk", "g_lo"], "g_br", "g_mid", "g_dk", "creature", "g_hi")),
        ("demo_root_crush", emblem_card(["g_dk", "wd_dk", "g_lo"], "g_lime", "g_mid", "wd_dk", "burst", "g_br")),
        ("demo_canopy_alpha", emblem_card(["g_dk", "g_lo", "g_hi"], "gold_hi", "g_hi", "g_dk", "creature", "g_lime")),
        ("demo_moss_colossus", emblem_card(["g_dk", "bog_mid", "g_mid"], "g_lime", "g_hi", "st_dk", "wall", "g_br")),
        ("demo_bloom_regrowth", emblem_card(["g_dk", "g_mid", "g_br"], "white", "g_lime", "g_lo", "relic", "g_lime")),
        # Colorless Artifacts (6)
        ("demo_prism_relic", emblem_card(["bg", "panel", "st_dk"], "white", "u_br", "gold_lo", "relic", "gold_hi")),
        ("demo_clockwork_smith", emblem_card(["bg", "wd_dk", "st_lo"], "gold_hi", "gold_lo", "st_dk", "gear", "gold")),
        ("demo_aegis_plate", emblem_card(["bg", "st_dk", "panel_hi"], "white", "steel_br", "st_dk", "wall", "gold_hi")),
        ("demo_wisp_lantern", emblem_card(["bg", "u_void", "panel"], "white", "gold_hi", "u_mid", "lantern", "gold_hi")),
        ("demo_iron_golem", emblem_card(["bg", "st_dk", "st_lo"], "steel_br", "st_mid", "st_dk", "creature", "steel_hi")),
        ("demo_banner_core", emblem_card(["bg", "r_dk", "panel"], "gold_hi", "r_mid", "gold_dk", "banner", "gold_hi")),
    ]
