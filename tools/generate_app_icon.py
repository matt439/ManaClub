#!/usr/bin/env python3
"""Generate a multi-size original pixel-art Windows icon for ManaClub.

Reuses the exact ManaClub mana-crystal + gold-frame emblem and palette from
tools/generate_pwa_icons.py and writes crisp pixel-art frames into:
  - game/icons/manaclub.ico (16x16, 32x32, 48x48, 64x64, 128x128, 256x256)

Frames 48x48 through 256x256 are nearest-neighbor resamples of the canonical
64x64 emblem; 16x16 and 32x32 are rendered directly on native pixel grids from
the same palette and helpers so borders remain closed and crisp at small sizes.
"""

from __future__ import annotations

import sys
from pathlib import Path
from PIL import Image

TOOLS_DIR = Path(__file__).resolve().parent
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

from generate_pwa_icons import (  # noqa: E402
    PALETTE,
    draw_crystal,
    fill_rect,
    is_rounded_card_pixel,
    render_emblem,
    set_px,
)

REPO_ROOT = TOOLS_DIR.parent
OUT_PATH = REPO_ROOT / "game" / "icons" / "manaclub.ico"

BASE_GRID_SIZE = 64
ICON_SIZES: list[tuple[int, int]] = [
    (16, 16),
    (32, 32),
    (48, 48),
    (64, 64),
    (128, 128),
    (256, 256),
]

RGB = tuple[int, int, int]


def _make_backdrop(grid_size: int) -> list[list[RGB]]:
    grid: list[list[RGB]] = [
        [PALETTE["bg"] for _ in range(grid_size)] for _ in range(grid_size)
    ]
    cx = (grid_size - 1) / 2.0
    cy = (grid_size - 1) / 2.0
    for y in range(grid_size):
        for x in range(grid_size):
            dx = (x - cx) / (grid_size * 0.5)
            dy = (y - cy) / (grid_size * 0.5)
            d2 = dx * dx + dy * dy
            if d2 < 0.24:
                grid[y][x] = PALETTE["bg_glow2"]
            elif d2 < 0.44:
                grid[y][x] = PALETTE["bg_glow1"]
            elif d2 > 1.25:
                grid[y][x] = PALETTE["bg_dark"]
    return grid


def _grid_to_image(grid: list[list[RGB]]) -> Image.Image:
    size = len(grid)
    img = Image.new("RGB", (size, size))
    img.putdata([rgb for row in grid for rgb in row])
    return img


