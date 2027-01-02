#include "zlaf/zlaf_core.h"

#include "sha256.hpp"
#include "thread_pool.hpp"
#include "wav_io.hpp"
#include "xz_codec.hpp"
#include "zlaf_v7_codec.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <numeric>
#include <string>
#include <vector>

namespace {

uint32_t crc32_ieee(const uint8_t *data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            const uint32_t mask = 0u - (crc & 1u);
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

void emit_encode_event(
    const zlaf_encode_options_t *options,
    zlaf_encode_progress_event_t &ev
) {
    if (!options || !options->event_cb) return;
    ev.struct_size = static_cast<uint32_t>(sizeof(zlaf_encode_progress_event_t));
    options->event_cb(&ev, options->event_user_data);
}

} // namespace

namespace {

/* Phase 2 (BZMR cutover): the single-track container writer emits v8
 * (magic 7ZLAF\x08, v5-identical 40-byte header layout, BZMR payloads).
 * v5 stays READABLE (legacy dispatch in zlaf_decoder/media_tags); MAGIC_V5 is
 * kept only as documentation of the legacy wire. */
constexpr uint8_t MAGIC_V5[6] = {'7', 'Z', 'L', 'A', 'F', 0x05};
constexpr uint8_t MAGIC_V8[6] = {'7', 'Z', 'L', 'A', 'F', 0x08};
constexpr uint8_t ART_MAGIC_LZMA[6] = {'7', 'Z', 'A', 'R', 'T', 0x01};

struct ProfileConfig {
    const char *name;
    int super_block;
    int min_block;
    int max_order;
    int cross_radius;
    bool use_lms;
    int part_size;
    std::array<int, 3> cand_part_sizes;
    uint32_t preset;
    uint32_t nice_len;
    uint32_t depth;
    uint32_t max_dict;
    uint32_t art_max_dict;
    bool test_rem_lzma;
};

constexpr ProfileConfig PROFILE_FAST = {
    "Fast", 8192, 2048, 36, 6, true, 256, {128, 256, 512},
    6u, 160u, 0u, 4u * 1024u * 1024u, 1u * 1024u * 1024u, true
};

constexpr ProfileConfig PROFILE_AGGRESSIVE = {
    "Aggressive", 16384, 2048, 48, 8, true, 128, {128, 256, 512},
    7u, 224u, 0u, 6u * 1024u * 1024u, 2u * 1024u * 1024u, true
};

constexpr ProfileConfig PROFILE_INSANE = {
    "Insane", 16384, 2048, 64, 10, true, 128, {128, 256, 512},
    8u, 273u, 0u, 8u * 1024u * 1024u, 2u * 1024u * 1024u, true
};

const ProfileConfig &resolve_profile(std::string_view backend_id, const char *classic_profile) {
    if (backend_id != ZLAF_BACKEND_CLASSIC || !classic_profile) {
        return PROFILE_FAST;
    }
    std::string_view p(classic_profile);
    if (p.starts_with("Insane") || p.starts_with("insane")) return PROFILE_INSANE;
    if (p.starts_with("Aggressive") || p.starts_with("aggressive")) return PROFILE_AGGRESSIVE;
    return PROFILE_FAST;
}

void copy_cstr_s(char *dst, size_t cap, std::string_view src) {
    if (!dst || cap == 0) return;
    size_t n = std::min(cap - 1, src.size());
    if (n > 0) std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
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

inline uint64_t zigzag_encode(int64_t r) noexcept {
    return (static_cast<uint64_t>(r) << 1u) ^ static_cast<uint64_t>(r >> 63);
}

double estimate_res_bits_calibrated(const int64_t *res, size_t n, int part_size) noexcept {
    if (n == 0 || part_size <= 0) return 0.0;
    double cost = 0.0;
    size_t ps = static_cast<size_t>(part_size);
    size_t pos = 0;
    while (pos < n) {
        size_t L = std::min(ps, n - pos);
        double sum_z = 0.0;
        for (size_t i = 0; i < L; ++i) {
            sum_z += static_cast<double>(zigzag_encode(res[pos + i]));
        }
        double mean = sum_z / static_cast<double>(L);
        int k = 0;
        if (mean > 0.75) {
            double lv = std::floor(std::log2(std::max(mean * 0.58, 1e-9)));
            k = std::clamp<int>(static_cast<int>(lv), 0, 24);
        }
        double sum_qm = 0.0;
        size_t esc_cnt = 0;
        for (size_t i = 0; i < L; ++i) {
            uint64_t q = zigzag_encode(res[pos + i]) >> static_cast<uint32_t>(k);
            if (q >= 15ULL) {
                sum_qm += 15.0;
                ++esc_cnt;
            } else {
                sum_qm += static_cast<double>(q);
            }
        }
        double qm = sum_qm / static_cast<double>(L);
        double hq = (qm > 1e-12) ? ((qm + 1.0) * std::log2(qm + 1.0) - qm * std::log2(qm)) : 0.0;
        cost += static_cast<double>(L) * (static_cast<double>(k) + 0.94 * hq + 0.08)
              + static_cast<double>(esc_cnt) * 7.2 + 2.4;
        pos += L;
    }
    return cost;
}

bool cholesky_lower(const std::vector<double> &A, int p, std::vector<double> &L_out) noexcept {
    L_out.assign(static_cast<size_t>(p * p), 0.0);
    for (int i = 0; i < p; ++i) {
        for (int j = 0; j <= i; ++j) {
            double sum = A[static_cast<size_t>(i * p + j)];
            for (int k = 0; k < j; ++k) {
                sum -= L_out[static_cast<size_t>(i * p + k)] * L_out[static_cast<size_t>(j * p + k)];
            }
            if (i == j) {
                if (!(sum > 1e-18) || !std::isfinite(sum)) return false;
                L_out[static_cast<size_t>(i * p + i)] = std::sqrt(sum);
            } else {
                L_out[static_cast<size_t>(i * p + j)] = sum / L_out[static_cast<size_t>(j * p + j)];
            }
        }
    }
    return true;
}

bool solve_spd_system(std::vector<double> A, std::vector<double> b, int dim, std::vector<double> &x_out) noexcept {
    std::vector<double> L;
    if (cholesky_lower(A, dim, L)) {
        std::vector<double> z(static_cast<size_t>(dim), 0.0);
        for (int i = 0; i < dim; ++i) {
            double s = b[static_cast<size_t>(i)];
            for (int k = 0; k < i; ++k) s -= L[static_cast<size_t>(i * dim + k)] * z[static_cast<size_t>(k)];
            z[static_cast<size_t>(i)] = s / L[static_cast<size_t>(i * dim + i)];
        }
        x_out.assign(static_cast<size_t>(dim), 0.0);
        for (int i = dim - 1; i >= 0; --i) {
            double s = z[static_cast<size_t>(i)];
            for (int k = i + 1; k < dim; ++k) s -= L[static_cast<size_t>(k * dim + i)] * x_out[static_cast<size_t>(k)];
            x_out[static_cast<size_t>(i)] = s / L[static_cast<size_t>(i * dim + i)];
            if (!std::isfinite(x_out[static_cast<size_t>(i)])) return false;
        }
        return true;
    }

    /* Fallback: Gaussian elimination with partial pivoting */
    for (int col = 0; col < dim; ++col) {
        int piv = col;
        double best = std::abs(A[static_cast<size_t>(col * dim + col)]);
        for (int r = col + 1; r < dim; ++r) {
            double v = std::abs(A[static_cast<size_t>(r * dim + col)]);
            if (v > best) { best = v; piv = r; }
        }
        if (best < 1e-18) return false;
        if (piv != col) {
            for (int c = col; c < dim; ++c) {
                std::swap(A[static_cast<size_t>(col * dim + c)], A[static_cast<size_t>(piv * dim + c)]);
            }
            std::swap(b[static_cast<size_t>(col)], b[static_cast<size_t>(piv)]);
        }
        double diag = A[static_cast<size_t>(col * dim + col)];
        for (int r = col + 1; r < dim; ++r) {
            double f = A[static_cast<size_t>(r * dim + col)] / diag;
            for (int c = col; c < dim; ++c) {
                A[static_cast<size_t>(r * dim + c)] -= f * A[static_cast<size_t>(col * dim + c)];
            }
            b[static_cast<size_t>(r)] -= f * b[static_cast<size_t>(col)];
        }
    }
    x_out.assign(static_cast<size_t>(dim), 0.0);
    for (int i = dim - 1; i >= 0; --i) {
        double s = b[static_cast<size_t>(i)];
        for (int c = i + 1; c < dim; ++c) s -= A[static_cast<size_t>(i * dim + c)] * x_out[static_cast<size_t>(c)];
        x_out[static_cast<size_t>(i)] = s / A[static_cast<size_t>(i * dim + i)];
        if (!std::isfinite(x_out[static_cast<size_t>(i)])) return false;
    }
    return true;
}

struct ChannelLpcResult {
    uint8_t order = 0;
    uint8_t has_cross = 0;
    uint8_t shift = 0;
    std::vector<int16_t> q_self;
    std::vector<int16_t> q_cross;
    std::vector<int64_t> warmup;
    std::vector<int64_t> residual;
    double cost = 0.0;
};

void apply_joint_lpc_residuals(
    const int64_t *x,
    int n,
    const std::vector<int16_t> &q_self,
    const std::vector<int16_t> &q_cross,
    int shift,
    const int64_t *y_pad,
    std::vector<int64_t> &res_out
) {
    int p = static_cast<int>(q_self.size());
    int c = static_cast<int>(q_cross.size());
    if (p == 0 && c == 0) {
        res_out.assign(x, x + n);
        return;
    }
    if (n <= p) {
        res_out.clear();
        return;
    }
    res_out.resize(static_cast<size_t>(n - p));
    for (int t = p; t < n; ++t) {
        int64_t acc = 0;
        for (int k = 0; k < p; ++k) {
            acc += static_cast<int64_t>(q_self[static_cast<size_t>(k)]) * x[t - 1 - k];
        }
        if (c > 0 && y_pad) {
            const int64_t *yp = y_pad + t;
            for (int j = 0; j < c; ++j) {
                acc += static_cast<int64_t>(q_cross[static_cast<size_t>(j)]) * yp[j];
            }
        }
        res_out[static_cast<size_t>(t - p)] = x[t] - (acc >> shift);
    }
}

std::vector<std::pair<std::vector<int16_t>, int>> quantize_coeffs_candidates(const std::vector<double> &a) {
    std::vector<std::pair<std::vector<int16_t>, int>> out;
    if (a.empty()) {
        out.emplace_back(std::vector<int16_t>{}, 0);
        return out;
    }
    double max_abs = 0.0;
    for (double v : a) {
        if (!std::isfinite(v)) return out;
        max_abs = std::max(max_abs, std::abs(v));
    }
    if (max_abs < 1e-9) return out;
    int bits = static_cast<int>(std::ceil(std::log2(max_abs + 1e-12)));
    int top_shift = std::clamp(15 - bits, 0, 15);
    while (top_shift >= 0) {
        bool ok = true;
        double scale = static_cast<double>(1 << top_shift);
        for (double v : a) {
            long long q = std::llround(v * scale);
            if (std::abs(q) > 32767LL) { ok = false; break; }
        }
        if (ok) break;
        --top_shift;
    }
    if (top_shift < 0) return out;

    auto make_q = [&](int sh) {
        std::vector<int16_t> q(a.size());
        double scale = static_cast<double>(1 << sh);
        for (size_t i = 0; i < a.size(); ++i) {
            q[i] = static_cast<int16_t>(std::clamp<long long>(std::llround(a[i] * scale), -32767LL, 32767LL));
        }
        return q;
    };
    out.emplace_back(make_q(top_shift), top_shift);
    if (top_shift >= 2) {
        auto q2 = make_q(top_shift - 1);
        bool any_nz = false;
        for (int16_t v : q2) if (v != 0) { any_nz = true; break; }
        if (any_nz) out.emplace_back(std::move(q2), top_shift - 1);
    }
    return out;
}

ChannelLpcResult find_best_lpc_channel(
    const int64_t *x,
    int n,
    int max_order,
    int sample_width,
    int part_size,
    const int64_t *y_ref = nullptr,
    int cross_radius = 0
) {
    constexpr double OVERHEAD_BASE = 24.0;
    ChannelLpcResult best;
    best.residual.assign(x, x + n);
    best.cost = OVERHEAD_BASE + estimate_res_bits_calibrated(best.residual.data(), best.residual.size(), part_size);
    if (n <= 4) return best;

    bool all_same = true;
    for (int i = 1; i < n; ++i) {
        if (x[i] != x[0]) { all_same = false; break; }
    }
    if (all_same) {
        if (x[0] != 0) {
            double c1 = OVERHEAD_BASE + 14.0 + sample_width * 8.0;
            if (c1 < best.cost) {
                best.order = 1;
                best.q_self = {1};
                best.warmup = {x[0]};
                best.residual.assign(static_cast<size_t>(n - 1), 0);
                best.cost = c1;
            }
        }
        return best;
    }

    /* Screen FLAC fixed predictors (orders 1..4, shift=0) */
    static const std::array<std::vector<int16_t>, 4> FIXED_Q = {{
        {1}, {2, -1}, {3, -3, 1}, {4, -6, 4, -1}
    }};
    int best_fp = 1;
    double best_fsum = 1e300;
    std::vector<int64_t> best_fres;
    std::vector<int64_t> tmp_res;
    for (int p = 1; p <= 4; ++p) {
        apply_joint_lpc_residuals(x, n, FIXED_Q[static_cast<size_t>(p - 1)], {}, 0, nullptr, tmp_res);
        double s = 0.0;
        for (int64_t v : tmp_res) s += std::abs(static_cast<double>(v));
        if (s < best_fsum) {
            best_fsum = s;
            best_fp = p;
            best_fres = tmp_res;
        }
    }
    double fcost = OVERHEAD_BASE + best_fp * 8.0 + best_fp * sample_width * 7.5
                 + estimate_res_bits_calibrated(best_fres.data(), best_fres.size(), part_size);
    if (fcost < best.cost) {
        best.cost = fcost;
        best.order = static_cast<uint8_t>(best_fp);
        best.q_self = FIXED_Q[static_cast<size_t>(best_fp - 1)];
        best.residual = std::move(best_fres);
    }

    int eff_p = std::min(max_order, n - 8);
    if (eff_p < 2) {
        if (best.order > 0) best.warmup.assign(x, x + best.order);
        return best;
    }

    std::vector<double> xf(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) xf[static_cast<size_t>(i)] = static_cast<double>(x[i]);

    /* Exact 1D covariance G_xx (eff_p x eff_p) via boundary recurrence */
    double y_energy = 0.0;
    for (int t = eff_p; t < n; ++t) y_energy += xf[static_cast<size_t>(t)] * xf[static_cast<size_t>(t)];
    if (y_energy <= 1e-12) {
        if (best.order > 0) best.warmup.assign(x, x + best.order);
        return best;
    }

    std::vector<double> rhs_x(static_cast<size_t>(eff_p), 0.0);
    for (int j = 0; j < eff_p; ++j) {
        double s = 0.0;
        int lag = j + 1;
        for (int t = eff_p; t < n; ++t) s += xf[static_cast<size_t>(t)] * xf[static_cast<size_t>(t - lag)];
        rhs_x[static_cast<size_t>(j)] = s;
    }

    std::vector<double> G_xx(static_cast<size_t>(eff_p * eff_p), 0.0);
    G_xx[0] = y_energy + xf[static_cast<size_t>(eff_p - 1)] * xf[static_cast<size_t>(eff_p - 1)]
                       - xf[static_cast<size_t>(n - 1)] * xf[static_cast<size_t>(n - 1)];
    for (int j = 1; j < eff_p; ++j) {
        double val = rhs_x[static_cast<size_t>(j - 1)]
                   + xf[static_cast<size_t>(eff_p - 1)] * xf[static_cast<size_t>(eff_p - 1 - j)]
                   - xf[static_cast<size_t>(n - 1)] * xf[static_cast<size_t>(n - 1 - j)];
        G_xx[static_cast<size_t>(j)] = val;
        G_xx[static_cast<size_t>(j * eff_p)] = val;
    }
    for (int i = 1; i < eff_p; ++i) {
        double xi_h = xf[static_cast<size_t>(eff_p - 1 - i)];
        double xi_t = xf[static_cast<size_t>(n - 1 - i)];
        G_xx[static_cast<size_t>(i * eff_p + i)] =
            G_xx[static_cast<size_t>((i - 1) * eff_p + (i - 1))] + xi_h * xi_h - xi_t * xi_t;
        for (int j = i + 1; j < eff_p; ++j) {
            double val = G_xx[static_cast<size_t>((i - 1) * eff_p + (j - 1))]
                       + xi_h * xf[static_cast<size_t>(eff_p - 1 - j)]
                       - xi_t * xf[static_cast<size_t>(n - 1 - j)];
            G_xx[static_cast<size_t>(i * eff_p + j)] = val;
            G_xx[static_cast<size_t>(j * eff_p + i)] = val;
        }
    }

    int M = n - eff_p;
    double diag_sum = 0.0;
    for (int i = 0; i < eff_p; ++i) diag_sum += G_xx[static_cast<size_t>(i * eff_p + i)];
    double diag_mean = diag_sum / eff_p;

    struct CandW {
        double mdl;
        int p;
        int hc;
        std::vector<double> w;
    };
    std::vector<CandW> cands;

    for (double reg : {1e-7, 2e-5}) {
        std::vector<double> G_reg = G_xx;
        for (int i = 0; i < eff_p; ++i) {
            G_reg[static_cast<size_t>(i * eff_p + i)] += diag_mean * reg + 1e-9;
        }
        std::vector<double> L;
        if (!cholesky_lower(G_reg, eff_p, L)) continue;

        std::vector<double> z(static_cast<size_t>(eff_p), 0.0);
        for (int i = 0; i < eff_p; ++i) {
            double s = rhs_x[static_cast<size_t>(i)];
            for (int k = 0; k < i; ++k) s -= L[static_cast<size_t>(i * eff_p + k)] * z[static_cast<size_t>(k)];
            z[static_cast<size_t>(i)] = s / L[static_cast<size_t>(i * eff_p + i)];
        }

        std::vector<std::pair<double, int>> mdls(static_cast<size_t>(eff_p));
        double cum_z2 = 0.0;
        for (int i = 0; i < eff_p; ++i) {
            cum_z2 += z[static_cast<size_t>(i)] * z[static_cast<size_t>(i)];
            double sse = std::max(1e-12, y_energy - cum_z2);
            int p = i + 1;
            double mdl = 0.5 * M * std::log2(sse / M) + p * (11.5 + sample_width * 7.0);
            mdls[static_cast<size_t>(i)] = {mdl, p};
        }
        std::sort(mdls.begin(), mdls.end(), [](const auto &a, const auto &b) { return a.first < b.first; });

        std::vector<int> picked;
        size_t max_pick = (reg == 1e-7) ? 2 : 1;
        for (const auto &[mdl_val, p] : mdls) {
            bool far_enough = true;
            for (int pp : picked) if (std::abs(p - pp) < 3) { far_enough = false; break; }
            if (!far_enough) continue;

            std::vector<double> w(static_cast<size_t>(p), 0.0);
            bool ok = true;
            for (int i = p - 1; i >= 0; --i) {
                double s = z[static_cast<size_t>(i)];
                for (int k = i + 1; k < p; ++k) s -= L[static_cast<size_t>(k * eff_p + i)] * w[static_cast<size_t>(k)];
                w[static_cast<size_t>(i)] = s / L[static_cast<size_t>(i * eff_p + i)];
                if (!std::isfinite(w[static_cast<size_t>(i)])) { ok = false; break; }
            }
            if (ok) {
                cands.push_back({mdl_val, p, 0, std::move(w)});
                picked.push_back(p);
                if (picked.size() >= max_pick) break;
            }
        }
        if (!cands.empty() && reg == 1e-7) break;
    }

    std::vector<int64_t> y_pad;
    if (y_ref && cross_radius > 0 && n > eff_p + 2 * cross_radius + 8) {
        int c_taps = 2 * cross_radius + 1;
        y_pad.assign(static_cast<size_t>(n + 2 * cross_radius), 0);
        std::memcpy(y_pad.data() + cross_radius, y_ref, static_cast<size_t>(n) * sizeof(int64_t));

        size_t pr_len = best.residual.size();
        size_t off_r = static_cast<size_t>(n) - pr_len;
        double e_pr = 0.0, e_ya = 0.0, dot0 = 0.0;
        for (size_t i = 0; i < pr_len; ++i) {
            double rv = static_cast<double>(best.residual[i]);
            double yv = static_cast<double>(y_pad[static_cast<size_t>(cross_radius) + off_r + i]);
            e_pr += rv * rv;
            e_ya += yv * yv;
            dot0 += rv * yv;
        }
        double r2 = (e_pr * e_ya > 1e-12) ? ((dot0 * dot0) / (e_pr * e_ya)) : 0.0;
        if (r2 >= 0.012) {
            std::vector<double> yf_pad(y_pad.size());
            for (size_t i = 0; i < y_pad.size(); ++i) yf_pad[i] = static_cast<double>(y_pad[i]);

            std::vector<double> rhs_y(static_cast<size_t>(c_taps), 0.0);
            for (int j = 0; j < c_taps; ++j) {
                double s = 0.0;
                for (int t = eff_p; t < n; ++t) s += xf[static_cast<size_t>(t)] * yf_pad[static_cast<size_t>(t + j)];
                rhs_y[static_cast<size_t>(j)] = s;
            }
            std::vector<double> G_yy(static_cast<size_t>(c_taps * c_taps), 0.0);
            for (int i = 0; i < c_taps; ++i) {
                for (int j = i; j < c_taps; ++j) {
                    double s = 0.0;
                    for (int t = eff_p; t < n; ++t) {
                        s += yf_pad[static_cast<size_t>(t + i)] * yf_pad[static_cast<size_t>(t + j)];
                    }
                    G_yy[static_cast<size_t>(i * c_taps + j)] = s;
                    G_yy[static_cast<size_t>(j * c_taps + i)] = s;
                }
            }
            std::vector<double> G_xy(static_cast<size_t>(eff_p * c_taps), 0.0);
            for (int i = 0; i < eff_p; ++i) {
                for (int j = 0; j < c_taps; ++j) {
                    double s = 0.0;
                    for (int t = eff_p; t < n; ++t) {
                        s += xf[static_cast<size_t>(t - 1 - i)] * yf_pad[static_cast<size_t>(t + j)];
                    }
                    G_xy[static_cast<size_t>(i * c_taps + j)] = s;
                }
            }

            std::vector<int> self_orders;
            for (const auto &cw : cands) if (cw.hc == 0) self_orders.push_back(cw.p);
            self_orders.push_back(std::min(16, eff_p));
            std::sort(self_orders.begin(), self_orders.end());
            self_orders.erase(std::unique(self_orders.begin(), self_orders.end()), self_orders.end());
            if (self_orders.size() > 2) self_orders.resize(2);

            double y_diag = 0.0;
            for (int i = 0; i < c_taps; ++i) y_diag += G_yy[static_cast<size_t>(i * c_taps + i)];
            y_diag /= c_taps;
            double j_reg = std::max(diag_mean, y_diag) * 1e-6 + 1e-9;

            for (int p : self_orders) {
                int dim = p + c_taps;
                std::vector<double> G_j(static_cast<size_t>(dim * dim), 0.0);
                for (int i = 0; i < p; ++i) {
                    for (int j = 0; j < p; ++j) G_j[static_cast<size_t>(i * dim + j)] = G_xx[static_cast<size_t>(i * eff_p + j)];
                    for (int j = 0; j < c_taps; ++j) {
                        double v = G_xy[static_cast<size_t>(i * c_taps + j)];
                        G_j[static_cast<size_t>(i * dim + (p + j))] = v;
                        G_j[static_cast<size_t>((p + j) * dim + i)] = v;
                    }
                }
                for (int i = 0; i < c_taps; ++i) {
                    for (int j = 0; j < c_taps; ++j) {
                        G_j[static_cast<size_t>((p + i) * dim + (p + j))] = G_yy[static_cast<size_t>(i * c_taps + j)];
                    }
                }
                for (int i = 0; i < dim; ++i) G_j[static_cast<size_t>(i * dim + i)] += j_reg;
                std::vector<double> rhs_j(static_cast<size_t>(dim));
                for (int i = 0; i < p; ++i) rhs_j[static_cast<size_t>(i)] = rhs_x[static_cast<size_t>(i)];
                for (int j = 0; j < c_taps; ++j) rhs_j[static_cast<size_t>(p + j)] = rhs_y[static_cast<size_t>(j)];

                std::vector<double> w_j;
                if (solve_spd_system(std::move(G_j), rhs_j, dim, w_j)) {
                    double dot_wr = 0.0;
                    for (int i = 0; i < dim; ++i) dot_wr += w_j[static_cast<size_t>(i)] * rhs_j[static_cast<size_t>(i)];
                    double sse_j = std::max(1e-12, y_energy - dot_wr);
                    double mdl_j = 0.5 * M * std::log2(sse_j / M) + dim * 11.5 + p * sample_width * 7.0;
                    cands.push_back({mdl_j, p, 1, std::move(w_j)});
                }
            }
        }
    }

    std::sort(cands.begin(), cands.end(), [](const CandW &a, const CandW &b) { return a.mdl < b.mdl; });
    size_t eval_lim = std::min<size_t>(3, cands.size());
    for (size_t ci = 0; ci < eval_lim; ++ci) {
        const auto &cw = cands[ci];
        auto q_opts = quantize_coeffs_candidates(cw.w);
        for (size_t qi = 0; qi < std::min<size_t>(2, q_opts.size()); ++qi) {
            const auto &[q_all, shift] = q_opts[qi];
            std::vector<int16_t> q_s(q_all.begin(), q_all.begin() + cw.p);
            std::vector<int16_t> q_c;
            if (cw.hc) q_c.assign(q_all.begin() + cw.p, q_all.end());
            apply_joint_lpc_residuals(x, n, q_s, q_c, shift, cw.hc ? y_pad.data() : nullptr, tmp_res);

            double coeff_bits = 0.0;
            for (int16_t qv : q_all) {
                coeff_bits += std::log2(std::abs(static_cast<double>(qv)) + 2.0) * 1.35 + 2.5;
            }
            double cost = OVERHEAD_BASE + coeff_bits + cw.p * sample_width * 6.5
                        + estimate_res_bits_calibrated(tmp_res.data(), tmp_res.size(), part_size);
            if (cost < best.cost) {
                best.cost = cost;
                best.order = static_cast<uint8_t>(cw.p);
                best.has_cross = static_cast<uint8_t>(cw.hc);
                best.shift = static_cast<uint8_t>(shift);
                best.q_self = std::move(q_s);
                best.q_cross = std::move(q_c);
                best.residual = tmp_res;
            }
        }
    }

    if (best.order > 0) best.warmup.assign(x, x + best.order);
    else best.warmup.clear();
    return best;
}

struct EncodedBlock {
    uint16_t len = 0;
    uint8_t stereo_mode = 0;
    std::vector<ChannelLpcResult> channels;
    double cost = 0.0;
};

EncodedBlock encode_single_block(
    const int64_t *interleaved,
    int blen,
    int channels,
    int max_order,
    int cross_radius,
    int sample_width,
    int part_size
) {
    EncodedBlock out;
    out.len = static_cast<uint16_t>(blen);
    if (channels == 2) {
        std::vector<int64_t> L(static_cast<size_t>(blen)), R(static_cast<size_t>(blen));
        std::vector<int64_t> M(static_cast<size_t>(blen)), S(static_cast<size_t>(blen));
        for (int t = 0; t < blen; ++t) {
            int64_t lv = interleaved[2 * t];
            int64_t rv = interleaved[2 * t + 1];
            int64_t sv = lv - rv;
            int64_t mv = rv + (sv >> 1);
            L[static_cast<size_t>(t)] = lv;
            R[static_cast<size_t>(t)] = rv;
            S[static_cast<size_t>(t)] = sv;
            M[static_cast<size_t>(t)] = mv;
        }

        auto rL0 = find_best_lpc_channel(L.data(), blen, max_order, sample_width, part_size);
        auto rR0 = find_best_lpc_channel(R.data(), blen, max_order, sample_width, part_size);
        auto rM0 = find_best_lpc_channel(M.data(), blen, max_order, sample_width, part_size);
        auto rS0 = find_best_lpc_channel(S.data(), blen, max_order, sample_width, part_size);

        double lr_cost = rL0.cost + rR0.cost + 32.0;
        double ms_cost = rM0.cost + rS0.cost + 32.0;

        uint8_t best_mode = (ms_cost < lr_cost) ? 3 : 1;
        double best_cost = std::min(lr_cost, ms_cost);
        ChannelLpcResult best_c0 = (best_mode == 3) ? rM0 : rL0;
        ChannelLpcResult best_c1 = (best_mode == 3) ? rS0 : rR0;

        if (cross_radius > 0) {
            if (ms_cost <= lr_cost * 1.03) {
                auto rS_M = find_best_lpc_channel(S.data(), blen, max_order, sample_width, part_size, M.data(), cross_radius);
                double c = rM0.cost + rS_M.cost + 32.0;
                if (c < best_cost) {
                    best_cost = c; best_mode = 3; best_c0 = rM0; best_c1 = std::move(rS_M);
                }
            }
            if (lr_cost <= ms_cost * 1.03) {
                if (rL0.cost <= rR0.cost) {
                    auto rR_L = find_best_lpc_channel(R.data(), blen, max_order, sample_width, part_size, L.data(), cross_radius);
                    double c = rL0.cost + rR_L.cost + 32.0;
                    if (c < best_cost) {
                        best_cost = c; best_mode = 1; best_c0 = rL0; best_c1 = std::move(rR_L);
                    }
                } else {
                    auto rL_R = find_best_lpc_channel(L.data(), blen, max_order, sample_width, part_size, R.data(), cross_radius);
                    double c = rR0.cost + rL_R.cost + 32.0;
                    if (c < best_cost) {
                        best_cost = c; best_mode = 2; best_c0 = rR0; best_c1 = std::move(rL_R);
                    }
                }
            }
        }
        out.stereo_mode = best_mode;
        out.cost = best_cost;
        out.channels = {std::move(best_c0), std::move(best_c1)};
        return out;
    }

    out.stereo_mode = 0;
    out.cost = 32.0;
    out.channels.resize(static_cast<size_t>(channels));
    std::vector<int64_t> col(static_cast<size_t>(blen));
    for (int c = 0; c < channels; ++c) {
        for (int t = 0; t < blen; ++t) col[static_cast<size_t>(t)] = interleaved[t * channels + c];
        out.channels[static_cast<size_t>(c)] = find_best_lpc_channel(col.data(), blen, max_order, sample_width, part_size);
        out.cost += out.channels[static_cast<size_t>(c)].cost;
    }
    return out;
}

bool should_try_split(const int64_t *interleaved, int blen, int channels, int min_block) noexcept {
    if (blen <= min_block || (blen & 1) != 0) return false;
    int half = blen >> 1;
    if (half < min_block) return false;

    double sum_l = 0.0, sum_r = 0.0;
    for (int t = 1; t < half; ++t) {
        for (int c = 0; c < channels; ++c) {
            sum_l += std::abs(static_cast<double>(interleaved[t * channels + c] - interleaved[(t - 1) * channels + c]));
        }
    }
    for (int t = half + 1; t < blen; ++t) {
        for (int c = 0; c < channels; ++c) {
            sum_r += std::abs(static_cast<double>(interleaved[t * channels + c] - interleaved[(t - 1) * channels + c]));
        }
    }
    double denom_l = std::max(1.0, static_cast<double>((half - 1) * channels));
    double denom_r = std::max(1.0, static_cast<double>((blen - half - 1) * channels));
    double e_l = sum_l / denom_l + 1.0;
    double e_r = sum_r / denom_r + 1.0;
    double ratio = std::max(e_l / e_r, e_r / e_l);
    if (blen >= 16384) return ratio >= 1.18;
    if (blen >= 8192) return ratio >= 1.28;
    return ratio >= 1.55;
}

void optimize_variable_block(
    const int64_t *interleaved,
    int blen,
    int channels,
    int min_block,
    int max_order,
    int cross_radius,
    int sample_width,
    int part_size,
    std::vector<EncodedBlock> &out_blocks,
    double &out_cost
) {
    auto whole = encode_single_block(interleaved, blen, channels, max_order, cross_radius, sample_width, part_size);
    if (!should_try_split(interleaved, blen, channels, min_block)) {
        out_cost = whole.cost;
        out_blocks = {std::move(whole)};
        return;
    }
    int half = blen >> 1;
    std::vector<EncodedBlock> l_list, r_list;
    double l_cost = 0.0, r_cost = 0.0;
    optimize_variable_block(interleaved, half, channels, min_block, max_order, cross_radius, sample_width, part_size, l_list, l_cost);
    optimize_variable_block(interleaved + static_cast<size_t>(half) * channels, blen - half, channels, min_block, max_order, cross_radius, sample_width, part_size, r_list, r_cost);
    if (l_cost + r_cost + 96.0 < whole.cost) {
        out_cost = l_cost + r_cost;
        out_blocks = std::move(l_list);
        for (auto &rb : r_list) out_blocks.push_back(std::move(rb));
    } else {
        out_cost = whole.cost;
        out_blocks = {std::move(whole)};
    }
}

/* Bit-exact Sign-LMS forward encoder matching lms_decode_inplace_vec in zlaf_decoder.cpp */
std::vector<int64_t> lms_encode_stage_exact(const std::vector<int64_t> &r, int taps, int shift) {
    int n = static_cast<int>(r.size());
    std::vector<int64_t> e(static_cast<size_t>(n), 0);
    if (n == 0) return e;

    int16_t w[64]{};
    std::vector<int64_t> X(static_cast<size_t>(taps + n), 0);
    std::vector<int8_t> SX(static_cast<size_t>(taps + n), 0);
    for (int t = 0; t < n; ++t) {
        X[static_cast<size_t>(taps + t)] = r[static_cast<size_t>(t)];
        SX[static_cast<size_t>(taps + t)] = static_cast<int8_t>((r[static_cast<size_t>(t)] > 0) ? 1 : ((r[static_cast<size_t>(t)] < 0) ? -1 : 0));
    }

    for (int t = 0; t < n; ++t) {
        const int64_t *xp = X.data() + t;
        const int8_t *sxp = SX.data() + t;
        int64_t pred = 0;
        for (int k = 0; k < taps; ++k) pred += static_cast<int64_t>(w[k]) * xp[k];
        int64_t e_t = r[static_cast<size_t>(t)] - (pred >> shift);
        e[static_cast<size_t>(t)] = e_t;

        if (e_t > 0) {
            for (int k = 0; k < taps; ++k) {
                w[k] = std::clamp<int16_t>(static_cast<int16_t>(w[k] + sxp[k]), -8192, 8192);
            }
        } else if (e_t < 0) {
            for (int k = 0; k < taps; ++k) {
                w[k] = std::clamp<int16_t>(static_cast<int16_t>(w[k] - sxp[k]), -8192, 8192);
            }
        }
    }
    return e;
}

uint8_t optimize_channel_lms(std::vector<int64_t> &res, int part_size) {
    if (res.size() <= 64) return 0;
    bool any_nz = false;
    for (int64_t v : res) if (v != 0) { any_nz = true; break; }
    if (!any_nz) return 0;

    double raw_cost = estimate_res_bits_calibrated(res.data(), res.size(), part_size);
    double best_cost = raw_cost;
    uint8_t best_mode = 0;
    std::vector<int64_t> best_res;

    auto e16_10 = lms_encode_stage_exact(res, 16, 10);
    double c10 = estimate_res_bits_calibrated(e16_10.data(), e16_10.size(), part_size) + 4.0;
    if (c10 < best_cost) { best_cost = c10; best_mode = 1; best_res = e16_10; }

    auto e16_8 = lms_encode_stage_exact(res, 16, 8);
    double c8 = estimate_res_bits_calibrated(e16_8.data(), e16_8.size(), part_size) + 4.0;
    if (c8 < best_cost) { best_cost = c8; best_mode = 2; best_res = e16_8; }

    if (std::min(c10, c8) <= raw_cost * 1.004) {
        auto e64_10 = lms_encode_stage_exact(res, 64, 10);
        double c4 = estimate_res_bits_calibrated(e64_10.data(), e64_10.size(), part_size) + 4.0;
        if (c4 < best_cost) { best_cost = c4; best_mode = 4; best_res = std::move(e64_10); }

        /* Mode 6 encode: (16, 10) -> (64, 10); decoder unwraps (64, 10) -> (16, 10) */
        auto e_casc6 = lms_encode_stage_exact(e16_10, 64, 10);
        double c6 = estimate_res_bits_calibrated(e_casc6.data(), e_casc6.size(), part_size) + 4.0;
        if (c6 < best_cost) { best_cost = c6; best_mode = 6; best_res = std::move(e_casc6); }

        /* Mode 7 encode: (16, 8) -> (64, 9); decoder unwraps (64, 9) -> (16, 8) */
        auto e_casc7 = lms_encode_stage_exact(e16_8, 64, 9);
        double c7 = estimate_res_bits_calibrated(e_casc7.data(), e_casc7.size(), part_size) + 4.0;
        if (c7 < best_cost) { best_cost = c7; best_mode = 7; best_res = std::move(e_casc7); }
    }

    if (best_mode != 0) res = std::move(best_res);
    return best_mode;
}

std::vector<uint16_t> build_plens_channel_major(
    const std::vector<uint16_t> &blens,
    const std::vector<uint8_t> &orders,
    int channels,
    int part_size
) {
    std::vector<uint16_t> out;
    size_t n_blks = blens.size();
    for (int c = 0; c < channels; ++c) {
        for (size_t b = 0; b < n_blks; ++b) {
            int nr = static_cast<int>(blens[b]) - static_cast<int>(orders[b * channels + c]);
            if (nr > 0) {
                int nf = nr / part_size;
                int tl = nr % part_size;
                out.insert(out.end(), static_cast<size_t>(nf), static_cast<uint16_t>(part_size));
                if (tl > 0) out.push_back(static_cast<uint16_t>(tl));
            }
        }
    }
    return out;
}

std::vector<uint8_t> optimize_partition_k_viterbi(
    const std::vector<uint64_t> &zz_flat,
    const std::vector<uint16_t> &plens,
    uint64_t ecap
) {
    size_t n_parts = plens.size();
    if (n_parts == 0) return {};

    static constexpr int DKS[5] = {-2, -1, 0, 1, 2};
    std::vector<std::array<int, 5>> cand_ks(n_parts);
    std::vector<std::array<double, 5>> cand_costs(n_parts);

    double scale = (ecap == 15ULL) ? 0.58 : ((ecap == 3ULL) ? 0.95 : 0.35);
    size_t off = 0;
    for (size_t p = 0; p < n_parts; ++p) {
        size_t L = plens[p];
        double sum_z = 0.0;
        for (size_t i = 0; i < L; ++i) sum_z += static_cast<double>(zz_flat[off + i]);
        double mean = sum_z / std::max<size_t>(1, L);
        int k0 = 0;
        if (mean > 0.5) {
            k0 = std::clamp<int>(static_cast<int>(std::floor(std::log2(std::max(mean * scale, 1e-9)))), 0, 24);
        }

        for (int ci = 0; ci < 5; ++ci) {
            int ck = std::clamp(k0 + DKS[ci], 0, 24);
            cand_ks[p][static_cast<size_t>(ci)] = ck;

            std::array<uint32_t, 16> counts{};
            size_t esc_bytes = 0;
            for (size_t i = 0; i < L; ++i) {
                uint64_t q = zz_flat[off + i] >> static_cast<uint32_t>(ck);
                if (q >= ecap) {
                    if (ecap <= 15ULL) ++counts[static_cast<size_t>(ecap)];
                    uint64_t ev = q - ecap;
                    esc_bytes += 1u + (ev >= 128ULL ? 1u : 0u) + (ev >= 16384ULL ? 1u : 0u);
                } else if (ecap <= 15ULL) {
                    ++counts[static_cast<size_t>(q)];
                }
            }
            double h_emp = 0.0;
            for (size_t v = 0; v <= ecap && ecap <= 15ULL; ++v) {
                if (counts[v] > 0) {
                    double pv = static_cast<double>(counts[v]) / static_cast<double>(L);
                    h_emp -= pv * std::log2(pv);
                }
            }
            double q_bits = static_cast<double>(L) * (1.03 * h_emp + 0.05);
            double rem_bits = static_cast<double>(((L * static_cast<size_t>(ck) + 7u) >> 3u) * 8u);
            cand_costs[p][static_cast<size_t>(ci)] = rem_bits + q_bits + static_cast<double>(esc_bytes) * 6.9;
        }
        off += L;
    }

    std::vector<std::array<uint8_t, 5>> back(n_parts);
    std::array<double, 5> dp = cand_costs[0];
    constexpr double PEN_WEIGHT = 2.6;
    for (size_t i = 1; i < n_parts; ++i) {
        std::array<double, 5> next_dp{};
        for (int cur = 0; cur < 5; ++cur) {
            double best_v = 1e300;
            uint8_t best_p = 0;
            for (int prev = 0; prev < 5; ++prev) {
                double v = dp[static_cast<size_t>(prev)]
                         + std::abs(cand_ks[i][static_cast<size_t>(cur)] - cand_ks[i - 1][static_cast<size_t>(prev)]) * PEN_WEIGHT;
                if (v < best_v) { best_v = v; best_p = static_cast<uint8_t>(prev); }
            }
            back[i][static_cast<size_t>(cur)] = best_p;
            next_dp[static_cast<size_t>(cur)] = cand_costs[i][static_cast<size_t>(cur)] + best_v;
        }
        dp = next_dp;
    }

    std::vector<uint8_t> out_k(n_parts);
    int cur_idx = static_cast<int>(std::min_element(dp.begin(), dp.end()) - dp.begin());
    out_k[n_parts - 1] = static_cast<uint8_t>(cand_ks[n_parts - 1][static_cast<size_t>(cur_idx)]);
    for (size_t i = n_parts - 1; i > 0; --i) {
        cur_idx = back[i][static_cast<size_t>(cur_idx)];
        out_k[i - 1] = static_cast<uint8_t>(cand_ks[i - 1][static_cast<size_t>(cur_idx)]);
    }
    return out_k;
}

std::vector<uint8_t> encode_k_delta(const std::vector<uint8_t> &all_k) {
    std::vector<uint8_t> out(all_k.size());
    int16_t prev = 0;
    for (size_t i = 0; i < all_k.size(); ++i) {
        int16_t cur = all_k[i];
        int16_t d = static_cast<int16_t>(cur - prev);
        out[i] = static_cast<uint8_t>((d << 1) ^ (d >> 15));
        prev = cur;
    }
    return out;
}

void extract_quotients_and_escapes(
    const std::vector<uint64_t> &zz_flat,
    const std::vector<uint16_t> &plens,
    const std::vector<uint8_t> &all_k,
    uint64_t ecap,
    std::vector<uint8_t> &q_packed_out,
    std::vector<uint8_t> &esc_raw_out
) {
    size_t total_res = zz_flat.size();
    std::vector<uint8_t> q_main(total_res);
    esc_raw_out.clear();
    size_t pos = 0;
    for (size_t p = 0; p < plens.size(); ++p) {
        size_t L = plens[p];
        uint32_t k = all_k[p];
        for (size_t i = 0; i < L; ++i) {
            uint64_t q = zz_flat[pos + i] >> k;
            if (q >= ecap) {
                q_main[pos + i] = static_cast<uint8_t>(ecap);
                uint64_t x = q - ecap;
                while (x >= 0x80ULL) {
                    esc_raw_out.push_back(static_cast<uint8_t>((x & 0x7FULL) | 0x80ULL));
                    x >>= 7u;
                }
                esc_raw_out.push_back(static_cast<uint8_t>(x));
            } else {
                q_main[pos + i] = static_cast<uint8_t>(q);
            }
        }
        pos += L;
    }

    if (ecap == 3ULL) { /* Crumb-Rice: 4 symbols per byte */
        size_t n_bytes = (total_res + 3u) >> 2u;
        q_packed_out.assign(n_bytes, 0);
        for (size_t i = 0; i < total_res; ++i) {
            q_packed_out[i >> 2u] |= static_cast<uint8_t>((q_main[i] & 0x03u) << ((i & 3u) << 1u));
        }
    } else if (ecap == 15ULL) { /* Nibble-Rice: 2 symbols per byte */
        size_t n_bytes = (total_res + 1u) >> 1u;
        q_packed_out.assign(n_bytes, 0);
        for (size_t i = 0; i < total_res; ++i) {
            q_packed_out[i >> 1u] |= static_cast<uint8_t>((q_main[i] & 0x0Fu) << ((i & 1u) << 2u));
        }
    } else {
        q_packed_out = std::move(q_main);
    }
}

std::vector<uint8_t> pack_remainders(
    const std::vector<uint64_t> &zz_flat,
    const std::vector<uint16_t> &plens,
    const std::vector<uint8_t> &all_k
) {
    size_t total_bytes = 0;
    for (size_t p = 0; p < plens.size(); ++p) {
        total_bytes += (static_cast<size_t>(plens[p]) * all_k[p] + 7u) >> 3u;
    }
    std::vector<uint8_t> out(total_bytes, 0);
    size_t spos = 0, dpos = 0;
    for (size_t p = 0; p < plens.size(); ++p) {
        size_t L = plens[p];
        uint32_t k = all_k[p];
        size_t nb = (L * k + 7u) >> 3u;
        if (k == 8) {
            for (size_t i = 0; i < L; ++i) out[dpos + i] = static_cast<uint8_t>(zz_flat[spos + i] & 0xFFULL);
        } else if (k == 16) {
            for (size_t i = 0; i < L; ++i) {
                uint64_t v = zz_flat[spos + i] & 0xFFFFULL;
                out[dpos + 2 * i] = static_cast<uint8_t>(v & 0xFFULL);
                out[dpos + 2 * i + 1] = static_cast<uint8_t>((v >> 8) & 0xFFULL);
            }
        } else if (k > 0) {
            const uint64_t mask = (1ULL << k) - 1ULL;
            uint64_t bitbuf = 0;
            uint32_t bitcnt = 0;
            size_t bpos = 0;
            for (size_t i = 0; i < L; ++i) {
                bitbuf |= (zz_flat[spos + i] & mask) << bitcnt;
                bitcnt += k;
                while (bitcnt >= 8u) {
                    out[dpos + bpos++] = static_cast<uint8_t>(bitbuf & 0xFFULL);
                    bitbuf >>= 8u;
                    bitcnt -= 8u;
                }
            }
            if (bitcnt > 0 && bpos < nb) {
                out[dpos + bpos] = static_cast<uint8_t>(bitbuf & 0xFFULL);
            }
        }
        spos += L;
        dpos += nb;
    }
    return out;
}

std::vector<uint8_t> pilot_sample_bytes(const std::vector<uint8_t> &buf, size_t max_sample) {
    if (buf.size() <= max_sample) return buf;
    constexpr size_t N_SLICES = 8;
    size_t slice_len = max_sample / N_SLICES;
    size_t stride = (buf.size() - slice_len) / (N_SLICES - 1);
    std::vector<uint8_t> out;
    out.reserve(slice_len * N_SLICES);
    for (size_t i = 0; i < N_SLICES; ++i) {
        size_t s = i * stride;
        out.insert(out.end(), buf.begin() + static_cast<std::ptrdiff_t>(s),
                              buf.begin() + static_cast<std::ptrdiff_t>(s + slice_len));
    }
    return out;
}

std::vector<uint8_t> pilot_sample_packed_by_samples(
    const std::vector<uint8_t> &q_packed,
    int spb,
    size_t total_samples,
    size_t max_samples = 262144
) {
    if (total_samples <= max_samples || q_packed.size() <= max_samples / static_cast<size_t>(spb)) {
        return q_packed;
    }
    constexpr size_t N_SLICES = 8;
    size_t slice_samples = (max_samples / N_SLICES) & ~size_t{3};
    size_t stride_samples = ((total_samples - slice_samples) / (N_SLICES - 1)) & ~size_t{3};
    size_t slice_bytes = slice_samples / static_cast<size_t>(spb);
    size_t stride_bytes = stride_samples / static_cast<size_t>(spb);
    std::vector<uint8_t> out;
    out.reserve(slice_bytes * N_SLICES);
    for (size_t i = 0; i < N_SLICES; ++i) {
        size_t s = i * stride_bytes;
        out.insert(out.end(), q_packed.begin() + static_cast<std::ptrdiff_t>(s),
                              q_packed.begin() + static_cast<std::ptrdiff_t>(s + slice_bytes));
    }
    return out;
}

} // namespace

namespace zlaf::v5_kernel {

static constexpr ProfileSpec kProfileFast = {
    "Fast", ZLAF_V7_PROFILE_FAST, 8192, 2048, 36, 6, true, 256, {128, 256, 512},
    6u, 160u, 0u, 4u * 1024u * 1024u, 1u * 1024u * 1024u, true
};

static constexpr ProfileSpec kProfileAggressive = {
    "Aggressive", ZLAF_V7_PROFILE_AGGRESSIVE, 16384, 2048, 48, 8, true, 128, {128, 256, 512},
    7u, 224u, 0u, 6u * 1024u * 1024u, 2u * 1024u * 1024u, true
};

static constexpr ProfileSpec kProfileInsane = {
    "Insane", ZLAF_V7_PROFILE_INSANE, 16384, 2048, 64, 10, true, 128, {128, 256, 512},
    8u, 273u, 0u, 8u * 1024u * 1024u, 2u * 1024u * 1024u, true
};

const ProfileSpec &get_profile_spec(int profile_id) noexcept {
    if (profile_id == ZLAF_V7_PROFILE_INSANE) return kProfileInsane;
    if (profile_id == ZLAF_V7_PROFILE_AGGRESSIVE) return kProfileAggressive;
    return kProfileFast;
}

const ProfileSpec &get_profile_spec_by_name(const char *name) noexcept {
    if (!name) return kProfileFast;
    std::string_view p(name);
    if (p.starts_with("Insane") || p.starts_with("insane")) return kProfileInsane;
    if (p.starts_with("Aggressive") || p.starts_with("aggressive")) return kProfileAggressive;
    return kProfileFast;
}

int encode_7zart_payload(
    const uint8_t *raw_art,
    size_t raw_len,
    uint32_t art_max_dict,
    std::vector<uint8_t> &out_stored,
    std::string &out_codec,
    volatile int *cancel_flag
) {
    out_stored.clear();
    out_codec.clear();
    if (!raw_art || raw_len == 0) return ZLAF_OK;
    std::vector<uint8_t> xz_art;
    int rc = zlaf::xz_compress_bounded(
        raw_art, raw_len,
        6, 128, 0, art_max_dict, 0, 0, 0, 0, xz_art, cancel_flag
    );
    if (rc == ZLAF_ERR_CANCELLED) return ZLAF_ERR_CANCELLED;
    if (rc == ZLAF_OK && 6 + xz_art.size() < raw_len) {
        out_stored.reserve(6 + xz_art.size());
        out_stored.insert(out_stored.end(), ART_MAGIC_LZMA, ART_MAGIC_LZMA + 6);
        out_stored.insert(out_stored.end(), xz_art.begin(), xz_art.end());
        out_codec = "7ZART-LZMA2";
    } else {
        out_stored.assign(raw_art, raw_art + raw_len);
        out_codec = "Raw";
    }
    return ZLAF_OK;
}

int encode_pcm_core(
    const int64_t *samples,
    size_t num_frames,
    uint16_t channels,
    uint16_t sample_width,
    const ProfileSpec &cfg,
    uint32_t dict_cap_bytes,
    int32_t workers,
    EncodedPayload &out,
    volatile int *cancel_flag
) {
    out = EncodedPayload{};
    if (!samples || num_frames == 0 || channels == 0 || sample_width < 1 || sample_width > 4) {
        return ZLAF_ERR_INVALID_ARG;
    }
    if (cancel_flag && *cancel_flag) return ZLAF_ERR_CANCELLED;

    workers = std::max<int32_t>(1, workers);
    auto clamp_dict = [&](uint32_t target) -> uint32_t {
        if (dict_cap_bytes == 0) return target;
        return std::clamp<uint32_t>(std::min<uint32_t>(target, dict_cap_bytes), 4096u, cfg.max_dict);
    };

    const size_t super_blk = static_cast<size_t>(cfg.super_block);
    const size_t n_supers = (num_frames + super_blk - 1) / super_blk;
    const int cross_rad = (channels == 2) ? cfg.cross_radius : 0;

    struct SuperOut {
        std::vector<EncodedBlock> blocks;
        std::vector<uint8_t> lms_modes;
    };
    std::vector<SuperOut> super_outs(n_supers);
    std::atomic<bool> cancelled{false};

    zlaf::parallel_for_items(n_supers, workers, [&](size_t s_idx) {
        if (cancelled.load(std::memory_order_relaxed) || (cancel_flag && *cancel_flag)) {
            cancelled.store(true, std::memory_order_relaxed);
            return;
        }
        size_t f_start = s_idx * super_blk;
        int f_len = static_cast<int>(std::min<size_t>(super_blk, num_frames - f_start));
        double dummy_cost = 0.0;
        optimize_variable_block(
            samples + f_start * channels,
            f_len,
            channels,
            cfg.min_block,
            cfg.max_order,
            cross_rad,
            sample_width,
            cfg.part_size,
            super_outs[s_idx].blocks,
            dummy_cost
        );
        auto &blks = super_outs[s_idx].blocks;
        super_outs[s_idx].lms_modes.resize(blks.size() * channels, 0);
        if (cfg.use_lms) {
            for (size_t bi = 0; bi < blks.size(); ++bi) {
                for (int c = 0; c < channels; ++c) {
                    super_outs[s_idx].lms_modes[bi * channels + static_cast<size_t>(c)] =
                        optimize_channel_lms(blks[bi].channels[static_cast<size_t>(c)].residual, cfg.part_size);
                }
            }
        }
    });
    if (cancelled.load() || (cancel_flag && *cancel_flag)) return ZLAF_ERR_CANCELLED;

    std::vector<uint16_t> blens;
    std::vector<uint8_t> smodes, orders, cb_flags;
    std::vector<int16_t> self_coeffs, cross_coeffs;
    std::vector<int64_t> warmups;
    std::vector<std::vector<uint64_t>> ch_zz(channels);

    double order_sum = 0.0;
    size_t cross_cnt = 0, lms_cnt = 0;

    for (size_t s_idx = 0; s_idx < n_supers; ++s_idx) {
        auto &so = super_outs[s_idx];
        for (size_t bi = 0; bi < so.blocks.size(); ++bi) {
            auto &b = so.blocks[bi];
            blens.push_back(b.len);
            smodes.push_back(b.stereo_mode);
            for (int c = 0; c < channels; ++c) {
                auto &ch_r = b.channels[static_cast<size_t>(c)];
                uint8_t lm = so.lms_modes[bi * channels + static_cast<size_t>(c)];
                orders.push_back(ch_r.order);
                order_sum += ch_r.order;
                if (c == 1 && ch_r.has_cross) ++cross_cnt;
                if (lm > 0) ++lms_cnt;
                uint8_t flag = static_cast<uint8_t>((ch_r.shift & 0x0Fu) | ((ch_r.has_cross & 1u) << 4u) | ((lm & 7u) << 5u));
                cb_flags.push_back(flag);
                self_coeffs.insert(self_coeffs.end(), ch_r.q_self.begin(), ch_r.q_self.end());
                if (ch_r.has_cross) {
                    cross_coeffs.insert(cross_coeffs.end(), ch_r.q_cross.begin(), ch_r.q_cross.end());
                }
                warmups.insert(warmups.end(), ch_r.warmup.begin(), ch_r.warmup.end());
                for (int64_t rv : ch_r.residual) {
                    ch_zz[static_cast<size_t>(c)].push_back(zigzag_encode(rv));
                }
                ch_r.residual.clear();
                ch_r.residual.shrink_to_fit();
            }
        }
    }
    super_outs.clear();
    super_outs.shrink_to_fit();

    size_t total_res = 0;
    for (int c = 0; c < channels; ++c) total_res += ch_zz[static_cast<size_t>(c)].size();
    std::vector<uint64_t> zz_flat;
    zz_flat.reserve(total_res);
    uint64_t max_z = 0;
    for (int c = 0; c < channels; ++c) {
        for (uint64_t v : ch_zz[static_cast<size_t>(c)]) max_z = std::max(max_z, v);
        zz_flat.insert(zz_flat.end(), ch_zz[static_cast<size_t>(c)].begin(), ch_zz[static_cast<size_t>(c)].end());
        ch_zz[static_cast<size_t>(c)].clear();
        ch_zz[static_cast<size_t>(c)].shrink_to_fit();
    }

    std::vector<uint8_t> meta_raw;
    meta_raw.reserve(blens.size() * 3 + orders.size() * 2 + (self_coeffs.size() + cross_coeffs.size()) * 2);
    for (uint16_t bl : blens) wr_u16_le(meta_raw, bl);
    meta_raw.insert(meta_raw.end(), smodes.begin(), smodes.end());
    meta_raw.insert(meta_raw.end(), orders.begin(), orders.end());
    meta_raw.insert(meta_raw.end(), cb_flags.begin(), cb_flags.end());
    for (int16_t sc : self_coeffs) wr_i16_le(meta_raw, sc);
    for (int16_t cc : cross_coeffs) wr_i16_le(meta_raw, cc);

    uint32_t warm_elem = (sample_width <= 3) ? 4u : 8u;
    std::vector<uint8_t> warmup_raw;
    warmup_raw.reserve(warmups.size() * warm_elem);
    for (int64_t wv : warmups) {
        if (sample_width <= 3) wr_u32_le(warmup_raw, static_cast<uint32_t>(static_cast<int32_t>(wv)));
        else wr_u64_le(warmup_raw, static_cast<uint64_t>(wv));
    }

    const size_t n_blocks_count = blens.size();
    const size_t n_orders_count = orders.size();
    if (n_blocks_count > UINT32_MAX) return ZLAF_ERR_INVALID_ARG;

    const uint32_t dict_small = clamp_dict(std::min<uint32_t>(cfg.max_dict, 1024u * 1024u));
    const uint32_t dict_main = clamp_dict(cfg.max_dict);
    const uint32_t dict_pilot = clamp_dict(262144u);
    const uint32_t dict_fast = clamp_dict(131072u);

    std::vector<uint8_t> meta_blob, warm_plain, warm_delta;
    int rc = zlaf::xz_compress_bounded(meta_raw.data(), meta_raw.size(), cfg.preset, cfg.nice_len, cfg.depth, dict_small, 0, 0, 0, 0, meta_blob, cancel_flag);
    if (rc != ZLAF_OK) return rc;
    meta_raw.clear(); meta_raw.shrink_to_fit();

    rc = zlaf::xz_compress_bounded(warmup_raw.data(), warmup_raw.size(), cfg.preset, cfg.nice_len, cfg.depth, dict_small, 0, 0, 0, 0, warm_plain, cancel_flag);
    if (rc != ZLAF_OK) return rc;
    if (warmup_raw.size() >= 64) {
        rc = zlaf::xz_compress_bounded(warmup_raw.data(), warmup_raw.size(), cfg.preset, cfg.nice_len, cfg.depth, dict_small, 2, 0, 2, warm_elem, warm_delta, cancel_flag);
        if (rc != ZLAF_OK) return rc;
    }
    warmup_raw.clear(); warmup_raw.shrink_to_fit();
    std::vector<uint8_t> warmup_blob = (!warm_delta.empty() && warm_delta.size() < warm_plain.size())
        ? std::move(warm_delta)
        : std::move(warm_plain);

    struct PilotCand {
        size_t est_total = SIZE_MAX;
        int psz = 256;
        uint8_t emode = 1;
        uint32_t lc = 4;
        const char *kind_lbl = "Nibble";
        std::vector<uint16_t> plens;
        std::vector<uint8_t> all_k;
        std::vector<uint8_t> q_packed;
        std::vector<uint8_t> esc_raw;
        std::vector<uint8_t> k_raw;
        size_t rem_bytes_exact = 0;
    };
    std::array<PilotCand, 6> pilots;
    std::atomic<int> pilot_err{ZLAF_OK};

    zlaf::parallel_for_items(6, std::min<int32_t>(workers, 6), [&](size_t idx) {
        if (pilot_err.load(std::memory_order_relaxed) != ZLAF_OK) return;
        int psz = cfg.cand_part_sizes[idx / 2];
        bool is_crumb = (idx % 2) == 1;
        uint64_t ecap = is_crumb ? 3ULL : 15ULL;
        auto &pc = pilots[idx];
        pc.psz = psz;
        pc.emode = is_crumb ? 3 : 1;
        pc.lc = is_crumb ? 2u : 4u;
        pc.kind_lbl = is_crumb ? "Crumb" : "Nibble";
        pc.plens = build_plens_channel_major(blens, orders, channels, psz);
        pc.all_k = optimize_partition_k_viterbi(zz_flat, pc.plens, ecap);
        pc.rem_bytes_exact = 0;
        for (size_t p = 0; p < pc.plens.size(); ++p) {
            pc.rem_bytes_exact += (static_cast<size_t>(pc.plens[p]) * pc.all_k[p] + 7u) >> 3u;
        }
        extract_quotients_and_escapes(zz_flat, pc.plens, pc.all_k, ecap, pc.q_packed, pc.esc_raw);
        pc.k_raw = encode_k_delta(pc.all_k);

        auto qp_s = pilot_sample_packed_by_samples(pc.q_packed, is_crumb ? 4 : 2, zz_flat.size(), 262144);
        std::vector<uint8_t> qp_c, esc_c, k_c;
        int r1 = zlaf::xz_compress_bounded(qp_s.data(), qp_s.size(), 3, 64, 0, dict_pilot, pc.lc, 0, 0, 0, qp_c, cancel_flag);
        if (r1 != ZLAF_OK) { pilot_err.store(r1, std::memory_order_relaxed); return; }
        size_t est_qm = static_cast<size_t>(qp_c.size() * (static_cast<double>(pc.q_packed.size()) / std::max<size_t>(1, qp_s.size())));

        size_t est_qe = 0;
        if (!pc.esc_raw.empty()) {
            auto es = pilot_sample_bytes(pc.esc_raw, 32768);
            r1 = zlaf::xz_compress_bounded(es.data(), es.size(), 3, 64, 0, dict_pilot, 0, 0, 0, 0, esc_c, cancel_flag);
            if (r1 != ZLAF_OK) { pilot_err.store(r1, std::memory_order_relaxed); return; }
            est_qe = static_cast<size_t>(esc_c.size() * (static_cast<double>(pc.esc_raw.size()) / std::max<size_t>(1, es.size())));
        }
        size_t est_k = 0;
        if (!pc.k_raw.empty()) {
            auto ks = pilot_sample_bytes(pc.k_raw, 32768);
            r1 = zlaf::xz_compress_bounded(ks.data(), ks.size(), 3, 64, 0, dict_pilot, 0, 0, 0, 0, k_c, cancel_flag);
            if (r1 != ZLAF_OK) { pilot_err.store(r1, std::memory_order_relaxed); return; }
            est_k = static_cast<size_t>(k_c.size() * (static_cast<double>(pc.k_raw.size()) / std::max<size_t>(1, ks.size())));
        }
        pc.est_total = est_k + est_qm + est_qe + pc.rem_bytes_exact;
    });
    if (pilot_err.load() != ZLAF_OK) return pilot_err.load();

    size_t best_nib = 0, best_crm = 1;
    for (size_t i = 0; i < 6; i += 2) if (pilots[i].est_total < pilots[best_nib].est_total) best_nib = i;
    for (size_t i = 1; i < 6; i += 2) if (pilots[i].est_total < pilots[best_crm].est_total) best_crm = i;

    size_t primary_idx = (pilots[best_nib].est_total <= pilots[best_crm].est_total) ? best_nib : best_crm;
    size_t runner_idx = (primary_idx == best_nib) ? best_crm : best_nib;

    auto compress_full_cand = [&](const PilotCand &pc, std::vector<uint8_t> &kb, std::vector<uint8_t> &qmb, std::vector<uint8_t> &eb) -> int {
        int r = zlaf::xz_compress_bounded(pc.k_raw.data(), pc.k_raw.size(), cfg.preset, cfg.nice_len, cfg.depth, dict_small, 0, 0, 0, 0, kb, cancel_flag);
        if (r != ZLAF_OK) return r;
        r = zlaf::xz_compress_bounded(pc.esc_raw.data(), pc.esc_raw.size(), cfg.preset, cfg.nice_len, cfg.depth, dict_small, 0, 0, 0, 0, eb, cancel_flag);
        if (r != ZLAF_OK) return r;
        r = zlaf::xz_compress_bounded(pc.q_packed.data(), pc.q_packed.size(), cfg.preset, cfg.nice_len, cfg.depth, dict_main, pc.lc, 0, 0, 0, qmb, cancel_flag);
        return r;
    };

    std::vector<uint8_t> k_blob, q_main_blob, q_esc_blob;
    rc = compress_full_cand(pilots[primary_idx], k_blob, q_main_blob, q_esc_blob);
    if (rc != ZLAF_OK) return rc;
    size_t win_idx = primary_idx;
    size_t best_full_sz = k_blob.size() + q_main_blob.size() + q_esc_blob.size() + pilots[primary_idx].rem_bytes_exact;

    if (pilots[runner_idx].est_total <= static_cast<size_t>(pilots[primary_idx].est_total * 1.015)) {
        std::vector<uint8_t> kb2, qmb2, eb2;
        rc = compress_full_cand(pilots[runner_idx], kb2, qmb2, eb2);
        if (rc != ZLAF_OK) return rc;
        size_t sz2 = kb2.size() + qmb2.size() + eb2.size() + pilots[runner_idx].rem_bytes_exact;
        if (sz2 < best_full_sz) {
            win_idx = runner_idx;
            best_full_sz = sz2;
            k_blob = std::move(kb2);
            q_main_blob = std::move(qmb2);
            q_esc_blob = std::move(eb2);
        }
    }

    uint16_t chosen_psz = static_cast<uint16_t>(pilots[win_idx].psz);
    uint8_t chosen_emode = pilots[win_idx].emode;
    std::string winner_label = std::string(pilots[win_idx].kind_lbl) + "-Rice (psz=" + std::to_string(chosen_psz) + ", cal-k)";
    std::vector<uint16_t> winner_plens = std::move(pilots[win_idx].plens);
    std::vector<uint8_t> winner_all_k = std::move(pilots[win_idx].all_k);
    for (auto &pc : pilots) {
        pc.plens.clear(); pc.plens.shrink_to_fit();
        pc.all_k.clear(); pc.all_k.shrink_to_fit();
        pc.q_packed.clear(); pc.q_packed.shrink_to_fit();
        pc.esc_raw.clear(); pc.esc_raw.shrink_to_fit();
        pc.k_raw.clear(); pc.k_raw.shrink_to_fit();
    }

    std::vector<uint8_t> rem_raw = pack_remainders(zz_flat, winner_plens, winner_all_k);
    uint8_t rem_flag = 0;
    std::vector<uint8_t> rem_blob;
    if (cfg.test_rem_lzma && rem_raw.size() > 4096) {
        auto rs = pilot_sample_bytes(rem_raw, 32768);
        std::vector<uint8_t> rp;
        rc = zlaf::xz_compress_bounded(rs.data(), rs.size(), 2, 64, 0, dict_fast, 0, 0, 0, 0, rp, cancel_flag);
        if (rc != ZLAF_OK) return rc;
        if (rp.size() < static_cast<size_t>(rs.size() * 0.992)) {
            std::vector<uint8_t> rcand;
            rc = zlaf::xz_compress_bounded(rem_raw.data(), rem_raw.size(), cfg.preset, cfg.nice_len, cfg.depth, dict_main, 0, 0, 0, 0, rcand, cancel_flag);
            if (rc != ZLAF_OK) return rc;
            if (rcand.size() < rem_raw.size()) {
                rem_blob = std::move(rcand);
                rem_flag = 1;
            }
        }
    }
    if (rem_flag == 0) {
        rem_blob = std::move(rem_raw);
    }

    uint8_t chosen_fbyte = rem_flag;
    size_t rice_total = k_blob.size() + q_main_blob.size() + q_esc_blob.size() + rem_blob.size();

    int num_planes = 1;
    if (max_z > 0) {
        uint64_t tmp = max_z;
        int bits = 0;
        while (tmp > 0) { ++bits; tmp >>= 1u; }
        num_planes = std::max(1, (bits + 7) / 8);
    }
    if (!zz_flat.empty() && (num_planes <= 2 || rice_total < zz_flat.size() / 2)) {
        constexpr size_t BP_SLICES = 4;
        constexpr size_t BP_SLICE_LEN = 8192;
        const bool strided_bp = zz_flat.size() > (BP_SLICES * BP_SLICE_LEN);
        const size_t s_n = strided_bp ? (BP_SLICES * BP_SLICE_LEN) : zz_flat.size();
        const size_t bp_stride = strided_bp ? ((zz_flat.size() - BP_SLICE_LEN) / (BP_SLICES - 1)) : 0;
        double scale_bp = static_cast<double>(zz_flat.size()) / static_cast<double>(s_n);
        size_t bp_est = 0;
        for (int p = 0; p < num_planes; ++p) {
            std::vector<uint8_t> ps(s_n);
            if (strided_bp) {
                for (size_t sl = 0; sl < BP_SLICES; ++sl) {
                    const size_t src_off = sl * bp_stride;
                    const size_t dst_off = sl * BP_SLICE_LEN;
                    for (size_t i = 0; i < BP_SLICE_LEN; ++i) {
                        ps[dst_off + i] = static_cast<uint8_t>((zz_flat[src_off + i] >> (8 * p)) & 0xFFULL);
                    }
                }
            } else {
                for (size_t i = 0; i < s_n; ++i) ps[i] = static_cast<uint8_t>((zz_flat[i] >> (8 * p)) & 0xFFULL);
            }
            std::vector<uint8_t> pc_out;
            rc = zlaf::xz_compress_bounded(ps.data(), ps.size(), 2, 64, 0, dict_fast, 0, 0, 0, 0, pc_out, cancel_flag);
            if (rc != ZLAF_OK) return rc;
            bp_est += static_cast<size_t>(pc_out.size() * scale_bp) + 4;
        }
        if (bp_est < static_cast<size_t>(rice_total * 1.05)) {
            std::vector<uint8_t> packed_bp;
            for (int p = 0; p < num_planes; ++p) {
                std::vector<uint8_t> pb_in(zz_flat.size());
                for (size_t i = 0; i < zz_flat.size(); ++i) pb_in[i] = static_cast<uint8_t>((zz_flat[i] >> (8 * p)) & 0xFFULL);
                std::vector<uint8_t> pb_xz;
                rc = zlaf::xz_compress_bounded(pb_in.data(), pb_in.size(), cfg.preset, cfg.nice_len, cfg.depth, dict_main, 0, 0, 0, 0, pb_xz, cancel_flag);
                if (rc != ZLAF_OK) return rc;
                if (pb_xz.size() > UINT32_MAX) return ZLAF_ERR_OOM;
                wr_u32_le(packed_bp, static_cast<uint32_t>(pb_xz.size()));
                packed_bp.insert(packed_bp.end(), pb_xz.begin(), pb_xz.end());
            }
            if (packed_bp.size() < rice_total) {
                chosen_emode = 0;
                chosen_fbyte = static_cast<uint8_t>(num_planes);
                winner_label = "Byte-Planes (" + std::to_string(num_planes) + "P)";
                k_blob.clear(); k_blob.shrink_to_fit();
                q_main_blob = std::move(packed_bp);
                q_esc_blob.clear(); q_esc_blob.shrink_to_fit();
                rem_blob.clear(); rem_blob.shrink_to_fit();
            }
        }
    }

    out.num_blocks = static_cast<uint32_t>(n_blocks_count);
    out.part_size = chosen_psz;
    out.entropy_mode = chosen_emode;
    out.cross_radius = static_cast<uint8_t>(cross_rad);
    out.flags_byte = chosen_fbyte;
    out.blobs[0] = std::move(meta_blob);
    out.blobs[1] = std::move(k_blob);
    out.blobs[2] = std::move(warmup_blob);
    out.blobs[3] = std::move(q_main_blob);
    out.blobs[4] = std::move(q_esc_blob);
    out.blobs[5] = std::move(rem_blob);
    out.stats.winner_entropy = std::move(winner_label);
    out.stats.num_orders = n_orders_count;
    out.stats.cross_cnt = cross_cnt;
    out.stats.lms_cnt = lms_cnt;
    out.stats.avg_lpc_order = (n_orders_count == 0) ? 0.0 : (order_sum / static_cast<double>(n_orders_count));
    out.stats.cross_channel_pct = (channels == 2 && n_blocks_count > 0)
        ? (static_cast<double>(cross_cnt) * 100.0 / static_cast<double>(n_blocks_count))
        : 0.0;
    out.stats.lms_pct = (n_orders_count == 0) ? 0.0 : (static_cast<double>(lms_cnt) * 100.0 / static_cast<double>(n_orders_count));
    return ZLAF_OK;
}

} // namespace zlaf::v5_kernel

extern "C" {

ZLAF_API int zlaf_encode_pcm_to_v5_buffer(
    const uint8_t *pcm_data,
    size_t pcm_len,
    uint16_t channels,
    uint16_t sample_width,
    uint32_t sample_rate,
    const zlaf_encode_options_t *options,
    uint8_t **out_file_bytes,
    size_t *out_file_len,
    zlaf_encode_stats_t *out_stats
) {
    if (!pcm_data || pcm_len == 0 || !out_file_bytes || !out_file_len) return ZLAF_ERR_INVALID_ARG;
    *out_file_bytes = nullptr;
    *out_file_len = 0;
    if (channels == 0 || sample_width < 1 || sample_width > 4 || sample_rate == 0) return ZLAF_ERR_INVALID_ARG;

    size_t frame_bytes = static_cast<size_t>(channels) * sample_width;
    if (pcm_len % frame_bytes != 0) return ZLAF_ERR_INVALID_ARG;
    uint64_t num_frames = pcm_len / frame_bytes;
    if (num_frames == 0) return ZLAF_ERR_INVALID_ARG;

    auto t0 = std::chrono::steady_clock::now();
    volatile int *cancel_flag = options ? options->cancel_flag : nullptr;
    auto report = [&](const std::string &msg) {
        if (options && options->progress_cb) {
            options->progress_cb(msg.c_str(), options->progress_user_data);
        }
    };
    auto elapsed_ms = [&]() -> uint64_t {
        return static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - t0
            ).count()
        );
    };
    auto last_stream_emit = std::chrono::steady_clock::now() -
                            std::chrono::milliseconds(100);
    if (cancel_flag && *cancel_flag) return ZLAF_ERR_CANCELLED;

