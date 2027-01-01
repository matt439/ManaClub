"""Wave 7B card art builders (signposts, curve balance, v3.0 completion) for ManaClub's demo pack."""

from __future__ import annotations

from typing import Callable

from .canvas import PixelCanvas


def make_v4_card_art(canvas_cls: type[PixelCanvas] = PixelCanvas) -> list[tuple[str, Callable[[], PixelCanvas]]]:
    # ---------------- 10 TWO-COLOR UNCOMMON SIGNPOSTS ----------------
    def scene_cloud_scribe():
        c = canvas_cls(48, 32)
        c.grad_v(["u_dk", "u_mid", "u_br", "w_br"], 0, 32)
        c.ellipse(2, 21, 22, 31, "cream")
        c.ellipse(26, 19, 46, 31, "w_br")
        c.poly([(22, 16), (4, 8), (11, 17), (19, 20)], "white", "u_dk")
        c.poly([(26, 16), (44, 8), (37, 17), (29, 20)], "white", "u_dk")
        c.ellipse(19, 10, 29, 22, "u_lo", "ink")
        c.dot(22, 14, "gold_hi")
        c.dot(26, 14, "gold_hi")
        c.line(29, 18, 41, 6, "gold_hi")
        c.dot(41, 6, "white")
        c.bevel_frame("w_br", "u_mid")
        return c

    def scene_dusk_cantor():
        c = canvas_cls(48, 32)
        c.grad_v(["b_void", "b_dk", "w_lo", "gold_lo"], 0, 26)
        c.rect(0, 26, 47, 31, "b_void")
        c.glow_ring(24, 12, 10, "w_hi", 1)
        c.poly([(16, 27), (19, 13), (29, 13), (32, 27)], "b_mid", "ink")
        c.poly([(20, 14), (24, 24), (28, 14)], "w_br", "gold_dk")
        c.ellipse(20, 6, 28, 13, "sk_pale_hi", "ink")
        c.ellipse(19, 4, 29, 9, "b_dk", "b_hi")
        c.ellipse(33, 6, 39, 12, "b_br", "white")
        c.dot(11, 9, "gold_hi")
        c.bevel_frame("w_hi", "b_void")
        return c

    def scene_dawn_marshal():
        c = canvas_cls(48, 32)
        c.grad_v(["r_dk", "r_mid", "gold_lo", "w_br"], 0, 26)
        c.rect(0, 26, 47, 31, "wd_lo")
        c.line(10, 26, 10, 5, "gold_hi", 2)
        c.poly([(10, 6), (22, 9), (10, 14)], "r_hi", "w_br")
        c.poly([(20, 27), (22, 13), (31, 13), (33, 27)], "steel_br", "ink")
        c.rect(22, 15, 31, 21, "r_mid", "gold_hi")
        c.ellipse(22, 6, 31, 13, "cream", "ink")
        c.poly([(25, 3), (31, 4), (29, 7)], "r_br")
        c.line(33, 23, 43, 8, "white", 2)
        c.bevel_frame("gold_hi", "r_dk")
        return c

    def scene_grove_herald():
        c = canvas_cls(48, 32)
        c.grad_v(["w_mid", "g_lo", "g_mid", "g_br"], 0, 26)
        c.rect(0, 26, 47, 31, "g_dk")
        c.poly([(15, 27), (18, 12), (28, 12), (31, 27)], "w_br", "g_dk")
        c.ellipse(19, 5, 27, 12, "sk2_hi", "ink")
        c.line(14, 15, 8, 5, "gold_hi", 2)
        c.ellipse(5, 3, 11, 9, "g_lime", "g_dk")
        c.line(36, 26, 36, 16, "wd_mid", 2)
        c.ellipse(32, 13, 36, 18, "g_hi", "g_dk")
        c.ellipse(36, 13, 40, 18, "g_lime", "g_dk")
        c.bevel_frame("g_lime", "w_dk")
        return c

    def scene_veil_sifter():
        c = canvas_cls(48, 32)
        c.grad_v(["bg", "u_void", "b_dk", "u_lo"], 0, 32)
        c.poly([(21, 15), (4, 6), (11, 17), (19, 20)], "b_mid", "u_br")
        c.poly([(27, 15), (44, 6), (37, 17), (29, 20)], "b_mid", "u_br")
        c.ellipse(19, 9, 29, 21, "b_void", "u_hi")
        c.dot(22, 14, "u_br")
        c.dot(26, 14, "u_br")
        for px, py in [(8, 22), (16, 26), (31, 25), (39, 21)]:
            c.rect(px, py, px + 4, py + 5, "cream", "u_dk")
            c.line(px + 1, py + 2, px + 3, py + 2, "b_mid")
        c.bevel_frame("u_hi", "b_void")
        return c

    def scene_storm_savant():
        c = canvas_cls(48, 32)
        c.grad_v(["u_void", "u_mid", "r_lo", "r_hi"], 0, 32)
        c.line(4, 24, 18, 7, "u_br", 2)
        c.line(44, 22, 30, 6, "r_core", 2)
        c.poly([(17, 27), (20, 13), (28, 13), (31, 27)], "u_dk", "r_br")
        c.ellipse(20, 6, 28, 13, "sk1_mid", "ink")
        c.poly([(19, 7), (24, 1), (29, 7)], "u_mid", "r_core")
        c.ellipse(21, 15, 27, 21, "r_core", "u_br")
        c.bevel_frame("r_br", "u_void")
        return c

    def scene_tidebloom_sage():
        c = canvas_cls(48, 32)
        c.grad_v(["u_dk", "u_mid", "g_lo", "g_mid"], 0, 26)
        c.rect(0, 26, 47, 31, "u_lo")
        c.line(10, 26, 10, 12, "g_hi", 2)
        c.ellipse(5, 8, 15, 16, "g_lime", "g_dk")
        c.line(38, 26, 38, 13, "teal_hi", 2)
        c.ellipse(33, 9, 43, 17, "u_br", "u_dk")
        c.poly([(17, 27), (20, 12), (28, 12), (31, 27)], "teal_dk", "ink")
        c.ellipse(20, 5, 28, 12, "sk2_mid", "ink")
        c.dot(24, 18, "g_lime")
        c.bevel_frame("teal_hi", "g_dk")
        return c

    def scene_cinder_zealot():
        c = canvas_cls(48, 32)
        c.grad_v(["b_void", "r_dk", "b_lo", "r_mid"], 0, 26)
        c.rect(0, 26, 47, 31, "b_void")
        c.ellipse(10, 6, 38, 28, "r_lo")
        c.poly([(16, 27), (19, 13), (29, 13), (32, 27)], "b_dk", "r_br")
        c.ellipse(20, 6, 28, 13, "r_hi", "ink")
        c.dot(22, 9, "r_core")
        c.dot(26, 9, "r_core")
        c.line(11, 18, 20, 16, "r_core", 2)
        c.ellipse(6, 13, 13, 20, "r_br", "white")
        c.line(37, 17, 28, 16, "b_br", 2)
        c.bevel_frame("r_hi", "b_void")
        return c

    def scene_briar_reclaimer():
        c = canvas_cls(48, 32)
        c.grad_v(["b_void", "bog_dk", "g_lo", "bog_hi"], 0, 25)
        c.rect(0, 25, 47, 31, "wd_dk")
        c.rect(31, 20, 39, 27, "st_lo", "ink")
        c.poly([(14, 27), (17, 12), (27, 12), (30, 27)], "bog_dk", "g_hi")
        c.ellipse(18, 5, 26, 12, "b_dk", "g_lime")
        c.dot(20, 8, "g_lime")
        c.dot(24, 8, "g_lime")
        c.line(10, 25, 19, 15, "g_hi", 2)
        c.line(34, 23, 27, 16, "b_br", 2)
        c.bevel_frame("g_hi", "b_void")
        return c

    def scene_pyreback_alpha():
        c = canvas_cls(48, 32)
        c.grad_v(["r_dk", "r_lo", "g_lo", "g_mid"], 0, 25)
        c.rect(0, 25, 47, 31, "wd_lo")
        c.poly([(8, 25), (12, 13), (26, 10), (37, 14), (40, 25), (34, 25), (31, 20), (19, 20), (16, 25)], "r_mid", "ink")
        c.poly([(14, 11), (18, 4), (24, 9), (28, 3), (33, 12)], "r_br", "r_core")
        c.ellipse(31, 11, 41, 19, "g_lo", "ink")
        c.line(39, 17, 45, 14, "bone_hi", 2)
        c.dot(36, 14, "r_core")
        c.bevel_frame("r_br", "g_dk")
        return c

    # ---------------- CURVE BALANCE & FINISHERS ----------------
    def scene_crypt_skirmisher():
        c = canvas_cls(48, 32)
        c.grad_v(["b_void", "b_dk", "b_lo", "st_dk"], 0, 26)
        c.rect(0, 26, 47, 31, "b_void")
        c.poly([(14, 26), (18, 12), (27, 12), (33, 26)], "b_mid", "ink")
        c.ellipse(19, 6, 27, 12, "b_dk", "b_br")
        c.line(26, 16, 42, 8, "steel_br", 2)
        c.dot(22, 9, "r_hi")
        c.dot(25, 9, "r_hi")
        c.bevel_frame("b_hi", "b_void")
        return c

    def scene_vault_brute():
        c = canvas_cls(48, 32)
        c.grad_v(["b_void", "st_dk", "b_dk", "st_lo"], 0, 26)
        c.rect(0, 26, 47, 31, "b_void")
        c.rect(12, 11, 36, 26, "st_mid", "ink")
        c.rect(16, 14, 32, 22, "b_lo", "b_br")
        c.ellipse(18, 5, 30, 13, "steel_hi", "ink")
        c.line(20, 9, 28, 9, "r_br", 2)
        c.rect(6, 14, 12, 24, "st_hi", "ink")
        c.bevel_frame("b_br", "b_void")
        return c

    def scene_tide_scholar():
        c = canvas_cls(48, 32)
        c.grad_v(["u_void", "u_dk", "u_mid", "u_br"], 0, 26)
        c.rect(0, 26, 47, 31, "u_dk")
        c.poly([(16, 27), (19, 13), (29, 13), (32, 27)], "u_lo", "ink")
        c.ellipse(20, 6, 28, 13, "sk1_hi", "ink")
        c.poly([(18, 7), (24, 2), (30, 7)], "u_hi", "u_br")
        c.rect(31, 14, 41, 23, "cream", "u_dk")
        c.line(33, 17, 39, 17, "u_mid")
        c.line(33, 20, 39, 20, "u_mid")
        c.bevel_frame("u_br", "u_void")
        return c

    def scene_dawn_seraph():
        c = canvas_cls(48, 32)
        c.grad_v(["u_mid", "w_mid", "gold_hi", "white"], 0, 26)
        c.rect(0, 26, 47, 31, "w_lo")
        c.poly([(20, 14), (4, 4), (9, 17), (19, 20)], "white", "gold_dk")
        c.poly([(28, 14), (44, 4), (39, 17), (29, 20)], "white", "gold_dk")
        c.poly([(18, 27), (20, 12), (28, 12), (30, 27)], "w_br", "gold_dk")
        c.ellipse(20, 5, 28, 12, "cream", "gold_dk")
        c.glow_ring(24, 8, 6, "gold_hi", 1)
        c.rect(21, 15, 27, 23, "gold_hi", "ink")
        c.bevel_frame("gold_hi", "w_dk")
        return c

    def scene_forge_hellion():
        c = canvas_cls(48, 32)
        c.grad_v(["r_dk", "r_lo", "r_mid", "r_hi"], 0, 26)
        c.rect(0, 26, 47, 31, "st_dk")
        c.poly([(6, 26), (12, 10), (27, 7), (40, 12), (42, 26), (34, 26), (31, 18), (18, 18), (14, 26)], "r_hi", "ink")
        c.poly([(15, 11), (20, 5), (27, 9), (33, 4), (36, 12)], "r_core", "r_br")
        c.dot(34, 15, "white")
        c.line(39, 19, 45, 15, "r_core", 2)
        c.bevel_frame("r_core", "r_dk")
        return c

    # ---------------- 3 COMMON COLORLESS GLUE ----------------
    def scene_brass_automaton():
        c = canvas_cls(48, 32)
        c.grad_v(["panel", "st_dk", "st_lo", "st_mid"], 0, 26)
        c.rect(0, 26, 47, 31, "st_dk")
        c.rect(16, 12, 32, 25, "gold_lo", "ink")
        c.rect(19, 5, 29, 12, "gold", "ink")
        c.dot(22, 8, "u_br")
        c.dot(26, 8, "u_br")
        c.rect(10, 14, 16, 22, "gold_dk", "ink")
        c.rect(32, 14, 38, 22, "gold_dk", "ink")
        c.ellipse(21, 16, 27, 22, "gold_hi", "ink")
        c.bevel_frame("steel_hi", "st_dk")
        return c

    def scene_gear_walker():
        c = canvas_cls(48, 32)
        c.grad_v(["bg2", "st_dk", "steel_dk", "st_lo"], 0, 26)
        c.rect(0, 26, 47, 31, "st_dk")
        c.glow_ring(24, 15, 9, "gold", 2)
        c.ellipse(17, 8, 31, 22, "st_hi", "ink")
        c.ellipse(20, 11, 28, 19, "gold_lo", "ink")
        c.dot(24, 15, "u_br")
        c.line(18, 21, 14, 28, "steel_br", 2)
        c.line(30, 21, 34, 28, "steel_br", 2)
        c.line(24, 22, 24, 28, "steel_hi", 2)
        c.bevel_frame("steel_br", "st_dk")
        return c

    def scene_trail_boots():
        c = canvas_cls(48, 32)
        c.grad_v(["u_dk", "panel_hi", "sand_lo", "sand_mid"], 0, 26)
        c.rect(0, 26, 47, 31, "wd_lo")
        c.poly([(11, 10), (19, 10), (19, 21), (26, 21), (26, 25), (11, 25)], "wd_mid", "ink")
        c.poly([(24, 8), (32, 8), (32, 19), (39, 19), (39, 23), (24, 23)], "wd_hi", "ink")
        c.line(3, 15, 10, 13, "gold_hi")
        c.line(4, 20, 10, 18, "white")
        c.line(16, 12, 22, 10, "gold_hi")
        c.bevel_frame("sand_hi", "wd_dk")
        return c

    # ---------------- V3.0 COLOR COMPLETION ----------------
    def scene_ember_command():
        c = canvas_cls(48, 32)
        c.grad_v(["r_dk", "r_lo", "r_mid", "gold_lo"], 0, 32)
        c.line(24, 28, 9, 8, "r_core", 2)
        c.line(24, 28, 24, 5, "white", 2)
        c.line(24, 28, 39, 8, "r_br", 2)
        for px, py, col in [(9, 8, "r_hi"), (24, 5, "r_core"), (39, 8, "gold_hi")]:
            c.ellipse(px - 3, py - 3, px + 3, py + 3, col, "r_dk")
        c.ellipse(19, 22, 29, 29, "r_br", "r_dk")
        c.bevel_frame("r_core", "r_dk")
        return c

    def scene_wild_recall():
        c = canvas_cls(48, 32)
        c.grad_v(["g_dk", "bog_dk", "g_lo", "g_mid"], 0, 26)
        c.rect(0, 26, 47, 31, "wd_lo")
        c.glow_ring(24, 17, 10, "g_lime", 1)
        c.line(24, 26, 24, 12, "wd_hi", 2)
        c.ellipse(16, 9, 24, 16, "g_hi", "g_dk")
        c.ellipse(24, 9, 32, 16, "g_lime", "g_dk")
        for sx, sy in [(10, 8), (38, 10), (14, 22), (35, 21)]:
            c.dot(sx, sy, "g_br")
        c.bevel_frame("g_lime", "g_dk")
        return c

    def scene_tide_chronicle():
        c = canvas_cls(48, 32)
        c.grad_v(["u_void", "u_dk", "u_lo", "teal_mid"], 0, 32)
        c.rect(10, 2, 38, 29, "u_br", "u_void")
        c.rect(8, 2, 40, 5, "steel_br", "ink")
        c.rect(8, 26, 40, 29, "steel_br", "ink")
        c.line(12, 12, 36, 12, "u_mid")
        c.line(12, 19, 36, 19, "u_mid")
        c.ellipse(20, 6, 28, 11, "u_mid", "white")
        c.line(14, 16, 34, 16, "u_dk", 2)
        c.poly([(17, 25), (24, 20), (31, 25)], "teal_hi", "u_dk")
        for py in (7, 14, 21):
            c.rect(4, py, 6, py + 3, "u_br", "ink")
        c.bevel_frame("u_br", "u_void")
        return c

    def scene_pyre_saga():
        c = canvas_cls(48, 32)
        c.grad_v(["r_dk", "r_lo", "r_mid", "r_hi"], 0, 32)
        c.rect(10, 2, 38, 29, "r_core", "r_dk")
        c.rect(8, 2, 40, 5, "r_hi", "ink")
        c.rect(8, 26, 40, 29, "r_hi", "ink")
        c.line(12, 12, 36, 12, "r_mid")
        c.line(12, 19, 36, 19, "r_mid")
        c.ellipse(21, 6, 27, 11, "r_hi", "r_dk")
        c.poly([(20, 18), (24, 13), (28, 18)], "r_mid", "r_dk")
        c.line(14, 23, 34, 23, "r_hi", 2)
        for py in (7, 14, 21):
            c.rect(4, py, 6, py + 3, "r_core", "ink")
        c.bevel_frame("r_core", "r_dk")
        return c

    def scene_dusk_siphon():
        c = canvas_cls(48, 32)
        c.grad_v(["b_void", "b_dk", "b_mid", "r_lo"], 0, 32)
        c.glow_ring(24, 16, 12, "b_br", 2)
        c.glow_ring(24, 16, 7, "r_hi", 2)
        c.ellipse(20, 12, 28, 20, "b_void", "b_br")
        c.line(4, 16, 18, 16, "b_br", 2)
        c.line(30, 16, 44, 16, "r_br", 2)
        c.dot(24, 16, "r_core")
        c.bevel_frame("b_br", "b_void")
        return c

    def scene_ash_fiend():
        c = canvas_cls(48, 32)
        c.grad_v(["b_void", "b_dk", "r_dk", "b_lo"], 0, 26)
        c.rect(0, 26, 47, 31, "b_void")
        c.poly([(11, 26), (14, 9), (24, 5), (34, 9), (37, 26)], "b_dk", "r_mid")
        c.poly([(14, 9), (10, 2), (18, 6)], "bone_hi", "ink")
        c.poly([(34, 9), (38, 2), (30, 6)], "bone_hi", "ink")
        c.dot(20, 13, "r_core")
        c.dot(28, 13, "r_core")
        c.line(18, 19, 30, 19, "r_hi", 2)
        c.bevel_frame("r_mid", "b_void")
        return c

    # ---------------- TRIBAL PAYOFFS & AURAS ----------------
    def scene_banner_knight():
        c = canvas_cls(48, 32)
        c.grad_v(["u_mid", "w_mid", "w_hi", "w_br"], 0, 26)
        c.rect(0, 26, 47, 31, "g_mid")
        c.line(11, 27, 11, 3, "gold_hi", 2)
        c.poly([(11, 4), (31, 7), (25, 11), (31, 15), (11, 15)], "gold_hi", "w_dk")
        c.poly([(21, 27), (23, 14), (32, 14), (34, 27)], "steel_br", "ink")
        c.ellipse(23, 7, 32, 14, "cream", "ink")
        c.line(25, 10, 30, 10, "ink")
        c.bevel_frame("gold_hi", "w_dk")
        return c

    def scene_spire_mentor():
        c = canvas_cls(48, 32)
        c.grad_v(["u_void", "u_dk", "u_lo", "u_hi"], 0, 26)
        c.rect(0, 26, 47, 31, "u_void")
        c.poly([(16, 27), (19, 12), (29, 12), (32, 27)], "u_mid", "u_br")
        c.ellipse(20, 5, 28, 12, "sk1_mid", "ink")
        c.poly([(17, 7), (24, 1), (31, 7)], "u_dk", "gold_hi")
        c.ellipse(31, 11, 39, 19, "u_br", "white")
        c.line(9, 25, 15, 10, "gold_hi", 2)
        c.dot(15, 9, "white")
        c.bevel_frame("u_br", "u_void")
        return c

    def scene_pack_howler():
        c = canvas_cls(48, 32)
        c.grad_v(["bg", "u_dk", "g_lo", "g_mid"], 0, 25)
        c.rect(0, 25, 47, 31, "g_dk")
        c.ellipse(31, 3, 41, 13, "cream")
        c.poly([(10, 25), (14, 13), (27, 11), (35, 16), (37, 25), (30, 25), (27, 19), (18, 19), (15, 25)], "st_mid", "ink")
        c.poly([(22, 12), (27, 5), (32, 9), (30, 14)], "st_hi", "ink")
        c.dot(28, 8, "gold_hi")
        c.line(18, 8, 14, 4, "g_lime")
        c.bevel_frame("g_hi", "g_dk")
        return c

    def scene_choir_warden():
        c = canvas_cls(48, 32)
        c.grad_v(["w_dk", "w_lo", "w_mid", "w_br"], 0, 26)
        c.rect(0, 26, 47, 31, "st_lo")
        c.rect(12, 4, 36, 22, "cream", "gold_dk")
        c.ellipse(19, 7, 29, 17, "gold_hi", "gold_dk")
        c.poly([(17, 27), (20, 14), (28, 14), (31, 27)], "w_br", "ink")
        c.ellipse(20, 7, 28, 14, "sk3_hi", "ink")
        c.line(24, 16, 24, 24, "gold_hi", 2)
        c.bevel_frame("w_br", "w_dk")
        return c

    def scene_ember_raider():
        c = canvas_cls(48, 32)
        c.grad_v(["r_dk", "r_lo", "r_hi", "r_br"], 0, 26)
        c.rect(0, 26, 47, 31, "r_dk")
        c.poly([(16, 26), (19, 12), (28, 12), (33, 26)], "r_mid", "ink")
        c.ellipse(19, 5, 28, 12, "sk2_mid", "ink")
        c.line(31, 14, 43, 6, "steel_br", 2)
        c.line(14, 18, 6, 13, "r_core", 2)
        c.bevel_frame("r_br", "r_dk")
        return c

    def scene_briar_mantle():
        c = canvas_cls(48, 32)
        c.grad_v(["g_dk", "g_lo", "g_mid", "g_lime"], 0, 32)
        c.poly([(10, 26), (16, 9), (24, 5), (32, 9), (38, 26), (30, 21), (24, 27), (18, 21)], "g_hi", "g_dk")
        c.ellipse(19, 10, 29, 20, "g_lime", "g_dk")
        c.dot(24, 15, "white")
        c.line(8, 12, 16, 15, "wd_mid", 2)
        c.line(40, 12, 32, 15, "wd_mid", 2)
        c.bevel_frame("g_lime", "g_dk")
        return c

    def scene_ember_mantle():
        c = canvas_cls(48, 32)
        c.grad_v(["r_dk", "r_lo", "r_hi", "r_core"], 0, 32)
        c.poly([(10, 26), (16, 9), (24, 5), (32, 9), (38, 26), (30, 21), (24, 27), (18, 21)], "r_hi", "r_dk")
        c.poly([(16, 22), (24, 9), (32, 22), (24, 19)], "r_core", "r_br")
        c.dot(24, 15, "white")
        c.bevel_frame("r_core", "r_dk")
        return c

    # ---------------- M10 SHOWCASE CARDS ----------------
    def scene_archivist_lectern():
        c = canvas_cls(48, 32)
        c.grad_v(["u_void", "panel", "st_dk", "wd_dk"], 0, 26)
        c.rect(0, 26, 47, 31, "wd_lo")
        c.rect(20, 18, 28, 27, "wd_mid", "ink")
        c.poly([(12, 14), (36, 14), (32, 21), (16, 21)], "wd_hi", "ink")
        c.rect(16, 11, 32, 17, "cream", "gold_dk")
        c.line(24, 11, 24, 17, "gold_lo")
        c.line(18, 13, 22, 13, "u_mid")
        c.line(26, 13, 30, 13, "u_mid")
        c.glow_ring(24, 7, 5, "u_br", 1)
        c.line(28, 13, 37, 5, "gold_hi", 2)
        c.dot(37, 5, "white")
        c.bevel_frame("steel_hi", "st_dk")
        return c

    def scene_sunseal_arbiter():
        c = canvas_cls(48, 32)
        c.grad_v(["w_dk", "w_lo", "w_mid", "gold_hi"], 0, 26)
        c.rect(0, 26, 47, 31, "st_lo")
        c.poly([(16, 27), (19, 12), (29, 12), (32, 27)], "w_br", "ink")
        c.ellipse(20, 5, 28, 12, "cream", "ink")
        c.glow_ring(24, 8, 7, "gold_hi", 2)
        c.poly([(10, 14), (17, 14), (18, 21), (13, 26), (9, 21)], "gold_hi", "gold_dk")
        c.dot(13, 19, "white")
        c.line(31, 14, 38, 14, "steel_br", 2)
        c.line(35, 10, 35, 24, "gold_hi", 2)
        c.bevel_frame("gold_hi", "w_dk")
        return c

    def scene_slaghide_warden():
        c = canvas_cls(48, 32)
        c.grad_v(["r_dk", "r_lo", "st_dk", "r_mid"], 0, 26)
        c.rect(0, 26, 47, 31, "st_dk")
        c.glow_ring(24, 15, 12, "r_br", 2)
        c.poly([(15, 27), (18, 12), (30, 12), (33, 27)], "st_mid", "ink")
        c.line(18, 16, 30, 22, "r_hi", 2)
        c.line(30, 16, 18, 22, "r_br", 2)
        c.ellipse(19, 5, 29, 13, "st_hi", "ink")
        c.dot(22, 9, "r_core")
        c.dot(26, 9, "r_core")
        c.ellipse(10, 12, 16, 19, "r_hi", "ink")
        c.ellipse(32, 12, 38, 19, "r_hi", "ink")
        c.bevel_frame("r_br", "r_dk")
        return c

    def scene_solar_muster():
        c = canvas_cls(48, 32)
        c.grad_v(["u_mid", "w_mid", "gold_hi", "white"], 0, 24)
        c.rect(0, 24, 47, 31, "sand_lo")
        c.ellipse(13, 2, 35, 20, "gold_hi")
        c.ellipse(17, 6, 31, 18, "white")
        for sx in (9, 18, 27, 36):
            c.rect(sx, 17, sx + 4, 27, "cream", "ink")
            c.ellipse(sx, 13, sx + 4, 17, "sk2_mid", "ink")
            c.line(sx + 5, 10, sx + 5, 25, "gold_hi")
        c.line(24, 4, 24, 14, "gold")
        c.bevel_frame("gold_hi", "w_dk")
        return c

    def scene_cinderfall_scout():
        c = canvas_cls(48, 32)
        c.grad_v(["r_dk", "sky_plum", "r_lo", "r_hi"], 0, 25)
        c.rect(0, 25, 47, 31, "st_dk")
        # Falling glowing stones
        c.poly([(6, 6), (11, 5), (10, 11), (5, 10)], "st_mid", "r_br")
        c.poly([(36, 4), (42, 6), (40, 12), (35, 10)], "st_hi", "r_core")
        c.line(9, 12, 13, 19, "r_core")
        c.line(37, 13, 33, 20, "r_br")
        # Leaping scout
        c.poly([(19, 25), (22, 13), (29, 14), (27, 25)], "r_mid", "ink")
        c.ellipse(21, 7, 28, 13, "sk1_mid", "ink")
        c.poly([(22, 11), (13, 15), (16, 18), (23, 15)], "r_br", "r_dk")
        c.dot(14, 19, "r_core")
        c.dot(34, 23, "r_hi")
        c.bevel_frame("r_core", "r_dk")
        return c

    return [
        ("demo_cloud_scribe", scene_cloud_scribe),
        ("demo_dusk_cantor", scene_dusk_cantor),
        ("demo_dawn_marshal", scene_dawn_marshal),
        ("demo_grove_herald", scene_grove_herald),
        ("demo_veil_sifter", scene_veil_sifter),
        ("demo_storm_savant", scene_storm_savant),
        ("demo_tidebloom_sage", scene_tidebloom_sage),
        ("demo_cinder_zealot", scene_cinder_zealot),
        ("demo_briar_reclaimer", scene_briar_reclaimer),
        ("demo_pyreback_alpha", scene_pyreback_alpha),
        ("demo_crypt_skirmisher", scene_crypt_skirmisher),
        ("demo_vault_brute", scene_vault_brute),
        ("demo_tide_scholar", scene_tide_scholar),
        ("demo_dawn_seraph", scene_dawn_seraph),
        ("demo_forge_hellion", scene_forge_hellion),
        ("demo_brass_automaton", scene_brass_automaton),
        ("demo_gear_walker", scene_gear_walker),
        ("demo_trail_boots", scene_trail_boots),
        ("demo_ember_command", scene_ember_command),
        ("demo_wild_recall", scene_wild_recall),
        ("demo_tide_chronicle", scene_tide_chronicle),
        ("demo_pyre_saga", scene_pyre_saga),
        ("demo_dusk_siphon", scene_dusk_siphon),
        ("demo_ash_fiend", scene_ash_fiend),
        ("demo_banner_knight", scene_banner_knight),
        ("demo_spire_mentor", scene_spire_mentor),
        ("demo_pack_howler", scene_pack_howler),
        ("demo_choir_warden", scene_choir_warden),
        ("demo_ember_raider", scene_ember_raider),
        ("demo_briar_mantle", scene_briar_mantle),
        ("demo_ember_mantle", scene_ember_mantle),
        ("demo_archivist_lectern", scene_archivist_lectern),
        ("demo_sunseal_arbiter", scene_sunseal_arbiter),
        ("demo_slaghide_warden", scene_slaghide_warden),
        ("demo_solar_muster", scene_solar_muster),
        ("demo_cinderfall_scout", scene_cinderfall_scout),
    ]
