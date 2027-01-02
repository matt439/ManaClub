#!/usr/bin/env python3
"""Audit public-repository hygiene, IP boundaries, and PNG palette limits.

Checks:
1. CMakeUserPresets.json is not tracked in git, CMakePresets.json has no private
   MANACLUB_EXTRA_PACKS_DIR or non-demo MANACLUB_ACTIVE_PACK, no tracked paths
   live under .cloudflare/ or out/, and no stray build/media artifacts live at
   the repository root.
2. .gitmodules only references the external/labrador submodule (and no extra
   gitlink entries or tracked mode 120000 symlinks are present).
3. content/packs/ only contains demo/ (tracked paths and local entries, no
   symlinks), and staged asset directories contain no untracked files or
   symlinks.
4. Tracked paths (and working-tree files under staged asset directories),
   symlink targets, PNG text chunks, Ogg Vorbis/Opus comments, and decoded text are
   scanned for leaked non-placeholder local user-home paths (and, when
   IP_BOUNDARY_REGEX is set and non-empty, for matches against that regex)
   without echoing matched text.
5. Every tracked or staged .png under content/packs/demo/art/ and
   game/web/icons/ is a valid CRC-checked PNG with IEND and <= 256 unique RGBA
   colors across all frames (including interlaced PNGs and APNG fdAT frames),
   and every other tracked .png begins with a valid PNG signature.

Exit code 0 on pass, 1 on audit failure.
"""

from __future__ import annotations

import argparse
import io
import json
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
MAX_PNG_METADATA_BYTES = 16 * 1024 * 1024
MAX_OGG_COMMENT_BYTES = 16 * 1024 * 1024
ALLOWED_SUBMODULE = "external/labrador"
ALLOWED_PACK = "demo"
PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
OGG_EXTENSIONS = frozenset({".ogg", ".oga", ".ogv", ".ogx", ".opus", ".spx"})
PNG_AUDIT_PREFIXES = (
    "content/packs/demo/art/",
    "game/web/icons/",
)
STAGED_ASSET_DIRS = (
    "content/packs/demo",
    "game/web/icons",
)
FORBIDDEN_TRACKED_DIRS = (
    ".cloudflare",
    "out",
)
FORBIDDEN_ROOT_EXTENSIONS = frozenset({
    ".a", ".data", ".dll", ".dylib", ".exe", ".gz", ".lib", ".o", ".obj",
    ".ogg", ".pdb", ".png", ".so", ".tar", ".wasm", ".webmanifest", ".zip",
})
_PLACEHOLDER_USERNAMES = frozenset({
    "alice", "bob", "charlie", "ci", "default", "example", "name", "nobody",
    "placeholder", "public", "runner", "runneradmin", "shared", "test",
    "ubuntu", "user", "username", "you", "your-user", "yourname",
})
_WINDOWS_USER_PATH_RE = re.compile(
    r"(?<![A-Za-z0-9_])[A-Za-z]:(?:\\{1,2}|/)Users(?:\\{1,2}|/)([A-Za-z0-9._-]+)(?:\\{1,2}|/|(?=$))",
    re.IGNORECASE,
)
_POSIX_USER_PATH_RE = re.compile(
    r"(?<![A-Za-z0-9._/-])/(?:Users|home)/([A-Za-z0-9._-]+)(?=/)",
)
BINARY_EXTENSIONS = frozenset({
    ".a", ".bin", ".bmp", ".dll", ".dylib", ".exe", ".flac", ".gif", ".gz",
    ".ico", ".jpeg", ".jpg", ".lib", ".mp3", ".o", ".obj", ".otf", ".pdb",
    ".pdf", ".so", ".tar", ".ttf", ".wasm", ".wav", ".webp", ".woff", ".woff2",
    ".zip",
})
_ADAM7_PASSES = (
    (0, 0, 8, 8),
    (4, 0, 8, 8),
    (0, 4, 4, 8),
    (2, 0, 4, 4),
    (0, 2, 2, 4),
    (1, 0, 2, 2),
    (0, 1, 1, 2),
)


def _normalize_rel(rel: str) -> str:
    return rel.replace("\\", "/")


def _is_within_repo(repo_root: Path, candidate: Path) -> bool:
    root_real = os.path.realpath(str(repo_root))
    cand_real = os.path.realpath(str(candidate))
    try:
        return os.path.commonpath([root_real, cand_real]) == root_real
    except ValueError:
        return False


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


def _list_staged_entries(repo_root: Path) -> list[tuple[str, str]]:
    result = _run_git(repo_root, ["ls-files", "--stage", "-z"])
    if result.returncode != 0:
        detail = result.stderr.decode("utf-8", errors="replace").strip()
        raise RuntimeError(f"git ls-files --stage failed (exit {result.returncode}): {detail}")
    entries: list[tuple[str, str]] = []
    for record in result.stdout.split(b"\x00"):
        if not record:
            continue
        meta, sep, path_bytes = record.partition(b"\t")
        if not sep:
            continue
        fields = meta.split()
        if fields:
            mode = fields[0].decode("ascii", errors="replace")
            rel = path_bytes.decode("utf-8", errors="surrogateescape")
            entries.append((mode, rel))
    return entries


def _list_gitlinks(repo_root: Path) -> list[str]:
    return [rel for mode, rel in _list_staged_entries(repo_root) if mode == "160000"]


def _check_user_presets_untracked(tracked: list[str]) -> list[str]:
    errors: list[str] = []
    for rel in tracked:
        if Path(_normalize_rel(rel)).name.casefold() == "cmakeuserpresets.json":
            errors.append(
                f"Tracked private preset file is forbidden in the public repo: {rel}"
            )
    return errors


def _check_forbidden_tracked_dirs(tracked: list[str]) -> list[str]:
    errors: list[str] = []
    for rel in tracked:
        rel_cf = _normalize_rel(rel).casefold()
        for dir_name in FORBIDDEN_TRACKED_DIRS:
            if rel_cf == dir_name or rel_cf.startswith(f"{dir_name}/"):
                errors.append(
                    f"Tracked path inside ignored directory '{dir_name}/' is forbidden: {rel}"
                )
                break
    return errors


def _check_root_stray_artifacts(tracked: list[str]) -> list[str]:
    errors: list[str] = []
    for rel in sorted(set(tracked)):
        rel_norm = _normalize_rel(rel)
        if "/" in rel_norm:
            continue
        ext = Path(rel_norm).suffix.casefold()
        if ext in FORBIDDEN_ROOT_EXTENSIONS:
            errors.append(
                f"Tracked artifact file is forbidden at the repository root: {rel}"
            )
    return errors


def _extract_preset_var_value(raw_val: object) -> str | None:
    if isinstance(raw_val, str):
        return raw_val
    if isinstance(raw_val, dict):
        inner = raw_val.get("value")
        if isinstance(inner, str):
            return inner
        if inner is not None:
            return str(inner)
        return None
    if raw_val is None:
        return None
    return str(raw_val)


