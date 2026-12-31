"""Milestone 6 (v2.5) pixel-art expansion helpers for ManaClub's original demo pack.

Imported by tools/generate_demo_assets.py to append 24 original v2.5 card art
frames (48x32) and 2 new Hub station sprites (16x16: station_limited,
station_puzzles) strictly within the Retro Dusk <=256-color palette.
"""

from __future__ import annotations

from typing import Callable


def make_v25_card_art(PixelCanvas) -> list[tuple[str, Callable]]:
    def scene_pacify():
        c = PixelCanvas(48, 32)
        c.grad_v(["u_void", "u_dk", "w_mid", "w_hi"], 0, 32)
        # Radiant halo ring
        c.glow_ring(24, 15, 11, "w_br", 2)
        # Diagonal iron chains locking across
        c.line(6, 5, 42, 27, "ink", 4)
        c.line(6, 5, 42, 27, "steel_hi", 2)
        c.line(42, 5, 6, 27, "ink", 4)
        c.line(42, 5, 6, 27, "steel_hi", 2)
        # Central golden padlock
        c.ellipse(19, 8, 29, 18, None, "gold_hi")
        c.rect(17, 13, 31, 25, "gold", "ink")
        c.rect(19, 15, 29, 23, "gold_lo")
        c.ellipse(22, 17, 26, 20, "ink")
        c.rect(23, 19, 25, 22, "ink")
        c.dot(20, 15, "white")
        c.bevel_frame("w_br", "w_dk")
        return c

    def scene_sun_duelist():
        c = PixelCanvas(48, 32)
        c.grad_v(["w_dk", "w_lo", "gold_lo", "w_br"], 0, 26)
        c.rect(0, 26, 47, 31, "w_dk")
        # Twin golden slash arcs (double strike)
        c.line(5, 24, 21, 5, "white", 2)
        c.line(9, 25, 25, 6, "gold_hi", 1)
        c.line(27, 24, 43, 5, "white", 2)
        c.line(23, 25, 39, 6, "gold_hi", 1)
        # Knight silhouette centered
        c.poly([(17, 27), (20, 13), (28, 13), (31, 27)], "cream", "ink")
        c.rect(20, 15, 28, 21, "gold_hi", "ink")
        c.ellipse(20, 6, 28, 13, "steel_br", "ink")
        c.rect(22, 9, 26, 10, "ink")
        c.poly([(22, 3), (28, 4), (26, 7)], "r_hi")
        c.bevel_frame("gold_hi", "w_dk")
        return c

    def scene_dawn_warden():
        c = PixelCanvas(48, 32)
        c.grad_v(["u_dk", "w_lo", "w_mid", "w_br"], 0, 26)
        c.rect(0, 26, 47, 31, "st_lo")
        # Shimmering Ward hexagonal aura
        c.poly([(24, 2), (38, 9), (38, 23), (24, 30), (10, 23), (10, 9)], None, "w_br")
        c.poly([(24, 4), (36, 10), (36, 22), (24, 28), (12, 22), (12, 10)], None, "gold_hi")
        # Warden cloak & crest
        c.poly([(16, 27), (19, 13), (29, 13), (32, 27)], "cream", "ink")
        c.ellipse(20, 6, 28, 13, "sk1_hi", "ink")
        c.poly([(18, 11), (20, 5), (28, 5), (30, 11), (26, 8), (22, 8)], "steel_br", "ink")
        # Radiant heart crest
        c.poly([(24, 15), (28, 19), (24, 23), (20, 19)], "gold_hi", "gold_dk")
        c.dot(24, 19, "white")
        c.bevel_frame("w_br", "u_void")
        return c

    def scene_lantern_mentor():
        c = PixelCanvas(48, 32)
        c.grad_v(["bg", "sky_plum", "sky_peach", "w_br"], 0, 24)
        c.rect(0, 24, 47, 31, "wd_lo")
        # Rising morning sun
        c.ellipse(30, 10, 44, 24, "gold_hi")
        c.ellipse(33, 13, 41, 21, "white")
        # Mentor holding warm lantern
        c.poly([(14, 28), (17, 13), (27, 13), (30, 28)], "w_lo", "ink")
        c.line(22, 14, 22, 28, "gold_hi")
        c.ellipse(18, 6, 26, 13, "sk2_mid", "ink")
        c.rect(18, 5, 26, 8, "hr_sl_hi")
        # Hanging lantern
        c.line(12, 11, 18, 13, "gold_hi")
        c.rect(9, 12, 15, 20, "gold_hi", "gold_dk")
        c.rect(11, 14, 13, 18, "white")
        c.bevel_frame("gold_hi", "wd_dk")
        return c

    def scene_sunburst_paladin():
        c = PixelCanvas(48, 32)
        c.grad_v(["r_lo", "gold_lo", "gold_hi", "white"], 0, 25)
        c.rect(0, 25, 47, 31, "w_dk")
        # Sunburst halo & twin blades
        for x in (4, 12, 36, 44):
            c.line(24, 14, x, 2, "w_br")
        c.ellipse(14, 4, 34, 24, "white", "gold")
        c.line(10, 24, 19, 6, "white", 2)
        c.line(38, 24, 29, 6, "white", 2)
        # Golden paladin
        c.poly([(17, 27), (20, 13), (28, 13), (31, 27)], "gold_hi", "ink")
        c.line(24, 14, 24, 25, "r_mid", 2)
        c.ellipse(20, 6, 28, 13, "white", "gold_dk")
        c.rect(22, 9, 26, 10, "ink")
        c.poly([(22, 2), (24, 6), (26, 2), (28, 7), (20, 7)], "gold_hi", "ink")
        c.bevel_frame("white", "gold_dk")
        return c

    def scene_tide_adept():
        c = PixelCanvas(48, 32)
        c.grad_v(["u_void", "u_dk", "u_mid", "u_hi"], 0, 26)
        c.rect(0, 26, 47, 31, "u_dk")
        # Swirling prowess wave arc
        c.glow_ring(24, 15, 11, "u_br", 1)
        c.line(6, 24, 16, 12, "white", 2)
        c.line(42, 24, 32, 12, "white", 2)
        # Hooded blue adept
        c.poly([(17, 28), (20, 13), (28, 13), (31, 28)], "u_mid", "ink")
        c.ellipse(20, 6, 28, 14, "u_lo", "ink")
        c.dot(23, 10, "white")
        c.dot(25, 10, "white")
        c.ellipse(21, 16, 27, 22, "u_br", "white")
        c.bevel_frame("u_br", "u_void")
        return c

    def scene_cloud_thief():
        c = PixelCanvas(48, 32)
        c.grad_v(["u_dk", "u_mid", "u_hi", "cream"], 0, 32)
        c.ellipse(0, 22, 20, 32, "cream")
        c.ellipse(28, 20, 48, 32, "steel_br")
        # Swift winged rogue bird
        c.poly([(22, 14), (4, 6), (11, 16), (19, 19)], "u_void", "u_br")
        c.poly([(26, 14), (44, 6), (37, 16), (29, 19)], "u_void", "u_br")
        c.ellipse(19, 9, 29, 21, "panel", "ink")
        c.dot(22, 13, "gold_hi")
        c.dot(26, 13, "gold_hi")
        # Snatched scroll in talons
        c.rect(20, 21, 28, 25, "cream", "gold_dk")
        c.line(22, 23, 26, 23, "u_mid")
        c.bevel_frame("u_br", "u_void")
        return c

    def scene_aether_wardmage():
        c = PixelCanvas(48, 32)
        c.grad_v(["u_void", "u_dk", "teal_dk", "u_lo"], 0, 32)
        # Floating glass hex ward shield
        c.poly([(24, 3), (38, 10), (38, 22), (24, 29), (10, 22), (10, 10)], "teal_mid", "u_br")
        c.poly([(24, 5), (36, 11), (36, 21), (24, 27), (12, 21), (12, 11)], "u_dk", "white")
        # Mage silhouette with glowing scry eye
        c.poly([(18, 26), (21, 13), (27, 13), (30, 26)], "u_mid", "ink")
        c.ellipse(21, 7, 27, 13, "sk_pale_hi", "ink")
        c.ellipse(22, 16, 26, 20, "u_br", "white")
        c.dot(24, 18, "ink")
        c.bevel_frame("teal_hi", "u_void")
        return c

    def scene_spire_oracle():
        c = PixelCanvas(48, 32)
        c.grad_v(["u_void", "b_dk", "u_lo", "u_hi"], 0, 32)
        c.stars(601, 14, 18, "white", "u_br")
        # Floating golden astrolabe rings
        c.ellipse(10, 4, 38, 28, None, "gold")
        c.ellipse(15, 8, 33, 24, None, "u_br")
        # Winged oracle
        c.poly([(22, 14), (8, 9), (14, 18)], "steel_br", "u_void")
        c.poly([(26, 14), (40, 9), (34, 18)], "steel_br", "u_void")
        c.poly([(19, 27), (21, 14), (27, 14), (29, 27)], "u_br", "ink")
        c.ellipse(21, 7, 27, 13, "white", "ink")
        c.dot(24, 10, "gold_hi")
        c.bevel_frame("u_br", "u_void")
        return c

    def scene_dusk_edict():
        c = PixelCanvas(48, 32)
        c.grad_v(["b_void", "b_dk", "b_lo", "b_void"], 0, 32)
        # Falling stone gavel / scale pillar
        c.rect(19, 4, 29, 10, "b_hi", "ink")
        c.line(24, 10, 24, 23, "b_br", 2)
        # Shattering chains & falling dark crown
        c.poly([(10, 24), (24, 19), (38, 24), (42, 30), (6, 30)], "b_dk", "b_hi")
        c.poly([(18, 20), (20, 15), (24, 18), (28, 15), (30, 20)], "bone_hi", "ink")
        c.line(12, 8, 18, 14, "b_br")
        c.line(36, 8, 30, 14, "b_br")
        c.bevel_frame("b_hi", "b_void")
        return c

    def scene_siphon_touch():
        c = PixelCanvas(48, 32)
        c.grad_v(["b_void", "b_dk", "r_dk", "b_lo"], 0, 32)
        # Crimson-violet life stream arcing from left orb to right orb
        c.ellipse(5, 11, 15, 21, "r_mid", "r_br")
        c.ellipse(33, 11, 43, 21, "b_hi", "white")
        for x in range(14, 34):
            y = 16 - (4 if 19 <= x <= 28 else 1) + (x % 2)
            c.dot(x, y, "r_br" if x < 24 else "b_br")
            c.dot(x, y + 1, "r_core" if x % 3 == 0 else "b_mid")
        c.dot(10, 15, "white")
        c.dot(38, 15, "white")
        c.bevel_frame("b_br", "r_dk")
        return c

    def scene_crypt_watcher():
        c = PixelCanvas(48, 32)
        c.grad_v(["b_void", "b_dk", "bog_dk", "ink"], 0, 32)
        # Stone crypt arch
        c.poly([(6, 31), (6, 12), (24, 2), (42, 12), (42, 31)], "st_dk", "b_hi")
        c.poly([(11, 31), (11, 14), (24, 6), (37, 14), (37, 31)], "b_void")
        # Hanging brass bell
        c.poly([(19, 18), (21, 10), (27, 10), (29, 18)], "gold_lo", "ink")
        c.dot(24, 19, "gold_hi")
        # Glowing shade eyes
        c.dot(20, 24, "g_lime")
        c.dot(28, 24, "g_lime")
        c.line(20, 25, 28, 25, "b_br")
        c.bevel_frame("b_hi", "b_void")
        return c

    def scene_night_courier():
        c = PixelCanvas(48, 32)
        c.grad_v(["b_void", "b_dk", "panel", "st_dk"], 0, 25)
        c.rect(0, 25, 47, 31, "ink")
        # Pale moon behind rooftops
        c.ellipse(32, 4, 42, 14, "bone_hi")
        c.ellipse(35, 4, 44, 14, "b_dk")
        # Rooftop silhouette
        c.poly([(0, 26), (12, 18), (26, 22), (47, 17), (47, 31), (0, 31)], "b_void")
        # Running rogue with stolen scroll
        c.line(12, 13, 21, 14, "b_br", 2)  # scarf
        c.rect(20, 12, 27, 21, "b_lo", "ink")
        c.ellipse(21, 6, 27, 12, "ink", "b_hi")
        c.dot(23, 9, "r_br")
        c.dot(25, 9, "r_br")
        c.rect(26, 15, 31, 19, "cream", "gold_dk")
        c.bevel_frame("b_hi", "b_void")
        return c

    def scene_vault_reaper():
        c = PixelCanvas(48, 32)
        c.grad_v(["b_void", "b_dk", "b_lo", "r_dk"], 0, 32)
        # Ward hex aura
        c.poly([(24, 2), (39, 9), (39, 23), (24, 30), (9, 23), (9, 9)], None, "b_br")
        # Hooded avatar & glowing scythe blade
        c.poly([(16, 29), (19, 11), (29, 11), (32, 29)], "ink", "b_hi")
        c.ellipse(20, 5, 28, 13, "ink", "b_br")
        c.dot(22, 9, "r_br")
        c.dot(26, 9, "r_br")
        c.line(33, 5, 33, 29, "bone", 2)
        c.poly([(15, 5), (34, 4), (33, 9), (20, 9)], "steel_br", "b_br")
        c.bevel_frame("b_br", "b_void")
        return c

    def scene_spark_scholar():
        c = PixelCanvas(48, 32)
        c.grad_v(["r_dk", "r_lo", "r_mid", "r_hi"], 0, 26)
        c.rect(0, 26, 47, 31, "r_dk")
        # Flame streaks
        c.line(4, 22, 18, 14, "r_br", 2)
        c.line(4, 17, 16, 10, "r_core", 1)
        # Sprinting shaman holding glowing quill
        c.poly([(20, 26), (22, 13), (29, 13), (32, 26)], "r_hi", "ink")
        c.ellipse(22, 6, 29, 13, "sk2_mid", "ink")
        c.rect(22, 5, 29, 8, "r_br")
        c.line(32, 15, 40, 7, "r_core", 2)
        c.dot(41, 6, "white")
        c.bevel_frame("r_br", "r_dk")
        return c

    def scene_ember_brawler():
        c = PixelCanvas(48, 32)
        c.grad_v(["r_dk", "r_lo", "wd_dk", "r_mid"], 0, 26)
        c.rect(0, 26, 47, 31, "ink")
        # Twin fiery gauntlets / crossed slashes
        c.line(6, 25, 22, 6, "r_br", 2)
        c.line(42, 25, 26, 6, "r_br", 2)
        c.ellipse(11, 13, 19, 21, "r_hi", "r_core")
        c.ellipse(29, 13, 37, 21, "r_hi", "r_core")
        # Warrior torso
        c.rect(18, 12, 30, 25, "st_lo", "ink")
        c.ellipse(20, 5, 28, 12, "sk3_mid", "ink")
        c.rect(20, 4, 28, 7, "r_mid")
        c.bevel_frame("r_br", "r_dk")
        return c

    def scene_pyre_weaver():
        c = PixelCanvas(48, 32)
        c.grad_v(["r_dk", "b_dk", "r_lo", "r_hi"], 0, 32)
        # Orbiting fiery runes
        for rx, ry in [(10, 9), (38, 9), (8, 21), (40, 21), (24, 5)]:
            c.ellipse(rx - 2, ry - 2, rx + 2, ry + 2, "r_br", "white")
        # Hooded weaver
        c.poly([(16, 28), (19, 13), (29, 13), (32, 28)], "r_mid", "ink")
        c.ellipse(20, 7, 28, 14, "r_dk", "r_br")
        c.dot(23, 11, "r_core")
        c.dot(25, 11, "r_core")
        c.line(18, 19, 30, 19, "white")
        c.bevel_frame("r_core", "r_dk")
        return c

    def scene_cinder_warden():
        c = PixelCanvas(48, 32)
        c.grad_v(["sky_plum", "r_lo", "r_hi", "gold_hi"], 0, 25)
        c.rect(0, 25, 47, 31, "r_dk")
        # Hearth sunrise behind armored knight
        c.ellipse(15, 4, 33, 22, "r_br", "r_core")
        c.poly([(18, 27), (20, 12), (28, 12), (30, 27)], "panel", "gold_hi")
        c.ellipse(20, 5, 28, 12, "steel_br", "ink")
        c.rect(22, 8, 26, 9, "r_core")
        c.line(33, 4, 33, 26, "r_core", 2)
        c.dot(33, 3, "white")
        c.bevel_frame("gold_hi", "r_dk")
        return c

    def scene_wild_compass():
        c = PixelCanvas(48, 32)
        c.grad_v(["g_dk", "g_lo", "g_mid", "g_hi"], 0, 32)
        # Ornate brass compass ring
        c.ellipse(11, 3, 37, 29, "gold_lo", "ink")
        c.ellipse(14, 6, 34, 26, "cream", "gold_dk")
        # Compass rose needles
        c.poly([(24, 7), (27, 16), (24, 16), (21, 16)], "r_mid", "ink")
        c.poly([(24, 25), (27, 16), (24, 16), (21, 16)], "g_lo", "ink")
        c.poly([(15, 16), (24, 13), (33, 16), (24, 19)], "g_hi", "ink")
        c.ellipse(22, 14, 26, 18, "gold_hi", "ink")
        c.bevel_frame("g_lime", "g_dk")
        return c

    def scene_grove_ambush():
        c = PixelCanvas(48, 32)
        c.grad_v(["g_dk", "g_lo", "bog_mid", "g_mid"], 0, 32)
        # Diagonal impact slash & dual claw marks
        c.poly([(2, 18), (18, 9), (14, 16), (22, 15), (6, 26)], "g_lime", "ink")
        c.poly([(46, 14), (30, 23), (34, 16), (26, 17), (42, 6)], "r_br", "ink")
        # Central collision star
        c.ellipse(19, 11, 29, 21, "white", "gold_hi")
        c.dot(24, 16, "r_mid")
        c.bevel_frame("g_br", "g_dk")
        return c

    def scene_briar_hunter():
        c = PixelCanvas(48, 32)
        c.grad_v(["g_dk", "g_lo", "g_mid"], 0, 25)
        c.rect(0, 25, 47, 31, "wd_dk")
        # Prowling horned beast
        c.poly([(10, 25), (14, 12), (28, 10), (38, 15), (40, 25), (34, 25), (32, 19), (20, 19), (17, 25)], "g_mid", "ink")
        # Glowing moss mane & horns
        c.line(31, 10, 38, 3, "g_lime", 2)
        c.line(27, 10, 31, 4, "g_br", 2)
        c.dot(34, 14, "gold_hi")
        c.line(12, 18, 36, 18, "g_br")
        c.bevel_frame("g_hi", "g_dk")
        return c

    def scene_canopy_elder():
        c = PixelCanvas(48, 32)
        c.grad_v(["g_dk", "g_lo", "g_mid", "g_br"], 0, 26)
        c.rect(0, 26, 47, 31, "wd_lo")
        # Ward ring around ancient treant
        c.poly([(24, 2), (40, 10), (40, 24), (24, 30), (8, 24), (8, 10)], None, "g_lime")
        c.rect(18, 11, 30, 28, "wd_mid", "ink")
        c.ellipse(12, 4, 36, 16, "g_hi", "g_dk")
        c.ellipse(15, 6, 33, 13, "g_br")
        c.dot(21, 17, "gold_hi")
        c.dot(27, 17, "gold_hi")
        c.line(18, 21, 11, 15, "wd_hi", 2)
        c.line(30, 21, 37, 15, "wd_hi", 2)
        c.bevel_frame("g_lime", "g_dk")
        return c

    def scene_dawn_drinker():
        c = PixelCanvas(48, 32)
        c.grad_v(["b_void", "b_lo", "sky_rose", "w_br"], 0, 32)
        # Split gold & violet wings
        c.poly([(22, 15), (4, 6), (8, 17), (18, 20)], "w_br", "gold_dk")
        c.poly([(26, 15), (44, 6), (40, 17), (30, 20)], "b_hi", "b_void")
        # Eclipse chalice figure
        c.poly([(19, 28), (21, 13), (27, 13), (29, 28)], "panel", "ink")
        c.ellipse(20, 6, 28, 14, "gold_hi", "b_void")
        c.ellipse(22, 8, 26, 12, "b_dk")
        c.dot(24, 10, "white")
        c.bevel_frame("gold_hi", "b_void")
        return c

    def scene_storm_duelist():
        c = PixelCanvas(48, 32)
        c.grad_v(["u_void", "u_lo", "r_lo", "r_hi"], 0, 32)
        # Twin lightning arcs
        c.line(5, 5, 18, 14, "u_br", 2)
        c.line(18, 14, 10, 26, "white", 1)
        c.line(43, 5, 30, 14, "r_br", 2)
        c.line(30, 14, 38, 26, "r_core", 1)
        # Dynamic knight-wizard silhouette
        c.poly([(19, 27), (21, 12), (27, 12), (29, 27)], "u_mid", "ink")
        c.line(19, 16, 29, 22, "r_hi", 2)
        c.ellipse(20, 5, 28, 12, "cream", "ink")
        c.dot(22, 8, "u_br")
        c.dot(26, 8, "r_br")
        c.bevel_frame("gold_hi", "u_void")
        return c

    return [
        ("demo_pacify_shackles", scene_pacify),
        ("demo_sun_duelist", scene_sun_duelist),
        ("demo_dawn_warden", scene_dawn_warden),
        ("demo_lantern_mentor", scene_lantern_mentor),
        ("demo_sunburst_paladin", scene_sunburst_paladin),
        ("demo_tide_adept", scene_tide_adept),
        ("demo_cloud_thief", scene_cloud_thief),
        ("demo_aether_wardmage", scene_aether_wardmage),
        ("demo_spire_oracle", scene_spire_oracle),
        ("demo_dusk_edict", scene_dusk_edict),
        ("demo_siphon_touch", scene_siphon_touch),
        ("demo_crypt_watcher", scene_crypt_watcher),
        ("demo_night_courier", scene_night_courier),
        ("demo_vault_reaper", scene_vault_reaper),
        ("demo_spark_scholar", scene_spark_scholar),
        ("demo_ember_brawler", scene_ember_brawler),
        ("demo_pyre_weaver", scene_pyre_weaver),
        ("demo_cinder_warden", scene_cinder_warden),
        ("demo_wild_compass", scene_wild_compass),
        ("demo_grove_ambush", scene_grove_ambush),
        ("demo_briar_hunter", scene_briar_hunter),
        ("demo_canopy_elder", scene_canopy_elder),
        ("demo_dawn_drinker", scene_dawn_drinker),
        ("demo_storm_duelist", scene_storm_duelist),
    ]


