#include "zlaf_v7_codec.hpp"

#include "thread_pool.hpp"
#include "wav_io.hpp"
#include "xz_codec.hpp"

#include <algorithm>
#include <atomic>
#include <bit>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__linux__)
#include <sched.h>
#endif

#if defined(__x86_64__) || defined(_M_X64)
#define ZLAF_V7_X86_64 1
#if defined(_MSC_VER)
#include <immintrin.h>
#include <intrin.h>
#elif defined(__GNUC__) || defined(__clang__)
#include <cpuid.h>
#include <immintrin.h>
#endif
#else
#define ZLAF_V7_X86_64 0
#endif

namespace {

inline uint16_t rd_u16_le(const uint8_t *p) noexcept {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}
inline int16_t rd_i16_le(const uint8_t *p) noexcept {
    return static_cast<int16_t>(rd_u16_le(p));
}
inline uint32_t rd_u32_le(const uint8_t *p) noexcept {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}
inline int32_t rd_i32_le(const uint8_t *p) noexcept {
    return static_cast<int32_t>(rd_u32_le(p));
}
inline uint64_t rd_u64_le(const uint8_t *p) noexcept {
    return static_cast<uint64_t>(rd_u32_le(p)) |
           (static_cast<uint64_t>(rd_u32_le(p + 4)) << 32);
}
inline int64_t rd_i64_le(const uint8_t *p) noexcept {
    return static_cast<int64_t>(rd_u64_le(p));
}

inline void put_u16_le(uint8_t *p, uint16_t v) noexcept {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
}
inline void put_u32_le(uint8_t *p, uint32_t v) noexcept {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

inline bool checked_mul_sz(uint64_t a, uint64_t b, size_t &out) noexcept {
    if (a == 0 || b == 0) {
        out = 0;
        return true;
    }
    const uint64_t mx = static_cast<uint64_t>(std::numeric_limits<size_t>::max());
    if (a > mx || b > mx || a > mx / b) {
        out = 0;
        return false;
    }
    out = static_cast<size_t>(a * b);
    return true;
}

inline bool checked_add_sz(size_t a, size_t b, size_t &out) noexcept {
    if (a > std::numeric_limits<size_t>::max() - b) {
        out = 0;
        return false;
    }
    out = a + b;
    return true;
}

inline bool fits_int32(int64_t v) noexcept {
    return v >= static_cast<int64_t>(INT32_MIN) && v <= static_cast<int64_t>(INT32_MAX);
}

/* =========================================================================
 * Runtime CPUID Feature Detection & SIMD Dispatch
 * ========================================================================= */
struct CpuSimdCaps {
    bool sse41 = false;
    bool avx2 = false;
};

#if ZLAF_V7_X86_64
inline uint64_t read_xcr0() noexcept {
#if defined(_MSC_VER)
    return _xgetbv(0);
#elif defined(__GNUC__) || defined(__clang__)
    uint32_t eax = 0, edx = 0;
    __asm__ __volatile__("xgetbv" : "=a"(eax), "=d"(edx) : "c"(0));
    return (static_cast<uint64_t>(edx) << 32) | eax;
#else
    return 0;
#endif
}

CpuSimdCaps detect_cpu_simd_caps() noexcept {
    CpuSimdCaps caps{};
#if defined(_MSC_VER)
    int info[4]{};
    __cpuid(info, 0);
    const int max_leaf = info[0];
    if (max_leaf >= 1) {
        __cpuid(info, 1);
        const bool has_sse41 = (info[2] & (1 << 19)) != 0;
        const bool has_osxsave = (info[2] & (1 << 27)) != 0;
        const bool has_avx = (info[2] & (1 << 28)) != 0;
        caps.sse41 = has_sse41;
        if (has_osxsave && has_avx && max_leaf >= 7) {
            const uint64_t xcr0 = read_xcr0();
            if ((xcr0 & 0x6ULL) == 0x6ULL) {
                __cpuidex(info, 7, 0);
                caps.avx2 = (info[1] & (1 << 5)) != 0;
            }
        }
    }
#elif defined(__GNUC__) || defined(__clang__)
    unsigned int eax = 0, ebx = 0, ecx = 0, edx = 0;
    const unsigned int max_leaf = __get_cpuid_max(0, nullptr);
    if (max_leaf >= 1 && __get_cpuid(1, &eax, &ebx, &ecx, &edx)) {
        const bool has_sse41 = (ecx & (1u << 19)) != 0;
        const bool has_osxsave = (ecx & (1u << 27)) != 0;
        const bool has_avx = (ecx & (1u << 28)) != 0;
        caps.sse41 = has_sse41;
        if (has_osxsave && has_avx && max_leaf >= 7 && __get_cpuid_count(7, 0, &eax, &ebx, &ecx, &edx)) {
            const uint64_t xcr0 = read_xcr0();
            if ((xcr0 & 0x6ULL) == 0x6ULL) {
                caps.avx2 = (ebx & (1u << 5)) != 0;
            }
        }
    }
#endif
    return caps;
}
#else
CpuSimdCaps detect_cpu_simd_caps() noexcept {
    return CpuSimdCaps{};
}
#endif

const CpuSimdCaps &get_hw_simd_caps() noexcept {
    static const CpuSimdCaps kCaps = detect_cpu_simd_caps();
    return kCaps;
}

std::atomic<int> g_simd_override{ZLAF_V7_SIMD_AUTO};

int active_simd_mode() noexcept {
    const auto &caps = get_hw_simd_caps();
    const int ov = g_simd_override.load(std::memory_order_relaxed);
    if (ov == ZLAF_V7_SIMD_SCALAR) return ZLAF_V7_SIMD_SCALAR;
    if (ov == ZLAF_V7_SIMD_SSE41) return caps.sse41 ? ZLAF_V7_SIMD_SSE41 : ZLAF_V7_SIMD_SCALAR;
    if (ov == ZLAF_V7_SIMD_AVX2) {
        if (caps.avx2) return ZLAF_V7_SIMD_AVX2;
        return caps.sse41 ? ZLAF_V7_SIMD_SSE41 : ZLAF_V7_SIMD_SCALAR;
    }
    if (caps.avx2) return ZLAF_V7_SIMD_AVX2;
    if (caps.sse41) return ZLAF_V7_SIMD_SSE41;
    return ZLAF_V7_SIMD_SCALAR;
}

/* =========================================================================
 * Scalar C++23 Reference Kernels
 * ========================================================================= */
inline int64_t dot_i16_i64_scalar(const int16_t *w, const int64_t *x, int len) noexcept {
    int64_t acc = 0;
    for (int i = 0; i < len; ++i) {
        acc += static_cast<int64_t>(w[i]) * x[i];
    }
    return acc;
}

void lms_decode_scalar(int64_t *buf, int n, int taps, int shift, int64_t *X, int8_t *SX) noexcept {
    int16_t w[64]{};
    std::memset(X, 0, static_cast<size_t>(taps) * sizeof(int64_t));
    std::memset(SX, 0, static_cast<size_t>(taps) * sizeof(int8_t));

    for (int t = 0; t < n; ++t) {
        const int64_t *xp = X + t;
        const int8_t *sxp = SX + t;
        int64_t pred = 0;
        for (int k = 0; k < taps; ++k) {
            pred += static_cast<int64_t>(w[k]) * xp[k];
        }
        const int64_t e_t = buf[t];
        const int64_t r_t = e_t + (pred >> shift);
        buf[t] = r_t;

        if (e_t > 0) {
            for (int k = 0; k < taps; ++k) {
                w[k] = std::clamp<int16_t>(static_cast<int16_t>(w[k] + static_cast<int16_t>(sxp[k])), -8192, 8192);
            }
        } else if (e_t < 0) {
            for (int k = 0; k < taps; ++k) {
                w[k] = std::clamp<int16_t>(static_cast<int16_t>(w[k] - static_cast<int16_t>(sxp[k])), -8192, 8192);
            }
        }
        X[taps + t] = r_t;
        SX[taps + t] = static_cast<int8_t>((r_t > 0) ? 1 : ((r_t < 0) ? -1 : 0));
    }
}

/* =========================================================================
 * SSE4.1 / AVX2 Bit-Exact Integer Synthesis Kernels (x86_64 only)
 * ========================================================================= */
#if ZLAF_V7_X86_64
#if defined(__GNUC__) || defined(__clang__)
#define ZLAF_TARGET_SSE41 __attribute__((target("sse4.1")))
#define ZLAF_TARGET_AVX2  __attribute__((target("avx2")))
#else
#define ZLAF_TARGET_SSE41
#define ZLAF_TARGET_AVX2
#endif

/* Exact 32x32->64 signed dot product using SSE4.1 (_mm_mul_epi32).
 * Zero overflow for all int16_t weights and int32_t samples up to 2^30 taps. */
ZLAF_TARGET_SSE41 int64_t dot_i16_i32_sse41(const int16_t *w, const int32_t *x, int len) noexcept {
    __m128i acc = _mm_setzero_si128();
    int i = 0;
    for (; i + 4 <= len; i += 4) {
        const __m128i w16 = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(w + i));
        const __m128i w32 = _mm_cvtepi16_epi32(w16);
        const __m128i x32 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(x + i));
        const __m128i p_even = _mm_mul_epi32(w32, x32);
        const __m128i p_odd = _mm_mul_epi32(_mm_srli_si128(w32, 4), _mm_srli_si128(x32, 4));
        acc = _mm_add_epi64(acc, p_even);
        acc = _mm_add_epi64(acc, p_odd);
    }
    alignas(16) int64_t lanes[2];
    _mm_storeu_si128(reinterpret_cast<__m128i *>(lanes), acc);
    int64_t sum = lanes[0] + lanes[1];
    for (; i < len; ++i) {
        sum += static_cast<int64_t>(w[i]) * static_cast<int64_t>(x[i]);
    }
    return sum;
}

