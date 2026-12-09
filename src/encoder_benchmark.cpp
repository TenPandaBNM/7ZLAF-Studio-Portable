#include "sha256.hpp"
#include "zlaf/zlaf_core.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <numbers>
#include <sstream>
#include <string>
#include <vector>

namespace {

constexpr double kPi = std::numbers::pi_v<double>;
constexpr double kScoreMin = 1.0;
constexpr double kScoreMax = 10.0;
constexpr double kSpeedWeight = 0.60;
constexpr double kCompWeight = 0.40;
constexpr double kSpeedRefMibS = 1.25;
constexpr double kSpeedExponent = 1.10;
constexpr double kCompRefGain = 1.38;
constexpr double kCompExponent = 5.50;
constexpr double kSyntheticSeconds = 14.0;
constexpr uint32_t kSyntheticRate = 44100;

constexpr const char *kBenchmarkDisclosure =
    "NOTE: This 1-10 score uses fixed deterministic normalization (60% encode throughput vs "
    "1.25 MiB/s PCM reference, 40% lossless compression factor vs 1.38x reference, bounded to "
    "[1.00, 10.00]). Results depend on input audio content, sample format, background system load, "
    "and chosen encoder mode/profile; this score is NOT a universal or cross-content calibrated "
    "hardware rating. Source files are never modified and reports are saved locally only (no uploads).";

void copy_cstr(char *dst, size_t cap, const char *src) noexcept {
    if (!dst || cap == 0) return;
    if (!src) { dst[0] = '\0'; return; }
    const size_t n = std::min(cap - 1, std::strlen(src));
    std::memcpy(dst, src, n);
    dst[n] = '\0';
}

// Synthesize the exact deterministic 14.0 s 16-bit stereo musical/transient reference signal
// matching UI-Overhaul preview/encoder_benchmark.py::build_deterministic_reference_pcm.
void build_reference_pcm(std::vector<uint8_t>& out_pcm, uint64_t& out_frames) {
    const uint64_t num_frames = static_cast<uint64_t>(std::llround(kSyntheticSeconds * static_cast<double>(kSyntheticRate)));
    out_frames = num_frames;
    out_pcm.resize(static_cast<size_t>(num_frames) * 4);

    for (uint64_t idx = 0; idx < num_frames; ++idx) {
        const double t = static_cast<double>(idx) / static_cast<double>(kSyntheticRate);
        const double env = 0.55 + 0.35 * std::sin(2.0 * kPi * 0.75 * t);
        const double t_mod1 = std::fmod(t * 4.0, 1.0);
        const double transient_gate = std::exp(-t_mod1 * 6.5);
        const double fundamental = 110.0 * (1.0 + 0.25 * std::floor(std::fmod(t, 8.0) / 2.0));
        const double phase_mod = 0.45 * std::sin(2.0 * kPi * (fundamental * 2.0) * t);

        const double mid = env * (
            0.46 * std::sin(2.0 * kPi * fundamental * t + phase_mod)
            + 0.24 * std::sin(2.0 * kPi * (fundamental * 1.4983) * t)
            + 0.14 * std::sin(2.0 * kPi * (fundamental * 2.9966) * t)
            + 0.10 * transient_gate * std::sin(2.0 * kPi * 1760.0 * t + 1.8 * std::sin(2.0 * kPi * 55.0 * t))
        );
        const double side = 0.16 * std::sin(2.0 * kPi * 0.33 * t) * std::cos(2.0 * kPi * (fundamental * 1.2599) * t);

        const uint64_t lcg_u = (idx * 6364136223846793005ULL + 1442695040888963407ULL) >> 49ULL;
        const int32_t lcg_s = static_cast<int32_t>(lcg_u) - 16384;
        const double dither = static_cast<double>(lcg_s) / (16384.0 * 512.0);

        const int32_t left = std::clamp(static_cast<int32_t>(std::nearbyint((mid + side + dither) * 28500.0)), -32768, 32767);
        const int32_t right = std::clamp(static_cast<int32_t>(std::nearbyint((mid - side - dither) * 28500.0)), -32768, 32767);

        const uint16_t ul = static_cast<uint16_t>(static_cast<int16_t>(left));
        const uint16_t ur = static_cast<uint16_t>(static_cast<int16_t>(right));
        const size_t base = static_cast<size_t>(idx) * 4;
        out_pcm[base + 0] = static_cast<uint8_t>(ul & 0xFFu);
        out_pcm[base + 1] = static_cast<uint8_t>((ul >> 8) & 0xFFu);
        out_pcm[base + 2] = static_cast<uint8_t>(ur & 0xFFu);
        out_pcm[base + 3] = static_cast<uint8_t>((ur >> 8) & 0xFFu);
    }
}

bool is_all_byte(const uint8_t *p, size_t len, uint8_t val) noexcept {
    for (size_t i = 0; i < len; ++i) {
        if (p[i] != val) return false;
    }
    return true;
}

} // namespace

