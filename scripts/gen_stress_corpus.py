#!/usr/bin/env python3
"""Generate a deterministic synthetic stress corpus for lossless-encoder testing.

Every file is produced from code with a fixed seed (no third-party audio), so the
corpus and any results derived from it can be shared freely. The set spans the
easiest case (digital silence) to the hardest (full-scale uncorrelated noise) plus
musical, transient-heavy, stereo-edge-case and 24-bit material.

Usage:
    python scripts/gen_stress_corpus.py --out build/stress_corpus --seconds 30
"""

from __future__ import annotations

import argparse
from pathlib import Path
import wave

import numpy as np

SR = 44100


def _pink(rng: np.random.Generator, n: int) -> np.ndarray:
    white = rng.standard_normal(n)
    spec = np.fft.rfft(white)
    freqs = np.fft.rfftfreq(n, 1.0 / SR)
    freqs[0] = freqs[1]
    spec /= np.sqrt(freqs)
    out = np.fft.irfft(spec, n)
    return out / np.max(np.abs(out))


def _adsr_notes(rng: np.random.Generator, n: int, tempo: float = 108.0) -> np.ndarray:
    """Additive-synth chord progression with vibrato and exponential decay (stereo, shape [n, 2])."""
    t = np.arange(n) / SR
    beat = 60.0 / tempo
    chords = [
        (220.00, 261.63, 329.63, 392.00),  # Am7
        (174.61, 220.00, 261.63, 329.63),  # Fmaj7
        (130.81, 196.00, 261.63, 329.63),  # Cmaj
        (196.00, 246.94, 293.66, 392.00),  # G
    ]
    left = np.zeros(n)
    right = np.zeros(n)
    total_beats = int(n / SR / beat) + 1
    for b in range(total_beats):
        start = int(b * beat * SR)
        end = min(n, start + int(beat * 2.2 * SR))
        if start >= n:
            break
        seg_t = t[start:end] - t[start]
        chord = chords[(b // 4) % len(chords)]
        env = np.exp(-seg_t * 1.8) * np.minimum(1.0, seg_t * 120.0)
        for k, f in enumerate(chord):
            vib = 1.0 + 0.0035 * np.sin(2 * np.pi * (5.0 + 0.4 * k) * seg_t)
            tone = np.zeros_like(seg_t)
            for h in range(1, 9):
                tone += np.sin(2 * np.pi * f * h * vib * seg_t + 0.3 * h) / (h ** 1.3)
            pan = 0.25 + 0.5 * (k / max(1, len(chord) - 1))
            left[start:end] += tone * env * (1.0 - pan)
            right[start:end] += tone * env * pan
    return np.stack([left, right], axis=1)


def _drum_bed(rng: np.random.Generator, n: int, tempo: float = 108.0) -> np.ndarray:
    beat = 60.0 / tempo
    out = np.zeros((n, 2))
    total_beats = int(n / SR / beat) + 1
    for b in range(total_beats * 2):
        start = int(b * beat * 0.5 * SR)
        if start >= n:
            break
        dur = int(0.18 * SR)
        end = min(n, start + dur)
        seg = end - start
        tt = np.arange(seg) / SR
        if b % 4 == 0:  # kick
            f = 110.0 * np.exp(-tt * 28.0) + 42.0
            hit = np.sin(2 * np.pi * np.cumsum(f) / SR) * np.exp(-tt * 14.0)
            out[start:end, :] += hit[:, None] * 0.9
        if b % 4 == 2:  # snare
            noise = rng.standard_normal(seg) * np.exp(-tt * 22.0)
            out[start:end, 0] += noise * 0.5
            out[start:end, 1] += noise * 0.45
        hat_len = min(n - start, int(0.05 * SR))
        if hat_len > 0:
            ht = np.arange(hat_len) / SR
            hat = rng.standard_normal(hat_len) * np.exp(-ht * 90.0)
            out[start:start + hat_len, 0] += hat * 0.12
            out[start:start + hat_len, 1] += hat * 0.16
    return out


def _normalize(x: np.ndarray, peak: float) -> np.ndarray:
    m = np.max(np.abs(x))
    return x * (peak / m) if m > 0 else x


def _to_int(x: np.ndarray, bits: int) -> np.ndarray:
    scale = float(2 ** (bits - 1))
    return np.clip(np.round(x * (scale - 1.0)), -scale, scale - 1.0).astype(np.int64)


def _write_wav(path: Path, data: np.ndarray, bits: int) -> None:
    ints = _to_int(data, bits)
    path.parent.mkdir(parents=True, exist_ok=True)
    with wave.open(str(path), "wb") as wf:
        wf.setnchannels(ints.shape[1])
        wf.setsampwidth(bits // 8)
        wf.setframerate(SR)
        if bits == 16:
            wf.writeframes(ints.astype("<i2").tobytes())
        elif bits == 24:
            raw = ints.astype("<i4").tobytes()
            b = np.frombuffer(raw, dtype=np.uint8).reshape(-1, 4)[:, :3]
            wf.writeframes(b.tobytes())
        else:
            raise ValueError(bits)


def build(out_dir: Path, seconds: float) -> list[Path]:
    rng = np.random.default_rng(7)
    n = int(seconds * SR)
    t = np.arange(n) / SR
    files: list[Path] = []

    def emit(name: str, data: np.ndarray, bits: int = 16) -> None:
        p = out_dir / name
        _write_wav(p, data, bits)
        files.append(p)

    emit("01_digital_silence.wav", np.zeros((n, 2)))

    tone = 0.7 * np.sin(2 * np.pi * 440.0 * t)
    emit("02_pure_sine_440.wav", np.stack([tone, tone], axis=1))

    f0, f1 = 20.0, 20000.0
    k = (f1 / f0) ** (1.0 / seconds)
    phase = 2 * np.pi * f0 * (k ** t - 1.0) / np.log(k)
    sweep = 0.8 * np.sin(phase)
    emit("03_log_sweep_20_20k.wav", np.stack([sweep, sweep[::-1]], axis=1))

    emit("04_white_noise_full_scale.wav", rng.uniform(-1.0, 1.0, size=(n, 2)))

    pink = np.stack([_pink(rng, n), _pink(rng, n)], axis=1) * 0.5
    emit("05_pink_noise.wav", pink)

    music = _adsr_notes(rng, n) + _drum_bed(rng, n)
    music += 0.0015 * rng.standard_normal((n, 2))  # analogue-style noise floor
    music = _normalize(music, 0.85)
    emit("06_synthetic_music.wav", music)

    mono = music[:, 0:1]
    emit("07_dual_mono.wav", np.concatenate([mono, mono], axis=1))

    emit("08_anti_phase.wav", np.concatenate([mono, -mono], axis=1))

    loud = _normalize(music * 6.0, 1.0)
    loud = np.clip(loud * 1.6, -1.0, 1.0)  # brick-wall clipping
    emit("09_hard_clipped_loud.wav", loud)

    clicks = np.zeros((n, 2))
    for i in range(0, n, 7919):
        clicks[i, :] = 0.95 if (i // 7919) % 2 == 0 else -0.95
        end = min(n, i + 2200)
        seg = end - i
        clicks[i:end, 0] += rng.standard_normal(seg) * np.exp(-np.arange(seg) / 260.0) * 0.4
        clicks[i:end, 1] += rng.standard_normal(seg) * np.exp(-np.arange(seg) / 310.0) * 0.4
    emit("10_dense_transients.wav", _normalize(clicks, 0.95))

    hi = _normalize(music, 0.7) + 2.5e-7 * rng.standard_normal((n, 2))  # real 24-bit-level detail
    emit("11_music_24bit.wav", hi, bits=24)

    quiet = _normalize(music, 0.0004)  # about -68 dBFS: information lives in the low bits
    quiet += 3e-7 * rng.standard_normal((n, 2))
    emit("12_quiet_detail_24bit.wav", quiet, bits=24)

    return files


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", type=Path, default=Path("build/stress_corpus"))
    ap.add_argument("--seconds", type=float, default=30.0)
    args = ap.parse_args()
    files = build(args.out, args.seconds)
    for f in files:
        print(f"{f.name:34s} {f.stat().st_size / 1e6:7.2f} MB")
    print(f"Wrote {len(files)} files to {args.out}")


if __name__ == "__main__":
    main()