/* Exact 32x32->64 signed dot product using AVX2 (_mm256_mul_epi32). */
ZLAF_TARGET_AVX2 int64_t dot_i16_i32_avx2(const int16_t *w, const int32_t *x, int len) noexcept {
    __m256i acc = _mm256_setzero_si256();
    int i = 0;
    for (; i + 8 <= len; i += 8) {
        const __m128i w16 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(w + i));
        const __m256i w32 = _mm256_cvtepi16_epi32(w16);
        const __m256i x32 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(x + i));
        const __m256i p_even = _mm256_mul_epi32(w32, x32);
        const __m256i p_odd = _mm256_mul_epi32(_mm256_srli_epi64(w32, 32), _mm256_srli_epi64(x32, 32));
        acc = _mm256_add_epi64(acc, p_even);
        acc = _mm256_add_epi64(acc, p_odd);
    }
    const __m128i lo = _mm256_castsi256_si128(acc);
    const __m128i hi = _mm256_extracti128_si256(acc, 1);
    const __m128i s2 = _mm_add_epi64(lo, hi);
    alignas(16) int64_t lanes[2];
    _mm_storeu_si128(reinterpret_cast<__m128i *>(lanes), s2);
    int64_t sum = lanes[0] + lanes[1];
    for (; i < len; ++i) {
        sum += static_cast<int64_t>(w[i]) * static_cast<int64_t>(x[i]);
    }
    return sum;
}