extern "C" {

ZLAF_API int zlaf_compute_benchmark_score(
    uint64_t input_bytes,
    uint64_t output_bytes,
    uint64_t pcm_bytes,
    double elapsed_sec,
    int lossless_verified,
    double *out_score,
    double *out_score_unrounded,
    double *out_speed_subscore,
    double *out_compression_subscore,
    double *out_throughput_mib_s,
    double *out_compression_ratio
) {
    if (input_bytes == 0 || output_bytes == 0 || !(elapsed_sec > 0.0) || !std::isfinite(elapsed_sec)) {
        return ZLAF_ERR_INVALID_ARG;
    }
    const uint64_t eff_pcm = (pcm_bytes > 0) ? pcm_bytes : input_bytes;
    const double mib = 1024.0 * 1024.0;
    const double throughput = (static_cast<double>(eff_pcm) / mib) / elapsed_sec;
    const double comp_ratio = static_cast<double>(input_bytes) / static_cast<double>(output_bytes);

    if (out_throughput_mib_s) *out_throughput_mib_s = throughput;
    if (out_compression_ratio) *out_compression_ratio = comp_ratio;

    if (!lossless_verified) {
        if (out_score) *out_score = 0.0;
        if (out_score_unrounded) *out_score_unrounded = 0.0;
        if (out_speed_subscore) *out_speed_subscore = 0.0;
        if (out_compression_subscore) *out_compression_subscore = 0.0;
        return ZLAF_OK;
    }

    const double t_term = std::pow(throughput / kSpeedRefMibS, kSpeedExponent);
    const double speed_norm = t_term / (1.0 + t_term);
    const double g_term = std::pow(comp_ratio / kCompRefGain, kCompExponent);
    const double comp_norm = g_term / (1.0 + g_term);

    const double composite = (kSpeedWeight * speed_norm) + (kCompWeight * comp_norm);
    const double raw_score = kScoreMin + (kScoreMax - kScoreMin) * composite;
    const double clamped = std::clamp(raw_score, kScoreMin, kScoreMax);
    const double rounded = std::clamp(std::round(clamped * 100.0) / 100.0, kScoreMin, kScoreMax);

    if (out_score) *out_score = rounded;
    if (out_score_unrounded) *out_score_unrounded = clamped;
    if (out_speed_subscore) *out_speed_subscore = speed_norm;
    if (out_compression_subscore) *out_compression_subscore = comp_norm;
    return ZLAF_OK;
}

ZLAF_API int zlaf_run_encoder_benchmark(
    const char *optional_utf8_source_path,
    const char *backend,
    const char *classic_profile,
    double max_excerpt_sec,
    volatile int *cancel_flag,
    zlaf_progress_cb progress_cb,
    void *progress_user_data,
    zlaf_benchmark_result_t *out_result
) {
    if (out_result == nullptr) {
        return ZLAF_ERR_INVALID_ARG;
    }
    std::memset(out_result, 0, sizeof(*out_result));
    copy_cstr(out_result->disclosure, sizeof(out_result->disclosure), kBenchmarkDisclosure);

    const char *req_backend = (backend && backend[0]) ? backend : ZLAF_BACKEND_V6_STANDARD;
    const char *req_profile = (classic_profile && classic_profile[0]) ? classic_profile : "Fast";
    if (!(max_excerpt_sec > 0.0) || !std::isfinite(max_excerpt_sec)) {
        max_excerpt_sec = 30.0;
    }

    int rc = zlaf_resolve_worker_budget(req_backend, 0, 0, 0, 0, 0, &out_result->budget);
    if (rc != ZLAF_OK) {
        copy_cstr(out_result->error_message, sizeof(out_result->error_message), "Unknown encoder backend ID.");
        return rc;
    }
    copy_cstr(out_result->backend_id, sizeof(out_result->backend_id), out_result->budget.backend_id);
    copy_cstr(out_result->backend_label, sizeof(out_result->backend_label), out_result->budget.mode_label);

    std::vector<uint8_t> pcm;
    uint16_t channels = 2;
    uint16_t sample_width = 2;
    uint32_t sample_rate = kSyntheticRate;
    uint64_t num_frames = 0;

    if (optional_utf8_source_path != nullptr && optional_utf8_source_path[0] != '\0') {
        if (progress_cb) progress_cb("Decoding read-only audio excerpt for benchmark...", progress_user_data);
        zlaf_decoded_audio_t dec{};
        char derr[256]{};
        rc = zlaf_decode_any_audio_file(optional_utf8_source_path, 0, cancel_flag, &dec, derr, sizeof(derr));
        if (rc != ZLAF_OK) {
            copy_cstr(out_result->error_message, sizeof(out_result->error_message), derr[0] ? derr : zlaf_status_message(rc));
            return rc;
        }
        channels = dec.info.channels;
        sample_width = dec.info.sample_width;
        sample_rate = dec.info.sample_rate;
        if (sample_width == 1) {
            for (size_t i = 0; i < dec.pcm_len; ++i) {
                dec.pcm_data[i] = static_cast<uint8_t>(static_cast<int>(static_cast<int8_t>(dec.pcm_data[i])) + 128);
            }
        }
        const uint64_t total_frames = dec.info.num_frames;
        const uint64_t max_frames = std::max<uint64_t>(1, static_cast<uint64_t>(std::llround(max_excerpt_sec * sample_rate)));
        const uint64_t exc_frames = std::min(total_frames, max_frames);
        const size_t frame_bytes = static_cast<size_t>(channels) * sample_width;
        const size_t exc_bytes = static_cast<size_t>(exc_frames) * frame_bytes;
        const uint8_t silence_b = (sample_width == 1) ? 128u : 0u;

        uint64_t start_frame = (total_frames - exc_frames) / 2;
        if (is_all_byte(dec.pcm_data + static_cast<size_t>(start_frame) * frame_bytes, exc_bytes, silence_b)) {
            bool found_non_silent = false;
            for (uint64_t cand = 0; cand + exc_frames <= total_frames; cand += exc_frames) {
                if (!is_all_byte(dec.pcm_data + static_cast<size_t>(cand) * frame_bytes, exc_bytes, silence_b)) {
                    start_frame = cand;
                    found_non_silent = true;
                    break;
                }
            }
            if (!found_non_silent) {
                zlaf_free_decoded_audio(&dec);
                copy_cstr(out_result->error_message, sizeof(out_result->error_message),
                          "Source audio is completely silent; refusing to award an encoder benchmark score on silence.");
                return ZLAF_ERR_INVALID_ARG;
            }
        }

        pcm.assign(
            dec.pcm_data + static_cast<size_t>(start_frame) * frame_bytes,
            dec.pcm_data + static_cast<size_t>(start_frame) * frame_bytes + exc_bytes
        );
        num_frames = exc_frames;
        zlaf_free_decoded_audio(&dec);

        const auto u8_name = zlaf::path_from_utf8(optional_utf8_source_path).filename().u8string();
        const std::string fname(reinterpret_cast<const char *>(u8_name.data()), u8_name.size());
        copy_cstr(out_result->input_source_label, sizeof(out_result->input_source_label), fname.c_str());
    } else {
        if (progress_cb) progress_cb("Synthesizing deterministic 14.0 s stereo benchmark signal...", progress_user_data);
        build_reference_pcm(pcm, num_frames);
        copy_cstr(out_result->input_source_label, sizeof(out_result->input_source_label), "Built-in 14.0 s deterministic stereo reference");
    }

    const std::string src_sha = zlaf::Sha256::hex_of(pcm.data(), pcm.size());
    copy_cstr(out_result->pcm_sha256, sizeof(out_result->pcm_sha256), src_sha.c_str());

    zlaf_encode_options_t eopts{};
    eopts.backend = out_result->backend_id;
    eopts.classic_profile = req_profile;
    eopts.cancel_flag = cancel_flag;
    eopts.progress_cb = progress_cb;
    eopts.progress_user_data = progress_user_data;

    uint8_t *encoded = nullptr;
    size_t encoded_len = 0;
    zlaf_encode_stats_t estats{};

    const auto t0 = std::chrono::steady_clock::now();
    rc = zlaf_encode_pcm_to_v5_buffer(
        pcm.data(), pcm.size(), channels, sample_width, sample_rate,
        &eopts, &encoded, &encoded_len, &estats
    );
    const auto t1 = std::chrono::steady_clock::now();
    const double elapsed = std::max(1e-6, std::chrono::duration<double>(t1 - t0).count());

    if (rc != ZLAF_OK) {
        copy_cstr(out_result->error_message, sizeof(out_result->error_message), zlaf_status_message(rc));
        return rc;
    }

    // Independent full round-trip decode SHA-256 verification before awarding any score
    zlaf_decoded_audio_t verify_dec{};
    const int dec_rc = zlaf_decode_to_pcm_buffer(encoded, encoded_len, 0, cancel_flag, &verify_dec);
    zlaf_free_buffer(encoded);

    bool verified = false;
    if (dec_rc == ZLAF_OK) {
        copy_cstr(out_result->decoded_pcm_sha256, sizeof(out_result->decoded_pcm_sha256), verify_dec.pcm_sha256);
        verified = (estats.lossless_verified != 0) &&
                   (verify_dec.pcm_len == pcm.size()) &&
                   (std::memcmp(verify_dec.pcm_data, pcm.data(), pcm.size()) == 0) &&
                   (src_sha == verify_dec.pcm_sha256);
        zlaf_free_decoded_audio(&verify_dec);
    } else {
        zlaf_free_decoded_audio(&verify_dec);
    }

    const uint64_t wav_input_bytes = pcm.size() + 44ULL;
    out_result->sample_rate = sample_rate;
    out_result->channels = channels;
    out_result->sample_width = sample_width;
    out_result->num_frames = num_frames;
    out_result->audio_duration_sec = static_cast<double>(num_frames) / static_cast<double>(sample_rate);
    out_result->pcm_bytes = pcm.size();
    out_result->input_bytes = wav_input_bytes;
    out_result->output_bytes = encoded_len;
    out_result->elapsed_sec = elapsed;
    out_result->realtime_factor = out_result->audio_duration_sec / elapsed;
    out_result->lossless_verified = verified ? 1 : 0;
    out_result->passed = verified ? 1 : 0;
    out_result->budget = estats.budget;
    copy_cstr(out_result->effective_profile, sizeof(out_result->effective_profile), estats.effective_profile);

    zlaf_compute_benchmark_score(
        wav_input_bytes,
        encoded_len,
        pcm.size(),
        elapsed,
        verified ? 1 : 0,
        &out_result->score,
        &out_result->score_unrounded,
        &out_result->speed_subscore,
        &out_result->compression_subscore,
        &out_result->throughput_mib_s,
        &out_result->compression_ratio
    );
    out_result->space_savings_pct = (1.0 - (static_cast<double>(encoded_len) / static_cast<double>(wav_input_bytes))) * 100.0;

    if (!verified) {
        copy_cstr(out_result->error_message, sizeof(out_result->error_message),
                  "Lossless SHA-256 verification failed during benchmark round-trip.");
        return ZLAF_ERR_VERIFY_FAILED;
    }

    char log_buf[4096];
    std::snprintf(
        log_buf, sizeof(log_buf),
        "=== 7ZLAF Native C++23 Encoder Benchmark (%s) ===\n"
        "Source:          %s (%.2f s, %u Hz, %u-bit, %u ch)\n"
        "Encoder Mode:    %s [profile=%s]\n"
        "Worker Budget:   target=%d -> effective=%d (logical=%d via %s, affinity=%d%s)\n"
        "Sizes:           %llu B WAV (%llu B PCM) -> %llu B .7ZLAF (%.2fx, %.2f%% savings)\n"
        "Throughput:      %.2f MiB/s PCM (%.1fx real-time in %.3f s)\n"
        "SHA-256 Verify:  PASS (%s)\n"
        "Composite Score: %.2f / 10.00 (speed=%.3f, compression=%.3f)\n\n"
        "%s",
        zlaf_version_string(),
        out_result->input_source_label,
        out_result->audio_duration_sec,
        sample_rate,
        static_cast<unsigned>(sample_width * 8),
        static_cast<unsigned>(channels),
        out_result->backend_label,
        out_result->effective_profile,
        out_result->budget.target_workers,
        out_result->budget.effective_workers,
        out_result->budget.logical_cpus,
        out_result->budget.logical_source,
        out_result->budget.affinity_cpus,
        out_result->budget.clamped ? ", CLAMPED" : "",
        static_cast<unsigned long long>(wav_input_bytes),
        static_cast<unsigned long long>(pcm.size()),
        static_cast<unsigned long long>(encoded_len),
        out_result->compression_ratio,
        out_result->space_savings_pct,
        out_result->throughput_mib_s,
        out_result->realtime_factor,
        out_result->elapsed_sec,
        out_result->pcm_sha256,
        out_result->score,
        out_result->speed_subscore,
        out_result->compression_subscore,
        out_result->disclosure
    );
    copy_cstr(out_result->raw_log, sizeof(out_result->raw_log), log_buf);
    return ZLAF_OK;
}

} // extern "C"