    /* PROBE */
    {
        zlaf_encode_progress_event_t ev{};
        ev.phase = ZLAF_PHASE_PROBE;
        ev.progress_01 = 0.0f;
        copy_cstr_s(ev.message, sizeof(ev.message), "Probe: PCM source ready");
        if (options && options->source_path) {
            copy_cstr_s(ev.source_path, sizeof(ev.source_path), options->source_path);
        }
        ev.cd_track_number = options ? options->cd_track_number : 0;
        copy_cstr_s(ev.container_codec, sizeof(ev.container_codec), "PCM");
        copy_cstr_s(ev.source_codec, sizeof(ev.source_codec), "raw_pcm");
        ev.input_file_size = pcm_len;
        ev.sample_rate = sample_rate;
        ev.bits_per_sample = static_cast<uint16_t>(sample_width * 8);
        ev.channels = channels;
        copy_cstr_s(ev.channel_layout, sizeof(ev.channel_layout),
                    channels == 1 ? "mono" : (channels == 2 ? "stereo" : "multi"));
        ev.total_pcm_frames = num_frames;
        ev.duration_ms = sample_rate
                             ? (num_frames * 1000ull) / static_cast<uint64_t>(sample_rate)
                             : 0;
        copy_cstr_s(ev.decode_backend, sizeof(ev.decode_backend), "in_memory_pcm");
        emit_encode_event(options, ev);
    }

