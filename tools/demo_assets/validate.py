"""Validation checks for ManaClub demo pack art, palette, audio, and C++ parity."""

from __future__ import annotations

import json
import re
from dataclasses import dataclass, field
from pathlib import Path

from PIL import Image

from .canvas import get_pixels
from .palette import (
    DEMO_DIR,
    MAX_PALETTE_COLORS,
    PACK_ASSETS_CPP,
    PAL,
    RGBA,
    check_palette_sync,
)
from .sheets import SHEET_SPECS

_STATIONS_ARRAY_RE = re.compile(
    r"constexpr\s+const\s+char\*\s+stations\[\]\s*=\s*\{([^}]*)\};",
    re.DOTALL,
)
_ARCHETYPES_ARRAY_RE = re.compile(
    r"constexpr\s+const\s+char\*\s+archetypes\[\]\s*=\s*\{([^}]*)\};",
    re.DOTALL,
)
_C_STRING_RE = re.compile(r'"([^"]+)"')


@dataclass
class VerificationReport:
    errors: list[str] = field(default_factory=list)
    sheet_stats: list[tuple[str, int, int, str, int, int]] = field(default_factory=list)
    combined_unique_colors: int = 0
    palette_color_count: int = 0
    audio_files_checked: int = 0
    station_keys_checked: int = 0

    @property
    def ok(self) -> bool:
        return not self.errors


def _load_json(path: Path) -> dict[str, object]:
    data = json.loads(path.read_text(encoding="utf-8"))
    if not isinstance(data, dict):
        raise ValueError(f"{path}: expected top-level JSON object")
    return data


def _extract_c_string_array(text: str, pattern: re.Pattern[str]) -> list[str] | None:
    match = pattern.search(text)
    if match is None:
        return None
    return _C_STRING_RE.findall(match.group(1))


def parse_pack_assets_overworld_keys(
    pack_assets_cpp: Path = PACK_ASSETS_CPP,
) -> tuple[list[str], list[str]]:
    """Parse ``stations[]`` and ``archetypes[]`` string arrays from ``game/pack_assets.cpp``."""
    text = pack_assets_cpp.read_text(encoding="utf-8")
    stations = _extract_c_string_array(text, _STATIONS_ARRAY_RE)
    archetypes = _extract_c_string_array(text, _ARCHETYPES_ARRAY_RE)
    if stations is None:
        raise ValueError(f"{pack_assets_cpp}: could not locate constexpr stations[] array")
    if archetypes is None:
        raise ValueError(f"{pack_assets_cpp}: could not locate constexpr archetypes[] array")
    return stations, archetypes


def _load_sheet_frames(json_path: Path, img_w: int, img_h: int) -> tuple[list[str], list[str]]:
    errors: list[str] = []
    data = _load_json(json_path)
    frames = data.get("sprite_frames")
    if not isinstance(frames, list):
        return [], [f"{json_path.name}: missing or non-list 'sprite_frames'"]

    names: list[str] = []
    seen: set[str] = set()
    for idx, entry in enumerate(frames):
        if not isinstance(entry, dict):
            errors.append(f"{json_path.name}: sprite_frames[{idx}] is not an object")
            continue
        name = entry.get("name")
        pos = entry.get("position")
        size = entry.get("size")
        if not isinstance(name, str) or not name:
            errors.append(f"{json_path.name}: sprite_frames[{idx}] missing valid 'name'")
            continue
        if name in seen:
            errors.append(f"{json_path.name}: duplicate sprite frame name {name!r}")
        seen.add(name)
        names.append(name)

        if not isinstance(pos, dict) or not isinstance(size, dict):
            errors.append(f"{json_path.name}: frame {name!r} missing position/size objects")
            continue
        x, y = pos.get("x"), pos.get("y")
        w, h = size.get("w"), size.get("h")
        if not all(isinstance(v, int) for v in (x, y, w, h)):
            errors.append(f"{json_path.name}: frame {name!r} has non-integer rect")
            continue
        if x < 0 or y < 0 or w <= 0 or h <= 0 or x + w > img_w or y + h > img_h:
            errors.append(
                f"{json_path.name}: frame {name!r} rect ({x},{y},{w},{h}) "
                f"out of bounds for {img_w}x{img_h}"
            )
    return names, errors


