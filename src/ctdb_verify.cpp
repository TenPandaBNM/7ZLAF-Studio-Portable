#include "zlaf/zlaf_core.h"

#include "sha256.hpp"
#include "wav_io.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <limits>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace zlaf {
int https_get_bytes(
    const char *https_url,
    const char *accept_header,
    uint32_t timeout_ms,
    size_t max_bytes,
    const char *pinned_host,
    std::vector<uint8_t> &out_body,
    uint32_t &out_http_status,
    std::string &err_out
);
} // namespace zlaf

namespace {

constexpr int32_t kDefaultMaxScanOffset = 1200;
constexpr int64_t kCdSectorBytes = 2352;

void copy_cstr(char *dst, size_t cap, std::string_view src) noexcept {
    if (!dst || cap == 0) return;
    const size_t n = std::min(cap - 1, src.size());
    if (n > 0) std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

inline bool is_cancelled(volatile int *cancel_flag) noexcept {
    return cancel_flag != nullptr && *cancel_flag != 0;
}

bool looks_like_tls_certificate_failure(std::string_view err) noexcept {
    if (err.empty()) return false;
    auto contains_ci = [](std::string_view hay, std::string_view needle) {
        if (needle.empty() || hay.size() < needle.size()) return false;
        for (size_t i = 0; i + needle.size() <= hay.size(); ++i) {
            bool ok = true;
            for (size_t j = 0; j < needle.size(); ++j) {
                const char a = static_cast<char>(std::tolower(static_cast<unsigned char>(hay[i + j])));
                const char b = static_cast<char>(std::tolower(static_cast<unsigned char>(needle[j])));
                if (a != b) {
                    ok = false;
                    break;
                }
            }
            if (ok) return true;
        }
        return false;
    };
    return contains_ci(err, "TLS certificate") ||
           contains_ci(err, "certificate verification") ||
           contains_ci(err, "secure failure") ||
           contains_ci(err, "SSLCert") ||
           contains_ci(err, "PEER_FAILED_VERIFICATION") ||
           contains_ci(err, "SSL_CACERT");
}

constexpr const char kCtdbTlsCertFailureDetail[] =
    "CTDB server TLS certificate validation failed. Its HTTPS identity could not be verified; "
    "verification/repair was not performed and staged audio was not published. "
    "Retry when the provider fixes HTTPS, or explicitly disable CTDB verify and RS repair "
    "in Settings > CD ripper to create an unverified secure rip. "
    "Certificate checks are not bypassed and no HTTP fallback is used.";

std::string format_crc_hex(uint32_t crc) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%08X", crc);
    return buf;
}

bool ascii_iequals(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

std::string_view trim_ws(std::string_view s) noexcept {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n')) {
        s.remove_prefix(1);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) {
        s.remove_suffix(1);
    }
    return s;
}

bool contains_case_insensitive(std::string_view hay, std::string_view needle) noexcept {
    if (needle.empty() || hay.size() < needle.size()) return false;
    const size_t lim = hay.size() - needle.size();
    for (size_t i = 0; i <= lim; ++i) {
        if (ascii_iequals(hay.substr(i, needle.size()), needle)) {
            return true;
        }
    }
    return false;
}

/* =========================================================================
 * IEEE 802.3 Reflected CRC-32 & GF(2) 32x32 Matrix crc32_combine
 * ========================================================================= */

struct Crc32Tables {
    uint32_t tbl[4][256]{};
    std::once_flag once;

    void ensure() noexcept {
        std::call_once(once, [this]() {
            for (uint32_t i = 0; i < 256; ++i) {
                uint32_t c = i;
                for (int k = 0; k < 8; ++k) {
                    c = (c & 1u) ? (0xEDB88320u ^ (c >> 1u)) : (c >> 1u);
                }
                tbl[0][i] = c;
            }
            for (uint32_t i = 0; i < 256; ++i) {
                tbl[1][i] = (tbl[0][i] >> 8u) ^ tbl[0][tbl[0][i] & 0xFFu];
                tbl[2][i] = (tbl[1][i] >> 8u) ^ tbl[0][tbl[1][i] & 0xFFu];
                tbl[3][i] = (tbl[2][i] >> 8u) ^ tbl[0][tbl[2][i] & 0xFFu];
            }
        });
    }
};

Crc32Tables &crc32_tables() noexcept {
    static Crc32Tables t;
    t.ensure();
    return t;
}

uint32_t crc32_update(uint32_t crc, const uint8_t *data, size_t len) noexcept {
    if (!data || len == 0) return crc;
    const auto &t = crc32_tables().tbl;
    uint32_t c = crc ^ 0xFFFFFFFFu;
    size_t i = 0;
    while (i + 4 <= len) {
        const uint32_t d = static_cast<uint32_t>(data[i]) |
                           (static_cast<uint32_t>(data[i + 1]) << 8u) |
                           (static_cast<uint32_t>(data[i + 2]) << 16u) |
                           (static_cast<uint32_t>(data[i + 3]) << 24u);
        c ^= d;
        c = t[3][c & 0xFFu] ^
            t[2][(c >> 8u) & 0xFFu] ^
            t[1][(c >> 16u) & 0xFFu] ^
            t[0][(c >> 24u) & 0xFFu];
        i += 4;
    }
    while (i < len) {
        c = t[0][(c ^ data[i]) & 0xFFu] ^ (c >> 8u);
        ++i;
    }
    return c ^ 0xFFFFFFFFu;
}

uint32_t crc32_update_zeros(uint32_t crc, size_t zero_len) noexcept {
    static constexpr uint8_t kZeroBlock[4096]{};
    size_t rem = zero_len;
    while (rem > 0) {
        const size_t step = std::min<size_t>(sizeof(kZeroBlock), rem);
        crc = crc32_update(crc, kZeroBlock, step);
        rem -= step;
    }
    return crc;
}

using Gf2Mat32 = std::array<uint32_t, 32>;

uint32_t gf2_matrix_times(const Gf2Mat32 &mat, uint32_t vec) noexcept {
    uint32_t sum = 0;
    size_t idx = 0;
    while (vec != 0) {
        if (vec & 1u) {
            sum ^= mat[idx];
        }
        vec >>= 1u;
        ++idx;
    }
    return sum;
}

Gf2Mat32 gf2_matrix_square(const Gf2Mat32 &mat) noexcept {
    Gf2Mat32 sq{};
    for (size_t i = 0; i < 32; ++i) {
        sq[i] = gf2_matrix_times(mat, mat[i]);
    }
    return sq;
}

Gf2Mat32 crc32_zero_matrix(size_t len2) noexcept {
    Gf2Mat32 odd{};
    odd[0] = 0xEDB88320u;
    for (size_t i = 1; i < 32; ++i) {
        odd[i] = 1u << (i - 1);
    }
    const Gf2Mat32 even = gf2_matrix_square(odd);
    odd = gf2_matrix_square(even);
    Gf2Mat32 step = gf2_matrix_square(odd); // 1 zero-byte operator

    Gf2Mat32 res{};
    for (size_t i = 0; i < 32; ++i) {
        res[i] = 1u << i;
    }
    size_t n = len2;
    while (n > 0) {
        if (n & 1u) {
            Gf2Mat32 next{};
            for (size_t i = 0; i < 32; ++i) {
                next[i] = gf2_matrix_times(step, res[i]);
            }
            res = next;
        }
        step = gf2_matrix_square(step);
        n >>= 1u;
    }
    return res;
}

inline uint32_t crc32_combine_pre(uint32_t crc1, uint32_t crc2, size_t len2, const Gf2Mat32 &mat) noexcept {
    if (len2 == 0) return crc1;
    return gf2_matrix_times(mat, crc1) ^ crc2;
}

/* =========================================================================
 * GF(2^16) Arithmetic with Primitive Polynomial 0x1100B (CUETools / PAR2)
 * ========================================================================= */

class Galois16 {
public:
    static constexpr uint32_t kPoly = 0x1100Bu;

    static const Galois16 &get() noexcept {
        static Galois16 inst;
        return inst;
    }

    uint16_t mul(uint16_t a, uint16_t b) const noexcept {
        if (a == 0 || b == 0) return 0;
        return exp_[log_[a] + log_[b]];
    }

    uint16_t inv(uint16_t a) const noexcept {
        if (a == 0) return 0;
        return exp_[65535 - log_[a]];
    }

    uint16_t pow(uint16_t a, int64_t p) const noexcept {
        if (p == 0) return 1;
        if (a == 0) return 0;
        int64_t pm = p % 65535;
        if (pm < 0) pm += 65535;
        return exp_[(static_cast<int64_t>(log_[a]) * pm) % 65535];
    }

    const uint16_t *exp_table() const noexcept { return exp_.data(); }
    const int32_t *log_table() const noexcept { return log_.data(); }

    bool solve_vandermonde(
        const std::vector<uint16_t> &roots,
        const std::vector<uint16_t> &syndromes,
        std::vector<uint16_t> &out_errs
    ) const {
        const size_t e = roots.size();
        out_errs.clear();
        if (e == 0) return true;
        if (e > syndromes.size()) return false;

        std::vector<uint16_t> mat(e * (e + 1), 0);
        auto at = [&](size_t r, size_t c) -> uint16_t & { return mat[r * (e + 1) + c]; };

        for (size_t k = 0; k < e; ++k) {
            for (size_t j = 0; j < e; ++j) {
                at(k, j) = pow(roots[j], static_cast<int64_t>(k));
            }
            at(k, e) = syndromes[k];
        }

        for (size_t col = 0; col < e; ++col) {
            size_t piv = e;
            for (size_t r = col; r < e; ++r) {
                if (at(r, col) != 0) {
                    piv = r;
                    break;
                }
            }
            if (piv == e) return false;
            if (piv != col) {
                for (size_t c = col; c <= e; ++c) {
                    std::swap(at(col, c), at(piv, c));
                }
            }
            const uint16_t inv_p = inv(at(col, col));
            for (size_t c = col; c <= e; ++c) {
                at(col, c) = mul(at(col, c), inv_p);
            }
            for (size_t r = 0; r < e; ++r) {
                if (r != col && at(r, col) != 0) {
                    const uint16_t f = at(r, col);
                    for (size_t c = col; c <= e; ++c) {
                        at(r, c) ^= mul(f, at(col, c));
                    }
                }
            }
        }

        out_errs.resize(e);
        for (size_t r = 0; r < e; ++r) {
            out_errs[r] = at(r, e);
        }

        // Verify all remaining check syndromes (k = e .. npar - 1)
        for (size_t k = e; k < syndromes.size(); ++k) {
            uint16_t chk = 0;
            for (size_t j = 0; j < e; ++j) {
                chk ^= mul(out_errs[j], pow(roots[j], static_cast<int64_t>(k)));
            }
            if (chk != syndromes[k]) {
                out_errs.clear();
                return false;
            }
        }
        return true;
    }

