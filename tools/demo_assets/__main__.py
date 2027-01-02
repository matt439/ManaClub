"""CLI entry point for ``python -m tools.demo_assets``."""

from __future__ import annotations

import argparse
import sys
from typing import Sequence

from .audio import TRACK_BUILDERS, generate_audio
from .sheets import SHEET_SPECS, generate_sheets
from .validate import verify_demo_assets


def _parse_sheet_selection(raw_sheets: list[str] | None) -> list[str] | None:
    if not raw_sheets:
        return None
    selected: list[str] = []
    for item in raw_sheets:
        for part in item.split(","):
            name = part.strip()
            if not name:
                continue
            if name not in SHEET_SPECS:
                known = ", ".join(SHEET_SPECS)
                raise ValueError(f"Unknown sheet {name!r}; expected one of: {known}")
            if name not in selected:
                selected.append(name)
    if not selected:
        raise ValueError("--sheet requires at least one sheet name")
    return selected


def _parse_track_selection(raw_tracks: list[str] | None) -> list[str] | None:
    if not raw_tracks:
        return None
    known_map = {name: name for name, _ in TRACK_BUILDERS}
    known_map.update({name.removesuffix(".ogg"): name for name, _ in TRACK_BUILDERS})
    selected: list[str] = []
    for item in raw_tracks:
        for part in item.split(","):
            name = part.strip()
            if not name:
                continue
            if name not in known_map:
                known = ", ".join(t for t, _ in TRACK_BUILDERS)
                raise ValueError(f"Unknown track {name!r}; expected one of: {known}")
            canonical = known_map[name]
            if canonical not in selected:
                selected.append(canonical)
    if not selected:
        raise ValueError("--track requires at least one track name")
    return selected


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="python -m tools.demo_assets",
        description="Generate and validate ManaClub demo pack pixel art and chiptune audio.",
    )
    parser.add_argument(
        "--verify-only",
        action="store_true",
        help="Validate palette sync, <=256 colors, PNG mode 'P', and 1:1 sprite-key parity without writing files.",
    )
    parser.add_argument(
        "--art-only",
        action="store_true",
        help="Regenerate spritesheets only and skip Ogg Vorbis audio transcoding.",
    )
    parser.add_argument(
        "--sheet",
        action="append",
        metavar="NAME",
        help=(
            "Regenerate only the named sheet(s) (repeatable or comma-separated): "
            + ", ".join(SHEET_SPECS)
        ),
    )
    parser.add_argument(
        "--track",
        action="append",
        metavar="NAME",
        help=(
            "Regenerate only the named audio track(s) (repeatable or comma-separated): "
            + ", ".join(name for name, _ in TRACK_BUILDERS)
        ),
    )
    return parser


def _print_verification(report) -> int:
    for name, w, h, mode, n_colors, n_frames in report.sheet_stats:
        print(f"verify {name:10s}: {w}x{h} mode={mode} colors={n_colors} frames={n_frames}")
    print(
        f"verify combined : {report.combined_unique_colors} unique RGBA colors "
        f"(palette={report.palette_color_count}/256, stations={report.station_keys_checked}, "
        f"audio={report.audio_files_checked})"
    )
    if report.errors:
        print(f"FAILED ({len(report.errors)} issue(s)):", file=sys.stderr)
        for err in report.errors:
            print(f"  - {err}", file=sys.stderr)
        return 1
    print("OK: demo asset verification passed.")
    return 0


def main(argv: Sequence[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)

    try:
        selected_sheets = _parse_sheet_selection(args.sheet)
        selected_tracks = _parse_track_selection(args.track)
    except ValueError as exc:
        parser.error(str(exc))

    if args.verify_only:
        if selected_sheets or selected_tracks or args.art_only:
            parser.error("--verify-only cannot be combined with --art-only, --sheet, or --track")
        return _print_verification(verify_demo_assets())

    if args.art_only and selected_tracks:
        parser.error("--art-only cannot be combined with --track")

    if selected_sheets is not None or selected_tracks is None or args.art_only:
        sheet_results = generate_sheets(selected_sheets)
        for name, w, h, mode, n_colors, n_frames in sheet_results:
            print(f"{name + '.png':14s}: {w}x{h}, mode={mode}, {n_colors} unique colors, {n_frames} frames")

    if not args.art_only and (selected_tracks is not None or selected_sheets is None):
        for filename, size in generate_audio(selected=selected_tracks):
            print(f"{filename:15s}: {size} bytes ({size / 1024:.1f} KB)")

    return _print_verification(verify_demo_assets())


if __name__ == "__main__":
    raise SystemExit(main())