def _check_cmake_presets(repo_root: Path, tracked: list[str]) -> list[str]:
    errors: list[str] = []
    for rel in tracked:
        if Path(_normalize_rel(rel)).name.casefold() != "cmakepresets.json":
            continue
        full_path = repo_root / rel
        if full_path.is_symlink() or not _is_within_repo(repo_root, full_path):
            errors.append(f"CMakePresets file must not be a symlink escaping repo: {rel}")
            continue
        if not full_path.is_file():
            continue
        try:
            data = json.loads(full_path.read_text(encoding="utf-8"))
        except (OSError, UnicodeDecodeError, json.JSONDecodeError) as exc:
            errors.append(f"{rel}: failed to parse JSON: {exc}")
            continue
        if not isinstance(data, dict):
            errors.append(f"{rel}: expected top-level JSON object")
            continue
        for section_name, section_val in data.items():
            if not isinstance(section_val, list):
                continue
            for idx, preset in enumerate(section_val):
                if not isinstance(preset, dict):
                    continue
                preset_name = preset.get("name")
                label = preset_name if isinstance(preset_name, str) and preset_name else f"{section_name}[{idx}]"
                for map_key in ("cacheVariables", "environment"):
                    mapping = preset.get(map_key)
                    if not isinstance(mapping, dict):
                        continue
                    for var_name, raw_val in mapping.items():
                        if not isinstance(var_name, str):
                            continue
                        var_upper = var_name.upper()
                        val = _extract_preset_var_value(raw_val)
                        if val is None:
                            continue
                        stripped = val.strip()
                        if var_upper == "MANACLUB_EXTRA_PACKS_DIR" and stripped:
                            errors.append(
                                f"{rel}: preset '{label}' {map_key} sets non-empty "
                                "MANACLUB_EXTRA_PACKS_DIR"
                            )
                        elif (
                            var_upper == "MANACLUB_ACTIVE_PACK"
                            and stripped
                            and stripped.casefold() != ALLOWED_PACK.casefold()
                        ):
                            errors.append(
                                f"{rel}: preset '{label}' {map_key} sets non-demo "
                                "MANACLUB_ACTIVE_PACK"
                            )
    return errors


def _check_symlinks(staged: list[tuple[str, str]]) -> list[str]:
    errors: list[str] = []
    for mode, rel in staged:
        if mode == "120000":
            errors.append(f"Tracked symlink (mode 120000) is forbidden in the public repo: {rel}")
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


def _check_gitmodules(
    repo_root: Path,
    staged: list[tuple[str, str]] | None = None,
) -> list[str]:
    errors: list[str] = []
    gitmodules_path = repo_root / ".gitmodules"
    if gitmodules_path.is_symlink() or not _is_within_repo(repo_root, gitmodules_path):
        errors.append(".gitmodules must not be a symlink or escape the repository root.")
    elif not gitmodules_path.is_file():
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

    gitlinks = (
        [rel for mode, rel in staged if mode == "160000"]
        if staged is not None
        else _list_gitlinks(repo_root)
    )
    for link in gitlinks:
        if link != ALLOWED_SUBMODULE:
            errors.append(
                f"Tracked gitlink submodule '{link}' is forbidden "
                f"(only '{ALLOWED_SUBMODULE}' is allowed)."
            )
    return errors


def _walk_dir_no_follow(repo_root: Path, rel_dir: str) -> tuple[list[str], list[str]]:
    """Walk ``rel_dir`` without following symlinks; return ``(files, symlink_errors)``."""
    base = repo_root / rel_dir
    files: list[str] = []
    errors: list[str] = []
    if base.is_symlink():
        errors.append(f"Symlink directory is forbidden in public repo: {rel_dir}")
        return files, errors
    if not base.exists() or not base.is_dir():
        return files, errors
    if not _is_within_repo(repo_root, base):
        errors.append(f"Directory escapes repository root: {rel_dir}")
        return files, errors

    for dirpath, dirnames, filenames in os.walk(base, followlinks=False):
        dir_p = Path(dirpath)
        kept_dirs: list[str] = []
        for dname in sorted(dirnames):
            child = dir_p / dname
            rel_child = _normalize_rel(child.relative_to(repo_root).as_posix())
            if child.is_symlink():
                errors.append(f"Symlink is forbidden under {rel_dir}/: {rel_child}")
            else:
                kept_dirs.append(dname)
        dirnames[:] = kept_dirs
        for fname in sorted(filenames):
            child = dir_p / fname
            rel_child = _normalize_rel(child.relative_to(repo_root).as_posix())
            if child.is_symlink():
                errors.append(f"Symlink is forbidden under {rel_dir}/: {rel_child}")
            elif not _is_within_repo(repo_root, child):
                errors.append(f"Entry escapes repository root: {rel_child}")
            else:
                files.append(rel_child)
    return files, errors


def _check_content_packs(repo_root: Path, tracked: list[str]) -> list[str]:
    errors: list[str] = []
    seen_forbidden: set[str] = set()
    packs_prefix_cf = "content/packs/"

    for rel in tracked:
        rel_norm = _normalize_rel(rel)
        if not rel_norm.casefold().startswith(packs_prefix_cf):
            continue
        remainder = rel_norm[len(packs_prefix_cf):]
        top_entry = remainder.split("/", 1)[0]
        if top_entry != ALLOWED_PACK:
            key = f"content/packs/{top_entry}"
            if key not in seen_forbidden:
                seen_forbidden.add(key)
                errors.append(
                    f"Tracked entry under content/packs/ is forbidden in the public repo: {key}"
                )

    content_dir = repo_root / "content"
    packs_dir = content_dir / "packs"
    if content_dir.is_symlink():
        errors.append("Directory content/ must not be a symlink.")
        return errors
    if packs_dir.is_symlink():
        errors.append("Directory content/packs/ must not be a symlink.")
        return errors
    if not packs_dir.is_dir():
        errors.append("Missing required directory: content/packs/")
        return errors

    for entry in sorted(packs_dir.iterdir(), key=lambda p: p.name):
        if entry.is_symlink():
            key = f"content/packs/{entry.name}"
            if key not in seen_forbidden:
                seen_forbidden.add(key)
                errors.append(
                    f"Symlink entry in public repo content/packs/ is forbidden: {key}"
                )
            continue
        if entry.name != ALLOWED_PACK or not entry.is_dir():
            key = f"content/packs/{entry.name}"
            if key not in seen_forbidden:
                seen_forbidden.add(key)
                errors.append(
                    f"Unexpected entry in public repo content/packs/: {key} "
                    f"(only '{ALLOWED_PACK}/' is allowed)."
                )
    return errors


def _collect_staged_asset_files(
    repo_root: Path,
    tracked: list[str],
) -> tuple[list[str], list[str]]:
    """Scan working-tree files inside staged asset dirs for symlinks and untracked entries."""
    tracked_norm = {_normalize_rel(rel) for rel in tracked}
    extra_files: list[str] = []
    errors: list[str] = []
    for rel_dir in STAGED_ASSET_DIRS:
        wt_files, walk_errors = _walk_dir_no_follow(repo_root, rel_dir)
        errors.extend(walk_errors)
        for rel in wt_files:
            if rel not in tracked_norm:
                extra_files.append(rel)
                errors.append(
                    f"Untracked file inside staged asset directory '{rel_dir}/' "
                    f"is forbidden: {rel}"
                )
    return extra_files, errors


