"""Milestone 8 (Wave 2) original chiptune BGM synthesis helpers for ManaClub's demo pack.

Imported by tools/generate_demo_assets.py so running that single script produces
all 6 seamless-looping mono 22050 Hz Ogg Vorbis tracks:
  club_bgm.ogg, duel_bgm.ogg, boss_bgm.ogg, cup_bgm.ogg, puzzle_bgm.ogg, victory_bgm.ogg

100% original compositions. Zero third-party franchise IP.
"""

from __future__ import annotations

import random


def synthesize_cup_bgm(
    add_tone_wrapped,
    add_drum_wrapped,
    midi_freq,
    smooth_lowpass,
    sample_rate: int,
) -> list[float]:
    """Upbeat competitive tournament theme in G major: 140 BPM, 14 bars = 24.0 s exact."""
    bpm = 140.0
    beat = 60.0 / bpm
    bar = beat * 4.0
    bars = 14
    total = int(round(bar * bars * sample_rate))
    buf = [0.0] * total
    rng = random.Random(2801)

    # Energetic G-major tournament progression (4 + 4 + 4 + 2 turnaround bars)
    prog = [
        # A phrase: triumphant opening
        (43, [55, 59, 62]),  # G
        (47, [59, 62, 66]),  # Bm/F# energy
        (48, [60, 64, 67]),  # C
        (50, [62, 66, 69]),  # D
        # A' phrase: driving lift
        (43, [55, 59, 62]),  # G
        (40, [52, 55, 59]),  # Em
        (48, [60, 64, 67]),  # C
        (50, [62, 66, 69]),  # D
        # B phrase: rival bracket clash
        (40, [52, 55, 59]),  # Em
        (47, [59, 62, 66]),  # Bm
        (48, [60, 64, 67]),  # C
        (43, [55, 59, 62]),  # G
        # Turnaround fill back into G
        (45, [57, 60, 64]),  # Am
        (50, [62, 66, 69]),  # D7 punch
    ]

    for b, (root, triad) in enumerate(prog):
        t0 = b * bar
        # Bouncy pumping octave bassline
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
            add_tone_wrapped(
                buf, t0 + off_b * beat, beat * 0.42, midi_freq(mn), amp, "triangle", 0.004, 0.025
            )

        # Crisp competitive 12.5% pulse arpeggio
        arp_seq = [0, 1, 2, 1, 2, 1, 0, 2]
        for e, ti in enumerate(arp_seq):
            mn = triad[ti] + (12 if (b >= 8 and e % 2 == 0) else 0)
            add_tone_wrapped(
                buf,
                t0 + e * (beat * 0.5),
                beat * 0.36,
                midi_freq(mn),
                0.08,
                "square",
                0.003,
                0.026,
                duty=0.125,
            )

        # Stadium groove percussion
        add_drum_wrapped(buf, t0 + 0.0 * beat, "kick", 0.33, rng)
        add_drum_wrapped(buf, t0 + 1.0 * beat, "snare", 0.23, rng)
        add_drum_wrapped(buf, t0 + 1.5 * beat, "kick", 0.18, rng)
        add_drum_wrapped(buf, t0 + 2.0 * beat, "kick", 0.31, rng)
        add_drum_wrapped(buf, t0 + 3.0 * beat, "snare", 0.25, rng)
        if b == 7 or b == 13:
            add_drum_wrapped(buf, t0 + 3.5 * beat, "snare", 0.19, rng)
            add_drum_wrapped(buf, t0 + 3.75 * beat, "snare", 0.22, rng)
        for h in range(8):
            add_drum_wrapped(buf, t0 + h * (beat * 0.5), "hihat", 0.095 if h % 2 == 1 else 0.05, rng)

    # Original bright brassy cup lead melody (14 bars)
    lead_bars: list[list[tuple[float, float, int]]] = [
        [(0.0, 0.5, 67), (0.5, 0.5, 71), (1.0, 1.0, 74), (2.0, 0.5, 79), (2.5, 0.5, 78), (3.0, 1.0, 74)],
        [(0.0, 1.0, 74), (1.0, 0.5, 71), (1.5, 0.5, 74), (2.0, 2.0, 78)],
        [(0.0, 0.5, 76), (0.5, 0.5, 79), (1.0, 1.0, 81), (2.0, 0.5, 79), (2.5, 0.5, 76), (3.0, 1.0, 72)],
        [(0.0, 1.5, 74), (1.5, 0.5, 76), (2.0, 1.0, 78), (3.0, 1.0, 74)],
        [(0.0, 0.5, 79), (0.5, 0.5, 78), (1.0, 1.0, 79), (2.0, 0.5, 83), (2.5, 0.5, 81), (3.0, 1.0, 79)],
        [(0.0, 1.0, 76), (1.0, 0.5, 74), (1.5, 0.5, 71), (2.0, 2.0, 76)],
        [(0.0, 0.5, 72), (0.5, 0.5, 76), (1.0, 1.0, 79), (2.0, 1.0, 84), (3.0, 1.0, 83)],
        [(0.0, 1.5, 81), (1.5, 0.5, 79), (2.0, 1.0, 78), (3.0, 1.0, 74)],
        # B phrase
        [(0.0, 1.0, 76), (1.0, 0.5, 79), (1.5, 0.5, 83), (2.0, 1.5, 81), (3.5, 0.5, 79)],
        [(0.0, 1.0, 78), (1.0, 0.5, 74), (1.5, 0.5, 78), (2.0, 2.0, 83)],
        [(0.0, 0.5, 84), (0.5, 0.5, 83), (1.0, 1.0, 79), (2.0, 0.5, 76), (2.5, 0.5, 79), (3.0, 1.0, 81)],
        [(0.0, 1.5, 79), (1.5, 0.5, 76), (2.0, 1.5, 74), (3.5, 0.5, 71)],
        # Turnaround climb
        [(0.0, 0.5, 72), (0.5, 0.5, 76), (1.0, 0.5, 79), (1.5, 0.5, 81), (2.0, 1.0, 84), (3.0, 1.0, 81)],
        [(0.0, 0.5, 78), (0.5, 0.5, 81), (1.0, 1.0, 86), (2.0, 1.0, 83), (3.0, 1.0, 78)],
    ]
    for b, notes in enumerate(lead_bars):
        t0 = b * bar
        for start_b, len_b, mn in notes:
            add_tone_wrapped(
                buf,
                t0 + start_b * beat,
                len_b * beat * 0.86,
                midi_freq(mn),
                0.15,
                "square",
                0.005,
                0.04,
                duty=0.5,
            )
            # Subtle warm harmony fifth on longer accent notes
            if len_b >= 1.5:
                add_tone_wrapped(
                    buf,
                    t0 + start_b * beat,
                    len_b * beat * 0.84,
                    midi_freq(mn - 5),
                    0.06,
                    "triangle",
                    0.008,
                    0.05,
                )

    return smooth_lowpass(buf, 0.43)


