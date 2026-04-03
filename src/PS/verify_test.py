#!/usr/bin/env python3
"""Sanity-check pitchshift_demo output (16 kHz mono s16le)."""
import array
import struct
import sys


def load_s16(path: str) -> array.array:
    with open(path, "rb") as f:
        data = f.read()
    n = len(data) // 2
    return array.array("h", struct.unpack(f"<{n}h", data[: n * 2]))


def rms(a: array.array) -> float:
    if not a:
        return 0.0
    s = sum(float(x) * float(x) for x in a)
    return (s / len(a)) ** 0.5


def main() -> int:
    if len(sys.argv) != 3:
        print("usage: verify_test.py input.pcm output.pcm", file=sys.stderr)
        return 2
    inp = load_s16(sys.argv[1])
    out = load_s16(sys.argv[2])
    ri, ro = rms(inp), rms(out)
    if ri < 10.0:
        print("input too quiet or empty", file=sys.stderr)
        return 1
    if ro < 10.0:
        print("output too quiet or empty", file=sys.stderr)
        return 1
    ratio = ro / ri
    if ratio < 0.05 or ratio > 20.0:
        print(f"RMS ratio out of range: {ratio}", file=sys.stderr)
        return 1
    # Same nominal duration class as SoundTouch pitch-only path
    lo = int(len(inp) * 0.85)
    hi = int(len(inp) * 1.15)
    if not (lo <= len(out) <= hi):
        print(f"length {len(out)} not in [{lo}, {hi}] for in={len(inp)}", file=sys.stderr)
        return 1
    print("verify_test: ok (rms in=%.1f out=%.1f len in=%d out=%d)" % (ri, ro, len(inp), len(out)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