    zlaf_worker_budget_t budget{};
    int rc = zlaf_resolve_worker_budget(
        options ? options->backend : ZLAF_BACKEND_V6_STANDARD,
        options ? options->hwi_logical_cpus : 0,
        0, 0, 0,
        options ? options->max_workers_override : 0,
        &budget
    );
    if (rc != ZLAF_OK) return rc;

    const ProfileConfig &cfg = resolve_profile(budget.backend_id, options ? options->classic_profile : nullptr);
    int32_t workers = budget.effective_workers;

    /* CONFIG */
    {
        zlaf_encode_progress_event_t ev{};
        ev.phase = ZLAF_PHASE_CONFIG;
        ev.progress_01 = 0.05f;
        const std::string cfg_msg = std::string(budget.mode_label) + ": Stage 1/3 Cov-LPC + Cross + Sign-LMS (" +
                                    std::to_string(workers) + " native worker(s))...";
        copy_cstr_s(ev.message, sizeof(ev.message), cfg_msg);
        copy_cstr_s(ev.container_version, sizeof(ev.container_version), "V8");
        copy_cstr_s(ev.provenance_mode, sizeof(ev.provenance_mode), budget.mode_label);
        copy_cstr_s(ev.profile_generation, sizeof(ev.profile_generation), cfg.name);
        ev.worker_threads = workers;
        ev.lzma_level = static_cast<int32_t>(cfg.preset);
        ev.dict_size_bytes = cfg.max_dict;
        ev.lzma_lc = 4;
        ev.lzma_lp = 0;
        ev.lzma_pb = 0;
        copy_cstr_s(ev.match_finder, sizeof(ev.match_finder), (cfg.preset >= 4) ? "bt4" : "hc4");
        copy_cstr_s(ev.filter_chain, sizeof(ev.filter_chain), "Cov-LPC+Cross+LMS+LZMA2");
        ev.chunk_bytes = static_cast<uint32_t>(cfg.super_block) * channels * sample_width;
        emit_encode_event(options, ev);
    }

