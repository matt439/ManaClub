"""Spritesheet builders, dynamic tight packing, and JSON export for ManaClub's demo pack."""

from __future__ import annotations

import json
import math
from dataclasses import dataclass
from pathlib import Path
from typing import Callable, Sequence

from PIL import Image

from .canvas import PixelCanvas, save_indexed_png
from .card_art_v1 import make_v1_card_art
from .card_art_v2 import make_v2_card_art
from .card_art_v25 import make_v25_card_art
from .card_art_v3 import make_v3_card_art
from .card_art_v4 import make_v4_card_art
from .card_art_v45 import make_v45_card_art
from .card_art_v5 import make_v5_card_art
from .palette import ART_DIR, color

SpriteBuilder = Callable[[], PixelCanvas]


@dataclass(frozen=True)
class SheetSpec:
    name: str
    cols: int
    fw: int
    fh: int
    transparent: bool
    items_fn: Callable[[], list[tuple[str, SpriteBuilder]]]


def base_portrait(
    bg_top: str,
    bg_bot: str,
    skin: str,
    skin_lo: str,
    coat: str,
    trim: str,
    hair: str,
    hair_hi: str,
    eyes: str = "ink",
    smile: bool = True,
) -> PixelCanvas:
    c = PixelCanvas(32, 32)
    c.grad_v([bg_top, bg_top, bg_bot], 0, 32, dither=False)
    # Soft dusk horizontal band behind shoulders
    c.line(0, 21, 31, 21, bg_bot)
    for x in range(0, 32, 2):
        c.dot(x, 20, bg_bot)
    # Shoulders & coat
    c.poly([(5, 31), (7, 22), (25, 22), (27, 31)], coat, "ink")
    c.line(12, 23, 16, 27, trim, 2)
    c.line(20, 23, 16, 27, trim, 2)
    c.rect(14, 24, 18, 30, "cream")
    # Neck
    c.rect(14, 19, 18, 24, skin_lo)
    # Head
    c.ellipse(10, 7, 22, 21, skin, "ink")
    c.line(13, 20, 19, 20, skin_lo)
    # Expressive compact pixel eyes (lash line + white corner + colored iris)
    c.line(12, 13, 14, 13, "ink")
    c.line(18, 13, 20, 13, "ink")
    c.dot(12, 14, "white")
    c.dot(13, 14, eyes)
    c.dot(14, 14, eyes)
    c.dot(18, 14, eyes)
    c.dot(19, 14, eyes)
    c.dot(20, 14, "white")
    # Nose subtle shadow
    c.dot(16, 16, skin_lo)
    # Brows
    c.line(12, 11, 14, 11, hair)
    c.line(18, 11, 20, 11, hair)
    # Mouth
    if smile:
        c.line(14, 18, 18, 18, skin_lo)
        c.dot(14, 17, skin_lo)
        c.dot(18, 17, skin_lo)
    else:
        c.line(14, 18, 18, 18, skin_lo)
    # Basic hair cap
    c.poly([(9, 13), (9, 7), (15, 4), (21, 6), (23, 13), (21, 9), (14, 9), (11, 11)], hair, "ink")
    c.line(12, 6, 19, 6, hair_hi)
    return c


def npc_rowan() -> PixelCanvas:
    c = base_portrait("panel", "gold_lo", "sk1_mid", "sk1_lo", "u_dk", "gold", "hr_br_lo", "hr_br_hi", smile=True)
    # Brass badge pin
    c.dot(10, 26, "gold_hi")
    c.dot(11, 26, "gold")
    c.bevel_frame("gold", "ink")
    return c


def npc_bren() -> PixelCanvas:
    c = base_portrait("r_dk", "r_mid", "sk2_mid", "sk2_lo", "r_lo", "gold", "hr_aub_lo", "hr_aub_hi", smile=True)
    # Spiky hair
    c.poly([(9, 7), (12, 3), (15, 6), (18, 2), (21, 6), (24, 4), (22, 9)], "hr_aub_hi", "ink")
    # Red scarf
    c.rect(10, 21, 22, 24, "r_hi", "r_dk")
    # Brass goggles on forehead
    c.rect(11, 7, 15, 10, "gold_hi", "ink")
    c.rect(17, 7, 21, 10, "gold_hi", "ink")
    c.rect(12, 8, 14, 9, "u_br")
    c.rect(18, 8, 20, 9, "u_br")
    c.bevel_frame("r_hi", "r_dk")
    return c