def _read_symlink_target(repo_root: Path, rel: str) -> str:
    full_path = repo_root / rel
    if full_path.is_symlink():
        return os.readlink(full_path)
    result = _run_git(repo_root, ["show", f":{rel}"])
    if result.returncode == 0:
        return result.stdout.decode("utf-8", errors="surrogateescape")
    if full_path.is_file() and _is_within_repo(repo_root, full_path):
        return full_path.read_bytes().decode("utf-8", errors="surrogateescape")
    return ""


def _parse_png_chunks(data: bytes) -> list[tuple[bytes, bytes]]:
    if len(data) < 8 or data[:8] != PNG_SIGNATURE:
        raise ValueError("not a valid PNG file (bad signature)")
    offset = 8
    chunks: list[tuple[bytes, bytes]] = []
    saw_ihdr = False
    saw_iend = False
    while offset < len(data):
        if offset + 8 > len(data):
            raise ValueError("truncated PNG chunk header")
        length = struct.unpack_from(">I", data, offset)[0]
        chunk_type = data[offset + 4:offset + 8]
        chunk_start = offset + 8
        chunk_end = chunk_start + length
        crc_end = chunk_end + 4
        if crc_end > len(data):
            raise ValueError(f"truncated PNG chunk {chunk_type!r}")
        chunk_data = data[chunk_start:chunk_end]
        expected_crc = struct.unpack_from(">I", data, chunk_end)[0]
        actual_crc = zlib.crc32(data[offset + 4:chunk_end]) & 0xFFFFFFFF
        if actual_crc != expected_crc:
            raise ValueError(
                f"CRC mismatch in PNG chunk {chunk_type!r} "
                f"(expected 0x{expected_crc:08x}, got 0x{actual_crc:08x})"
            )
        if not saw_ihdr:
            if chunk_type != b"IHDR":
                raise ValueError(f"PNG first chunk must be IHDR, got {chunk_type!r}")
            saw_ihdr = True
        chunks.append((chunk_type, chunk_data))
        offset = crc_end
        if chunk_type == b"IEND":
            if length != 0:
                raise ValueError(f"invalid IEND length {length}")
            saw_iend = True
            break
    if not saw_ihdr:
        raise ValueError("PNG is missing an IHDR chunk")
    if not saw_iend:
        raise ValueError("PNG is missing an IEND chunk")
    if offset != len(data):
        raise ValueError(f"trailing data after PNG IEND chunk ({len(data) - offset} bytes)")
    return chunks


def _decompress_bounded(payload: bytes, max_bytes: int) -> bytes:
    decomp = zlib.decompressobj()
    out = decomp.decompress(payload, max_bytes + 1)
    if len(out) > max_bytes or decomp.unconsumed_tail:
        raise ValueError(f"decompressed payload exceeds {max_bytes} bytes")
    rest = decomp.flush()
    if len(out) + len(rest) > max_bytes:
        raise ValueError(f"decompressed payload exceeds {max_bytes} bytes")
    return out + rest


def _extract_png_text_chunks(data: bytes) -> list[tuple[str, str]]:
    chunks = _parse_png_chunks(data)
    texts: list[tuple[str, str]] = []
    for chunk_type, chunk_data in chunks:
        if chunk_type == b"tEXt":
            sep = chunk_data.find(b"\x00")
            if sep < 0:
                texts.append(("tEXt", chunk_data.decode("latin-1")))
            else:
                kw = chunk_data[:sep].decode("latin-1")
                val = chunk_data[sep + 1:].decode("latin-1")
                texts.append(("tEXt", f"{kw}: {val}"))
        elif chunk_type == b"zTXt":
            sep = chunk_data.find(b"\x00")
            if sep < 0 or sep + 2 > len(chunk_data):
                raise ValueError("malformed zTXt chunk")
            kw = chunk_data[:sep].decode("latin-1")
            comp_method = chunk_data[sep + 1]
            if comp_method != 0:
                raise ValueError(f"unsupported zTXt compression method {comp_method}")
            val_bytes = _decompress_bounded(chunk_data[sep + 2:], MAX_PNG_METADATA_BYTES)
            texts.append(("zTXt", f"{kw}: {val_bytes.decode('latin-1')}"))
        elif chunk_type == b"iTXt":
            sep1 = chunk_data.find(b"\x00")
            if sep1 < 0 or sep1 + 3 > len(chunk_data):
                raise ValueError("malformed iTXt chunk")
            kw = chunk_data[:sep1].decode("latin-1")
            comp_flag = chunk_data[sep1 + 1]
            comp_method = chunk_data[sep1 + 2]
            rest = chunk_data[sep1 + 3:]
            sep2 = rest.find(b"\x00")
            if sep2 < 0:
                raise ValueError("malformed iTXt language tag")
            lang = rest[:sep2].decode("latin-1")
            rest = rest[sep2 + 1:]
            sep3 = rest.find(b"\x00")
            if sep3 < 0:
                raise ValueError("malformed iTXt translated keyword")
            trans_raw = rest[:sep3]
            payload = rest[sep3 + 1:]
            if comp_flag == 1:
                if comp_method != 0:
                    raise ValueError(f"unsupported iTXt compression method {comp_method}")
                payload = _decompress_bounded(payload, MAX_PNG_METADATA_BYTES)
            elif comp_flag != 0:
                raise ValueError(f"invalid iTXt compression flag {comp_flag}")
            try:
                trans_kw = trans_raw.decode("utf-8")
                val = payload.decode("utf-8")
            except UnicodeDecodeError:
                trans_kw = trans_raw.decode("latin-1")
                val = payload.decode("latin-1")
            texts.append(("iTXt", f"{kw} ({lang}/{trans_kw}): {val}"))
    return texts


def _make_ogg_crc_table() -> tuple[int, ...]:
    table: list[int] = []
    for i in range(256):
        r = i << 24
        for _ in range(8):
            if r & 0x80000000:
                r = ((r << 1) ^ 0x04C11DB7) & 0xFFFFFFFF
            else:
                r = (r << 1) & 0xFFFFFFFF
        table.append(r)
    return tuple(table)


_OGG_CRC32_TABLE = _make_ogg_crc_table()


def _ogg_crc32_update(crc: int, data: bytes | memoryview, start: int, end: int) -> int:
    table = _OGG_CRC32_TABLE
    for byte_val in data[start:end]:
        crc = ((crc << 8) & 0xFFFFFFFF) ^ table[((crc >> 24) ^ byte_val) & 0xFF]
    return crc


def _decode_ogg_text(raw: bytes) -> str:
    try:
        return raw.decode("utf-8")
    except UnicodeDecodeError:
        return raw.decode("latin-1")