ZLAF_TARGET_SSE41 void lms_decode_sse41(
    int64_t *buf,
    int n,
    int taps,
    int shift,
    int32_t *X32,
    int8_t *SX,
    int64_t *X64
) noexcept {
    alignas(16) int16_t w[64]{};
    const __m128i vlo = _mm_set1_epi16(-8192);
    const __m128i vhi = _mm_set1_epi16(8192);
    std::memset(X32, 0, static_cast<size_t>(taps) * sizeof(int32_t));
    std::memset(SX, 0, static_cast<size_t>(taps) * sizeof(int8_t));

    for (int t = 0; t < n; ++t) {
        const int64_t pred = dot_i16_i32_sse41(w, X32 + t, taps);
        const int64_t e_t = buf[t];
        const int64_t r_t = e_t + (pred >> shift);
        buf[t] = r_t;

        if (!fits_int32(r_t)) {
            /* Seamless bit-exact fallback to int64_t scalar for remaining samples */
            for (int j = 0; j < taps; ++j) X64[t + j] = static_cast<int64_t>(X32[t + j]);
            if (e_t > 0) {
                for (int k = 0; k < taps; ++k) {
                    w[k] = std::clamp<int16_t>(static_cast<int16_t>(w[k] + static_cast<int16_t>(SX[t + k])), -8192, 8192);
                }
            } else if (e_t < 0) {
                for (int k = 0; k < taps; ++k) {
                    w[k] = std::clamp<int16_t>(static_cast<int16_t>(w[k] - static_cast<int16_t>(SX[t + k])), -8192, 8192);
                }
            }
            X64[taps + t] = r_t;
            SX[taps + t] = static_cast<int8_t>((r_t > 0) ? 1 : ((r_t < 0) ? -1 : 0));
            for (int tt = t + 1; tt < n; ++tt) {
                int64_t p64 = dot_i16_i64_scalar(w, X64 + tt, taps);
                int64_t et = buf[tt];
                int64_t rt = et + (p64 >> shift);
                buf[tt] = rt;
                if (et > 0) {
                    for (int k = 0; k < taps; ++k) {
                        w[k] = std::clamp<int16_t>(static_cast<int16_t>(w[k] + static_cast<int16_t>(SX[tt + k])), -8192, 8192);
                    }
                } else if (et < 0) {
                    for (int k = 0; k < taps; ++k) {
                        w[k] = std::clamp<int16_t>(static_cast<int16_t>(w[k] - static_cast<int16_t>(SX[tt + k])), -8192, 8192);
                    }
                }
                X64[taps + tt] = rt;
                SX[taps + tt] = static_cast<int8_t>((rt > 0) ? 1 : ((rt < 0) ? -1 : 0));
            }
            return;
        }

        if (e_t != 0) {
            const int8_t *sxp = SX + t;
            if (e_t > 0) {
                for (int k = 0; k < taps; k += 8) {
                    const __m128i wv = _mm_load_si128(reinterpret_cast<const __m128i *>(w + k));
                    const __m128i sv = _mm_cvtepi8_epi16(_mm_loadl_epi64(reinterpret_cast<const __m128i *>(sxp + k)));
                    const __m128i nw = _mm_max_epi16(vlo, _mm_min_epi16(vhi, _mm_add_epi16(wv, sv)));
                    _mm_store_si128(reinterpret_cast<__m128i *>(w + k), nw);
                }
            } else {
                for (int k = 0; k < taps; k += 8) {
                    const __m128i wv = _mm_load_si128(reinterpret_cast<const __m128i *>(w + k));
                    const __m128i sv = _mm_cvtepi8_epi16(_mm_loadl_epi64(reinterpret_cast<const __m128i *>(sxp + k)));
                    const __m128i nw = _mm_max_epi16(vlo, _mm_min_epi16(vhi, _mm_sub_epi16(wv, sv)));
                    _mm_store_si128(reinterpret_cast<__m128i *>(w + k), nw);
                }
            }
        }
        X32[taps + t] = static_cast<int32_t>(r_t);
        SX[taps + t] = static_cast<int8_t>((r_t > 0) ? 1 : ((r_t < 0) ? -1 : 0));
    }
}

ZLAF_TARGET_AVX2 void lms_decode_avx2(
    int64_t *buf,
    int n,
    int taps,
    int shift,
    int32_t *X32,
    int8_t *SX,
    int64_t *X64
) noexcept {
    alignas(32) int16_t w[64]{};
    const __m256i vlo = _mm256_set1_epi16(-8192);
    const __m256i vhi = _mm256_set1_epi16(8192);
    std::memset(X32, 0, static_cast<size_t>(taps) * sizeof(int32_t));
    std::memset(SX, 0, static_cast<size_t>(taps) * sizeof(int8_t));

    for (int t = 0; t < n; ++t) {
        const int64_t pred = dot_i16_i32_avx2(w, X32 + t, taps);
        const int64_t e_t = buf[t];
        const int64_t r_t = e_t + (pred >> shift);
        buf[t] = r_t;

        if (!fits_int32(r_t)) {
            for (int j = 0; j < taps; ++j) X64[t + j] = static_cast<int64_t>(X32[t + j]);
            if (e_t > 0) {
                for (int k = 0; k < taps; ++k) {
                    w[k] = std::clamp<int16_t>(static_cast<int16_t>(w[k] + static_cast<int16_t>(SX[t + k])), -8192, 8192);
                }
            } else if (e_t < 0) {
                for (int k = 0; k < taps; ++k) {
                    w[k] = std::clamp<int16_t>(static_cast<int16_t>(w[k] - static_cast<int16_t>(SX[t + k])), -8192, 8192);
                }
            }
            X64[taps + t] = r_t;
            SX[taps + t] = static_cast<int8_t>((r_t > 0) ? 1 : ((r_t < 0) ? -1 : 0));
            for (int tt = t + 1; tt < n; ++tt) {
                int64_t p64 = dot_i16_i64_scalar(w, X64 + tt, taps);
                int64_t et = buf[tt];
                int64_t rt = et + (p64 >> shift);
                buf[tt] = rt;
                if (et > 0) {
                    for (int k = 0; k < taps; ++k) {
                        w[k] = std::clamp<int16_t>(static_cast<int16_t>(w[k] + static_cast<int16_t>(SX[tt + k])), -8192, 8192);
                    }
                } else if (et < 0) {
                    for (int k = 0; k < taps; ++k) {
                        w[k] = std::clamp<int16_t>(static_cast<int16_t>(w[k] - static_cast<int16_t>(SX[tt + k])), -8192, 8192);
                    }
                }
                X64[taps + tt] = rt;
                SX[taps + tt] = static_cast<int8_t>((rt > 0) ? 1 : ((rt < 0) ? -1 : 0));
            }
            return;
        }

        if (e_t != 0) {
            const int8_t *sxp = SX + t;
            if (e_t > 0) {
                for (int k = 0; k < taps; k += 16) {
                    const __m256i wv = _mm256_load_si256(reinterpret_cast<const __m256i *>(w + k));
                    const __m256i sv = _mm256_cvtepi8_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(sxp + k)));
                    const __m256i nw = _mm256_max_epi16(vlo, _mm256_min_epi16(vhi, _mm256_add_epi16(wv, sv)));
                    _mm256_store_si256(reinterpret_cast<__m256i *>(w + k), nw);
                }
            } else {
                for (int k = 0; k < taps; k += 16) {
                    const __m256i wv = _mm256_load_si256(reinterpret_cast<const __m256i *>(w + k));
                    const __m256i sv = _mm256_cvtepi8_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(sxp + k)));
                    const __m256i nw = _mm256_max_epi16(vlo, _mm256_min_epi16(vhi, _mm256_sub_epi16(wv, sv)));
                    _mm256_store_si256(reinterpret_cast<__m256i *>(w + k), nw);
                }
            }
        }
        X32[taps + t] = static_cast<int32_t>(r_t);
        SX[taps + t] = static_cast<int8_t>((r_t > 0) ? 1 : ((r_t < 0) ? -1 : 0));
    }
}
#endif // ZLAF_V7_X86_64

