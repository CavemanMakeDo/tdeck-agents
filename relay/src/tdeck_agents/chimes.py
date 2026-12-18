"""Per-agent chimes as small WAV files: rising before an agent speaks, falling after."""
from __future__ import annotations

import io
import math
import wave

RATE = 16000
# A few pleasant three-note chords (Hz), one per agent slot, used when the config sets none.
DEFAULT_NOTES = [
    [523.25, 659.25, 783.99],   # C major
    [440.00, 554.37, 659.25],   # A major
    [587.33, 739.99, 880.00],   # D major
    [392.00, 493.88, 587.33],   # G major
    [349.23, 440.00, 523.25],   # F major
    [659.25, 830.61, 987.77],   # E major
]


def tone_wav(notes, note_s=0.11, gap_s=0.02, volume=0.32) -> bytes:
    """Notes played in order, each with a soft attack and decay, as 16 kHz mono WAV."""
    frames = bytearray()
    for f in notes:
        n = int(RATE * note_s)
        for i in range(n):
            t = i / RATE
            env = min(1.0, i / (RATE * 0.008)) * math.exp(-4.0 * i / n)
            v = math.sin(2 * math.pi * f * t) + 0.25 * math.sin(4 * math.pi * f * t)
            s = int(max(-1.0, min(1.0, volume * env * v / 1.25)) * 32767)
            frames += s.to_bytes(2, "little", signed=True)
        frames += b"\x00\x00" * int(RATE * gap_s)
    buf = io.BytesIO()
    with wave.open(buf, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(bytes(frames))
    return buf.getvalue()


def chimes_for(index: int, notes=None) -> dict:
    notes = list(notes or DEFAULT_NOTES[index % len(DEFAULT_NOTES)])
    return {"in": tone_wav(notes), "out": tone_wav(list(reversed(notes)))}
