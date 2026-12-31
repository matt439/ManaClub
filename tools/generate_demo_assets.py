#!/usr/bin/env python3
"""Reproducible 256-color pixel-art and seamless-looping chiptune generator
for ManaClub's original demo pack (content/packs/demo/).

Outputs:
  content/packs/demo/art/card_art.png   (384x224, 8x7 grid of 48x32 frames, <=256 colors)
  content/packs/demo/art/card_art.json  (Labrador spritesheet JSON)
  content/packs/demo/art/portraits.png  (160x64,  5x2 grid of 32x32 frames, <=256 colors)
  content/packs/demo/art/portraits.json (Labrador spritesheet JSON)
  content/packs/demo/art/badges.png     (96x24,   4x1 grid of 24x24 frames, <=256 colors)
  content/packs/demo/art/badges.json    (Labrador spritesheet JSON)
  content/packs/demo/audio/club_bgm.ogg (~24s, 22050 Hz mono, libvorbis q=3)
  content/packs/demo/audio/duel_bgm.ogg (~24s, 22050 Hz mono, libvorbis q=3)

Zero external franchise IP. Requires Pillow and ffmpeg (with libvorbis).
"""

from __future__ import annotations

import json
import math
import random
import subprocess
import sys
import tempfile
import wave
from pathlib import Path
from typing import Callable, Iterable, Sequence

from PIL import Image, ImageDraw

REPO_ROOT = Path(__file__).resolve().parent.parent
DEMO_DIR = REPO_ROOT / "content" / "packs" / "demo"
ART_DIR = DEMO_DIR / "art"
AUDIO_DIR = DEMO_DIR / "audio"

# ---------------------------------------------------------------------------
# Retro Dusk 256 harmonized master palette (all RGB tuples, strictly <= 256)
# ---------------------------------------------------------------------------
def hex_rgb(value: str) -> tuple[int, int, int]:
    h = value.lstrip("#")
    return (int(h[0:2], 16), int(h[2:4], 16), int(h[4:6], 16))


def hex_rgba(value: str, a: int = 255) -> tuple[int, int, int, int]:
    r, g, b = hex_rgb(value)
    return (r, g, b, a)


PAL: dict[str, tuple[int, int, int, int]] = {
    # Transparency
    "none": (0, 0, 0, 0),
    # Core Retro Dusk UI ramps
    "ink": hex_rgba("0c0f17"),
    "bg": hex_rgba("141824"),
    "bg2": hex_rgba("1b2131"),
    "panel": hex_rgba("22293b"),
    "panel_hi": hex_rgba("323d56"),
    "steel_dk": hex_rgba("44506a"),
    "border": hex_rgba("687a9c"),
    "steel_hi": hex_rgba("94a8c8"),
    "steel_br": hex_rgba("c2cfe3"),
    # Gold / accent
    "gold_dk": hex_rgba("6e4714"),
    "gold_lo": hex_rgba("b57f24"),
    "gold": hex_rgba("f2c14e"),
    "gold_hi": hex_rgba("ffe388"),
    "cream_dk": hex_rgba("9d9686"),
    "cream_lo": hex_rgba("c9c2b2"),
    "cream": hex_rgba("f4f1ea"),
    "white": hex_rgba("fffdf8"),
    # White mana / sunlit ivory
    "w_dk": hex_rgba("4b3d24"),
    "w_lo": hex_rgba("8c723e"),
    "w_mid": hex_rgba("c7a762"),
    "w_hi": hex_rgba("f2d588"),
    "w_br": hex_rgba("fff6dc"),
    # Blue mana / sky / frost
    "u_void": hex_rgba("0e1a2e"),
    "u_dk": hex_rgba("162b4d"),
    "u_lo": hex_rgba("1f4b7a"),
    "u_mid": hex_rgba("3476ad"),
    "u_hi": hex_rgba("62addf"),
    "u_br": hex_rgba("b0e6fa"),
    "teal_dk": hex_rgba("18424d"),
    "teal_mid": hex_rgba("2c7880"),
    "teal_hi": hex_rgba("56b5b3"),
    # Black mana / dusk / plum / bog
    "b_void": hex_rgba("120b1a"),
    "b_dk": hex_rgba("211430"),
    "b_lo": hex_rgba("3b2252"),
    "b_mid": hex_rgba("633a82"),
    "b_hi": hex_rgba("9662b5"),
    "b_br": hex_rgba("cfb0e6"),
    "bog_dk": hex_rgba("1c2621"),
    "bog_mid": hex_rgba("314539"),
    "bog_hi": hex_rgba("567a5c"),
    "bone_dk": hex_rgba("6f6966"),
    "bone": hex_rgba("bfb6aa"),
    "bone_hi": hex_rgba("e6dfd3"),
    # Red mana / ember / flame / forge
    "r_dk": hex_rgba("381113"),
    "r_lo": hex_rgba("701f1b"),
    "r_mid": hex_rgba("b83625"),
    "r_hi": hex_rgba("e86a2c"),
    "r_br": hex_rgba("ffb24a"),
    "r_core": hex_rgba("fff0a8"),
    # Green mana / moss / leaf / briar
    "g_dk": hex_rgba("12241a"),
    "g_lo": hex_rgba("224a2e"),
    "g_mid": hex_rgba("3d7a42"),
    "g_hi": hex_rgba("6eb356"),
    "g_br": hex_rgba("b0df7c"),
    "g_lime": hex_rgba("d9f59d"),
    # Neutral stone, earth, wood, leather
    "st_dk": hex_rgba("2b303a"),
    "st_lo": hex_rgba("484f5e"),
    "st_mid": hex_rgba("6c7585"),
    "st_hi": hex_rgba("9aa4b5"),
    "wd_dk": hex_rgba("2b1c14"),
    "wd_lo": hex_rgba("4e3221"),
    "wd_mid": hex_rgba("7a5136"),
    "wd_hi": hex_rgba("a8744c"),
    "sand_lo": hex_rgba("8f714a"),
    "sand_mid": hex_rgba("c29f68"),
    "sand_hi": hex_rgba("e6cc95"),
    # Dusk sky accents
    "sky_rose": hex_rgba("c97b70"),
    "sky_peach": hex_rgba("ebb17e"),
    "sky_plum": hex_rgba("4d3659"),
    "sky_mauve": hex_rgba("7d5278"),
    # Skin tones
    "sk1_hi": hex_rgba("f5d6bf"),
    "sk1_mid": hex_rgba("d9a684"),
    "sk1_lo": hex_rgba("a36f52"),
    "sk2_hi": hex_rgba("e0ab82"),
    "sk2_mid": hex_rgba("bd8159"),
    "sk2_lo": hex_rgba("825134"),
    "sk3_hi": hex_rgba("a66e4a"),
    "sk3_mid": hex_rgba("7c4b30"),
    "sk3_lo": hex_rgba("522e1c"),
    "sk4_hi": hex_rgba("6e4430"),
    "sk4_mid": hex_rgba("4f2e20"),
    "sk4_lo": hex_rgba("301b13"),
    "sk_pale_hi": hex_rgba("d8dce8"),
    "sk_pale_mid": hex_rgba("a8b0c4"),
    "sk_pale_lo": hex_rgba("727b94"),
    # Hair / accent hues
    "hr_aub_lo": hex_rgba("592418"),
    "hr_aub_hi": hex_rgba("9c4324"),
    "hr_bl_lo": hex_rgba("8f6828"),
    "hr_bl_hi": hex_rgba("d9af52"),
    "hr_br_lo": hex_rgba("3b2419"),
    "hr_br_hi": hex_rgba("6b442e"),
    "hr_sl_lo": hex_rgba("778196"),
    "hr_sl_hi": hex_rgba("cfd7e6"),
}

assert len(PAL) <= 256, f"Master palette exceeds 256 colors: {len(PAL)}"


def C(name: str) -> tuple[int, int, int, int]:
    return PAL[name]


# ---------------------------------------------------------------------------
# Low-level crisp pixel drawing helpers
# ---------------------------------------------------------------------------
class PixelCanvas:
    def __init__(self, w: int, h: int, bg: str = "bg") -> None:
        self.w = w
        self.h = h
        self.img = Image.new("RGBA", (w, h), C(bg))
        self.px = self.img.load()
        self.draw = ImageDraw.Draw(self.img)

    def dot(self, x: int, y: int, col: str) -> None:
        if 0 <= x < self.w and 0 <= y < self.h:
            self.px[x, y] = C(col)

    def rect(self, x0: int, y0: int, x1: int, y1: int, col: str, outline: str | None = None) -> None:
        self.draw.rectangle([x0, y0, x1, y1], fill=C(col), outline=C(outline) if outline else None)

    def line(self, x0: int, y0: int, x1: int, y1: int, col: str, width: int = 1) -> None:
        self.draw.line([x0, y0, x1, y1], fill=C(col), width=width)

    def ellipse(self, x0: int, y0: int, x1: int, y1: int, col: str | None, outline: str | None = None) -> None:
        self.draw.ellipse(
            [x0, y0, x1, y1],
            fill=C(col) if col else None,
            outline=C(outline) if outline else None,
        )

    def poly(self, pts: Sequence[tuple[int, int]], col: str | None, outline: str | None = None) -> None:
        self.draw.polygon(
            list(pts),
            fill=C(col) if col else None,
            outline=C(outline) if outline else None,
        )

    def grad_v(self, bands: Sequence[str], y0: int = 0, y1: int | None = None, dither: bool = True) -> None:
        if y1 is None:
            y1 = self.h
        span = max(1, y1 - y0)
        n = len(bands)
        if n == 1:
            self.rect(0, y0, self.w - 1, y1 - 1, bands[0])
            return
        for y in range(y0, y1):
            t = (y - y0) / span * (n - 1)
            idx = min(n - 2, int(t))
            frac = t - idx
            c0 = bands[idx]
            c1 = bands[idx + 1]
            for x in range(self.w):
                if dither:
                    threshold = 0.25 if ((x + y) & 1) == 0 else 0.75
                    if frac > 0.35 and frac < 0.65:
                        col = c1 if ((x + y) & 1) == 0 else c0
                    elif frac >= 0.65:
                        col = c1 if (frac > threshold or ((x & 1) == 0 and (y & 1) == 0)) else c0
                    else:
                        col = c0
                else:
                    col = c0 if frac < 0.5 else c1
                self.dot(x, y, col)

    def stars(self, seed: int, count: int, ymax: int, col: str = "cream", dim: str = "steel_hi") -> None:
        rng = random.Random(seed)
        for i in range(count):
            sx = rng.randint(1, self.w - 2)
            sy = rng.randint(1, max(1, ymax))
            self.dot(sx, sy, col if i % 3 == 0 else dim)

    def bevel_frame(self, hi: str = "border", lo: str = "ink", inner: str | None = None) -> None:
        w, h = self.w - 1, self.h - 1
        self.line(0, 0, w, 0, hi)
        self.line(0, 0, 0, h, hi)
        self.line(0, h, w, h, lo)
        self.line(w, 0, w, h, lo)
        if inner:
            self.draw.rectangle([1, 1, w - 1, h - 1], outline=C(inner))

    def mirror_from_left(self) -> None:
        for y in range(self.h):
            for x in range(self.w // 2):
                self.px[self.w - 1 - x, y] = self.px[x, y]

    def glow_ring(self, cx: int, cy: int, r: int, col: str, step: int = 1) -> None:
        for dy in range(-r, r + 1):
            for dx in range(-r, r + 1):
                d2 = dx * dx + dy * dy
                if (r - 1) * (r - 1) <= d2 <= r * r and ((dx + dy) % step == 0):
                    self.dot(cx + dx, cy + dy, col)


def _get_pixels(img: Image.Image) -> list[tuple[int, ...]]:
    if hasattr(img, "get_flattened_data"):
        return list(img.get_flattened_data())
    return list(img.getdata())  # type: ignore[attr-defined]


def save_indexed_png(img: Image.Image, path: Path, transparent: bool = False) -> tuple[int, int, int]:
    """Save RGBA image as an exact palette-indexed PNG (<= 256 colors) with zero quantization drift."""
    rgba = img.convert("RGBA")
    raw_pixels = _get_pixels(rgba)
    unique = set(raw_pixels)
    assert len(unique) <= 256, f"{path.name}: too many unique colors ({len(unique)} > 256)"

    if transparent:
        # Keep exact RGBA with strictly <= 256 colors; Pillow saves crisp alpha everywhere
        rgba.save(path, format="PNG", optimize=True)
    else:
        # Save as indexed 8-bit PNG (mode 'P') preserving every exact RGB entry
        rgb_colors = sorted({(r, g, b) for (r, g, b, _a) in unique})
        assert len(rgb_colors) <= 256
        color_to_idx = {rgb: i for i, rgb in enumerate(rgb_colors)}
        p_img = Image.new("P", rgba.size)
        palette_flat: list[int] = []
        for r, g, b in rgb_colors:
            palette_flat.extend([r, g, b])
        palette_flat.extend([0] * (768 - len(palette_flat)))
        p_img.putpalette(palette_flat)
        pixels = [color_to_idx[(r, g, b)] for (r, g, b, _a) in raw_pixels]
        p_img.putdata(pixels)
        p_img.save(path, format="PNG", optimize=True)

    check = Image.open(path)
    check_rgba = check.convert("RGBA")
    num_colors = len(set(_get_pixels(check_rgba)))
    return check.size[0], check.size[1], num_colors


def write_spritesheet_json(path: Path, entries: Sequence[tuple[str, int, int, int, int]]) -> None:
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
    path.write_text(json.dumps(payload, indent=2) + "\n", encoding="utf-8")


# ---------------------------------------------------------------------------
# 40 Card Art Illustrations (48x32 px each)
# ---------------------------------------------------------------------------
def art_plains() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["u_mid", "u_hi", "sky_peach", "w_br"], 0, 17)
    # Warm sun + subtle halo
    c.ellipse(29, 7, 41, 19, "w_hi")
    c.ellipse(31, 9, 39, 17, "w_br")
    # Rolling sunlit hills
    c.poly([(0, 19), (12, 14), (25, 18), (38, 13), (48, 17), (48, 32), (0, 32)], "w_lo")
    c.poly([(0, 21), (10, 17), (22, 20), (34, 16), (48, 20), (48, 32), (0, 32)], "g_mid")
    # Sunlit meadow foreground
    c.poly([(0, 23), (16, 20), (33, 22), (48, 19), (48, 32), (0, 32)], "w_mid")
    c.poly([(0, 26), (18, 24), (48, 25), (48, 32), (0, 32)], "gold_lo")
    # Stone path curving toward the sun
    c.poly([(14, 31), (22, 24), (28, 21), (31, 21), (27, 25), (24, 31)], "sand_hi")
    c.line(15, 31, 28, 21, "cream_lo")
    # Wheat stalks
    for x in (3, 6, 9, 35, 38, 41, 44):
        h = 3 if x % 2 == 0 else 5
        c.line(x, 30, x - 1, 30 - h, "gold_hi")
        c.dot(x - 1, 30 - h - 1, "w_br")
    # Drifting clouds
    c.ellipse(4, 4, 15, 8, "cream")
    c.ellipse(9, 3, 19, 7, "w_br")
    c.bevel_frame("w_hi", "w_dk")
    return c


