"""Thin compatibility shim re-exporting v2.5 demo asset builders from ``tools.demo_assets``."""

from __future__ import annotations

import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

from tools.demo_assets.card_art_v25 import make_v25_card_art  # noqa: E402, F401
from tools.demo_assets.sheets import make_v25_hub_stations  # noqa: E402, F401