def _compare_key_sets(
    label_a: str,
    keys_a: set[str],
    label_b: str,
    keys_b: set[str],
) -> list[str]:
    errors: list[str] = []
    missing_in_b = sorted(keys_a - keys_b)
    extra_in_b = sorted(keys_b - keys_a)
    if missing_in_b:
        errors.append(f"Keys in {label_a} missing from {label_b}: {missing_in_b}")
    if extra_in_b:
        errors.append(f"Keys in {label_b} missing from {label_a}: {extra_in_b}")
    return errors


def verify_demo_assets(
    demo_dir: Path = DEMO_DIR,
    pack_assets_cpp: Path = PACK_ASSETS_CPP,
) -> VerificationReport:
    """Validate palette sync, PNG encoding/color cap, and 1:1 sprite-key parity."""
    report = VerificationReport()
    palette_values = set(PAL.values())
    report.palette_color_count = len(palette_values)

    report.errors.extend(check_palette_sync(demo_dir / "palette.json"))

    art_dir = demo_dir / "art"
    audio_dir = demo_dir / "audio"
    sheet_frame_sets: dict[str, set[str]] = {}
    combined_colors: set[RGBA] = set()

    for sheet_name, spec in SHEET_SPECS.items():
        png_path = art_dir / f"{sheet_name}.png"
        json_path = art_dir / f"{sheet_name}.json"
        if not png_path.exists():
            report.errors.append(f"Missing spritesheet PNG: {png_path}")
            continue
        if not json_path.exists():
            report.errors.append(f"Missing spritesheet JSON: {json_path}")
            continue

        with Image.open(png_path) as img:
            mode = img.mode
            w, h = img.size
            pixels = get_pixels(img)

        if mode != "P":
            report.errors.append(
                f"{png_path.name}: expected 8-bit paletted PNG (mode 'P'), got {mode!r}"
            )

        unique_rgba = set(pixels)
        if len(unique_rgba) > MAX_PALETTE_COLORS:
            report.errors.append(
                f"{png_path.name}: {len(unique_rgba)} unique RGBA colors exceeds "
                f"{MAX_PALETTE_COLORS}"
            )
        off_palette = sorted(unique_rgba - palette_values)
        if off_palette:
            sample = off_palette[:5]
            report.errors.append(
                f"{png_path.name}: {len(off_palette)} colors not in canonical Retro Dusk PAL "
                f"(sample: {sample})"
            )

        combined_colors.update(unique_rgba)
        frame_names, frame_errors = _load_sheet_frames(json_path, w, h)
        report.errors.extend(frame_errors)
        frame_set = set(frame_names)
        sheet_frame_sets[sheet_name] = frame_set
        report.sheet_stats.append((sheet_name, w, h, mode, len(unique_rgba), len(frame_names)))

        builder_names = [name for name, _fn in spec.items_fn()]
        if len(builder_names) != len(set(builder_names)):
            report.errors.append(f"tools.demo_assets sheet {sheet_name!r} has duplicate builder keys")
        report.errors.extend(
            _compare_key_sets(
                f"tools.demo_assets[{sheet_name}]",
                set(builder_names),
                f"art/{sheet_name}.json",
                frame_set,
            )
        )

    # Catch stray PNGs in art/ not tracked by SHEET_SPECS.
    if art_dir.exists():
        known_pngs = {f"{name}.png" for name in SHEET_SPECS}
        for png_file in sorted(art_dir.glob("*.png")):
            if png_file.name not in known_pngs:
                with Image.open(png_file) as img:
                    pixels = get_pixels(img)
                combined_colors.update(pixels)

    report.combined_unique_colors = len(combined_colors)
    if report.combined_unique_colors > MAX_PALETTE_COLORS:
        report.errors.append(
            f"Combined demo art sheets use {report.combined_unique_colors} unique RGBA colors "
            f"(max {MAX_PALETTE_COLORS})"
        )

    # 1:1 sprite-key parity across pack.json, cards.json, clubs.json, and PackAssets::load.
    pack_json = _load_json(demo_dir / "pack.json")
    art_sheets_cfg = pack_json.get("art_sheets")
    if isinstance(art_sheets_cfg, dict):
        for role, stem in art_sheets_cfg.items():
            if not isinstance(stem, str) or not stem:
                report.errors.append(f"pack.json: art_sheets.{role} must be a non-empty string")
                continue
            if not (art_dir / f"{stem}.png").exists() or not (art_dir / f"{stem}.json").exists():
                report.errors.append(f"pack.json: art_sheets.{role}={stem!r} missing png/json")

    audio_cfg = pack_json.get("audio")
    if isinstance(audio_cfg, dict):
        for role, stem in audio_cfg.items():
            if not isinstance(stem, str) or not stem:
                report.errors.append(f"pack.json: audio.{role} must be a non-empty string")
                continue
            ogg_path = audio_dir / f"{stem}.ogg"
            report.audio_files_checked += 1
            if not ogg_path.exists():
                report.errors.append(f"pack.json: audio.{role}={stem!r} missing {ogg_path}")

    cards_json = _load_json(demo_dir / "cards.json")
    cards_list = cards_json.get("cards")
    if isinstance(cards_list, list) and "card_art" in sheet_frame_sets:
        card_art_keys: set[str] = set()
        for card in cards_list:
            if not isinstance(card, dict):
                continue
            art_key = card.get("art") or card.get("id")
            if isinstance(art_key, str) and art_key:
                card_art_keys.add(art_key)
        report.errors.extend(
            _compare_key_sets(
                "cards.json",
                card_art_keys,
                "art/card_art.json",
                sheet_frame_sets["card_art"],
            )
        )
    else:
        report.errors.append("cards.json: missing 'cards' list or card_art sheet")

    clubs_json = _load_json(demo_dir / "clubs.json")
    clubs_list = clubs_json.get("clubs")
    portrait_keys: set[str] = set()
    if isinstance(clubs_list, list):
        badge_keys: set[str] = set()
        for club in clubs_list:
            if not isinstance(club, dict):
                continue
            b_key = club.get("badge_art") or club.get("id")
            if isinstance(b_key, str) and b_key:
                badge_keys.add(b_key)
            npcs = club.get("npcs")
            if isinstance(npcs, list):
                for npc in npcs:
                    if not isinstance(npc, dict):
                        continue
                    p_key = npc.get("portrait") or npc.get("id")
                    if isinstance(p_key, str) and p_key:
                        portrait_keys.add(p_key)
        if "badges" in sheet_frame_sets:
            report.errors.extend(
                _compare_key_sets(
                    "clubs.json badges",
                    badge_keys,
                    "art/badges.json",
                    sheet_frame_sets["badges"],
                )
            )
    else:
        report.errors.append("clubs.json: missing 'clubs' list")

    rivals_path = demo_dir / "rivals.json"
    if rivals_path.exists():
        rivals_json = _load_json(rivals_path)
        rivals_list = rivals_json.get("rivals")
        if isinstance(rivals_list, list):
            for arc in rivals_list:
                if not isinstance(arc, dict):
                    continue
                p_key = arc.get("portrait") or arc.get("id")
                if isinstance(p_key, str) and p_key:
                    portrait_keys.add(p_key)

    cosmetics_cfg = pack_json.get("cosmetics")
    if isinstance(cosmetics_cfg, list):
        for cos in cosmetics_cfg:
            if not isinstance(cos, dict):
                continue
            if cos.get("kind") == "avatar":
                art_key = cos.get("art_key")
                if isinstance(art_key, str) and art_key:
                    portrait_keys.add(art_key)

    if "portraits" in sheet_frame_sets:
        report.errors.extend(
            _compare_key_sets(
                "clubs/rivals/avatars portraits",
                portrait_keys,
                "art/portraits.json",
                sheet_frame_sets["portraits"],
            )
        )

    pack_icon = pack_json.get("icon")
    if isinstance(pack_icon, str) and pack_icon:
        icon_pool = sheet_frame_sets.get("badges", set()) | sheet_frame_sets.get("overworld", set())
        if pack_icon not in icon_pool:
            report.errors.append(
                f"pack.json icon {pack_icon!r} missing from art/badges.json and art/overworld.json"
            )

    if pack_assets_cpp.exists() and "overworld" in sheet_frame_sets:
        stations, archetypes = parse_pack_assets_overworld_keys(pack_assets_cpp)
        report.station_keys_checked = len(stations)
        ow_frames = sheet_frame_sets["overworld"]
        ow_stations = {key for key in ow_frames if key.startswith("station_")}
        report.errors.extend(
            _compare_key_sets(
                "PackAssets::load stations[]",
                set(stations),
                "art/overworld.json station_*",
                ow_stations,
            )
        )
        allowed_prefixes = tuple(f"{arch}_" for arch in archetypes)
        for key in sorted(ow_frames - ow_stations):
            if not key.startswith(allowed_prefixes):
                report.errors.append(
                    f"art/overworld.json frame {key!r} not covered by PackAssets::load archetypes[]"
                )
    elif not pack_assets_cpp.exists():
        report.errors.append(f"Missing C++ asset loader source: {pack_assets_cpp}")

    return report
