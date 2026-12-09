#include "zlaf/zlaf_core.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <vector>

namespace {

using cdbl = std::complex<double>;

constexpr double kPi = std::numbers::pi_v<double>;

bool is_power_of_two(size_t n) noexcept {
    return n > 0 && (n & (n - 1)) == 0;
}

size_t next_power_of_two(size_t n) noexcept {
    size_t p = 1;
    while (p < n) {
        p <<= 1;
    }
    return p;
}

// In-place iterative Cooley-Tukey radix-2 FFT (power-of-two N).
void fft_radix2(std::vector<cdbl>& a, bool inverse) {
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
        if (i < j) {
            std::swap(a[i], a[j]);
        }
    }

    const double sign = inverse ? 1.0 : -1.0;
    for (size_t len = 2; len <= n; len <<= 1) {
        const size_t half = len >> 1;
        const double theta = sign * (2.0 * kPi / static_cast<double>(len));
        // Precompute twiddle table directly with sin/cos for maximum precision.
        for (size_t k = 0; k < half; ++k) {
            const double angle = theta * static_cast<double>(k);
            const cdbl w(std::cos(angle), std::sin(angle));
            for (size_t i = 0; i < n; i += len) {
                const cdbl u = a[i + k];
                const cdbl v = a[i + k + half] * w;
                a[i + k] = u + v;
                a[i + k + half] = u - v;
            }
        }
    }

    if (inverse) {
        const double inv_n = 1.0 / static_cast<double>(n);
        for (cdbl& x : a) {
            x *= inv_n;
        }
    }
}

// Exact arbitrary-length complex DFT via radix-2 or Bluestein chirp-Z transform.
void fft_arbitrary(const std::vector<cdbl>& in, std::vector<cdbl>& out) {
    const size_t n = in.size();
    if (n == 0) {
        out.clear();
        return;
    }
    if (is_power_of_two(n)) {
        out = in;
        fft_radix2(out, false);
        return;
    }

    const size_t m = next_power_of_two(2 * n - 1);
    std::vector<cdbl> chirp(n);
    std::vector<cdbl> a(m, cdbl(0.0, 0.0));
    std::vector<cdbl> b(m, cdbl(0.0, 0.0));

    for (size_t k = 0; k < n; ++k) {
        // Reduce (k * k) % (2 * n) in 64-bit integer arithmetic to preserve phase accuracy for large N.
        const uint64_t kk_mod = (static_cast<uint64_t>(k) * static_cast<uint64_t>(k)) % (2ULL * static_cast<uint64_t>(n));
        const double angle = kPi * static_cast<double>(kk_mod) / static_cast<double>(n);
        const cdbl c(std::cos(angle), std::sin(angle));
        chirp[k] = std::conj(c);
        a[k] = in[k] * chirp[k];
        b[k] = c;
        if (k > 0) {
            b[m - k] = c;
        }
    }

    fft_radix2(a, false);
    fft_radix2(b, false);
    for (size_t i = 0; i < m; ++i) {
        a[i] *= b[i];
    }
    fft_radix2(a, true);

    out.resize(n);
    for (size_t k = 0; k < n; ++k) {
        out[k] = a[k] * chirp[k];
    }
}

// Pack two real channels into one complex FFT pass: z[t] = x[t] + i * y[t],
// or run a half-size real-to-complex FFT for an even single channel.
void rfft_magnitudes_two_channels(
    const std::vector<double>& ch0,
    const std::vector<double>* ch1,
    double scale,
    std::vector<double>& max_mag
) {
    const size_t n = ch0.size();
    const size_t n_bins = n / 2 + 1;
    std::vector<cdbl> z(n);
    if (ch1 != nullptr) {
        for (size_t t = 0; t < n; ++t) {
            z[t] = cdbl(ch0[t], (*ch1)[t]);
        }
    } else {
        for (size_t t = 0; t < n; ++t) {
            z[t] = cdbl(ch0[t], 0.0);
        }
    }

    std::vector<cdbl> Z;
    fft_arbitrary(z, Z);

    for (size_t k = 0; k < n_bins; ++k) {
        const size_t nk = (k == 0) ? 0 : (n - k);
        const cdbl zk = Z[k];
        const cdbl znk_conj = std::conj(Z[nk]);
        if (ch1 != nullptr) {
            const cdbl xk = 0.5 * (zk + znk_conj);
            const cdbl yk = cdbl(0.0, -0.5) * (zk - znk_conj);
            const double mx = std::hypot(xk.real(), xk.imag()) * scale;
            const double my = std::hypot(yk.real(), yk.imag()) * scale;
            max_mag[k] = std::max({max_mag[k], mx, my});
        } else {
            const double mx = std::hypot(zk.real(), zk.imag()) * scale;
            max_mag[k] = std::max(max_mag[k], mx);
        }
    }
}