    report(std::string(budget.mode_label) + ": Stage 1/3 Cov-LPC + Cross + Sign-LMS (" +
           std::to_string(workers) + " native worker(s))...");

    std::string orig_sha256 = zlaf::Sha256::hex_of(pcm_data, pcm_len);
    const uint32_t pcm_crc = crc32_ieee(pcm_data, pcm_len);
    std::vector<int64_t> samples;
    zlaf::pcm_bytes_to_int64_interleaved(pcm_data, num_frames, channels, sample_width, samples);
    if (cancel_flag && *cancel_flag) return ZLAF_ERR_CANCELLED;

    size_t super_blk = static_cast<size_t>(cfg.super_block);
    size_t n_supers = (static_cast<size_t>(num_frames) + super_blk - 1) / super_blk;
    int cross_rad = (channels == 2) ? cfg.cross_radius : 0;

    struct SuperOut {
        std::vector<EncodedBlock> blocks;
        std::vector<uint8_t> lms_modes;
    };
    std::vector<SuperOut> super_outs(n_supers);
    std::atomic<bool> cancelled{false};
    std::atomic<size_t> supers_done{0};
    std::mutex stream_emit_mtx;
    size_t supers_emitted_max = 0;
    bool final_s1_emitted = false;

    zlaf::parallel_for_items(n_supers, workers, [&](size_t s_idx) {
        if (cancelled.load(std::memory_order_relaxed) || (cancel_flag && *cancel_flag)) {
            cancelled.store(true, std::memory_order_relaxed);
            return;
        }
        size_t f_start = s_idx * super_blk;
        int f_len = static_cast<int>(std::min<size_t>(super_blk, static_cast<size_t>(num_frames) - f_start));
        double dummy_cost = 0.0;
        optimize_variable_block(
            samples.data() + f_start * channels,
            f_len,
            channels,
            cfg.min_block,
            cfg.max_order,
            cross_rad,
            sample_width,
            cfg.part_size,
            super_outs[s_idx].blocks,
            dummy_cost
        );
        auto &blks = super_outs[s_idx].blocks;
        super_outs[s_idx].lms_modes.resize(blks.size() * channels, 0);
        if (cfg.use_lms) {
            for (size_t bi = 0; bi < blks.size(); ++bi) {
                for (int c = 0; c < channels; ++c) {
                    super_outs[s_idx].lms_modes[bi * channels + static_cast<size_t>(c)] =
                        optimize_channel_lms(blks[bi].channels[static_cast<size_t>(c)].residual, cfg.part_size);
                }
            }
        }
        const size_t raw_done = supers_done.fetch_add(1, std::memory_order_relaxed) + 1;
        if (options && options->event_cb) {
            std::lock_guard<std::mutex> lk(stream_emit_mtx);
            const size_t done = std::max(raw_done, supers_emitted_max);
            const auto now = std::chrono::steady_clock::now();
            const bool is_final = (done >= n_supers) && !final_s1_emitted;
            if (is_final || (done < n_supers && now - last_stream_emit >= std::chrono::milliseconds(60))) {
                last_stream_emit = now;
                supers_emitted_max = done;
                if (done >= n_supers) final_s1_emitted = true;
                zlaf_encode_progress_event_t ev{};
                ev.phase = ZLAF_PHASE_STREAM;
                ev.progress_01 = 0.05f + 0.40f * (static_cast<float>(done) / static_cast<float>(std::max<size_t>(1, n_supers)));
                ev.worker_threads = workers;
                ev.pcm_frames_done = std::min<uint64_t>(num_frames, static_cast<uint64_t>(done) * super_blk);
                ev.pcm_bytes_read = ev.pcm_frames_done * frame_bytes;
                const std::string smsg = std::string(budget.mode_label) + ": Stage 1/3 Cov-LPC + Cross + Sign-LMS (block " +
                                         std::to_string(done) + "/" + std::to_string(n_supers) + ", " +
                                         std::to_string(workers) + " worker(s))...";
                copy_cstr_s(ev.message, sizeof(ev.message), smsg);
                ev.cumulative_elapsed_ms = elapsed_ms();
                emit_encode_event(options, ev);
            }
        }
    });
    if (cancelled.load() || (cancel_flag && *cancel_flag)) return ZLAF_ERR_CANCELLED;
    samples.clear();
    samples.shrink_to_fit();

