"""Seamless-looping procedural retro chiptune BGM synthesis (22050 Hz mono Ogg Vorbis).

All tracks are 100% original compositions with zero third-party franchise IP:
  club_bgm.ogg, duel_bgm.ogg, boss_bgm.ogg, cup_bgm.ogg, puzzle_bgm.ogg,
  victory_bgm.ogg, spire_bgm.ogg, duel_tension_stem.ogg, duel_low_life_stem.ogg
"""

from __future__ import annotations

import inspect
import math
import random
import subprocess
import tempfile
import wave
from pathlib import Path
from typing import Callable

from .palette import AUDIO_DIR

SAMPLE_RATE = 22050


def _bind_sample_rate(fn: Callable, sample_rate: int) -> Callable:
    try:
        sig = inspect.signature(fn)
    except (TypeError, ValueError):
        return fn
    if "sample_rate" in sig.parameters or any(
        p.kind is inspect.Parameter.VAR_KEYWORD for p in sig.parameters.values()
    ):
        return lambda *args, **kwargs: fn(*args, sample_rate=sample_rate, **kwargs)
    return fn


def midi_freq(note: int) -> float:
    return 440.0 * (2.0 ** ((note - 69) / 12.0))


def add_tone_wrapped(
    buf: list[float],
    start_s: float,
    dur_s: float,
    freq: float,
    amp: float,
    wave_kind: str = "square",
    attack_s: float = 0.008,
    release_s: float = 0.04,
    duty: float = 0.5,
    sample_rate: int = SAMPLE_RATE,
) -> None:
    total = len(buf)
    start_i = int(round(start_s * sample_rate))
    length = max(1, int(round(dur_s * sample_rate)))
    att_n = max(1, int(attack_s * sample_rate))
    rel_n = max(1, int(release_s * sample_rate))
    phase_inc = freq / sample_rate
    phase = 0.0

    for i in range(length):
        if i < att_n:
            env = i / att_n
        elif i >= length - rel_n:
            env = max(0.0, (length - i) / rel_n)
        else:
            env = 1.0 - 0.18 * ((i - att_n) / max(1, length - att_n - rel_n))

        if wave_kind == "square":
            s = 1.0 if phase < duty else -1.0
        elif wave_kind == "triangle":
            s = 4.0 * abs(phase - 0.5) - 1.0
        elif wave_kind == "sine":
            s = math.sin(2.0 * math.pi * phase)
        elif wave_kind == "saw":
            s = 2.0 * phase - 1.0
        else:
            s = 0.0

        buf[(start_i + i) % total] += s * amp * env
        phase = (phase + phase_inc) % 1.0


def add_drum_wrapped(
    buf: list[float],
    start_s: float,
    kind: str,
    amp: float,
    rng: random.Random,
    sample_rate: int = SAMPLE_RATE,
) -> None:
    total = len(buf)
    start_i = int(round(start_s * sample_rate))
    if kind == "kick":
        length = int(0.11 * sample_rate)
        phase = 0.0
        for i in range(length):
            t = i / length
            f = 150.0 * (1.0 - t) + 42.0 * t
            phase = (phase + f / sample_rate) % 1.0
            env = (1.0 - t) ** 2.2
            buf[(start_i + i) % total] += math.sin(2.0 * math.pi * phase) * amp * env
    elif kind == "snare":
        length = int(0.095 * sample_rate)
        for i in range(length):
            t = i / length
            env = (1.0 - t) ** 2.0
            noise = rng.uniform(-1.0, 1.0)
            body = math.sin(2.0 * math.pi * 190.0 * i / sample_rate) * 0.35
            buf[(start_i + i) % total] += (noise * 0.75 + body) * amp * env
    elif kind == "hihat":
        length = int(0.032 * sample_rate)
        for i in range(length):
            t = i / length
            env = (1.0 - t) ** 2.6
            noise = rng.uniform(-1.0, 1.0)
            buf[(start_i + i) % total] += noise * amp * env


def smooth_lowpass(buf: list[float], alpha: float) -> list[float]:
    # Prime state from tail so loop boundary stays seamless
    y = 0.0
    for s in buf[-256:]:
        y = y + alpha * (s - y)
    out = [0.0] * len(buf)
    for i, s in enumerate(buf):
        y = y + alpha * (s - y)
        out[i] = y
    return out


def normalize_and_transcode_ogg(
    samples: list[float],
    out_ogg: Path,
    target_peak: float = 0.84,
    sample_rate: int = SAMPLE_RATE,
) -> int:
    peak = max((abs(s) for s in samples), default=1.0)
    gain = target_peak / peak if peak > 1e-6 else 1.0
    pcm = bytearray()
    for s in samples:
        val = int(max(-32767, min(32767, round(s * gain * 32767.0))))
        pcm.extend(val.to_bytes(2, byteorder="little", signed=True))

    with tempfile.TemporaryDirectory() as tmpdir:
        tmp_wav = Path(tmpdir) / f"{out_ogg.stem}.wav"
        with wave.open(str(tmp_wav), "wb") as wf:
            wf.setnchannels(1)
            wf.setsampwidth(2)
            wf.setframerate(sample_rate)
            wf.writeframes(pcm)
        subprocess.run(
            [
                "ffmpeg",
                "-y",
                "-loglevel",
                "error",
                "-i",
                str(tmp_wav),
                "-map_metadata",
                "-1",
                "-fflags",
                "+bitexact",
                "-flags:a",
                "+bitexact",
                "-bitexact",
                "-c:a",
                "libvorbis",
                "-q:a",
                "3",
                str(out_ogg),
            ],
            check=True,
        )
    return out_ogg.stat().st_size


