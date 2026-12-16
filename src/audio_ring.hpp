#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace zlaf {

// Lock-free Single-Producer Single-Consumer (SPSC) byte ring buffer for real-time audio callbacks.
// Uses monotonically increasing read/write cursors modulo a power-of-two capacity so full capacity is usable
// with zero mutexes on the real-time render thread.
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4324) // Intentional cache-line padding to prevent false sharing
#endif

class SpscByteRing {
public:
    explicit SpscByteRing(size_t requested_capacity) {
        size_t cap = 64;
        while (cap < requested_capacity) {
            if (cap > (SIZE_MAX >> 1)) {
                cap = requested_capacity;
                break;
            }
            cap <<= 1;
        }
        mask_ = cap - 1;
        buf_.resize(cap, 0);
    }

    size_t capacity() const noexcept {
        return buf_.size();
    }

    // Must ONLY be called by the consumer thread while a consumer is active
    // (or when no concurrent consumer thread is running), because clear() mutates read_pos_.
    void clear() noexcept {
        const size_t w = write_pos_.load(std::memory_order_acquire);
        read_pos_.store(w, std::memory_order_release);
    }

    size_t available_read() const noexcept {
        const size_t w = write_pos_.load(std::memory_order_acquire);
        const size_t r = read_pos_.load(std::memory_order_acquire);
        return w - r;
    }

    size_t available_write() const noexcept {
        return buf_.size() - available_read();
    }

    size_t write(const uint8_t *src, size_t len) noexcept {
        if (src == nullptr || len == 0) {
            return 0;
        }
        const size_t w = write_pos_.load(std::memory_order_relaxed);
        const size_t r = read_pos_.load(std::memory_order_acquire);
        const size_t free_space = buf_.size() - (w - r);
        const size_t to_write = std::min(len, free_space);
        if (to_write == 0) {
            return 0;
        }

        const size_t idx = w & mask_;
        const size_t first = std::min(to_write, buf_.size() - idx);
        std::memcpy(buf_.data() + idx, src, first);
        if (to_write > first) {
            std::memcpy(buf_.data(), src + first, to_write - first);
        }
        write_pos_.store(w + to_write, std::memory_order_release);
        return to_write;
    }

    size_t read(uint8_t *dst, size_t max_len) noexcept {
        if (dst == nullptr || max_len == 0) {
            return 0;
        }
        const size_t r = read_pos_.load(std::memory_order_relaxed);
        const size_t w = write_pos_.load(std::memory_order_acquire);
        const size_t avail = w - r;
        const size_t to_read = std::min(max_len, avail);
        if (to_read == 0) {
            return 0;
        }

        const size_t idx = r & mask_;
        const size_t first = std::min(to_read, buf_.size() - idx);
        std::memcpy(dst, buf_.data() + idx, first);
        if (to_read > first) {
            std::memcpy(dst + first, buf_.data(), to_read - first);
        }
        read_pos_.store(r + to_read, std::memory_order_release);
        return to_read;
    }

private:
    size_t mask_{0};
    std::vector<uint8_t> buf_;
    alignas(64) std::atomic<size_t> write_pos_{0};
    alignas(64) std::atomic<size_t> read_pos_{0};
};

#ifdef _MSC_VER
#pragma warning(pop)
#endif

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
);

} // namespace zlaf