def _parse_ogg_comment_packet(body: bytes, header_magic: bytes) -> list[str]:
    """Parse Vorbis (\\x03vorbis) or Opus (OpusTags) comment header packet."""
    is_vorbis = header_magic == b"\x03vorbis"
    pos = len(header_magic)
    comments: list[str] = []
    if pos + 4 > len(body):
        raise ValueError(f"truncated {header_magic!r} vendor string length")
    vendor_len = struct.unpack_from("<I", body, pos)[0]
    pos += 4
    if vendor_len > len(body) - pos:
        raise ValueError(f"truncated {header_magic!r} vendor string ({vendor_len} bytes)")
    vendor = _decode_ogg_text(body[pos:pos + vendor_len])
    pos += vendor_len
    if vendor:
        comments.append(vendor)
    if pos + 4 > len(body):
        raise ValueError(f"truncated {header_magic!r} comment count")
    count = struct.unpack_from("<I", body, pos)[0]
    pos += 4
    if count * 4 > len(body) - pos:
        raise ValueError(f"malformed {header_magic!r} comment count {count}")
    for _ in range(count):
        if pos + 4 > len(body):
            raise ValueError(f"truncated {header_magic!r} comment length")
        entry_len = struct.unpack_from("<I", body, pos)[0]
        pos += 4
        if entry_len > len(body) - pos:
            raise ValueError(f"truncated {header_magic!r} comment entry ({entry_len} bytes)")
        comments.append(_decode_ogg_text(body[pos:pos + entry_len]))
        pos += entry_len
    if is_vorbis:
        if pos >= len(body) or (body[pos] & 0x01) == 0:
            raise ValueError("missing Vorbis comment framing bit")
        if any(body[pos + 1:]):
            raise ValueError("unexpected trailing data in Vorbis comment header")
    elif any(body[pos:]):
        raise ValueError("unexpected trailing data in OpusTags comment header")
    return comments


class _OggStreamState:
    __slots__ = ("next_seq", "packet_count", "in_packet", "packet_buf", "codec")

    def __init__(self, next_seq: int) -> None:
        self.next_seq = next_seq
        self.packet_count = 0
        self.in_packet = False
        self.packet_buf = bytearray()
        self.codec: str | None = None


def _extract_ogg_comments(data: bytes) -> list[str]:
    """Validate Ogg container pages and extract Vorbis/Opus comments across all streams."""
    if not data:
        raise ValueError("empty Ogg stream")
    if data[:4] != b"OggS":
        raise ValueError("not a valid Ogg file (bad signature)")
    view = memoryview(data)
    offset = 0
    active_streams: dict[int, _OggStreamState] = {}
    finished_serials: set[int] = set()
    in_bos_phase = True
    total_header_bytes = 0
    comments: list[str] = []

    while offset < len(data):
        if offset + 27 > len(data):
            raise ValueError("truncated Ogg page header")
        if data[offset:offset + 4] != b"OggS":
            raise ValueError(f"invalid Ogg page capture pattern at byte {offset}")
        version = data[offset + 4]
        if version != 0:
            raise ValueError(f"unsupported Ogg stream version {version}")
        header_type = data[offset + 5]
        if header_type & ~0x07:
            raise ValueError(f"invalid Ogg header_type flags 0x{header_type:02x}")
        is_continuation = (header_type & 0x01) != 0
        is_bos = (header_type & 0x02) != 0
        is_eos = (header_type & 0x04) != 0
        serial = struct.unpack_from("<I", data, offset + 14)[0]
        seq = struct.unpack_from("<I", data, offset + 18)[0]
        expected_crc = struct.unpack_from("<I", data, offset + 22)[0]
        seg_count = data[offset + 26]
        table_end = offset + 27 + seg_count
        if table_end > len(data):
            raise ValueError("truncated Ogg segment table")
        seg_table = data[offset + 27:table_end]
        payload_size = sum(seg_table)
        payload_end = table_end + payload_size
        if payload_end > len(data):
            raise ValueError("truncated Ogg page payload")

        crc = _ogg_crc32_update(0, view, offset, offset + 22)
        crc = _ogg_crc32_update(crc, b"\x00\x00\x00\x00", 0, 4)
        crc = _ogg_crc32_update(crc, view, offset + 26, payload_end)
        if crc != expected_crc:
            raise ValueError(
                f"CRC mismatch in Ogg page at byte {offset} "
                f"(expected 0x{expected_crc:08x}, got 0x{crc:08x})"
            )

        if is_bos:
            if not in_bos_phase:
                raise ValueError(
                    f"unexpected Ogg BOS page for serial 0x{serial:08x} "
                    "before active logical bitstreams ended"
                )
            if is_continuation:
                raise ValueError(
                    f"Ogg BOS page for serial 0x{serial:08x} must not set continuation flag"
                )
            if serial in active_streams or serial in finished_serials:
                raise ValueError(
                    f"duplicate Ogg BOS serial 0x{serial:08x} in chain link"
                )
            state = _OggStreamState((seq + 1) & 0xFFFFFFFF)
            active_streams[serial] = state
        else:
            in_bos_phase = False
            maybe_state = active_streams.get(serial)
            if maybe_state is None:
                raise ValueError(
                    f"unexpected Ogg page for inactive serial 0x{serial:08x}"
                )
            state = maybe_state
            if seq != state.next_seq:
                raise ValueError(
                    f"Ogg page sequence mismatch for serial 0x{serial:08x} "
                    f"(expected {state.next_seq}, got {seq})"
                )
            state.next_seq = (seq + 1) & 0xFFFFFFFF
            if seg_count > 0 and is_continuation != state.in_packet:
                raise ValueError(
                    f"Ogg continuation flag mismatch for serial 0x{serial:08x}"
                )
            if seg_count == 0 and is_continuation:
                raise ValueError(
                    f"empty Ogg page for serial 0x{serial:08x} must not set continuation flag"
                )

        pos = table_end
        for seg_len in seg_table:
            if state.packet_count < 2:
                if len(state.packet_buf) + seg_len > MAX_OGG_COMMENT_BYTES:
                    raise ValueError(
                        f"Ogg header packet exceeds {MAX_OGG_COMMENT_BYTES} bytes"
                    )
                if total_header_bytes + seg_len > MAX_OGG_COMMENT_BYTES:
                    raise ValueError(
                        f"Ogg header metadata exceeds {MAX_OGG_COMMENT_BYTES} bytes"
                    )
                state.packet_buf.extend(view[pos:pos + seg_len])
                total_header_bytes += seg_len
            pos += seg_len
            state.in_packet = seg_len == 255
            if not state.in_packet:
                if state.packet_count == 0:
                    if state.packet_buf.startswith(b"\x01vorbis"):
                        state.codec = "vorbis"
                    elif state.packet_buf.startswith(b"OpusHead"):
                        state.codec = "opus"
                    state.packet_buf.clear()
                elif state.packet_count == 1:
                    body = bytes(state.packet_buf)
                    state.packet_buf.clear()
                    if state.codec == "vorbis":
                        if not body.startswith(b"\x03vorbis"):
                            raise ValueError(
                                f"Vorbis stream 0x{serial:08x} missing \\x03vorbis comment header"
                            )
                        comments.extend(_parse_ogg_comment_packet(body, b"\x03vorbis"))
                    elif state.codec == "opus":
                        if not body.startswith(b"OpusTags"):
                            raise ValueError(
                                f"Opus stream 0x{serial:08x} missing OpusTags comment header"
                            )
                        comments.extend(_parse_ogg_comment_packet(body, b"OpusTags"))
                    elif body.startswith(b"\x03vorbis"):
                        comments.extend(_parse_ogg_comment_packet(body, b"\x03vorbis"))
                    elif body.startswith(b"OpusTags"):
                        comments.extend(_parse_ogg_comment_packet(body, b"OpusTags"))
                state.packet_count += 1

        if is_eos:
            if state.in_packet:
                raise ValueError(
                    f"Ogg logical bitstream 0x{serial:08x} ended with an unterminated packet"
                )
            if state.codec in ("vorbis", "opus") and state.packet_count < 2:
                raise ValueError(
                    f"Ogg {state.codec} stream 0x{serial:08x} ended before comment header"
                )
            del active_streams[serial]
            finished_serials.add(serial)
            if not active_streams:
                in_bos_phase = True
                finished_serials.clear()

        offset = payload_end

    if active_streams:
        raise ValueError(
            f"truncated Ogg stream (missing EOS for {len(active_streams)} logical bitstream(s))"
        )
    return comments