def synthesize_club_bgm(sample_rate: int = SAMPLE_RATE) -> list[float]:
    """Warm, cozy sunset lounge loop: 80 BPM, 8 bars of 4/4 = exactly 24.0 s."""
    bpm = 80.0
    beat = 60.0 / bpm
    bar = beat * 4.0
    total_s = bar * 8.0
    buf = [0.0] * int(round(total_s * sample_rate))

    chords = [
        [53, 57, 60, 64],  # Fmaj7
        [48, 55, 59, 64],  # Cmaj7
        [50, 53, 57, 60],  # Dm7
        [45, 52, 55, 60],  # Am7
        [46, 53, 57, 62],  # Bbmaj7
        [53, 57, 60, 64],  # Fmaj7
        [43, 50, 53, 58],  # Gm7
        [48, 52, 55, 58],  # C7
    ]
    roots = [41, 48, 38, 45, 46, 41, 43, 48]

    for b, chord in enumerate(chords):
        t0 = b * bar
        for note in chord:
            add_tone_wrapped(
                buf, t0, bar * 0.96, midi_freq(note), 0.085, "triangle", 0.06, 0.25,
                sample_rate=sample_rate,
            )
        r = roots[b]
        bass_pat = [(0.0, r), (1.5, r + 7), (2.0, r + 5 if b % 2 == 0 else r + 3), (3.0, r + 7)]
        for offset_b, mn in bass_pat:
            add_tone_wrapped(
                buf, t0 + offset_b * beat, beat * 0.90, midi_freq(mn), 0.22, "triangle", 0.015, 0.08,
                sample_rate=sample_rate,
            )
        arp_order = [0, 1, 2, 3, 2, 1, 3, 2]
        for s_idx, ci in enumerate(arp_order):
            mn = chord[ci] + 12
            add_tone_wrapped(
                buf, t0 + s_idx * (beat * 0.5), beat * 0.65, midi_freq(mn), 0.065, "sine", 0.01, 0.14,
                sample_rate=sample_rate,
            )

    melody: list[tuple[float, float, int]] = [
        (0.0, 1.0, 72), (1.0, 0.5, 74), (1.5, 0.5, 76), (2.0, 1.5, 79), (3.5, 0.5, 76),
        (4.0, 1.5, 76), (5.5, 0.5, 74), (6.0, 1.5, 72), (7.5, 0.5, 71),
        (8.0, 1.0, 69), (9.0, 0.5, 72), (9.5, 0.5, 74), (10.0, 1.5, 77), (11.5, 0.5, 76),
        (12.0, 1.5, 72), (13.5, 0.5, 69), (14.0, 2.0, 72),
        (16.0, 1.0, 74), (17.0, 0.5, 77), (17.5, 0.5, 79), (18.0, 1.5, 81), (19.5, 0.5, 79),
        (20.0, 1.0, 77), (21.0, 0.5, 76), (21.5, 0.5, 74), (22.0, 1.5, 72), (23.5, 0.5, 69),
        (24.0, 1.0, 70), (25.0, 0.5, 74), (25.5, 0.5, 77), (26.0, 1.5, 74), (27.5, 0.5, 72),
        (28.0, 1.5, 70), (29.5, 0.5, 72), (30.0, 1.5, 69), (31.5, 0.5, 70),
    ]
    for start_b, len_b, mn in melody:
        add_tone_wrapped(
            buf,
            start_b * beat,
            len_b * beat * 0.92,
            midi_freq(mn),
            0.14,
            "square",
            0.015,
            0.10,
            duty=0.25,
            sample_rate=sample_rate,
        )

    return smooth_lowpass(buf, 0.28)


_DUEL_BPM = 160.0
_DUEL_BARS = 16
_DUEL_PROG: tuple[tuple[int, list[int]], ...] = (
    (50, [62, 65, 69]),  # Dm
    (46, [58, 62, 65]),  # Bb
    (48, [60, 64, 67]),  # C
    (45, [57, 61, 64]),  # A
    (50, [62, 65, 69]),  # Dm
    (46, [58, 62, 65]),  # Bb
    (48, [60, 64, 67]),  # C
    (45, [57, 61, 64]),  # A
    (43, [55, 58, 62]),  # Gm
    (50, [62, 65, 69]),  # Dm
    (46, [58, 62, 65]),  # Bb
    (45, [57, 61, 64]),  # A
    (43, [55, 58, 62]),  # Gm
    (41, [53, 57, 60]),  # F
    (39, [51, 55, 58]),  # Eb
    (45, [57, 61, 64]),  # A7 tension
)


