#include "r128_replaygain.hpp"

#include "zlaf/zlaf_core.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace zlaf::r128 {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kRg2TargetLufs = -18.0;
constexpr double kAbsGateLufs = -70.0;

/* Build 12-tap 4x polyphase Blackman-windowed sinc interpolation kernels for phases 0.25, 0.50, 0.75 */
struct PolyphaseSinc12 {
    double h[3][12]{};
    PolyphaseSinc12() {
        constexpr int T = 12;
        constexpr double half = 5.5;
        for (int p = 0; p < 3; ++p) {
            const double frac = (p + 1) * 0.25;
            double sum = 0.0;
            for (int n = 0; n < T; ++n) {
                const double x = static_cast<double>(n) - half - (frac - 0.5);
                const double sinc = (std::fabs(x) < 1e-12) ? 1.0 : (std::sin(kPi * x) / (kPi * x));
                const double w = 0.42 - 0.5 * std::cos(2.0 * kPi * n / (T - 1))
                                      + 0.08 * std::cos(4.0 * kPi * n / (T - 1));
                h[p][n] = sinc * w;
                sum += h[p][n];
            }
            if (std::fabs(sum) > 1e-12) {
                for (int n = 0; n < T; ++n) h[p][n] /= sum;
            }
        }
    }
};

const PolyphaseSinc12 &get_sinc12() {
    static const PolyphaseSinc12 kTable;
    return kTable;
}

inline double decode_sample_norm(const uint8_t *p, uint16_t bit_depth) noexcept {
    if (bit_depth == 8) {
        return static_cast<double>(static_cast<int>(p[0]) - 128) / 128.0;
    }
    if (bit_depth == 16) {
        uint16_t u = static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
        return static_cast<double>(static_cast<int16_t>(u)) / 32768.0;
    }
    if (bit_depth == 24) {
        int32_t v = static_cast<int32_t>(p[0]) |
                    (static_cast<int32_t>(p[1]) << 8) |
                    (static_cast<int32_t>(p[2]) << 16);
        if (v & 0x800000) v -= 0x1000000;
        return static_cast<double>(v) / 8388608.0;
    }
    uint32_t u = static_cast<uint32_t>(p[0]) |
                 (static_cast<uint32_t>(p[1]) << 8) |
                 (static_cast<uint32_t>(p[2]) << 16) |
                 (static_cast<uint32_t>(p[3]) << 24);
    return static_cast<double>(static_cast<int32_t>(u)) / 2147483648.0;
}

inline double catmull_rom(double p0, double p1, double p2, double p3, double t) noexcept {
    const double t2 = t * t;
    const double t3 = t2 * t;
    return 0.5 * ((2.0 * p1) +
                  (-p0 + p2) * t +
                  (2.0 * p0 - 5.0 * p1 + 4.0 * p2 - p3) * t2 +
                  (-p0 + 3.0 * p1 - 3.0 * p2 + p3) * t3);
}

double compute_integrated_from_blocks(const double *blocks, size_t count) {
    if (count == 0) return -70.0;
    const double abs_thresh = std::pow(10.0, (kAbsGateLufs + 0.691) / 10.0);
    double sum_abs = 0.0;
    size_t cnt_abs = 0;
    for (size_t i = 0; i < count; ++i) {
        if (blocks[i] > abs_thresh) {
            sum_abs += blocks[i];
            ++cnt_abs;
        }
    }
    if (cnt_abs == 0) return -70.0;
    const double l_abs = -0.691 + 10.0 * std::log10(sum_abs / static_cast<double>(cnt_abs));
    const double rel_thresh = std::pow(10.0, (l_abs - 10.0 + 0.691) / 10.0);

    double sum_rel = 0.0;
    size_t cnt_rel = 0;
    for (size_t i = 0; i < count; ++i) {
        if (blocks[i] > rel_thresh && blocks[i] > abs_thresh) {
            sum_rel += blocks[i];
            ++cnt_rel;
        }
    }
    if (cnt_rel == 0) return -70.0;
    return -0.691 + 10.0 * std::log10(sum_rel / static_cast<double>(cnt_rel));
}

} // namespace

Meter::~Meter() {
    std::free(block_z_);
}

Meter::Meter(const Meter &o) {
    *this = o;
}

