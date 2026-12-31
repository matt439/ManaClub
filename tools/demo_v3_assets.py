"""Milestone 7 (v3.0) pixel-art expansion helpers for ManaClub's original demo pack.

Imported by tools/generate_demo_assets.py to append 20 original v3.0 card art
frames (48x32) and 2 new Hub station sprites (16x16: station_bounties,
station_skirmish) strictly within the Retro Dusk <=256-color palette.
"""

from __future__ import annotations

from typing import Callable


def make_v3_card_art(PixelCanvas) -> list[tuple[str, Callable]]:
    # ---------------- WHITE (4) ----------------
    def scene_dawn_decree():
        c = PixelCanvas(48, 32)
        c.grad_v(["u_dk", "w_lo", "gold_lo", "w_hi"], 0, 32)
        # Three fanned modal tablet beams symbolizing Choose One
        c.poly([(24, 24), (2, 4), (13, 2), (21, 20)], "w_br", "gold_dk")
        c.poly([(24, 24), (18, 2), (30, 2), (27, 20)], "white", "gold_dk")
        c.poly([(24, 24), (35, 2), (46, 4), (27, 20)], "u_br", "u_lo")
        # Wax seal / cycling halo at base
        c.ellipse(18, 17, 30, 29, "gold_hi", "gold_dk")
        c.ellipse(21, 20, 27, 26, "cream", "w_lo")
        c.dot(24, 23, "gold")
        c.bevel_frame("gold_hi", "w_dk")
        return c

    def scene_sunlit_recall():
        c = PixelCanvas(48, 32)
        c.grad_v(["sky_plum", "sky_peach", "w_hi", "w_br"], 0, 26)
        c.rect(0, 26, 47, 31, "w_lo")
        # Radiant rising spirit silhouettes (echo / flashback)
        c.ellipse(11, 4, 37, 28, "gold_hi")
        c.ellipse(15, 8, 33, 24, "white")
        for cx in (15, 24, 33):
            c.poly([(cx - 3, 26), (cx - 2, 16), (cx + 2, 16), (cx + 3, 26)], "cream", "gold_dk")
            c.ellipse(cx - 2, 12, cx + 2, 16, "w_br", "gold_dk")
            c.line(cx + 3, 10, cx + 3, 22, "gold_hi")
        # Echo rings around bottom
        c.glow_ring(24, 26, 9, "white", 2)
        c.bevel_frame("w_br", "w_dk")
        return c

    def scene_chronicle_of_dawn():
        c = PixelCanvas(48, 32)
        c.grad_v(["w_dk", "w_lo", "panel", "w_mid"], 0, 32)
        # Tall parchment scroll banner divided into 3 saga panels
        c.rect(10, 2, 38, 29, "cream", "gold_dk")
        c.rect(8, 2, 40, 5, "gold_hi", "ink")
        c.rect(8, 26, 40, 29, "gold_hi", "ink")
        # Chapter I / II / III horizontal dividers
        c.line(12, 12, 36, 12, "gold_lo")
        c.line(12, 19, 36, 19, "gold_lo")
        # Chapter I sword/muster motif
        c.line(17, 7, 17, 10, "steel_dk")
        c.line(24, 7, 24, 10, "gold_dk")
        c.line(31, 7, 31, 10, "steel_dk")
        # Chapter II sunlit heart/mend
        c.ellipse(21, 13, 27, 18, "gold_hi", "gold_dk")
        c.dot(24, 15, "white")
        # Chapter III rising sunburst crest
        c.line(16, 23, 32, 23, "gold")
        c.poly([(24, 20), (28, 25), (20, 25)], "gold_hi", "w_dk")
        # Roman numeral pips along left margin
        for py in (7, 14, 21):
            c.rect(4, py, 6, py + 3, "gold_hi", "ink")
        c.bevel_frame("gold_hi", "w_dk")
        return c

    def scene_banner_scout():
        c = PixelCanvas(48, 32)
        c.grad_v(["u_mid", "u_hi", "sky_peach", "w_br"], 0, 24)
        c.rect(0, 24, 47, 31, "g_mid")
        # Flowing swallow-tail pennant behind riderless scout
        c.line(14, 4, 14, 28, "wd_dk", 2)
        c.poly([(14, 5), (36, 8), (30, 12), (36, 16), (14, 17)], "w_br", "gold_dk")
        c.line(17, 11, 27, 11, "gold")
        # Alert scout figure
        c.poly([(20, 28), (22, 15), (29, 15), (31, 28)], "cream", "ink")
        c.ellipse(22, 9, 29, 15, "sk2_mid", "ink")
        c.rect(22, 8, 29, 10, "gold")
        # Cycling wind swirl
        c.line(4, 21, 12, 18, "white")
        c.line(35, 22, 44, 19, "white")
        c.bevel_frame("w_hi", "w_dk")
        return c

    # ---------------- BLUE (4) ----------------
    def scene_tide_choice():
        c = PixelCanvas(48, 32)
        c.grad_v(["u_void", "u_dk", "u_mid", "teal_hi"], 0, 32)
        # Triple branching wave currents (Modal)
        c.line(24, 29, 8, 8, "u_br", 2)
        c.line(24, 29, 24, 5, "white", 2)
        c.line(24, 29, 40, 8, "teal_hi", 2)
        # Three floating rune pearls
        for px, py, col in [(8, 8, "u_br"), (24, 5, "white"), (40, 8, "gold_hi")]:
            c.ellipse(px - 3, py - 3, px + 3, py + 3, col, "u_void")
            c.dot(px - 1, py - 1, "white")
        # Ripple rings at base
        c.ellipse(12, 23, 36, 29, None, "u_br")
        c.bevel_frame("u_br", "u_void")
        return c

    def scene_echo_study():
        c = PixelCanvas(48, 32)
        c.grad_v(["u_void", "u_dk", "u_lo", "panel"], 0, 26)
        c.rect(0, 26, 47, 31, "wd_dk")
        # Spectral twin floating pages echoing above open book
        c.rect(14, 4, 34, 13, "u_hi", "u_br")
        c.line(17, 7, 31, 7, "white")
        c.line(17, 10, 28, 10, "u_br")
        # Open physical book below
        c.poly([(9, 17), (24, 20), (24, 27), (9, 24)], "cream", "u_dk")
        c.poly([(39, 17), (24, 20), (24, 27), (39, 24)], "w_br", "u_dk")
        c.line(13, 20, 21, 22, "u_mid")
        c.line(27, 22, 35, 20, "u_mid")
        for sx, sy in [(8, 9), (39, 8), (11, 14), (37, 14)]:
            c.dot(sx, sy, "u_br")
        c.bevel_frame("u_br", "u_void")
        return c

    def scene_zenith_insight():
        c = PixelCanvas(48, 32)
        c.grad_v(["bg", "u_void", "u_mid", "u_br"], 0, 32)
        c.stars(701, 16, 20, "white", "u_br")
        # Concentric X-scaling astronomical star burst
        c.glow_ring(24, 15, 13, "u_hi", 2)
        c.glow_ring(24, 15, 9, "u_br", 1)
        c.line(14, 5, 34, 25, "white", 2)
        c.line(34, 5, 14, 25, "white", 2)
        # Central sapphire star
        c.poly([(24, 6), (27, 15), (24, 24), (21, 15)], "gold_hi", "white")
        c.poly([(15, 15), (24, 12), (33, 15), (24, 18)], "gold_hi", "white")
        c.ellipse(21, 12, 27, 18, "white")
        c.bevel_frame("u_br", "u_void")
        return c

    def scene_gale_drifter():
        c = PixelCanvas(48, 32)
        c.grad_v(["u_dk", "u_mid", "u_hi", "cream"], 0, 32)
        # Fast wind streaks (cycling)
        for y, x0, x1 in [(7, 2, 18), (15, 30, 46), (24, 4, 26), (27, 28, 45)]:
            c.line(x0, y, x1, y, "white")
        # Gliding albatross / sky gull
        c.poly([(22, 15), (3, 7), (12, 14), (19, 17)], "white", "u_dk")
        c.poly([(26, 15), (45, 7), (36, 14), (29, 17)], "white", "u_dk")
        c.ellipse(19, 12, 29, 20, "steel_br", "u_dk")
        c.poly([(28, 13), (34, 14), (29, 16)], "gold_hi", "ink")
        c.dot(26, 14, "ink")
        c.bevel_frame("u_br", "u_dk")
        return c

    # ---------------- BLACK (4) ----------------
    def scene_dusk_bargain():
        c = PixelCanvas(48, 32)
        c.grad_v(["b_void", "b_dk", "r_dk", "b_lo"], 0, 32)
        # Stone altar chalice with crimson smoke & drawn card sparks
        c.poly([(13, 28), (17, 19), (31, 19), (35, 28)], "st_dk", "ink")
        c.poly([(16, 14), (32, 14), (28, 21), (20, 21)], "gold_lo", "ink")
        c.ellipse(17, 12, 31, 16, "r_mid", "r_br")
        # Rising twin wisps of knowledge
        c.line(22, 12, 15, 4, "b_br", 2)
        c.line(26, 12, 33, 4, "r_br", 2)
        c.ellipse(11, 2, 17, 8, "b_hi", "white")
        c.ellipse(31, 2, 37, 8, "b_hi", "white")
        c.bevel_frame("b_hi", "b_void")
        return c

    def scene_hollow_verdict():
        c = PixelCanvas(48, 32)
        c.grad_v(["b_void", "b_dk", "b_mid", "b_void"], 0, 32)
        # Balanced tri-pointed iron scale (Modal)
        c.line(24, 5, 24, 27, "bone", 2)
        c.line(10, 11, 38, 11, "bone_hi", 2)
        c.poly([(20, 27), (28, 27), (26, 23), (22, 23)], "st_lo", "ink")
        # Left pan (skull/destroy)
        c.line(10, 11, 7, 18, "bone")
        c.line(10, 11, 13, 18, "bone")
        c.ellipse(6, 17, 14, 21, "b_br", "ink")
        # Right pan (crimson drain orb)
        c.line(38, 11, 35, 18, "bone")
        c.line(38, 11, 41, 18, "bone")
        c.ellipse(34, 17, 42, 21, "r_hi", "r_core")
        # Center crest
        c.ellipse(21, 3, 27, 9, "b_hi", "white")
        c.bevel_frame("b_br", "b_void")
        return c

    def scene_ash_requiem():
        c = PixelCanvas(48, 32)
        c.grad_v(["b_void", "b_dk", "bog_dk", "b_void"], 0, 32)
        # Rising ash embers & glowing purple-gold lantern bell
        c.poly([(16, 17), (19, 6), (29, 6), (32, 17)], "b_mid", "b_br")
        c.line(16, 17, 32, 17, "bone_hi")
        c.ellipse(22, 16, 26, 20, "r_br")
        # Echo shockwaves (flashback)
        c.ellipse(10, 4, 38, 25, None, "b_hi")
        c.ellipse(5, 2, 43, 28, None, "b_lo")
        for sx, sy in [(9, 10), (39, 9), (14, 24), (34, 25), (24, 28), (20, 22)]:
            c.dot(sx, sy, "r_core" if sx % 2 == 0 else "b_br")
        c.bevel_frame("b_hi", "b_void")
        return c

    def scene_ledger_of_ash():
        c = PixelCanvas(48, 32)
        c.grad_v(["b_void", "b_dk", "st_dk", "b_void"], 0, 32)
        # Open iron-bound dark ledger banner (Saga I-III)
        c.rect(10, 2, 38, 29, "bone", "ink")
        c.rect(8, 2, 40, 5, "b_mid", "ink")
        c.rect(8, 26, 40, 29, "b_mid", "ink")
        c.line(12, 12, 36, 12, "b_lo")
        c.line(12, 19, 36, 19, "b_lo")
        # Ch I drain drop
        c.ellipse(21, 6, 27, 11, "r_mid", "r_br")
        # Ch II broken scale / sacrifice
        c.line(17, 15, 31, 16, "ink", 2)
        c.poly([(22, 13), (26, 13), (24, 18)], "b_mid", "ink")
        # Ch III rising ghostly hand
        c.poly([(21, 25), (23, 20), (26, 20), (27, 25)], "b_hi", "ink")
        for py in (7, 14, 21):
            c.rect(4, py, 6, py + 3, "b_br", "ink")
        c.bevel_frame("b_br", "b_void")
        return c

    # ---------------- RED (4) ----------------
    def scene_cinder_burst():
        c = PixelCanvas(48, 32)
        c.grad_v(["r_dk", "r_lo", "r_mid", "r_hi"], 0, 32)
        # Explosive radiant X-burst supernova
        for dx, dy in [(-20, -14), (20, -14), (-20, 14), (20, 14), (0, -15), (0, 15), (-22, 0), (22, 0)]:
            c.line(24, 16, 24 + dx, 16 + dy, "r_br", 2)
        c.ellipse(13, 5, 35, 27, "r_hi")
        c.ellipse(17, 9, 31, 23, "r_br")
        c.ellipse(20, 12, 28, 20, "r_core")
        c.ellipse(22, 14, 26, 18, "white")
        c.bevel_frame("r_core", "r_dk")
        return c

    def scene_wild_gamble():
        c = PixelCanvas(48, 32)
        c.grad_v(["r_dk", "b_dk", "r_lo", "r_hi"], 0, 32)
        # Burning tossed card (discard) arcing into fiery bolt
        c.poly([(6, 19), (16, 9), (24, 15), (14, 26)], "cream", "r_mid")
        c.line(10, 17, 17, 12, "r_dk")
        # Fiery sparks bursting right
        c.line(21, 16, 42, 10, "r_core", 3)
        c.line(22, 18, 40, 21, "r_br", 2)
        c.ellipse(34, 6, 44, 16, "r_br", "white")
        c.dot(39, 11, "white")
        c.bevel_frame("r_br", "r_dk")
        return c

    def scene_ember_reprise():
        c = PixelCanvas(48, 32)
        c.grad_v(["r_dk", "r_lo", "r_dk", "r_mid"], 0, 32)
        # Twin parallel rebound firebolts (Flashback)
        c.line(4, 23, 38, 7, "r_mid", 4)
        c.line(4, 23, 38, 7, "r_br", 2)
        c.line(4, 23, 38, 7, "white", 1)
        c.line(10, 27, 44, 13, "r_hi", 3)
        c.line(10, 27, 44, 13, "r_core", 1)
        for sx, sy in [(14, 8), (22, 5), (32, 24), (40, 22)]:
            c.dot(sx, sy, "r_core")
        c.bevel_frame("r_core", "r_dk")
        return c

    def scene_spark_cyclist():
        c = PixelCanvas(48, 32)
        c.grad_v(["r_dk", "r_lo", "r_mid", "gold_lo"], 0, 26)
        c.rect(0, 26, 47, 31, "r_dk")
        # Sprinting flame scout leaving circular spark trail (cycling)
        c.glow_ring(14, 18, 8, "r_br", 2)
        c.line(4, 19, 21, 19, "r_core")
        c.poly([(22, 26), (25, 13), (32, 13), (35, 26)], "r_hi", "ink")
        c.ellipse(24, 6, 32, 13, "sk2_mid", "ink")
        c.poly([(23, 6), (31, 4), (34, 9), (25, 9)], "r_core", "r_mid")
        c.bevel_frame("r_br", "r_dk")
        return c

    # ---------------- GREEN (4) ----------------
    def scene_verdant_command():
        c = PixelCanvas(48, 32)
        c.grad_v(["g_dk", "g_lo", "g_mid", "g_hi"], 0, 32)
        # Three fanned leaf-runes radiating from golden seed (Modal)
        c.poly([(24, 24), (10, 9), (16, 6), (22, 19)], "g_br", "g_dk")
        c.poly([(24, 24), (20, 4), (28, 4), (26, 19)], "g_lime", "g_dk")
        c.poly([(24, 24), (32, 6), (38, 9), (26, 19)], "w_hi", "g_dk")
        c.ellipse(19, 19, 29, 29, "gold_hi", "g_dk")
        c.dot(24, 24, "white")
        c.bevel_frame("g_lime", "g_dk")
        return c

    def scene_wild_sprouting():
        c = PixelCanvas(48, 32)
        c.grad_v(["g_dk", "g_lo", "g_mid", "g_br"], 0, 25)
        c.rect(0, 25, 47, 31, "wd_lo")
        # Row of X-growing glowing saplings erupting from soil
        for cx, h, col in [(9, 10, "g_hi"), (18, 15, "g_br"), (27, 19, "g_lime"), (37, 13, "g_hi")]:
            c.line(cx, 26, cx, 26 - h, "wd_mid", 2)
            c.ellipse(cx - 4, 22 - h, cx, 26 - h, col, "g_dk")
            c.ellipse(cx, 22 - h, cx + 4, 26 - h, col, "g_dk")
        for sx, sy in [(14, 9), (23, 5), (32, 8), (41, 14)]:
            c.dot(sx, sy, "white")
        c.bevel_frame("g_lime", "g_dk")
        return c

    def scene_ballad_of_roots():
        c = PixelCanvas(48, 32)
        c.grad_v(["g_dk", "g_lo", "wd_dk", "g_mid"], 0, 32)
        # Woven bark & moss Saga banner (I-III)
        c.rect(10, 2, 38, 29, "sand_hi", "wd_dk")
        c.rect(8, 2, 40, 5, "g_mid", "ink")
        c.rect(8, 26, 40, 29, "g_mid", "ink")
        c.line(12, 12, 36, 12, "wd_mid")
        c.line(12, 19, 36, 19, "wd_mid")
        # Ch I seed
        c.ellipse(22, 6, 26, 10, "wd_mid", "ink")
        # Ch II twin sprouts
        c.line(20, 18, 20, 14, "g_mid", 1)
        c.dot(19, 13, "g_lime")
        c.line(28, 18, 28, 14, "g_mid", 1)
        c.dot(29, 13, "g_lime")
        # Ch III blooming canopy
        c.ellipse(17, 20, 31, 25, "g_hi", "g_dk")
        c.dot(24, 22, "gold_hi")
        for py in (7, 14, 21):
            c.rect(4, py, 6, py + 3, "g_lime", "ink")
        c.bevel_frame("g_lime", "g_dk")
        return c

    def scene_canopy_wanderer():
        c = PixelCanvas(48, 32)
        c.grad_v(["g_dk", "g_lo", "g_mid"], 0, 25)
        c.rect(0, 25, 47, 31, "g_lo")
        # Towering mossy forest beast striding right
        c.poly([(9, 25), (12, 11), (27, 9), (38, 13), (40, 25), (34, 25), (32, 19), (20, 19), (17, 25)], "wd_mid", "ink")
        c.ellipse(14, 6, 33, 15, "g_hi", "g_dk")
        c.ellipse(18, 7, 29, 12, "g_lime")
        c.dot(34, 13, "gold_hi")
        # Wind swirl lines (cycling)
        c.line(2, 16, 10, 14, "g_br")
        c.line(3, 21, 9, 20, "white")
        c.bevel_frame("g_hi", "g_dk")
        return c

    return [
        ("demo_dawn_decree", scene_dawn_decree),
        ("demo_sunlit_recall", scene_sunlit_recall),
        ("demo_chronicle_of_dawn", scene_chronicle_of_dawn),
        ("demo_banner_scout", scene_banner_scout),
        ("demo_tide_choice", scene_tide_choice),
        ("demo_echo_study", scene_echo_study),
        ("demo_zenith_insight", scene_zenith_insight),
        ("demo_gale_drifter", scene_gale_drifter),
        ("demo_dusk_bargain", scene_dusk_bargain),
        ("demo_hollow_verdict", scene_hollow_verdict),
        ("demo_ash_requiem", scene_ash_requiem),
        ("demo_ledger_of_ash", scene_ledger_of_ash),
        ("demo_cinder_burst", scene_cinder_burst),
        ("demo_wild_gamble", scene_wild_gamble),
        ("demo_ember_reprise", scene_ember_reprise),
        ("demo_spark_cyclist", scene_spark_cyclist),
        ("demo_verdant_command", scene_verdant_command),
        ("demo_wild_sprouting", scene_wild_sprouting),
        ("demo_ballad_of_roots", scene_ballad_of_roots),
        ("demo_canopy_wanderer", scene_canopy_wanderer),
    ]