def synthesize_duel_bgm(sample_rate: int = SAMPLE_RATE) -> list[float]:
    """Upbeat tactical battle pulse: 160 BPM, 16 bars of 4/4 = exactly 24.0 s."""
    bpm = _DUEL_BPM
    beat = 60.0 / bpm
    bar = beat * 4.0
    total_s = bar * _DUEL_BARS
    buf = [0.0] * int(round(total_s * sample_rate))
    rng = random.Random(2026)

    prog = _DUEL_PROG

    for b, (bass_root, triad) in enumerate(prog):
        t0 = b * bar
        for e in range(8):
            note = bass_root - 12 if e % 2 == 0 else bass_root
            amp = 0.24 if e % 2 == 0 else 0.16
            add_tone_wrapped(
                buf, t0 + e * (beat * 0.5), beat * 0.42, midi_freq(note), amp, "triangle", 0.004, 0.025,
                sample_rate=sample_rate,
            )
        arp_seq = [0, 1, 2, 1, 0, 2, 1, 2]
        for e, ti in enumerate(arp_seq):
            mn = triad[ti] + (12 if (b >= 8 and e % 2 == 1) else 0)
            add_tone_wrapped(
                buf,
                t0 + e * (beat * 0.5),
                beat * 0.40,
                midi_freq(mn),
                0.085,
                "square",
                0.004,
                0.03,
                duty=0.125,
                sample_rate=sample_rate,
            )
        add_drum_wrapped(buf, t0 + 0.0 * beat, "kick", 0.34, rng, sample_rate=sample_rate)
        add_drum_wrapped(buf, t0 + 1.0 * beat, "snare", 0.22, rng, sample_rate=sample_rate)
        add_drum_wrapped(buf, t0 + 2.0 * beat, "kick", 0.30, rng, sample_rate=sample_rate)
        add_drum_wrapped(buf, t0 + 2.5 * beat, "kick", 0.22 if b % 2 == 1 else 0.12, rng, sample_rate=sample_rate)
        add_drum_wrapped(buf, t0 + 3.0 * beat, "snare", 0.24, rng, sample_rate=sample_rate)
        for h in range(8):
            add_drum_wrapped(
                buf, t0 + h * (beat * 0.5), "hihat", 0.09 if h % 2 == 0 else 0.055, rng,
                sample_rate=sample_rate,
            )

    lead_bars: list[list[tuple[float, float, int]]] = [
        [(0, 1, 74), (1, 0.5, 77), (1.5, 0.5, 79), (2, 1.5, 81), (3.5, 0.5, 79)],
        [(0, 1, 77), (1, 1, 74), (2, 1.5, 70), (3.5, 0.5, 72)],
        [(0, 1, 72), (1, 0.5, 74), (1.5, 0.5, 76), (2, 1.5, 79), (3.5, 0.5, 76)],
        [(0, 2, 76), (2, 1, 73), (3, 1, 74)],
        [(0, 1, 74), (1, 0.5, 77), (1.5, 0.5, 81), (2, 1, 82), (3, 1, 81)],
        [(0, 1.5, 79), (1.5, 0.5, 77), (2, 2, 74)],
        [(0, 1, 76), (1, 0.5, 79), (1.5, 0.5, 81), (2, 1, 84), (3, 1, 81)],
        [(0, 2, 81), (2, 2, 79)],
        [(0, 1, 82), (1, 1, 79), (2, 1, 77), (3, 1, 74)],
        [(0, 1.5, 77), (1.5, 0.5, 79), (2, 2, 81)],
        [(0, 1, 79), (1, 1, 74), (2, 1.5, 77), (3.5, 0.5, 79)],
        [(0, 2, 81), (2, 1, 76), (3, 1, 73)],
        [(0, 1, 79), (1, 0.5, 82), (1.5, 0.5, 84), (2, 2, 82)],
        [(0, 1, 81), (1, 0.5, 79), (1.5, 0.5, 77), (2, 2, 77)],
        [(0, 1, 75), (1, 1, 79), (2, 1, 82), (3, 1, 79)],
        [(0, 1, 76), (1, 1, 79), (2, 1, 81), (3, 1, 85)],
    ]
    for b, notes in enumerate(lead_bars):
        t0 = b * bar
        for start_b, len_b, mn in notes:
            add_tone_wrapped(
                buf,
                t0 + start_b * beat,
                len_b * beat * 0.88,
                midi_freq(mn),
                0.15,
                "square",
                0.006,
                0.045,
                duty=0.5,
                sample_rate=sample_rate,
            )

    return smooth_lowpass(buf, 0.42)


def synthesize_boss_bgm(
    tone_fn: Callable = add_tone_wrapped,
    drum_fn: Callable = add_drum_wrapped,
    freq_fn: Callable[[int], float] = midi_freq,
    lowpass_fn: Callable[[list[float], float], list[float]] = smooth_lowpass,
    sample_rate: int = SAMPLE_RATE,
) -> list[float]:
    tone_fn = _bind_sample_rate(tone_fn, sample_rate)
    drum_fn = _bind_sample_rate(drum_fn, sample_rate)
    bpm = 148.0
    beat = 60.0 / bpm
    bar = beat * 4.0
    bars = 16
    total = int(round(bar * bars * sample_rate))
    buf = [0.0] * total
    rng = random.Random(909)
    prog = [
        (45, [57, 60, 64]), (41, [53, 57, 60]), (43, [55, 59, 62]), (40, [52, 56, 59]),
        (45, [57, 60, 64]), (41, [53, 57, 60]), (38, [50, 53, 57]), (40, [52, 56, 59]),
        (48, [60, 64, 67]), (46, [58, 62, 65]), (45, [57, 60, 64]), (43, [55, 59, 62]),
        (41, [53, 57, 60]), (38, [50, 53, 57]), (40, [52, 55, 59]), (40, [52, 56, 59]),
    ]
    for b, (root, triad) in enumerate(prog):
        t0 = b * bar
        for e in range(8):
            note = root - 12 if e % 2 == 0 else root
            tone_fn(
                buf,
                t0 + e * (beat * 0.5),
                beat * 0.4,
                freq_fn(note),
                0.25 if e % 2 == 0 else 0.17,
                "triangle",
                0.003,
                0.02,
            )
        for s in range(8):
            mn = triad[s % 3] + (12 if s >= 4 else 0)
            tone_fn(
                buf,
                t0 + s * (beat * 0.5),
                beat * 0.35,
                freq_fn(mn),
                0.09,
                "square",
                0.003,
                0.025,
                duty=0.125,
            )
        drum_fn(buf, t0 + 0.0 * beat, "kick", 0.36, rng)
        drum_fn(buf, t0 + 0.5 * beat, "kick", 0.20, rng)
        drum_fn(buf, t0 + 1.0 * beat, "snare", 0.26, rng)
        drum_fn(buf, t0 + 2.0 * beat, "kick", 0.34, rng)
        drum_fn(buf, t0 + 3.0 * beat, "snare", 0.28, rng)
        for h in range(8):
            drum_fn(buf, t0 + h * (beat * 0.5), "hihat", 0.10 if h % 2 == 0 else 0.06, rng)

    for b in range(bars):
        t0 = b * bar
        if b % 4 == 0:
            notes = [(0, 0.5, 69), (0.5, 0.5, 72), (1, 0.5, 76), (1.5, 0.5, 79), (2, 1, 81), (3, 1, 79)]
        elif b % 4 == 1:
            notes = [(0, 1, 77), (1, 0.5, 74), (1.5, 0.5, 76), (2, 1, 77), (3, 1, 74)]
        elif b % 4 == 2:
            notes = [(0, 0.5, 79), (0.5, 0.5, 76), (1, 1, 79), (2, 1, 83), (3, 1, 81)]
        else:
            notes = [(0, 1.5, 76), (1.5, 0.5, 74), (2, 1, 71), (3, 1, 76)]
        for sb, lb, mn in notes:
            tone_fn(
                buf,
                t0 + sb * beat,
                lb * beat * 0.85,
                freq_fn(mn + (12 if b >= 8 else 0)),
                0.14,
                "square",
                0.005,
                0.035,
                duty=0.5,
            )
    return lowpass_fn(buf, 0.45)