def synthesize_puzzle_bgm(
    add_tone_wrapped,
    add_drum_wrapped,
    midi_freq,
    smooth_lowpass,
    sample_rate: int,
) -> list[float]:
    """Crisp thoughtful puzzle/logic theme in D Dorian: 100 BPM, 10 bars = 24.0 s exact."""
    bpm = 100.0
    beat = 60.0 / bpm
    bar = beat * 4.0
    bars = 10
    total = int(round(bar * bars * sample_rate))
    buf = [0.0] * total
    rng = random.Random(2802)

    # Focused clockwork Dorian harmony: Dm9 - G13 - Cmaj7 - Am7 ...
    chords = [
        (50, [62, 65, 69, 72]),  # Dm7
        (43, [59, 62, 64, 67]),  # G6
        (50, [62, 65, 69, 72]),  # Dm7
        (45, [60, 64, 67, 71]),  # Am7
        (46, [58, 62, 65, 69]),  # Bbmaj7 (curious twist)
        (48, [60, 64, 67, 71]),  # Cmaj7
        (41, [57, 60, 64, 67]),  # Fmaj7
        (43, [59, 62, 65, 69]),  # G9sus feel
        (45, [60, 64, 67, 69]),  # Am7
        (50, [62, 65, 69, 72]),  # Dm7 settle
    ]

    for b, (root, chord) in enumerate(chords):
        t0 = b * bar
        # Soft ticking clockwork bass ostinato
        ost = [(0.0, root, 0.20), (1.0, root + 7, 0.14), (2.0, root, 0.19), (3.0, root + 5, 0.14)]
        for off_b, mn, amp in ost:
            add_tone_wrapped(
                buf, t0 + off_b * beat, beat * 0.58, midi_freq(mn), amp, "triangle", 0.008, 0.09
            )

        # Delicate plucked marimba/celesta arpeggio
        pat = [0, 2, 1, 3, 2, 0, 3, 1]
        for s_idx, ci in enumerate(pat):
            mn = chord[ci] + (12 if s_idx % 4 == 3 else 0)
            t = t0 + s_idx * (beat * 0.5)
            add_tone_wrapped(buf, t, beat * 0.34, midi_freq(mn), 0.10, "sine", 0.004, 0.08)
            add_tone_wrapped(buf, t, beat * 0.18, midi_freq(mn + 12), 0.032, "triangle", 0.003, 0.04)

        # Gentle clockwork shaker / tick pulse
        for q in range(8):
            amp = 0.065 if q % 2 == 0 else 0.035
            add_drum_wrapped(buf, t0 + q * (beat * 0.5), "hihat", amp, rng)
        if b % 2 == 1:
            add_drum_wrapped(buf, t0 + 2.5 * beat, "kick", 0.14, rng)

    # Crisp inquiring bell-pulse melody (10 bars, original)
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
            add_tone_wrapped(
                buf,
                t0 + start_b * beat,
                len_b * beat * 0.80,
                midi_freq(mn),
                0.11,
                "square",
                0.008,
                0.06,
                duty=0.25,
            )

    return smooth_lowpass(buf, 0.31)