std::vector<uint8_t> decode_k_delta(const std::vector<uint8_t> &k_raw) {
    std::vector<uint8_t> out(k_raw.size());
    int32_t val = 0;
    for (size_t i = 0; i < k_raw.size(); ++i) {
        int32_t z = k_raw[i];
        int32_t delta = (z >> 1) ^ -(z & 1);
        val += delta;
        out[i] = static_cast<uint8_t>(val & 0xFF);
    }
    return out;
}

int synthesize_v7_blocks(
    int32_t num_blocks,
    int32_t channels,
    int32_t sw,
    int32_t crad,
    const uint16_t *blens,
    const uint8_t *smodes,
    const uint8_t *od,
    const uint8_t *sh,
    const uint8_t *hc,
    const uint8_t *lmodes,
    const int16_t *scfs,
    const int16_t *ccfs,
    const int64_t *awarm,
    const int64_t *ares,
    volatile int *cancel_flag,
    uint8_t *pcm_out
) {
    if (num_blocks <= 0 || channels <= 0) return ZLAF_OK;
    const int simd = active_simd_mode();
    const size_t tch = static_cast<size_t>(num_blocks) * static_cast<size_t>(channels);
    const int32_t ctaps = (crad > 0) ? (2 * crad + 1) : 0;

    std::vector<size_t> frame_off(static_cast<size_t>(num_blocks));
    std::vector<size_t> s_off(tch), w_off(tch), r_off(tch);
    std::vector<int64_t> c_off(tch, -1);

    size_t fp = 0, sp = 0, cp = 0, wp = 0;
    int max_blen = 0;
    for (int32_t b = 0; b < num_blocks; ++b) {
        frame_off[static_cast<size_t>(b)] = fp;
        fp += blens[b];
        max_blen = std::max<int>(max_blen, blens[b]);
        for (int32_t c = 0; c < channels; ++c) {
            const size_t idx = static_cast<size_t>(b) * static_cast<size_t>(channels) + static_cast<size_t>(c);
            const size_t o = od[idx];
            s_off[idx] = sp; sp += o;
            w_off[idx] = wp; wp += o;
            if (hc[idx] && ctaps > 0) {
                c_off[idx] = static_cast<int64_t>(cp);
                cp += static_cast<size_t>(ctaps);
            }
        }
    }
    size_t rp = 0;
    for (int32_t c = 0; c < channels; ++c) {
        for (int32_t b = 0; b < num_blocks; ++b) {
            const size_t idx = static_cast<size_t>(b) * static_cast<size_t>(channels) + static_cast<size_t>(c);
            r_off[idx] = rp;
            rp += static_cast<size_t>(blens[b]) - static_cast<size_t>(od[idx]);
        }
    }
    if (max_blen <= 0) return ZLAF_OK;

    std::vector<int64_t> res_buf(static_cast<size_t>(max_blen));
    std::vector<int64_t> ch_buf(static_cast<size_t>(channels) * static_cast<size_t>(max_blen));
    std::vector<int32_t> x32_buf(static_cast<size_t>(max_blen));
    std::vector<int64_t> c0_pad(static_cast<size_t>(max_blen + 2 * crad + 4));
    std::vector<int32_t> c0_pad32(static_cast<size_t>(max_blen + 2 * crad + 4));
    std::vector<int64_t> lms_x64(static_cast<size_t>(max_blen + 64));
    std::vector<int32_t> lms_x32(static_cast<size_t>(max_blen + 64));
    std::vector<int8_t> lms_sx(static_cast<size_t>(max_blen + 64));
    alignas(32) int16_t qs_rev[256]{};

    auto run_lms = [&](int n_res, int taps, int shift) {
#if ZLAF_V7_X86_64
        if (simd == ZLAF_V7_SIMD_AVX2 && (taps == 16 || taps == 32 || taps == 64)) {
            lms_decode_avx2(res_buf.data(), n_res, taps, shift, lms_x32.data(), lms_sx.data(), lms_x64.data());
            return;
        }
        if (simd == ZLAF_V7_SIMD_SSE41 && (taps & 7) == 0) {
            lms_decode_sse41(res_buf.data(), n_res, taps, shift, lms_x32.data(), lms_sx.data(), lms_x64.data());
            return;
        }
#else
        (void)simd;
#endif
        lms_decode_scalar(res_buf.data(), n_res, taps, shift, lms_x64.data(), lms_sx.data());
    };

    for (int32_t b = 0; b < num_blocks; ++b) {
        if (cancel_flag && *cancel_flag) return ZLAF_ERR_CANCELLED;
        const int blen = blens[b];
        bool c0_fits_i32 = true;

        for (int c = 0; c < channels; ++c) {
            const size_t idx = static_cast<size_t>(b) * static_cast<size_t>(channels) + static_cast<size_t>(c);
            const int o = od[idx];
            const int shift = sh[idx];
            const int lm = lmodes[idx];
            const int n_res = blen - o;
            int64_t *x = ch_buf.data() + static_cast<size_t>(c) * static_cast<size_t>(blen);

            if (n_res > 0) {
                std::memcpy(res_buf.data(), ares + r_off[idx], static_cast<size_t>(n_res) * sizeof(int64_t));
                switch (lm) {
                    case 1: run_lms(n_res, 16, 10); break;
                    case 2: run_lms(n_res, 16,  8); break;
                    case 3: run_lms(n_res, 32,  9); break;
                    case 4: run_lms(n_res, 64, 10); break;
                    case 5: run_lms(n_res, 64,  8); break;
                    case 6:
                        run_lms(n_res, 64, 10);
                        run_lms(n_res, 16, 10);
                        break;
                    case 7:
                        run_lms(n_res, 64,  9);
                        run_lms(n_res, 16,  8);
                        break;
                    default: break;
                }
            }

            bool x_fits_i32 = (simd != ZLAF_V7_SIMD_SCALAR);
            if (o > 0) {
                std::memcpy(x, awarm + w_off[idx], static_cast<size_t>(o) * sizeof(int64_t));
                const int16_t *qs = scfs + s_off[idx];
                for (int k = 0; k < o; ++k) {
                    qs_rev[k] = qs[o - 1 - k];
                    if (x_fits_i32) {
                        if (fits_int32(x[k])) x32_buf[static_cast<size_t>(k)] = static_cast<int32_t>(x[k]);
                        else x_fits_i32 = false;
                    }
                }
            }

            const int64_t co = c_off[idx];
            if (c == 1 && co >= 0 && ctaps > 0) {
                const int16_t *qc = ccfs + static_cast<size_t>(co);
                std::memset(c0_pad.data(), 0, static_cast<size_t>(crad) * sizeof(int64_t));
                std::memcpy(c0_pad.data() + crad, ch_buf.data(), static_cast<size_t>(blen) * sizeof(int64_t));
                std::memset(c0_pad.data() + crad + blen, 0, static_cast<size_t>(crad) * sizeof(int64_t));

                bool use_simd_cross = x_fits_i32 && c0_fits_i32;
                if (use_simd_cross) {
                    std::memset(c0_pad32.data(), 0, static_cast<size_t>(crad) * sizeof(int32_t));
                    for (int i = 0; i < blen; ++i) c0_pad32[static_cast<size_t>(crad + i)] = static_cast<int32_t>(ch_buf[static_cast<size_t>(i)]);
                    std::memset(c0_pad32.data() + crad + blen, 0, static_cast<size_t>(crad) * sizeof(int32_t));
                }

                for (int ti = o; ti < blen; ++ti) {
                    int64_t acc = 0;
#if ZLAF_V7_X86_64
                    if (use_simd_cross && simd == ZLAF_V7_SIMD_AVX2) {
                        if (o > 0) acc += dot_i16_i32_avx2(qs_rev, x32_buf.data() + (ti - o), o);
                        acc += dot_i16_i32_avx2(qc, c0_pad32.data() + ti, ctaps);
                    } else if (use_simd_cross && simd == ZLAF_V7_SIMD_SSE41) {
                        if (o > 0) acc += dot_i16_i32_sse41(qs_rev, x32_buf.data() + (ti - o), o);
                        acc += dot_i16_i32_sse41(qc, c0_pad32.data() + ti, ctaps);
                    } else
#endif
                    {
                        if (o > 0) acc += dot_i16_i64_scalar(qs_rev, x + (ti - o), o);
                        acc += dot_i16_i64_scalar(qc, c0_pad.data() + ti, ctaps);
                    }
                    const int64_t val = res_buf[static_cast<size_t>(ti - o)] + (acc >> shift);
                    x[ti] = val;
                    if (use_simd_cross) {
                        if (fits_int32(val)) x32_buf[static_cast<size_t>(ti)] = static_cast<int32_t>(val);
                        else use_simd_cross = false;
                    }
                }
            } else if (o > 0) {
                for (int ti = o; ti < blen; ++ti) {
                    int64_t acc = 0;
#if ZLAF_V7_X86_64
                    if (x_fits_i32 && simd == ZLAF_V7_SIMD_AVX2) {
                        acc = dot_i16_i32_avx2(qs_rev, x32_buf.data() + (ti - o), o);
                    } else if (x_fits_i32 && simd == ZLAF_V7_SIMD_SSE41) {
                        acc = dot_i16_i32_sse41(qs_rev, x32_buf.data() + (ti - o), o);
                    } else
#endif
                    {
                        acc = dot_i16_i64_scalar(qs_rev, x + (ti - o), o);
                    }
                    const int64_t val = res_buf[static_cast<size_t>(ti - o)] + (acc >> shift);
                    x[ti] = val;
                    if (x_fits_i32) {
                        if (fits_int32(val)) x32_buf[static_cast<size_t>(ti)] = static_cast<int32_t>(val);
                        else x_fits_i32 = false;
                    }
                }
            } else if (n_res > 0) {
                std::memcpy(x, res_buf.data(), static_cast<size_t>(blen) * sizeof(int64_t));
            }

            if (c == 0 && channels == 2) {
                c0_fits_i32 = true;
                for (int i = 0; i < blen; ++i) {
                    if (!fits_int32(x[i])) { c0_fits_i32 = false; break; }
                }
            }
        }

        uint8_t *dst = pcm_out + frame_off[static_cast<size_t>(b)] * static_cast<size_t>(channels) * static_cast<size_t>(sw);
        if (channels == 2) {
            const int64_t *c0 = ch_buf.data();
            const int64_t *c1 = ch_buf.data() + blen;
            const uint8_t sm = smodes[b];
            for (int ti = 0; ti < blen; ++ti) {
                int64_t L, R;
                if (sm == 3) {
                    R = c0[ti] - (c1[ti] >> 1);
                    L = R + c1[ti];
                } else if (sm == 2) {
                    L = c1[ti]; R = c0[ti];
                } else {
                    L = c0[ti]; R = c1[ti];
                }
                zlaf::write_one_pcm_sample(dst, L, sw); dst += sw;
                zlaf::write_one_pcm_sample(dst, R, sw); dst += sw;
            }
        } else {
            for (int ti = 0; ti < blen; ++ti) {
                for (int c = 0; c < channels; ++c) {
                    zlaf::write_one_pcm_sample(dst, ch_buf[static_cast<size_t>(c) * blen + ti], sw);
                    dst += sw;
                }
            }
        }
    }
    return ZLAF_OK;
}

} // namespace