Meter &Meter::operator=(const Meter &o) {
    if (this == &o) return *this;
    sample_rate_ = o.sample_rate_;
    channels_ = o.channels_;
    step_frames_ = o.step_frames_;
    subblock_pos_ = o.subblock_pos_;
    total_frames_ = o.total_frames_;
    true_peak_ = o.true_peak_;
    std::memcpy(ch_, o.ch_, sizeof(ch_));
    std::memcpy(last4_ms_, o.last4_ms_, sizeof(last4_ms_));
    subblocks_seen_ = o.subblocks_seen_;
    std::free(block_z_);
    block_z_ = nullptr;
    block_count_ = o.block_count_;
    block_cap_ = o.block_count_;
    if (block_count_ > 0 && o.block_z_) {
        block_z_ = static_cast<double *>(std::malloc(block_count_ * sizeof(double)));
        if (block_z_) {
            std::memcpy(block_z_, o.block_z_, block_count_ * sizeof(double));
        } else {
            block_count_ = 0;
            block_cap_ = 0;
        }
    }
    return *this;
}

Meter::Meter(Meter &&o) noexcept
    : sample_rate_(o.sample_rate_), channels_(o.channels_),
      step_frames_(o.step_frames_), subblock_pos_(o.subblock_pos_),
      total_frames_(o.total_frames_), true_peak_(o.true_peak_),
      subblocks_seen_(o.subblocks_seen_),
      block_z_(o.block_z_), block_count_(o.block_count_), block_cap_(o.block_cap_) {
    std::memcpy(ch_, o.ch_, sizeof(ch_));
    std::memcpy(last4_ms_, o.last4_ms_, sizeof(last4_ms_));
    o.block_z_ = nullptr;
    o.block_count_ = 0;
    o.block_cap_ = 0;
}

Meter &Meter::operator=(Meter &&o) noexcept {
    if (this == &o) return *this;
    std::free(block_z_);
    sample_rate_ = o.sample_rate_;
    channels_ = o.channels_;
    step_frames_ = o.step_frames_;
    subblock_pos_ = o.subblock_pos_;
    total_frames_ = o.total_frames_;
    true_peak_ = o.true_peak_;
    std::memcpy(ch_, o.ch_, sizeof(ch_));
    std::memcpy(last4_ms_, o.last4_ms_, sizeof(last4_ms_));
    subblocks_seen_ = o.subblocks_seen_;
    block_z_ = o.block_z_;
    block_count_ = o.block_count_;
    block_cap_ = o.block_cap_;
    o.block_z_ = nullptr;
    o.block_count_ = 0;
    o.block_cap_ = 0;
    return *this;
}

double Meter::channel_weight(uint16_t ch_idx, uint16_t total_ch) noexcept {
    if (total_ch <= 3) return 1.0;
    if (total_ch == 4) return (ch_idx >= 2) ? 1.41 : 1.0;
    if (total_ch == 5) return (ch_idx >= 3) ? 1.41 : 1.0;
    if (total_ch >= 6) {
        if (ch_idx == 3) return 0.0; // LFE
        if (ch_idx >= 4) return 1.41; // Surrounds
    }
    return 1.0;
}

void Meter::push_block_energy(double z) {
    if (block_count_ >= block_cap_) {
        size_t new_cap = (block_cap_ == 0) ? 256 : (block_cap_ * 2);
        double *nb = static_cast<double *>(std::realloc(block_z_, new_cap * sizeof(double)));
        if (!nb) return;
        block_z_ = nb;
        block_cap_ = new_cap;
    }
    block_z_[block_count_++] = z;
}

