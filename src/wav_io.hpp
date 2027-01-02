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

/** Read fmt/data headers only; supports both RIFF WAV and RF64 (ds64) transparently. */
int probe_riff_wav_pcm(const std::filesystem::path &path, WavPcmData &out);

int read_riff_wav_pcm(const std::filesystem::path &path, WavPcmData &out);

/* Read a bounded slice of PCM frames [start_frame, start_frame + frame_count) from RIFF WAV or RF64. */
int read_riff_wav_pcm_slice(
    const std::filesystem::path &path,
    uint64_t start_frame,
    uint64_t frame_count,
    WavPcmData &out
);

/* Transparently upgrades to RF64 (ds64) when pcm_len > 0xFFFFFF00ULL or force_rf64 is true. */
int write_riff_wav_pcm(
    const std::filesystem::path &path,
    uint16_t channels,
    uint16_t sample_width,
    uint32_t sample_rate,
    const uint8_t *pcm,
    size_t pcm_len,
    bool force_rf64 = false
);

/* Helper to write a 44-byte RIFF or 80-byte RF64 header to an open stream. */
int write_wav_or_rf64_header(
    uint8_t *out_hdr,
    size_t hdr_cap,
    size_t &out_hdr_len,
    uint16_t channels,
    uint16_t sample_width,
    uint32_t sample_rate,
    uint64_t data_bytes,
    bool force_rf64 = false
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
        /* Unsigned-domain add: identical low byte for every int64 value,
         * without the UB of (val + 128) for crafted near-extreme inputs. */
        dst[0] = static_cast<uint8_t>(static_cast<uint64_t>(val) + 128u);
    } else if (sw == 4) {
        uint32_t u = static_cast<uint32_t>(static_cast<int32_t>(val));
        dst[0] = static_cast<uint8_t>(u & 0xFFu);
        dst[1] = static_cast<uint8_t>((u >> 8) & 0xFFu);
        dst[2] = static_cast<uint8_t>((u >> 16) & 0xFFu);
        dst[3] = static_cast<uint8_t>((u >> 24) & 0xFFu);
    }
}

} // namespace zlaf
