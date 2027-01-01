"""Milestone 11A / v4.0 showcase card art builders for ManaClub's demo pack."""

from __future__ import annotations

from typing import Callable

from .canvas import PixelCanvas


def make_v45_card_art(
    canvas_cls: type[PixelCanvas] = PixelCanvas,
) -> list[tuple[str, Callable[[], PixelCanvas]]]:
    def scene_moss_hydra():
        c = canvas_cls(48, 32)
        c.grad_v(["g_dk", "bog_dk", "g_lo", "g_mid"], 0, 25)
        c.rect(0, 25, 47, 31, "bog_dk")
        # Thick mossy hydra body in center-bottom
        c.ellipse(14, 16, 34, 29, "g_lo", "ink")
        c.ellipse(17, 18, 31, 27, "g_mid")
        # Three sinuous necks rising with glowing amber eyes
        c.line(19, 19, 10, 9, "g_mid", 4)
        c.line(24, 18, 24, 6, "g_hi", 4)
        c.line(29, 19, 38, 10, "g_mid", 4)
        for hx, hy in ((9, 8), (24, 5), (39, 9)):
            c.ellipse(hx - 4, hy - 3, hx + 4, hy + 3, "g_hi", "ink")
            c.dot(hx - 1, hy - 1, "gold_hi")
            c.dot(hx + 2, hy, "g_lime")
        c.dot(14, 23, "g_lime")
        c.dot(32, 22, "g_br")
        c.bevel_frame("g_lime", "g_dk")
        return c

    def scene_canopy_haze():
        c = canvas_cls(48, 32)
        c.grad_v(["g_dk", "teal_dk", "bog_hi", "g_br"], 0, 32)
        # Layered forest silhouettes veiled by glowing mist bands
        for tx in (6, 16, 32, 42):
            c.rect(tx - 1, 8, tx + 1, 29, "g_dk")
            c.poly([(tx - 6, 16), (tx, 4), (tx + 6, 16)], "g_lo")
        c.rect(0, 14, 47, 18, "g_br")
        c.rect(0, 20, 47, 24, "cream_lo")
        c.rect(0, 26, 47, 31, "teal_hi")
        for sx, sy in ((11, 15), (24, 14), (37, 16), (18, 22), (30, 21)):
            c.line(sx - 4, sy, sx + 4, sy, "white")
        c.bevel_frame("g_br", "teal_dk")
        return c

    def scene_aegis_sentinel():
        c = canvas_cls(48, 32)
        c.grad_v(["w_dk", "w_lo", "w_mid", "gold_hi"], 0, 26)
        c.rect(0, 26, 47, 31, "st_lo")
        # Radiant shield halo behind knight
        c.glow_ring(24, 14, 11, "gold_hi", 1)
        c.poly([(17, 27), (19, 12), (29, 12), (31, 27)], "steel_br", "ink")
        c.ellipse(20, 5, 28, 12, "white", "ink")
        c.line(22, 8, 26, 8, "w_dk")
        # Broad kite shield with red-ward gold sigil
        c.poly([(9, 11), (19, 11), (19, 20), (14, 26), (9, 20)], "w_br", "gold_dk")
        c.line(14, 13, 14, 23, "gold_hi", 2)
        c.line(11, 16, 17, 16, "gold_hi", 2)
        c.line(31, 24, 37, 7, "steel_br", 2)
        c.dot(37, 7, "white")
        c.bevel_frame("gold_hi", "w_dk")
        return c

    def scene_sunward_buckler():
        c = canvas_cls(48, 32)
        c.grad_v(["u_mid", "w_mid", "w_hi", "w_br"], 0, 32)
        c.glow_ring(24, 16, 13, "gold_hi", 1)
        c.glow_ring(24, 16, 10, "white", 2)
        # Round embossed brass buckler catching sunlight
        c.ellipse(13, 5, 35, 27, "gold", "ink")
        c.ellipse(16, 8, 32, 24, "w_br", "gold_dk")
        c.ellipse(20, 12, 28, 20, "gold_hi", "gold_lo")
        c.dot(24, 15, "white")
        c.line(24, 2, 24, 7, "white")
        c.line(6, 16, 11, 16, "white")
        c.line(37, 16, 42, 16, "white")
        c.bevel_frame("w_br", "w_lo")
        return c

    def scene_blight_mark():
        c = canvas_cls(48, 32)
        c.grad_v(["b_void", "b_dk", "b_lo", "bog_dk"], 0, 32)
        # Fractured dark sigil oozing sickly plum-green blight
        c.glow_ring(24, 16, 11, "b_br", 2)
        c.poly([(24, 4), (35, 16), (24, 28), (13, 16)], "b_mid", "ink")
        c.poly([(24, 8), (30, 16), (24, 24), (18, 16)], "b_void", "b_hi")
        c.line(15, 7, 33, 25, "g_lime", 2)
        c.line(33, 7, 15, 25, "b_br", 2)
        c.dot(24, 16, "g_lime")
        c.dot(24, 27, "g_hi")
        c.bevel_frame("b_hi", "b_void")
        return c

    def scene_frost_lock():
        c = canvas_cls(48, 32)
        c.grad_v(["u_void", "u_dk", "u_mid", "u_br"], 0, 32)
        # Crossing geometric ice shackles locking a glowing core
        c.rect(14, 7, 34, 25, "u_hi", "white")
        c.rect(18, 11, 30, 21, "u_dk", "u_br")
        c.line(6, 6, 42, 26, "u_br", 2)
        c.line(42, 6, 6, 26, "u_br", 2)
        c.poly([(24, 4), (29, 16), (24, 28), (19, 16)], "white", "u_lo")
        c.dot(24, 16, "teal_hi")
        c.stars(411, 8, 28, "white", "u_br")
        c.bevel_frame("u_br", "u_void")
        return c

    def scene_prism_coil():
        c = canvas_cls(48, 32)
        c.grad_v(["panel", "st_dk", "u_void", "u_dk"], 0, 26)
        c.rect(0, 26, 47, 31, "st_dk")
        # Brass pedestal & stacked copper/steel coil rings
        c.rect(15, 23, 33, 27, "gold_dk", "ink")
        c.rect(19, 9, 29, 23, "steel_dk", "ink")
        for ry in (11, 15, 19):
            c.rect(17, ry, 31, ry + 2, "gold_hi", "ink")
        # Luminous charged orb floating above coil
        c.glow_ring(24, 7, 6, "u_br", 1)
        c.ellipse(20, 3, 28, 11, "u_hi", "white")
        c.dot(23, 5, "white")
        c.line(10, 12, 18, 8, "u_br")
        c.line(38, 12, 30, 8, "r_core")
        c.bevel_frame("steel_br", "st_dk")
        return c

    def scene_sky_sigil():
        c = canvas_cls(48, 32)
        c.grad_v(["u_dk", "u_mid", "u_hi", "cream"], 0, 32)
        # Radiant winged crest soaring upward between cloud arcs
        c.ellipse(0, 24, 18, 32, "w_br")
        c.ellipse(30, 23, 48, 32, "w_br")
        c.poly([(22, 17), (5, 7), (10, 18), (20, 22)], "white", "u_lo")
        c.poly([(26, 17), (43, 7), (38, 18), (28, 22)], "white", "u_lo")
        c.poly([(24, 4), (29, 14), (24, 24), (19, 14)], "gold_hi", "u_void")
        c.dot(24, 13, "white")
        c.bevel_frame("u_br", "u_mid")
        return c

    def scene_ember_herald():
        c = canvas_cls(48, 32)
        c.grad_v(["r_dk", "r_lo", "r_mid", "sky_peach"], 0, 26)
        c.rect(0, 26, 47, 31, "st_dk")
        # Flame ring aura cast outward
        c.glow_ring(24, 14, 12, "r_br", 2)
        c.poly([(16, 27), (19, 12), (29, 12), (32, 27)], "r_mid", "ink")
        c.ellipse(20, 5, 28, 12, "r_core", "ink")
        c.dot(22, 8, "r_mid")
        c.dot(26, 8, "r_mid")
        # Raised brazier staff sparking upward
        c.line(35, 26, 35, 7, "gold_hi", 2)
        c.ellipse(31, 3, 39, 10, "r_core", "r_hi")
        c.dot(11, 9, "r_core")
        c.dot(8, 18, "r_br")
        c.bevel_frame("r_core", "r_dk")
        return c

    def scene_grove_keeper():
        c = canvas_cls(48, 32)
        c.grad_v(["g_dk", "g_lo", "g_mid", "g_lime"], 0, 26)
        c.rect(0, 26, 47, 31, "wd_lo")
        # Friendly druid with glowing seed lantern and oak staff
        c.poly([(16, 27), (19, 13), (29, 13), (32, 27)], "g_lo", "ink")
        c.ellipse(20, 6, 28, 13, "sk2_hi", "ink")
        c.poly([(18, 8), (24, 2), (30, 8)], "g_hi", "g_dk")
        c.line(13, 27, 13, 7, "wd_hi", 2)
        c.ellipse(9, 4, 17, 11, "g_lime", "g_dk")
        c.ellipse(32, 14, 39, 21, "gold_hi", "g_dk")
        c.dot(35, 17, "white")
        c.bevel_frame("g_lime", "g_dk")
        return c

    def scene_warded_mantle():
        c = canvas_cls(48, 32)
        c.grad_v(["panel", "st_dk", "b_dk", "steel_dk"], 0, 32)
        # Heavy silver-trimmed cloak draped over a rune clasp
        c.poly([(11, 27), (17, 9), (24, 6), (31, 9), (37, 27), (29, 23), (24, 28), (19, 23)], "steel_hi", "ink")
        c.poly([(16, 24), (20, 11), (28, 11), (32, 24)], "panel_hi", "steel_br")
        c.ellipse(21, 9, 27, 15, "gold_hi", "gold_dk")
        c.dot(24, 12, "white")
        c.glow_ring(24, 17, 10, "w_br", 2)
        c.bevel_frame("steel_br", "st_dk")
        return c

    def scene_ember_warden():
        c = canvas_cls(48, 32)
        c.grad_v(["r_dk", "r_lo", "gold_dk", "r_hi"], 0, 26)
        c.rect(0, 26, 47, 31, "st_dk")
        # Glowing shield barrier around an armored ember knight
        c.glow_ring(24, 15, 12, "r_core", 1)
        c.poly([(16, 27), (18, 12), (30, 12), (32, 27)], "r_hi", "ink")
        c.rect(19, 14, 29, 21, "gold_hi", "r_dk")
        c.ellipse(20, 5, 28, 12, "st_hi", "ink")
        c.line(22, 8, 26, 8, "r_core")
        c.line(35, 24, 41, 8, "r_core", 2)
        c.line(12, 13, 12, 24, "white", 2)
        c.bevel_frame("r_br", "r_dk")
        return c

    return [
        ("demo_moss_hydra", scene_moss_hydra),
        ("demo_canopy_haze", scene_canopy_haze),
        ("demo_aegis_sentinel", scene_aegis_sentinel),
        ("demo_sunward_buckler", scene_sunward_buckler),
        ("demo_blight_mark", scene_blight_mark),
        ("demo_frost_lock", scene_frost_lock),
        ("demo_prism_coil", scene_prism_coil),
        ("demo_sky_sigil", scene_sky_sigil),
        ("demo_ember_herald", scene_ember_herald),
        ("demo_grove_keeper", scene_grove_keeper),
        ("demo_warded_mantle", scene_warded_mantle),
        ("demo_ember_warden", scene_ember_warden),
    ]