def render_emblem_32() -> Image.Image:
    """Render a crisp native 32x32 version of the ManaClub card + crystal emblem."""
    grid = _make_backdrop(32)
    x0, x1 = 7, 24  # width 18, symmetric around x=15.5
    y0, y1 = 4, 27  # height 24, symmetric around y=15.5

    # Soft drop shadow and 1px dark outer ink outline.
    for y in range(y0 + 1, y1 + 2):
        for x in range(x0 + 1, x1 + 2):
            if is_rounded_card_pixel(x, y, x0 + 1, y0 + 1, x1 + 1, y1 + 1, cut=1):
                set_px(grid, x, y, PALETTE["shadow"])
    for y in range(y0 - 1, y1 + 2):
        for x in range(x0 - 1, x1 + 2):
            if is_rounded_card_pixel(x, y, x0 - 1, y0 - 1, x1 + 1, y1 + 1, cut=2):
                set_px(grid, x, y, PALETTE["outline"])

    # Closed 1px beveled gold outer border + dark-gold inner trim.
    for y in range(y0, y1 + 1):
        for x in range(x0, x1 + 1):
            if not is_rounded_card_pixel(x, y, x0, y0, x1, y1, cut=1):
                continue
            if y == y0 or x == x0:
                color = PALETTE["gold_hi"]
            elif y == y1 or x == x1:
                color = PALETTE["gold_dk"]
            else:
                color = PALETTE["gold"]
            set_px(grid, x, y, color)

    fill_rect(grid, x0 + 1, y0 + 1, x1 - 1, y1 - 1, PALETTE["gold_dk"])

    # Inner slate card face.
    ix0, iy0 = x0 + 2, y0 + 2  # 9, 6
    ix1, iy1 = x1 - 2, y1 - 2  # 22, 25
    fill_rect(grid, ix0, iy0, ix1, iy1, PALETTE["card_top"])
    fill_rect(grid, ix0, 17, ix1, iy1, PALETTE["card_bot"])

    # Minimal header strip.
    fill_rect(grid, ix0 + 1, iy0, ix1 - 1, iy0 + 1, PALETTE["panel_line"])
    set_px(grid, ix1 - 2, iy0, PALETTE["gem_hi"])
    set_px(grid, ix1 - 1, iy0, PALETTE["gem_lit"])

    # Art window hosting the faceted mana crystal.
    ax0, ay0 = ix0 + 1, iy0 + 3  # 10, 9
    ax1, ay1 = ix1 - 1, iy1 - 5  # 21, 20
    fill_rect(grid, ax0 - 1, ay0 - 1, ax1 + 1, ay1 + 1, PALETTE["gold_mid"])
    art_cx = (ax0 + ax1) / 2.0
    art_cy = (ay0 + ay1) / 2.0
    for y in range(ay0, ay1 + 1):
        for x in range(ax0, ax1 + 1):
            dx = (x - art_cx) / max(1.0, (ax1 - ax0) * 0.5)
            dy = (y - art_cy) / max(1.0, (ay1 - ay0) * 0.5)
            d2 = dx * dx + dy * dy
            if d2 < 0.36:
                c = PALETTE["art_bg_hi"]
            elif d2 < 0.85:
                c = PALETTE["art_bg_mid"]
            else:
                c = PALETTE["art_bg_top"]
            set_px(grid, x, y, c)

    draw_crystal(grid, 15.5, ay0 + 1, ay1 - 1, 3.5)

    # Lower 5-color mana pip bar, symmetric across x=9..22 (14px wide).
    fill_rect(grid, ix0, iy1 - 3, ix1, iy1 - 3, PALETTE["panel_line"])
    fill_rect(grid, ix0, iy1 - 2, ix1, iy1, PALETTE["card_bot"])
    pip_colors = [
        PALETTE["pip_w"],
        PALETTE["pip_u"],
        PALETTE["pip_b"],
        PALETTE["pip_r"],
        PALETTE["pip_g"],
    ]
    for idx, pcol in enumerate(pip_colors):
        px = ix0 + idx * 3
        fill_rect(grid, px, iy1 - 1, px + 1, iy1, pcol)

    # Subtle ambient glints inside the frame margin.
    set_px(grid, x0 - 3, y0 + 5, PALETTE["gold_hi"])
    set_px(grid, x1 + 3, y1 - 6, PALETTE["gem_hi"])
    return _grid_to_image(grid)


def render_emblem_16() -> Image.Image:
    """Render a crisp native 16x16 version of the ManaClub card + crystal emblem."""
    grid = _make_backdrop(16)
    x0, x1 = 3, 12  # width 10, symmetric around x=7.5
    y0, y1 = 1, 14  # height 14, symmetric around y=7.5

    # Crisp 1px dark outline around the chamfered card.
    for y in range(y0 - 1, y1 + 2):
        for x in range(x0 - 1, x1 + 2):
            if is_rounded_card_pixel(x, y, x0 - 1, y0 - 1, x1 + 1, y1 + 1, cut=2):
                set_px(grid, x, y, PALETTE["outline"])

    # Closed 1px beveled gold card border.
    for y in range(y0, y1 + 1):
        for x in range(x0, x1 + 1):
            if not is_rounded_card_pixel(x, y, x0, y0, x1, y1, cut=1):
                continue
            if y == y0 or x == x0:
                color = PALETTE["gold_hi"]
            elif y == y1 or x == x1:
                color = PALETTE["gold_dk"]
            else:
                color = PALETTE["gold"]
            set_px(grid, x, y, color)

    # Inner slate face and art background.
    fill_rect(grid, x0 + 1, y0 + 1, x1 - 1, y1 - 1, PALETTE["art_bg_top"])
    fill_rect(grid, x0 + 1, y0 + 2, x1 - 1, y1 - 3, PALETTE["art_bg_mid"])
    fill_rect(grid, x0 + 1, y1 - 2, x1 - 1, y1 - 2, PALETTE["gold_mid"])
    fill_rect(grid, x0 + 1, y1 - 1, x1 - 1, y1 - 1, PALETTE["card_bot"])

    # Crisp centered 6x8 faceted mana crystal.
    crystal_rows: list[tuple[int, int, str]] = [
        (7, 3, "gem_hi"), (8, 3, "gem_lit"),
        (6, 4, "gem_hi"), (7, 4, "gem_spec"), (8, 4, "gem_lit"), (9, 4, "gem_mid"),
        (5, 5, "gem_hi"), (6, 5, "gem_spec"), (7, 5, "gem_hi"), (8, 5, "gem_lit"), (9, 5, "gem_mid"), (10, 5, "gem_dk"),
        (5, 6, "gem_lit"), (6, 6, "gem_hi"), (7, 6, "gem_hi"), (8, 6, "gem_mid"), (9, 6, "gem_mid"), (10, 6, "gem_dk"),
        (5, 7, "gem_lit"), (6, 7, "gem_lit"), (7, 7, "gem_mid"), (8, 7, "gem_mid"), (9, 7, "gem_dk"), (10, 7, "gem_dk"),
        (6, 8, "gem_lit"), (7, 8, "gem_mid"), (8, 8, "gem_mid"), (9, 8, "gem_dk"),
        (7, 9, "gem_mid"), (8, 9, "gem_dk"),
    ]
    gem_coords = {(x, y) for x, y, _ in crystal_rows}
    for x, y in gem_coords:
        for nx, ny in ((x - 1, y), (x + 1, y), (x, y - 1), (x, y + 1)):
            if (nx, ny) not in gem_coords:
                set_px(grid, nx, ny, PALETTE["gem_ink"])
    for x, y, key in crystal_rows:
        set_px(grid, x, y, PALETTE[key])

    return _grid_to_image(grid)


