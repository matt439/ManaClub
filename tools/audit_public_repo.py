#!/usr/bin/env python3
"""Audit public-repository hygiene, IP boundaries, and PNG palette limits.

Checks:
1. CMakeUserPresets.json is not tracked in git.
2. .gitmodules only references the external/labrador submodule (and no extra
   gitlink entries are tracked in git).
3. content/packs/ only contains demo/ (both tracked paths and local entries).
4. If IP_BOUNDARY_REGEX is set and non-empty, scans all tracked text files for
   matches (reporting file and line without echoing sensitive matched text).
5. Every tracked .png under content/packs/demo/art/ and game/web/icons/ has
   <= 256 unique RGBA colors (uses Pillow when installed, falling back to a
   pure stdlib struct/zlib PNG decoder).

Exit code 0 on pass, 1 on audit failure.
"""

from __future__ import annotations

import argparse
import os
import re
import struct
import subprocess
import sys
import zlib
from pathlib import Path

try:
    from PIL import Image  # type: ignore[import-not-found]
except ImportError:
    Image = None  # type: ignore[assignment]

MAX_UNIQUE_RGBA_COLORS = 256
ALLOWED_SUBMODULE = "external/labrador"
ALLOWED_PACK = "demo"
PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
PNG_AUDIT_PREFIXES = (
    "content/packs/demo/art/",
    "game/web/icons/",
)


def _run_git(repo_root: Path, args: list[str]) -> subprocess.CompletedProcess[bytes]:
    return subprocess.run(
        ["git", "-C", str(repo_root), *args],
        capture_output=True,
        check=False,
    )


def _list_tracked_files(repo_root: Path) -> list[str]:
    result = _run_git(repo_root, ["ls-files", "-z"])
    if result.returncode != 0:
        detail = result.stderr.decode("utf-8", errors="replace").strip()
        raise RuntimeError(f"git ls-files failed (exit {result.returncode}): {detail}")
    raw_paths = result.stdout.split(b"\x00")
    return [entry.decode("utf-8", errors="surrogateescape") for entry in raw_paths if entry]


def _list_gitlinks(repo_root: Path) -> list[str]:
    result = _run_git(repo_root, ["ls-files", "--stage", "-z"])
    if result.returncode != 0:
        detail = result.stderr.decode("utf-8", errors="replace").strip()
        raise RuntimeError(f"git ls-files --stage failed (exit {result.returncode}): {detail}")
    gitlinks: list[str] = []
    for record in result.stdout.split(b"\x00"):
        if not record:
            continue
        meta, sep, path_bytes = record.partition(b"\t")
        if not sep:
            continue
        fields = meta.split()
        if fields and fields[0] == b"160000":
            gitlinks.append(path_bytes.decode("utf-8", errors="surrogateescape"))
    return gitlinks


def _check_user_presets_untracked(tracked: list[str]) -> list[str]:
    errors: list[str] = []
    for rel in tracked:
        if Path(rel).name.casefold() == "cmakeuserpresets.json":
            errors.append(
                f"Tracked private preset file is forbidden in the public repo: {rel}"
            )
    return errors


def _parse_gitmodules(content: str) -> tuple[list[tuple[str, str | None, dict[str, str]]], list[str]]:
    sections: list[tuple[str, str | None, dict[str, str]]] = []
    errors: list[str] = []
    header_re = re.compile(r'^\s*\[([A-Za-z0-9-]+)(?:\s+"((?:\\.|[^"\\])*)")?\s*\]\s*(?:[#;].*)?$')
    current_type: str | None = None
    current_name: str | None = None
    current_kv: dict[str, str] = {}

    def flush() -> None:
        if current_type is not None:
            sections.append((current_type, current_name, dict(current_kv)))

    for lineno, raw_line in enumerate(content.splitlines(), start=1):
        line = raw_line.strip()
        if not line or line.startswith("#") or line.startswith(";"):
            continue
        match = header_re.match(raw_line)
        if match:
            flush()
            current_type = match.group(1).lower()
            raw_name = match.group(2)
            current_name = (
                re.sub(r'\\(.)', r'\1', raw_name) if raw_name is not None else None
            )
            current_kv = {}
            continue
        if current_type is None:
            errors.append(f".gitmodules:{lineno}: key/value outside section header: {line}")
            continue
        if "=" not in line:
            errors.append(f".gitmodules:{lineno}: malformed line (expected key = value): {line}")
            continue
        key, value = line.split("=", 1)
        current_kv[key.strip().lower()] = value.strip()

    flush()
    return sections, errors


