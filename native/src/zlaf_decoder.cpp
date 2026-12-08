#include "zlaf/zlaf_core.h"

#include "sha256.hpp"
#include "thread_pool.hpp"
#include "wav_io.hpp"
#include "xz_codec.hpp"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

constexpr uint8_t MAGIC_PREFIX[5] = {'7', 'Z', 'L', 'A', 'F'};
constexpr uint8_t ART_MAGIC_LZMA[6] = {'7', 'Z', 'A', 'R', 'T', 0x01};
constexpr uint8_t ART_MAGIC_PLANAR[6] = {'7', 'Z', 'A', 'R', 'T', 0x02};

inline uint8_t rd_u8(const uint8_t *p) noexcept { return p[0]; }
inline uint16_t rd_u16(const uint8_t *p) noexcept {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}
inline int16_t rd_i16(const uint8_t *p) noexcept {
    return static_cast<int16_t>(rd_u16(p));
}
inline uint32_t rd_u32(const uint8_t *p) noexcept {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}
inline int32_t rd_i32(const uint8_t *p) noexcept {
    return static_cast<int32_t>(rd_u32(p));
}
inline uint64_t rd_u64(const uint8_t *p) noexcept {
    return static_cast<uint64_t>(rd_u32(p)) |
           (static_cast<uint64_t>(rd_u32(p + 4)) << 32);
}
inline int64_t rd_i64(const uint8_t *p) noexcept {
    return static_cast<int64_t>(rd_u64(p));
}

inline void wr_u32(std::vector<uint8_t> &out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
}

inline void wr_u32_be(std::vector<uint8_t> &out, uint32_t v) {
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
}

void copy_cstr_trunc(char *dst, size_t cap, std::string_view src) {
    if (!dst || cap == 0) return;
    size_t n = std::min(cap - 1, src.size());
    if (n > 0) std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

uint32_t crc32_png(const uint8_t *data, size_t len) {
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        c ^= data[i];
        for (int b = 0; b < 8; ++b) {
            c = (c & 1u) ? (0xEDB88320u ^ (c >> 1u)) : (c >> 1u);
        }
    }
    return c ^ 0xFFFFFFFFu;
}

uint32_t adler32_zlib(const uint8_t *data, size_t len) {
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < len; ++i) {
        a = (a + data[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16u) | a;
}

std::vector<uint8_t> encode_stored_png(uint32_t w, uint32_t h, uint8_t ch, const std::vector<std::vector<uint8_t>> &planes) {
    uint8_t color_type = (ch == 4) ? 6 : ((ch == 3) ? 2 : ((ch == 2) ? 4 : 0));
    size_t row_bytes = 1 + static_cast<size_t>(w) * ch;
    std::vector<uint8_t> raw(row_bytes * h, 0);
    for (uint32_t y = 0; y < h; ++y) {
        uint8_t *row = raw.data() + static_cast<size_t>(y) * row_bytes;
        row[0] = 0; /* filter None */
        for (uint32_t x = 0; x < w; ++x) {
            for (uint8_t c = 0; c < ch; ++c) {
                row[1 + x * ch + c] = planes[c][static_cast<size_t>(y) * w + x];
            }
        }
    }

    /* Zlib stored DEFLATE blocks */
    std::vector<uint8_t> zstream;
    zstream.push_back(0x78u);
    zstream.push_back(0x01u);
    size_t pos = 0;
    while (pos < raw.size() || raw.empty()) {
        size_t take = std::min<size_t>(65535u, raw.size() - pos);
        bool last = (pos + take >= raw.size());
        zstream.push_back(last ? 0x01u : 0x00u);
        uint16_t len16 = static_cast<uint16_t>(take);
        uint16_t nlen16 = static_cast<uint16_t>(~len16);
        zstream.push_back(static_cast<uint8_t>(len16 & 0xFFu));
        zstream.push_back(static_cast<uint8_t>((len16 >> 8) & 0xFFu));
        zstream.push_back(static_cast<uint8_t>(nlen16 & 0xFFu));
        zstream.push_back(static_cast<uint8_t>((nlen16 >> 8) & 0xFFu));
        if (take > 0) {
            zstream.insert(zstream.end(), raw.data() + pos, raw.data() + pos + take);
        }
        pos += take;
        if (raw.empty()) break;
    }
    wr_u32_be(zstream, adler32_zlib(raw.data(), raw.size()));

    std::vector<uint8_t> png = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    auto write_chunk = [&png](const char type[4], const uint8_t *payload, size_t plen) {
        wr_u32_be(png, static_cast<uint32_t>(plen));
        size_t crc_start = png.size();
        png.insert(png.end(), type, type + 4);
        if (plen > 0) png.insert(png.end(), payload, payload + plen);
        uint32_t crc = crc32_png(png.data() + crc_start, 4 + plen);
        wr_u32_be(png, crc);
    };

    std::vector<uint8_t> ihdr;
    wr_u32_be(ihdr, w);
    wr_u32_be(ihdr, h);
    ihdr.push_back(8);
    ihdr.push_back(color_type);
    ihdr.push_back(0);
    ihdr.push_back(0);
    ihdr.push_back(0);
    write_chunk("IHDR", ihdr.data(), ihdr.size());
    write_chunk("IDAT", zstream.data(), zstream.size());
    write_chunk("IEND", nullptr, 0);
    return png;
}

int decompress_7zart(
    const uint8_t *stored,
    size_t stored_len,
    std::vector<uint8_t> &out,
    volatile int *cancel_flag = nullptr
) {
    out.clear();
    if (!stored || stored_len == 0) return ZLAF_OK;
    if (stored_len >= 6 && std::memcmp(stored, ART_MAGIC_LZMA, 6) == 0) {
        return zlaf::xz_decompress(stored + 6, stored_len - 6, out, cancel_flag);
    }
    if (stored_len >= 16 && std::memcmp(stored, ART_MAGIC_PLANAR, 6) == 0) {
        uint32_t w = rd_u32(stored + 6);
        uint32_t h = rd_u32(stored + 10);
        uint8_t ch = stored[14];
        uint8_t flags = stored[15];
        if (w == 0 || h == 0 || ch == 0 || ch > 4 || static_cast<uint64_t>(w) * h > 32000000ULL) {
            return ZLAF_ERR_CORRUPT;
        }
        std::vector<uint8_t> raw;
        int rc = zlaf::xz_decompress(stored + 16, stored_len - 16, raw, cancel_flag);
        if (rc != ZLAF_OK) return rc;
        size_t plane_sz = static_cast<size_t>(w) * h;
        if (raw.size() < plane_sz * ch) return ZLAF_ERR_CORRUPT;
        std::vector<std::vector<uint8_t>> planes(ch, std::vector<uint8_t>(plane_sz));
        for (uint8_t c = 0; c < ch; ++c) {
            std::memcpy(planes[c].data(), raw.data() + c * plane_sz, plane_sz);
        }
        uint8_t fid = (flags >> 1u) & 3u;
        for (uint8_t c = 0; c < ch; ++c) {
            auto &p = planes[c];
            if (fid == 1 || fid == 3) {
                for (uint32_t y = 0; y < h; ++y) {
                    for (uint32_t x = 1; x < w; ++x) {
                        p[y * w + x] = static_cast<uint8_t>(p[y * w + x] + p[y * w + x - 1]);
                    }
                }
            }
            if (fid == 2 || fid == 3) {
                for (uint32_t y = 1; y < h; ++y) {
                    for (uint32_t x = 0; x < w; ++x) {
                        p[y * w + x] = static_cast<uint8_t>(p[y * w + x] + p[(y - 1) * w + x]);
                    }
                }
            }
        }
        if ((flags & 1u) && ch >= 3) {
            for (size_t i = 0; i < plane_sz; ++i) {
                uint8_t g = planes[1][i];
                planes[0][i] = static_cast<uint8_t>(planes[0][i] + g);
                planes[2][i] = static_cast<uint8_t>(planes[2][i] + g);
            }
        }
        out = encode_stored_png(w, h, ch, planes);
        return ZLAF_OK;
    }
    out.assign(stored, stored + stored_len);
    return ZLAF_OK;
}

inline uint64_t read_q_symbol(const uint8_t *q_packed, size_t idx, int emode) noexcept {
    if (emode == 3) {
        return static_cast<uint64_t>((q_packed[idx >> 2] >> ((idx & 3u) << 1)) & 0x03u);
    }
    if (emode == 1) {
        return static_cast<uint64_t>((q_packed[idx >> 1] >> ((idx & 1u) << 2)) & 0x0Fu);
    }
    return static_cast<uint64_t>(q_packed[idx]);
}

void lms_decode_inplace_vec(int64_t *buf, int n, int taps, int shift, int64_t *X, int8_t *SX) noexcept {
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
        int64_t e_t = buf[t];
        int64_t r_t = e_t + (pred >> shift);
        buf[t] = r_t;

        if (e_t > 0) {
            for (int k = 0; k < taps; ++k) {
                int16_t nw = static_cast<int16_t>(w[k] + static_cast<int16_t>(sxp[k]));
                w[k] = std::clamp<int16_t>(nw, -8192, 8192);
            }
        } else if (e_t < 0) {
            for (int k = 0; k < taps; ++k) {
                int16_t nw = static_cast<int16_t>(w[k] - static_cast<int16_t>(sxp[k]));
                w[k] = std::clamp<int16_t>(nw, -8192, 8192);
            }
        }
        X[taps + t] = r_t;
        SX[taps + t] = static_cast<int8_t>((r_t > 0) ? 1 : ((r_t < 0) ? -1 : 0));
    }
}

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

