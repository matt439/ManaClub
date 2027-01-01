"""Pixel drawing canvas and exact <=256-color paletted PNG exporter."""

from __future__ import annotations

import random
from pathlib import Path
from typing import Sequence

from PIL import Image, ImageDraw

from .palette import MAX_PALETTE_COLORS, RGBA, color


class PixelCanvas:
    """Crisp pixel-art drawing surface strictly backed by the canonical palette."""

    def __init__(self, w: int, h: int, bg: str = "bg") -> None:
        self.w = w
        self.h = h
        self.img = Image.new("RGBA", (w, h), color(bg))
        self.px = self.img.load()
        self.draw = ImageDraw.Draw(self.img)

    def dot(self, x: int, y: int, col: str) -> None:
        if 0 <= x < self.w and 0 <= y < self.h:
            self.px[x, y] = color(col)

    def rect(
        self,
        x0: int,
        y0: int,
        x1: int,
        y1: int,
        col: str,
        outline: str | None = None,
    ) -> None:
        self.draw.rectangle(
            [x0, y0, x1, y1],
            fill=color(col),
            outline=color(outline) if outline else None,
        )

    def line(
        self,
        x0: int,
        y0: int,
        x1: int,
        y1: int,
        col: str,
        width: int = 1,
    ) -> None:
        self.draw.line([x0, y0, x1, y1], fill=color(col), width=width)

    def ellipse(
        self,
        x0: int,
        y0: int,
        x1: int,
        y1: int,
        col: str | None,
        outline: str | None = None,
    ) -> None:
        self.draw.ellipse(
            [x0, y0, x1, y1],
            fill=color(col) if col else None,
            outline=color(outline) if outline else None,
        )

    def poly(
        self,
        pts: Sequence[tuple[int, int]],
        col: str | None,
        outline: str | None = None,
    ) -> None:
        self.draw.polygon(
            list(pts),
            fill=color(col) if col else None,
            outline=color(outline) if outline else None,
        )

    def grad_v(
        self,
        bands: Sequence[str],
        y0: int = 0,
        y1: int | None = None,
        dither: bool = True,
    ) -> None:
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
                    if 0.35 < frac < 0.65:
                        col = c1 if ((x + y) & 1) == 0 else c0
                    elif frac >= 0.65:
                        col = c1 if (frac > threshold or ((x & 1) == 0 and (y & 1) == 0)) else c0
                    else:
                        col = c0
                else:
                    col = c0 if frac < 0.5 else c1
                self.dot(x, y, col)

    def stars(
        self,
        seed: int,
        count: int,
        ymax: int,
        col: str = "cream",
        dim: str = "steel_hi",
    ) -> None:
        rng = random.Random(seed)
        for i in range(count):
            sx = rng.randint(1, self.w - 2)
            sy = rng.randint(1, max(1, ymax))
            self.dot(sx, sy, col if i % 3 == 0 else dim)

    def bevel_frame(
        self,
        hi: str = "border",
        lo: str = "ink",
        inner: str | None = None,
    ) -> None:
        w, h = self.w - 1, self.h - 1
        self.line(0, 0, w, 0, hi)
        self.line(0, 0, 0, h, hi)
        self.line(0, h, w, h, lo)
        self.line(w, 0, w, h, lo)
        if inner:
            self.draw.rectangle([1, 1, w - 1, h - 1], outline=color(inner))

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


def get_pixels(img: Image.Image) -> list[RGBA]:
    """Extract flattened RGBA pixel tuples using the non-deprecated Pillow API."""
    rgba = img if img.mode == "RGBA" else img.convert("RGBA")
    if hasattr(rgba, "get_flattened_data"):
        return list(rgba.get_flattened_data())
    return list(rgba.getdata())  # type: ignore[attr-defined]


def save_indexed_png(
    img: Image.Image,
    path: Path,
    transparent: bool = False,
) -> tuple[int, int, int]:
    """Save an image as an exact 8-bit paletted PNG (mode 'P', <=256 RGBA colors).

    When ``transparent=True``, palette indices preserve exact alpha values via
    the PNG ``tRNS`` chunk instead of falling back to 32-bit RGBA.
    """
    rgba = img.convert("RGBA")
    raw_pixels = get_pixels(rgba)
    unique = set(raw_pixels)
    if len(unique) > MAX_PALETTE_COLORS:
        raise ValueError(
            f"{path.name}: too many unique colors ({len(unique)} > {MAX_PALETTE_COLORS})"
        )

    if transparent:
        palette_entries = sorted(unique, key=lambda c: (c[3], c[0], c[1], c[2]))
        if len(palette_entries) > MAX_PALETTE_COLORS:
            raise ValueError(
                f"{path.name}: palette exceeds {MAX_PALETTE_COLORS} entries "
                f"({len(palette_entries)})"
            )
        color_to_idx = {entry: idx for idx, entry in enumerate(palette_entries)}
        pixel_indices = [color_to_idx[px] for px in raw_pixels]
    else:
        opaque_rgb = sorted({(r, g, b) for (r, g, b, _a) in unique})
        palette_entries = [(r, g, b, 255) for (r, g, b) in opaque_rgb]
        if len(palette_entries) > MAX_PALETTE_COLORS:
            raise ValueError(
                f"{path.name}: palette exceeds {MAX_PALETTE_COLORS} entries "
                f"({len(palette_entries)})"
            )
        rgb_to_idx = {(r, g, b): idx for idx, (r, g, b, _a) in enumerate(palette_entries)}
        pixel_indices = [rgb_to_idx[(r, g, b)] for (r, g, b, _a) in raw_pixels]

    p_img = Image.new("P", rgba.size)
    palette_flat: list[int] = []
    for r, g, b, _a in palette_entries:
        palette_flat.extend((r, g, b))
    palette_flat.extend([0] * (768 - len(palette_flat)))
    p_img.putpalette(palette_flat)
    p_img.putdata(pixel_indices)

    trns_bytes = bytes(a for (_r, _g, _b, a) in palette_entries)
    if transparent and any(a < 255 for a in trns_bytes):
        last_non_opaque = max(idx for idx, a in enumerate(trns_bytes) if a < 255)
        trns_trimmed = trns_bytes[: last_non_opaque + 1]
        p_img.save(path, format="PNG", optimize=True, transparency=trns_trimmed)
    else:
        p_img.save(path, format="PNG", optimize=True)

    with Image.open(path) as check:
        if check.mode != "P":
            raise RuntimeError(f"{path.name}: expected paletted mode 'P', got {check.mode!r}")
        check_pixels = get_pixels(check)
        if check_pixels != raw_pixels:
            raise RuntimeError(
                f"{path.name}: round-trip RGBA mismatch after paletted PNG export"
            )
        return check.size[0], check.size[1], len(set(check_pixels))