def make_v25_hub_stations(PixelCanvas) -> list[tuple[str, Callable]]:
    def station_limited():
        c = PixelCanvas(16, 16, "none")
        # Booster draft pedestal with three fanned glowing pack cards
        c.rect(2, 9, 13, 14, "wd_dk", "ink")
        c.rect(3, 10, 12, 13, "wd_mid")
        # Left card (blue)
        c.rect(2, 4, 6, 9, "u_mid", "ink")
        c.dot(4, 6, "u_br")
        # Right card (red)
        c.rect(9, 4, 13, 9, "r_mid", "ink")
        c.dot(11, 6, "r_br")
        # Center gold foil pack
        c.rect(5, 2, 10, 9, "gold_hi", "ink")
        c.rect(6, 4, 9, 7, "gold")
        c.dot(7, 3, "white")
        return c

    def station_puzzles():
        c = PixelCanvas(16, 16, "none")
        # Puzzle board stand with luminous cyan/gold checkered glyph & lightning mark
        c.rect(2, 3, 13, 13, "panel", "ink")
        c.rect(3, 4, 12, 12, "b_dk")
        # Crisp 2x2 puzzle tile motif
        c.rect(4, 5, 7, 8, "u_hi")
        c.rect(8, 5, 11, 8, "gold_hi")
        c.rect(4, 9, 7, 11, "gold_lo")
        c.rect(8, 9, 11, 11, "teal_hi")
        # Center spark diamond
        c.dot(7, 8, "white")
        c.dot(8, 8, "white")
        c.line(4, 14, 11, 14, "gold_hi")
        return c

    return [
        ("station_limited", station_limited),
        ("station_puzzles", station_puzzles),
    ]