    /* Assemble block-major metadata and channel-major ZigZag residuals */
    std::vector<uint16_t> blens;
    std::vector<uint8_t> smodes, orders, cb_flags;
    std::vector<int16_t> self_coeffs, cross_coeffs;
    std::vector<int64_t> warmups;
    std::vector<std::vector<uint64_t>> ch_zz(channels);

    double order_sum = 0.0;
    size_t cross_cnt = 0, lms_cnt = 0;

    for (size_t s_idx = 0; s_idx < n_supers; ++s_idx) {
        auto &so = super_outs[s_idx];
        for (size_t bi = 0; bi < so.blocks.size(); ++bi) {
            auto &b = so.blocks[bi];
            blens.push_back(b.len);
            smodes.push_back(b.stereo_mode);
            for (int c = 0; c < channels; ++c) {
                auto &ch_r = b.channels[static_cast<size_t>(c)];
                uint8_t lm = so.lms_modes[bi * channels + static_cast<size_t>(c)];
                orders.push_back(ch_r.order);
                order_sum += ch_r.order;
                if (c == 1 && ch_r.has_cross) ++cross_cnt;
                if (lm > 0) ++lms_cnt;
                uint8_t flag = static_cast<uint8_t>((ch_r.shift & 0x0Fu) | ((ch_r.has_cross & 1u) << 4u) | ((lm & 7u) << 5u));
                cb_flags.push_back(flag);
                self_coeffs.insert(self_coeffs.end(), ch_r.q_self.begin(), ch_r.q_self.end());
                if (ch_r.has_cross) {
                    cross_coeffs.insert(cross_coeffs.end(), ch_r.q_cross.begin(), ch_r.q_cross.end());
                }
                warmups.insert(warmups.end(), ch_r.warmup.begin(), ch_r.warmup.end());
                for (int64_t rv : ch_r.residual) {
                    ch_zz[static_cast<size_t>(c)].push_back(zigzag_encode(rv));
                }
                ch_r.residual.clear();
                ch_r.residual.shrink_to_fit();
            }
        }
    }
    super_outs.clear();
    super_outs.shrink_to_fit();

