#include "zlaf_v6_chunk.hpp"

#include "wav_io.hpp"
#include "xz_codec.hpp"
#include "zlaf/zlaf_album.h"
#include "zlaf/zlaf_core.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

namespace zlaf::v6 {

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
inline uint64_t rd_u64_le(const uint8_t *p) noexcept {
    return static_cast<uint64_t>(rd_u32_le(p)) |
           (static_cast<uint64_t>(rd_u32_le(p + 4)) << 32);
}
inline int64_t rd_i64_le(const uint8_t *p) noexcept {
    return static_cast<int64_t>(rd_u64_le(p));
}

inline void wr_u16_le(std::vector<uint8_t> &b, uint16_t v) {
    b.push_back(static_cast<uint8_t>(v & 0xFFu));
    b.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
}
inline void wr_i16_le(std::vector<uint8_t> &b, int16_t v) {
    wr_u16_le(b, static_cast<uint16_t>(v));
}
inline void wr_u32_le(std::vector<uint8_t> &b, uint32_t v) {
    b.push_back(static_cast<uint8_t>(v & 0xFFu));
    b.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    b.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    b.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
}
inline void wr_u64_le(std::vector<uint8_t> &b, uint64_t v) {
    wr_u32_le(b, static_cast<uint32_t>(v & 0xFFFFFFFFULL));
    wr_u32_le(b, static_cast<uint32_t>((v >> 32) & 0xFFFFFFFFULL));
}
inline void wr_i64_le(std::vector<uint8_t> &b, int64_t v) {
    wr_u64_le(b, static_cast<uint64_t>(v));
}

inline void write_uleb128(std::vector<uint8_t> &b, uint64_t v) {
    do {
        uint8_t byte = static_cast<uint8_t>(v & 0x7Fu);
        v >>= 7u;
        if (v != 0) byte |= 0x80u;
        b.push_back(byte);
    } while (v != 0);
}

inline bool read_uleb128(const uint8_t *data, size_t len, size_t &pos, uint64_t &out) noexcept {
    out = 0;
    uint32_t shift = 0;
    for (;;) {
        if (pos >= len || shift >= 64u) return false;
        uint8_t byte = data[pos++];
        uint64_t payload = static_cast<uint64_t>(byte & 0x7Fu);
        if (shift == 63u && payload > 1u) return false;
        out |= (payload << shift);
        if ((byte & 0x80u) == 0) return true;
        shift += 7u;
    }
}

inline uint64_t zigzag_encode(int64_t v) noexcept {
    return (static_cast<uint64_t>(v) << 1) ^ static_cast<uint64_t>(v >> 63);
}

inline int64_t zigzag_decode(uint64_t z) noexcept {
    return static_cast<int64_t>((z >> 1) ^ (~(z & 1ULL) + 1ULL));
}

/* Signed-overflow pre-checks for int64 arithmetic over DECODED values.
 * Valid-stream values are PCM samples (|v| <= 2^31) with derived quantities
 * bounded by ~2^46 (12 Q12 taps x 2^31 samples), so these branches are only
 * reachable from crafted/corrupt input and callers treat them as
 * ZLAF_ERR_CORRUPT. They never fire for valid streams, so valid decode is
 * bit-exact. (UBSan finding: CI run on 3a2909e, zlaf_v6_chunk.cpp:455.) */
inline bool mul64_overflows(int64_t a, int64_t b) noexcept {
    const uint64_t ua = (a < 0) ? (uint64_t{0} - static_cast<uint64_t>(a)) : static_cast<uint64_t>(a);
    const uint64_t ub = (b < 0) ? (uint64_t{0} - static_cast<uint64_t>(b)) : static_cast<uint64_t>(b);
    if (ua == 0 || ub == 0) return false;
    /* |a*b| > 2^63 for negative products, > 2^63 - 1 otherwise. */
    const uint64_t limit = ((a < 0) != (b < 0)) ? (uint64_t{1} << 63) : ((uint64_t{1} << 63) - 1);
    return ua > limit / ub;
}
inline bool add64_overflows(int64_t a, int64_t b) noexcept {
    if (b > 0) return a > (std::numeric_limits<int64_t>::max() - b); /* max - b safe: b > 0 */
    if (b < 0) return a < (std::numeric_limits<int64_t>::min() - b); /* min - b safe: b < 0 */
    return false;
}
inline bool sub64_overflows(int64_t a, int64_t b) noexcept {
    if (b > 0) return a < (std::numeric_limits<int64_t>::min() + b); /* min + b safe: b > 0 */
    if (b < 0) return a > (std::numeric_limits<int64_t>::max() + b); /* max + b safe: b < 0 */
    return false;
}

inline bool fits_signed_bytes(int64_t v, uint8_t bytes) noexcept {
    if (bytes >= 8) return true;
    const int64_t half = int64_t{1} << (bytes * 8 - 1);
    return v >= -half && v <= (half - 1);
}

uint8_t required_elem_bytes(const int64_t *s, size_t n) noexcept {
    uint8_t need = 1;
    for (size_t i = 0; i < n; ++i) {
        while (need < 5 && !fits_signed_bytes(s[i], need)) {
            ++need;
        }
        if (need == 5) break;
    }
    return need;
}

bool is_constant(const int64_t *s, size_t n) noexcept {
    if (n == 0) return true;
    const int64_t v0 = s[0];
    for (size_t i = 1; i < n; ++i) {
        if (s[i] != v0) return false;
    }
    return true;
}

/* Compute Q12 LPC coefficients using Levinson-Durbin autocorrelation */
std::vector<int16_t> compute_lpc_q12(const int64_t *s, size_t n, uint8_t order) {
    std::vector<int16_t> qlpc(order, 0);
    if (order == 0 || n <= static_cast<size_t>(order) + 8) return qlpc;

    // Sample up to 16384 points for fast, deterministic coefficient estimation
    const size_t stride = (n > 16384) ? (n / 16384) : 1;
    std::vector<double> r(order + 1, 0.0);
    size_t count = 0;
    for (size_t i = order; i < n; i += stride) {
        const double x0 = static_cast<double>(s[i]);
        for (size_t lag = 0; lag <= order; ++lag) {
            r[lag] += x0 * static_cast<double>(s[i - lag]);
        }
        ++count;
    }
    if (count == 0 || r[0] <= 1e-6) return qlpc;

    // Slight ridge regularization for stability
    r[0] *= 1.0001;

    std::vector<double> a(order + 1, 0.0);
    std::vector<double> a_prev(order + 1, 0.0);
    double e = r[0];

    for (uint8_t k = 1; k <= order; ++k) {
        double acc = r[k];
        for (uint8_t j = 1; j < k; ++j) {
            acc -= a_prev[j] * r[k - j];
        }
        double kappa = acc / e;
        if (!std::isfinite(kappa) || std::fabs(kappa) >= 0.999) {
            break;
        }
        a[k] = kappa;
        for (uint8_t j = 1; j < k; ++j) {
            a[j] = a_prev[j] - kappa * a_prev[k - j];
        }
        e *= (1.0 - kappa * kappa);
        if (e <= 1e-12) break;
        a_prev = a;
    }

    for (uint8_t j = 0; j < order; ++j) {
        double scaled = std::round(a_prev[j + 1] * 4096.0);
        scaled = std::clamp(scaled, -32767.0, 32767.0);
        qlpc[j] = static_cast<int16_t>(scaled);
    }
    return qlpc;
}

inline bool lms_predict(const int64_t w4[4], const int64_t w8[8], const int64_t hist[8], int64_t &out) noexcept {
    int64_t acc = 0;
    for (int m = 0; m < 4; ++m) {
        if (mul64_overflows(w4[m], hist[m])) return false;
        if (add64_overflows(acc, w4[m] * hist[m])) return false;
        acc += w4[m] * hist[m];
    }
    for (int m = 0; m < 8; ++m) {
        if (mul64_overflows(w8[m], hist[m])) return false;
        if (add64_overflows(acc, w8[m] * hist[m])) return false;
        acc += w8[m] * hist[m];
    }
    if (add64_overflows(acc, 512)) return false;
    out = (acc + 512) >> 10;
    return true;
}

inline void lms_update(int64_t w4[4], int64_t w8[8], int64_t hist[8], int64_t res, int64_t err_lpc) noexcept {
    const int64_t sgn = (res > 0) ? 1 : ((res < 0) ? -1 : 0);
    for (int m = 0; m < 4; ++m) {
        if (hist[m] != 0) {
            const int64_t step = (hist[m] > 0) ? 4 : -4;
            w4[m] = std::clamp<int64_t>(w4[m] + sgn * step, -4096, 4096);
        }
    }
    for (int m = 0; m < 8; ++m) {
        if (hist[m] != 0) {
            const int64_t step = (hist[m] > 0) ? 2 : -2;
            w8[m] = std::clamp<int64_t>(w8[m] + sgn * step, -4096, 4096);
        }
    }
    for (int m = 7; m > 0; --m) hist[m] = hist[m - 1];
    hist[0] = err_lpc;
}

void encode_constant_channel(std::vector<uint8_t> &out, int64_t val) {
    out.push_back(ZLAF_V6_SUBMODE_CONSTANT);
    wr_i64_le(out, val);
}

void encode_byte_planes_channel(std::vector<uint8_t> &out, const int64_t *s, size_t n) {
    const uint8_t eb = required_elem_bytes(s, n);
    out.push_back(ZLAF_V6_SUBMODE_BYTE_PLANES);
    out.push_back(eb);
    const size_t base = out.size();
    out.resize(base + static_cast<size_t>(eb) * n);
    for (uint8_t b = 0; b < eb; ++b) {
        uint8_t *plane = out.data() + base + static_cast<size_t>(b) * n;
        const uint32_t shift = static_cast<uint32_t>(b) * 8u;
        for (size_t i = 0; i < n; ++i) {
            plane[i] = static_cast<uint8_t>((static_cast<uint64_t>(s[i]) >> shift) & 0xFFu);
        }
    }
}

uint8_t choose_best_rice_k(const uint64_t *z, size_t count) noexcept {
    if (count == 0) return 0;
    uint64_t sum = 0;
    for (size_t i = 0; i < count; ++i) {
        if (z[i] > (UINT64_MAX - sum) / 2) {
            sum = UINT64_MAX / 2;
            break;
        }
        sum += z[i];
    }
    uint64_t avg = sum / static_cast<uint64_t>(count);
    uint8_t k = 0;
    while (avg > 1 && k < 30) {
        avg >>= 1u;
        ++k;
    }
    // Check k-1, k, k+1 for exact minimum bit cost
    auto cost_for_k = [&](uint8_t ck) -> uint64_t {
        uint64_t bits = 0;
        for (size_t i = 0; i < count; ++i) {
            uint64_t q = z[i] >> ck;
            if (q < 15) bits += 4 + ck;
            else {
                bits += 4 + ck;
                uint64_t rem = q - 15;
                do { bits += 8; rem >>= 7u; } while (rem != 0);
            }
        }
        return bits;
    };
    uint8_t best_k = k;
    uint64_t best_cost = cost_for_k(k);
    for (int d = -2; d <= 2; ++d) {
        int ck = static_cast<int>(k) + d;
        if (ck < 0 || ck > 30 || ck == static_cast<int>(k)) continue;
        uint64_t c = cost_for_k(static_cast<uint8_t>(ck));
        if (c < best_cost) {
            best_cost = c;
            best_k = static_cast<uint8_t>(ck);
        }
    }
    return best_k;
}

void encode_lpc_lms_channel(
    std::vector<uint8_t> &out,
    const int64_t *s,
    size_t n,
    uint8_t lpc_order,
    uint8_t use_lms,
    uint16_t part_size
) {
    if (lpc_order > n) lpc_order = static_cast<uint8_t>(std::min<size_t>(n, 12));
    if (part_size < 16) part_size = 256;

    const std::vector<int16_t> qlpc = compute_lpc_q12(s, n, lpc_order);

    const size_t R = n - lpc_order;
    std::vector<uint64_t> zz(R);

    int64_t w4[4]{0, 0, 0, 0};
    int64_t w8[8]{0, 0, 0, 0, 0, 0, 0, 0};
    int64_t hist[8]{0, 0, 0, 0, 0, 0, 0, 0};

    for (size_t i = lpc_order; i < n; ++i) {
        int64_t pred_lpc = 0;
        if (lpc_order > 0) {
            int64_t sum = 0;
            for (uint8_t j = 0; j < lpc_order; ++j) {
                sum += static_cast<int64_t>(qlpc[j]) * s[i - 1 - j];
            }
            pred_lpc = (sum + 2048) >> 12;
        }
        int64_t res = 0;
        if (use_lms) {
            int64_t pred_lms = 0;
            /* Encode-side inputs are PCM-derived (|v| <= 2^31, w clamped to
             * +-4096): the overflow check inside cannot fire. */
            (void)lms_predict(w4, w8, hist, pred_lms);
            const int64_t pred = pred_lpc + pred_lms;
            res = s[i] - pred;
            const int64_t err_lpc = s[i] - pred_lpc;
            lms_update(w4, w8, hist, res, err_lpc);
        } else {
            res = s[i] - pred_lpc;
        }
        zz[i - lpc_order] = zigzag_encode(res);
    }

    const size_t P = (R == 0) ? 0 : ((R + part_size - 1) / part_size);
    std::vector<uint8_t> rice_k(P, 0);
    for (size_t p = 0; p < P; ++p) {
        const size_t off = p * part_size;
        const size_t cnt = std::min<size_t>(part_size, R - off);
        rice_k[p] = choose_best_rice_k(zz.data() + off, cnt);
    }

    const size_t q_len = (R + 1) / 2;
    std::vector<uint8_t> q_nibbles(q_len, 0);
    std::vector<uint8_t> esc_bytes;
    std::vector<uint8_t> rem_bytes;

    uint64_t bitbuf = 0;
    int bitcnt = 0;
    for (size_t idx = 0; idx < R; ++idx) {
        const uint8_t k = rice_k[idx / part_size];
        const uint64_t z = zz[idx];
        const uint64_t q = z >> k;
        const uint8_t nib = static_cast<uint8_t>(std::min<uint64_t>(q, 15));
        if ((idx & 1u) == 0) {
            q_nibbles[idx >> 1u] = nib;
        } else {
            q_nibbles[idx >> 1u] |= static_cast<uint8_t>(nib << 4u);
        }
        if (nib == 15) {
            write_uleb128(esc_bytes, q - 15);
        }
        if (k > 0) {
            const uint64_t mask = (uint64_t{1} << k) - 1ULL;
            uint64_t rem = z & mask;
            int rem_bits = k;
            while (rem_bits > 0) {
                int take = std::min(rem_bits, 64 - bitcnt);
                if (take > 0) {
                    const uint64_t take_mask = (take == 64) ? ~uint64_t{0} : ((uint64_t{1} << take) - 1ULL);
                    bitbuf |= (rem & take_mask) << bitcnt;
                    bitcnt += take;
                    rem >>= take;
                    rem_bits -= take;
                }
                while (bitcnt >= 8) {
                    rem_bytes.push_back(static_cast<uint8_t>(bitbuf & 0xFFu));
                    bitbuf >>= 8u;
                    bitcnt -= 8;
                }
            }
        }
    }
    if (bitcnt > 0) {
        rem_bytes.push_back(static_cast<uint8_t>(bitbuf & 0xFFu));
    }

    out.push_back(ZLAF_V6_SUBMODE_LPC_LMS);
    out.push_back(lpc_order);
    out.push_back(use_lms ? 1u : 0u);
    wr_u16_le(out, part_size);
    for (uint8_t j = 0; j < lpc_order; ++j) wr_i16_le(out, qlpc[j]);
    for (uint8_t j = 0; j < lpc_order; ++j) wr_i64_le(out, s[j]);
    if (!rice_k.empty()) out.insert(out.end(), rice_k.begin(), rice_k.end());
    wr_u32_le(out, static_cast<uint32_t>(q_nibbles.size()));
    if (!q_nibbles.empty()) out.insert(out.end(), q_nibbles.begin(), q_nibbles.end());
    wr_u32_le(out, static_cast<uint32_t>(esc_bytes.size()));
    if (!esc_bytes.empty()) out.insert(out.end(), esc_bytes.begin(), esc_bytes.end());
    wr_u32_le(out, static_cast<uint32_t>(rem_bytes.size()));
    if (!rem_bytes.empty()) out.insert(out.end(), rem_bytes.begin(), rem_bytes.end());
}

void encode_channel_best(
    std::vector<uint8_t> &out,
    const int64_t *s,
    size_t n,
    uint8_t sub_mode_hint,
    uint8_t use_lms,
    uint16_t part_size
) {
    if (sub_mode_hint == ZLAF_V6_SUBMODE_CONSTANT) {
        if (is_constant(s, n)) {
            encode_constant_channel(out, n ? s[0] : 0);
            return;
        }
        // Fallback if caller requested constant on non-constant data
        encode_byte_planes_channel(out, s, n);
        return;
    }
    if (sub_mode_hint == ZLAF_V6_SUBMODE_BYTE_PLANES) {
        encode_byte_planes_channel(out, s, n);
        return;
    }
    if (sub_mode_hint == ZLAF_V6_SUBMODE_LPC_LMS) {
        const uint8_t order = static_cast<uint8_t>(std::min<size_t>(n > 16 ? 8 : (n > 4 ? 4 : 0), 12));
        encode_lpc_lms_channel(out, s, n, order, use_lms, part_size);
        return;
    }

    // Auto-select smallest encoded representation
    if (is_constant(s, n)) {
        encode_constant_channel(out, n ? s[0] : 0);
        return;
    }

    std::vector<uint8_t> cand_bp;
    encode_byte_planes_channel(cand_bp, s, n);

    std::vector<uint8_t> best = std::move(cand_bp);
    const std::array<uint8_t, 3> orders = {4, 8, 12};
    for (uint8_t ord : orders) {
        if (n <= static_cast<size_t>(ord) + 16) continue;
        std::vector<uint8_t> cand_lpc;
        encode_lpc_lms_channel(cand_lpc, s, n, ord, use_lms, part_size);
        if (cand_lpc.size() < best.size()) {
            best = std::move(cand_lpc);
        }
    }
    out.insert(out.end(), best.begin(), best.end());
}

void apply_decorr_encode(
    std::vector<int64_t> &c0,
    std::vector<int64_t> &c1,
    uint8_t decorr_mode
) {
    const size_t n = c0.size();
    if (decorr_mode == ZLAF_V6_DECORR_LEFT_SIDE) {
        for (size_t i = 0; i < n; ++i) {
            const int64_t L = c0[i], R = c1[i];
            c0[i] = L;
            c1[i] = L - R;
        }
    } else if (decorr_mode == ZLAF_V6_DECORR_RIGHT_SIDE) {
        for (size_t i = 0; i < n; ++i) {
            const int64_t L = c0[i], R = c1[i];
            c0[i] = L - R;
            c1[i] = R;
        }
    } else if (decorr_mode == ZLAF_V6_DECORR_MID_SIDE) {
        for (size_t i = 0; i < n; ++i) {
            const int64_t L = c0[i], R = c1[i];
            const int64_t S = L - R;
            const int64_t M = R + (S >> 1);
            c0[i] = M;
            c1[i] = S;
        }
    }
}

int apply_decorr_decode(
    std::vector<int64_t> &c0,
    std::vector<int64_t> &c1,
    uint8_t decorr_mode
) {
    const size_t n = c0.size();
    if (decorr_mode == ZLAF_V6_DECORR_LEFT_SIDE) {
        for (size_t i = 0; i < n; ++i) {
            const int64_t L = c0[i];
            const int64_t S = c1[i];
            if (sub64_overflows(L, S)) return ZLAF_ERR_CORRUPT;
            c1[i] = L - S;
        }
    } else if (decorr_mode == ZLAF_V6_DECORR_RIGHT_SIDE) {
        for (size_t i = 0; i < n; ++i) {
            const int64_t S = c0[i];
            const int64_t R = c1[i];
            if (add64_overflows(R, S)) return ZLAF_ERR_CORRUPT;
            c0[i] = R + S;
        }
    } else if (decorr_mode == ZLAF_V6_DECORR_MID_SIDE) {
        for (size_t i = 0; i < n; ++i) {
            const int64_t M = c0[i];
            const int64_t S = c1[i];
            if (sub64_overflows(M, S >> 1)) return ZLAF_ERR_CORRUPT;
            const int64_t R = M - (S >> 1);
            if (add64_overflows(R, S)) return ZLAF_ERR_CORRUPT;
            const int64_t L = R + S;
            c0[i] = L;
            c1[i] = R;
        }
    }
    return ZLAF_OK;
}

uint8_t pick_best_decorr(const std::vector<int64_t> &L, const std::vector<int64_t> &R) {
    const size_t n = L.size();
    if (n < 16) return ZLAF_V6_DECORR_INDEPENDENT;
    const size_t step = (n > 8192) ? (n / 8192) : 1;
    double energy[4]{0.0, 0.0, 0.0, 0.0};
    for (size_t i = 0; i < n; i += step) {
        const int64_t l = L[i], r = R[i];
        const int64_t s = l - r;
        const int64_t m = r + (s >> 1);
        energy[0] += std::fabs(static_cast<double>(l)) + std::fabs(static_cast<double>(r));
        energy[1] += std::fabs(static_cast<double>(l)) + std::fabs(static_cast<double>(s));
        energy[2] += std::fabs(static_cast<double>(s)) + std::fabs(static_cast<double>(r));
        energy[3] += std::fabs(static_cast<double>(m)) + std::fabs(static_cast<double>(s));
    }
    uint8_t best = 0;
    for (uint8_t d = 1; d < 4; ++d) {
        if (energy[d] < energy[best] * 0.999) best = d;
    }
    return best;
}

int decode_channel(
    const uint8_t *data,
    size_t len,
    size_t &pos,
    uint32_t frame_count,
    std::vector<int64_t> &s_out
) {
    s_out.assign(frame_count, 0);
    if (pos >= len) return ZLAF_ERR_CORRUPT;
    const uint8_t sub_mode = data[pos++];

    if (sub_mode == ZLAF_V6_SUBMODE_CONSTANT) {
        if (pos + 8 > len) return ZLAF_ERR_CORRUPT;
        const int64_t val = rd_i64_le(data + pos);
        pos += 8;
        std::fill(s_out.begin(), s_out.end(), val);
        return ZLAF_OK;
    }

    if (sub_mode == ZLAF_V6_SUBMODE_BYTE_PLANES) {
        if (pos >= len) return ZLAF_ERR_CORRUPT;
        const uint8_t eb = data[pos++];
        if (eb < 1 || eb > 5) return ZLAF_ERR_CORRUPT;
        const size_t total_bytes = static_cast<size_t>(eb) * frame_count;
        if (total_bytes > len - pos) return ZLAF_ERR_CORRUPT;
        const uint8_t *planes = data + pos;
        pos += total_bytes;
        const uint32_t top_shift = static_cast<uint32_t>(eb - 1) * 8u;
        const uint64_t sign_mask = (eb < 8) ? (~uint64_t{0} << (static_cast<uint32_t>(eb) * 8u)) : 0ULL;
        for (uint32_t i = 0; i < frame_count; ++i) {
            uint64_t u = 0;
            for (uint8_t b = 0; b < eb; ++b) {
                u |= static_cast<uint64_t>(planes[static_cast<size_t>(b) * frame_count + i]) << (b * 8u);
            }
            if ((u >> (top_shift + 7u)) & 1ULL) {
                u |= sign_mask;
            }
            s_out[i] = static_cast<int64_t>(u);
        }
        return ZLAF_OK;
    }

    if (sub_mode == ZLAF_V6_SUBMODE_LPC_LMS) {
        if (len - pos < 4) return ZLAF_ERR_CORRUPT;
        const uint8_t lpc_order = data[pos++];
        const uint8_t use_lms = data[pos++];
        const uint16_t part_size = rd_u16_le(data + pos);
        pos += 2;
        if (lpc_order > 12 || use_lms > 1 || part_size < 16 || lpc_order > frame_count) {
            return ZLAF_ERR_CORRUPT;
        }
        const size_t coeff_bytes = static_cast<size_t>(lpc_order) * 2;
        const size_t warm_bytes = static_cast<size_t>(lpc_order) * 8;
        if (coeff_bytes + warm_bytes > len - pos) return ZLAF_ERR_CORRUPT;

        int16_t qlpc[12]{};
        for (uint8_t j = 0; j < lpc_order; ++j) {
            qlpc[j] = rd_i16_le(data + pos);
            pos += 2;
        }
        for (uint8_t j = 0; j < lpc_order; ++j) {
            s_out[j] = rd_i64_le(data + pos);
            pos += 8;
        }

        const size_t R = frame_count - lpc_order;
        const size_t P = (R == 0) ? 0 : ((R + part_size - 1) / part_size);
        if (P > len - pos) return ZLAF_ERR_CORRUPT;
        const uint8_t *rice_k = data + pos;
        pos += P;
        for (size_t p = 0; p < P; ++p) {
            if (rice_k[p] > 30) return ZLAF_ERR_CORRUPT;
        }

        if (len - pos < 4) return ZLAF_ERR_CORRUPT;
        const uint32_t q_len = rd_u32_le(data + pos);
        pos += 4;
        const size_t expect_q_len = (R + 1) / 2;
        if (q_len != expect_q_len || q_len > len - pos) return ZLAF_ERR_CORRUPT;
        const uint8_t *q_nibbles = data + pos;
        pos += q_len;

        if (len - pos < 4) return ZLAF_ERR_CORRUPT;
        const uint32_t esc_len = rd_u32_le(data + pos);
        pos += 4;
        if (esc_len > len - pos) return ZLAF_ERR_CORRUPT;
        const uint8_t *esc_bytes = data + pos;
        pos += esc_len;

        if (len - pos < 4) return ZLAF_ERR_CORRUPT;
        const uint32_t rem_len = rd_u32_le(data + pos);
        pos += 4;
        if (rem_len > len - pos) return ZLAF_ERR_CORRUPT;
        const uint8_t *rem_bytes = data + pos;
        pos += rem_len;

        size_t esc_pos = 0;
        size_t rem_pos = 0;
        uint64_t bitbuf = 0;
        int bitcnt = 0;

        int64_t w4[4]{0, 0, 0, 0};
        int64_t w8[8]{0, 0, 0, 0, 0, 0, 0, 0};
        int64_t hist[8]{0, 0, 0, 0, 0, 0, 0, 0};

        for (size_t idx = 0; idx < R; ++idx) {
            const uint8_t k = rice_k[idx / part_size];
            const uint8_t packed = q_nibbles[idx >> 1u];
            uint64_t q = ((idx & 1u) == 0) ? (packed & 0x0Fu) : (packed >> 4u);
            if (q == 15) {
                uint64_t extra = 0;
                if (!read_uleb128(esc_bytes, esc_len, esc_pos, extra)) return ZLAF_ERR_CORRUPT;
                if (extra > UINT64_MAX - 15) return ZLAF_ERR_CORRUPT;
                q += extra;
            }
            uint64_t rem = 0;
            if (k > 0) {
                while (bitcnt < static_cast<int>(k) && rem_pos < rem_len) {
                    bitbuf |= static_cast<uint64_t>(rem_bytes[rem_pos++]) << bitcnt;
                    bitcnt += 8;
                }
                if (bitcnt < static_cast<int>(k)) return ZLAF_ERR_CORRUPT;
                const uint64_t mask = (uint64_t{1} << k) - 1ULL;
                rem = bitbuf & mask;
                bitbuf >>= k;
                bitcnt -= k;
            }
            if (k > 0 && (q > (UINT64_MAX >> k))) return ZLAF_ERR_CORRUPT;
            const uint64_t z = (q << k) | rem;
            const int64_t res = zigzag_decode(z);

            const size_t i = lpc_order + idx;
            int64_t pred_lpc = 0;
            if (lpc_order > 0) {
                int64_t sum = 0;
                for (uint8_t j = 0; j < lpc_order; ++j) {
                    /* Overflow here means crafted warm-start / history values
                     * (valid streams stay <= ~2^46): reject as corrupt. */
                    if (mul64_overflows(static_cast<int64_t>(qlpc[j]), s_out[i - 1 - j])) return ZLAF_ERR_CORRUPT;
                    const int64_t prod = static_cast<int64_t>(qlpc[j]) * s_out[i - 1 - j];
                    if (add64_overflows(sum, prod)) return ZLAF_ERR_CORRUPT;
                    sum += prod;
                }
                if (add64_overflows(sum, 2048)) return ZLAF_ERR_CORRUPT;
                pred_lpc = (sum + 2048) >> 12;
            }
            if (use_lms) {
                int64_t pred_lms = 0;
                if (!lms_predict(w4, w8, hist, pred_lms)) return ZLAF_ERR_CORRUPT;
                if (add64_overflows(pred_lpc, pred_lms)) return ZLAF_ERR_CORRUPT;
                const int64_t pred = pred_lpc + pred_lms;
                if (add64_overflows(pred, res)) return ZLAF_ERR_CORRUPT;
                s_out[i] = pred + res;
                if (sub64_overflows(s_out[i], pred_lpc)) return ZLAF_ERR_CORRUPT;
                const int64_t err_lpc = s_out[i] - pred_lpc;
                lms_update(w4, w8, hist, res, err_lpc);
            } else {
                if (add64_overflows(pred_lpc, res)) return ZLAF_ERR_CORRUPT;
                s_out[i] = pred_lpc + res;
            }
        }
        return ZLAF_OK;
    }

    return ZLAF_ERR_CORRUPT;
}

} // namespace