def synthesize_cup_bgm(
    tone_fn: Callable = add_tone_wrapped,
    drum_fn: Callable = add_drum_wrapped,
    freq_fn: Callable[[int], float] = midi_freq,
    lowpass_fn: Callable[[list[float], float], list[float]] = smooth_lowpass,
    sample_rate: int = SAMPLE_RATE,
) -> list[float]:
    """Upbeat competitive tournament theme in G major: 140 BPM, 14 bars = 24.0 s exact."""
    tone_fn = _bind_sample_rate(tone_fn, sample_rate)
    drum_fn = _bind_sample_rate(drum_fn, sample_rate)
    bpm = 140.0
    beat = 60.0 / bpm
    bar = beat * 4.0
    bars = 14
    total = int(round(bar * bars * sample_rate))
    buf = [0.0] * total
    rng = random.Random(2801)

    prog = [
        (43, [55, 59, 62]),  # G
        (47, [59, 62, 66]),  # Bm/F# energy
        (48, [60, 64, 67]),  # C
        (50, [62, 66, 69]),  # D
        (43, [55, 59, 62]),  # G
        (40, [52, 55, 59]),  # Em
        (48, [60, 64, 67]),  # C
        (50, [62, 66, 69]),  # D
        (40, [52, 55, 59]),  # Em
        (47, [59, 62, 66]),  # Bm
        (48, [60, 64, 67]),  # C
        (43, [55, 59, 62]),  # G
        (45, [57, 60, 64]),  # Am
        (50, [62, 66, 69]),  # D7 punch
    ]

    for b, (root, triad) in enumerate(prog):
        t0 = b * bar
        bass_pat = [
            (0.0, root - 12, 0.24),
            (0.5, root, 0.16),
            (1.0, root - 12, 0.20),
            (1.5, root + 7 - 12, 0.17),
            (2.0, root - 12, 0.24),
            (2.5, root, 0.16),
            (3.0, root + 7 - 12, 0.21),
            (3.5, root, 0.17),
        ]
        for off_b, mn, amp in bass_pat:
            tone_fn(buf, t0 + off_b * beat, beat * 0.42, freq_fn(mn), amp, "triangle", 0.004, 0.025)

        arp_seq = [0, 1, 2, 1, 2, 1, 0, 2]
        for e, ti in enumerate(arp_seq):
            mn = triad[ti] + (12 if (b >= 8 and e % 2 == 0) else 0)
            tone_fn(
                buf,
                t0 + e * (beat * 0.5),
                beat * 0.36,
                freq_fn(mn),
                0.08,
                "square",
                0.003,
                0.026,
                duty=0.125,
            )

        drum_fn(buf, t0 + 0.0 * beat, "kick", 0.33, rng)
        drum_fn(buf, t0 + 1.0 * beat, "snare", 0.23, rng)
        drum_fn(buf, t0 + 1.5 * beat, "kick", 0.18, rng)
        drum_fn(buf, t0 + 2.0 * beat, "kick", 0.31, rng)
        drum_fn(buf, t0 + 3.0 * beat, "snare", 0.25, rng)
        if b == 7 or b == 13:
            drum_fn(buf, t0 + 3.5 * beat, "snare", 0.19, rng)
            drum_fn(buf, t0 + 3.75 * beat, "snare", 0.22, rng)
        for h in range(8):
            drum_fn(buf, t0 + h * (beat * 0.5), "hihat", 0.095 if h % 2 == 1 else 0.05, rng)

    lead_bars: list[list[tuple[float, float, int]]] = [
        [(0.0, 0.5, 67), (0.5, 0.5, 71), (1.0, 1.0, 74), (2.0, 0.5, 79), (2.5, 0.5, 78), (3.0, 1.0, 74)],
        [(0.0, 1.0, 74), (1.0, 0.5, 71), (1.5, 0.5, 74), (2.0, 2.0, 78)],
        [(0.0, 0.5, 76), (0.5, 0.5, 79), (1.0, 1.0, 81), (2.0, 0.5, 79), (2.5, 0.5, 76), (3.0, 1.0, 72)],
        [(0.0, 1.5, 74), (1.5, 0.5, 76), (2.0, 1.0, 78), (3.0, 1.0, 74)],
        [(0.0, 0.5, 79), (0.5, 0.5, 78), (1.0, 1.0, 79), (2.0, 0.5, 83), (2.5, 0.5, 81), (3.0, 1.0, 79)],
        [(0.0, 1.0, 76), (1.0, 0.5, 74), (1.5, 0.5, 71), (2.0, 2.0, 76)],
        [(0.0, 0.5, 72), (0.5, 0.5, 76), (1.0, 1.0, 79), (2.0, 1.0, 84), (3.0, 1.0, 83)],
        [(0.0, 1.5, 81), (1.5, 0.5, 79), (2.0, 1.0, 78), (3.0, 1.0, 74)],
        [(0.0, 1.0, 76), (1.0, 0.5, 79), (1.5, 0.5, 83), (2.0, 1.5, 81), (3.5, 0.5, 79)],
        [(0.0, 1.0, 78), (1.0, 0.5, 74), (1.5, 0.5, 78), (2.0, 2.0, 83)],
        [(0.0, 0.5, 84), (0.5, 0.5, 83), (1.0, 1.0, 79), (2.0, 0.5, 76), (2.5, 0.5, 79), (3.0, 1.0, 81)],
        [(0.0, 1.5, 79), (1.5, 0.5, 76), (2.0, 1.5, 74), (3.5, 0.5, 71)],
        [(0.0, 0.5, 72), (0.5, 0.5, 76), (1.0, 0.5, 79), (1.5, 0.5, 81), (2.0, 1.0, 84), (3.0, 1.0, 81)],
        [(0.0, 0.5, 78), (0.5, 0.5, 81), (1.0, 1.0, 86), (2.0, 1.0, 83), (3.0, 1.0, 78)],
    ]
    for b, notes in enumerate(lead_bars):
        t0 = b * bar
        for start_b, len_b, mn in notes:
            tone_fn(
                buf,
                t0 + start_b * beat,
                len_b * beat * 0.86,
                freq_fn(mn),
                0.15,
                "square",
                0.005,
                0.04,
                duty=0.5,
            )
            if len_b >= 1.5:
                tone_fn(
                    buf,
                    t0 + start_b * beat,
                    len_b * beat * 0.84,
                    freq_fn(mn - 5),
                    0.06,
                    "triangle",
                    0.008,
                    0.05,
                )

    return lowpass_fn(buf, 0.43)


