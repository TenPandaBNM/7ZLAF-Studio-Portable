"""Sample-rate-aware, per-channel peak spectrum in dBFS (20 Hz to 20 kHz)."""

from functools import lru_cache

import numpy as np


@lru_cache(maxsize=8)
def _analysis_window(frames, sample_rate):
    window = np.hanning(frames)
    frequencies = np.fft.rfftfreq(frames, 1.0 / sample_rate)
    edges = np.geomspace(20, min(20000, sample_rate / 2), 16)
    bins = np.searchsorted(frequencies, edges)
    return window, bins


def spectrum_db(samples, sample_rate):
    if samples is None or sample_rate < 40 or len(samples) < 32:
        return np.full(15, -72.0)
    samples = np.asarray(samples)
    if samples.ndim == 1:
        samples = samples[:, None]
    window, bins = _analysis_window(len(samples), sample_rate)
    samples = samples - samples.mean(axis=0)
    amplitude = np.abs(np.fft.rfft(samples * window[:, None], axis=0)) * (2.0 / window.sum())
    # Peak across channels avoids cancelling anti-phase stereo, unlike a mono sum.
    peak = amplitude.max(axis=1)
    bands = np.array([peak[start:end].max() if end > start else 0.0 for start, end in zip(bins, bins[1:])])
    return np.clip(20 * np.log10(np.maximum(bands, 10 ** (-72 / 20))), -72, 0)


def spectrum_levels(samples, sample_rate):
    return ((spectrum_db(samples, sample_rate) + 72) * (100 / 72)).tolist()
