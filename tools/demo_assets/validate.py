"""Validation checks for ManaClub demo pack art, palette, audio, and C++ parity."""

from __future__ import annotations

import json
import math
import re
import struct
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
_VISITORS_ARRAY_RE = re.compile(
    r"constexpr\s+const\s+char\*\s+visitors\[\]\s*=\s*\{([^}]*)\};",
    re.DOTALL,
)
_C_STRING_RE = re.compile(r'"([^"]+)"')
_SLUG_RE = re.compile(r"^[a-z0-9_-]{1,64}$")
_OVERWORLD_DIRS = ("down", "up", "left", "right")
_OVERWORLD_STEPS = (0, 1)
# Matches world/pack.cpp: npc_rival walk sprites are optional (fall back to standard NPC sprites).
_OPTIONAL_ARCHETYPES = frozenset({"npc_rival"})
_DUEL_LOCKSTEP_STEMS = ("duel_tension_stem", "duel_low_life_stem")
_EXPECTED_AUDIO_SAMPLE_RATE = 22050
_MAX_PNG_DIMENSION = 16384
_MAX_VORBIS_HEADER_BYTES = 4 * 1024 * 1024
_MAX_VORBIS_COMMENT_STRING_BYTES = 1024 * 1024
_MAX_VORBIS_COMMENT_COUNT = 65536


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


def _is_json_int(value: object) -> bool:
    return isinstance(value, int) and not isinstance(value, bool)


def _is_json_finite_number(value: object) -> bool:
    if isinstance(value, bool):
        return False
    if isinstance(value, (int, float)):
        return math.isfinite(float(value))
    return False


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


def _parse_pack_assets_visitors(pack_assets_cpp: Path) -> set[str]:
    text = pack_assets_cpp.read_text(encoding="utf-8")
    visitors = _extract_c_string_array(text, _VISITORS_ARRAY_RE)
    return set(visitors) if visitors is not None else set()


