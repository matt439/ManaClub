"""Milestone 5 (v2.0) pixel-art & chiptune expansion helpers for ManaClub's original demo pack.

Imported by tools/generate_demo_assets.py so running that single script produces
the complete 100-card, 16-portrait, 6-badge, overworld sprite, and 3-BGM demo pack.
"""

from __future__ import annotations

import random
from typing import Callable


def make_v2_card_art(PixelCanvas) -> list[tuple[str, Callable]]:
    def dual_scene(sky_ramp, left_col, right_col, accent_col, horizon=19, variant=0):
        def draw():
            c = PixelCanvas(48, 32)
            c.grad_v(sky_ramp, 0, horizon)
            c.stars(100 + variant * 17, 10, horizon - 4, "cream", accent_col)
            # Left landform
            c.poly([(0, horizon), (14, horizon - 6 - (variant % 3)), (26, horizon), (26, 31), (0, 31)], left_col[0])
            c.poly([(0, horizon + 1), (13, horizon - 3), (23, horizon + 2), (23, 31), (0, 31)], left_col[1])
            # Right landform
            c.poly([(21, horizon), (35, horizon - 7 + (variant % 2)), (47, horizon - 1), (47, 31), (21, 31)], right_col[0])
            c.poly([(24, horizon + 2), (35, horizon - 3), (47, horizon + 3), (47, 31), (24, 31)], right_col[1])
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
            c = PixelCanvas(48, 32)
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
                c.poly([(24, 3), (29, 12), (41, 10), (32, 18), (39, 27), (26, 22), (18, 29), (19, 19), (8, 15), (19, 12)], core_hi, "ink")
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
                # Stylized winged/armored retro silhouette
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
        ("demo_token_automaton", emblem_card(["bg", "st_dk", "wd_dk"], "gold_hi", "steel_mid" if False else "st_mid", "st_dk", "gear", "gold")),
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


def make_v2_portraits(PixelCanvas) -> list[tuple[str, Callable]]:
    def portrait(bg_top, bg_bot, coat, hair, skin, trim, accent, helm=False):
        def draw():
            c = PixelCanvas(32, 32)
            c.grad_v([bg_top, bg_bot], 0, 31)
            c.rect(5, 22, 27, 31, coat, "ink")
            c.line(12, 22, 16, 29, trim, 2)
            c.line(20, 22, 16, 29, trim, 2)
            c.ellipse(9, 7, 23, 22, skin, "ink")
            if helm:
                c.poly([(7, 13), (9, 4), (23, 4), (25, 13), (20, 9), (12, 9)], trim, "ink")
                c.dot(16, 6, accent)
            else:
                c.poly([(8, 12), (10, 5), (22, 5), (24, 12), (21, 9), (11, 9)], hair, "ink")
                c.line(8, 11, 8, 18, hair, 2)
                c.line(24, 11, 24, 18, hair, 2)
            c.dot(13, 14, "ink")
            c.dot(19, 14, "ink")
            c.dot(13, 13, accent)
            c.dot(19, 13, accent)
            c.line(14, 18, 18, 18, "ink")
            c.rect(4, 23, 8, 28, accent, "ink")
            c.rect(24, 23, 28, 28, accent, "ink")
            c.bevel_frame(accent, "ink")
            return c
        return draw

    return [
        ("npc_corin", portrait("u_void", "b_dk", "u_lo", "steel_hi", "cream_lo", "steel_br", "u_br", False)),
        ("npc_nyx", portrait("b_void", "b_lo", "b_dk", "b_br", "bone", "b_hi", "r_br", False)),
        ("npc_malrik", portrait("b_void", "ink", "b_lo", "st_hi", "bone", "gold", "b_br", True)),
        ("npc_hela", portrait("w_dk", "panel", "w_mid", "gold_hi", "cream_lo", "steel_br", "gold_hi", True)),
        ("npc_bram", portrait("r_dk", "wd_dk", "st_lo", "r_hi", "cream_lo", "gold_lo", "gold_hi", False)),
        ("npc_solara", portrait("r_lo", "gold_dk", "r_mid", "gold_hi", "cream", "gold_hi", "white", True)),
    ]