void fill_floor(double floor_db, double out_db[ZLAF_SPECTRUM_BANDS]) noexcept {
    for (int i = 0; i < ZLAF_SPECTRUM_BANDS; ++i) {
        out_db[i] = floor_db;
    }
}

} // namespace

extern "C" {

ZLAF_API int zlaf_compute_spectrum_db(
    const float *interleaved_samples,
    size_t frames,
    uint32_t channels,
    uint32_t sample_rate,
    double floor_db,
    double out_db[ZLAF_SPECTRUM_BANDS]
) {
    if (out_db == nullptr) {
        return ZLAF_ERR_INVALID_ARG;
    }
    if (!(floor_db < 0.0) || !std::isfinite(floor_db)) {
        floor_db = -72.0;
    }
    if (interleaved_samples == nullptr || frames < 32 || channels == 0 || sample_rate < 40) {
        fill_floor(floor_db, out_db);
        return ZLAF_OK;
    }

    const double low_hz = 20.0;
    const double high_hz = std::min(20000.0, static_cast<double>(sample_rate) / 2.0);
    if (high_hz <= low_hz) {
        fill_floor(floor_db, out_db);
        return ZLAF_OK;
    }

    // Symmetric Hann window matching numpy.hanning(frames): 0.5 - 0.5 * cos(2*pi*n / (N - 1))
    std::vector<double> window(frames);
    double window_sum = 0.0;
    const double denom = static_cast<double>(frames - 1);
    for (size_t t = 0; t < frames; ++t) {
        const double w = 0.5 - 0.5 * std::cos((2.0 * kPi * static_cast<double>(t)) / denom);
        window[t] = w;
        window_sum += w;
    }
    if (window_sum <= 0.0) {
        fill_floor(floor_db, out_db);
        return ZLAF_OK;
    }
    const double scale = 2.0 / window_sum;

    // De-interleave, subtract per-channel DC mean, and apply Hann window.
    std::vector<std::vector<double>> ch_bufs(channels, std::vector<double>(frames));
    std::vector<double> means(channels, 0.0);
    for (size_t t = 0; t < frames; ++t) {
        const float *row = interleaved_samples + t * static_cast<size_t>(channels);
        for (uint32_t c = 0; c < channels; ++c) {
            const double v = std::isfinite(row[c]) ? static_cast<double>(row[c]) : 0.0;
            ch_bufs[c][t] = v;
            means[c] += v;
        }
    }
    for (uint32_t c = 0; c < channels; ++c) {
        const double mean = means[c] / static_cast<double>(frames);
        for (size_t t = 0; t < frames; ++t) {
            ch_bufs[c][t] = (ch_bufs[c][t] - mean) * window[t];
        }
    }

    // Process channels in pairs via conjugate symmetry (halves FFT work for stereo/multichannel)
    // and keep per-bin maximum across channels so anti-phase stereo never cancels out.
    const size_t n_bins = frames / 2 + 1;
    std::vector<double> magnitudes(n_bins, 0.0);
    for (uint32_t c = 0; c < channels; c += 2) {
        if (c + 1 < channels) {
            rfft_magnitudes_two_channels(ch_bufs[c], &ch_bufs[c + 1], scale, magnitudes);
        } else {
            rfft_magnitudes_two_channels(ch_bufs[c], nullptr, scale, magnitudes);
        }
    }

    // Match numpy.fft.rfftfreq(frames, 1.0 / sample_rate) and numpy.geomspace(20.0, high_hz, 16).
    std::vector<double> freqs(n_bins);
    const double d = 1.0 / static_cast<double>(sample_rate);
    const double freq_step = 1.0 / (static_cast<double>(frames) * d);
    for (size_t k = 0; k < n_bins; ++k) {
        freqs[k] = static_cast<double>(k) * freq_step;
    }

    double edges[ZLAF_SPECTRUM_BANDS + 1];
    const double log_ratio = std::log10(high_hz / low_hz);
    for (int b = 0; b <= ZLAF_SPECTRUM_BANDS; ++b) {
        if (b == 0) {
            edges[b] = low_hz;
        } else if (b == ZLAF_SPECTRUM_BANDS) {
            edges[b] = high_hz;
        } else {
            edges[b] = std::pow(10.0, std::log10(low_hz) + (log_ratio * static_cast<double>(b)) / static_cast<double>(ZLAF_SPECTRUM_BANDS));
        }
    }

    const double min_linear = std::pow(10.0, floor_db / 20.0);
    for (int b = 0; b < ZLAF_SPECTRUM_BANDS; ++b) {
        const size_t start = static_cast<size_t>(std::lower_bound(freqs.begin(), freqs.end(), edges[b]) - freqs.begin());
        const size_t end = static_cast<size_t>(std::lower_bound(freqs.begin(), freqs.end(), edges[b + 1]) - freqs.begin());
        double band_peak = 0.0;
        if (end > start && start < n_bins) {
            const size_t hi = std::min(end, n_bins);
            for (size_t k = start; k < hi; ++k) {
                band_peak = std::max(band_peak, magnitudes[k]);
            }
        }
        const double db = 20.0 * std::log10(std::max(band_peak, min_linear));
        out_db[b] = std::clamp(db, floor_db, 0.0);
    }

    return ZLAF_OK;
}

ZLAF_API int zlaf_compute_spectrum_levels(
    const float *interleaved_samples,
    size_t frames,
    uint32_t channels,
    uint32_t sample_rate,
    double floor_db,
    int32_t out_levels[ZLAF_SPECTRUM_BANDS]
) {
    if (out_levels == nullptr) {
        return ZLAF_ERR_INVALID_ARG;
    }
    if (!(floor_db < 0.0) || !std::isfinite(floor_db)) {
        floor_db = -72.0;
    }
    double db[ZLAF_SPECTRUM_BANDS];
    const int rc = zlaf_compute_spectrum_db(
        interleaved_samples, frames, channels, sample_rate, floor_db, db
    );
    if (rc != ZLAF_OK) {
        for (int i = 0; i < ZLAF_SPECTRUM_BANDS; ++i) {
            out_levels[i] = 0;
        }
        return rc;
    }
    const double mult = 100.0 / (-floor_db);
    for (int i = 0; i < ZLAF_SPECTRUM_BANDS; ++i) {
        const double scaled = std::clamp((db[i] - floor_db) * mult, 0.0, 100.0);
        out_levels[i] = static_cast<int32_t>(std::nearbyint(scaled));
    }
    return ZLAF_OK;
}

ZLAF_API int zlaf_compute_spectrum_pcm_levels(
    const uint8_t *pcm_data,
    size_t pcm_len,
    uint16_t channels,
    uint16_t sample_width,
    uint32_t sample_rate,
    double floor_db,
    int32_t out_levels[ZLAF_SPECTRUM_BANDS]
) {
    if (out_levels == nullptr) {
        return ZLAF_ERR_INVALID_ARG;
    }
    if (pcm_data == nullptr || channels == 0 || (sample_width < 1 || sample_width > 4) || sample_rate == 0) {
        for (int i = 0; i < ZLAF_SPECTRUM_BANDS; ++i) {
            out_levels[i] = 0;
        }
        return ZLAF_OK;
    }
    const size_t frame_bytes = static_cast<size_t>(channels) * static_cast<size_t>(sample_width);
    const size_t frames = pcm_len / frame_bytes;
    if (frames < 8) {
        for (int i = 0; i < ZLAF_SPECTRUM_BANDS; ++i) {
            out_levels[i] = 0;
        }
        return ZLAF_OK;
    }

    const size_t total_samples = frames * static_cast<size_t>(channels);
    std::vector<float> f32(total_samples);
    if (sample_width == 1) {
        for (size_t i = 0; i < total_samples; ++i) {
            const int8_t s = static_cast<int8_t>(pcm_data[i]);
            f32[i] = static_cast<float>(s) / 128.0f;
        }
    } else if (sample_width == 2) {
        for (size_t i = 0; i < total_samples; ++i) {
            const uint8_t *p = pcm_data + i * 2;
            const int16_t s = static_cast<int16_t>(static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8));
            f32[i] = static_cast<float>(s) / 32768.0f;
        }
    } else if (sample_width == 3) {
        for (size_t i = 0; i < total_samples; ++i) {
            const uint8_t *p = pcm_data + i * 3;
            int32_t u = static_cast<int32_t>(p[0]) | (static_cast<int32_t>(p[1]) << 8) | (static_cast<int32_t>(p[2]) << 16);
            if (u & 0x800000) {
                u -= 0x1000000;
            }
            f32[i] = static_cast<float>(u) / 8388608.0f;
        }
    } else {
        for (size_t i = 0; i < total_samples; ++i) {
            const uint8_t *p = pcm_data + i * 4;
            const uint32_t u = static_cast<uint32_t>(p[0])
                             | (static_cast<uint32_t>(p[1]) << 8)
                             | (static_cast<uint32_t>(p[2]) << 16)
                             | (static_cast<uint32_t>(p[3]) << 24);
            const int32_t s = static_cast<int32_t>(u);
            f32[i] = static_cast<float>(static_cast<double>(s) / 2147483648.0);
        }
    }

    return zlaf_compute_spectrum_levels(f32.data(), frames, channels, sample_rate, floor_db, out_levels);
}

} // extern "C"
