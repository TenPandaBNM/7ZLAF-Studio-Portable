#pragma once

#include <cstddef>
#include <cstdint>

namespace zlaf::r128 {

struct LoudnessResult {
    double integrated_lufs = -70.0;
    double gain_db = 0.0;          // Target -18.0 LUFS - integrated_lufs
    double true_peak_linear = 0.0;
    double true_peak_dbtp = -120.0;
    uint32_t sample_rate = 0;
    uint16_t channels = 0;
    uint64_t total_frames = 0;
};

/* Analyze interleaved integer PCM (8-bit unsigned [0..255], 16/24/32 signed LE) */
int analyze_pcm(
    const uint8_t *pcm,
    size_t pcm_len,
    uint32_t sample_rate,
    uint16_t channels,
    uint16_t bit_depth,
    LoudnessResult &out
);

/* Streaming accumulator for album-wide integrated loudness & true peak */
class Meter {
public:
    bool init(uint32_t sample_rate, uint16_t channels);
    void feed_pcm(const uint8_t *pcm, size_t frame_count, uint16_t bit_depth);
    LoudnessResult finalize() const;
    void merge_from(const Meter &other);

private:
    struct Biquad {
        double b0 = 1.0, b1 = 0.0, b2 = 0.0;
        double a1 = 0.0, a2 = 0.0;
        double z1 = 0.0, z2 = 0.0;
        double process(double x) noexcept {
            double y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
    };

    uint32_t sample_rate_ = 48000;
    uint16_t channels_ = 2;
    size_t step_frames_ = 4800; // 100 ms
    size_t subblock_pos_ = 0;
    uint64_t total_frames_ = 0;
    double true_peak_ = 0.0;

    // K-weighting biquads per channel (stage 1 = high shelf, stage 2 = RLB high-pass)
    struct ChannelState {
        Biquad stage1;
        Biquad stage2;
        double weight = 1.0;
        double sub_sum_sq = 0.0;
        double peak_ring[12]{};
        int ring_pos = 0;
        int ring_fill = 0;
    };
    ChannelState ch_[8]{};

    // Ring of last 4 x 100 ms weighted mean-square energies (to form 400 ms 75% overlap blocks)
    double last4_ms_[4]{0.0, 0.0, 0.0, 0.0};
    int subblocks_seen_ = 0;

    // All 400 ms block mean-square energies (z_j)
    struct EnergyVec;
    double *block_z_ = nullptr;
    size_t block_count_ = 0;
    size_t block_cap_ = 0;
    void push_block_energy(double z);
    double channel_weight(uint16_t ch_idx, uint16_t total_ch) noexcept;
    void process_true_peak_sample(ChannelState &cs, double sample) noexcept;

public:
    Meter() = default;
    ~Meter();
    Meter(const Meter &o);
    Meter &operator=(const Meter &o);
    Meter(Meter &&o) noexcept;
    Meter &operator=(Meter &&o) noexcept;
};

/* Apply ReplayGain with 5 ms gain smoother & linked multi-channel 4x Catmull-Rom true-peak limiter */
int apply_gain_and_limiter_f32(
    float *interleaved,
    size_t frame_count,
    uint32_t sample_rate,
    uint16_t channels,
    double target_gain_db,
    double ceiling_dbtp = -0.3
);

} // namespace zlaf::r128