def art_island() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["u_dk", "u_mid", "u_hi", "u_br"], 0, 16)
    # Floating clouds
    c.ellipse(5, 3, 16, 6, "cream")
    c.ellipse(10, 2, 20, 5, "white")
    c.ellipse(30, 5, 42, 8, "u_br")
    # Distant cliff island
    c.poly([(8, 16), (12, 10), (19, 8), (24, 12), (28, 11), (33, 16)], "u_dk")
    c.poly([(12, 10), (19, 8), (20, 12), (14, 13)], "steel_hi")
    # Arch on right headland
    c.poly([(34, 16), (36, 9), (44, 7), (47, 16)], "panel")
    c.poly([(38, 16), (39, 12), (42, 12), (43, 16)], "u_hi")
    # Mirror pool
    c.grad_v(["u_hi", "u_mid", "u_lo", "u_dk"], 16, 32)
    # Reflected arch & ripples
    c.rect(35, 17, 45, 22, "panel_hi")
    c.rect(39, 17, 42, 21, "u_br")
    for ry, rx0, rx1, col in [
        (18, 6, 20, "u_br"), (20, 12, 29, "cream"), (22, 4, 15, "u_hi"),
        (24, 18, 36, "u_br"), (26, 7, 25, "u_hi"), (29, 14, 40, "u_br"),
    ]:
        c.line(rx0, ry, rx1, ry, col)
    # Shoreline rock
    c.poly([(0, 23), (8, 25), (12, 31), (0, 31)], "st_lo")
    c.line(1, 24, 7, 25, "st_hi")
    c.dot(4, 22, "g_mid")
    c.dot(5, 21, "g_hi")
    c.bevel_frame("u_hi", "u_void")
    return c


def art_swamp() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["b_void", "b_dk", "b_lo", "bog_dk"], 0, 19)
    c.stars(101, 8, 9, "b_br", "steel_hi")
    # Low pale dusk moon
    c.ellipse(31, 4, 41, 14, "bone")
    c.ellipse(33, 5, 42, 14, "b_dk")
    # Mist bank
    c.rect(0, 15, 47, 19, "b_lo")
    c.line(4, 16, 19, 16, "b_hi")
    c.line(25, 17, 44, 17, "b_hi")
    # Bog waters
    c.grad_v(["bog_dk", "b_void", "bog_mid"], 19, 32)
    # Dark mud islands
    c.poly([(0, 22), (14, 20), (20, 25), (10, 31), (0, 31)], "b_dk")
    c.poly([(29, 24), (40, 20), (47, 22), (47, 31), (32, 31)], "b_dk")
    # Gnarled willow tree on left
    c.line(7, 24, 9, 11, "ink", 2)
    c.line(9, 13, 16, 9, "ink")
    c.line(9, 12, 3, 8, "ink")
    c.line(15, 9, 18, 17, "bog_mid")
    c.line(13, 10, 14, 18, "b_lo")
    c.line(4, 9, 3, 17, "bog_mid")
    # Dim glowing fen lantern & wisp
    c.line(35, 23, 35, 16, "ink")
    c.line(35, 16, 38, 16, "ink")
    c.ellipse(36, 16, 40, 20, "gold_lo")
    c.dot(38, 18, "gold_hi")
    c.dot(23, 21, "bog_hi")
    c.dot(23, 20, "g_br")
    c.line(20, 27, 29, 27, "b_hi")
    c.line(15, 29, 24, 29, "bog_hi")
    c.bevel_frame("b_hi", "b_void")
    return c


def art_mountain() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["b_dk", "sky_plum", "r_lo", "r_hi"], 0, 18)
    # Distant jagged peak
    c.poly([(0, 26), (11, 12), (20, 22), (30, 8), (40, 18), (47, 13), (47, 31), (0, 31)], "r_dk")
    # Lit ridge highlights
    c.line(30, 8, 25, 16, "r_hi")
    c.line(30, 8, 35, 14, "r_br")
    c.line(11, 12, 7, 18, "r_hi")
    # Main caldera peak
    c.poly([(4, 31), (19, 9), (26, 9), (43, 31)], "panel")
    c.poly([(19, 9), (26, 9), (33, 21), (22, 23)], "st_dk")
    # Glowing lava fissure winding down
    c.line(22, 10, 23, 15, "r_core", 2)
    c.line(23, 15, 20, 20, "r_br", 2)
    c.line(20, 20, 24, 26, "r_hi", 2)
    c.line(24, 26, 21, 31, "r_mid", 2)
    c.dot(22, 10, "white")
    c.dot(21, 18, "r_core")
    # Foreground crags
    c.poly([(0, 31), (0, 23), (12, 27), (16, 31)], "ink")
    c.poly([(34, 31), (39, 24), (47, 21), (47, 31)], "ink")
    # Rising sparks
    for sx, sy, col in [(20, 5, "r_br"), (24, 3, "r_core"), (27, 6, "r_hi"), (17, 7, "r_hi"), (31, 4, "r_br"), (22, 7, "white")]:
        c.dot(sx, sy, col)
    c.bevel_frame("r_hi", "r_dk")
    return c


def art_forest() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["g_dk", "g_lo", "g_mid", "g_hi"], 0, 24)
    # Sunbeam shafts
    c.poly([(17, 0), (24, 0), (31, 29), (12, 29)], "g_br")
    c.poly([(20, 0), (23, 0), (26, 29), (18, 29)], "g_lime")
    # Distant trunks
    for tx in (6, 15, 31, 40):
        c.rect(tx, 0, tx + 2, 25, "g_lo")
    # Foreground ancient trunks
    c.rect(1, 0, 6, 28, "wd_dk")
    c.line(5, 0, 5, 27, "wd_mid")
    c.rect(41, 0, 46, 28, "wd_dk")
    c.line(42, 0, 42, 27, "wd_mid")
    # Overhead canopy clusters
    for cx, cy, r, col in [
        (4, 3, 7, "g_lo"), (14, 2, 6, "g_mid"), (34, 2, 6, "g_mid"),
        (44, 4, 7, "g_lo"), (9, 5, 5, "g_hi"), (38, 6, 5, "g_hi"),
    ]:
        c.ellipse(cx - r, cy - r // 2, cx + r, cy + r // 2 + 1, col)
    # Mossy forest floor
    c.rect(0, 24, 47, 31, "g_lo")
    c.poly([(16, 31), (21, 24), (27, 24), (31, 31)], "sand_lo")
    c.poly([(19, 31), (22, 24), (25, 24), (27, 31)], "sand_mid")
    # Ferns & moss highlights
    for fx, fy in [(9, 25), (12, 28), (33, 25), (37, 28)]:
        c.line(fx, fy, fx - 2, fy - 2, "g_br")
        c.line(fx, fy, fx + 2, fy - 2, "g_lime")
    c.dot(23, 20, "w_br")
    c.dot(26, 15, "g_lime")
    c.bevel_frame("g_hi", "g_dk")
    return c


def art_ward_guard() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["panel", "border", "w_mid", "w_hi"], 0, 32)
    # Radiant ward ring behind guard
    c.ellipse(13, 3, 35, 25, None, "w_br")
    c.glow_ring(24, 14, 13, "gold_hi", 2)
    # Ground
    c.rect(0, 26, 47, 31, "st_lo")
    c.line(0, 26, 47, 26, "cream_lo")
    # Cape
    c.poly([(16, 12), (31, 12), (35, 28), (13, 28)], "steel_dk")
    # Halberd
    c.line(35, 3, 35, 28, "wd_hi", 2)
    c.poly([(35, 3), (40, 7), (35, 11)], "steel_br")
    # Plumed helm & head
    c.poly([(22, 3), (27, 4), (25, 7), (21, 6)], "gold")
    c.ellipse(20, 6, 28, 13, "steel_br", "ink")
    c.rect(21, 9, 27, 10, "ink")
    c.dot(23, 9, "w_br")
    c.dot(25, 9, "w_br")
    # Armored torso
    c.rect(19, 13, 29, 23, "steel_hi", "ink")
    c.line(21, 15, 27, 15, "gold")
    c.line(24, 14, 24, 22, "gold_hi")
    # Legs
    c.rect(20, 23, 23, 28, "steel_dk", "ink")
    c.rect(25, 23, 28, 28, "steel_dk", "ink")
    # Large tower shield
    c.poly([(10, 12), (20, 12), (20, 24), (15, 28), (10, 24)], "cream", "gold_dk")
    c.line(15, 14, 15, 25, "gold")
    c.line(12, 18, 18, 18, "gold")
    c.dot(15, 18, "w_br")
    c.bevel_frame("w_hi", "w_dk")
    return c


def art_rally_guard() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["w_dk", "w_lo", "gold_lo", "w_hi"], 0, 32)
    # Sunburst rays
    for dx in (-20, -10, 0, 10, 20):
        c.line(24, 14, 24 + dx, 0, "gold_hi")
        c.line(24, 14, 24 + dx, 31, "w_br")
    # Raised golden banner
    c.line(24, 3, 24, 29, "wd_dk", 2)
    c.poly([(24, 4), (39, 7), (35, 12), (39, 16), (24, 18)], "cream", "gold_dk")
    c.line(27, 10, 34, 10, "gold")
    c.line(30, 7, 30, 14, "gold")
    # Shield silhouettes flanking
    for sx in (6, 33):
        c.poly([(sx, 19), (sx + 8, 19), (sx + 8, 27), (sx + 4, 30), (sx, 27)], "steel_br", "ink")
        c.line(sx + 4, 21, sx + 4, 28, "gold")
    # Raised sword
    c.line(12, 19, 12, 7, "white", 2)
    c.line(9, 15, 15, 15, "gold_hi")
    c.bevel_frame("gold_hi", "w_dk")
    return c