    size_t total_res = 0;
    for (int c = 0; c < channels; ++c) total_res += ch_zz[static_cast<size_t>(c)].size();
    std::vector<uint64_t> zz_flat;
    zz_flat.reserve(total_res);
    uint64_t max_z = 0;
    for (int c = 0; c < channels; ++c) {
        for (uint64_t v : ch_zz[static_cast<size_t>(c)]) max_z = std::max(max_z, v);
        zz_flat.insert(zz_flat.end(), ch_zz[static_cast<size_t>(c)].begin(), ch_zz[static_cast<size_t>(c)].end());
        ch_zz[static_cast<size_t>(c)].clear();
        ch_zz[static_cast<size_t>(c)].shrink_to_fit();
    }

    /* Serialize meta_raw & warmup_raw */
    std::vector<uint8_t> meta_raw;
    meta_raw.reserve(blens.size() * 3 + orders.size() * 2 + (self_coeffs.size() + cross_coeffs.size()) * 2);
    for (uint16_t bl : blens) wr_u16_le(meta_raw, bl);
    meta_raw.insert(meta_raw.end(), smodes.begin(), smodes.end());
    meta_raw.insert(meta_raw.end(), orders.begin(), orders.end());
    meta_raw.insert(meta_raw.end(), cb_flags.begin(), cb_flags.end());
    for (int16_t sc : self_coeffs) wr_i16_le(meta_raw, sc);
    for (int16_t cc : cross_coeffs) wr_i16_le(meta_raw, cc);

    uint32_t warm_elem = (sample_width <= 3) ? 4u : 8u;
    std::vector<uint8_t> warmup_raw;
    warmup_raw.reserve(warmups.size() * warm_elem);
    for (int64_t wv : warmups) {
        if (sample_width <= 3) wr_u32_le(warmup_raw, static_cast<uint32_t>(static_cast<int32_t>(wv)));
        else wr_u64_le(warmup_raw, static_cast<uint64_t>(wv));
    }

    report(std::string(budget.mode_label) + ": Stage 2/3 Rice + Bounded LZMA2 pilot & compression...");

    const size_t n_blocks_count = blens.size();
    const size_t n_orders_count = orders.size();
    if (n_blocks_count > UINT32_MAX) return ZLAF_ERR_INVALID_ARG;

    uint32_t dict_small = std::min<uint32_t>(cfg.max_dict, 1024u * 1024u);
    std::vector<uint8_t> meta_blob, warm_plain, warm_delta;
    rc = zlaf::xz_compress_bounded(meta_raw.data(), meta_raw.size(), cfg.preset, cfg.nice_len, cfg.depth, dict_small, 0, 0, 0, 0, meta_blob, cancel_flag);
    if (rc != ZLAF_OK) return rc;
    meta_raw.clear();
    meta_raw.shrink_to_fit();
    smodes.clear(); smodes.shrink_to_fit();
    cb_flags.clear(); cb_flags.shrink_to_fit();
    self_coeffs.clear(); self_coeffs.shrink_to_fit();
    cross_coeffs.clear(); cross_coeffs.shrink_to_fit();

    rc = zlaf::xz_compress_bounded(warmup_raw.data(), warmup_raw.size(), cfg.preset, cfg.nice_len, cfg.depth, dict_small, 0, 0, 0, 0, warm_plain, cancel_flag);
    if (rc != ZLAF_OK) return rc;
    if (warmup_raw.size() >= 64) {
        rc = zlaf::xz_compress_bounded(warmup_raw.data(), warmup_raw.size(), cfg.preset, cfg.nice_len, cfg.depth, dict_small, 2, 0, 2, warm_elem, warm_delta, cancel_flag);
        if (rc != ZLAF_OK) return rc;
    }
    warmup_raw.clear();
    warmup_raw.shrink_to_fit();
    warmups.clear();
    warmups.shrink_to_fit();
    std::vector<uint8_t> warmup_blob = (!warm_delta.empty() && warm_delta.size() < warm_plain.size())
        ? std::move(warm_delta)
        : std::move(warm_plain);
    warm_plain.clear(); warm_plain.shrink_to_fit();
    warm_delta.clear(); warm_delta.shrink_to_fit();

    /* Evaluate 6 Rice candidates (3 part sizes x {Nibble, Crumb}) in parallel */
    {
        zlaf_encode_progress_event_t ev{};
        ev.phase = ZLAF_PHASE_STREAM;
        ev.progress_01 = 0.48f;
        ev.worker_threads = workers;
        ev.pcm_frames_done = num_frames;
        ev.pcm_bytes_read = pcm_len;
        copy_cstr_s(ev.message, sizeof(ev.message),
                    std::string(budget.mode_label) + ": Stage 2/3 Rice Viterbi 6-candidate pilot...");
        ev.cumulative_elapsed_ms = elapsed_ms();
        emit_encode_event(options, ev);
    }
    struct PilotCand {
        size_t est_total = SIZE_MAX;
        int psz = 256;
        uint8_t emode = 1;
        uint32_t lc = 4;
        const char *kind_lbl = "Nibble";
        std::vector<uint16_t> plens;
        std::vector<uint8_t> all_k;
        std::vector<uint8_t> q_packed;
        std::vector<uint8_t> esc_raw;
        std::vector<uint8_t> k_raw;
        size_t rem_bytes_exact = 0;
    };
    std::array<PilotCand, 6> pilots;
    std::atomic<int> pilot_err{ZLAF_OK};

