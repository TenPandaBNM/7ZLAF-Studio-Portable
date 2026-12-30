#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace zlaf::aiff {

struct AiffInfo {
    uint16_t channels = 0;
    uint16_t bits_per_sample = 0;
    uint16_t sample_width = 0; // output decoded PCM bytes per sample (1, 2, 3, 4)
    uint32_t sample_rate = 0;
    uint64_t num_frames = 0;
    double duration_sec = 0.0;
    bool is_aifc = false;
    char compression[5] = {'N', 'O', 'N', 'E', '\0'};
    uint64_t ssnd_data_offset = 0; // byte offset in file to first audio byte
    uint64_t ssnd_data_bytes = 0;  // available bytes from ssnd_data_offset
    uint64_t id3_offset = 0;       // 0 if absent
    uint64_t id3_size = 0;
    std::string title;
    std::string artist;
};

/* Check whether the file starts with a valid FORM/AIFF or FORM/AIFC header. */
bool is_aiff_file(const std::filesystem::path &path) noexcept;

/* Fast header-only probe (skips SSND payload; never loads audio samples into RAM). */
int probe_file(const std::filesystem::path &path, AiffInfo &out_info, std::string *err_out = nullptr);

/* Decode AIFF/AIFC audio frames directly into a single malloc()-allocated signed LE PCM buffer.
 * Enforces zlaf_decoder_check_ram_budget() before allocation. Caller frees *out_pcm with std::free().
 * Note: 8-bit AIFF is already signed int8_t (matching internal engine convention).
 * fl32/fl64 IEEE floats are converted to 32-bit signed LE PCM. */
int decode_file(
    const std::filesystem::path &path,
    volatile int *cancel_flag,
    AiffInfo &out_info,
    uint8_t **out_pcm,
    size_t *out_pcm_len,
    std::string *err_out = nullptr
);

} // namespace zlaf::aiff
