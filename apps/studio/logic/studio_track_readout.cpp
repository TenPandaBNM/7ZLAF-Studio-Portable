#include "logic/studio_track_readout.hpp"
#include "logic/studio_album.hpp"
#include "logic/studio_json.hpp"
#include "zlaf/zlaf_v7.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <stdexcept>
#include <system_error>
#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace zlaf::studio {

namespace {

std::mutex g_optical_mutex;
std::map<std::string, std::string> g_optical_owners;

uint32_t read_le_u32(const uint8_t *p) noexcept {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

uint64_t read_le_u64(const uint8_t *p) noexcept {
    uint64_t v = 0;
    for (int i = 7; i >= 0; --i) v = (v << 8) | p[i];
    return v;
}

bool parse_7zlaf_header_lengths(
    const uint8_t *prefix,
    size_t len,
    int *out_version,
    uint32_t *out_tag_len,
    uint32_t *out_art_len
) noexcept {
    if (len < 40) return false;
    if (std::memcmp(prefix, "7ZLAF", 5) != 0) return false;
    const int ver = static_cast<int>(prefix[5]);
    if (out_version) *out_version = ver;
    if (ver == 5) {
        if (out_tag_len) *out_tag_len = read_le_u32(prefix + 32);
        if (out_art_len) *out_art_len = read_le_u32(prefix + 36);
        return true;
    }
    if (ver == 8) {
        /* Phase 2 v8 disambiguation (mirrors src/zlaf_decoder.cpp
         * is_v8_album_layout): BOTH layouts carry magic 7ZLAF\x08. Album
         * container (v6 layout, 64-byte header) stores audio_offset == 64
         * (u64 LE) at offset 8 and behaves like v6 here — no tag/art in the
         * prefix. Single-track frame (v5-identical 40-byte header) stores
         * sample_width (1..4) at offset 8 and carries the tag/art lengths at
         * 32/36 exactly like v5. Lead reconciliation fix (C/B seam): without
         * this the sibling-artwork scan sees alen == 0 in every v8 single-track
         * sibling and the GUI self-test fails "sibling artwork source=''". */
        if (read_le_u64(prefix + 8) == 64ull && read_le_u64(prefix + 16) > 64ull) {
            if (out_tag_len) *out_tag_len = 0;
            if (out_art_len) *out_art_len = 0;
            return true;
        }
        if (out_tag_len) *out_tag_len = read_le_u32(prefix + 32);
        if (out_art_len) *out_art_len = read_le_u32(prefix + 36);
        return true;
    }
    if (ver == 6 || ver == 7) {
        if (out_tag_len) *out_tag_len = 0;
        if (out_art_len) *out_art_len = 0;
        return true;
    }
    return false;
}

std::string extension_lower_with_dot(const std::filesystem::path &p) {
    return ascii_to_lower(path_to_u8(p.extension()));
}

std::string extension_codec_hint(std::string_view path) {
    std::string ext = path_to_u8(u8_to_path(path).extension());
    if (!ext.empty() && ext.front() == '.') ext.erase(ext.begin());
    ext = trim_ascii(ext);
    return ascii_to_upper(ext);
}

std::string extract_url_host_lower(std::string_view url) {
    const size_t scheme = url.find("://");
    if (scheme == std::string_view::npos) return {};
    size_t start = scheme + 3;
    size_t end = url.find_first_of(":/?#", start);
    if (end == std::string_view::npos) end = url.size();
    return ascii_to_lower(url.substr(start, end - start));
}

std::vector<uint8_t> https_get_bytes(std::string_view url, uint32_t timeout_ms, std::string *err_out = nullptr) {
    uint8_t *body = nullptr;
    size_t len = 0;
    uint32_t st = 0;
    char err[512]{};
    const std::string u(url);
    const int rc = zlaf_https_get(u.c_str(), timeout_ms, &body, &len, &st, err, sizeof(err));
    if (rc != ZLAF_OK || st < 200u || st >= 300u || !body) {
        if (body) zlaf_free_buffer(body);
        if (err_out) {
            *err_out = err[0] ? std::string(err) : ("HTTPS request failed (HTTP " + std::to_string(st) + ")");
        }
        return {};
    }
    std::vector<uint8_t> out(body, body + len);
    zlaf_free_buffer(body);
    return out;
}

std::vector<uint8_t> mb_caa_https_get(std::string_view url, int timeout_ms, std::string *err_out) {
    uint8_t *body = nullptr;
    size_t len = 0;
    uint32_t status = 0;
    char cerr[512]{};
    const std::string u(url);
    const int rc = zlaf_https_get_mb_caa(u.c_str(), static_cast<uint32_t>(timeout_ms), &body, &len, &status, cerr, sizeof(cerr));
    if (rc != ZLAF_OK) {
        if (err_out) *err_out = cerr;
        return {};
    }
    std::vector<uint8_t> out;
    if (body && len > 0) {
        out.assign(body, body + len);
    }
    if (body) zlaf_free_buffer(body);
    if (status < 200u || status >= 300u) {
        if (err_out) *err_out = "HTTP " + std::to_string(status);
        return {};
    }
    return out;
}

std::string lucene_escape_str(std::string_view plain) {
    char buf[1024]{};
    const std::string s(plain);
    if (zlaf_metadata_lucene_escape(s.c_str(), buf, sizeof(buf)) != ZLAF_OK) {
        return s;
    }
    return std::string(buf);
}

std::string mb_pass_b_query(std::string_view title, std::string_view artist, bool is_album_entity) {
    auto tokens = [](std::string_view s) {
        std::vector<std::string> out;
        size_t i = 0;
        while (i < s.size()) {
            while (i < s.size() && static_cast<unsigned char>(s[i]) <= 0x20u) ++i;
            const size_t start = i;
            while (i < s.size() && static_cast<unsigned char>(s[i]) > 0x20u) ++i;
            const std::string t = trim_ascii(s.substr(start, i - start));
            if (t.size() >= 2) out.push_back(lucene_escape_str(t));
        }
        return out;
    };

    auto join_and = [](const std::vector<std::string> &items) {
        std::string res;
        for (size_t i = 0; i < items.size(); ++i) {
            if (i > 0) res += " AND ";
            res += items[i];
        }
        return res;
    };

    std::vector<std::string> clauses;
    const auto tt = tokens(title);
    const auto at = tokens(artist);
    if (!tt.empty()) {
        std::vector<std::string> fld;
        const std::string prefix = is_album_entity ? "release:" : "recording:";
        for (const auto &t : tt) fld.push_back(prefix + t);
        clauses.push_back(fld.size() == 1 ? fld.front() : ("(" + join_and(fld) + ")"));
    }
    if (!at.empty()) {
        std::vector<std::string> ar;
        for (const auto &t : at) ar.push_back("artist:" + t);
        clauses.push_back(ar.size() == 1 ? ar.front() : ("(" + join_and(ar) + ")"));
    }
    return join_and(clauses);
}

bool candidate_dedup_key_exists(const std::vector<OnlineMetadataCandidate> &list, const OnlineMetadataCandidate &c) {
    for (const auto &e : list) {
        if (ascii_iequals(e.source, c.source) &&
            ascii_iequals(e.artist, c.artist) &&
            ascii_iequals(e.title, c.title) &&
            ascii_iequals(e.album, c.album)) {
            return true;
        }
    }
    return false;
}

void score_and_sort_candidates(
    std::vector<OnlineMetadataCandidate> &results,
    const zlaf_metadata_query_t &qmeta,
    const OnlineMetadataSearchHints &hints
) {
    bool any_official_album = false;
    for (const auto &c : results) {
        if (ascii_iequals(c.release_status, "Official") &&
            ascii_iequals(c.release_primary_type, "Album")) {
            any_official_album = true;
            break;
        }
    }
    for (auto &c : results) {
        zlaf_metadata_candidate_fields_t fields{};
        fields.title = c.title.c_str();
        fields.artist = c.artist.c_str();
        fields.album = c.album.c_str();
        fields.duration_ms = c.duration_ms;
        fields.track_number = c.track_number;
        fields.release_status = c.release_status.empty() ? nullptr : c.release_status.c_str();
        fields.release_primary_type = c.release_primary_type.empty() ? nullptr : c.release_primary_type.c_str();
        c.score = zlaf_metadata_score_candidate(
            &qmeta, hints.duration_ms, hints.track_number, &fields, any_official_album ? 1 : 0
        );
    }
    std::stable_sort(results.begin(), results.end(), [](const OnlineMetadataCandidate &x, const OnlineMetadataCandidate &y) {
        return x.score > y.score;
    });
}

void replace_all_substr(std::string &s, std::string_view needle, std::string_view repl) {
    if (needle.empty()) return;
    size_t pos = 0;
    while ((pos = s.find(needle, pos)) != std::string::npos) {
        s.replace(pos, needle.size(), repl);
        pos += repl.size();
    }
}

bool is_queueable_file(const std::filesystem::path &path) {
    std::error_code ec;
    const auto link = std::filesystem::symlink_status(path, ec);
    if (ec) return false;
    if (std::filesystem::is_symlink(link)) {
#ifdef _WIN32
        WIN32_FIND_DATAW data{};
        const HANDLE found = FindFirstFileW(path.c_str(), &data);
        if (found == INVALID_HANDLE_VALUE) return false;
        FindClose(found);
        const DWORD tag = data.dwReserved0;
        const bool link_reparse = (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 &&
            (tag == IO_REPARSE_TAG_SYMLINK || tag == IO_REPARSE_TAG_MOUNT_POINT);
        if (link_reparse) return false;
        const auto followed = std::filesystem::status(path, ec);
        return !ec && std::filesystem::is_regular_file(followed);
#else
        return false;
#endif
    }
    return std::filesystem::is_regular_file(link);
}

bool same_canonical_parent(const std::filesystem::path &candidate_file, const std::filesystem::path &track_dir) {
    std::error_code ec1, ec2;
    const auto c1 = std::filesystem::weakly_canonical(candidate_file, ec1);
    const auto c2 = std::filesystem::weakly_canonical(track_dir, ec2);
    if (!ec1 && !ec2) return c1.parent_path() == c2;
    /* OneDrive reparse points can fail canonicalization even when both files share a folder. */
    ec1.clear();
    ec2.clear();
    const auto a1 = std::filesystem::absolute(candidate_file, ec1).lexically_normal();
    const auto a2 = std::filesystem::absolute(track_dir, ec2).lexically_normal();
    if (ec1 || ec2) return false;
    return a1.parent_path() == a2;
}

std::string tag_ci(const TrackMetadataInfo &info, std::string_view key) {
    for (const auto &[k, v] : info.tags) {
        if (ascii_iequals(k, key)) return trim_ascii(v);
    }
    return {};
}

bool filename_is_7zart(std::string_view name) {
    return name.size() >= 6 && ascii_iequals(name.substr(name.size() - 6), ".7zart");
}

/* Same-folder sidecar: art_file tag, then track.7zart / track.7ZART, then cover.7zart. */
std::filesystem::path locate_sidecar_7zart(
    const std::filesystem::path &track_file,
    std::string_view art_file_tag
) {
    std::error_code ec;
    const auto parent_dir = std::filesystem::absolute(track_file, ec).parent_path();
    if (parent_dir.empty() || !std::filesystem::is_directory(parent_dir, ec)) {
        return {};
    }

    auto accept = [&](const std::filesystem::path &cand) -> bool {
        std::error_code fec;
        return std::filesystem::is_regular_file(cand, fec) && !fec && same_canonical_parent(cand, parent_dir);
    };

    const std::string tagged = trim_ascii(art_file_tag);
    if (!tagged.empty() && zlaf_validate_art_filename(tagged.c_str()) == ZLAF_OK) {
        const auto cand = parent_dir / u8_to_path(tagged);
        if (accept(cand)) return cand;
    }

    const std::string stem = path_to_u8(track_file.stem());
    std::filesystem::path tagged_hit;
    std::filesystem::path stem_hit;
    std::filesystem::path cover_hit;
    for (std::filesystem::directory_iterator it(
             parent_dir, std::filesystem::directory_options::skip_permission_denied, ec
         ), end;
         it != end;
         it.increment(ec)) {
        if (ec) {
            ec.clear();
            continue;
        }
        if (!is_queueable_file(it->path())) continue;
        const std::string name = path_to_u8(it->path().filename());
        if (!filename_is_7zart(name)) continue;
        if (!same_canonical_parent(it->path(), parent_dir)) continue;
        if (tagged_hit.empty() && !tagged.empty() && ascii_iequals(name, tagged)) {
            tagged_hit = it->path();
        }
        const auto dot = name.find_last_of('.');
        const std::string base = (dot == std::string::npos) ? name : name.substr(0, dot);
        if (stem_hit.empty() && ascii_iequals(base, stem)) {
            stem_hit = it->path();
        } else if (cover_hit.empty() && ascii_iequals(base, "cover")) {
            cover_hit = it->path();
        }
        if (!tagged_hit.empty() && !stem_hit.empty() && !cover_hit.empty()) break;
    }
    if (!tagged_hit.empty()) return tagged_hit;
    if (!stem_hit.empty()) return stem_hit;
    return cover_hit;
}

bool looks_like_image(const uint8_t *p, size_t n) {
    if (!p || n < 2) return false;
    if (n >= 3 && p[0] == 0xFF && p[1] == 0xD8 && p[2] == 0xFF) return true;
    if (n >= 8 && std::memcmp(p, "\x89PNG\r\n\x1A\n", 8) == 0) return true;
    if (n >= 6 && (std::memcmp(p, "GIF87a", 6) == 0 || std::memcmp(p, "GIF89a", 6) == 0)) return true;
    if (p[0] == 'B' && p[1] == 'M') return true;
    if (n >= 12 && std::memcmp(p, "RIFF", 4) == 0 && std::memcmp(p + 8, "WEBP", 4) == 0) return true;
    return false;
}

bool materialize_art_bytes(const uint8_t *p, size_t n, std::vector<uint8_t> &out) {
    out.clear();
    if (!p || n == 0 || n > (16ull * 1024ull * 1024ull)) return false;
    if (n >= 6 && std::memcmp(p, "7ZART", 5) == 0) {
        uint8_t *pix = nullptr;
        size_t plen = 0;
        const int rc = zlaf_decode_7zart_buffer(p, n, &pix, &plen, nullptr, 0, nullptr, nullptr);
        if (rc == ZLAF_OK && pix && plen > 0 && looks_like_image(pix, plen)) {
            out.assign(pix, pix + plen);
            zlaf_free_buffer(pix);
            return true;
        }
        if (pix) zlaf_free_buffer(pix);
        return false;
    }
    if (!looks_like_image(p, n)) return false;
    out.assign(p, p + n);
    return true;
}

uint32_t read_be_u32(const uint8_t *p) {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}

uint32_t read_be_u24(const uint8_t *p) {
    return (static_cast<uint32_t>(p[0]) << 16) |
           (static_cast<uint32_t>(p[1]) << 8) |
           static_cast<uint32_t>(p[2]);
}

bool flac_picture_payload(const uint8_t *p, size_t len, std::vector<uint8_t> &img) {
    if (len < 32) return false;
    size_t pos = 4;
    const uint32_t mime_len = read_be_u32(p + pos);
    pos += 4;
    if (pos + mime_len + 4 > len) return false;
    pos += mime_len;
    const uint32_t desc_len = read_be_u32(p + pos);
    pos += 4;
    if (pos + desc_len + 20 > len) return false;
    pos += desc_len + 16;
    const uint32_t data_len = read_be_u32(p + pos);
    pos += 4;
    if (data_len == 0 || pos + data_len > len) return false;
    return materialize_art_bytes(p + pos, data_len, img);
}

std::string album_from_vorbis(const uint8_t *p, size_t len) {
    if (len < 8) return {};
    const uint32_t vlen = read_le_u32(p);
    size_t pos = 4;
    if (pos + vlen + 4 > len) return {};
    pos += vlen;
    const uint32_t count = read_le_u32(p + pos);
    pos += 4;
    for (uint32_t i = 0; i < count && pos + 4 <= len; ++i) {
        const uint32_t clen = read_le_u32(p + pos);
        pos += 4;
        if (pos + clen > len) break;
        std::string_view sv(reinterpret_cast<const char *>(p + pos), clen);
        pos += clen;
        const size_t eq = sv.find('=');
        if (eq == std::string_view::npos) continue;
        if (ascii_iequals(sv.substr(0, eq), "album")) return trim_ascii(sv.substr(eq + 1));
    }
    return {};
}

std::string album_from_json_tags(std::string_view json) {
    JsonValue doc;
    if (!parse_json(json, doc) || !doc.is_object()) return {};
    for (const auto &[k, v] : doc.as_object()) {
        if (ascii_iequals(k, "album")) return trim_ascii(v.as_string());
    }
    return {};
}

bool id3_apic_bytes(const uint8_t *data, size_t len, std::vector<uint8_t> &out) {
    if (len < 10 || std::memcmp(data, "ID3", 3) != 0) return false;
    const int ver = data[3];
    if (ver < 2 || ver > 4) return false;
    auto synchsafe = [](const uint8_t *p) {
        return (static_cast<uint32_t>(p[0] & 0x7F) << 21) |
               (static_cast<uint32_t>(p[1] & 0x7F) << 14) |
               (static_cast<uint32_t>(p[2] & 0x7F) << 7) |
               static_cast<uint32_t>(p[3] & 0x7F);
    };
    const uint32_t tag_size = synchsafe(data + 6);
    if (tag_size < 10 || 10ull + tag_size > len) return false;
    size_t pos = 10;
    const size_t end = 10ull + tag_size;
    while (pos + 10 <= end) {
        if (data[pos] == 0) break;
        std::string fid;
        uint32_t fsz = 0;
        size_t body = 0;
        if (ver == 2) {
            if (pos + 6 > end) break;
            fid.assign(reinterpret_cast<const char *>(data + pos), 3);
            fsz = read_be_u24(data + pos + 3);
            body = pos + 6;
        } else {
            fid.assign(reinterpret_cast<const char *>(data + pos), 4);
            fsz = (ver == 4) ? synchsafe(data + pos + 4) : read_be_u32(data + pos + 4);
            body = pos + 10;
        }
        if (fsz > end - body) break;
        const bool apic = (ver == 2) ? (fid == "PIC") : (fid == "APIC");
        if (apic && fsz > 4) {
            const uint8_t *fp = data + body;
            size_t i = 1;
            if (ver == 2) {
                if (fsz < 6) {
                    pos = body + fsz;
                    continue;
                }
                i = 1 + 3 + 1;
            } else {
                while (i < fsz && fp[i] != 0) ++i;
                if (i >= fsz) {
                    pos = body + fsz;
                    continue;
                }
                ++i;
                if (i >= fsz) break;
                ++i;
            }
            const uint8_t enc = fp[0];
            if (enc == 1 || enc == 2) {
                while (i + 1 < fsz && !(fp[i] == 0 && fp[i + 1] == 0)) ++i;
                if (i + 1 < fsz) i += 2;
            } else {
                while (i < fsz && fp[i] != 0) ++i;
                if (i < fsz) ++i;
            }
            if (i < fsz && materialize_art_bytes(fp + i, fsz - i, out)) return true;
        }
        pos = body + fsz;
    }
    return false;
}

struct BinReader {
    std::ifstream in;
    explicit BinReader(const std::filesystem::path &path) : in(path, std::ios::binary) {}
    bool ok() const { return static_cast<bool>(in); }
    bool read_exact(void *dst, size_t n) {
        if (n == 0) return true;
        in.read(reinterpret_cast<char *>(dst), static_cast<std::streamsize>(n));
        return static_cast<bool>(in) && static_cast<size_t>(in.gcount()) == n;
    }
    bool read_vec(std::vector<uint8_t> &out, size_t n) {
        out.resize(n);
        if (!read_exact(out.data(), n)) {
            out.clear();
            return false;
        }
        return true;
    }
    bool skip(uint64_t n) {
        in.seekg(static_cast<std::streamoff>(n), std::ios::cur);
        return static_cast<bool>(in);
    }
};

struct PeekedCover {
    std::vector<uint8_t> bytes;
    std::string album;
};

bool peek_7zlaf_cover(const std::filesystem::path &path, PeekedCover &out) {
    BinReader in(path);
    if (!in.ok()) return false;
    uint8_t prefix[40]{};
    if (!in.read_exact(prefix, sizeof(prefix))) return false;
    int ver = 0;
    uint32_t tlen = 0;
    uint32_t alen = 0;
    if (!parse_7zlaf_header_lengths(prefix, sizeof(prefix), &ver, &tlen, &alen)) return false;
    if (tlen > (1024u * 1024u) || alen > (16u * 1024u * 1024u)) return false;
    std::vector<uint8_t> tags;
    if (tlen > 0 && !in.read_vec(tags, tlen)) return false;
    if (!tags.empty()) out.album = album_from_json_tags(std::string_view(reinterpret_cast<const char *>(tags.data()), tags.size()));
    if (alen == 0) return false;
    std::vector<uint8_t> stored;
    if (!in.read_vec(stored, alen)) return false;
    return materialize_art_bytes(stored.data(), stored.size(), out.bytes);
}

bool peek_flac_cover(const std::filesystem::path &path, PeekedCover &out) {
    BinReader in(path);
    if (!in.ok()) return false;
    uint8_t magic[4]{};
    if (!in.read_exact(magic, 4) || std::memcmp(magic, "fLaC", 4) != 0) return false;
    bool last = false;
    size_t budget = 8ull * 1024ull * 1024ull;
    bool got_art = false;
    while (!last && budget >= 4) {
        uint8_t hdr[4]{};
        if (!in.read_exact(hdr, 4)) return got_art;
        last = (hdr[0] & 0x80u) != 0;
        const uint8_t btype = hdr[0] & 0x7Fu;
        const uint32_t blen = read_be_u24(hdr + 1);
        if (blen > budget) return got_art;
        budget -= blen;
        if (btype == 4 || btype == 6) {
            std::vector<uint8_t> block;
            if (!in.read_vec(block, blen)) return got_art;
            if (btype == 4 && out.album.empty()) out.album = album_from_vorbis(block.data(), block.size());
            if (btype == 6 && !got_art) got_art = flac_picture_payload(block.data(), block.size(), out.bytes);
        } else if (!in.skip(blen)) {
            return got_art;
        }
    }
    return got_art;
}

bool peek_riff_or_id3_cover(const std::filesystem::path &path, PeekedCover &out) {
    BinReader in(path);
    if (!in.ok()) return false;
    uint8_t hdr[12]{};
    if (!in.read_exact(hdr, 12)) return false;
    if (std::memcmp(hdr, "ID3", 3) == 0) {
        in.in.clear();
        in.in.seekg(0, std::ios::beg);
        const uint32_t tag_size =
            (static_cast<uint32_t>(hdr[6] & 0x7F) << 21) |
            (static_cast<uint32_t>(hdr[7] & 0x7F) << 14) |
            (static_cast<uint32_t>(hdr[8] & 0x7F) << 7) |
            static_cast<uint32_t>(hdr[9] & 0x7F);
        const size_t need = std::min<size_t>(10ull + tag_size, 8ull * 1024ull * 1024ull);
        std::vector<uint8_t> tag;
        if (!in.read_vec(tag, need)) return false;
        return id3_apic_bytes(tag.data(), tag.size(), out.bytes);
    }
    if (!(std::memcmp(hdr, "RIFF", 4) == 0 && std::memcmp(hdr + 8, "WAVE", 4) == 0)) return false;
    size_t budget = 64ull * 1024ull * 1024ull;
    while (budget >= 8) {
        uint8_t ch[8]{};
        if (!in.read_exact(ch, 8)) return false;
        const uint32_t csz = read_le_u32(ch + 4);
        const uint32_t padded = csz + (csz & 1u);
        if (padded > budget) return false;
        budget -= padded;
        const bool id3 = std::memcmp(ch, "ID3 ", 4) == 0 || std::memcmp(ch, "id3 ", 4) == 0;
        const bool info = std::memcmp(ch, "LIST", 4) == 0;
        if ((id3 || info) && csz > 0 && csz <= (8u * 1024u * 1024u)) {
            std::vector<uint8_t> chunk;
            if (!in.read_vec(chunk, csz)) return false;
            if ((csz & 1u) && !in.skip(1)) return !out.bytes.empty();
            if (id3 && id3_apic_bytes(chunk.data(), chunk.size(), out.bytes)) return true;
            if (info && chunk.size() >= 4 && std::memcmp(chunk.data(), "INFO", 4) == 0 && out.album.empty()) {
                size_t ipos = 4;
                while (ipos + 8 <= chunk.size()) {
                    const uint32_t isz = read_le_u32(chunk.data() + ipos + 4);
                    const size_t istart = ipos + 8;
                    if (istart + isz > chunk.size()) break;
                    if (std::memcmp(chunk.data() + ipos, "IPRD", 4) == 0) {
                        out.album = trim_ascii(std::string_view(reinterpret_cast<const char *>(chunk.data() + istart), isz));
                    }
                    ipos = istart + isz + (isz & 1u);
                }
            }
        } else if (!in.skip(padded)) {
            return !out.bytes.empty();
        }
    }
    return !out.bytes.empty();
}

bool peek_embedded_cover(const std::filesystem::path &path, PeekedCover &out) {
    const std::string ext = extension_lower_with_dot(path);
    if (ext == ".7zlaf") return peek_7zlaf_cover(path, out);
    if (ext == ".flac") return peek_flac_cover(path, out);
    if (ext == ".wav" || ext == ".wave" || ext == ".mp3") return peek_riff_or_id3_cover(path, out);
    return false;
}

bool albums_compatible(std::string_view want, std::string_view got) {
    if (want.empty() || got.empty()) return true;
    return ascii_iequals(want, got);
}

struct SiblingCacheEntry {
    uint64_t stamp = 0;
    bool searched = false;
    std::vector<uint8_t> bytes;
    std::string source;
};

std::mutex g_sibling_art_mu;
std::map<std::string, SiblingCacheEntry> g_sibling_art_cache;

uint64_t folder_art_stamp(const std::filesystem::path &folder) {
    uint64_t h = 1469598103934665603ull;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(folder, std::filesystem::directory_options::skip_permission_denied, ec), end;
         it != end;
         it.increment(ec)) {
        if (ec) {
            ec.clear();
            continue;
        }
        if (!is_queueable_file(it->path())) continue;
        const std::string ext = extension_lower_with_dot(it->path());
        if (!is_supported_audio_extension(path_to_u8(it->path())) && ext != ".jpg" && ext != ".jpeg" &&
            ext != ".png" && ext != ".webp" && ext != ".bmp" && ext != ".7zart") {
            continue;
        }
        const auto sz = it->file_size(ec);
        if (ec) {
            ec.clear();
            continue;
        }
        h ^= static_cast<uint64_t>(sz);
        h *= 1099511628211ull;
        const std::string name = path_to_u8(it->path().filename());
        for (unsigned char c : name) {
            h ^= c;
            h *= 1099511628211ull;
        }
    }
    return h;
}

bool resolve_sibling_album_artwork_impl(std::string_view track_path, TrackMetadataInfo &info) {
    std::error_code ec;
    const auto track = u8_to_path(track_path);
    if (track.empty()) return false;
    const auto folder = std::filesystem::absolute(track, ec).parent_path();
    if (ec || folder.empty() || !std::filesystem::is_directory(folder, ec)) return false;
    const std::string want_album = tag_ci(info, "album");
    const std::string folder_key = path_to_u8(folder.lexically_normal()) + "\n" + ascii_to_lower(want_album);
    const uint64_t stamp = folder_art_stamp(folder);
    {
        std::lock_guard<std::mutex> lock(g_sibling_art_mu);
        const auto it = g_sibling_art_cache.find(folder_key);
        if (it != g_sibling_art_cache.end() && it->second.searched && it->second.stamp == stamp) {
            if (it->second.bytes.empty()) return false;
            info.art_bytes = it->second.bytes;
            info.art_source = it->second.source;
            if (info.art_codec.empty()) info.art_codec = "Sibling";
            return true;
        }
    }

    const auto self = std::filesystem::absolute(track, ec).lexically_normal();
    PeekedCover found;
    std::string source;
    int seen = 0;
    for (std::filesystem::directory_iterator it(folder, std::filesystem::directory_options::skip_permission_denied, ec), end;
         it != end && seen < 48;
         it.increment(ec)) {
        if (ec) {
            ec.clear();
            continue;
        }
        if (!is_queueable_file(it->path())) continue;
        if (!is_supported_audio_extension(path_to_u8(it->path()))) continue;
        const auto other = std::filesystem::absolute(it->path(), ec).lexically_normal();
        if (ec || other == self) continue;
        ++seen;
        PeekedCover peek;
        if (!peek_embedded_cover(it->path(), peek)) continue;
        if (!albums_compatible(want_album, peek.album)) continue;
        found = std::move(peek);
        source = "Sibling album artwork (" + path_to_u8(it->path().filename()) + ")";
        break;
    }

    {
        std::lock_guard<std::mutex> lock(g_sibling_art_mu);
        SiblingCacheEntry entry;
        entry.stamp = stamp;
        entry.searched = true;
        entry.bytes = found.bytes;
        entry.source = source;
        g_sibling_art_cache[folder_key] = std::move(entry);
    }
    if (found.bytes.empty()) return false;
    info.art_bytes = std::move(found.bytes);
    info.art_source = std::move(source);
    if (info.art_codec.empty()) info.art_codec = "Sibling";
    return true;
}

} // namespace

const std::vector<std::string> &supported_audio_extensions() {
    static const std::vector<std::string> kExts = {
        ".7zlaf", ".wav",  ".wave", ".flac", ".mp3", ".m4a",
        ".aac",   ".ogg",  ".opus", ".aiff", ".aif", ".wv",
        ".ape",   ".wma",  ".caf"
    };
    return kExts;
}

bool is_supported_audio_extension(std::string_view path) {
    const std::string ext = extension_lower_with_dot(u8_to_path(path));
    if (ext.empty()) return false;
    const auto &exts = supported_audio_extensions();
    return std::find(exts.begin(), exts.end(), ext) != exts.end();
}

std::string normalize_encoder_backend_id(std::string_view raw, bool *was_invalid, std::string *warning_out) {
    if (was_invalid) *was_invalid = false;
    if (warning_out) warning_out->clear();
    const std::string trimmed = trim_ascii(raw);
    if (trimmed.empty()) {
        return ZLAF_BACKEND_V6_STANDARD;
    }
    char canon[32]{};
    char lbl[64]{};
    if (zlaf_normalize_backend(trimmed.c_str(), canon, sizeof(canon), lbl, sizeof(lbl)) == ZLAF_OK && canon[0]) {
        return std::string(canon);
    }
    if (was_invalid) *was_invalid = true;
    if (warning_out) {
        *warning_out = "Unrecognized saved encoder backend '" + trimmed + "' was ignored; using " + ZLAF_LABEL_V6_STANDARD + ".";
    }
    return ZLAF_BACKEND_V6_STANDARD;
}

bool is_v6_encoder_backend(std::string_view backend_id) {
    const std::string id = normalize_encoder_backend_id(backend_id);
    return id != ZLAF_BACKEND_CLASSIC && id != ZLAF_BACKEND_V7_CHUNKED;
}

std::string encoder_generation_ui_label(std::string_view backend_id) {
    const std::string id = normalize_encoder_backend_id(backend_id);
    if (id == ZLAF_BACKEND_V7_CHUNKED) return "V7";
    if (id == ZLAF_BACKEND_CLASSIC) return "V5";
    return "V6";
}

std::string encoder_container_ui_label(std::string_view backend_id) {
    if (!backend_id.empty() && normalize_encoder_backend_id(backend_id) == ZLAF_BACKEND_V7_CHUNKED) {
        return ".7ZLAF v7";
    }
    return ".7ZLAF v5";
}

const std::vector<EncoderBackendSpec> &encoder_backend_specs() {
    static const std::string kContainer = encoder_container_ui_label();
    static const std::vector<EncoderBackendSpec> kSpecs = {
        {
            ZLAF_BACKEND_V6_STANDARD,
            ZLAF_LABEL_V6_STANDARD,
            "V6 Standard (8T)",
            "Parallel V6 " + kContainer + " encoder targeting up to 8 logical worker threads "
            "(prefers bundled HWI logical thread count with OS fallback), clamped by OS CPU affinity "
            "and available RAM safety limits with zero nested BLAS oversubscription. Concurrency target, not guaranteed CPU %.",
            false
        },
        {
            ZLAF_BACKEND_V6_POTATO,
            ZLAF_LABEL_V6_POTATO,
            "V6 Potato (1T)",
            "Single-thread V6 " + kContainer + " encoder retaining the Low-End Compatible single-worker algorithm "
            "(1 worker, zero subprocesses, 256K-frame source decode chunks, baseline CPU Cholesky LPC + grouped Sign-LMS, "
            "calibrated Rice partitioning, and bounded 4-8 MiB LZMA2 dictionaries; never routes to classic). "
            "Produces bit-exact " + kContainer + " files readable by all v5 decoders.",
            false
        },
        {
            ZLAF_BACKEND_V6_HIGH,
            ZLAF_LABEL_V6_HIGH,
            "V6 High (1/2 CPU)",
            "Parallel V6 " + kContainer + " encoder targeting half of detected logical CPU threads "
            "(minimum 1; prefers bundled HWI logical thread count with OS fallback), clamped by OS CPU affinity "
            "and available RAM with zero nested BLAS oversubscription. Concurrency target, not guaranteed CPU %.",
            false
        },
        {
            ZLAF_BACKEND_V6_EXPERIMENTAL,
            ZLAF_LABEL_V6_EXPERIMENTAL,
            "V6 Experimental (ALL)",
            "Parallel V6 " + kContainer + " encoder targeting all detected logical CPU threads "
            "(prefers bundled HWI logical thread count with OS fallback), clamped by OS CPU affinity "
            "and available RAM safety limits with zero nested BLAS oversubscription. Concurrency target, not guaranteed CPU %.",
            false
        },
        {
            ZLAF_BACKEND_CLASSIC,
            ZLAF_LABEL_CLASSIC,
            "Standard v5",
            "Classic " + kContainer + " encoder using multi-core worker pools and parallel LZMA2 stream racing across CPU cores "
            "(supports Fast/Aggressive/Insane compression profile selection).",
            true
        }
    };
    return kSpecs;
}

EncoderBackendSpec v7_encoder_backend_spec() {
    return {
        ZLAF_BACKEND_V7_CHUNKED,
        ZLAF_LABEL_V7_CHUNKED,
        "V7 Chunked (Cov-LPC)",
        "Experimental chunked .7ZLAF v7 encoder using Cov-LPC-36/48/64 predictors, Cross-FIR, "
        "LMS refinement, Rice + LZMA2 entropy coding, and an O(1) seek table. Supports "
        "Fast, Aggressive, and Insane compression profiles (gated by Settings > Developer).",
        true
    };
}

std::vector<EncoderBackendSpec> encoder_backend_specs_for_ui(bool include_v7) {
    auto out = encoder_backend_specs();
    if (include_v7) {
        out.push_back(v7_encoder_backend_spec());
    }
    return out;
}

EncoderBackendSpec get_encoder_backend_spec(std::string_view id_or_alias) {
    const std::string id = normalize_encoder_backend_id(id_or_alias);
    if (id == ZLAF_BACKEND_V7_CHUNKED) {
        return v7_encoder_backend_spec();
    }
    for (const auto &spec : encoder_backend_specs()) {
        if (spec.id == id) return spec;
    }
    return encoder_backend_specs().front();
}

std::string resolve_effective_encoder_profile(std::string_view backend_id, std::string_view ui_profile) {
    const auto spec = get_encoder_backend_spec(backend_id);
    if (!spec.supports_profile_selection) {
        return "Fast";
    }
    const std::string p = trim_ascii(ui_profile);
    if (ascii_iequals(p, "Aggressive")) return "Aggressive";
    if (ascii_iequals(p, "Insane")) return "Insane";
    return "Fast";
}

std::string format_encoder_budget_notice(std::string_view backend_id) {
    const auto spec = get_encoder_backend_spec(backend_id);
    if (spec.id == ZLAF_BACKEND_V7_CHUNKED) {
        const char *simd_isa = zlaf_v7_simd_isa();
        char v7buf[1024]{};
        std::snprintf(
            v7buf, sizeof(v7buf),
            "Uses %s (ZCK v7 chunked Cov-LPC-36/48/64 + Cross-FIR + LMS + Rice + LZMA2, "
            "SIMD ISA: %s, O(1) seek table, SHA-256 decode verification; supports Fast, Aggressive, "
            "and Insane compression profiles). Chunk duration and worker threads are configured below "
            "in Settings > Conversion.",
            spec.label.c_str(),
            (simd_isa && simd_isa[0]) ? simd_isa : "scalar"
        );
        return std::string(v7buf);
    }
    zlaf_worker_budget_t b{};
    const int32_t hwi = zlaf_detect_hwi_logical_cpus();
    zlaf_resolve_worker_budget(spec.id.c_str(), hwi, 0, 0, 0, 0, &b);
    const std::string src_lbl = (std::string_view(b.logical_source) == "hwi") ? "HWI" : "OS fallback";
    char buf[1024]{};
    if (spec.id == ZLAF_BACKEND_CLASSIC) {
        std::snprintf(
            buf, sizeof(buf),
            "Uses %s (%d logical threads via %s, %d OS-affinity CPUs; supports Fast, Aggressive, and Insane compression profiles "
            "with independent SHA-256 decode verification).",
            spec.label.c_str(), static_cast<int>(b.logical_cpus), src_lbl.c_str(), static_cast<int>(b.affinity_cpus)
        );
        return std::string(buf);
    }
    std::snprintf(
        buf, sizeof(buf),
        "Uses %s (target %d thread(s); resolved budget %d worker(s); %d logical threads via %s, %d OS-affinity CPUs; "
        "256K-frame streaming chunks, shared-memory Rice pilot, bounded 4-8 MiB LZMA2 streams, worker BLAS pinned to 1 thread, SHA-256 verification). "
        "Thread counts are concurrency targets, not guaranteed CPU %%. Compression profile selection is disabled in V6 modes (stored Classic profile is preserved).",
        spec.label.c_str(),
        static_cast<int>(b.target_workers),
        static_cast<int>(b.effective_workers),
        static_cast<int>(b.logical_cpus),
        src_lbl.c_str(),
        static_cast<int>(b.affinity_cpus)
    );
    return std::string(buf);
}

std::string CdDiscToc::signature() const {
    std::string out = normalize_optical_device_id(device) + "|" + std::to_string(audio_leadout_lba);
    for (const auto &tr : tracks) {
        out += "|" + std::to_string(tr.track_number) + ":" +
               std::to_string(tr.start_lba) + ":" + std::to_string(tr.sectors);
    }
    return out;
}

std::string QueueItem::identity() const {
    if (is_cd_track) {
        return "cd:" + normalize_optical_device_id(cd_device) + ":" + disc_signature + ":" + std::to_string(track_number);
    }
    std::string base;
    if (album_container && !album_container->canonical_path.empty()) {
        base = album_container->canonical_path;
    } else {
        base = canonical_container_key(file_path);
    }
    if (is_album_track && track_number > 0) {
        return base + "#track=" + std::to_string(track_number);
    }
    return base;
}

std::string QueueItem::playlist_uri() const {
    if (is_cd_track) {
        return identity();
    }
    if (is_album_track && track_number > 0) {
        return format_track_uri(file_path, static_cast<uint32_t>(track_number));
    }
    return file_path;
}

std::string QueueItem::display_name() const {
    /* DEF-13(a): hostile tag text is sanitised for display — control
     * characters (queue-row overflow) become spaces and BiDi override /
     * isolate characters (U+202E extension spoofing) are stripped. */
    const auto safe_title = [](std::string_view raw) {
        return trim_ascii(sanitize_display_text(raw));
    };
    if (is_cd_track) {
        char num_buf[16]{};
        std::snprintf(num_buf, sizeof(num_buf), "%02d", track_number);
        const std::string t = safe_title(title).empty() ? ("Track " + std::string(num_buf)) : safe_title(title);
        return "[CD " + cd_device + "] " + num_buf + " - " + t;
    }
    if (unresolved) {
        const char *tag = "[Missing] ";
        if (unresolved_reason == UnresolvedReason::CorruptFile) tag = "[Corrupt] ";
        else if (unresolved_reason == UnresolvedReason::TrackMissing) tag = "[Track Missing] ";
        if (is_album_track && track_number > 0) {
            char num_buf[16]{};
            std::snprintf(num_buf, sizeof(num_buf), "%02d", track_number);
            const std::string t = safe_title(title).empty()
                                      ? (path_to_u8(u8_to_path(file_path).filename()) + "#track=" + std::to_string(track_number))
                                      : (std::string(num_buf) + " - " + safe_title(title));
            return std::string(tag) + t;
        }
        const std::string t = safe_title(title).empty()
                                  ? path_to_u8(u8_to_path(file_path).filename())
                                  : safe_title(title);
        return std::string(tag) + t;
    }
    if (is_album_track) {
        char num_buf[16]{};
        std::snprintf(num_buf, sizeof(num_buf), "%02d", std::max(1, track_number));
        const std::string t = safe_title(title).empty() ? ("Track " + std::string(num_buf)) : safe_title(title);
        return std::string(num_buf) + " - " + t;
    }
    return path_to_u8(u8_to_path(file_path).filename());
}

std::string QueueItem::tooltip_text() const {
    if (is_cd_track) {
        return "Audio CD " + cd_device + " \xE2\x80\x94 Track " + std::to_string(track_number) +
               " (LBA " + std::to_string(start_lba) + ", " + std::to_string(sectors) + " sectors)";
    }
    std::error_code ec;
    const auto abs = std::filesystem::absolute(u8_to_path(file_path), ec);
    std::string tip = path_to_native_u8(ec ? u8_to_path(file_path) : abs.lexically_normal());
    if (is_album_track && track_number > 0) {
        tip += " \xE2\x80\x94 Track " + std::to_string(track_number);
        if (!trim_ascii(title).empty()) {
            tip += " (" + trim_ascii(title) + ")";
        }
    }
    if (unresolved) {
        tip += " [" + std::string(unresolved_reason_label(unresolved_reason));
        if (!unresolved_detail.empty()) {
            tip += ": " + unresolved_detail;
        }
        tip += "]";
    }
    return tip;
}

int AudioQueue::add_files(const std::vector<std::string> &paths) {
    int added = 0;
    std::error_code ec;
    std::map<std::string, std::shared_ptr<const ContainerHandle>> v6_cache;

    for (const auto &raw : paths) {
        const ParsedTrackUri parsed = parse_track_uri(trim_ascii(raw));
        if (parsed.file_path.empty()) continue;

        const auto p = u8_to_path(parsed.file_path);
        if (!std::filesystem::exists(p, ec) || ec) {
            ec.clear();
            continue;
        }
        if (!is_queueable_file(p)) continue;
        if (!is_supported_audio_extension(parsed.file_path)) continue;

        const auto abs = std::filesystem::absolute(p, ec);
        const std::string norm_u8 = path_to_u8((ec ? p : abs).lexically_normal());
        ec.clear();

        if (is_chunked_container_file(norm_u8.c_str())) {
            const std::string ckey = canonical_container_key(norm_u8);
            std::shared_ptr<const ContainerHandle> handle;
            auto it = v6_cache.find(ckey);
            if (it != v6_cache.end()) {
                handle = it->second;
            } else {
                handle = load_container_handle(norm_u8);
                v6_cache.emplace(ckey, handle);
            }
            if (!handle || handle->tracks.empty()) {
                continue;
            }

            if (parsed.track_number.has_value()) {
                const int vec_idx = handle->find_track_vec_index_by_number(*parsed.track_number);
                if (vec_idx < 0) continue;
                QueueItem qi = build_container_queue_item(handle, static_cast<uint32_t>(vec_idx), true);
                if (index_of_identity(qi.identity()) >= 0) continue;
                items.push_back(std::move(qi));
                ++added;
            } else if (handle->probe.is_album != 0 || handle->tracks.size() > 1) {
                for (uint32_t vi = 0; vi < static_cast<uint32_t>(handle->tracks.size()); ++vi) {
                    QueueItem qi = build_container_queue_item(handle, vi, true);
                    if (index_of_identity(qi.identity()) >= 0) continue;
                    items.push_back(std::move(qi));
                    ++added;
                }
            } else {
                QueueItem qi = build_container_queue_item(handle, 0u, false);
                if (index_of_identity(qi.identity()) >= 0) continue;
                items.push_back(std::move(qi));
                ++added;
            }
            continue;
        }

        if (parsed.track_number.has_value() && *parsed.track_number != 1u) {
            continue;
        }
        QueueItem item;
        item.is_cd_track = false;
        item.file_path = norm_u8;
        if (index_of_identity(item.identity()) >= 0) continue;
        items.push_back(std::move(item));
        ++added;
    }
    return added;
}

int AudioQueue::add_folder(const std::string &folder_path, bool recursive) {
    std::error_code ec;
    const auto root = u8_to_path(folder_path);
    if (!std::filesystem::exists(root, ec) || !std::filesystem::is_directory(root, ec)) return 0;

    std::vector<std::string> found;
    auto consider_entry = [&](const std::filesystem::directory_entry &de) {
        if (!is_queueable_file(de.path())) return;
        const std::string u8 = path_to_u8(de.path());
        if (is_supported_audio_extension(u8)) {
            found.push_back(u8);
        }
    };

    if (recursive) {
        for (std::filesystem::recursive_directory_iterator it(
                 root, std::filesystem::directory_options::skip_permission_denied, ec
             ), end;
             it != end && !ec;
             it.increment(ec)) {
            if (std::filesystem::is_symlink(it->symlink_status(ec))) {
                it.disable_recursion_pending();
                ec.clear();
                continue;
            }
            consider_entry(*it);
        }
    } else {
        for (std::filesystem::directory_iterator it(
                 root, std::filesystem::directory_options::skip_permission_denied, ec
             ), end;
             it != end && !ec;
             it.increment(ec)) {
            consider_entry(*it);
        }
    }

    std::sort(found.begin(), found.end(), [](const std::string &a, const std::string &b) {
        return ascii_to_lower(a) < ascii_to_lower(b);
    });
    return add_files(found);
}

bool AudioQueue::has_cd_tracks(const std::string &device) const {
    const std::string norm = normalize_optical_device_id(device);
    for (const auto &it : items) {
        if (it.is_cd_track && normalize_optical_device_id(it.cd_device) == norm) {
            return true;
        }
    }
    return false;
}

std::vector<QueueItem> AudioQueue::sync_cd_disc_tracks(
    const CdDiscToc &toc,
    const OnlineMetadataCandidate *meta,
    const std::vector<uint8_t> &artwork,
    bool only_if_present
) {
    const std::string norm_dev = normalize_optical_device_id(toc.device);
    if (only_if_present && !has_cd_tracks(toc.device)) {
        return {};
    }
    const std::string sig = toc.signature();
    std::vector<QueueItem> built;
    built.reserve(toc.tracks.size());
    for (size_t i = 0; i < toc.tracks.size(); ++i) {
        const auto &tr = toc.tracks[i];
        QueueItem qi;
        qi.is_cd_track = true;
        qi.cd_device = toc.device;
        qi.disc_signature = sig;
        qi.track_number = tr.track_number;
        qi.start_lba = tr.start_lba;
        qi.sectors = tr.sectors;
        qi.duration_sec = tr.duration_sec;
        qi.title = tr.title;
        if (meta != nullptr) {
            qi.artist = meta->artist;
            qi.album = meta->album;
            qi.year = meta->year;
            if (i < meta->tracks.size() && !trim_ascii(meta->tracks[i].title).empty()) {
                qi.title = trim_ascii(meta->tracks[i].title);
            }
        }
        if (trim_ascii(qi.title).empty()) {
            char num_buf[16]{};
            std::snprintf(num_buf, sizeof(num_buf), "Track %02d", tr.track_number);
            qi.title = num_buf;
        }
        qi.art_bytes = artwork;
        built.push_back(std::move(qi));
    }

    int insert_at = static_cast<int>(items.size());
    for (int idx = static_cast<int>(items.size()) - 1; idx >= 0; --idx) {
        if (items[static_cast<size_t>(idx)].is_cd_track &&
            normalize_optical_device_id(items[static_cast<size_t>(idx)].cd_device) == norm_dev) {
            insert_at = idx;
            items.erase(items.begin() + idx);
        }
    }
    insert_at = std::clamp(insert_at, 0, static_cast<int>(items.size()));
    items.insert(items.begin() + insert_at, built.begin(), built.end());
    return built;
}

bool AudioQueue::remove_cd_tracks(const std::string &device) {
    const std::string norm = normalize_optical_device_id(device);
    bool removed = false;
    for (int idx = static_cast<int>(items.size()) - 1; idx >= 0; --idx) {
        if (items[static_cast<size_t>(idx)].is_cd_track &&
            normalize_optical_device_id(items[static_cast<size_t>(idx)].cd_device) == norm) {
            items.erase(items.begin() + idx);
            removed = true;
        }
    }
    return removed;
}

void AudioQueue::remove_rows(std::vector<int> rows) {
    std::sort(rows.begin(), rows.end());
    rows.erase(std::unique(rows.begin(), rows.end()), rows.end());
    for (int i = static_cast<int>(rows.size()) - 1; i >= 0; --i) {
        const int r = rows[static_cast<size_t>(i)];
        if (r >= 0 && r < static_cast<int>(items.size())) {
            items.erase(items.begin() + r);
        }
    }
}

bool AudioQueue::reorder_row(int from_index, int to_index) {
    const int n = static_cast<int>(items.size());
    if (from_index < 0 || from_index >= n || to_index < 0 || to_index >= n) {
        return false;
    }
    if (from_index < to_index) {
        std::rotate(items.begin() + from_index, items.begin() + from_index + 1, items.begin() + to_index + 1);
    } else if (to_index < from_index) {
        std::rotate(items.begin() + to_index, items.begin() + from_index, items.begin() + from_index + 1);
    }
    return true;
}

int AudioQueue::index_of_identity(const std::string &id) const {
    for (size_t i = 0; i < items.size(); ++i) {
        if (items[i].identity() == id) return static_cast<int>(i);
    }
    return -1;
}

int AudioQueue::hot_swap_container_handle(
    std::string_view canonical_or_raw_path,
    std::shared_ptr<const ContainerHandle> new_handle
) {
    if (!new_handle) return 0;
    const std::string target_key = trim_ascii(canonical_or_raw_path).empty()
                                       ? new_handle->canonical_path
                                       : canonical_container_key(canonical_or_raw_path);
    if (target_key.empty()) return 0;

    int updated = 0;
    for (auto &it : items) {
        if (it.is_cd_track) continue;
        const bool match =
            (it.album_container && it.album_container->canonical_path == target_key) ||
            (!it.file_path.empty() && canonical_container_key(it.file_path) == target_key);
        if (!match) continue;

        int vec_idx = -1;
        if (it.track_number > 0) {
            vec_idx = new_handle->find_track_vec_index_by_number(static_cast<uint32_t>(it.track_number));
        }
        if (vec_idx < 0 && it.album_track_vec_index < new_handle->tracks.size()) {
            vec_idx = static_cast<int>(it.album_track_vec_index);
        }

        if (vec_idx >= 0) {
            const bool keep_virtual = it.is_album_track ||
                                      new_handle->probe.is_album != 0 ||
                                      new_handle->tracks.size() > 1;
            const bool had_eager_art = !it.art_bytes.empty();
            QueueItem refreshed = build_container_queue_item(
                new_handle, static_cast<uint32_t>(vec_idx), keep_virtual
            );
            if (had_eager_art && !refreshed.art_id.empty()) {
                refreshed.art_bytes = new_handle->get_artwork_bytes(refreshed.art_id);
            }
            it = std::move(refreshed);
        } else {
            it.file_path = new_handle->file_path;
            it.album_container.reset();
            it.unresolved = true;
            it.unresolved_reason = UnresolvedReason::TrackMissing;
            it.unresolved_detail = "Track " + std::to_string(it.track_number) +
                                   " no longer exists in updated container";
        }
        ++updated;
    }
    return updated;
}

int AudioQueue::relink_unresolved_container(
    int row_index,
    std::string_view new_file_path,
    std::string *error_out
) {
    if (error_out) error_out->clear();
    if (row_index < 0 || row_index >= static_cast<int>(items.size())) {
        if (error_out) *error_out = "Queue row index out of range";
        return 0;
    }
    const QueueItem &seed = items[static_cast<size_t>(row_index)];
    if (!seed.unresolved) {
        if (error_out) *error_out = "Selected queue row is already resolved";
        return 0;
    }

    const ParsedTrackUri new_parsed = parse_track_uri(trim_ascii(new_file_path));
    if (new_parsed.file_path.empty()) {
        if (error_out) *error_out = "New file path is empty";
        return 0;
    }
    std::error_code ec;
    const auto new_p = u8_to_path(new_parsed.file_path);
    if (!std::filesystem::exists(new_p, ec) || ec || !is_queueable_file(new_p)) {
        if (error_out) *error_out = "Replacement audio file does not exist";
        return 0;
    }
    const auto abs_new = std::filesystem::absolute(new_p, ec);
    const std::string norm_new_u8 = path_to_u8((ec ? new_p : abs_new).lexically_normal());
    ec.clear();

    const std::string old_key = canonical_container_key(seed.file_path);
    const std::string old_raw = seed.file_path;

    if (is_chunked_container_file(norm_new_u8.c_str())) {
        auto handle = load_container_handle(norm_new_u8, error_out);
        if (!handle) {
            return 0;
        }
        int restored = 0;
        for (size_t i = 0; i < items.size(); ++i) {
            auto &it = items[i];
            if (!it.unresolved) continue;
            const bool same_origin =
                (static_cast<int>(i) == row_index) ||
                (!old_key.empty() && canonical_container_key(it.file_path) == old_key) ||
                (!old_raw.empty() && it.file_path == old_raw);
            if (!same_origin) continue;

            const uint32_t want_trk = (it.track_number > 0)
                                          ? static_cast<uint32_t>(it.track_number)
                                          : new_parsed.track_number.value_or(1u);
            const int vec_idx = handle->find_track_vec_index_by_number(want_trk);
            if (vec_idx >= 0) {
                const bool keep_virtual = it.is_album_track ||
                                          handle->probe.is_album != 0 ||
                                          handle->tracks.size() > 1;
                it = build_container_queue_item(handle, static_cast<uint32_t>(vec_idx), keep_virtual);
                ++restored;
            } else {
                it.file_path = handle->file_path;
                it.unresolved = true;
                it.unresolved_reason = UnresolvedReason::TrackMissing;
                it.unresolved_detail = "Track " + std::to_string(want_trk) +
                                       " does not exist in relinked 7ZLAF v6 container";
            }
        }
        return restored;
    }

    if (seed.is_album_track && seed.track_number > 1) {
        if (error_out) {
            *error_out = "Replacement file is not a multi-track 7ZLAF v6 album container";
        }
        return 0;
    }
    if (ascii_iequals(path_to_u8(new_p.extension()), ".7zlaf")) {
        zlaf_probe_info_t pi{};
        const int prc = zlaf_probe_file(norm_new_u8.c_str(), 0, &pi);
        zlaf_free_probe_info(&pi);
        if (prc != ZLAF_OK) {
            if (error_out) *error_out = zlaf_status_message(prc);
            return 0;
        }
    }

    auto &target = items[static_cast<size_t>(row_index)];
    target.file_path = norm_new_u8;
    target.is_album_track = false;
    target.album_container.reset();
    target.unresolved = false;
    target.unresolved_reason = UnresolvedReason::None;
    target.unresolved_detail.clear();
    return 1;
}

bool AudioQueue::save_playlist(
    std::string_view playlist_path,
    std::string_view playlist_name,
    std::string *error_out
) const {
    return save_playlist_file(playlist_path, items, playlist_name, error_out);
}

bool AudioQueue::load_playlist(
    std::string_view playlist_path,
    const std::vector<std::string> &search_roots,
    bool append,
    std::string *error_out
) {
    std::vector<QueueItem> loaded;
    if (!load_playlist_file(playlist_path, loaded, search_roots, error_out)) {
        return false;
    }
    if (!append) {
        items = std::move(loaded);
    } else {
        items.insert(items.end(), std::make_move_iterator(loaded.begin()), std::make_move_iterator(loaded.end()));
    }
    return true;
}

std::string fmt_size_auto(uint64_t num_bytes) {
    char buf[64]{};
    const double b = static_cast<double>(num_bytes);
    if (b >= 1024.0 * 1024.0) {
        std::snprintf(buf, sizeof(buf), "%.2f MB", b / (1024.0 * 1024.0));
        return buf;
    }
    if (b >= 1024.0) {
        std::snprintf(buf, sizeof(buf), "%.1f KB", b / 1024.0);
        return buf;
    }
    std::snprintf(buf, sizeof(buf), "%llu B", static_cast<unsigned long long>(num_bytes));
    return buf;
}

std::string format_channel_layout_label(uint16_t channels) {
    switch (channels) {
    case 0: return {};
    case 1: return "Mono";
    case 2: return "Stereo";
    default: return std::to_string(channels) + " ch";
    }
}

std::string format_sample_rate_readout(uint32_t sample_rate_hz) {
    if (sample_rate_hz == 0) return {};
    char buf[32]{};
    if (sample_rate_hz >= 1000) {
        std::snprintf(buf, sizeof(buf), "%.1f kHz", static_cast<double>(sample_rate_hz) / 1000.0);
        return buf;
    }
    std::snprintf(buf, sizeof(buf), "%u Hz", static_cast<unsigned>(sample_rate_hz));
    return buf;
}

std::string join_middle_dots(const std::vector<std::string> &parts) {
    std::string out;
    for (const auto &p : parts) {
        const std::string t = trim_ascii(p);
        if (t.empty()) continue;
        if (!out.empty()) out += " \xC2\xB7 ";
        out += t;
    }
    return out;
}

std::string format_track_codec_line(const TrackMetadataInfo &meta, bool is_7zlaf_track) {
    std::vector<std::string> parts;
    if (is_7zlaf_track) {
        const std::string cv = trim_ascii(meta.container_version);
        parts.push_back(cv.empty() ? "7ZLAF" : ("7ZLAF " + cv));
    }

    const std::string ml = trim_ascii(meta.mode_label);
    const std::string eg = trim_ascii(meta.encoder_generation);
    const std::string em = trim_ascii(meta.encoder_mode);
    const std::string eb = trim_ascii(meta.encoder_backend);
    const bool is_v8_meta = is_7zlaf_track &&
                            (meta.container_version_num == 8 ||
                             ascii_iequals(trim_ascii(meta.container_version), "v8") ||
                             ascii_iequals(eg, "V8"));
    const bool is_v7_meta = !is_v8_meta && is_7zlaf_track &&
                            (meta.container_version_num == 7 ||
                             ascii_iequals(trim_ascii(meta.container_version), "v7") ||
                             ascii_iequals(eg, "V7"));
    if ((is_v7_meta || is_v8_meta) &&
        (ml.empty() || (!ascii_icontains(ml, "ZCK v7") && !ascii_icontains(ml, "ZCK v8")))) {
        const char *cov_label = "Cov-LPC-36";
        if (ascii_icontains(eb, "insane") || ascii_icontains(em, "insane") || ascii_icontains(ml, "insane")) {
            cov_label = "Cov-LPC-64";
        } else if (ascii_icontains(eb, "aggressive") || ascii_icontains(em, "aggressive") || ascii_icontains(ml, "aggressive")) {
            cov_label = "Cov-LPC-48";
        }
        parts.push_back(std::string(is_v8_meta ? "ZCK v8 (" : "ZCK v7 (") + cov_label + ")");
        if (!ml.empty() && !ascii_icontains(ml, "Cov-LPC")) {
            parts.push_back(ml);
        }
    } else if (!ml.empty()) {
        parts.push_back(ml);
    } else if (!eg.empty() || !em.empty()) {
        std::string prov = eg;
        const std::string mode = !em.empty() ? em : eb;
        if (!mode.empty()) {
            prov = prov.empty() ? mode : (prov + " \xC2\xB7 " + mode);
        }
        if (!prov.empty()) parts.push_back(prov);
    } else if (!is_7zlaf_track) {
        const std::string ext_hint = extension_codec_hint(meta.source_path);
        if (!ext_hint.empty()) parts.push_back(ext_hint);
    }

    std::string pcm_spec;
    const std::string rate = format_sample_rate_readout(meta.sample_rate);
    if (!rate.empty()) pcm_spec += rate;
    const uint16_t bits = meta.bits_per_sample ? meta.bits_per_sample
                                               : static_cast<uint16_t>(meta.sample_width ? meta.sample_width * 8 : 0);
    if (bits > 0) {
        if (!pcm_spec.empty()) pcm_spec += " / ";
        pcm_spec += std::to_string(bits) + "-bit";
    }
    const std::string ch = format_channel_layout_label(meta.channels);
    if (!ch.empty()) {
        if (!pcm_spec.empty()) pcm_spec += " / ";
        pcm_spec += ch;
    }
    if (!pcm_spec.empty()) parts.push_back(std::move(pcm_spec));

    return join_middle_dots(parts);
}

std::string format_track_size_metrics(const TrackMetadataInfo &meta) {
    uint64_t pcm_b = meta.raw_pcm_bytes;
    if (pcm_b == 0 && meta.num_frames > 0 && meta.channels > 0 && meta.sample_width > 0) {
        pcm_b = meta.num_frames * static_cast<uint64_t>(meta.channels) * static_cast<uint64_t>(meta.sample_width);
    }

    const uint64_t aud_b = meta.compressed_audio_bytes;
    std::string aud_str;
    if (pcm_b > 0 && aud_b > 0) {
        const double sav = (1.0 - static_cast<double>(aud_b) / static_cast<double>(pcm_b)) * 100.0;
        if (std::abs(sav) < 0.05) {
            aud_str = "Audio: " + fmt_size_auto(pcm_b) + " PCM (Uncompressed)";
        } else {
            char pbuf[32]{};
            std::snprintf(pbuf, sizeof(pbuf), "%.1f%%", -sav);
            aud_str = "Audio: " + fmt_size_auto(pcm_b) + " \xE2\x86\x92 " + fmt_size_auto(aud_b) + " (" + pbuf + ")";
        }
    } else if (pcm_b > 0) {
        aud_str = "Audio: " + fmt_size_auto(pcm_b) + " PCM";
    } else {
        aud_str = "Audio: \xE2\x80\x94";
    }

    uint64_t art_stored = meta.art_stored_bytes;
    if (art_stored == 0 && !meta.art_bytes.empty()) art_stored = meta.art_bytes.size();
    uint64_t art_orig = meta.art_orig_bytes;
    if (art_orig == 0 && !meta.art_bytes.empty()) art_orig = meta.art_bytes.size();

    std::string art_codec = trim_ascii(meta.art_codec);
    if (art_codec.empty()) art_codec = trim_ascii(meta.tag_value("art_codec"));

    std::string art_str;
    if (meta.art_bytes.empty() && art_stored == 0) {
        art_str = "Art: None";
    } else {
        const std::string src_trim = trim_ascii(meta.art_source);
        const std::string lbl = !art_codec.empty() ? art_codec : (!src_trim.empty() ? src_trim : "Img");
        if (art_orig > art_stored && art_stored > 0) {
            const double art_sav = (1.0 - static_cast<double>(art_stored) / static_cast<double>(art_orig)) * 100.0;
            char pbuf[32]{};
            std::snprintf(pbuf, sizeof(pbuf), "%.1f%%", art_sav);
            art_str = "Art [" + lbl + "]: " + fmt_size_auto(art_orig) + " \xE2\x86\x92 " + fmt_size_auto(art_stored) + " (-" + pbuf + ")";
        } else if (art_stored > 0) {
            art_str = "Art [" + lbl + "]: " + fmt_size_auto(art_stored);
        } else {
            art_str = "Art [" + lbl + "]: " + fmt_size_auto(meta.art_bytes.size());
        }
    }

    std::string line = aud_str + "   |   " + art_str;
    if (meta.effective_kbps > 0.5) {
        char kbuf[32]{};
        std::snprintf(kbuf, sizeof(kbuf), "%.1f kbps", meta.effective_kbps);
        line += std::string("   |   ") + kbuf;
    }
    const std::string prov_trim = trim_ascii(meta.art_provenance);
    if (!prov_trim.empty() && meta.art_bytes.empty() && art_stored > 0) {
        line += "   |   " + prov_trim;
    }
    return line;
}

void finalize_track_derived_metrics(TrackMetadataInfo &info) {
    if (info.bits_per_sample == 0 && info.sample_width > 0) {
        info.bits_per_sample = static_cast<uint16_t>(info.sample_width * 8);
    }
    if (info.raw_pcm_bytes == 0 && info.num_frames > 0 && info.channels > 0 && info.sample_width > 0) {
        info.raw_pcm_bytes =
            info.num_frames * static_cast<uint64_t>(info.channels) * static_cast<uint64_t>(info.sample_width);
    }
    if (info.compression_ratio_pct == 0.0 && info.raw_pcm_bytes > 0 && info.compressed_audio_bytes > 0) {
        info.compression_ratio_pct =
            (1.0 - static_cast<double>(info.compressed_audio_bytes) / static_cast<double>(info.raw_pcm_bytes)) * 100.0;
    }
    if (info.effective_kbps <= 0.0 && info.compressed_audio_bytes > 0 && info.duration_sec > 0.0) {
        info.effective_kbps =
            (static_cast<double>(info.compressed_audio_bytes) * 8.0) / info.duration_sec / 1000.0;
    }
}

void enrich_track_file_metrics(TrackMetadataInfo &info, std::string_view path) {
    info.source_path = std::string(path);
    std::error_code ec;
    const auto fp = u8_to_path(path);
    if (!std::filesystem::exists(fp, ec) || ec) {
        finalize_track_derived_metrics(info);
        return;
    }

    info.file_total_bytes = static_cast<uint64_t>(std::filesystem::file_size(fp, ec));
    const bool is_7zlaf = ascii_iequals(path_to_u8(fp.extension()), ".7zlaf");
    if (is_7zlaf) {
        std::ifstream ifs(fp, std::ios::binary);
        if (ifs) {
            uint8_t prefix[64]{};
            ifs.read(reinterpret_cast<char *>(prefix), sizeof(prefix));
            const auto got = static_cast<size_t>(ifs.gcount());
            int ver = 0;
            uint32_t tlen = 0;
            uint32_t alen = 0;
            if (parse_7zlaf_header_lengths(prefix, got, &ver, &tlen, &alen)) {
                info.metadata_art_bytes = tlen;
                info.art_stored_bytes = alen;
                if (ver == 5) {
                    const uint64_t tag_art = static_cast<uint64_t>(tlen) + static_cast<uint64_t>(alen);
                    info.compressed_audio_bytes = info.file_total_bytes > tag_art ? (info.file_total_bytes - tag_art) : 0;
                }
                if (trim_ascii(info.container_version).empty()) {
                    info.container_version = "v" + std::to_string(ver);
                }
                info.container_version_num = static_cast<uint32_t>(ver);
            }
        }
        if (ascii_iequals(info.encoder_generation, "V8")) {
            info.container_version = "v8";
            info.container_version_num = 8;
        } else if (ascii_iequals(info.encoder_generation, "V7")) {
            info.container_version = "v7";
            info.container_version_num = 7;
        } else if (ascii_iequals(info.encoder_generation, "V6")) {
            info.container_version = "v6";
        }

        const auto sidecar_path = locate_sidecar_7zart(fp, tag_ci(info, "art_file"));
        if (!sidecar_path.empty() && std::filesystem::is_regular_file(sidecar_path, ec)) {
            const uint64_t sc_size = static_cast<uint64_t>(std::filesystem::file_size(sidecar_path, ec));
            const std::string sc_name = path_to_u8(sidecar_path.filename());
            if (info.art_bytes.empty() && sc_size > 0) {
                info.art_stored_bytes = sc_size;
                info.art_provenance = "Sidecar 7ZART: " + sc_name + " (" + fmt_size_auto(sc_size) + ")";
                if (info.art_codec.empty()) info.art_codec = "7ZART";
            } else if (sc_size > 0 && info.art_stored_bytes == 0) {
                info.art_provenance = "Sidecar 7ZART: " + sc_name + " (" + fmt_size_auto(sc_size) + ")";
            }
        }
    } else if (info.compressed_audio_bytes == 0) {
        info.compressed_audio_bytes = info.file_total_bytes;
    }

    if (info.art_orig_bytes == 0) {
        const std::string tag_orig = trim_ascii(info.tag_value("art_orig_bytes"));
        if (!tag_orig.empty()) {
            char *ep = nullptr;
            const unsigned long long v = std::strtoull(tag_orig.c_str(), &ep, 10);
            if (ep && *ep == '\0') info.art_orig_bytes = static_cast<uint64_t>(v);
        }
    }
    if (info.art_codec.empty()) {
        info.art_codec = trim_ascii(info.tag_value("art_codec"));
    }

    finalize_track_derived_metrics(info);
}

std::vector<AudioEndpointChoice> enumerate_audio_endpoints() {
    std::vector<AudioEndpointChoice> out;
    zlaf_audio_device_info_t *devs = nullptr;
    size_t count = 0;
    if (zlaf_list_audio_output_devices(&devs, &count) != ZLAF_OK || !devs) {
        return out;
    }
    out.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        AudioEndpointChoice c;
        c.key = devs[i].hw_id;
        c.name = devs[i].name;
        c.host_api = devs[i].host_api;
        c.supports_exclusive = devs[i].supports_exclusive_bitperfect != 0;
        c.is_default = devs[i].is_default_output != 0;
        c.default_sample_rate = devs[i].default_sample_rate;
        c.max_channels = devs[i].max_output_channels;
        out.push_back(std::move(c));
    }
    zlaf_free_audio_devices(devs);
    return out;
}