def _validate_ogg_vorbis_header(ogg_path: Path) -> str | None:
    """Validate OggS framing and all 3 Vorbis header packets (mirrors pack_validator.cpp)."""
    try:
        file_size = ogg_path.stat().st_size
    except OSError as exc:
        return f"cannot stat {ogg_path}: {exc}"
    if file_size == 0:
        return f"{ogg_path.name}: Ogg Vorbis audio file is empty"

    try:
        with ogg_path.open("rb") as fh:
            total_read = 0
            stream_serial: int | None = None
            in_packet = False
            packets: list[bytes] = []
            current_packet = bytearray()

            def read_exact(count: int) -> bytes | None:
                nonlocal total_read
                if (
                    count > _MAX_VORBIS_HEADER_BYTES
                    or total_read > file_size
                    or count > file_size - total_read
                    or total_read > _MAX_VORBIS_HEADER_BYTES - count
                ):
                    return None
                if count == 0:
                    return b""
                chunk = fh.read(count)
                if len(chunk) != count:
                    return None
                total_read += count
                return chunk

            while len(packets) < 3:
                header = read_exact(27)
                if header is None:
                    return f"{ogg_path.name}: truncated or oversized Ogg page header"
                if header[:4] != b"OggS":
                    return f"{ogg_path.name}: missing OggS container header"
                if header[4] != 0:
                    return f"{ogg_path.name}: unsupported Ogg stream version {header[4]}"
                header_type = header[5]
                is_continuation = (header_type & 0x01) != 0
                is_bos = (header_type & 0x02) != 0
                (serial,) = struct.unpack_from("<I", header, 14)
                if stream_serial is None:
                    if not is_bos or is_continuation:
                        return f"{ogg_path.name}: first Ogg page must be BOS and non-continuation"
                    stream_serial = serial
                else:
                    if serial != stream_serial:
                        return (
                            f"{ogg_path.name}: unexpected logical bitstream serial "
                            "in Ogg Vorbis header"
                        )
                    if is_continuation != in_packet:
                        return (
                            f"{ogg_path.name}: Ogg continuation flag does not match "
                            "packet boundary"
                        )

                segment_count = header[26]
                if segment_count == 0:
                    return f"{ogg_path.name}: Ogg Vorbis header page has empty segment table"
                lacing = read_exact(segment_count)
                if lacing is None:
                    return f"{ogg_path.name}: truncated Ogg segment table"

                for seg in lacing:
                    if len(packets) >= 3:
                        break
                    if len(current_packet) > _MAX_VORBIS_HEADER_BYTES - seg:
                        return f"{ogg_path.name}: Vorbis header packet exceeds size limit"
                    part = read_exact(seg)
                    if part is None:
                        return f"{ogg_path.name}: truncated Ogg page body"
                    current_packet.extend(part)
                    in_packet = seg == 255
                    if not in_packet:
                        packets.append(bytes(current_packet))
                        current_packet.clear()
    except OSError as exc:
        return f"cannot read {ogg_path}: {exc}"

    # Packet 0: identification header (30 bytes).
    id_packet = packets[0]
    if len(id_packet) != 30 or id_packet[:7] != b"\x01vorbis":
        return f"{ogg_path.name}: malformed Vorbis identification header"
    (vorbis_version,) = struct.unpack_from("<I", id_packet, 7)
    if vorbis_version != 0:
        return f"{ogg_path.name}: unsupported Vorbis version {vorbis_version}"
    channels = id_packet[11]
    if channels < 1 or channels > 2:
        return (
            f"{ogg_path.name}: only mono (1) and stereo (2) Vorbis channels "
            f"are supported (got {channels})"
        )
    (sample_rate,) = struct.unpack_from("<I", id_packet, 12)
    if sample_rate < 8000 or sample_rate > 96000:
        return (
            f"{ogg_path.name}: Vorbis sample rate {sample_rate} Hz "
            "outside supported range 8000..96000 Hz"
        )
    bs0 = id_packet[28] & 0x0F
    bs1 = (id_packet[28] >> 4) & 0x0F
    if bs0 < 6 or bs0 > 13 or bs1 < 6 or bs1 > 13 or bs0 > bs1 or (id_packet[29] & 0x01) == 0:
        return f"{ogg_path.name}: invalid Vorbis blocksize or framing bit"

    # Packet 1: comment header.
    comment = packets[1]
    if len(comment) < 16 or comment[:7] != b"\x03vorbis":
        return f"{ogg_path.name}: malformed Vorbis comment header"
    pos = 7
    (vendor_len,) = struct.unpack_from("<I", comment, pos)
    pos += 4
    if vendor_len > _MAX_VORBIS_COMMENT_STRING_BYTES or vendor_len > len(comment) - pos:
        return f"{ogg_path.name}: Vorbis vendor string length exceeds packet bounds or limit"
    pos += vendor_len
    if len(comment) - pos < 4:
        return f"{ogg_path.name}: truncated Vorbis comment count"
    (comment_count,) = struct.unpack_from("<I", comment, pos)
    pos += 4
    if comment_count > _MAX_VORBIS_COMMENT_COUNT or comment_count * 4 > len(comment) - pos:
        return f"{ogg_path.name}: Vorbis comment list length exceeds packet bounds or limit"
    total_alloc = vendor_len + 1 + comment_count * 8
    for _ in range(comment_count):
        if len(comment) - pos < 4:
            return f"{ogg_path.name}: truncated Vorbis comment length"
        (comment_len,) = struct.unpack_from("<I", comment, pos)
        pos += 4
        if comment_len > _MAX_VORBIS_COMMENT_STRING_BYTES or comment_len > len(comment) - pos:
            return f"{ogg_path.name}: Vorbis comment string length exceeds packet bounds or limit"
        pos += comment_len
        total_alloc += comment_len + 1
        if total_alloc > _MAX_VORBIS_HEADER_BYTES:
            return f"{ogg_path.name}: Vorbis comment header exceeds memory safety limit"
    if pos >= len(comment) or (comment[pos] & 0x01) == 0:
        return f"{ogg_path.name}: missing Vorbis comment framing bit"

    # Packet 2: setup header.
    setup = packets[2]
    if len(setup) < 7 or setup[:7] != b"\x05vorbis":
        return f"{ogg_path.name}: malformed Vorbis setup header"
    return None


def _validate_sheet_png(
    png_path: Path,
    palette_values: set[RGBA],
) -> tuple[int, int, str, set[RGBA], list[str]]:
    errors: list[str] = []
    with Image.open(png_path) as img:
        mode = img.mode
        w, h = img.size
        pixels = get_pixels(img)

    if mode != "P":
        errors.append(
            f"{png_path.name}: expected 8-bit paletted PNG (mode 'P'), got {mode!r}"
        )

    unique_rgba = set(pixels)
    if len(unique_rgba) > MAX_PALETTE_COLORS:
        errors.append(
            f"{png_path.name}: {len(unique_rgba)} unique RGBA colors exceeds "
            f"{MAX_PALETTE_COLORS}"
        )
    off_palette = sorted(unique_rgba - palette_values)
    if off_palette:
        sample = off_palette[:5]
        errors.append(
            f"{png_path.name}: {len(off_palette)} colors not in canonical Retro Dusk PAL "
            f"(sample: {sample})"
        )
    return w, h, mode, unique_rgba, errors