def synthesize_puzzle_bgm(
    tone_fn: Callable = add_tone_wrapped,
    drum_fn: Callable = add_drum_wrapped,
    freq_fn: Callable[[int], float] = midi_freq,
    lowpass_fn: Callable[[list[float], float], list[float]] = smooth_lowpass,
    sample_rate: int = SAMPLE_RATE,
) -> list[float]:
    """Crisp thoughtful puzzle/logic theme in D Dorian: 100 BPM, 10 bars = 24.0 s exact."""
    tone_fn = _bind_sample_rate(tone_fn, sample_rate)
    drum_fn = _bind_sample_rate(drum_fn, sample_rate)
    bpm = 100.0
    beat = 60.0 / bpm
    bar = beat * 4.0
    bars = 10
    total = int(round(bar * bars * sample_rate))
    buf = [0.0] * total
    rng = random.Random(2802)

    chords = [
        (50, [62, 65, 69, 72]),  # Dm7
        (43, [59, 62, 64, 67]),  # G6
        (50, [62, 65, 69, 72]),  # Dm7
        (45, [60, 64, 67, 71]),  # Am7
        (46, [58, 62, 65, 69]),  # Bbmaj7
        (48, [60, 64, 67, 71]),  # Cmaj7
        (41, [57, 60, 64, 67]),  # Fmaj7
        (43, [59, 62, 65, 69]),  # G9sus feel
        (45, [60, 64, 67, 69]),  # Am7
        (50, [62, 65, 69, 72]),  # Dm7 settle
    ]

    for b, (root, chord) in enumerate(chords):
        t0 = b * bar
        ost = [(0.0, root, 0.20), (1.0, root + 7, 0.14), (2.0, root, 0.19), (3.0, root + 5, 0.14)]
        for off_b, mn, amp in ost:
            tone_fn(buf, t0 + off_b * beat, beat * 0.58, freq_fn(mn), amp, "triangle", 0.008, 0.09)

        pat = [0, 2, 1, 3, 2, 0, 3, 1]
        for s_idx, ci in enumerate(pat):
            mn = chord[ci] + (12 if s_idx % 4 == 3 else 0)
            t = t0 + s_idx * (beat * 0.5)
            tone_fn(buf, t, beat * 0.34, freq_fn(mn), 0.10, "sine", 0.004, 0.08)
            tone_fn(buf, t, beat * 0.18, freq_fn(mn + 12), 0.032, "triangle", 0.003, 0.04)

        for q in range(8):
            amp = 0.065 if q % 2 == 0 else 0.035
            drum_fn(buf, t0 + q * (beat * 0.5), "hihat", amp, rng)
        if b % 2 == 1:
            drum_fn(buf, t0 + 2.5 * beat, "kick", 0.14, rng)

    melody: list[list[tuple[float, float, int]]] = [
        [(0.0, 0.5, 74), (0.5, 0.5, 76), (1.0, 1.0, 77), (2.0, 0.5, 76), (2.5, 0.5, 74), (3.0, 1.0, 72)],
        [(0.0, 1.0, 71), (1.0, 0.5, 74), (1.5, 0.5, 76), (2.0, 1.5, 74)],
        [(0.0, 0.5, 74), (0.5, 0.5, 77), (1.0, 1.0, 81), (2.0, 0.5, 79), (2.5, 0.5, 77), (3.0, 1.0, 76)],
        [(0.0, 1.5, 72), (1.5, 0.5, 74), (2.0, 2.0, 76)],
        [(0.0, 0.5, 77), (0.5, 0.5, 74), (1.0, 1.0, 79), (2.0, 1.0, 77), (3.0, 1.0, 74)],
        [(0.0, 0.5, 76), (0.5, 0.5, 79), (1.0, 1.0, 83), (2.0, 1.5, 79)],
        [(0.0, 1.0, 81), (1.0, 0.5, 77), (1.5, 0.5, 76), (2.0, 1.0, 74), (3.0, 1.0, 72)],
        [(0.0, 0.5, 74), (0.5, 0.5, 77), (1.0, 1.0, 79), (2.0, 2.0, 76)],
        [(0.0, 1.0, 76), (1.0, 0.5, 72), (1.5, 0.5, 74), (2.0, 1.0, 72), (3.0, 1.0, 69)],
        [(0.0, 1.5, 74), (1.5, 0.5, 76), (2.0, 1.0, 74), (3.0, 1.0, 72)],
    ]
    for b, notes in enumerate(melody):
        t0 = b * bar
        for start_b, len_b, mn in notes:
            tone_fn(
                buf,
                t0 + start_b * beat,
                len_b * beat * 0.80,
                freq_fn(mn),
                0.11,
                "square",
                0.008,
                0.06,
                duty=0.25,
            )

    return lowpass_fn(buf, 0.31)