std::string normalize_optical_device_id(std::string_view device) {
    std::string t = trim_ascii(device);
    while (t.size() > 1 && (t.back() == '\\' || t.back() == '/')) {
        t.pop_back();
    }
#ifdef _WIN32
    return ascii_to_upper(t);
#else
    return t;
#endif
}

std::string optical_drive_owner(std::string_view device) {
    const std::string key = normalize_optical_device_id(device);
    if (key.empty()) return {};
    std::lock_guard<std::mutex> lk(g_optical_mutex);
    auto it = g_optical_owners.find(key);
    return (it != g_optical_owners.end()) ? it->second : std::string{};
}

bool try_claim_optical_drive(std::string_view device, std::string_view owner, std::string *busy_owner_out) {
    const std::string key = normalize_optical_device_id(device);
    if (key.empty()) return false;
    std::lock_guard<std::mutex> lk(g_optical_mutex);
    auto it = g_optical_owners.find(key);
    if (it != g_optical_owners.end() && !it->second.empty() && it->second != owner) {
        if (busy_owner_out) *busy_owner_out = it->second;
        return false;
    }
    g_optical_owners[key] = std::string(owner);
    return true;
}

void release_optical_drive(std::string_view device, std::string_view owner) {
    const std::string key = normalize_optical_device_id(device);
    if (key.empty()) return;
    std::lock_guard<std::mutex> lk(g_optical_mutex);
    auto it = g_optical_owners.find(key);
    if (it != g_optical_owners.end() && (owner.empty() || it->second == owner)) {
        g_optical_owners.erase(it);
    }
}

