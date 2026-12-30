#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>

namespace zlaf::ogg {

enum class Codec {
    Unknown = 0,
    Vorbis = 1,
    Opus = 2,
    Flac = 3,
};

struct OggInfo {
    Codec codec = Codec::Unknown;
    uint16_t channels = 0;
    uint16_t sample_width = 2; // 16-bit signed LE PCM output
    uint32_t sample_rate = 0;  // 48000 for Opus, native rate for Vorbis
    uint32_t orig_sample_rate = 0;
    uint64_t num_frames = 0;
    double duration_sec = 0.0;
};

/* Inspect first Ogg page to detect Vorbis / Opus / FLAC stream. */
Codec sniff_codec(const std::filesystem::path &path) noexcept;

/* Fast header+tail probe (reads header pages + final 64 KB for granule_pos). */
int probe_file(const std::filesystem::path &path, OggInfo &out_info, std::string *err_out = nullptr);

/* Decode Ogg Vorbis (stb_vorbis, MIT/Unlicense) or Ogg Opus (libopus, BSD-3-Clause)
 * directly into a single malloc()-allocated interleaved 16-bit signed LE PCM buffer.
 * Enforces zlaf_decoder_check_ram_budget(). Caller frees *out_pcm with std::free(). */
int decode_file(
    const std::filesystem::path &path,
    volatile int *cancel_flag,
    OggInfo &out_info,
    uint8_t **out_pcm,
    size_t *out_pcm_len,
    std::string *err_out = nullptr
);

} // namespace zlaf::ogg