def _detect_bomless_unicode(data: bytes) -> str | None:
    length = len(data)
    if length >= 8 and length % 4 == 0:
        n_quads = length // 4
        q0 = sum(1 for i in range(0, length, 4) if data[i] == 0)
        q1 = sum(1 for i in range(1, length, 4) if data[i] == 0)
        q2 = sum(1 for i in range(2, length, 4) if data[i] == 0)
        q3 = sum(1 for i in range(3, length, 4) if data[i] == 0)
        if q1 / n_quads >= 0.8 and q2 / n_quads >= 0.8 and q3 / n_quads >= 0.8 and q0 / n_quads <= 0.1:
            return "utf-32-le"
        if q0 / n_quads >= 0.8 and q1 / n_quads >= 0.8 and q2 / n_quads >= 0.8 and q3 / n_quads <= 0.1:
            return "utf-32-be"
    if length >= 4 and length % 2 == 0:
        n_pairs = length // 2
        even_nul = sum(1 for i in range(0, length, 2) if data[i] == 0)
        odd_nul = sum(1 for i in range(1, length, 2) if data[i] == 0)
        if odd_nul / n_pairs >= 0.7 and even_nul / n_pairs <= 0.1:
            return "utf-16-le"
        if even_nul / n_pairs >= 0.7 and odd_nul / n_pairs <= 0.1:
            return "utf-16-be"
    return None


def _decode_text_for_ip_scan(data: bytes, rel: str) -> str | None:
    if not data:
        return ""
    if data.startswith(b"\x00\x00\xfe\xff"):
        return data[4:].decode("utf-32-be", errors="surrogateescape")
    if data.startswith(b"\xff\xfe\x00\x00"):
        return data[4:].decode("utf-32-le", errors="surrogateescape")
    if data.startswith(b"\xef\xbb\xbf"):
        try:
            return data[3:].decode("utf-8")
        except UnicodeDecodeError:
            return data[3:].decode("latin-1")
    if data.startswith(b"\xff\xfe"):
        return data[2:].decode("utf-16-le", errors="surrogateescape")
    if data.startswith(b"\xfe\xff"):
        return data[2:].decode("utf-16-be", errors="surrogateescape")

    if b"\x00" in data:
        enc = _detect_bomless_unicode(data)
        if enc is not None:
            return data.decode(enc, errors="surrogateescape")
        ext = Path(_normalize_rel(rel)).suffix.casefold()
        nul_ratio = data.count(b"\x00") / len(data)
        ctrl_count = sum(1 for b in data if b < 0x09 or (0x0D < b < 0x20))
        if ext in BINARY_EXTENSIONS or nul_ratio >= 0.05 or (ctrl_count / len(data)) >= 0.15:
            return None

    try:
        return data.decode("utf-8")
    except UnicodeDecodeError:
        return data.decode("latin-1")


def _has_non_placeholder_user_path(text: str) -> bool:
    for pat in (_WINDOWS_USER_PATH_RE, _POSIX_USER_PATH_RE):
        for match in pat.finditer(text):
            username = match.group(1)
            if all(ch == "." for ch in username):
                continue
            if username.casefold() not in _PLACEHOLDER_USERNAMES:
                return True
    return False


def _find_non_placeholder_user_path_lines(text: str) -> list[int]:
    lines: set[int] = set()
    for pat in (_WINDOWS_USER_PATH_RE, _POSIX_USER_PATH_RE):
        for match in pat.finditer(text):
            username = match.group(1)
            if all(ch == "." for ch in username):
                continue
            if username.casefold() not in _PLACEHOLDER_USERNAMES:
                lines.add(text.count("\n", 0, match.start()) + 1)
    return sorted(lines)


def _check_local_user_paths(
    repo_root: Path,
    paths: list[str],
    symlink_paths: set[str] | None = None,
) -> list[str]:
    errors: list[str] = []
    seen_hits: set[tuple[str, str]] = set()
    symlink_set = symlink_paths or set()

    def record(rel: str, tag: str, message: str) -> None:
        key = (rel, tag)
        if key not in seen_hits:
            seen_hits.add(key)
            errors.append(message)

    for rel in sorted(set(paths)):
        rel_norm = _normalize_rel(rel)
        if _has_non_placeholder_user_path(rel_norm):
            record(rel, "path", f"{rel}: path contains a local user-home directory")

        full_path = repo_root / rel
        if rel in symlink_set:
            target = _read_symlink_target(repo_root, rel)
            if target and _has_non_placeholder_user_path(target):
                record(
                    rel,
                    "symlink_target",
                    f"{rel}: symlink target contains a local user-home directory",
                )
            continue

        if full_path.is_symlink() or not _is_within_repo(repo_root, full_path):
            continue
        if not full_path.is_file():
            continue

        data = full_path.read_bytes()
        if data.startswith(PNG_SIGNATURE):
            try:
                chunks = _extract_png_text_chunks(data)
            except ValueError as exc:
                record(rel, "png_meta_err", f"{rel}: failed to inspect PNG metadata: {exc}")
                continue
            for chunk_type, chunk_text in chunks:
                if _has_non_placeholder_user_path(chunk_text):
                    record(
                        rel,
                        f"png:{chunk_type}",
                        f"{rel}: PNG {chunk_type} metadata contains a local user-home path",
                    )
            continue

        ext = Path(rel_norm).suffix.casefold()
        text: str | None = None
        if data.startswith(b"OggS") or ext in OGG_EXTENSIONS:
            try:
                ogg_comments = _extract_ogg_comments(data)
            except ValueError as exc:
                if ext in OGG_EXTENSIONS:
                    record(rel, "ogg_meta_err", f"{rel}: failed to inspect Ogg metadata: {exc}")
                    continue
                text = _decode_text_for_ip_scan(data, rel)
                if text is None:
                    record(rel, "ogg_meta_err", f"{rel}: failed to inspect Ogg metadata: {exc}")
                    continue
            else:
                for idx, comment in enumerate(ogg_comments, start=1):
                    if _has_non_placeholder_user_path(comment):
                        record(
                            rel,
                            f"ogg:{idx}",
                            f"{rel}: Ogg metadata tag #{idx} contains a local user-home path",
                        )
                continue
        else:
            text = _decode_text_for_ip_scan(data, rel)
        if text is None:
            continue
        for lineno in _find_non_placeholder_user_path_lines(text):
            record(
                rel,
                f"line:{lineno}",
                f"{rel}:{lineno}: contains a local user-home path",
            )
    return errors