std::vector<uint8_t> download_first_available_artwork(
    const std::vector<std::string> &urls,
    CancellationToken &cancel
) {
    for (const auto &u : urls) {
        if (cancel.is_cancelled()) return {};
        if (!ascii_istarts_with(u, "https://")) continue;
        const std::string host = extract_url_host_lower(u);
        const bool is_mb_caa =
            host == "musicbrainz.org" ||
            ascii_iends_with(host, ".musicbrainz.org") ||
            host == "coverartarchive.org" ||
            ascii_iends_with(host, ".coverartarchive.org");
        std::vector<uint8_t> bytes;
        if (is_mb_caa) {
            std::string err;
            bytes = mb_caa_https_get(u, 10000, &err);
        } else {
            bytes = https_get_bytes(u, 10000);
        }
        if (bytes.size() > 64) {
            return bytes;
        }
    }
    return {};
}

OnlineMetadataCandidate lookup_cd_disc_online(
    const CdDiscToc &toc,
    CancellationToken &cancel,
    const std::function<void(const std::string &)> &progress
) {
    if (cancel.is_cancelled()) return {};
    if (progress) progress("Querying MusicBrainz DiscID (" + toc.musicbrainz_disc_id + ")...");
    zlaf_musicbrainz_release_t rel{};
    char err[512]{};
    const int rc = zlaf_lookup_musicbrainz_discid(
        toc.musicbrainz_disc_id.c_str(),
        static_cast<int32_t>(toc.tracks.size()),
        &rel,
        err,
        sizeof(err)
    );
    if (rc == ZLAF_OK && rel.found) {
        OnlineMetadataCandidate cand;
        cand.source = "MusicBrainz DiscID";
        cand.artist = trim_ascii(rel.artist);
        cand.album = trim_ascii(rel.album);
        cand.year = trim_ascii(rel.year);
        if (rel.cover_art_url[0]) {
            cand.art_urls.emplace_back(rel.cover_art_url);
        }
        if (rel.track_count == static_cast<int32_t>(toc.tracks.size())) {
            for (int i = 0; i < rel.track_count; ++i) {
                CdTrackEntry te = toc.tracks[static_cast<size_t>(i)];
                te.title = trim_ascii(rel.track_titles[i]);
                cand.tracks.push_back(std::move(te));
            }
        }
        if (!cand.art_urls.empty() && !cancel.is_cancelled()) {
            if (progress) progress("Downloading cover artwork from Cover Art Archive...");
            cand.art_bytes = download_first_available_artwork(cand.art_urls, cancel);
        }
        if (cand.art_bytes.empty() && !cand.artist.empty() && !cand.album.empty() && !cancel.is_cancelled()) {
            auto hits = search_online_metadata(cand.artist + " " + cand.album, "album", "itunes", nullptr, cancel, progress);
            if (!hits.empty() && !hits.front().art_urls.empty()) {
                cand.art_bytes = download_first_available_artwork(hits.front().art_urls, cancel);
            }
        }
        return cand;
    }
    return {};
}

