#include "audio_ring.hpp"
#include "zlaf/zlaf_core.h"

#include <cstring>
#include <limits>
#include <new>

namespace {

inline bool checked_mul_size(size_t a, size_t b, size_t &out) noexcept {
    if (a == 0 || b == 0) {
        out = 0;
        return true;
    }
    if (a > std::numeric_limits<size_t>::max() / b) {
        out = 0;
        return false;
    }
    out = a * b;
    return true;
}

} // namespace

struct zlaf_audio_ring_s {
    zlaf::SpscByteRing ring;
    explicit zlaf_audio_ring_s(size_t cap) : ring(cap) {}
};

extern "C" {

ZLAF_API int zlaf_audio_ring_create(size_t capacity_bytes, zlaf_audio_ring_t **out_ring) {
    if (out_ring == nullptr || capacity_bytes == 0) {
        return ZLAF_ERR_INVALID_ARG;
    }
    *out_ring = nullptr;
    if (capacity_bytes > (std::numeric_limits<size_t>::max() >> 1)) {
        return ZLAF_ERR_OOM;
    }
    auto *obj = new (std::nothrow) zlaf_audio_ring_s(capacity_bytes);
    if (obj == nullptr) {
        return ZLAF_ERR_OOM;
    }
    *out_ring = obj;
    return ZLAF_OK;
}

ZLAF_API void zlaf_audio_ring_destroy(zlaf_audio_ring_t *ring) {
    delete ring;
}

ZLAF_API void zlaf_audio_ring_clear(zlaf_audio_ring_t *ring) {
    if (ring != nullptr) {
        ring->ring.clear();
    }
}

ZLAF_API size_t zlaf_audio_ring_available_read(const zlaf_audio_ring_t *ring) {
    return ring != nullptr ? ring->ring.available_read() : 0;
}

ZLAF_API size_t zlaf_audio_ring_available_write(const zlaf_audio_ring_t *ring) {
    return ring != nullptr ? ring->ring.available_write() : 0;
}

ZLAF_API size_t zlaf_audio_ring_write(zlaf_audio_ring_t *ring, const uint8_t *data, size_t len) {
    return ring != nullptr ? ring->ring.write(data, len) : 0;
}

ZLAF_API size_t zlaf_audio_ring_read(zlaf_audio_ring_t *ring, uint8_t *out_data, size_t max_len) {
    return ring != nullptr ? ring->ring.read(out_data, max_len) : 0;
}

ZLAF_API int zlaf_stage_bitperfect_pcm(
    const uint8_t *in_pcm,
    size_t in_frames,
    uint16_t in_channels,
    uint16_t in_sample_width,
    uint16_t out_channels,
    uint16_t out_container_bytes,
    uint16_t out_valid_bits,
    uint8_t *out_pcm,
    size_t out_cap_bytes,
    size_t *out_written_bytes
) {
    return zlaf::stage_bitperfect_pcm_ex(
        in_pcm,
        in_frames,
        in_channels,
        in_sample_width,
        out_channels,
        out_container_bytes,
        out_valid_bits,
        false,
        out_pcm,
        out_cap_bytes,
        out_written_bytes
    );
}

} // extern "C"