def npc_mira() -> PixelCanvas:
    c = base_portrait("u_dk", "u_mid", "sk1_hi", "sk1_mid", "u_lo", "cream", "teal_dk", "teal_hi", eyes="u_mid", smile=False)
    # Bob-cut framing head
    c.poly([(8, 10), (10, 9), (10, 20), (8, 19)], "teal_dk", "ink")
    c.poly([(22, 9), (24, 10), (24, 19), (22, 20)], "teal_dk", "ink")
    # Delicate wire glasses
    c.line(11, 12, 15, 12, "gold_hi")
    c.line(17, 12, 21, 12, "gold_hi")
    c.line(15, 14, 17, 14, "gold_hi")
    c.line(11, 16, 15, 16, "gold")
    c.line(17, 16, 21, 16, "gold")
    c.dot(11, 14, "gold_hi")
    c.dot(21, 14, "gold_hi")
    c.bevel_frame("u_br", "u_void")
    return c


def npc_kestrel() -> PixelCanvas:
    c = base_portrait("g_dk", "g_mid", "sk2_hi", "sk2_mid", "wd_lo", "g_hi", "hr_bl_lo", "hr_bl_hi", eyes="g_dk", smile=True)
    # Braid on right shoulder
    c.line(22, 13, 23, 25, "hr_bl_hi", 2)
    c.line(22, 13, 23, 25, "hr_bl_lo", 1)
    # Feathered cap
    c.poly([(8, 9), (16, 4), (24, 8), (22, 10), (10, 10)], "g_lo", "ink")
    c.line(21, 7, 26, 2, "gold_hi")
    c.dot(26, 2, "white")
    c.bevel_frame("g_hi", "g_dk")
    return c


def npc_orrin() -> PixelCanvas:
    c = base_portrait("st_dk", "r_lo", "sk3_hi", "sk3_mid", "st_lo", "r_hi", "hr_sl_lo", "hr_sl_hi", smile=False)
    # Broad steel pauldrons
    c.ellipse(3, 21, 12, 29, "steel_hi", "ink")
    c.ellipse(20, 21, 29, 29, "steel_hi", "ink")
    # Trimmed gray beard
    c.poly([(10, 16), (13, 23), (19, 23), (22, 16), (19, 19), (13, 19)], "hr_sl_hi", "ink")
    c.line(13, 17, 19, 17, "hr_sl_lo")
    c.bevel_frame("r_hi", "ink")
    return c


def npc_sable() -> PixelCanvas:
    c = base_portrait("b_void", "bog_mid", "sk1_mid", "sk1_lo", "bog_dk", "g_hi", "b_lo", "b_hi", eyes="g_br", smile=False)
    # Hooded cloak silhouette
    c.poly([(7, 23), (8, 7), (16, 3), (24, 7), (25, 23), (22, 12), (16, 8), (10, 12)], "b_dk", "b_hi")
    # Bone brooch
    c.ellipse(15, 23, 17, 26, "bone_hi")
    c.bevel_frame("b_hi", "b_void")
    return c


def npc_lyra() -> PixelCanvas:
    c = base_portrait("w_lo", "w_mid", "sk1_hi", "sk1_mid", "cream", "gold", "hr_bl_lo", "hr_bl_hi", eyes="u_mid", smile=True)
    # Soft flowing blonde hair locks
    c.poly([(8, 10), (10, 9), (10, 23), (7, 25), (7, 15)], "hr_bl_hi", "ink")
    c.poly([(22, 9), (24, 10), (25, 15), (25, 25), (22, 23)], "hr_bl_hi", "ink")
    # Starlight circlet
    c.line(10, 8, 22, 8, "gold_hi")
    c.dot(16, 7, "white")
    c.dot(16, 8, "u_br")
    c.bevel_frame("w_br", "w_lo")
    return c


def npc_toren() -> PixelCanvas:
    c = base_portrait("u_void", "teal_mid", "sk3_mid", "sk3_lo", "u_dk", "gold_hi", "ink", "panel_hi", eyes="ink", smile=True)
    # Curly dark hair crown
    for hx in (10, 13, 16, 19, 22):
        c.ellipse(hx - 2, 5, hx + 2, 9, "ink")
    # High sea-coat collar & brass compass pendant
    c.rect(8, 21, 12, 26, "u_lo", "gold")
    c.rect(20, 21, 24, 26, "u_lo", "gold")
    c.ellipse(14, 25, 18, 29, "gold_hi", "gold_dk")
    c.dot(16, 27, "u_mid")
    # Eyepatch strap
    c.line(9, 10, 22, 15, "ink")
    c.rect(11, 12, 15, 16, "ink")
    c.bevel_frame("teal_hi", "u_void")
    return c


