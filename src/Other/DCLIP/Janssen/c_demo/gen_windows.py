#!/usr/bin/env python3
"""
Generate LTFAT-equivalent analysis / synthesis windows (length w) for Janssen OLA.
Matches: gabwin('hann',a,M,L)->firwin L2, normalize peak, gabdual*M, fftshift.
"""
from __future__ import annotations

import argparse
import struct

import numpy as np


def firwin_hann_l2(M: int) -> np.ndarray:
    """LTFAT firwin('hann', M, '2'): L2 norm = 1, even length HPE grid."""
    if M % 2 != 0:
        raise ValueError("M must be even")
    # x = [0:1/M:.5-1/M, -0.5:1/M:-1/M]'  (column)
    x = np.r_[np.arange(0, 0.5, 1.0 / M), np.arange(-0.5, 0, 1.0 / M)]
    g = (0.5 + 0.5 * np.cos(2 * np.pi * x)) * (np.abs(x) < 0.5)
    g = g / np.linalg.norm(g)
    return g.astype(np.float64)


def dgtlength(Ls: int, a: int, M: int) -> int:
    return int(np.ceil(Ls / np.lcm(a, M)) * np.lcm(a, M))


def gabframediag_fir(g: np.ndarray, a: int, M: int, L: int) -> np.ndarray:
    """Diagonal of Gabor frame operator; g length M, L multiple of lcm(a,M)."""
    assert len(g) == M and L == len(g)
    glong2 = np.abs(g) ** 2
    N = L // a
    # MATLAB reshape(glong2,a,N) is column-major: block k is glong2[k*a:(k+1)*a]
    S = glong2.reshape((a, N), order="F").sum(axis=1)
    d = np.tile(S, N) * M
    return d.astype(np.float64)


def long2fir_hp(d: np.ndarray, Lfir: int) -> np.ndarray:
    """LTFAT long2fir(d, L, 'hp') when len(d)==Lfir: identity."""
    if len(d) == Lfir:
        return d.copy()
    raise NotImplementedError("only full-length case needed for Janssen")


def gabdual_then_scale(g: np.ndarray, a: int, M: int, scale_w: int) -> np.ndarray:
    """gabdual(g,a,M) * scale_w for FIR length M (janssen uses * param.w)."""
    L = dgtlength(len(g), a, M)
    assert L == len(g)
    d = gabframediag_fir(g, a, M, L)
    d_cut = long2fir_hp(d, len(g))
    gd = (g / d_cut) * scale_w
    return gd.astype(np.float64)


def janssen_windows(*, w: int, a: int) -> tuple[np.ndarray, np.ndarray]:
    M = w
    g = firwin_hann_l2(M)
    gana = g / np.max(np.abs(g))
    gsyn = gabdual_then_scale(gana, a, M, scale_w=M)
    gana = np.fft.fftshift(gana)
    gsyn = np.fft.fftshift(gsyn)
    return gana, gsyn


def main() -> None:
    p = argparse.ArgumentParser()
    p.add_argument("--w", type=int, default=8192)
    p.add_argument("--a", type=int, default=None, help="hop; default w//4")
    p.add_argument("-o", default="janssen_windows.bin")
    args = p.parse_args()
    w = args.w
    a = args.a if args.a is not None else w // 4
    gana, gsyn = janssen_windows(w=w, a=a)
    with open(args.o, "wb") as f:
        f.write(struct.pack("<ii", w, a))
        f.write(gana.astype("<f8").tobytes())
        f.write(gsyn.astype("<f8").tobytes())
    print(f"wrote {args.o} (w={w}, a={a})")


if __name__ == "__main__":
    main()
