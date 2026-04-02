#!/usr/bin/env python3
"""Verify STFT/ISTFT + Kim_Vocal ONNX (dim_f=3072) matches MDX-Net layout."""
import os
import sys

import numpy as np
import onnxruntime as ort
import torch

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ONNX_PATH = os.path.join(ROOT, "models", "vocals.onnx")

N_FFT = 6144
HOP = 1024
DIM_T = 256
DIM_F = 3072
CHUNK = HOP * (DIM_T - 1)
TRIM = N_FFT // 2
N_BINS = N_FFT // 2 + 1


def hann_periodic(n: int, device, dtype):
    return torch.hann_window(n, periodic=True, device=device, dtype=dtype)


def stft_like_mdx(x_stereo: torch.Tensor, window: torch.Tensor) -> torch.Tensor:
    """x_stereo: [1, 2, CHUNK] -> [1, 4, DIM_F, DIM_T]"""
    x = x_stereo.reshape(-1, CHUNK)
    zc = torch.stft(
        x,
        n_fft=N_FFT,
        hop_length=HOP,
        window=window,
        center=True,
        return_complex=True,
    )
    z = torch.view_as_real(zc)
    z = z.permute(0, 3, 1, 2)
    z = z.reshape(-1, 2, 2, N_BINS, DIM_T).reshape(-1, 4, N_BINS, DIM_T)
    return z[:, :, :DIM_F, :]


def istft_like_mdx(spec: torch.Tensor, window: torch.Tensor) -> torch.Tensor:
    """spec: [1, 4, DIM_F, DIM_T] -> [1, 2, CHUNK]"""
    pad = torch.zeros(
        (1, 4, N_BINS - DIM_F, DIM_T), device=spec.device, dtype=spec.dtype
    )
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


def main():
    device = torch.device("cpu")
    dtype = torch.float32
    window = hann_periodic(N_FFT, device, dtype)
    rng = torch.Generator(device=device)
    rng.manual_seed(0)
    x = torch.randn(1, 2, CHUNK, device=device, dtype=dtype) * 0.01
    spec = stft_like_mdx(x, window)
    assert tuple(spec.shape) == (1, 4, DIM_F, DIM_T), spec.shape

    sess = ort.InferenceSession(ONNX_PATH, providers=["CPUExecutionProvider"])
    out = sess.run(None, {"input": spec.numpy()})[0]
    y = istft_like_mdx(torch.from_numpy(out), window)
    print("ok shapes: spec", spec.shape, "out", out.shape, "wav", y.shape)
    err = torch.nn.functional.mse_loss(y, x)
    print("mse random init (expect high if onnx untrained path):", float(err))


if __name__ == "__main__":
    main()