def _load_sheet_frames(json_path: Path, img_w: int, img_h: int) -> tuple[list[str], list[str]]:
    errors: list[str] = []
    data = _load_json(json_path)
    unknown_root = sorted(set(data) - {"sprite_frames", "animation_strips"})
    if unknown_root:
        errors.append(f"{json_path.name}: unknown top-level keys {unknown_root}")

    frames = data.get("sprite_frames")
    if not isinstance(frames, list):
        return [], errors + [f"{json_path.name}: missing or non-list 'sprite_frames'"]

    names: list[str] = []
    seen: set[str] = set()
    for idx, entry in enumerate(frames):
        if not isinstance(entry, dict):
            errors.append(f"{json_path.name}: sprite_frames[{idx}] is not an object")
            continue
        unknown_frame = sorted(set(entry) - {"name", "position", "size", "origin", "rotated"})
        if unknown_frame:
            errors.append(f"{json_path.name}: sprite_frames[{idx}] has unknown keys {unknown_frame}")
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

        if "rotated" in entry:
            rotated = entry["rotated"]
            if not isinstance(rotated, bool):
                errors.append(f"{json_path.name}: frame {name!r} has non-boolean 'rotated'")
            elif rotated:
                errors.append(
                    f"{json_path.name}: frame {name!r} sets 'rotated: true', which is unsupported"
                )

        if not isinstance(pos, dict) or not isinstance(size, dict):
            errors.append(f"{json_path.name}: frame {name!r} missing position/size objects")
            continue
        x, y = pos.get("x"), pos.get("y")
        w, h = size.get("w"), size.get("h")
        if not all(_is_json_int(v) for v in (x, y, w, h)):
            errors.append(f"{json_path.name}: frame {name!r} has non-integer rect")
            continue
        if x < 0 or y < 0 or w <= 0 or h <= 0 or x + w > img_w or y + h > img_h:
            errors.append(
                f"{json_path.name}: frame {name!r} rect ({x},{y},{w},{h}) "
                f"out of bounds for {img_w}x{img_h}"
            )

    strips = data.get("animation_strips")
    if not isinstance(strips, list):
        errors.append(f"{json_path.name}: missing or non-list 'animation_strips'")
    else:
        strip_names: set[str] = set()
        allowed_strip_keys = {"name", "first_frame", "frame_count", "frame_time", "looping"}
        allowed_rect_keys = {"x", "y", "w", "h"}
        for idx, strip in enumerate(strips):
            if not isinstance(strip, dict):
                errors.append(f"{json_path.name}: animation_strips[{idx}] is not an object")
                continue
            unknown_strip = sorted(set(strip) - allowed_strip_keys)
            if unknown_strip:
                errors.append(
                    f"{json_path.name}: animation_strips[{idx}] has unknown keys {unknown_strip}"
                )
            s_name = strip.get("name")
            if not isinstance(s_name, str) or not s_name:
                errors.append(f"{json_path.name}: animation_strips[{idx}] missing valid 'name'")
                continue
            if s_name in strip_names:
                errors.append(f"{json_path.name}: duplicate animation strip {s_name!r}")
            strip_names.add(s_name)

            first = strip.get("first_frame")
            frame_count = strip.get("frame_count")
            frame_time = strip.get("frame_time")
            looping = strip.get("looping")
            valid_first_ints = False
            sx = sy = sw = sh = 0
            if not isinstance(first, dict):
                errors.append(
                    f"{json_path.name}: animation strip {s_name!r} missing 'first_frame' object"
                )
            else:
                unknown_first = sorted(set(first) - allowed_rect_keys)
                if unknown_first:
                    errors.append(
                        f"{json_path.name}: animation strip {s_name!r} first_frame "
                        f"has unknown keys {unknown_first}"
                    )
                sx, sy, sw, sh = first.get("x"), first.get("y"), first.get("w"), first.get("h")
                if not all(_is_json_int(v) for v in (sx, sy, sw, sh)):
                    errors.append(
                        f"{json_path.name}: animation strip {s_name!r} has non-integer first_frame"
                    )
                else:
                    valid_first_ints = True
            if not _is_json_int(frame_count) or frame_count < 0 or frame_count > _MAX_PNG_DIMENSION:
                errors.append(
                    f"{json_path.name}: animation strip {s_name!r} has invalid frame_count"
                )
            elif frame_count > 0 and valid_first_ints:
                last_x = sx + (frame_count - 1) * sw
                if (
                    sx < 0
                    or sy < 0
                    or sw <= 0
                    or sh <= 0
                    or sx + sw > img_w
                    or sy + sh > img_h
                    or last_x + sw > img_w
                ):
                    errors.append(
                        f"{json_path.name}: animation strip {s_name!r} "
                        f"({sx},{sy},{sw},{sh} x {frame_count}) out of bounds for {img_w}x{img_h}"
                    )
            if not _is_json_finite_number(frame_time) or float(frame_time) <= 0.0:
                errors.append(
                    f"{json_path.name}: animation strip {s_name!r} has non-positive frame_time"
                )
            if not isinstance(looping, bool):
                errors.append(
                    f"{json_path.name}: animation strip {s_name!r} has non-boolean looping"
                )

    return names, errors