def art_sun_mending() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["u_lo", "w_mid", "w_hi", "w_br"], 0, 32)
    # Central healing sun
    c.ellipse(15, 3, 33, 21, "gold_hi")
    c.ellipse(18, 6, 30, 18, "white")
    # Healing lotus / wings
    c.poly([(24, 20), (11, 14), (14, 23), (24, 26)], "w_br", "gold_lo")
    c.poly([(24, 20), (37, 14), (34, 23), (24, 26)], "w_br", "gold_lo")
    c.poly([(24, 13), (18, 21), (24, 27), (30, 21)], "cream", "gold")
    # Cross / mend spark at heart
    c.line(24, 16, 24, 22, "gold")
    c.line(21, 19, 27, 19, "gold")
    # Golden rising motes
    for mx, my in [(8, 9), (12, 5), (36, 7), (40, 12), (7, 22), (41, 23), (20, 29), (29, 28)]:
        c.dot(mx, my, "white")
    c.bevel_frame("w_br", "w_lo")
    return c


def art_dawn_medic() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["sky_plum", "sky_rose", "sky_peach", "w_br"], 0, 24)
    c.rect(0, 24, 47, 31, "g_lo")
    c.ellipse(5, 8, 17, 20, "gold_hi")
    # Hooded healer
    c.poly([(16, 28), (19, 13), (29, 13), (32, 28)], "cream", "w_dk")
    c.line(24, 14, 24, 28, "gold")
    c.ellipse(20, 7, 28, 15, "cream", "w_dk")
    c.ellipse(22, 9, 26, 13, "sk1_mid")
    c.dot(23, 11, "ink")
    c.dot(25, 11, "ink")
    # Lantern staff
    c.line(13, 11, 13, 29, "wd_mid", 1)
    c.line(13, 11, 10, 11, "gold_lo")
    c.rect(8, 12, 12, 17, "gold_hi", "gold_dk")
    c.dot(10, 14, "white")
    # Rising sparkles
    for sx, sy in [(6, 13), (15, 7), (35, 14), (38, 10), (33, 20)]:
        c.dot(sx, sy, "w_br")
    c.bevel_frame("w_hi", "w_dk")
    return c


def art_lantern_squires() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["bg", "panel", "u_lo"], 0, 24)
    c.rect(0, 24, 47, 31, "st_dk")
    c.stars(202, 10, 11)
    # Soft dithered warm lantern glow pools
    for cx, cy in [(12, 18), (36, 18)]:
        for dy in range(-7, 8):
            for dx in range(-7, 8):
                d2 = dx * dx + dy * dy
                if d2 <= 20:
                    c.dot(cx + dx, cy + dy, "w_lo")
                elif d2 <= 44 and ((dx + dy) & 1) == 0:
                    c.dot(cx + dx, cy + dy, "w_dk")
    # Two squires
    for cx, shirt, skin, lx in [(17, "cream", "sk2_mid", 12), (31, "steel_br", "sk1_mid", 36)]:
        c.rect(cx - 4, 16, cx + 4, 26, shirt, "ink")
        c.line(cx, 17, cx, 25, "gold")
        c.ellipse(cx - 3, 9, cx + 3, 15, skin, "ink")
        c.rect(cx - 3, 8, cx + 3, 10, "hr_br_lo")
        c.dot(cx - 1, 12, "ink")
        c.dot(cx + 1, 12, "ink")
        c.rect(lx - 2, 16, lx + 2, 21, "gold_hi", "gold_dk")
        c.dot(lx, 18, "white")
    c.line(17, 26, 15, 30, "wd_dk")
    c.line(31, 26, 33, 30, "wd_dk")
    c.bevel_frame("gold", "bg")
    return c


def art_aegis_vow() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["u_dk", "u_mid", "w_mid", "w_hi"], 0, 32)
    # Radiant wings
    c.poly([(24, 15), (4, 6), (8, 15), (14, 21)], "w_br", "gold_lo")
    c.poly([(24, 15), (44, 6), (40, 15), (34, 21)], "w_br", "gold_lo")
    # Ornate kite shield
    c.poly([(15, 5), (33, 5), (33, 18), (24, 28), (15, 18)], "cream", "gold_dk")
    c.poly([(17, 7), (31, 7), (31, 17), (24, 25), (17, 17)], "gold")
    c.poly([(19, 9), (29, 9), (29, 16), (24, 22), (19, 16)], "u_mid")
    # Radiant star rune
    c.line(24, 10, 24, 20, "white")
    c.line(20, 15, 28, 15, "white")
    c.dot(24, 15, "gold_hi")
    c.bevel_frame("gold_hi", "u_void")
    return c


def art_solstice_captain() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["r_lo", "sky_peach", "gold_hi", "w_br"], 0, 25)
    c.ellipse(12, 4, 36, 28, "gold")
    c.ellipse(16, 8, 32, 24, "w_br")
    c.rect(0, 25, 47, 31, "w_dk")
    # Billowing golden cape
    c.poly([(10, 13), (30, 12), (38, 28), (6, 26)], "r_mid", "ink")
    c.line(12, 16, 33, 25, "gold")
    # Captain armor
    c.rect(19, 12, 29, 23, "cream", "ink")
    c.rect(17, 12, 20, 16, "gold_hi", "ink")
    c.rect(28, 12, 31, 16, "gold_hi", "ink")
    # Plumed helmet
    c.poly([(22, 1), (31, 4), (26, 7), (21, 5)], "r_hi")
    c.ellipse(20, 5, 28, 12, "gold_hi", "ink")
    c.rect(22, 8, 27, 9, "ink")
    # Broadsword held aloft
    c.line(35, 2, 35, 22, "white", 2)
    c.line(31, 18, 39, 18, "gold_hi")
    c.line(21, 23, 21, 29, "steel_dk", 2)
    c.line(27, 23, 27, 29, "steel_dk", 2)
    c.bevel_frame("gold_hi", "r_dk")
    return c


def art_wind_owl() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["u_void", "u_dk", "u_lo", "u_mid"], 0, 32)
    c.stars(303, 14, 22)
    # Crescent moon
    c.ellipse(31, 3, 43, 15, "cream")
    c.ellipse(34, 4, 45, 16, "u_dk")
    # Wind swirls
    c.line(2, 24, 18, 21, "u_br")
    c.line(8, 27, 30, 26, "u_hi")
    c.line(33, 23, 45, 19, "u_br")
    # Spread owl wings
    c.poly([(22, 15), (4, 6), (9, 15), (17, 20)], "steel_br", "ink")
    c.poly([(26, 15), (44, 6), (39, 15), (31, 20)], "steel_br", "ink")
    c.line(6, 8, 17, 16, "u_br")
    c.line(42, 8, 31, 16, "u_br")
    # Owl body & horned head
    c.ellipse(19, 10, 29, 23, "cream", "ink")
    c.line(21, 18, 27, 18, "steel_dk")
    c.line(22, 20, 26, 20, "steel_dk")
    c.dot(20, 9, "steel_hi")
    c.dot(28, 9, "steel_hi")
    c.dot(22, 13, "gold_hi")
    c.dot(26, 13, "gold_hi")
    c.dot(24, 14, "gold_lo")
    c.bevel_frame("u_hi", "u_void")
    return c


def art_frost_bind() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["u_void", "u_dk", "u_lo", "u_hi"], 0, 32)
    # Shadowed silhouette trapped inside
    c.ellipse(20, 7, 28, 15, "ink")
    c.rect(18, 15, 30, 29, "ink")
    # Criss-cross crystalline ice shackles
    c.line(10, 9, 38, 23, "u_br", 2)
    c.line(38, 9, 10, 23, "u_br", 2)
    c.line(12, 16, 36, 16, "white")
    # Jagged crystal spikes
    for pts in [
        [(13, 29), (16, 10), (20, 29)],
        [(28, 29), (32, 9), (36, 29)],
        [(21, 29), (24, 14), (27, 29)],
    ]:
        c.poly(pts, "u_hi", "white")
    for sx, sy in [(8, 6), (40, 7), (6, 20), (42, 22), (24, 4)]:
        c.dot(sx, sy, "white")
    c.bevel_frame("u_br", "u_void")
    return c


def art_deep_study() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["bg", "u_void", "u_dk", "panel"], 0, 25)
    c.rect(0, 25, 47, 31, "wd_lo")
    # Floating open tome
    c.poly([(11, 15), (24, 18), (24, 26), (11, 22)], "cream", "u_dk")
    c.poly([(37, 15), (24, 18), (24, 26), (37, 22)], "w_br", "u_dk")
    c.line(14, 18, 21, 20, "u_mid")
    c.line(14, 21, 21, 23, "u_mid")
    c.line(27, 20, 34, 18, "u_mid")
    c.line(27, 23, 34, 21, "u_mid")
    # Swirling glyphs above book
    c.glow_ring(24, 10, 7, "u_hi", 2)
    for gx, gy in [(19, 8), (24, 5), (29, 8), (24, 12), (16, 12), (32, 11)]:
        c.dot(gx, gy, "u_br")
    # Candle on left
    c.rect(4, 18, 7, 26, "cream")
    c.dot(5, 16, "gold_hi")
    c.dot(6, 15, "white")
    # Hourglass on right
    c.poly([(40, 17), (44, 17), (42, 22)], "gold_hi")
    c.poly([(42, 22), (40, 27), (44, 27)], "gold")
    c.bevel_frame("u_hi", "bg")
    return c


def art_tide_courier() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["u_lo", "u_mid", "u_hi", "u_br"], 0, 20)
    # Cresting wave
    c.poly([(0, 21), (12, 16), (22, 21), (36, 15), (47, 20), (47, 31), (0, 31)], "u_dk")
    c.line(2, 21, 12, 16, "white")
    c.line(12, 16, 22, 21, "u_br")
    c.line(22, 21, 36, 15, "white")
    # Running courier & streaming scarf
    c.line(12, 14, 22, 13, "gold_hi", 2)
    c.line(6, 16, 12, 14, "gold")
    c.rect(22, 12, 29, 21, "u_void", "ink")
    c.ellipse(23, 6, 29, 12, "sk2_mid", "ink")
    c.rect(22, 5, 29, 7, "hr_br_lo")
    c.rect(20, 15, 24, 20, "wd_hi", "wd_dk")  # satchel
    c.line(24, 21, 20, 26, "u_void", 2)
    c.line(28, 21, 32, 26, "u_void", 2)
    # Sea spray dots
    for sx, sy in [(17, 24), (35, 22), (40, 18), (9, 23)]:
        c.dot(sx, sy, "white")
    c.bevel_frame("u_br", "u_void")
    return c


def art_glacier_mage() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["u_void", "u_dk", "u_lo"], 0, 25)
    # Glacial peaks background
    c.poly([(0, 26), (9, 13), (17, 25)], "u_mid")
    c.poly([(31, 26), (40, 10), (47, 26)], "u_hi")
    c.rect(0, 25, 47, 31, "steel_br")
    # Robed mage
    c.poly([(16, 28), (19, 13), (29, 13), (32, 28)], "u_mid", "u_void")
    c.line(24, 14, 24, 28, "u_br")
    c.ellipse(20, 6, 28, 14, "u_dk", "ink")
    c.dot(23, 10, "u_br")
    c.dot(25, 10, "u_br")
    # Frost crystal staff
    c.line(35, 6, 35, 28, "steel_hi")
    c.poly([(35, 2), (39, 6), (35, 11), (31, 6)], "u_br", "white")
    # Orbiting ice shards
    for px, py in [(9, 9), (12, 16), (39, 16), (14, 6)]:
        c.poly([(px, py - 2), (px + 2, py), (px, py + 2), (px - 2, py)], "u_br")
    c.bevel_frame("u_br", "u_void")
    return c


def art_mist_drake() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["u_dk", "u_lo", "u_mid", "cream_lo"], 0, 32)
    # Soft drifting clouds
    c.ellipse(-2, 21, 22, 31, "cream")
    c.ellipse(24, 22, 49, 31, "steel_br")
    # Wing membranes with subtle ribs
    c.poly([(22, 15), (5, 4), (7, 13), (12, 16), (19, 18)], "u_hi", "u_void")
    c.line(21, 15, 9, 8, "u_br")
    c.line(21, 16, 10, 12, "u_br")
    c.poly([(25, 14), (42, 4), (40, 13), (34, 16), (27, 17)], "u_hi", "u_void")
    c.line(26, 14, 38, 8, "u_br")
    c.line(26, 15, 37, 12, "u_br")
    # Coiled drake body, S-neck & crested dragon head
    c.line(7, 24, 15, 21, "teal_dk", 2)
    c.line(15, 21, 23, 18, "teal_mid", 4)
    c.line(23, 18, 28, 12, "teal_mid", 3)
    c.line(23, 17, 28, 11, "teal_hi", 1)
    c.poly([(26, 10), (31, 8), (38, 10), (36, 13), (28, 13)], "teal_hi", "u_void")
    c.line(28, 8, 24, 4, "u_br")
    c.line(31, 8, 28, 5, "white")
    c.dot(32, 10, "gold_hi")
    c.dot(36, 11, "u_br")
    c.bevel_frame("u_br", "u_dk")
    return c


