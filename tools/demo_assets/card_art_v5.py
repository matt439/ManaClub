"""Milestone 13 / v5.0 showcase card art builders for ManaClub's demo pack.

All 20 frames (16 new cards including 4 two-face DFC/MDFC pairs) are 100%
original 48x32 pixel art strictly using the canonical Retro Dusk palette.
"""

from __future__ import annotations

from typing import Callable

from .canvas import PixelCanvas

V5_CARD_ART_KEYS: tuple[str, ...] = (
    "v5_delve_archive",
    "v5_delve_titan",
    "v5_escape_hound",
    "v5_escape_phoenix",
    "v5_convoke_march",
    "v5_convoke_golem",
    "v5_kicker_bolt",
    "v5_kicker_warden",
    "v5_ally_soren",
    "v5_ally_lyra",
    "v5_adv_scout",
    "v5_adv_blade",
    "v5_dfc_lantern_day",
    "v5_dfc_lantern_night",
    "v5_dfc_monk_front",
    "v5_dfc_monk_back",
    "v5_mdfc_grove_spell",
    "v5_mdfc_grove_land",
    "v5_mdfc_spark_spell",
    "v5_mdfc_spark_land",
)


def make_v5_card_art(
    canvas_cls: type[PixelCanvas] = PixelCanvas,
) -> list[tuple[str, Callable[[], PixelCanvas]]]:
    def scene_delve_archive():
        c = canvas_cls(48, 32)
        c.grad_v(["u_void", "u_dk", "b_dk", "teal_dk"], 0, 24)
        c.rect(0, 24, 47, 31, "u_void")
        # Sunken stone vault pillars framing descending archive aisle
        for px in (4, 12, 34, 42):
            c.rect(px, 2, px + 3, 25, "st_dk", "ink")
            c.line(px + 1, 3, px + 1, 24, "st_mid")
        # Recessed shelves & shimmering water reflection
        c.rect(16, 4, 32, 23, "ink")
        for sy in (6, 10, 14, 18):
            c.rect(17, sy, 31, sy + 2, "u_lo")
            c.dot(19, sy + 1, "u_br")
            c.dot(23, sy + 1, "gold_hi")
            c.dot(27, sy + 1, "teal_hi")
        # Floating luminous scroll glyph drawn out of the depths
        c.glow_ring(24, 17, 7, "u_hi", 2)
        c.rect(20, 12, 28, 22, "cream", "u_void")
        c.line(22, 15, 26, 15, "u_mid")
        c.line(22, 18, 26, 18, "b_hi")
        c.line(18, 26, 30, 26, "u_hi")
        c.line(20, 28, 28, 28, "teal_hi")
        c.bevel_frame("u_br", "u_void")
        return c

    def scene_delve_titan():
        c = canvas_cls(48, 32)
        c.grad_v(["b_void", "u_void", "u_dk", "st_dk"], 0, 25)
        c.rect(0, 25, 47, 31, "ink")
        c.stars(501, 10, 12, "steel_br", "u_hi")
        # Ruined monolith colossus rising from sunken tomb dust
        c.poly([(11, 27), (15, 11), (33, 11), (37, 27)], "st_lo", "ink")
        c.poly([(15, 11), (19, 4), (29, 4), (33, 11)], "steel_dk", "ink")
        # Heavy stone pauldrons & raised fists
        c.rect(6, 12, 14, 21, "steel_hi", "ink")
        c.rect(34, 12, 42, 21, "steel_hi", "ink")
        c.rect(7, 13, 12, 15, "steel_br")
        c.rect(36, 13, 41, 15, "steel_br")
        # Glowing cyan/plum eye slit and chest core
        c.line(20, 7, 28, 7, "u_br", 2)
        c.dot(24, 7, "white")
        c.glow_ring(24, 18, 5, "b_br", 2)
        c.poly([(24, 14), (28, 18), (24, 22), (20, 18)], "u_br", "u_void")
        c.dot(24, 18, "white")
        # Rising abyssal dust wisps along base
        for wx in (10, 18, 26, 35):
            c.ellipse(wx - 3, 24, wx + 3, 29, "b_mid")
        c.bevel_frame("steel_br", "b_void")
        return c

    def scene_escape_hound():
        c = canvas_cls(48, 32)
        c.grad_v(["b_void", "b_dk", "r_dk", "r_lo"], 0, 24)
        c.rect(0, 24, 47, 31, "b_void")
        # Cracked graveyard headstones in dusk mist
        c.poly([(4, 25), (4, 15), (9, 12), (13, 15), (13, 25)], "st_dk", "ink")
        c.poly([(35, 25), (35, 17), (40, 14), (44, 17), (44, 25)], "st_dk", "ink")
        # Fiery leaping hound silhouette surging forward
        c.poly([(11, 22), (17, 14), (27, 13), (31, 21), (23, 20), (16, 22)], "b_lo", "ink")
        c.line(17, 21, 11, 27, "r_mid", 2)
        c.line(11, 27, 8, 28, "r_hi", 1)
        c.line(29, 20, 36, 26, "r_hi", 2)
        c.line(36, 26, 39, 27, "r_br", 1)
        # Hound head, pointed ears & flaming mane
        c.poly([(24, 14), (27, 7), (33, 9), (37, 12), (33, 16), (26, 16)], "r_lo", "ink")
        c.poly([(25, 11), (22, 6), (27, 8)], "r_hi")
        c.dot(31, 11, "r_core")
        c.dot(32, 11, "white")
        # Ember trail spiraling off its back and wisps under paws
        for ex, ey, col in (
            (10, 17, "r_hi"), (14, 13, "r_br"), (19, 10, "r_core"), (22, 12, "r_hi"),
            (15, 27, "r_hi"), (22, 26, "r_br"), (28, 27, "r_hi"), (33, 28, "r_core"),
        ):
            c.dot(ex, ey, col)
        c.bevel_frame("r_hi", "b_void")
        return c

    def scene_escape_phoenix():
        c = canvas_cls(48, 32)
        c.grad_v(["r_dk", "r_lo", "r_mid", "b_dk"], 0, 26)
        c.rect(0, 26, 47, 31, "ink")
        # Ash pile cracking with rebirth glow at bottom
        c.poly([(12, 31), (20, 24), (28, 24), (36, 31)], "st_dk", "ink")
        c.line(18, 28, 30, 28, "r_br")
        c.glow_ring(24, 15, 12, "r_hi", 2)
        # Sweeping fiery wings rising upward
        c.poly([(22, 17), (5, 7), (9, 16), (17, 21)], "r_hi", "r_dk")
        c.poly([(26, 17), (43, 7), (39, 16), (31, 21)], "r_hi", "r_dk")
        c.poly([(21, 15), (9, 9), (13, 15), (19, 18)], "r_br")
        c.poly([(27, 15), (39, 9), (35, 15), (29, 18)], "r_br")
        # Golden-white core torso, crested head & tail plumes
        c.poly([(24, 6), (28, 15), (24, 26), (20, 15)], "r_core", "r_mid")
        c.poly([(24, 3), (27, 7), (24, 9), (21, 7)], "gold_hi", "r_dk")
        c.dot(25, 6, "white")
        for ex, ey in ((8, 22), (14, 20), (34, 19), (40, 23), (24, 2)):
            c.dot(ex, ey, "r_core")
        c.bevel_frame("r_core", "r_dk")
        return c

    def scene_convoke_march():
        c = canvas_cls(48, 32)
        c.grad_v(["w_dk", "w_lo", "w_mid", "sky_peach"], 0, 23)
        c.rect(0, 23, 47, 31, "sand_lo")
        # Soaring standard banners uniting the vanguard
        for bx, col in ((12, "gold_hi"), (24, "white"), (36, "gold_hi")):
            c.line(bx, 24, bx, 5, "wd_dk", 2)
            c.poly([(bx + 1, 5), (bx + 9, 8), (bx + 1, 12)], col, "gold_dk")
        # Five unified stylized figures advancing shoulder-to-shoulder
        for fx in (8, 16, 24, 32, 40):
            c.ellipse(fx - 2, 14, fx + 2, 18, "cream", "ink")
            c.poly([(fx - 3, 27), (fx - 2, 18), (fx + 2, 18), (fx + 3, 27)], "w_br", "w_dk")
            c.line(fx, 19, fx, 26, "gold")
        # Sunburst emblem overhead
        c.glow_ring(24, 9, 6, "gold_hi", 2)
        c.line(0, 28, 47, 28, "sand_hi")
        c.bevel_frame("gold_hi", "w_dk")
        return c

    def scene_convoke_golem():
        c = canvas_cls(48, 32)
        c.grad_v(["g_dk", "g_lo", "teal_dk", "g_mid"], 0, 25)
        c.rect(0, 25, 47, 31, "bog_dk")
        # Massive mossy stone golem kneeling as spirits awaken it
        c.poly([(13, 28), (15, 13), (33, 13), (35, 28)], "st_lo", "ink")
        c.poly([(16, 13), (19, 7), (29, 7), (32, 13)], "st_mid", "ink")
        # Moss blanket on shoulders and brow
        c.poly([(13, 13), (19, 10), (29, 10), (35, 13), (31, 16), (17, 16)], "g_hi", "g_dk")
        c.rect(7, 15, 14, 24, "st_mid", "ink")
        c.rect(34, 15, 41, 24, "st_mid", "ink")
        c.rect(20, 18, 28, 24, "g_lime", "g_dk")
        c.dot(21, 10, "g_lime")
        c.dot(27, 10, "g_lime")
        # Four circling golden-lime spirit wisps channeling mana
        for wx, wy in ((6, 9), (14, 5), (35, 5), (42, 10)):
            c.ellipse(wx - 2, wy - 2, wx + 2, wy + 2, "g_lime")
            c.dot(wx, wy, "white")
            c.line(wx, wy, 24, 19, "g_br")
        c.bevel_frame("g_lime", "g_dk")
        return c

    def scene_kicker_bolt():
        c = canvas_cls(48, 32)
        c.grad_v(["b_void", "r_dk", "r_lo", "sky_plum"], 0, 32)
        # Main blazing forked bolt diagonal slash
        c.line(33, 2, 19, 15, "r_hi", 4)
        c.line(19, 15, 28, 17, "r_hi", 4)
        c.line(28, 17, 12, 30, "r_hi", 4)
        c.line(33, 2, 19, 15, "r_core", 2)
        c.line(19, 15, 28, 17, "white", 2)
        c.line(28, 17, 12, 30, "r_core", 2)
        # Kicker secondary harmonic fork crackling outward
        c.line(15, 3, 23, 12, "r_br", 2)
        c.line(23, 12, 11, 20, "gold_hi", 1)
        c.line(28, 17, 39, 25, "r_br", 2)
        c.line(28, 17, 39, 25, "white", 1)
        c.glow_ring(24, 16, 10, "r_br", 2)
        c.dot(24, 16, "white")
        c.bevel_frame("r_core", "r_dk")
        return c

    def scene_kicker_warden():
        c = canvas_cls(48, 32)
        c.grad_v(["w_dk", "u_dk", "w_mid", "gold_hi"], 0, 26)
        c.rect(0, 26, 47, 31, "st_lo")
        # Radiant twin-arch citadel gate behind warden
        c.poly([(11, 26), (11, 9), (24, 3), (37, 9), (37, 26)], "w_hi", "w_dk")
        c.poly([(15, 26), (15, 11), (24, 6), (33, 11), (33, 26)], "gold_hi", "gold_dk")
        # Armored ivory warden with glowing halberd & dark-rimmed winged helm
        c.poly([(18, 27), (20, 14), (28, 14), (30, 27)], "steel_br", "ink")
        c.rect(22, 16, 26, 24, "u_mid", "ink")
        c.ellipse(21, 8, 27, 14, "white", "ink")
        c.poly([(21, 9), (16, 6), (20, 11)], "gold_hi", "ink")
        c.poly([(27, 9), (32, 6), (28, 11)], "gold_hi", "ink")
        c.line(22, 11, 26, 11, "ink")
        c.line(33, 26, 35, 6, "ink", 3)
        c.line(33, 26, 35, 6, "gold_hi", 1)
        c.poly([(34, 5), (39, 8), (35, 12)], "steel_br", "ink")
        c.dot(35, 5, "white")
        c.bevel_frame("gold_hi", "w_dk")
        return c

    def scene_ally_soren():
        c = canvas_cls(48, 32)
        c.grad_v(["u_void", "u_dk", "teal_dk", "u_mid"], 0, 32)
        c.stars(509, 10, 16, "u_br", "steel_hi")
        # Arcane ally bust holding luminous cerulean astrolabe/compass
        c.poly([(10, 31), (15, 19), (33, 19), (38, 31)], "u_lo", "ink")
        c.line(18, 20, 24, 28, "gold_hi", 2)
        c.line(30, 20, 24, 28, "gold_hi", 2)
        # Hood & face
        c.poly([(16, 19), (17, 6), (24, 3), (31, 6), (32, 19)], "u_dk", "u_hi")
        c.ellipse(19, 8, 29, 19, "sk2_hi", "ink")
        c.line(21, 13, 23, 13, "ink")
        c.line(25, 13, 27, 13, "ink")
        c.dot(22, 14, "u_br")
        c.dot(26, 14, "u_br")
        # Floating starlight compass orb to side
        c.glow_ring(37, 14, 5, "u_br", 1)
        c.ellipse(34, 11, 40, 17, "u_hi", "gold_hi")
        c.dot(37, 14, "white")
        c.bevel_frame("u_br", "u_void")
        return c

    def scene_ally_lyra():
        c = canvas_cls(48, 32)
        c.grad_v(["w_lo", "w_mid", "gold_hi", "cream"], 0, 32)
        # Sunburst halo framing noble banner-mage ally
        c.glow_ring(24, 13, 12, "white", 1)
        c.poly([(10, 31), (14, 19), (34, 19), (38, 31)], "cream", "w_dk")
        c.rect(18, 20, 30, 30, "gold", "gold_dk")
        # Golden flowing hair & serene portrait
        c.poly([(15, 22), (16, 7), (24, 4), (32, 7), (33, 22)], "hr_bl_hi", "ink")
        c.ellipse(19, 8, 29, 19, "sk1_hi", "ink")
        c.line(19, 9, 29, 9, "gold_hi")
        c.dot(24, 8, "white")
        c.dot(22, 13, "u_mid")
        c.dot(26, 13, "u_mid")
        c.line(22, 16, 26, 16, "sk1_lo")
        # Radiant dawn staff tip
        c.line(11, 29, 11, 8, "gold_dk", 2)
        c.poly([(11, 4), (14, 8), (11, 12), (8, 8)], "gold_hi", "white")
        c.bevel_frame("gold_hi", "w_lo")
        return c

    def scene_adv_scout():
        c = canvas_cls(48, 32)
        c.grad_v(["u_mid", "teal_hi", "cream_lo", "g_br"], 0, 20)
        # Misty emerald mountain ridge horizon
        c.poly([(0, 22), (10, 12), (22, 20), (34, 10), (47, 19), (47, 31), (0, 31)], "g_lo", "g_dk")
        c.poly([(0, 25), (14, 18), (28, 26), (47, 21), (47, 31), (0, 31)], "g_mid")
        # Cloaked scout perched on cliff edge with glowing lantern
        c.poly([(12, 28), (16, 13), (23, 13), (26, 28)], "wd_lo", "ink")
        c.ellipse(17, 7, 23, 13, "g_dk", "g_lime")
        c.line(23, 16, 30, 15, "steel_br", 2)
        c.dot(30, 15, "white")
        c.ellipse(9, 17, 13, 22, "gold_hi", "gold_dk")
        c.dot(11, 19, "white")
        c.bevel_frame("g_br", "teal_dk")
        return c

    def scene_adv_blade():
        c = canvas_cls(48, 32)
        c.grad_v(["panel", "st_dk", "teal_dk", "bg"], 0, 32)
        # Parchment expedition map backdrop with compass rose lines
        c.rect(5, 5, 42, 27, "sand_hi", "wd_lo")
        c.line(8, 12, 39, 18, "wd_mid")
        c.line(13, 24, 34, 8, "wd_mid")
        c.ellipse(29, 16, 37, 24, None, "gold_dk")
        # Crisp diagonal steel adventure shortblade gleaming across map
        c.line(10, 25, 36, 7, "ink", 5)
        c.line(11, 24, 36, 7, "steel_br", 3)
        c.line(12, 23, 35, 7, "white", 1)
        # Gold crossguard & teal pommel gem
        c.line(11, 18, 19, 27, "gold_hi", 2)
        c.line(8, 26, 14, 21, "wd_dk", 2)
        c.dot(8, 26, "teal_hi")
        c.dot(36, 7, "white")
        c.bevel_frame("gold", "wd_dk")
        return c

    def scene_dfc_lantern_day():
        c = canvas_cls(48, 32)
        c.grad_v(["u_hi", "u_br", "w_br", "sky_peach"], 0, 25)
        c.rect(0, 25, 47, 31, "sand_mid")
        # Hanging brass chain under sunlit clear sky
        c.line(24, 0, 24, 8, "gold_dk", 2)
        c.glow_ring(24, 17, 11, "white", 2)
        c.glow_ring(24, 17, 8, "gold_hi", 1)
        # Sunlit brass beacon lantern frame
        c.poly([(17, 9), (31, 9), (28, 6), (20, 6)], "gold_dk", "ink")
        c.rect(18, 9, 30, 23, "gold_hi", "gold_dk")
        c.rect(20, 11, 28, 21, "white")
        c.ellipse(22, 13, 26, 19, "gold_hi")
        c.dot(24, 15, "white")
        c.poly([(17, 23), (31, 23), (28, 26), (20, 26)], "gold_dk", "ink")
        c.bevel_frame("gold_hi", "w_lo")
        return c

    def scene_dfc_lantern_night():
        c = canvas_cls(48, 32)
        c.grad_v(["b_void", "u_void", "b_dk", "u_dk"], 0, 32)
        c.stars(514, 16, 26, "u_br", "b_hi")
        # Same lantern silhouette transformed under spectral night glow
        c.line(24, 0, 24, 8, "steel_dk", 2)
        c.glow_ring(24, 17, 12, "b_hi", 2)
        c.glow_ring(24, 17, 8, "u_br", 1)
        c.poly([(17, 9), (31, 9), (28, 6), (20, 6)], "b_lo", "ink")
        c.rect(18, 9, 30, 23, "b_br", "b_void")
        c.rect(20, 11, 28, 21, "u_br")
        c.ellipse(22, 13, 26, 19, "b_hi")
        c.dot(24, 15, "white")
        c.poly([(17, 23), (31, 23), (28, 26), (20, 26)], "b_lo", "ink")
        for wx, wy in ((11, 13), (37, 11), (13, 23), (35, 22)):
            c.dot(wx, wy, "u_br")
        c.bevel_frame("b_br", "b_void")
        return c

    def scene_dfc_monk_front():
        c = canvas_cls(48, 32)
        c.grad_v(["sky_rose", "sky_peach", "w_mid", "w_lo"], 0, 24)
        c.rect(0, 24, 47, 31, "sand_lo")
        # Dawn temple pagoda roofline behind balanced martial monk
        c.poly([(6, 14), (24, 5), (42, 14)], "r_dk", "ink")
        c.rect(10, 14, 38, 24, "w_lo", "wd_dk")
        # Centered monk silhouette in serene poised stance with outstretched palms
        c.line(20, 18, 15, 19, "r_hi", 2)
        c.line(28, 18, 33, 19, "r_hi", 2)
        c.poly([(18, 27), (20, 15), (28, 15), (30, 27)], "r_hi", "ink")
        c.rect(21, 17, 27, 25, "gold_hi", "r_dk")
        c.ellipse(21, 8, 27, 14, "sk2_hi", "ink")
        c.dot(23, 11, "ink")
        c.dot(25, 11, "ink")
        # Focused golden glow on raised palms
        c.ellipse(11, 17, 16, 22, "gold_hi", "r_mid")
        c.ellipse(32, 17, 37, 22, "gold_hi", "r_mid")
        c.dot(13, 19, "white")
        c.dot(34, 19, "white")
        c.bevel_frame("gold_hi", "r_dk")
        return c

    def scene_dfc_monk_back():
        c = canvas_cls(48, 32)
        c.grad_v(["b_void", "b_dk", "sky_plum", "gold_dk"], 0, 32)
        c.stars(516, 12, 20, "gold_hi", "b_br")
        # Levitating enlightened monk ringed by radiant dusk-gold halo orbs
        c.glow_ring(24, 15, 12, "b_br", 2)
        c.glow_ring(24, 15, 9, "gold_hi", 1)
        c.poly([(18, 25), (20, 13), (28, 13), (30, 25)], "b_mid", "gold_hi")
        c.rect(21, 15, 27, 23, "gold_hi", "b_void")
        c.ellipse(21, 7, 27, 13, "white", "b_dk")
        for ox, oy in ((11, 11), (37, 11), (9, 19), (39, 19), (24, 3)):
            c.ellipse(ox - 2, oy - 2, ox + 2, oy + 2, "gold_hi", "b_br")
            c.dot(ox, oy, "white")
        c.line(18, 28, 30, 28, "b_br")
        c.bevel_frame("b_br", "gold_dk")
        return c

    def scene_mdfc_grove_spell():
        c = canvas_cls(48, 32)
        c.grad_v(["g_dk", "g_lo", "g_mid", "g_br"], 0, 32)
        # Vibrant spiraling burst of emerald leaves & blossoming energy
        c.glow_ring(24, 16, 12, "g_lime", 2)
        c.glow_ring(24, 16, 7, "white", 2)
        c.line(24, 29, 24, 7, "g_hi", 3)
        c.line(24, 29, 24, 7, "g_lime", 1)
        for lx, ly, dx in ((14, 21, -5), (34, 20, 5), (12, 12, -5), (36, 11, 5)):
            c.poly([(24, ly + 2), (lx, ly - 3), (lx + dx, ly + 1)], "g_lime", "g_dk")
        c.ellipse(20, 4, 28, 12, "g_lime", "g_dk")
        c.dot(24, 7, "white")
        c.bevel_frame("g_lime", "g_dk")
        return c

    def scene_mdfc_grove_land():
        c = canvas_cls(48, 32)
        c.grad_v(["g_dk", "g_lo", "teal_mid", "g_br"], 0, 18)
        c.rect(0, 18, 47, 31, "g_mid")
        # Sunlit moss clearing with ancient oak trunks & dappled gold rays
        c.poly([(20, 31), (22, 19), (26, 19), (28, 31)], "sand_mid")
        for tx in (5, 13, 33, 41):
            c.rect(tx, 6, tx + 3, 25, "wd_lo", "ink")
            c.ellipse(tx - 4, 2, tx + 7, 13, "g_hi", "g_dk")
        # Warm golden sunbeams piercing canopy
        c.line(24, 0, 18, 25, "gold_hi")
        c.line(25, 0, 29, 25, "w_br")
        for fx, fy in ((11, 24), (17, 26), (31, 25), (38, 23)):
            c.dot(fx, fy, "g_lime")
            c.dot(fx + 1, fy - 1, "gold_hi")
        c.bevel_frame("g_br", "wd_dk")
        return c

    def scene_mdfc_spark_spell():
        c = canvas_cls(48, 32)
        c.grad_v(["r_dk", "r_lo", "r_mid", "gold_dk"], 0, 32)
        # Brass prism core firing crackling orange/white arc bolt
        c.glow_ring(14, 21, 7, "r_br", 1)
        c.poly([(14, 14), (20, 21), (14, 28), (8, 21)], "gold_hi", "r_dk")
        c.dot(14, 21, "white")
        c.line(18, 19, 27, 11, "r_hi", 4)
        c.line(27, 11, 31, 16, "r_hi", 4)
        c.line(31, 16, 42, 6, "r_hi", 4)
        c.line(18, 19, 27, 11, "r_core", 2)
        c.line(27, 11, 31, 16, "white", 2)
        c.line(31, 16, 42, 6, "white", 2)
        c.dot(42, 6, "white")
        c.dot(35, 22, "r_core")
        c.bevel_frame("r_core", "r_dk")
        return c

    def scene_mdfc_spark_land():
        c = canvas_cls(48, 32)
        c.grad_v(["b_dk", "sky_plum", "sky_rose", "r_br"], 0, 20)
        # Basalt twin volcanic peak glowing with warm magma fissures
        c.poly([(0, 31), (14, 11), (26, 22), (35, 8), (47, 25), (47, 31)], "st_dk", "ink")
        c.poly([(4, 31), (14, 11), (19, 20), (12, 31)], "st_lo")
        c.poly([(27, 31), (35, 8), (41, 20), (35, 31)], "st_lo")
        # Glowing ember fissures carving down slopes
        c.line(14, 12, 16, 20, "r_core", 2)
        c.line(16, 20, 11, 29, "r_hi", 2)
        c.line(35, 9, 34, 18, "r_core", 2)
        c.line(34, 18, 38, 29, "r_hi", 2)
        c.rect(0, 28, 47, 31, "r_lo")
        c.line(8, 29, 20, 29, "r_br")
        c.line(29, 29, 43, 29, "r_br")
        c.bevel_frame("r_hi", "st_dk")
        return c

    return [
        ("v5_delve_archive", scene_delve_archive),
        ("v5_delve_titan", scene_delve_titan),
        ("v5_escape_hound", scene_escape_hound),
        ("v5_escape_phoenix", scene_escape_phoenix),
        ("v5_convoke_march", scene_convoke_march),
        ("v5_convoke_golem", scene_convoke_golem),
        ("v5_kicker_bolt", scene_kicker_bolt),
        ("v5_kicker_warden", scene_kicker_warden),
        ("v5_ally_soren", scene_ally_soren),
        ("v5_ally_lyra", scene_ally_lyra),
        ("v5_adv_scout", scene_adv_scout),
        ("v5_adv_blade", scene_adv_blade),
        ("v5_dfc_lantern_day", scene_dfc_lantern_day),
        ("v5_dfc_lantern_night", scene_dfc_lantern_night),
        ("v5_dfc_monk_front", scene_dfc_monk_front),
        ("v5_dfc_monk_back", scene_dfc_monk_back),
        ("v5_mdfc_grove_spell", scene_mdfc_grove_spell),
        ("v5_mdfc_grove_land", scene_mdfc_grove_land),
        ("v5_mdfc_spark_spell", scene_mdfc_spark_spell),
        ("v5_mdfc_spark_land", scene_mdfc_spark_land),
    ]