bool Meter::init(uint32_t sample_rate, uint16_t channels) {
    if (sample_rate < 8000 || sample_rate > 768000 || channels < 1 || channels > 8) return false;
    sample_rate_ = sample_rate;
    channels_ = channels;
    step_frames_ = std::max<size_t>(1, sample_rate / 10); // 100 ms
    subblock_pos_ = 0;
    total_frames_ = 0;
    true_peak_ = 0.0;
    subblocks_seen_ = 0;
    block_count_ = 0;
    std::memset(last4_ms_, 0, sizeof(last4_ms_));

    // ITU-R BS.1770-4 Stage 1: High-shelf pre-filter via exact bilinear transform
    const double fs = static_cast<double>(sample_rate);
    const double f0_s1 = 1681.974450955533;
    const double g_s1 = 3.999843853973347;
    const double q_s1 = 0.7071752369554196;
    const double k1 = std::tan(kPi * f0_s1 / fs);
    const double vh = std::pow(10.0, g_s1 / 20.0);
    const double vb = std::pow(vh, 0.4996667741545416);
    const double a0_s1 = 1.0 + k1 / q_s1 + k1 * k1;
    const double b0_s1 = (vh + vb * k1 / q_s1 + k1 * k1) / a0_s1;
    const double b1_s1 = 2.0 * (k1 * k1 - vh) / a0_s1;
    const double b2_s1 = (vh - vb * k1 / q_s1 + k1 * k1) / a0_s1;
    const double a1_s1 = 2.0 * (k1 * k1 - 1.0) / a0_s1;
    const double a2_s1 = (1.0 - k1 / q_s1 + k1 * k1) / a0_s1;

    // ITU-R BS.1770-4 Stage 2: RLB high-pass filter via exact bilinear transform
    const double f0_s2 = 38.13547087602444;
    const double q_s2 = 0.5003270373238773;
    const double k2 = std::tan(kPi * f0_s2 / fs);
    const double a0_s2 = 1.0 + k2 / q_s2 + k2 * k2;
    const double b0_s2 = 1.0 / a0_s2;
    const double b1_s2 = -2.0 / a0_s2;
    const double b2_s2 = 1.0 / a0_s2;
    const double a1_s2 = 2.0 * (k2 * k2 - 1.0) / a0_s2;
    const double a2_s2 = (1.0 - k2 / q_s2 + k2 * k2) / a0_s2;

    for (uint16_t c = 0; c < channels; ++c) {
        ch_[c] = ChannelState{};
        ch_[c].stage1 = {b0_s1, b1_s1, b2_s1, a1_s1, a2_s1, 0.0, 0.0};
        ch_[c].stage2 = {b0_s2, b1_s2, b2_s2, a1_s2, a2_s2, 0.0, 0.0};
        ch_[c].weight = channel_weight(c, channels);
    }
    return true;
}

void Meter::process_true_peak_sample(ChannelState &cs, double sample) noexcept {
    const double a = std::fabs(sample);
    if (a > true_peak_) true_peak_ = a;

    cs.peak_ring[cs.ring_pos] = sample;
    cs.ring_pos = (cs.ring_pos + 1) % 12;
    if (cs.ring_fill < 12) {
        ++cs.ring_fill;
        return;
    }

    const auto &tbl = get_sinc12();
    for (int p = 0; p < 3; ++p) {
        double acc = 0.0;
        for (int n = 0; n < 12; ++n) {
            int idx = (cs.ring_pos + n) % 12;
            acc += cs.peak_ring[idx] * tbl.h[p][n];
        }
        const double ip = std::fabs(acc);
        if (ip > true_peak_) true_peak_ = ip;
    }
}

void Meter::feed_pcm(const uint8_t *pcm, size_t frame_count, uint16_t bit_depth) {
    if (!pcm || frame_count == 0) return;
    const size_t sw = bit_depth / 8;
    const size_t stride = static_cast<size_t>(channels_) * sw;
    for (size_t f = 0; f < frame_count; ++f) {
        const uint8_t *frame = pcm + f * stride;
        for (uint16_t c = 0; c < channels_; ++c) {
            const double x = decode_sample_norm(frame + c * sw, bit_depth);
            process_true_peak_sample(ch_[c], x);
            const double y1 = ch_[c].stage1.process(x);
            const double y2 = ch_[c].stage2.process(y1);
            ch_[c].sub_sum_sq += y2 * y2;
        }
        ++total_frames_;
        if (++subblock_pos_ >= step_frames_) {
            double z_step = 0.0;
            for (uint16_t c = 0; c < channels_; ++c) {
                z_step += ch_[c].weight * (ch_[c].sub_sum_sq / static_cast<double>(step_frames_));
                ch_[c].sub_sum_sq = 0.0;
            }
            subblock_pos_ = 0;
            last4_ms_[subblocks_seen_ % 4] = z_step;
            ++subblocks_seen_;
            if (subblocks_seen_ >= 4) {
                const double z400 = 0.25 * (last4_ms_[0] + last4_ms_[1] + last4_ms_[2] + last4_ms_[3]);
                push_block_energy(z400);
            }
        }
    }
}

void Meter::merge_from(const Meter &other) {
    total_frames_ += other.total_frames_;
    if (other.true_peak_ > true_peak_) true_peak_ = other.true_peak_;
    for (size_t i = 0; i < other.block_count_; ++i) {
        push_block_energy(other.block_z_[i]);
    }
}