namespace {

std::mutex g_discogs_mutex;
std::string g_discogs_token;
std::chrono::steady_clock::time_point g_discogs_next_allowed{};

std::string discogs_token_copy() {
    std::lock_guard<std::mutex> lock(g_discogs_mutex);
    return g_discogs_token;
}

/* Discogs allows 60 authenticated requests per minute; space them 1.1 s apart, cancellably. */
bool discogs_rate_limit_wait(CancellationToken &cancel) {
    std::chrono::steady_clock::time_point wake;
    {
        std::lock_guard<std::mutex> lock(g_discogs_mutex);
        const auto now = std::chrono::steady_clock::now();
        wake = std::max(now, g_discogs_next_allowed);
        g_discogs_next_allowed = wake + std::chrono::milliseconds(1100);
    }
    while (std::chrono::steady_clock::now() < wake) {
        if (cancel.is_cancelled()) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    return !cancel.is_cancelled();
}

/* Push the shared next-request slot out after HTTP 429 so every Discogs caller backs off. */
void discogs_defer(std::chrono::milliseconds delay) {
    std::lock_guard<std::mutex> lock(g_discogs_mutex);
    g_discogs_next_allowed = std::max(g_discogs_next_allowed, std::chrono::steady_clock::now() + delay);
}

/* GET https://api.discogs.com<path>. The token travels only in the
   "Authorization: Discogs token=..." header to the pinned api.discogs.com host (never in the URL,
   never across a redirect). HTTP 429 is retried twice after a cancellable backoff; 401/403 fail
   fast with a token hint. */
std::vector<uint8_t> discogs_get(
    const std::string &path_and_query,
    const std::string &token,
    CancellationToken &cancel,
    std::string *err_out,
    uint32_t *http_status_out = nullptr
) {
    constexpr int kMaxAttempts = 3;
    const std::string url = "https://api.discogs.com" + path_and_query;
    const std::string authorization = "Discogs token=" + token;
    uint32_t status = 0;
    std::string err;
    for (int attempt = 1; attempt <= kMaxAttempts; ++attempt) {
        if (!discogs_rate_limit_wait(cancel)) return {};
        uint8_t *body = nullptr;
        size_t len = 0;
        char cerr[512]{};
        status = 0;
        const int rc = zlaf_https_get_authorized(
            url.c_str(), "api.discogs.com", authorization.c_str(), 15000u, &body, &len, &status, cerr, sizeof(cerr)
        );
        std::vector<uint8_t> out;
        if (body && len > 0) out.assign(body, body + len);
        if (body) zlaf_free_buffer(body);
        if (rc == ZLAF_OK && status >= 200u && status < 300u) {
            if (http_status_out) *http_status_out = status;
            return out;
        }
        if (rc == ZLAF_OK && status == 429u && attempt < kMaxAttempts) {
            // Discogs throttles over a 60 s moving window.
            discogs_defer(std::chrono::seconds(10 * attempt));
            continue;
        }
        if (rc != ZLAF_OK) {
            err = cerr[0] ? std::string(cerr) : std::string("request failed");
        } else if (status == 401u || status == 403u) {
            err = "the personal access token was rejected (HTTP " + std::to_string(status) +
                  "); check Settings > Metadata > Discogs token.";
        } else if (status == 429u) {
            err = "rate limit reached (HTTP 429); try again in a minute.";
        } else {
            err = "request failed (HTTP " + std::to_string(status) + ").";
        }
        break;
    }
    if (http_status_out) *http_status_out = status;
    if (err_out) {
        if (!token.empty()) {
            for (size_t pos = err.find(token); pos != std::string::npos; pos = err.find(token, pos)) {
                err.replace(pos, token.size(), "***");
            }
        }
        *err_out = "Discogs: " + err;
    }
    return {};
}

bool discogs_status_is_terminal(uint32_t status) {
    return status == 401u || status == 403u || status == 429u;
}

std::string json_scalar_text(const JsonValue &v) {
    if (v.is_string()) return trim_ascii(v.as_string());
    if (v.is_number()) return std::to_string(v.as_int64());
    return {};
}

/* Discogs disambiguates duplicate artist names as "Name (2)". */
std::string strip_discogs_artist_suffix(std::string name) {
    name = trim_ascii(name);
    if (name.size() > 4 && name.back() == ')') {
        const size_t open = name.rfind(" (");
        if (open != std::string::npos &&
            std::all_of(name.begin() + static_cast<std::ptrdiff_t>(open) + 2, name.end() - 1,
                        [](unsigned char ch) { return std::isdigit(ch) != 0; })) {
            name.erase(open);
        }
    }
    return name;
}

std::string join_discogs_genres(const JsonValue &genres, const JsonValue &styles) {
    std::string out;
    auto add = [&](const JsonValue &list) {
        for (const auto &g : list.as_array()) {
            const std::string s = trim_ascii(g.as_string());
            if (s.empty() || out.find(s) != std::string::npos) continue;
            if (!out.empty()) out += ", ";
            out += s;
        }
    };
    add(genres);
    add(styles);
    return out;
}

int32_t parse_discogs_duration_ms(std::string_view text) {
    const std::string t = trim_ascii(text);
    const size_t colon = t.find(':');
    if (colon == std::string::npos) return -1;
    const int minutes = std::atoi(t.substr(0, colon).c_str());
    const int seconds = std::atoi(t.substr(colon + 1).c_str());
    if (minutes < 0 || seconds < 0 || seconds >= 60) return -1;
    return (minutes * 60 + seconds) * 1000;
}

/* /releases/{id}: artists, genre/style, full-size images and the audio tracklist. */
void enrich_from_discogs_release(
    OnlineMetadataCandidate &c,
    const std::string &token,
    CancellationToken &cancel,
    const CdDiscToc *toc
) {
    if (c.release_id.empty() || cancel.is_cancelled()) return;
    std::string err;
    const auto raw = discogs_get("/releases/" + c.release_id, token, cancel, &err);
    JsonValue rel;
    if (raw.empty() || !parse_json(std::string_view(reinterpret_cast<const char *>(raw.data()), raw.size()), rel) ||
        !rel.is_object()) {
        return;
    }
    std::string artists;
    for (const auto &a : rel.field("artists").as_array()) {
        const std::string name = strip_discogs_artist_suffix(a.field("name").as_string());
        if (name.empty()) continue;
        artists += name;
        const std::string join = a.field("join").as_string();
        artists += join.empty() ? std::string() : (join == "," ? ", " : " " + trim_ascii(join) + " ");
    }
    if (!trim_ascii(artists).empty()) c.artist = trim_ascii(artists);
    const std::string title = trim_ascii(rel.field("title").as_string());
    if (!title.empty()) c.album = title;
    const std::string year = json_scalar_text(rel.field("year"));
    if (!year.empty() && year != "0") c.year = year;
    const std::string genre = join_discogs_genres(rel.field("genres"), rel.field("styles"));
    if (!genre.empty()) c.genre = genre;
    std::vector<std::string> images;
    for (const auto &img : rel.field("images").as_array()) {
        const std::string uri = trim_ascii(img.field("uri").as_string());
        if (!ascii_istarts_with(uri, "https://")) continue;
        if (img.field("type").as_string() == "primary") {
            images.insert(images.begin(), uri);
        } else {
            images.push_back(uri);
        }
    }
    for (auto it = images.rbegin(); it != images.rend(); ++it) {
        c.art_urls.insert(c.art_urls.begin(), *it);
    }
    std::vector<CdTrackEntry> tracks;
    for (const auto &t : rel.field("tracklist").as_array()) {
        if (t.field("type_").as_string("track") != "track") continue;
        CdTrackEntry entry;
        entry.track_number = static_cast<int32_t>(tracks.size() + 1);
        entry.title = trim_ascii(t.field("title").as_string());
        const int32_t ms = parse_discogs_duration_ms(t.field("duration").as_string());
        if (ms > 0) entry.duration_sec = ms / 1000.0;
        tracks.push_back(std::move(entry));
    }
    if (toc && !toc->tracks.empty()) {
        if (tracks.size() == toc->tracks.size()) {
            for (size_t i = 0; i < tracks.size(); ++i) {
                CdTrackEntry te = toc->tracks[i];
                te.title = tracks[i].title;
                tracks[i] = std::move(te);
            }
        } else {
            tracks.clear();
        }
    }
    c.tracks = std::move(tracks);
}

} // namespace

void set_discogs_user_token(std::string_view token) {
    std::lock_guard<std::mutex> lock(g_discogs_mutex);
    g_discogs_token = trim_ascii(token);
}

bool discogs_token_configured() {
    return !discogs_token_copy().empty();
}

std::vector<OnlineMetadataCandidate> search_online_metadata(
    std::string_view query,
    std::string_view mode,
    std::string_view provider,
    const CdDiscToc *toc,
    CancellationToken &cancel,
    const std::function<void(const std::string &)> &progress,
    const OnlineMetadataSearchHints *hints_in
) {
    std::vector<OnlineMetadataCandidate> results;
    const std::string prov = ascii_to_lower(trim_ascii(provider));
    const std::string q = trim_ascii(query);
    const bool is_album_entity = (mode == "batch" || mode == "album" || mode == "cd");
    OnlineMetadataSearchHints hints = hints_in ? *hints_in : OnlineMetadataSearchHints{};

    zlaf_metadata_query_t qmeta{};
    zlaf_metadata_parse_search_query(q.c_str(), is_album_entity ? 1 : 0, &qmeta);
    if (!hints.title.empty()) {
        char clean[512]{};
        if (zlaf_metadata_sanitize_label(hints.title.c_str(), 0, clean, sizeof(clean)) == ZLAF_OK) {
            std::snprintf(qmeta.title, sizeof(qmeta.title), "%s", clean);
        }
    }
    if (!hints.artist.empty()) {
        char clean[512]{};
        if (zlaf_metadata_sanitize_label(hints.artist.c_str(), 0, clean, sizeof(clean)) == ZLAF_OK) {
            std::snprintf(qmeta.artist, sizeof(qmeta.artist), "%s", clean);
        }
    }
    if (!hints.album.empty()) {
        char clean[512]{};
        if (zlaf_metadata_sanitize_label(hints.album.c_str(), 0, clean, sizeof(clean)) == ZLAF_OK) {
            std::snprintf(qmeta.album, sizeof(qmeta.album), "%s", clean);
        }
    }

    if ((prov == "cd_toc" || prov == "cd_all") && toc && !toc->tracks.empty()) {
        auto mb = lookup_cd_disc_online(*toc, cancel, progress);
        if (!mb.album.empty() || !mb.artist.empty()) {
            results.push_back(std::move(mb));
        }
    }

    auto push_unique = [&](OnlineMetadataCandidate c) {
        if (!candidate_dedup_key_exists(results, c)) {
            results.push_back(std::move(c));
        }
    };

    auto fetch_itunes = [&](const std::string &term) {
        if (term.empty() || cancel.is_cancelled()) return;
        if (progress) {
            progress(std::string("Searching iTunes (") + (is_album_entity ? "album" : "song") + ") for '" + term + "'...");
        }
        const std::string url =
            "https://itunes.apple.com/search?term=" + url_encode_component(term) +
            "&media=music&entity=" + (is_album_entity ? "album" : "song") + "&limit=15";
        std::string err;
        const auto raw = https_get_bytes(url, 10000, &err);
        if (raw.empty() && prov == "itunes" && !err.empty()) {
            throw std::runtime_error(err);
        }
        JsonValue doc;
        if (!parse_json(std::string_view(reinterpret_cast<const char *>(raw.data()), raw.size()), doc) || !doc.is_object()) {
            return;
        }
        for (const auto &val : doc.field("results").as_array()) {
            if (!val.is_object()) continue;
            OnlineMetadataCandidate c;
            c.source = "iTunes";
            c.artist = trim_ascii(val.field("artistName").as_string());
            c.album = trim_ascii(val.field("collectionName").as_string());
            c.title = trim_ascii(val.field("trackName").as_string());
            if (is_album_entity && c.title.empty()) c.title = c.album;
            const std::string rel_date = trim_ascii(val.field("releaseDate").as_string());
            if (rel_date.size() >= 4) c.year = rel_date.substr(0, 4);
            c.duration_ms = val.field("trackTimeMillis").as_int(-1);
            c.track_number = val.field("trackNumber").as_int(0);
            c.release_primary_type = "Album";
            c.release_status = "Official";
            const std::string art100 = trim_ascii(val.field("artworkUrl100").as_string());
            if (!art100.empty()) {
                std::string hi = art100;
                replace_all_substr(hi, "100x100bb", "1200x1200bb");
                std::string mid = art100;
                replace_all_substr(mid, "100x100bb", "600x600bb");
                c.art_urls.push_back(std::move(hi));
                c.art_urls.push_back(std::move(mid));
                c.art_urls.push_back(art100);
            }
            if (!c.artist.empty() || !c.album.empty() || !c.title.empty()) {
                push_unique(std::move(c));
            }
        }
    };

    auto fetch_mb = [&](const std::string &lucene_query, bool structured) {
        if (lucene_query.empty() || cancel.is_cancelled()) return;
        if (progress) {
            progress(std::string("Searching MusicBrainz (") + (structured ? "Pass A" : "Pass B") + ") for '" + lucene_query + "'...");
        }
        const std::string base = is_album_entity
                                     ? "https://musicbrainz.org/ws/2/release/"
                                     : "https://musicbrainz.org/ws/2/recording/";
        const std::string inc = is_album_entity
                                    ? "artist-credits%2Brelease-groups"
                                    : "releases%2Bartist-credits%2Brelease-groups";
        const std::string url = base + "?query=" + url_encode_component(lucene_query) +
                                "&limit=15&fmt=json&inc=" + inc;
        std::string err;
        const auto raw = mb_caa_https_get(url, 12000, &err);
        if (raw.empty() && !err.empty() && (prov == "musicbrainz" || prov == "cd_all")) {
            if (prov == "musicbrainz") throw std::runtime_error(err);
            return;
        }
        JsonValue doc;
        if (!parse_json(std::string_view(reinterpret_cast<const char *>(raw.data()), raw.size()), doc) || !doc.is_object()) {
            return;
        }
        const auto &arr = doc.field(is_album_entity ? "releases" : "recordings").as_array();
        for (const auto &val : arr) {
            if (!val.is_object()) continue;
            OnlineMetadataCandidate c;
            c.source = "MusicBrainz";
            const auto &credits = val.field("artist-credit").as_array();
            if (!credits.empty()) {
                std::string ac;
                for (const auto &cv : credits) {
                    ac += cv.field("name").as_string();
                    ac += cv.field("joinphrase").as_string();
                }
                c.artist = trim_ascii(ac);
            }
            if (is_album_entity) {
                c.album = trim_ascii(val.field("title").as_string());
                c.title = c.album;
                const std::string d = trim_ascii(val.field("date").as_string());
                if (d.size() >= 4) c.year = d.substr(0, 4);
                c.release_status = trim_ascii(val.field("status").as_string());
                c.release_primary_type = trim_ascii(val.field("release-group").field("primary-type").as_string());
                const bool has_caa = val.field("cover-art-archive").field("artwork").as_bool(false);
                const std::string rid = trim_ascii(val.field("id").as_string());
                if (has_caa && !rid.empty()) {
                    c.art_urls.push_back("https://coverartarchive.org/release/" + rid + "/front-500");
                }
            } else {
                c.title = trim_ascii(val.field("title").as_string());
                c.duration_ms = val.field("length").as_int(-1);
                const auto &rels = val.field("releases").as_array();
                if (!rels.empty() && rels.front().is_object()) {
                    const auto &r0 = rels.front();
                    c.album = trim_ascii(r0.field("title").as_string());
                    const std::string d = trim_ascii(r0.field("date").as_string());
                    if (d.size() >= 4) c.year = d.substr(0, 4);
                    c.release_status = trim_ascii(r0.field("status").as_string());
                    const std::string rid = trim_ascii(r0.field("id").as_string());
                    const bool has_caa = r0.field("cover-art-archive").field("artwork").as_bool(false);
                    if (has_caa && !rid.empty()) {
                        c.art_urls.push_back("https://coverartarchive.org/release/" + rid + "/front-500");
                    }
                }
            }
            if (!c.artist.empty() || !c.album.empty() || !c.title.empty()) {
                push_unique(std::move(c));
            }
        }
    };

    const std::string discogs_token = discogs_token_copy();
    if (prov == "discogs" && discogs_token.empty()) {
        throw std::runtime_error(
            "Discogs needs a personal access token: add one in Settings > Metadata > Discogs token."
        );
    }

    /* https://api.discogs.com/database/search (type=release), then /releases/{id} for the best
       album hit so CD / batch flows get the tracklist and full-size images. */
    auto fetch_discogs = [&](const std::string &term) {
        if (term.empty() || cancel.is_cancelled() || discogs_token.empty()) return;
        if (progress) progress("Searching Discogs for '" + term + "'...");
        std::string path = "/database/search?type=release&per_page=10&q=" + url_encode_component(term);
        if (qmeta.artist[0]) path += "&artist=" + url_encode_component(qmeta.artist);
        if (is_album_entity && qmeta.album[0]) {
            path += "&release_title=" + url_encode_component(qmeta.album);
        } else if (!is_album_entity && qmeta.title[0]) {
            path += "&track=" + url_encode_component(qmeta.title);
        }
        std::string err;
        uint32_t status = 0;
        auto search = [&](const std::string &p, JsonValue &out) {
            const auto raw = discogs_get(p, discogs_token, cancel, &err, &status);
            return !raw.empty() &&
                   parse_json(std::string_view(reinterpret_cast<const char *>(raw.data()), raw.size()), out) &&
                   out.is_object();
        };
        JsonValue doc;
        bool ok = search(path, doc);
        const bool narrowed = qmeta.artist[0] || qmeta.album[0] || qmeta.title[0];
        if (narrowed && !cancel.is_cancelled() && !discogs_status_is_terminal(status) &&
            (!ok || doc.field("results").as_array().empty())) {
            JsonValue loose;
            if (search("/database/search?type=release&per_page=10&q=" + url_encode_component(term), loose)) {
                doc = std::move(loose);
                ok = true;
            }
        }
        if (!ok) {
            if (prov == "discogs" && !err.empty() && !cancel.is_cancelled()) throw std::runtime_error(err);
            return;
        }
        std::vector<OnlineMetadataCandidate> found;
        for (const auto &val : doc.field("results").as_array()) {
            if (!val.is_object()) continue;
            OnlineMetadataCandidate c;
            c.source = "Discogs";
            const std::string combined = trim_ascii(val.field("title").as_string());
            const size_t dash = combined.find(" - ");
            if (dash != std::string::npos) {
                c.artist = strip_discogs_artist_suffix(combined.substr(0, dash));
                c.album = trim_ascii(combined.substr(dash + 3));
            } else {
                c.album = combined;
            }
            c.title = (!is_album_entity && !hints.title.empty()) ? hints.title : c.album;
            const std::string year = json_scalar_text(val.field("year"));
            if (!year.empty() && year != "0") c.year = year;
            c.genre = join_discogs_genres(val.field("genre"), val.field("style"));
            c.release_id = json_scalar_text(val.field("id"));
            c.release_primary_type = "Album";
            c.release_status = "Official";
            const std::string cover = trim_ascii(val.field("cover_image").as_string());
            if (ascii_istarts_with(cover, "https://") && !ascii_icontains(cover, "spacer.gif")) {
                c.art_urls.push_back(cover);
            }
            if (!c.artist.empty() || !c.album.empty()) {
                found.push_back(std::move(c));
            }
        }
        if (!found.empty() && is_album_entity) {
            enrich_from_discogs_release(found.front(), discogs_token, cancel, toc);
        }
        for (auto &c : found) {
            push_unique(std::move(c));
        }
    };

    const bool want_itunes = (prov == "itunes" || prov == "cd_all" || prov == "auto");
    const bool want_mb = (prov == "musicbrainz" || prov == "auto");
    const bool want_discogs = !discogs_token.empty() && (prov == "discogs" || prov == "cd_all" || prov == "auto");

    if (!q.empty() && !cancel.is_cancelled()) {
        char esc_title[768]{};
        char esc_artist[768]{};
        char esc_album[768]{};
        zlaf_metadata_lucene_escape(qmeta.title, esc_title, sizeof(esc_title));
        zlaf_metadata_lucene_escape(qmeta.artist, esc_artist, sizeof(esc_artist));
        zlaf_metadata_lucene_escape(qmeta.album, esc_album, sizeof(esc_album));
        std::string pass_a_mb;
        if (is_album_entity) {
            const char *release_field = esc_album[0] ? esc_album : esc_title;
            if (release_field[0] && esc_artist[0]) {
                pass_a_mb = std::string("release:\"") + release_field + "\" AND artist:\"" + esc_artist + "\"";
            } else if (release_field[0]) {
                pass_a_mb = std::string("release:\"") + release_field + "\"";
            }
        } else if (esc_title[0] && esc_artist[0]) {
            pass_a_mb = std::string("recording:\"") + esc_title + "\" AND artist:\"" + esc_artist + "\"";
            if (esc_album[0]) {
                pass_a_mb += std::string(" AND release:\"") + esc_album + "\"";
            }
        } else if (esc_title[0]) {
            pass_a_mb = std::string("recording:\"") + esc_title + "\"";
        }
        std::string itunes_term = qmeta.artist;
        if (!itunes_term.empty()) itunes_term.push_back(' ');
        itunes_term += (is_album_entity && qmeta.album[0]) ? qmeta.album : qmeta.title;
        itunes_term = trim_ascii(itunes_term);
        if (itunes_term.empty()) itunes_term = q;

        if (want_itunes) fetch_itunes(itunes_term);
        if (want_mb) fetch_mb(pass_a_mb, true);
        if (want_discogs) fetch_discogs(itunes_term);
        score_and_sort_candidates(results, qmeta, hints);

        const double best = results.empty() ? 0.0 : results.front().score;
        if (best < 0.62 && !cancel.is_cancelled()) {
            const std::string fuzzy_title = (is_album_entity && qmeta.album[0]) ? qmeta.album : qmeta.title;
            const std::string fuzzy_artist = qmeta.artist;
            if (want_itunes) {
                std::string it = fuzzy_artist;
                if (!fuzzy_title.empty()) {
                    if (!it.empty()) it.push_back(' ');
                    it += fuzzy_title;
                }
                it = trim_ascii(it);
                if (it.empty()) it = q;
                fetch_itunes(it);
            }
            if (want_mb) {
                const std::string pass_b = mb_pass_b_query(fuzzy_title, fuzzy_artist, is_album_entity);
                if (!pass_b.empty()) fetch_mb(pass_b, false);
            }
            score_and_sort_candidates(results, qmeta, hints);
        }
    }

    return results;
}

bool resolve_sibling_album_artwork(std::string_view track_path, TrackMetadataInfo &info) {
    return resolve_sibling_album_artwork_impl(track_path, info);
}

std::vector<uint8_t> fetch_album_cover_for_display(
    std::string_view artist,
    std::string_view album,
    std::string_view title,
    int32_t duration_ms,
    CancellationToken &cancel
) {
    const std::string artist_s = trim_ascii(artist);
    const std::string album_s = trim_ascii(album);
    const std::string title_s = trim_ascii(title);
    if (cancel.is_cancelled()) return {};
    if (artist_s.empty() && album_s.empty()) return {};
    if (album_s.empty() && title_s.empty()) return {};

    const bool album_search = !album_s.empty();
    std::string query = artist_s;
    if (!query.empty()) query.push_back(' ');
    query += album_search ? album_s : title_s;
    query = trim_ascii(query);
    if (query.empty()) return {};

    OnlineMetadataSearchHints hints;
    hints.artist = artist_s;
    hints.album = album_s;
    hints.title = album_search ? album_s : title_s;
    hints.duration_ms = duration_ms;
    const auto hits = search_online_metadata(
        query,
        album_search ? "album" : "single",
        "auto",
        nullptr,
        cancel,
        {},
        &hints
    );
    if (cancel.is_cancelled() || hits.empty()) return {};

    const OnlineMetadataCandidate *exact = nullptr;
    const OnlineMetadataCandidate *fallback = nullptr;
    for (const auto &hit : hits) {
        if (hit.art_urls.empty()) continue;
        if (!fallback) fallback = &hit;
        if (!album_s.empty() && ascii_iequals(hit.album, album_s)) {
            exact = &hit;
            break;
        }
    }
    const OnlineMetadataCandidate *chosen = exact ? exact : fallback;
    if (!chosen || chosen->art_urls.empty()) return {};
    return download_first_available_artwork(chosen->art_urls, cancel);
}

bool resolve_sidecar_7zart_artwork(std::string_view track_path, TrackMetadataInfo &info, bool decode_pixels) {
    std::error_code ec;
    const auto fp = u8_to_path(track_path);
    if (!std::filesystem::exists(fp, ec) || ec) return false;

    const auto sibling = locate_sidecar_7zart(fp, tag_ci(info, "art_file"));
    if (sibling.empty()) return false;
    const std::string art_file = path_to_u8(sibling.filename());
    if (!decode_pixels) return true;

    uint8_t *pix = nullptr;
    size_t pix_len = 0;
    char mime[32]{};
    int32_t w = 0, h = 0;
    const std::string sib_u8 = path_to_u8(sibling);
    if (zlaf_decode_7zart_file(sib_u8.c_str(), &pix, &pix_len, mime, sizeof(mime), &w, &h) == ZLAF_OK &&
        pix && pix_len > 0) {
        info.art_bytes.assign(pix, pix + pix_len);
        info.art_source = "Sidecar 7ZART: " + art_file;
        info.art_provenance = info.art_source;
        if (info.art_codec.empty()) info.art_codec = "7ZART";
        zlaf_free_buffer(pix);
        return true;
    }
    if (pix) zlaf_free_buffer(pix);
    return false;
}

TrackMetadataInfo inspect_audio_tags_and_art(std::string_view path) {
    const ParsedTrackUri parsed_uri = parse_track_uri(trim_ascii(path));
    TrackMetadataInfo info;
    std::error_code ec;
    const auto fp = u8_to_path(parsed_uri.file_path);
    info.tags["title"] = path_to_u8(fp.stem());
    if (!std::filesystem::exists(fp, ec) || ec) return info;

    const auto abs = std::filesystem::absolute(fp, ec);
    const std::string u8 = path_to_u8(ec ? fp : abs.lexically_normal());
    const bool is_7zlaf = ascii_iequals(path_to_u8(fp.extension()), ".7zlaf");

    if (is_7zlaf && is_chunked_container_file(u8.c_str())) {
        if (auto handle = load_container_handle(u8)) {
            uint32_t vec_idx = 0;
            if (parsed_uri.track_number.has_value()) {
                const int found = handle->find_track_vec_index_by_number(*parsed_uri.track_number);
                if (found >= 0) vec_idx = static_cast<uint32_t>(found);
            }
            return build_container_track_metadata(*handle, vec_idx, true);
        }
    }

    if (is_7zlaf) {
        zlaf_probe_info_t probe{};
        if (zlaf_probe_file(u8.c_str(), 1, &probe) == ZLAF_OK) {
            info.sample_rate = probe.sample_rate;
            info.channels = probe.channels;
            info.sample_width = probe.sample_width;
            info.duration_sec = probe.duration_sec;
            info.mode_label = probe.mode_label;
            info.encoder_generation = trim_ascii(probe.encoder_generation);
            info.encoder_backend = trim_ascii(probe.encoder_backend);
            info.encoder_mode = trim_ascii(probe.encoder_mode);
            info.num_frames = probe.num_frames;
            info.container_version_num = probe.version > 0 ? static_cast<uint32_t>(probe.version) : 0;
            if (probe.version > 0) info.container_version = "v" + std::to_string(probe.version);
            if (probe.version == 8) {
                info.container_version = "v8";
                info.container_version_num = 8;
                if (info.encoder_generation.empty()) info.encoder_generation = "V8";
            } else if (probe.version == 7) {
                info.container_version = "v7";
                info.container_version_num = 7;
                if (info.encoder_generation.empty()) info.encoder_generation = "V7";
            } else if (ascii_iequals(info.encoder_generation, "V6")) {
                info.container_version = "v6";
            }
            if (probe.sample_width > 0) info.bits_per_sample = static_cast<uint16_t>(probe.sample_width * 8);
            if (probe.tags_json && probe.tags_json_len > 0) {
                JsonValue doc;
                if (parse_json(std::string_view(probe.tags_json, probe.tags_json_len), doc) && doc.is_object()) {
                    for (const auto &[k, v] : doc.as_object()) {
                        const std::string val = trim_ascii(v.as_string());
                        if (!val.empty()) info.tags[k] = val;
                    }
                }
            }
            if (info.encoder_generation.empty()) info.encoder_generation = trim_ascii(info.tag_value("encoder_generation"));
            if (info.encoder_backend.empty()) info.encoder_backend = trim_ascii(info.tag_value("encoder_backend"));
            if (info.encoder_mode.empty()) info.encoder_mode = trim_ascii(info.tag_value("encoder_mode"));
            if (probe.artwork_data && probe.artwork_len > 0) {
                info.art_bytes.assign(probe.artwork_data, probe.artwork_data + probe.artwork_len);
                info.art_source = probe.artwork_source[0] ? probe.artwork_source : "Embedded .7ZLAF";
            }
            zlaf_free_probe_info(&probe);
        }
    } else {
        zlaf_media_tags_t mt{};
        if (zlaf_read_media_tags(u8.c_str(), &mt) == ZLAF_OK) {
            if (mt.title[0]) info.tags["title"] = mt.title;
            if (mt.artist[0]) info.tags["artist"] = mt.artist;
            if (mt.album[0]) info.tags["album"] = mt.album;
            if (mt.year[0]) info.tags["year"] = mt.year;
            if (mt.genre[0]) info.tags["genre"] = mt.genre;
            if (mt.track_number[0]) info.tags["tracknumber"] = mt.track_number;
            info.sample_rate = mt.sample_rate;
            info.channels = mt.channels;
            info.sample_width = mt.bits_per_sample ? static_cast<uint16_t>((mt.bits_per_sample + 7) / 8) : 2;
            info.bits_per_sample = mt.bits_per_sample ? mt.bits_per_sample : static_cast<uint16_t>(info.sample_width * 8);
            info.duration_sec = mt.duration_sec;
            if (mt.artwork_data && mt.artwork_len > 0) {
                info.art_bytes.assign(mt.artwork_data, mt.artwork_data + mt.artwork_len);
                info.art_source = mt.artwork_source[0] ? mt.artwork_source : "Embedded";
            }
            zlaf_free_media_tags(&mt);
        }
    }

    if (info.art_bytes.empty()) {
        resolve_sidecar_7zart_artwork(path, info, true);
    }

    if (info.art_bytes.empty()) {
        uint8_t *fart = nullptr;
        size_t flen = 0;
        char fsrc[64]{};
        char fmime[32]{};
        if (zlaf_find_folder_artwork(u8.c_str(), &fart, &flen, fsrc, sizeof(fsrc), fmime, sizeof(fmime)) == ZLAF_OK &&
            fart && flen > 0) {
            info.art_bytes.assign(fart, fart + flen);
            info.art_source = fsrc;
            zlaf_free_buffer(fart);
        }
    }

    if (info.art_bytes.empty()) {
        resolve_sibling_album_artwork(path, info);
    }

    if (!info.art_bytes.empty()) {
        if (info.art_orig_bytes == 0) info.art_orig_bytes = info.art_bytes.size();
        if (info.art_stored_bytes == 0 && !is_7zlaf) {
            info.art_stored_bytes = info.art_bytes.size();
        }
        if (info.art_codec.empty() && ascii_icontains(info.art_source, "Folder")) {
            info.art_codec = "Folder";
        }
    }

    enrich_track_file_metrics(info, path);
    return info;
}

} // namespace zlaf::studio