def _check_png_signatures(repo_root: Path, paths: list[str]) -> list[str]:
    errors: list[str] = []
    prefixes_cf = tuple(p.casefold() for p in PNG_AUDIT_PREFIXES)
    for rel in sorted(set(paths)):
        rel_norm = _normalize_rel(rel)
        rel_cf = rel_norm.casefold()
        if not rel_cf.endswith(".png"):
            continue
        if any(rel_cf.startswith(prefix) for prefix in prefixes_cf):
            continue
        full_path = repo_root / rel
        if full_path.is_symlink() or not _is_within_repo(repo_root, full_path):
            continue
        if not full_path.is_file():
            continue
        with full_path.open("rb") as fh:
            header = fh.read(len(PNG_SIGNATURE))
        if header != PNG_SIGNATURE:
            errors.append(f"{rel}: not a valid PNG file (bad signature)")
    return errors


def _check_ip_boundary_regex(
    repo_root: Path,
    paths: list[str],
    symlink_paths: set[str] | None = None,
    require_ip_regex: bool = False,
) -> list[str]:
    pattern_text = os.environ.get("IP_BOUNDARY_REGEX")
    if pattern_text is not None and pattern_text != "" and pattern_text.strip() == "":
        return ["IP_BOUNDARY_REGEX must not be whitespace-only"]
    if not pattern_text:
        if require_ip_regex:
            return [
                "IP_BOUNDARY_REGEX is required (--require-ip-regex) but is unset or empty"
            ]
        if os.environ.get("GITHUB_ACTIONS") == "true":
            print(
                "::warning::IP_BOUNDARY_REGEX is unset or empty; "
                "IP-boundary regex scan was skipped."
            )
        return []
    try:
        pattern = re.compile(pattern_text)
    except re.error as exc:
        return [f"Invalid IP_BOUNDARY_REGEX regular expression: {exc}"]

    errors: list[str] = []
    seen_hits: set[tuple[str, str]] = set()
    symlink_set = symlink_paths or set()

    def record(rel: str, tag: str, message: str) -> None:
        key = (rel, tag)
        if key not in seen_hits:
            seen_hits.add(key)
            errors.append(message)

    for rel in sorted(set(paths)):
        rel_norm = _normalize_rel(rel)
        if pattern.search(rel_norm):
            record(rel, "path", f"{rel}: path matched IP_BOUNDARY_REGEX")

        full_path = repo_root / rel
        if rel in symlink_set:
            target = _read_symlink_target(repo_root, rel)
            if target and pattern.search(target):
                record(rel, "symlink_target", f"{rel}: symlink target matched IP_BOUNDARY_REGEX")
            continue

        if full_path.is_symlink() or not _is_within_repo(repo_root, full_path):
            continue
        if not full_path.is_file():
            continue

        data = full_path.read_bytes()
        if data.startswith(PNG_SIGNATURE):
            try:
                chunks = _extract_png_text_chunks(data)
            except ValueError as exc:
                record(rel, "png_meta_err", f"{rel}: failed to inspect PNG metadata: {exc}")
                continue
            for chunk_type, chunk_text in chunks:
                if pattern.search(chunk_text):
                    record(
                        rel,
                        f"png:{chunk_type}",
                        f"{rel}: PNG {chunk_type} metadata matched IP_BOUNDARY_REGEX",
                    )
            continue

        ext = Path(rel_norm).suffix.casefold()
        text: str | None = None
        if data.startswith(b"OggS") or ext in OGG_EXTENSIONS:
            try:
                ogg_comments = _extract_ogg_comments(data)
            except ValueError as exc:
                if ext in OGG_EXTENSIONS:
                    record(rel, "ogg_meta_err", f"{rel}: failed to inspect Ogg metadata: {exc}")
                    continue
                text = _decode_text_for_ip_scan(data, rel)
                if text is None:
                    record(rel, "ogg_meta_err", f"{rel}: failed to inspect Ogg metadata: {exc}")
                    continue
            else:
                for idx, comment in enumerate(ogg_comments, start=1):
                    if pattern.search(comment):
                        record(
                            rel,
                            f"ogg:{idx}",
                            f"{rel}: Ogg metadata tag #{idx} matched IP_BOUNDARY_REGEX",
                        )
                continue
        else:
            text = _decode_text_for_ip_scan(data, rel)
        if text is None:
            continue
        for match in pattern.finditer(text):
            lineno = text.count("\n", 0, match.start()) + 1
            record(rel, f"line:{lineno}", f"{rel}:{lineno}: matched IP_BOUNDARY_REGEX")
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


def _unfilter_scanlines(raw: memoryview, offset: int, height: int, stride: int, bpp: int) -> bytearray:
    expected = height * (1 + stride)
    if len(raw) - offset < expected:
        raise ValueError(f"truncated inflated PNG image data ({len(raw) - offset} < {expected})")
    pixels = bytearray(height * stride)
    src = offset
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


def _decode_row_rgba(
    row: memoryview,
    width: int,
    bit_depth: int,
    color_type: int,
    palette_rgba: list[tuple[int, int, int, int]] | None,
    transparent_gray: int | None,
    transparent_rgb: tuple[int, int, int] | None,
) -> list[tuple[int, int, int, int]]:
    sample_bytes = 2 if bit_depth == 16 else 1
    out: list[tuple[int, int, int, int]] = []
    if color_type == 3:
        assert palette_rgba is not None
        num_entries = len(palette_rgba)
        for idx in _unpack_samples(row, width, bit_depth):
            if idx >= num_entries:
                raise ValueError(f"palette index {idx} out of range ({num_entries})")
            out.append(palette_rgba[idx])
    elif color_type == 0:
        max_sample = (1 << bit_depth) - 1
        if bit_depth == 16:
            for x in range(width):
                val16 = struct.unpack_from(">H", row, x * 2)[0]
                gray8 = val16 >> 8
                alpha = 0 if transparent_gray == val16 else 255
                out.append((gray8, gray8, gray8, alpha))
        else:
            for val in _unpack_samples(row, width, bit_depth):
                gray8 = val if bit_depth == 8 else (val * 255) // max_sample
                alpha = 0 if transparent_gray == val else 255
                out.append((gray8, gray8, gray8, alpha))
    elif color_type == 2:
        for x in range(width):
            base = x * 3 * sample_bytes
            if sample_bytes == 2:
                r16, g16, b16 = struct.unpack_from(">HHH", row, base)
                alpha = 0 if transparent_rgb == (r16, g16, b16) else 255
                out.append((r16 >> 8, g16 >> 8, b16 >> 8, alpha))
            else:
                r, g, b = row[base], row[base + 1], row[base + 2]
                alpha = 0 if transparent_rgb == (r, g, b) else 255
                out.append((r, g, b, alpha))
    elif color_type == 4:
        for x in range(width):
            base = x * 2 * sample_bytes
            gray = row[base]
            alpha = row[base + sample_bytes]
            out.append((gray, gray, gray, alpha))
    else:  # color_type == 6
        for x in range(width):
            base = x * 4 * sample_bytes
            out.append((
                row[base],
                row[base + sample_bytes],
                row[base + 2 * sample_bytes],
                row[base + 3 * sample_bytes],
            ))
    return out