LoudnessResult Meter::finalize() const {
    LoudnessResult res{};
    res.sample_rate = sample_rate_;
    res.channels = channels_;
    res.total_frames = total_frames_;
    res.true_peak_linear = true_peak_;
    res.true_peak_dbtp = (true_peak_ > 1e-12) ? (20.0 * std::log10(true_peak_)) : -120.0;

    double lufs = -70.0;
    if (block_count_ > 0) {
        lufs = compute_integrated_from_blocks(block_z_, block_count_);
    } else if (total_frames_ > 0) {
        // Short clip (< 400 ms): compute directly from accumulated weighted energy
        double z = 0.0;
        const size_t rem = std::max<size_t>(1, subblock_pos_);
        for (uint16_t c = 0; c < channels_; ++c) {
            z += ch_[c].weight * (ch_[c].sub_sum_sq / static_cast<double>(rem));
        }
        if (subblocks_seen_ > 0) {
            double s = 0.0;
            for (int i = 0; i < std::min(subblocks_seen_, 4); ++i) s += last4_ms_[i];
            z = (s + z) / static_cast<double>(std::min(subblocks_seen_, 4) + 1);
        }
        if (z > 1e-12) lufs = -0.691 + 10.0 * std::log10(z);
    }

    res.integrated_lufs = lufs;
    res.gain_db = kRg2TargetLufs - lufs;
    return res;
}

int analyze_pcm(
    const uint8_t *pcm,
    size_t pcm_len,
    uint32_t sample_rate,
    uint16_t channels,
    uint16_t bit_depth,
    LoudnessResult &out
) {
    out = LoudnessResult{};
    if (!pcm || pcm_len == 0 || sample_rate < 8000 || channels < 1 || channels > 8) {
        return ZLAF_ERR_INVALID_ARG;
    }
    if (bit_depth != 8 && bit_depth != 16 && bit_depth != 24 && bit_depth != 32) {
        return ZLAF_ERR_INVALID_ARG;
    }
    const size_t frame_bytes = static_cast<size_t>(channels) * (bit_depth / 8);
    if (pcm_len % frame_bytes != 0) return ZLAF_ERR_INVALID_ARG;

    Meter m;
    if (!m.init(sample_rate, channels)) return ZLAF_ERR_INVALID_ARG;
    m.feed_pcm(pcm, pcm_len / frame_bytes, bit_depth);
    out = m.finalize();
    return ZLAF_OK;
}

int apply_gain_and_limiter_f32(
    float *interleaved,
    size_t frame_count,
    uint32_t sample_rate,
    uint16_t channels,
    double target_gain_db,
    double ceiling_dbtp
) {
    if (!interleaved || frame_count == 0 || sample_rate == 0 || channels < 1 || channels > 8) {
        return ZLAF_ERR_INVALID_ARG;
    }
    const double target_lin = std::pow(10.0, target_gain_db / 20.0);
    const double ceiling_lin = std::pow(10.0, ceiling_dbtp / 20.0);
    const double smooth_samples = std::max(1.0, static_cast<double>(sample_rate) * 0.005); // 5 ms
    const double release_coeff = std::exp(-1.0 / smooth_samples);

    // 4-sample history per channel for 4x Catmull-Rom true-peak detection
    double cur_gain = target_lin;

    for (size_t i = 0; i < frame_count; ++i) {
        double max_peak = 0.0;
        for (uint16_t c = 0; c < channels; ++c) {
            auto get_s = [&](ptrdiff_t idx) -> double {
                if (idx < 0) idx = 0;
                if (static_cast<size_t>(idx) >= frame_count) idx = static_cast<ptrdiff_t>(frame_count - 1);
                return static_cast<double>(interleaved[static_cast<size_t>(idx) * channels + c]);
            };
            const double p0 = get_s(static_cast<ptrdiff_t>(i) - 1);
            const double p1 = get_s(static_cast<ptrdiff_t>(i));
            const double p2 = get_s(static_cast<ptrdiff_t>(i) + 1);
            const double p3 = get_s(static_cast<ptrdiff_t>(i) + 2);
            double local_pk = std::fabs(p1);
            for (int q = 1; q <= 3; ++q) {
                const double ip = std::fabs(catmull_rom(p0, p1, p2, p3, q * 0.25));
                if (ip > local_pk) local_pk = ip;
            }
            if (local_pk > max_peak) max_peak = local_pk;
        }

        const double needed_gain = (max_peak * target_lin > ceiling_lin && max_peak > 1e-12)
            ? (ceiling_lin / max_peak)
            : target_lin;

        if (needed_gain < cur_gain) {
            // Instant peak clamp to guarantee <= ceiling_dbtp
            cur_gain = needed_gain;
        } else {
            // Smooth 5 ms recovery toward target_lin
            cur_gain = needed_gain + (cur_gain - needed_gain) * release_coeff;
        }

        for (uint16_t c = 0; c < channels; ++c) {
            double out = static_cast<double>(interleaved[i * channels + c]) * cur_gain;
            out = std::clamp(out, -ceiling_lin, ceiling_lin);
            interleaved[i * channels + c] = static_cast<float>(out);
        }
    }
    return ZLAF_OK;
}

} // namespace zlaf::r128
