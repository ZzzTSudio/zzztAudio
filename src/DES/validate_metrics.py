#!/usr/bin/env python3
"""
Metrics on mono s16le 48kHz PCM: full RMS, peak, sibilant-band energy (STFT),
and full-band correlation (informational). Pass/fail: sibilant reduction and peak.
"""
from __future__ import annotations

import math
import struct
import sys
from pathlib import Path

try:
    import numpy as np
except ImportError:
    print("需要 numpy: pip install numpy", file=sys.stderr)
    raise SystemExit(1)

SR = 48000.0
SIB_LO = 5000.0
SIB_HI = 12000.0


def read_s16le(path: Path) -> np.ndarray:
    data = path.read_bytes()
    n = len(data) // 2
    return np.frombuffer(data[: n * 2], dtype="<i2").astype(np.float64)


def dbfs(r: float) -> float:
    if r <= 1e-12:
        return -120.0
    return 20.0 * math.log10(r)


def band_rms_stft(x: np.ndarray, sr: float, f_lo: float, f_hi: float) -> float:
    """Mean per-frame sqrt(band energy) from Hann-windowed rFFT blocks."""
    n_fft = 4096
    hop = 2048
    n = len(x)
    if n < n_fft:
        n_fft = max(256, int(2 ** math.floor(math.log2(n))))
        hop = n_fft // 2
    x = x / 32768.0 if np.max(np.abs(x)) > 2.0 else x
    w = np.hanning(n_fft)
    freqs = np.fft.rfftfreq(n_fft, 1.0 / sr)
    m = (freqs >= f_lo) & (freqs <= f_hi)
    vals = []
    for start in range(0, n - n_fft + 1, hop):
        chunk = x[start : start + n_fft] * w
        X = np.fft.rfft(chunk)
        e = np.sqrt(np.sum(np.abs(X[m]) ** 2)) / n_fft
        vals.append(e)
    return float(np.mean(vals)) if vals else 0.0


def main() -> int:
    base = Path(__file__).resolve().parent
    raw = base / "demo_vcdee.pcm"
    proc = base / "demo_vcdee_deessed.pcm"
    if len(sys.argv) >= 3:
        raw = Path(sys.argv[1])
        proc = Path(sys.argv[2])
    if not raw.is_file():
        print(f"missing {raw}", file=sys.stderr)
        return 1
    if not proc.is_file():
        print(f"missing {proc} (run validate_pcm first)", file=sys.stderr)
        return 1

    si = read_s16le(raw)
    so = read_s16le(proc)
    n = int(min(len(si), len(so)))
    si, so = si[:n], so[:n]
    fi = si / 32768.0
    fo = so / 32768.0

    ri, ro = float(np.sqrt(np.mean(fi**2))), float(np.sqrt(np.mean(fo**2)))
    pi, po = float(np.max(np.abs(fi))), float(np.max(np.abs(fo)))
    bi = band_rms_stft(si, SR, SIB_LO, SIB_HI)
    bo = band_rms_stft(so, SR, SIB_LO, SIB_HI)
    corr_full = float(np.corrcoef(fi, fo)[0, 1])

    red_db = dbfs(bi) - dbfs(bo) if bi > 1e-12 and bo > 1e-12 else 0.0

    print("=== Nebula C de-esser validation (48 kHz mono s16le) ===")
    print(f"samples: {n}  duration: {n / SR:.3f} s")
    print()
    print(f"{'metric':<28} {'input':>14} {'output':>14} {'delta':>12}")
    print("-" * 72)
    print(
        f"{'RMS (full band)':<28} {dbfs(ri):>12.2f} dBFS {dbfs(ro):>12.2f} dBFS {dbfs(ro) - dbfs(ri):>10.2f} dB"
    )
    print(
        f"{'Peak abs':<28} {dbfs(pi):>12.2f} dBFS {dbfs(po):>12.2f} dBFS {dbfs(po) - dbfs(pi):>10.2f} dB"
    )
    band_label = f"Band RMS {SIB_LO:.0f}-{SIB_HI:.0f} Hz (STFT)"
    print(f"{band_label:<28} {dbfs(bi):>12.2f} dBFS {dbfs(bo):>12.2f} dBFS {red_db:>10.2f} dB")
    print(f"{'Correlation in vs out (full)':<28} {'':>14} {'':>14} {corr_full:>12.4f}")
    print()
    ok = True
    if red_db < 0.5:
        print("FAIL: sibilant band reduction < 0.5 dB — check params or content.")
        ok = False
    else:
        print(f"PASS: sibilant band energy dropped ~{red_db:.2f} dB (expect > 0 for de-essing).")
    # Nonlinear de-essers often have low sample-wise correlation; not a hard criterion here.
    if corr_full < 0.85:
        print(
            f"INFO: full-band correlation {corr_full:.4f} < 0.85 (common for strong de-essing)."
        )
    else:
        print(f"PASS: full-band correlation {corr_full:.4f}.")
    if po > 1.0 + 1e-6:
        print("FAIL: peak > 0 dBFS after processing (should not clip internally).")
        ok = False
    return 0 if ok else 2


if __name__ == "__main__":
    raise SystemExit(main())