namespace zlaf::v7 {

int32_t detect_effective_cores() noexcept {
    unsigned hw = std::thread::hardware_concurrency();
    int32_t cores = (hw > 0) ? static_cast<int32_t>(hw) : 1;
#ifdef _WIN32
    DWORD_PTR proc_mask = 0;
    DWORD_PTR sys_mask = 0;
    if (GetProcessAffinityMask(GetCurrentProcess(), &proc_mask, &sys_mask) && proc_mask != 0) {
        int32_t bits = static_cast<int32_t>(std::popcount(static_cast<uint64_t>(proc_mask)));
        if (bits > 0) cores = std::min(cores, bits);
    }
#elif defined(__linux__)
    cpu_set_t set;
    CPU_ZERO(&set);
    if (sched_getaffinity(0, sizeof(set), &set) == 0) {
        int cnt = CPU_COUNT(&set);
        if (cnt > 0) cores = std::min(cores, static_cast<int32_t>(cnt));
    }
#endif
    return std::max<int32_t>(1, cores);
}

bool peek_chunk_header(
    const uint8_t *chunk_data,
    size_t chunk_len,
    uint32_t &out_sample_rate,
    uint16_t &out_channels,
    uint16_t &out_bit_depth,
    uint32_t &out_frames,
    uint8_t &out_profile_id
) noexcept {
    if (!chunk_data || chunk_len < kChunkHeaderSize) return false;
    if (std::memcmp(chunk_data, kChunkMagic, 4) != 0) return false;
    const uint16_t ch = rd_u16_le(chunk_data + 4);
    const uint16_t sw = rd_u16_le(chunk_data + 6);
    const uint32_t sr = rd_u32_le(chunk_data + 8);
    const uint32_t frames = rd_u32_le(chunk_data + 12);
    if (ch == 0 || ch > 8 || sw < 1 || sw > 4 || sr == 0 || frames == 0) return false;
    out_channels = ch;
    out_bit_depth = static_cast<uint16_t>(sw * 8u);
    out_sample_rate = sr;
    out_frames = frames;
    out_profile_id = chunk_data[25];
    return true;
}

int encode_chunk(
    const uint8_t *pcm_interleaved,
    size_t pcm_len,
    uint32_t sample_rate,
    uint16_t channels,
    uint16_t sample_width,
    int profile_id,
    int32_t inner_workers,
    std::vector<uint8_t> &out_chunk,
    ChunkEncodeStats *out_stats,
    volatile int *cancel_flag
) {
    out_chunk.clear();
    if (!pcm_interleaved || pcm_len == 0 || sample_rate == 0 ||
        channels == 0 || channels > 8 || sample_width < 1 || sample_width > 4) {
        return ZLAF_ERR_INVALID_ARG;
    }
    const size_t frame_bytes = static_cast<size_t>(channels) * sample_width;
    if (pcm_len % frame_bytes != 0) return ZLAF_ERR_INVALID_ARG;
    const uint64_t num_frames_u64 = pcm_len / frame_bytes;
    if (num_frames_u64 == 0 || num_frames_u64 > ZLAF_V7_MAX_CHUNK_FRAMES) {
        return ZLAF_ERR_INVALID_ARG;
    }
    if (cancel_flag && *cancel_flag) return ZLAF_ERR_CANCELLED;

    const auto &cfg = zlaf::v5_kernel::get_profile_spec(profile_id);
    std::vector<int64_t> samples;
    zlaf::pcm_bytes_to_int64_interleaved(pcm_interleaved, num_frames_u64, channels, sample_width, samples);

    // Strictly chunk-bounded LZMA2 dictionary:
    // dict_size = clamp(min(target_dict, raw_chunk_bytes), 4096, profile.max_dict)
    const uint32_t dict_cap = static_cast<uint32_t>(
        std::clamp<uint64_t>(pcm_len, 4096ULL, static_cast<uint64_t>(cfg.max_dict))
    );

    zlaf::v5_kernel::EncodedPayload payload;
    int rc = zlaf::v5_kernel::encode_pcm_core(
        samples.data(),
        static_cast<size_t>(num_frames_u64),
        channels,
        sample_width,
        cfg,
        dict_cap,
        std::max<int32_t>(1, inner_workers),
        payload,
        cancel_flag
    );
    if (rc != ZLAF_OK) return rc;

    size_t body_len = 24; // 6 x uint32 blob lengths
    for (const auto &b : payload.blobs) {
        if (b.size() > UINT32_MAX) return ZLAF_ERR_OOM;
        body_len += b.size();
    }

    out_chunk.resize(kChunkHeaderSize + body_len);
    size_t wpos = kChunkHeaderSize;
    for (const auto &b : payload.blobs) {
        put_u32_le(out_chunk.data() + wpos, static_cast<uint32_t>(b.size()));
        wpos += 4;
        if (!b.empty()) {
            std::memcpy(out_chunk.data() + wpos, b.data(), b.size());
            wpos += b.size();
        }
    }

    const uint32_t payload_crc = crc32(out_chunk.data() + kChunkHeaderSize, body_len);
    uint8_t *hdr = out_chunk.data();
    std::memcpy(hdr, kChunkMagic, 4);
    put_u16_le(hdr + 4, channels);
    put_u16_le(hdr + 6, sample_width);
    put_u32_le(hdr + 8, sample_rate);
    put_u32_le(hdr + 12, static_cast<uint32_t>(num_frames_u64));
    put_u32_le(hdr + 16, payload.num_blocks);
    put_u16_le(hdr + 20, payload.part_size);
    hdr[22] = payload.entropy_mode;
    hdr[23] = payload.cross_radius;
    hdr[24] = payload.flags_byte;
    hdr[25] = static_cast<uint8_t>(cfg.profile_id);
    hdr[26] = 0;
    hdr[27] = 0;
    put_u32_le(hdr + 28, payload_crc);

    if (out_stats) {
        out_stats->order_sum = payload.stats.avg_lpc_order * static_cast<double>(payload.stats.num_orders);
        out_stats->num_orders = payload.stats.num_orders;
        out_stats->cross_cnt = payload.stats.cross_cnt;
        out_stats->lms_cnt = payload.stats.lms_cnt;
        out_stats->num_blocks = payload.num_blocks;
    }
    return ZLAF_OK;
}

int decode_chunk(
    const uint8_t *chunk_data,
    size_t chunk_len,
    DecodedChunk &out,
    volatile int *cancel_flag
) {
    out = DecodedChunk{};
    if (!chunk_data || chunk_len < kChunkHeaderSize + 24) return ZLAF_ERR_CORRUPT;
    if (std::memcmp(chunk_data, kChunkMagic, 4) != 0) return ZLAF_ERR_CORRUPT;

    const uint16_t ch = rd_u16_le(chunk_data + 4);
    const uint16_t sw = rd_u16_le(chunk_data + 6);
    const uint32_t sr = rd_u32_le(chunk_data + 8);
    const uint32_t frames = rd_u32_le(chunk_data + 12);
    const uint32_t n_blks = rd_u32_le(chunk_data + 16);
    const uint16_t psz = rd_u16_le(chunk_data + 20);
    const uint8_t emode = chunk_data[22];
    const uint8_t crad = chunk_data[23];
    const uint8_t fbyte = chunk_data[24];
    const uint8_t prof_id = chunk_data[25];
    const uint32_t expected_payload_crc = rd_u32_le(chunk_data + 28);

    if (ch == 0 || ch > 8 || sw < 1 || sw > 4 || sr == 0 || frames == 0 ||
        frames > ZLAF_V7_MAX_CHUNK_FRAMES || n_blks == 0 || psz == 0) {
        return ZLAF_ERR_CORRUPT;
    }
    if (emode > 3 || (emode == 0 && fbyte > 8) || crad > 16) return ZLAF_ERR_CORRUPT;

    const uint32_t actual_payload_crc = crc32(chunk_data + kChunkHeaderSize, chunk_len - kChunkHeaderSize);
    if (actual_payload_crc != expected_payload_crc) return ZLAF_ERR_VERIFY_FAILED;

    size_t total_samples = 0, pcm_bytes = 0, tch = 0;
    if (!checked_mul_sz(frames, ch, total_samples) ||
        !checked_mul_sz(total_samples, sw, pcm_bytes) ||
        !checked_mul_sz(n_blks, ch, tch)) {
        return ZLAF_ERR_CORRUPT;
    }

    size_t pos = kChunkHeaderSize;
    const uint8_t *blob_ptrs[6]{};
    uint32_t blob_lens[6]{};
    for (int i = 0; i < 6; ++i) {
        if (pos + 4 > chunk_len) return ZLAF_ERR_CORRUPT;
        blob_lens[i] = rd_u32_le(chunk_data + pos);
        pos += 4;
        if (pos + blob_lens[i] > chunk_len) return ZLAF_ERR_CORRUPT;
        blob_ptrs[i] = chunk_data + pos;
        pos += blob_lens[i];
    }

    const size_t max_blob_out = std::max<size_t>(4u * 1024u * 1024u, pcm_bytes * 4u + 65536u);
    std::vector<uint8_t> dec[6];
    for (int idx = 0; idx < 6; ++idx) {
        if (cancel_flag && *cancel_flag) return ZLAF_ERR_CANCELLED;
        if (idx == 3 && emode == 0) continue;
        if (idx == 5 && (fbyte & 1u) == 0) {
            dec[5].assign(blob_ptrs[5], blob_ptrs[5] + blob_lens[5]);
            continue;
        }
        if (blob_lens[idx] > 0) {
            int rc = zlaf::xz_decompress(
                blob_ptrs[idx],
                blob_lens[idx],
                dec[idx],
                cancel_flag,
                zlaf::kDefaultXzMemLimitBytes,
                max_blob_out
            );
            if (rc != ZLAF_OK) return rc;
        }
    }

    const auto &meta = dec[0];
    size_t n_blks_3 = 0, tch_2 = 0, meta_fixed = 0;
    if (!checked_mul_sz(n_blks, 3, n_blks_3) ||
        !checked_mul_sz(tch, 2, tch_2) ||
        !checked_add_sz(n_blks_3, tch_2, meta_fixed) ||
        meta.size() < meta_fixed) {
        return ZLAF_ERR_CORRUPT;
    }

    size_t mp = 0;
    std::vector<uint16_t> blens(n_blks);
    uint64_t sum_blens = 0;
    for (uint32_t b = 0; b < n_blks; ++b) {
        blens[b] = rd_u16_le(meta.data() + mp + static_cast<size_t>(b) * 2);
        if (blens[b] == 0) return ZLAF_ERR_CORRUPT;
        sum_blens += blens[b];
    }
    if (sum_blens != frames) return ZLAF_ERR_CORRUPT;
    mp += static_cast<size_t>(n_blks) * 2;

    std::vector<uint8_t> smodes(meta.data() + mp, meta.data() + mp + n_blks);
    mp += n_blks;
    std::vector<uint8_t> od(meta.data() + mp, meta.data() + mp + tch);
    mp += tch;
    std::vector<uint8_t> cb_flags(meta.data() + mp, meta.data() + mp + tch);
    mp += tch;

    std::vector<uint8_t> sh(tch), hc(tch), lmodes(tch);
    size_t tself = 0, hc_sum = 0;
    for (size_t i = 0; i < tch; ++i) {
        if (od[i] > blens[i / ch]) return ZLAF_ERR_CORRUPT;
        tself += od[i];
        sh[i] = cb_flags[i] & 0x0Fu;
        hc[i] = (cb_flags[i] >> 4u) & 1u;
        lmodes[i] = (cb_flags[i] >> 5u) & 7u;
        hc_sum += hc[i];
    }
    const int ctaps = (crad > 0) ? (2 * crad + 1) : 0;
    size_t tself_bytes = 0, ccfs_cnt = 0, ccfs_bytes = 0, meta_need = 0;
    if (!checked_mul_sz(tself, 2, tself_bytes) ||
        !checked_mul_sz(hc_sum, static_cast<uint64_t>(ctaps), ccfs_cnt) ||
        !checked_mul_sz(ccfs_cnt, 2, ccfs_bytes) ||
        !checked_add_sz(mp, tself_bytes, meta_need) ||
        !checked_add_sz(meta_need, ccfs_bytes, meta_need) ||
        meta.size() < meta_need) {
        return ZLAF_ERR_CORRUPT;
    }

    std::vector<int16_t> scfs(tself);
    for (size_t i = 0; i < tself; ++i) scfs[i] = rd_i16_le(meta.data() + mp + i * 2);
    mp += tself_bytes;

    std::vector<int16_t> ccfs(ccfs_cnt);
    for (size_t i = 0; i < ccfs.size(); ++i) ccfs[i] = rd_i16_le(meta.data() + mp + i * 2);

    const size_t total_res = total_samples - tself;
    std::vector<int64_t> ares(total_res, 0);

    if (emode == 0) {
        std::vector<uint64_t> zz(total_res, 0);
        size_t ppos = 0;
        for (uint8_t p = 0; p < fbyte; ++p) {
            if (ppos + 4 > blob_lens[3]) return ZLAF_ERR_CORRUPT;
            const uint32_t plen = rd_u32_le(blob_ptrs[3] + ppos);
            ppos += 4;
            if (ppos + plen > blob_lens[3]) return ZLAF_ERR_CORRUPT;
            std::vector<uint8_t> plane;
            int rc = zlaf::xz_decompress(
                blob_ptrs[3] + ppos,
                plen,
                plane,
                cancel_flag,
                zlaf::kDefaultXzMemLimitBytes,
                std::max<size_t>(4096u, zz.size() + 1024u)
            );
            if (rc != ZLAF_OK) return rc;
            ppos += plen;
            const size_t lim = std::min(plane.size(), zz.size());
            for (size_t i = 0; i < lim; ++i) {
                zz[i] |= static_cast<uint64_t>(plane[i]) << (8u * p);
            }
        }
        for (size_t i = 0; i < total_res; ++i) {
            ares[i] = static_cast<int64_t>(zz[i] >> 1) ^ -static_cast<int64_t>(zz[i] & 1ULL);
        }
    } else {
        auto all_k = decode_k_delta(dec[1]);
        std::vector<uint16_t> plens;
        plens.reserve(total_res / psz + tch + 4);
        for (uint16_t c = 0; c < ch; ++c) {
            for (uint32_t b = 0; b < n_blks; ++b) {
                const int nr = static_cast<int>(blens[b]) - static_cast<int>(od[static_cast<size_t>(b) * ch + c]);
                if (nr > 0) {
                    const int nf = nr / psz;
                    const int tl = nr % psz;
                    plens.insert(plens.end(), static_cast<size_t>(nf), psz);
                    if (tl > 0) plens.push_back(static_cast<uint16_t>(tl));
                }
            }
        }
        if (all_k.size() < plens.size()) return ZLAF_ERR_CORRUPT;
        int rc = fast_unpack_rice_to_res(
            emode,
            dec[3].data(), dec[3].size(),
            dec[4].data(), dec[4].size(),
            dec[5].data(), dec[5].size(),
            plens.data(), all_k.data(),
            plens.size(), total_res,
            cancel_flag, ares.data()
        );
        if (rc != 0) return (rc == -99) ? ZLAF_ERR_CANCELLED : ZLAF_ERR_CORRUPT;
    }

    const size_t warm_elem = (sw <= 3) ? 4 : 8;
    size_t warm_need = 0;
    if (!checked_mul_sz(tself, warm_elem, warm_need) || dec[2].size() < warm_need) return ZLAF_ERR_CORRUPT;
    std::vector<int64_t> awarm(tself);
    for (size_t i = 0; i < tself; ++i) {
        awarm[i] = (sw <= 3) ? static_cast<int64_t>(rd_i32_le(dec[2].data() + i * 4))
                             : rd_i64_le(dec[2].data() + i * 8);
    }

    out.pcm.resize(pcm_bytes);
    int rc = synthesize_v7_blocks(
        static_cast<int32_t>(n_blks),
        static_cast<int32_t>(ch),
        static_cast<int32_t>(sw),
        static_cast<int32_t>(crad),
        blens.data(),
        smodes.data(),
        od.data(),
        sh.data(),
        hc.data(),
        lmodes.data(),
        scfs.data(),
        ccfs.data(),
        awarm.data(),
        ares.data(),
        cancel_flag,
        out.pcm.data()
    );
    if (rc != ZLAF_OK) {
        out = DecodedChunk{};
        return rc;
    }

    out.sample_rate = sr;
    out.channels = ch;
    out.sample_width = sw;
    out.frame_count = frames;
    out.profile_id = prof_id;
    return ZLAF_OK;
}

} // namespace zlaf::v7