def _check_gitmodules(repo_root: Path) -> list[str]:
    errors: list[str] = []
    gitmodules_path = repo_root / ".gitmodules"
    if not gitmodules_path.is_file():
        errors.append("Missing .gitmodules file (expected entry for external/labrador).")
    else:
        content = gitmodules_path.read_text(encoding="utf-8", errors="replace")
        sections, parse_errors = _parse_gitmodules(content)
        errors.extend(parse_errors)
        if not sections:
            errors.append(".gitmodules contains no submodule sections.")
        for sec_type, sec_name, kv in sections:
            if sec_type != "submodule":
                errors.append(
                    f".gitmodules contains unexpected section type '{sec_type}' "
                    f"(only submodule \"{ALLOWED_SUBMODULE}\" is allowed)."
                )
                continue
            sub_path = kv.get("path", "")
            if sec_name != ALLOWED_SUBMODULE or sub_path != ALLOWED_SUBMODULE:
                errors.append(
                    f".gitmodules references forbidden submodule "
                    f"name='{sec_name or ''}' path='{sub_path}' "
                    f"(only '{ALLOWED_SUBMODULE}' is allowed)."
                )
            if not kv.get("url", ""):
                errors.append(
                    f".gitmodules submodule '{sec_name or ''}' is missing a url."
                )

    for link in _list_gitlinks(repo_root):
        if link != ALLOWED_SUBMODULE:
            errors.append(
                f"Tracked gitlink submodule '{link}' is forbidden "
                f"(only '{ALLOWED_SUBMODULE}' is allowed)."
            )
    return errors


def _check_content_packs(repo_root: Path, tracked: list[str]) -> list[str]:
    errors: list[str] = []
    seen_forbidden: set[str] = set()

    for rel in tracked:
        if not rel.startswith("content/packs/"):
            continue
        remainder = rel[len("content/packs/"):]
        top_entry = remainder.split("/", 1)[0]
        if top_entry != ALLOWED_PACK:
            key = f"content/packs/{top_entry}"
            if key not in seen_forbidden:
                seen_forbidden.add(key)
                errors.append(
                    f"Tracked entry under content/packs/ is forbidden in the public repo: {key}"
                )

    packs_dir = repo_root / "content" / "packs"
    if not packs_dir.is_dir():
        errors.append("Missing required directory: content/packs/")
        return errors

    for entry in sorted(packs_dir.iterdir(), key=lambda p: p.name):
        if entry.name != ALLOWED_PACK or not entry.is_dir():
            key = f"content/packs/{entry.name}"
            if key not in seen_forbidden:
                seen_forbidden.add(key)
                errors.append(
                    f"Unexpected entry in public repo content/packs/: {key} "
                    f"(only '{ALLOWED_PACK}/' is allowed)."
                )
    return errors


def _check_ip_boundary_regex(repo_root: Path, tracked: list[str]) -> list[str]:
    pattern_text = os.environ.get("IP_BOUNDARY_REGEX", "")
    if not pattern_text:
        return []
    try:
        pattern = re.compile(pattern_text)
    except re.error as exc:
        return [f"Invalid IP_BOUNDARY_REGEX regular expression: {exc}"]

    errors: list[str] = []
    for rel in tracked:
        full_path = repo_root / rel
        if not full_path.is_file():
            continue
        data = full_path.read_bytes()
        if b"\x00" in data:
            continue
        text = data.decode("utf-8", errors="replace")
        for lineno, line in enumerate(text.splitlines(), start=1):
            if pattern.search(line):
                errors.append(f"{rel}:{lineno}: matched IP_BOUNDARY_REGEX")
    return errors


def _paeth_predictor(a: int, b: int, c: int) -> int:
    p = a + b - c
    pa = abs(p - a)
    pb = abs(p - b)
    pc = abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    if pb <= pc:
        return b
    return c


