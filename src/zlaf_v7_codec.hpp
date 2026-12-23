#pragma once

#include "zlaf/zlaf_v7.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace zlaf::v5_kernel {

struct ProfileSpec {
    const char *name = "Fast";
    int profile_id = ZLAF_V7_PROFILE_FAST;
    int super_block = 8192;
    int min_block = 2048;
    int max_order = 36;
    int cross_radius = 6;
    bool use_lms = true;
    int part_size = 256;
    std::array<int, 3> cand_part_sizes = {128, 256, 512};
    uint32_t preset = 6u;
    uint32_t nice_len = 160u;
    uint32_t depth = 0u;
    uint32_t max_dict = 4u * 1024u * 1024u;
    uint32_t art_max_dict = 1u * 1024u * 1024u;
    bool test_rem_lzma = true;
};

struct EncodedStats {
    std::string winner_entropy;
    double avg_lpc_order = 0.0;
    double cross_channel_pct = 0.0;
    double lms_pct = 0.0;
    size_t num_orders = 0;
    size_t cross_cnt = 0;
    size_t lms_cnt = 0;
};

struct EncodedPayload {
    uint32_t num_blocks = 0;
    uint16_t part_size = 256;
    uint8_t entropy_mode = 0;
    uint8_t cross_radius = 0;
    uint8_t flags_byte = 0;
    std::array<std::vector<uint8_t>, 6> blobs;
    EncodedStats stats;
};

const ProfileSpec &get_profile_spec(int profile_id) noexcept;
const ProfileSpec &get_profile_spec_by_name(const char *name) noexcept;

/* Full Cov-LPC-36/48/64 + Cross-FIR + Sign-LMS + calibrated Nibble/Crumb-Rice
 * + Byte-Planes + bounded LZMA2 encoder kernel shared by V5 and V7 ZCK\x07.
 * dict_cap_bytes == 0 uses cfg.max_dict (exact V5 behaviour).
 * dict_cap_bytes > 0 clamps LZMA2 dict to clamp(min(target_dict, dict_cap_bytes), 4096, cfg.max_dict). */
int encode_pcm_core(
    const int64_t *samples,
    size_t num_frames,
    uint16_t channels,
    uint16_t sample_width,
    const ProfileSpec &cfg,
    uint32_t dict_cap_bytes,
    int32_t workers,
    EncodedPayload &out,
    volatile int *cancel_flag = nullptr
);

/* Decompress 7ZART v1/v2/v3 payload (shared helper). */
int decompress_7zart_payload(
    const uint8_t *stored,
    size_t stored_len,
    std::vector<uint8_t> &out,
    volatile int *cancel_flag = nullptr
);

/* Encode raw artwork image to 7ZART-LZMA2 (or raw if smaller). */
int encode_7zart_payload(
    const uint8_t *raw_art,
    size_t raw_len,
    uint32_t art_max_dict,
    std::vector<uint8_t> &out_stored,
    std::string &out_codec,
    volatile int *cancel_flag = nullptr
);

} // namespace zlaf::v5_kernel

namespace zlaf::v7 {

inline constexpr uint8_t kFileMagic[6] = {'7', 'Z', 'L', 'A', 'F', 0x07};
inline constexpr uint8_t kChunkMagic[4] = {'Z', 'C', 'K', 0x07};
inline constexpr size_t kHeaderSize = ZLAF_V7_HEADER_SIZE;
inline constexpr size_t kSeekEntrySize = ZLAF_V7_SEEK_ENTRY_SIZE;
inline constexpr size_t kChunkHeaderSize = ZLAF_V7_CHUNK_HEADER_SIZE;

struct ChunkEncodeStats {
    double order_sum = 0.0;
    size_t num_orders = 0;
    size_t cross_cnt = 0;
    size_t lms_cnt = 0;
    size_t num_blocks = 0;
};

struct DecodedChunk {
    uint32_t sample_rate = 0;
    uint16_t channels = 0;
    uint16_t sample_width = 0;
    uint32_t frame_count = 0;
    uint8_t profile_id = 0;
    std::vector<uint8_t> pcm; // 8-bit unsigned [0..255], 16/24/32 signed LE
};

/* Encode a single independently decodable ZCK\x07 chunk.
 * All predictor, cross-FIR, LMS, Rice, and LZMA2 state is strictly local. */
int encode_chunk(
    const uint8_t *pcm_interleaved,
    size_t pcm_len,
    uint32_t sample_rate,
    uint16_t channels,
    uint16_t sample_width,
    int profile_id,
    int32_t inner_workers,
    std::vector<uint8_t> &out_chunk,
    ChunkEncodeStats *out_stats = nullptr,
    volatile int *cancel_flag = nullptr
);

/* Decode a single independently decodable ZCK\x07 chunk with runtime-dispatched
 * SSE4.1 / AVX2 synthesis kernels (bit-identical to scalar C++23 fallback). */
int decode_chunk(
    const uint8_t *chunk_data,
    size_t chunk_len,
    DecodedChunk &out,
    volatile int *cancel_flag = nullptr
);

/* Quick metadata inspection without decoding audio. */
bool peek_chunk_header(
    const uint8_t *chunk_data,
    size_t chunk_len,
    uint32_t &out_sample_rate,
    uint16_t &out_channels,
    uint16_t &out_bit_depth,
    uint32_t &out_frames,
    uint8_t &out_profile_id
) noexcept;

/* Compute chunk size in frames for a given sample rate and duration in ms. */
inline uint32_t chunk_frames_for_ms(uint32_t sample_rate, uint32_t chunk_ms) noexcept {
    if (sample_rate == 0) return 0;
    if (chunk_ms == 0) chunk_ms = ZLAF_V7_DEFAULT_CHUNK_MS;
    if (chunk_ms < ZLAF_V7_MIN_CHUNK_MS) chunk_ms = ZLAF_V7_MIN_CHUNK_MS;
    if (chunk_ms > ZLAF_V7_MAX_CHUNK_MS) chunk_ms = ZLAF_V7_MAX_CHUNK_MS;
    const uint64_t f = (static_cast<uint64_t>(sample_rate) * static_cast<uint64_t>(chunk_ms) + 500ULL) / 1000ULL;
    if (f == 0) return 1u;
    if (f > ZLAF_V7_MAX_CHUNK_FRAMES) return ZLAF_V7_MAX_CHUNK_FRAMES;
    return static_cast<uint32_t>(f);
}

/* Effective worker core count respecting OS affinity where available. */
int32_t detect_effective_cores() noexcept;

/* IEEE CRC-32 helper (implemented in zlaf_album_container.cpp). */
inline uint32_t crc32(const uint8_t *data, size_t len) noexcept {
    return zlaf_crc32_ieee(data, len);
}

} // namespace zlaf::v7
