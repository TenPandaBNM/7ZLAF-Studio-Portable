#pragma once

/* Bounded codec shim over libbamboozmr (pandaco rev.3) — see xz_codec.cpp
 * for the full mapping table. Names are kept (xz_*) for call-site stability:
 *   xz_compress_bounded() writes native BZMR streams (v8 is BZMR-only);
 *   xz_decompress() decodes BZMR and legacy XZ (pandaco_detect_format
 *   dispatches internally; the container version governs, never the payload).
 * `depth` is accepted and ignored (SDK bt4 has no depth knob). Encode
 * memlimit is always the pandaco default (256 MiB); the 64 MiB art cap is a
 * DECODE-side limit only. */

#include <cstddef>
#include <cstdint>
#include <vector>

namespace zlaf {

inline constexpr uint64_t kDefaultXzMemLimitBytes = 256ull * 1024ull * 1024ull;
/* Default per-blob output cap; whole-track legacy v1-v4 decoders pass their RAM-budget-validated PCM/plane size. */
inline constexpr size_t   kDefaultXzMaxOutputBytes = 1024ull * 1024ull * 1024ull;
inline constexpr uint64_t kArtXzMemLimitBytes = 64ull * 1024ull * 1024ull;
inline constexpr size_t   kArtXzMaxOutputBytes = 64ull * 1024ull * 1024ull;

int xz_decompress(
    const uint8_t *src,
    size_t src_len,
    std::vector<uint8_t> &dst,
    volatile int *cancel_flag = nullptr,
    uint64_t memlimit_bytes = kDefaultXzMemLimitBytes,
    size_t max_output_bytes = kDefaultXzMaxOutputBytes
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
