#!/usr/bin/env python3
"""Reference Janssen declipping (batch) matching Methods/Janssen/janssen_2.m + inpaintFrame_janssenInterpolation_2.m."""
from __future__ import annotations

import argparse

import numpy as np
from scipy.linalg import cholesky, hankel, solve_triangular

from gen_windows import janssen_windows

# 与 janssen_declip.c 中 #define 对齐（16 kHz 场景默认；算法不读 Fs）
CFG_SAMPLE_RATE_HZ = 16000
CFG_CLIP_THETA = 0.22
CFG_LPC_ORDER = 512
CFG_N_ITER = 3


def lpc_levinson(x: np.ndarray, p: int) -> np.ndarray:
    """MATLAB lpc(x,p): biased autocorrelation + Levinson-Durbin, a[0]=1."""
    x = np.asarray(x, dtype=np.float64).ravel()
    n = len(x)
    r = np.zeros(p + 1)
    for k in range(p + 1):
        r[k] = float(np.dot(x[0 : n - k], x[k:n])) / n
    a = np.zeros(p + 1)
    a[0] = 1.0
    e = r[0]
    for m in range(1, p + 1):
        acc = r[m] + np.dot(a[1:m], r[m - 1 : 0 : -1])
        kappa = -acc / e
        a_prev = a.copy()
        for i in range(1, m):
            a[i] = a_prev[i] + kappa * a_prev[m - i]
        a[m] = kappa
        e *= 1.0 - kappa * kappa
    return a


def inpaint_frame_janssen(s: np.ndarray, imiss: np.ndarray, p: int, n_it: int) -> np.ndarray:
    """
    s: length N float, observed (missing can be anything; will be overwritten)
    imiss: bool length N, True = missing/clipped to inpaint
    """
    s = np.array(s, dtype=np.float64, copy=True)
    N = len(s)
    im = np.where(imiss)[0]
    iobs = np.where(~imiss)[0]
    mm = len(im)
    s[im] = 0.0
    for _k in range(n_it):
        a_est = lpc_levinson(s, p)
        col = a_est.reshape(-1, 1)
        rlast = np.concatenate([[a_est[-1]], np.zeros(p)])
        H = hankel(col.ravel(), rlast)
        bvec = (a_est.reshape(1, -1) @ H).ravel()
        j_idx = np.arange(N)
        iaa = np.abs(im[:, None] - j_idx[None, :])
        iaa1 = iaa <= p
        aa = np.zeros((mm, N))
        aa[iaa1] = bvec[iaa[iaa1]]
        a_m = aa[:, im]
        a_o = aa[:, iobs]
        rhs = a_o @ s[iobs]
        try:
            r_ch = cholesky(a_m, lower=False)
            u = solve_triangular(r_ch.T, rhs, lower=True)
            x_est = -solve_triangular(r_ch, u, lower=False)
        except np.linalg.LinAlgError:
            x_est = -np.linalg.solve(a_m, rhs)
        s[im] = x_est
    return s


def janssen_2_batch(
    data_gapped: np.ndarray,
    mask_reliable: np.ndarray,
    *,
    w: int,
    a: int,
    p: int,
    n_it: int,
) -> np.ndarray:
    """mask_reliable True = known good sample (not clipped)."""
    ls = len(data_gapped)
    L = int(np.ceil(ls / a) * a + (int(np.ceil(w / a)) - 1) * a)
    N = L // a
    pad = L - ls
    x = np.concatenate([data_gapped.astype(np.float64), np.zeros(pad)])
    m = np.concatenate([mask_reliable.astype(bool), np.ones(pad, dtype=bool)])

    gana, gsyn = janssen_windows(w=w, a=a)

    out = np.zeros(L)
    for n in range(N):
        idx = (np.arange(w) + n * a) % L
        data_block = x[idx] * gana
        seg_miss = ~m[idx]
        if np.any(seg_miss):
            rec = inpaint_frame_janssen(data_block, seg_miss, p, n_it)
        else:
            rec = data_block
        out[idx] += rec * gsyn
    return out[:ls]


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--pcm", required=True, help="int16 LE mono PCM")
    ap.add_argument(
        "--theta",
        type=float,
        default=None,
        help=f"clip level |x|/32768 (default {CFG_CLIP_THETA}, same as C #define)",
    )
    ap.add_argument("-o", default="out_ref.pcm")
    args = ap.parse_args()
    raw = np.fromfile(args.pcm, dtype="<i2").astype(np.float64)
    raw /= 32768.0
    theta = CFG_CLIP_THETA if args.theta is None else args.theta
    mask = np.abs(raw) < theta - 1e-9
    y = janssen_2_batch(raw, mask, w=8192, a=2048, p=CFG_LPC_ORDER, n_it=CFG_N_ITER)
    y = np.clip(y, -1.0, 1.0)
    out_i16 = np.round(y * 32767.0).astype(np.int16)
    out_i16.tofile(args.o)
    print(f"wrote {args.o} theta={theta:.6f} (nominal Fs={CFG_SAMPLE_RATE_HZ} Hz)")


if __name__ == "__main__":
    main()