def npc_vesper() -> PixelCanvas:
    c = base_portrait("b_void", "u_dk", "sk_pale_hi", "sk_pale_mid", "b_dk", "b_br", "hr_sl_lo", "hr_sl_hi", eyes="b_br", smile=False)
    c.stars(707, 6, 12)
    # Swept silver hair
    c.poly([(8, 12), (9, 5), (17, 3), (24, 8), (22, 10), (14, 8)], "hr_sl_hi", "ink")
    # Monocle glint on right eye
    c.ellipse(17, 12, 21, 16, None, "gold_hi")
    c.dot(19, 13, "white")
    c.line(21, 16, 22, 22, "gold")
    # High collar
    c.poly([(6, 22), (12, 19), (12, 27), (6, 27)], "b_lo", "b_br")
    c.poly([(26, 22), (20, 19), (20, 27), (26, 27)], "b_lo", "b_br")
    c.bevel_frame("b_br", "b_void")
    return c


def npc_aurelius() -> PixelCanvas:
    c = base_portrait("r_dk", "gold_lo", "sk3_hi", "sk3_mid", "r_mid", "gold_hi", "hr_sl_lo", "cream", eyes="gold_hi", smile=True)
    # Regal white-gold beard
    c.poly([(10, 17), (14, 24), (18, 24), (22, 17), (19, 19), (13, 19)], "cream", "ink")
    # Ornate golden crown
    c.poly([(9, 9), (9, 4), (12, 7), (16, 2), (20, 7), (23, 4), (23, 9)], "gold_hi", "gold_dk")
    c.dot(16, 5, "r_br")
    c.dot(12, 7, "u_br")
    c.dot(20, 7, "u_br")
    # Mantle shoulder trim
    c.rect(5, 22, 10, 27, "gold_hi", "gold_dk")
    c.rect(22, 22, 27, 27, "gold_hi", "gold_dk")
    c.bevel_frame("gold_hi", "r_dk")
    return c


PORTRAIT_LIST: list[tuple[str, Callable[[], PixelCanvas]]] = [
    ("npc_rowan", npc_rowan),
    ("npc_bren", npc_bren),
    ("npc_mira", npc_mira),
    ("npc_kestrel", npc_kestrel),
    ("npc_orrin", npc_orrin),
    ("npc_sable", npc_sable),
    ("npc_lyra", npc_lyra),
    ("npc_toren", npc_toren),
    ("npc_vesper", npc_vesper),
    ("npc_aurelius", npc_aurelius),
]


# ---------------------------------------------------------------------------
# 4 Club Badges (24x24 px each, 4x1 grid, crisp crests on transparent bg)
# ---------------------------------------------------------------------------
def badge_founders() -> PixelCanvas:
    c = PixelCanvas(24, 24, "none")
    # Heater shield outline & gold rim
    c.poly([(3, 2), (20, 2), (20, 13), (11, 21), (3, 13)], "gold_hi", "ink")
    c.poly([(5, 4), (18, 4), (18, 12), (11, 19), (5, 12)], "panel", "gold_dk")
    # Radiant sunburst star + crossed card diamond
    c.poly([(11, 6), (15, 11), (11, 16), (7, 11)], "gold")
    c.poly([(11, 8), (13, 11), (11, 14), (9, 11)], "white")
    c.dot(11, 5, "gold_hi")
    c.dot(6, 11, "gold_hi")
    c.dot(16, 11, "gold_hi")
    return c


def badge_verdant() -> PixelCanvas:
    c = PixelCanvas(24, 24, "none")
    # Leaf-shaped emerald & bronze crest
    c.poly([(11, 2), (19, 6), (20, 14), (11, 21), (3, 14), (4, 6)], "gold_lo", "ink")
    c.poly([(11, 4), (17, 7), (18, 13), (11, 19), (5, 13), (6, 7)], "g_lo", "g_br")
    # Sprouting golden stem with crisp angled leaves
    c.line(11, 17, 11, 9, "gold_hi", 2)
    c.poly([(11, 13), (6, 9), (8, 7), (11, 10)], "g_lime", "g_dk")
    c.poly([(12, 13), (17, 9), (15, 7), (12, 10)], "g_hi", "g_dk")
    c.dot(11, 6, "w_br")
    return c


