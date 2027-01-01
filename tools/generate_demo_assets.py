#!/usr/bin/env python3
"""Thin compatibility shim delegating to ``python -m tools.demo_assets``."""

from __future__ import annotations

import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

from tools.demo_assets import (  # noqa: E402, F401
    ART_DIR,
    AUDIO_DIR,
    DEMO_DIR,
    PAL,
    PixelCanvas,
    REPO_ROOT as _REPO_ROOT,
    SAMPLE_RATE,
    C,
    build_spritesheet,
    get_pixels as _get_pixels,
    hex_rgb,
    hex_rgba,
    save_indexed_png,
    write_spritesheet_json,
)
from tools.demo_assets.__main__ import main  # noqa: E402

if __name__ == "__main__":
    raise SystemExit(main())
