"""Canonical Retro Dusk <=256-color palette and demo pack paths for ManaClub."""

from __future__ import annotations

import json
from pathlib import Path
from typing import Mapping

RGBA = tuple[int, int, int, int]
RGB = tuple[int, int, int]

MAX_PALETTE_COLORS = 256

REPO_ROOT = Path(__file__).resolve().parent.parent.parent
DEMO_DIR = REPO_ROOT / "content" / "packs" / "demo"
ART_DIR = DEMO_DIR / "art"
AUDIO_DIR = DEMO_DIR / "audio"
PALETTE_PATH = DEMO_DIR / "palette.json"
PACK_ASSETS_CPP = REPO_ROOT / "game" / "pack_assets.cpp"


def hex_rgb(value: str) -> RGB:
    """Parse a 6-digit hex color string into an ``(r, g, b)`` tuple."""
    h = value.lstrip("#")
    if len(h) != 6:
        raise ValueError(f"Expected 6-digit hex color, got {value!r}")
    return (int(h[0:2], 16), int(h[2:4], 16), int(h[4:6], 16))


def hex_rgba(value: str, a: int = 255) -> RGBA:
    """Parse a 6-digit hex color string into an ``(r, g, b, a)`` tuple."""
    r, g, b = hex_rgb(value)
    return (r, g, b, a)


def rgba_hex(color: RGBA) -> str:
    """Format the RGB channels of an RGBA tuple as lowercase 6-digit hex."""
    return f"{color[0]:02x}{color[1]:02x}{color[2]:02x}"


# Single canonical Retro Dusk master palette (strictly <= 256 entries).
PAL: dict[str, RGBA] = {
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

assert len(set(PAL.values())) <= MAX_PALETTE_COLORS, (
    f"Master palette exceeds {MAX_PALETTE_COLORS} colors: {len(set(PAL.values()))}"
)

# Mapping from content/packs/demo/palette.json hex keys to canonical PAL names.
PALETTE_JSON_KEY_MAP: dict[str, str] = {
    "bg_hex": "bg",
    "panel_hex": "panel",
    "border_hex": "border",
    "accent_hex": "gold",
    "text_hex": "cream",
}


def color(name: str) -> RGBA:
    """Return the RGBA tuple for a named entry in ``PAL``."""
    return PAL[name]


C = color


def load_palette_spec(palette_path: Path = PALETTE_PATH) -> dict[str, object]:
    """Load and return ``content/packs/demo/palette.json``."""
    data = json.loads(palette_path.read_text(encoding="utf-8"))
    if not isinstance(data, dict):
        raise ValueError(f"{palette_path}: expected JSON object")
    return data


def check_palette_sync(
    palette_path: Path = PALETTE_PATH,
    palette: Mapping[str, RGBA] = PAL,
) -> list[str]:
    """Verify the canonical palette stays <=256 colors and matches ``palette.json``."""
    errors: list[str] = []
    unique_colors = set(palette.values())
    if len(unique_colors) > MAX_PALETTE_COLORS:
        errors.append(
            f"Master palette has {len(unique_colors)} unique RGBA colors "
            f"(max {MAX_PALETTE_COLORS})"
        )

    if not palette_path.exists():
        errors.append(f"Missing palette spec: {palette_path}")
        return errors

    spec = load_palette_spec(palette_path)
    max_colors = spec.get("max_colors")
    if not isinstance(max_colors, int) or max_colors <= 0 or max_colors > MAX_PALETTE_COLORS:
        errors.append(f"{palette_path}: invalid max_colors={max_colors!r}")
    elif len(unique_colors) > max_colors:
        errors.append(
            f"Master palette has {len(unique_colors)} unique RGBA colors "
            f"(palette.json max_colors={max_colors})"
        )

    for json_key, pal_name in PALETTE_JSON_KEY_MAP.items():
        expected = spec.get(json_key)
        if not isinstance(expected, str):
            errors.append(f"{palette_path}: missing or non-string {json_key!r}")
            continue
        actual_rgba = palette.get(pal_name)
        if actual_rgba is None:
            errors.append(f"Master palette missing key {pal_name!r} for {json_key!r}")
            continue
        expected_norm = expected.lstrip("#").lower()
        actual_norm = rgba_hex(actual_rgba)
        if expected_norm != actual_norm:
            errors.append(
                f"Palette mismatch for {json_key} -> PAL[{pal_name!r}]: "
                f"palette.json has #{expected_norm}, PAL has #{actual_norm}"
            )
    return errors