def badge_spire() -> PixelCanvas:
    c = PixelCanvas(24, 24, "none")
    # Faceted cerulean & silver crystal diamond
    c.poly([(11, 1), (21, 11), (11, 22), (2, 11)], "steel_br", "ink")
    c.poly([(11, 3), (19, 11), (11, 20), (4, 11)], "u_mid", "u_void")
    # Facet highlight
    c.poly([(11, 3), (11, 11), (4, 11)], "u_hi")
    c.poly([(11, 11), (19, 11), (11, 20)], "u_dk")
    # Glowing frost-star core
    c.line(11, 6, 11, 17, "white")
    c.line(6, 11, 16, 11, "white")
    c.dot(11, 11, "u_br")
    return c


def badge_citadel() -> PixelCanvas:
    c = PixelCanvas(24, 24, "none")
    # Octagonal royal crimson & gold medallion with crown top
    c.poly([(7, 4), (16, 4), (21, 9), (21, 16), (16, 21), (7, 21), (2, 16), (2, 9)], "gold_hi", "ink")
    c.poly([(8, 6), (15, 6), (19, 10), (19, 15), (15, 19), (8, 19), (4, 15), (4, 10)], "r_lo", "gold_dk")
    # Crown crest atop medallion
    c.poly([(6, 5), (6, 1), (9, 3), (11, 1), (14, 3), (17, 1), (17, 5)], "gold_hi", "ink")
    # Tapered crossed blades + center gem
    c.line(7, 9, 16, 17, "cream", 2)
    c.line(16, 9, 7, 17, "cream", 2)
    c.dot(6, 8, "white")
    c.dot(17, 8, "white")
    c.line(7, 16, 9, 18, "gold")
    c.line(14, 18, 16, 16, "gold")
    c.ellipse(9, 10, 14, 15, "gold_hi", "r_dk")
    c.dot(11, 12, "white")
    return c


BADGE_LIST: list[tuple[str, Callable[[], PixelCanvas]]] = [
    ("badge_founders", badge_founders),
    ("badge_verdant", badge_verdant),
    ("badge_spire", badge_spire),
    ("badge_citadel", badge_citadel),
]


def make_v2_portraits(canvas_cls: type[PixelCanvas] = PixelCanvas) -> list[tuple[str, Callable]]:
    def portrait(bg_top, bg_bot, coat, hair, skin, trim, accent, helm=False):
        def draw():
            c = canvas_cls(32, 32)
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

    def rival_talia():
        c = base_portrait(
            "r_dk", "gold_dk", "sk2_hi", "sk2_mid",
            "r_mid", "gold_hi", "hr_aub_lo", "hr_aub_hi",
            eyes="u_br", smile=True,
        )
        # High ponytail and gold headband for the circuit rival.
        c.poly([(21, 7), (26, 4), (28, 12), (25, 19), (22, 11)], "hr_aub_hi", "ink")
        c.line(10, 8, 22, 8, "gold_hi")
        c.dot(16, 8, "r_br")
        # Crimson scarf collar with brass clasp.
        c.rect(10, 21, 22, 24, "r_hi", "r_dk")
        c.dot(16, 23, "gold_hi")
        c.bevel_frame("gold_hi", "r_dk")
        return c

    return [
        ("npc_corin", portrait("u_void", "b_dk", "u_lo", "steel_hi", "cream_lo", "steel_br", "u_br", False)),
        ("npc_nyx", portrait("b_void", "b_lo", "b_dk", "b_br", "bone", "b_hi", "r_br", False)),
        ("npc_malrik", portrait("b_void", "ink", "b_lo", "st_hi", "bone", "gold", "b_br", True)),
        ("npc_hela", portrait("w_dk", "panel", "w_mid", "gold_hi", "cream_lo", "steel_br", "gold_hi", True)),
        ("npc_bram", portrait("r_dk", "wd_dk", "st_lo", "r_hi", "cream_lo", "gold_lo", "gold_hi", False)),
        ("npc_solara", portrait("r_lo", "gold_dk", "r_mid", "gold_hi", "cream", "gold_hi", "white", True)),
        ("npc_celeste", portrait("u_void", "u_mid", "u_dk", "hr_sl_hi", "sk_pale_hi", "u_br", "gold_hi", False)),
        ("npc_vorn", portrait("st_dk", "bog_dk", "st_lo", "hr_br_lo", "sk2_mid", "steel_br", "g_lime", True)),
        ("rival_talia", rival_talia),
    ]