def _compare_key_sets(
    label_a: str,
    keys_a: set[str],
    label_b: str,
    keys_b: set[str],
    allowed_extra_in_b: frozenset[str] = frozenset(),
) -> list[str]:
    errors: list[str] = []
    missing_in_b = sorted(keys_a - keys_b)
    extra_in_b = sorted(keys_b - keys_a - allowed_extra_in_b)
    if missing_in_b:
        errors.append(f"Keys in {label_a} missing from {label_b}: {missing_in_b}")
    if extra_in_b:
        errors.append(f"Keys in {label_b} missing from {label_a}: {extra_in_b}")
    return errors


def _read_ogg_vorbis_metrics(ogg_path: Path) -> tuple[int, int, int] | str:
    """Return ``(sample_rate, channels, eos_granule_pos)`` for a single-stream Ogg Vorbis file."""
    data = ogg_path.read_bytes()
    offset = 0
    stream_serial: int | None = None
    channels = 0
    sample_rate = 0
    eos_granule = -1
    first_page = True
    while offset < len(data):
        if offset + 27 > len(data) or data[offset : offset + 4] != b"OggS":
            return f"{ogg_path.name}: malformed Ogg page at offset {offset}"
        header_type = data[offset + 5]
        (granule,) = struct.unpack_from("<q", data, offset + 6)
        (serial,) = struct.unpack_from("<I", data, offset + 14)
        seg_count = data[offset + 26]
        table_end = offset + 27 + seg_count
        if table_end > len(data):
            return f"{ogg_path.name}: truncated Ogg segment table at offset {offset}"
        payload_size = sum(data[offset + 27 : table_end])
        payload_end = table_end + payload_size
        if payload_end > len(data):
            return f"{ogg_path.name}: truncated Ogg payload at offset {offset}"
        if first_page:
            first_page = False
            stream_serial = serial
            id_packet = data[table_end:payload_end]
            if len(id_packet) < 30 or id_packet[:7] != b"\x01vorbis":
                return f"{ogg_path.name}: missing Vorbis identification packet"
            channels = id_packet[11]
            (sample_rate,) = struct.unpack_from("<I", id_packet, 12)
        elif serial != stream_serial:
            return f"{ogg_path.name}: unexpected chained logical stream serial"
        if (header_type & 0x04) != 0:
            eos_granule = granule
        offset = payload_end
    if eos_granule < 0:
        return f"{ogg_path.name}: missing Ogg EOS page / granule position"
    return (sample_rate, channels, eos_granule)


def _check_audio_stem(
    label: str,
    stem: object,
    audio_dir: Path,
    checked_stems: set[str],
    report: VerificationReport,
) -> None:
    if not isinstance(stem, str) or not stem:
        report.errors.append(f"{label} must be a non-empty string")
        return
    if not _SLUG_RE.fullmatch(stem):
        report.errors.append(f"{label}={stem!r} is not a valid ASCII slug")
        return
    if stem in checked_stems:
        return
    checked_stems.add(stem)
    report.audio_files_checked += 1
    ogg_path = audio_dir / f"{stem}.ogg"
    if not ogg_path.exists():
        report.errors.append(f"{label}={stem!r} missing {ogg_path}")
        return
    header_err = _validate_ogg_vorbis_header(ogg_path)
    if header_err is not None:
        report.errors.append(f"{label}={stem!r}: {header_err}")