def synthesize_victory_bgm(
    tone_fn: Callable = add_tone_wrapped,
    drum_fn: Callable = add_drum_wrapped,
    freq_fn: Callable[[int], float] = midi_freq,
    lowpass_fn: Callable[[list[float], float], list[float]] = smooth_lowpass,
    sample_rate: int = SAMPLE_RATE,
) -> list[float]:
    """Warm celebratory Hall-of-Fame loop in Bb major: 120 BPM, 12 bars = 24.0 s exact."""
    tone_fn = _bind_sample_rate(tone_fn, sample_rate)
    drum_fn = _bind_sample_rate(drum_fn, sample_rate)
    bpm = 120.0
    beat = 60.0 / bpm
    bar = beat * 4.0
    bars = 12
    total = int(round(bar * bars * sample_rate))
    buf = [0.0] * total
    rng = random.Random(2803)

    prog = [
        (46, [58, 62, 65, 69]),  # Bbmaj7
        (41, [53, 57, 60, 65]),  # F
        (43, [55, 58, 62, 65]),  # Gm7
        (39, [51, 55, 58, 62]),  # Ebmaj7
        (46, [58, 62, 65, 70]),  # Bb
        (48, [60, 63, 67, 70]),  # Cm7
        (39, [51, 55, 58, 62]),  # Ebmaj7
        (41, [53, 57, 60, 63]),  # F7
        (43, [55, 58, 62, 67]),  # Gm
        (46, [58, 62, 65, 69]),  # Bbmaj7
        (48, [60, 63, 67, 70]),  # Cm7
        (41, [53, 57, 60, 65]),  # F
    ]

    for b, (root, chord) in enumerate(prog):
        t0 = b * bar
        for mn in chord:
            tone_fn(buf, t0, bar * 0.94, freq_fn(mn), 0.068, "triangle", 0.04, 0.20)
        bass = [(0.0, root, 0.22), (1.0, root + 7, 0.14), (2.0, root + 12, 0.18), (3.0, root + 7, 0.15)]
        for off_b, mn, amp in bass:
            tone_fn(buf, t0 + off_b * beat, beat * 0.72, freq_fn(mn), amp, "triangle", 0.01, 0.06)
        arp = [0, 1, 2, 3, 2, 3, 1, 2]
        for s_idx, ci in enumerate(arp):
            mn = chord[ci] + 12
            tone_fn(buf, t0 + s_idx * (beat * 0.5), beat * 0.55, freq_fn(mn), 0.062, "sine", 0.006, 0.12)
        drum_fn(buf, t0 + 0.0 * beat, "kick", 0.24, rng)
        drum_fn(buf, t0 + 2.0 * beat, "kick", 0.20, rng)
        drum_fn(buf, t0 + 1.0 * beat, "snare", 0.13, rng)
        drum_fn(buf, t0 + 3.0 * beat, "snare", 0.15, rng)
        for h in range(4):
            drum_fn(buf, t0 + h * beat, "hihat", 0.065, rng)

    lead_bars: list[list[tuple[float, float, int]]] = [
        [(0.0, 1.0, 70), (1.0, 0.5, 74), (1.5, 0.5, 77), (2.0, 1.5, 82), (3.5, 0.5, 81)],
        [(0.0, 1.0, 79), (1.0, 0.5, 77), (1.5, 0.5, 74), (2.0, 2.0, 77)],
        [(0.0, 1.0, 74), (1.0, 0.5, 77), (1.5, 0.5, 79), (2.0, 1.5, 82), (3.5, 0.5, 79)],
        [(0.0, 1.5, 75), (1.5, 0.5, 74), (2.0, 2.0, 72)],
        [(0.0, 0.5, 70), (0.5, 0.5, 74), (1.0, 1.0, 77), (2.0, 1.0, 82), (3.0, 1.0, 86)],
        [(0.0, 1.5, 84), (1.5, 0.5, 82), (2.0, 1.0, 79), (3.0, 1.0, 82)],
        [(0.0, 1.0, 84), (1.0, 0.5, 82), (1.5, 0.5, 79), (2.0, 2.0, 75)],
        [(0.0, 1.0, 77), (1.0, 1.0, 79), (2.0, 2.0, 81)],
        [(0.0, 1.0, 82), (1.0, 0.5, 79), (1.5, 0.5, 77), (2.0, 1.5, 74), (3.5, 0.5, 77)],
        [(0.0, 1.5, 82), (1.5, 0.5, 81), (2.0, 1.5, 77), (3.5, 0.5, 74)],
        [(0.0, 1.0, 75), (1.0, 0.5, 79), (1.5, 0.5, 82), (2.0, 1.5, 79), (3.5, 0.5, 77)],
        [(0.0, 1.0, 77), (1.0, 1.0, 75), (2.0, 1.0, 72), (3.0, 1.0, 69)],
    ]
    for b, notes in enumerate(lead_bars):
        t0 = b * bar
        for start_b, len_b, mn in notes:
            tone_fn(
                buf,
                t0 + start_b * beat,
                len_b * beat * 0.90,
                freq_fn(mn),
                0.135,
                "square",
                0.012,
                0.08,
                duty=0.25,
            )

    return lowpass_fn(buf, 0.34)