def make_v2_badges(canvas_cls: type[PixelCanvas] = PixelCanvas) -> list[tuple[str, Callable]]:
    def badge_vault():
        c = canvas_cls(24, 24, "none")
        c.poly([(11, 2), (20, 7), (19, 17), (11, 22), (4, 17), (3, 7)], "b_hi", "ink")
        c.poly([(11, 4), (18, 8), (17, 16), (11, 20), (6, 16), (5, 8)], "b_dk", "b_br")
        c.ellipse(8, 8, 15, 16, "u_br", "ink")
        c.rect(10, 11, 13, 14, "b_void")
        c.dot(11, 9, "white")
        return c

    def badge_bastion():
        c = canvas_cls(24, 24, "none")
        c.poly([(3, 3), (20, 3), (21, 13), (12, 22), (2, 13)], "gold_hi", "ink")
        c.poly([(5, 5), (18, 5), (19, 12), (12, 19), (4, 12)], "r_mid", "gold_dk")
        c.rect(8, 9, 15, 15, "gold_hi", "ink")
        c.line(12, 6, 12, 17, "white", 2)
        c.line(7, 12, 16, 12, "white", 2)
        return c

    return [("badge_vault", badge_vault), ("badge_bastion", badge_bastion)]


def make_overworld_sprites(canvas_cls: type[PixelCanvas] = PixelCanvas) -> list[tuple[str, Callable]]:
    def char_sprite(body, accent, hair, skin, direction="down", step=0):
        def draw():
            c = canvas_cls(16, 16, "none")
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
            c = canvas_cls(16, 16, "none")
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


def make_v25_hub_stations(canvas_cls: type[PixelCanvas] = PixelCanvas) -> list[tuple[str, Callable]]:
    def station_limited():
        c = canvas_cls(16, 16, "none")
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
        c = canvas_cls(16, 16, "none")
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


def make_v3_hub_stations(canvas_cls: type[PixelCanvas] = PixelCanvas) -> list[tuple[str, Callable]]:
    def station_bounties():
        c = canvas_cls(16, 16, "none")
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
        c = canvas_cls(16, 16, "none")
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


def make_v5_hub_stations(canvas_cls: type[PixelCanvas] = PixelCanvas) -> list[tuple[str, Callable]]:
    def station_spire():
        c = canvas_cls(16, 16, "none")
        # Stone base pedestal (symmetric, x=2..13)
        c.rect(2, 12, 13, 14, "st_dk", "ink")
        c.rect(3, 12, 12, 13, "st_hi")
        # Stepped crystalline obelisk tower rising into gold-ringed collar
        c.rect(5, 8, 10, 12, "u_mid", "ink")
        c.rect(6, 9, 7, 11, "u_hi")
        c.rect(8, 9, 9, 11, "u_dk")
        c.line(4, 8, 11, 8, "gold_hi")
        c.dot(4, 7, "gold")
        c.dot(11, 7, "gold")
        # Floating luminous symmetric spire crystal crown (x=5..10, y=1..6)
        c.poly([(7, 1), (8, 1), (10, 3), (10, 4), (8, 6), (7, 6), (5, 4), (5, 3)], "u_br", "u_void")
        c.rect(7, 2, 8, 5, "u_hi")
        c.dot(7, 2, "white")
        c.dot(8, 3, "white")
        c.dot(2, 5, "b_br")
        c.dot(13, 4, "gold_hi")
        return c

    return [("station_spire", station_spire)]


def _all_card_art() -> list[tuple[str, SpriteBuilder]]:
    return (
        make_v1_card_art()
        + make_v2_card_art(PixelCanvas)
        + make_v25_card_art(PixelCanvas)
        + make_v3_card_art(PixelCanvas)
        + make_v4_card_art(PixelCanvas)
        + make_v45_card_art(PixelCanvas)
        + make_v5_card_art(PixelCanvas)
    )


def _all_portraits() -> list[tuple[str, SpriteBuilder]]:
    return list(PORTRAIT_LIST) + make_v2_portraits(PixelCanvas)


def _all_badges() -> list[tuple[str, SpriteBuilder]]:
    return list(BADGE_LIST) + make_v2_badges(PixelCanvas)


