#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace zlaf {

int xz_decompress(
    const uint8_t *src,
    size_t src_len,
    std::vector<uint8_t> &dst,
    volatile int *cancel_flag = nullptr
);

int xz_compress_bounded(
    const uint8_t *src,
    size_t src_len,
    uint32_t preset,
    uint32_t nice_len,
    uint32_t depth,
    uint32_t max_dict,
    uint32_t lc,
    uint32_t lp,
    uint32_t pb,
    uint32_t delta_dist,
    std::vector<uint8_t> &dst,
    volatile int *cancel_flag = nullptr
);

} // namespace zlaf