def make_v2_badges(PixelCanvas) -> list[tuple[str, Callable]]:
    def badge_vault():
        c = PixelCanvas(24, 24, "none")
        c.poly([(11, 2), (20, 7), (19, 17), (11, 22), (4, 17), (3, 7)], "b_hi", "ink")
        c.poly([(11, 4), (18, 8), (17, 16), (11, 20), (6, 16), (5, 8)], "b_dk", "b_br")
        c.ellipse(8, 8, 15, 16, "u_br", "ink")
        c.rect(10, 11, 13, 14, "b_void")
        c.dot(11, 9, "white")
        return c

    def badge_bastion():
        c = PixelCanvas(24, 24, "none")
        c.poly([(3, 3), (20, 3), (21, 13), (12, 22), (2, 13)], "gold_hi", "ink")
        c.poly([(5, 5), (18, 5), (19, 12), (12, 19), (4, 12)], "r_mid", "gold_dk")
        c.rect(8, 9, 15, 15, "gold_hi", "ink")
        c.line(12, 6, 12, 17, "white", 2)
        c.line(7, 12, 16, 12, "white", 2)
        return c

    return [("badge_vault", badge_vault), ("badge_bastion", badge_bastion)]


def make_overworld_sprites(PixelCanvas) -> list[tuple[str, Callable]]:
    def char_sprite(body, accent, hair, skin, direction="down", step=0):
        def draw():
            c = PixelCanvas(16, 16, "none")
            # Drop shadow
            c.ellipse(3, 13, 12, 15, "ink")
            leg_off = 1 if step == 1 else 0
            # Feet
            c.rect(4, 12 - leg_off, 6, 14 - leg_off, "wd_dk", "ink")
            c.rect(9, 12 + leg_off, 11, 14 + leg_off, "wd_dk", "ink")
            # Torso / coat
            c.rect(3, 7, 12, 12, body, "ink")
            c.line(7, 8, 8, 12, accent)
            # Head
            c.rect(4, 2, 11, 7, hair if direction == "up" else skin, "ink")
            c.rect(4, 1, 11, 3, hair, "ink")
            if direction == "down":
                c.dot(6, 5, "ink")
                c.dot(9, 5, "ink")
                c.dot(6, 4, accent)
            elif direction == "left":
                c.dot(5, 5, "ink")
            elif direction == "right":
                c.dot(10, 5, "ink")
            return c
        return draw

    def station_sprite(base, top, glow):
        def draw():
            c = PixelCanvas(16, 16, "none")
            c.rect(1, 5, 14, 14, base, "ink")
            c.rect(2, 2, 13, 7, top, "ink")
            c.rect(4, 4, 11, 8, glow)
            c.dot(5, 5, "white")
            return c
        return draw

    items: list[tuple[str, Callable]] = []
    archetypes = [
        ("player", "u_mid", "gold_hi", "r_mid", "cream_lo"),
        ("npc_member", "g_mid", "g_lime", "wd_dk", "cream_lo"),
        ("npc_leader", "r_mid", "gold_hi", "steel_br", "cream"),
        ("npc_champion", "b_mid", "gold_hi", "white", "cream"),
    ]
    for name, body, accent, hair, skin in archetypes:
        for d in ("down", "up", "left", "right"):
            for step in (0, 1):
                items.append((f"{name}_{d}_{step}", char_sprite(body, accent, hair, skin, d, step)))

    items.extend([
        ("station_shop", station_sprite("wd_dk", "r_mid", "gold")),
        ("station_deck", station_sprite("st_dk", "u_lo", "u_br")),
        ("station_tournament", station_sprite("gold_dk", "gold", "white")),
        ("station_trophy", station_sprite("st_lo", "gold_hi", "gold")),
        ("station_directory", station_sprite("wd_dk", "g_mid", "g_lime")),
    ])
    return items