def _get_pixels(img: Image.Image) -> list[RGB]:
    rgb_img = img.convert("RGB")
    if hasattr(rgb_img, "get_flattened_data"):
        return list(rgb_img.get_flattened_data())
    return list(rgb_img.getdata())


def build_frames(base: Image.Image) -> list[Image.Image]:
    """Build crisp pixel-art RGBA frames for all target icon sizes."""
    native_overrides: dict[tuple[int, int], Image.Image] = {
        (16, 16): render_emblem_16(),
        (32, 32): render_emblem_32(),
    }
    frames: list[Image.Image] = []
    for size in ICON_SIZES:
        if size in native_overrides:
            frame = native_overrides[size].convert("RGBA")
        elif base.size == size:
            frame = base.convert("RGBA")
        else:
            frame = base.resize(size, Image.Resampling.NEAREST).convert("RGBA")
        frames.append(frame)
    return frames


def verify_ico(path: Path, expected_sizes: list[tuple[int, int]]) -> None:
    """Verify the saved .ico loads cleanly and contains every expected frame."""
    expected_set = set(expected_sizes)
    with Image.open(path) as ico:
        actual_sizes = set(ico.info.get("sizes", ()))
        if actual_sizes != expected_set:
            raise ValueError(
                f"{path.name}: expected sizes {sorted(expected_set)}, "
                f"got {sorted(actual_sizes)}"
            )
        for size in sorted(expected_set):
            ico.size = size
            ico.load()
            if ico.size != size:
                raise ValueError(
                    f"{path.name}: frame failed to decode at {size}, got {ico.size}"
                )
            unique_colors = len(set(_get_pixels(ico)))
            if unique_colors > 256:
                raise ValueError(
                    f"{path.name} ({size[0]}x{size[1]}): "
                    f"too many unique colors ({unique_colors} > 256)"
                )
            print(f"  verified {size[0]}x{size[1]}: {unique_colors} unique colors")


def main() -> None:
    base = render_emblem(BASE_GRID_SIZE)
    frames = build_frames(base)

    # Supply every exact pixel-art frame via append_images so Pillow's
    # ICO saver never falls back to Lanczos downscaling.
    largest = frames[-1]
    smaller = frames[:-1]

    OUT_PATH.parent.mkdir(parents=True, exist_ok=True)
    largest.save(
        OUT_PATH,
        format="ICO",
        sizes=ICON_SIZES,
        append_images=smaller,
    )

    verify_ico(OUT_PATH, ICON_SIZES)
    size_bytes = OUT_PATH.stat().st_size
    print(
        f"wrote {OUT_PATH.relative_to(REPO_ROOT)}: "
        f"{len(ICON_SIZES)} frames, {size_bytes} bytes"
    )


if __name__ == "__main__":
    main()