def verify_demo_assets(
    demo_dir: Path = DEMO_DIR,
    pack_assets_cpp: Path = PACK_ASSETS_CPP,
) -> VerificationReport:
    """Validate palette sync, PNG encoding/color cap, audio headers, and 1:1 sprite-key parity."""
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

        w, h, mode, unique_rgba, png_errors = _validate_sheet_png(png_path, palette_values)
        report.errors.extend(png_errors)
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

    # Validate stray PNGs in art/ with the exact same mode 'P', <=256, and canonical PAL checks.
    if art_dir.exists():
        known_pngs = {f"{name}.png" for name in SHEET_SPECS}
        for png_file in sorted(art_dir.glob("*.png")):
            if png_file.name not in known_pngs:
                w, h, _mode, unique_rgba, png_errors = _validate_sheet_png(png_file, palette_values)
                report.errors.extend(png_errors)
                combined_colors.update(unique_rgba)
                companion_json = png_file.with_suffix(".json")
                if companion_json.exists():
                    frame_names, frame_errors = _load_sheet_frames(companion_json, w, h)
                    report.errors.extend(frame_errors)
                    sheet_frame_sets[png_file.stem] = set(frame_names)

    report.combined_unique_colors = len(combined_colors)
    if report.combined_unique_colors > MAX_PALETTE_COLORS:
        report.errors.append(
            f"Combined demo art sheets use {report.combined_unique_colors} unique RGBA colors "
            f"(max {MAX_PALETTE_COLORS})"
        )

    # 1:1 sprite-key parity across pack.json, cards.json, clubs.json, rivals.json, tutorial.json, and PackAssets::load.
    pack_json = _load_json(demo_dir / "pack.json")
    art_sheets_cfg = pack_json.get("art_sheets")
    resolved_stems: dict[str, str] = {}
    if not isinstance(art_sheets_cfg, dict):
        report.errors.append("pack.json: missing or non-object 'art_sheets' section")
    else:
        for role, stem in art_sheets_cfg.items():
            if not isinstance(stem, str) or not stem:
                report.errors.append(f"pack.json: art_sheets.{role} must be a non-empty string")
                continue
            if not _SLUG_RE.fullmatch(stem):
                report.errors.append(f"pack.json: art_sheets.{role}={stem!r} is not a valid ASCII slug")
                continue
            resolved_stems[role] = stem
            if not (art_dir / f"{stem}.png").exists() or not (art_dir / f"{stem}.json").exists():
                report.errors.append(f"pack.json: art_sheets.{role}={stem!r} missing png/json")

    checked_audio_stems: set[str] = set()
    audio_cfg = pack_json.get("audio")
    if not isinstance(audio_cfg, dict):
        report.errors.append("pack.json: missing or non-object 'audio' section")
    else:
        for role, stem in audio_cfg.items():
            if role == "adaptive_layers":
                if not isinstance(stem, dict):
                    report.errors.append("pack.json: audio.adaptive_layers must be an object")
                    continue
                for base_stem, layer in stem.items():
                    if not isinstance(layer, dict):
                        report.errors.append(
                            f"pack.json: audio.adaptive_layers.{base_stem} must be an object"
                        )
                        continue
                    for layer_role in ("tension_stem", "low_life_stem"):
                        layer_stem = layer.get(layer_role)
                        if layer_stem is not None and layer_stem != "":
                            _check_audio_stem(
                                f"pack.json: audio.adaptive_layers.{base_stem}.{layer_role}",
                                layer_stem,
                                audio_dir,
                                checked_audio_stems,
                                report,
                            )
                continue
            _check_audio_stem(f"pack.json: audio.{role}", stem, audio_dir, checked_audio_stems, report)

    card_art_stem = resolved_stems.get("card_art")
    cards_json = _load_json(demo_dir / "cards.json")
    cards_list = cards_json.get("cards")
    if isinstance(cards_list, list) and card_art_stem and card_art_stem in sheet_frame_sets:
        card_art_keys: set[str] = set()
        for card in cards_list:
            if not isinstance(card, dict):
                continue
            art_key = card.get("art") or card.get("id")
            if isinstance(art_key, str) and art_key:
                card_art_keys.add(art_key)
            back_face = card.get("back_face")
            if isinstance(back_face, dict):
                back_art_key = back_face.get("art")
                if isinstance(back_art_key, str) and back_art_key:
                    card_art_keys.add(back_art_key)
        report.errors.extend(
            _compare_key_sets(
                "cards.json",
                card_art_keys,
                f"art/{card_art_stem}.json",
                sheet_frame_sets[card_art_stem],
            )
        )
    else:
        report.errors.append("cards.json: missing 'cards' list or resolved card_art sheet")

    clubs_json = _load_json(demo_dir / "clubs.json")
    clubs_list = clubs_json.get("clubs")
    portrait_keys: set[str] = set()
    club_overworld_keys: set[str] = set()
    badges_stem = resolved_stems.get("badges")
    if isinstance(clubs_list, list):
        badge_keys: set[str] = set()
        for club in clubs_list:
            if not isinstance(club, dict):
                continue
            club_id = club.get("id") or "<club>"
            b_key = club.get("badge_art") or club.get("id")
            if isinstance(b_key, str) and b_key:
                badge_keys.add(b_key)
            for bgm_field in ("room_bgm", "duel_bgm"):
                val = club.get(bgm_field)
                if val is not None and val != "":
                    _check_audio_stem(
                        f"clubs.json: clubs[{club_id}].{bgm_field}",
                        val,
                        audio_dir,
                        checked_audio_stems,
                        report,
                    )
            room = club.get("room")
            if isinstance(room, dict):
                for tile_field in ("floor_tile_key", "table_tile_key"):
                    tile_key = room.get(tile_field)
                    if isinstance(tile_key, str) and tile_key:
                        club_overworld_keys.add(tile_key)
            props = club.get("props")
            if isinstance(props, list):
                for prop in props:
                    if not isinstance(prop, dict):
                        continue
                    sprite_key = prop.get("sprite_key")
                    if isinstance(sprite_key, str) and sprite_key:
                        club_overworld_keys.add(sprite_key)
            npcs = club.get("npcs")
            if isinstance(npcs, list):
                for npc in npcs:
                    if not isinstance(npc, dict):
                        continue
                    npc_id = npc.get("id") or "<npc>"
                    p_key = npc.get("portrait") or npc.get("id")
                    if isinstance(p_key, str) and p_key:
                        portrait_keys.add(p_key)
                    npc_bgm = npc.get("duel_bgm")
                    if npc_bgm is not None and npc_bgm != "":
                        _check_audio_stem(
                            f"clubs.json: clubs[{club_id}].npcs[{npc_id}].duel_bgm",
                            npc_bgm,
                            audio_dir,
                            checked_audio_stems,
                            report,
                        )
        if badges_stem and badges_stem in sheet_frame_sets:
            report.errors.extend(
                _compare_key_sets(
                    "clubs.json badges",
                    badge_keys,
                    f"art/{badges_stem}.json",
                    sheet_frame_sets[badges_stem],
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
                arc_id = arc.get("id") or "<rival>"
                p_key = arc.get("portrait") or arc.get("id")
                if isinstance(p_key, str) and p_key:
                    portrait_keys.add(p_key)
                stages = arc.get("stages")
                if isinstance(stages, list):
                    for stage in stages:
                        if not isinstance(stage, dict):
                            continue
                        stage_id = stage.get("id") or "<stage>"
                        stage_bgm = stage.get("duel_bgm")
                        if stage_bgm is not None and stage_bgm != "":
                            _check_audio_stem(
                                f"rivals.json: rivals[{arc_id}].stages[{stage_id}].duel_bgm",
                                stage_bgm,
                                audio_dir,
                                checked_audio_stems,
                                report,
                            )

    tutorial_path = demo_dir / "tutorial.json"
    if tutorial_path.exists():
        tutorial_json = _load_json(tutorial_path)
        tutor_npc = tutorial_json.get("tutor_npc")
        if isinstance(tutor_npc, dict):
            p_key = tutor_npc.get("portrait") or tutor_npc.get("id")
            if isinstance(p_key, str) and p_key:
                portrait_keys.add(p_key)
            tutor_bgm = tutor_npc.get("duel_bgm")
            if tutor_bgm is not None and tutor_bgm != "":
                _check_audio_stem(
                    "tutorial.json: tutor_npc.duel_bgm",
                    tutor_bgm,
                    audio_dir,
                    checked_audio_stems,
                    report,
                )

    cosmetics_cfg = pack_json.get("cosmetics")
    if isinstance(cosmetics_cfg, list):
        for cos in cosmetics_cfg:
            if not isinstance(cos, dict):
                continue
            art_key = cos.get("art_key")
            if isinstance(art_key, str) and art_key:
                if cos.get("kind") == "avatar":
                    portrait_keys.add(art_key)
                elif cos.get("kind") == "playmat":
                    club_overworld_keys.add(art_key)

    portraits_stem = resolved_stems.get("portraits")
    if portraits_stem and portraits_stem in sheet_frame_sets:
        report.errors.extend(
            _compare_key_sets(
                "clubs/rivals/tutorial/avatars portraits",
                portrait_keys,
                f"art/{portraits_stem}.json",
                sheet_frame_sets[portraits_stem],
            )
        )

    overworld_stem = resolved_stems.get("overworld")
    pack_icon = pack_json.get("icon")
    if isinstance(pack_icon, str) and pack_icon:
        icon_pool = (
            (sheet_frame_sets.get(badges_stem, set()) if badges_stem else set())
            | (sheet_frame_sets.get(overworld_stem, set()) if overworld_stem else set())
        )
        if pack_icon not in icon_pool:
            report.errors.append(
                f"pack.json icon {pack_icon!r} missing from badges and overworld sheets"
            )

    if pack_assets_cpp.exists() and overworld_stem and overworld_stem in sheet_frame_sets:
        stations, archetypes = parse_pack_assets_overworld_keys(pack_assets_cpp)
        optional_visitors = _parse_pack_assets_visitors(pack_assets_cpp)
        report.station_keys_checked = len(stations)
        ow_frames = sheet_frame_sets[overworld_stem]
        ow_stations = {key for key in ow_frames if key.startswith("station_")}
        report.errors.extend(
            _compare_key_sets(
                "PackAssets::load stations[]",
                set(stations),
                f"art/{overworld_stem}.json station_*",
                ow_stations,
            )
        )

        ow_non_station = ow_frames - ow_stations
        expected_non_station: set[str] = set(club_overworld_keys) - set(stations)
        for arch in archetypes:
            arch_keys = {
                f"{arch}_{direction}_{step}"
                for direction in _OVERWORLD_DIRS
                for step in _OVERWORLD_STEPS
            }
            if arch in _OPTIONAL_ARCHETYPES:
                # Optional archetype (matches world/pack.cpp): omit completely or supply full 8-frame set.
                if any(k.startswith(f"{arch}_") for k in ow_non_station):
                    expected_non_station.update(arch_keys)
            else:
                expected_non_station.update(arch_keys)
        expected_non_station.update(ow_non_station & optional_visitors)

        report.errors.extend(
            _compare_key_sets(
                "PackAssets::load archetypes/room overworld keys",
                expected_non_station,
                f"art/{overworld_stem}.json non-station",
                ow_non_station,
            )
        )
    elif not pack_assets_cpp.exists():
        report.errors.append(f"Missing C++ asset loader source: {pack_assets_cpp}")

    # Validate spire.json assets, deck references, and floor coverage.
    spire_path = demo_dir / "spire.json"
    if spire_path.exists():
        spire_json = _load_json(spire_path)
        decks_path = demo_dir / "decks.json"
        known_deck_ids: set[str] = set()
        if decks_path.exists():
            decks_json = _load_json(decks_path)
            decks_list = decks_json.get("decks")
            if isinstance(decks_list, list):
                for deck in decks_list:
                    if isinstance(deck, dict) and isinstance(deck.get("id"), str):
                        known_deck_ids.add(deck["id"])
        icon_pool = (
            (sheet_frame_sets.get(badges_stem, set()) if badges_stem else set())
            | (sheet_frame_sets.get(overworld_stem, set()) if overworld_stem else set())
        )
        relics_list = spire_json.get("relics")
        if isinstance(relics_list, list):
            for relic in relics_list:
                if not isinstance(relic, dict):
                    continue
                relic_id = relic.get("id") or "<relic>"
                icon_key = relic.get("icon_key")
                if isinstance(icon_key, str) and icon_key and icon_pool and icon_key not in icon_pool:
                    report.errors.append(
                        f"spire.json: relics[{relic_id}].icon_key={icon_key!r} "
                        "missing from badges/overworld sheets"
                    )
        encounters_list = spire_json.get("encounters")
        if isinstance(encounters_list, list):
            tier_floors: dict[str, set[int]] = {"standard": set(), "elite": set(), "boss": set()}
            portrait_pool = sheet_frame_sets.get(portraits_stem, set()) if portraits_stem else set()
            for enc in encounters_list:
                if not isinstance(enc, dict):
                    continue
                enc_id = enc.get("id") or "<encounter>"
                enc_portrait = enc.get("portrait")
                if isinstance(enc_portrait, str) and enc_portrait and portrait_pool and enc_portrait not in portrait_pool:
                    report.errors.append(
                        f"spire.json: encounters[{enc_id}].portrait={enc_portrait!r} "
                        f"missing from art/{portraits_stem}.json"
                    )
                deck_id = enc.get("deck_id")
                if isinstance(deck_id, str) and deck_id and known_deck_ids and deck_id not in known_deck_ids:
                    report.errors.append(
                        f"spire.json: encounters[{enc_id}].deck_id={deck_id!r} "
                        "missing from decks.json"
                    )
                tier = enc.get("tier")
                f_min = enc.get("floor_min")
                f_max = enc.get("floor_max")
                if (
                    isinstance(tier, str)
                    and tier in tier_floors
                    and _is_json_int(f_min)
                    and _is_json_int(f_max)
                    and f_min <= f_max
                ):
                    tier_floors[tier].update(range(f_min, f_max + 1))
            missing_std = sorted(set(range(0, 7)) - tier_floors["standard"])
            if missing_std:
                report.errors.append(f"spire.json: standard encounters missing floors {missing_std}")
            missing_elite = sorted(set(range(2, 8)) - tier_floors["elite"])
            if missing_elite:
                report.errors.append(f"spire.json: elite encounters missing floors {missing_elite}")
            if 8 not in tier_floors["boss"]:
                report.errors.append("spire.json: boss encounters missing floor 8")

    # Validate beats.json speaker portraits.
    beats_path = demo_dir / "beats.json"
    if beats_path.exists():
        beats_json = _load_json(beats_path)
        beats_list = beats_json.get("beats")
        portrait_pool = sheet_frame_sets.get(portraits_stem, set()) if portraits_stem else set()
        if isinstance(beats_list, list):
            for beat in beats_list:
                if not isinstance(beat, dict):
                    continue
                beat_id = beat.get("id") or "<beat>"
                steps = beat.get("steps")
                if not isinstance(steps, list):
                    continue
                for step_idx, step in enumerate(steps):
                    if not isinstance(step, dict):
                        continue
                    sp = step.get("speaker_portrait")
                    if isinstance(sp, str) and sp and portrait_pool and sp not in portrait_pool:
                        report.errors.append(
                            f"beats.json: beats[{beat_id}].steps[{step_idx}].speaker_portrait={sp!r} "
                            f"missing from art/{portraits_stem}.json"
                        )

    # Validate pack.json locales[] manifest files and ui_strings key parity.
    locales_cfg = pack_json.get("locales")
    if isinstance(locales_cfg, list):
        ui_keys_by_locale: dict[str, set[str]] = {}
        seen_locale_codes: set[str] = set()
        for idx, entry in enumerate(locales_cfg):
            if not isinstance(entry, dict):
                report.errors.append(f"pack.json: locales[{idx}] must be an object")
                continue
            code = entry.get("code")
            rel_file = entry.get("file")
            if not isinstance(code, str) or not _SLUG_RE.fullmatch(code):
                report.errors.append(f"pack.json: locales[{idx}].code={code!r} is invalid")
                continue
            if code in seen_locale_codes:
                report.errors.append(f"pack.json: duplicate locale code {code!r}")
                continue
            seen_locale_codes.add(code)
            if not isinstance(rel_file, str) or not rel_file:
                report.errors.append(f"pack.json: locales[{idx}].file must be a non-empty string")
                continue
            loc_path = demo_dir / rel_file
            if not loc_path.exists():
                report.errors.append(f"pack.json: locales[{idx}].file={rel_file!r} missing on disk")
                continue
            loc_json = _load_json(loc_path)
            if loc_json.get("code") != code:
                report.errors.append(
                    f"{rel_file}: code={loc_json.get('code')!r} does not match manifest {code!r}"
                )
            ui_strings = loc_json.get("ui_strings")
            if isinstance(ui_strings, dict):
                ui_keys_by_locale[code] = set(ui_strings.keys())
            else:
                report.errors.append(f"{rel_file}: missing or non-object 'ui_strings'")
        if len(ui_keys_by_locale) > 1:
            base_code = sorted(ui_keys_by_locale.keys())[0]
            base_keys = ui_keys_by_locale[base_code]
            for other_code in sorted(ui_keys_by_locale.keys())[1:]:
                report.errors.extend(
                    _compare_key_sets(
                        f"locales/{base_code}.json ui_strings",
                        base_keys,
                        f"locales/{other_code}.json ui_strings",
                        ui_keys_by_locale[other_code],
                    )
                )

    # Validate adaptive audio layer sample rate, channel count, and phase-lock against base track.
    if isinstance(audio_cfg, dict) and isinstance(audio_cfg.get("adaptive_layers"), dict):
        for base_stem, layer in audio_cfg["adaptive_layers"].items():
            if not isinstance(layer, dict):
                continue
            base_ogg = audio_dir / f"{base_stem}.ogg"
            if not base_ogg.exists():
                continue
            base_metrics = _read_ogg_vorbis_metrics(base_ogg)
            if isinstance(base_metrics, str):
                report.errors.append(base_metrics)
                continue
            base_sr, base_ch, base_samples = base_metrics
            for stem_role in ("tension_stem", "low_life_stem"):
                stem_name = layer.get(stem_role)
                if not isinstance(stem_name, str) or not stem_name:
                    continue
                stem_ogg = audio_dir / f"{stem_name}.ogg"
                if not stem_ogg.exists():
                    continue
                stem_metrics = _read_ogg_vorbis_metrics(stem_ogg)
                if isinstance(stem_metrics, str):
                    report.errors.append(stem_metrics)
                    continue
                s_sr, s_ch, _s_samples = stem_metrics
                if s_sr != _EXPECTED_AUDIO_SAMPLE_RATE or s_ch != 1:
                    report.errors.append(
                        f"{stem_ogg.name}: expected {_EXPECTED_AUDIO_SAMPLE_RATE} Hz mono, "
                        f"got {s_sr} Hz ch={s_ch}"
                    )
                if stem_metrics != (base_sr, base_ch, base_samples):
                    report.errors.append(
                        f"{stem_ogg.name}: phase-lock mismatch vs {base_ogg.name} "
                        f"(expected {(base_sr, base_ch, base_samples)}, got {stem_metrics})"
                    )
    elif (audio_dir / "duel_bgm.ogg").exists():
        base_metrics = _read_ogg_vorbis_metrics(audio_dir / "duel_bgm.ogg")
        if isinstance(base_metrics, str):
            report.errors.append(base_metrics)
        else:
            for stem in _DUEL_LOCKSTEP_STEMS:
                stem_ogg = audio_dir / f"{stem}.ogg"
                if not stem_ogg.exists():
                    continue
                stem_metrics = _read_ogg_vorbis_metrics(stem_ogg)
                if isinstance(stem_metrics, str):
                    report.errors.append(stem_metrics)
                elif stem_metrics != base_metrics:
                    report.errors.append(
                        f"{stem_ogg.name}: phase-lock mismatch vs duel_bgm.ogg "
                        f"(expected {base_metrics}, got {stem_metrics})"
                    )

    return report