def art_aether_archivist() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["b_void", "u_void", "u_dk", "panel"], 0, 32)
    c.stars(404, 16, 22)
    # Astral halo
    c.ellipse(15, 2, 33, 20, None, "gold")
    c.ellipse(17, 4, 31, 18, None, "u_br")
    # Scholar robe
    c.poly([(16, 30), (19, 14), (29, 14), (32, 30)], "u_lo", "ink")
    c.line(20, 15, 28, 15, "gold_hi")
    c.ellipse(20, 7, 28, 14, "sk_pale_hi", "ink")
    c.rect(20, 6, 28, 8, "hr_sl_hi")
    # Spectacles
    c.dot(22, 10, "gold_hi")
    c.dot(26, 10, "gold_hi")
    c.line(23, 10, 25, 10, "gold")
    # Orbiting crystal scrolls
    for cx, cy in [(9, 11), (39, 10), (10, 22), (38, 22)]:
        c.rect(cx - 2, cy - 3, cx + 2, cy + 3, "u_br", "u_mid")
        c.dot(cx, cy, "white")
    c.bevel_frame("gold", "b_void")
    return c


def art_dusk_reaper() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["b_void", "b_dk", "b_lo", "bog_dk"], 0, 32)
    # Pale mist
    c.line(2, 26, 45, 26, "b_hi")
    # Hooded wraith cloak
    c.poly([(13, 30), (18, 10), (28, 10), (33, 30)], "ink")
    c.poly([(16, 29), (20, 12), (27, 12), (30, 29)], "b_dk")
    c.ellipse(18, 5, 28, 14, "ink", "b_mid")
    c.dot(21, 9, "b_br")
    c.dot(25, 9, "b_br")
    # Curved crescent scythe
    c.line(34, 4, 29, 30, "wd_mid", 2)
    c.poly([(34, 4), (17, 6), (13, 13), (20, 9), (33, 8)], "steel_br", "ink")
    c.bevel_frame("b_hi", "b_void")
    return c


def art_shadow_sever() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["b_void", "b_dk", "b_lo"], 0, 32)
    # Split monolith silhouette
    c.poly([(17, 6), (26, 6), (22, 16), (17, 18)], "panel", "b_mid")
    c.poly([(24, 18), (30, 14), (30, 28), (21, 28)], "panel", "b_mid")
    # Diagonal glowing violet-white slash
    c.line(5, 26, 43, 5, "b_hi", 4)
    c.line(7, 25, 41, 6, "b_br", 2)
    c.line(9, 24, 39, 7, "white", 1)
    # Flying shards
    for sx, sy in [(14, 12), (34, 19), (20, 23), (28, 9), (11, 18)]:
        c.rect(sx, sy, sx + 1, sy + 1, "b_br")
    c.bevel_frame("b_br", "b_void")
    return c


def art_ash_imp() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["b_dk", "sky_plum", "r_lo"], 0, 32)
    # Bat-like imp wings
    c.poly([(21, 15), (7, 8), (11, 21), (19, 19)], "b_void", "r_hi")
    c.poly([(27, 15), (41, 8), (37, 21), (29, 19)], "b_void", "r_hi")
    # Body & horns
    c.ellipse(19, 13, 29, 24, "b_lo", "ink")
    c.ellipse(20, 8, 28, 16, "b_mid", "ink")
    c.line(21, 8, 18, 4, "bone")
    c.line(27, 8, 30, 4, "bone")
    c.dot(22, 11, "r_br")
    c.dot(26, 11, "r_br")
    c.line(22, 14, 26, 14, "r_core")
    # Fiery tail
    c.line(26, 23, 34, 26, "ink")
    c.ellipse(33, 23, 37, 27, "r_hi")
    c.dot(35, 25, "r_core")
    c.bevel_frame("r_hi", "b_void")
    return c


def art_crypt_acolyte() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["b_void", "b_dk", "st_dk"], 0, 32)
    # Stone archway
    c.poly([(6, 31), (6, 9), (14, 3), (34, 3), (42, 9), (42, 31)], "st_lo", "ink")
    c.poly([(11, 31), (11, 11), (17, 6), (31, 6), (37, 11), (37, 31)], "b_void")
    # Acolyte
    c.poly([(17, 30), (20, 14), (28, 14), (31, 30)], "b_lo", "ink")
    c.ellipse(20, 8, 28, 15, "b_mid", "ink")
    c.dot(23, 12, "bog_hi")
    c.dot(25, 12, "bog_hi")
    # Bone lantern & chalice
    c.rect(31, 17, 35, 22, "bone_hi", "bone_dk")
    c.dot(33, 19, "g_br")
    c.poly([(14, 20), (18, 20), (16, 24)], "gold_lo")
    c.bevel_frame("bone", "b_void")
    return c


def art_night_harvester() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["b_void", "b_dk", "b_mid"], 0, 32)
    # Cloaked towering torso
    c.poly([(10, 31), (15, 9), (33, 9), (38, 31)], "ink")
    c.poly([(15, 31), (19, 11), (29, 11), (33, 31)], "b_lo")
    c.ellipse(20, 5, 28, 12, "ink", "b_hi")
    c.dot(22, 8, "b_br")
    c.dot(26, 8, "b_br")
    # Dual curved sickles
    c.line(14, 20, 6, 12, "steel_br", 2)
    c.line(6, 12, 11, 7, "white")
    c.line(34, 20, 42, 12, "steel_br", 2)
    c.line(42, 12, 37, 7, "white")
    # Rising soul orbs
    for ox, oy in [(8, 22), (12, 15), (37, 23), (34, 15), (24, 19)]:
        c.ellipse(ox - 2, oy - 2, ox + 2, oy + 2, "b_hi")
        c.dot(ox, oy, "white")
    c.bevel_frame("b_hi", "b_void")
    return c


def art_grave_mentor() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["b_void", "bog_dk", "b_lo"], 0, 32)
    # High-collared violet robe
    c.poly([(12, 11), (19, 15), (15, 30), (33, 30), (29, 15), (36, 11)], "b_mid", "ink")
    # Regal skeletal elder head
    c.ellipse(20, 5, 28, 14, "bone_hi", "ink")
    c.dot(22, 9, "g_br")
    c.dot(26, 9, "g_br")
    c.line(22, 12, 26, 12, "bone_dk")
    # Raven staff
    c.line(11, 6, 11, 30, "wd_mid", 2)
    c.poly([(6, 6), (13, 4), (15, 8), (9, 8)], "ink", "b_hi")
    c.dot(12, 6, "g_lime")
    # Floating green-violet rune wisps
    c.dot(36, 7, "g_br")
    c.dot(39, 18, "b_br")
    c.dot(24, 21, "gold")
    c.bevel_frame("b_br", "b_void")
    return c


def art_eclipse_sovereign() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["b_void", "b_dk", "sky_plum"], 0, 32)
    # Blazing solar eclipse ring
    c.ellipse(12, 3, 36, 27, "gold_hi")
    c.ellipse(14, 5, 34, 25, "b_void")
    # Dark crowned monarch with broad wings
    c.poly([(22, 14), (2, 5), (7, 20), (19, 21)], "ink", "b_hi")
    c.poly([(26, 14), (46, 5), (41, 20), (29, 21)], "ink", "b_hi")
    c.poly([(19, 30), (20, 13), (28, 13), (29, 30)], "b_dk", "gold_lo")
    c.ellipse(21, 7, 27, 13, "ink")
    # Golden crown
    c.poly([(20, 8), (20, 3), (22, 6), (24, 2), (26, 6), (28, 3), (28, 8)], "gold_hi")
    c.dot(23, 10, "r_br")
    c.dot(25, 10, "r_br")
    c.bevel_frame("gold", "b_void")
    return c


def art_spark_runner() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["r_dk", "r_lo", "r_mid", "r_hi"], 0, 26)
    c.rect(0, 26, 47, 31, "ink")
    # Speed lines & sparks
    c.line(2, 12, 19, 13, "r_br")
    c.line(4, 18, 17, 18, "r_core")
    c.line(6, 23, 18, 22, "r_hi")
    # Fiery scarf streaming left
    c.poly([(27, 13), (9, 8), (13, 14), (24, 16)], "r_br", "r_dk")
    # Leaning scout silhouette
    c.line(27, 14, 22, 22, "r_dk", 4)
    c.ellipse(26, 6, 33, 13, "sk2_mid", "ink")
    c.poly([(26, 6), (34, 7), (31, 10)], "hr_aub_hi")
    c.line(22, 22, 15, 29, "ink", 2)
    c.line(24, 21, 33, 28, "ink", 2)
    c.line(29, 16, 38, 15, "sk2_mid", 2)
    for sx, sy in [(6, 9), (12, 20), (39, 12), (41, 20)]:
        c.dot(sx, sy, "r_core")
    c.bevel_frame("r_br", "r_dk")
    return c


def art_ember_knight() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["r_dk", "r_lo", "sky_plum"], 0, 25)
    c.rect(0, 25, 47, 31, "st_dk")
    # Blazing greatsword
    c.line(28, 18, 43, 4, "r_hi", 4)
    c.line(29, 17, 42, 5, "r_core", 2)
    c.line(25, 15, 31, 21, "gold")
    # Armored crimson knight
    c.rect(14, 12, 26, 22, "r_mid", "ink")
    c.rect(13, 11, 17, 15, "gold_lo", "ink")
    c.rect(24, 11, 28, 15, "gold_lo", "ink")
    # Plumed helm
    c.poly([(14, 5), (20, 2), (18, 8)], "r_br")
    c.ellipse(16, 6, 24, 13, "steel_hi", "ink")
    c.rect(18, 9, 23, 10, "r_core")
    # Legs
    c.line(17, 22, 13, 29, "st_mid", 3)
    c.line(23, 22, 27, 29, "st_mid", 3)
    c.dot(36, 12, "r_core")
    c.dot(40, 14, "r_br")
    c.bevel_frame("r_hi", "r_dk")
    return c


def art_cinder_bolt() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["b_dk", "r_dk", "r_lo"], 0, 26)
    c.rect(0, 26, 47, 31, "st_dk")
    # Jagged lightning-fire bolt
    pts = [(9, 1), (22, 10), (16, 13), (30, 20), (24, 22), (34, 28)]
    c.line(9, 1, 22, 10, "r_hi", 5)
    c.line(22, 10, 16, 13, "r_hi", 5)
    c.line(16, 13, 30, 20, "r_hi", 5)
    c.line(30, 20, 24, 22, "r_hi", 5)
    c.line(24, 22, 34, 28, "r_hi", 5)
    for (x0, y0), (x1, y1) in zip(pts, pts[1:]):
        c.line(x0, y0, x1, y1, "r_core", 2)
        c.line(x0, y0, x1, y1, "white", 1)
    # Impact blast
    c.ellipse(27, 22, 41, 30, "r_br")
    c.ellipse(30, 24, 38, 29, "white")
    for sx, sy in [(22, 25), (43, 20), (39, 15), (27, 14), (11, 21)]:
        c.dot(sx, sy, "r_core")
    c.bevel_frame("r_core", "r_dk")
    return c


def art_forge_hound() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["r_dk", "r_lo", "r_mid"], 0, 26)
    c.rect(0, 26, 47, 31, "ink")
    # Glowing coal bed
    for cx in (7, 15, 24, 33, 41):
        c.ellipse(cx - 3, 27, cx + 3, 30, "r_hi")
    # Muscular iron hound torso & haunches facing right
    c.poly([(10, 15), (17, 13), (27, 13), (30, 17), (27, 21), (19, 20), (12, 22)], "st_dk", "ink")
    # Molten glowing rib slits
    for rx in (17, 21, 25):
        c.line(rx, 15, rx, 19, "r_br")
        c.dot(rx, 17, "r_core")
    # Sleek wolf snout, pointed ears & fiery mane crest
    c.poly([(26, 13), (31, 9), (34, 11), (41, 12), (41, 14), (35, 15), (39, 17), (33, 18), (27, 17)], "st_lo", "ink")
    c.line(34, 15, 39, 15, "r_core")  # glowing open jaw
    c.dot(33, 12, "r_core")           # eye
    c.poly([(29, 10), (26, 5), (31, 8)], "r_br")
    c.poly([(31, 9), (31, 4), (34, 8)], "r_core")
    # Strong legs & whipping flame tail
    c.line(13, 21, 9, 28, "st_dk", 2)
    c.line(16, 21, 15, 28, "st_lo", 2)
    c.line(25, 20, 27, 28, "st_lo", 2)
    c.line(28, 19, 32, 28, "st_dk", 2)
    c.line(11, 16, 5, 12, "r_hi", 2)
    c.dot(4, 11, "r_core")
    c.bevel_frame("r_hi", "r_dk")
    return c