extern "C" {

ZLAF_API const char *zlaf_v7_simd_isa(void) {
    switch (active_simd_mode()) {
        case ZLAF_V7_SIMD_AVX2:  return "avx2";
        case ZLAF_V7_SIMD_SSE41: return "sse4.1";
        default:                 return "scalar";
    }
}

ZLAF_API int zlaf_v7_set_simd_override(int mode) {
    if (mode < ZLAF_V7_SIMD_AUTO || mode > ZLAF_V7_SIMD_AVX2) mode = ZLAF_V7_SIMD_AUTO;
    return g_simd_override.exchange(mode, std::memory_order_relaxed);
}

ZLAF_API int zlaf_v7_chunk_encode(
    const uint8_t *pcm_interleaved,
    size_t pcm_len,
    const zlaf_v7_chunk_params_t *params,
    uint8_t **out_chunk,
    size_t *out_chunk_len,
    volatile int *cancel_flag
) {
    if (!pcm_interleaved || !params || !out_chunk || !out_chunk_len) return ZLAF_ERR_INVALID_ARG;
    *out_chunk = nullptr;
    *out_chunk_len = 0;
    if (params->bit_depth != 8 && params->bit_depth != 16 && params->bit_depth != 24 && params->bit_depth != 32) {
        return ZLAF_ERR_INVALID_ARG;
    }
    try {
        std::vector<uint8_t> chunk;
        int rc = zlaf::v7::encode_chunk(
            pcm_interleaved,
            pcm_len,
            params->sample_rate,
            params->channels,
            static_cast<uint16_t>(params->bit_depth / 8u),
            params->profile_id,
            params->worker_threads > 0 ? params->worker_threads : 1,
            chunk,
            nullptr,
            cancel_flag
        );
        if (rc != ZLAF_OK) return rc;
        uint8_t *buf = static_cast<uint8_t *>(std::malloc(std::max<size_t>(1, chunk.size())));
        if (!buf) return ZLAF_ERR_OOM;
        if (!chunk.empty()) std::memcpy(buf, chunk.data(), chunk.size());
        *out_chunk = buf;
        *out_chunk_len = chunk.size();
        return ZLAF_OK;
    } catch (const std::bad_alloc &) {
        return ZLAF_ERR_OOM;
    }
}

ZLAF_API int zlaf_v7_chunk_decode(
    const uint8_t *chunk_data,
    size_t chunk_len,
    uint32_t *out_frames,
    uint32_t *out_sample_rate,
    uint16_t *out_channels,
    uint16_t *out_bit_depth,
    uint8_t **out_pcm,
    size_t *out_pcm_len,
    volatile int *cancel_flag
) {
    if (!chunk_data || !out_pcm || !out_pcm_len) return ZLAF_ERR_INVALID_ARG;
    *out_pcm = nullptr;
    *out_pcm_len = 0;
    try {
        zlaf::v7::DecodedChunk dc;
        int rc = zlaf::v7::decode_chunk(chunk_data, chunk_len, dc, cancel_flag);
        if (rc != ZLAF_OK) return rc;
        uint8_t *buf = static_cast<uint8_t *>(std::malloc(std::max<size_t>(1, dc.pcm.size())));
        if (!buf) return ZLAF_ERR_OOM;
        if (!dc.pcm.empty()) std::memcpy(buf, dc.pcm.data(), dc.pcm.size());
        *out_pcm = buf;
        *out_pcm_len = dc.pcm.size();
        if (out_frames) *out_frames = dc.frame_count;
        if (out_sample_rate) *out_sample_rate = dc.sample_rate;
        if (out_channels) *out_channels = dc.channels;
        if (out_bit_depth) *out_bit_depth = static_cast<uint16_t>(dc.sample_width * 8u);
        return ZLAF_OK;
    } catch (const std::bad_alloc &) {
        return ZLAF_ERR_OOM;
    }
}

} // extern "C"
