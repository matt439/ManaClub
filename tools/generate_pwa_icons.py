#!/usr/bin/env python3
"""Generate deterministic <=256-color pixel-art PWA icons for ManaClub.

Outputs:
  - game/web/icons/icon-192.png (192x192, 64x64 grid scaled 3x)
  - game/web/icons/icon-512.png (512x512, 64x64 grid scaled 8x)
  - game/web/icons/apple-touch-icon.png (180x180, 60x60 grid scaled 3x)

All icons depict an original geometric ManaClub emblem (faceted mana crystal
centered inside a gold-bordered trading card frame) on a full-bleed deep navy
(#141824) background, padded cleanly inside the 80% maskable safe circle.
"""

from __future__ import annotations

from pathlib import Path
from PIL import Image

REPO_ROOT = Path(__file__).resolve().parent.parent
OUT_DIR = REPO_ROOT / "game" / "web" / "icons"

RGB = tuple[int, int, int]

# Core ManaClub palette (25 opaque RGB colors, strictly <= 256).
PALETTE: dict[str, RGB] = {
    # Background navy ramp
    "bg": (0x14, 0x18, 0x24),         # #141824 primary backdrop
    "bg_dark": (0x0F, 0x13, 0x1E),    # subtle outer corner depth
    "bg_glow1": (0x1A, 0x20, 0x33),   # subtle inner halo
    "bg_glow2": (0x21, 0x29, 0x42),   # subtle halo near card
    "shadow": (0x0A, 0x0D, 0x16),     # card drop shadow
    "outline": (0x08, 0x0A, 0x12),    # crisp pixel ink outline
    # Gold card frame ramp
    "gold": (0xF2, 0xC1, 0x4E),       # #f2c14e primary gold border
    "gold_hi": (0xFF, 0xE2, 0x8A),    # bright bevel highlight
    "gold_mid": (0xC9, 0x95, 0x2E),   # shaded bevel gold
    "gold_dk": (0x8C, 0x62, 0x19),    # deep antique gold recess
    # Card interior slate ramp
    "card_top": (0x1C, 0x24, 0x3B),   # upper inner face
    "card_bot": (0x15, 0x1B, 0x2C),   # lower inner face
    "art_bg_top": (0x16, 0x22, 0x3E), # art window sky top
    "art_bg_mid": (0x1B, 0x2E, 0x52), # art window mid glow
    "art_bg_hi": (0x23, 0x40, 0x6E),  # crystal back-glow in art box
    "panel_line": (0x3D, 0x4C, 0x70), # recessed card rule / bevel
    # Mana crystal ramp (cyan-sapphire faceted gem)
    "gem_ink": (0x0A, 0x16, 0x2E),    # crystal outline
    "gem_dk": (0x17, 0x3B, 0x8F),     # deep lower-right shadow facet
    "gem_mid": (0x24, 0x6B, 0xD6),    # core sapphire facet
    "gem_lit": (0x3C, 0xB8, 0xF0),    # bright cyan-blue facet
    "gem_hi": (0x8C, 0xED, 0xFF),     # crisp highlight facet
    "gem_spec": (0xE8, 0xFC, 0xFF),   # specular gleam pixel
    # Five subtle color-pie mana pips
    "pip_w": (0xF2, 0xE8, 0xC9),
    "pip_u": (0x4A, 0xA8, 0xFF),
    "pip_b": (0x9C, 0x73, 0xD9),
    "pip_r": (0xEB, 0x57, 0x57),
    "pip_g": (0x4E, 0xD1, 0x7A),
}


def set_px(grid: list[list[RGB]], x: int, y: int, color: RGB) -> None:
    h = len(grid)
    w = len(grid[0])
    if 0 <= x < w and 0 <= y < h:
        grid[y][x] = color


def fill_rect(grid: list[list[RGB]], x0: int, y0: int, x1: int, y1: int, color: RGB) -> None:
    for y in range(y0, y1 + 1):
        for x in range(x0, x1 + 1):
            set_px(grid, x, y, color)


def is_rounded_card_pixel(x: int, y: int, x0: int, y0: int, x1: int, y1: int, cut: int = 2) -> bool:
    """Return True if (x, y) lies inside a chamfered rectangle."""
    if x < x0 or x > x1 or y < y0 or y > y1:
        return False
    dx = min(x - x0, x1 - x)
    dy = min(y - y0, y1 - y)
    return (dx + dy) >= cut