def synthesize_spire_bgm(
    tone_fn: Callable = add_tone_wrapped,
    drum_fn: Callable = add_drum_wrapped,
    freq_fn: Callable[[int], float] = midi_freq,
    lowpass_fn: Callable[[list[float], float], list[float]] = smooth_lowpass,
    sample_rate: int = SAMPLE_RATE,
) -> list[float]:
    """Mystical ascending arpeggio Relic Spire theme: 120 BPM, 12 bars = exact 24.0 s."""
    tone_fn = _bind_sample_rate(tone_fn, sample_rate)
    drum_fn = _bind_sample_rate(drum_fn, sample_rate)
    bpm = 120.0
    beat = 60.0 / bpm
    bar = beat * 4.0
    bars = 12
    total = int(round(bar * bars * sample_rate))
    buf = [0.0] * total
    rng = random.Random(5130)

    # Floating D-minor / Dorian crystal ascent progression
    prog = [
        (50, [62, 65, 69, 74]),  # Dm(add9/oct)
        (46, [58, 62, 65, 70]),  # Bbmaj
        (48, [60, 64, 67, 72]),  # C
        (45, [57, 60, 64, 69]),  # Am
        (43, [55, 58, 62, 67]),  # Gm
        (41, [53, 57, 60, 65]),  # F
        (48, [60, 64, 67, 74]),  # C(add9)
        (45, [57, 61, 64, 69]),  # A (lift)
        (50, [62, 65, 69, 76]),  # Dm9 shimmer
        (46, [58, 62, 65, 74]),  # Bbmaj9
        (43, [55, 59, 62, 69]),  # G Dorian lift
        (45, [57, 61, 64, 73]),  # A7 return
    ]

    for b, (root, chord) in enumerate(prog):
        t0 = b * bar
        # Deep resonant pedal bass tone
        tone_fn(buf, t0, bar * 0.94, freq_fn(root - 12), 0.16, "triangle", 0.05, 0.22)
        tone_fn(buf, t0 + 2.0 * beat, beat * 1.8, freq_fn(root), 0.12, "triangle", 0.04, 0.18)
        # Mystical ascending 8-step crystal arpeggio climbing an octave
        for s_idx in range(8):
            note = chord[s_idx % 4] + (12 if s_idx >= 4 else 0)
            t = t0 + s_idx * (beat * 0.5)
            tone_fn(buf, t, beat * 0.46, freq_fn(note), 0.095, "sine", 0.005, 0.14)
            tone_fn(
                buf,
                t,
                beat * 0.26,
                freq_fn(note + 12),
                0.036,
                "square",
                0.003,
                0.05,
                duty=0.125,
            )
        # Subtle shimmering pad fifth
        tone_fn(buf, t0, bar * 0.92, freq_fn(root + 7), 0.055, "sine", 0.12, 0.25)
        # Ethereal light pulse percussion
        drum_fn(buf, t0 + 0.0 * beat, "kick", 0.15, rng)
        if b % 2 == 1:
            drum_fn(buf, t0 + 2.5 * beat, "kick", 0.10, rng)
        for h in range(4):
            drum_fn(buf, t0 + (h + 0.5) * beat, "hihat", 0.042, rng)

    lead_bars: list[list[tuple[float, float, int]]] = [
        [(0.0, 1.5, 74), (1.5, 0.5, 77), (2.0, 2.0, 81)],
        [(0.0, 1.0, 79), (1.0, 1.0, 77), (2.0, 2.0, 74)],
        [(0.0, 1.5, 76), (1.5, 0.5, 79), (2.0, 2.0, 84)],
        [(0.0, 2.0, 81), (2.0, 2.0, 76)],
        [(0.0, 1.0, 79), (1.0, 0.5, 82), (1.5, 0.5, 84), (2.0, 2.0, 86)],
        [(0.0, 1.5, 84), (1.5, 0.5, 81), (2.0, 2.0, 77)],
        [(0.0, 1.0, 79), (1.0, 1.0, 84), (2.0, 2.0, 86)],
        [(0.0, 2.0, 85), (2.0, 1.0, 81), (3.0, 1.0, 76)],
        [(0.0, 1.5, 81), (1.5, 0.5, 84), (2.0, 2.0, 88)],
        [(0.0, 1.0, 86), (1.0, 1.0, 82), (2.0, 2.0, 81)],
        [(0.0, 1.5, 79), (1.5, 0.5, 83), (2.0, 2.0, 86)],
        [(0.0, 1.0, 85), (1.0, 1.0, 81), (2.0, 2.0, 79)],
    ]
    for b, notes in enumerate(lead_bars):
        t0 = b * bar
        for start_b, len_b, mn in notes:
            tone_fn(
                buf,
                t0 + start_b * beat,
                len_b * beat * 0.90,
                freq_fn(mn),
                0.095,
                "triangle",
                0.015,
                0.14,
            )

    return lowpass_fn(buf, 0.36)