int encode_chunk(
    const uint8_t *pcm_interleaved,
    size_t pcm_len,
    const ChunkEncodeOptions &opts,
    std::vector<uint8_t> &out_chunk,
    volatile int *cancel_flag
) {
    out_chunk.clear();
    if (cancel_flag && *cancel_flag) return ZLAF_ERR_CANCELLED;
    if (!pcm_interleaved || opts.channels < 1 || opts.channels > 8) return ZLAF_ERR_INVALID_ARG;
    if (opts.bit_depth != 8 && opts.bit_depth != 16 && opts.bit_depth != 24 && opts.bit_depth != 32) {
        return ZLAF_ERR_INVALID_ARG;
    }
    const uint16_t sw = static_cast<uint16_t>(opts.bit_depth / 8);
    const size_t frame_bytes = static_cast<size_t>(opts.channels) * sw;
    if (opts.num_frames == 0 || opts.num_frames > kMaxChunkFrames) return ZLAF_ERR_INVALID_ARG;
    if (pcm_len != static_cast<size_t>(opts.num_frames) * frame_bytes) return ZLAF_ERR_INVALID_ARG;

    std::vector<int64_t> interleaved;
    pcm_bytes_to_int64_interleaved(pcm_interleaved, opts.num_frames, opts.channels, sw, interleaved);

    std::vector<std::vector<int64_t>> ch_buf(opts.channels, std::vector<int64_t>(opts.num_frames));
    for (uint32_t i = 0; i < opts.num_frames; ++i) {
        for (uint8_t c = 0; c < opts.channels; ++c) {
            ch_buf[c][i] = interleaved[static_cast<size_t>(i) * opts.channels + c];
        }
    }

    uint8_t decorr = 0;
    if (opts.channels == 2) {
        if (opts.decorr_mode <= 3) {
            decorr = opts.decorr_mode;
        } else {
            decorr = pick_best_decorr(ch_buf[0], ch_buf[1]);
        }
        apply_decorr_encode(ch_buf[0], ch_buf[1], decorr);
    }

    std::vector<uint8_t> inner;
    inner.reserve(pcm_len / 2 + 128);
    const uint16_t ps = (opts.part_size >= 16) ? opts.part_size : 256;
    for (uint8_t c = 0; c < opts.channels; ++c) {
        if (cancel_flag && *cancel_flag) return ZLAF_ERR_CANCELLED;
        encode_channel_best(inner, ch_buf[c].data(), opts.num_frames, opts.sub_mode, opts.use_lms ? 1 : 0, ps);
    }
    if (inner.size() > kMaxInnerBytes) {
        // Fallback to BytePlanes if LpcLmsRice expanded unexpectedly
        inner.clear();
        for (uint8_t c = 0; c < opts.channels; ++c) {
            encode_byte_planes_channel(inner, ch_buf[c].data(), opts.num_frames);
        }
        if (inner.size() > kMaxInnerBytes) return ZLAF_ERR_OOM;
    }

    uint8_t comp_flag = ZLAF_V6_COMP_RAW;
    std::vector<uint8_t> payload;
    if (opts.comp_flags != 0) {
        const uint32_t preset = static_cast<uint32_t>(std::clamp(opts.compression_level, 0, 9));
        std::vector<uint8_t> xz_buf;
        int rc = xz_compress_bounded(
            inner.data(), inner.size(),
            preset, 128u, 0u, 1024u * 1024u, 3u, 0u, 2u, 0u,
            xz_buf, cancel_flag
        );
        if (rc == ZLAF_ERR_CANCELLED) return rc;
        if (rc == ZLAF_OK && !xz_buf.empty() && (opts.comp_flags == 1 || xz_buf.size() < inner.size())) {
            comp_flag = ZLAF_V6_COMP_XZ;
            payload = std::move(xz_buf);
        }
    }
    if (comp_flag == ZLAF_V6_COMP_RAW) {
        payload = std::move(inner);
    }

    const uint32_t inner_sz = (comp_flag == ZLAF_V6_COMP_XZ)
        ? static_cast<uint32_t>(inner.size())
        : static_cast<uint32_t>(payload.size());

    out_chunk.reserve(kChunkHeaderSize + payload.size());
    out_chunk.insert(out_chunk.end(), kChunkMagic, kChunkMagic + 4);
    wr_u32_le(out_chunk, opts.num_frames);
    out_chunk.push_back(opts.channels);
    out_chunk.push_back(opts.bit_depth);
    out_chunk.push_back(decorr);
    out_chunk.push_back(comp_flag);
    wr_u32_le(out_chunk, inner_sz);
    out_chunk.insert(out_chunk.end(), payload.begin(), payload.end());
    return ZLAF_OK;
}