def draw_star(grid: list[list[RGB]], cx: int, cy: int, color: RGB, arm_color: RGB | None = None) -> None:
    set_px(grid, cx, cy, color)
    if arm_color is not None:
        set_px(grid, cx - 1, cy, arm_color)
        set_px(grid, cx + 1, cy, arm_color)
        set_px(grid, cx, cy - 1, arm_color)
        set_px(grid, cx, cy + 1, arm_color)


def draw_crystal(
    grid: list[list[RGB]],
    cx: float,
    top_y: int,
    bot_y: int,
    half_w: float,
) -> None:
    """Draw a symmetric faceted hexagonal mana crystal with crisp pixel bevels."""
    height = bot_y - top_y
    mid_y = top_y + round(height * 0.44)
    upper_shoulder_y = top_y + round(height * 0.30)
    lower_shoulder_y = top_y + round(height * 0.66)

    def max_dx_at(y: int) -> float:
        if y < top_y or y > bot_y:
            return -1.0
        if y <= upper_shoulder_y:
            span = max(1, upper_shoulder_y - top_y)
            return 0.5 + (half_w - 0.5) * ((y - top_y) / span)
        if y <= lower_shoulder_y:
            return half_w
        span = max(1, bot_y - lower_shoulder_y)
        return 0.5 + (half_w - 0.5) * ((bot_y - y) / span)

    h = len(grid)
    w = len(grid[0])

    # Clean 1px dark crystal outline, strictly symmetric around cx.
    gem_mask: set[tuple[int, int]] = set()
    for y in range(top_y, bot_y + 1):
        mdx = max_dx_at(y)
        if mdx < 0:
            continue
        for x in range(0, w):
            if abs(x - cx) <= mdx + 0.01 and 0 <= y < h:
                gem_mask.add((x, y))

    for x, y in gem_mask:
        for nx, ny in ((x - 1, y), (x + 1, y), (x, y - 1), (x, y + 1)):
            if (nx, ny) not in gem_mask:
                set_px(grid, nx, ny, PALETTE["gem_ink"])

    # Fill crystal facets symmetrically around cx.
    for x, y in gem_mask:
        dx = x - cx
        mdx = max(1.0, max_dx_at(y) + 0.5)
        rx = dx / mdx  # symmetric around 0

        # Crisp cut-gem outer facets: left lit cyan, right deep sapphire.
        if y < mid_y:
            if dx < 0:
                color = PALETTE["gem_hi"] if rx < -0.25 else PALETTE["gem_lit"]
            else:
                color = PALETTE["gem_mid"] if rx < 0.42 else PALETTE["gem_dk"]
        else:
            if dx < 0:
                color = PALETTE["gem_lit"] if rx < -0.25 else PALETTE["gem_mid"]
            else:
                color = PALETTE["gem_dk"]

        # Sleek central vertical diamond table facet.
        table_dx = abs(dx) / max(1.0, half_w * 0.52)
        table_dy = abs(y - mid_y) / max(1.0, height * 0.34)
        if table_dx + table_dy <= 1.0:
            if dx < 0 and y < mid_y:
                color = PALETTE["gem_hi"]
            elif dx < 0 and y >= mid_y:
                color = PALETTE["gem_lit"]
            elif dx >= 0 and y < mid_y:
                color = PALETTE["gem_lit"]
            else:
                color = PALETTE["gem_mid"]

        set_px(grid, x, y, color)

    # Crisp specular highlight streak on upper-left table facet.
    left_center = int(cx - 1.5)
    set_px(grid, left_center, top_y + 3, PALETTE["gem_spec"])
    set_px(grid, left_center, top_y + 4, PALETTE["gem_spec"])
    set_px(grid, left_center - 1, top_y + 5, PALETTE["gem_spec"])
    set_px(grid, left_center - 1, top_y + 6, PALETTE["gem_hi"])
    set_px(grid, left_center - 2, top_y + 6, PALETTE["gem_hi"])

    # Tiny bottom-left facet glint for balance.
    set_px(grid, left_center, bot_y - 4, PALETTE["gem_hi"])
    set_px(grid, left_center, bot_y - 3, PALETTE["gem_lit"])


