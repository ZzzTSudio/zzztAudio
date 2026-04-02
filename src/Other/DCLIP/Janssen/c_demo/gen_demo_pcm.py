#!/usr/bin/env python3
"""Create demo_clip.pcm (s16le mono) + demo_clip.meta (ASCII theta for mask)."""
from __future__ import annotations

import argparse
import struct

import numpy as np


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("-o", default="demo_clip.pcm", help="output raw s16le mono")
    ap.add_argument("--meta", default="demo_clip.meta")
    ap.add_argument("--sr", type=int, default=16000, help="written into .meta only; PCM is raw")
    ap.add_argument("--sec", type=float, default=0.8, help="shorter default keeps demo CPU time reasonable")
    ap.add_argument("--theta", type=float, default=0.22, help="clip threshold in normalized float [-1,1]")
    args = ap.parse_args()
    n = int(args.sr * args.sec)
    t = np.arange(n, dtype=np.float64) / args.sr
    # Mild clipping: most samples stay inside threshold; peaks occasionally hit rail
    x = 0.14 * np.sin(2 * np.pi * 440 * t)
    x += 0.09 * np.sin(2 * np.pi * 1777 * t + 0.7)
    x += 0.06 * np.sin(2 * np.pi * 260 * t + 1.2)
    x *= 1.0 + 0.55 * np.sin(2 * np.pi * 0.7 * t) ** 2
    th = args.theta
    xc = np.clip(x, -th, th)
    s = np.round(xc * 32767.0).astype(np.int16)
    s.tofile(args.o)
    with open(args.meta, "w") as f:
        f.write(f"sample_rate {args.sr}\n")
        f.write(f"theta {th:.17g}\n")
        f.write(f"channels 1\n")
        f.write(f"format s16le\n")
    print(f"wrote {args.o} and {args.meta} (n={n}, theta={th})")


if __name__ == "__main__":
    main()