def _expected_png_raw_size(width: int, height: int, bits_per_pixel: int, interlace: int) -> int:
    if interlace == 0:
        stride = (width * bits_per_pixel + 7) // 8
        return height * (1 + stride)
    total = 0
    for x0, y0, dx, dy in _ADAM7_PASSES:
        pw = (width - x0 + dx - 1) // dx if width > x0 else 0
        ph = (height - y0 + dy - 1) // dy if height > y0 else 0
        if pw > 0 and ph > 0:
            stride = (pw * bits_per_pixel + 7) // 8
            total += ph * (1 + stride)
    return total


def _decode_png_surface_rgba(
    payload: bytes,
    width: int,
    height: int,
    bit_depth: int,
    color_type: int,
    interlace: int,
    bits_per_pixel: int,
    palette_rgba: list[tuple[int, int, int, int]] | None,
    transparent_gray: int | None,
    transparent_rgb: tuple[int, int, int] | None,
) -> bytearray:
    expected = _expected_png_raw_size(width, height, bits_per_pixel, interlace)
    raw = _decompress_bounded(payload, expected)
    if len(raw) < expected:
        raise ValueError(f"truncated inflated PNG image data ({len(raw)} < {expected})")
    raw_view = memoryview(raw)
    filter_bpp = max(1, (bits_per_pixel + 7) // 8)
    out = bytearray(width * height * 4)

    if interlace == 0:
        stride = (width * bits_per_pixel + 7) // 8
        pixels = _unfilter_scanlines(raw_view, 0, height, stride, filter_bpp)
        pview = memoryview(pixels)
        for y in range(height):
            row = pview[y * stride:(y + 1) * stride]
            rgba_row = _decode_row_rgba(
                row, width, bit_depth, color_type, palette_rgba, transparent_gray, transparent_rgb
            )
            dst = y * width * 4
            for x, (r, g, b, a) in enumerate(rgba_row):
                pos = dst + x * 4
                out[pos] = r
                out[pos + 1] = g
                out[pos + 2] = b
                out[pos + 3] = a
        return out

    offset = 0
    for x0, y0, dx, dy in _ADAM7_PASSES:
        pw = (width - x0 + dx - 1) // dx if width > x0 else 0
        ph = (height - y0 + dy - 1) // dy if height > y0 else 0
        if pw == 0 or ph == 0:
            continue
        stride = (pw * bits_per_pixel + 7) // 8
        pixels = _unfilter_scanlines(raw_view, offset, ph, stride, filter_bpp)
        offset += ph * (1 + stride)
        pview = memoryview(pixels)
        for py in range(ph):
            y = y0 + py * dy
            row = pview[py * stride:(py + 1) * stride]
            rgba_row = _decode_row_rgba(
                row, pw, bit_depth, color_type, palette_rgba, transparent_gray, transparent_rgb
            )
            row_base = y * width * 4
            for px, (r, g, b, a) in enumerate(rgba_row):
                pos = row_base + (x0 + px * dx) * 4
                out[pos] = r
                out[pos + 1] = g
                out[pos + 2] = b
                out[pos + 3] = a
    return out


def _collect_rgba_bytes(rgba: bytearray, seen: set[tuple[int, int, int, int]], limit: int) -> int:
    for offset in range(0, len(rgba), 4):
        seen.add((rgba[offset], rgba[offset + 1], rgba[offset + 2], rgba[offset + 3]))
        if len(seen) > limit:
            return len(seen)
    return len(seen)


def _blend_apng_frame(
    canvas: bytearray,
    canvas_w: int,
    frame_rgba: bytearray,
    fw: int,
    fh: int,
    x_off: int,
    y_off: int,
    blend_op: int,
) -> None:
    for fy in range(fh):
        dst_row = (y_off + fy) * canvas_w * 4 + x_off * 4
        src_row = fy * fw * 4
        if blend_op == 0:
            canvas[dst_row:dst_row + fw * 4] = frame_rgba[src_row:src_row + fw * 4]
        elif blend_op == 1:
            for fx in range(fw):
                sp = src_row + fx * 4
                dp = dst_row + fx * 4
                sr, sg, sb, sa = frame_rgba[sp], frame_rgba[sp + 1], frame_rgba[sp + 2], frame_rgba[sp + 3]
                if sa == 0:
                    continue
                da = canvas[dp + 3]
                if sa == 255 or da == 0:
                    canvas[dp] = sr
                    canvas[dp + 1] = sg
                    canvas[dp + 2] = sb
                    canvas[dp + 3] = sa
                else:
                    inv_sa = 255 - sa
                    out_a = sa + (da * inv_sa + 127) // 255
                    if out_a == 0:
                        canvas[dp:dp + 4] = b"\x00\x00\x00\x00"
                    else:
                        dr, dg, db = canvas[dp], canvas[dp + 1], canvas[dp + 2]
                        canvas[dp] = (sr * sa * 255 + dr * da * inv_sa + (out_a * 255) // 2) // (out_a * 255)
                        canvas[dp + 1] = (sg * sa * 255 + dg * da * inv_sa + (out_a * 255) // 2) // (out_a * 255)
                        canvas[dp + 2] = (sb * sa * 255 + db * da * inv_sa + (out_a * 255) // 2) // (out_a * 255)
                        canvas[dp + 3] = out_a
        else:
            raise ValueError(f"unsupported APNG blend_op {blend_op}")


def _count_unique_rgba_stdlib_bytes(data: bytes, limit: int = MAX_UNIQUE_RGBA_COLORS) -> int:
    chunks = _parse_png_chunks(data)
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
    saw_fdat = False

    # Collect APNG frames in sequence.
    current_fctl: tuple[int, int, int, int, int, int] | None = None
    current_frame_parts: list[bytes] = []
    apng_frames: list[tuple[tuple[int, int, int, int, int, int], bytes]] = []
    default_is_frame0 = False

    for chunk_type, chunk_data in chunks:
        if chunk_type == b"IHDR":
            if len(chunk_data) != 13:
                raise ValueError(f"invalid IHDR length {len(chunk_data)}")
            width, height, bit_depth, color_type, compression, filter_method, interlace = (
                struct.unpack(">IIBBBBB", chunk_data)
            )
            saw_ihdr = True
        elif chunk_type == b"PLTE":
            palette = chunk_data
        elif chunk_type == b"tRNS":
            trns = chunk_data
        elif chunk_type == b"fcTL":
            if len(chunk_data) != 26:
                raise ValueError(f"invalid fcTL length {len(chunk_data)}")
            if current_fctl is not None and current_frame_parts:
                apng_frames.append((current_fctl, b"".join(current_frame_parts)))
                current_frame_parts = []
            _seq, fw, fh, x_off, y_off, _dnum, _dden, dispose_op, blend_op = struct.unpack(
                ">IIIIIHHBB", chunk_data
            )
            current_fctl = (fw, fh, x_off, y_off, dispose_op, blend_op)
            if not idat_parts:
                default_is_frame0 = True
        elif chunk_type == b"IDAT":
            idat_parts.append(chunk_data)
            if current_fctl is not None and default_is_frame0:
                current_frame_parts.append(chunk_data)
        elif chunk_type == b"fdAT":
            saw_fdat = True
            if len(chunk_data) < 4:
                raise ValueError("truncated APNG fdAT chunk")
            if current_fctl is None:
                raise ValueError("APNG fdAT chunk encountered before fcTL")
            current_frame_parts.append(chunk_data[4:])

    if current_fctl is not None and current_frame_parts:
        apng_frames.append((current_fctl, b"".join(current_frame_parts)))

    if not saw_ihdr or width <= 0 or height <= 0:
        raise ValueError("PNG is missing a valid IHDR chunk")
    if compression != 0 or filter_method != 0:
        raise ValueError(
            f"unsupported PNG compression/filter method ({compression}/{filter_method})"
        )
    if interlace not in (0, 1):
        raise ValueError(f"unsupported PNG interlace method {interlace}")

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
    palette_rgba: list[tuple[int, int, int, int]] | None = None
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
    transparent_gray = struct.unpack(">H", trns[:2])[0] if (color_type == 0 and len(trns) >= 2) else None
    transparent_rgb = struct.unpack(">HHH", trns[:6]) if (color_type == 2 and len(trns) >= 6) else None

    seen: set[tuple[int, int, int, int]] = set()
    if idat_parts:
        default_rgba = _decode_png_surface_rgba(
            b"".join(idat_parts),
            width,
            height,
            bit_depth,
            color_type,
            interlace,
            bits_per_pixel,
            palette_rgba,
            transparent_gray,
            transparent_rgb,
        )
        if _collect_rgba_bytes(default_rgba, seen, limit) > limit:
            return len(seen)

    if saw_fdat and apng_frames:
        canvas = bytearray(width * height * 4)
        for (fw, fh, x_off, y_off, dispose_op, blend_op), payload in apng_frames:
            if fw <= 0 or fh <= 0 or x_off + fw > width or y_off + fh > height:
                raise ValueError(
                    f"APNG frame ({x_off},{y_off},{fw}x{fh}) exceeds canvas ({width}x{height})"
                )
            if dispose_op not in (0, 1, 2):
                raise ValueError(f"unsupported APNG dispose_op {dispose_op}")
            prev_canvas = bytearray(canvas) if dispose_op == 2 else None
            frame_rgba = _decode_png_surface_rgba(
                payload,
                fw,
                fh,
                bit_depth,
                color_type,
                interlace,
                bits_per_pixel,
                palette_rgba,
                transparent_gray,
                transparent_rgb,
            )
            _blend_apng_frame(canvas, width, frame_rgba, fw, fh, x_off, y_off, blend_op)
            if _collect_rgba_bytes(canvas, seen, limit) > limit:
                return len(seen)
            if dispose_op == 1:
                for fy in range(fh):
                    row_start = (y_off + fy) * width * 4 + x_off * 4
                    canvas[row_start:row_start + fw * 4] = b"\x00" * (fw * 4)
            elif dispose_op == 2 and prev_canvas is not None:
                canvas = prev_canvas

    return len(seen)


def _count_unique_rgba_stdlib(path: Path, limit: int = MAX_UNIQUE_RGBA_COLORS) -> int:
    return _count_unique_rgba_stdlib_bytes(path.read_bytes(), limit=limit)


def _count_unique_rgba_pillow(path: Path, limit: int = MAX_UNIQUE_RGBA_COLORS) -> int:
    assert Image is not None
    data = path.read_bytes()
    _parse_png_chunks(data)
    with Image.open(io.BytesIO(data)) as img:
        if img.format != "PNG":
            raise ValueError(f"not a valid PNG file (Pillow detected format={img.format!r})")
        n_frames = getattr(img, "n_frames", 1)
        seen: set[bytes] = set()
        for frame_idx in range(n_frames):
            img.seek(frame_idx)
            rgba = img.convert("RGBA")
            if n_frames == 1:
                colors = rgba.getcolors(maxcolors=limit)
                if colors is not None:
                    return len(colors)
            raw = rgba.tobytes()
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


def _check_png_palettes(repo_root: Path, paths: list[str]) -> tuple[list[str], int]:
    errors: list[str] = []
    prefixes_cf = tuple(p.casefold() for p in PNG_AUDIT_PREFIXES)
    pngs = sorted({
        rel
        for rel in paths
        if _normalize_rel(rel).casefold().endswith(".png")
        and any(_normalize_rel(rel).casefold().startswith(prefix) for prefix in prefixes_cf)
    })
    if not pngs:
        errors.append(
            "No tracked .png files found under "
            + ", ".join(PNG_AUDIT_PREFIXES)
        )
        return errors, 0

    for rel in pngs:
        full_path = repo_root / rel
        if full_path.is_symlink() or not _is_within_repo(repo_root, full_path):
            errors.append(f"PNG entry must not be a symlink or escape repo root: {rel}")
            continue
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


def run_audit(repo_root: Path, require_ip_regex: bool = False) -> int:
    errors: list[str] = []
    try:
        tracked = _list_tracked_files(repo_root)
        staged = _list_staged_entries(repo_root)
    except RuntimeError as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 1

    symlink_paths = {rel for mode, rel in staged if mode == "120000"}
    staged_extra_files, staged_errors = _collect_staged_asset_files(repo_root, tracked)
    all_scan_paths = sorted(set(tracked) | set(staged_extra_files))

    errors.extend(_check_user_presets_untracked(tracked))
    errors.extend(_check_forbidden_tracked_dirs(tracked))
    errors.extend(_check_root_stray_artifacts(tracked))
    errors.extend(_check_cmake_presets(repo_root, tracked))
    errors.extend(_check_symlinks(staged))
    errors.extend(_check_gitmodules(repo_root, staged=staged))
    errors.extend(_check_content_packs(repo_root, tracked))
    errors.extend(staged_errors)
    errors.extend(_check_local_user_paths(repo_root, all_scan_paths, symlink_paths=symlink_paths))
    errors.extend(_check_png_signatures(repo_root, all_scan_paths))
    errors.extend(
        _check_ip_boundary_regex(
            repo_root,
            all_scan_paths,
            symlink_paths=symlink_paths,
            require_ip_regex=require_ip_regex,
        )
    )
    png_errors, png_count = _check_png_palettes(repo_root, all_scan_paths)
    errors.extend(png_errors)

    if errors:
        print("Public repository audit FAILED:", file=sys.stderr)
        for err in errors:
            print(f"  - {err}", file=sys.stderr)
        return 1

    decoder = "Pillow" if Image is not None else "stdlib zlib/struct"
    raw_regex = os.environ.get("IP_BOUNDARY_REGEX", "")
    regex_status = "scanned" if raw_regex.strip() else "skipped (unset)"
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
    parser.add_argument(
        "--require-ip-regex",
        action="store_true",
        default=False,
        help="Fail with exit code 1 when IP_BOUNDARY_REGEX is unset or empty.",
    )
    args = parser.parse_args(argv)
    return run_audit(args.repo_root.resolve(), require_ip_regex=args.require_ip_regex)


if __name__ == "__main__":
    raise SystemExit(main())