def synthesize_victory_bgm(
    add_tone_wrapped,
    add_drum_wrapped,
    midi_freq,
    smooth_lowpass,
    sample_rate: int,
) -> list[float]:
    """Warm celebratory Hall-of-Fame loop in Bb major: 120 BPM, 12 bars = 24.0 s exact."""
    bpm = 120.0
    beat = 60.0 / bpm
    bar = beat * 4.0
    bars = 12
    total = int(round(bar * bars * sample_rate))
    buf = [0.0] * total
    rng = random.Random(2803)

    # Radiant Bb-major Hall-of-Fame chord progression (3 x 4 bars)
    prog = [
        # Theme A: proud celebration
        (46, [58, 62, 65, 69]),  # Bbmaj7
        (41, [53, 57, 60, 65]),  # F
        (43, [55, 58, 62, 65]),  # Gm7
        (39, [51, 55, 58, 62]),  # Ebmaj7
        # Theme B: soaring chorus
        (46, [58, 62, 65, 70]),  # Bb
        (48, [60, 63, 67, 70]),  # Cm7
        (39, [51, 55, 58, 62]),  # Ebmaj7
        (41, [53, 57, 60, 63]),  # F7
        # Theme C: golden glow & turnaround
        (43, [55, 58, 62, 67]),  # Gm
        (46, [58, 62, 65, 69]),  # Bbmaj7
        (48, [60, 63, 67, 70]),  # Cm7
        (41, [53, 57, 60, 65]),  # F
    ]

    for b, (root, chord) in enumerate(prog):
        t0 = b * bar
        # Warm sustained triangle pad
        for mn in chord:
            add_tone_wrapped(buf, t0, bar * 0.94, midi_freq(mn), 0.068, "triangle", 0.04, 0.20)

        # Cheerful walking bass
        bass = [(0.0, root, 0.22), (1.0, root + 7, 0.14), (2.0, root + 12, 0.18), (3.0, root + 7, 0.15)]
        for off_b, mn, amp in bass:
            add_tone_wrapped(
                buf, t0 + off_b * beat, beat * 0.72, midi_freq(mn), amp, "triangle", 0.01, 0.06
            )

        # Sparkling celebratory bell arpeggio
        arp = [0, 1, 2, 3, 2, 3, 1, 2]
        for s_idx, ci in enumerate(arp):
            mn = chord[ci] + 12
            add_tone_wrapped(
                buf, t0 + s_idx * (beat * 0.5), beat * 0.55, midi_freq(mn), 0.062, "sine", 0.006, 0.12
            )

        # Light celebratory percussion pulse
        add_drum_wrapped(buf, t0 + 0.0 * beat, "kick", 0.24, rng)
        add_drum_wrapped(buf, t0 + 2.0 * beat, "kick", 0.20, rng)
        add_drum_wrapped(buf, t0 + 1.0 * beat, "snare", 0.13, rng)
        add_drum_wrapped(buf, t0 + 3.0 * beat, "snare", 0.15, rng)
        for h in range(4):
            add_drum_wrapped(buf, t0 + h * beat, "hihat", 0.065, rng)

    # Warm triumphant original melody (12 bars)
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
            add_tone_wrapped(
                buf,
                t0 + start_b * beat,
                len_b * beat * 0.90,
                midi_freq(mn),
                0.135,
                "square",
                0.012,
                0.08,
                duty=0.25,
            )

    return smooth_lowpass(buf, 0.34)