    std::vector<uint16_t> berlekamp_massey(const std::vector<uint16_t> &syndromes) const {
        const size_t n = syndromes.size();
        std::vector<uint16_t> C = {1};
        std::vector<uint16_t> B = {1};
        size_t L = 0;
        size_t m = 1;
        uint16_t b = 1;

        for (size_t k = 0; k < n; ++k) {
            uint16_t d = syndromes[k];
            for (size_t i = 1; i <= L; ++i) {
                d ^= mul(C[i], syndromes[k - i]);
            }
            if (d == 0) {
                ++m;
            } else {
                const std::vector<uint16_t> T = C;
                const uint16_t coef = mul(d, inv(b));
                if (C.size() < B.size() + m) {
                    C.resize(B.size() + m, 0);
                }
                for (size_t i = 0; i < B.size(); ++i) {
                    C[i + m] ^= mul(coef, B[i]);
                }
                if (2 * L <= k) {
                    L = k + 1 - L;
                    B = T;
                    b = d;
                    m = 1;
                } else {
                    ++m;
                }
            }
        }
        C.resize(L + 1);
        return C;
    }

    std::vector<int32_t> chien_search(const std::vector<uint16_t> &locator, int32_t n_strides) const {
        std::vector<int32_t> hits;
        if (locator.size() <= 1 || n_strides <= 0) return hits;
        const size_t L = locator.size() - 1;
        hits.reserve(L);

        for (int32_t idx = 0; idx < n_strides; ++idx) {
            const int32_t exp_val = n_strides - 1 - idx;
            const int32_t inv_exp = (65535 - (exp_val % 65535)) % 65535;
            uint16_t acc = locator[0];
            for (size_t deg = 1; deg <= L; ++deg) {
                const uint16_t c = locator[deg];
                if (c != 0) {
                    const int32_t p_idx = static_cast<int32_t>((static_cast<int64_t>(inv_exp) * static_cast<int64_t>(deg)) % 65535);
                    acc ^= exp_[log_[c] + p_idx];
                }
            }
            if (acc == 0) {
                hits.push_back(idx);
            }
        }
        return hits;
    }

private:
    Galois16() noexcept {
        exp_.assign(131072, 0);
        log_.assign(65536, 0);
        uint32_t x = 1;
        for (int32_t i = 0; i < 65535; ++i) {
            exp_[static_cast<size_t>(i)] = static_cast<uint16_t>(x);
            exp_[static_cast<size_t>(i + 65535)] = static_cast<uint16_t>(x);
            log_[x] = i;
            x <<= 1u;
            if (x & 0x10000u) {
                x ^= kPoly;
            }
        }
    }

    std::vector<uint16_t> exp_;
    std::vector<int32_t> log_;
};

/* =========================================================================
 * CTDB TOC / XML / Base64 / Parity URL Parsing & Validation
 * ========================================================================= */

struct CtdbEntry {
    std::string id;
    int32_t confidence = 0;
    uint32_t crc32 = 0;
    std::vector<uint32_t> track_crcs;
    int32_t stride = 5880; // stereo frames per stride
    int32_t npar = 8;
    std::vector<uint16_t> syndrome; // optional lane-0 syndrome from XML Base64
    std::string parity_url;
    std::string toc;
};

bool parse_crc_hex_u32(std::string_view raw, uint32_t &out_crc) noexcept {
    std::string_view s = trim_ws(raw);
    if (s.size() >= 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s.remove_prefix(2);
    }
    if (s.empty() || s.size() > 8) return false;
    uint32_t val = 0;
    for (unsigned char ch : s) {
        val <<= 4u;
        if (ch >= '0' && ch <= '9') val |= static_cast<uint32_t>(ch - '0');
        else if (ch >= 'a' && ch <= 'f') val |= static_cast<uint32_t>(ch - 'a' + 10);
        else if (ch >= 'A' && ch <= 'F') val |= static_cast<uint32_t>(ch - 'A' + 10);
        else return false;
    }
    out_crc = val;
    return true;
}

bool decode_base64_u16_le(std::string_view b64, std::vector<uint16_t> &out_words) {
    out_words.clear();
    std::vector<uint8_t> bytes;
    bytes.reserve((b64.size() * 3) / 4);

    uint32_t buf = 0;
    int bits = 0;
    for (unsigned char c : b64) {
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
        if (c == '=') break;
        int v = -1;
        if (c >= 'A' && c <= 'Z') v = c - 'A';
        else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
        else if (c >= '0' && c <= '9') v = c - '0' + 52;
        else if (c == '+' || c == '-') v = 62;
        else if (c == '/' || c == '_') v = 63;
        else return false;

        buf = (buf << 6u) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            bytes.push_back(static_cast<uint8_t>((buf >> bits) & 0xFFu));
        }
    }
    if (bytes.size() < 2 || (bytes.size() & 1u) != 0) {
        return false;
    }
    out_words.resize(bytes.size() / 2);
    for (size_t i = 0; i < out_words.size(); ++i) {
        out_words[i] = static_cast<uint16_t>(bytes[i * 2]) |
                       (static_cast<uint16_t>(bytes[i * 2 + 1]) << 8u);
    }
    return true;
}

bool validate_ctdb_toc_string(std::string_view raw_toc, std::string &out_clean) {
    out_clean.clear();
    const std::string_view s = trim_ws(raw_toc);
    if (s.empty() || s.size() > 2048) return false;

    size_t pos = 0;
    int parts = 0;
    while (pos < s.size()) {
        const size_t colon = s.find(':', pos);
        const std::string_view tok = (colon == std::string_view::npos) ? s.substr(pos) : s.substr(pos, colon - pos);
        if (tok.empty()) return false;
        size_t ti = 0;
        if (tok[0] == '-') {
            if (tok.size() == 1) return false;
            ti = 1;
        }
        for (; ti < tok.size(); ++ti) {
            if (tok[ti] < '0' || tok[ti] > '9') return false;
        }
        ++parts;
        if (colon == std::string_view::npos) break;
        pos = colon + 1;
        if (pos == s.size()) return false; // trailing ':'
    }
    if (parts < 2) return false;
    out_clean.assign(s.data(), s.size());
    return true;
}

std::string percent_encode_query_param(std::string_view s) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size() * 2);
    for (unsigned char c : s) {
        const bool unres = (c >= 'A' && c <= 'Z') ||
                           (c >= 'a' && c <= 'z') ||
                           (c >= '0' && c <= '9') ||
                           c == '-' || c == '_' || c == '.';
        if (unres) {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[(c >> 4u) & 0x0Fu]);
            out.push_back(kHex[c & 0x0Fu]);
        }
    }
    return out;
}

std::string validate_ctdb_parity_url(std::string_view raw_url) {
    const std::string_view s = trim_ws(raw_url);
    if (s.empty() || s == "0" || s == "1" || ascii_iequals(s, "true") || ascii_iequals(s, "false")) {
        return {};
    }
    for (unsigned char ch : s) {
        if (ch <= 0x20u || ch == 0x7Fu) return {};
    }

    auto has_dotdot_segment = [](std::string_view p) noexcept {
        return p.find("..") != std::string_view::npos;
    };

    const bool is_https = (s.size() > 8 && ascii_iequals(s.substr(0, 8), "https://"));
    const bool is_http  = (s.size() > 7 && ascii_iequals(s.substr(0, 7), "http://"));

    if (is_https || is_http) {
        const std::string_view rest = s.substr(is_https ? 8 : 7);
        const size_t slash = rest.find_first_of("/?#");
        if (slash == std::string_view::npos) return {};
        const std::string_view auth = rest.substr(0, slash);
        const std::string_view tail = rest.substr(slash);
        if (auth.empty() || auth.find('@') != std::string_view::npos) return {};
        if (tail.empty() || tail[0] != '/' || tail.size() < 2 || has_dotdot_segment(tail)) return {};

        // CUETools XML (<entry hasparity="http://p.cuetools.net/<id>">) points to the
        // AWS S3 static-website CNAME p.cuetools.net / p.cue.tools (port 80 only).
        // Upgrade strictly to verified HTTPS on s3.amazonaws.com pinned to /p.cuetools.net/<key>.
        if (ascii_iequals(auth, "p.cuetools.net") || ascii_iequals(auth, "p.cue.tools") ||
            (is_https && (ascii_iequals(auth, "p.cuetools.net:443") || ascii_iequals(auth, "p.cue.tools:443"))) ||
            (is_http  && (ascii_iequals(auth, "p.cuetools.net:80")  || ascii_iequals(auth, "p.cue.tools:80")))) {
            if (tail.find_first_of("?#") != std::string_view::npos) return {};
            return "https://s3.amazonaws.com/p.cuetools.net" + std::string(tail);
        }

        if (!is_https) {
            // Reject cleartext http:// for all other hosts
            return {};
        }

        if (ascii_iequals(auth, "s3.amazonaws.com") || ascii_iequals(auth, "s3.amazonaws.com:443")) {
            constexpr std::string_view kBucketPrefix = "/p.cuetools.net/";
            if (tail.size() <= kBucketPrefix.size() ||
                !ascii_iequals(tail.substr(0, kBucketPrefix.size()), kBucketPrefix) ||
                tail.find_first_of("?#") != std::string_view::npos) {
                return {};
            }
            return "https://s3.amazonaws.com" + std::string(tail);
        }

        if (ascii_iequals(auth, "db.cue.tools") || ascii_iequals(auth, "db.cue.tools:443") ||
            ascii_iequals(auth, "db.cuetools.net") || ascii_iequals(auth, "db.cuetools.net:443")) {
            // Canonicalize legacy db.cuetools.net (removed from CN=cue.tools SANs) to db.cue.tools
            return "https://db.cue.tools" + std::string(tail);
        }
        return {};
    }

    if (s.find("://") != std::string_view::npos || (s.size() >= 2 && s[0] == '/' && s[1] == '/')) {
        return {};
    }

    std::string rel_path;
    if (s.front() == '/') {
        rel_path.assign(s.data(), s.size());
    } else {
        if (s.find(':') < s.find('/')) return {};
        rel_path = "/" + std::string(s);
    }
    if (rel_path.size() < 2 || has_dotdot_segment(rel_path)) return {};
    return "https://db.cue.tools" + rel_path;
}

std::string xml_unescape_attr(std::string_view raw) {
    std::string out;
    out.reserve(raw.size());
    size_t i = 0;
    while (i < raw.size()) {
        if (raw[i] == '&') {
            const size_t semi = raw.find(';', i + 1);
            if (semi != std::string_view::npos && semi - i <= 12) {
                const std::string_view ent = raw.substr(i + 1, semi - i - 1);
                if (ent == "amp") { out.push_back('&'); i = semi + 1; continue; }
                if (ent == "lt") { out.push_back('<'); i = semi + 1; continue; }
                if (ent == "gt") { out.push_back('>'); i = semi + 1; continue; }
                if (ent == "quot") { out.push_back('"'); i = semi + 1; continue; }
                if (ent == "apos") { out.push_back('\''); i = semi + 1; continue; }
                if (!ent.empty() && ent[0] == '#') {
                    uint32_t cp = 0;
                    bool ok = false;
                    if (ent.size() > 2 && (ent[1] == 'x' || ent[1] == 'X')) {
                        ok = true;
                        for (size_t k = 2; k < ent.size(); ++k) {
                            const char h = ent[k];
                            cp <<= 4u;
                            if (h >= '0' && h <= '9') cp |= static_cast<uint32_t>(h - '0');
                            else if (h >= 'a' && h <= 'f') cp |= static_cast<uint32_t>(h - 'a' + 10);
                            else if (h >= 'A' && h <= 'F') cp |= static_cast<uint32_t>(h - 'A' + 10);
                            else { ok = false; break; }
                        }
                    } else if (ent.size() > 1) {
                        ok = true;
                        for (size_t k = 1; k < ent.size(); ++k) {
                            if (ent[k] < '0' || ent[k] > '9') { ok = false; break; }
                            cp = cp * 10u + static_cast<uint32_t>(ent[k] - '0');
                        }
                    }
                    if (ok && cp > 0 && cp < 0x80u) {
                        out.push_back(static_cast<char>(cp));
                        i = semi + 1;
                        continue;
                    }
                }
            }
        }
        out.push_back(raw[i++]);
    }
    return out;
}