    zlaf::parallel_for_items(6, std::min<int32_t>(workers, 6), [&](size_t idx) {
        if (pilot_err.load(std::memory_order_relaxed) != ZLAF_OK) return;
        int psz = cfg.cand_part_sizes[idx / 2];
        bool is_crumb = (idx % 2) == 1;
        uint64_t ecap = is_crumb ? 3ULL : 15ULL;
        auto &pc = pilots[idx];
        pc.psz = psz;
        pc.emode = is_crumb ? 3 : 1;
        pc.lc = is_crumb ? 2u : 4u;
        pc.kind_lbl = is_crumb ? "Crumb" : "Nibble";
        pc.plens = build_plens_channel_major(blens, orders, channels, psz);
        pc.all_k = optimize_partition_k_viterbi(zz_flat, pc.plens, ecap);
        pc.rem_bytes_exact = 0;
        for (size_t p = 0; p < pc.plens.size(); ++p) {
            pc.rem_bytes_exact += (static_cast<size_t>(pc.plens[p]) * pc.all_k[p] + 7u) >> 3u;
        }
        extract_quotients_and_escapes(zz_flat, pc.plens, pc.all_k, ecap, pc.q_packed, pc.esc_raw);
        pc.k_raw = encode_k_delta(pc.all_k);

        auto qp_s = pilot_sample_packed_by_samples(pc.q_packed, is_crumb ? 4 : 2, zz_flat.size(), 262144);
        std::vector<uint8_t> qp_c, esc_c, k_c;
        int r1 = zlaf::xz_compress_bounded(qp_s.data(), qp_s.size(), 3, 64, 0, 262144, pc.lc, 0, 0, 0, qp_c, cancel_flag);
        if (r1 != ZLAF_OK) { pilot_err.store(r1, std::memory_order_relaxed); return; }
        size_t est_qm = static_cast<size_t>(qp_c.size() * (static_cast<double>(pc.q_packed.size()) / std::max<size_t>(1, qp_s.size())));

        size_t est_qe = 0;
        if (!pc.esc_raw.empty()) {
            auto es = pilot_sample_bytes(pc.esc_raw, 32768);
            r1 = zlaf::xz_compress_bounded(es.data(), es.size(), 3, 64, 0, 262144, 0, 0, 0, 0, esc_c, cancel_flag);
            if (r1 != ZLAF_OK) { pilot_err.store(r1, std::memory_order_relaxed); return; }
            est_qe = static_cast<size_t>(esc_c.size() * (static_cast<double>(pc.esc_raw.size()) / std::max<size_t>(1, es.size())));
        }
        size_t est_k = 0;
        if (!pc.k_raw.empty()) {
            auto ks = pilot_sample_bytes(pc.k_raw, 32768);
            r1 = zlaf::xz_compress_bounded(ks.data(), ks.size(), 3, 64, 0, 262144, 0, 0, 0, 0, k_c, cancel_flag);
            if (r1 != ZLAF_OK) { pilot_err.store(r1, std::memory_order_relaxed); return; }
            est_k = static_cast<size_t>(k_c.size() * (static_cast<double>(pc.k_raw.size()) / std::max<size_t>(1, ks.size())));
        }
        pc.est_total = est_k + est_qm + est_qe + pc.rem_bytes_exact;
    });
    if (pilot_err.load() != ZLAF_OK) return pilot_err.load();

    size_t best_nib = 0, best_crm = 1;
    for (size_t i = 0; i < 6; i += 2) if (pilots[i].est_total < pilots[best_nib].est_total) best_nib = i;
    for (size_t i = 1; i < 6; i += 2) if (pilots[i].est_total < pilots[best_crm].est_total) best_crm = i;

    size_t primary_idx = (pilots[best_nib].est_total <= pilots[best_crm].est_total) ? best_nib : best_crm;
    size_t runner_idx = (primary_idx == best_nib) ? best_crm : best_nib;

    auto compress_full_cand = [&](const PilotCand &pc, std::vector<uint8_t> &kb, std::vector<uint8_t> &qmb, std::vector<uint8_t> &eb) -> int {
        int r = zlaf::xz_compress_bounded(pc.k_raw.data(), pc.k_raw.size(), cfg.preset, cfg.nice_len, cfg.depth, dict_small, 0, 0, 0, 0, kb, cancel_flag);
        if (r != ZLAF_OK) return r;
        r = zlaf::xz_compress_bounded(pc.esc_raw.data(), pc.esc_raw.size(), cfg.preset, cfg.nice_len, cfg.depth, dict_small, 0, 0, 0, 0, eb, cancel_flag);
        if (r != ZLAF_OK) return r;
        r = zlaf::xz_compress_bounded(pc.q_packed.data(), pc.q_packed.size(), cfg.preset, cfg.nice_len, cfg.depth, cfg.max_dict, pc.lc, 0, 0, 0, qmb, cancel_flag);
        return r;
    };

    std::vector<uint8_t> k_blob, q_main_blob, q_esc_blob;
    {
        zlaf_encode_progress_event_t ev{};
        ev.phase = ZLAF_PHASE_STREAM;
        ev.progress_01 = 0.62f;
        ev.worker_threads = workers;
        ev.pcm_frames_done = num_frames;
        ev.pcm_bytes_read = pcm_len;
        copy_cstr_s(ev.message, sizeof(ev.message),
                    std::string(budget.mode_label) + ": Stage 2/3 Bounded LZMA2 entropy compression (" +
                    std::string(pilots[primary_idx].kind_lbl) + "-Rice)...");
        ev.cumulative_elapsed_ms = elapsed_ms();
        emit_encode_event(options, ev);
    }
    rc = compress_full_cand(pilots[primary_idx], k_blob, q_main_blob, q_esc_blob);
    if (rc != ZLAF_OK) return rc;
    size_t win_idx = primary_idx;
    size_t best_full_sz = k_blob.size() + q_main_blob.size() + q_esc_blob.size() + pilots[primary_idx].rem_bytes_exact;

    if (pilots[runner_idx].est_total <= static_cast<size_t>(pilots[primary_idx].est_total * 1.015)) {
        std::vector<uint8_t> kb2, qmb2, eb2;
        rc = compress_full_cand(pilots[runner_idx], kb2, qmb2, eb2);
        if (rc != ZLAF_OK) return rc;
        size_t sz2 = kb2.size() + qmb2.size() + eb2.size() + pilots[runner_idx].rem_bytes_exact;
        if (sz2 < best_full_sz) {
            win_idx = runner_idx;
            best_full_sz = sz2;
            k_blob = std::move(kb2);
            q_main_blob = std::move(qmb2);
            q_esc_blob = std::move(eb2);
        }
    }

    uint16_t chosen_psz = static_cast<uint16_t>(pilots[win_idx].psz);
    uint8_t chosen_emode = pilots[win_idx].emode;
    std::string winner_label = std::string(pilots[win_idx].kind_lbl) + "-Rice (psz=" + std::to_string(chosen_psz) + ", cal-k)";
    std::vector<uint16_t> winner_plens = std::move(pilots[win_idx].plens);
    std::vector<uint8_t> winner_all_k = std::move(pilots[win_idx].all_k);
    for (auto &pc : pilots) {
        pc.plens.clear(); pc.plens.shrink_to_fit();
        pc.all_k.clear(); pc.all_k.shrink_to_fit();
        pc.q_packed.clear(); pc.q_packed.shrink_to_fit();
        pc.esc_raw.clear(); pc.esc_raw.shrink_to_fit();
        pc.k_raw.clear(); pc.k_raw.shrink_to_fit();
    }
    blens.clear(); blens.shrink_to_fit();
    orders.clear(); orders.shrink_to_fit();

    std::vector<uint8_t> rem_raw = pack_remainders(zz_flat, winner_plens, winner_all_k);
    winner_plens.clear(); winner_plens.shrink_to_fit();
    winner_all_k.clear(); winner_all_k.shrink_to_fit();
    uint8_t rem_flag = 0;
    std::vector<uint8_t> rem_blob;
    if (cfg.test_rem_lzma && rem_raw.size() > 4096) {
        auto rs = pilot_sample_bytes(rem_raw, 32768);
        std::vector<uint8_t> rp;
        rc = zlaf::xz_compress_bounded(rs.data(), rs.size(), 2, 64, 0, 131072, 0, 0, 0, 0, rp, cancel_flag);
        if (rc != ZLAF_OK) return rc;
        if (rp.size() < static_cast<size_t>(rs.size() * 0.992)) {
            std::vector<uint8_t> rcand;
            rc = zlaf::xz_compress_bounded(rem_raw.data(), rem_raw.size(), cfg.preset, cfg.nice_len, cfg.depth, cfg.max_dict, 0, 0, 0, 0, rcand, cancel_flag);
            if (rc != ZLAF_OK) return rc;
            if (rcand.size() < rem_raw.size()) {
                rem_blob = std::move(rcand);
                rem_flag = 1;
            }
        }
    }
    if (rem_flag == 0) {
        rem_blob = std::move(rem_raw);
    } else {
        rem_raw.clear();
        rem_raw.shrink_to_fit();
    }

    uint8_t chosen_fbyte = rem_flag;
    size_t rice_total = k_blob.size() + q_main_blob.size() + q_esc_blob.size() + rem_blob.size();

    /* Byte-Planes check for silent / synthetic / low-bit signals (4 strided 8192-sample slices) */
    int num_planes = 1;
    if (max_z > 0) {
        uint64_t tmp = max_z;
        int bits = 0;
        while (tmp > 0) { ++bits; tmp >>= 1u; }
        num_planes = std::max(1, (bits + 7) / 8);
    }
    if (!zz_flat.empty() && (num_planes <= 2 || rice_total < zz_flat.size() / 2)) {
        constexpr size_t BP_SLICES = 4;
        constexpr size_t BP_SLICE_LEN = 8192;
        const bool strided_bp = zz_flat.size() > (BP_SLICES * BP_SLICE_LEN);
        const size_t s_n = strided_bp ? (BP_SLICES * BP_SLICE_LEN) : zz_flat.size();
        const size_t bp_stride = strided_bp ? ((zz_flat.size() - BP_SLICE_LEN) / (BP_SLICES - 1)) : 0;
        double scale_bp = static_cast<double>(zz_flat.size()) / static_cast<double>(s_n);
        size_t bp_est = 0;
        for (int p = 0; p < num_planes; ++p) {
            std::vector<uint8_t> ps(s_n);
            if (strided_bp) {
                for (size_t sl = 0; sl < BP_SLICES; ++sl) {
                    const size_t src_off = sl * bp_stride;
                    const size_t dst_off = sl * BP_SLICE_LEN;
                    for (size_t i = 0; i < BP_SLICE_LEN; ++i) {
                        ps[dst_off + i] = static_cast<uint8_t>((zz_flat[src_off + i] >> (8 * p)) & 0xFFULL);
                    }
                }
            } else {
                for (size_t i = 0; i < s_n; ++i) ps[i] = static_cast<uint8_t>((zz_flat[i] >> (8 * p)) & 0xFFULL);
            }
            std::vector<uint8_t> pc_out;
            rc = zlaf::xz_compress_bounded(ps.data(), ps.size(), 2, 64, 0, 131072, 0, 0, 0, 0, pc_out, cancel_flag);
            if (rc != ZLAF_OK) return rc;
            bp_est += static_cast<size_t>(pc_out.size() * scale_bp) + 4;
        }
        if (bp_est < static_cast<size_t>(rice_total * 1.05)) {
            std::vector<uint8_t> packed_bp;
            for (int p = 0; p < num_planes; ++p) {
                std::vector<uint8_t> pb_in(zz_flat.size());
                for (size_t i = 0; i < zz_flat.size(); ++i) pb_in[i] = static_cast<uint8_t>((zz_flat[i] >> (8 * p)) & 0xFFULL);
                std::vector<uint8_t> pb_xz;
                rc = zlaf::xz_compress_bounded(pb_in.data(), pb_in.size(), cfg.preset, cfg.nice_len, cfg.depth, cfg.max_dict, 0, 0, 0, 0, pb_xz, cancel_flag);
                if (rc != ZLAF_OK) return rc;
                if (pb_xz.size() > UINT32_MAX) return ZLAF_ERR_OOM;
                wr_u32_le(packed_bp, static_cast<uint32_t>(pb_xz.size()));
                packed_bp.insert(packed_bp.end(), pb_xz.begin(), pb_xz.end());
            }
            if (packed_bp.size() < rice_total) {
                chosen_emode = 0;
                chosen_fbyte = static_cast<uint8_t>(num_planes);
                winner_label = "Byte-Planes (" + std::to_string(num_planes) + "P)";
                k_blob.clear(); k_blob.shrink_to_fit();
                q_main_blob = std::move(packed_bp);
                q_esc_blob.clear(); q_esc_blob.shrink_to_fit();
                rem_blob.clear(); rem_blob.shrink_to_fit();
            }
        }
    }
    zz_flat.clear();
    zz_flat.shrink_to_fit();

    /* Stage 2/3 assembled entropy stream summary (unconditional, before METADATA_ART) */
    {
        zlaf_encode_progress_event_t ev{};
        ev.phase = ZLAF_PHASE_STREAM;
        ev.progress_01 = 0.80f;
        ev.worker_threads = workers;
        copy_cstr_s(ev.message, sizeof(ev.message),
                    std::string(budget.mode_label) + ": Stage 2/3 Entropy stream packed (" + winner_label + ")");
        ev.pcm_frames_done = num_frames;
        ev.pcm_bytes_read = pcm_len;
        ev.compressed_bytes_written =
            meta_blob.size() + k_blob.size() + warmup_blob.size() +
            q_main_blob.size() + q_esc_blob.size() + rem_blob.size();
        ev.compression_ratio =
            pcm_len > 0
                ? static_cast<double>(ev.compressed_bytes_written) / static_cast<double>(pcm_len)
                : 0.0;
        const double secs = std::max(1e-6, static_cast<double>(elapsed_ms()) / 1000.0);
        ev.throughput_mb_s = (static_cast<double>(pcm_len) / (1024.0 * 1024.0)) / secs;
        const double audio_sec =
            sample_rate > 0 ? static_cast<double>(num_frames) / static_cast<double>(sample_rate) : 0.0;
        ev.realtime_x = audio_sec > 0.0 ? (audio_sec / secs) : 0.0;
        ev.bitrate_kbps =
            audio_sec > 0.0
                ? (static_cast<double>(ev.compressed_bytes_written) * 8.0 / 1000.0) / audio_sec
                : 0.0;
        ev.pcm_crc32 = pcm_crc;
        ev.cumulative_elapsed_ms = elapsed_ms();
        emit_encode_event(options, ev);
    }

    /* Metadata & lossless artwork packaging */
    zlaf::TagMap in_tags;
    if (options && options->tags_json && options->tags_json[0] != '\0') {
        if (!zlaf::parse_flat_json_object(options->tags_json, in_tags)) return ZLAF_ERR_INVALID_ARG;
    }
    zlaf::TagMap clean_tags = zlaf::apply_v6_provenance_tags(in_tags, budget.backend_id);