def art_pyre_acolyte() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["b_void", "r_dk", "r_lo"], 0, 28)
    c.rect(0, 26, 47, 31, "ink")
    # Bonfire pillar center-right
    c.poly([(28, 26), (25, 16), (31, 6), (35, 13), (39, 9), (38, 26)], "r_hi")
    c.poly([(30, 26), (29, 17), (32, 10), (35, 18), (35, 26)], "r_core")
    c.line(32, 16, 32, 26, "white")
    # Flame-hooded acolyte on left
    c.poly([(8, 29), (12, 13), (22, 13), (25, 29)], "r_lo", "ink")
    c.ellipse(13, 7, 21, 15, "r_mid", "ink")
    c.dot(18, 11, "r_core")
    c.line(20, 17, 28, 14, "r_br", 2)
    c.bevel_frame("r_br", "r_dk")
    return c


def art_flame_lance() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["r_dk", "r_lo", "r_mid", "r_dk"], 0, 32)
    # Shockwave rings
    c.ellipse(11, 7, 17, 25, None, "r_br")
    c.ellipse(24, 9, 29, 23, None, "r_core")
    # Horizontal blazing spear
    c.line(3, 16, 37, 16, "r_hi", 6)
    c.line(5, 16, 39, 16, "r_br", 4)
    c.line(7, 16, 43, 16, "white", 2)
    c.poly([(35, 10), (46, 16), (35, 22)], "r_core", "r_hi")
    c.poly([(37, 13), (44, 16), (37, 19)], "white")
    for sx, sy in [(8, 8), (19, 25), (31, 6), (40, 26)]:
        c.dot(sx, sy, "r_core")
    c.bevel_frame("r_core", "r_dk")
    return c


def art_cinder_phoenix() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["b_dk", "r_dk", "r_lo", "r_mid"], 0, 32)
    # Radiant ember halo
    c.ellipse(13, 3, 35, 25, None, "r_hi")
    # Broad feathered fire wings
    c.poly([(22, 16), (3, 4), (7, 14), (16, 20)], "r_hi", "r_dk")
    c.poly([(22, 16), (6, 7), (10, 14), (18, 18)], "r_core")
    c.poly([(26, 16), (45, 4), (41, 14), (32, 20)], "r_hi", "r_dk")
    c.poly([(26, 16), (42, 7), (38, 14), (30, 18)], "r_core")
    # Body, rising head & sweeping tail
    c.ellipse(20, 11, 28, 22, "r_br", "r_hi")
    c.ellipse(22, 6, 26, 12, "r_core")
    c.poly([(26, 8), (29, 9), (26, 10)], "white")
    c.line(24, 21, 19, 29, "r_hi", 2)
    c.line(24, 21, 24, 30, "r_core", 2)
    c.line(24, 21, 29, 29, "r_hi", 2)
    c.bevel_frame("r_core", "r_dk")
    return c


def art_thorn_viper() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["g_dk", "g_lo", "bog_mid"], 0, 32)
    # Thorny background vines
    c.line(2, 26, 46, 8, "g_dk", 2)
    c.line(4, 5, 43, 29, "g_dk", 2)
    # Coiled viper body
    c.ellipse(10, 19, 36, 29, "g_mid", "g_dk")
    c.ellipse(15, 16, 33, 25, "g_hi", "g_dk")
    c.line(20, 18, 25, 10, "g_br", 4)
    # Horned head & fangs
    c.poly([(22, 7), (33, 6), (37, 11), (31, 14), (22, 12)], "g_lime", "g_dk")
    c.dot(29, 9, "r_br")
    c.dot(35, 12, "white")
    c.dot(33, 13, "white")
    c.dot(35, 15, "g_lime")  # venom drop
    c.bevel_frame("g_br", "g_dk")
    return c


def art_grove_stag() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["g_dk", "g_mid", "g_hi", "g_br"], 0, 23)
    c.rect(0, 23, 47, 31, "g_lo")
    # Sunlit clearing
    c.ellipse(12, 4, 34, 22, "w_br")
    # Proud muscular stag silhouette in profile
    c.poly([(13, 16), (22, 14), (30, 14), (32, 19), (26, 22), (14, 21)], "wd_mid", "wd_dk")
    c.line(15, 21, 13, 29, "wd_dk", 2)
    c.line(18, 21, 19, 29, "wd_dk", 2)
    c.line(26, 21, 25, 29, "wd_dk", 2)
    c.line(29, 20, 31, 29, "wd_dk", 2)
    # Proud arched neck & sculpted head
    c.poly([(26, 16), (29, 9), (33, 9), (31, 18)], "wd_hi", "wd_dk")
    c.poly([(29, 8), (35, 9), (38, 12), (34, 13), (29, 12)], "wd_hi", "wd_dk")
    c.dot(33, 10, "ink")
    c.dot(37, 11, "wd_dk")
    # Sweeping mossy antlers
    c.line(30, 8, 25, 3, "bone_hi", 2)
    c.line(26, 5, 22, 5, "bone_hi")
    c.line(24, 3, 21, 2, "bone_hi")
    c.line(32, 8, 37, 3, "bone_hi", 2)
    c.line(35, 5, 40, 4, "bone_hi")
    c.line(38, 3, 41, 2, "bone_hi")
    c.dot(23, 3, "g_hi")
    c.dot(39, 3, "g_lime")
    c.dot(29, 6, "g_hi")
    c.bevel_frame("g_br", "g_dk")
    return c


def art_briar_surge() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["g_dk", "g_lo", "g_mid"], 0, 32)
    # Explosive golden-green aura behind
    c.ellipse(12, 6, 36, 28, "g_hi")
    c.ellipse(17, 10, 31, 25, "g_lime")
    # Thick erupting thorny vines
    for x0, y0, x1, y1, col in [
        (24, 31, 8, 6, "g_dk"),
        (24, 31, 24, 3, "g_mid"),
        (24, 31, 40, 6, "g_dk"),
        (17, 31, 16, 9, "g_mid"),
        (31, 31, 33, 10, "g_mid"),
    ]:
        c.line(x0, y0, x1, y1, col, 3)
        c.line(x0, y0, x1, y1, "g_br", 1)
    for tx, ty in [(13, 14), (24, 9), (35, 13), (20, 19), (29, 20)]:
        c.dot(tx, ty, "gold_hi")
    c.bevel_frame("g_lime", "g_dk")
    return c


def art_sapling_tender() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["g_dk", "g_lo", "g_mid"], 0, 26)
    c.rect(0, 26, 47, 31, "wd_lo")
    # Moss-cloaked druid
    c.poly([(11, 29), (14, 14), (25, 14), (28, 29)], "g_mid", "g_dk")
    c.ellipse(15, 7, 23, 15, "g_hi", "g_dk")
    c.ellipse(17, 9, 22, 13, "sk2_mid")
    c.dot(19, 11, "ink")
    c.dot(21, 11, "ink")
    # Cupped hands & glowing sprouting sapling with crisp angled leaves
    c.line(23, 21, 33, 21, "sk2_hi", 2)
    c.glow_ring(33, 16, 6, "g_br", 2)
    c.line(33, 21, 33, 14, "wd_mid", 2)
    c.poly([(33, 17), (27, 13), (29, 11), (33, 14)], "g_lime", "g_dk")
    c.poly([(33, 16), (39, 12), (37, 10), (33, 13)], "g_hi", "g_dk")
    c.dot(33, 11, "w_br")
    c.bevel_frame("g_br", "g_dk")
    return c


def art_canopy_guide() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["g_mid", "g_hi", "g_br"], 0, 14)
    c.rect(0, 14, 47, 31, "g_dk")
    # Sunlit bough platform
    c.line(0, 23, 47, 20, "wd_mid", 4)
    c.line(0, 21, 47, 18, "g_hi")
    # Ranger silhouette with recurve bow
    c.poly([(16, 22), (19, 11), (26, 11), (29, 22)], "g_lo", "ink")
    c.ellipse(19, 5, 26, 12, "g_mid", "ink")
    c.ellipse(21, 7, 25, 11, "sk3_mid")
    c.dot(24, 9, "white")
    # Recurve bow
    c.line(29, 7, 34, 14, "wd_hi", 2)
    c.line(34, 14, 29, 21, "wd_hi", 2)
    c.line(29, 7, 29, 21, "cream")
    c.line(26, 14, 38, 14, "gold_hi")
    c.bevel_frame("g_br", "g_dk")
    return c


def art_wild_blessing() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["g_dk", "g_mid", "g_hi"], 0, 32)
    # Sunbeam down center
    c.poly([(18, 0), (30, 0), (36, 31), (12, 31)], "w_br")
    # Ring of glowing emerald leaves
    c.ellipse(11, 4, 37, 28, None, "g_lime")
    for lx, ly in [(24, 4), (35, 9), (38, 17), (33, 25), (24, 28), (15, 25), (10, 17), (13, 9)]:
        c.ellipse(lx - 2, ly - 2, lx + 2, ly + 2, "g_mid", "g_lime")
    # Sprouting buds at center
    c.line(24, 25, 24, 13, "g_lo", 2)
    c.ellipse(20, 13, 24, 17, "g_hi")
    c.ellipse(24, 13, 28, 17, "g_lime")
    c.dot(24, 10, "gold_hi")
    c.bevel_frame("g_lime", "g_dk")
    return c


def art_elder_behemoth() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["sky_peach", "g_mid", "g_lo"], 0, 26)
    c.rect(0, 26, 47, 31, "g_dk")
    # Colossal mossy stone-and-bark beast
    c.poly([(7, 27), (10, 10), (24, 5), (38, 10), (41, 27)], "st_lo", "ink")
    # Moss & tiny trees on shoulders for immense scale
    c.ellipse(10, 6, 23, 13, "g_mid")
    c.ellipse(25, 6, 38, 13, "g_hi")
    c.poly([(14, 7), (16, 1), (18, 7)], "g_br")
    c.poly([(31, 7), (34, 1), (36, 7)], "g_lime")
    # Broad tusks & glowing eyes
    c.rect(18, 15, 30, 22, "wd_lo", "ink")
    c.dot(21, 17, "gold_hi")
    c.dot(27, 17, "gold_hi")
    c.poly([(16, 21), (13, 27), (19, 24)], "bone_hi")
    c.poly([(32, 21), (35, 27), (29, 24)], "bone_hi")
    c.rect(12, 24, 17, 29, "st_dk", "ink")
    c.rect(31, 24, 36, 29, "st_dk", "ink")
    c.bevel_frame("g_br", "g_dk")
    return c


def art_token_militia() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["w_hi", "sky_peach", "sand_hi"], 0, 22)
    c.rect(0, 22, 47, 31, "sand_lo")
    c.line(0, 22, 47, 22, "sand_hi")
    # Two side-by-side small militia figures with spears & shields
    for ox in (12, 27):
        # Spear
        c.line(ox + 9, 4, ox + 9, 26, "wd_hi", 1)
        c.poly([(ox + 9, 1), (ox + 7, 5), (ox + 11, 5)], "steel_br", "ink")
        # Tunic & cloak
        c.poly([(ox + 1, 26), (ox + 2, 15), (ox + 7, 15), (ox + 8, 26)], "cream", "ink")
        c.line(ox + 4, 16, ox + 4, 24, "gold_lo")
        # Head & cap helm
        c.ellipse(ox + 2, 8, ox + 7, 14, "sk2_mid", "ink")
        c.rect(ox + 1, 7, ox + 8, 10, "steel_hi", "ink")
        c.dot(ox + 6, 11, "ink")
        # Round wooden shield with gold rim
        c.ellipse(ox - 2, 15, ox + 4, 22, "wd_mid", "gold")
        c.dot(ox + 1, 18, "gold_hi")
    c.bevel_frame("w_br", "w_dk")
    return c