int parse_ctdb_xml(
    std::string_view xml,
    std::vector<CtdbEntry> &out_entries,
    int32_t &out_total_confidence,
    std::string &err_msg
) {
    out_entries.clear();
    out_total_confidence = 0;
    err_msg.clear();

    if (xml.empty()) {
        err_msg = "Empty CTDB XML response.";
        return ZLAF_ERR_CORRUPT;
    }
    if (contains_case_insensitive(xml, "<!DOCTYPE") || contains_case_insensitive(xml, "<!ENTITY")) {
        err_msg = "Rejected CTDB XML response containing DTD/entity declarations.";
        return ZLAF_ERR_CORRUPT;
    }

    bool saw_element = false;
    size_t pos = 0;
    while (pos < xml.size()) {
        const size_t lt = xml.find('<', pos);
        if (lt == std::string_view::npos) break;
        if (lt + 1 >= xml.size()) {
            err_msg = "Malformed truncated CTDB XML tag.";
            return ZLAF_ERR_CORRUPT;
        }

        if (xml.substr(lt, 4) == "<!--") {
            const size_t end_c = xml.find("-->", lt + 4);
            if (end_c == std::string_view::npos) {
                err_msg = "Unclosed XML comment in CTDB response.";
                return ZLAF_ERR_CORRUPT;
            }
            pos = end_c + 3;
            continue;
        }
        if (xml.substr(lt, 2) == "<?") {
            const size_t end_pi = xml.find("?>", lt + 2);
            if (end_pi == std::string_view::npos) {
                err_msg = "Unclosed XML processing instruction in CTDB response.";
                return ZLAF_ERR_CORRUPT;
            }
            pos = end_pi + 2;
            continue;
        }
        if (xml.substr(lt, 9) == "<![CDATA[") {
            const size_t end_cd = xml.find("]]>", lt + 9);
            if (end_cd == std::string_view::npos) {
                err_msg = "Unclosed XML CDATA section in CTDB response.";
                return ZLAF_ERR_CORRUPT;
            }
            pos = end_cd + 3;
            continue;
        }
        if (xml[lt + 1] == '!') {
            err_msg = "Rejected unexpected XML declaration in CTDB response.";
            return ZLAF_ERR_CORRUPT;
        }

        // Find matching '>' respecting quoted attributes
        size_t gt = lt + 1;
        char quote = 0;
        while (gt < xml.size()) {
            const char c = xml[gt];
            if (quote != 0) {
                if (c == quote) quote = 0;
            } else {
                if (c == '"' || c == '\'') quote = c;
                else if (c == '>') break;
            }
            ++gt;
        }
        if (gt >= xml.size()) {
            err_msg = "Unclosed XML tag in CTDB response.";
            return ZLAF_ERR_CORRUPT;
        }

        std::string_view tag_inner = trim_ws(xml.substr(lt + 1, gt - lt - 1));
        pos = gt + 1;
        if (tag_inner.empty() || tag_inner.front() == '/') {
            continue;
        }
        if (tag_inner.back() == '/') {
            tag_inner.remove_suffix(1);
            tag_inner = trim_ws(tag_inner);
        }
        if (tag_inner.empty()) continue;

        saw_element = true;
        size_t name_end = 0;
        while (name_end < tag_inner.size() &&
               tag_inner[name_end] != ' ' && tag_inner[name_end] != '\t' &&
               tag_inner[name_end] != '\r' && tag_inner[name_end] != '\n') {
            ++name_end;
        }
        std::string_view tag_name = tag_inner.substr(0, name_end);
        const size_t ns_colon = tag_name.rfind(':');
        if (ns_colon != std::string_view::npos) {
            tag_name = tag_name.substr(ns_colon + 1);
        }
        if (!ascii_iequals(tag_name, "entry")) {
            continue;
        }

        // Parse attributes of <entry ...>
        std::unordered_map<std::string, std::string> attrs;
        size_t ap = name_end;
        while (ap < tag_inner.size()) {
            while (ap < tag_inner.size() &&
                   (tag_inner[ap] == ' ' || tag_inner[ap] == '\t' || tag_inner[ap] == '\r' || tag_inner[ap] == '\n')) {
                ++ap;
            }
            if (ap >= tag_inner.size()) break;
            const size_t k_start = ap;
            while (ap < tag_inner.size() &&
                   tag_inner[ap] != '=' && tag_inner[ap] != ' ' && tag_inner[ap] != '\t' &&
                   tag_inner[ap] != '\r' && tag_inner[ap] != '\n') {
                ++ap;
            }
            std::string_view k_sv = tag_inner.substr(k_start, ap - k_start);
            const size_t k_ns = k_sv.rfind(':');
            if (k_ns != std::string_view::npos) k_sv = k_sv.substr(k_ns + 1);
            while (ap < tag_inner.size() && (tag_inner[ap] == ' ' || tag_inner[ap] == '\t')) ++ap;
            if (ap >= tag_inner.size() || tag_inner[ap] != '=') break;
            ++ap;
            while (ap < tag_inner.size() && (tag_inner[ap] == ' ' || tag_inner[ap] == '\t')) ++ap;
            if (ap >= tag_inner.size() || (tag_inner[ap] != '"' && tag_inner[ap] != '\'')) break;
            const char q = tag_inner[ap++];
            const size_t v_start = ap;
            while (ap < tag_inner.size() && tag_inner[ap] != q) ++ap;
            if (ap >= tag_inner.size()) break;
            std::string key_low(k_sv);
            for (char &ch : key_low) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            attrs[std::move(key_low)] = xml_unescape_attr(tag_inner.substr(v_start, ap - v_start));
            ++ap;
        }

        uint32_t dcrc = 0;
        auto it_crc = attrs.find("crc32");
        if (it_crc == attrs.end() || !parse_crc_hex_u32(it_crc->second, dcrc)) {
            continue;
        }

        int32_t conf = 0;
        auto it_conf = attrs.find("confidence");
        if (it_conf != attrs.end()) {
            conf = std::max<int32_t>(0, static_cast<int32_t>(std::atoi(it_conf->second.c_str())));
        }
        out_total_confidence += conf;

        std::vector<uint32_t> tcrcs;
        bool tcrcs_valid = true;
        auto it_tc = attrs.find("trackcrcs");
        if (it_tc != attrs.end()) {
            std::string_view sv = trim_ws(it_tc->second);
            size_t tp = 0;
            while (tp < sv.size()) {
                while (tp < sv.size() && (sv[tp] == ' ' || sv[tp] == '\t')) ++tp;
                if (tp >= sv.size()) break;
                const size_t ts = tp;
                while (tp < sv.size() && sv[tp] != ' ' && sv[tp] != '\t') ++tp;
                uint32_t tc = 0;
                if (!parse_crc_hex_u32(sv.substr(ts, tp - ts), tc)) {
                    tcrcs_valid = false;
                    break;
                }
                tcrcs.push_back(tc);
            }
        }
        if (!tcrcs_valid) continue;

        std::vector<uint16_t> syn_words;
        auto it_syn = attrs.find("syndrome");
        if (it_syn != attrs.end() && !trim_ws(it_syn->second).empty()) {
            decode_base64_u16_le(it_syn->second, syn_words);
        }

        std::string parity_url;
        auto it_par = attrs.find("parity");
        if (it_par != attrs.end()) {
            parity_url = validate_ctdb_parity_url(it_par->second);
        }
        if (parity_url.empty()) {
            auto it_hp = attrs.find("hasparity");
            if (it_hp != attrs.end()) {
                parity_url = validate_ctdb_parity_url(it_hp->second);
            }
        }

        int32_t npar = !syn_words.empty() ? static_cast<int32_t>(syn_words.size()) : 8;
        auto it_npar = attrs.find("npar");
        if (it_npar != attrs.end() && !trim_ws(it_npar->second).empty()) {
            npar = static_cast<int32_t>(std::atoi(it_npar->second.c_str()));
        }

        int32_t stride = 5880;
        auto it_stride = attrs.find("stride");
        if (it_stride != attrs.end() && !trim_ws(it_stride->second).empty()) {
            stride = static_cast<int32_t>(std::atoi(it_stride->second.c_str()));
        }

        if (npar < 1 || npar > 64 || stride < 64 || stride > 65536) {
            continue;
        }

        CtdbEntry ent;
        if (auto it = attrs.find("id"); it != attrs.end()) ent.id = it->second;
        ent.confidence = conf;
        ent.crc32 = dcrc;
        ent.track_crcs = std::move(tcrcs);
        ent.stride = stride;
        ent.npar = npar;
        ent.syndrome = std::move(syn_words);
        ent.parity_url = std::move(parity_url);
        if (auto it = attrs.find("toc"); it != attrs.end()) ent.toc = it->second;
        out_entries.push_back(std::move(ent));
    }

    if (!saw_element) {
        err_msg = "Invalid CTDB XML response (no XML elements found).";
        return ZLAF_ERR_CORRUPT;
    }

    std::stable_sort(out_entries.begin(), out_entries.end(), [](const CtdbEntry &a, const CtdbEntry &b) {
        return a.confidence > b.confidence;
    });
    return ZLAF_OK;
}

/* =========================================================================
 * Disc PCM Loading, Shifted Window CRC-32 & Offset Discovery
 * ========================================================================= */

using ByteSpan = std::pair<int64_t, int64_t>;

