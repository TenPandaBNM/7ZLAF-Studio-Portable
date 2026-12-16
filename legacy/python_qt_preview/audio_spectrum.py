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
    arr = np.asarray(samples, dtype=np.float64)
    if arr.ndim == 1:
        arr = arr[:, None]
    if len(arr) < 32:
        return _wrap_db([-72.0] * 15)
    arr = np.where(np.isfinite(arr), arr, 0.0)
    n_frames = len(arr)
    window = np.hanning(n_frames)
    edges = np.geomspace(20.0, min(20000.0, sample_rate / 2.0), 16)
    arr = arr - arr.mean(axis=0)
    amplitude = np.abs(np.fft.rfft(arr * window[:, None], axis=0)) * (2.0 / window.sum())
    # Peak across channels avoids cancelling anti-phase stereo, unlike a mono sum.
    magnitudes = amplitude.max(axis=1)
    magnitudes[0] = 0.0
    n_bins = n_frames // 2 + 1
    floor_db = -72.0
    min_power = 10.0 ** (floor_db / 10.0)
    out = np.full(15, floor_db, dtype=np.float64)
    for b in range(15):
        k_lo = max(1.0, float(edges[b]) * n_frames / float(sample_rate))
        k_hi = min(n_frames / 2.0, float(edges[b + 1]) * n_frames / float(sample_rate))
        if k_hi <= k_lo:
            continue
        span = k_hi - k_lo
        if span < 1.0:
            k_c = 0.5 * (k_lo + k_hi)
            k0 = int(max(1.0, np.floor(k_c)))
            k1 = min(k0 + 1, n_bins - 1)
            frac = k_c - k0
            p0 = float(magnitudes[k0] ** 2) if 0 < k0 < n_bins else 0.0
            p1 = float(magnitudes[k1] ** 2) if 0 < k1 < n_bins else 0.0
            band_power = (1.0 - frac) * p0 + frac * p1
        else:
            k_lo_i = int(np.floor(k_lo))
            k_hi_i = int(np.floor(k_hi))
            w_lo = 1.0 - (k_lo - k_lo_i)
            w_hi = k_hi - k_hi_i
            band_power = w_lo * (float(magnitudes[k_lo_i] ** 2) if 0 < k_lo_i < n_bins else 0.0)
            if k_lo_i + 1 < min(k_hi_i, n_bins):
                band_power += float(np.sum(magnitudes[k_lo_i + 1 : min(k_hi_i, n_bins)] ** 2))
            if 0 < k_hi_i < n_bins:
                band_power += w_hi * float(magnitudes[k_hi_i] ** 2)
            band_power /= span
        out[b] = np.clip(10.0 * np.log10(max(band_power, min_power)), floor_db, 0.0)
    return out


def spectrum_levels(samples, sample_rate):
    db = spectrum_db(samples, sample_rate)
    if np is not None:
        return ((np.asarray(db) + 72.0) * (100.0 / 72.0)).tolist()
    return [(x + 72.0) * (100.0 / 72.0) for x in db]