def _unfilter_scanlines(raw: bytes, height: int, stride: int, bpp: int) -> bytearray:
    expected = height * (1 + stride)
    if len(raw) < expected:
        raise ValueError(f"truncated inflated PNG image data ({len(raw)} < {expected})")
    pixels = bytearray(height * stride)
    src = 0
    for y in range(height):
        filter_type = raw[src]
        src += 1
        row_start = y * stride
        prev_start = (y - 1) * stride
        if filter_type == 0:
            pixels[row_start:row_start + stride] = raw[src:src + stride]
        elif filter_type == 1:
            for x in range(stride):
                left = pixels[row_start + x - bpp] if x >= bpp else 0
                pixels[row_start + x] = (raw[src + x] + left) & 0xFF
        elif filter_type == 2:
            for x in range(stride):
                up = pixels[prev_start + x] if y > 0 else 0
                pixels[row_start + x] = (raw[src + x] + up) & 0xFF
        elif filter_type == 3:
            for x in range(stride):
                left = pixels[row_start + x - bpp] if x >= bpp else 0
                up = pixels[prev_start + x] if y > 0 else 0
                pixels[row_start + x] = (raw[src + x] + ((left + up) >> 1)) & 0xFF
        elif filter_type == 4:
            for x in range(stride):
                left = pixels[row_start + x - bpp] if x >= bpp else 0
                up = pixels[prev_start + x] if y > 0 else 0
                up_left = pixels[prev_start + x - bpp] if (y > 0 and x >= bpp) else 0
                pixels[row_start + x] = (
                    raw[src + x] + _paeth_predictor(left, up, up_left)
                ) & 0xFF
        else:
            raise ValueError(f"unsupported PNG filter type {filter_type}")
        src += stride
    return pixels


def _unpack_samples(row: memoryview, width: int, bit_depth: int) -> list[int]:
    if bit_depth == 8:
        return list(row[:width])
    if bit_depth == 16:
        return [row[i * 2] for i in range(width)]
    samples: list[int] = []
    mask = (1 << bit_depth) - 1
    per_byte = 8 // bit_depth
    for byte_val in row:
        for slot in range(per_byte):
            shift = 8 - bit_depth * (slot + 1)
            samples.append((byte_val >> shift) & mask)
            if len(samples) == width:
                return samples
    return samples