def art_token_sapling() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["g_mid", "g_hi", "g_br"], 0, 21)
    c.rect(0, 21, 47, 31, "g_dk")
    c.ellipse(6, 22, 42, 30, "g_lo")
    # Walking sprout legs & bark body
    c.line(20, 21, 17, 27, "wd_mid", 2)
    c.line(28, 21, 31, 27, "wd_mid", 2)
    c.ellipse(17, 12, 31, 24, "wd_mid", "ink")
    c.ellipse(19, 14, 28, 21, "wd_hi")
    # Bright glowing eyes
    c.dot(21, 17, "gold_hi")
    c.dot(27, 17, "gold_hi")
    # Leaf crest
    c.line(24, 12, 24, 6, "g_lo", 2)
    c.poly([(24, 9), (14, 5), (17, 12)], "g_hi", "g_dk")
    c.poly([(24, 9), (34, 4), (31, 12)], "g_lime", "g_dk")
    c.ellipse(22, 3, 26, 7, "g_lime")
    # Tiny moss flecks
    c.dot(11, 25, "g_hi")
    c.dot(37, 24, "g_lime")
    c.bevel_frame("g_lime", "g_dk")
    return c


def art_muster_banner() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["gold_lo", "gold", "w_br"], 0, 24)
    c.rect(0, 24, 47, 31, "w_dk")
    # Tilted wooden banner staff
    c.line(14, 28, 20, 3, "wd_hi", 2)
    c.dot(20, 2, "gold_hi")
    # Fluttering ivory-and-gold war banner
    c.poly([(20, 5), (41, 7), (36, 13), (42, 18), (18, 19)], "cream", "ink")
    c.line(20, 7, 38, 9, "gold_hi")
    c.line(19, 17, 39, 16, "gold_hi")
    # Sunburst emblem on banner
    c.ellipse(25, 9, 32, 16, "gold", "gold_dk")
    c.dot(28, 12, "w_br")
    # Raised spear tips along the bottom
    for sx in (6, 11, 24, 30, 36, 42):
        c.line(sx, 31, sx, 23, "wd_mid")
        c.poly([(sx, 20), (sx - 2, 24), (sx + 2, 24)], "steel_br", "ink")
    c.bevel_frame("gold_hi", "w_dk")
    return c


def art_grove_broodkeeper() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["sky_peach", "g_hi", "g_mid"], 0, 23)
    c.rect(0, 23, 47, 31, "g_dk")
    # Sunlit glade patch
    c.ellipse(10, 21, 38, 30, "g_lo")
    # Hooded green druid at center
    c.poly([(17, 26), (19, 13), (29, 13), (31, 26)], "g_lo", "ink")
    c.poly([(20, 25), (22, 15), (26, 15), (28, 25)], "g_mid")
    c.ellipse(19, 5, 29, 14, "g_mid", "ink")
    c.ellipse(21, 8, 27, 13, "sk1_mid")
    c.dot(23, 10, "ink")
    c.dot(26, 10, "ink")
    # Glowing druid staff
    c.line(31, 26, 33, 6, "wd_hi", 2)
    c.ellipse(30, 3, 36, 9, "gold_hi", "gold_dk")
    # Two tiny rising sprouts flanking the druid
    for lx in (10, 39):
        c.line(lx, 25, lx, 19, "wd_mid", 2)
        c.ellipse(lx - 3, 15, lx, 19, "g_hi")
        c.ellipse(lx, 15, lx + 3, 19, "g_lime")
        c.dot(lx, 22, "gold_hi")
    c.bevel_frame("g_br", "g_dk")
    return c


CARD_ART_LIST: list[tuple[str, Callable[[], PixelCanvas]]] = [
    # Lands (0..4)
    ("demo_plains", art_plains),
    ("demo_island", art_island),
    ("demo_swamp", art_swamp),
    ("demo_mountain", art_mountain),
    ("demo_forest", art_forest),
    # White (5..11)
    ("demo_ward_guard", art_ward_guard),
    ("demo_rally_guard", art_rally_guard),
    ("demo_sun_mending", art_sun_mending),
    ("demo_dawn_medic", art_dawn_medic),
    ("demo_lantern_squires", art_lantern_squires),
    ("demo_aegis_vow", art_aegis_vow),
    ("demo_solstice_captain", art_solstice_captain),
    # Blue (12..18)
    ("demo_wind_owl", art_wind_owl),
    ("demo_frost_bind", art_frost_bind),
    ("demo_deep_study", art_deep_study),
    ("demo_tide_courier", art_tide_courier),
    ("demo_glacier_mage", art_glacier_mage),
    ("demo_mist_drake", art_mist_drake),
    ("demo_aether_archivist", art_aether_archivist),
    # Black (19..25)
    ("demo_dusk_reaper", art_dusk_reaper),
    ("demo_shadow_sever", art_shadow_sever),
    ("demo_ash_imp", art_ash_imp),
    ("demo_crypt_acolyte", art_crypt_acolyte),
    ("demo_night_harvester", art_night_harvester),
    ("demo_grave_mentor", art_grave_mentor),
    ("demo_eclipse_sovereign", art_eclipse_sovereign),
    # Red (26..32)
    ("demo_spark_runner", art_spark_runner),
    ("demo_ember_knight", art_ember_knight),
    ("demo_cinder_bolt", art_cinder_bolt),
    ("demo_forge_hound", art_forge_hound),
    ("demo_pyre_acolyte", art_pyre_acolyte),
    ("demo_flame_lance", art_flame_lance),
    ("demo_cinder_phoenix", art_cinder_phoenix),
    # Green (33..39)
    ("demo_thorn_viper", art_thorn_viper),
    ("demo_grove_stag", art_grove_stag),
    ("demo_briar_surge", art_briar_surge),
    ("demo_sapling_tender", art_sapling_tender),
    ("demo_canopy_guide", art_canopy_guide),
    ("demo_wild_blessing", art_wild_blessing),
    ("demo_elder_behemoth", art_elder_behemoth),
    # Tokens & token makers (40..43)
    ("demo_token_militia", art_token_militia),
    ("demo_token_sapling", art_token_sapling),
    ("demo_muster_banner", art_muster_banner),
    ("demo_grove_broodkeeper", art_grove_broodkeeper),
    # v1.2-v1.4 Equipment, Aura, Exile, Counter, Dual Lands, Keywords, Attack Trigger (44..53)
    ("demo_iron_blade", lambda: art_iron_blade()),
    ("demo_wind_cloak", lambda: art_wind_cloak()),
    ("demo_sun_blessing", lambda: art_sun_blessing()),
    ("demo_banish_light", lambda: art_banish_light()),
    ("demo_arcane_halt", lambda: art_arcane_halt()),
    ("demo_sunlit_hollow", lambda: art_sunlit_hollow()),
    ("demo_ember_tarn", lambda: art_ember_tarn()),
    ("demo_moss_charger", lambda: art_moss_charger()),
    ("demo_spire_sentinel", lambda: art_spire_sentinel()),
    ("demo_dawn_striker", lambda: art_dawn_striker()),
]


def art_iron_blade() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["bg", "panel", "st_dk", "wd_dk"], 0, 26)
    c.rect(0, 25, 47, 31, "st_lo")
    c.line(0, 25, 47, 25, "st_hi")
    # Warm forge glow behind anvil
    c.ellipse(14, 6, 34, 24, "r_lo")
    c.ellipse(18, 9, 30, 21, "r_mid")
    # Diagonal forged broadsword
    c.line(12, 23, 35, 5, "steel_br", 4)
    c.line(13, 22, 36, 5, "white", 1)
    c.line(15, 22, 33, 8, "steel_dk", 1)
    # Crossguard & pommel
    c.line(13, 18, 20, 25, "gold_hi", 2)
    c.line(9, 25, 14, 21, "wd_hi", 2)
    c.ellipse(7, 24, 10, 27, "gold", "gold_dk")
    # Rising sparks
    for sx, sy, col in [(25, 7, "r_core"), (32, 13, "r_br"), (16, 11, "gold_hi"), (38, 10, "white")]:
        c.dot(sx, sy, col)
    c.bevel_frame("steel_hi", "ink")
    return c


def art_wind_cloak() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["u_dk", "u_mid", "u_hi", "u_br"], 0, 32)
    # Wind ribbons sweeping across sky
    c.line(2, 9, 21, 7, "cream")
    c.line(27, 6, 45, 9, "white")
    c.line(3, 22, 43, 19, "u_br")
    c.line(6, 26, 39, 24, "cream_lo")
    # Billowing winged cloak
    c.poly([(20, 6), (28, 6), (39, 17), (35, 27), (25, 24), (13, 28), (9, 17)], "teal_mid", "u_void")
    c.poly([(21, 7), (27, 7), (33, 18), (24, 21), (16, 19)], "teal_hi")
    c.line(18, 12, 12, 23, "u_br")
    c.line(30, 12, 34, 22, "u_br")
    # Feather clasp
    c.ellipse(21, 5, 27, 10, "gold_hi", "gold_dk")
    c.dot(24, 7, "white")
    c.line(24, 7, 30, 3, "cream")
    c.bevel_frame("u_br", "u_void")
    return c


def art_sun_blessing() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["w_dk", "w_lo", "gold_lo", "w_br"], 0, 32)
    # Halo sun rays
    for dx in (-18, -9, 0, 9, 18):
        c.line(24, 15, 24 + dx, 1, "gold_hi")
        c.line(24, 15, 24 + dx, 30, "w_br")
    # Radiant heart & laurel ring
    c.glow_ring(24, 15, 11, "white", 2)
    c.ellipse(16, 7, 32, 23, "gold_hi", "gold_dk")
    c.ellipse(19, 10, 29, 20, "white")
    # Stylized lifelink emblem (heart + sunburst cross)
    c.poly([(24, 20), (19, 15), (21, 12), (24, 14), (27, 12), (29, 15)], "r_hi", "gold_dk")
    c.dot(22, 14, "white")
    for sx, sy in [(9, 8), (39, 9), (10, 23), (38, 22)]:
        c.dot(sx, sy, "white")
    c.bevel_frame("gold_hi", "w_dk")
    return c


def art_banish_light() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["b_dk", "panel", "u_dk", "w_lo"], 0, 32)
    # Tall beam of light sealing a figure away
    c.poly([(16, 0), (32, 0), (38, 31), (10, 31)], "w_hi")
    c.poly([(20, 0), (28, 0), (31, 31), (17, 31)], "white")
    # Fading silhouette inside beam
    c.ellipse(21, 8, 27, 14, "steel_hi")
    c.poly([(18, 27), (20, 14), (28, 14), (30, 27)], "steel_hi")
    # Seal rings around pillar
    c.ellipse(13, 12, 35, 17, None, "gold")
    c.ellipse(11, 20, 37, 25, None, "gold_hi")
    for sx, sy in [(8, 7), (40, 8), (6, 20), (42, 19), (24, 4)]:
        c.dot(sx, sy, "w_br")
    c.bevel_frame("w_br", "b_void")
    return c


def art_arcane_halt() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["u_void", "u_dk", "u_lo", "b_dk"], 0, 32)
    # Incoming spark bolt stopped at barrier
    c.line(2, 16, 21, 16, "r_mid", 3)
    c.line(4, 16, 21, 16, "r_br", 1)
    # Hexagonal arcane ward wall
    c.poly([(23, 3), (27, 3), (31, 16), (27, 29), (23, 29), (20, 16)], "u_hi", "white")
    c.poly([(24, 6), (26, 6), (29, 16), (26, 26), (24, 26), (22, 16)], "u_br")
    # Rebound ring & shards
    c.glow_ring(21, 16, 6, "white", 2)
    for sx, sy in [(18, 9), (17, 23), (14, 12), (14, 20), (35, 10), (38, 21)]:
        c.dot(sx, sy, "u_br")
    c.line(30, 16, 44, 10, "u_mid")
    c.line(30, 16, 44, 22, "u_mid")
    c.bevel_frame("u_br", "u_void")
    return c


def art_sunlit_hollow() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["u_hi", "w_br", "g_lime", "g_hi"], 0, 17)
    # Warm sun peeking over emerald hollow
    c.ellipse(18, 3, 30, 15, "w_br")
    c.ellipse(20, 5, 28, 13, "white")
    # Left golden meadow hill, right lush mossy forest hill
    c.poly([(0, 18), (16, 13), (29, 21), (29, 31), (0, 31)], "w_mid")
    c.poly([(47, 17), (33, 12), (19, 21), (19, 31), (47, 31)], "g_lo")
    c.poly([(0, 23), (18, 20), (34, 22), (47, 19), (47, 31), (0, 31)], "g_mid")
    # Glowing sunlit creek winding through center
    c.poly([(22, 18), (26, 18), (29, 31), (16, 31)], "u_br")
    c.line(23, 21, 20, 29, "white")
    # Small trees on right & wheat on left
    c.ellipse(35, 9, 44, 18, "g_hi", "g_dk")
    c.rect(39, 17, 40, 22, "wd_lo")
    for x in (5, 9, 13):
        c.line(x, 28, x - 1, 22, "gold_hi")
    c.bevel_frame("g_br", "w_dk")
    return c