def _all_overworld() -> list[tuple[str, SpriteBuilder]]:
    return (
        make_overworld_sprites(PixelCanvas)
        + make_v25_hub_stations(PixelCanvas)
        + make_v3_hub_stations(PixelCanvas)
        + make_v5_hub_stations(PixelCanvas)
    )


SHEET_SPECS: dict[str, SheetSpec] = {
    "card_art": SheetSpec("card_art", cols=10, fw=48, fh=32, transparent=False, items_fn=_all_card_art),
    "portraits": SheetSpec("portraits", cols=4, fw=32, fh=32, transparent=False, items_fn=_all_portraits),
    "badges": SheetSpec("badges", cols=6, fw=24, fh=24, transparent=True, items_fn=_all_badges),
    "overworld": SheetSpec("overworld", cols=8, fw=16, fh=16, transparent=True, items_fn=_all_overworld),
}


def write_spritesheet_json(
    path: Path,
    entries: Sequence[tuple[str, int, int, int, int]],
) -> None:
    """Write Labrador spritesheet JSON only when its logical content changes."""
    payload = {
        "sprite_frames": [
            {
                "name": name,
                "position": {"x": x, "y": y},
                "size": {"w": w, "h": h},
            }
            for (name, x, y, w, h) in entries
        ],
        "animation_strips": [],
    }
    if path.exists():
        try:
            existing = json.loads(path.read_text(encoding="utf-8"))
        except json.JSONDecodeError:
            existing = None
        if existing == payload:
            return
    path.write_text(json.dumps(payload, indent=2) + "\n", encoding="utf-8")


def build_spritesheet(
    items: Sequence[tuple[str, SpriteBuilder]],
    cols: int,
    fw: int,
    fh: int,
    png_path: Path,
    json_path: Path,
    transparent: bool = False,
    rows: int | None = None,
) -> tuple[int, int, int, int, str]:
    """Pack frames tightly into a grid and emit an 8-bit paletted PNG (mode 'P')."""
    if not items:
        raise ValueError(f"{png_path.name}: cannot build spritesheet from empty item list")
    if cols <= 0:
        raise ValueError(f"{png_path.name}: cols must be positive, got {cols}")
    effective_cols = cols if rows is not None else max(1, min(cols, len(items)))
    effective_rows = rows if rows is not None else math.ceil(len(items) / effective_cols)
    if len(items) > effective_cols * effective_rows:
        raise ValueError(
            f"{png_path.name}: {len(items)} items exceed grid {effective_cols}x{effective_rows}"
        )

    bg_fill = (0, 0, 0, 0) if transparent else color("bg")
    sheet = Image.new("RGBA", (effective_cols * fw, effective_rows * fh), bg_fill)
    entries: list[tuple[str, int, int, int, int]] = []
    for idx, (name, fn) in enumerate(items):
        gx = (idx % effective_cols) * fw
        gy = (idx // effective_cols) * fh
        frame = fn().img
        if frame.size != (fw, fh):
            raise ValueError(f"{name}: expected frame size {(fw, fh)}, got {frame.size}")
        sheet.paste(frame, (gx, gy))
        entries.append((name, gx, gy, fw, fh))

    w, h, n_colors = save_indexed_png(sheet, png_path, transparent=transparent)
    write_spritesheet_json(json_path, entries)
    with Image.open(png_path) as saved:
        mode = saved.mode
    return w, h, n_colors, len(entries), mode


def generate_sheets(
    selected: Sequence[str] | None = None,
    art_dir: Path = ART_DIR,
) -> list[tuple[str, int, int, str, int, int]]:
    """Generate all (or selected) demo spritesheets as <=256-color paletted PNGs."""
    art_dir.mkdir(parents=True, exist_ok=True)
    names = list(selected) if selected is not None else list(SHEET_SPECS)
    results: list[tuple[str, int, int, str, int, int]] = []
    for name in names:
        spec = SHEET_SPECS[name]
        w, h, n_colors, n_frames, mode = build_spritesheet(
            spec.items_fn(),
            cols=spec.cols,
            fw=spec.fw,
            fh=spec.fh,
            png_path=art_dir / f"{spec.name}.png",
            json_path=art_dir / f"{spec.name}.json",
            transparent=spec.transparent,
        )
        results.append((spec.name, w, h, mode, n_colors, n_frames))
    return results
