#include "zlaf/zlaf_core.h"
#include "zlaf/zlaf_v7.h"

#include "sha256.hpp"
#include "thread_pool.hpp"
#include "wav_io.hpp"
#include "xz_codec.hpp"
#include "zlaf_json.hpp"
#include "zlaf_v7_codec.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <limits>
#include <map>
#include <new>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace {

constexpr uint8_t MAGIC_PREFIX[5] = {'7', 'Z', 'L', 'A', 'F'};
constexpr uint8_t ART_MAGIC_LZMA[6] = {'7', 'Z', 'A', 'R', 'T', 0x01};
constexpr uint8_t ART_MAGIC_PLANAR[6] = {'7', 'Z', 'A', 'R', 'T', 0x02};
constexpr uint8_t ART_MAGIC_JPEG[6] = {'7', 'Z', 'A', 'R', 'T', 0x03};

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

inline bool checked_mul_size(uint64_t a, uint64_t b, size_t &out) noexcept {
    if (a == 0 || b == 0) {
        out = 0;
        return true;
    }
    const uint64_t max_sz = static_cast<uint64_t>(std::numeric_limits<size_t>::max());
    if (a > max_sz || b > max_sz || a > max_sz / b) {
        out = 0;
        return false;
    }
    out = static_cast<size_t>(a * b);
    return true;
}

inline bool checked_mul3_size(uint64_t a, uint64_t b, uint64_t c, size_t &out) noexcept {
    size_t ab = 0;
    if (!checked_mul_size(a, b, ab)) {
        out = 0;
        return false;
    }
    return checked_mul_size(static_cast<uint64_t>(ab), c, out);
}

/* Phase 2 v8 disambiguation: BOTH the album container (v6 layout, 64-byte
 * header) and the single-track container (v5 layout, 40-byte header) carry
 * magic 7ZLAF\x08. The album layout stores audio_offset == 64 (u64 LE) at
 * header offset 8; the single-track layout stores sample_width (1..4) there,
 * so rd_u64(data+8) == 64 is impossible for a single-track v8 file. */
bool is_v8_album_layout(const uint8_t *data, size_t len) noexcept {
    return len >= 16 && rd_u64(data + 8) == 64ull && rd_u64(data + 16) > 64ull;
}

