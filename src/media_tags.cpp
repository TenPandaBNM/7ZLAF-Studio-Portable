#include "zlaf/zlaf_core.h"

#include "aiff_reader.hpp"
#include "sha256.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

void copy_str(char *dst, size_t cap, std::string_view src) {
    if (!dst || cap == 0) return;
    size_t n = std::min(cap - 1, src.size());
    if (n > 0) std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

std::string to_lower_ascii(std::string_view sv) {
    std::string out(sv);
    for (char &c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

std::string trim_nulls_and_ws(std::string_view sv) {
    size_t b = 0;
    while (b < sv.size() && (sv[b] == '\0' || static_cast<unsigned char>(sv[b]) <= 0x20u)) ++b;
    size_t e = sv.size();
    while (e > b && (sv[e - 1] == '\0' || static_cast<unsigned char>(sv[e - 1]) <= 0x20u)) --e;
    return std::string(sv.substr(b, e - b));
}

inline uint16_t rd_u16_be(const uint8_t *p) noexcept {
    return (static_cast<uint16_t>(p[0]) << 8) | static_cast<uint16_t>(p[1]);
}
inline uint32_t rd_u24_be(const uint8_t *p) noexcept {
    return (static_cast<uint32_t>(p[0]) << 16) | (static_cast<uint32_t>(p[1]) << 8) | static_cast<uint32_t>(p[2]);
}
inline uint32_t rd_u32_be(const uint8_t *p) noexcept {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
}
inline uint64_t rd_u64_be(const uint8_t *p) noexcept {
    return (static_cast<uint64_t>(rd_u32_be(p)) << 32) | static_cast<uint64_t>(rd_u32_be(p + 4));
}
inline uint16_t rd_u16_le(const uint8_t *p) noexcept {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}
inline uint32_t rd_u32_le(const uint8_t *p) noexcept {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}
inline uint64_t rd_u64_le(const uint8_t *p) noexcept {
    return static_cast<uint64_t>(rd_u32_le(p)) | (static_cast<uint64_t>(rd_u32_le(p + 4)) << 32);
}

inline uint32_t rd_synchsafe32(const uint8_t *p) noexcept {
    return ((static_cast<uint32_t>(p[0]) & 0x7Fu) << 21) |
           ((static_cast<uint32_t>(p[1]) & 0x7Fu) << 14) |
           ((static_cast<uint32_t>(p[2]) & 0x7Fu) << 7) |
           (static_cast<uint32_t>(p[3]) & 0x7Fu);
}

inline void wr_u24_be(std::vector<uint8_t> &b, uint32_t v) {
    b.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    b.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    b.push_back(static_cast<uint8_t>(v & 0xFFu));
}
inline void wr_u32_be(std::vector<uint8_t> &b, uint32_t v) {
    b.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
    b.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    b.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    b.push_back(static_cast<uint8_t>(v & 0xFFu));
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
inline void wr_synchsafe32(std::vector<uint8_t> &b, uint32_t v) {
    b.push_back(static_cast<uint8_t>((v >> 21) & 0x7Fu));
    b.push_back(static_cast<uint8_t>((v >> 14) & 0x7Fu));
    b.push_back(static_cast<uint8_t>((v >> 7) & 0x7Fu));
    b.push_back(static_cast<uint8_t>(v & 0x7Fu));
}

void set_artwork(zlaf_media_tags_t *out, const uint8_t *art, size_t len, std::string_view source) {
    if (!out || !art || len == 0) return;
    std::free(out->artwork_data);
    out->artwork_data = static_cast<uint8_t *>(std::malloc(len));
    if (!out->artwork_data) {
        out->artwork_len = 0;
        return;
    }
    std::memcpy(out->artwork_data, art, len);
    out->artwork_len = len;
    auto mime = zlaf::detect_image_mime(art, len);
    copy_str(out->artwork_mime, sizeof(out->artwork_mime), mime);
    copy_str(out->artwork_source, sizeof(out->artwork_source), source);
}

/* Base64 encode/decode for Ogg/Opus METADATA_BLOCK_PICTURE */
std::string base64_encode(const uint8_t *data, size_t len) {
    static constexpr char TBL[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((len + 2) / 3) * 4);
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = static_cast<uint32_t>(data[i]) << 16;
        if (i + 1 < len) v |= static_cast<uint32_t>(data[i + 1]) << 8;
        if (i + 2 < len) v |= static_cast<uint32_t>(data[i + 2]);
        out.push_back(TBL[(v >> 18) & 0x3Fu]);
        out.push_back(TBL[(v >> 12) & 0x3Fu]);
        out.push_back((i + 1 < len) ? TBL[(v >> 6) & 0x3Fu] : '=');
        out.push_back((i + 2 < len) ? TBL[v & 0x3Fu] : '=');
    }
    return out;
}

bool base64_decode(std::string_view in, std::vector<uint8_t> &out) {
    auto val_of = [](unsigned char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return 26 + (c - 'a');
        if (c >= '0' && c <= '9') return 52 + (c - '0');
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    };
    out.clear();
    out.reserve((in.size() * 3) / 4);
    uint32_t buf = 0;
    int bits = 0;
    for (unsigned char c : in) {
        if (c <= 0x20u) continue;
        if (c == '=') break;
        int v = val_of(c);
        if (v < 0) return false;
        buf = (buf << 6) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<uint8_t>((buf >> bits) & 0xFFu));
        }
    }
    return true;
}

/* FLAC PICTURE block serializer & parser (shared by FLAC and Ogg/Opus) */
std::vector<uint8_t> build_flac_picture_block(const uint8_t *img, size_t img_len) {
    std::string mime = zlaf::detect_image_mime(img, img_len);
    std::string desc = "Cover";
    std::vector<uint8_t> b;
    b.reserve(32 + mime.size() + desc.size() + img_len);
    wr_u32_be(b, 3u); /* Type 3: Cover (front) */
    wr_u32_be(b, static_cast<uint32_t>(mime.size()));
    b.insert(b.end(), mime.begin(), mime.end());
    wr_u32_be(b, static_cast<uint32_t>(desc.size()));
    b.insert(b.end(), desc.begin(), desc.end());
    wr_u32_be(b, 0u); /* width */
    wr_u32_be(b, 0u); /* height */
    wr_u32_be(b, 0u); /* depth */
    wr_u32_be(b, 0u); /* indexed colors */
    wr_u32_be(b, static_cast<uint32_t>(img_len));
    if (img && img_len > 0) b.insert(b.end(), img, img + img_len);
    return b;
}

bool parse_flac_picture_block(const uint8_t *p, size_t len, std::vector<uint8_t> &img_out) {
    if (len < 32) return false;
    size_t pos = 4; /* picture type */
    uint32_t mime_len = rd_u32_be(p + pos); pos += 4;
    if (pos + mime_len + 4 > len) return false;
    pos += mime_len;
    uint32_t desc_len = rd_u32_be(p + pos); pos += 4;
    if (pos + desc_len + 20 > len) return false;
    pos += desc_len + 16; /* skip width, height, depth, colors */
    uint32_t data_len = rd_u32_be(p + pos); pos += 4;
    if (pos + data_len > len) return false;
    img_out.assign(p + pos, p + pos + data_len);
    return !img_out.empty();
}

/* Vorbis comment block parser & builder (shared by FLAC, Ogg Vorbis, Ogg Opus) */
struct VorbisComments {
    std::string vendor = "7ZLAF-in-C-Major";
    std::vector<std::pair<std::string, std::string>> entries;
};

bool parse_vorbis_comments(const uint8_t *p, size_t len, VorbisComments &vc) {
    if (len < 8) return false;
    uint32_t vlen = rd_u32_le(p);
    size_t pos = 4;
    if (pos + vlen + 4 > len) return false;
    vc.vendor.assign(reinterpret_cast<const char *>(p + pos), vlen);
    pos += vlen;
    uint32_t count = rd_u32_le(p + pos); pos += 4;
    vc.entries.clear();
    for (uint32_t i = 0; i < count && pos + 4 <= len; ++i) {
        uint32_t clen = rd_u32_le(p + pos); pos += 4;
        if (pos + clen > len) break;
        std::string_view sv(reinterpret_cast<const char *>(p + pos), clen);
        pos += clen;
        size_t eq = sv.find('=');
        if (eq != std::string_view::npos && eq > 0) {
            vc.entries.emplace_back(std::string(sv.substr(0, eq)), std::string(sv.substr(eq + 1)));
        }
    }
    return true;
}

std::vector<uint8_t> serialize_vorbis_comments(const VorbisComments &vc) {
    std::vector<uint8_t> out;
    wr_u32_le(out, static_cast<uint32_t>(vc.vendor.size()));
    out.insert(out.end(), vc.vendor.begin(), vc.vendor.end());
    wr_u32_le(out, static_cast<uint32_t>(vc.entries.size()));
    for (const auto &[k, v] : vc.entries) {
        std::string line = k + "=" + v;
        wr_u32_le(out, static_cast<uint32_t>(line.size()));
        out.insert(out.end(), line.begin(), line.end());
    }
    return out;
}

void apply_vorbis_to_media_tags(const VorbisComments &vc, zlaf_media_tags_t *out, std::string_view art_src) {
    for (const auto &[raw_k, raw_v] : vc.entries) {
        std::string k = to_lower_ascii(raw_k);
        std::string v = trim_nulls_and_ws(raw_v);
        if (v.empty()) continue;
        if (k == "title" && out->title[0] == '\0') copy_str(out->title, sizeof(out->title), v);
        else if ((k == "artist" || k == "albumartist") && out->artist[0] == '\0') copy_str(out->artist, sizeof(out->artist), v);
        else if (k == "album" && out->album[0] == '\0') copy_str(out->album, sizeof(out->album), v);
        else if ((k == "date" || k == "year") && out->year[0] == '\0') copy_str(out->year, sizeof(out->year), std::string_view(v).substr(0, std::min<size_t>(4, v.size())));
        else if (k == "genre" && out->genre[0] == '\0') copy_str(out->genre, sizeof(out->genre), v);
        else if ((k == "tracknumber" || k == "track") && out->track_number[0] == '\0') copy_str(out->track_number, sizeof(out->track_number), v);
        else if (k == "metadata_block_picture" && !out->artwork_data) {
            std::vector<uint8_t> pic_blk, img;
            if (base64_decode(v, pic_blk) && parse_flac_picture_block(pic_blk.data(), pic_blk.size(), img)) {
                set_artwork(out, img.data(), img.size(), art_src);
            }
        }
    }
}

void update_vorbis_entries(
    VorbisComments &vc,
    const zlaf_media_tags_t *nt,
    bool apply_text,
    bool apply_art_b64,
    bool remove_art
) {
    auto erase_keys = [&](std::initializer_list<const char *> keys) {
        vc.entries.erase(
            std::remove_if(vc.entries.begin(), vc.entries.end(), [&](const auto &kv) {
                std::string lk = to_lower_ascii(kv.first);
                for (const char *t : keys) if (lk == t) return true;
                return false;
            }),
            vc.entries.end()
        );
    };
    if (apply_text && nt) {
        erase_keys({"title", "artist", "album", "date", "year", "genre", "tracknumber"});
        if (nt->title[0]) vc.entries.emplace_back("TITLE", nt->title);
        if (nt->artist[0]) vc.entries.emplace_back("ARTIST", nt->artist);
        if (nt->album[0]) vc.entries.emplace_back("ALBUM", nt->album);
        if (nt->year[0]) vc.entries.emplace_back("DATE", nt->year);
        if (nt->genre[0]) vc.entries.emplace_back("GENRE", nt->genre);
        if (nt->track_number[0]) vc.entries.emplace_back("TRACKNUMBER", nt->track_number);
    }
    if (remove_art) {
        erase_keys({"metadata_block_picture"});
    } else if (apply_art_b64 && nt && nt->artwork_data && nt->artwork_len > 0) {
        erase_keys({"metadata_block_picture"});
        auto pic = build_flac_picture_block(nt->artwork_data, nt->artwork_len);
        vc.entries.emplace_back("METADATA_BLOCK_PICTURE", base64_encode(pic.data(), pic.size()));
    }
}

/* =========================== 1. FLAC (write) =========================== */
int write_flac_tags(
    const std::filesystem::path &path,
    const std::vector<uint8_t> &raw,
    const zlaf_media_tags_t *nt,
    bool apply_text,
    bool apply_art,
    bool remove_art
) {
    if (raw.size() < 8 || std::memcmp(raw.data(), "fLaC", 4) != 0) return ZLAF_ERR_CORRUPT;

    struct Block { uint8_t type; std::vector<uint8_t> payload; };
    std::vector<Block> blocks;
    VorbisComments vc;
    bool had_vc = false;

    size_t pos = 4;
    bool last = false;
    while (!last && pos + 4 <= raw.size()) {
        last = (raw[pos] & 0x80u) != 0;
        uint8_t btype = raw[pos] & 0x7Fu;
        uint32_t blen = rd_u24_be(raw.data() + pos + 1);
        pos += 4;
        if (pos + blen > raw.size()) return ZLAF_ERR_CORRUPT;
        if (btype == 1) { /* drop old PADDING; we'll emit clean block headers */
            pos += blen;
            continue;
        }
        if (btype == 4 && !had_vc) {
            parse_vorbis_comments(raw.data() + pos, blen, vc);
            had_vc = true;
            pos += blen;
            continue;
        }
        if (btype == 6 && (remove_art || (apply_art && nt && nt->artwork_data && nt->artwork_len > 0))) {
            pos += blen;
            continue;
        }
        blocks.push_back({btype, std::vector<uint8_t>(raw.data() + pos, raw.data() + pos + blen)});
        pos += blen;
    }
    if (blocks.empty() || blocks[0].type != 0) return ZLAF_ERR_CORRUPT;

    update_vorbis_entries(vc, nt, apply_text, false, remove_art);
    auto vc_bytes = serialize_vorbis_comments(vc);
    if (vc_bytes.size() > 0xFFFFFFu) return ZLAF_ERR_UNSUPPORTED;
    blocks.insert(blocks.begin() + 1, Block{4, std::move(vc_bytes)});

    if (!remove_art && apply_art && nt && nt->artwork_data && nt->artwork_len > 0) {
        auto pic_bytes = build_flac_picture_block(nt->artwork_data, nt->artwork_len);
        if (pic_bytes.size() > 0xFFFFFFu) return ZLAF_ERR_UNSUPPORTED;
        blocks.push_back(Block{6, std::move(pic_bytes)});
    }

    std::vector<uint8_t> out = {'f', 'L', 'a', 'C'};
    for (size_t i = 0; i < blocks.size(); ++i) {
        bool is_last = (i + 1 == blocks.size());
        out.push_back(static_cast<uint8_t>(blocks[i].type | (is_last ? 0x80u : 0x00u)));
        wr_u24_be(out, static_cast<uint32_t>(blocks[i].payload.size()));
        out.insert(out.end(), blocks[i].payload.begin(), blocks[i].payload.end());
    }
    out.insert(out.end(), raw.begin() + static_cast<std::ptrdiff_t>(pos), raw.end());

    int err = ZLAF_OK;
    return zlaf::write_file_bytes_atomic(path, out.data(), out.size(), true, err) ? ZLAF_OK : err;
}

/* =========================== 2. MP3 / ID3v2 =========================== */
std::string decode_id3_text(uint8_t enc, const uint8_t *p, size_t len) {
    if (len == 0) return {};
    if (enc == 0 || enc == 3) { /* ISO-8859-1 or UTF-8 */
        if (enc == 3) return trim_nulls_and_ws(std::string_view(reinterpret_cast<const char *>(p), len));
        std::string u8;
        for (size_t i = 0; i < len && p[i] != 0; ++i) {
            uint8_t c = p[i];
            if (c < 0x80u) u8.push_back(static_cast<char>(c));
            else {
                u8.push_back(static_cast<char>(0xC0u | (c >> 6)));
                u8.push_back(static_cast<char>(0x80u | (c & 0x3Fu)));
            }
        }
        return trim_nulls_and_ws(u8);
    }
    /* UTF-16 with BOM (1) or UTF-16BE (2) */
    bool big = (enc == 2);
    size_t pos = 0;
    if (enc == 1 && len >= 2) {
        if (p[0] == 0xFEu && p[1] == 0xFFu) { big = true; pos = 2; }
        else if (p[0] == 0xFFu && p[1] == 0xFEu) { big = false; pos = 2; }
    }
    std::string u8;
    while (pos + 2 <= len) {
        uint16_t cu = big ? rd_u16_be(p + pos) : rd_u16_le(p + pos);
        pos += 2;
        if (cu == 0) break;
        uint32_t cp = cu;
        if (cu >= 0xD800u && cu <= 0xDBFFu && pos + 2 <= len) {
            uint16_t cu2 = big ? rd_u16_be(p + pos) : rd_u16_le(p + pos);
            if (cu2 >= 0xDC00u && cu2 <= 0xDFFFu) {
                pos += 2;
                cp = 0x10000u + (((static_cast<uint32_t>(cu) - 0xD800u) << 10) | (static_cast<uint32_t>(cu2) - 0xDC00u));
            }
        }
        if (cp <= 0x7Fu) u8.push_back(static_cast<char>(cp));
        else if (cp <= 0x7FFu) {
            u8.push_back(static_cast<char>(0xC0u | (cp >> 6)));
            u8.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else if (cp <= 0xFFFFu) {
            u8.push_back(static_cast<char>(0xE0u | (cp >> 12)));
            u8.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            u8.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else {
            u8.push_back(static_cast<char>(0xF0u | (cp >> 18)));
            u8.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
            u8.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            u8.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        }
    }
    return trim_nulls_and_ws(u8);
}

void parse_id3v2_blob(const uint8_t *data, size_t len, zlaf_media_tags_t *out, size_t &tag_total_bytes_out) {
    tag_total_bytes_out = 0;
    if (len < 10 || std::memcmp(data, "ID3", 3) != 0) return;
    uint8_t ver = data[3];
    uint8_t flags = data[5];
    uint32_t tag_sz = rd_synchsafe32(data + 6);
    size_t end_pos = std::min(len, static_cast<size_t>(10 + tag_sz));
    tag_total_bytes_out = std::min(len, static_cast<size_t>(10 + tag_sz + ((flags & 0x10u) ? 10u : 0u)));
    if (ver < 3 || ver > 4) return;

    size_t pos = 10;
    if (flags & 0x40u) { /* Extended header */
        if (pos + 4 > end_pos) return;
        uint64_t ext_sz = (ver == 4)
            ? static_cast<uint64_t>(rd_synchsafe32(data + pos))
            : (static_cast<uint64_t>(rd_u32_be(data + pos)) + 4ULL);
        if (ext_sz < 4ULL || ext_sz > static_cast<uint64_t>(end_pos - pos)) return;
        pos += static_cast<size_t>(ext_sz);
    }

    while (pos + 10 <= end_pos) {
        if (data[pos] == 0) break;
        std::string_view fid(reinterpret_cast<const char *>(data + pos), 4);
        uint32_t fsz = (ver == 4) ? rd_synchsafe32(data + pos + 4) : rd_u32_be(data + pos + 4);
        pos += 10;
        if (fsz == 0 || pos + fsz > end_pos) break;
        const uint8_t *fp = data + pos;

        if (fid[0] == 'T' && fid != "TXXX") {
            std::string txt = decode_id3_text(fp[0], fp + 1, fsz - 1);
            if (!txt.empty()) {
                if (fid == "TIT2" && !out->title[0]) copy_str(out->title, sizeof(out->title), txt);
                else if ((fid == "TPE1" || fid == "TPE2") && !out->artist[0]) copy_str(out->artist, sizeof(out->artist), txt);
                else if (fid == "TALB" && !out->album[0]) copy_str(out->album, sizeof(out->album), txt);
                else if ((fid == "TDRC" || fid == "TYER") && !out->year[0]) copy_str(out->year, sizeof(out->year), std::string_view(txt).substr(0, std::min<size_t>(4, txt.size())));
                else if (fid == "TCON" && !out->genre[0]) copy_str(out->genre, sizeof(out->genre), txt);
                else if (fid == "TRCK" && !out->track_number[0]) copy_str(out->track_number, sizeof(out->track_number), txt);
            }
        } else if (fid == "APIC" && fsz > 4 && !out->artwork_data) {
            uint8_t enc = fp[0];
            size_t i = 1;
            while (i < fsz && fp[i] != 0) ++i; /* MIME */
            if (i + 2 < fsz) {
                ++i; /* skip NUL */
                ++i; /* skip picture type */
                if (enc == 1 || enc == 2) {
                    while (i + 1 < fsz && !(fp[i] == 0 && fp[i + 1] == 0)) i += 2;
                    i += 2;
                } else {
                    while (i < fsz && fp[i] != 0) ++i;
                    ++i;
                }
                if (i < fsz) {
                    set_artwork(out, fp + i, fsz - i, "Embedded ID3");
                }
            }
        }
        pos += fsz;
    }
}

std::vector<uint8_t> build_id3v24_tag(
    const uint8_t *existing_data,
    size_t existing_len,
    const zlaf_media_tags_t *nt,
    bool apply_text,
    bool apply_art,
    bool remove_art,
    size_t &old_tag_len_out
) {
    old_tag_len_out = 0;
    struct RawFrame { std::string id; std::vector<uint8_t> body; };
    std::vector<RawFrame> preserved;

    if (existing_len >= 10 && std::memcmp(existing_data, "ID3", 3) == 0) {
        uint8_t ver = existing_data[3];
        uint8_t flags = existing_data[5];
        uint32_t tsz = rd_synchsafe32(existing_data + 6);
        old_tag_len_out = std::min(existing_len, static_cast<size_t>(10 + tsz + ((flags & 0x10u) ? 10u : 0u)));
        size_t end_pos = std::min(existing_len, static_cast<size_t>(10 + tsz));
        if ((ver == 3 || ver == 4) && !(flags & 0x40u)) {
            size_t pos = 10;
            while (pos + 10 <= end_pos && existing_data[pos] != 0) {
                std::string fid(reinterpret_cast<const char *>(existing_data + pos), 4);
                uint32_t fsz = (ver == 4) ? rd_synchsafe32(existing_data + pos + 4) : rd_u32_be(existing_data + pos + 4);
                uint8_t fflags1 = existing_data[pos + 8];
                uint8_t fflags2 = existing_data[pos + 9];
                pos += 10;
                if (fsz == 0 || pos + fsz > end_pos) break;
                bool is_managed_text = (fid == "TIT2" || fid == "TPE1" || fid == "TALB" ||
                                        fid == "TDRC" || fid == "TYER" || fid == "TCON" || fid == "TRCK");
                bool is_apic = (fid == "APIC");
                if (fflags1 == 0 && fflags2 == 0) {
                    if ((is_managed_text && !apply_text) ||
                        (is_apic && !remove_art && !(apply_art && nt && nt->artwork_data && nt->artwork_len > 0)) ||
                        (!is_managed_text && !is_apic)) {
                        preserved.push_back({fid, std::vector<uint8_t>(existing_data + pos, existing_data + pos + fsz)});
                    }
                }
                pos += fsz;
            }
        }
    }

    auto add_text_frame = [&](const char *fid, const char *val) {
        if (!val || !val[0]) return;
        std::string_view sv(val);
        std::vector<uint8_t> body;
        body.reserve(1 + sv.size());
        body.push_back(3); /* UTF-8 */
        body.insert(body.end(), sv.begin(), sv.end());
        preserved.push_back({fid, std::move(body)});
    };

    if (apply_text && nt) {
        add_text_frame("TIT2", nt->title);
        add_text_frame("TPE1", nt->artist);
        add_text_frame("TALB", nt->album);
        add_text_frame("TDRC", nt->year);
        add_text_frame("TCON", nt->genre);
        add_text_frame("TRCK", nt->track_number);
    }
    if (!remove_art && apply_art && nt && nt->artwork_data && nt->artwork_len > 0) {
        std::string mime = zlaf::detect_image_mime(nt->artwork_data, nt->artwork_len);
        if (mime == "application/octet-stream") mime = "image/jpeg";
        std::vector<uint8_t> body;
        body.push_back(3); /* UTF-8 */
        body.insert(body.end(), mime.begin(), mime.end());
        body.push_back(0);
        body.push_back(3); /* Cover (front) */
        const char *desc = "Cover";
        body.insert(body.end(), desc, desc + 5);
        body.push_back(0);
        body.insert(body.end(), nt->artwork_data, nt->artwork_data + nt->artwork_len);
        preserved.push_back({"APIC", std::move(body)});
    }

    std::vector<uint8_t> frames_buf;
    for (const auto &fr : preserved) {
        if (fr.id.size() != 4 || fr.body.empty()) continue;
        frames_buf.insert(frames_buf.end(), fr.id.begin(), fr.id.end());
        wr_synchsafe32(frames_buf, static_cast<uint32_t>(fr.body.size()));
        frames_buf.push_back(0);
        frames_buf.push_back(0);
        frames_buf.insert(frames_buf.end(), fr.body.begin(), fr.body.end());
    }

    std::vector<uint8_t> tag = {'I', 'D', '3', 0x04, 0x00, 0x00};
    wr_synchsafe32(tag, static_cast<uint32_t>(frames_buf.size()));
    tag.insert(tag.end(), frames_buf.begin(), frames_buf.end());
    return tag;
}

/* =========================== 3. M4A / MP4 (ISO BMFF) =========================== */
struct AtomSpan {
    std::string type;
    size_t start = 0;
    size_t hdr_len = 0;
    size_t total_len = 0;
    size_t payload_start() const { return start + hdr_len; }
    size_t payload_len() const { return total_len - hdr_len; }
};

bool next_mp4_atom(const uint8_t *data, size_t end_off, size_t &pos, AtomSpan &out) {
    if (pos + 8 > end_off) return false;
    uint64_t sz = rd_u32_be(data + pos);
    std::string type(reinterpret_cast<const char *>(data + pos + 4), 4);
    size_t hlen = 8;
    if (sz == 1) {
        if (pos + 16 > end_off) return false;
        sz = rd_u64_be(data + pos + 8);
        hlen = 16;
    } else if (sz == 0) {
        sz = end_off - pos;
    }
    if (sz < hlen || pos + sz > end_off) return false;
    out = {std::move(type), pos, hlen, static_cast<size_t>(sz)};
    pos += static_cast<size_t>(sz);
    return true;
}

bool find_child_atom(const uint8_t *data, size_t start, size_t end_off, std::string_view want, AtomSpan &found) {
    size_t pos = start;
    AtomSpan a;
    while (next_mp4_atom(data, end_off, pos, a)) {
        if (a.type == want) {
            found = a;
            return true;
        }
    }
    return false;
}

int read_mp4_tags(const std::vector<uint8_t> &raw, zlaf_media_tags_t *out) {
    AtomSpan moov;
    if (!find_child_atom(raw.data(), 0, raw.size(), "moov", moov)) return ZLAF_ERR_CORRUPT;

    AtomSpan mvhd;
    if (find_child_atom(raw.data(), moov.payload_start(), moov.start + moov.total_len, "mvhd", mvhd)) {
        const uint8_t *p = raw.data() + mvhd.payload_start();
        size_t plen = mvhd.payload_len();
        if (plen >= 20 && p[0] == 0) {
            uint32_t ts = rd_u32_be(p + 12);
            uint32_t dur = rd_u32_be(p + 16);
            if (ts > 0) out->duration_sec = static_cast<double>(dur) / static_cast<double>(ts);
        } else if (plen >= 32 && p[0] == 1) {
            uint32_t ts = rd_u32_be(p + 20);
            uint64_t dur = rd_u64_be(p + 24);
            if (ts > 0) out->duration_sec = static_cast<double>(dur) / static_cast<double>(ts);
        }
    }

    AtomSpan udta, meta, ilst;
    if (!find_child_atom(raw.data(), moov.payload_start(), moov.start + moov.total_len, "udta", udta)) return ZLAF_OK;
    if (!find_child_atom(raw.data(), udta.payload_start(), udta.start + udta.total_len, "meta", meta)) return ZLAF_OK;
    size_t meta_children = meta.payload_start() + 4; /* FullBox version+flags */
    if (meta_children > meta.start + meta.total_len) return ZLAF_OK;
    if (!find_child_atom(raw.data(), meta_children, meta.start + meta.total_len, "ilst", ilst)) return ZLAF_OK;

    size_t pos = ilst.payload_start();
    size_t ilst_end = ilst.start + ilst.total_len;
    AtomSpan item;
    while (next_mp4_atom(raw.data(), ilst_end, pos, item)) {
        AtomSpan data_atom;
        if (!find_child_atom(raw.data(), item.payload_start(), item.start + item.total_len, "data", data_atom)) continue;
        if (data_atom.payload_len() < 8) continue;
        const uint8_t *dp = raw.data() + data_atom.payload_start();
        uint32_t dtype = rd_u32_be(dp);
        const uint8_t *val_p = dp + 8;
        size_t val_len = data_atom.payload_len() - 8;

        if (item.type == "covr" && val_len > 0 && !out->artwork_data) {
            set_artwork(out, val_p, val_len, "Embedded MP4");
        } else if (item.type == "trkn" && val_len >= 4 && !out->track_number[0]) {
            uint16_t trk = rd_u16_be(val_p + 2);
            if (trk > 0) copy_str(out->track_number, sizeof(out->track_number), std::to_string(trk));
        } else if (dtype == 1 && val_len > 0) { /* UTF-8 text */
            std::string s = trim_nulls_and_ws(std::string_view(reinterpret_cast<const char *>(val_p), val_len));
            if (s.empty()) continue;
            if (item.type == "\xA9nam" && !out->title[0]) copy_str(out->title, sizeof(out->title), s);
            else if ((item.type == "\xA9" "ART" || item.type == "aART") && !out->artist[0]) copy_str(out->artist, sizeof(out->artist), s);
            else if (item.type == "\xA9" "alb" && !out->album[0]) copy_str(out->album, sizeof(out->album), s);
            else if (item.type == "\xA9" "day" && !out->year[0]) copy_str(out->year, sizeof(out->year), std::string_view(s).substr(0, std::min<size_t>(4, s.size())));
            else if (item.type == "\xA9" "gen" && !out->genre[0]) copy_str(out->genre, sizeof(out->genre), s);
        }
    }
    return ZLAF_OK;
}

std::vector<uint8_t> wrap_mp4_atom(const char type[4], const std::vector<uint8_t> &payload) {
    std::vector<uint8_t> out;
    out.reserve(8 + payload.size());
    wr_u32_be(out, static_cast<uint32_t>(8 + payload.size()));
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
}

void shift_mp4_chunk_offsets_recursive(uint8_t *data, size_t start, size_t end_off, uint64_t threshold, int64_t delta) {
    static const char *CONTAINERS[] = {"moov", "trak", "mdia", "minf", "stbl", "edts", "dinf"};
    size_t pos = start;
    AtomSpan a;
    while (next_mp4_atom(data, end_off, pos, a)) {
        bool is_cont = false;
        for (const char *c : CONTAINERS) if (a.type == c) { is_cont = true; break; }
        if (is_cont) {
            shift_mp4_chunk_offsets_recursive(data, a.payload_start(), a.start + a.total_len, threshold, delta);
        } else if (a.type == "stco" && a.payload_len() >= 8) {
            uint8_t *p = data + a.payload_start();
            uint32_t cnt = rd_u32_be(p + 4);
            if (8ULL + static_cast<uint64_t>(cnt) * 4ULL <= a.payload_len()) {
                for (uint32_t i = 0; i < cnt; ++i) {
                    uint32_t off = rd_u32_be(p + 8 + i * 4);
                    if (off >= threshold) {
                        uint32_t noff = static_cast<uint32_t>(static_cast<int64_t>(off) + delta);
                        p[8 + i * 4]     = static_cast<uint8_t>((noff >> 24) & 0xFFu);
                        p[8 + i * 4 + 1] = static_cast<uint8_t>((noff >> 16) & 0xFFu);
                        p[8 + i * 4 + 2] = static_cast<uint8_t>((noff >> 8) & 0xFFu);
                        p[8 + i * 4 + 3] = static_cast<uint8_t>(noff & 0xFFu);
                    }
                }
            }
        } else if (a.type == "co64" && a.payload_len() >= 8) {
            uint8_t *p = data + a.payload_start();
            uint32_t cnt = rd_u32_be(p + 4);
            if (8ULL + static_cast<uint64_t>(cnt) * 8ULL <= a.payload_len()) {
                for (uint32_t i = 0; i < cnt; ++i) {
                    uint64_t off = rd_u64_be(p + 8 + i * 8);
                    if (off >= threshold) {
                        uint64_t noff = static_cast<uint64_t>(static_cast<int64_t>(off) + delta);
                        for (int b = 0; b < 8; ++b) {
                            p[8 + i * 8 + b] = static_cast<uint8_t>((noff >> (56 - 8 * b)) & 0xFFu);
                        }
                    }
                }
            }
        }
    }
}

int write_mp4_tags(
    const std::filesystem::path &path,
    const std::vector<uint8_t> &raw,
    const zlaf_media_tags_t *nt,
    bool apply_text,
    bool apply_art,
    bool remove_art
) {
    AtomSpan moov;
    if (!find_child_atom(raw.data(), 0, raw.size(), "moov", moov) || moov.hdr_len != 8) {
        return ZLAF_ERR_CORRUPT;
    }

    /* Collect existing non-managed ilst items if present */
    std::vector<uint8_t> new_ilst_payload;
    AtomSpan udta, meta, ilst;
    bool have_udta = find_child_atom(raw.data(), moov.payload_start(), moov.start + moov.total_len, "udta", udta);
    bool have_meta = have_udta && find_child_atom(raw.data(), udta.payload_start(), udta.start + udta.total_len, "meta", meta);
    bool have_ilst = have_meta && (meta.payload_len() >= 4) &&
                     find_child_atom(raw.data(), meta.payload_start() + 4, meta.start + meta.total_len, "ilst", ilst);

    if (have_ilst) {
        size_t pos = ilst.payload_start();
        size_t iend = ilst.start + ilst.total_len;
        AtomSpan it;
        while (next_mp4_atom(raw.data(), iend, pos, it)) {
            bool is_text_key = (it.type == "\xA9nam" || it.type == "\xA9" "ART" || it.type == "\xA9" "alb" ||
                                it.type == "\xA9" "day" || it.type == "\xA9" "gen" || it.type == "trkn");
            bool is_covr = (it.type == "covr");
            if ((is_text_key && apply_text) ||
                (is_covr && (remove_art || (apply_art && nt && nt->artwork_data && nt->artwork_len > 0)))) {
                continue;
            }
            new_ilst_payload.insert(
                new_ilst_payload.end(),
                raw.begin() + static_cast<std::ptrdiff_t>(it.start),
                raw.begin() + static_cast<std::ptrdiff_t>(it.start + it.total_len)
            );
        }
    }

    auto append_ilst_data_item = [&](const char key[4], uint32_t dtype, const uint8_t *v, size_t vlen) {
        std::vector<uint8_t> dp;
        dp.reserve(8 + vlen);
        wr_u32_be(dp, dtype);
        wr_u32_be(dp, 0u);
        if (v && vlen > 0) dp.insert(dp.end(), v, v + vlen);
        auto data_box = wrap_mp4_atom("data", dp);
        auto item_box = wrap_mp4_atom(key, data_box);
        new_ilst_payload.insert(new_ilst_payload.end(), item_box.begin(), item_box.end());
    };

    if (apply_text && nt) {
        if (nt->title[0]) append_ilst_data_item("\xA9nam", 1u, reinterpret_cast<const uint8_t *>(nt->title), std::strlen(nt->title));
        if (nt->artist[0]) append_ilst_data_item("\xA9" "ART", 1u, reinterpret_cast<const uint8_t *>(nt->artist), std::strlen(nt->artist));
        if (nt->album[0]) append_ilst_data_item("\xA9" "alb", 1u, reinterpret_cast<const uint8_t *>(nt->album), std::strlen(nt->album));
        if (nt->year[0]) append_ilst_data_item("\xA9" "day", 1u, reinterpret_cast<const uint8_t *>(nt->year), std::strlen(nt->year));
        if (nt->genre[0]) append_ilst_data_item("\xA9" "gen", 1u, reinterpret_cast<const uint8_t *>(nt->genre), std::strlen(nt->genre));
        if (nt->track_number[0]) {
            int trk = std::atoi(nt->track_number);
            if (trk > 0) {
                uint8_t tb[8] = {0, 0, static_cast<uint8_t>((trk >> 8) & 0xFF), static_cast<uint8_t>(trk & 0xFF), 0, 0, 0, 0};
                append_ilst_data_item("trkn", 0u, tb, sizeof(tb));
            }
        }
    }
    if (!remove_art && apply_art && nt && nt->artwork_data && nt->artwork_len > 0) {
        auto mime = zlaf::detect_image_mime(nt->artwork_data, nt->artwork_len);
        uint32_t img_type = (mime == "image/png") ? 14u : 13u; /* 14=PNG, 13=JPEG */
        append_ilst_data_item("covr", img_type, nt->artwork_data, nt->artwork_len);
    }

    auto new_ilst_box = wrap_mp4_atom("ilst", new_ilst_payload);

    /* Build clean meta box (4-byte FullBox header + hdlr('mdir'/'appl') + ilst) */
    std::vector<uint8_t> meta_payload = {0, 0, 0, 0};
    if (have_meta && meta.payload_len() >= 4) {
        size_t pos = meta.payload_start() + 4;
        size_t mend = meta.start + meta.total_len;
        AtomSpan mc;
        bool copied_hdlr = false;
        while (next_mp4_atom(raw.data(), mend, pos, mc)) {
            if (mc.type == "ilst" || mc.type == "free") continue;
            if (mc.type == "hdlr") copied_hdlr = true;
            meta_payload.insert(meta_payload.end(), raw.begin() + static_cast<std::ptrdiff_t>(mc.start),
                                                   raw.begin() + static_cast<std::ptrdiff_t>(mc.start + mc.total_len));
        }
        if (!copied_hdlr) {
            static const uint8_t HDLR_PAYLOAD[25] = {
                0,0,0,0, 0,0,0,0, 'm','d','i','r', 'a','p','p','l', 0,0,0,0, 0,0,0,0, 0
            };
            auto hbox = wrap_mp4_atom("hdlr", std::vector<uint8_t>(HDLR_PAYLOAD, HDLR_PAYLOAD + 25));
            meta_payload.insert(meta_payload.begin() + 4, hbox.begin(), hbox.end());
        }
    } else {
        static const uint8_t HDLR_PAYLOAD[25] = {
            0,0,0,0, 0,0,0,0, 'm','d','i','r', 'a','p','p','l', 0,0,0,0, 0,0,0,0, 0
        };
        auto hbox = wrap_mp4_atom("hdlr", std::vector<uint8_t>(HDLR_PAYLOAD, HDLR_PAYLOAD + 25));
        meta_payload.insert(meta_payload.end(), hbox.begin(), hbox.end());
    }
    meta_payload.insert(meta_payload.end(), new_ilst_box.begin(), new_ilst_box.end());
    auto new_meta_box = wrap_mp4_atom("meta", meta_payload);

    /* Build clean udta box */
    std::vector<uint8_t> udta_payload;
    if (have_udta) {
        size_t pos = udta.payload_start();
        size_t uend = udta.start + udta.total_len;
        AtomSpan uc;
        while (next_mp4_atom(raw.data(), uend, pos, uc)) {
            if (uc.type == "meta" || uc.type == "free") continue;
            udta_payload.insert(udta_payload.end(), raw.begin() + static_cast<std::ptrdiff_t>(uc.start),
                                                    raw.begin() + static_cast<std::ptrdiff_t>(uc.start + uc.total_len));
        }
    }
    udta_payload.insert(udta_payload.end(), new_meta_box.begin(), new_meta_box.end());
    auto new_udta_box = wrap_mp4_atom("udta", udta_payload);

    /* Rebuild moov box */
    std::vector<uint8_t> moov_payload;
    {
        size_t pos = moov.payload_start();
        size_t mend = moov.start + moov.total_len;
        AtomSpan mc;
        while (next_mp4_atom(raw.data(), mend, pos, mc)) {
            if (mc.type == "udta" || mc.type == "free") continue;
            moov_payload.insert(moov_payload.end(), raw.begin() + static_cast<std::ptrdiff_t>(mc.start),
                                                    raw.begin() + static_cast<std::ptrdiff_t>(mc.start + mc.total_len));
        }
    }
    moov_payload.insert(moov_payload.end(), new_udta_box.begin(), new_udta_box.end());
    auto new_moov_box = wrap_mp4_atom("moov", moov_payload);

    /* Adjust stco/co64 chunk offsets pointing past the original moov atom */
    int64_t delta = static_cast<int64_t>(new_moov_box.size()) - static_cast<int64_t>(moov.total_len);
    if (delta != 0) {
        uint64_t old_moov_end = moov.start + moov.total_len;
        shift_mp4_chunk_offsets_recursive(new_moov_box.data(), 8, new_moov_box.size(), old_moov_end, delta);
    }

    std::vector<uint8_t> out;
    out.reserve(raw.size() + new_moov_box.size());
    out.insert(out.end(), raw.begin(), raw.begin() + static_cast<std::ptrdiff_t>(moov.start));
    out.insert(out.end(), new_moov_box.begin(), new_moov_box.end());
    out.insert(out.end(), raw.begin() + static_cast<std::ptrdiff_t>(moov.start + moov.total_len), raw.end());

    int err = ZLAF_OK;
    return zlaf::write_file_bytes_atomic(path, out.data(), out.size(), true, err) ? ZLAF_OK : err;
}

/* =========================== 4. OGG VORBIS & OPUS =========================== */
uint32_t ogg_crc32(const uint8_t *data, size_t len) noexcept {
    uint32_t crc = 0;
    for (size_t i = 0; i < len; ++i) {
        crc ^= static_cast<uint32_t>(data[i]) << 24;
        for (int b = 0; b < 8; ++b) {
            crc = (crc & 0x80000000u) ? ((crc << 1) ^ 0x04C11DB7u) : (crc << 1);
        }
    }
    return crc;
}

struct OggPage {
    uint8_t header_type = 0;
    uint64_t granule_pos = 0;
    uint32_t serial = 0;
    uint32_t seq_no = 0;
    std::vector<uint8_t> seg_table;
    std::vector<uint8_t> body;
    size_t file_offset = 0;
    size_t total_bytes = 0;
};

bool read_next_ogg_page(const std::vector<uint8_t> &raw, size_t &pos, OggPage &pg) {
    if (pos + 27 > raw.size() || std::memcmp(raw.data() + pos, "OggS", 4) != 0) return false;
    if (raw[pos + 4] != 0) return false;
    uint8_t nsegs = raw[pos + 26];
    if (pos + 27 + nsegs > raw.size()) return false;
    size_t bsz = 0;
    for (uint8_t i = 0; i < nsegs; ++i) bsz += raw[pos + 27 + i];
    if (pos + 27 + nsegs + bsz > raw.size()) return false;

    pg.header_type = raw[pos + 5];
    pg.granule_pos = rd_u64_le(raw.data() + pos + 6);
    pg.serial = rd_u32_le(raw.data() + pos + 14);
    pg.seq_no = rd_u32_le(raw.data() + pos + 18);
    pg.seg_table.assign(raw.data() + pos + 27, raw.data() + pos + 27 + nsegs);
    pg.body.assign(raw.data() + pos + 27 + nsegs, raw.data() + pos + 27 + nsegs + bsz);
    pg.file_offset = pos;
    pg.total_bytes = 27 + nsegs + bsz;
    pos += pg.total_bytes;
    return true;
}

void append_serialized_ogg_page(
    std::vector<uint8_t> &out,
    uint8_t header_type,
    uint64_t granule_pos,
    uint32_t serial,
    uint32_t seq_no,
    const std::vector<uint8_t> &seg_table,
    const uint8_t *body,
    size_t body_len
) {
    size_t start = out.size();
    out.insert(out.end(), {'O', 'g', 'g', 'S', 0x00, header_type});
    wr_u64_le(out, granule_pos);
    wr_u32_le(out, serial);
    wr_u32_le(out, seq_no);
    wr_u32_le(out, 0u); /* CRC placeholder at start + 22 */
    out.push_back(static_cast<uint8_t>(seg_table.size()));
    out.insert(out.end(), seg_table.begin(), seg_table.end());
    if (body && body_len > 0) out.insert(out.end(), body, body + body_len);

    uint32_t crc = ogg_crc32(out.data() + start, out.size() - start);
    out[start + 22] = static_cast<uint8_t>(crc & 0xFFu);
    out[start + 23] = static_cast<uint8_t>((crc >> 8) & 0xFFu);
    out[start + 24] = static_cast<uint8_t>((crc >> 16) & 0xFFu);
    out[start + 25] = static_cast<uint8_t>((crc >> 24) & 0xFFu);
}

int write_ogg_or_opus_tags(
    const std::filesystem::path &path,
    const std::vector<uint8_t> &raw,
    const zlaf_media_tags_t *nt,
    bool apply_text,
    bool apply_art,
    bool remove_art
) {
    std::vector<OggPage> pages;
    size_t pos = 0;
    while (pos < raw.size()) {
        OggPage pg;
        if (!read_next_ogg_page(raw, pos, pg)) return ZLAF_ERR_CORRUPT;
        pages.push_back(std::move(pg));
    }
    if (pages.size() < 2) return ZLAF_ERR_CORRUPT;

    bool is_opus = (pages[0].body.size() >= 19 && std::memcmp(pages[0].body.data(), "OpusHead", 8) == 0);
    bool is_vorbis = (pages[0].body.size() >= 30 && std::memcmp(pages[0].body.data(), "\x01vorbis", 7) == 0);
    if (!is_opus && !is_vorbis) return ZLAF_ERR_UNSUPPORTED;

    /* Extract all packets starting at page 1 until end of header pages (before audio granule > 0 or packet count reached) */
    size_t target_hdr_pkts = is_vorbis ? 2 : 1; /* Vorbis: comment + setup; Opus: comment */
    std::vector<std::vector<uint8_t>> hdr_pkts;
    std::vector<uint8_t> cur_pkt;
    size_t first_audio_page = 1;

    for (size_t pi = 1; pi < pages.size() && hdr_pkts.size() < target_hdr_pkts; ++pi) {
        const auto &pg = pages[pi];
        size_t bpos = 0;
        size_t seg_i = 0;
        for (; seg_i < pg.seg_table.size(); ++seg_i) {
            uint8_t slen = pg.seg_table[seg_i];
            cur_pkt.insert(cur_pkt.end(), pg.body.data() + bpos, pg.body.data() + bpos + slen);
            bpos += slen;
            if (slen < 255u) {
                hdr_pkts.push_back(std::move(cur_pkt));
                cur_pkt.clear();
                if (hdr_pkts.size() == target_hdr_pkts) {
                    /* If remaining segments exist on this page, turn them into a standalone page */
                    if (seg_i + 1 < pg.seg_table.size()) {
                        OggPage rem_pg;
                        rem_pg.header_type = pg.header_type & ~uint8_t{0x01u};
                        rem_pg.granule_pos = pg.granule_pos;
                        rem_pg.serial = pg.serial;
                        rem_pg.seg_table.assign(pg.seg_table.begin() + static_cast<std::ptrdiff_t>(seg_i + 1), pg.seg_table.end());
                        rem_pg.body.assign(pg.body.begin() + static_cast<std::ptrdiff_t>(bpos), pg.body.end());
                        pages[pi] = std::move(rem_pg);
                        first_audio_page = pi;
                    } else {
                        first_audio_page = pi + 1;
                    }
                    break;
                }
            }
        }
        if (hdr_pkts.size() < target_hdr_pkts) first_audio_page = pi + 1;
    }
    if (hdr_pkts.size() < target_hdr_pkts) return ZLAF_ERR_CORRUPT;

    VorbisComments vc;
    const auto &old_c = hdr_pkts[0];
    if (is_opus) {
        if (old_c.size() < 16 || std::memcmp(old_c.data(), "OpusTags", 8) != 0) return ZLAF_ERR_CORRUPT;
        parse_vorbis_comments(old_c.data() + 8, old_c.size() - 8, vc);
    } else {
        if (old_c.size() < 16 || std::memcmp(old_c.data(), "\x03vorbis", 7) != 0) return ZLAF_ERR_CORRUPT;
        parse_vorbis_comments(old_c.data() + 7, old_c.size() - 7, vc);
    }

    update_vorbis_entries(vc, nt, apply_text, apply_art, remove_art);
    auto vc_bytes = serialize_vorbis_comments(vc);

    std::vector<uint8_t> new_c;
    if (is_opus) {
        new_c.insert(new_c.end(), {'O', 'p', 'u', 's', 'T', 'a', 'g', 's'});
        new_c.insert(new_c.end(), vc_bytes.begin(), vc_bytes.end());
    } else {
        new_c.insert(new_c.end(), {0x03, 'v', 'o', 'r', 'b', 'i', 's'});
        new_c.insert(new_c.end(), vc_bytes.begin(), vc_bytes.end());
        new_c.push_back(0x01u); /* Vorbis framing bit */
    }
    hdr_pkts[0] = std::move(new_c);

    std::vector<uint8_t> out;
    out.reserve(raw.size() + hdr_pkts[0].size());
    uint32_t seq = 0;

    /* Page 0: BOS identification header */
    append_serialized_ogg_page(
        out, pages[0].header_type, pages[0].granule_pos, pages[0].serial, seq++,
        pages[0].seg_table, pages[0].body.data(), pages[0].body.size()
    );

    /* Emit each header packet onto one or more clean 255-segment Ogg pages */
    for (const auto &pkt : hdr_pkts) {
        std::vector<uint8_t> all_segs(pkt.size() / 255u, 255u);
        all_segs.push_back(static_cast<uint8_t>(pkt.size() % 255u));

        size_t seg_pos = 0;
        size_t body_pos = 0;
        bool cont = false;
        while (seg_pos < all_segs.size()) {
            size_t take_segs = std::min<size_t>(255u, all_segs.size() - seg_pos);
            std::vector<uint8_t> st(all_segs.begin() + static_cast<std::ptrdiff_t>(seg_pos),
                                    all_segs.begin() + static_cast<std::ptrdiff_t>(seg_pos + take_segs));
            size_t b_len = 0;
            for (uint8_t s : st) b_len += s;
            bool finishes_pkt = (seg_pos + take_segs == all_segs.size());
            uint64_t gran = finishes_pkt ? 0ULL : UINT64_MAX;
            append_serialized_ogg_page(
                out, cont ? 0x01u : 0x00u, gran, pages[0].serial, seq++,
                st, pkt.data() + body_pos, b_len
            );
            seg_pos += take_segs;
            body_pos += b_len;
            cont = true;
        }
    }

    /* Re-emit all subsequent audio pages with monotonically renumbered page_sequence_number & refreshed CRC */
    for (size_t pi = first_audio_page; pi < pages.size(); ++pi) {
        const auto &pg = pages[pi];
        append_serialized_ogg_page(
            out, pg.header_type, pg.granule_pos, pg.serial, seq++,
            pg.seg_table, pg.body.data(), pg.body.size()
        );
    }

    int err = ZLAF_OK;
    return zlaf::write_file_bytes_atomic(path, out.data(), out.size(), true, err) ? ZLAF_OK : err;
}

/* =========================== 5. RIFF WAV (LIST/INFO + ID3 ) =========================== */
int read_wav_tags(const std::vector<uint8_t> &raw, zlaf_media_tags_t *out) {
    if (raw.size() < 44 || std::memcmp(raw.data(), "RIFF", 4) != 0 || std::memcmp(raw.data() + 8, "WAVE", 4) != 0) {
        return ZLAF_ERR_CORRUPT;
    }
    size_t pos = 12;
    uint32_t byte_rate = 0;
    while (pos + 8 <= raw.size()) {
        std::string_view cid(reinterpret_cast<const char *>(raw.data() + pos), 4);
        uint32_t csz = rd_u32_le(raw.data() + pos + 4);
        size_t cstart = pos + 8;
        if (cstart + csz > raw.size()) break;

        if (cid == "fmt " && csz >= 16) {
            out->channels = rd_u16_le(raw.data() + cstart + 2);
            out->sample_rate = rd_u32_le(raw.data() + cstart + 4);
            byte_rate = rd_u32_le(raw.data() + cstart + 8);
            out->bits_per_sample = rd_u16_le(raw.data() + cstart + 14);
        } else if (cid == "data" && byte_rate > 0) {
            out->duration_sec = static_cast<double>(csz) / static_cast<double>(byte_rate);
        } else if (cid == "LIST" && csz >= 4 && std::memcmp(raw.data() + cstart, "INFO", 4) == 0) {
            size_t ipos = cstart + 4;
            size_t iend = cstart + csz;
            while (ipos + 8 <= iend) {
                std::string_view ikey(reinterpret_cast<const char *>(raw.data() + ipos), 4);
                uint32_t isz = rd_u32_le(raw.data() + ipos + 4);
                size_t istart = ipos + 8;
                if (istart + isz > iend) break;
                std::string val = trim_nulls_and_ws(std::string_view(reinterpret_cast<const char *>(raw.data() + istart), isz));
                if (!val.empty()) {
                    if (ikey == "INAM" && !out->title[0]) copy_str(out->title, sizeof(out->title), val);
                    else if (ikey == "IART" && !out->artist[0]) copy_str(out->artist, sizeof(out->artist), val);
                    else if (ikey == "IPRD" && !out->album[0]) copy_str(out->album, sizeof(out->album), val);
                    else if (ikey == "ICRD" && !out->year[0]) copy_str(out->year, sizeof(out->year), std::string_view(val).substr(0, std::min<size_t>(4, val.size())));
                    else if (ikey == "IGNR" && !out->genre[0]) copy_str(out->genre, sizeof(out->genre), val);
                    else if (ikey == "ITRK" && !out->track_number[0]) copy_str(out->track_number, sizeof(out->track_number), val);
                }
                ipos = istart + isz + (isz & 1u);
            }
        } else if (cid == "ID3 " || cid == "id3 ") {
            size_t dummy = 0;
            parse_id3v2_blob(raw.data() + cstart, csz, out, dummy);
        }
        pos = cstart + csz + (csz & 1u);
    }
    return ZLAF_OK;
}

int write_wav_tags(
    const std::filesystem::path &path,
    const std::vector<uint8_t> &raw,
    const zlaf_media_tags_t *nt,
    bool apply_text,
    bool apply_art,
    bool remove_art
) {
    if (raw.size() < 44 || std::memcmp(raw.data(), "RIFF", 4) != 0 || std::memcmp(raw.data() + 8, "WAVE", 4) != 0) {
        return ZLAF_ERR_CORRUPT;
    }

    zlaf_media_tags_t merged{};
    read_wav_tags(raw, &merged);
    if (apply_text && nt) {
        copy_str(merged.title, sizeof(merged.title), nt->title);
        copy_str(merged.artist, sizeof(merged.artist), nt->artist);
        copy_str(merged.album, sizeof(merged.album), nt->album);
        copy_str(merged.year, sizeof(merged.year), nt->year);
        copy_str(merged.genre, sizeof(merged.genre), nt->genre);
        copy_str(merged.track_number, sizeof(merged.track_number), nt->track_number);
    }
    if (remove_art) {
        std::free(merged.artwork_data);
        merged.artwork_data = nullptr;
        merged.artwork_len = 0;
    } else if (apply_art && nt && nt->artwork_data && nt->artwork_len > 0) {
        set_artwork(&merged, nt->artwork_data, nt->artwork_len, "Embedded ID3");
    }

    std::vector<uint8_t> body = {'W', 'A', 'V', 'E'};
    size_t pos = 12;
    while (pos + 8 <= raw.size()) {
        std::string_view cid(reinterpret_cast<const char *>(raw.data() + pos), 4);
        uint32_t csz = rd_u32_le(raw.data() + pos + 4);
        size_t cstart = pos + 8;
        if (cstart + csz > raw.size()) break;
        bool is_info_list = (cid == "LIST" && csz >= 4 && std::memcmp(raw.data() + cstart, "INFO", 4) == 0);
        bool is_id3 = (cid == "ID3 " || cid == "id3 ");
        if (!is_info_list && !is_id3) {
            size_t total = 8 + csz + (csz & 1u);
            total = std::min(total, raw.size() - pos);
            body.insert(body.end(), raw.begin() + static_cast<std::ptrdiff_t>(pos),
                                    raw.begin() + static_cast<std::ptrdiff_t>(pos + total));
            if (body.size() & 1u) body.push_back(0);
        }
        pos = cstart + csz + (csz & 1u);
    }

    /* Append clean LIST/INFO chunk */
    std::vector<uint8_t> info_sub = {'I', 'N', 'F', 'O'};
    auto add_info = [&](const char k[4], const char *v) {
        if (!v || !v[0]) return;
        size_t sl = std::strlen(v) + 1;
        info_sub.insert(info_sub.end(), k, k + 4);
        wr_u32_le(info_sub, static_cast<uint32_t>(sl));
        info_sub.insert(info_sub.end(), v, v + sl);
        if (sl & 1u) info_sub.push_back(0);
    };
    add_info("INAM", merged.title);
    add_info("IART", merged.artist);
    add_info("IPRD", merged.album);
    add_info("ICRD", merged.year);
    add_info("IGNR", merged.genre);
    add_info("ITRK", merged.track_number);
    if (info_sub.size() > 4) {
        body.insert(body.end(), {'L', 'I', 'S', 'T'});
        wr_u32_le(body, static_cast<uint32_t>(info_sub.size()));
        body.insert(body.end(), info_sub.begin(), info_sub.end());
        if (info_sub.size() & 1u) body.push_back(0);
    }

    /* Append ID3v2.4 chunk when artwork or non-ASCII tags are present */
    size_t dummy = 0;
    auto id3_blob = build_id3v24_tag(nullptr, 0, &merged, true, merged.artwork_len > 0, merged.artwork_len == 0, dummy);
    if (id3_blob.size() > 10) {
        body.insert(body.end(), {'I', 'D', '3', ' '});
        wr_u32_le(body, static_cast<uint32_t>(id3_blob.size()));
        body.insert(body.end(), id3_blob.begin(), id3_blob.end());
        if (id3_blob.size() & 1u) body.push_back(0);
    }
    zlaf_free_media_tags(&merged);

    std::vector<uint8_t> out = {'R', 'I', 'F', 'F'};
    wr_u32_le(out, static_cast<uint32_t>(body.size()));
    out.insert(out.end(), body.begin(), body.end());

    int err = ZLAF_OK;
    return zlaf::write_file_bytes_atomic(path, out.data(), out.size(), true, err) ? ZLAF_OK : err;
}

/* =========================== 6. STREAMING HEADER-ONLY READERS =========================== */
struct MpegFrameHeader {
    int version = 0;       // 1 = MPEG1, 2 = MPEG2, 25 = MPEG2.5
    int layer = 0;         // 1, 2, 3
    uint32_t bitrate_kbps = 0;
    uint32_t sample_rate = 0;
    uint16_t channels = 0;
    uint32_t padding = 0;
    uint32_t samples_per_frame = 0;
    uint32_t frame_bytes = 0;
};

bool parse_mpeg_frame_header(const uint8_t h[4], MpegFrameHeader &out) noexcept {
    if (h[0] != 0xFFu || (h[1] & 0xE0u) != 0xE0u) return false;
    const uint8_t ver_id = (h[1] >> 3) & 0x03u;
    const uint8_t layer_id = (h[1] >> 1) & 0x03u;
    const uint8_t br_idx = (h[2] >> 4) & 0x0Fu;
    const uint8_t sr_idx = (h[2] >> 2) & 0x03u;
    const uint8_t pad = (h[2] >> 1) & 0x01u;
    const uint8_t ch_mode = (h[3] >> 6) & 0x03u;

    if (ver_id == 1 || layer_id == 0 || br_idx == 0 || br_idx == 15 || sr_idx == 3) return false;

    const int ver = (ver_id == 3) ? 1 : ((ver_id == 2) ? 2 : 25);
    const int layer = 4 - static_cast<int>(layer_id); // 3->L1, 2->L2, 1->L3

    static constexpr uint32_t kSr1[3] = {44100, 48000, 32000};
    static constexpr uint32_t kSr2[3] = {22050, 24000, 16000};
    static constexpr uint32_t kSr25[3] = {11025, 12000, 8000};
    const uint32_t sr = (ver == 1) ? kSr1[sr_idx] : ((ver == 2) ? kSr2[sr_idx] : kSr25[sr_idx]);

    static constexpr uint16_t kV1L1[16] = {0,32,64,96,128,160,192,224,256,288,320,352,384,416,448,0};
    static constexpr uint16_t kV1L2[16] = {0,32,48,56,64,80,96,112,128,160,192,224,256,320,384,0};
    static constexpr uint16_t kV1L3[16] = {0,32,40,48,56,64,80,96,112,128,160,192,224,256,320,0};
    static constexpr uint16_t kV2L1[16] = {0,32,48,56,64,80,96,112,128,144,160,176,192,224,256,0};
    static constexpr uint16_t kV2L23[16] = {0,8,16,24,32,40,48,56,64,80,96,112,128,144,160,0};

    uint32_t br = 0;
    if (ver == 1) {
        br = (layer == 1) ? kV1L1[br_idx] : ((layer == 2) ? kV1L2[br_idx] : kV1L3[br_idx]);
    } else {
        br = (layer == 1) ? kV2L1[br_idx] : kV2L23[br_idx];
    }
    if (br == 0 || sr == 0) return false;

    uint32_t spf = 0;
    uint32_t flen = 0;
    if (layer == 1) {
        spf = 384;
        flen = ((12u * br * 1000u) / sr + pad) * 4u;
    } else if (layer == 2) {
        spf = 1152;
        flen = (144u * br * 1000u) / sr + pad;
    } else {
        spf = (ver == 1) ? 1152u : 576u;
        flen = (((ver == 1) ? 144u : 72u) * br * 1000u) / sr + pad;
    }
    if (flen < 4) return false;

    out.version = ver;
    out.layer = layer;
    out.bitrate_kbps = br;
    out.sample_rate = sr;
    out.channels = (ch_mode == 3) ? 1u : 2u;
    out.padding = pad;
    out.samples_per_frame = spf;
    out.frame_bytes = flen;
    return true;
}

void probe_mp3_stream_metrics(std::ifstream &ifs, uint64_t file_size, uint64_t audio_start, zlaf_media_tags_t *out) {
    uint64_t audio_end = file_size;
    if (file_size >= 128) {
        ifs.clear();
        ifs.seekg(static_cast<std::streamoff>(file_size - 128), std::ios::beg);
        char tag3[3]{};
        if (ifs.read(tag3, 3) && std::memcmp(tag3, "TAG", 3) == 0) {
            audio_end -= 128;
        }
    }
    if (audio_start >= audio_end) return;

    const size_t scan_len = static_cast<size_t>(std::min<uint64_t>(audio_end - audio_start, 256u * 1024u));
    std::vector<uint8_t> buf(scan_len);
    ifs.clear();
    ifs.seekg(static_cast<std::streamoff>(audio_start), std::ios::beg);
    ifs.read(reinterpret_cast<char *>(buf.data()), static_cast<std::streamsize>(scan_len));
    const size_t got = static_cast<size_t>(ifs.gcount());

    size_t first_off = std::string::npos;
    MpegFrameHeader first_hdr{};
    for (size_t i = 0; i + 4 <= got; ++i) {
        MpegFrameHeader mh{};
        if (!parse_mpeg_frame_header(buf.data() + i, mh)) continue;
        // Confirm sync with a second consecutive valid frame (or end of short buffer)
        const size_t next = i + mh.frame_bytes;
        bool confirmed = false;
        if (next + 4 <= got) {
            MpegFrameHeader mh2{};
            if (parse_mpeg_frame_header(buf.data() + next, mh2) &&
                mh2.version == mh.version && mh2.layer == mh.layer && mh2.sample_rate == mh.sample_rate) {
                confirmed = true;
            }
        } else if (next <= audio_end - audio_start) {
            confirmed = true;
        }
        if (confirmed) {
            first_off = i;
            first_hdr = mh;
            break;
        }
    }
    if (first_off == std::string::npos) return;

    out->sample_rate = first_hdr.sample_rate;
    out->channels = first_hdr.channels;
    out->bits_per_sample = 16;

    // 1. Check Xing / Info VBR/CBR header
    const size_t side_info = (first_hdr.version == 1)
        ? ((first_hdr.channels == 1) ? 17u : 32u)
        : ((first_hdr.channels == 1) ? 9u : 17u);
    const size_t xing_off = first_off + 4 + side_info;
    if (xing_off + 12 <= got &&
        (std::memcmp(buf.data() + xing_off, "Xing", 4) == 0 ||
         std::memcmp(buf.data() + xing_off, "Info", 4) == 0)) {
        const uint32_t xflags = rd_u32_be(buf.data() + xing_off + 4);
        if ((xflags & 0x01u) != 0) {
            const uint32_t nframes = rd_u32_be(buf.data() + xing_off + 8);
            if (nframes > 0 && first_hdr.sample_rate > 0) {
                out->duration_sec = (static_cast<double>(nframes) * static_cast<double>(first_hdr.samples_per_frame)) /
                                    static_cast<double>(first_hdr.sample_rate);
                return;
            }
        }
    }

    // 2. Check VBRI header (Fraunhofer)
    const size_t vbri_off = first_off + 4 + 32;
    if (vbri_off + 18 <= got && std::memcmp(buf.data() + vbri_off, "VBRI", 4) == 0) {
        const uint32_t nframes = rd_u32_be(buf.data() + vbri_off + 14);
        if (nframes > 0 && first_hdr.sample_rate > 0) {
            out->duration_sec = (static_cast<double>(nframes) * static_cast<double>(first_hdr.samples_per_frame)) /
                                static_cast<double>(first_hdr.sample_rate);
            return;
        }
    }

    // 3. Fallback: estimate from CBR bitrate using remaining audio byte span
    const uint64_t frame_start_abs = audio_start + first_off;
    if (frame_start_abs < audio_end && first_hdr.bitrate_kbps > 0) {
        const uint64_t audio_bytes = audio_end - frame_start_abs;
        out->duration_sec = (static_cast<double>(audio_bytes) * 8.0) /
                            (static_cast<double>(first_hdr.bitrate_kbps) * 1000.0);
    }
}

bool read_ogg_page_stream(std::ifstream &ifs, OggPage &pg) {
    uint8_t hdr[27]{};
    ifs.read(reinterpret_cast<char *>(hdr), 27);
    if (ifs.gcount() < 27 || std::memcmp(hdr, "OggS", 4) != 0 || hdr[4] != 0) return false;
    const uint8_t nsegs = hdr[26];
    pg.seg_table.resize(nsegs);
    if (nsegs > 0) {
        ifs.read(reinterpret_cast<char *>(pg.seg_table.data()), nsegs);
        if (ifs.gcount() < nsegs) return false;
    }
    size_t bsz = 0;
    for (uint8_t s : pg.seg_table) bsz += s;
    pg.body.resize(bsz);
    if (bsz > 0) {
        ifs.read(reinterpret_cast<char *>(pg.body.data()), static_cast<std::streamsize>(bsz));
        if (static_cast<size_t>(ifs.gcount()) < bsz) return false;
    }
    pg.header_type = hdr[5];
    pg.granule_pos = rd_u64_le(hdr + 6);
    pg.serial = rd_u32_le(hdr + 14);
    pg.seq_no = rd_u32_le(hdr + 18);
    return true;
}

int read_ogg_tags_streaming(std::ifstream &ifs, uint64_t file_size, zlaf_media_tags_t *out) {
    ifs.clear();
    ifs.seekg(0, std::ios::beg);
    OggPage p0;
    if (!read_ogg_page_stream(ifs, p0)) return ZLAF_ERR_CORRUPT;

    const bool is_opus = (p0.body.size() >= 19 && std::memcmp(p0.body.data(), "OpusHead", 8) == 0);
    const bool is_vorbis = (p0.body.size() >= 30 && std::memcmp(p0.body.data(), "\x01vorbis", 7) == 0);
    uint16_t opus_pre_skip = 0;
    if (is_opus) {
        out->channels = p0.body[9];
        opus_pre_skip = rd_u16_le(p0.body.data() + 10);
        const uint32_t orig_sr = rd_u32_le(p0.body.data() + 12);
        out->sample_rate = (orig_sr > 0) ? orig_sr : 48000u;
        out->bits_per_sample = 16;
    } else if (is_vorbis) {
        out->channels = p0.body[11];
        out->sample_rate = rd_u32_le(p0.body.data() + 12);
        out->bits_per_sample = 16;
    } else {
        return ZLAF_ERR_UNSUPPORTED;
    }

    // Read packet #2 (comment header), capped at 16 MiB to guard malformed streams
    constexpr size_t kMaxCommentBytes = 16u * 1024u * 1024u;
    std::vector<uint8_t> comment_pkt;
    bool done_pkt = false;
    while (!done_pkt && comment_pkt.size() < kMaxCommentBytes) {
        OggPage pg;
        if (!read_ogg_page_stream(ifs, pg)) break;
        size_t bpos = 0;
        for (uint8_t slen : pg.seg_table) {
            if (bpos + slen > pg.body.size()) break;
            if (comment_pkt.size() + slen <= kMaxCommentBytes) {
                comment_pkt.insert(comment_pkt.end(), pg.body.data() + bpos, pg.body.data() + bpos + slen);
            }
            bpos += slen;
            if (slen < 255u) { done_pkt = true; break; }
        }
    }

    VorbisComments vc;
    if (is_opus && comment_pkt.size() >= 16 && std::memcmp(comment_pkt.data(), "OpusTags", 8) == 0) {
        if (parse_vorbis_comments(comment_pkt.data() + 8, comment_pkt.size() - 8, vc)) {
            apply_vorbis_to_media_tags(vc, out, "Embedded Ogg");
        }
    } else if (is_vorbis && comment_pkt.size() >= 16 && std::memcmp(comment_pkt.data(), "\x03vorbis", 7) == 0) {
        if (parse_vorbis_comments(comment_pkt.data() + 7, comment_pkt.size() - 7, vc)) {
            apply_vorbis_to_media_tags(vc, out, "Embedded Ogg");
        }
    }

    // Seek to last 128 KB for final granule_pos (instant on 200 MB albums!)
    const size_t tail_sz = static_cast<size_t>(std::min<uint64_t>(file_size, 128u * 1024u));
    if (tail_sz >= 27) {
        ifs.clear();
        ifs.seekg(static_cast<std::streamoff>(file_size - tail_sz), std::ios::beg);
        std::vector<uint8_t> tail(tail_sz);
        ifs.read(reinterpret_cast<char *>(tail.data()), static_cast<std::streamsize>(tail_sz));
        const size_t got = static_cast<size_t>(ifs.gcount());
        if (got >= 27) {
            for (size_t i = got - 27; ; --i) {
                if (std::memcmp(tail.data() + i, "OggS", 4) == 0 && tail[i + 4] == 0) {
                    const uint32_t ser = rd_u32_le(tail.data() + i + 14);
                    const uint64_t gran = rd_u64_le(tail.data() + i + 6);
                    if (ser == p0.serial && gran != UINT64_MAX && gran > 0) {
                        if (is_opus) {
                            const uint64_t eff = (gran > opus_pre_skip) ? (gran - opus_pre_skip) : 0;
                            out->duration_sec = static_cast<double>(eff) / 48000.0;
                        } else if (out->sample_rate > 0) {
                            out->duration_sec = static_cast<double>(gran) / static_cast<double>(out->sample_rate);
                        }
                        break;
                    }
                }
                if (i == 0) break;
            }
        }
    }
    return ZLAF_OK;
}

int read_mp4_tags_streaming(std::ifstream &ifs, uint64_t file_size, zlaf_media_tags_t *out) {
    // Walk top-level atoms by seeking over mdat/free so we only read moov (never 200 MB audio!)
    uint64_t pos = 0;
    while (pos + 8 <= file_size) {
        ifs.clear();
        ifs.seekg(static_cast<std::streamoff>(pos), std::ios::beg);
        uint8_t ahdr[16]{};
        if (!ifs.read(reinterpret_cast<char *>(ahdr), 8)) break;
        uint64_t sz = rd_u32_be(ahdr);
        const char type[4] = {
            static_cast<char>(ahdr[4]), static_cast<char>(ahdr[5]),
            static_cast<char>(ahdr[6]), static_cast<char>(ahdr[7])
        };
        uint64_t hlen = 8;
        if (sz == 1) {
            if (!ifs.read(reinterpret_cast<char *>(ahdr + 8), 8)) break;
            sz = rd_u64_be(ahdr + 8);
            hlen = 16;
        } else if (sz == 0) {
            sz = file_size - pos;
        }
        if (sz < hlen || sz > file_size - pos) break;

        if (std::memcmp(type, "moov", 4) == 0) {
            if (sz > 64ULL * 1024ULL * 1024ULL) return ZLAF_ERR_CORRUPT;
            std::vector<uint8_t> moov_buf(static_cast<size_t>(sz));
            ifs.clear();
            ifs.seekg(static_cast<std::streamoff>(pos), std::ios::beg);
            if (!ifs.read(reinterpret_cast<char *>(moov_buf.data()), static_cast<std::streamsize>(sz))) {
                return ZLAF_ERR_IO;
            }
            return read_mp4_tags(moov_buf, out);
        }
        pos += sz;
    }
    return ZLAF_ERR_CORRUPT;
}

int read_flac_tags_streaming(std::ifstream &ifs, zlaf_media_tags_t *out) {
    ifs.clear();
    ifs.seekg(4, std::ios::beg);
    bool last = false;
    while (!last) {
        uint8_t bhdr[4]{};
        if (!ifs.read(reinterpret_cast<char *>(bhdr), 4)) return ZLAF_ERR_CORRUPT;
        last = (bhdr[0] & 0x80u) != 0;
        const uint8_t btype = bhdr[0] & 0x7Fu;
        const uint32_t blen = rd_u24_be(bhdr + 1);
        if (btype == 0 && blen >= 18 && blen <= 65536) {
            std::vector<uint8_t> bp(blen);
            if (!ifs.read(reinterpret_cast<char *>(bp.data()), blen)) return ZLAF_ERR_CORRUPT;
            const uint32_t sr = (static_cast<uint32_t>(bp[10]) << 12) |
                                (static_cast<uint32_t>(bp[11]) << 4) |
                                (static_cast<uint32_t>(bp[12]) >> 4);
            const uint16_t ch = static_cast<uint16_t>(((bp[12] >> 1) & 0x07u) + 1u);
            const uint16_t bps = static_cast<uint16_t>((((bp[12] & 0x01u) << 4) | (bp[13] >> 4)) + 1u);
            const uint64_t total_samples = ((static_cast<uint64_t>(bp[13] & 0x0Fu)) << 32) | rd_u32_be(bp.data() + 14);
            out->sample_rate = sr;
            out->channels = ch;
            out->bits_per_sample = bps;
            if (sr > 0) out->duration_sec = static_cast<double>(total_samples) / static_cast<double>(sr);
        } else if ((btype == 4 || btype == 6) && blen <= 32u * 1024u * 1024u) {
            std::vector<uint8_t> bp(blen);
            if (!ifs.read(reinterpret_cast<char *>(bp.data()), blen)) return ZLAF_ERR_CORRUPT;
            if (btype == 4) {
                VorbisComments vc;
                if (parse_vorbis_comments(bp.data(), bp.size(), vc)) {
                    apply_vorbis_to_media_tags(vc, out, "Embedded FLAC");
                }
            } else if (!out->artwork_data) {
                std::vector<uint8_t> img;
                if (parse_flac_picture_block(bp.data(), bp.size(), img)) {
                    set_artwork(out, img.data(), img.size(), "Embedded FLAC");
                }
            }
        } else {
            ifs.seekg(static_cast<std::streamoff>(blen), std::ios::cur);
        }
    }
    return ZLAF_OK;
}

int read_wav_tags_streaming(std::ifstream &ifs, uint64_t file_size, zlaf_media_tags_t *out) {
    uint64_t pos = 12;
    uint32_t byte_rate = 0;
    while (pos + 8 <= file_size) {
        ifs.clear();
        ifs.seekg(static_cast<std::streamoff>(pos), std::ios::beg);
        uint8_t chdr[8]{};
        if (!ifs.read(reinterpret_cast<char *>(chdr), 8)) break;
        const std::string_view cid(reinterpret_cast<const char *>(chdr), 4);
        const uint32_t csz = rd_u32_le(chdr + 4);
        const uint64_t cstart = pos + 8;
        if (cstart + csz > file_size) break;

        if (cid == "fmt " && csz >= 16 && csz <= 4096) {
            std::vector<uint8_t> fb(csz);
            if (!ifs.read(reinterpret_cast<char *>(fb.data()), csz)) break;
            out->channels = rd_u16_le(fb.data() + 2);
            out->sample_rate = rd_u32_le(fb.data() + 4);
            byte_rate = rd_u32_le(fb.data() + 8);
            out->bits_per_sample = rd_u16_le(fb.data() + 14);
        } else if (cid == "data" && byte_rate > 0) {
            out->duration_sec = static_cast<double>(csz) / static_cast<double>(byte_rate);
        } else if (cid == "LIST" && csz >= 4 && csz <= 1024u * 1024u) {
            std::vector<uint8_t> lb(csz);
            if (ifs.read(reinterpret_cast<char *>(lb.data()), csz) && std::memcmp(lb.data(), "INFO", 4) == 0) {
                size_t ipos = 4;
                while (ipos + 8 <= lb.size()) {
                    const std::string_view ikey(reinterpret_cast<const char *>(lb.data() + ipos), 4);
                    const uint32_t isz = rd_u32_le(lb.data() + ipos + 4);
                    const size_t istart = ipos + 8;
                    if (istart + isz > lb.size()) break;
                    const std::string val = trim_nulls_and_ws(std::string_view(reinterpret_cast<const char *>(lb.data() + istart), isz));
                    if (!val.empty()) {
                        if (ikey == "INAM" && !out->title[0]) copy_str(out->title, sizeof(out->title), val);
                        else if (ikey == "IART" && !out->artist[0]) copy_str(out->artist, sizeof(out->artist), val);
                        else if (ikey == "IPRD" && !out->album[0]) copy_str(out->album, sizeof(out->album), val);
                        else if (ikey == "ICRD" && !out->year[0]) copy_str(out->year, sizeof(out->year), std::string_view(val).substr(0, std::min<size_t>(4, val.size())));
                        else if (ikey == "IGNR" && !out->genre[0]) copy_str(out->genre, sizeof(out->genre), val);
                        else if (ikey == "ITRK" && !out->track_number[0]) copy_str(out->track_number, sizeof(out->track_number), val);
                    }
                    ipos = istart + isz + (isz & 1u);
                }
            }
        } else if ((cid == "ID3 " || cid == "id3 ") && csz >= 10 && csz <= 32u * 1024u * 1024u) {
            std::vector<uint8_t> ib(csz);
            if (ifs.read(reinterpret_cast<char *>(ib.data()), csz)) {
                size_t dummy = 0;
                parse_id3v2_blob(ib.data(), ib.size(), out, dummy);
            }
        }
        pos = cstart + csz + (csz & 1u);
    }
    return ZLAF_OK;
}

int read_aiff_tags_streaming(const std::filesystem::path &path, zlaf_media_tags_t *out) {
    zlaf::aiff::AiffInfo ai{};
    const int rc = zlaf::aiff::probe_file(path, ai);
    if (rc != ZLAF_OK) return rc;
    out->sample_rate = ai.sample_rate;
    out->channels = ai.channels;
    out->bits_per_sample = ai.bits_per_sample;
    out->duration_sec = ai.duration_sec;
    if (!ai.title.empty()) copy_str(out->title, sizeof(out->title), ai.title);
    if (!ai.artist.empty()) copy_str(out->artist, sizeof(out->artist), ai.artist);
    if (ai.id3_offset > 0 && ai.id3_size >= 10 && ai.id3_size <= 32u * 1024u * 1024u) {
        std::ifstream ifs(path, std::ios::binary);
        if (ifs) {
            std::vector<uint8_t> ib(static_cast<size_t>(ai.id3_size));
            ifs.seekg(static_cast<std::streamoff>(ai.id3_offset), std::ios::beg);
            if (ifs.read(reinterpret_cast<char *>(ib.data()), static_cast<std::streamsize>(ib.size()))) {
                size_t dummy = 0;
                parse_id3v2_blob(ib.data(), ib.size(), out, dummy);
            }
        }
    }
    return ZLAF_OK;
}

} // namespace

extern "C" {

ZLAF_API int zlaf_read_media_tags(
    const char *utf8_path,
    zlaf_media_tags_t *out_tags
) {
    if (!utf8_path || !out_tags) return ZLAF_ERR_INVALID_ARG;
    std::memset(out_tags, 0, sizeof(*out_tags));

    auto path = zlaf::path_from_utf8(utf8_path);
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) return ZLAF_ERR_IO;
    ifs.seekg(0, std::ios::end);
    const std::streamoff fsz_off = ifs.tellg();
    if (fsz_off < 8) return ZLAF_ERR_CORRUPT;
    const uint64_t file_size = static_cast<uint64_t>(fsz_off);
    ifs.seekg(0, std::ios::beg);

    uint8_t magic[12]{};
    ifs.read(reinterpret_cast<char *>(magic), std::min<size_t>(sizeof(magic), static_cast<size_t>(file_size)));
    const size_t magic_len = static_cast<size_t>(ifs.gcount());
    if (magic_len < 8) return ZLAF_ERR_CORRUPT;

    /* Streaming header-only paths for large media files (avoid loading 100-200 MB payloads into RAM) */
    if (std::memcmp(magic, "fLaC", 4) == 0) {
        return read_flac_tags_streaming(ifs, out_tags);
    }
    if (magic_len >= 12 && std::memcmp(magic, "RIFF", 4) == 0 && std::memcmp(magic + 8, "WAVE", 4) == 0) {
        return read_wav_tags_streaming(ifs, file_size, out_tags);
    }
    if (magic_len >= 12 && std::memcmp(magic, "FORM", 4) == 0 &&
        (std::memcmp(magic + 8, "AIFF", 4) == 0 || std::memcmp(magic + 8, "AIFC", 4) == 0)) {
        return read_aiff_tags_streaming(path, out_tags);
    }
    if (std::memcmp(magic, "OggS", 4) == 0) {
        return read_ogg_tags_streaming(ifs, file_size, out_tags);
    }
    if (magic_len >= 12 && std::memcmp(magic + 4, "ftyp", 4) == 0) {
        return read_mp4_tags_streaming(ifs, file_size, out_tags);
    }

    const std::string ext = to_lower_ascii(zlaf::path_to_utf8(path.extension()));
    if (std::memcmp(magic, "ID3", 3) == 0 || ext == ".mp3") {
        uint64_t id3_total = 0;
        if (magic_len >= 10 && std::memcmp(magic, "ID3", 3) == 0) {
            const uint8_t flags = magic[5];
            const uint32_t tag_sz = rd_synchsafe32(magic + 6);
            id3_total = std::min<uint64_t>(file_size, 10ULL + tag_sz + ((flags & 0x10u) ? 10ULL : 0ULL));
            if (id3_total >= 10 && id3_total <= 64ULL * 1024ULL * 1024ULL) {
                std::vector<uint8_t> id3_buf(static_cast<size_t>(id3_total));
                ifs.clear();
                ifs.seekg(0, std::ios::beg);
                if (ifs.read(reinterpret_cast<char *>(id3_buf.data()), static_cast<std::streamsize>(id3_total))) {
                    size_t parsed_len = 0;
                    parse_id3v2_blob(id3_buf.data(), id3_buf.size(), out_tags, parsed_len);
                }
            }
        }
        /* ID3v1 fallback at last 128 bytes */
        if (file_size >= 128) {
            uint8_t v1[128]{};
            ifs.clear();
            ifs.seekg(static_cast<std::streamoff>(file_size - 128), std::ios::beg);
            if (ifs.read(reinterpret_cast<char *>(v1), 128) && std::memcmp(v1, "TAG", 3) == 0) {
                if (!out_tags->title[0]) copy_str(out_tags->title, sizeof(out_tags->title), decode_id3_text(0, v1 + 3, 30));
                if (!out_tags->artist[0]) copy_str(out_tags->artist, sizeof(out_tags->artist), decode_id3_text(0, v1 + 33, 30));
                if (!out_tags->album[0]) copy_str(out_tags->album, sizeof(out_tags->album), decode_id3_text(0, v1 + 63, 30));
                if (!out_tags->year[0]) copy_str(out_tags->year, sizeof(out_tags->year), decode_id3_text(0, v1 + 93, 4));
            }
        }
        probe_mp3_stream_metrics(ifs, file_size, id3_total, out_tags);
        return ZLAF_OK;
    }

    ifs.close();
    std::vector<uint8_t> raw;
    if (!zlaf::read_file_bytes(path, raw)) return ZLAF_ERR_IO;
    if (raw.size() < 8) return ZLAF_ERR_CORRUPT;

    /* Detect .7ZLAF containers by magic bytes. v8 shares the \x08 version
     * byte between the album (v6 layout: audio_offset==64 u64 LE at offset 8)
     * and single-track (v5 layout: sample_width 1..4 at offset 8) containers;
     * the offset-8 discriminator resolves it unambiguously. */
    const bool v8_album = (raw.size() >= 16 && raw[5] == 8 &&
                           rd_u32_le(raw.data() + 8) == 64u && rd_u32_le(raw.data() + 12) == 0u);
    if ((std::memcmp(raw.data(), "7ZLAF", 5) == 0 && raw[5] == 6) || v8_album) {
        zlaf_album_probe_t ap{};
        int rc = zlaf_album_probe_buffer(raw.data(), raw.size(), &ap, nullptr, 0);
        if (rc != ZLAF_OK) return rc;
        out_tags->sample_rate = ap.sample_rate;
        out_tags->channels = ap.channels;
        out_tags->bits_per_sample = ap.bit_depth;
        out_tags->duration_sec = (ap.sample_rate > 0)
            ? (static_cast<double>(ap.total_samples) / static_cast<double>(ap.sample_rate))
            : 0.0;
        copy_str(out_tags->album, sizeof(out_tags->album), ap.album_meta.album);
        copy_str(out_tags->artist, sizeof(out_tags->artist), ap.album_meta.album_artist);
        copy_str(out_tags->year, sizeof(out_tags->year), std::string_view(ap.album_meta.release_date).substr(0, 4));
        copy_str(out_tags->genre, sizeof(out_tags->genre), ap.album_meta.genre);
        zlaf_album_track_info_t *trs = nullptr;
        uint32_t tcnt = 0;
        zlaf_album_artwork_info_t *arts = nullptr;
        uint32_t acnt = 0;
        if (zlaf_album_get_tracks_file(utf8_path, &trs, &tcnt, &arts, &acnt, nullptr, nullptr, 0) == ZLAF_OK) {
            if (tcnt > 0) {
                if (trs[0].title[0]) copy_str(out_tags->title, sizeof(out_tags->title), trs[0].title);
                if (!out_tags->artist[0] && trs[0].artist[0]) copy_str(out_tags->artist, sizeof(out_tags->artist), trs[0].artist);
                copy_str(out_tags->track_number, sizeof(out_tags->track_number), std::to_string(trs[0].index));
            }
            if (acnt > 0) {
                uint8_t *ab = nullptr;
                size_t al = 0;
                char mime[64]{};
                if (zlaf_album_extract_artwork_file(utf8_path, arts[0].id, &ab, &al, mime, sizeof(mime), nullptr, 0) == ZLAF_OK) {
                    set_artwork(out_tags, ab, al, "Embedded 7ZLAF v6");
                    std::free(ab);
                }
            }
            std::free(trs);
            std::free(arts);
        }
        zlaf_album_free_probe(&ap);
        return ZLAF_OK;
    }

    if ((std::memcmp(raw.data(), "7ZLAF", 5) == 0 && raw[5] >= 1 && raw[5] <= 5) ||
        (raw.size() >= 16 && raw[5] == 8 && !v8_album)) {
        zlaf_probe_info_t info{};
        int rc = zlaf_probe_buffer(raw.data(), raw.size(), 1, &info);
        if (rc != ZLAF_OK) return rc;
        out_tags->sample_rate = info.sample_rate;
        out_tags->channels = info.channels;
        out_tags->bits_per_sample = static_cast<uint16_t>(info.sample_width * 8u);
        out_tags->duration_sec = info.duration_sec;
        if (info.tags_json) {
            zlaf::TagMap tm;
            if (zlaf::parse_flat_json_object(info.tags_json, tm)) {
                if (tm.count("title")) copy_str(out_tags->title, sizeof(out_tags->title), tm["title"]);
                if (tm.count("artist")) copy_str(out_tags->artist, sizeof(out_tags->artist), tm["artist"]);
                if (tm.count("album")) copy_str(out_tags->album, sizeof(out_tags->album), tm["album"]);
                if (tm.count("year")) copy_str(out_tags->year, sizeof(out_tags->year), tm["year"]);
                else if (tm.count("date")) copy_str(out_tags->year, sizeof(out_tags->year), std::string_view(tm["date"]).substr(0, 4));
                if (tm.count("genre")) copy_str(out_tags->genre, sizeof(out_tags->genre), tm["genre"]);
                if (tm.count("tracknumber")) copy_str(out_tags->track_number, sizeof(out_tags->track_number), tm["tracknumber"]);
                else if (tm.count("track")) copy_str(out_tags->track_number, sizeof(out_tags->track_number), tm["track"]);
            }
        }
        if (info.artwork_data && info.artwork_len > 0) {
            set_artwork(out_tags, info.artwork_data, info.artwork_len, "Embedded .7ZLAF");
        }
        zlaf_free_probe_info(&info);
        return ZLAF_OK;
    }

    return ZLAF_ERR_UNSUPPORTED;
}

ZLAF_API int zlaf_write_media_tags(
    const char *utf8_path,
    const zlaf_media_tags_t *new_tags,
    int apply_text_tags,
    int apply_artwork,
    int remove_artwork
) {
    if (!utf8_path) return ZLAF_ERR_INVALID_ARG;
    if (apply_text_tags && !new_tags) return ZLAF_ERR_INVALID_ARG;

    auto path = zlaf::path_from_utf8(utf8_path);
    std::vector<uint8_t> raw;
    if (!zlaf::read_file_bytes(path, raw)) return ZLAF_ERR_IO;
    if (raw.size() < 6) return ZLAF_ERR_CORRUPT;

    bool do_text = (apply_text_tags != 0);
    bool do_art = (apply_artwork != 0);
    bool rm_art = (remove_artwork != 0);

    /* v8 album vs single-track discriminator (see read path above). */
    const bool v8_album_w = (raw.size() >= 16 && raw[5] == 8 &&
                             rd_u32_le(raw.data() + 8) == 64u && rd_u32_le(raw.data() + 12) == 0u);

    if (std::memcmp(raw.data(), "7ZLAF\x06", 6) == 0 || v8_album_w) {
        zlaf_album_edit_options_t eopts{};
        zlaf_album_metadata_t am{};
        zlaf_album_track_info_t tr{};
        if (do_text && new_tags) {
            copy_str(am.album, sizeof(am.album), new_tags->album);
            copy_str(am.album_artist, sizeof(am.album_artist), new_tags->artist);
            copy_str(am.release_date, sizeof(am.release_date), new_tags->year);
            copy_str(am.genre, sizeof(am.genre), new_tags->genre);
            eopts.album_meta_override = &am;
            eopts.apply_album_meta = 1;
            if (new_tags->title[0]) {
                copy_str(tr.title, sizeof(tr.title), new_tags->title);
                copy_str(tr.artist, sizeof(tr.artist), new_tags->artist);
                eopts.track_index = 1;
                eopts.track_meta_override = &tr;
                eopts.apply_track_meta = 1;
            }
        }
        if (rm_art) {
            eopts.remove_art_id = "art_0";
        } else if (do_art && new_tags && new_tags->artwork_data && new_tags->artwork_len > 0) {
            eopts.new_art_id = "art_0";
            eopts.new_art_bytes = new_tags->artwork_data;
            eopts.new_art_len = new_tags->artwork_len;
        }
        return zlaf_album_edit_inplace(utf8_path, &eopts, nullptr, 0);
    }

    if (std::memcmp(raw.data(), "7ZLAF\x05", 6) == 0 ||
        (raw.size() >= 16 && raw[5] == 8 && !v8_album_w)) {
        zlaf::TagMap merged;
        if (raw.size() >= 40) {
            uint32_t tlen = rd_u32_le(raw.data() + 32);
            if (tlen > 0 && 40ULL + tlen <= raw.size()) {
                zlaf::parse_flat_json_object(
                    std::string_view(reinterpret_cast<const char *>(raw.data() + 40), tlen),
                    merged
                );
            }
        }
        if (do_text && new_tags) {
            auto set_or_erase = [&](const char *k, const char *v) {
                if (v && v[0]) merged[k] = v;
                else merged.erase(k);
            };
            set_or_erase("title", new_tags->title);
            set_or_erase("artist", new_tags->artist);
            set_or_erase("album", new_tags->album);
            set_or_erase("year", new_tags->year);
            set_or_erase("genre", new_tags->genre);
            set_or_erase("tracknumber", new_tags->track_number);
        }
        std::string json_s = zlaf::serialize_flat_json_object(merged);
        const uint8_t *art_ptr = (!rm_art && do_art && new_tags && new_tags->artwork_data && new_tags->artwork_len > 0)
            ? new_tags->artwork_data
            : nullptr;
        size_t art_len = art_ptr ? new_tags->artwork_len : 0;

        uint8_t *updated = nullptr;
        size_t updated_len = 0;
        int rc = zlaf_update_v5_metadata_buffer(
            raw.data(), raw.size(),
            do_text ? json_s.c_str() : nullptr,
            art_ptr, art_len,
            rm_art ? 1 : 0,
            &updated, &updated_len
        );
        if (rc != ZLAF_OK) return rc;
        int err = ZLAF_OK;
        bool ok = zlaf::write_file_bytes_atomic(path, updated, updated_len, true, err);
        zlaf_free_buffer(updated);
        return ok ? ZLAF_OK : err;
    }

    if (std::memcmp(raw.data(), "fLaC", 4) == 0) {
        return write_flac_tags(path, raw, new_tags, do_text, do_art, rm_art);
    }
    if (raw.size() >= 12 && std::memcmp(raw.data(), "RIFF", 4) == 0 && std::memcmp(raw.data() + 8, "WAVE", 4) == 0) {
        return write_wav_tags(path, raw, new_tags, do_text, do_art, rm_art);
    }
    if (std::memcmp(raw.data(), "OggS", 4) == 0) {
        return write_ogg_or_opus_tags(path, raw, new_tags, do_text, do_art, rm_art);
    }
    if (raw.size() >= 12 && std::memcmp(raw.data() + 4, "ftyp", 4) == 0) {
        return write_mp4_tags(path, raw, new_tags, do_text, do_art, rm_art);
    }

    std::string ext = to_lower_ascii(zlaf::path_to_utf8(path.extension()));
    if (std::memcmp(raw.data(), "ID3", 3) == 0 || ext == ".mp3") {
        size_t old_id3_len = 0;
        auto new_id3 = build_id3v24_tag(raw.data(), raw.size(), new_tags, do_text, do_art, rm_art, old_id3_len);
        std::vector<uint8_t> out;
        out.reserve(new_id3.size() + raw.size() - old_id3_len);
        if (new_id3.size() > 10) {
            out.insert(out.end(), new_id3.begin(), new_id3.end());
        }
        out.insert(out.end(), raw.begin() + static_cast<std::ptrdiff_t>(old_id3_len), raw.end());
        int err = ZLAF_OK;
        return zlaf::write_file_bytes_atomic(path, out.data(), out.size(), true, err) ? ZLAF_OK : err;
    }

    return ZLAF_ERR_UNSUPPORTED;
}

} // extern "C"