int load_disc_pcm(
    const char *const *wav_paths,
    size_t track_count,
    volatile int *cancel_flag,
    std::vector<uint8_t> &out_disc,
    std::vector<ByteSpan> &out_spans,
    std::string &err_msg
) {
    out_disc.clear();
    out_spans.clear();
    out_spans.reserve(track_count);

    std::vector<zlaf::WavPcmData> tracks(track_count);
    size_t total_bytes = 0;
    for (size_t i = 0; i < track_count; ++i) {
        if (is_cancelled(cancel_flag)) {
            err_msg = "CTDB operation cancelled.";
            return ZLAF_ERR_CANCELLED;
        }
        if (wav_paths[i] == nullptr || wav_paths[i][0] == '\0') {
            err_msg = "Invalid NULL/empty staged WAV path.";
            return ZLAF_ERR_INVALID_ARG;
        }
        const int rc = zlaf::read_riff_wav_pcm(zlaf::path_from_utf8(wav_paths[i]), tracks[i]);
        if (rc != ZLAF_OK) {
            err_msg = std::string("Failed reading staged WAV '") + wav_paths[i] + "': " + zlaf_status_message(rc);
            return rc;
        }
        if (tracks[i].channels != 2 || tracks[i].sample_width != 2 || tracks[i].sample_rate != 44100) {
            err_msg = "CTDB requires Red Book 44.1 kHz 16-bit stereo PCM WAV files.";
            return ZLAF_ERR_UNSUPPORTED;
        }
        if ((tracks[i].pcm.size() % 4u) != 0) {
            err_msg = "Corrupt unaligned stereo frames in staged WAV.";
            return ZLAF_ERR_CORRUPT;
        }
        if (tracks[i].pcm.size() > (std::numeric_limits<size_t>::max() - total_bytes)) {
            err_msg = "Combined disc PCM size overflow.";
            return ZLAF_ERR_OOM;
        }
        total_bytes += tracks[i].pcm.size();
    }

    try {
        out_disc.resize(total_bytes);
    } catch (const std::bad_alloc &) {
        err_msg = "Out of memory allocating contiguous disc PCM buffer.";
        return ZLAF_ERR_OOM;
    }

    size_t pos = 0;
    for (size_t i = 0; i < track_count; ++i) {
        const size_t nb = tracks[i].pcm.size();
        if (nb > 0) {
            std::memcpy(out_disc.data() + pos, tracks[i].pcm.data(), nb);
        }
        out_spans.emplace_back(static_cast<int64_t>(pos), static_cast<int64_t>(pos + nb));
        pos += nb;
        std::vector<uint8_t>().swap(tracks[i].pcm);
    }
    return ZLAF_OK;
}

std::pair<int64_t, int64_t> ctdb_trim_bounds(int64_t total_samples, int32_t stride_samples) noexcept {
    const int64_t s = std::max<int64_t>(1, stride_samples > 0 ? stride_samples : 2940);
    const int64_t safe_tot = std::max<int64_t>(0, total_samples);
    return {s, s + (safe_tot % s)};
}

uint32_t crc32_shifted_window(const std::vector<uint8_t> &disc, int64_t start_b, int64_t end_b) noexcept {
    const int64_t length = end_b - start_b;
    if (length <= 0) return 0u;
    const int64_t total_bytes = static_cast<int64_t>(disc.size());

    uint32_t crc = 0u;
    const int64_t pad_l = std::max<int64_t>(0, std::min<int64_t>(length, -start_b));
    if (pad_l > 0) {
        crc = crc32_update_zeros(crc, static_cast<size_t>(pad_l));
    }

    const int64_t mid_s = std::max<int64_t>(0, start_b);
    const int64_t mid_e = std::min<int64_t>(total_bytes, end_b);
    if (mid_e > mid_s) {
        crc = crc32_update(crc, disc.data() + static_cast<size_t>(mid_s), static_cast<size_t>(mid_e - mid_s));
    }

    const int64_t mid_len = std::max<int64_t>(0, mid_e - mid_s);
    const int64_t pad_r = std::max<int64_t>(0, length - pad_l - mid_len);
    if (pad_r > 0) {
        crc = crc32_update_zeros(crc, static_cast<size_t>(pad_r));
    }
    return crc;
}

void compute_shifted_disc_crcs(
    const std::vector<uint8_t> &disc,
    const std::vector<ByteSpan> &track_spans,
    int32_t offset_samples,
    int32_t trim_samples,
    int64_t explicit_suffix_samples,
    uint32_t &out_disc_crc,
    std::vector<uint32_t> &out_track_crcs
) {
    const int64_t total_bytes = static_cast<int64_t>(disc.size());
    const int64_t total_samples = total_bytes / 4;
    const auto [pre_s, default_suf_s] = ctdb_trim_bounds(total_samples, trim_samples);
    const int64_t suf_s = (explicit_suffix_samples > 0) ? explicit_suffix_samples : default_suf_s;
    const int64_t lead_b = pre_s * 4;
    const int64_t tail_b = suf_s * 4;
    const int64_t off_b = static_cast<int64_t>(offset_samples) * 4;

    out_disc_crc = crc32_shifted_window(disc, lead_b + off_b, total_bytes - tail_b + off_b);
    const size_t n_t = track_spans.size();
    out_track_crcs.resize(n_t);
    for (size_t idx = 0; idx < n_t; ++idx) {
        const auto [s_b, e_b] = track_spans[idx];
        const int64_t t_start = (idx == 0) ? (s_b + lead_b) : s_b;
        const int64_t t_end = (idx == n_t - 1) ? (e_b - tail_b) : e_b;
        out_track_crcs[idx] = crc32_shifted_window(disc, t_start + off_b, t_end + off_b);
    }
}

bool find_offset_via_lane0_syndrome(
    const std::vector<uint8_t> &disc,
    const std::vector<uint16_t> &syn0,
    int32_t stride_s,
    int32_t npar,
    int32_t max_scan_offset,
    volatile int *cancel_flag,
    int32_t &out_best_off,
    bool &out_cancelled
) {
    out_cancelled = false;
    if (npar < 2 || syn0.size() < static_cast<size_t>(npar)) {
        return false;
    }
    const int64_t total_bytes = static_cast<int64_t>(disc.size());
    const int64_t total_samples = total_bytes / 4;
    const auto [pre_s, suf_s] = ctdb_trim_bounds(total_samples, stride_s);
    const int64_t avail_samples = total_samples - pre_s - suf_s;
    if (avail_samples < stride_s) return false;
    const int64_t n_strides_64 = avail_samples / stride_s;
    if (n_strides_64 < 1 || n_strides_64 >= 65535) return false;
    const int32_t n_strides = static_cast<int32_t>(n_strides_64);
    const int64_t stride_b = static_cast<int64_t>(stride_s) * 4;

    const Galois16 &gf = Galois16::get();
    const uint16_t *exp_tbl = gf.exp_table();
    const int32_t *log_tbl = gf.log_table();

    bool have_best = false;
    int32_t best_off = 0;
    size_t best_errs = static_cast<size_t>(npar / 2) + 1u;
    const int32_t scan_lim = std::min<int32_t>(max_scan_offset, stride_s - 1);

    std::vector<uint16_t> lane0(static_cast<size_t>(n_strides));
    std::vector<uint16_t> s_vec(static_cast<size_t>(npar));

    for (int32_t off = -scan_lim; off <= scan_lim; ++off) {
        if ((off & 63) == 0 && is_cancelled(cancel_flag)) {
            out_cancelled = true;
            return false;
        }
        const int64_t start_b = (pre_s + static_cast<int64_t>(off)) * 4;
        for (int32_t s = 0; s < n_strides; ++s) {
            const int64_t bp = start_b + static_cast<int64_t>(s) * stride_b;
            if (bp >= 0 && bp + 2 <= total_bytes) {
                lane0[static_cast<size_t>(s)] =
                    static_cast<uint16_t>(disc[static_cast<size_t>(bp)]) |
                    (static_cast<uint16_t>(disc[static_cast<size_t>(bp + 1)]) << 8u);
            } else {
                lane0[static_cast<size_t>(s)] = 0;
            }
        }

        bool any_err = false;
        for (int32_t k = 0; k < npar; ++k) {
            uint16_t acc = 0;
            if (k == 0) {
                for (int32_t s = 0; s < n_strides; ++s) {
                    acc ^= lane0[static_cast<size_t>(s)];
                }
            } else {
                for (int32_t s = 0; s < n_strides; ++s) {
                    if (acc != 0) {
                        acc = exp_tbl[log_tbl[acc] + k];
                    }
                    acc ^= lane0[static_cast<size_t>(s)];
                }
            }
            const uint16_t d_k = acc ^ syn0[static_cast<size_t>(k)];
            if (d_k != 0) any_err = true;
            s_vec[static_cast<size_t>(k)] = d_k;
        }

        if (!any_err) {
            out_best_off = off;
            return true;
        }

        const std::vector<uint16_t> loc = gf.berlekamp_massey(s_vec);
        const size_t err_cnt = loc.size() - 1;
        if (err_cnt >= 1 && err_cnt < best_errs) {
            const std::vector<int32_t> hits = gf.chien_search(loc, n_strides);
            if (hits.size() == err_cnt) {
                have_best = true;
                best_off = off;
                best_errs = err_cnt;
                if (err_cnt == 1) {
                    break;
                }
            }
        }
    }

    if (have_best) {
        out_best_off = best_off;
        return true;
    }
    return false;
}

struct VerifyOutcome {
    bool verified = false;
    size_t entry_index = 0;
    bool has_entry = false;
    int32_t offset = 0;
    int32_t confidence = 0;
    int32_t total_confidence = 0;
    uint32_t disc_crc = 0;
    bool has_disc_crc = false;
    std::vector<int32_t> mismatched_tracks;
    std::string status;
};