    const bool sidecar_art =
        options && options->art_file && options->art_file[0] != '\0';
    if (sidecar_art) {
        const int art_rc = zlaf_validate_art_filename(options->art_file);
        if (art_rc != ZLAF_OK) return art_rc;
        clean_tags["art_file"] = options->art_file;
    }

    std::vector<uint8_t> stored_art;
    std::string art_codec;
    size_t art_orig_bytes = 0;
    std::string artwork_mode = sidecar_art ? "external_7zart" : "none";
    if (options && options->artwork_data && options->artwork_len > 0) {
        art_orig_bytes = options->artwork_len;
        auto mime = zlaf::detect_image_mime(options->artwork_data, options->artwork_len);
        std::vector<uint8_t> xz_art;
        rc = zlaf::xz_compress_bounded(
            options->artwork_data, options->artwork_len,
            6, 128, 0, cfg.art_max_dict, 0, 0, 0, 0, xz_art, cancel_flag
        );
        if (rc == ZLAF_ERR_CANCELLED) return ZLAF_ERR_CANCELLED;
        std::vector<uint8_t> encoded_7zart;
        if (rc == ZLAF_OK && 6 + xz_art.size() < options->artwork_len) {
            encoded_7zart.insert(encoded_7zart.end(), ART_MAGIC_LZMA, ART_MAGIC_LZMA + 6);
            encoded_7zart.insert(encoded_7zart.end(), xz_art.begin(), xz_art.end());
            art_codec = "7ZART-LZMA2";
        } else {
            encoded_7zart.assign(options->artwork_data, options->artwork_data + options->artwork_len);
            art_codec = "Raw";
        }
        if (sidecar_art) {
            /* Omit embedded 7ZART bytes; callers write identical sidecar via art_file. */
            artwork_mode = "sidecar_7zart_file";
            clean_tags["art_mime"] = mime;
            clean_tags["art_codec"] = art_codec;
            clean_tags["art_orig_bytes"] = std::to_string(art_orig_bytes);
            /* Expose encoded buffer size in telemetry only; not embedded. */
            stored_art = std::move(encoded_7zart); /* temporarily hold for telemetry then clear */
        } else {
            artwork_mode = "embedded_7zart";
            stored_art = std::move(encoded_7zart);
            clean_tags["art_mime"] = mime;
            clean_tags["art_codec"] = art_codec;
            clean_tags["art_orig_bytes"] = std::to_string(art_orig_bytes);
        }
    }

    const size_t art_encoded_for_telem = stored_art.size();
    if (sidecar_art) {
        stored_art.clear(); /* 0 embedded art bytes when sidecar active */
    }

    /* METADATA_ART */
    {
        zlaf_encode_progress_event_t ev{};
        ev.phase = ZLAF_PHASE_METADATA_ART;
        ev.progress_01 = 0.85f;
        copy_cstr_s(ev.message, sizeof(ev.message), "Metadata & artwork packaging");
        ev.tag_count = static_cast<int32_t>(clean_tags.size());
        {
            std::string summary;
            for (const auto &kv : clean_tags) {
                if (!summary.empty()) summary += ';';
                summary += kv.first;
                summary += '=';
                summary += kv.second.substr(0, 48);
                if (summary.size() > 480) break;
            }
            copy_cstr_s(ev.tags_summary, sizeof(ev.tags_summary), summary);
        }
        copy_cstr_s(ev.artwork_mode, sizeof(ev.artwork_mode), artwork_mode);
        copy_cstr_s(ev.artwork_source, sizeof(ev.artwork_source),
                    art_orig_bytes > 0 ? "user" : (sidecar_art ? "external_7zart" : "none"));
        copy_cstr_s(ev.art_codec, sizeof(ev.art_codec), art_codec);
        ev.art_encoded_bytes = art_encoded_for_telem;
        if (sidecar_art) {
            copy_cstr_s(ev.sidecar_filename, sizeof(ev.sidecar_filename), options->art_file);
        }
        ev.cumulative_elapsed_ms = elapsed_ms();
        emit_encode_event(options, ev);
    }

    std::string tag_json = zlaf::serialize_flat_json_object(clean_tags);
    const size_t tag_json_bytes = tag_json.size();
    const size_t stored_art_bytes = stored_art.size();
    if (tag_json_bytes > UINT32_MAX || stored_art_bytes > UINT32_MAX) return ZLAF_ERR_OOM;

    std::vector<uint8_t> *blobs[6] = {&meta_blob, &k_blob, &warmup_blob, &q_main_blob, &q_esc_blob, &rem_blob};
    for (const auto *b : blobs) {
        if (b->size() > UINT32_MAX) return ZLAF_ERR_OOM;
    }

    /* Assemble final .7ZLAF\x08 container (v8: v5-identical layout, BZMR payloads)
     * and release intermediate blob vectors before Stage-3 decode verify */
    std::vector<uint8_t> container;
    size_t est_sz = 40 + tag_json_bytes + stored_art_bytes + 24 +
                    meta_blob.size() + k_blob.size() + warmup_blob.size() +
                    q_main_blob.size() + q_esc_blob.size() + rem_blob.size();
    container.reserve(est_sz);
    container.insert(container.end(), MAGIC_V8, MAGIC_V8 + 6);
    wr_u16_le(container, channels);
    wr_u16_le(container, sample_width);
    wr_u32_le(container, sample_rate);
    wr_u64_le(container, num_frames);
    wr_u32_le(container, static_cast<uint32_t>(n_blocks_count));
    wr_u16_le(container, chosen_psz);
    container.push_back(chosen_emode);
    container.push_back(static_cast<uint8_t>(cross_rad));
    container.push_back(chosen_fbyte);
    /* DEF-08 option (c): header byte 31 was reserved (always 0 before); v8
     * singles now flag it 1 = "SHA-256 integrity trailer present at EOF".
     * decode_v5 (C++) and decodeV5 (Android/Kotlin) are blob-driven and never
     * read byte 31 or the bytes past the sixth blob, so pre-change readers
     * ignore the flag and the trailer entirely. */
    container.push_back(1);
    wr_u32_le(container, static_cast<uint32_t>(tag_json_bytes));
    wr_u32_le(container, static_cast<uint32_t>(stored_art_bytes));
    if (!tag_json.empty()) {
        container.insert(container.end(), tag_json.begin(), tag_json.end());
        tag_json.clear();
        tag_json.shrink_to_fit();
    }
    if (!stored_art.empty()) {
        container.insert(container.end(), stored_art.begin(), stored_art.end());
        stored_art.clear();
        stored_art.shrink_to_fit();
    }
    for (auto *b : blobs) {
        wr_u32_le(container, static_cast<uint32_t>(b->size()));
        if (!b->empty()) {
            container.insert(container.end(), b->begin(), b->end());
            b->clear();
            b->shrink_to_fit();
        }
    }

    /* DEF-08 option (c): append the v8 single-track integrity trailer —
     * magic "7ZLAFSHA" + raw 32-byte SHA-256 of the source PCM — after the
     * payload, matching the reserved-byte flag written in the header above.
     * Appended BEFORE the encode-time verify below so that verify decodes the
     * final file exactly as written (trailer stripped, hash compared). */
    {
        static constexpr uint8_t kTrailerMagic[8] = {'7', 'Z', 'L', 'A', 'F', 'S', 'H', 'A'};
        auto hex_digit = [](char c) -> int {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'a' && c <= 'f') return c - 'a' + 10;
            if (c >= 'A' && c <= 'F') return c - 'A' + 10;
            return 0;
        };
        uint8_t sha_raw[32]{};
        for (int k = 0; k < 32; ++k) {
            sha_raw[static_cast<size_t>(k)] = static_cast<uint8_t>(
                (hex_digit(orig_sha256[static_cast<size_t>(2 * k)]) << 4) |
                hex_digit(orig_sha256[static_cast<size_t>(2 * k + 1)]));
        }
        container.insert(container.end(), kTrailerMagic, kTrailerMagic + sizeof(kTrailerMagic));
        container.insert(container.end(), sha_raw, sha_raw + sizeof(sha_raw));
    }

    /* VERIFY */
    {
        zlaf_encode_progress_event_t ev{};
        ev.phase = ZLAF_PHASE_VERIFY;
        ev.progress_01 = 0.92f;
        const std::string vmsg =
            std::string(budget.mode_label) + ": Stage 3/3 Independent SHA-256 lossless PCM verification...";
        copy_cstr_s(ev.message, sizeof(ev.message), vmsg);
        ev.pcm_crc32 = pcm_crc;
        copy_cstr_s(ev.payload_sha256_hex, sizeof(ev.payload_sha256_hex), orig_sha256);
        ev.compressed_bytes_written = container.size();
        ev.cumulative_elapsed_ms = elapsed_ms();
        emit_encode_event(options, ev);
    }
    report(std::string(budget.mode_label) + ": Stage 3/3 Independent SHA-256 lossless PCM verification...");
    zlaf_decoded_audio_t verify_dec{};
    rc = zlaf_decode_to_pcm_buffer(container.data(), container.size(), workers, cancel_flag, &verify_dec);
    if (rc != ZLAF_OK) return rc;
    bool sha_ok = (verify_dec.pcm_len == pcm_len) && (orig_sha256 == verify_dec.pcm_sha256);
    zlaf_free_decoded_audio(&verify_dec);
    if (!sha_ok) {
        return ZLAF_ERR_VERIFY_FAILED;
    }

    uint8_t *out_buf = static_cast<uint8_t *>(std::malloc(container.size()));
    if (!out_buf) return ZLAF_ERR_OOM;
    std::memcpy(out_buf, container.data(), container.size());
    *out_file_bytes = out_buf;
    *out_file_len = container.size();

    /* PUBLISH */
    {
        zlaf_encode_progress_event_t ev{};
        ev.phase = ZLAF_PHASE_PUBLISH;
        ev.progress_01 = 1.0f;
        copy_cstr_s(ev.message, sizeof(ev.message), "Publish: encode buffer ready");
        ev.pcm_frames_done = num_frames;
        ev.pcm_bytes_read = pcm_len;
        ev.compressed_bytes_written = container.size();
        ev.compression_ratio =
            pcm_len > 0 ? static_cast<double>(container.size()) / static_cast<double>(pcm_len) : 0.0;
        const double secs = std::max(1e-6, static_cast<double>(elapsed_ms()) / 1000.0);
        const double audio_sec =
            sample_rate > 0 ? static_cast<double>(num_frames) / static_cast<double>(sample_rate) : 0.0;
        ev.realtime_x = audio_sec > 0.0 ? (audio_sec / secs) : 0.0;
        ev.bitrate_kbps =
            audio_sec > 0.0
                ? (static_cast<double>(container.size()) * 8.0 / 1000.0) / audio_sec
                : 0.0;
        ev.pcm_crc32 = pcm_crc;
        copy_cstr_s(ev.payload_sha256_hex, sizeof(ev.payload_sha256_hex), orig_sha256);
        ev.temp_flush_ok = 1;
        ev.atomic_rename_ok = 1;
        ev.cumulative_elapsed_ms = elapsed_ms();
        emit_encode_event(options, ev);
    }

    if (out_stats) {
        std::memset(out_stats, 0, sizeof(*out_stats));
        copy_cstr_s(out_stats->backend_id, sizeof(out_stats->backend_id), budget.backend_id);
        copy_cstr_s(out_stats->backend_label, sizeof(out_stats->backend_label), budget.mode_label);
        copy_cstr_s(out_stats->effective_profile, sizeof(out_stats->effective_profile), cfg.name);
        copy_cstr_s(out_stats->winner_entropy, sizeof(out_stats->winner_entropy), winner_label);
        out_stats->budget = budget;
        out_stats->pcm_bytes = pcm_len;
        out_stats->output_bytes = container.size();
        out_stats->audio_only_bytes = container.size() - tag_json_bytes - stored_art_bytes;
        out_stats->artwork_orig_bytes = art_orig_bytes;
        out_stats->artwork_stored_bytes = stored_art_bytes;
        copy_cstr_s(out_stats->artwork_codec, sizeof(out_stats->artwork_codec), art_codec);
        uint64_t wav_equiv = pcm_len + 44ULL;
        out_stats->savings_pct = (1.0 - static_cast<double>(out_stats->audio_only_bytes) / static_cast<double>(wav_equiv)) * 100.0;
        out_stats->avg_lpc_order = (n_orders_count == 0) ? 0.0 : (order_sum / static_cast<double>(n_orders_count));
        out_stats->cross_channel_pct = (channels == 2 && n_blocks_count > 0)
            ? (static_cast<double>(cross_cnt) * 100.0 / static_cast<double>(n_blocks_count))
            : 0.0;
        out_stats->lms_pct = (n_orders_count == 0) ? 0.0 : (static_cast<double>(lms_cnt) * 100.0 / static_cast<double>(n_orders_count));
        auto t1 = std::chrono::steady_clock::now();
        out_stats->elapsed_sec = std::chrono::duration<double>(t1 - t0).count();
        out_stats->lossless_verified = 1;
        copy_cstr_s(out_stats->pcm_sha256, sizeof(out_stats->pcm_sha256), orig_sha256);
    }
    return ZLAF_OK;
}

ZLAF_API int zlaf_encode_wav_to_v5_file(
    const char *utf8_in_wav_path,
    const char *utf8_out_7zlaf_path,
    int overwrite,
    const zlaf_encode_options_t *options,
    zlaf_encode_stats_t *out_stats
) {
    if (!utf8_in_wav_path || !utf8_out_7zlaf_path) return ZLAF_ERR_INVALID_ARG;
    auto in_p = zlaf::path_from_utf8(utf8_in_wav_path);
    auto out_p = zlaf::path_from_utf8(utf8_out_7zlaf_path);

    std::error_code ec;
    if (!overwrite && std::filesystem::exists(out_p, ec)) {
        return ZLAF_ERR_FILE_EXISTS;
    }

    zlaf::WavPcmData wav_probe{};
    int rc = zlaf::probe_riff_wav_pcm(in_p, wav_probe);
    if (rc != ZLAF_OK) return rc;
    const uint64_t pcm_est = zlaf_decoder_estimated_pcm_bytes(
        wav_probe.channels, wav_probe.sample_width, wav_probe.num_frames);
    rc = zlaf_decoder_check_ram_budget(pcm_est);
    if (rc != ZLAF_OK) return rc;

    zlaf::WavPcmData wav;
    rc = zlaf::read_riff_wav_pcm(in_p, wav);
    if (rc != ZLAF_OK) return rc;

    uint8_t *encoded = nullptr;
    size_t encoded_len = 0;
    rc = zlaf_encode_pcm_to_v5_buffer(
        wav.pcm.data(),
        wav.pcm.size(),
        wav.channels,
        wav.sample_width,
        wav.sample_rate,
        options,
        &encoded,
        &encoded_len,
        out_stats
    );
    if (rc != ZLAF_OK) return rc;

    int io_err = ZLAF_OK;
    bool ok = zlaf::write_file_bytes_atomic(out_p, encoded, encoded_len, overwrite != 0, io_err);
    zlaf_free_buffer(encoded);
    return ok ? ZLAF_OK : io_err;
}

} // extern "C"