inline bool checked_add_size(size_t a, size_t b, size_t &out) noexcept {
    if (a > std::numeric_limits<size_t>::max() - b) {
        out = 0;
        return false;
    }
    out = a + b;
    return true;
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
        return zlaf::xz_decompress(
            stored + 6,
            stored_len - 6,
            out,
            cancel_flag,
            zlaf::kArtXzMemLimitBytes,
            zlaf::kArtXzMaxOutputBytes
        );
    }
    if (stored_len >= 16 && std::memcmp(stored, ART_MAGIC_PLANAR, 6) == 0) {
        uint32_t w = rd_u32(stored + 6);
        uint32_t h = rd_u32(stored + 10);
        uint8_t ch = stored[14];
        uint8_t flags = stored[15];
        if (w == 0 || h == 0 || ch == 0 || ch > 4 || static_cast<uint64_t>(w) * h > 32000000ULL) {
            return ZLAF_ERR_CORRUPT;
        }
        size_t plane_sz = static_cast<size_t>(w) * h;
        const size_t max_planar_bytes = std::min<size_t>(zlaf::kArtXzMaxOutputBytes, plane_sz * ch + 4096u);
        std::vector<uint8_t> raw;
        int rc = zlaf::xz_decompress(
            stored + 16,
            stored_len - 16,
            raw,
            cancel_flag,
            zlaf::kArtXzMemLimitBytes,
            max_planar_bytes
        );
        if (rc != ZLAF_OK) return rc;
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
                uint8_t g = planes[0][i];
                uint8_t r = static_cast<uint8_t>(planes[1][i] + g);
                uint8_t b = static_cast<uint8_t>(planes[2][i] + g);
                planes[0][i] = r;
                planes[1][i] = g;
                planes[2][i] = b;
            }
        }
        out = encode_stored_png(w, h, ch, planes);
        return ZLAF_OK;
    }
    if (stored_len >= 7 + 24 && std::memcmp(stored, ART_MAGIC_JPEG, 6) == 0) {
        /* 7ZART v3: Bit-exact lossless JPEG (Baseline SOF0 & Progressive SOF2) entropy-to-LZMA2 restoration */
        uint8_t flags = stored[6];
        size_t pos = 7;
        const uint8_t *bptrs[6]{};
        uint32_t blens[6]{};
        for (int i = 0; i < 6; ++i) {
            if (pos + 4 > stored_len) return ZLAF_ERR_CORRUPT;
            blens[i] = rd_u32(stored + pos);
            pos += 4;
            if (pos + blens[i] > stored_len) return ZLAF_ERR_CORRUPT;
            bptrs[i] = stored + pos;
            pos += blens[i];
        }

        std::vector<uint8_t> meta_raw, dc_raw, ac_raw, sign_raw, mag_raw, misc_raw;
        size_t rem_art_budget = zlaf::kArtXzMaxOutputBytes;
        auto dec_opt = [&](const uint8_t *p, uint32_t l, bool is_xz, std::vector<uint8_t> &dst) -> int {
            dst.clear();
            if (l == 0) return ZLAF_OK;
            if (is_xz) {
                int xrc = zlaf::xz_decompress(p, l, dst, cancel_flag, zlaf::kArtXzMemLimitBytes, rem_art_budget);
                if (xrc != ZLAF_OK) return xrc;
            } else {
                if (l > rem_art_budget) return ZLAF_ERR_CORRUPT;
                dst.assign(p, p + l);
            }
            rem_art_budget -= dst.size();
            return ZLAF_OK;
        };
        int rc = dec_opt(bptrs[0], blens[0], true, meta_raw);
        if (rc != ZLAF_OK) return rc;
        rc = dec_opt(bptrs[1], blens[1], true, dc_raw);
        if (rc != ZLAF_OK) return rc;
        rc = dec_opt(bptrs[2], blens[2], true, ac_raw);
        if (rc != ZLAF_OK) return rc;
        rc = dec_opt(bptrs[3], blens[3], (flags & 1u) != 0, sign_raw);
        if (rc != ZLAF_OK) return rc;
        rc = dec_opt(bptrs[4], blens[4], (flags & 2u) != 0, mag_raw);
        if (rc != ZLAF_OK) return rc;
        rc = dec_opt(bptrs[5], blens[5], (flags & 4u) != 0, misc_raw);
        if (rc != ZLAF_OK) return rc;

        struct JpegSeg {
            uint8_t stype = 0;
            const uint8_t *raw = nullptr;
            uint32_t raw_len = 0;
            const uint8_t *pads = nullptr;
            const uint8_t *rsts = nullptr;
            uint16_t niv = 0;
        };
        if (meta_raw.size() < 2) return ZLAF_ERR_CORRUPT;
        size_t mp = 0;
        uint16_t n_segs = rd_u16(meta_raw.data());
        mp += 2;
        std::vector<JpegSeg> segments;
        segments.reserve(n_segs);
        for (uint16_t si = 0; si < n_segs; ++si) {
            if (mp >= meta_raw.size()) return ZLAF_ERR_CORRUPT;
            uint8_t stype = meta_raw[mp++];
            if (stype == 0) {
                if (mp + 4 > meta_raw.size()) return ZLAF_ERR_CORRUPT;
                uint32_t slen = rd_u32(meta_raw.data() + mp);
                mp += 4;
                if (mp + slen > meta_raw.size()) return ZLAF_ERR_CORRUPT;
                segments.push_back(JpegSeg{0, meta_raw.data() + mp, slen, nullptr, nullptr, 0});
                mp += slen;
            } else {
                if (mp + 2 > meta_raw.size()) return ZLAF_ERR_CORRUPT;
                uint16_t niv = rd_u16(meta_raw.data() + mp);
                mp += 2;
                if (mp + static_cast<size_t>(niv) * 2 > meta_raw.size()) return ZLAF_ERR_CORRUPT;
                segments.push_back(JpegSeg{1, nullptr, 0, meta_raw.data() + mp, meta_raw.data() + mp + niv, niv});
                mp += static_cast<size_t>(niv) * 2;
            }
        }

        struct ByteSpan { const uint8_t *p = nullptr; size_t len = 0; size_t cur = 0; };
        auto unpack_streams = [](const std::vector<uint8_t> &src, std::vector<ByteSpan> &dst) -> bool {
            size_t p = 0;
            while (p < src.size()) {
                if (p + 4 > src.size()) return false;
                uint32_t l = rd_u32(src.data() + p);
                p += 4;
                if (p + l > src.size()) return false;
                dst.push_back(ByteSpan{src.data() + p, l, 0});
                p += l;
            }
            return true;
        };
        std::vector<ByteSpan> dc_streams, ac_streams;
        if (!unpack_streams(dc_raw, dc_streams) || !unpack_streams(ac_raw, ac_streams)) {
            return ZLAF_ERR_CORRUPT;
        }

        struct BitReader {
            const uint8_t *data = nullptr;
            size_t n = 0, pos = 0;
            uint32_t buf = 0;
            int cnt = 0;
            bool ok = true;
            uint32_t read_bits(int k) noexcept {
                if (k <= 0) return 0;
                while (cnt < k && pos < n) {
                    buf = (buf << 8) | data[pos++];
                    cnt += 8;
                }
                if (cnt < k) { ok = false; return 0; }
                cnt -= k;
                uint32_t mask = (1u << k) - 1u;
                uint32_t val = (buf >> cnt) & mask;
                buf &= (cnt > 0) ? ((1u << cnt) - 1u) : 0u;
                return val;
            }
        };
        struct EcsWriter {
            std::vector<uint8_t> buf_out;
            uint32_t bit_buf = 0;
            int bit_cnt = 0;
            void write_bits(uint32_t val, int k) {
                if (k <= 0) return;
                uint32_t mask = (k >= 32) ? 0xFFFFFFFFu : ((1u << k) - 1u);
                bit_buf = (bit_buf << k) | (val & mask);
                bit_cnt += k;
                while (bit_cnt >= 8) {
                    bit_cnt -= 8;
                    uint8_t b = static_cast<uint8_t>((bit_buf >> bit_cnt) & 0xFFu);
                    buf_out.push_back(b);
                    if (b == 0xFFu) buf_out.push_back(0x00u);
                }
                bit_buf &= (bit_cnt > 0) ? ((1u << bit_cnt) - 1u) : 0u;
            }
            void finish_interval(uint8_t pad_val, uint8_t rst_marker) {
                if (bit_cnt > 0) write_bits(pad_val, 8 - bit_cnt);
                if (rst_marker != 0) {
                    buf_out.push_back(0xFFu);
                    buf_out.push_back(rst_marker);
                }
            }
        };

        BitReader sign_r{sign_raw.data(), sign_raw.size()};
        BitReader mag_r{mag_raw.data(), mag_raw.size()};
        BitReader misc_r{misc_raw.data(), misc_raw.size()};

        struct SofComp { uint8_t cid = 0; int hs = 1, vs = 1; };
        struct SofInfo {
            bool valid = false;
            bool prog = false;
            int w = 0, h = 0, max_h = 1, max_v = 1;
            std::vector<SofComp> comps;
        } sof;

        struct SosComp { int c_idx = 0, hs = 1, vs = 1, td = 0, ta = 0; };
        struct SosInfo {
            bool valid = false;
            std::vector<SosComp> comps;
            int ss = 0, se = 0, ah = 0, al = 0;
        } sos;

        struct HuffCode { uint16_t code = 0; uint8_t len = 0; };
        std::array<std::array<HuffCode, 256>, 8> dht{}; /* index = (tc << 2) | th */
        std::array<bool, 8> dht_valid{};
        int dri = 0;
        std::vector<std::vector<uint8_t>> nz_maps;

        out.reserve(stored_len * 2);
        for (const auto &seg : segments) {
            if (seg.stype == 0) {
                out.insert(out.end(), seg.raw, seg.raw + seg.raw_len);
                if (seg.raw_len >= 4 && seg.raw[0] == 0xFFu) {
                    size_t q = 1;
                    while (q < seg.raw_len && seg.raw[q] == 0xFFu) ++q;
                    if (q < seg.raw_len) {
                        uint8_t marker = seg.raw[q];
                        const uint8_t *pl = (q + 3 <= seg.raw_len) ? (seg.raw + q + 3) : nullptr;
                        size_t plen = (q + 3 <= seg.raw_len) ? (seg.raw_len - (q + 3)) : 0;
                        if ((marker == 0xC0u || marker == 0xC2u) && pl && plen >= 6) {
                            if (pl[0] != 8) return ZLAF_ERR_CORRUPT;
                            sof.prog = (marker == 0xC2u);
                            sof.h = (static_cast<int>(pl[1]) << 8) | pl[2];
                            sof.w = (static_cast<int>(pl[3]) << 8) | pl[4];
                            if (sof.w <= 0 || sof.h <= 0 ||
                                static_cast<uint64_t>(sof.w) * static_cast<uint64_t>(sof.h) > 32000000ULL) {
                                return ZLAF_ERR_CORRUPT;
                            }
                            int nc = pl[5];
                            if (nc < 1 || nc > 4 || plen < static_cast<size_t>(6 + 3 * nc)) return ZLAF_ERR_CORRUPT;
                            sof.comps.clear();
                            sof.max_h = 1;
                            sof.max_v = 1;
                            for (int i = 0; i < nc; ++i) {
                                uint8_t cid = pl[6 + 3 * i];
                                int hs = pl[7 + 3 * i] >> 4;
                                int vs = pl[7 + 3 * i] & 0x0F;
                                if (hs < 1 || hs > 4 || vs < 1 || vs > 4) return ZLAF_ERR_CORRUPT;
                                sof.max_h = std::max(sof.max_h, hs);
                                sof.max_v = std::max(sof.max_v, vs);
                                sof.comps.push_back(SofComp{cid, hs, vs});
                            }
                            sof.valid = true;
                            nz_maps.clear();
                            if (sof.prog) {
                                for (const auto &c : sof.comps) {
                                    uint64_t cw = (static_cast<uint64_t>(sof.w) * static_cast<uint64_t>(c.hs) + static_cast<uint64_t>(sof.max_h) - 1ULL) / static_cast<uint64_t>(sof.max_h);
                                    uint64_t ch_dim = (static_cast<uint64_t>(sof.h) * static_cast<uint64_t>(c.vs) + static_cast<uint64_t>(sof.max_v) - 1ULL) / static_cast<uint64_t>(sof.max_v);
                                    uint64_t nzb64 = ((cw + 7ULL) / 8ULL) * ((ch_dim + 7ULL) / 8ULL) * 64ULL;
                                    if (nzb64 > (256ULL * 1024ULL * 1024ULL)) return ZLAF_ERR_CORRUPT;
                                    nz_maps.emplace_back(static_cast<size_t>(nzb64), uint8_t{0});
                                }
                            }
                        } else if (marker == 0xC4u && pl) {
                            size_t hp = 0;
                            while (hp < plen) {
                                if (hp + 17 > plen) return ZLAF_ERR_CORRUPT;
                                int tc = (pl[hp] >> 4) & 1;
                                int th = pl[hp] & 3;
                                const uint8_t *counts = pl + hp + 1;
                                hp += 17;
                                size_t tot = 0;
                                for (int i = 0; i < 16; ++i) tot += counts[i];
                                if (hp + tot > plen) return ZLAF_ERR_CORRUPT;
                                const uint8_t *syms = pl + hp;
                                hp += tot;
                                auto &tbl = dht[static_cast<size_t>((tc << 2) | th)];
                                tbl.fill(HuffCode{0, 0});
                                uint16_t code = 0;
                                size_t s_idx = 0;
                                for (uint8_t blen = 1; blen <= 16; ++blen) {
                                    for (uint8_t ci = 0; ci < counts[blen - 1]; ++ci) {
                                        tbl[syms[s_idx++]] = HuffCode{code, blen};
                                        ++code;
                                    }
                                    code = static_cast<uint16_t>(code << 1);
                                }
                                dht_valid[static_cast<size_t>((tc << 2) | th)] = true;
                            }
                        } else if (marker == 0xDDu && pl && plen >= 2) {
                            dri = (static_cast<int>(pl[0]) << 8) | pl[1];
                        } else if (marker == 0xDAu && pl && sof.valid && plen >= 1) {
                            int ns = pl[0];
                            if (ns < 1 || plen != static_cast<size_t>(1 + 2 * ns + 3)) return ZLAF_ERR_CORRUPT;
                            sos.comps.clear();
                            for (int j = 0; j < ns; ++j) {
                                uint8_t cid = pl[1 + 2 * j];
                                uint8_t tdta = pl[2 + 2 * j];
                                int found_idx = -1;
                                for (size_t ci = 0; ci < sof.comps.size(); ++ci) {
                                    if (sof.comps[ci].cid == cid) { found_idx = static_cast<int>(ci); break; }
                                }
                                if (found_idx < 0 || (tdta >> 4) > 3 || (tdta & 0x0F) > 3) return ZLAF_ERR_CORRUPT;
                                sos.comps.push_back(SosComp{
                                    found_idx,
                                    sof.comps[static_cast<size_t>(found_idx)].hs,
                                    sof.comps[static_cast<size_t>(found_idx)].vs,
                                    tdta >> 4,
                                    tdta & 0x0F
                                });
                            }
                            sos.ss = pl[1 + 2 * ns];
                            sos.se = pl[2 + 2 * ns];
                            sos.ah = pl[3 + 2 * ns] >> 4;
                            sos.al = pl[3 + 2 * ns] & 0x0F;
                            sos.valid = true;
                        }
                    }
                }
                continue;
            }

            if (!sof.valid || !sos.valid || seg.niv == 0) return ZLAF_ERR_CORRUPT;
            struct BlockSpec { int c_idx, td, ta; };
            std::vector<BlockSpec> mcu_blocks;
            int total_mcus = 0;
            if (sos.comps.size() > 1) {
                int mcu_cols = (sof.w + 8 * sof.max_h - 1) / (8 * sof.max_h);
                int mcu_rows = (sof.h + 8 * sof.max_v - 1) / (8 * sof.max_v);
                total_mcus = mcu_cols * mcu_rows;
                for (const auto &sc : sos.comps) {
                    for (int r = 0; r < sc.hs * sc.vs; ++r) {
                        mcu_blocks.push_back(BlockSpec{sc.c_idx, sc.td, sc.ta});
                    }
                }
            } else {
                const auto &sc = sos.comps[0];
                int cw = (sof.w * sc.hs + sof.max_h - 1) / sof.max_h;
                int ch_dim = (sof.h * sc.vs + sof.max_v - 1) / sof.max_v;
                total_mcus = ((cw + 7) / 8) * ((ch_dim + 7) / 8);
                mcu_blocks.push_back(BlockSpec{sc.c_idx, sc.td, sc.ta});
            }

            EcsWriter ew;
            size_t iv_idx = 0;
            int eobrun = 0;
            const int ss = sos.ss, se = sos.se, ah = sos.ah;
            if (ss < 0 || se >= 64 || ss > se) return ZLAF_ERR_CORRUPT;

            auto write_coef_mag = [&](int s) {
                uint32_t sign = sign_r.read_bits(1);
                if (s == 1) {
                    ew.write_bits(sign, 1);
                } else {
                    uint32_t mask = (1u << (s - 1)) - 1u;
                    uint32_t mag = mag_r.read_bits(s - 1);
                    if (sign == 0) mag ^= mask;
                    ew.write_bits((sign << (s - 1)) | mag, s);
                }
            };

            for (int mcu_i = 0; mcu_i < total_mcus; ++mcu_i) {
                if (!sof.prog) {
                    for (const auto &blk : mcu_blocks) {
                        size_t dc_ti = static_cast<size_t>(blk.td);
                        size_t ac_ti = static_cast<size_t>(4 | blk.ta);
                        if (!dht_valid[dc_ti] || !dht_valid[ac_ti]) return ZLAF_ERR_CORRUPT;
                        if (static_cast<size_t>(blk.c_idx) >= dc_streams.size() ||
                            static_cast<size_t>(blk.c_idx) >= ac_streams.size()) return ZLAF_ERR_CORRUPT;
                        auto &dcs = dc_streams[static_cast<size_t>(blk.c_idx)];
                        auto &acs = ac_streams[static_cast<size_t>(blk.c_idx)];
                        if (dcs.cur >= dcs.len) return ZLAF_ERR_CORRUPT;
                        uint8_t s = dcs.p[dcs.cur++];
                        if (s > 15) return ZLAF_ERR_CORRUPT;
                        const auto &dc_hc = dht[dc_ti][s];
                        if (dc_hc.len == 0) return ZLAF_ERR_CORRUPT;
                        ew.write_bits(dc_hc.code, dc_hc.len);
                        if (s > 0) write_coef_mag(s);

                        int k = 1;
                        while (k < 64) {
                            if (acs.cur >= acs.len) return ZLAF_ERR_CORRUPT;
                            uint8_t rs = acs.p[acs.cur++];
                            const auto &ac_hc = dht[ac_ti][rs];
                            if (ac_hc.len == 0) return ZLAF_ERR_CORRUPT;
                            ew.write_bits(ac_hc.code, ac_hc.len);
                            if (rs == 0) break;
                            int r = rs >> 4;
                            int as = rs & 0x0F;
                            if (as == 0) {
                                k += 16;
                            } else {
                                write_coef_mag(as);
                                k += r + 1;
                            }
                        }
                    }
                } else if (ss == 0 && se == 0) {
                    if (ah == 0) {
                        for (const auto &blk : mcu_blocks) {
                            size_t dc_ti = static_cast<size_t>(blk.td);
                            if (!dht_valid[dc_ti] || static_cast<size_t>(blk.c_idx) >= dc_streams.size()) return ZLAF_ERR_CORRUPT;
                            auto &dcs = dc_streams[static_cast<size_t>(blk.c_idx)];
                            if (dcs.cur >= dcs.len) return ZLAF_ERR_CORRUPT;
                            uint8_t s = dcs.p[dcs.cur++];
                            if (s > 15) return ZLAF_ERR_CORRUPT;
                            const auto &dc_hc = dht[dc_ti][s];
                            if (dc_hc.len == 0) return ZLAF_ERR_CORRUPT;
                            ew.write_bits(dc_hc.code, dc_hc.len);
                            if (s > 0) write_coef_mag(s);
                        }
                    } else {
                        for (size_t bi = 0; bi < mcu_blocks.size(); ++bi) {
                            ew.write_bits(misc_r.read_bits(1), 1);
                        }
                    }
                } else {
                    const auto &blk = mcu_blocks[0];
                    size_t ac_ti = static_cast<size_t>(4 | blk.ta);
                    if (!dht_valid[ac_ti] || static_cast<size_t>(blk.c_idx) >= ac_streams.size() ||
                        static_cast<size_t>(blk.c_idx) >= nz_maps.size()) return ZLAF_ERR_CORRUPT;
                    auto &acs = ac_streams[static_cast<size_t>(blk.c_idx)];
                    auto &nz = nz_maps[static_cast<size_t>(blk.c_idx)];
                    size_t b_base = static_cast<size_t>(mcu_i) * 64u;
                    if (b_base + 64u > nz.size()) return ZLAF_ERR_CORRUPT;
                    if (ah == 0) {
                        if (eobrun > 0) {
                            --eobrun;
                        } else {
                            int k = ss;
                            while (k <= se) {
                                if (acs.cur >= acs.len) return ZLAF_ERR_CORRUPT;
                                uint8_t rs = acs.p[acs.cur++];
                                const auto &ac_hc = dht[ac_ti][rs];
                                if (ac_hc.len == 0) return ZLAF_ERR_CORRUPT;
                                ew.write_bits(ac_hc.code, ac_hc.len);
                                int r = rs >> 4;
                                int as = rs & 0x0F;
                                if (as > 0) {
                                    k += r;
                                    if (k > se) return ZLAF_ERR_CORRUPT;
                                    write_coef_mag(as);
                                    nz[b_base + static_cast<size_t>(k)] = 1;
                                    ++k;
                                } else if (r == 15) {
                                    k += 16;
                                } else {
                                    uint32_t extra = (r > 0) ? misc_r.read_bits(r) : 0u;
                                    if (r > 0) ew.write_bits(extra, r);
                                    eobrun = (1 << r) + static_cast<int>(extra) - 1;
                                    break;
                                }
                            }
                        }
                    } else {
                        int k = ss;
                        if (eobrun == 0) {
                            while (k <= se) {
                                if (acs.cur >= acs.len) return ZLAF_ERR_CORRUPT;
                                uint8_t rs = acs.p[acs.cur++];
                                const auto &ac_hc = dht[ac_ti][rs];
                                if (ac_hc.len == 0) return ZLAF_ERR_CORRUPT;
                                ew.write_bits(ac_hc.code, ac_hc.len);
                                int r = rs >> 4;
                                int as = rs & 0x0F;
                                if (as != 0) {
                                    ew.write_bits(misc_r.read_bits(1), 1);
                                } else if (r < 15) {
                                    uint32_t extra = (r > 0) ? misc_r.read_bits(r) : 0u;
                                    if (r > 0) ew.write_bits(extra, r);
                                    eobrun = (1 << r) + static_cast<int>(extra);
                                    break;
                                }
                                while (k <= se) {
                                    if (nz[b_base + static_cast<size_t>(k)]) {
                                        ew.write_bits(misc_r.read_bits(1), 1);
                                    } else {
                                        if (r == 0) break;
                                        --r;
                                    }
                                    ++k;
                                }
                                if (as != 0 && k <= se) {
                                    nz[b_base + static_cast<size_t>(k)] = 1;
                                }
                                ++k;
                            }
                        }
                        if (eobrun > 0) {
                            while (k <= se) {
                                if (nz[b_base + static_cast<size_t>(k)]) {
                                    ew.write_bits(misc_r.read_bits(1), 1);
                                }
                                ++k;
                            }
                            --eobrun;
                        }
                    }
                }

                if (!sign_r.ok || !mag_r.ok || !misc_r.ok) return ZLAF_ERR_CORRUPT;
                if (dri > 0 && ((mcu_i + 1) % dri == 0) && (mcu_i + 1) < total_mcus) {
                    if (iv_idx >= seg.niv) return ZLAF_ERR_CORRUPT;
                    ew.finish_interval(seg.pads[iv_idx], seg.rsts[iv_idx]);
                    ++iv_idx;
                    eobrun = 0;
                }
            }
            if (iv_idx >= seg.niv) return ZLAF_ERR_CORRUPT;
            ew.finish_interval(seg.pads[iv_idx], seg.rsts[iv_idx]);
            out.insert(out.end(), ew.buf_out.begin(), ew.buf_out.end());
        }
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
    size_t want = 0;
    if (!checked_mul3_size(frames, ch, sw, want)) return ZLAF_ERR_CORRUPT;

    std::vector<uint8_t> pcm;
    int rc = zlaf::xz_decompress(
        data + 23,
        len - 23,
        pcm,
        cancel_flag,
        zlaf::kDefaultXzMemLimitBytes,
        want
    );
    if (rc != ZLAF_OK) return rc;
    if (pcm.size() < want) return ZLAF_ERR_CORRUPT;

    out->pcm_data = static_cast<uint8_t *>(std::malloc(std::max<size_t>(1, want)));
    if (!out->pcm_data) return ZLAF_ERR_OOM;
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
    if (ch == 0 || sw < 1 || sw > 4 || sr == 0 || block_sz == 0 || plane_cnt > 8) return ZLAF_ERR_CORRUPT;

    size_t total_samples = 0, pcm_bytes = 0, zz_alloc_bytes = 0;
    if (!checked_mul_size(frames, ch, total_samples) ||
        !checked_mul_size(total_samples, sw, pcm_bytes) ||
        !checked_mul_size(total_samples, sizeof(uint64_t), zz_alloc_bytes)) {
        return ZLAF_ERR_CORRUPT;
    }

    uint64_t full_blocks_u64 = frames / block_sz;
    uint64_t tail_u64 = frames % block_sz;
    if (tail_u64 > 0 && full_blocks_u64 == std::numeric_limits<uint64_t>::max()) return ZLAF_ERR_CORRUPT;
    uint64_t blk_cnt_u64 = full_blocks_u64 + (tail_u64 > 0 ? 1ULL : 0ULL);
    size_t blk_cnt = 0, tch = 0, two_tch = 0, meta_hdr_min = 0;
    if (!checked_mul_size(blk_cnt_u64, 1, blk_cnt) ||
        !checked_mul_size(blk_cnt_u64, ch, tch) ||
        !checked_mul_size(tch, 2, two_tch) ||
        !checked_add_size(blk_cnt, two_tch, meta_hdr_min)) {
        return ZLAF_ERR_CORRUPT;
    }

    size_t pos = 28;
    if (pos + 4 > len) return ZLAF_ERR_CORRUPT;
    uint32_t mlen = rd_u32(data + pos); pos += 4;
    if (pos + mlen > len) return ZLAF_ERR_CORRUPT;
    std::vector<uint8_t> mraw;
    int rc = zlaf::xz_decompress(data + pos, mlen, mraw, cancel_flag);
    if (rc != ZLAF_OK) return rc;
    pos += mlen;

    if (mraw.size() < meta_hdr_min) return ZLAF_ERR_CORRUPT;

    const size_t full_blocks = static_cast<size_t>(full_blocks_u64);
    const size_t tail = static_cast<size_t>(tail_u64);
    const uint8_t *smodes = mraw.data();
    const uint8_t *orders = mraw.data() + blk_cnt;
    const uint8_t *shifts = orders + tch;
    size_t coeff_total = 0;
    for (size_t b = 0; b < blk_cnt; ++b) {
        const size_t blen = (b < full_blocks) ? static_cast<size_t>(block_sz) : tail;
        for (uint16_t c = 0; c < ch; ++c) {
            const size_t idx = b * ch + c;
            if (orders[idx] > blen || shifts[idx] >= 64) {
                return ZLAF_ERR_CORRUPT;
            }
            if (!checked_add_size(coeff_total, orders[idx], coeff_total)) {
                return ZLAF_ERR_CORRUPT;
            }
        }
    }
    size_t coeff_bytes_len = 0, meta_full_min = 0;
    if (!checked_mul_size(coeff_total, 2, coeff_bytes_len) ||
        !checked_add_size(meta_hdr_min, coeff_bytes_len, meta_full_min) ||
        mraw.size() < meta_full_min) {
        return ZLAF_ERR_CORRUPT;
    }
    const uint8_t *coeff_bytes = shifts + tch;

    std::vector<uint64_t> zz(total_samples, 0);
    for (uint16_t p = 0; p < plane_cnt; ++p) {
        if (pos + 4 > len) return ZLAF_ERR_CORRUPT;
        uint32_t plen = rd_u32(data + pos); pos += 4;
        if (pos + plen > len) return ZLAF_ERR_CORRUPT;
        std::vector<uint8_t> plane;
        rc = zlaf::xz_decompress(
            data + pos,
            plen,
            plane,
            cancel_flag,
            zlaf::kDefaultXzMemLimitBytes,
            std::max(zlaf::kDefaultXzMaxOutputBytes, zz.size())
        );
        if (rc != ZLAF_OK) return rc;
        pos += plen;
        size_t lim = std::min(plane.size(), zz.size());
        for (size_t j = 0; j < lim; ++j) {
            zz[j] |= static_cast<uint64_t>(plane[j]) << (8u * p);
        }
    }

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
    if (emode > 3 || lms_taps > 64 || (version == 4 && emode == 0 && flags > 8)) return ZLAF_ERR_CORRUPT;

    size_t total_samples = 0, pcm_bytes = 0, res_alloc_bytes = 0, tch = 0;
    if (!checked_mul_size(frames, ch, total_samples) ||
        !checked_mul_size(total_samples, sw, pcm_bytes) ||
        !checked_mul_size(total_samples, sizeof(int64_t), res_alloc_bytes) ||
        !checked_mul_size(n_blks, ch, tch)) {
        return ZLAF_ERR_CORRUPT;
    }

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
            int rc = zlaf::xz_decompress(
                blob_ptrs[i],
                blob_lens[i],
                dec[i],
                cancel_flag,
                zlaf::kDefaultXzMemLimitBytes,
                std::max(zlaf::kDefaultXzMaxOutputBytes, pcm_bytes)
            );
            if (rc != ZLAF_OK) return rc;
        }
    }

    const auto &meta = dec[0];
    size_t n_blks_3 = 0, sscale_bytes = 0, tch_2 = 0, meta_fixed = 0;
    if (!checked_mul_size(n_blks, 3, n_blks_3) ||
        !checked_mul_size(tch, 2, tch_2) ||
        (version == 3 && !checked_mul_size(n_blks, 2, sscale_bytes)) ||
        !checked_add_size(n_blks_3, sscale_bytes, meta_fixed) ||
        !checked_add_size(meta_fixed, tch_2, meta_fixed) ||
        meta.size() < meta_fixed) {
        return ZLAF_ERR_CORRUPT;
    }

    size_t mp = 0;
    std::vector<uint16_t> blens(n_blks);
    uint64_t sum_blens = 0;
    for (uint32_t b = 0; b < n_blks; ++b) {
        blens[b] = rd_u16(meta.data() + mp + static_cast<size_t>(b) * 2);
        if (blens[b] == 0) return ZLAF_ERR_CORRUPT;
        sum_blens += blens[b];
    }
    if (sum_blens != frames) return ZLAF_ERR_CORRUPT;
    mp += static_cast<size_t>(n_blks) * 2;
    std::vector<uint8_t> smodes(meta.data() + mp, meta.data() + mp + n_blks);
    mp += n_blks;
    std::vector<int16_t> sscales(n_blks, 0);
    if (version == 3) {
        for (uint32_t b = 0; b < n_blks; ++b) sscales[b] = rd_i16(meta.data() + mp + static_cast<size_t>(b) * 2);
        mp += static_cast<size_t>(n_blks) * 2;
    }
    std::vector<uint8_t> od(meta.data() + mp, meta.data() + mp + tch);
    mp += tch;
    std::vector<uint8_t> cflags(meta.data() + mp, meta.data() + mp + tch);
    mp += tch;

    size_t tself = 0;
    int ctaps = (crad > 0) ? (2 * crad + 1) : 0;
    std::vector<uint8_t> sh(tch), hc(tch), lmodes(tch);
    size_t hc_sum = 0;
    for (size_t i = 0; i < tch; ++i) {
        if (od[i] > blens[i / ch]) return ZLAF_ERR_CORRUPT;
        tself += od[i];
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
        if (sh[i] >= 64) return ZLAF_ERR_CORRUPT;
    }
    size_t tself_bytes = 0, ccfs_cnt = 0, ccfs_bytes = 0, meta_need = 0;
    if (!checked_mul_size(tself, 2, tself_bytes) ||
        !checked_mul_size(hc_sum, static_cast<uint64_t>(ctaps), ccfs_cnt) ||
        !checked_mul_size(ccfs_cnt, 2, ccfs_bytes) ||
        !checked_add_size(mp, tself_bytes, meta_need) ||
        !checked_add_size(meta_need, ccfs_bytes, meta_need) ||
        meta.size() < meta_need) {
        return ZLAF_ERR_CORRUPT;
    }
    std::vector<int16_t> scfs(tself);
    for (size_t i = 0; i < tself; ++i) scfs[i] = rd_i16(meta.data() + mp + i * 2);
    mp += tself_bytes;
    std::vector<int16_t> ccfs(ccfs_cnt);
    for (size_t i = 0; i < ccfs.size(); ++i) ccfs[i] = rd_i16(meta.data() + mp + i * 2);

    size_t total_res = total_samples - tself;
    std::vector<int64_t> ares(total_res, 0);
    if (version == 4 && emode == 0) {
        std::vector<uint64_t> zz(total_res, 0);
        size_t ppos = 0;
        for (uint8_t p = 0; p < flags; ++p) {
            if (ppos + 4 > blob_lens[3]) return ZLAF_ERR_CORRUPT;
            uint32_t plen = rd_u32(blob_ptrs[3] + ppos); ppos += 4;
            if (ppos + plen > blob_lens[3]) return ZLAF_ERR_CORRUPT;
            std::vector<uint8_t> plane;
            int rc = zlaf::xz_decompress(
                blob_ptrs[3] + ppos,
                plen,
                plane,
                cancel_flag,
                zlaf::kDefaultXzMemLimitBytes,
                std::max(zlaf::kDefaultXzMaxOutputBytes, zz.size())
            );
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
    size_t warm_need = 0;
    if (!checked_mul_size(tself, warm_elem, warm_need) || dec[2].size() < warm_need) return ZLAF_ERR_CORRUPT;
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
    if (emode > 3 || (emode == 0 && fbyte > 8)) return ZLAF_ERR_CORRUPT;

    size_t total_samples = 0, pcm_bytes = 0, res_alloc_bytes = 0, tch = 0;
    if (!checked_mul_size(frames, ch, total_samples) ||
        !checked_mul_size(total_samples, sw, pcm_bytes) ||
        !checked_mul_size(total_samples, sizeof(int64_t), res_alloc_bytes) ||
        !checked_mul_size(n_blks, ch, tch)) {
        return ZLAF_ERR_CORRUPT;
    }

    size_t pos = 40;
    if (40ULL + static_cast<uint64_t>(tlen) + static_cast<uint64_t>(alen) + 24ULL > len) {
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
    size_t n_blks_3 = 0, tch_2 = 0, meta_fixed = 0;
    if (!checked_mul_size(n_blks, 3, n_blks_3) ||
        !checked_mul_size(tch, 2, tch_2) ||
        !checked_add_size(n_blks_3, tch_2, meta_fixed) ||
        meta.size() < meta_fixed) {
        return ZLAF_ERR_CORRUPT;
    }

    size_t mp = 0;
    std::vector<uint16_t> blens(n_blks);
    uint64_t sum_blens = 0;
    for (uint32_t b = 0; b < n_blks; ++b) {
        blens[b] = rd_u16(meta.data() + mp + static_cast<size_t>(b) * 2);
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
    int ctaps = (crad > 0) ? (2 * crad + 1) : 0;
    size_t tself_bytes = 0, ccfs_cnt = 0, ccfs_bytes = 0, meta_need = 0;
    if (!checked_mul_size(tself, 2, tself_bytes) ||
        !checked_mul_size(hc_sum, static_cast<uint64_t>(ctaps), ccfs_cnt) ||
        !checked_mul_size(ccfs_cnt, 2, ccfs_bytes) ||
        !checked_add_size(mp, tself_bytes, meta_need) ||
        !checked_add_size(meta_need, ccfs_bytes, meta_need) ||
        meta.size() < meta_need) {
        return ZLAF_ERR_CORRUPT;
    }

    std::vector<int16_t> scfs(tself);
    for (size_t i = 0; i < tself; ++i) scfs[i] = rd_i16(meta.data() + mp + i * 2);
    mp += tself_bytes;

    std::vector<int16_t> ccfs(ccfs_cnt);
    for (size_t i = 0; i < ccfs.size(); ++i) ccfs[i] = rd_i16(meta.data() + mp + i * 2);

    size_t total_res = total_samples - tself;
    std::vector<int64_t> ares(total_res, 0);

    if (emode == 0) {
        std::vector<uint64_t> zz(total_res, 0);
        size_t ppos = 0;
        for (uint8_t p = 0; p < fbyte; ++p) {
            if (ppos + 4 > blob_lens[3]) return ZLAF_ERR_CORRUPT;
            uint32_t plen = rd_u32(blob_ptrs[3] + ppos); ppos += 4;
            if (ppos + plen > blob_lens[3]) return ZLAF_ERR_CORRUPT;
            std::vector<uint8_t> plane;
            int rc = zlaf::xz_decompress(
                blob_ptrs[3] + ppos,
                plen,
                plane,
                cancel_flag,
                zlaf::kDefaultXzMemLimitBytes,
                std::max(zlaf::kDefaultXzMaxOutputBytes, zz.size())
            );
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
    size_t warm_need = 0;
    if (!checked_mul_size(tself, warm_elem, warm_need) || dec[2].size() < warm_need) return ZLAF_ERR_CORRUPT;
    std::vector<int64_t> awarm(tself);
    for (size_t i = 0; i < tself; ++i) {
        awarm[i] = (sw <= 3) ? static_cast<int64_t>(rd_i32(dec[2].data() + i * 4))
                             : rd_i64(dec[2].data() + i * 8);
    }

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

namespace zlaf::v5_kernel {

int decompress_7zart_payload(
    const uint8_t *stored,
    size_t stored_len,
    std::vector<uint8_t> &out,
    volatile int *cancel_flag
) {
    return decompress_7zart(stored, stored_len, out, cancel_flag);
}

} // namespace zlaf::v5_kernel

extern "C" {

ZLAF_API int zlaf_decode_7zart_buffer(
    const uint8_t *data,
    size_t len,
    uint8_t **out_pixels,
    size_t *out_len,
    char *mime_out,
    size_t mime_cap,
    int32_t *width_out,
    int32_t *height_out
) {
    if (out_pixels) *out_pixels = nullptr;
    if (out_len) *out_len = 0;
    if (width_out) *width_out = 0;
    if (height_out) *height_out = 0;
    if (mime_out && mime_cap) mime_out[0] = '\0';
    if (!data || len == 0 || !out_pixels || !out_len) return ZLAF_ERR_INVALID_ARG;
    if (len > (32ull * 1024ull * 1024ull)) return ZLAF_ERR_INVALID_ARG;
    /* Require 7ZART magic for sidecar/buffer decode path. */
    if (len < 6 ||
        !(std::memcmp(data, ART_MAGIC_LZMA, 6) == 0 ||
          std::memcmp(data, ART_MAGIC_PLANAR, 6) == 0 ||
          std::memcmp(data, ART_MAGIC_JPEG, 6) == 0)) {
        return ZLAF_ERR_CORRUPT;
    }
    try {
        std::vector<uint8_t> art;
        const int rc = decompress_7zart(data, len, art);
        if (rc != ZLAF_OK) return rc;
        if (art.empty()) return ZLAF_ERR_CORRUPT;
        uint8_t *buf = static_cast<uint8_t *>(std::malloc(art.size()));
        if (!buf) return ZLAF_ERR_OOM;
        std::memcpy(buf, art.data(), art.size());
        *out_pixels = buf;
        *out_len = art.size();
        if (mime_out && mime_cap > 0) {
            const std::string mime = zlaf::detect_image_mime(art.data(), art.size());
            copy_cstr_trunc(mime_out, mime_cap, mime);
        }
        /* Dimensions unknown for opaque image payloads; leave 0 unless valid PNG IHDR present. */
        static constexpr uint8_t kPngSig[8] = {0x89u, 'P', 'N', 'G', 0x0Du, 0x0Au, 0x1Au, 0x0Au};
        if (width_out && height_out && art.size() >= 24 &&
            std::memcmp(art.data(), kPngSig, 8) == 0 &&
            std::memcmp(art.data() + 12, "IHDR", 4) == 0) {
            const uint32_t pw =
                (static_cast<uint32_t>(art[16]) << 24) |
                (static_cast<uint32_t>(art[17]) << 16) |
                (static_cast<uint32_t>(art[18]) << 8) |
                static_cast<uint32_t>(art[19]);
            const uint32_t ph =
                (static_cast<uint32_t>(art[20]) << 24) |
                (static_cast<uint32_t>(art[21]) << 16) |
                (static_cast<uint32_t>(art[22]) << 8) |
                static_cast<uint32_t>(art[23]);
            if (pw > 0 && pw <= 32768u && ph > 0 && ph <= 32768u &&
                static_cast<uint64_t>(pw) * static_cast<uint64_t>(ph) <= 32000000ULL) {
                *width_out = static_cast<int32_t>(pw);
                *height_out = static_cast<int32_t>(ph);
            }
        }
        return ZLAF_OK;
    } catch (const std::bad_alloc &) {
        if (out_pixels && *out_pixels) {
            std::free(*out_pixels);
            *out_pixels = nullptr;
        }
        if (out_len) *out_len = 0;
        return ZLAF_ERR_OOM;
    }
}

ZLAF_API int zlaf_decode_7zart_file(
    const char *utf8_path,
    uint8_t **out_pixels,
    size_t *out_len,
    char *mime_out,
    size_t mime_cap,
    int32_t *width_out,
    int32_t *height_out
) {
    if (out_pixels) *out_pixels = nullptr;
    if (out_len) *out_len = 0;
    if (width_out) *width_out = 0;
    if (height_out) *height_out = 0;
    if (mime_out && mime_cap) mime_out[0] = '\0';
    if (!utf8_path || !out_pixels || !out_len) return ZLAF_ERR_INVALID_ARG;
    try {
        const auto path = zlaf::path_from_utf8(utf8_path);
        std::error_code ec;
        const auto sz = std::filesystem::file_size(path, ec);
        if (ec) return ZLAF_ERR_IO;
        if (sz == 0 || sz > (32ull * 1024ull * 1024ull)) return ZLAF_ERR_INVALID_ARG;
        std::vector<uint8_t> raw;
        if (!zlaf::read_file_bytes(path, raw)) return ZLAF_ERR_IO;
        return zlaf_decode_7zart_buffer(
            raw.data(), raw.size(), out_pixels, out_len, mime_out, mime_cap, width_out, height_out
        );
    } catch (const std::bad_alloc &) {
        return ZLAF_ERR_OOM;
    }
}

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
    try {

    int ver = data[5];
    if (ver == 7) {
        zlaf_v7_probe_t vp{};
        int vrc = zlaf_v7_probe_buffer(data, len, &vp, nullptr, 0);
        if (vrc != ZLAF_OK) return vrc;
        out_info->version = 7;
        out_info->channels = vp.channels;
        out_info->sample_width = static_cast<uint16_t>(vp.bit_depth / 8);
        out_info->sample_rate = vp.sample_rate;
        out_info->num_frames = vp.total_samples;
        out_info->duration_sec = (vp.sample_rate > 0)
            ? (static_cast<double>(vp.total_samples) / static_cast<double>(vp.sample_rate))
            : 0.0;
        out_info->num_blocks = vp.chunk_count;
        copy_cstr_trunc(out_info->encoder_generation, sizeof(out_info->encoder_generation), "V7");
        copy_cstr_trunc(out_info->encoder_backend, sizeof(out_info->encoder_backend), "v7_chunked");
        copy_cstr_trunc(out_info->encoder_mode, sizeof(out_info->encoder_mode), vp.encoder_profile);
        copy_cstr_trunc(out_info->mode_label, sizeof(out_info->mode_label),
                        vp.is_album ? ".7ZLAF v7 Album Container (Cov-LPC)" : ".7ZLAF v7 Single-Track (Cov-LPC)");
        if (vp.manifest_json && vp.manifest_json_len > 0) {
            out_info->tags_json = static_cast<char *>(std::malloc(vp.manifest_json_len + 1));
            if (out_info->tags_json) {
                std::memcpy(out_info->tags_json, vp.manifest_json, vp.manifest_json_len + 1);
                out_info->tags_json_len = vp.manifest_json_len;
            }
        }
        if (include_artwork && vp.artwork_count > 0 && vp.artwork_section_offset < vp.manifest_offset &&
            vp.manifest_json && vp.manifest_json_len > 0) {
            zlaf::json::Value root;
            std::string jerr;
            if (zlaf::json::parse(std::string_view(vp.manifest_json, vp.manifest_json_len), root, jerr)) {
                const auto *arts = root.find("artwork_blobs");
                if (arts && arts->is_array() && !arts->array_val.empty()) {
                    const auto &a0 = arts->array_val[0];
                    uint64_t bo = 0, bl = 0;
                    const auto *v_bo = a0.find("byte_offset");
                    const auto *v_bl = a0.find("byte_length");
                    const uint64_t art_span = vp.manifest_offset - vp.artwork_section_offset;
                    if (v_bo && v_bl && v_bo->as_uint64(bo) && v_bl->as_uint64(bl) &&
                        bl > 0 && bo <= art_span && bl <= art_span - bo) {
                        const uint64_t abs_off = vp.artwork_section_offset + bo;
                        std::vector<uint8_t> art;
                        if (decompress_7zart(data + abs_off, static_cast<size_t>(bl), art) == ZLAF_OK && !art.empty()) {
                            out_info->artwork_data = static_cast<uint8_t *>(std::malloc(art.size()));
                            if (out_info->artwork_data) {
                                std::memcpy(out_info->artwork_data, art.data(), art.size());
                                out_info->artwork_len = art.size();
                                auto mime = zlaf::detect_image_mime(out_info->artwork_data, out_info->artwork_len);
                                copy_cstr_trunc(out_info->artwork_mime, sizeof(out_info->artwork_mime), mime);
                                copy_cstr_trunc(out_info->artwork_source, sizeof(out_info->artwork_source), "Embedded 7ZLAF v7");
                            }
                        }
                    }
                }
            }
        }
        zlaf_v7_free_probe(&vp);
        return ZLAF_OK;
    }
    if (ver == 6 || (ver == 8 && is_v8_album_layout(data, len))) {
        zlaf_album_probe_t ap{};
        int arc = zlaf_album_probe_buffer(data, len, &ap, nullptr, 0);
        if (arc != ZLAF_OK) return arc;
        out_info->version = (ver == 8) ? 8 : 6;
        out_info->channels = ap.channels;
        out_info->sample_width = static_cast<uint16_t>(ap.bit_depth / 8);
        out_info->sample_rate = ap.sample_rate;
        out_info->num_frames = ap.total_samples;
        out_info->duration_sec = (ap.sample_rate > 0)
            ? (static_cast<double>(ap.total_samples) / static_cast<double>(ap.sample_rate))
            : 0.0;
        out_info->num_blocks = ap.chunk_count;
        copy_cstr_trunc(out_info->encoder_generation, sizeof(out_info->encoder_generation),
                        (ver == 8) ? "V8" : "V6");
        copy_cstr_trunc(out_info->encoder_backend, sizeof(out_info->encoder_backend), "v6_album");
        copy_cstr_trunc(out_info->encoder_mode, sizeof(out_info->encoder_mode), ap.encoder_profile);
        copy_cstr_trunc(out_info->mode_label, sizeof(out_info->mode_label),
                        ap.is_album ? ".7ZLAF v6 Album Container" : ".7ZLAF v6 Single-Track");
        if (ap.manifest_json && ap.manifest_json_len > 0) {
            out_info->tags_json = static_cast<char *>(std::malloc(ap.manifest_json_len + 1));
            if (out_info->tags_json) {
                std::memcpy(out_info->tags_json, ap.manifest_json, ap.manifest_json_len + 1);
                out_info->tags_json_len = ap.manifest_json_len;
            }
        }
        if (include_artwork && ap.artwork_count > 0 && ap.artwork_section_offset < ap.manifest_offset &&
            ap.manifest_json && ap.manifest_json_len > 0) {
            /* Extract first artwork blob using parsed JSON (never raw string search) */
            zlaf::json::Value root;
            std::string jerr;
            if (zlaf::json::parse(std::string_view(ap.manifest_json, ap.manifest_json_len), root, jerr)) {
                const auto *arts = root.find("artwork_blobs");
                if (arts && arts->is_array() && !arts->array_val.empty()) {
                    const auto &a0 = arts->array_val[0];
                    uint64_t bo = 0, bl = 0;
                    const auto *v_bo = a0.find("byte_offset");
                    const auto *v_bl = a0.find("byte_length");
                    const uint64_t art_span = ap.manifest_offset - ap.artwork_section_offset;
                    if (v_bo && v_bl && v_bo->as_uint64(bo) && v_bl->as_uint64(bl) &&
                        bl > 0 && bo <= art_span && bl <= art_span - bo) {
                        const uint64_t abs_off = ap.artwork_section_offset + bo;
                        out_info->artwork_data = static_cast<uint8_t *>(std::malloc(static_cast<size_t>(bl)));
                        if (out_info->artwork_data) {
                            std::memcpy(out_info->artwork_data, data + abs_off, static_cast<size_t>(bl));
                            out_info->artwork_len = static_cast<size_t>(bl);
                            auto mime = zlaf::detect_image_mime(out_info->artwork_data, out_info->artwork_len);
                            copy_cstr_trunc(out_info->artwork_mime, sizeof(out_info->artwork_mime), mime);
                            copy_cstr_trunc(out_info->artwork_source, sizeof(out_info->artwork_source), "Embedded 7ZLAF v6");
                        }
                    }
                }
            }
        }
        zlaf_album_free_probe(&ap);
        return ZLAF_OK;
    }
    /* v1..v5 legacy, plus v8 (the v5-identical single-track layout with BZMR
     * payloads). v6/v7 handled above; anything else is UNSUPPORTED. */
    if ((ver < 1 || ver > 5) && ver != 8) return ZLAF_ERR_UNSUPPORTED;

    out_info->version = ver;
    out_info->channels = rd_u16(data + 6);
    out_info->sample_width = rd_u16(data + 8);
    out_info->sample_rate = rd_u32(data + 10);
    out_info->num_frames = rd_u64(data + 14);
    if (out_info->channels == 0 || out_info->sample_width < 1 || out_info->sample_width > 4 ||
        /* DEF-05: bound the header sample rate (was only != 0, so 0xFFFFFFFF
         * = 4.29 GHz was accepted and emitted into the output WAV). Bounds
         * match the manifest validator's 1..768000. */
        out_info->sample_rate < 1u || out_info->sample_rate > 768000u) {
        return ZLAF_ERR_CORRUPT;
    }
    out_info->duration_sec = static_cast<double>(out_info->num_frames) / static_cast<double>(out_info->sample_rate);
    {
        char vbuf[32];
        std::snprintf(vbuf, sizeof(vbuf), ".7ZLAF v%d", ver);
        copy_cstr_trunc(out_info->mode_label, sizeof(out_info->mode_label), vbuf);
    }

    if (ver == 5 || ver == 8) {
        if (len < 40) return ZLAF_ERR_CORRUPT;
        out_info->num_blocks = rd_u32(data + 22);
        out_info->part_size = rd_u16(data + 26);
        out_info->entropy_mode = data[28];
        out_info->cross_radius = data[29];
        out_info->flags_byte = data[30];
        uint32_t tlen = rd_u32(data + 32);
        uint32_t alen = rd_u32(data + 36);
        if (40ULL + tlen + alen > len) return ZLAF_ERR_CORRUPT;

        std::string art_codec_tag;
        bool has_valid_sidecar_art_tag = false;
        if (tlen > 0) {
            out_info->tags_json = static_cast<char *>(std::malloc(static_cast<size_t>(tlen) + 1));
            if (!out_info->tags_json) return ZLAF_ERR_OOM;
            std::memcpy(out_info->tags_json, data + 40, tlen);
            out_info->tags_json[tlen] = '\0';
            out_info->tags_json_len = tlen;

            zlaf::TagMap tmap;
            if (zlaf::parse_flat_json_object(std::string_view(out_info->tags_json, tlen), tmap)) {
                auto ac_it = tmap.find("art_codec");
                if (ac_it != tmap.end()) art_codec_tag = ac_it->second;
                auto af_it = tmap.find("art_file");
                if (af_it != tmap.end() && !af_it->second.empty() && zlaf_validate_art_filename(af_it->second.c_str()) == ZLAF_OK) {
                    has_valid_sidecar_art_tag = true;
                }
                std::string bid, mlbl;
                if (zlaf::resolve_stored_v6_provenance(tmap, bid, mlbl)) {
                    copy_cstr_trunc(out_info->encoder_generation, sizeof(out_info->encoder_generation), "V6");
                    copy_cstr_trunc(out_info->encoder_backend, sizeof(out_info->encoder_backend), bid);
                    copy_cstr_trunc(out_info->encoder_mode, sizeof(out_info->encoder_mode), mlbl);
                }
            }
        }

        /* Compute avg_lpc_order from block-metadata blob 0 (~2 KB) for exact format_v5_decoded_mode_label */
        double avg_order = 0.0;
        size_t b0_off = 40ULL + tlen + alen;
        if (out_info->num_blocks > 0 && b0_off + 4 <= len) {
            uint32_t b0_len = rd_u32(data + b0_off);
            if (b0_len > 0 && b0_off + 4 + b0_len <= len) {
                std::vector<uint8_t> mraw;
                if (zlaf::xz_decompress(data + b0_off + 4, b0_len, mraw, nullptr, 32ull * 1024ull * 1024ull, 32ull * 1024ull * 1024ull) == ZLAF_OK) {
                    size_t tch = static_cast<size_t>(out_info->num_blocks) * out_info->channels;
                    size_t od_off = static_cast<size_t>(out_info->num_blocks) * 3;
                    if (tch > 0 && mraw.size() >= od_off + tch) {
                        uint64_t sum_od = 0;
                        for (size_t i = 0; i < tch; ++i) sum_od += mraw[od_off + i];
                        avg_order = static_cast<double>(sum_od) / static_cast<double>(tch);
                    }
                }
            }
        }
        std::string ent_tag;
        if (out_info->entropy_mode == 0) {
            ent_tag = std::to_string(out_info->flags_byte) + "P-LZMA2";
        } else if (out_info->entropy_mode == 3) {
            ent_tag = "CrumbRice/LZMA2";
        } else if (out_info->entropy_mode == 1) {
            ent_tag = "NibRice/LZMA2";
        } else {
            ent_tag = "ByteRice/LZMA2";
        }
        char mlbuf[160];
        if (out_info->encoder_mode[0] != '\0') {
            std::snprintf(
                mlbuf, sizeof(mlbuf),
                "%s: Cov-LPC (%.1f) + Cross + 2-LMS + %s [C-SIMD]",
                out_info->encoder_mode, avg_order, ent_tag.c_str()
            );
        } else {
            std::snprintf(
                mlbuf, sizeof(mlbuf),
                "v5 Cov-LPC (%.1f) + Cross + 2-LMS + %s [C-SIMD]",
                avg_order, ent_tag.c_str()
            );
        }
        copy_cstr_trunc(out_info->mode_label, sizeof(out_info->mode_label), mlbuf);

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
                std::string asrc = art_codec_tag.empty() ? "Embedded .7ZLAF" : ("Embedded (" + art_codec_tag + ")");
                copy_cstr_trunc(out_info->artwork_source, sizeof(out_info->artwork_source), asrc);
            }
        } else if (alen == 0 && has_valid_sidecar_art_tag) {
            copy_cstr_trunc(out_info->artwork_source, sizeof(out_info->artwork_source), "external_7zart");
        }
    }
    return ZLAF_OK;
    } catch (const std::bad_alloc &) {
        zlaf_free_probe_info(out_info);
        return ZLAF_ERR_OOM;
    }
}

ZLAF_API int zlaf_probe_file(
    const char *utf8_path,
    int include_artwork,
    zlaf_probe_info_t *out_info
) {
    if (!utf8_path || !out_info) return ZLAF_ERR_INVALID_ARG;
    std::memset(out_info, 0, sizeof(*out_info));
    try {
        std::vector<uint8_t> raw;
        if (!zlaf::read_file_bytes(zlaf::path_from_utf8(utf8_path), raw)) return ZLAF_ERR_IO;
        return zlaf_probe_buffer(raw.data(), raw.size(), include_artwork, out_info);
    } catch (const std::bad_alloc &) {
        return ZLAF_ERR_OOM;
    }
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

    int rc = zlaf_probe_buffer(data, len, 0, &out_decoded->info);
    if (rc != ZLAF_OK) return rc;

    {
        const uint64_t pcm_est = zlaf_decoder_estimated_pcm_bytes(
            out_decoded->info.channels,
            out_decoded->info.sample_width,
            out_decoded->info.num_frames
        );
        if (pcm_est != UINT64_MAX) {
            rc = zlaf_decoder_check_ram_budget(pcm_est);
            if (rc != ZLAF_OK) {
                zlaf_free_probe_info(&out_decoded->info);
                return rc;
            }
        }
    }

    /* Best-effort optional cover-art extraction: corrupt cover art must never abort lossless PCM audio decoding.
     * (Single-track v5 or single-track v8 only — v8 album containers have no tags/art section here.) */
    if ((out_decoded->info.version == 5 ||
         (out_decoded->info.version == 8 && !is_v8_album_layout(data, len))) && len >= 40) {
        const uint32_t tlen = rd_u32(data + 32);
        const uint32_t alen = rd_u32(data + 36);
        if (alen > 0 && 40ULL + tlen + alen <= len) {
            try {
                std::vector<uint8_t> art;
                const int art_rc = decompress_7zart(data + 40 + tlen, alen, art, cancel_flag);
                if (art_rc == ZLAF_ERR_CANCELLED) {
                    zlaf_free_decoded_audio(out_decoded);
                    return ZLAF_ERR_CANCELLED;
                }
                if (art_rc == ZLAF_OK && !art.empty()) {
                    out_decoded->info.artwork_data = static_cast<uint8_t *>(std::malloc(art.size()));
                    if (out_decoded->info.artwork_data) {
                        std::memcpy(out_decoded->info.artwork_data, art.data(), art.size());
                        out_decoded->info.artwork_len = art.size();
                        auto mime = zlaf::detect_image_mime(art.data(), art.size());
                        copy_cstr_trunc(out_decoded->info.artwork_mime, sizeof(out_decoded->info.artwork_mime), mime);
                        std::string art_codec_tag;
                        if (out_decoded->info.tags_json && out_decoded->info.tags_json_len > 0) {
                            zlaf::TagMap tmap;
                            if (zlaf::parse_flat_json_object(std::string_view(out_decoded->info.tags_json, out_decoded->info.tags_json_len), tmap)) {
                                auto ac_it = tmap.find("art_codec");
                                if (ac_it != tmap.end()) art_codec_tag = ac_it->second;
                            }
                        }
                        std::string asrc = art_codec_tag.empty() ? "Embedded .7ZLAF" : ("Embedded (" + art_codec_tag + ")");
                        copy_cstr_trunc(out_decoded->info.artwork_source, sizeof(out_decoded->info.artwork_source), asrc);
                    }
                }
            } catch (const std::bad_alloc &) {
                /* Ignore optional artwork OOM and proceed with PCM decode */
            }
        }
    }

    if (out_decoded->info.version == 7) {
        zlaf_free_probe_info(&out_decoded->info);
        return zlaf_v7_decode_buffer_to_pcm(data, len, n_threads, cancel_flag, out_decoded);
    }

    if (out_decoded->info.version == 6 ||
        (out_decoded->info.version == 8 && is_v8_album_layout(data, len))) {
        /* Decode full contiguous V6/V8-album stream (all tracks; identical layout) */
        const uint64_t chunk_tbl_off = rd_u64(data + 16);
        const uint32_t chunk_cnt = rd_u32(data + 48);
        const uint64_t audio_off = rd_u64(data + 8);
        if (chunk_tbl_off < audio_off || chunk_tbl_off > len) {
            zlaf_free_decoded_audio(out_decoded);
            return ZLAF_ERR_CORRUPT;
        }
        const uint64_t tbl_bytes = static_cast<uint64_t>(chunk_cnt) * 20ULL;
        if (tbl_bytes > len - chunk_tbl_off) {
            zlaf_free_decoded_audio(out_decoded);
            return ZLAF_ERR_CORRUPT;
        }
        size_t total_bytes_sz = 0;
        if (!checked_mul3_size(out_decoded->info.num_frames,
                               out_decoded->info.channels,
                               out_decoded->info.sample_width,
                               total_bytes_sz)) {
            zlaf_free_decoded_audio(out_decoded);
            return ZLAF_ERR_OOM;
        }
        const int brc = zlaf_decoder_check_ram_budget(static_cast<uint64_t>(total_bytes_sz));
        if (brc != ZLAF_OK) {
            zlaf_free_decoded_audio(out_decoded);
            return brc;
        }
        const uint64_t audio_span = chunk_tbl_off - audio_off;
        uint8_t *buf = static_cast<uint8_t *>(std::malloc(std::max<size_t>(1, total_bytes_sz)));
        if (!buf) {
            zlaf_free_decoded_audio(out_decoded);
            return ZLAF_ERR_OOM;
        }
        size_t write_off = 0;
        for (uint32_t ci = 0; ci < chunk_cnt; ++ci) {
            if (cancel_flag && *cancel_flag) {
                std::free(buf);
                zlaf_free_decoded_audio(out_decoded);
                return ZLAF_ERR_CANCELLED;
            }
            const uint8_t *ep = data + chunk_tbl_off + static_cast<size_t>(ci) * 20u;
            const uint64_t rel_off = rd_u64(ep);
            const uint32_t cbytes = rd_u32(ep + 8);
            const uint32_t ccrc = rd_u32(ep + 16);
            if (rel_off > audio_span || cbytes > audio_span - rel_off) {
                std::free(buf);
                zlaf_free_decoded_audio(out_decoded);
                return ZLAF_ERR_CORRUPT;
            }
            const uint8_t *cptr = data + audio_off + rel_off;
            if (zlaf_crc32_ieee(cptr, cbytes) != ccrc) {
                std::free(buf);
                zlaf_free_decoded_audio(out_decoded);
                return ZLAF_ERR_VERIFY_FAILED;
            }
            uint8_t *cpcm = nullptr;
            size_t cpcm_len = 0;
            if ((cbytes >= 6 && (std::memcmp(cptr, "7ZLAF\x05", 6) == 0 ||
                                 std::memcmp(cptr, "7ZLAF\x08", 6) == 0))) {
                zlaf_decoded_audio_t sub{};
                int src = zlaf_decode_to_pcm_buffer(cptr, cbytes, n_threads, cancel_flag, &sub);
                if (src != ZLAF_OK) {
                    std::free(buf);
                    zlaf_free_decoded_audio(out_decoded);
                    return src;
                }
                cpcm = sub.pcm_data;
                cpcm_len = sub.pcm_len;
                sub.pcm_data = nullptr;
                zlaf_free_decoded_audio(&sub);
            } else {
                int crc = zlaf_v6_chunk_decode(cptr, cbytes, nullptr, nullptr, nullptr, &cpcm, &cpcm_len);
                if (crc != ZLAF_OK) {
                    std::free(buf);
                    zlaf_free_decoded_audio(out_decoded);
                    return crc;
                }
            }
            if (cpcm_len > total_bytes_sz - write_off) {
                std::free(cpcm);
                std::free(buf);
                zlaf_free_decoded_audio(out_decoded);
                return ZLAF_ERR_CORRUPT;
            }
            std::memcpy(buf + write_off, cpcm, cpcm_len);
            write_off += cpcm_len;
            std::free(cpcm);
        }
        out_decoded->pcm_data = buf;
        out_decoded->pcm_len = write_off;
        auto hex = zlaf::Sha256::hex_of(out_decoded->pcm_data, out_decoded->pcm_len);
        copy_cstr_trunc(out_decoded->pcm_sha256, sizeof(out_decoded->pcm_sha256), hex);
        return ZLAF_OK;
    }

    const uint8_t *trailer_sha = nullptr; /* DEF-08 option (c): set below when the v8 single trailer is present */
    size_t decode_len = len;
    try {
        /* DEF-08 option (c): v8 single-track integrity trailer. The encoder
         * flags header byte 31 (reserved, never read by the v5 layout
         * parsers) with 1 and appends a 40-byte trailer — magic "7ZLAFSHA" +
         * raw 32-byte SHA-256 of the source PCM — after the payload. When the
         * flag is set the trailer must be there and must match: a corrupt
         * trailer magic fails as an integrity failure, and a decoded-PCM
         * mismatch returns ZLAF_ERR_VERIFY_FAILED (rc=3, like albums).
         * Flag absent (every pre-change v8 single, all v5) falls back to the
         * CLI warn-on-decode path. decode_v5 is blob-driven, so the trailer
         * bytes are invisible to it either way. */
        if (out_decoded->info.version == 8 && !is_v8_album_layout(data, len) && len >= 80) {
            if (data[31] == 1) {
                if (std::memcmp(data + len - 40, "7ZLAFSHA", 8) == 0) {
                    trailer_sha = data + len - 32;
                    decode_len = len - 40;
                } else {
                    /* Flag set but the trailer magic is missing — the trailer
                     * itself was corrupted; nothing left to trust. */
                    zlaf_free_decoded_audio(out_decoded);
                    return ZLAF_ERR_VERIFY_FAILED;
                }
            }
        }
        switch (out_decoded->info.version) {
            case 1: rc = decode_v1(data, len, cancel_flag, out_decoded); break;
            case 2: rc = decode_v2(data, len, cancel_flag, out_decoded); break;
            case 3: rc = decode_v3_v4(3, data, len, cancel_flag, out_decoded); break;
            case 4: rc = decode_v3_v4(4, data, len, cancel_flag, out_decoded); break;
            case 5: rc = decode_v5(data, len, n_threads, cancel_flag, out_decoded); break;
            case 8: rc = decode_v5(data, decode_len, n_threads, cancel_flag, out_decoded); break; /* v8 = v5 layout, BZMR payloads */
            default: rc = ZLAF_ERR_UNSUPPORTED; break;
        }
    } catch (const std::bad_alloc &) {
        rc = ZLAF_ERR_OOM;
    }
    if (rc != ZLAF_OK) {
        zlaf_free_decoded_audio(out_decoded);
        return rc;
    }

    if (trailer_sha != nullptr) {
        /* Compare the decoded PCM against the stored trailer hash. */
        auto computed = zlaf::Sha256::hex_of(out_decoded->pcm_data, out_decoded->pcm_len);
        char stored_hex[65]{};
        for (int k = 0; k < 32; ++k) {
            const uint8_t b = trailer_sha[k];
            stored_hex[static_cast<size_t>(2 * k)] = "0123456789abcdef"[b >> 4];
            stored_hex[static_cast<size_t>(2 * k + 1)] = "0123456789abcdef"[b & 0xF];
        }
        stored_hex[64] = '\0';
        if (std::strcmp(computed.c_str(), stored_hex) != 0) {
            zlaf_free_decoded_audio(out_decoded);
            return ZLAF_ERR_VERIFY_FAILED;
        }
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
    std::memset(out_decoded, 0, sizeof(*out_decoded));
    try {
        std::vector<uint8_t> raw;
        if (!zlaf::read_file_bytes(zlaf::path_from_utf8(utf8_path), raw)) return ZLAF_ERR_IO;
        return zlaf_decode_to_pcm_buffer(raw.data(), raw.size(), n_threads, cancel_flag, out_decoded);
    } catch (const std::bad_alloc &) {
        return ZLAF_ERR_OOM;
    }
}

ZLAF_API int zlaf_decode_file_to_wav(
    const char *utf8_in_path,
    const char *utf8_out_wav_path,
    int32_t n_threads,
    volatile int *cancel_flag
) {
    if (!utf8_in_path || !utf8_out_wav_path) return ZLAF_ERR_INVALID_ARG;
    try {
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
    } catch (const std::bad_alloc &) {
        return ZLAF_ERR_OOM;
    }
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
    try {
    /* v5 or single-track v8 (v8 album containers route through the album
     * decoder before reaching here, but the layout guard keeps this honest). */
    const bool is_v5_or_v8_single =
        (in_len >= 6 && (std::memcmp(in_bytes, "7ZLAF\x05", 6) == 0 ||
                         (std::memcmp(in_bytes, "7ZLAF\x08", 6) == 0 && !is_v8_album_layout(in_bytes, in_len))));
    if (in_len < 40 + 24 || !is_v5_or_v8_single) {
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

    const bool do_remove_art = (remove_artwork != 0) || (new_artwork != nullptr && new_artwork_len == 0);
    const bool has_new_art = !do_remove_art && (new_artwork != nullptr && new_artwork_len > 0);

    zlaf::TagMap merged_tags = existing_tags;
    if (new_tags_json) {
        zlaf::TagMap updated;
        if (!zlaf::parse_flat_json_object(new_tags_json, updated)) return ZLAF_ERR_INVALID_ARG;
        merged_tags = zlaf::preserve_existing_v6_provenance_tags(existing_tags, updated);
        if (!do_remove_art && !has_new_art && old_alen > 0) {
            for (const char *art_key : {"art_mime", "art_codec", "art_orig_bytes"}) {
                if (merged_tags.find(art_key) == merged_tags.end()) {
                    auto it = existing_tags.find(art_key);
                    if (it != existing_tags.end()) {
                        merged_tags[art_key] = it->second;
                    }
                }
            }
        }
    }

    std::vector<uint8_t> stored_art;
    if (do_remove_art) {
        merged_tags.erase("art_mime");
        merged_tags.erase("art_codec");
        merged_tags.erase("art_orig_bytes");
    } else if (has_new_art) {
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
    if (tag_str.size() > UINT32_MAX || stored_art.size() > UINT32_MAX) return ZLAF_ERR_OOM;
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
    } catch (const std::bad_alloc &) {
        return ZLAF_ERR_OOM;
    }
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
    try {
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
    } catch (const std::bad_alloc &) {
        return ZLAF_ERR_OOM;
    }
}

} // extern "C"