int decode_v1(
    const uint8_t *data,
    size_t len,
    volatile int *cancel_flag,
    zlaf_decoded_audio_t *out
) {
    if (len < 23) return ZLAF_ERR_CORRUPT;
    uint16_t ch = rd_u16(data + 6);
    uint16_t sw = rd_u16(data + 8);
    uint32_t sr = rd_u32(data + 10);
    uint64_t frames = rd_u64(data + 14);
    if (ch == 0 || sw < 1 || sw > 4 || sr == 0) return ZLAF_ERR_CORRUPT;

    std::vector<uint8_t> pcm;
    int rc = zlaf::xz_decompress(data + 23, len - 23, pcm, cancel_flag);
    if (rc != ZLAF_OK) return rc;
    size_t want = static_cast<size_t>(frames) * ch * sw;
    if (pcm.size() < want) return ZLAF_ERR_CORRUPT;

    out->pcm_data = static_cast<uint8_t *>(std::malloc(want));
    if (!out->pcm_data && want > 0) return ZLAF_ERR_OOM;
    if (want > 0) std::memcpy(out->pcm_data, pcm.data(), want);
    out->pcm_len = want;
    return ZLAF_OK;
}

int decode_v2(
    const uint8_t *data,
    size_t len,
    volatile int *cancel_flag,
    zlaf_decoded_audio_t *out
) {
    if (len < 32) return ZLAF_ERR_CORRUPT;
    uint16_t ch = rd_u16(data + 6);
    uint16_t sw = rd_u16(data + 8);
    uint32_t sr = rd_u32(data + 10);
    uint64_t frames = rd_u64(data + 14);
    uint16_t block_sz = rd_u16(data + 22);
    uint16_t plane_cnt = rd_u16(data + 24);
    if (ch == 0 || sw < 1 || sw > 4 || sr == 0 || block_sz == 0) return ZLAF_ERR_CORRUPT;

    size_t pos = 28;
    if (pos + 4 > len) return ZLAF_ERR_CORRUPT;
    uint32_t mlen = rd_u32(data + pos); pos += 4;
    if (pos + mlen > len) return ZLAF_ERR_CORRUPT;
    std::vector<uint8_t> mraw;
    int rc = zlaf::xz_decompress(data + pos, mlen, mraw, cancel_flag);
    if (rc != ZLAF_OK) return rc;
    pos += mlen;

    size_t full_blocks = static_cast<size_t>(frames / block_sz);
    size_t tail = static_cast<size_t>(frames % block_sz);
    size_t blk_cnt = full_blocks + (tail > 0 ? 1 : 0);
    size_t tch = blk_cnt * ch;
    if (mraw.size() < blk_cnt + 2 * tch) return ZLAF_ERR_CORRUPT;

    const uint8_t *smodes = mraw.data();
    const uint8_t *orders = mraw.data() + blk_cnt;
    const uint8_t *shifts = orders + tch;
    size_t coeff_total = 0;
    for (size_t i = 0; i < tch; ++i) coeff_total += orders[i];
    if (mraw.size() < blk_cnt + 2 * tch + coeff_total * 2) return ZLAF_ERR_CORRUPT;
    const uint8_t *coeff_bytes = shifts + tch;

    size_t total_samples = static_cast<size_t>(frames) * ch;
    std::vector<uint64_t> zz(total_samples, 0);
    for (uint16_t p = 0; p < plane_cnt; ++p) {
        if (pos + 4 > len) return ZLAF_ERR_CORRUPT;
        uint32_t plen = rd_u32(data + pos); pos += 4;
        if (pos + plen > len) return ZLAF_ERR_CORRUPT;
        std::vector<uint8_t> plane;
        rc = zlaf::xz_decompress(data + pos, plen, plane, cancel_flag);
        if (rc != ZLAF_OK) return rc;
        pos += plen;
        size_t lim = std::min(plane.size(), zz.size());
        for (size_t j = 0; j < lim; ++j) {
            zz[j] |= static_cast<uint64_t>(plane[j]) << (8u * p);
        }
    }

    size_t pcm_bytes = total_samples * sw;
    out->pcm_data = static_cast<uint8_t *>(std::malloc(std::max<size_t>(1, pcm_bytes)));
    if (!out->pcm_data) return ZLAF_ERR_OOM;
    out->pcm_len = pcm_bytes;

    size_t cp = 0;
    for (size_t b = 0; b < blk_cnt; ++b) {
        if (cancel_flag && *cancel_flag) return ZLAF_ERR_CANCELLED;
        size_t blen = (b < full_blocks) ? block_sz : tail;
        size_t f_base = b * block_sz;
        std::vector<int64_t> ch_buf(ch * blen, 0);
        for (uint16_t c = 0; c < ch; ++c) {
            size_t idx = b * ch + c;
            int o = orders[idx];
            int sh = shifts[idx];
            std::vector<int16_t> qs_rev(o);
            for (int k = 0; k < o; ++k) {
                qs_rev[o - 1 - k] = rd_i16(coeff_bytes + (cp + k) * 2);
            }
            cp += static_cast<size_t>(o);
            int64_t *x = ch_buf.data() + c * blen;
            for (size_t t = 0; t < blen; ++t) {
                uint64_t z = zz[(f_base + t) * ch + c];
                int64_t r = static_cast<int64_t>(z >> 1) ^ -static_cast<int64_t>(z & 1ULL);
                if (static_cast<int>(t) < o) {
                    x[t] = r;
                } else {
                    int64_t acc = 0;
                    for (int j = 0; j < o; ++j) acc += static_cast<int64_t>(qs_rev[j]) * x[t - o + j];
                    x[t] = r + (acc >> sh);
                }
            }
        }
        uint8_t *dst = out->pcm_data + f_base * ch * sw;
        if (ch == 2) {
            uint8_t sm = smodes[b];
            const int64_t *c0 = ch_buf.data();
            const int64_t *c1 = ch_buf.data() + blen;
            for (size_t t = 0; t < blen; ++t) {
                int64_t L = c0[t], R = c1[t];
                if (sm == 1) { L = c0[t]; R = c0[t] - c1[t]; }
                else if (sm == 2) { L = c1[t] + c0[t]; R = c1[t]; }
                else if (sm == 3) { R = c0[t] - (c1[t] >> 1); L = R + c1[t]; }
                zlaf::write_one_pcm_sample(dst, L, sw); dst += sw;
                zlaf::write_one_pcm_sample(dst, R, sw); dst += sw;
            }
        } else {
            for (size_t t = 0; t < blen; ++t) {
                for (uint16_t c = 0; c < ch; ++c) {
                    zlaf::write_one_pcm_sample(dst, ch_buf[c * blen + t], sw);
                    dst += sw;
                }
            }
        }
    }
    return ZLAF_OK;
}

