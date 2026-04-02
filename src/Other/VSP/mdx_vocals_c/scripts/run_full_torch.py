#!/usr/bin/env python3
"""Full-file vocals separation: s16le mono 16kHz in -> s16le mono 16kHz vocals out (reference)."""
import os
import struct
import sys

import numpy as np
import onnxruntime as ort
import torch

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ONNX_PATH = os.path.join(ROOT, "models", "vocals.onnx")

SR_IN = 16000
SR_MD = 44100
N_FFT = 6144
HOP = 1024
DIM_T = 256
DIM_F = 3072
CHUNK = HOP * (DIM_T - 1)
TRIM = N_FFT // 2
N_BINS = N_FFT // 2 + 1
GEN = CHUNK - 2 * TRIM


def hann_periodic(n: int, device, dtype):
    return torch.hann_window(n, periodic=True, device=device, dtype=dtype)


def resample_linear(x: np.ndarray, sr_src: int, sr_dst: int) -> np.ndarray:
    """x: 1D float32, linear interpolation."""
    if sr_src == sr_dst:
        return x.astype(np.float32)
    ratio = sr_dst / sr_src
    n_out = int(np.ceil(len(x) * ratio))
    t_src = np.linspace(0, len(x) - 1, num=n_out, dtype=np.float64)
    i0 = np.floor(t_src).astype(np.int64)
    i1 = np.minimum(i0 + 1, len(x) - 1)
    f = (t_src - i0).astype(np.float32)
    return ((1.0 - f) * x[i0] + f * x[i1]).astype(np.float32)


def stft_like_mdx(x_stereo: torch.Tensor, window: torch.Tensor) -> torch.Tensor:
    x = x_stereo.reshape(-1, CHUNK)
    zc = torch.stft(
        x,
        n_fft=N_FFT,
        hop_length=HOP,
        window=window,
        center=True,
        return_complex=True,
    )
    z = torch.view_as_real(zc).permute(0, 3, 1, 2)
    z = z.reshape(-1, 2, 2, N_BINS, DIM_T).reshape(-1, 4, N_BINS, DIM_T)
    return z[:, :, :DIM_F, :]


def istft_like_mdx(spec: torch.Tensor, window: torch.Tensor) -> torch.Tensor:
    pad = torch.zeros((1, 4, N_BINS - DIM_F, DIM_T), device=spec.device, dtype=spec.dtype)
    spec = torch.cat([spec, pad], dim=-2)
    spec = spec.reshape(-1, 2, 2, N_BINS, DIM_T).reshape(-1, 2, N_BINS, DIM_T)
    spec = spec.permute(0, 2, 3, 1)
    zc = torch.complex(spec[..., 0], spec[..., 1])
    return torch.istft(
        zc,
        n_fft=N_FFT,
        hop_length=HOP,
        window=window,
        center=True,
    ).reshape(1, 2, CHUNK)


def separate_md_stereo(mix_stereo: np.ndarray, sess, window, device, dtype) -> np.ndarray:
    """mix_stereo: (2, N) float32 at 44100 -> vocals (2, N) float32"""
    n_sample = mix_stereo.shape[1]
    pad = GEN - (n_sample % GEN) if n_sample % GEN else 0
    mix_p = np.concatenate(
        (
            np.zeros((2, TRIM), dtype=np.float32),
            mix_stereo,
            np.zeros((2, pad), dtype=np.float32),
            np.zeros((2, TRIM), dtype=np.float32),
        ),
        axis=1,
    )
    outs = []
    i = 0
    limit = n_sample + pad
    while i < limit:
        waves = torch.from_numpy(mix_p[:, i : i + CHUNK]).unsqueeze(0).to(device=device, dtype=dtype)
        spec = stft_like_mdx(waves, window)
        ort_out = sess.run(None, {"input": spec.cpu().numpy()})[0]
        tar = istft_like_mdx(torch.from_numpy(ort_out).to(device=device, dtype=dtype), window)
        seg = tar[:, :, TRIM:-TRIM].cpu().numpy().reshape(2, -1)
        outs.append(seg)
        i += GEN
    y = np.concatenate(outs, axis=1)[:, :n_sample]
    return y


def main():
    if len(sys.argv) < 3:
        print("usage: run_full_torch.py input.pcm output.pcm", file=sys.stderr)
        sys.exit(1)
    inp = np.fromfile(sys.argv[1], dtype=np.int16).astype(np.float32) / 32768.0
    mono = inp
    up = resample_linear(mono, SR_IN, SR_MD)
    mix = np.stack([up, up], axis=0)
    device = torch.device("cpu")
    dtype = torch.float32
    window = hann_periodic(N_FFT, device, dtype)
    sess = ort.InferenceSession(ONNX_PATH, providers=["CPUExecutionProvider"])
    voc = separate_md_stereo(mix, sess, window, device, dtype)
    voc_mono = 0.5 * (voc[0] + voc[1])
    down = resample_linear(voc_mono, SR_MD, SR_IN)
    n = min(len(down), len(mono))
    down = down[:n]
    out_i16 = np.clip(down * 32768.0, -32768, 32767).astype(np.int16)
    out_i16.tofile(sys.argv[2])
    print("wrote", sys.argv[2], "samples", len(out_i16))


if __name__ == "__main__":
    main()