def synthesize_duel_tension_stem(sample_rate: int = SAMPLE_RATE) -> list[float]:
    """Phase-locked driving percussion + counter-melody layer for duel_bgm.ogg."""
    bpm = _DUEL_BPM
    beat = 60.0 / bpm
    bar = beat * 4.0
    total_s = bar * _DUEL_BARS
    buf = [0.0] * int(round(total_s * sample_rate))
    rng = random.Random(2027)

    counter_seq = [2, 1, 2, 0, 1, 2, 0, 2]
    for b, (bass_root, triad) in enumerate(_DUEL_PROG):
        t0 = b * bar
        # Syncopated sawtooth stab reinforcing chord changes on off-beats
        for off_b in (0.5, 1.5, 3.5):
            add_tone_wrapped(
                buf,
                t0 + off_b * beat,
                beat * 0.24,
                midi_freq(bass_root + 12),
                0.11,
                "saw",
                0.002,
                0.02,
                sample_rate=sample_rate,
            )
        # Counter-melody weaving complementary rhythm around duel_bgm lead
        for e, ti in enumerate(counter_seq):
            mn = triad[ti] + (12 if (b % 2 == 1 and e >= 4) else 0)
            amp = 0.095 if e % 2 == 1 else 0.055
            add_tone_wrapped(
                buf,
                t0 + e * (beat * 0.5) + beat * 0.25,
                beat * 0.22,
                midi_freq(mn),
                amp,
                "square",
                0.003,
                0.02,
                duty=0.25,
                sample_rate=sample_rate,
            )
        # Driving 16th hi-hats + double kick + snare ghost fills
        for s in range(16):
            amp = 0.085 if s % 4 == 2 else (0.048 if s % 2 == 0 else 0.030)
            add_drum_wrapped(buf, t0 + s * (beat * 0.25), "hihat", amp, rng, sample_rate=sample_rate)
        for kb in (0.0, 0.75, 1.5, 2.0, 2.75):
            add_drum_wrapped(buf, t0 + kb * beat, "kick", 0.22, rng, sample_rate=sample_rate)
        add_drum_wrapped(buf, t0 + 1.0 * beat, "snare", 0.19, rng, sample_rate=sample_rate)
        add_drum_wrapped(buf, t0 + 3.0 * beat, "snare", 0.21, rng, sample_rate=sample_rate)
        if b % 4 == 3:
            add_drum_wrapped(buf, t0 + 3.25 * beat, "snare", 0.15, rng, sample_rate=sample_rate)
            add_drum_wrapped(buf, t0 + 3.5 * beat, "snare", 0.18, rng, sample_rate=sample_rate)
            add_drum_wrapped(buf, t0 + 3.75 * beat, "snare", 0.22, rng, sample_rate=sample_rate)

    return smooth_lowpass(buf, 0.48)


def synthesize_duel_low_life_stem(sample_rate: int = SAMPLE_RATE) -> list[float]:
    """Phase-locked urgent high pulse ostinato + heartbeat layer for duel_bgm.ogg."""
    bpm = _DUEL_BPM
    beat = 60.0 / bpm
    bar = beat * 4.0
    total_s = bar * _DUEL_BARS
    buf = [0.0] * int(round(total_s * sample_rate))
    rng = random.Random(2028)

    for b, (bass_root, triad) in enumerate(_DUEL_PROG):
        t0 = b * bar
        # Urgent high 16th-note narrow-pulse ostinato alternating triad + octave
        high_top = triad[2] + 12
        high_fifth = triad[1] + 12
        for s in range(16):
            mn = high_top if s % 4 == 0 else (high_fifth if s % 2 == 0 else triad[0] + 12)
            if b == 15 and s >= 8:
                mn = triad[2] + 12 + (s - 8) % 2
            amp = 0.088 if s % 4 == 0 else 0.056
            add_tone_wrapped(
                buf,
                t0 + s * (beat * 0.25),
                beat * 0.16,
                midi_freq(mn),
                amp,
                "square",
                0.002,
                0.015,
                duty=0.125,
                sample_rate=sample_rate,
            )
        # Tight heartbeat double-kick sub pulse on beats 0/0.5 and 2/2.5
        for kb, amp in ((0.0, 0.30), (0.5, 0.19), (2.0, 0.28), (2.5, 0.18)):
            add_drum_wrapped(buf, t0 + kb * beat, "kick", amp, rng, sample_rate=sample_rate)
        # Low pedal warning pulse synced to downbeat
        add_tone_wrapped(
            buf,
            t0,
            beat * 0.45,
            midi_freq(bass_root - 12),
            0.16,
            "triangle",
            0.004,
            0.03,
            sample_rate=sample_rate,
        )

    return smooth_lowpass(buf, 0.50)


TRACK_BUILDERS: tuple[tuple[str, Callable[[], list[float]]], ...] = (
    ("club_bgm.ogg", synthesize_club_bgm),
    ("duel_bgm.ogg", synthesize_duel_bgm),
    ("boss_bgm.ogg", synthesize_boss_bgm),
    ("cup_bgm.ogg", synthesize_cup_bgm),
    ("puzzle_bgm.ogg", synthesize_puzzle_bgm),
    ("victory_bgm.ogg", synthesize_victory_bgm),
    ("spire_bgm.ogg", synthesize_spire_bgm),
    ("duel_tension_stem.ogg", synthesize_duel_tension_stem),
    ("duel_low_life_stem.ogg", synthesize_duel_low_life_stem),
)


def generate_audio(
    audio_dir: Path = AUDIO_DIR,
    selected: Sequence[str] | None = None,
) -> list[tuple[str, int]]:
    """Synthesize and transcode all (or selected) demo pack chiptune Ogg Vorbis tracks."""
    audio_dir.mkdir(parents=True, exist_ok=True)
    builders = dict(TRACK_BUILDERS)
    if selected is None:
        names = [name for name, _ in TRACK_BUILDERS]
    else:
        names = []
        for raw in selected:
            key = raw if raw.endswith(".ogg") else f"{raw}.ogg"
            if key not in builders:
                known = ", ".join(builders)
                raise ValueError(f"Unknown track {raw!r}; expected one of: {known}")
            if key not in names:
                names.append(key)
    results: list[tuple[str, int]] = []
    for filename in names:
        size = normalize_and_transcode_ogg(builders[filename](), audio_dir / filename)
        results.append((filename, size))
    return results