def make_v3_hub_stations(PixelCanvas) -> list[tuple[str, Callable]]:
    def station_bounties():
        c = PixelCanvas(16, 16, "none")
        # Wooden bulletin board pinned with 3 crisp bounty notes & gold wax seals
        c.rect(2, 2, 13, 12, "wd_dk", "ink")
        c.rect(3, 3, 12, 11, "wd_mid")
        # Legs
        c.rect(3, 12, 4, 15, "wd_dk", "ink")
        c.rect(11, 12, 12, 15, "wd_dk", "ink")
        # 3 pinned parchment notices
        c.rect(4, 4, 7, 7, "cream", "wd_dk")
        c.dot(5, 4, "r_mid")
        c.rect(8, 4, 11, 7, "w_br", "wd_dk")
        c.dot(10, 4, "gold_hi")
        c.rect(6, 8, 9, 10, "cream", "wd_dk")
        c.dot(7, 8, "u_hi")
        return c

    def station_skirmish():
        c = PixelCanvas(16, 16, "none")
        # Stone training pedestal with crossed bright steel blades & spark diamond
        c.rect(2, 11, 13, 14, "st_dk", "ink")
        c.rect(3, 12, 12, 13, "st_hi")
        # Crossed swords
        c.line(3, 3, 12, 11, "steel_br", 2)
        c.line(12, 3, 3, 11, "steel_br", 2)
        c.line(3, 3, 11, 10, "white", 1)
        c.line(12, 3, 4, 10, "white", 1)
        # Golden crossguards
        c.line(3, 8, 6, 11, "gold_hi")
        c.line(12, 8, 9, 11, "gold_hi")
        # Center spark
        c.dot(7, 6, "r_core")
        c.dot(8, 6, "r_core")
        c.dot(7, 7, "gold_hi")
        c.dot(8, 7, "gold_hi")
        return c

    return [
        ("station_bounties", station_bounties),
        ("station_skirmish", station_skirmish),
    ]