namespace zlaf {

int stage_bitperfect_pcm_ex(
    const uint8_t *in_pcm,
    size_t in_frames,
    uint16_t in_channels,
    uint16_t in_sample_width,
    uint16_t out_channels,
    uint16_t out_container_bytes,
    uint16_t out_valid_bits,
    bool lsb_aligned_24in32,
    uint8_t *out_pcm,
    size_t out_cap_bytes,
    size_t *out_written_bytes
) {
    if (out_written_bytes != nullptr) {
        *out_written_bytes = 0;
    }
    if (in_channels == 0 || out_channels < in_channels) {
        return ZLAF_ERR_UNSUPPORTED;
    }
    if (in_sample_width < 1 || in_sample_width > 4) {
        return ZLAF_ERR_INVALID_ARG;
    }
    if (out_container_bytes != 2 && out_container_bytes != 3 && out_container_bytes != 4) {
        return ZLAF_ERR_UNSUPPORTED;
    }
    const uint16_t required_bits = static_cast<uint16_t>((in_sample_width == 1) ? 16 : (in_sample_width * 8));
    if (out_valid_bits < required_bits || out_valid_bits > out_container_bytes * 8) {
        return ZLAF_ERR_UNSUPPORTED;
    }
    if (in_sample_width == 3 && out_container_bytes < 3) {
        return ZLAF_ERR_UNSUPPORTED;
    }
    if (in_sample_width == 4 && out_container_bytes < 4) {
        return ZLAF_ERR_UNSUPPORTED;
    }

    if (in_frames == 0) {
        return ZLAF_OK;
    }
    const size_t in_frame_stride = static_cast<size_t>(in_channels) * static_cast<size_t>(in_sample_width);
    const size_t out_frame_stride = static_cast<size_t>(out_channels) * static_cast<size_t>(out_container_bytes);
    size_t in_needed = 0;
    size_t needed = 0;
    if (!checked_mul_size(in_frames, in_frame_stride, in_needed) ||
        !checked_mul_size(in_frames, out_frame_stride, needed)) {
        return ZLAF_ERR_INVALID_ARG;
    }
    if (in_pcm == nullptr || out_pcm == nullptr || out_cap_bytes < needed) {
        return ZLAF_ERR_INVALID_ARG;
    }

    const bool use_lsb24 = lsb_aligned_24in32 && out_container_bytes == 4 && out_valid_bits == 24 && in_sample_width <= 3;

    // Fast exact pass-through when channel count and container width are identical (16-in-16, 24-in-24, 32-in-32).
    if (!use_lsb24 && in_channels == out_channels && in_sample_width == out_container_bytes && in_sample_width >= 2) {
        std::memcpy(out_pcm, in_pcm, needed);
        if (out_written_bytes != nullptr) {
            *out_written_bytes = needed;
        }
        return ZLAF_OK;
    }

    // Zero-fill first if padding extra hardware channels.
    if (out_channels > in_channels) {
        std::memset(out_pcm, 0, needed);
    }

    for (size_t f = 0; f < in_frames; ++f) {
        const uint8_t *src_row = in_pcm + f * in_frame_stride;
        uint8_t *dst_row = out_pcm + f * out_frame_stride;
        for (uint16_t c = 0; c < in_channels; ++c) {
            const uint8_t *s = src_row + static_cast<size_t>(c) * static_cast<size_t>(in_sample_width);
            uint8_t *d = dst_row + static_cast<size_t>(c) * static_cast<size_t>(out_container_bytes);

            if (in_sample_width == 1) {
                // Signed 8-bit -> MSB-aligned signed 16/24/32-bit LE (or LSB-aligned 24-in-32 for ALSA S24_LE)
                const uint8_t hi = s[0];
                if (out_container_bytes == 2) {
                    d[0] = 0;
                    d[1] = hi;
                } else if (out_container_bytes == 3) {
                    d[0] = 0;
                    d[1] = 0;
                    d[2] = hi;
                } else if (use_lsb24) {
                    d[0] = 0;
                    d[1] = 0;
                    d[2] = hi;
                    d[3] = 0;
                } else {
                    d[0] = 0;
                    d[1] = 0;
                    d[2] = 0;
                    d[3] = hi;
                }
            } else if (in_sample_width == 2) {
                if (out_container_bytes == 2) {
                    d[0] = s[0];
                    d[1] = s[1];
                } else if (out_container_bytes == 3) {
                    d[0] = 0;
                    d[1] = s[0];
                    d[2] = s[1];
                } else if (use_lsb24) {
                    d[0] = 0;
                    d[1] = s[0];
                    d[2] = s[1];
                    d[3] = 0;
                } else {
                    d[0] = 0;
                    d[1] = 0;
                    d[2] = s[0];
                    d[3] = s[1];
                }
            } else if (in_sample_width == 3) {
                if (out_container_bytes == 3) {
                    d[0] = s[0];
                    d[1] = s[1];
                    d[2] = s[2];
                } else if (use_lsb24) {
                    // ALSA SND_PCM_FORMAT_S24_LE: 24-bit signed sample in low 3 bytes (bits 0..23), top byte 0
                    d[0] = s[0];
                    d[1] = s[1];
                    d[2] = s[2];
                    d[3] = 0;
                } else {
                    // 24-in-32 MSB-aligned (WASAPI WAVEFORMATEXTENSIBLE / ALSA S32_LE)
                    d[0] = 0;
                    d[1] = s[0];
                    d[2] = s[1];
                    d[3] = s[2];
                }
            } else {
                d[0] = s[0];
                d[1] = s[1];
                d[2] = s[2];
                d[3] = s[3];
            }
        }
    }

    if (out_written_bytes != nullptr) {
        *out_written_bytes = needed;
    }
    return ZLAF_OK;
}

} // namespace zlaf