def art_ember_tarn() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["u_dk", "sky_plum", "r_lo", "r_hi"], 0, 16)
    # Jagged volcanic ridge behind blue pool
    c.poly([(0, 19), (9, 8), (18, 15), (30, 7), (39, 13), (47, 9), (47, 20), (0, 20)], "panel")
    c.line(30, 7, 33, 15, "r_hi")
    c.line(30, 7, 26, 14, "r_br")
    # Glowing magma vein
    c.line(31, 9, 29, 16, "r_core", 2)
    # Glass-blue thermal tarn
    c.grad_v(["u_br", "u_hi", "u_mid", "u_dk"], 16, 32)
    # Steam wisps rising
    for sx, sy in [(14, 14), (21, 12), (24, 15), (32, 14)]:
        c.line(sx, sy, sx + 2, sy - 4, "cream")
    # Orange reflections in water
    c.line(25, 19, 34, 19, "r_br")
    c.line(21, 23, 31, 23, "r_hi")
    c.line(8, 25, 19, 25, "u_br")
    c.line(15, 28, 36, 28, "u_hi")
    c.poly([(0, 22), (8, 24), (10, 31), (0, 31)], "st_dk")
    c.bevel_frame("u_hi", "r_dk")
    return c


def art_moss_charger() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["g_dk", "g_lo", "g_mid", "sand_lo"], 0, 26)
    c.rect(0, 25, 47, 31, "wd_dk")
    # Dust cloud behind charging beast
    c.ellipse(2, 19, 14, 28, "sand_mid")
    c.ellipse(6, 21, 17, 29, "sand_hi")
    # Hulking moss-armored beast charging right
    c.ellipse(12, 10, 33, 25, "wd_mid", "ink")
    c.poly([(13, 13), (20, 8), (30, 10), (33, 15), (15, 17)], "g_hi", "g_dk")
    c.line(18, 10, 27, 11, "g_lime")
    # Horned head lowered for trample
    c.poly([(31, 13), (41, 15), (39, 23), (30, 22)], "wd_hi", "ink")
    c.poly([(37, 16), (44, 11), (42, 18)], "bone_hi", "ink")
    c.dot(36, 17, "r_br")
    # Heavy legs
    c.rect(14, 22, 19, 29, "wd_lo", "ink")
    c.rect(26, 22, 31, 29, "wd_lo", "ink")
    c.dot(18, 13, "g_br")
    c.dot(24, 12, "g_lime")
    c.bevel_frame("g_hi", "g_dk")
    return c


def art_spire_sentinel() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["u_dk", "u_mid", "u_hi", "g_mid"], 0, 26)
    # Canopy branches & high rope bridge
    c.rect(0, 0, 6, 31, "wd_dk")
    c.rect(42, 0, 47, 31, "wd_dk")
    c.line(5, 22, 43, 22, "sand_lo", 2)
    c.line(5, 18, 43, 18, "sand_mid")
    # Sentinel scout aiming upward longbow (reach!)
    c.poly([(16, 23), (20, 13), (27, 13), (30, 23)], "g_lo", "ink")
    c.ellipse(19, 7, 26, 14, "sk2_mid", "ink")
    c.poly([(17, 9), (23, 4), (29, 8)], "g_hi", "ink")
    c.dot(24, 10, "ink")
    # Raised curved bow & arrow aimed at sky
    c.line(28, 7, 34, 15, "wd_hi", 2)
    c.line(34, 15, 29, 22, "wd_hi", 2)
    c.line(28, 7, 29, 22, "cream")
    c.line(22, 16, 39, 5, "bone_hi")
    c.poly([(39, 5), (36, 5), (38, 8)], "steel_br")
    # Distant soaring bird silhouette target
    c.line(35, 3, 38, 4, "ink")
    c.line(38, 4, 41, 2, "ink")
    c.bevel_frame("g_hi", "u_void")
    return c


def art_dawn_striker() -> PixelCanvas:
    c = PixelCanvas(48, 32)
    c.grad_v(["r_dk", "r_mid", "sky_peach", "gold_hi"], 0, 26)
    # Rising dawn sun behind knight
    c.ellipse(12, 5, 36, 29, "r_br")
    c.ellipse(16, 9, 32, 25, "r_core")
    c.rect(0, 25, 47, 31, "r_dk")
    # Dynamic forward-leaning knight
    c.poly([(10, 14), (26, 13), (18, 25), (4, 24)], "r_lo", "ink")
    c.rect(19, 13, 28, 22, "steel_br", "ink")
    c.line(21, 16, 27, 16, "gold_hi")
    c.ellipse(20, 6, 27, 13, "gold_hi", "ink")
    c.poly([(22, 3), (14, 5), (21, 8)], "r_hi")
    c.rect(22, 9, 26, 10, "ink")
    # Blazing charge lance/blade & lifelink spark trail
    c.line(27, 17, 44, 10, "white", 2)
    c.line(27, 18, 43, 12, "r_br", 1)
    c.line(19, 22, 16, 29, "steel_dk", 2)
    c.line(26, 22, 31, 29, "steel_dk", 2)
    for sx, sy in [(39, 6), (43, 14), (10, 9), (33, 21)]:
        c.dot(sx, sy, "white")
    c.bevel_frame("gold_hi", "r_dk")
    return c


# ---------------------------------------------------------------------------
# 10 NPC Portraits (32x32 px each, 5x2 grid)
# ---------------------------------------------------------------------------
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