def render_emblem(grid_size: int) -> Image.Image:
    """Render the geometric ManaClub card + crystal emblem on a square pixel grid."""
    grid: list[list[RGB]] = [[PALETTE["bg"] for _ in range(grid_size)] for _ in range(grid_size)]
    cx = (grid_size - 1) / 2.0
    cy = (grid_size - 1) / 2.0

    # 1) Subtle stepped navy backdrop depth (opaque full-bleed #141824 outer edges).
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

    # 2) Card frame bounds — strictly inside the 80% maskable safe circle.
    # On 64x64: x=17..46 (w=30), y=11..52 (h=42); corner dist ~24.8 <= 25.6.
    # On 60x60: x=16..43 (w=28), y=10..49 (h=40); corner dist ~23.2 <= 24.0.
    card_w = 30 if grid_size == 64 else 28
    card_h = 42 if grid_size == 64 else 40
    x0 = (grid_size - card_w) // 2
    x1 = x0 + card_w - 1
    y0 = (grid_size - card_h) // 2
    y1 = y0 + card_h - 1

    # Soft offset drop shadow behind the card.
    for y in range(y0 + 2, y1 + 3):
        for x in range(x0 + 2, x1 + 3):
            if is_rounded_card_pixel(x, y, x0 + 2, y0 + 2, x1 + 2, y1 + 2, cut=2):
                set_px(grid, x, y, PALETTE["shadow"])

    # Outer 1px crisp dark ink outline around the gold card.
    for y in range(y0 - 1, y1 + 2):
        for x in range(x0 - 1, x1 + 2):
            if is_rounded_card_pixel(x, y, x0 - 1, y0 - 1, x1 + 1, y1 + 1, cut=3):
                set_px(grid, x, y, PALETTE["outline"])

    # Gold beveled card border (#f2c14e core).
    for y in range(y0, y1 + 1):
        for x in range(x0, x1 + 1):
            if not is_rounded_card_pixel(x, y, x0, y0, x1, y1, cut=2):
                continue
            if y == y0 or x == x0:
                color = PALETTE["gold_hi"]
            elif y == y1 or x == x1:
                color = PALETTE["gold_dk"]
            elif y == y0 + 1 or x == x0 + 1:
                color = PALETTE["gold"]
            elif y == y1 - 1 or x == x1 - 1:
                color = PALETTE["gold_mid"]
            else:
                color = PALETTE["gold"]
            set_px(grid, x, y, color)

    # Extra crisp bright bevel on top-left corner and deep shadow bottom-right corner.
    set_px(grid, x0 + 2, y0, PALETTE["gold_hi"])
    set_px(grid, x0, y0 + 2, PALETTE["gold_hi"])
    set_px(grid, x1 - 2, y1, PALETTE["gold_dk"])
    set_px(grid, x1, y1 - 2, PALETTE["gold_dk"])

    # 3) Inner card face (inset 3px from gold border).
    ix0, iy0 = x0 + 3, y0 + 3
    ix1, iy1 = x1 - 3, y1 - 3

    # Dark inner trim line between gold frame and slate card face.
    fill_rect(grid, ix0 - 1, iy0 - 1, ix1 + 1, iy1 + 1, PALETTE["gold_dk"])
    mid_face_y = (iy0 + iy1) // 2 + 2
    for y in range(iy0, iy1 + 1):
        c = PALETTE["card_top"] if y <= mid_face_y else PALETTE["card_bot"]
        for x in range(ix0, ix1 + 1):
            set_px(grid, x, y, c)

    # Subtle gold corner rivets inside the frame.
    for rx, ry in ((x0 + 1, y0 + 1), (x1 - 1, y0 + 1), (x0 + 1, y1 - 1), (x1 - 1, y1 - 1)):
        if is_rounded_card_pixel(rx, ry, x0, y0, x1, y1, cut=2):
            set_px(grid, rx, ry, PALETTE["gold_hi"])

    # 4) Upper title header bar on card (minimal geometric bar, no text).
    tx0, ty0 = ix0 + 1, iy0 + 1
    tx1, ty1 = ix1 - 1, iy0 + 3
    fill_rect(grid, tx0, ty0, tx1, ty1, PALETTE["panel_line"])
    fill_rect(grid, tx0 + 1, ty0 + 1, tx1 - 1, ty1 - 1, PALETTE["card_bot"])
    # Tiny mana gem dot on right side of header bar.
    set_px(grid, tx1 - 2, ty0 + 1, PALETTE["gem_hi"])
    set_px(grid, tx1 - 1, ty0 + 1, PALETTE["gem_lit"])

    # 5) Art window box hosting the radiant mana crystal.
    ax0, ay0 = ix0 + 1, ty1 + 2
    ax1, ay1 = ix1 - 1, iy1 - 8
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

    # 6) Five crisp color-pie mana pips vertically centered inside the lower bar.
    bar_y0 = ay1 + 2
    bar_y1 = iy1 - 1
    fill_rect(grid, ix0 + 1, bar_y0, ix1 - 1, bar_y1, PALETTE["panel_line"])
    fill_rect(grid, ix0 + 2, bar_y0 + 1, ix1 - 2, bar_y1 - 1, PALETTE["card_bot"])

    pip_colors = [
        PALETTE["pip_w"],
        PALETTE["pip_u"],
        PALETTE["pip_b"],
        PALETTE["pip_r"],
        PALETTE["pip_g"],
    ]
    pip_size = 2
    pip_gap = 2
    total_pip_w = len(pip_colors) * pip_size + (len(pip_colors) - 1) * pip_gap
    pip_start_x = int(round((grid_size - total_pip_w) / 2.0))
    pip_top_y = (bar_y0 + bar_y1 + 1 - pip_size) // 2
    for idx, pcol in enumerate(pip_colors):
        px = pip_start_x + idx * (pip_size + pip_gap)
        fill_rect(grid, px, pip_top_y, px + 1, pip_top_y + 1, pcol)

    # 7) Radiant faceted mana crystal cleanly framed inside the art window.
    crystal_top = ay0 + 2
    crystal_bot = ay1 - 2
    crystal_half_w = 6.5 if grid_size == 64 else 5.5
    draw_crystal(grid, cx, crystal_top, crystal_bot, crystal_half_w)

    # Subtle gold pixel sparkles symmetrically placed inside the art box corners.
    set_px(grid, ax0 + 1, ay0 + 1, PALETTE["gold_hi"])
    set_px(grid, ax1 - 1, ay0 + 2, PALETTE["gold"])
    set_px(grid, ax0 + 2, ay1 - 2, PALETTE["gold"])

    # Two subtle ambient diamond glints near the card inside the maskable safe zone.
    draw_star(grid, x0 - 4, y0 + 8, PALETTE["gold_hi"], PALETTE["gold_dk"])
    draw_star(grid, x1 + 4, y1 - 10, PALETTE["gem_hi"], PALETTE["art_bg_hi"])

    img = Image.new("RGB", (grid_size, grid_size))
    flat = [rgb for row in grid for rgb in row]
    img.putdata(flat)
    return img