int verify_disc_against_entries(
    const std::vector<uint8_t> &disc,
    const std::vector<ByteSpan> &track_spans,
    const std::vector<CtdbEntry> &entries,
    int32_t total_conf,
    const uint8_t *inline_parity_bytes,
    size_t inline_parity_len,
    int32_t max_scan_offset,
    volatile int *cancel_flag,
    VerifyOutcome &out
) {
    out = VerifyOutcome{};
    out.total_confidence = total_conf;
    if (entries.empty()) {
        out.status = "Not Found in CTDB";
        return ZLAF_OK;
    }

    const size_t n_t = track_spans.size();
    const int64_t total_bytes = static_cast<int64_t>(disc.size());
    const int64_t total_samples = total_bytes / 4;

    std::vector<int32_t> strides_to_check;
    for (const auto &ent : entries) {
        if (ent.stride > 0 &&
            std::find(strides_to_check.begin(), strides_to_check.end(), ent.stride) == strides_to_check.end()) {
            strides_to_check.push_back(ent.stride);
        }
    }
    for (int32_t fb : {2940, 5880}) {
        if (std::find(strides_to_check.begin(), strides_to_check.end(), fb) == strides_to_check.end()) {
            strides_to_check.push_back(fb);
        }
    }

    std::unordered_map<uint32_t, std::vector<size_t>> disc_crc_to_entries;
    for (size_t i = 0; i < entries.size(); ++i) {
        disc_crc_to_entries[entries[i].crc32].push_back(i);
    }

    auto try_strict_match = [&](uint32_t dcrc, const std::vector<uint32_t> &tcrcs, int32_t off, int32_t stride_s) -> bool {
        auto it = disc_crc_to_entries.find(dcrc);
        if (it == disc_crc_to_entries.end()) return false;
        for (size_t eidx : it->second) {
            const auto &ent = entries[eidx];
            if (ent.track_crcs.size() != n_t) continue;
            if (ent.stride != stride_s) continue;
            if (ent.track_crcs == tcrcs) {
                out.verified = true;
                out.has_entry = true;
                out.entry_index = eidx;
                out.offset = off;
                out.confidence = ent.confidence;
                out.disc_crc = dcrc;
                out.has_disc_crc = true;
                char sbuf[160];
                std::snprintf(sbuf, sizeof(sbuf), "CTDB Verified (%d/%d, offset %+d)", ent.confidence, total_conf, off);
                out.status = sbuf;
                return true;
            }
        }
        return false;
    };

    static constexpr int32_t kCommonOffsets[] = {
        0, 6, 48, 102, 667, 12, 30, 98, 116, 120, 618, 690, 704, 738, 668, 676,
        -12, -24, -472, 4, 24, 96, 103, 594, 664, 685, 733, 1268
    };

    uint32_t dcrc = 0;
    std::vector<uint32_t> tcrcs;
    for (int32_t stride_s : strides_to_check) {
        for (int32_t off : kCommonOffsets) {
            if (is_cancelled(cancel_flag)) return ZLAF_ERR_CANCELLED;
            compute_shifted_disc_crcs(disc, track_spans, off, stride_s, 0, dcrc, tcrcs);
            if (try_strict_match(dcrc, tcrcs, off, stride_s)) {
                return ZLAF_OK;
            }
        }
    }

    const int64_t max_b = static_cast<int64_t>(std::max<int32_t>(0, max_scan_offset)) * 4;
    for (int32_t stride_s : strides_to_check) {
        const auto [pre_s, suf_s] = ctdb_trim_bounds(total_samples, stride_s);
        const int64_t lead_b = pre_s * 4;
        const int64_t tail_b = suf_s * 4;
        const int64_t core_start = lead_b + max_b;
        const int64_t core_end = total_bytes - tail_b - max_b;
        if (core_end > core_start && core_start >= 0 && core_end <= total_bytes) {
            const size_t core_len = static_cast<size_t>(core_end - core_start);
            const uint32_t core_crc = crc32_update(0u, disc.data() + static_cast<size_t>(core_start), core_len);
            const Gf2Mat32 core_mat = crc32_zero_matrix(core_len);

            for (int32_t off = -max_scan_offset; off <= max_scan_offset; ++off) {
                if ((off & 63) == 0 && is_cancelled(cancel_flag)) return ZLAF_ERR_CANCELLED;
                const int64_t ob = static_cast<int64_t>(off) * 4;
                const uint32_t pre_crc = crc32_shifted_window(disc, lead_b + ob, core_start);
                const int64_t suf_end = total_bytes - tail_b + ob;
                const uint32_t c1 = crc32_combine_pre(pre_crc, core_crc, core_len, core_mat);
                uint32_t cand_dcrc = c1;
                if (suf_end > core_end) {
                    const int64_t mid_e = std::min<int64_t>(total_bytes, suf_end);
                    if (mid_e > core_end) {
                        cand_dcrc = crc32_update(cand_dcrc, disc.data() + static_cast<size_t>(core_end), static_cast<size_t>(mid_e - core_end));
                    }
                    if (suf_end > total_bytes) {
                        cand_dcrc = crc32_update_zeros(cand_dcrc, static_cast<size_t>(suf_end - total_bytes));
                    }
                }
                if (disc_crc_to_entries.find(cand_dcrc) != disc_crc_to_entries.end()) {
                    compute_shifted_disc_crcs(disc, track_spans, off, stride_s, 0, dcrc, tcrcs);
                    if (try_strict_match(dcrc, tcrcs, off, stride_s)) {
                        return ZLAF_OK;
                    }
                }
            }
        }
    }

    // Discover candidate offsets from individual undamaged tracks when some tracks have read errors
    std::set<int32_t> candidate_offsets(std::begin(kCommonOffsets), std::end(kCommonOffsets));
    if (n_t >= 2) {
        std::vector<size_t> scan_tracks;
        if (n_t >= 3) {
            for (size_t i = 1; i + 1 < n_t; ++i) scan_tracks.push_back(i);
            std::sort(scan_tracks.begin(), scan_tracks.end(), [&](size_t a, size_t b) {
                return (track_spans[a].second - track_spans[a].first) < (track_spans[b].second - track_spans[b].first);
            });
            if (scan_tracks.size() > 2) scan_tracks.resize(2);
        } else {
            scan_tracks = {0, 1};
        }

        for (int32_t stride_s : strides_to_check) {
            const auto [pre_s, suf_s] = ctdb_trim_bounds(total_samples, stride_s);
            const int64_t lead_b = pre_s * 4;
            const int64_t tail_b = suf_s * 4;
            for (size_t ti : scan_tracks) {
                std::unordered_set<uint32_t> target_set;
                for (const auto &ent : entries) {
                    if (ent.track_crcs.size() == n_t && ent.stride == stride_s) {
                        target_set.insert(ent.track_crcs[ti]);
                    }
                }
                if (target_set.empty()) continue;

                const auto [s_b, e_b] = track_spans[ti];
                const int64_t win_s = (ti == 0) ? (s_b + lead_b) : s_b;
                const int64_t win_e = (ti == n_t - 1) ? (e_b - tail_b) : e_b;
                const int64_t c_s = win_s + max_b;
                const int64_t c_e = win_e - max_b;

                if (c_e > c_s && win_s - max_b >= 0 && win_e + max_b <= total_bytes) {
                    const size_t c_len = static_cast<size_t>(c_e - c_s);
                    const uint32_t c_crc = crc32_update(0u, disc.data() + static_cast<size_t>(c_s), c_len);
                    const Gf2Mat32 c_mat = crc32_zero_matrix(c_len);
                    for (int32_t off = -max_scan_offset; off <= max_scan_offset; ++off) {
                        if ((off & 63) == 0 && is_cancelled(cancel_flag)) return ZLAF_ERR_CANCELLED;
                        const int64_t ob = static_cast<int64_t>(off) * 4;
                        const uint32_t pre = crc32_update(0u, disc.data() + static_cast<size_t>(win_s + ob), static_cast<size_t>(c_s - (win_s + ob)));
                        const uint32_t comb = crc32_combine_pre(pre, c_crc, c_len, c_mat);
                        const uint32_t tc = crc32_update(comb, disc.data() + static_cast<size_t>(c_e), static_cast<size_t>((win_e + ob) - c_e));
                        if (target_set.find(tc) != target_set.end()) {
                            candidate_offsets.insert(off);
                        }
                    }
                } else {
                    for (int32_t off = -max_scan_offset; off <= max_scan_offset; ++off) {
                        if ((off & 63) == 0 && is_cancelled(cancel_flag)) return ZLAF_ERR_CANCELLED;
                        const int64_t ob = static_cast<int64_t>(off) * 4;
                        const uint32_t tc = crc32_shifted_window(disc, win_s + ob, win_e + ob);
                        if (target_set.find(tc) != target_set.end()) {
                            candidate_offsets.insert(off);
                        }
                    }
                }
            }
        }
    }

    struct PartialScore {
        int32_t matched_tracks = -1;
        int32_t disc_matched = -1;
        int32_t confidence = -1;
        int32_t neg_abs_off = -999999;

        bool operator>(const PartialScore &o) const noexcept {
            if (matched_tracks != o.matched_tracks) return matched_tracks > o.matched_tracks;
            if (disc_matched != o.disc_matched) return disc_matched > o.disc_matched;
            if (confidence != o.confidence) return confidence > o.confidence;
            return neg_abs_off > o.neg_abs_off;
        }
    };

    PartialScore best_score;
    bool have_partial = false;
    size_t best_eidx = 0;
    int32_t best_off = 0;
    uint32_t best_dcrc = 0;
    std::vector<int32_t> best_bad_tracks;

    for (size_t eidx = 0; eidx < entries.size(); ++eidx) {
        const auto &ent = entries[eidx];
        if (ent.track_crcs.size() != n_t) continue;
        for (int32_t off : candidate_offsets) {
            if (is_cancelled(cancel_flag)) return ZLAF_ERR_CANCELLED;
            compute_shifted_disc_crcs(disc, track_spans, off, ent.stride, 0, dcrc, tcrcs);
            if (dcrc == ent.crc32 && tcrcs == ent.track_crcs) {
                out.verified = true;
                out.has_entry = true;
                out.entry_index = eidx;
                out.offset = off;
                out.confidence = ent.confidence;
                out.disc_crc = dcrc;
                out.has_disc_crc = true;
                char sbuf[160];
                std::snprintf(sbuf, sizeof(sbuf), "CTDB Verified (%d/%d, offset %+d)", ent.confidence, total_conf, off);
                out.status = sbuf;
                return ZLAF_OK;
            }
            int32_t m_cnt = 0;
            std::vector<int32_t> bad;
            for (size_t ti = 0; ti < n_t; ++ti) {
                if (tcrcs[ti] == ent.track_crcs[ti]) ++m_cnt;
                else bad.push_back(static_cast<int32_t>(ti + 1));
            }
            if (bad.empty()) {
                for (size_t ti = 0; ti < n_t; ++ti) bad.push_back(static_cast<int32_t>(ti + 1));
            }
            const PartialScore sc{m_cnt, (dcrc == ent.crc32) ? 1 : 0, ent.confidence, -std::abs(off)};
            if (!have_partial || sc > best_score) {
                have_partial = true;
                best_score = sc;
                best_eidx = eidx;
                best_off = off;
                best_dcrc = dcrc;
                best_bad_tracks = std::move(bad);
            }
        }
    }

    auto format_bad_tracks = [](const std::vector<int32_t> &bad) {
        std::string s;
        for (size_t i = 0; i < bad.size(); ++i) {
            if (i > 0) s.push_back(',');
            s += std::to_string(bad[i]);
        }
        return s;
    };

    if (have_partial && (best_score.matched_tracks > 0 || best_score.disc_matched > 0)) {
        const auto &ent = entries[best_eidx];
        out.verified = false;
        out.has_entry = true;
        out.entry_index = best_eidx;
        out.offset = best_off;
        out.confidence = ent.confidence;
        out.disc_crc = best_dcrc;
        out.has_disc_crc = true;
        out.mismatched_tracks = std::move(best_bad_tracks);
        char sbuf[256];
        std::snprintf(
            sbuf, sizeof(sbuf),
            "CTDB Mismatch on track(s) %s (offset %+d, conf %d/%d)",
            format_bad_tracks(out.mismatched_tracks).c_str(), best_off, ent.confidence, total_conf
        );
        out.status = sbuf;
        return ZLAF_OK;
    }

    // Fallback: CUETools CDRepairEncode.FindOffset using lane-0 GF(2^16) syndrome when all tracks have errors
    for (size_t eidx = 0; eidx < entries.size(); ++eidx) {
        const auto &ent = entries[eidx];
        std::vector<uint16_t> syn0 = ent.syndrome;
        if (syn0.size() < static_cast<size_t>(ent.npar) && inline_parity_bytes != nullptr) {
            const size_t lanes_per_stride = static_cast<size_t>(ent.stride) * 2u;
            const size_t expected_par = static_cast<size_t>(ent.npar) * lanes_per_stride * 2u;
            if (inline_parity_len == expected_par) {
                syn0.resize(static_cast<size_t>(ent.npar));
                for (int32_t k = 0; k < ent.npar; ++k) {
                    const size_t off0 = static_cast<size_t>(k) * lanes_per_stride * 2u;
                    syn0[static_cast<size_t>(k)] =
                        static_cast<uint16_t>(inline_parity_bytes[off0]) |
                        (static_cast<uint16_t>(inline_parity_bytes[off0 + 1]) << 8u);
                }
            }
        }
        if (syn0.size() < static_cast<size_t>(ent.npar)) continue;

        int32_t syn_off = 0;
        bool cancelled = false;
        if (find_offset_via_lane0_syndrome(disc, syn0, ent.stride, ent.npar, max_scan_offset, cancel_flag, syn_off, cancelled)) {
            compute_shifted_disc_crcs(disc, track_spans, syn_off, ent.stride, 0, dcrc, tcrcs);
            std::vector<int32_t> bad;
            if (ent.track_crcs.size() == n_t) {
                for (size_t ti = 0; ti < n_t; ++ti) {
                    if (tcrcs[ti] != ent.track_crcs[ti]) bad.push_back(static_cast<int32_t>(ti + 1));
                }
            }
            if (bad.empty()) {
                for (size_t ti = 0; ti < n_t; ++ti) bad.push_back(static_cast<int32_t>(ti + 1));
            }
            out.verified = false;
            out.has_entry = true;
            out.entry_index = eidx;
            out.offset = syn_off;
            out.confidence = ent.confidence;
            out.disc_crc = dcrc;
            out.has_disc_crc = true;
            out.mismatched_tracks = std::move(bad);
            char sbuf[256];
            std::snprintf(
                sbuf, sizeof(sbuf),
                "CTDB Mismatch on track(s) %s (offset %+d, conf %d/%d)",
                format_bad_tracks(out.mismatched_tracks).c_str(), syn_off, ent.confidence, total_conf
            );
            out.status = sbuf;
            return ZLAF_OK;
        }
        if (cancelled) return ZLAF_ERR_CANCELLED;
    }

    const auto &top_ent = entries[0];
    out.verified = false;
    out.has_entry = true;
    out.entry_index = 0;
    out.offset = 0;
    out.confidence = top_ent.confidence;
    for (size_t ti = 0; ti < n_t; ++ti) out.mismatched_tracks.push_back(static_cast<int32_t>(ti + 1));
    char sbuf[256];
    std::snprintf(
        sbuf, sizeof(sbuf),
        "CTDB Mismatch (0/%zu tracks matched; top entry conf %d/%d)",
        n_t, top_ent.confidence, total_conf
    );
    out.status = sbuf;
    return ZLAF_OK;
}

