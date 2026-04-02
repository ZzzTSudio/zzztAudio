#!/usr/bin/env python3
"""
Generate a simulated packet-loss PCM and a matching loss.txt.

Usage:
    python tools/simulate_plc_loss.py input.pcm 0.1
    python tools/simulate_plc_loss.py input.pcm 10

The loss rate can be given as a ratio in [0, 1] or as a percentage in [0, 100].
Output files are written next to the input file:
    <stem>_loss.pcm
    <stem>_loss.txt

Each loss flag corresponds to one 10 ms frame in the output PCM.
Lost frames are zero-filled so the audio duration stays aligned with loss.txt.
"""

from __future__ import annotations

import argparse
import hashlib
import random
from pathlib import Path


FRAME_MS = 10
DEFAULT_SAMPLE_RATE = 16000
DEFAULT_CHANNELS = 1
DEFAULT_SAMPLE_WIDTH = 2


def parse_loss_rate(value: str) -> float:
    rate = float(value)
    if rate < 0:
        raise argparse.ArgumentTypeError("loss rate must be non-negative")
    if rate <= 1.0:
        return rate
    if rate <= 100.0:
        return rate / 100.0
    raise argparse.ArgumentTypeError("loss rate must be <= 100 or <= 1.0 as a ratio")


def deterministic_seed(pcm_path: Path, loss_rate: float, sample_rate: int, channels: int, sample_width: int) -> int:
    payload = f"{pcm_path.resolve()}::{loss_rate:.12f}::{sample_rate}::{channels}::{sample_width}".encode("utf-8")
    digest = hashlib.sha256(payload).digest()
    return int.from_bytes(digest[:8], "little", signed=False)


def build_output_paths(input_path: Path) -> tuple[Path, Path]:
    stem = input_path.with_suffix("")
    return stem.with_name(f"{stem.name}_loss.pcm"), stem.with_name(f"{stem.name}_loss.txt")


def simulate_loss(
    input_pcm: Path,
    loss_rate: float,
    sample_rate: int = DEFAULT_SAMPLE_RATE,
    channels: int = DEFAULT_CHANNELS,
    sample_width: int = DEFAULT_SAMPLE_WIDTH,
    seed: int | None = None,
) -> tuple[Path, Path]:
    output_pcm, output_loss = build_output_paths(input_pcm)

    if sample_rate <= 0 or channels <= 0 or sample_width <= 0:
        raise ValueError("sample_rate, channels, and sample_width must be positive")

    raw = input_pcm.read_bytes()
    frame_samples = max(1, (sample_rate * FRAME_MS) // 1000)
    frame_bytes = frame_samples * channels * sample_width
    if frame_bytes <= 0:
        raise ValueError("invalid PCM frame size")

    total_frames_10ms = (len(raw) + frame_bytes - 1) // frame_bytes
    rng = random.Random(
        deterministic_seed(input_pcm, loss_rate, sample_rate, channels, sample_width) if seed is None else seed
    )

    loss_flags: list[str] = []
    output_chunks: list[bytes] = []

    for frame_index in range(total_frames_10ms):
        start = frame_index * frame_bytes
        end = start + frame_bytes
        chunk = raw[start:end]
        if len(chunk) < frame_bytes:
            chunk = chunk + b"\x00" * (frame_bytes - len(chunk))

        lost = rng.random() < loss_rate
        loss_flags.append("1" if lost else "0")
        output_chunks.append(b"\x00" * frame_bytes if lost else chunk)

    output_pcm.write_bytes(b"".join(output_chunks))

    output_loss.write_text(" ".join(loss_flags) + "\n", encoding="utf-8")

    return output_pcm, output_loss


def main() -> int:
    parser = argparse.ArgumentParser(description="Simulate packet loss for a PCM file.")
    parser.add_argument("pcm_file", type=Path, help="Input PCM file")
    parser.add_argument("loss_rate", type=parse_loss_rate, help="Loss rate in [0,1] or [0,100]")
    parser.add_argument("--sample-rate", type=int, default=DEFAULT_SAMPLE_RATE, help="PCM sample rate, default 16000")
    parser.add_argument("--channels", type=int, default=DEFAULT_CHANNELS, help="PCM channel count, default 1")
    parser.add_argument("--sample-width", type=int, default=DEFAULT_SAMPLE_WIDTH, help="PCM sample width in bytes, default 2")
    parser.add_argument("--seed", type=int, default=None, help="Optional random seed")
    args = parser.parse_args()

    if not args.pcm_file.exists():
        raise SystemExit(f"input file not found: {args.pcm_file}")

    output_pcm, output_loss = simulate_loss(
        args.pcm_file,
        args.loss_rate,
        args.sample_rate,
        args.channels,
        args.sample_width,
        args.seed,
    )
    print(output_pcm)
    print(output_loss)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