def _get_pixels(img: Image.Image) -> list[RGB]:
    if hasattr(img, "get_flattened_data"):
        return list(img.get_flattened_data())
    return list(img.getdata())


def save_indexed_png(img: Image.Image, path: Path) -> tuple[int, int, int]:
    """Save opaque RGB image as exact palette-indexed 8-bit PNG (<= 256 colors)."""
    rgb_img = img.convert("RGB")
    raw_pixels = _get_pixels(rgb_img)
    unique = sorted(set(raw_pixels))
    if len(unique) > 256:
        raise ValueError(f"{path.name}: too many unique colors ({len(unique)} > 256)")

    color_to_idx = {rgb: i for i, rgb in enumerate(unique)}
    p_img = Image.new("P", rgb_img.size)
    palette_flat: list[int] = []
    for r, g, b in unique:
        palette_flat.extend([r, g, b])
    palette_flat.extend([0] * (768 - len(palette_flat)))
    p_img.putpalette(palette_flat)
    p_img.putdata([color_to_idx[px] for px in raw_pixels])

    path.parent.mkdir(parents=True, exist_ok=True)
    p_img.save(path, format="PNG", optimize=True)

    # Round-trip verification against saved file bytes.
    with Image.open(path) as check:
        check_rgb = check.convert("RGB")
        color_count = len(set(_get_pixels(check_rgb)))
        return check.size[0], check.size[1], color_count


def main() -> None:
    targets: list[tuple[str, int, int]] = [
        ("icon-192.png", 64, 3),
        ("icon-512.png", 64, 8),
        ("apple-touch-icon.png", 60, 3),
    ]

    cache: dict[int, Image.Image] = {}
    for filename, grid_size, scale in targets:
        base = cache.get(grid_size)
        if base is None:
            base = render_emblem(grid_size)
            cache[grid_size] = base

        out_size = (grid_size * scale, grid_size * scale)
        scaled = base.resize(out_size, Image.Resampling.NEAREST)
        out_path = OUT_DIR / filename
        w, h, num_colors = save_indexed_png(scaled, out_path)
        assert (w, h) == out_size, f"{filename}: expected {out_size}, got {(w, h)}"
        assert num_colors <= 256, f"{filename}: color count {num_colors} > 256"
        print(f"wrote {out_path.relative_to(REPO_ROOT)}: {w}x{h}, {num_colors} unique colors")


if __name__ == "__main__":
    main()
