"""Thin compatibility shim re-exporting Milestone 8 BGM helpers from ``tools.demo_assets``."""

from __future__ import annotations

import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

from tools.demo_assets.audio import (  # noqa: E402, F401
    synthesize_cup_bgm,
    synthesize_puzzle_bgm,
    synthesize_victory_bgm,
)