int decode_v3_v4(
    int version,
    const uint8_t *data,
    size_t len,
    volatile int *cancel_flag,
    zlaf_decoded_audio_t *out
) {
    size_t hdr_sz = (version == 3) ? 30 : 32;
    if (len < hdr_sz + 24) return ZLAF_ERR_CORRUPT;
    uint16_t ch = rd_u16(data + 6);
    uint16_t sw = rd_u16(data + 8);
    uint32_t sr = rd_u32(data + 10);
    uint64_t frames = rd_u64(data + 14);
    uint32_t n_blks = rd_u32(data + 22);
    uint16_t psz = rd_u16(data + 26);
    uint8_t emode = (version == 4) ? data[28] : 2;
    uint8_t crad = (version == 4) ? data[29] : 0;
    uint8_t lms_taps = (version == 4) ? data[30] : 0;
    uint8_t flags = (version == 4) ? data[31] : data[28];
    if (ch == 0 || sw < 1 || sw > 4 || sr == 0 || n_blks == 0 || psz == 0) return ZLAF_ERR_CORRUPT;

    size_t pos = hdr_sz;
    const uint8_t *blob_ptrs[6]{};
    uint32_t blob_lens[6]{};
    for (int i = 0; i < 6; ++i) {
        if (pos + 4 > len) return ZLAF_ERR_CORRUPT;
        blob_lens[i] = rd_u32(data + pos); pos += 4;
        if (pos + blob_lens[i] > len) return ZLAF_ERR_CORRUPT;
        blob_ptrs[i] = data + pos; pos += blob_lens[i];
    }

    std::vector<uint8_t> dec[6];
    bool rem_comp = (version == 3) ? (flags != 0) : ((flags & 1u) != 0);
    for (int i = 0; i < 6; ++i) {
        if (i == 3 && version == 4 && emode == 0) continue;
        if (i == 5 && !rem_comp) {
            dec[5].assign(blob_ptrs[5], blob_ptrs[5] + blob_lens[5]);
        } else if (blob_lens[i] > 0) {
            int rc = zlaf::xz_decompress(blob_ptrs[i], blob_lens[i], dec[i], cancel_flag);
            if (rc != ZLAF_OK) return rc;
        }
    }

    const auto &meta = dec[0];
    size_t tch = static_cast<size_t>(n_blks) * ch;
    size_t sscale_bytes = (version == 3) ? (static_cast<size_t>(n_blks) * 2) : 0;
    if (meta.size() < static_cast<size_t>(n_blks) * 3 + sscale_bytes + tch * 2) return ZLAF_ERR_CORRUPT;

    size_t mp = 0;
    std::vector<uint16_t> blens(n_blks);
    for (uint32_t b = 0; b < n_blks; ++b) blens[b] = rd_u16(meta.data() + mp + b * 2);
    mp += static_cast<size_t>(n_blks) * 2;
    std::vector<uint8_t> smodes(meta.data() + mp, meta.data() + mp + n_blks);
    mp += n_blks;
    std::vector<int16_t> sscales(n_blks, 0);
    if (version == 3) {
        for (uint32_t b = 0; b < n_blks; ++b) sscales[b] = rd_i16(meta.data() + mp + b * 2);
        mp += static_cast<size_t>(n_blks) * 2;
    }
    std::vector<uint8_t> od(meta.data() + mp, meta.data() + mp + tch);
    mp += tch;
    std::vector<uint8_t> cflags(meta.data() + mp, meta.data() + mp + tch);
    mp += tch;

    size_t tself = 0;
    for (uint8_t o : od) tself += o;
    int ctaps = (crad > 0) ? (2 * crad + 1) : 0;
    std::vector<uint8_t> sh(tch), hc(tch), lmodes(tch);
    size_t hc_sum = 0;
    for (size_t i = 0; i < tch; ++i) {
        if (version == 4) {
            sh[i] = cflags[i] & 0x0Fu;
            hc[i] = (cflags[i] >> 4u) & 1u;
            lmodes[i] = (cflags[i] >> 5u) & 3u;
            hc_sum += hc[i];
        } else {
            sh[i] = cflags[i];
            hc[i] = 0;
            lmodes[i] = 0;
        }
    }
    if (meta.size() < mp + tself * 2 + hc_sum * ctaps * 2) return ZLAF_ERR_CORRUPT;
    std::vector<int16_t> scfs(tself);
    for (size_t i = 0; i < tself; ++i) scfs[i] = rd_i16(meta.data() + mp + i * 2);
    mp += tself * 2;
    std::vector<int16_t> ccfs(hc_sum * ctaps);
    for (size_t i = 0; i < ccfs.size(); ++i) ccfs[i] = rd_i16(meta.data() + mp + i * 2);

    size_t total_res = static_cast<size_t>(frames) * ch - tself;
    std::vector<int64_t> ares(total_res, 0);
    if (version == 4 && emode == 0) {
        std::vector<uint64_t> zz(total_res, 0);
        size_t ppos = 0;
        for (uint8_t p = 0; p < flags; ++p) {
            if (ppos + 4 > blob_lens[3]) return ZLAF_ERR_CORRUPT;
            uint32_t plen = rd_u32(blob_ptrs[3] + ppos); ppos += 4;
            if (ppos + plen > blob_lens[3]) return ZLAF_ERR_CORRUPT;
            std::vector<uint8_t> plane;
            int rc = zlaf::xz_decompress(blob_ptrs[3] + ppos, plen, plane, cancel_flag);
            if (rc != ZLAF_OK) return rc;
            ppos += plen;
            size_t lim = std::min(plane.size(), zz.size());
            for (size_t i = 0; i < lim; ++i) zz[i] |= static_cast<uint64_t>(plane[i]) << (8u * p);
        }
        for (size_t i = 0; i < total_res; ++i) {
            ares[i] = static_cast<int64_t>(zz[i] >> 1) ^ -static_cast<int64_t>(zz[i] & 1ULL);
        }
    } else {
        auto all_k = decode_k_delta(dec[1]);
        std::vector<uint16_t> plens;
        for (uint32_t b = 0; b < n_blks; ++b) {
            for (uint16_t c = 0; c < ch; ++c) {
                int rem = static_cast<int>(blens[b]) - static_cast<int>(od[b * ch + c]);
                if (rem > 0) {
                    int nf = rem / psz;
                    int tl = rem % psz;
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

    size_t warm_elem = (sw <= 3) ? 4 : 8;
    if (dec[2].size() < tself * warm_elem) return ZLAF_ERR_CORRUPT;
    std::vector<int64_t> awarm(tself);
    for (size_t i = 0; i < tself; ++i) {
        awarm[i] = (sw <= 3) ? static_cast<int64_t>(rd_i32(dec[2].data() + i * 4))
                             : rd_i64(dec[2].data() + i * 8);
    }

    std::vector<size_t> roff(tch);
    size_t rp = 0;
    for (size_t i = 0; i < tch; ++i) {
        roff[i] = rp;
        rp += blens[i / ch] - od[i];
    }
    if (version == 4 && lms_taps > 0) {
        static constexpr int SH_BY_MODE[4] = {0, 11, 9, 7};
        for (size_t i = 0; i < tch; ++i) {
            uint8_t m = lmodes[i];
            if (m >= 1 && m <= 3) {
                int nr = static_cast<int>(blens[i / ch]) - static_cast<int>(od[i]);
                if (nr > 0) {
                    std::vector<int64_t> lx(nr + lms_taps + 4);
                    std::vector<int8_t> lsx(nr + lms_taps + 4);
                    lms_decode_inplace_vec(ares.data() + roff[i], nr, lms_taps, SH_BY_MODE[m], lx.data(), lsx.data());
                }
            }
        }
    }

    size_t pcm_bytes = static_cast<size_t>(frames) * ch * sw;
    out->pcm_data = static_cast<uint8_t *>(std::malloc(std::max<size_t>(1, pcm_bytes)));
    if (!out->pcm_data) return ZLAF_ERR_OOM;
    out->pcm_len = pcm_bytes;

    size_t wp = 0, sp = 0, cp = 0, fp = 0;
    for (uint32_t b = 0; b < n_blks; ++b) {
        if (cancel_flag && *cancel_flag) return ZLAF_ERR_CANCELLED;
        int blen = blens[b];
        std::vector<int64_t> ch_buf(static_cast<size_t>(ch) * blen, 0);
        for (uint16_t c = 0; c < ch; ++c) {
            size_t idx = static_cast<size_t>(b) * ch + c;
            int o = od[idx];
            int shift = sh[idx];
            int64_t *x = ch_buf.data() + static_cast<size_t>(c) * blen;
            for (int t = 0; t < o; ++t) x[t] = awarm[wp++];
            std::vector<int16_t> qs_rev(o);
            for (int k = 0; k < o; ++k) qs_rev[o - 1 - k] = scfs[sp + k];
            sp += static_cast<size_t>(o);

            const int16_t *qc = nullptr;
            if (version == 4 && c == 1 && hc[idx] != 0 && ctaps > 0) {
                qc = ccfs.data() + cp;
                cp += static_cast<size_t>(ctaps);
            } else if (hc[idx] != 0) {
                cp += static_cast<size_t>(ctaps);
            }

            const int64_t *rptr = ares.data() + roff[idx];
            for (int t = o; t < blen; ++t) {
                int64_t acc = 0;
                for (int j = 0; j < o; ++j) acc += static_cast<int64_t>(qs_rev[j]) * x[t - o + j];
                if (qc) {
                    for (int j = 0; j < ctaps; ++j) {
                        int src_t = t - crad + j;
                        if (src_t >= 0 && src_t < blen) {
                            acc += static_cast<int64_t>(qc[j]) * ch_buf[src_t];
                        }
                    }
                }
                x[t] = rptr[t - o] + (acc >> shift);
            }
            if (o == 0 && qc) {
                for (int t = 0; t < blen; ++t) {
                    int64_t acc = 0;
                    for (int j = 0; j < ctaps; ++j) {
                        int src_t = t - crad + j;
                        if (src_t >= 0 && src_t < blen) {
                            acc += static_cast<int64_t>(qc[j]) * ch_buf[src_t];
                        }
                    }
                    x[t] = rptr[t] + (acc >> shift);
                }
            }
        }

        uint8_t *dst = out->pcm_data + fp * ch * sw;
        if (ch == 2) {
            const int64_t *c0 = ch_buf.data();
            const int64_t *c1 = ch_buf.data() + blen;
            uint8_t sm = smodes[b];
            int16_t sc = sscales[b];
            for (int t = 0; t < blen; ++t) {
                int64_t L = c0[t], R = c1[t];
                if (version == 4) {
                    if (sm == 2) { L = c1[t]; R = c0[t]; }
                    else if (sm == 3) { R = c0[t] - (c1[t] >> 1); L = R + c1[t]; }
                } else {
                    if (sm == 1) { L = c0[t]; R = c0[t] - c1[t]; }
                    else if (sm == 2) { L = c1[t] + c0[t]; R = c1[t]; }
                    else if (sm == 3) { R = c0[t] - (c1[t] >> 1); L = R + c1[t]; }
                    else if (sm == 4) { L = c0[t]; R = c1[t] + ((static_cast<int64_t>(sc) * c0[t]) >> 8); }
                    else if (sm == 5) { L = c0[t] + ((static_cast<int64_t>(sc) * c1[t]) >> 8); R = c1[t]; }
                }
                zlaf::write_one_pcm_sample(dst, L, sw); dst += sw;
                zlaf::write_one_pcm_sample(dst, R, sw); dst += sw;
            }
        } else {
            for (int t = 0; t < blen; ++t) {
                for (uint16_t c = 0; c < ch; ++c) {
                    zlaf::write_one_pcm_sample(dst, ch_buf[static_cast<size_t>(c) * blen + t], sw);
                    dst += sw;
                }
            }
        }
        fp += static_cast<size_t>(blen);
    }
    return ZLAF_OK;
}

int decode_v5(
    const uint8_t *data,
    size_t len,
    int32_t n_threads,
    volatile int *cancel_flag,
    zlaf_decoded_audio_t *out
) {
    if (len < 40 + 24) return ZLAF_ERR_CORRUPT;
    uint16_t ch = rd_u16(data + 6);
    uint16_t sw = rd_u16(data + 8);
    uint32_t sr = rd_u32(data + 10);
    uint64_t frames = rd_u64(data + 14);
    uint32_t n_blks = rd_u32(data + 22);
    uint16_t psz = rd_u16(data + 26);
    uint8_t emode = data[28];
    uint8_t crad = data[29];
    uint8_t fbyte = data[30];
    uint32_t tlen = rd_u32(data + 32);
    uint32_t alen = rd_u32(data + 36);
    if (ch == 0 || sw < 1 || sw > 4 || sr == 0 || n_blks == 0 || psz == 0) return ZLAF_ERR_CORRUPT;

    size_t pos = 40;
    if (pos + static_cast<size_t>(tlen) + static_cast<size_t>(alen) + 24 > len) {
        return ZLAF_ERR_CORRUPT;
    }
    pos += static_cast<size_t>(tlen) + static_cast<size_t>(alen);

    const uint8_t *blob_ptrs[6]{};
    uint32_t blob_lens[6]{};
    for (int i = 0; i < 6; ++i) {
        if (pos + 4 > len) return ZLAF_ERR_CORRUPT;
        blob_lens[i] = rd_u32(data + pos); pos += 4;
        if (pos + blob_lens[i] > len) return ZLAF_ERR_CORRUPT;
        blob_ptrs[i] = data + pos; pos += blob_lens[i];
    }

    int32_t workers = (n_threads > 0) ? n_threads : 4;
    std::vector<uint8_t> dec[6];
    std::atomic<int> blob_err{ZLAF_OK};
    zlaf::parallel_for_items(6, std::min<int32_t>(workers, 6), [&](size_t idx) {
        if (blob_err.load(std::memory_order_relaxed) != ZLAF_OK) return;
        if (idx == 3 && emode == 0) return;
        if (idx == 5 && (fbyte & 1u) == 0) {
            dec[5].assign(blob_ptrs[5], blob_ptrs[5] + blob_lens[5]);
            return;
        }
        if (blob_lens[idx] > 0) {
            int rc = zlaf::xz_decompress(blob_ptrs[idx], blob_lens[idx], dec[idx], cancel_flag);
            if (rc != ZLAF_OK) blob_err.store(rc, std::memory_order_relaxed);
        }
    });
    if (blob_err.load() != ZLAF_OK) return blob_err.load();

    const auto &meta = dec[0];
    size_t tch = static_cast<size_t>(n_blks) * ch;
    if (meta.size() < static_cast<size_t>(n_blks) * 3 + tch * 2) return ZLAF_ERR_CORRUPT;

    size_t mp = 0;
    std::vector<uint16_t> blens(n_blks);
    uint64_t sum_blens = 0;
    for (uint32_t b = 0; b < n_blks; ++b) {
        blens[b] = rd_u16(meta.data() + mp + b * 2);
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
    int ctaps = (crad > 0) ? (2 * crad + 1) : 0;
    if (meta.size() < mp + tself * 2 + hc_sum * ctaps * 2) return ZLAF_ERR_CORRUPT;

    std::vector<int16_t> scfs(tself);
    for (size_t i = 0; i < tself; ++i) scfs[i] = rd_i16(meta.data() + mp + i * 2);
    mp += tself * 2;

    std::vector<int16_t> ccfs(hc_sum * ctaps);
    for (size_t i = 0; i < ccfs.size(); ++i) ccfs[i] = rd_i16(meta.data() + mp + i * 2);

    size_t total_res = static_cast<size_t>(frames) * ch - tself;
    std::vector<int64_t> ares(total_res, 0);

    if (emode == 0) {
        std::vector<uint64_t> zz(total_res, 0);
        size_t ppos = 0;
        for (uint8_t p = 0; p < fbyte; ++p) {
            if (ppos + 4 > blob_lens[3]) return ZLAF_ERR_CORRUPT;
            uint32_t plen = rd_u32(blob_ptrs[3] + ppos); ppos += 4;
            if (ppos + plen > blob_lens[3]) return ZLAF_ERR_CORRUPT;
            std::vector<uint8_t> plane;
            int rc = zlaf::xz_decompress(blob_ptrs[3] + ppos, plen, plane, cancel_flag);
            if (rc != ZLAF_OK) return rc;
            ppos += plen;
            size_t lim = std::min(plane.size(), zz.size());
            for (size_t i = 0; i < lim; ++i) zz[i] |= static_cast<uint64_t>(plane[i]) << (8u * p);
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
                int nr = static_cast<int>(blens[b]) - static_cast<int>(od[static_cast<size_t>(b) * ch + c]);
                if (nr > 0) {
                    int nf = nr / psz;
                    int tl = nr % psz;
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

    size_t warm_elem = (sw <= 3) ? 4 : 8;
    if (dec[2].size() < tself * warm_elem) return ZLAF_ERR_CORRUPT;
    std::vector<int64_t> awarm(tself);
    for (size_t i = 0; i < tself; ++i) {
        awarm[i] = (sw <= 3) ? static_cast<int64_t>(rd_i32(dec[2].data() + i * 4))
                             : rd_i64(dec[2].data() + i * 8);
    }

    size_t pcm_bytes = static_cast<size_t>(frames) * ch * sw;
    out->pcm_data = static_cast<uint8_t *>(std::malloc(std::max<size_t>(1, pcm_bytes)));
    if (!out->pcm_data) return ZLAF_ERR_OOM;
    out->pcm_len = pcm_bytes;

    int rc = fast_decode_v5_all(
        static_cast<int32_t>(n_blks),
        static_cast<int32_t>(ch),
        static_cast<int32_t>(sw),
        static_cast<int32_t>(crad),
        workers,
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
        out->pcm_data
    );
    if (rc != 0) {
        return (rc == -99) ? ZLAF_ERR_CANCELLED : ((rc == -10) ? ZLAF_ERR_OOM : ZLAF_ERR_CORRUPT);
    }
    return ZLAF_OK;
}

} // namespace

extern "C" {

ZLAF_API int fast_decode_leb128(
    const uint8_t *data,
    size_t data_len,
    uint64_t *out,
    size_t count
) {
    size_t pos = 0;
    for (size_t i = 0; i < count; ++i) {
        uint64_t val = 0;
        uint32_t shift = 0;
        for (;;) {
            if (pos >= data_len) return -1;
            uint8_t b = data[pos++];
            val |= (static_cast<uint64_t>(b & 0x7Fu)) << shift;
            if (!(b & 0x80u)) break;
            shift += 7;
            if (shift >= 64) return -2;
        }
        out[i] = val;
    }
    return 0;
}

ZLAF_API int fast_unpack_rice_to_res(
    int emode,
    const uint8_t *q_packed,
    size_t q_packed_len,
    const uint8_t *esc_raw,
    size_t esc_len,
    const uint8_t *rem_raw,
    size_t rem_len,
    const uint16_t *part_lens,
    const uint8_t *all_k,
    size_t n_parts,
    size_t total_res,
    volatile int *cancel_flag,
    int64_t *ares_out
) {
    if (total_res == 0 || n_parts == 0) return 0;
    const size_t min_q_bytes = (emode == 3) ? ((total_res + 3u) >> 2u)
                             : ((emode == 1) ? ((total_res + 1u) >> 1u) : total_res);
    if (q_packed_len < min_q_bytes) return -1;

    const uint64_t ecap = (emode == 3) ? 3ULL : ((emode == 1) ? 15ULL : 255ULL);
    size_t epos = 0, rpos = 0, qpos = 0;

    for (size_t i = 0; i < n_parts; ++i) {
        if ((i & 63u) == 0 && cancel_flag && *cancel_flag) return -99;
        const size_t L = part_lens[i];
        const uint32_t k = all_k[i];
        if (k > 32 || qpos + L > total_res) return -1;

        if (k == 0) {
            for (size_t s = 0; s < L; ++s) {
                size_t idx = qpos + s;
                uint64_t q = read_q_symbol(q_packed, idx, emode);
                if (q == ecap) {
                    uint64_t add = 0; uint32_t sh = 0;
                    for (;;) {
                        if (epos >= esc_len) return -3;
                        uint8_t b = esc_raw[epos++];
                        add |= (static_cast<uint64_t>(b & 0x7Fu)) << sh;
                        if (!(b & 0x80u)) break;
                        sh += 7;
                        if (sh >= 64) return -3;
                    }
                    q += add;
                }
                ares_out[idx] = static_cast<int64_t>(q >> 1) ^ -static_cast<int64_t>(q & 1ULL);
            }
        } else if (k == 8) {
            if (rpos + L > rem_len) return -2;
            const uint8_t *p = rem_raw + rpos;
            for (size_t s = 0; s < L; ++s) {
                size_t idx = qpos + s;
                uint64_t q = read_q_symbol(q_packed, idx, emode);
                if (q == ecap) {
                    uint64_t add = 0; uint32_t sh = 0;
                    for (;;) {
                        if (epos >= esc_len) return -3;
                        uint8_t b = esc_raw[epos++];
                        add |= (static_cast<uint64_t>(b & 0x7Fu)) << sh;
                        if (!(b & 0x80u)) break;
                        sh += 7;
                        if (sh >= 64) return -3;
                    }
                    q += add;
                }
                uint64_t z = (q << 8) | static_cast<uint64_t>(p[s]);
                ares_out[idx] = static_cast<int64_t>(z >> 1) ^ -static_cast<int64_t>(z & 1ULL);
            }
            rpos += L;
        } else if (k == 16) {
            if (rpos + L * 2 > rem_len) return -2;
            const uint8_t *p = rem_raw + rpos;
            for (size_t s = 0; s < L; ++s) {
                size_t idx = qpos + s;
                uint64_t q = read_q_symbol(q_packed, idx, emode);
                if (q == ecap) {
                    uint64_t add = 0; uint32_t sh = 0;
                    for (;;) {
                        if (epos >= esc_len) return -3;
                        uint8_t b = esc_raw[epos++];
                        add |= (static_cast<uint64_t>(b & 0x7Fu)) << sh;
                        if (!(b & 0x80u)) break;
                        sh += 7;
                        if (sh >= 64) return -3;
                    }
                    q += add;
                }
                uint64_t rem = static_cast<uint64_t>(p[2 * s]) | (static_cast<uint64_t>(p[2 * s + 1]) << 8);
                uint64_t z = (q << 16) | rem;
                ares_out[idx] = static_cast<int64_t>(z >> 1) ^ -static_cast<int64_t>(z & 1ULL);
            }
            rpos += L * 2;
        } else {
            size_t nb = (L * static_cast<size_t>(k) + 7u) >> 3u;
            if (rpos + nb > rem_len) return -2;
            const uint8_t *p = rem_raw + rpos;
            uint64_t bitbuf = 0;
            uint32_t bitcnt = 0;
            size_t bpos = 0;
            const uint64_t mask = (1ULL << k) - 1ULL;
            for (size_t s = 0; s < L; ++s) {
                size_t idx = qpos + s;
                uint64_t q = read_q_symbol(q_packed, idx, emode);
                if (q == ecap) {
                    uint64_t add = 0; uint32_t sh = 0;
                    for (;;) {
                        if (epos >= esc_len) return -3;
                        uint8_t b = esc_raw[epos++];
                        add |= (static_cast<uint64_t>(b & 0x7Fu)) << sh;
                        if (!(b & 0x80u)) break;
                        sh += 7;
                        if (sh >= 64) return -3;
                    }
                    q += add;
                }
                while (bitcnt < k && bpos < nb) {
                    bitbuf |= static_cast<uint64_t>(p[bpos++]) << bitcnt;
                    bitcnt += 8;
                }
                uint64_t rem = bitbuf & mask;
                bitbuf >>= k;
                bitcnt -= k;
                uint64_t z = (q << k) | rem;
                ares_out[idx] = static_cast<int64_t>(z >> 1) ^ -static_cast<int64_t>(z & 1ULL);
            }
            rpos += nb;
        }
        qpos += L;
    }
    return 0;
}

ZLAF_API int fast_decode_v5_all(
    int32_t num_blocks,
    int32_t channels,
    int32_t sw,
    int32_t crad,
    int32_t n_threads,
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
    if (num_blocks <= 0 || channels <= 0) return 0;
    const size_t tch = static_cast<size_t>(num_blocks) * static_cast<size_t>(channels);
    const int32_t ctaps = (crad > 0) ? (2 * crad + 1) : 0;

    std::vector<size_t> frame_off(static_cast<size_t>(num_blocks));
    std::vector<size_t> s_off(tch), w_off(tch), r_off(tch);
    std::vector<int64_t> c_off(tch, -1);

    size_t fp = 0, sp = 0, cp = 0, wp = 0;
    for (int32_t b = 0; b < num_blocks; ++b) {
        frame_off[static_cast<size_t>(b)] = fp;
        fp += blens[b];
        for (int32_t c = 0; c < channels; ++c) {
            size_t idx = static_cast<size_t>(b) * static_cast<size_t>(channels) + static_cast<size_t>(c);
            size_t o = od[idx];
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
            size_t idx = static_cast<size_t>(b) * static_cast<size_t>(channels) + static_cast<size_t>(c);
            r_off[idx] = rp;
            rp += static_cast<size_t>(blens[b]) - static_cast<size_t>(od[idx]);
        }
    }

    int32_t workers = std::clamp<int32_t>(n_threads, 1, std::min<int32_t>(64, num_blocks));
    std::atomic<int> status{0};

    zlaf::parallel_for_items(static_cast<size_t>(workers), workers, [&](size_t t) {
        int32_t b_start = static_cast<int32_t>((static_cast<int64_t>(t) * num_blocks) / workers);
        int32_t b_end = static_cast<int32_t>((static_cast<int64_t>(t + 1) * num_blocks) / workers);
        int max_blen = 0;
        for (int32_t b = b_start; b < b_end; ++b) {
            max_blen = std::max<int>(max_blen, blens[b]);
        }
        if (max_blen <= 0) return;

        std::vector<int64_t> res_buf(static_cast<size_t>(max_blen));
        std::vector<int64_t> ch_buf(static_cast<size_t>(channels) * static_cast<size_t>(max_blen));
        std::vector<int64_t> c0_pad(static_cast<size_t>(max_blen + 2 * crad + 4));
        std::vector<int64_t> lms_x(static_cast<size_t>(max_blen + 64));
        std::vector<int8_t> lms_sx(static_cast<size_t>(max_blen + 64));
        int16_t qs_rev[256];

        for (int32_t b = b_start; b < b_end; ++b) {
            if ((cancel_flag && *cancel_flag) || status.load(std::memory_order_relaxed) != 0) {
                if (cancel_flag && *cancel_flag) status.store(-99, std::memory_order_relaxed);
                return;
            }
            const int blen = blens[b];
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
                        case 1: lms_decode_inplace_vec(res_buf.data(), n_res, 16, 10, lms_x.data(), lms_sx.data()); break;
                        case 2: lms_decode_inplace_vec(res_buf.data(), n_res, 16,  8, lms_x.data(), lms_sx.data()); break;
                        case 3: lms_decode_inplace_vec(res_buf.data(), n_res, 32,  9, lms_x.data(), lms_sx.data()); break;
                        case 4: lms_decode_inplace_vec(res_buf.data(), n_res, 64, 10, lms_x.data(), lms_sx.data()); break;
                        case 5: lms_decode_inplace_vec(res_buf.data(), n_res, 64,  8, lms_x.data(), lms_sx.data()); break;
                        case 6:
                            lms_decode_inplace_vec(res_buf.data(), n_res, 64, 10, lms_x.data(), lms_sx.data());
                            lms_decode_inplace_vec(res_buf.data(), n_res, 16, 10, lms_x.data(), lms_sx.data());
                            break;
                        case 7:
                            lms_decode_inplace_vec(res_buf.data(), n_res, 64,  9, lms_x.data(), lms_sx.data());
                            lms_decode_inplace_vec(res_buf.data(), n_res, 16,  8, lms_x.data(), lms_sx.data());
                            break;
                        default: break;
                    }
                }

                if (o > 0) {
                    std::memcpy(x, awarm + w_off[idx], static_cast<size_t>(o) * sizeof(int64_t));
                    const int16_t *qs = scfs + s_off[idx];
                    for (int k = 0; k < o; ++k) qs_rev[k] = qs[o - 1 - k];
                }

                const int64_t co = c_off[idx];
                if (c == 1 && co >= 0 && ctaps > 0) {
                    const int16_t *qc = ccfs + static_cast<size_t>(co);
                    std::memset(c0_pad.data(), 0, static_cast<size_t>(crad) * sizeof(int64_t));
                    std::memcpy(c0_pad.data() + crad, ch_buf.data(), static_cast<size_t>(blen) * sizeof(int64_t));
                    std::memset(c0_pad.data() + crad + blen, 0, static_cast<size_t>(crad) * sizeof(int64_t));

                    if (o > 0) {
                        for (int ti = o; ti < blen; ++ti) {
                            int64_t acc = 0;
                            const int64_t *xp = x + (ti - o);
                            for (int j = 0; j < o; ++j) acc += static_cast<int64_t>(qs_rev[j]) * xp[j];
                            const int64_t *cp_ptr = c0_pad.data() + ti;
                            for (int j = 0; j < ctaps; ++j) acc += static_cast<int64_t>(qc[j]) * cp_ptr[j];
                            x[ti] = res_buf[static_cast<size_t>(ti - o)] + (acc >> shift);
                        }
                    } else {
                        for (int ti = 0; ti < blen; ++ti) {
                            int64_t acc = 0;
                            const int64_t *cp_ptr = c0_pad.data() + ti;
                            for (int j = 0; j < ctaps; ++j) acc += static_cast<int64_t>(qc[j]) * cp_ptr[j];
                            x[ti] = res_buf[static_cast<size_t>(ti)] + (acc >> shift);
                        }
                    }
                } else if (o > 0) {
                    for (int ti = o; ti < blen; ++ti) {
                        int64_t acc = 0;
                        const int64_t *xp = x + (ti - o);
                        for (int j = 0; j < o; ++j) acc += static_cast<int64_t>(qs_rev[j]) * xp[j];
                        x[ti] = res_buf[static_cast<size_t>(ti - o)] + (acc >> shift);
                    }
                } else if (n_res > 0) {
                    std::memcpy(x, res_buf.data(), static_cast<size_t>(blen) * sizeof(int64_t));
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
    });

    return status.load();
}

ZLAF_API int zlaf_probe_buffer(
    const uint8_t *data,
    size_t len,
    int include_artwork,
    zlaf_probe_info_t *out_info
) {
    if (!data || !out_info) return ZLAF_ERR_INVALID_ARG;
    std::memset(out_info, 0, sizeof(*out_info));
    if (len < 22 || std::memcmp(data, MAGIC_PREFIX, 5) != 0) return ZLAF_ERR_CORRUPT;

    int ver = data[5];
    if (ver < 1 || ver > 5) return ZLAF_ERR_UNSUPPORTED;

    out_info->version = ver;
    out_info->channels = rd_u16(data + 6);
    out_info->sample_width = rd_u16(data + 8);
    out_info->sample_rate = rd_u32(data + 10);
    out_info->num_frames = rd_u64(data + 14);
    if (out_info->channels == 0 || out_info->sample_width < 1 || out_info->sample_width > 4 || out_info->sample_rate == 0) {
        return ZLAF_ERR_CORRUPT;
    }
    out_info->duration_sec = static_cast<double>(out_info->num_frames) / static_cast<double>(out_info->sample_rate);

    if (ver == 5) {
        if (len < 40) return ZLAF_ERR_CORRUPT;
        out_info->num_blocks = rd_u32(data + 22);
        out_info->part_size = rd_u16(data + 26);
        out_info->entropy_mode = data[28];
        out_info->cross_radius = data[29];
        out_info->flags_byte = data[30];
        uint32_t tlen = rd_u32(data + 32);
        uint32_t alen = rd_u32(data + 36);
        if (40ULL + tlen + alen > len) return ZLAF_ERR_CORRUPT;

        if (tlen > 0) {
            out_info->tags_json = static_cast<char *>(std::malloc(static_cast<size_t>(tlen) + 1));
            if (!out_info->tags_json) return ZLAF_ERR_OOM;
            std::memcpy(out_info->tags_json, data + 40, tlen);
            out_info->tags_json[tlen] = '\0';
            out_info->tags_json_len = tlen;

            zlaf::TagMap tmap;
            if (zlaf::parse_flat_json_object(std::string_view(out_info->tags_json, tlen), tmap)) {
                std::string bid, mlbl;
                if (zlaf::resolve_stored_v6_provenance(tmap, bid, mlbl)) {
                    copy_cstr_trunc(out_info->encoder_generation, sizeof(out_info->encoder_generation), "V6");
                    copy_cstr_trunc(out_info->encoder_backend, sizeof(out_info->encoder_backend), bid);
                    copy_cstr_trunc(out_info->encoder_mode, sizeof(out_info->encoder_mode), mlbl);
                }
            }
        }
        if (include_artwork && alen > 0) {
            std::vector<uint8_t> art;
            int rc = decompress_7zart(data + 40 + tlen, alen, art);
            if (rc != ZLAF_OK) {
                zlaf_free_probe_info(out_info);
                return rc;
            }
            if (!art.empty()) {
                out_info->artwork_data = static_cast<uint8_t *>(std::malloc(art.size()));
                if (!out_info->artwork_data) {
                    zlaf_free_probe_info(out_info);
                    return ZLAF_ERR_OOM;
                }
                std::memcpy(out_info->artwork_data, art.data(), art.size());
                out_info->artwork_len = art.size();
                auto mime = zlaf::detect_image_mime(art.data(), art.size());
                copy_cstr_trunc(out_info->artwork_mime, sizeof(out_info->artwork_mime), mime);
            }
        }
    }
    return ZLAF_OK;
}

ZLAF_API int zlaf_probe_file(
    const char *utf8_path,
    int include_artwork,
    zlaf_probe_info_t *out_info
) {
    if (!utf8_path || !out_info) return ZLAF_ERR_INVALID_ARG;
    std::vector<uint8_t> raw;
    if (!zlaf::read_file_bytes(zlaf::path_from_utf8(utf8_path), raw)) return ZLAF_ERR_IO;
    return zlaf_probe_buffer(raw.data(), raw.size(), include_artwork, out_info);
}

ZLAF_API int zlaf_decode_to_pcm_buffer(
    const uint8_t *data,
    size_t len,
    int32_t n_threads,
    volatile int *cancel_flag,
    zlaf_decoded_audio_t *out_decoded
) {
    if (!data || !out_decoded) return ZLAF_ERR_INVALID_ARG;
    std::memset(out_decoded, 0, sizeof(*out_decoded));
    if (cancel_flag && *cancel_flag) return ZLAF_ERR_CANCELLED;

    int rc = zlaf_probe_buffer(data, len, 1, &out_decoded->info);
    if (rc != ZLAF_OK) return rc;

    switch (out_decoded->info.version) {
        case 1: rc = decode_v1(data, len, cancel_flag, out_decoded); break;
        case 2: rc = decode_v2(data, len, cancel_flag, out_decoded); break;
        case 3: rc = decode_v3_v4(3, data, len, cancel_flag, out_decoded); break;
        case 4: rc = decode_v3_v4(4, data, len, cancel_flag, out_decoded); break;
        case 5: rc = decode_v5(data, len, n_threads, cancel_flag, out_decoded); break;
        default: rc = ZLAF_ERR_UNSUPPORTED; break;
    }
    if (rc != ZLAF_OK) {
        zlaf_free_decoded_audio(out_decoded);
        return rc;
    }

    auto hex = zlaf::Sha256::hex_of(out_decoded->pcm_data, out_decoded->pcm_len);
    copy_cstr_trunc(out_decoded->pcm_sha256, sizeof(out_decoded->pcm_sha256), hex);
    return ZLAF_OK;
}

ZLAF_API int zlaf_decode_file_to_pcm(
    const char *utf8_path,
    int32_t n_threads,
    volatile int *cancel_flag,
    zlaf_decoded_audio_t *out_decoded
) {
    if (!utf8_path || !out_decoded) return ZLAF_ERR_INVALID_ARG;
    std::vector<uint8_t> raw;
    if (!zlaf::read_file_bytes(zlaf::path_from_utf8(utf8_path), raw)) return ZLAF_ERR_IO;
    return zlaf_decode_to_pcm_buffer(raw.data(), raw.size(), n_threads, cancel_flag, out_decoded);
}

ZLAF_API int zlaf_decode_file_to_wav(
    const char *utf8_in_path,
    const char *utf8_out_wav_path,
    int32_t n_threads,
    volatile int *cancel_flag
) {
    if (!utf8_in_path || !utf8_out_wav_path) return ZLAF_ERR_INVALID_ARG;
    zlaf_decoded_audio_t dec{};
    int rc = zlaf_decode_file_to_pcm(utf8_in_path, n_threads, cancel_flag, &dec);
    if (rc != ZLAF_OK) return rc;
    rc = zlaf::write_riff_wav_pcm(
        zlaf::path_from_utf8(utf8_out_wav_path),
        dec.info.channels,
        dec.info.sample_width,
        dec.info.sample_rate,
        dec.pcm_data,
        dec.pcm_len
    );
    zlaf_free_decoded_audio(&dec);
    return rc;
}

ZLAF_API int zlaf_update_v5_metadata_buffer(
    const uint8_t *in_bytes,
    size_t in_len,
    const char *new_tags_json,
    const uint8_t *new_artwork,
    size_t new_artwork_len,
    int remove_artwork,
    uint8_t **out_bytes,
    size_t *out_len
) {
    if (!in_bytes || !out_bytes || !out_len) return ZLAF_ERR_INVALID_ARG;
    *out_bytes = nullptr;
    *out_len = 0;
    if (in_len < 40 + 24 || std::memcmp(in_bytes, "7ZLAF\x05", 6) != 0) {
        return ZLAF_ERR_UNSUPPORTED;
    }
    uint32_t old_tlen = rd_u32(in_bytes + 32);
    uint32_t old_alen = rd_u32(in_bytes + 36);
    if (40ULL + old_tlen + old_alen + 24 > in_len) return ZLAF_ERR_CORRUPT;

    zlaf::TagMap existing_tags;
    if (old_tlen > 0) {
        std::string_view old_sv(reinterpret_cast<const char *>(in_bytes + 40), old_tlen);
        if (!zlaf::parse_flat_json_object(old_sv, existing_tags)) return ZLAF_ERR_CORRUPT;
    }

    zlaf::TagMap merged_tags = existing_tags;
    if (new_tags_json) {
        zlaf::TagMap updated;
        if (!zlaf::parse_flat_json_object(new_tags_json, updated)) return ZLAF_ERR_INVALID_ARG;
        merged_tags = zlaf::preserve_existing_v6_provenance_tags(existing_tags, updated);
    }

    std::vector<uint8_t> stored_art;
    if (remove_artwork) {
        merged_tags.erase("art_mime");
        merged_tags.erase("art_codec");
        merged_tags.erase("art_orig_bytes");
    } else if (new_artwork && new_artwork_len > 0) {
        std::vector<uint8_t> raw_art;
        int rc = decompress_7zart(new_artwork, new_artwork_len, raw_art);
        if (rc != ZLAF_OK) return rc;
        auto mime = zlaf::detect_image_mime(raw_art.data(), raw_art.size());
        std::vector<uint8_t> xz_art;
        rc = zlaf::xz_compress_bounded(raw_art.data(), raw_art.size(), 6, 128, 0, 1024 * 1024, 0, 0, 0, 0, xz_art);
        if (rc == ZLAF_OK && 6 + xz_art.size() < raw_art.size()) {
            stored_art.insert(stored_art.end(), ART_MAGIC_LZMA, ART_MAGIC_LZMA + 6);
            stored_art.insert(stored_art.end(), xz_art.begin(), xz_art.end());
            merged_tags["art_codec"] = "7ZART-LZMA2";
        } else {
            stored_art = raw_art;
            merged_tags["art_codec"] = "Raw";
        }
        merged_tags["art_mime"] = mime;
        merged_tags["art_orig_bytes"] = std::to_string(raw_art.size());
    } else {
        stored_art.assign(in_bytes + 40 + old_tlen, in_bytes + 40 + old_tlen + old_alen);
    }

    std::string tag_str = zlaf::serialize_flat_json_object(merged_tags);
    const uint8_t *audio_payload = in_bytes + 40 + old_tlen + old_alen;
    size_t audio_payload_len = in_len - (40 + old_tlen + old_alen);

    size_t total_sz = 40 + tag_str.size() + stored_art.size() + audio_payload_len;
    uint8_t *buf = static_cast<uint8_t *>(std::malloc(total_sz));
    if (!buf) return ZLAF_ERR_OOM;

    std::memcpy(buf, in_bytes, 32);
    uint32_t new_tlen = static_cast<uint32_t>(tag_str.size());
    uint32_t new_alen = static_cast<uint32_t>(stored_art.size());
    buf[32] = static_cast<uint8_t>(new_tlen & 0xFFu);
    buf[33] = static_cast<uint8_t>((new_tlen >> 8) & 0xFFu);
    buf[34] = static_cast<uint8_t>((new_tlen >> 16) & 0xFFu);
    buf[35] = static_cast<uint8_t>((new_tlen >> 24) & 0xFFu);
    buf[36] = static_cast<uint8_t>(new_alen & 0xFFu);
    buf[37] = static_cast<uint8_t>((new_alen >> 8) & 0xFFu);
    buf[38] = static_cast<uint8_t>((new_alen >> 16) & 0xFFu);
    buf[39] = static_cast<uint8_t>((new_alen >> 24) & 0xFFu);

    if (new_tlen > 0) std::memcpy(buf + 40, tag_str.data(), new_tlen);
    if (new_alen > 0) std::memcpy(buf + 40 + new_tlen, stored_art.data(), new_alen);
    std::memcpy(buf + 40 + new_tlen + new_alen, audio_payload, audio_payload_len);

    *out_bytes = buf;
    *out_len = total_sz;
    return ZLAF_OK;
}

ZLAF_API int zlaf_update_v5_metadata_file(
    const char *utf8_in_path,
    const char *utf8_out_path,
    int overwrite,
    const char *new_tags_json,
    const uint8_t *new_artwork,
    size_t new_artwork_len,
    int remove_artwork
) {
    if (!utf8_in_path || !utf8_out_path) return ZLAF_ERR_INVALID_ARG;
    std::vector<uint8_t> raw;
    if (!zlaf::read_file_bytes(zlaf::path_from_utf8(utf8_in_path), raw)) return ZLAF_ERR_IO;

    uint8_t *updated = nullptr;
    size_t updated_len = 0;
    int rc = zlaf_update_v5_metadata_buffer(
        raw.data(), raw.size(),
        new_tags_json,
        new_artwork, new_artwork_len,
        remove_artwork,
        &updated, &updated_len
    );
    if (rc != ZLAF_OK) return rc;

    int io_err = ZLAF_OK;
    bool ok = zlaf::write_file_bytes_atomic(
        zlaf::path_from_utf8(utf8_out_path),
        updated, updated_len,
        overwrite != 0,
        io_err
    );
    zlaf_free_buffer(updated);
    return ok ? ZLAF_OK : io_err;
}

} // extern "C"