/* =========================================================================
 * GF(2^16) Reed-Solomon C2-Erasure + Berlekamp-Massey Repair & Proof Gate
 * ========================================================================= */

int attempt_ctdb_rs_repair(
    std::vector<uint8_t> &disc_buf,
    const std::vector<ByteSpan> &track_spans,
    const CtdbEntry &ent,
    int32_t offset_s,
    const uint8_t *parity_raw,
    size_t parity_len,
    const char *const *dest_wav_paths,
    size_t track_count,
    const int32_t *track_start_lbas,
    const int32_t *bad_lbas,
    size_t bad_lba_count,
    int32_t read_offset_samples,
    zlaf_progress_cb progress_cb,
    void *progress_user,
    volatile int *cancel_flag,
    int32_t &out_fixed_words,
    uint32_t &out_verified_dcrc,
    std::string &out_message
) {
    out_fixed_words = 0;
    out_verified_dcrc = 0;
    out_message.clear();

    if (is_cancelled(cancel_flag)) return ZLAF_ERR_CANCELLED;

    const int32_t npar = ent.npar;
    const int32_t stride_stereo = ent.stride;
    const size_t lanes_per_stride = static_cast<size_t>(stride_stereo) * 2u;
    const size_t expected_bytes = static_cast<size_t>(npar) * lanes_per_stride * 2u;
    if (!parity_raw || parity_len != expected_bytes) {
        out_message = "Unexpected CTDB parity size (" + std::to_string(parity_len) +
                      " bytes vs expected " + std::to_string(expected_bytes) + ").";
        return ZLAF_ERR_VERIFY_FAILED;
    }

    auto ref_par_at = [&](int32_t k, size_t lane) noexcept -> uint16_t {
        const size_t off = (static_cast<size_t>(k) * lanes_per_stride + lane) * 2u;
        return static_cast<uint16_t>(parity_raw[off]) |
               (static_cast<uint16_t>(parity_raw[off + 1]) << 8u);
    };

    if (ent.syndrome.size() >= static_cast<size_t>(npar)) {
        for (int32_t k = 0; k < npar; ++k) {
            if (ref_par_at(k, 0) != ent.syndrome[static_cast<size_t>(k)]) {
                out_message = "Downloaded CTDB parity conflicts with XML entry lane-0 syndrome.";
                return ZLAF_ERR_VERIFY_FAILED;
            }
        }
    }

    const int64_t total_bytes = static_cast<int64_t>(disc_buf.size());
    const int64_t total_samples = total_bytes / 4;
    const int64_t off_b = static_cast<int64_t>(offset_s) * 4;
    const int32_t base_lba = (track_start_lbas != nullptr && track_count > 0) ? track_start_lbas[0] : 0;

    const auto [pre_s, suf_s] = ctdb_trim_bounds(total_samples, stride_stereo);
    const int64_t lead_b = pre_s * 4;
    const int64_t tail_b = suf_s * 4;
    const int64_t stride_bytes = static_cast<int64_t>(lanes_per_stride) * 2;
    const int64_t avail = total_bytes - lead_b - tail_b;
    if (avail < stride_bytes || (avail % stride_bytes) != 0) {
        out_message = "Disc audio length is shorter than two CTDB strides.";
        return ZLAF_ERR_VERIFY_FAILED;
    }
    const int64_t n_strides_64 = avail / stride_bytes;
    if (n_strides_64 < 1 || n_strides_64 >= 65535) {
        out_message = "Unsupported CTDB stride count (" + std::to_string(n_strides_64) + ").";
        return ZLAF_ERR_VERIFY_FAILED;
    }
    const int32_t n_strides = static_cast<int32_t>(n_strides_64);
    const int64_t body_end = lead_b + static_cast<int64_t>(n_strides) * stride_bytes;

    // Map physical bad LBAs to CTDB-aligned byte intervals
    std::vector<int32_t> erasure_strides;
    if (bad_lbas != nullptr && bad_lba_count > 0) {
        std::set<int32_t> unique_lbas(bad_lbas, bad_lbas + bad_lba_count);
        const int64_t read_off_b = static_cast<int64_t>(read_offset_samples) * 4;
        std::set<int32_t> stride_set;
        for (int32_t raw_lba : unique_lbas) {
            const int64_t rel_sec = static_cast<int64_t>(raw_lba) - static_cast<int64_t>(base_lba);
            const int64_t disc_s = rel_sec * kCdSectorBytes - read_off_b;
            const int64_t iv_s = disc_s - off_b;
            const int64_t iv_e = iv_s + kCdSectorBytes;
            if (iv_s < lead_b || iv_e > body_end) {
                out_message = "Read errors occurred in outer lead-in/lead-out outside CTDB parity coverage.";
                return ZLAF_ERR_VERIFY_FAILED;
            }
            const int32_t first_st = static_cast<int32_t>((iv_s - lead_b) / stride_bytes);
            const int32_t last_st = static_cast<int32_t>((iv_e - 1 - lead_b) / stride_bytes);
            for (int32_t st = std::max<int32_t>(0, first_st); st <= std::min<int32_t>(n_strides - 1, last_st); ++st) {
                stride_set.insert(st);
            }
        }
        erasure_strides.assign(stride_set.begin(), stride_set.end());
    }

    if (progress_cb) {
        progress_cb("Solving GF(2^16) Reed-Solomon syndromes (C2-erasure + Berlekamp-Massey)...", progress_user);
    }

    const Galois16 &gf = Galois16::get();
    const uint16_t *exp_tbl = gf.exp_table();
    const int32_t *log_tbl = gf.log_table();

    auto read_aligned_word = [&](int32_t s, size_t lane) noexcept -> uint16_t {
        const int64_t aligned_pos = lead_b + (static_cast<int64_t>(s) * static_cast<int64_t>(lanes_per_stride) + static_cast<int64_t>(lane)) * 2;
        const int64_t src_pos = aligned_pos + off_b;
        if (src_pos >= 0 && src_pos + 2 <= total_bytes) {
            return static_cast<uint16_t>(disc_buf[static_cast<size_t>(src_pos)]) |
                   (static_cast<uint16_t>(disc_buf[static_cast<size_t>(src_pos + 1)]) << 8u);
        }
        return 0;
    };

    // Compute local syndromes and delta_syn (shape: npar x lanes_per_stride)
    std::vector<uint16_t> local_syn(static_cast<size_t>(npar) * lanes_per_stride, 0);
    std::vector<uint16_t> acc_row(lanes_per_stride, 0);
    for (int32_t k = 0; k < npar; ++k) {
        if (is_cancelled(cancel_flag)) return ZLAF_ERR_CANCELLED;
        std::fill(acc_row.begin(), acc_row.end(), uint16_t{0});
        if (k == 0) {
            for (int32_t s = 0; s < n_strides; ++s) {
                for (size_t lane = 0; lane < lanes_per_stride; ++lane) {
                    acc_row[lane] ^= read_aligned_word(s, lane);
                }
            }
        } else {
            for (int32_t s = 0; s < n_strides; ++s) {
                for (size_t lane = 0; lane < lanes_per_stride; ++lane) {
                    uint16_t a = acc_row[lane];
                    if (a != 0) {
                        a = exp_tbl[log_tbl[a] + k];
                    }
                    acc_row[lane] = a ^ read_aligned_word(s, lane);
                }
            }
        }
        std::memcpy(
            local_syn.data() + static_cast<size_t>(k) * lanes_per_stride,
            acc_row.data(),
            lanes_per_stride * sizeof(uint16_t)
        );
    }

    std::vector<size_t> bad_lanes;
    for (size_t lane = 0; lane < lanes_per_stride; ++lane) {
        bool nz = false;
        for (int32_t k = 0; k < npar; ++k) {
            const uint16_t d = local_syn[static_cast<size_t>(k) * lanes_per_stride + lane] ^ ref_par_at(k, lane);
            local_syn[static_cast<size_t>(k) * lanes_per_stride + lane] = d;
            if (d != 0) nz = true;
        }
        if (nz) bad_lanes.push_back(lane);
    }

    if (bad_lanes.empty()) {
        out_message = "CTDB parity matched interior lanes, but outer audio mismatched.";
        return ZLAF_ERR_VERIFY_FAILED;
    }

    std::vector<uint16_t> erasure_roots;
    if (!erasure_strides.empty() && erasure_strides.size() <= static_cast<size_t>(npar)) {
        erasure_roots.reserve(erasure_strides.size());
        for (int32_t st : erasure_strides) {
            erasure_roots.push_back(gf.pow(2, n_strides - 1 - st));
        }
    }

    std::vector<std::pair<size_t, uint16_t>> applied_patches;
    int32_t fixed_words = 0;
    std::vector<uint16_t> s_vec(static_cast<size_t>(npar));

    for (size_t li = 0; li < bad_lanes.size(); ++li) {
        if ((li & 255u) == 0 && is_cancelled(cancel_flag)) return ZLAF_ERR_CANCELLED;
        const size_t lane = bad_lanes[li];
        for (int32_t k = 0; k < npar; ++k) {
            s_vec[static_cast<size_t>(k)] = local_syn[static_cast<size_t>(k) * lanes_per_stride + lane];
        }

        std::vector<int32_t> pos_list;
        std::vector<uint16_t> err_vals;
        bool solved = false;

        if (!erasure_roots.empty()) {
            if (gf.solve_vandermonde(erasure_roots, s_vec, err_vals)) {
                pos_list = erasure_strides;
                solved = true;
            }
        }

        if (!solved) {
            const std::vector<uint16_t> loc = gf.berlekamp_massey(s_vec);
            const size_t deg = loc.size() - 1;
            if (deg >= 1 && deg <= static_cast<size_t>(npar / 2)) {
                const std::vector<int32_t> pos_hits = gf.chien_search(loc, n_strides);
                if (pos_hits.size() == deg) {
                    std::vector<uint16_t> roots;
                    roots.reserve(deg);
                    for (int32_t p : pos_hits) {
                        roots.push_back(gf.pow(2, n_strides - 1 - p));
                    }
                    if (gf.solve_vandermonde(roots, s_vec, err_vals)) {
                        pos_list = pos_hits;
                        solved = true;
                    }
                }
            }
        }

        if (!solved) {
            out_message = "Damage exceeds CTDB Reed-Solomon recovery capacity (" + std::to_string(npar) + " parity symbols).";
            return ZLAF_ERR_VERIFY_FAILED;
        }

        for (size_t j = 0; j < pos_list.size(); ++j) {
            const uint16_t e_val = err_vals[j];
            if (e_val != 0) {
                const int64_t aligned_byte_pos =
                    lead_b + (static_cast<int64_t>(pos_list[j]) * static_cast<int64_t>(lanes_per_stride) + static_cast<int64_t>(lane)) * 2;
                const int64_t orig_byte_pos = aligned_byte_pos + off_b;
                if (orig_byte_pos < 0 || orig_byte_pos + 2 > total_bytes) {
                    out_message = "CTDB repair target sample lies outside ripped disc boundaries.";
                    return ZLAF_ERR_VERIFY_FAILED;
                }
                applied_patches.emplace_back(static_cast<size_t>(orig_byte_pos), e_val);
                ++fixed_words;
            }
        }
    }

    if (fixed_words == 0) {
        out_message = "No correctable interior sample differences found.";
        return ZLAF_ERR_VERIFY_FAILED;
    }

    // Apply XOR patches in-memory and run mandatory whole-disc + per-track CRC-32 proof gate
    for (const auto &[b_pos, word_xor] : applied_patches) {
        disc_buf[b_pos] ^= static_cast<uint8_t>(word_xor & 0xFFu);
        disc_buf[b_pos + 1] ^= static_cast<uint8_t>((word_xor >> 8u) & 0xFFu);
    }

    uint32_t post_dcrc = 0;
    std::vector<uint32_t> post_tcrcs;
    compute_shifted_disc_crcs(disc_buf, track_spans, offset_s, static_cast<int32_t>(pre_s), suf_s, post_dcrc, post_tcrcs);
    const bool disc_ok = (post_dcrc == ent.crc32);
    const bool tracks_ok = (post_tcrcs.size() == ent.track_crcs.size()) && (post_tcrcs == ent.track_crcs);

    if (!(disc_ok && tracks_ok)) {
        for (auto it = applied_patches.rbegin(); it != applied_patches.rend(); ++it) {
            disc_buf[it->first] ^= static_cast<uint8_t>(it->second & 0xFFu);
            disc_buf[it->first + 1] ^= static_cast<uint8_t>((it->second >> 8u) & 0xFFu);
        }
        out_message = "Post-repair whole-disc/per-track CRC32 proof gate did not match; changes rolled back.";
        return ZLAF_ERR_VERIFY_FAILED;
    }

    if (is_cancelled(cancel_flag)) {
        for (auto it = applied_patches.rbegin(); it != applied_patches.rend(); ++it) {
            disc_buf[it->first] ^= static_cast<uint8_t>(it->second & 0xFFu);
            disc_buf[it->first + 1] ^= static_cast<uint8_t>((it->second >> 8u) & 0xFFu);
        }
        return ZLAF_ERR_CANCELLED;
    }

    // All-or-nothing atomic multi-track WAV publish
    std::vector<std::pair<std::filesystem::path, std::filesystem::path>> staged_tmps;
    staged_tmps.reserve(track_count);
    auto cleanup_tmps = [&]() {
        std::error_code ec;
        for (const auto &[tp, _dp] : staged_tmps) {
            std::filesystem::remove(tp, ec);
        }
    };

    for (size_t i = 0; i < track_count; ++i) {
        if (is_cancelled(cancel_flag)) {
            cleanup_tmps();
            return ZLAF_ERR_CANCELLED;
        }
        if (dest_wav_paths[i] == nullptr || dest_wav_paths[i][0] == '\0') {
            cleanup_tmps();
            out_message = "Invalid NULL/empty destination WAV path for CTDB repair.";
            return ZLAF_ERR_INVALID_ARG;
        }
        const std::filesystem::path dst_p = zlaf::path_from_utf8(dest_wav_paths[i]);
        std::error_code ec;
        if (dst_p.has_parent_path()) {
            std::filesystem::create_directories(dst_p.parent_path(), ec);
        }
        std::filesystem::path tmp_p = dst_p;
        tmp_p += ".ctdb-tmp";
        staged_tmps.emplace_back(tmp_p, dst_p);

        const auto [s_b, e_b] = track_spans[i];
        const int wrc = zlaf::write_riff_wav_pcm(
            tmp_p, 2, 2, 44100,
            disc_buf.data() + static_cast<size_t>(s_b),
            static_cast<size_t>(e_b - s_b)
        );
        if (wrc != ZLAF_OK) {
            cleanup_tmps();
            out_message = std::string("Failed writing repaired WAV: ") + zlaf_status_message(wrc);
            return wrc;
        }
    }

    for (const auto &[tmp_p, dst_p] : staged_tmps) {
        std::error_code ec;
        std::filesystem::rename(tmp_p, dst_p, ec);
        if (ec) {
            std::filesystem::remove(dst_p, ec);
            ec.clear();
            std::filesystem::rename(tmp_p, dst_p, ec);
            if (ec) {
                cleanup_tmps();
                out_message = "Failed atomically replacing staged WAV after CTDB repair.";
                return ZLAF_ERR_IO;
            }
        }
    }

    out_fixed_words = fixed_words;
    out_verified_dcrc = post_dcrc;
    const std::string hex_crc = format_crc_hex(post_dcrc);
    out_message = "CTDB RS Repaired " + std::to_string(fixed_words) +
                  " corrupted 16-bit samples (disc & per-track CRC32 verified: " + hex_crc + ")!";
    return ZLAF_OK;
}