def synthesize_boss_bgm(add_tone_wrapped, add_drum_wrapped, midi_freq, smooth_lowpass, sample_rate: int) -> list[float]:
    bpm = 148.0
    beat = 60.0 / bpm
    bar = beat * 4.0
    bars = 16
    total = int(round(bar * bars * sample_rate))
    buf = [0.0] * total
    rng = random.Random(909)
    prog = [
        (45, [57, 60, 64]), (41, [53, 57, 60]), (43, [55, 59, 62]), (40, [52, 56, 59]),
        (45, [57, 60, 64]), (41, [53, 57, 60]), (38, [50, 53, 57]), (40, [52, 56, 59]),
        (48, [60, 64, 67]), (46, [58, 62, 65]), (45, [57, 60, 64]), (43, [55, 59, 62]),
        (41, [53, 57, 60]), (38, [50, 53, 57]), (40, [52, 55, 59]), (40, [52, 56, 59]),
    ]
    for b, (root, triad) in enumerate(prog):
        t0 = b * bar
        for e in range(8):
            note = root - 12 if e % 2 == 0 else root
            add_tone_wrapped(buf, t0 + e * (beat * 0.5), beat * 0.4, midi_freq(note), 0.25 if e % 2 == 0 else 0.17, "triangle", 0.003, 0.02)
        for s in range(8):
            mn = triad[s % 3] + (12 if s >= 4 else 0)
            add_tone_wrapped(buf, t0 + s * (beat * 0.5), beat * 0.35, midi_freq(mn), 0.09, "square", 0.003, 0.025, duty=0.125)
        add_drum_wrapped(buf, t0 + 0.0 * beat, "kick", 0.36, rng)
        add_drum_wrapped(buf, t0 + 0.5 * beat, "kick", 0.20, rng)
        add_drum_wrapped(buf, t0 + 1.0 * beat, "snare", 0.26, rng)
        add_drum_wrapped(buf, t0 + 2.0 * beat, "kick", 0.34, rng)
        add_drum_wrapped(buf, t0 + 3.0 * beat, "snare", 0.28, rng)
        for h in range(8):
            add_drum_wrapped(buf, t0 + h * (beat * 0.5), "hihat", 0.10 if h % 2 == 0 else 0.06, rng)
    melody = [
        (0, 0.5, 69), (0.5, 0.5, 72), (1, 0.5, 76), (1.5, 0.5, 79), (2, 1, 81), (3, 1, 79),
        (0, 1, 77), (1, 1, 74), (2, 1, 72), (3, 1, 74),
        (0, 0.5, 79), (0.5, 0.5, 76), (1, 1, 79), (2, 1, 83), (3, 1, 81),
        (0, 2, 76), (2, 1, 75), (3, 1, 76),
    ]
    for b in range(bars):
        t0 = b * bar
        phrase = melody[b % 4] if False else None
        if b % 4 == 0:
            notes = [(0, 0.5, 69), (0.5, 0.5, 72), (1, 0.5, 76), (1.5, 0.5, 79), (2, 1, 81), (3, 1, 79)]
        elif b % 4 == 1:
            notes = [(0, 1, 77), (1, 0.5, 74), (1.5, 0.5, 76), (2, 1, 77), (3, 1, 74)]
        elif b % 4 == 2:
            notes = [(0, 0.5, 79), (0.5, 0.5, 76), (1, 1, 79), (2, 1, 83), (3, 1, 81)]
        else:
            notes = [(0, 1.5, 76), (1.5, 0.5, 74), (2, 1, 71), (3, 1, 76)]
        del phrase
        for sb, lb, mn in notes:
            add_tone_wrapped(buf, t0 + sb * beat, lb * beat * 0.85, midi_freq(mn + (12 if b >= 8 else 0)), 0.14, "square", 0.005, 0.035, duty=0.5)
    return smooth_lowpass(buf, 0.45)