int decode_chunk(
    const uint8_t *chunk_data,
    size_t chunk_len,
    DecodedChunk &out,
    volatile int *cancel_flag
) {
    out = DecodedChunk{};
    if (cancel_flag && *cancel_flag) return ZLAF_ERR_CANCELLED;
    if (!chunk_data || chunk_len < kChunkHeaderSize) return ZLAF_ERR_CORRUPT;
    if (std::memcmp(chunk_data, kChunkMagic, 4) != 0) return ZLAF_ERR_CORRUPT;

    const uint32_t frame_count = rd_u32_le(chunk_data + 4);
    const uint8_t channels = chunk_data[8];
    const uint8_t bit_depth = chunk_data[9];
    const uint8_t decorr = chunk_data[10];
    const uint8_t comp_flags = chunk_data[11];
    const uint32_t inner_bytes = rd_u32_le(chunk_data + 12);

    if (frame_count < 1 || frame_count > kMaxChunkFrames) return ZLAF_ERR_CORRUPT;
    if (channels < 1 || channels > 8) return ZLAF_ERR_CORRUPT;
    if (bit_depth != 8 && bit_depth != 16 && bit_depth != 24 && bit_depth != 32) return ZLAF_ERR_CORRUPT;
    if (decorr > 3 || (decorr != 0 && channels != 2)) return ZLAF_ERR_CORRUPT;
    if (comp_flags != ZLAF_V6_COMP_RAW && comp_flags != ZLAF_V6_COMP_XZ) return ZLAF_ERR_CORRUPT;
    if (inner_bytes == 0 || inner_bytes > kMaxInnerBytes) return ZLAF_ERR_CORRUPT;

    const uint8_t *payload = chunk_data + kChunkHeaderSize;
    const size_t payload_len = chunk_len - kChunkHeaderSize;

    std::vector<uint8_t> decomp;
    const uint8_t *inner_ptr = nullptr;
    size_t inner_len = 0;

    if (comp_flags == ZLAF_V6_COMP_RAW) {
        if (payload_len != inner_bytes) return ZLAF_ERR_CORRUPT;
        inner_ptr = payload;
        inner_len = payload_len;
    } else {
        int rc = xz_decompress(payload, payload_len, decomp, cancel_flag, 64ull * 1024ull * 1024ull, inner_bytes);
        if (rc != ZLAF_OK) return rc;
        if (decomp.size() != inner_bytes) return ZLAF_ERR_CORRUPT;
        inner_ptr = decomp.data();
        inner_len = decomp.size();
    }

    std::vector<std::vector<int64_t>> ch_buf(channels);
    size_t pos = 0;
    for (uint8_t c = 0; c < channels; ++c) {
        if (cancel_flag && *cancel_flag) return ZLAF_ERR_CANCELLED;
        int rc = decode_channel(inner_ptr, inner_len, pos, frame_count, ch_buf[c]);
        if (rc != ZLAF_OK) return rc;
    }
    if (pos != inner_len) return ZLAF_ERR_CORRUPT;

    if (channels == 2 && decorr != 0) {
        const int decorr_rc = apply_decorr_decode(ch_buf[0], ch_buf[1], decorr);
        if (decorr_rc != ZLAF_OK) return decorr_rc;
    }

    const int sw = bit_depth / 8;
    const size_t total_bytes = static_cast<size_t>(frame_count) * static_cast<size_t>(channels) * static_cast<size_t>(sw);
    out.pcm.resize(total_bytes);
    uint8_t *dst = out.pcm.data();
    for (uint32_t i = 0; i < frame_count; ++i) {
        for (uint8_t c = 0; c < channels; ++c) {
            write_one_pcm_sample(dst, ch_buf[c][i], sw);
            dst += sw;
        }
    }
    out.frame_count = frame_count;
    out.channels = channels;
    out.bit_depth = bit_depth;
    out.decorr_mode = decorr;
    out.comp_flags = comp_flags;
    return ZLAF_OK;
}

} // namespace zlaf::v6