int run_ctdb_engine(
    std::string_view xml_sv,
    const uint8_t *inline_parity_bytes,
    size_t inline_parity_len,
    bool allow_online_parity_download,
    const char *const *staged_wav_paths,
    const char *const *repaired_wav_paths,
    size_t track_count,
    const int32_t *track_start_lbas,
    const int32_t *bad_lbas,
    size_t bad_lba_count,
    int32_t read_offset_samples,
    zlaf_progress_cb progress_cb,
    void *progress_user,
    volatile int *cancel_flag,
    zlaf_ctdb_result_t *out_result
) {
    if (!out_result) return ZLAF_ERR_INVALID_ARG;
    std::memset(out_result, 0, sizeof(*out_result));

    if (!staged_wav_paths || track_count == 0 || track_count > 99) {
        copy_cstr(out_result->status, sizeof(out_result->status), "CTDB Invalid Arguments");
        copy_cstr(out_result->detail, sizeof(out_result->detail), "Invalid staged WAV track list for CTDB verification.");
        return ZLAF_ERR_INVALID_ARG;
    }
    if (bad_lba_count > 0 && bad_lbas == nullptr) {
        copy_cstr(out_result->status, sizeof(out_result->status), "CTDB Invalid Arguments");
        copy_cstr(out_result->detail, sizeof(out_result->detail), "bad_lbas pointer is NULL while bad_lba_count > 0.");
        return ZLAF_ERR_INVALID_ARG;
    }
    if (is_cancelled(cancel_flag)) {
        copy_cstr(out_result->status, sizeof(out_result->status), "CTDB Cancelled");
        return ZLAF_ERR_CANCELLED;
    }

    std::vector<CtdbEntry> entries;
    int32_t total_conf = 0;
    std::string xml_err;
    int rc = parse_ctdb_xml(xml_sv, entries, total_conf, xml_err);
    if (rc != ZLAF_OK) {
        copy_cstr(out_result->status, sizeof(out_result->status), "CTDB XML Error");
        copy_cstr(out_result->detail, sizeof(out_result->detail), xml_err);
        return rc;
    }
    out_result->total_confidence = total_conf;
    if (entries.empty()) {
        copy_cstr(out_result->status, sizeof(out_result->status), "Not Found in CTDB");
        copy_cstr(out_result->detail, sizeof(out_result->detail), "No matching disc entries returned by CUETools DB.");
        return ZLAF_ERR_VERIFY_FAILED;
    }

    if (progress_cb) {
        progress_cb("Verifying ripped disc & per-track CRC32 checksums against CUETools DB...", progress_user);
    }

    std::vector<uint8_t> disc_buf;
    std::vector<ByteSpan> track_spans;
    std::string load_err;
    rc = load_disc_pcm(staged_wav_paths, track_count, cancel_flag, disc_buf, track_spans, load_err);
    if (rc != ZLAF_OK) {
        copy_cstr(out_result->status, sizeof(out_result->status), "CTDB WAV Error");
        copy_cstr(out_result->detail, sizeof(out_result->detail), load_err);
        return rc;
    }

    VerifyOutcome ver;
    rc = verify_disc_against_entries(
        disc_buf, track_spans, entries, total_conf,
        inline_parity_bytes, inline_parity_len,
        kDefaultMaxScanOffset, cancel_flag, ver
    );
    if (rc != ZLAF_OK) {
        copy_cstr(out_result->status, sizeof(out_result->status), "CTDB Cancelled");
        return rc;
    }

    out_result->detected_offset = ver.offset;
    out_result->confidence = ver.confidence;
    out_result->total_confidence = ver.total_confidence;
    if (ver.has_disc_crc) {
        copy_cstr(out_result->disc_crc, sizeof(out_result->disc_crc), format_crc_hex(ver.disc_crc));
    }
    copy_cstr(out_result->status, sizeof(out_result->status), ver.status);

    if (ver.verified) {
        if (bad_lbas != nullptr && bad_lba_count > 0) {
            out_result->verified = 0;
            out_result->repaired = 0;
            out_result->fixed_samples = 0;
            copy_cstr(out_result->status, sizeof(out_result->status), "CTDB Outer Trim Read Error");
            copy_cstr(
                out_result->detail,
                sizeof(out_result->detail),
                "Read errors occurred in the outer lead-in/lead-out trim outside CTDB CRC32 and parity coverage."
            );
            return ZLAF_ERR_VERIFY_FAILED;
        }
        out_result->verified = 1;
        out_result->repaired = 0;
        out_result->fixed_samples = 0;
        copy_cstr(out_result->detail, sizeof(out_result->detail), "Whole-disc and all per-track CRC32 checksums matched CUETools DB.");
        return ZLAF_OK;
    }

    if (!ver.has_entry) {
        copy_cstr(out_result->detail, sizeof(out_result->detail), "Disc pressing not found in CUETools DB.");
        return ZLAF_ERR_VERIFY_FAILED;
    }

    const CtdbEntry &ent = entries[ver.entry_index];
    const uint8_t *par_ptr = nullptr;
    size_t par_len = 0;
    std::vector<uint8_t> downloaded_parity;

    if (inline_parity_bytes != nullptr && inline_parity_len > 0) {
        par_ptr = inline_parity_bytes;
        par_len = inline_parity_len;
    } else if (allow_online_parity_download && !ent.parity_url.empty()) {
        if (progress_cb) {
            char pmsg[160];
            std::snprintf(pmsg, sizeof(pmsg), "Downloading CTDB Reed-Solomon parity (%dx%d)...", ent.npar, ent.stride);
            progress_cb(pmsg, progress_user);
        }
        uint32_t http_status = 0;
        std::string dl_err;
        const char *parity_pinned_host =
            (ent.parity_url.size() > 24 &&
             ascii_iequals(std::string_view(ent.parity_url).substr(0, 25), "https://s3.amazonaws.com/"))
                ? "s3.amazonaws.com"
                : "db.cue.tools";
        const int dl_rc = zlaf::https_get_bytes(
            ent.parity_url.c_str(),
            "application/octet-stream, */*",
            15000,
            32u * 1024u * 1024u,
            parity_pinned_host,
            downloaded_parity,
            http_status,
            dl_err
        );
        if (is_cancelled(cancel_flag)) {
            return ZLAF_ERR_CANCELLED;
        }
        if (dl_rc != ZLAF_OK || http_status != 200) {
            const std::string msg = (dl_rc != ZLAF_OK)
                ? ("Parity download failed: " + dl_err)
                : ("Parity download failed: HTTP " + std::to_string(http_status));
            copy_cstr(out_result->detail, sizeof(out_result->detail), msg);
            return ZLAF_ERR_VERIFY_FAILED;
        }
        par_ptr = downloaded_parity.data();
        par_len = downloaded_parity.size();
    } else {
        copy_cstr(out_result->detail, sizeof(out_result->detail), "No downloadable CTDB parity for this pressing.");
        return ZLAF_ERR_VERIFY_FAILED;
    }

    const char *const *dest_paths = (repaired_wav_paths != nullptr) ? repaired_wav_paths : staged_wav_paths;
    int32_t fixed_words = 0;
    uint32_t verified_dcrc = 0;
    std::string repair_msg;
    const int rep_rc = attempt_ctdb_rs_repair(
        disc_buf,
        track_spans,
        ent,
        ver.offset,
        par_ptr,
        par_len,
        dest_paths,
        track_count,
        track_start_lbas,
        bad_lbas,
        bad_lba_count,
        read_offset_samples,
        progress_cb,
        progress_user,
        cancel_flag,
        fixed_words,
        verified_dcrc,
        repair_msg
    );

    copy_cstr(out_result->detail, sizeof(out_result->detail), repair_msg);
    if (rep_rc == ZLAF_OK) {
        out_result->verified = 1;
        out_result->repaired = 1;
        out_result->fixed_samples = fixed_words;
        copy_cstr(out_result->disc_crc, sizeof(out_result->disc_crc), format_crc_hex(verified_dcrc));
        char sbuf[256];
        std::snprintf(
            sbuf, sizeof(sbuf),
            "CTDB Repaired & Verified (%d/%d, offset %+d, %d samples fixed)",
            ent.confidence, total_conf, ver.offset, fixed_words
        );
        copy_cstr(out_result->status, sizeof(out_result->status), sbuf);
        return ZLAF_OK;
    }
    return rep_rc;
}

} // namespace

