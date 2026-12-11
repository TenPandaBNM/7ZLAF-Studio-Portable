#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <vector>

namespace zlaf {

struct WavPcmData {
    uint16_t channels = 0;
    uint16_t sample_width = 0;
    uint32_t sample_rate = 0;
    uint64_t num_frames = 0;
    std::vector<uint8_t> pcm;
};

/** Read fmt/data headers only; does not load PCM samples (for RAM budget checks). */
int probe_riff_wav_pcm(const std::filesystem::path &path, WavPcmData &out);

int read_riff_wav_pcm(const std::filesystem::path &path, WavPcmData &out);

int write_riff_wav_pcm(
    const std::filesystem::path &path,
    uint16_t channels,
    uint16_t sample_width,
    uint32_t sample_rate,
    const uint8_t *pcm,
    size_t pcm_len
);

void pcm_bytes_to_int64_interleaved(
    const uint8_t *pcm,
    uint64_t num_frames,
    uint16_t channels,
    uint16_t sample_width,
    std::vector<int64_t> &out
);

inline void write_one_pcm_sample(uint8_t *dst, int64_t val, int sw) noexcept {
    if (sw == 2) {
        uint16_t u = static_cast<uint16_t>(static_cast<int16_t>(val));
        dst[0] = static_cast<uint8_t>(u & 0xFFu);
        dst[1] = static_cast<uint8_t>((u >> 8) & 0xFFu);
    } else if (sw == 3) {
        uint32_t u = static_cast<uint32_t>(val);
        dst[0] = static_cast<uint8_t>(u & 0xFFu);
        dst[1] = static_cast<uint8_t>((u >> 8) & 0xFFu);
        dst[2] = static_cast<uint8_t>((u >> 16) & 0xFFu);
    } else if (sw == 1) {
        dst[0] = static_cast<uint8_t>(val + 128);
    } else if (sw == 4) {
        uint32_t u = static_cast<uint32_t>(static_cast<int32_t>(val));
        dst[0] = static_cast<uint8_t>(u & 0xFFu);
        dst[1] = static_cast<uint8_t>((u >> 8) & 0xFFu);
        dst[2] = static_cast<uint8_t>((u >> 16) & 0xFFu);
        dst[3] = static_cast<uint8_t>((u >> 24) & 0xFFu);
    }
}

} // namespace zlaf