def build_spritesheet(
    items: Sequence[tuple[str, Callable[[], PixelCanvas]]],
    cols: int,
    rows: int,
    fw: int,
    fh: int,
    png_path: Path,
    json_path: Path,
    transparent: bool = False,
) -> tuple[int, int, int, int]:
    assert len(items) <= cols * rows, f"Expected <= {cols * rows} items, got {len(items)}"
    sheet = Image.new("RGBA", (cols * fw, rows * fh), (0, 0, 0, 0) if transparent else C("bg"))
    entries: list[tuple[str, int, int, int, int]] = []
    for idx, (name, fn) in enumerate(items):
        gx = (idx % cols) * fw
        gy = (idx // cols) * fh
        frame = fn().img
        assert frame.size == (fw, fh), f"{name}: bad frame size {frame.size}"
        sheet.paste(frame, (gx, gy))
        entries.append((name, gx, gy, fw, fh))
    w, h, n_colors = save_indexed_png(sheet, png_path, transparent=transparent)
    write_spritesheet_json(json_path, entries)
    return w, h, n_colors, len(entries)


# ---------------------------------------------------------------------------
# Seamless-looping procedural retro chiptune synthesis (22050 Hz mono)
# ---------------------------------------------------------------------------
SAMPLE_RATE = 22050


def midi_freq(note: int) -> float:
    return 440.0 * (2.0 ** ((note - 69) / 12.0))


def add_tone_wrapped(
    buf: list[float],
    start_s: float,
    dur_s: float,
    freq: float,
    amp: float,
    wave_kind: str = "square",
    attack_s: float = 0.008,
    release_s: float = 0.04,
    duty: float = 0.5,
) -> None:
    total = len(buf)
    start_i = int(round(start_s * SAMPLE_RATE))
    length = max(1, int(round(dur_s * SAMPLE_RATE)))
    att_n = max(1, int(attack_s * SAMPLE_RATE))
    rel_n = max(1, int(release_s * SAMPLE_RATE))
    phase_inc = freq / SAMPLE_RATE
    phase = 0.0

    for i in range(length):
        if i < att_n:
            env = i / att_n
        elif i >= length - rel_n:
            env = max(0.0, (length - i) / rel_n)
        else:
            env = 1.0 - 0.18 * ((i - att_n) / max(1, length - att_n - rel_n))

        if wave_kind == "square":
            s = 1.0 if phase < duty else -1.0
        elif wave_kind == "triangle":
            s = 4.0 * abs(phase - 0.5) - 1.0
        elif wave_kind == "sine":
            s = math.sin(2.0 * math.pi * phase)
        elif wave_kind == "saw":
            s = 2.0 * phase - 1.0
        else:
            s = 0.0

        buf[(start_i + i) % total] += s * amp * env
        phase = (phase + phase_inc) % 1.0


def add_drum_wrapped(
    buf: list[float],
    start_s: float,
    kind: str,
    amp: float,
    rng: random.Random,
) -> None:
    total = len(buf)
    start_i = int(round(start_s * SAMPLE_RATE))
    if kind == "kick":
        length = int(0.11 * SAMPLE_RATE)
        phase = 0.0
        for i in range(length):
            t = i / length
            f = 150.0 * (1.0 - t) + 42.0 * t
            phase = (phase + f / SAMPLE_RATE) % 1.0
            env = (1.0 - t) ** 2.2
            buf[(start_i + i) % total] += math.sin(2.0 * math.pi * phase) * amp * env
    elif kind == "snare":
        length = int(0.095 * SAMPLE_RATE)
        for i in range(length):
            t = i / length
            env = (1.0 - t) ** 2.0
            noise = rng.uniform(-1.0, 1.0)
            body = math.sin(2.0 * math.pi * 190.0 * i / SAMPLE_RATE) * 0.35
            buf[(start_i + i) % total] += (noise * 0.75 + body) * amp * env
    elif kind == "hihat":
        length = int(0.032 * SAMPLE_RATE)
        for i in range(length):
            t = i / length
            env = (1.0 - t) ** 2.6
            noise = rng.uniform(-1.0, 1.0)
            buf[(start_i + i) % total] += noise * amp * env


def smooth_lowpass(buf: list[float], alpha: float) -> list[float]:
    # Prime state from tail so loop boundary stays seamless
    y = 0.0
    for s in buf[-256:]:
        y = y + alpha * (s - y)
    out = [0.0] * len(buf)
    for i, s in enumerate(buf):
        y = y + alpha * (s - y)
        out[i] = y
    return out


def normalize_and_transcode_ogg(samples: list[float], out_ogg: Path, target_peak: float = 0.84) -> int:
    peak = max((abs(s) for s in samples), default=1.0)
    gain = target_peak / peak if peak > 1e-6 else 1.0
    pcm = bytearray()
    for s in samples:
        val = int(max(-32767, min(32767, round(s * gain * 32767.0))))
        pcm.extend(val.to_bytes(2, byteorder="little", signed=True))

    with tempfile.TemporaryDirectory() as tmpdir:
        tmp_wav = Path(tmpdir) / f"{out_ogg.stem}.wav"
        with wave.open(str(tmp_wav), "wb") as wf:
            wf.setnchannels(1)
            wf.setsampwidth(2)
            wf.setframerate(SAMPLE_RATE)
            wf.writeframes(pcm)
        subprocess.run(
            [
                "ffmpeg",
                "-y",
                "-loglevel",
                "error",
                "-i",
                str(tmp_wav),
                "-c:a",
                "libvorbis",
                "-q:a",
                "3",
                str(out_ogg),
            ],
            check=True,
        )
    return out_ogg.stat().st_size


def synthesize_club_bgm() -> list[float]:
    """Warm, cozy sunset lounge loop: 80 BPM, 8 bars of 4/4 = exactly 24.0 s."""
    bpm = 80.0
    beat = 60.0 / bpm          # 0.75 s
    bar = beat * 4.0           # 3.00 s
    total_s = bar * 8.0        # 24.00 s
    buf = [0.0] * int(round(total_s * SAMPLE_RATE))

    # F major warm progression: Fmaj7, Cmaj7, Dm7, Am7, Bbmaj7, Fmaj7, Gm7, C7
    chords = [
        [53, 57, 60, 64],  # Fmaj7
        [48, 55, 59, 64],  # Cmaj7
        [50, 53, 57, 60],  # Dm7
        [45, 52, 55, 60],  # Am7
        [46, 53, 57, 62],  # Bbmaj7
        [53, 57, 60, 64],  # Fmaj7
        [43, 50, 53, 58],  # Gm7
        [48, 52, 55, 58],  # C7
    ]
    roots = [41, 48, 38, 45, 46, 41, 43, 48]

    for b, chord in enumerate(chords):
        t0 = b * bar
        # Soft pulsing pad chord
        for note in chord:
            add_tone_wrapped(buf, t0, bar * 0.96, midi_freq(note), 0.085, "triangle", 0.06, 0.25)
        # Warm walking triangle bass
        r = roots[b]
        bass_pat = [(0.0, r), (1.5, r + 7), (2.0, r + 5 if b % 2 == 0 else r + 3), (3.0, r + 7)]
        for offset_b, mn in bass_pat:
            add_tone_wrapped(buf, t0 + offset_b * beat, beat * 0.90, midi_freq(mn), 0.22, "triangle", 0.015, 0.08)

        # Delicate music-box harp arpeggio
        arp_order = [0, 1, 2, 3, 2, 1, 3, 2]
        for s_idx, ci in enumerate(arp_order):
            mn = chord[ci] + 12
            add_tone_wrapped(buf, t0 + s_idx * (beat * 0.5), beat * 0.65, midi_freq(mn), 0.065, "sine", 0.01, 0.14)

    # Gentle nostalgic lead melody (original composition, step = eighth note)
    melody: list[tuple[float, float, int]] = [
        # Bar 0 (Fmaj7)
        (0.0, 1.0, 72), (1.0, 0.5, 74), (1.5, 0.5, 76), (2.0, 1.5, 79), (3.5, 0.5, 76),
        # Bar 1 (Cmaj7)
        (4.0, 1.5, 76), (5.5, 0.5, 74), (6.0, 1.5, 72), (7.5, 0.5, 71),
        # Bar 2 (Dm7)
        (8.0, 1.0, 69), (9.0, 0.5, 72), (9.5, 0.5, 74), (10.0, 1.5, 77), (11.5, 0.5, 76),
        # Bar 3 (Am7)
        (12.0, 1.5, 72), (13.5, 0.5, 69), (14.0, 2.0, 72),
        # Bar 4 (Bbmaj7)
        (16.0, 1.0, 74), (17.0, 0.5, 77), (17.5, 0.5, 79), (18.0, 1.5, 81), (19.5, 0.5, 79),
        # Bar 5 (Fmaj7)
        (20.0, 1.0, 77), (21.0, 0.5, 76), (21.5, 0.5, 74), (22.0, 1.5, 72), (23.5, 0.5, 69),
        # Bar 6 (Gm7)
        (24.0, 1.0, 70), (25.0, 0.5, 74), (25.5, 0.5, 77), (26.0, 1.5, 74), (27.5, 0.5, 72),
        # Bar 7 (C7 turnaround)
        (28.0, 1.5, 70), (29.5, 0.5, 72), (30.0, 1.5, 69), (31.5, 0.5, 70),
    ]
    for start_b, len_b, mn in melody:
        add_tone_wrapped(
            buf,
            start_b * beat,
            len_b * beat * 0.92,
            midi_freq(mn),
            0.14,
            "square",
            0.015,
            0.10,
            duty=0.25,
        )

    return smooth_lowpass(buf, 0.28)


def synthesize_duel_bgm() -> list[float]:
    """Upbeat tactical battle pulse: 160 BPM, 16 bars of 4/4 = exactly 24.0 s."""
    bpm = 160.0
    beat = 60.0 / bpm          # 0.375 s
    bar = beat * 4.0           # 1.500 s
    total_s = bar * 16.0       # 24.000 s
    buf = [0.0] * int(round(total_s * SAMPLE_RATE))
    rng = random.Random(2026)

    # Dramatic D minor 16-bar battle progression
    prog = [
        (50, [62, 65, 69]),  # Dm
        (46, [58, 62, 65]),  # Bb
        (48, [60, 64, 67]),  # C
        (45, [57, 61, 64]),  # A
        (50, [62, 65, 69]),  # Dm
        (46, [58, 62, 65]),  # Bb
        (48, [60, 64, 67]),  # C
        (45, [57, 61, 64]),  # A
        (43, [55, 58, 62]),  # Gm
        (50, [62, 65, 69]),  # Dm
        (46, [58, 62, 65]),  # Bb
        (45, [57, 61, 64]),  # A
        (43, [55, 58, 62]),  # Gm
        (41, [53, 57, 60]),  # F
        (39, [51, 55, 58]),  # Eb
        (45, [57, 61, 64]),  # A7 tension
    ]

    for b, (bass_root, triad) in enumerate(prog):
        t0 = b * bar
        # Driving eighth-note octave bassline
        for e in range(8):
            note = bass_root - 12 if e % 2 == 0 else bass_root
            amp = 0.24 if e % 2 == 0 else 0.16
            add_tone_wrapped(buf, t0 + e * (beat * 0.5), beat * 0.42, midi_freq(note), amp, "triangle", 0.004, 0.025)

        # Crisp pulsing 16th-note chiptune arpeggio
        arp_seq = [0, 1, 2, 1, 0, 2, 1, 2]
        for e, ti in enumerate(arp_seq):
            mn = triad[ti] + (12 if (b >= 8 and e % 2 == 1) else 0)
            add_tone_wrapped(
                buf,
                t0 + e * (beat * 0.5),
                beat * 0.40,
                midi_freq(mn),
                0.085,
                "square",
                0.004,
                0.03,
                duty=0.125,
            )

        # Percussion groove
        add_drum_wrapped(buf, t0 + 0.0 * beat, "kick", 0.34, rng)
        add_drum_wrapped(buf, t0 + 1.0 * beat, "snare", 0.22, rng)
        add_drum_wrapped(buf, t0 + 2.0 * beat, "kick", 0.30, rng)
        add_drum_wrapped(buf, t0 + 2.5 * beat, "kick", 0.22 if b % 2 == 1 else 0.12, rng)
        add_drum_wrapped(buf, t0 + 3.0 * beat, "snare", 0.24, rng)
        for h in range(8):
            add_drum_wrapped(buf, t0 + h * (beat * 0.5), "hihat", 0.09 if h % 2 == 0 else 0.055, rng)

    # Tactical lead melody across 16 bars (original)
    lead_bars: list[list[tuple[float, float, int]]] = [
        [(0, 1, 74), (1, 0.5, 77), (1.5, 0.5, 79), (2, 1.5, 81), (3.5, 0.5, 79)],
        [(0, 1, 77), (1, 1, 74), (2, 1.5, 70), (3.5, 0.5, 72)],
        [(0, 1, 72), (1, 0.5, 74), (1.5, 0.5, 76), (2, 1.5, 79), (3.5, 0.5, 76)],
        [(0, 2, 76), (2, 1, 73), (3, 1, 74)],
        [(0, 1, 74), (1, 0.5, 77), (1.5, 0.5, 81), (2, 1, 82), (3, 1, 81)],
        [(0, 1.5, 79), (1.5, 0.5, 77), (2, 2, 74)],
        [(0, 1, 76), (1, 0.5, 79), (1.5, 0.5, 81), (2, 1, 84), (3, 1, 81)],
        [(0, 2, 81), (2, 2, 79)],
        # Bridge
        [(0, 1, 82), (1, 1, 79), (2, 1, 77), (3, 1, 74)],
        [(0, 1.5, 77), (1.5, 0.5, 79), (2, 2, 81)],
        [(0, 1, 79), (1, 1, 74), (2, 1.5, 77), (3.5, 0.5, 79)],
        [(0, 2, 81), (2, 1, 76), (3, 1, 73)],
        [(0, 1, 79), (1, 0.5, 82), (1.5, 0.5, 84), (2, 2, 82)],
        [(0, 1, 81), (1, 0.5, 79), (1.5, 0.5, 77), (2, 2, 77)],
        [(0, 1, 75), (1, 1, 79), (2, 1, 82), (3, 1, 79)],
        [(0, 1, 76), (1, 1, 79), (2, 1, 81), (3, 1, 85)],
    ]
    for b, notes in enumerate(lead_bars):
        t0 = b * bar
        for start_b, len_b, mn in notes:
            add_tone_wrapped(
                buf,
                t0 + start_b * beat,
                len_b * beat * 0.88,
                midi_freq(mn),
                0.15,
                "square",
                0.006,
                0.045,
                duty=0.5,
            )

    return smooth_lowpass(buf, 0.42)


def main() -> None:
    from demo_v2_assets import (
        make_overworld_sprites,
        make_v2_badges,
        make_v2_card_art,
        make_v2_portraits,
        synthesize_boss_bgm,
    )
    from demo_v25_assets import make_v25_card_art, make_v25_hub_stations
    from demo_v3_assets import make_v3_card_art, make_v3_hub_stations
    from demo_m8_audio import (
        synthesize_cup_bgm,
        synthesize_puzzle_bgm,
        synthesize_victory_bgm,
    )

    art_only = "--art-only" in sys.argv[1:]
    ART_DIR.mkdir(parents=True, exist_ok=True)
    AUDIO_DIR.mkdir(parents=True, exist_ok=True)

    full_card_art = (
        list(CARD_ART_LIST)
        + make_v2_card_art(PixelCanvas)
        + make_v25_card_art(PixelCanvas)
        + make_v3_card_art(PixelCanvas)
    )
    full_portraits = list(PORTRAIT_LIST) + make_v2_portraits(PixelCanvas)
    full_badges = list(BADGE_LIST) + make_v2_badges(PixelCanvas)
    overworld_items = (
        make_overworld_sprites(PixelCanvas)
        + make_v25_hub_stations(PixelCanvas)
        + make_v3_hub_stations(PixelCanvas)
    )

    ca_w, ca_h, ca_c, ca_n = build_spritesheet(
        full_card_art, 10, 15, 48, 32,
        ART_DIR / "card_art.png", ART_DIR / "card_art.json",
        transparent=False,
    )
    pr_w, pr_h, pr_c, pr_n = build_spritesheet(
        full_portraits, 4, 4, 32, 32,
        ART_DIR / "portraits.png", ART_DIR / "portraits.json",
        transparent=False,
    )
    bg_w, bg_h, bg_c, bg_n = build_spritesheet(
        full_badges, 6, 1, 24, 24,
        ART_DIR / "badges.png", ART_DIR / "badges.json",
        transparent=True,
    )
    ow_w, ow_h, ow_c, ow_n = build_spritesheet(
        overworld_items, 8, 6, 16, 16,
        ART_DIR / "overworld.png", ART_DIR / "overworld.json",
        transparent=True,
    )

    print(f"card_art.png : {ca_w}x{ca_h}, {ca_c} unique colors, {ca_n} frames")
    print(f"portraits.png: {pr_w}x{pr_h}, {pr_c} unique colors, {pr_n} frames")
    print(f"badges.png   : {bg_w}x{bg_h}, {bg_c} unique colors, {bg_n} frames")
    print(f"overworld.png: {ow_w}x{ow_h}, {ow_c} unique colors, {ow_n} frames")

    if not art_only:
        club_bytes = normalize_and_transcode_ogg(synthesize_club_bgm(), AUDIO_DIR / "club_bgm.ogg")
        duel_bytes = normalize_and_transcode_ogg(synthesize_duel_bgm(), AUDIO_DIR / "duel_bgm.ogg")
        boss_bytes = normalize_and_transcode_ogg(
            synthesize_boss_bgm(add_tone_wrapped, add_drum_wrapped, midi_freq, smooth_lowpass, SAMPLE_RATE),
            AUDIO_DIR / "boss_bgm.ogg",
        )
        cup_bytes = normalize_and_transcode_ogg(
            synthesize_cup_bgm(add_tone_wrapped, add_drum_wrapped, midi_freq, smooth_lowpass, SAMPLE_RATE),
            AUDIO_DIR / "cup_bgm.ogg",
        )
        puzzle_bytes = normalize_and_transcode_ogg(
            synthesize_puzzle_bgm(add_tone_wrapped, add_drum_wrapped, midi_freq, smooth_lowpass, SAMPLE_RATE),
            AUDIO_DIR / "puzzle_bgm.ogg",
        )
        victory_bytes = normalize_and_transcode_ogg(
            synthesize_victory_bgm(add_tone_wrapped, add_drum_wrapped, midi_freq, smooth_lowpass, SAMPLE_RATE),
            AUDIO_DIR / "victory_bgm.ogg",
        )
        print(f"club_bgm.ogg   : {club_bytes} bytes ({club_bytes / 1024:.1f} KB)")
        print(f"duel_bgm.ogg   : {duel_bytes} bytes ({duel_bytes / 1024:.1f} KB)")
        print(f"boss_bgm.ogg   : {boss_bytes} bytes ({boss_bytes / 1024:.1f} KB)")
        print(f"cup_bgm.ogg    : {cup_bytes} bytes ({cup_bytes / 1024:.1f} KB)")
        print(f"puzzle_bgm.ogg : {puzzle_bytes} bytes ({puzzle_bytes / 1024:.1f} KB)")
        print(f"victory_bgm.ogg: {victory_bytes} bytes ({victory_bytes / 1024:.1f} KB)")


if __name__ == "__main__":
    main()