extern "C" {

ZLAF_API int zlaf_ctdb_verify_and_repair_offline(
    const char *ctdb_xml,
    size_t ctdb_xml_len,
    const uint8_t *parity_bytes,
    size_t parity_len,
    const char *const *staged_wav_paths,
    const char *const *repaired_wav_paths,
    size_t track_count,
    const int32_t *track_start_lbas,
    const int32_t *bad_lbas,
    size_t bad_lba_count,
    int32_t read_offset_samples,
    zlaf_progress_cb progress_cb,
    void *progress_user,
    volatile int *cancel_flag,
    zlaf_ctdb_result_t *out_result
) {
    if (!out_result) return ZLAF_ERR_INVALID_ARG;
    std::memset(out_result, 0, sizeof(*out_result));

    if (!ctdb_xml || ctdb_xml_len == 0) {
        copy_cstr(out_result->status, sizeof(out_result->status), "CTDB Invalid Arguments");
        copy_cstr(out_result->detail, sizeof(out_result->detail), "NULL or empty CTDB XML buffer.");
        return ZLAF_ERR_INVALID_ARG;
    }
    if (parity_len > 0 && parity_bytes == nullptr) {
        copy_cstr(out_result->status, sizeof(out_result->status), "CTDB Invalid Arguments");
        copy_cstr(out_result->detail, sizeof(out_result->detail), "NULL parity_bytes pointer with non-zero parity_len.");
        return ZLAF_ERR_INVALID_ARG;
    }

    try {
        return run_ctdb_engine(
            std::string_view(ctdb_xml, ctdb_xml_len),
            parity_bytes,
            parity_len,
            false /* allow_online_parity_download */,
            staged_wav_paths,
            repaired_wav_paths,
            track_count,
            track_start_lbas,
            bad_lbas,
            bad_lba_count,
            read_offset_samples,
            progress_cb,
            progress_user,
            cancel_flag,
            out_result
        );
    } catch (const std::bad_alloc &) {
        copy_cstr(out_result->status, sizeof(out_result->status), "CTDB Out of Memory");
        return ZLAF_ERR_OOM;
    } catch (...) {
        copy_cstr(out_result->status, sizeof(out_result->status), "CTDB Internal Error");
        return ZLAF_ERR_IO;
    }
}

ZLAF_API int zlaf_ctdb_verify_and_repair_disc(
    const char *ctdb_toc,
    const char *const *staged_wav_paths,
    const char *const *repaired_wav_paths,
    size_t track_count,
    const int32_t *track_start_lbas,
    const int32_t *bad_lbas,
    size_t bad_lba_count,
    int32_t read_offset_samples,
    int32_t fuzzy,
    zlaf_progress_cb progress_cb,
    void *progress_user,
    volatile int *cancel_flag,
    zlaf_ctdb_result_t *out_result
) {
    if (!out_result) return ZLAF_ERR_INVALID_ARG;
    std::memset(out_result, 0, sizeof(*out_result));

    std::string clean_toc;
    if (!ctdb_toc || !validate_ctdb_toc_string(ctdb_toc, clean_toc)) {
        copy_cstr(out_result->status, sizeof(out_result->status), "CTDB Invalid TOC");
        copy_cstr(out_result->detail, sizeof(out_result->detail), "Invalid CTDB TOC string format.");
        return ZLAF_ERR_INVALID_ARG;
    }
    if (!staged_wav_paths || track_count == 0 || track_count > 99) {
        copy_cstr(out_result->status, sizeof(out_result->status), "CTDB Invalid Arguments");
        copy_cstr(out_result->detail, sizeof(out_result->detail), "Invalid staged WAV track list for CTDB verification.");
        return ZLAF_ERR_INVALID_ARG;
    }
    if (is_cancelled(cancel_flag)) {
        copy_cstr(out_result->status, sizeof(out_result->status), "CTDB Cancelled");
        return ZLAF_ERR_CANCELLED;
    }

    try {
        if (progress_cb) {
            progress_cb("Querying CUETools Database (https://db.cue.tools)...", progress_user);
        }
        const std::string url =
            "https://db.cue.tools/lookup2.php?version=3&ctdb=1&metadata=extensive&fuzzy=" +
            std::string(fuzzy ? "1" : "0") +
            "&toc=" + percent_encode_query_param(clean_toc);

        std::vector<uint8_t> xml_bytes;
        uint32_t http_status = 0;
        std::string http_err;
        const int hrc = zlaf::https_get_bytes(
            url.c_str(),
            "application/xml, text/xml, */*",
            12000,
            4u * 1024u * 1024u,
            "db.cue.tools",
            xml_bytes,
            http_status,
            http_err
        );
        if (is_cancelled(cancel_flag)) {
            copy_cstr(out_result->status, sizeof(out_result->status), "CTDB Cancelled");
            return ZLAF_ERR_CANCELLED;
        }
        if (hrc != ZLAF_OK) {
            copy_cstr(out_result->status, sizeof(out_result->status), "CTDB Lookup Failed");
            if (looks_like_tls_certificate_failure(http_err)) {
                copy_cstr(out_result->detail, sizeof(out_result->detail), kCtdbTlsCertFailureDetail);
            } else {
                copy_cstr(out_result->detail, sizeof(out_result->detail), http_err);
            }
            return hrc;
        }
        if (http_status == 404 || (http_status == 200 && xml_bytes.empty())) {
            copy_cstr(out_result->status, sizeof(out_result->status), "Not Found in CTDB");
            copy_cstr(out_result->detail, sizeof(out_result->detail), "Disc TOC was not found in CUETools Database.");
            return ZLAF_ERR_VERIFY_FAILED;
        }
        if (http_status != 200) {
            copy_cstr(out_result->status, sizeof(out_result->status), "CTDB Lookup Failed");
            const std::string msg = "CUETools DB returned HTTP " + std::to_string(http_status) + ".";
            copy_cstr(out_result->detail, sizeof(out_result->detail), msg);
            return ZLAF_ERR_IO;
        }

        return run_ctdb_engine(
            std::string_view(reinterpret_cast<const char *>(xml_bytes.data()), xml_bytes.size()),
            nullptr,
            0,
            true /* allow_online_parity_download */,
            staged_wav_paths,
            repaired_wav_paths,
            track_count,
            track_start_lbas,
            bad_lbas,
            bad_lba_count,
            read_offset_samples,
            progress_cb,
            progress_user,
            cancel_flag,
            out_result
        );
    } catch (const std::bad_alloc &) {
        copy_cstr(out_result->status, sizeof(out_result->status), "CTDB Out of Memory");
        return ZLAF_ERR_OOM;
    } catch (...) {
        copy_cstr(out_result->status, sizeof(out_result->status), "CTDB Internal Error");
        return ZLAF_ERR_IO;
    }
}

} // extern "C"