def _count_unique_rgba_stdlib(path: Path, limit: int = MAX_UNIQUE_RGBA_COLORS) -> int:
    data = path.read_bytes()
    if len(data) < 8 or data[:8] != PNG_SIGNATURE:
        raise ValueError("not a valid PNG file (bad signature)")

    offset = 8
    width = 0
    height = 0
    bit_depth = 0
    color_type = 0
    compression = 0
    filter_method = 0
    interlace = 0
    palette = b""
    trns = b""
    idat_parts: list[bytes] = []
    saw_ihdr = False

    while offset + 8 <= len(data):
        length = struct.unpack_from(">I", data, offset)[0]
        chunk_type = data[offset + 4:offset + 8]
        chunk_start = offset + 8
        chunk_end = chunk_start + length
        if chunk_end + 4 > len(data):
            raise ValueError(f"truncated PNG chunk {chunk_type!r}")
        chunk_data = data[chunk_start:chunk_end]
        if chunk_type == b"IHDR":
            if length != 13:
                raise ValueError(f"invalid IHDR length {length}")
            width, height, bit_depth, color_type, compression, filter_method, interlace = (
                struct.unpack(">IIBBBBB", chunk_data)
            )
            saw_ihdr = True
        elif chunk_type == b"PLTE":
            palette = chunk_data
        elif chunk_type == b"tRNS":
            trns = chunk_data
        elif chunk_type == b"IDAT":
            idat_parts.append(chunk_data)
        elif chunk_type == b"IEND":
            break
        offset = chunk_end + 4

    if not saw_ihdr or width <= 0 or height <= 0:
        raise ValueError("PNG is missing a valid IHDR chunk")
    if compression != 0 or filter_method != 0:
        raise ValueError(
            f"unsupported PNG compression/filter method ({compression}/{filter_method})"
        )
    if interlace != 0:
        raise ValueError("interlaced PNGs are not supported by the stdlib fallback decoder")

    if color_type == 0:
        if bit_depth not in (1, 2, 4, 8, 16):
            raise ValueError(f"unsupported grayscale bit depth {bit_depth}")
        channels = 1
    elif color_type == 2:
        if bit_depth not in (8, 16):
            raise ValueError(f"unsupported RGB bit depth {bit_depth}")
        channels = 3
    elif color_type == 3:
        if bit_depth not in (1, 2, 4, 8):
            raise ValueError(f"unsupported indexed bit depth {bit_depth}")
        if not palette or len(palette) % 3 != 0:
            raise ValueError("indexed PNG is missing a valid PLTE chunk")
        channels = 1
    elif color_type == 4:
        if bit_depth not in (8, 16):
            raise ValueError(f"unsupported grayscale+alpha bit depth {bit_depth}")
        channels = 2
    elif color_type == 6:
        if bit_depth not in (8, 16):
            raise ValueError(f"unsupported RGBA bit depth {bit_depth}")
        channels = 4
    else:
        raise ValueError(f"unsupported PNG color type {color_type}")

    bits_per_pixel = channels * bit_depth
    stride = (width * bits_per_pixel + 7) // 8
    filter_bpp = max(1, (bits_per_pixel + 7) // 8)
    raw = zlib.decompress(b"".join(idat_parts))
    pixels = _unfilter_scanlines(raw, height, stride, filter_bpp)
    view = memoryview(pixels)

    seen: set[tuple[int, int, int, int]] = set()
    sample_bytes = 2 if bit_depth == 16 else 1

    if color_type == 3:
        num_entries = len(palette) // 3
        palette_rgba = [
            (
                palette[i * 3],
                palette[i * 3 + 1],
                palette[i * 3 + 2],
                trns[i] if i < len(trns) else 255,
            )
            for i in range(num_entries)
        ]
        for y in range(height):
            row = view[y * stride:(y + 1) * stride]
            for idx in _unpack_samples(row, width, bit_depth):
                if idx >= num_entries:
                    raise ValueError(f"palette index {idx} out of range ({num_entries})")
                seen.add(palette_rgba[idx])
                if len(seen) > limit:
                    return len(seen)
    elif color_type == 0:
        max_sample = (1 << bit_depth) - 1
        transparent_gray = struct.unpack(">H", trns)[0] if len(trns) >= 2 else None
        for y in range(height):
            row = view[y * stride:(y + 1) * stride]
            if bit_depth == 16:
                for x in range(width):
                    val16 = struct.unpack_from(">H", row, x * 2)[0]
                    gray8 = val16 >> 8
                    alpha = 0 if transparent_gray == val16 else 255
                    seen.add((gray8, gray8, gray8, alpha))
                    if len(seen) > limit:
                        return len(seen)
            else:
                for val in _unpack_samples(row, width, bit_depth):
                    gray8 = val if bit_depth == 8 else (val * 255) // max_sample
                    alpha = 0 if transparent_gray == val else 255
                    seen.add((gray8, gray8, gray8, alpha))
                    if len(seen) > limit:
                        return len(seen)
    elif color_type == 2:
        transparent_rgb = struct.unpack(">HHH", trns[:6]) if len(trns) >= 6 else None
        for y in range(height):
            row = view[y * stride:(y + 1) * stride]
            for x in range(width):
                base = x * 3 * sample_bytes
                if sample_bytes == 2:
                    r16, g16, b16 = struct.unpack_from(">HHH", row, base)
                    alpha = 0 if transparent_rgb == (r16, g16, b16) else 255
                    seen.add((r16 >> 8, g16 >> 8, b16 >> 8, alpha))
                else:
                    r, g, b = row[base], row[base + 1], row[base + 2]
                    alpha = 0 if transparent_rgb == (r, g, b) else 255
                    seen.add((r, g, b, alpha))
                if len(seen) > limit:
                    return len(seen)
    elif color_type == 4:
        for y in range(height):
            row = view[y * stride:(y + 1) * stride]
            for x in range(width):
                base = x * 2 * sample_bytes
                gray = row[base]
                alpha = row[base + sample_bytes]
                seen.add((gray, gray, gray, alpha))
                if len(seen) > limit:
                    return len(seen)
    else:  # color_type == 6 (RGBA)
        for y in range(height):
            row = view[y * stride:(y + 1) * stride]
            for x in range(width):
                base = x * 4 * sample_bytes
                seen.add((
                    row[base],
                    row[base + sample_bytes],
                    row[base + 2 * sample_bytes],
                    row[base + 3 * sample_bytes],
                ))
                if len(seen) > limit:
                    return len(seen)

    return len(seen)


def _count_unique_rgba_pillow(path: Path, limit: int = MAX_UNIQUE_RGBA_COLORS) -> int:
    assert Image is not None
    with Image.open(path) as img:
        rgba = img.convert("RGBA")
        colors = rgba.getcolors(maxcolors=limit)
        if colors is not None:
            return len(colors)
        raw = rgba.tobytes()
        seen: set[bytes] = set()
        for offset in range(0, len(raw), 4):
            seen.add(raw[offset:offset + 4])
            if len(seen) > limit:
                return len(seen)
        return len(seen)


def count_unique_rgba_colors(
    path: Path,
    limit: int = MAX_UNIQUE_RGBA_COLORS,
    use_pillow: bool = True,
) -> int:
    if use_pillow and Image is not None:
        return _count_unique_rgba_pillow(path, limit=limit)
    return _count_unique_rgba_stdlib(path, limit=limit)


def _check_png_palettes(repo_root: Path, tracked: list[str]) -> tuple[list[str], int]:
    errors: list[str] = []
    pngs = [
        rel
        for rel in tracked
        if rel.lower().endswith(".png")
        and any(rel.startswith(prefix) for prefix in PNG_AUDIT_PREFIXES)
    ]
    if not pngs:
        errors.append(
            "No tracked .png files found under "
            + ", ".join(PNG_AUDIT_PREFIXES)
        )
        return errors, 0

    for rel in sorted(pngs):
        full_path = repo_root / rel
        if not full_path.is_file():
            errors.append(f"Tracked PNG file is missing from working tree: {rel}")
            continue
        try:
            unique_count = count_unique_rgba_colors(full_path)
        except Exception as exc:
            errors.append(f"{rel}: failed to decode PNG: {exc}")
            continue
        if unique_count > MAX_UNIQUE_RGBA_COLORS:
            errors.append(
                f"{rel}: exceeds {MAX_UNIQUE_RGBA_COLORS}-color RGBA palette limit "
                f"(found >{MAX_UNIQUE_RGBA_COLORS} unique RGBA colors)"
            )
    return errors, len(pngs)


def run_audit(repo_root: Path) -> int:
    errors: list[str] = []
    try:
        tracked = _list_tracked_files(repo_root)
    except RuntimeError as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 1

    errors.extend(_check_user_presets_untracked(tracked))
    errors.extend(_check_gitmodules(repo_root))
    errors.extend(_check_content_packs(repo_root, tracked))
    errors.extend(_check_ip_boundary_regex(repo_root, tracked))
    png_errors, png_count = _check_png_palettes(repo_root, tracked)
    errors.extend(png_errors)

    if errors:
        print("Public repository audit FAILED:", file=sys.stderr)
        for err in errors:
            print(f"  - {err}", file=sys.stderr)
        return 1

    decoder = "Pillow" if Image is not None else "stdlib zlib/struct"
    regex_status = "scanned" if os.environ.get("IP_BOUNDARY_REGEX", "") else "skipped (unset)"
    print(
        f"Public repository audit PASSED: "
        f"{len(tracked)} tracked files, {png_count} PNGs <= {MAX_UNIQUE_RGBA_COLORS} RGBA colors "
        f"({decoder}), IP_BOUNDARY_REGEX {regex_status}."
    )
    return 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Verify public-repo IP boundary, submodule hygiene, and <=256-color PNG limits."
    )
    parser.add_argument(
        "--repo-root",
        type=Path,
        default=Path(__file__).resolve().parent.parent,
        help="Path to repository root (defaults to parent directory of tools/).",
    )
    args = parser.parse_args(argv)
    return run_audit(args.repo_root.resolve())


if __name__ == "__main__":
    raise SystemExit(main())
