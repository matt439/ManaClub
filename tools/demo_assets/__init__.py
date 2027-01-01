"""Modular demo asset generator and verifier for ManaClub."""

from .audio import SAMPLE_RATE, generate_audio
from .canvas import PixelCanvas, get_pixels, save_indexed_png
from .palette import (
    ART_DIR,
    AUDIO_DIR,
    DEMO_DIR,
    MAX_PALETTE_COLORS,
    PAL,
    PALETTE_PATH,
    REPO_ROOT,
    C,
    check_palette_sync,
    color,
    hex_rgb,
    hex_rgba,
)
from .sheets import (
    SHEET_SPECS,
    SheetSpec,
    build_spritesheet,
    generate_sheets,
    write_spritesheet_json,
)
from .validate import VerificationReport, verify_demo_assets

__all__ = [
    "ART_DIR",
    "AUDIO_DIR",
    "C",
    "DEMO_DIR",
    "MAX_PALETTE_COLORS",
    "PAL",
    "PALETTE_PATH",
    "REPO_ROOT",
    "SAMPLE_RATE",
    "SHEET_SPECS",
    "PixelCanvas",
    "SheetSpec",
    "VerificationReport",
    "build_spritesheet",
    "check_palette_sync",
    "color",
    "generate_audio",
    "generate_sheets",
    "get_pixels",
    "hex_rgb",
    "hex_rgba",
    "save_indexed_png",
    "verify_demo_assets",
    "write_spritesheet_json",
]
