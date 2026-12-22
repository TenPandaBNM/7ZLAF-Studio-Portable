#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace zlaf::v6 {

inline constexpr uint8_t kChunkMagic[4] = {'Z', 'C', 'K', 0x06};
inline constexpr size_t kChunkHeaderSize = 16;
inline constexpr uint32_t kMaxChunkFrames = 262144u;
inline constexpr uint32_t kDefaultChunkFrames = 65536u;
inline constexpr uint32_t kMaxInnerBytes = 16u * 1024u * 1024u;

struct ChunkEncodeOptions {
    uint8_t channels = 2;
    uint8_t bit_depth = 16;         // 8, 16, 24, 32
    uint32_t num_frames = 0;
    uint8_t decorr_mode = 0xFF;     // 0xFF = auto-select best (for ch==2)
    uint8_t sub_mode = 0xFF;        // 0xFF = auto-select smallest
    uint8_t use_lms = 1;            // 0 or 1
    uint16_t part_size = 256;       // >= 16
    int32_t comp_flags = -1;        // -1 = auto, 0 = raw, 1 = force XZ
    int32_t compression_level = 6;  // 0..9
};

struct DecodedChunk {
    uint32_t frame_count = 0;
    uint8_t channels = 0;
    uint8_t bit_depth = 0;
    uint8_t decorr_mode = 0;
    uint8_t comp_flags = 0;
    std::vector<uint8_t> pcm;       // Interleaved LE PCM (8-bit unsigned [0..255], 16/24/32 signed LE)
};

int encode_chunk(
    const uint8_t *pcm_interleaved,
    size_t pcm_len,
    const ChunkEncodeOptions &opts,
    std::vector<uint8_t> &out_chunk,
    volatile int *cancel_flag = nullptr
);

int decode_chunk(
    const uint8_t *chunk_data,
    size_t chunk_len,
    DecodedChunk &out,
    volatile int *cancel_flag = nullptr
);

} // namespace zlaf::v6
