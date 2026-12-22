#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace zlaf::flac {

struct FlacStreamInfo {
    uint16_t min_block_size = 0;
    uint16_t max_block_size = 0;
    uint32_t min_frame_size = 0;
    uint32_t max_frame_size = 0;
    uint32_t sample_rate = 0;
    uint8_t channels = 0;
    uint8_t bits_per_sample = 0;
    uint64_t total_samples = 0;
    uint8_t md5[16]{};
};

struct FlacSeekPoint {
    uint64_t sample_number = 0;
    uint64_t stream_offset = 0; // relative to first frame
    uint16_t num_samples = 0;
};

struct FlacDecoded {
    FlacStreamInfo info;
    uint16_t sample_width = 2; // bytes per sample (16->2, 24->3, 32->4)
    std::vector<uint8_t> pcm;  // Interleaved signed LE integer PCM
    std::string title;
    std::string artist;
    std::string album;
    std::string album_artist;
    std::string date;
    std::string genre;
    std::string track_number;
    std::string isrc;
    std::vector<uint8_t> artwork_bytes;
    std::string artwork_mime;
};

/* Probe FLAC metadata blocks without decoding audio frames. */
int probe_file(const std::filesystem::path &path, FlacStreamInfo &out_info);

/* Decode full or sliced [start_frame, start_frame + frame_count) PCM from FLAC (RFC 9639).
 * Supports 1..8 channels, 8/16/24/32-bit, CONSTANT/VERBATIM/FIXED/LPC, Rice/Rice2,
 * all stereo decorrelation modes, Vorbis comments, PICTURE, and SEEKTABLE positional seek. */
int decode_file(
    const std::filesystem::path &path,
    uint64_t start_frame,
    uint64_t frame_count, // 0 = through end
    FlacDecoded &out,
    volatile int *cancel_flag = nullptr,
    std::string *err_out = nullptr
);

} // namespace zlaf::flac
