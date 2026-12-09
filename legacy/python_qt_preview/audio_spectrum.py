"""Sample-rate-aware, per-channel peak spectrum in dBFS (20 Hz to 20 kHz).

Uses the native C++23 lib7zlaf FFT spectrum analyzer when 7zlaf_core is built
(eliminating any runtime requirement on NumPy), with a pure-NumPy fallback.
"""

from array import array
from functools import lru_cache

try:
    import numpy as np
except ImportError:  # pragma: no cover - native C++23 path runs without NumPy
    np = None

try:
    from native_core import find_native_core_library, native_spectrum_db_list
    _HAS_NATIVE_SPECTRUM = find_native_core_library() is not None
except Exception:
    _HAS_NATIVE_SPECTRUM = False


def _wrap_db(values: list[float]):
    return np.array(values, dtype=np.float64) if np is not None else values


if np is not None:
    @lru_cache(maxsize=8)
    def _analysis_window(frames, sample_rate):
        window = np.hanning(frames)
        frequencies = np.fft.rfftfreq(frames, 1.0 / sample_rate)
        edges = np.geomspace(20, min(20000, sample_rate / 2), 16)
        bins = np.searchsorted(frequencies, edges)
        return window, bins


def _samples_to_interleaved_f32(samples) -> tuple[bytes, int, int] | None:
    if samples is None:
        return None
    if np is not None:
        arr = np.asarray(samples, dtype=np.float32)
        if arr.ndim == 1:
            frames, channels = int(arr.shape[0]), 1
        elif arr.ndim == 2:
            frames, channels = int(arr.shape[0]), int(arr.shape[1])
        else:
            return None
        if frames < 32 or channels <= 0:
            return None
        return np.ascontiguousarray(arr, dtype="<f4").tobytes(), frames, channels

    seq = list(samples)
    frames = len(seq)
    if frames < 32:
        return None
    first = seq[0]
    if isinstance(first, (list, tuple)):
        channels = len(first)
        flat = array("f", (float(v) for row in seq for v in row))
    else:
        channels = 1
        flat = array("f", (float(v) for v in seq))
    if channels <= 0:
        return None
    return flat.tobytes(), frames, channels


def spectrum_db(samples, sample_rate):
    if samples is None or sample_rate < 40:
        return _wrap_db([-72.0] * 15)

    if _HAS_NATIVE_SPECTRUM:
        coerced = _samples_to_interleaved_f32(samples)
        if coerced is None:
            return _wrap_db([-72.0] * 15)
        raw_f32, frames, channels = coerced
        return _wrap_db(native_spectrum_db_list(raw_f32, frames, channels, int(sample_rate), -72.0))

    if np is None or len(samples) < 32:
        return _wrap_db([-72.0] * 15)
    arr = np.asarray(samples)
    if arr.ndim == 1:
        arr = arr[:, None]
    if len(arr) < 32:
        return _wrap_db([-72.0] * 15)
    window, bins = _analysis_window(len(arr), sample_rate)
    arr = arr - arr.mean(axis=0)
    amplitude = np.abs(np.fft.rfft(arr * window[:, None], axis=0)) * (2.0 / window.sum())
    # Peak across channels avoids cancelling anti-phase stereo, unlike a mono sum.
    peak = amplitude.max(axis=1)
    bands = np.array([peak[start:end].max() if end > start else 0.0 for start, end in zip(bins, bins[1:])])
    return np.clip(20 * np.log10(np.maximum(bands, 10 ** (-72 / 20))), -72, 0)


def spectrum_levels(samples, sample_rate):
    db = spectrum_db(samples, sample_rate)
    if np is not None:
        return ((np.asarray(db) + 72.0) * (100.0 / 72.0)).tolist()
    return [(x + 72.0) * (100.0 / 72.0) for x in db]
