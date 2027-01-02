#include "zlaf/zlaf_album.h"
#include "zlaf/zlaf_core.h"
#include "zlaf/zlaf_v7.h"

#include "flac_reader.hpp"
#include "r128_replaygain.hpp"
#include "sha256.hpp"
#include "wav_io.hpp"
#include "zlaf_json.hpp"
#include "zlaf_v6_chunk.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace {

constexpr uint8_t kV6Magic[6] = {'7', 'Z', 'L', 'A', 'F', 0x06};
constexpr uint8_t kV5Magic[6] = {'7', 'Z', 'L', 'A', 'F', 0x05};
/* Phase 2: the album container writer emits v8 (7ZLAF\x08, v6-identical
 * 64-byte layout, BZMR chunk payloads + pcm_sha256 manifest key). v6 stays
 * READABLE; every magic check below accepts \x06 or \x08. */
constexpr uint8_t kV8Magic[6] = {'7', 'Z', 'L', 'A', 'F', 0x08};

inline uint16_t rd_u16_le(const uint8_t *p) noexcept {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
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

bool is_v6_magic(const uint8_t *p) noexcept {
    return std::memcmp(p, kV6Magic, 6) == 0;
}
bool is_v8_magic(const uint8_t *p) noexcept {
    return std::memcmp(p, kV8Magic, 6) == 0;
}
bool is_v6_or_v8_magic(const uint8_t *p) noexcept {
    return is_v6_magic(p) || is_v8_magic(p);
}
/* Single-track v8 frame (v5-identical 40-byte header): magic \x08 and NOT an
 * album layout (album stores audio_offset==64 u64 LE at offset 8; a
 * single-track file stores sample_width 1..4 there, so no collision). */
bool is_v8_single_magic(const uint8_t *p, size_t len) noexcept {
    if (len < 16 || !is_v8_magic(p)) return false;
    const uint64_t off8 = rd_u64_le(p + 8);
    const uint64_t off16 = rd_u64_le(p + 16);
    return !(off8 == 64ull && off16 > 64ull);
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
inline void put_u64_le(uint8_t *p, uint64_t v) noexcept {
    put_u32_le(p, static_cast<uint32_t>(v & 0xFFFFFFFFULL));
    put_u32_le(p + 4, static_cast<uint32_t>((v >> 32) & 0xFFFFFFFFULL));
}

void copy_cstr(char *dst, size_t cap, std::string_view src) noexcept {
    if (!dst || cap == 0) return;
    const size_t n = std::min(cap - 1, src.size());
    if (n > 0) std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

std::string lower_ext(const std::filesystem::path &p) {
    std::string e = zlaf::path_to_utf8(p.extension());
    for (char &c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return e;
}

std::array<uint32_t, 256> make_crc32_table() noexcept {
    std::array<uint32_t, 256> tbl{};
    for (uint32_t i = 0; i < 256; ++i) {
        uint32_t c = i;
        for (int b = 0; b < 8; ++b) {
            c = (c & 1u) ? (0xEDB88320u ^ (c >> 1u)) : (c >> 1u);
        }
        tbl[i] = c;
    }
    return tbl;
}

const std::array<uint32_t, 256> &get_crc32_table() noexcept {
    static const auto kTbl = make_crc32_table();
    return kTbl;
}

struct V6Header {
    uint16_t flags = 0;
    uint64_t audio_offset = ZLAF_V6_HEADER_SIZE;
    uint64_t chunk_table_offset = 0;
    uint64_t artwork_offset = 0;
    uint64_t manifest_offset = 0;
    uint64_t manifest_length = 0;
    uint32_t chunk_count = 0;
    uint32_t header_crc32 = 0;
};

struct ChunkTableEntry {
    uint64_t relative_offset = 0;
    uint32_t compressed_bytes = 0;
    uint32_t frame_count = 0;
    uint32_t chunk_crc32 = 0;
};

void encode_header(const V6Header &h, uint8_t out[ZLAF_V6_HEADER_SIZE]) noexcept {
    std::memset(out, 0, ZLAF_V6_HEADER_SIZE);
    std::memcpy(out, kV8Magic, 6); /* writers emit v8; readers accept v6+v8 */
    put_u16_le(out + 6, h.flags);
    put_u64_le(out + 8, h.audio_offset);
    put_u64_le(out + 16, h.chunk_table_offset);
    put_u64_le(out + 24, h.artwork_offset);
    put_u64_le(out + 32, h.manifest_offset);
    put_u64_le(out + 40, h.manifest_length);
    put_u32_le(out + 48, h.chunk_count);
    // bytes 52..59 reserved = 0
    const uint32_t crc = zlaf_crc32_ieee(out, 60);
    put_u32_le(out + 60, crc);
}

bool decode_header(const uint8_t *in, size_t len, V6Header &out, uint32_t *calc_crc = nullptr) noexcept {
    if (!in || len < ZLAF_V6_HEADER_SIZE) return false;
    if (!is_v6_or_v8_magic(in)) return false;
    out.flags = rd_u16_le(in + 6);
    out.audio_offset = rd_u64_le(in + 8);
    out.chunk_table_offset = rd_u64_le(in + 16);
    out.artwork_offset = rd_u64_le(in + 24);
    out.manifest_offset = rd_u64_le(in + 32);
    out.manifest_length = rd_u64_le(in + 40);
    out.chunk_count = rd_u32_le(in + 48);
    out.header_crc32 = rd_u32_le(in + 60);
    const uint32_t c = zlaf_crc32_ieee(in, 60);
    if (calc_crc) *calc_crc = c;
    return c == out.header_crc32;
}

void encode_chunk_entry(const ChunkTableEntry &e, uint8_t out[ZLAF_V6_CHUNK_ENTRY_SIZE]) noexcept {
    put_u64_le(out, e.relative_offset);
    put_u32_le(out + 8, e.compressed_bytes);
    put_u32_le(out + 12, e.frame_count);
    put_u32_le(out + 16, e.chunk_crc32);
}

ChunkTableEntry decode_chunk_entry(const uint8_t *in) noexcept {
    ChunkTableEntry e;
    e.relative_offset = rd_u64_le(in);
    e.compressed_bytes = rd_u32_le(in + 8);
    e.frame_count = rd_u32_le(in + 12);
    e.chunk_crc32 = rd_u32_le(in + 16);
    return e;
}

bool validate_header_bounds(const V6Header &h, uint64_t file_size, std::string &err) {
    if (h.audio_offset != ZLAF_V6_HEADER_SIZE) {
        err = "Invalid audio_section_offset (expected 64)";
        return false;
    }
    if (h.chunk_table_offset < h.audio_offset || h.chunk_table_offset > file_size) {
        err = "chunk_table_offset out of file bounds";
        return false;
    }
    const uint64_t tbl_bytes = static_cast<uint64_t>(h.chunk_count) * ZLAF_V6_CHUNK_ENTRY_SIZE;
    if (tbl_bytes > file_size - h.chunk_table_offset) {
        err = "Chunk seek table extends beyond end of file";
        return false;
    }
    if (h.artwork_offset < h.chunk_table_offset + tbl_bytes || h.artwork_offset > file_size) {
        err = "artwork_section_offset out of bounds";
        return false;
    }
    if (h.manifest_offset < h.artwork_offset || h.manifest_offset > file_size) {
        err = "manifest_offset out of bounds";
        return false;
    }
    if (h.manifest_length == 0 || h.manifest_length > 64ULL * 1024ULL * 1024ULL ||
        h.manifest_length > file_size - h.manifest_offset) {
        err = "manifest_length out of bounds";
        return false;
    }
    return true;
}

uint64_t fnv1a_64(const uint8_t *data, size_t len) noexcept {
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < len; ++i) {
        h ^= static_cast<uint64_t>(data[i]);
        h *= 1099511628211ULL;
    }
    return h;
}

struct ArtBlobRecord {
    std::string id;
    std::string mime;
    std::string role;
    bool has_width = false;
    uint32_t width = 0;
    bool has_height = false;
    uint32_t height = 0;
    uint64_t byte_offset = 0;
    uint64_t byte_length = 0;
    std::vector<uint8_t> bytes;
};

/* Content-addressed artwork deduplicator using FNV-1a 64-bit hash + full byte equality */
class ArtworkDeduplicator {
public:
    std::string add_or_reuse(
        const uint8_t *data,
        size_t len,
        std::string_view mime_hint = {},
        std::string_view role = "front_cover",
        std::string_view preferred_id = {}
    ) {
        if (!data || len == 0) return {};
        const uint64_t h = fnv1a_64(data, len);
        auto it = buckets_.find(h);
        if (it != buckets_.end()) {
            for (size_t idx : it->second) {
                if (blobs_[idx].bytes.size() == len &&
                    std::memcmp(blobs_[idx].bytes.data(), data, len) == 0) {
                    return blobs_[idx].id;
                }
            }
        }
        ArtBlobRecord rec;
        rec.id = preferred_id.empty()
            ? ("art_" + std::to_string(blobs_.size()))
            : std::string(preferred_id);
        // Ensure unique ID
        bool clash = true;
        int suffix = 1;
        std::string base_id = rec.id;
        while (clash) {
            clash = false;
            for (const auto &b : blobs_) {
                if (b.id == rec.id) { clash = true; break; }
            }
            if (clash) rec.id = base_id + "_" + std::to_string(suffix++);
        }
        char mime_buf[64]{};
        uint32_t w = 0, ht = 0;
        if (zlaf_sniff_image_info(data, len, mime_buf, sizeof(mime_buf), &w, &ht) == ZLAF_OK && mime_buf[0]) {
            rec.mime = mime_buf;
        } else if (!mime_hint.empty()) {
            rec.mime = std::string(mime_hint);
        } else {
            rec.mime = zlaf::detect_image_mime(data, len);
        }
        rec.role = role.empty() ? "front_cover" : std::string(role);
        if (w > 0) { rec.has_width = true; rec.width = w; }
        if (ht > 0) { rec.has_height = true; rec.height = ht; }
        rec.byte_offset = total_bytes_;
        rec.byte_length = len;
        rec.bytes.assign(data, data + len);
        total_bytes_ += len;

        const size_t idx = blobs_.size();
        blobs_.push_back(std::move(rec));
        buckets_[h].push_back(idx);
        return blobs_[idx].id;
    }

    const std::vector<ArtBlobRecord> &blobs() const noexcept { return blobs_; }
    uint64_t total_bytes() const noexcept { return total_bytes_; }

private:
    std::vector<ArtBlobRecord> blobs_;
    std::map<uint64_t, std::vector<size_t>> buckets_;
    uint64_t total_bytes_ = 0;
};

zlaf::json::Value str_or_null(std::string_view s) {
    return s.empty() ? zlaf::json::Value::make_null() : zlaf::json::Value::make_string(std::string(s));
}

bool is_valid_audio_format(uint32_t sample_rate, uint16_t channels, uint16_t bit_depth) noexcept {
    return sample_rate >= 1u && sample_rate <= 768000u &&
           channels >= 1u && channels <= 8u &&
           (bit_depth == 8u || bit_depth == 16u || bit_depth == 24u || bit_depth == 32u);
}

void resolve_track_format(
    const zlaf_album_track_info_t &t,
    uint32_t def_sr,
    uint16_t def_ch,
    uint16_t def_bd,
    uint32_t &out_sr,
    uint16_t &out_ch,
    uint16_t &out_bd
) noexcept {
    out_sr = (t.sample_rate != 0u) ? t.sample_rate : def_sr;
    out_ch = (t.channels != 0u) ? t.channels : def_ch;
    out_bd = (t.bit_depth != 0u) ? t.bit_depth : def_bd;
}

bool has_heterogeneous_tracks(
    const std::vector<zlaf_album_track_info_t> &tracks,
    uint32_t def_sr,
    uint16_t def_ch,
    uint16_t def_bd
) noexcept {
    for (const auto &t : tracks) {
        uint32_t tsr = 0;
        uint16_t tch = 0, tbd = 0;
        resolve_track_format(t, def_sr, def_ch, def_bd, tsr, tch, tbd);
        if (tsr != def_sr || tch != def_ch || tbd != def_bd) return true;
    }
    return false;
}

zlaf::json::Value build_manifest_json(
    bool is_album,
    std::string_view profile,
    uint32_t sample_rate,
    uint16_t channels,
    uint16_t bit_depth,
    uint64_t total_samples,
    const zlaf_album_metadata_t &am,
    const std::vector<ArtBlobRecord> &arts,
    const std::vector<zlaf_album_track_info_t> &tracks,
    std::string_view pcm_sha256 = {}
) {
    using namespace zlaf::json;
    Value root = Value::make_object();
    root.object_val["schema_version"] = Value::make_uint(1);
    root.object_val["container_mode"] = Value::make_string(is_album ? "album" : "single");
    /* Optional v8 manifest key: SHA-256 of the concatenated track PCM in
     * track order (encode paths that have the full PCM resident provide it;
     * verbatim merge/unpack/edit paths omit it and readers tolerate absence;
     * the in-place edit path carries it through when present). */
    if (!pcm_sha256.empty()) {
        root.object_val["pcm_sha256"] = Value::make_string(std::string(pcm_sha256));
    }

    Value enc = Value::make_object();
    enc.object_val["name"] = Value::make_string("7ZLAF-Studio");
    enc.object_val["version"] = Value::make_string(zlaf_version_string());
    if (!profile.empty()) enc.object_val["profile"] = Value::make_string(std::string(profile));
    root.object_val["encoder"] = std::move(enc);

    Value aud = Value::make_object();
    aud.object_val["sample_rate"] = Value::make_uint(sample_rate);
    aud.object_val["channels"] = Value::make_uint(channels);
    aud.object_val["bit_depth"] = Value::make_uint(bit_depth);
    aud.object_val["total_samples"] = Value::make_uint(total_samples);
    root.object_val["audio"] = std::move(aud);

    Value meta = Value::make_object();
    meta.object_val["album"] = str_or_null(am.album);
    meta.object_val["album_artist"] = str_or_null(am.album_artist);
    meta.object_val["release_date"] = str_or_null(am.release_date);
    meta.object_val["genre"] = str_or_null(am.genre);
    meta.object_val["disc_number"] = am.has_disc_number ? Value::make_uint(am.disc_number) : Value::make_null();
    meta.object_val["disc_total"] = am.has_disc_total ? Value::make_uint(am.disc_total) : Value::make_null();
    meta.object_val["replaygain_album_db"] = am.has_replaygain_album_db ? Value::make_double(am.replaygain_album_db) : Value::make_null();
    meta.object_val["replaygain_album_peak"] = am.has_replaygain_album_peak ? Value::make_double(am.replaygain_album_peak) : Value::make_null();
    root.object_val["album_metadata"] = std::move(meta);

    Value art_arr = Value::make_array();
    for (const auto &a : arts) {
        Value ao = Value::make_object();
        ao.object_val["id"] = Value::make_string(a.id);
        ao.object_val["mime"] = Value::make_string(a.mime);
        ao.object_val["role"] = Value::make_string(a.role);
        if (a.has_width) ao.object_val["width"] = Value::make_uint(a.width);
        if (a.has_height) ao.object_val["height"] = Value::make_uint(a.height);
        ao.object_val["byte_offset"] = Value::make_uint(a.byte_offset);
        ao.object_val["byte_length"] = Value::make_uint(a.byte_length);
        art_arr.array_val.push_back(std::move(ao));
    }
    root.object_val["artwork_blobs"] = std::move(art_arr);

    Value trk_arr = Value::make_array();
    for (const auto &t : tracks) {
        Value to = Value::make_object();
        to.object_val["index"] = Value::make_uint(t.index);
        to.object_val["title"] = str_or_null(t.title);
        to.object_val["artist"] = str_or_null(t.artist);
        to.object_val["isrc"] = str_or_null(t.isrc);
        to.object_val["start_sample"] = Value::make_uint(t.start_sample);
        to.object_val["end_sample"] = Value::make_uint(t.end_sample);
        to.object_val["pregap_samples"] = Value::make_uint(t.pregap_samples);
        to.object_val["first_chunk_index"] = Value::make_uint(t.first_chunk_index);
        to.object_val["chunk_sample_offset"] = Value::make_uint(t.chunk_sample_offset);
        to.object_val["art_id"] = str_or_null(t.art_id);
        to.object_val["replaygain_track_db"] = t.has_replaygain_track_db ? Value::make_double(t.replaygain_track_db) : Value::make_null();
        to.object_val["replaygain_track_peak"] = t.has_replaygain_track_peak ? Value::make_double(t.replaygain_track_peak) : Value::make_null();
        uint32_t tsr = 0;
        uint16_t tch = 0, tbd = 0;
        resolve_track_format(t, sample_rate, channels, bit_depth, tsr, tch, tbd);
        if (tsr != sample_rate || tch != channels || tbd != bit_depth) {
            to.object_val["sample_rate"] = Value::make_uint(tsr);
            to.object_val["channels"] = Value::make_uint(tch);
            to.object_val["bit_depth"] = Value::make_uint(tbd);
        }
        trk_arr.array_val.push_back(std::move(to));
    }
    root.object_val["tracks"] = std::move(trk_arr);
    return root;
}

void populate_album_meta_from_json(const zlaf::json::Value &root, zlaf_album_metadata_t &am) {
    std::memset(&am, 0, sizeof(am));
    const auto *v_am = root.find("album_metadata");
    if (!v_am || !v_am->is_object()) return;
    auto copy_s = [&](const char *k, char *dst, size_t cap) {
        const auto *v = v_am->find(k);
        if (v && v->is_string()) copy_cstr(dst, cap, v->string_val);
    };
    copy_s("album", am.album, sizeof(am.album));
    copy_s("album_artist", am.album_artist, sizeof(am.album_artist));
    copy_s("release_date", am.release_date, sizeof(am.release_date));
    copy_s("genre", am.genre, sizeof(am.genre));
    uint64_t u = 0;
    if (const auto *v = v_am->find("disc_number"); v && v->as_uint64(u)) {
        am.has_disc_number = 1;
        am.disc_number = static_cast<uint32_t>(u);
    }
    if (const auto *v = v_am->find("disc_total"); v && v->as_uint64(u)) {
        am.has_disc_total = 1;
        am.disc_total = static_cast<uint32_t>(u);
    }
    double d = 0.0;
    if (const auto *v = v_am->find("replaygain_album_db"); v && v->as_double(d)) {
        am.has_replaygain_album_db = 1;
        am.replaygain_album_db = d;
    }
    if (const auto *v = v_am->find("replaygain_album_peak"); v && v->as_double(d)) {
        am.has_replaygain_album_peak = 1;
        am.replaygain_album_peak = d;
    }
}

void populate_tracks_and_art_from_json(
    const zlaf::json::Value &root,
    std::vector<zlaf_album_track_info_t> &tracks,
    std::vector<zlaf_album_artwork_info_t> &arts,
    uint32_t fallback_sr = 0,
    uint16_t fallback_ch = 0,
    uint16_t fallback_bd = 0
) {
    tracks.clear();
    arts.clear();
    uint32_t def_sr = fallback_sr;
    uint16_t def_ch = fallback_ch;
    uint16_t def_bd = fallback_bd;
    if (const auto *vaud = root.find("audio"); vaud && vaud->is_object()) {
        uint64_t u = 0;
        if (const auto *v = vaud->find("sample_rate"); v && v->as_uint64(u)) def_sr = static_cast<uint32_t>(u);
        if (const auto *v = vaud->find("channels"); v && v->as_uint64(u)) def_ch = static_cast<uint16_t>(u);
        if (const auto *v = vaud->find("bit_depth"); v && v->as_uint64(u)) def_bd = static_cast<uint16_t>(u);
    }
    if (const auto *va = root.find("artwork_blobs"); va && va->is_array()) {
        for (const auto &a : va->array_val) {
            zlaf_album_artwork_info_t ai{};
            if (const auto *v = a.find("id"); v && v->is_string()) copy_cstr(ai.id, sizeof(ai.id), v->string_val);
            if (const auto *v = a.find("mime"); v && v->is_string()) copy_cstr(ai.mime, sizeof(ai.mime), v->string_val);
            if (const auto *v = a.find("role"); v && v->is_string()) copy_cstr(ai.role, sizeof(ai.role), v->string_val);
            uint64_t u = 0;
            if (const auto *v = a.find("width"); v && v->as_uint64(u)) { ai.has_width = 1; ai.width = static_cast<uint32_t>(u); }
            if (const auto *v = a.find("height"); v && v->as_uint64(u)) { ai.has_height = 1; ai.height = static_cast<uint32_t>(u); }
            if (const auto *v = a.find("byte_offset"); v && v->as_uint64(u)) ai.byte_offset = u;
            if (const auto *v = a.find("byte_length"); v && v->as_uint64(u)) ai.byte_length = u;
            arts.push_back(ai);
        }
    }
    if (const auto *vt = root.find("tracks"); vt && vt->is_array()) {
        for (const auto &t : vt->array_val) {
            zlaf_album_track_info_t ti{};
            uint64_t u = 0;
            double d = 0.0;
            if (const auto *v = t.find("index"); v && v->as_uint64(u)) ti.index = static_cast<uint32_t>(u);
            if (const auto *v = t.find("title"); v && v->is_string()) copy_cstr(ti.title, sizeof(ti.title), v->string_val);
            if (const auto *v = t.find("artist"); v && v->is_string()) copy_cstr(ti.artist, sizeof(ti.artist), v->string_val);
            if (const auto *v = t.find("isrc"); v && v->is_string()) copy_cstr(ti.isrc, sizeof(ti.isrc), v->string_val);
            if (const auto *v = t.find("start_sample"); v && v->as_uint64(u)) ti.start_sample = u;
            if (const auto *v = t.find("end_sample"); v && v->as_uint64(u)) ti.end_sample = u;
            if (const auto *v = t.find("pregap_samples"); v && v->as_uint64(u)) ti.pregap_samples = u;
            if (const auto *v = t.find("first_chunk_index"); v && v->as_uint64(u)) ti.first_chunk_index = static_cast<uint32_t>(u);
            if (const auto *v = t.find("chunk_sample_offset"); v && v->as_uint64(u)) ti.chunk_sample_offset = static_cast<uint32_t>(u);
            if (const auto *v = t.find("art_id"); v && v->is_string()) copy_cstr(ti.art_id, sizeof(ti.art_id), v->string_val);
            if (const auto *v = t.find("replaygain_track_db"); v && v->as_double(d)) {
                ti.has_replaygain_track_db = 1;
                ti.replaygain_track_db = d;
            }
            if (const auto *v = t.find("replaygain_track_peak"); v && v->as_double(d)) {
                ti.has_replaygain_track_peak = 1;
                ti.replaygain_track_peak = d;
            }
            ti.sample_rate = def_sr;
            ti.channels = def_ch;
            ti.bit_depth = def_bd;
            if (const auto *v = t.find("sample_rate"); v && v->as_uint64(u)) ti.sample_rate = static_cast<uint32_t>(u);
            if (const auto *v = t.find("channels"); v && v->as_uint64(u)) ti.channels = static_cast<uint16_t>(u);
            if (const auto *v = t.find("bit_depth"); v && v->as_uint64(u)) ti.bit_depth = static_cast<uint16_t>(u);
            tracks.push_back(ti);
        }
    }
}

void write_probe_from_parsed(
    const V6Header &hdr,
    const std::string &manifest_str,
    const zlaf::json::Value &root,
    zlaf_album_probe_t *out,
    int container_ver = 6
) {
    std::memset(out, 0, sizeof(*out));
    out->version = container_ver;
    out->flags = hdr.flags;
    out->audio_section_offset = hdr.audio_offset;
    out->chunk_table_offset = hdr.chunk_table_offset;
    out->artwork_section_offset = hdr.artwork_offset;
    out->manifest_offset = hdr.manifest_offset;
    out->manifest_length = hdr.manifest_length;
    out->chunk_count = hdr.chunk_count;
    out->header_crc32 = hdr.header_crc32;

    if (const auto *v = root.find("container_mode"); v && v->is_string()) {
        copy_cstr(out->container_mode, sizeof(out->container_mode), v->string_val);
        out->is_album = (v->string_val == "album") ? 1 : 0;
    }
    if (const auto *ve = root.find("encoder"); ve && ve->is_object()) {
        if (const auto *v = ve->find("name"); v && v->is_string()) copy_cstr(out->encoder_name, sizeof(out->encoder_name), v->string_val);
        if (const auto *v = ve->find("version"); v && v->is_string()) copy_cstr(out->encoder_version, sizeof(out->encoder_version), v->string_val);
        if (const auto *v = ve->find("profile"); v && v->is_string()) copy_cstr(out->encoder_profile, sizeof(out->encoder_profile), v->string_val);
    }
    if (const auto *va = root.find("audio"); va && va->is_object()) {
        uint64_t u = 0;
        if (const auto *v = va->find("sample_rate"); v && v->as_uint64(u)) out->sample_rate = static_cast<uint32_t>(u);
        if (const auto *v = va->find("channels"); v && v->as_uint64(u)) out->channels = static_cast<uint16_t>(u);
        if (const auto *v = va->find("bit_depth"); v && v->as_uint64(u)) out->bit_depth = static_cast<uint16_t>(u);
        if (const auto *v = va->find("total_samples"); v && v->as_uint64(u)) out->total_samples = u;
    }
    if (const auto *vt = root.find("tracks"); vt && vt->is_array()) {
        out->track_count = static_cast<uint32_t>(vt->array_val.size());
    }
    if (const auto *var = root.find("artwork_blobs"); var && var->is_array()) {
        out->artwork_count = static_cast<uint32_t>(var->array_val.size());
    }
    populate_album_meta_from_json(root, out->album_meta);

    out->manifest_json = static_cast<char *>(std::malloc(manifest_str.size() + 1));
    if (out->manifest_json) {
        std::memcpy(out->manifest_json, manifest_str.data(), manifest_str.size() + 1);
        out->manifest_json_len = manifest_str.size();
    }
}

int read_v6_metadata_from_stream(
    std::ifstream &f,
    uint64_t file_sz,
    V6Header &hdr,
    std::vector<ChunkTableEntry> &table,
    std::string &manifest_str,
    zlaf::json::Value &manifest_val,
    std::string &err,
    int *out_magic_ver = nullptr
) {
    uint8_t hbuf[ZLAF_V6_HEADER_SIZE]{};
    f.seekg(0, std::ios::beg);
    f.read(reinterpret_cast<char *>(hbuf), ZLAF_V6_HEADER_SIZE);
    if (!f || f.gcount() != ZLAF_V6_HEADER_SIZE) {
        err = "Failed to read 64-byte 7ZLAF v6/v8 header";
        return ZLAF_ERR_CORRUPT;
    }
    if (out_magic_ver) *out_magic_ver = (hbuf[5] == 0x08) ? 8 : 6;
    if (!is_v6_or_v8_magic(hbuf)) {
        err = "Not a 7ZLAF v6/v8 container";
        return ZLAF_ERR_UNSUPPORTED;
    }
    uint32_t calc_crc = 0;
    if (!decode_header(hbuf, ZLAF_V6_HEADER_SIZE, hdr, &calc_crc)) {
        err = "7ZLAF v6/v8 header CRC-32 mismatch";
        return ZLAF_ERR_CORRUPT;
    }
    if (!validate_header_bounds(hdr, file_sz, err)) {
        return ZLAF_ERR_CORRUPT;
    }

    table.resize(hdr.chunk_count);
    if (hdr.chunk_count > 0) {
        std::vector<uint8_t> tbuf(static_cast<size_t>(hdr.chunk_count) * ZLAF_V6_CHUNK_ENTRY_SIZE);
        f.seekg(static_cast<std::streamoff>(hdr.chunk_table_offset), std::ios::beg);
        f.read(reinterpret_cast<char *>(tbuf.data()), static_cast<std::streamsize>(tbuf.size()));
        if (!f || static_cast<size_t>(f.gcount()) != tbuf.size()) {
            err = "Failed reading chunk seek table";
            return ZLAF_ERR_CORRUPT;
        }
        for (uint32_t i = 0; i < hdr.chunk_count; ++i) {
            table[i] = decode_chunk_entry(tbuf.data() + static_cast<size_t>(i) * ZLAF_V6_CHUNK_ENTRY_SIZE);
        }
    }

    manifest_str.resize(static_cast<size_t>(hdr.manifest_length));
    f.seekg(static_cast<std::streamoff>(hdr.manifest_offset), std::ios::beg);
    f.read(manifest_str.data(), static_cast<std::streamsize>(hdr.manifest_length));
    if (!f || static_cast<uint64_t>(f.gcount()) != hdr.manifest_length) {
        err = "Failed reading JSON manifest";
        return ZLAF_ERR_CORRUPT;
    }
    if (!zlaf::json::parse(manifest_str, manifest_val, err)) {
        return ZLAF_ERR_CORRUPT;
    }
    if (!zlaf::json::validate_album_manifest(manifest_val, err)) {
        return ZLAF_ERR_CORRUPT;
    }
    return ZLAF_OK;
}

int decode_any_chunk_bytes(
    const uint8_t *chunk_bytes,
    size_t chunk_len,
    uint32_t expected_channels,
    uint32_t expected_bit_depth,
    std::vector<uint8_t> &out_pcm,
    uint32_t &out_frames,
    volatile int *cancel_flag
) {
    if ((chunk_len >= 6 && std::memcmp(chunk_bytes, kV5Magic, 6) == 0) ||
        is_v8_single_magic(chunk_bytes, chunk_len)) {
        zlaf_decoded_audio_t dec{};
        int rc = zlaf_decode_to_pcm_buffer(chunk_bytes, chunk_len, 1, cancel_flag, &dec);
        if (rc != ZLAF_OK) return rc;
        if (dec.info.channels != expected_channels ||
            static_cast<uint32_t>(dec.info.sample_width * 8) != expected_bit_depth) {
            zlaf_free_decoded_audio(&dec);
            return ZLAF_ERR_CORRUPT;
        }
        out_frames = static_cast<uint32_t>(dec.info.num_frames);
        out_pcm.assign(dec.pcm_data, dec.pcm_data + dec.pcm_len);
        zlaf_free_decoded_audio(&dec);
        return ZLAF_OK;
    }
    zlaf::v6::DecodedChunk dc;
    int rc = zlaf::v6::decode_chunk(chunk_bytes, chunk_len, dc, cancel_flag);
    if (rc != ZLAF_OK) return rc;
    if (dc.channels != expected_channels || dc.bit_depth != expected_bit_depth) {
        return ZLAF_ERR_CORRUPT;
    }
    out_frames = dc.frame_count;
    out_pcm = std::move(dc.pcm);
    return ZLAF_OK;
}

struct LoadedTrackInput {
    zlaf_album_track_info_t meta{};
    uint32_t sample_rate = 0;
    uint16_t channels = 0;
    uint16_t bit_depth = 0;
    std::vector<uint8_t> pcm; // 8-bit unsigned [0..255], 16/24/32 signed LE
    std::vector<uint8_t> art_bytes;
    std::string art_mime;
};

int load_input_pcm(
    const std::filesystem::path &path,
    uint64_t start_frame,
    uint64_t frame_count,
    LoadedTrackInput &out,
    volatile int *cancel_flag,
    std::string &err
) {
    const std::string ext = lower_ext(path);
    if (ext == ".wav" || ext == ".wave") {
        zlaf::WavPcmData wav;
        int rc = zlaf::read_riff_wav_pcm_slice(path, start_frame, frame_count, wav);
        if (rc != ZLAF_OK) { err = std::string("WAV read failed: ") + zlaf_status_message(rc); return rc; }
        out.sample_rate = wav.sample_rate;
        out.channels = wav.channels;
        out.bit_depth = static_cast<uint16_t>(wav.sample_width * 8);
        out.pcm = std::move(wav.pcm);
        zlaf_media_tags_t mt{};
        if (zlaf_read_media_tags(zlaf::path_to_utf8(path).c_str(), &mt) == ZLAF_OK) {
            if (mt.title[0] && !out.meta.title[0]) copy_cstr(out.meta.title, sizeof(out.meta.title), mt.title);
            if (mt.artist[0] && !out.meta.artist[0]) copy_cstr(out.meta.artist, sizeof(out.meta.artist), mt.artist);
            if (mt.artwork_data && mt.artwork_len > 0) {
                out.art_bytes.assign(mt.artwork_data, mt.artwork_data + mt.artwork_len);
                out.art_mime = mt.artwork_mime;
            }
            zlaf_free_media_tags(&mt);
        }
        return ZLAF_OK;
    }
    if (ext == ".flac") {
        zlaf::flac::FlacDecoded fd;
        int rc = zlaf::flac::decode_file(path, start_frame, frame_count, fd, cancel_flag, &err);
        if (rc != ZLAF_OK) return rc;
        out.sample_rate = fd.info.sample_rate;
        out.channels = fd.info.channels;
        out.bit_depth = static_cast<uint16_t>(fd.sample_width * 8);
        if (fd.sample_width == 1) {
            for (uint8_t &b : fd.pcm) b = static_cast<uint8_t>(static_cast<int>(static_cast<int8_t>(b)) + 128);
        }
        out.pcm = std::move(fd.pcm);
        if (!fd.title.empty() && !out.meta.title[0]) copy_cstr(out.meta.title, sizeof(out.meta.title), fd.title);
        if (!fd.artist.empty() && !out.meta.artist[0]) copy_cstr(out.meta.artist, sizeof(out.meta.artist), fd.artist);
        if (!fd.isrc.empty() && !out.meta.isrc[0]) copy_cstr(out.meta.isrc, sizeof(out.meta.isrc), fd.isrc);
        if (!fd.artwork_bytes.empty()) {
            out.art_bytes = std::move(fd.artwork_bytes);
            out.art_mime = std::move(fd.artwork_mime);
        }
        return ZLAF_OK;
    }
    if (ext == ".7zlaf") {
        zlaf_decoded_audio_t dec{};
        int rc = zlaf_decode_file_to_pcm(zlaf::path_to_utf8(path).c_str(), 1, cancel_flag, &dec);
        if (rc != ZLAF_OK) { err = std::string("7ZLAF decode failed: ") + zlaf_status_message(rc); return rc; }
        out.sample_rate = dec.info.sample_rate;
        out.channels = dec.info.channels;
        out.bit_depth = static_cast<uint16_t>(dec.info.sample_width * 8);
        const size_t fb = static_cast<size_t>(dec.info.channels) * dec.info.sample_width;
        const uint64_t avail = (fb > 0) ? (dec.pcm_len / fb) : 0;
        const uint64_t s0 = std::min(start_frame, avail);
        const uint64_t take = (frame_count == 0) ? (avail - s0) : std::min(frame_count, avail - s0);
        out.pcm.assign(dec.pcm_data + s0 * fb, dec.pcm_data + (s0 + take) * fb);
        if (dec.info.tags_json && dec.info.tags_json_len > 0) {
            zlaf::TagMap tm;
            if (zlaf::parse_flat_json_object(std::string_view(dec.info.tags_json, dec.info.tags_json_len), tm)) {
                if (tm.count("title") && !out.meta.title[0]) copy_cstr(out.meta.title, sizeof(out.meta.title), tm["title"]);
                if (tm.count("artist") && !out.meta.artist[0]) copy_cstr(out.meta.artist, sizeof(out.meta.artist), tm["artist"]);
            }
        }
        if (dec.info.artwork_data && dec.info.artwork_len > 0) {
            out.art_bytes.assign(dec.info.artwork_data, dec.info.artwork_data + dec.info.artwork_len);
            out.art_mime = dec.info.artwork_mime;
        }
        zlaf_free_decoded_audio(&dec);
        return ZLAF_OK;
    }
    // Generic fallback via zlaf_decode_any_audio_file
    zlaf_decoded_audio_t dec{};
    char ebuf[256]{};
    int rc = zlaf_decode_any_audio_file(zlaf::path_to_utf8(path).c_str(), 1, cancel_flag, &dec, ebuf, sizeof(ebuf));
    if (rc != ZLAF_OK) { err = ebuf; return rc; }
    if (dec.info.sample_width == 1) {
        for (size_t i = 0; i < dec.pcm_len; ++i) {
            dec.pcm_data[i] = static_cast<uint8_t>(static_cast<int>(static_cast<int8_t>(dec.pcm_data[i])) + 128);
        }
    }
    out.sample_rate = dec.info.sample_rate;
    out.channels = dec.info.channels;
    out.bit_depth = static_cast<uint16_t>(dec.info.sample_width * 8);
    const size_t fb = static_cast<size_t>(dec.info.channels) * dec.info.sample_width;
    const uint64_t avail = (fb > 0) ? (dec.pcm_len / fb) : 0;
    const uint64_t s0 = std::min(start_frame, avail);
    const uint64_t take = (frame_count == 0) ? (avail - s0) : std::min(frame_count, avail - s0);
    out.pcm.assign(dec.pcm_data + s0 * fb, dec.pcm_data + (s0 + take) * fb);
    if (dec.info.artwork_data && dec.info.artwork_len > 0) {
        out.art_bytes.assign(dec.info.artwork_data, dec.info.artwork_data + dec.info.artwork_len);
        out.art_mime = dec.info.artwork_mime;
    }
    zlaf_free_decoded_audio(&dec);
    return ZLAF_OK;
}

std::string format_cue_timestamp(uint64_t sample_idx, uint32_t sample_rate) {
    const uint64_t total_cd_frames = (sample_rate == 44100)
        ? (sample_idx / 588ULL)
        : ((sample_idx * 75ULL) / std::max<uint32_t>(1, sample_rate));
    const uint64_t ff = total_cd_frames % 75ULL;
    const uint64_t ss = (total_cd_frames / 75ULL) % 60ULL;
    const uint64_t mm = total_cd_frames / (75ULL * 60ULL);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%02llu:%02llu:%02llu",
                  static_cast<unsigned long long>(mm),
                  static_cast<unsigned long long>(ss),
                  static_cast<unsigned long long>(ff));
    return std::string(buf);
}

int write_v6_container_file(
    const std::filesystem::path &out_path,
    uint16_t flags,
    const std::vector<std::vector<uint8_t>> &chunks,
    const std::vector<ChunkTableEntry> &table,
    const std::vector<ArtBlobRecord> &arts,
    const std::string &manifest_str,
    bool overwrite,
    std::string &err
) {
    std::error_code ec;
    if (!overwrite && std::filesystem::exists(out_path, ec)) {
        err = "Destination file already exists";
        return ZLAF_ERR_FILE_EXISTS;
    }
    std::filesystem::path tmp = out_path;
    tmp += ".tmp";
    /* DEF-11(b): clear a stale/locked tmp; fall back to a unique name rather
     * than failing the whole pack at publish time. */
    {
        std::error_code rm_ec;
        std::filesystem::remove(tmp, rm_ec);
        if (std::filesystem::exists(tmp, rm_ec)) {
            /* Portable unique-name fallback: pid (Win32 / unistd) ×
             * monotonic steady_clock. Entropy unit does not matter;
             * only per-process uniqueness × time variance. */
            tmp += "." + std::to_string(
#ifdef _WIN32
                ::GetCurrentProcessId()
#else
                ::getpid()
#endif
            ) + "." + std::to_string(static_cast<long long>(
                std::chrono::steady_clock::now().time_since_epoch().count()));
        }
    }

    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    if (!out) {
        err = "Failed to open temporary output file";
        return ZLAF_ERR_IO;
    }
    uint8_t hbuf[ZLAF_V6_HEADER_SIZE]{};
    out.write(reinterpret_cast<const char *>(hbuf), ZLAF_V6_HEADER_SIZE);

    uint64_t pos = ZLAF_V6_HEADER_SIZE;
    for (const auto &c : chunks) {
        if (!c.empty()) out.write(reinterpret_cast<const char *>(c.data()), static_cast<std::streamsize>(c.size()));
        pos += c.size();
    }

    const uint64_t tbl_off = pos;
    for (const auto &e : table) {
        uint8_t eb[ZLAF_V6_CHUNK_ENTRY_SIZE];
        encode_chunk_entry(e, eb);
        out.write(reinterpret_cast<const char *>(eb), ZLAF_V6_CHUNK_ENTRY_SIZE);
        pos += ZLAF_V6_CHUNK_ENTRY_SIZE;
    }

    const uint64_t art_off = pos;
    for (const auto &a : arts) {
        if (!a.bytes.empty()) {
            out.write(reinterpret_cast<const char *>(a.bytes.data()), static_cast<std::streamsize>(a.bytes.size()));
            pos += a.bytes.size();
        }
    }

    const uint64_t man_off = pos;
    out.write(manifest_str.data(), static_cast<std::streamsize>(manifest_str.size()));
    pos += manifest_str.size();

    V6Header hdr;
    hdr.flags = flags;
    hdr.audio_offset = ZLAF_V6_HEADER_SIZE;
    hdr.chunk_table_offset = tbl_off;
    hdr.artwork_offset = art_off;
    hdr.manifest_offset = man_off;
    hdr.manifest_length = manifest_str.size();
    hdr.chunk_count = static_cast<uint32_t>(table.size());
    encode_header(hdr, hbuf);

    out.seekp(0, std::ios::beg);
    out.write(reinterpret_cast<const char *>(hbuf), ZLAF_V6_HEADER_SIZE);
    out.flush();
    bool good = out.good();
    out.close();

    if (!good) {
        std::filesystem::remove(tmp, ec);
        err = "I/O error writing 7ZLAF v6 container";
        return ZLAF_ERR_IO;
    }
    if (overwrite && std::filesystem::exists(out_path, ec)) {
        std::filesystem::remove(out_path, ec);
    }
#ifdef _WIN32
    /* DEF-13(c): keep the replaced target's read-only attribute across commit. */
    bool target_was_readonly = false;
    {
        const DWORD attrs = GetFileAttributesW(out_path.c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_READONLY)) {
            target_was_readonly = true;
        }
    }
#endif
    std::filesystem::rename(tmp, out_path, ec);
    if (ec) {
        std::filesystem::remove(tmp, ec);
        err = "Failed to commit 7ZLAF v6 container file";
        return ZLAF_ERR_IO;
    }
#ifdef _WIN32
    if (target_was_readonly) {
        DWORD attrs = GetFileAttributesW(out_path.c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES) {
            SetFileAttributesW(out_path.c_str(), attrs | FILE_ATTRIBUTE_READONLY);
        }
    }
#endif
    return ZLAF_OK;
}

int rewrite_tail_or_gc_inplace(
    const std::filesystem::path &path,
    V6Header hdr,
    const std::vector<ChunkTableEntry> &table,
    const std::vector<ArtBlobRecord> &arts,
    const std::string &manifest_str,
    bool gc_artwork,
    int32_t &used_inplace_tail,
    std::string &err
) {
    uint64_t new_man_off = hdr.manifest_offset;
    uint64_t final_size = 0;

    {
        std::fstream fs(path, std::ios::binary | std::ios::in | std::ios::out);
        if (!fs) {
            err = "Failed to open container for in-place update";
            return ZLAF_ERR_IO;
        }

        if (!gc_artwork) {
            // Tier 1: write any newly appended artwork blobs right after old artwork, then manifest at tail
            fs.seekp(static_cast<std::streamoff>(hdr.artwork_offset), std::ios::beg);
            uint64_t cur_art_off = hdr.artwork_offset;
            for (const auto &a : arts) {
                if (!a.bytes.empty()) {
                    fs.write(reinterpret_cast<const char *>(a.bytes.data()), static_cast<std::streamsize>(a.bytes.size()));
                    cur_art_off += a.bytes.size();
                }
            }
            new_man_off = cur_art_off;
            used_inplace_tail = 1;
        } else {
            // Tier 2: compact only live artwork blobs starting at artwork_offset
            fs.seekp(static_cast<std::streamoff>(hdr.artwork_offset), std::ios::beg);
            uint64_t cur_art_off = hdr.artwork_offset;
            for (const auto &a : arts) {
                if (!a.bytes.empty()) {
                    fs.write(reinterpret_cast<const char *>(a.bytes.data()), static_cast<std::streamsize>(a.bytes.size()));
                    cur_art_off += a.bytes.size();
                }
            }
            new_man_off = cur_art_off;
            used_inplace_tail = 0;
        }

        fs.write(manifest_str.data(), static_cast<std::streamsize>(manifest_str.size()));
        final_size = new_man_off + manifest_str.size();

        hdr.manifest_offset = new_man_off;
        hdr.manifest_length = manifest_str.size();
        hdr.chunk_count = static_cast<uint32_t>(table.size());
        uint8_t hbuf[ZLAF_V6_HEADER_SIZE];
        encode_header(hdr, hbuf);
        fs.seekp(0, std::ios::beg);
        fs.write(reinterpret_cast<const char *>(hbuf), ZLAF_V6_HEADER_SIZE);
        fs.flush();
        if (!fs.good()) {
            err = "Failed writing updated header/manifest in-place";
            return ZLAF_ERR_IO;
        }
        // Handle closed here BEFORE resize_file (mandatory on Windows NTFS!)
    }

    std::error_code ec;
    const uint64_t cur_size = std::filesystem::file_size(path, ec);
    if (!ec && cur_size != final_size) {
        std::filesystem::resize_file(path, final_size, ec);
        if (ec) {
            err = "Failed to resize file after in-place container edit";
            return ZLAF_ERR_IO;
        }
    }
    return ZLAF_OK;
}

} // namespace

struct zlaf_album_reader_s {
    zlaf_v7_reader_t *v7_reader = nullptr;
    std::filesystem::path path;
    std::ifstream file;
    V6Header hdr;
    int magic_ver = 6; /* 6 for legacy \x06, 8 for v8 \x08 containers */
    std::vector<ChunkTableEntry> table;
    uint32_t sample_rate = 0;
    uint16_t channels = 0;
    uint16_t bit_depth = 0;
    uint64_t total_samples = 0;

    uint64_t cur_sample = 0;
    int64_t cached_chunk_idx = -1;
    uint64_t cached_chunk_start = 0;
    uint32_t cached_chunk_frames = 0;
    std::vector<uint8_t> cached_pcm;
    std::vector<uint64_t> chunk_start_samples;
    std::vector<zlaf_album_track_info_t> tracks;
};

static const zlaf_album_track_info_t *find_track_for_sample(
    const zlaf_album_reader_s *reader,
    uint64_t sample_idx
) noexcept {
    if (!reader) return nullptr;
    for (const auto &t : reader->tracks) {
        if (sample_idx >= t.start_sample && sample_idx < t.end_sample) return &t;
    }
    return nullptr;
}

extern "C" {

ZLAF_API uint32_t zlaf_crc32_update(uint32_t crc_state, const uint8_t *data, size_t len) {
    if (!data || len == 0) return crc_state;
    const auto &tbl = get_crc32_table();
    uint32_t c = crc_state;
    for (size_t i = 0; i < len; ++i) {
        c = tbl[(c ^ data[i]) & 0xFFu] ^ (c >> 8u);
    }
    return c;
}

ZLAF_API uint32_t zlaf_crc32_ieee(const uint8_t *data, size_t len) {
    return zlaf_crc32_update(0xFFFFFFFFu, data, len) ^ 0xFFFFFFFFu;
}

/* Phase 2: "is a v6/v8 ALBUM container" — the \x08 magic alone is NOT
 * sufficient: a v8 single-track frame (v5-identical 40-byte header) carries
 * the same magic but is not a chunked album container. The album layout is
 * recognised by audio_offset == 64 (u64 LE) at offset 8 with
 * chunk_table_offset > 64 at offset 16 (is_v8_single_magic is the negation).
 * Lead Phase 2 fix: callers (CLI album/single routing, Studio queue
 * classification, merge_fast) classify with these predicates, so the v8
 * single-frame misclassification there was silently dropping/re-routing
 * v8 singles (parity suite: decode probing a v8 single as an album, pack
 * rejecting v8 singles with a header-CRC mismatch). */
ZLAF_API int zlaf_album_is_v6_buffer(const uint8_t *data, size_t len) {
    if (!data || len < 6) return 0;
    if (is_v6_magic(data)) return 1;
    if (is_v8_magic(data)) return is_v8_single_magic(data, len) ? 0 : 1;
    return 0;
}

ZLAF_API int zlaf_album_is_v6_file(const char *utf8_path) {
    if (!utf8_path || !utf8_path[0]) return 0;
    std::ifstream f(zlaf::path_from_utf8(utf8_path), std::ios::binary);
    if (!f) return 0;
    uint8_t m[24]{};
    f.read(reinterpret_cast<char *>(m), sizeof(m));
    const std::streamsize got = f.gcount();
    if (got < 6) return 0;
    if (is_v6_magic(m)) return 1;
    if (is_v8_magic(m)) {
        if (got == static_cast<std::streamsize>(sizeof(m))) {
            return is_v8_single_magic(m, sizeof(m)) ? 0 : 1;
        }
        /* Tiny v8 file (< 24 bytes): too small for either full layout; treat
         * the magic alone as album (same verdict the old check gave). */
        return 1;
    }
    return 0;
}

ZLAF_API int zlaf_album_probe_buffer(
    const uint8_t *data,
    size_t len,
    zlaf_album_probe_t *out_probe,
    char *err_out,
    size_t err_cap
) {
    if (!data || !out_probe) { copy_cstr(err_out, err_cap, "Invalid probe arguments"); return ZLAF_ERR_INVALID_ARG; }
    std::memset(out_probe, 0, sizeof(*out_probe));
    if (zlaf_v7_is_buffer(data, len)) {
        zlaf_v7_probe_t vp{};
        int vrc = zlaf_v7_probe_buffer(data, len, &vp, err_out, err_cap);
        if (vrc != ZLAF_OK) return vrc;
        out_probe->version = 7;
        out_probe->flags = vp.flags;
        out_probe->is_album = vp.is_album;
        copy_cstr(out_probe->container_mode, sizeof(out_probe->container_mode), vp.container_mode);
        copy_cstr(out_probe->encoder_name, sizeof(out_probe->encoder_name), vp.encoder_name);
        copy_cstr(out_probe->encoder_version, sizeof(out_probe->encoder_version), vp.encoder_version);
        copy_cstr(out_probe->encoder_profile, sizeof(out_probe->encoder_profile), vp.encoder_profile);
        out_probe->sample_rate = vp.sample_rate;
        out_probe->channels = vp.channels;
        out_probe->bit_depth = vp.bit_depth;
        out_probe->total_samples = vp.total_samples;
        out_probe->chunk_count = vp.chunk_count;
        out_probe->track_count = vp.track_count;
        out_probe->artwork_count = vp.artwork_count;
        out_probe->audio_section_offset = vp.audio_section_offset;
        out_probe->chunk_table_offset = vp.seek_table_offset;
        out_probe->artwork_section_offset = vp.artwork_section_offset;
        out_probe->manifest_offset = vp.manifest_offset;
        out_probe->manifest_length = vp.manifest_length;
        out_probe->header_crc32 = vp.header_crc32;
        out_probe->album_meta = vp.album_meta;
        out_probe->manifest_json = vp.manifest_json;
        out_probe->manifest_json_len = vp.manifest_json_len;
        return ZLAF_OK;
    }
    if (len < ZLAF_V6_HEADER_SIZE || !is_v6_or_v8_magic(data)) {
        copy_cstr(err_out, err_cap, "Not a 7ZLAF v6/v8 container");
        return ZLAF_ERR_UNSUPPORTED;
    }
    V6Header hdr;
    if (!decode_header(data, len, hdr)) {
        copy_cstr(err_out, err_cap, "7ZLAF v6 header CRC-32 mismatch");
        return ZLAF_ERR_CORRUPT;
    }
    std::string err;
    if (!validate_header_bounds(hdr, len, err)) {
        copy_cstr(err_out, err_cap, err);
        return ZLAF_ERR_CORRUPT;
    }
    std::string manifest_str(reinterpret_cast<const char *>(data + hdr.manifest_offset), static_cast<size_t>(hdr.manifest_length));
    zlaf::json::Value root;
    if (!zlaf::json::parse(manifest_str, root, err) || !zlaf::json::validate_album_manifest(root, err)) {
        copy_cstr(err_out, err_cap, err);
        return ZLAF_ERR_CORRUPT;
    }
    write_probe_from_parsed(hdr, manifest_str, root, out_probe,
                            is_v8_magic(data) ? 8 : 6);
    return ZLAF_OK;
}

ZLAF_API int zlaf_album_probe_file(
    const char *utf8_path,
    zlaf_album_probe_t *out_probe,
    char *err_out,
    size_t err_cap
) {
    if (!utf8_path || !out_probe) { copy_cstr(err_out, err_cap, "Invalid probe arguments"); return ZLAF_ERR_INVALID_ARG; }
    std::memset(out_probe, 0, sizeof(*out_probe));
    if (zlaf_v7_is_file(utf8_path)) {
        zlaf_v7_probe_t vp{};
        int vrc = zlaf_v7_probe_file(utf8_path, &vp, err_out, err_cap);
        if (vrc != ZLAF_OK) return vrc;
        out_probe->version = 7;
        out_probe->flags = vp.flags;
        out_probe->is_album = vp.is_album;
        copy_cstr(out_probe->container_mode, sizeof(out_probe->container_mode), vp.container_mode);
        copy_cstr(out_probe->encoder_name, sizeof(out_probe->encoder_name), vp.encoder_name);
        copy_cstr(out_probe->encoder_version, sizeof(out_probe->encoder_version), vp.encoder_version);
        copy_cstr(out_probe->encoder_profile, sizeof(out_probe->encoder_profile), vp.encoder_profile);
        out_probe->sample_rate = vp.sample_rate;
        out_probe->channels = vp.channels;
        out_probe->bit_depth = vp.bit_depth;
        out_probe->total_samples = vp.total_samples;
        out_probe->chunk_count = vp.chunk_count;
        out_probe->track_count = vp.track_count;
        out_probe->artwork_count = vp.artwork_count;
        out_probe->audio_section_offset = vp.audio_section_offset;
        out_probe->chunk_table_offset = vp.seek_table_offset;
        out_probe->artwork_section_offset = vp.artwork_section_offset;
        out_probe->manifest_offset = vp.manifest_offset;
        out_probe->manifest_length = vp.manifest_length;
        out_probe->header_crc32 = vp.header_crc32;
        out_probe->album_meta = vp.album_meta;
        out_probe->manifest_json = vp.manifest_json;
        out_probe->manifest_json_len = vp.manifest_json_len;
        return ZLAF_OK;
    }
    const auto path = zlaf::path_from_utf8(utf8_path);
    std::error_code ec;
    const uint64_t fsz = std::filesystem::file_size(path, ec);
    if (ec) { copy_cstr(err_out, err_cap, "File not found"); return ZLAF_ERR_IO; }
    std::ifstream f(path, std::ios::binary);
    if (!f) { copy_cstr(err_out, err_cap, "Failed to open file"); return ZLAF_ERR_IO; }

    V6Header hdr;
    std::vector<ChunkTableEntry> table;
    std::string manifest_str, err;
    zlaf::json::Value root;
    int magic_ver = 6;
    int rc = read_v6_metadata_from_stream(f, fsz, hdr, table, manifest_str, root, err, &magic_ver);
    if (rc != ZLAF_OK) { copy_cstr(err_out, err_cap, err); return rc; }

    write_probe_from_parsed(hdr, manifest_str, root, out_probe, magic_ver);
    return ZLAF_OK;
}

ZLAF_API void zlaf_album_free_probe(zlaf_album_probe_t *probe) {
    if (!probe) return;
    std::free(probe->manifest_json);
    std::memset(probe, 0, sizeof(*probe));
}

ZLAF_API int zlaf_album_get_tracks_file(
    const char *utf8_path,
    zlaf_album_track_info_t **out_tracks,
    uint32_t *out_track_count,
    zlaf_album_artwork_info_t **out_artworks,
    uint32_t *out_artwork_count,
    zlaf_album_metadata_t *out_album_meta,
    char *err_out,
    size_t err_cap
) {
    if (out_tracks) *out_tracks = nullptr;
    if (out_track_count) *out_track_count = 0;
    if (out_artworks) *out_artworks = nullptr;
    if (out_artwork_count) *out_artwork_count = 0;
    if (!utf8_path) return ZLAF_ERR_INVALID_ARG;

    zlaf_album_probe_t probe{};
    int rc = zlaf_album_probe_file(utf8_path, &probe, err_out, err_cap);
    if (rc != ZLAF_OK) return rc;

    zlaf::json::Value root;
    std::string err;
    if (!zlaf::json::parse(std::string_view(probe.manifest_json, probe.manifest_json_len), root, err)) {
        zlaf_album_free_probe(&probe);
        copy_cstr(err_out, err_cap, err);
        return ZLAF_ERR_CORRUPT;
    }
    if (out_album_meta) *out_album_meta = probe.album_meta;
    std::vector<zlaf_album_track_info_t> tracks;
    std::vector<zlaf_album_artwork_info_t> arts;
    populate_tracks_and_art_from_json(root, tracks, arts);
    zlaf_album_free_probe(&probe);

    if (out_tracks && !tracks.empty()) {
        *out_tracks = static_cast<zlaf_album_track_info_t *>(std::malloc(tracks.size() * sizeof(zlaf_album_track_info_t)));
        if (!*out_tracks) return ZLAF_ERR_OOM;
        std::memcpy(*out_tracks, tracks.data(), tracks.size() * sizeof(zlaf_album_track_info_t));
    }
    if (out_track_count) *out_track_count = static_cast<uint32_t>(tracks.size());

    if (out_artworks && !arts.empty()) {
        *out_artworks = static_cast<zlaf_album_artwork_info_t *>(std::malloc(arts.size() * sizeof(zlaf_album_artwork_info_t)));
        if (!*out_artworks) {
            if (out_tracks) { std::free(*out_tracks); *out_tracks = nullptr; }
            return ZLAF_ERR_OOM;
        }
        std::memcpy(*out_artworks, arts.data(), arts.size() * sizeof(zlaf_album_artwork_info_t));
    }
    if (out_artwork_count) *out_artwork_count = static_cast<uint32_t>(arts.size());
    return ZLAF_OK;
}

ZLAF_API int zlaf_album_get_chunks_file(
    const char *utf8_path,
    zlaf_album_chunk_info_t **out_chunks,
    uint32_t *out_chunk_count,
    char *err_out,
    size_t err_cap
) {
    if (out_chunks) *out_chunks = nullptr;
    if (out_chunk_count) *out_chunk_count = 0;
    if (!utf8_path || !utf8_path[0] || !out_chunks || !out_chunk_count) {
        copy_cstr(err_out, err_cap, "Invalid chunk query arguments");
        return ZLAF_ERR_INVALID_ARG;
    }
    if (zlaf_v7_is_file(utf8_path)) {
        zlaf_v7_seek_entry_t *entries = nullptr;
        uint32_t count = 0;
        int rc = zlaf_v7_get_seek_table_file(utf8_path, &entries, &count, err_out, err_cap);
        if (rc != ZLAF_OK) return rc;
        if (count == 0) { std::free(entries); return ZLAF_OK; }
        auto *arr = static_cast<zlaf_album_chunk_info_t *>(std::malloc(count * sizeof(zlaf_album_chunk_info_t)));
        if (!arr) { std::free(entries); return ZLAF_ERR_OOM; }
        for (uint32_t i = 0; i < count; ++i) {
            zlaf_album_chunk_info_t info{};
            info.relative_offset = (entries[i].file_offset >= ZLAF_V7_HEADER_SIZE)
                ? (entries[i].file_offset - ZLAF_V7_HEADER_SIZE)
                : 0;
            info.byte_length = entries[i].compressed_bytes;
            info.frame_count = entries[i].frame_count;
            info.chunk_crc32 = entries[i].chunk_crc32;
            info.start_sample = entries[i].start_sample;
            info.is_v5_frame = 0;
            info.sub_mode = 0xF7u; // ZCK\x07 Cov-LPC chunk
            info.comp_flags = ZLAF_V6_COMP_XZ;
            arr[i] = info;
        }
        std::free(entries);
        *out_chunks = arr;
        *out_chunk_count = count;
        return ZLAF_OK;
    }

    const auto path = zlaf::path_from_utf8(utf8_path);
    std::error_code ec;
    const uint64_t fsz = std::filesystem::file_size(path, ec);
    if (ec) {
        copy_cstr(err_out, err_cap, "File not found");
        return ZLAF_ERR_IO;
    }
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        copy_cstr(err_out, err_cap, "Failed to open file");
        return ZLAF_ERR_IO;
    }

    V6Header hdr;
    std::vector<ChunkTableEntry> table;
    std::string manifest_str, err;
    zlaf::json::Value root;
    int rc = read_v6_metadata_from_stream(f, fsz, hdr, table, manifest_str, root, err);
    if (rc != ZLAF_OK) {
        copy_cstr(err_out, err_cap, err);
        return rc;
    }

    if (table.empty()) {
        return ZLAF_OK;
    }

    auto *arr = static_cast<zlaf_album_chunk_info_t *>(
        std::malloc(table.size() * sizeof(zlaf_album_chunk_info_t)));
    if (!arr) return ZLAF_ERR_OOM;

    uint64_t running_sample = 0;
    for (size_t i = 0; i < table.size(); ++i) {
        const auto &e = table[i];
        const uint64_t abs_off = hdr.audio_offset + e.relative_offset;
        if (abs_off > hdr.chunk_table_offset || e.compressed_bytes > hdr.chunk_table_offset - abs_off) {
            std::free(arr);
            copy_cstr(err_out, err_cap, "Chunk extends beyond audio section");
            return ZLAF_ERR_CORRUPT;
        }

        zlaf_album_chunk_info_t info{};
        info.relative_offset = e.relative_offset;
        info.byte_length = e.compressed_bytes;
        info.frame_count = e.frame_count;
        info.chunk_crc32 = e.chunk_crc32;
        info.start_sample = running_sample;
        running_sample += e.frame_count;

        const size_t peek_len = std::min<size_t>(17u, e.compressed_bytes);
        uint8_t buf[17]{};
        size_t got = 0;
        if (peek_len > 0) {
            f.clear();
            f.seekg(static_cast<std::streamoff>(abs_off), std::ios::beg);
            f.read(reinterpret_cast<char *>(buf), static_cast<std::streamsize>(peek_len));
            got = static_cast<size_t>(f.gcount());
        }

        if ((got >= 6 && std::memcmp(buf, kV5Magic, 6) == 0) ||
            (got >= 6 && is_v8_single_magic(buf, got))) {
            info.is_v5_frame = 1;
            info.sub_mode = 0xFFu;
            info.decorr_mode = 0;
            info.comp_flags = ZLAF_V6_COMP_XZ;
        } else if (got >= 16 && std::memcmp(buf, zlaf::v6::kChunkMagic, 4) == 0) {
            info.is_v5_frame = 0;
            info.decorr_mode = buf[10];
            info.comp_flags = buf[11];
            if (info.comp_flags == ZLAF_V6_COMP_RAW && got >= 17) {
                info.sub_mode = buf[16];
            } else if (info.comp_flags == ZLAF_V6_COMP_XZ) {
                info.sub_mode = 0xFEu;
            } else {
                info.sub_mode = 0xFFu;
            }
        } else {
            info.is_v5_frame = 0;
            info.sub_mode = 0xFFu;
            info.decorr_mode = 0;
            info.comp_flags = 0;
        }
        arr[i] = info;
    }

    *out_chunks = arr;
    *out_chunk_count = static_cast<uint32_t>(table.size());
    return ZLAF_OK;
}

ZLAF_API int zlaf_album_extract_artwork_file(
    const char *utf8_path,
    const char *art_id,
    uint8_t **out_bytes,
    size_t *out_len,
    char *mime_out,
    size_t mime_cap,
    char *err_out,
    size_t err_cap
) {
    if (!utf8_path || !art_id || !out_bytes || !out_len) return ZLAF_ERR_INVALID_ARG;
    *out_bytes = nullptr;
    *out_len = 0;
    if (mime_out && mime_cap > 0) mime_out[0] = '\0';
    if (zlaf_v7_is_file(utf8_path)) {
        return zlaf_v7_extract_artwork_file(utf8_path, art_id, out_bytes, out_len, mime_out, mime_cap, err_out, err_cap);
    }

    const auto path = zlaf::path_from_utf8(utf8_path);
    std::error_code ec;
    const uint64_t fsz = std::filesystem::file_size(path, ec);
    if (ec) { copy_cstr(err_out, err_cap, "File not found"); return ZLAF_ERR_IO; }
    std::ifstream f(path, std::ios::binary);
    if (!f) { copy_cstr(err_out, err_cap, "Failed to open file"); return ZLAF_ERR_IO; }

    V6Header hdr;
    std::vector<ChunkTableEntry> table;
    std::string manifest_str, err;
    zlaf::json::Value root;
    int rc = read_v6_metadata_from_stream(f, fsz, hdr, table, manifest_str, root, err);
    if (rc != ZLAF_OK) { copy_cstr(err_out, err_cap, err); return rc; }

    std::vector<zlaf_album_track_info_t> tracks;
    std::vector<zlaf_album_artwork_info_t> arts;
    populate_tracks_and_art_from_json(root, tracks, arts);

    for (const auto &a : arts) {
        if (std::strcmp(a.id, art_id) == 0) {
            const uint64_t abs_off = hdr.artwork_offset + a.byte_offset;
            if (a.byte_offset > hdr.manifest_offset - hdr.artwork_offset ||
                a.byte_length > hdr.manifest_offset - abs_off) {
                copy_cstr(err_out, err_cap, "Artwork blob out of bounds");
                return ZLAF_ERR_CORRUPT;
            }
            uint8_t *buf = static_cast<uint8_t *>(std::malloc(std::max<size_t>(1, static_cast<size_t>(a.byte_length))));
            if (!buf) return ZLAF_ERR_OOM;
            f.seekg(static_cast<std::streamoff>(abs_off), std::ios::beg);
            f.read(reinterpret_cast<char *>(buf), static_cast<std::streamsize>(a.byte_length));
            if (!f || static_cast<uint64_t>(f.gcount()) != a.byte_length) {
                std::free(buf);
                copy_cstr(err_out, err_cap, "Failed reading artwork blob");
                return ZLAF_ERR_IO;
            }
            *out_bytes = buf;
            *out_len = static_cast<size_t>(a.byte_length);
            copy_cstr(mime_out, mime_cap, a.mime);
            return ZLAF_OK;
        }
    }
    copy_cstr(err_out, err_cap, "Artwork ID not found in manifest");
    return ZLAF_ERR_INVALID_ARG;
}

ZLAF_API int zlaf_album_verify_file(
    const char *utf8_path,
    int quick_mode,
    volatile int *cancel_flag,
    zlaf_album_verify_report_t *out_report
) {
    if (!utf8_path || !out_report) return ZLAF_ERR_INVALID_ARG;
    if (zlaf_v7_is_file(utf8_path)) {
        return zlaf_v7_verify_file(utf8_path, quick_mode, cancel_flag, out_report);
    }
    std::memset(out_report, 0, sizeof(*out_report));
    out_report->quick_mode = quick_mode ? 1 : 0;
    out_report->failed_chunk_index = -1;
    out_report->failed_track_index = -1;

    const auto path = zlaf::path_from_utf8(utf8_path);
    std::error_code ec;
    const uint64_t fsz = std::filesystem::file_size(path, ec);
    if (ec) { copy_cstr(out_report->error_message, sizeof(out_report->error_message), "File not found"); return ZLAF_ERR_IO; }
    std::ifstream f(path, std::ios::binary);
    if (!f) { copy_cstr(out_report->error_message, sizeof(out_report->error_message), "Failed to open file"); return ZLAF_ERR_IO; }

    uint8_t hbuf[ZLAF_V6_HEADER_SIZE]{};
    f.read(reinterpret_cast<char *>(hbuf), ZLAF_V6_HEADER_SIZE);
    if (!f || f.gcount() != ZLAF_V6_HEADER_SIZE || !is_v6_or_v8_magic(hbuf)) {
        copy_cstr(out_report->error_message, sizeof(out_report->error_message), "Invalid 7ZLAF v6 magic or truncated header");
        return ZLAF_ERR_CORRUPT;
    }

    V6Header hdr;
    uint32_t calc_hcrc = 0;
    const bool hcrc_ok = decode_header(hbuf, ZLAF_V6_HEADER_SIZE, hdr, &calc_hcrc);
    out_report->header_crc_expected = hdr.header_crc32;
    out_report->header_crc_actual = calc_hcrc;
    if (!hcrc_ok) {
        copy_cstr(out_report->error_message, sizeof(out_report->error_message), "Header CRC-32 mismatch");
        return ZLAF_ERR_VERIFY_FAILED;
    }

    std::string err;
    if (!validate_header_bounds(hdr, fsz, err)) {
        copy_cstr(out_report->error_message, sizeof(out_report->error_message), err);
        return ZLAF_ERR_CORRUPT;
    }

    std::vector<ChunkTableEntry> table(hdr.chunk_count);
    if (hdr.chunk_count > 0) {
        std::vector<uint8_t> tbuf(static_cast<size_t>(hdr.chunk_count) * ZLAF_V6_CHUNK_ENTRY_SIZE);
        f.seekg(static_cast<std::streamoff>(hdr.chunk_table_offset), std::ios::beg);
        f.read(reinterpret_cast<char *>(tbuf.data()), static_cast<std::streamsize>(tbuf.size()));
        if (!f || static_cast<size_t>(f.gcount()) != tbuf.size()) {
            copy_cstr(out_report->error_message, sizeof(out_report->error_message), "Failed reading chunk table");
            return ZLAF_ERR_CORRUPT;
        }
        for (uint32_t i = 0; i < hdr.chunk_count; ++i) {
            table[i] = decode_chunk_entry(tbuf.data() + static_cast<size_t>(i) * ZLAF_V6_CHUNK_ENTRY_SIZE);
        }
    }

    std::string manifest_str(static_cast<size_t>(hdr.manifest_length), '\0');
    f.seekg(static_cast<std::streamoff>(hdr.manifest_offset), std::ios::beg);
    f.read(manifest_str.data(), static_cast<std::streamsize>(hdr.manifest_length));
    if (!f || static_cast<uint64_t>(f.gcount()) != hdr.manifest_length) {
        copy_cstr(out_report->error_message, sizeof(out_report->error_message), "Failed reading manifest");
        return ZLAF_ERR_CORRUPT;
    }
    zlaf::json::Value root;
    if (!zlaf::json::parse(manifest_str, root, err) || !zlaf::json::validate_album_manifest(root, err)) {
        copy_cstr(out_report->error_message, sizeof(out_report->error_message), err);
        return ZLAF_ERR_CORRUPT;
    }

    std::vector<zlaf_album_track_info_t> tracks;
    std::vector<zlaf_album_artwork_info_t> arts;
    populate_tracks_and_art_from_json(root, tracks, arts);
    out_report->tracks_checked = static_cast<uint32_t>(tracks.size());

    if (quick_mode) {
        out_report->ok = 1;
        return ZLAF_OK;
    }

    auto find_track_for_chunk = [&](uint32_t chunk_idx) -> int32_t {
        int32_t best = -1;
        for (const auto &t : tracks) {
            if (t.first_chunk_index <= chunk_idx) best = static_cast<int32_t>(t.index);
        }
        return best;
    };

    const uint64_t audio_end = hdr.chunk_table_offset;
    std::vector<uint8_t> cbuf;
    for (uint32_t i = 0; i < hdr.chunk_count; ++i) {
        if (cancel_flag && *cancel_flag) return ZLAF_ERR_CANCELLED;
        const auto &e = table[i];
        const uint64_t abs_off = hdr.audio_offset + e.relative_offset;
        if (abs_off > audio_end || e.compressed_bytes > audio_end - abs_off) {
            out_report->failed_chunk_index = static_cast<int32_t>(i);
            out_report->failed_track_index = find_track_for_chunk(i);
            copy_cstr(out_report->error_message, sizeof(out_report->error_message), "Chunk extends beyond audio section");
            return ZLAF_ERR_CORRUPT;
        }
        cbuf.resize(e.compressed_bytes);
        f.seekg(static_cast<std::streamoff>(abs_off), std::ios::beg);
        f.read(reinterpret_cast<char *>(cbuf.data()), static_cast<std::streamsize>(e.compressed_bytes));
        if (!f || static_cast<uint32_t>(f.gcount()) != e.compressed_bytes) {
            out_report->failed_chunk_index = static_cast<int32_t>(i);
            out_report->failed_track_index = find_track_for_chunk(i);
            copy_cstr(out_report->error_message, sizeof(out_report->error_message), "I/O error reading chunk");
            return ZLAF_ERR_IO;
        }
        const uint32_t crc = zlaf_crc32_ieee(cbuf.data(), cbuf.size());
        ++out_report->chunks_checked;
        if (crc != e.chunk_crc32) {
            out_report->failed_chunk_index = static_cast<int32_t>(i);
            out_report->failed_track_index = find_track_for_chunk(i);
            out_report->chunk_crc_expected = e.chunk_crc32;
            out_report->chunk_crc_actual = crc;
            char msg[160];
            std::snprintf(msg, sizeof(msg), "Chunk %u (track %d) CRC-32 mismatch: expected 0x%08X, got 0x%08X",
                          i, out_report->failed_track_index, e.chunk_crc32, crc);
            copy_cstr(out_report->error_message, sizeof(out_report->error_message), msg);
            return ZLAF_ERR_VERIFY_FAILED;
        }
    }

    out_report->ok = 1;
    return ZLAF_OK;
}

ZLAF_API int zlaf_v6_chunk_encode(
    const uint8_t *pcm_interleaved,
    size_t pcm_len,
    const zlaf_v6_chunk_encode_params_t *params,
    uint8_t **out_chunk,
    size_t *out_chunk_len
) {
    if (!pcm_interleaved || !params || !out_chunk || !out_chunk_len) return ZLAF_ERR_INVALID_ARG;
    *out_chunk = nullptr;
    *out_chunk_len = 0;

    zlaf::v6::ChunkEncodeOptions opts;
    opts.num_frames = params->num_frames;
    opts.channels = params->channels;
    opts.bit_depth = params->bit_depth;
    opts.decorr_mode = params->decorr_mode;
    opts.comp_flags = (params->comp_flags == 0) ? 0 : 1;
    opts.sub_mode = params->sub_mode_hint;
    opts.use_lms = params->use_lms;
    opts.part_size = (params->part_size >= 16) ? params->part_size : 256;
    opts.compression_level = params->compression_level;

    std::vector<uint8_t> enc;
    int rc = zlaf::v6::encode_chunk(pcm_interleaved, pcm_len, opts, enc, nullptr);
    if (rc != ZLAF_OK) return rc;

    uint8_t *buf = static_cast<uint8_t *>(std::malloc(enc.size()));
    if (!buf) return ZLAF_ERR_OOM;
    std::memcpy(buf, enc.data(), enc.size());
    *out_chunk = buf;
    *out_chunk_len = enc.size();
    return ZLAF_OK;
}

ZLAF_API int zlaf_v6_chunk_decode(
    const uint8_t *chunk_data,
    size_t chunk_len,
    uint32_t *out_frames,
    uint8_t *out_channels,
    uint8_t *out_bit_depth,
    uint8_t **out_pcm,
    size_t *out_pcm_len
) {
    if (!chunk_data || !out_pcm || !out_pcm_len) return ZLAF_ERR_INVALID_ARG;
    *out_pcm = nullptr;
    *out_pcm_len = 0;

    zlaf::v6::DecodedChunk dec;
    int rc = zlaf::v6::decode_chunk(chunk_data, chunk_len, dec, nullptr);
    if (rc != ZLAF_OK) return rc;

    uint8_t *buf = static_cast<uint8_t *>(std::malloc(std::max<size_t>(1, dec.pcm.size())));
    if (!buf) return ZLAF_ERR_OOM;
    if (!dec.pcm.empty()) std::memcpy(buf, dec.pcm.data(), dec.pcm.size());
    if (out_frames) *out_frames = dec.frame_count;
    if (out_channels) *out_channels = dec.channels;
    if (out_bit_depth) *out_bit_depth = dec.bit_depth;
    *out_pcm = buf;
    *out_pcm_len = dec.pcm.size();
    return ZLAF_OK;
}

ZLAF_API int zlaf_album_pack_files(
    const char *const *input_paths,
    size_t input_count,
    const char *utf8_out_path,
    const zlaf_album_metadata_t *album_meta,
    const zlaf_album_track_info_t *track_overrides,
    const zlaf_album_pack_options_t *options,
    char *err_out,
    size_t err_cap
) {
    if (!input_paths || input_count == 0 || !utf8_out_path) {
        copy_cstr(err_out, err_cap, "Invalid pack arguments");
        return ZLAF_ERR_INVALID_ARG;
    }

    zlaf_album_pack_options_t opts{};
    if (options) {
        opts = *options;
    }
    /* Field-wise defaults: a caller-supplied struct may leave fields zero
     * (the ABI has no struct_size sentinel), so normalize each field the
     * same way the options==nullptr path does. */
    if (opts.chunk_frames == 0) opts.chunk_frames = ZLAF_V6_DEFAULT_CHUNK_FRAMES;
    if (opts.compression_level == 0) opts.compression_level = 6;
    if (opts.force_comp_flags != 0 && opts.force_comp_flags != 1) opts.force_comp_flags = -1;
    if (opts.force_submode != 0 && opts.force_submode != 1 && opts.force_submode != 2) opts.force_submode = -1;
    opts.use_lms = opts.use_lms ? 1 : 0;          /* 0 -> default 1 (v6 semantics) */
    opts.use_xz = opts.use_xz ? 1 : 0;            /* 0 -> default 1 (v6 semantics) */
    const uint32_t chunk_frames = std::clamp<uint32_t>(
        opts.chunk_frames == 0 ? ZLAF_V6_DEFAULT_CHUNK_FRAMES : opts.chunk_frames,
        16u, ZLAF_V6_MAX_CHUNK_FRAMES);
    const int workers = std::clamp<int>(
        opts.worker_threads <= 0 ? static_cast<int>(std::max(1u, std::thread::hardware_concurrency())) : opts.worker_threads,
        1, 64);

    // Expand single .cue input into slice specs
    struct SliceJob {
        std::filesystem::path audio_path;
        uint64_t start_frame = 0;
        uint64_t frame_count = 0; // 0 = full file
        zlaf_album_track_info_t meta{};
    };
    std::vector<SliceJob> jobs;
    zlaf_album_metadata_t am{};
    if (album_meta) am = *album_meta;

    if (input_count == 1 && lower_ext(zlaf::path_from_utf8(input_paths[0])) == ".cue") {
        zlaf_cue_sheet_t cue{};
        int crc = zlaf_cue_parse_file(input_paths[0], opts.keep_htoa, &cue, err_out, err_cap);
        if (crc != ZLAF_OK) return crc;
        if (!am.album[0] && cue.album[0]) copy_cstr(am.album, sizeof(am.album), cue.album);
        if (!am.album_artist[0] && cue.performer[0]) copy_cstr(am.album_artist, sizeof(am.album_artist), cue.performer);
        if (!am.release_date[0] && cue.date[0]) copy_cstr(am.release_date, sizeof(am.release_date), cue.date);
        if (!am.genre[0] && cue.genre[0]) copy_cstr(am.genre, sizeof(am.genre), cue.genre);
        if (!am.has_disc_number && cue.disc_number > 0) { am.has_disc_number = 1; am.disc_number = cue.disc_number; }
        if (!am.has_disc_total && cue.disc_total > 0) { am.has_disc_total = 1; am.disc_total = cue.disc_total; }
        for (uint32_t i = 0; i < cue.track_count; ++i) {
            SliceJob j;
            j.audio_path = zlaf::path_from_utf8(cue.audio_file_utf8);
            j.start_frame = cue.tracks[i].start_sample;
            j.frame_count = (cue.tracks[i].end_sample > cue.tracks[i].start_sample)
                ? (cue.tracks[i].end_sample - cue.tracks[i].start_sample) : 0;
            j.meta = cue.tracks[i];
            jobs.push_back(std::move(j));
        }
        zlaf_album_free_cue(&cue);
    } else {
        for (size_t i = 0; i < input_count; ++i) {
            if (!input_paths[i]) continue;
            SliceJob j;
            j.audio_path = zlaf::path_from_utf8(input_paths[i]);
            if (track_overrides) {
                j.meta = track_overrides[i];
            } else {
                j.meta.index = static_cast<uint32_t>(i + 1);
                copy_cstr(j.meta.title, sizeof(j.meta.title), zlaf::path_to_utf8(j.audio_path.stem()));
            }
            if (j.meta.index == 0 && !track_overrides) j.meta.index = static_cast<uint32_t>(i + 1);
            jobs.push_back(std::move(j));
        }
    }

    if (jobs.empty()) {
        copy_cstr(err_out, err_cap, "No input tracks to pack");
        return ZLAF_ERR_INVALID_ARG;
    }

    const auto t0 = std::chrono::steady_clock::now();
    auto elapsed_ms = [&]() -> uint64_t {
        return static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - t0
            ).count()
        );
    };
    std::mutex ev_mtx;
    float last_progress_01 = 0.0f;
    auto last_stream_emit = std::chrono::steady_clock::now() - std::chrono::milliseconds(100);
    auto emit_pack = [&](zlaf_encode_progress_event_t &ev, bool emit_text = true) {
        if (emit_text && opts.progress_cb && ev.message[0]) {
            opts.progress_cb(ev.message, opts.progress_user_data);
        }
        if (opts.event_cb) {
            std::lock_guard<std::mutex> lk(ev_mtx);
            if (ev.progress_01 < last_progress_01) {
                ev.progress_01 = last_progress_01;
            } else {
                last_progress_01 = ev.progress_01;
            }
            ev.struct_size = static_cast<uint32_t>(sizeof(zlaf_encode_progress_event_t));
            if (ev.cumulative_elapsed_ms == 0) {
                ev.cumulative_elapsed_ms = elapsed_ms();
            }
            opts.event_cb(&ev, opts.event_user_data);
        }
    };

    // Stage 1: Probe & decode all tracks, compute artwork dedup & optional ReplayGain
    uint32_t sample_rate = 0;
    uint16_t channels = 0;
    uint16_t bit_depth = 0;
    size_t max_frame_bytes = 0;
    uint64_t total_samples = 0;
    uint64_t total_pcm_bytes = 0;
    double total_audio_sec = 0.0;
    bool is_heterogeneous = false;
    size_t total_chunks = 0;

    ArtworkDeduplicator art_dedup;
    std::vector<zlaf_album_track_info_t> out_tracks;
    std::vector<LoadedTrackInput> loaded_tracks;
    zlaf::r128::Meter album_meter;
    bool album_meter_init = false;
    std::string stage1_err;
    int stage1_rc = ZLAF_OK;

    for (size_t ti = 0; ti < jobs.size(); ++ti) {
        if (opts.cancel_flag && *opts.cancel_flag) {
            stage1_rc = ZLAF_ERR_CANCELLED;
            break;
        }
        LoadedTrackInput loaded;
        loaded.meta = jobs[ti].meta;
        int rc = load_input_pcm(jobs[ti].audio_path, jobs[ti].start_frame, jobs[ti].frame_count, loaded, opts.cancel_flag, stage1_err);
        if (rc != ZLAF_OK) {
            stage1_rc = rc;
            break;
        }
        if (!is_valid_audio_format(loaded.sample_rate, loaded.channels, loaded.bit_depth)) {
            stage1_err = "Invalid audio format for track " + std::to_string(ti + 1) +
                         " ('" + zlaf::path_to_utf8(jobs[ti].audio_path) + "'): " +
                         std::to_string(loaded.sample_rate) + " Hz, " +
                         std::to_string(loaded.bit_depth) + "-bit, " +
                         std::to_string(loaded.channels) + " ch";
            stage1_rc = ZLAF_ERR_INVALID_ARG;
            break;
        }
        if (ti == 0) {
            sample_rate = loaded.sample_rate;
            channels = loaded.channels;
            bit_depth = loaded.bit_depth;
            if (opts.compute_replaygain) {
                album_meter_init = album_meter.init(sample_rate, channels);
            }
        } else if (loaded.sample_rate != sample_rate || loaded.channels != channels || loaded.bit_depth != bit_depth) {
            is_heterogeneous = true;
        }

        const size_t fb = static_cast<size_t>(loaded.channels) * (loaded.bit_depth / 8);
        max_frame_bytes = std::max(max_frame_bytes, fb);
        const uint64_t track_frames = (fb > 0) ? (loaded.pcm.size() / fb) : 0;
        loaded.meta.sample_rate = loaded.sample_rate;
        loaded.meta.channels = loaded.channels;
        loaded.meta.bit_depth = loaded.bit_depth;
        {
            zlaf_encode_progress_event_t ev{};
            ev.phase = ZLAF_PHASE_PROBE;
            ev.progress_01 = 0.16f * (static_cast<float>(ti + 1) / static_cast<float>(jobs.size()));
            ev.sample_rate = loaded.sample_rate;
            ev.bits_per_sample = loaded.bit_depth;
            ev.channels = loaded.channels;
            ev.total_pcm_frames = track_frames;
            copy_cstr(ev.source_path, sizeof(ev.source_path), zlaf::path_to_utf8(jobs[ti].audio_path));
            copy_cstr(ev.container_version, sizeof(ev.container_version), "V8");
            copy_cstr(ev.message, sizeof(ev.message),
                      "Stage 1/6 Probing & decoding track " + std::to_string(ti + 1) + "/" + std::to_string(jobs.size()) + "...");
            emit_pack(ev);
        }
        if (track_frames == 0) continue;

        if (opts.compute_replaygain && album_meter_init) {
            zlaf::r128::Meter tm;
            if (tm.init(loaded.sample_rate, loaded.channels)) {
                tm.feed_pcm(loaded.pcm.data(), static_cast<size_t>(track_frames), loaded.bit_depth);
                const auto tr = tm.finalize();
                loaded.meta.has_replaygain_track_db = 1;
                loaded.meta.replaygain_track_db = tr.gain_db;
                loaded.meta.has_replaygain_track_peak = 1;
                loaded.meta.replaygain_track_peak = tr.true_peak_linear;
                album_meter.merge_from(tm);
            }
        }

        if (!loaded.art_bytes.empty()) {
            std::string aid = art_dedup.add_or_reuse(loaded.art_bytes.data(), loaded.art_bytes.size(), loaded.art_mime, "front_cover");
            copy_cstr(loaded.meta.art_id, sizeof(loaded.meta.art_id), aid);
            loaded.art_bytes.clear();
            loaded.art_bytes.shrink_to_fit();
        }

        loaded.meta.start_sample = total_samples;
        loaded.meta.end_sample = total_samples + track_frames;
        loaded.meta.first_chunk_index = static_cast<uint32_t>(total_chunks);
        loaded.meta.chunk_sample_offset = 0; // Always flushed at track boundary
        out_tracks.push_back(loaded.meta);
        total_samples += track_frames;
        total_pcm_bytes += loaded.pcm.size();
        total_audio_sec += static_cast<double>(track_frames) / static_cast<double>(loaded.sample_rate);
        total_chunks += static_cast<size_t>((track_frames + chunk_frames - 1) / chunk_frames);
        loaded_tracks.push_back(std::move(loaded));
    }

    if (stage1_rc != ZLAF_OK) {
        copy_cstr(err_out, err_cap, stage1_err.empty() ? zlaf_status_message(stage1_rc) : stage1_err);
        return stage1_rc;
    }

    if (opts.compute_replaygain && album_meter_init) {
        const auto ar = album_meter.finalize();
        am.has_replaygain_album_db = 1;
        am.replaygain_album_db = ar.gain_db;
        am.has_replaygain_album_peak = 1;
        am.replaygain_album_peak = ar.true_peak_linear;
    }

    /* Stage 1.5: SHA-256 over the concatenated track PCM in track order —
     * the v8 manifest pcm_sha256 key (cryptographic verify anchor). Computed
     * while every track's PCM is still resident; empty when there is no PCM. */
    std::string pcm_sha_hex;
    {
        zlaf::Sha256 pcm_sha;
        for (const auto &lt : loaded_tracks) {
            if (!lt.pcm.empty()) pcm_sha.update(lt.pcm.data(), lt.pcm.size());
        }
        pcm_sha_hex = pcm_sha.finalize_hex();
    }

    // Stage 2: Artwork SHA-256 dedup & ReplayGain 2.0 summary
    {
        zlaf_encode_progress_event_t ev{};
        ev.phase = ZLAF_PHASE_METADATA_ART;
        ev.progress_01 = 0.22f;
        ev.art_encoded_bytes = art_dedup.total_bytes();
        ev.tag_count = static_cast<int32_t>(out_tracks.size());
        copy_cstr(ev.container_version, sizeof(ev.container_version), "V8");
        copy_cstr(ev.artwork_mode, sizeof(ev.artwork_mode),
                  art_dedup.blobs().empty() ? "none" : "deduplicated_v6");
        copy_cstr(ev.message, sizeof(ev.message),
                  "Stage 2/6 Deduplicating artwork & scanning ReplayGain 2.0 (-18 LUFS)...");
        emit_pack(ev);
    }

    // Stage 3: Configure ZCK v6 parallel pipeline
    const size_t frame_bytes = (max_frame_bytes > 0)
        ? max_frame_bytes
        : (static_cast<size_t>(channels) * (bit_depth / 8));
    {
        zlaf_encode_progress_event_t ev{};
        ev.phase = ZLAF_PHASE_CONFIG;
        ev.progress_01 = 0.26f;
        ev.worker_threads = workers;
        ev.chunk_bytes = static_cast<uint32_t>(chunk_frames * frame_bytes);
        copy_cstr(ev.container_version, sizeof(ev.container_version), "V8");
        copy_cstr(ev.message, sizeof(ev.message),
                  "Stage 3/6 Configured ZCK v6 parallel pipeline (" + std::to_string(workers) +
                  " worker(s), " + std::to_string(chunk_frames) + "-frame chunks)...");
        emit_pack(ev);
    }

    // 3-Stage Bounded Pipeline for byte-identical parallel encoding across 1..16+ threads
    struct WorkItem {
        size_t seq_idx = 0;
        uint32_t frames = 0;
        uint32_t sample_rate = 0;
        uint8_t channels = 0;
        uint8_t bit_depth = 0;
        std::vector<uint8_t> pcm;
    };
    struct DoneItem {
        size_t seq_idx = 0;
        uint32_t frames = 0;
        std::vector<uint8_t> chunk;
        uint32_t crc32 = 0;
    };

    const size_t max_queue = static_cast<size_t>(std::max(2, workers * 2));
    std::mutex q_mtx;
    std::condition_variable q_cv_prod, q_cv_cons;
    std::deque<WorkItem> work_q;
    bool prod_done = false;

    std::mutex o_mtx;
    std::condition_variable o_cv;
    std::map<size_t, DoneItem> done_map;
    std::atomic<int> err_code{ZLAF_OK};
    std::atomic<int> active_workers{workers};
    std::atomic<uint64_t> pcm_bytes_encoded{0};
    std::atomic<uint64_t> pcm_frames_encoded{0};
    std::atomic<uint64_t> audio_us_encoded{0};
    std::atomic<uint64_t> comp_bytes_encoded{0};
    std::atomic<size_t> chunks_encoded{0};

    std::vector<std::vector<uint8_t>> all_chunks;
    std::vector<ChunkTableEntry> chunk_table;
    uint64_t rel_offset = 0;
    size_t next_write_seq = 0;

    // Drain completed chunks strictly in seq_idx order (Stage 3)
    auto drain_ordered = [&](bool wait_all) {
        std::unique_lock<std::mutex> lk(o_mtx);
        for (;;) {
            auto it = done_map.find(next_write_seq);
            if (it != done_map.end()) {
                DoneItem di = std::move(it->second);
                done_map.erase(it);
                lk.unlock();

                ChunkTableEntry e;
                e.relative_offset = rel_offset;
                e.compressed_bytes = static_cast<uint32_t>(di.chunk.size());
                e.frame_count = di.frames;
                e.chunk_crc32 = di.crc32;
                rel_offset += di.chunk.size();
                chunk_table.push_back(e);
                all_chunks.push_back(std::move(di.chunk));
                ++next_write_seq;

                lk.lock();
                continue;
            }
            if (!wait_all) break;
            if (active_workers.load() == 0 && done_map.empty()) break;
            if (err_code.load() != ZLAF_OK && active_workers.load() == 0) break;
            o_cv.wait(lk);
        }
    };

    // Launch Stage 2 worker pool (std::jthread)
    std::vector<std::jthread> pool;
    pool.reserve(static_cast<size_t>(workers));
    for (int w = 0; w < workers; ++w) {
        pool.emplace_back([&]() {
            for (;;) {
                WorkItem item;
                {
                    std::unique_lock<std::mutex> lk(q_mtx);
                    q_cv_cons.wait(lk, [&]() {
                        return !work_q.empty() || prod_done || err_code.load() != ZLAF_OK;
                    });
                    if (err_code.load() != ZLAF_OK) break;
                    if (work_q.empty()) {
                        if (prod_done) break;
                        continue;
                    }
                    item = std::move(work_q.front());
                    work_q.pop_front();
                    q_cv_prod.notify_one();
                }

                zlaf::v6::ChunkEncodeOptions copts;
                copts.channels = item.channels;
                copts.bit_depth = item.bit_depth;
                copts.num_frames = item.frames;
                copts.decorr_mode = 0xFF;
                copts.sub_mode = (opts.force_submode >= 0 && opts.force_submode <= 2)
                    ? static_cast<uint8_t>(opts.force_submode) : 0xFF;
                copts.use_lms = opts.use_lms ? 1 : 0;
                copts.part_size = 256;
                copts.comp_flags = opts.use_xz ? opts.force_comp_flags : 0;
                copts.compression_level = opts.compression_level;

                const uint64_t item_pcm_len = item.pcm.size();
                std::vector<uint8_t> enc;
                int rc = zlaf::v6::encode_chunk(item.pcm.data(), item.pcm.size(), copts, enc, opts.cancel_flag);
                if (rc != ZLAF_OK) {
                    int expected = ZLAF_OK;
                    err_code.compare_exchange_strong(expected, rc);
                    q_cv_prod.notify_all();
                    q_cv_cons.notify_all();
                    o_cv.notify_all();
                    break;
                }
                const uint64_t item_comp_len = enc.size();
                DoneItem di;
                di.seq_idx = item.seq_idx;
                di.frames = item.frames;
                di.crc32 = zlaf_crc32_ieee(enc.data(), enc.size());
                di.chunk = std::move(enc);
                {
                    std::lock_guard<std::mutex> lk(o_mtx);
                    done_map[di.seq_idx] = std::move(di);
                }
                o_cv.notify_one();

                const uint64_t item_audio_us = item.sample_rate > 0
                    ? static_cast<uint64_t>(std::llround(
                        static_cast<double>(item.frames) * 1e6 / static_cast<double>(item.sample_rate)))
                    : 0;
                pcm_bytes_encoded.fetch_add(item_pcm_len, std::memory_order_relaxed);
                pcm_frames_encoded.fetch_add(item.frames, std::memory_order_relaxed);
                audio_us_encoded.fetch_add(item_audio_us, std::memory_order_relaxed);
                comp_bytes_encoded.fetch_add(item_comp_len, std::memory_order_relaxed);
                chunks_encoded.fetch_add(1, std::memory_order_relaxed);

                if (opts.event_cb || opts.progress_cb) {
                    const auto now = std::chrono::steady_clock::now();
                    std::lock_guard<std::mutex> lk(ev_mtx);
                    if (now - last_stream_emit >= std::chrono::milliseconds(60)) {
                        last_stream_emit = now;
                        const uint64_t p_done = pcm_bytes_encoded.load(std::memory_order_relaxed);
                        const uint64_t f_done = pcm_frames_encoded.load(std::memory_order_relaxed);
                        const uint64_t a_us = audio_us_encoded.load(std::memory_order_relaxed);
                        const uint64_t b_done = comp_bytes_encoded.load(std::memory_order_relaxed);
                        const size_t c_done = chunks_encoded.load(std::memory_order_relaxed);
                        const float frac = total_chunks > 0
                            ? static_cast<float>(c_done) / static_cast<float>(total_chunks) : 1.0f;
                        zlaf_encode_progress_event_t ev{};
                        ev.phase = ZLAF_PHASE_STREAM;
                        ev.progress_01 = std::min(0.85f, 0.28f + 0.58f * frac);
                        if (ev.progress_01 < last_progress_01) ev.progress_01 = last_progress_01;
                        else last_progress_01 = ev.progress_01;
                        ev.worker_threads = workers;
                        ev.pcm_bytes_read = p_done;
                        ev.compressed_bytes_written = b_done;
                        ev.pcm_frames_done = f_done;
                        ev.compression_ratio = p_done > 0
                            ? static_cast<double>(b_done) / static_cast<double>(p_done) : 0.0;
                        const double secs = std::max(1e-6, static_cast<double>(elapsed_ms()) / 1000.0);
                        ev.throughput_mb_s = (static_cast<double>(p_done) / (1024.0 * 1024.0)) / secs;
                        const double audio_sec = static_cast<double>(a_us) / 1e6;
                        ev.realtime_x = audio_sec > 0.0 ? (audio_sec / secs) : 0.0;
                        ev.bitrate_kbps = audio_sec > 0.0
                            ? (static_cast<double>(b_done) * 8.0 / 1000.0) / audio_sec : 0.0;
                        ev.cumulative_elapsed_ms = elapsed_ms();
                        ev.struct_size = static_cast<uint32_t>(sizeof(zlaf_encode_progress_event_t));
                        copy_cstr(ev.container_version, sizeof(ev.container_version), "V8");
                        copy_cstr(ev.message, sizeof(ev.message),
                                  "Stage 3/6 Encoding ZCK v6 chunk " + std::to_string(c_done) + "/" +
                                  std::to_string(total_chunks) + "...");
                        if (opts.progress_cb) opts.progress_cb(ev.message, opts.progress_user_data);
                        if (opts.event_cb) opts.event_cb(&ev, opts.event_user_data);
                    }
                }
            }
            active_workers.fetch_sub(1);
            o_cv.notify_all();
        });
    }

    // Enqueue chunks aligned at track boundaries
    uint32_t chunk_seq = 0;
    for (auto &loaded : loaded_tracks) {
        if (err_code.load() != ZLAF_OK) break;
        if (opts.cancel_flag && *opts.cancel_flag) {
            int expected = ZLAF_OK;
            err_code.compare_exchange_strong(expected, ZLAF_ERR_CANCELLED);
            break;
        }
        const size_t t_fb = static_cast<size_t>(loaded.channels) * (loaded.bit_depth / 8);
        const uint64_t track_frames = (t_fb > 0) ? (loaded.pcm.size() / t_fb) : 0;
        uint64_t offset = 0;
        while (offset < track_frames) {
            const uint32_t take = static_cast<uint32_t>(std::min<uint64_t>(chunk_frames, track_frames - offset));
            WorkItem wi;
            wi.seq_idx = chunk_seq++;
            wi.frames = take;
            wi.sample_rate = loaded.sample_rate;
            wi.channels = static_cast<uint8_t>(loaded.channels);
            wi.bit_depth = static_cast<uint8_t>(loaded.bit_depth);
            const size_t b0 = static_cast<size_t>(offset) * t_fb;
            const size_t bl = static_cast<size_t>(take) * t_fb;
            wi.pcm.assign(loaded.pcm.data() + b0, loaded.pcm.data() + b0 + bl);
            offset += take;

            {
                std::unique_lock<std::mutex> lk(q_mtx);
                q_cv_prod.wait(lk, [&]() {
                    return work_q.size() < max_queue || err_code.load() != ZLAF_OK;
                });
                if (err_code.load() != ZLAF_OK) break;
                work_q.push_back(std::move(wi));
                q_cv_cons.notify_one();
            }
            drain_ordered(false);
        }
        loaded.pcm.clear();
        loaded.pcm.shrink_to_fit();
    }

    {
        std::lock_guard<std::mutex> lk(q_mtx);
        prod_done = true;
    }
    q_cv_cons.notify_all();
    drain_ordered(true);
    pool.clear(); // joins all std::jthreads

    if (err_code.load() != ZLAF_OK) {
        copy_cstr(err_out, err_cap, stage1_err.empty() ? zlaf_status_message(err_code.load()) : stage1_err);
        return err_code.load();
    }

    // Unconditional final Stage 3/6 STREAM summary
    {
        zlaf_encode_progress_event_t ev{};
        ev.phase = ZLAF_PHASE_STREAM;
        ev.progress_01 = 0.86f;
        ev.worker_threads = workers;
        ev.pcm_frames_done = total_samples;
        ev.pcm_bytes_read = total_pcm_bytes;
        ev.compressed_bytes_written = rel_offset;
        ev.compression_ratio = total_pcm_bytes > 0
            ? static_cast<double>(rel_offset) / static_cast<double>(total_pcm_bytes) : 0.0;
        const double secs = std::max(1e-6, static_cast<double>(elapsed_ms()) / 1000.0);
        ev.throughput_mb_s = (static_cast<double>(total_pcm_bytes) / (1024.0 * 1024.0)) / secs;
        ev.realtime_x = total_audio_sec > 0.0 ? (total_audio_sec / secs) : 0.0;
        ev.bitrate_kbps = total_audio_sec > 0.0
            ? (static_cast<double>(rel_offset) * 8.0 / 1000.0) / total_audio_sec : 0.0;
        copy_cstr(ev.container_version, sizeof(ev.container_version), "V8");
        copy_cstr(ev.message, sizeof(ev.message),
                  "Stage 3/6 Encoded " + std::to_string(chunk_table.size()) + "/" +
                  std::to_string(chunk_table.size()) + " ZCK v6 chunks");
        emit_pack(ev);
    }

    // Stage 5: Validate seek table entries and assemble manifest
    for (const auto &e : chunk_table) {
        if (e.compressed_bytes == 0) {
            copy_cstr(err_out, err_cap, "Internal error: zero-length encoded chunk in seek table");
            return ZLAF_ERR_CORRUPT;
        }
    }
    {
        zlaf_encode_progress_event_t ev{};
        ev.phase = ZLAF_PHASE_VERIFY;
        ev.progress_01 = 0.93f;
        ev.pcm_frames_done = total_samples;
        ev.pcm_bytes_read = total_pcm_bytes;
        ev.compressed_bytes_written = rel_offset;
        ev.compression_ratio = total_pcm_bytes > 0
            ? static_cast<double>(rel_offset) / static_cast<double>(total_pcm_bytes) : 0.0;
        copy_cstr(ev.container_version, sizeof(ev.container_version), "V8");
        copy_cstr(ev.message, sizeof(ev.message),
                  "Stage 5/6 Assembling seek table, JSON manifest & verifying IEEE CRC-32 (" +
                  std::to_string(chunk_table.size()) + " chunks)...");
        emit_pack(ev);
    }

    const bool is_album = (out_tracks.size() > 1);
    const uint16_t flags = static_cast<uint16_t>(
        ZLAF_V6_FLAG_CHUNK_ALIGNED_TRACKS |
        (is_album ? ZLAF_V6_FLAG_ALBUM_CONTAINER : 0u) |
        (is_heterogeneous ? ZLAF_V6_FLAG_HETEROGENEOUS_TRACKS : 0u));

    const auto manifest_val = build_manifest_json(
        is_album,
        opts.profile_name ? opts.profile_name : "",
        sample_rate, channels, bit_depth, total_samples,
        am, art_dedup.blobs(), out_tracks,
        pcm_sha_hex);
    const std::string manifest_str = zlaf::json::serialize(manifest_val, true);

    std::string werr;
    int rc = write_v6_container_file(
        zlaf::path_from_utf8(utf8_out_path),
        flags, all_chunks, chunk_table, art_dedup.blobs(), manifest_str, opts.overwrite != 0, werr);
    if (rc != ZLAF_OK) {
        copy_cstr(err_out, err_cap, werr);
        return rc;
    }

    // Stage 6: Publish confirmation
    {
        zlaf_encode_progress_event_t ev{};
        ev.phase = ZLAF_PHASE_PUBLISH;
        ev.progress_01 = 1.00f;
        ev.temp_flush_ok = 1;
        ev.atomic_rename_ok = 1;
        ev.pcm_frames_done = total_samples;
        ev.pcm_bytes_read = total_pcm_bytes;
        ev.compressed_bytes_written = rel_offset;
        ev.compression_ratio = total_pcm_bytes > 0
            ? static_cast<double>(rel_offset) / static_cast<double>(total_pcm_bytes) : 0.0;
        const double secs = std::max(1e-6, static_cast<double>(elapsed_ms()) / 1000.0);
        ev.throughput_mb_s = (static_cast<double>(total_pcm_bytes) / (1024.0 * 1024.0)) / secs;
        ev.realtime_x = total_audio_sec > 0.0 ? (total_audio_sec / secs) : 0.0;
        ev.bitrate_kbps = total_audio_sec > 0.0
            ? (static_cast<double>(rel_offset) * 8.0 / 1000.0) / total_audio_sec : 0.0;
        copy_cstr(ev.container_version, sizeof(ev.container_version), "V8");
        copy_cstr(ev.message, sizeof(ev.message), "Stage 6/6 Published 7ZLAF v6 container");
        emit_pack(ev);
    }
    return ZLAF_OK;
}

ZLAF_API int zlaf_album_merge_fast(
    const char *const *input_7zlaf_paths,
    size_t input_count,
    const char *utf8_out_path,
    const zlaf_album_metadata_t *album_meta,
    int overwrite,
    volatile int *cancel_flag,
    char *err_out,
    size_t err_cap
) {
    if (!input_7zlaf_paths || input_count == 0 || !utf8_out_path) {
        copy_cstr(err_out, err_cap, "Invalid merge arguments");
        return ZLAF_ERR_INVALID_ARG;
    }

    uint32_t sample_rate = 0;
    uint16_t channels = 0;
    uint16_t bit_depth = 0;
    uint64_t total_samples = 0;
    uint64_t rel_offset = 0;
    uint32_t chunk_seq = 0;
    bool has_v5_frames = false;
    bool is_heterogeneous = false;

    std::vector<std::vector<uint8_t>> all_chunks;
    std::vector<ChunkTableEntry> chunk_table;
    ArtworkDeduplicator art_dedup;
    std::vector<zlaf_album_track_info_t> out_tracks;
    zlaf_album_metadata_t am{};
    if (album_meta) am = *album_meta;

    for (size_t i = 0; i < input_count; ++i) {
        if (cancel_flag && *cancel_flag) return ZLAF_ERR_CANCELLED;
        if (!input_7zlaf_paths[i]) continue;
        const auto in_path = zlaf::path_from_utf8(input_7zlaf_paths[i]);
        std::vector<uint8_t> raw;
        if (!zlaf::read_file_bytes(in_path, raw)) {
            copy_cstr(err_out, err_cap, std::string("Failed reading ") + input_7zlaf_paths[i]);
            return ZLAF_ERR_IO;
        }
        /* Phase 2 lead fix: a v8 SINGLE-track frame (v5-identical 40-byte
         * header, but files easily exceed 64 bytes) must fall through to the
         * verbatim-wrap branch below, not be probed as an album container
         * (header-CRC mismatch). Album branch = v6 magic, or v8 magic with
         * the album layout. */
        if (raw.size() >= ZLAF_V6_HEADER_SIZE &&
            (is_v6_magic(raw.data()) ||
             (is_v8_magic(raw.data()) && !is_v8_single_magic(raw.data(), raw.size())))) {
            V6Header hdr;
            if (!decode_header(raw.data(), raw.size(), hdr)) {
                copy_cstr(err_out, err_cap, "Input V6 header CRC-32 mismatch");
                return ZLAF_ERR_CORRUPT;
            }
            std::string err;
            if (!validate_header_bounds(hdr, raw.size(), err)) {
                copy_cstr(err_out, err_cap, err);
                return ZLAF_ERR_CORRUPT;
            }
            if (hdr.flags & ZLAF_V6_FLAG_V5_TRACK_FRAMES) has_v5_frames = true;

            std::string man_s(reinterpret_cast<const char *>(raw.data() + hdr.manifest_offset), static_cast<size_t>(hdr.manifest_length));
            zlaf::json::Value root;
            if (!zlaf::json::parse(man_s, root, err) || !zlaf::json::validate_album_manifest(root, err)) {
                copy_cstr(err_out, err_cap, err);
                return ZLAF_ERR_CORRUPT;
            }
            uint64_t sr = 0, ch = 0, bd = 0;
            root.find("audio")->find("sample_rate")->as_uint64(sr);
            root.find("audio")->find("channels")->as_uint64(ch);
            root.find("audio")->find("bit_depth")->as_uint64(bd);
            if (!is_valid_audio_format(static_cast<uint32_t>(sr), static_cast<uint16_t>(ch), static_cast<uint16_t>(bd))) {
                copy_cstr(err_out, err_cap, "Invalid audio format in merged v6 input");
                return ZLAF_ERR_INVALID_ARG;
            }
            if (sample_rate == 0) {
                sample_rate = static_cast<uint32_t>(sr);
                channels = static_cast<uint16_t>(ch);
                bit_depth = static_cast<uint16_t>(bd);
            }

            std::vector<zlaf_album_track_info_t> in_tracks;
            std::vector<zlaf_album_artwork_info_t> in_arts;
            populate_tracks_and_art_from_json(root, in_tracks, in_arts);
            std::map<std::string, std::string> art_remap;
            for (const auto &a : in_arts) {
                const uint64_t abs_off = hdr.artwork_offset + a.byte_offset;
                /* Subtraction form (skip-on-fail preserved): the addition form
                 * wrapped in u64 for a crafted manifest byte_offset near 2^64. */
                if (abs_off <= hdr.manifest_offset && a.byte_length <= hdr.manifest_offset - abs_off) {
                    art_remap[a.id] = art_dedup.add_or_reuse(
                        raw.data() + abs_off, static_cast<size_t>(a.byte_length), a.mime, a.role);
                }
            }

            const uint32_t chunk_base = chunk_seq;
            for (uint32_t c = 0; c < hdr.chunk_count; ++c) {
                ChunkTableEntry e = decode_chunk_entry(raw.data() + hdr.chunk_table_offset + static_cast<size_t>(c) * ZLAF_V6_CHUNK_ENTRY_SIZE);
                const uint64_t abs_off = hdr.audio_offset + e.relative_offset;
                /* Subtraction form (as at zlaf_album_get_chunks_file / verify_file /
                 * zlaf_decode_to_pcm_buffer): the addition form wraps in u64 for a
                 * crafted relative_offset near 2^64 and admitted OOB iterators. */
                if (abs_off > hdr.chunk_table_offset || e.compressed_bytes > hdr.chunk_table_offset - abs_off) {
                    copy_cstr(err_out, err_cap, "Input V6 chunk out of bounds");
                    return ZLAF_ERR_CORRUPT;
                }
                std::vector<uint8_t> cdata(raw.begin() + static_cast<std::ptrdiff_t>(abs_off),
                                           raw.begin() + static_cast<std::ptrdiff_t>(abs_off + e.compressed_bytes));
                e.relative_offset = rel_offset;
                rel_offset += cdata.size();
                chunk_table.push_back(e);
                all_chunks.push_back(std::move(cdata));
                ++chunk_seq;
            }

            for (auto t : in_tracks) {
                uint32_t tsr = 0;
                uint16_t tch = 0, tbd = 0;
                resolve_track_format(t, static_cast<uint32_t>(sr), static_cast<uint16_t>(ch), static_cast<uint16_t>(bd), tsr, tch, tbd);
                if (!is_valid_audio_format(tsr, tch, tbd)) {
                    copy_cstr(err_out, err_cap, "Invalid per-track audio format in merged v6 input");
                    return ZLAF_ERR_INVALID_ARG;
                }
                t.sample_rate = tsr;
                t.channels = tch;
                t.bit_depth = tbd;
                if (tsr != sample_rate || tch != channels || tbd != bit_depth) {
                    is_heterogeneous = true;
                }
                const uint64_t dur = t.end_sample - t.start_sample;
                t.index = static_cast<uint32_t>(out_tracks.size() + 1);
                t.start_sample = total_samples;
                t.end_sample = total_samples + dur;
                t.first_chunk_index += chunk_base;
                total_samples += dur;
                if (t.art_id[0] && art_remap.count(t.art_id)) {
                    copy_cstr(t.art_id, sizeof(t.art_id), art_remap[t.art_id]);
                }
                out_tracks.push_back(t);
            }
        } else if (raw.size() >= 40 && (std::memcmp(raw.data(), kV5Magic, 6) == 0 ||
                                        is_v8_single_magic(raw.data(), raw.size()))) {
            // Wrap standalone 7ZLAF\x05 frame verbatim with ZERO re-encode!
            has_v5_frames = true;
            zlaf_probe_info_t pi{};
            int prc = zlaf_probe_buffer(raw.data(), raw.size(), 1, &pi);
            if (prc != ZLAF_OK) {
                copy_cstr(err_out, err_cap, "Failed probing input 7ZLAF v5 file");
                return prc;
            }
            const uint16_t bd = static_cast<uint16_t>(pi.sample_width * 8);
            if (!is_valid_audio_format(pi.sample_rate, pi.channels, bd)) {
                zlaf_free_probe_info(&pi);
                copy_cstr(err_out, err_cap, "Invalid audio format in merged v5 input");
                return ZLAF_ERR_INVALID_ARG;
            }
            if (sample_rate == 0) {
                sample_rate = pi.sample_rate;
                channels = pi.channels;
                bit_depth = bd;
            } else if (sample_rate != pi.sample_rate || channels != pi.channels || bit_depth != bd) {
                is_heterogeneous = true;
            }

            zlaf_album_track_info_t t{};
            t.index = static_cast<uint32_t>(out_tracks.size() + 1);
            t.sample_rate = pi.sample_rate;
            t.channels = pi.channels;
            t.bit_depth = bd;
            copy_cstr(t.title, sizeof(t.title), zlaf::path_to_utf8(in_path.stem()));
            if (pi.tags_json && pi.tags_json_len > 0) {
                zlaf::TagMap tm;
                if (zlaf::parse_flat_json_object(std::string_view(pi.tags_json, pi.tags_json_len), tm)) {
                    if (tm.count("title")) copy_cstr(t.title, sizeof(t.title), tm["title"]);
                    if (tm.count("artist")) copy_cstr(t.artist, sizeof(t.artist), tm["artist"]);
                    if (!am.album[0] && tm.count("album")) copy_cstr(am.album, sizeof(am.album), tm["album"]);
                    if (!am.genre[0] && tm.count("genre")) copy_cstr(am.genre, sizeof(am.genre), tm["genre"]);
                    if (!am.release_date[0] && tm.count("year")) copy_cstr(am.release_date, sizeof(am.release_date), tm["year"]);
                }
            }
            if (pi.artwork_data && pi.artwork_len > 0) {
                // pi.artwork_data is already decoded from 7ZART to raw PNG/JPEG/WebP!
                std::string aid = art_dedup.add_or_reuse(pi.artwork_data, pi.artwork_len, pi.artwork_mime, "front_cover");
                copy_cstr(t.art_id, sizeof(t.art_id), aid);
            }

            t.start_sample = total_samples;
            t.end_sample = total_samples + pi.num_frames;
            t.first_chunk_index = chunk_seq;
            t.chunk_sample_offset = 0;
            total_samples += pi.num_frames;

            ChunkTableEntry e;
            e.relative_offset = rel_offset;
            e.compressed_bytes = static_cast<uint32_t>(raw.size());
            e.frame_count = static_cast<uint32_t>(pi.num_frames);
            e.chunk_crc32 = zlaf_crc32_ieee(raw.data(), raw.size());
            rel_offset += raw.size();
            chunk_table.push_back(e);
            all_chunks.push_back(std::move(raw));
            ++chunk_seq;

            out_tracks.push_back(t);
            zlaf_free_probe_info(&pi);
        } else {
            copy_cstr(err_out, err_cap, std::string("Unsupported input format for fast merge: ") + input_7zlaf_paths[i]);
            return ZLAF_ERR_UNSUPPORTED;
        }
    }

    const bool is_album = (out_tracks.size() > 1);
    const uint16_t flags = static_cast<uint16_t>(
        ZLAF_V6_FLAG_CHUNK_ALIGNED_TRACKS |
        (is_album ? ZLAF_V6_FLAG_ALBUM_CONTAINER : 0u) |
        (has_v5_frames ? ZLAF_V6_FLAG_V5_TRACK_FRAMES : 0u) |
        (is_heterogeneous ? ZLAF_V6_FLAG_HETEROGENEOUS_TRACKS : 0u));

    const auto manifest_val = build_manifest_json(
        is_album, "fast-merge", sample_rate, channels, bit_depth, total_samples,
        am, art_dedup.blobs(), out_tracks);
    const std::string manifest_str = zlaf::json::serialize(manifest_val, true);

    std::string werr;
    int rc = write_v6_container_file(
        zlaf::path_from_utf8(utf8_out_path),
        flags, all_chunks, chunk_table, art_dedup.blobs(), manifest_str, overwrite != 0, werr);
    if (rc != ZLAF_OK) copy_cstr(err_out, err_cap, werr);
    return rc;
}

ZLAF_API int zlaf_album_unpack_fast(
    const char *utf8_in_album_path,
    const char *utf8_out_dir,
    const zlaf_album_unpack_options_t *options,
    uint32_t *out_tracks_written,
    char *err_out,
    size_t err_cap
) {
    if (out_tracks_written) *out_tracks_written = 0;
    if (!utf8_in_album_path || !utf8_out_dir) {
        copy_cstr(err_out, err_cap, "Invalid unpack arguments");
        return ZLAF_ERR_INVALID_ARG;
    }
    if (zlaf_v7_is_file(utf8_in_album_path)) {
        return zlaf_v7_unpack_fast(utf8_in_album_path, utf8_out_dir, options, out_tracks_written, err_out, err_cap);
    }
    zlaf_album_unpack_options_t opts{};
    if (options) opts = *options;
    else { opts.overwrite = 1; opts.verify_crc = 1; }

    const auto in_path = zlaf::path_from_utf8(utf8_in_album_path);
    const auto out_dir = zlaf::path_from_utf8(utf8_out_dir);
    std::error_code ec;
    std::filesystem::create_directories(out_dir, ec);
    const uint64_t fsz = std::filesystem::file_size(in_path, ec);
    if (ec) { copy_cstr(err_out, err_cap, "Album file not found"); return ZLAF_ERR_IO; }

    std::ifstream f(in_path, std::ios::binary);
    if (!f) { copy_cstr(err_out, err_cap, "Failed opening album file"); return ZLAF_ERR_IO; }

    V6Header hdr;
    std::vector<ChunkTableEntry> table;
    std::string man_s, err;
    zlaf::json::Value root;
    int rc = read_v6_metadata_from_stream(f, fsz, hdr, table, man_s, root, err);
    if (rc != ZLAF_OK) { copy_cstr(err_out, err_cap, err); return rc; }

    uint64_t sr = 0, ch = 0, bd = 0;
    root.find("audio")->find("sample_rate")->as_uint64(sr);
    root.find("audio")->find("channels")->as_uint64(ch);
    root.find("audio")->find("bit_depth")->as_uint64(bd);

    zlaf_album_metadata_t am{};
    populate_album_meta_from_json(root, am);
    std::vector<zlaf_album_track_info_t> tracks;
    std::vector<zlaf_album_artwork_info_t> arts;
    populate_tracks_and_art_from_json(root, tracks, arts);

    uint32_t written = 0;
    for (size_t i = 0; i < tracks.size(); ++i) {
        if (opts.cancel_flag && *opts.cancel_flag) return ZLAF_ERR_CANCELLED;
        if (opts.progress_cb) {
            const std::string msg = "Unpacking track " + std::to_string(i + 1) + "/" +
                                    std::to_string(tracks.size()) + " (zero-reencode)...";
            opts.progress_cb(msg.c_str(), opts.progress_user_data);
        }
        const auto &t = tracks[i];
        const uint32_t c_start = t.first_chunk_index;
        const uint32_t c_end = (i + 1 < tracks.size())
            ? tracks[i + 1].first_chunk_index
            : static_cast<uint32_t>(table.size());
        if (c_start >= table.size() || c_end > table.size() || c_end <= c_start) {
            copy_cstr(err_out, err_cap, "Invalid track chunk range");
            return ZLAF_ERR_CORRUPT;
        }

        char safe_title[256]{};
        zlaf_sanitize_path_component(t.title[0] ? t.title : "Track", safe_title, sizeof(safe_title));
        char fname[320];
        std::snprintf(fname, sizeof(fname), "%02u - %s.7zlaf", t.index, safe_title[0] ? safe_title : "Track");
        const auto dst_path = out_dir / zlaf::path_from_utf8(fname);

        std::vector<std::vector<uint8_t>> tchunks;
        std::vector<ChunkTableEntry> ttable;
        uint64_t trel = 0;
        for (uint32_t ci = c_start; ci < c_end; ++ci) {
            const auto &e = table[ci];
            std::vector<uint8_t> cbuf(e.compressed_bytes);
            f.seekg(static_cast<std::streamoff>(hdr.audio_offset + e.relative_offset), std::ios::beg);
            f.read(reinterpret_cast<char *>(cbuf.data()), static_cast<std::streamsize>(e.compressed_bytes));
            if (!f || static_cast<uint32_t>(f.gcount()) != e.compressed_bytes) {
                copy_cstr(err_out, err_cap, "Failed reading chunk during unpack");
                return ZLAF_ERR_IO;
            }
            if (opts.verify_crc && zlaf_crc32_ieee(cbuf.data(), cbuf.size()) != e.chunk_crc32) {
                copy_cstr(err_out, err_cap, "Chunk CRC-32 mismatch during unpack");
                return ZLAF_ERR_VERIFY_FAILED;
            }
            ChunkTableEntry ne = e;
            ne.relative_offset = trel;
            trel += cbuf.size();
            ttable.push_back(ne);
            tchunks.push_back(std::move(cbuf));
        }

        // Case A: single wrapped 7ZLAF\x05 frame -> write verbatim!
        if (tchunks.size() == 1 && tchunks[0].size() >= 6 &&
            (std::memcmp(tchunks[0].data(), kV5Magic, 6) == 0 ||
             is_v8_single_magic(tchunks[0].data(), tchunks[0].size()))) {
            int io_err = ZLAF_OK;
            if (!zlaf::write_file_bytes_atomic(dst_path, tchunks[0].data(), tchunks[0].size(), opts.overwrite != 0, io_err)) {
                copy_cstr(err_out, err_cap, zlaf_status_message(io_err));
                return io_err;
            }
            ++written;
            continue;
        }

        // Case B: V6 chunks -> wrap into standalone single-track 7ZLAF\x06 container (zero re-encode!)
        ArtworkDeduplicator ad;
        zlaf_album_track_info_t ot = t;
        const uint64_t dur = t.end_sample - t.start_sample;
        ot.start_sample = 0;
        ot.end_sample = dur;
        ot.first_chunk_index = 0;
        ot.chunk_sample_offset = 0;
        if (t.art_id[0]) {
            const uint64_t art_span = hdr.manifest_offset - hdr.artwork_offset;
            for (const auto &a : arts) {
                if (std::strcmp(a.id, t.art_id) == 0) {
                    /* Section-bounds check (subtraction form) BEFORE the allocation:
                     * a crafted byte_length must fail as CORRUPT, not force a huge
                     * allocation; short read is an error, not a zero-filled blob. */
                    if (a.byte_offset > art_span || a.byte_length > art_span - a.byte_offset) {
                        copy_cstr(err_out, err_cap, "Artwork blob out of bounds");
                        return ZLAF_ERR_CORRUPT;
                    }
                    std::vector<uint8_t> ab(static_cast<size_t>(a.byte_length));
                    f.seekg(static_cast<std::streamoff>(hdr.artwork_offset + a.byte_offset), std::ios::beg);
                    f.read(reinterpret_cast<char *>(ab.data()), static_cast<std::streamsize>(ab.size()));
                    if (!f || static_cast<uint64_t>(f.gcount()) != a.byte_length) {
                        copy_cstr(err_out, err_cap, "Failed reading artwork blob");
                        return ZLAF_ERR_IO;
                    }
                    std::string nid = ad.add_or_reuse(ab.data(), ab.size(), a.mime, a.role, a.id);
                    copy_cstr(ot.art_id, sizeof(ot.art_id), nid);
                    break;
                }
            }
        }
        uint32_t tsr = 0;
        uint16_t tch = 0, tbd = 0;
        resolve_track_format(ot, static_cast<uint32_t>(sr), static_cast<uint16_t>(ch), static_cast<uint16_t>(bd), tsr, tch, tbd);
        ot.sample_rate = tsr;
        ot.channels = tch;
        ot.bit_depth = tbd;
        const auto mval = build_manifest_json(
            false, "fast-unpack", tsr, tch, tbd, dur, am, ad.blobs(), {ot});
        const std::string ms = zlaf::json::serialize(mval, true);
        std::string werr;
        rc = write_v6_container_file(
            dst_path, ZLAF_V6_FLAG_CHUNK_ALIGNED_TRACKS, tchunks, ttable, ad.blobs(), ms, opts.overwrite != 0, werr);
        if (rc != ZLAF_OK) { copy_cstr(err_out, err_cap, werr); return rc; }
        ++written;
    }

    if (opts.progress_cb) {
        const std::string msg = "Unpacked " + std::to_string(written) + " track(s) (zero-reencode)";
        opts.progress_cb(msg.c_str(), opts.progress_user_data);
    }
    if (out_tracks_written) *out_tracks_written = written;
    return ZLAF_OK;
}

ZLAF_API int zlaf_album_export_wav(
    const char *utf8_in_album_path,
    const char *utf8_out_path_or_dir,
    const zlaf_album_export_options_t *options,
    char *err_out,
    size_t err_cap
) {
    if (!utf8_in_album_path || !utf8_out_path_or_dir) return ZLAF_ERR_INVALID_ARG;
    zlaf_album_export_options_t opts{};
    if (options) opts = *options;
    else opts.overwrite = 1;

    zlaf_album_track_info_t *tracks = nullptr;
    uint32_t tcnt = 0;
    zlaf_album_metadata_t am{};
    int rc = zlaf_album_get_tracks_file(utf8_in_album_path, &tracks, &tcnt, nullptr, nullptr, &am, err_out, err_cap);
    if (rc != ZLAF_OK) return rc;

    zlaf_album_reader_t *reader = nullptr;
    rc = zlaf_album_open(utf8_in_album_path, &reader, err_out, err_cap);
    if (rc != ZLAF_OK) { std::free(tracks); return rc; }

    const std::filesystem::path out_base = zlaf::path_from_utf8(utf8_out_path_or_dir);
    std::error_code ec;

    if (opts.split_tracks) {
        std::filesystem::create_directories(out_base, ec);
        std::filesystem::path last_dst; /* DEF-06: partial-track cleanup target */
        for (uint32_t i = 0; i < tcnt; ++i) {
            if (opts.cancel_flag && *opts.cancel_flag) { rc = ZLAF_ERR_CANCELLED; break; }
            const auto &t = tracks[i];
            uint32_t tsr = 0;
            uint16_t tch = 0, tbd = 0;
            resolve_track_format(t, reader->sample_rate, reader->channels, reader->bit_depth, tsr, tch, tbd);
            const uint16_t tsw = tbd / 8;
            const size_t tfb = static_cast<size_t>(tch) * tsw;
            const uint64_t dur = t.end_sample - t.start_sample;
            char safe_title[256]{};
            zlaf_sanitize_path_component(t.title[0] ? t.title : "Track", safe_title, sizeof(safe_title));
            char fname[320];
            std::snprintf(fname, sizeof(fname), "%02u - %s.wav", t.index, safe_title[0] ? safe_title : "Track");
            const auto dst = out_base / zlaf::path_from_utf8(fname);
            last_dst = dst;
            /* DEF-03: honour opts.overwrite for each split-track destination. */
            if (!opts.overwrite && std::filesystem::exists(dst, ec)) {
                char msg[384];
                std::snprintf(msg, sizeof(msg),
                              "Destination file '%s' already exists (use -f/--overwrite)",
                              zlaf::path_to_utf8(dst.filename()).c_str());
                copy_cstr(err_out, err_cap, msg);
                zlaf_album_close(reader);
                std::free(tracks);
                return ZLAF_ERR_FILE_EXISTS;
            }

            std::vector<uint8_t> pcm(static_cast<size_t>(dur) * tfb);
            zlaf_album_reader_seek(reader, t.start_sample);
            uint64_t off = 0;
            while (off < dur) {
                if (opts.cancel_flag && *opts.cancel_flag) { rc = ZLAF_ERR_CANCELLED; break; }
                const uint32_t ask = static_cast<uint32_t>(std::min<uint64_t>(65536, dur - off));
                uint32_t got = 0;
                rc = zlaf_album_reader_read(reader, pcm.data() + off * tfb, ask, &got);
                if (rc != ZLAF_OK) break;
                if (got == 0) break;
                off += got;
            }
            if (rc != ZLAF_OK) break;
            rc = zlaf::write_riff_wav_pcm(dst, tch, tsw, tsr, pcm.data(), static_cast<size_t>(off) * tfb, opts.force_rf64 != 0);
            if (rc != ZLAF_OK) break;
        }
        /* DEF-06: remove the partial track file left by a failed split export. */
        if (rc != ZLAF_OK && !last_dst.empty()) {
            std::filesystem::remove(last_dst, ec);
        }
    } else {
        /* DEF-03: honour opts.overwrite for the monolithic WAV destination. */
        if (!opts.overwrite && std::filesystem::exists(out_base, ec)) {
            copy_cstr(err_out, err_cap, "Destination file already exists (use -f/--overwrite)");
            zlaf_album_close(reader);
            std::free(tracks);
            return ZLAF_ERR_FILE_EXISTS;
        }
        for (uint32_t i = 0; i < tcnt; ++i) {
            const auto &t = tracks[i];
            uint32_t tsr = 0;
            uint16_t tch = 0, tbd = 0;
            resolve_track_format(t, reader->sample_rate, reader->channels, reader->bit_depth, tsr, tch, tbd);
            if (tsr != reader->sample_rate || tch != reader->channels || tbd != reader->bit_depth) {
                char msg[320];
                std::snprintf(
                    msg, sizeof(msg),
                    "Cannot export heterogeneous-track container as a single monolithic WAV/CUE: "
                    "track %u (%s) is %u Hz / %u-bit / %u ch (container default is %u Hz / %u-bit / %u ch). "
                    "Use split-track WAV export (--split) to preserve each track losslessly.",
                    t.index, t.title[0] ? t.title : "Track",
                    tsr, tbd, tch,
                    reader->sample_rate, reader->bit_depth, reader->channels);
                copy_cstr(err_out, err_cap, msg);
                zlaf_album_close(reader);
                std::free(tracks);
                return ZLAF_ERR_INVALID_ARG;
            }
        }
        const uint16_t sw = reader->bit_depth / 8;
        const size_t fb = static_cast<size_t>(reader->channels) * sw;
        const uint64_t total_bytes = reader->total_samples * fb;
        uint8_t hdr_buf[80]{};
        size_t hdr_len = 0;
        rc = zlaf::write_wav_or_rf64_header(hdr_buf, sizeof(hdr_buf), hdr_len,
                                            reader->channels, sw, reader->sample_rate, total_bytes, opts.force_rf64 != 0);
        if (rc == ZLAF_OK) {
            std::ofstream ofs(out_base, std::ios::binary | std::ios::trunc);
            if (!ofs) { rc = ZLAF_ERR_IO; }
            else {
                ofs.write(reinterpret_cast<const char *>(hdr_buf), static_cast<std::streamsize>(hdr_len));
                zlaf_album_reader_seek(reader, 0);
                std::vector<uint8_t> buf(65536 * fb);
                uint64_t rem = reader->total_samples;
                while (rem > 0) {
                    if (opts.cancel_flag && *opts.cancel_flag) { rc = ZLAF_ERR_CANCELLED; break; }
                    const uint32_t ask = static_cast<uint32_t>(std::min<uint64_t>(65536, rem));
                    uint32_t got = 0;
                    rc = zlaf_album_reader_read(reader, buf.data(), ask, &got);
                    if (rc != ZLAF_OK || got == 0) break;
                    ofs.write(reinterpret_cast<const char *>(buf.data()), static_cast<std::streamsize>(got * fb));
                    rem -= got;
                }
                if (total_bytes & 1ULL) {
                    char zero = 0;
                    ofs.write(&zero, 1);
                }
                ofs.flush();
                if (!ofs.good() && rc == ZLAF_OK) rc = ZLAF_ERR_IO;
            }
        }
        /* DEF-06: a failed monolithic decode (e.g. rc=3 SHA-256 verification
         * failure mid-stream) used to leave a 44-byte header-only WAV behind;
         * clean it up to match the single-file v8 behaviour. */
        if (rc != ZLAF_OK) {
            std::filesystem::remove(out_base, ec);
        }
        if (rc == ZLAF_OK && opts.write_cue) {
            auto cue_path = out_base;
            cue_path.replace_extension(".cue");
            std::ofstream cfs(cue_path, std::ios::binary | std::ios::trunc);
            if (cfs) {
                if (am.genre[0]) cfs << "REM GENRE \"" << am.genre << "\"\n";
                if (am.release_date[0]) cfs << "REM DATE " << am.release_date << "\n";
                if (am.has_disc_number) cfs << "REM DISCNUMBER " << am.disc_number << "\n";
                if (am.has_disc_total) cfs << "REM TOTALDISCS " << am.disc_total << "\n";
                if (am.album_artist[0]) cfs << "PERFORMER \"" << am.album_artist << "\"\n";
                if (am.album[0]) cfs << "TITLE \"" << am.album << "\"\n";
                cfs << "FILE \"" << zlaf::path_to_utf8(out_base.filename()) << "\" WAVE\n";
                for (uint32_t i = 0; i < tcnt; ++i) {
                    const auto &t = tracks[i];
                    if (t.index == 0) continue;
                    char tbuf[8];
                    std::snprintf(tbuf, sizeof(tbuf), "%02u", t.index);
                    cfs << "  TRACK " << tbuf << " AUDIO\n";
                    if (t.title[0]) cfs << "    TITLE \"" << t.title << "\"\n";
                    if (t.artist[0]) cfs << "    PERFORMER \"" << t.artist << "\"\n";
                    if (t.isrc[0]) cfs << "    ISRC " << t.isrc << "\n";
                    if (t.pregap_samples > 0 && t.start_sample >= t.pregap_samples) {
                        cfs << "    INDEX 00 " << format_cue_timestamp(t.start_sample - t.pregap_samples, reader->sample_rate) << "\n";
                    }
                    cfs << "    INDEX 01 " << format_cue_timestamp(t.start_sample, reader->sample_rate) << "\n";
                }
            }
        }
    }

    zlaf_album_close(reader);
    std::free(tracks);
    return rc;
}

ZLAF_API int zlaf_album_edit_inplace(
    const char *utf8_path,
    zlaf_album_edit_options_t *options,
    char *err_out,
    size_t err_cap
) {
    if (!utf8_path || !options) {
        copy_cstr(err_out, err_cap, "Invalid edit arguments");
        return ZLAF_ERR_INVALID_ARG;
    }
    if (zlaf_v7_is_file(utf8_path)) {
        return zlaf_v7_edit_inplace(utf8_path, options, err_out, err_cap);
    }
    const auto path = zlaf::path_from_utf8(utf8_path);
    std::error_code ec;
    const uint64_t fsz = std::filesystem::file_size(path, ec);
    if (ec) { copy_cstr(err_out, err_cap, "File not found"); return ZLAF_ERR_IO; }

    V6Header hdr;
    std::vector<ChunkTableEntry> table;
    std::string man_s, err;
    zlaf::json::Value root;
    std::vector<ArtBlobRecord> arts;
    {
        std::ifstream f(path, std::ios::binary);
        if (!f) { copy_cstr(err_out, err_cap, "Failed opening file"); return ZLAF_ERR_IO; }
        int rc = read_v6_metadata_from_stream(f, fsz, hdr, table, man_s, root, err);
        if (rc != ZLAF_OK) { copy_cstr(err_out, err_cap, err); return rc; }

        std::vector<zlaf_album_track_info_t> dummy_t;
        std::vector<zlaf_album_artwork_info_t> ai;
        populate_tracks_and_art_from_json(root, dummy_t, ai);
        const uint64_t art_span = hdr.manifest_offset - hdr.artwork_offset;
        for (const auto &a : ai) {
            /* Section-bounds check (subtraction form, as zlaf_album_extract_artwork_file)
             * BEFORE the resize: a crafted byte_length must fail as CORRUPT, not force a
             * huge allocation. */
            if (a.byte_offset > art_span || a.byte_length > art_span - a.byte_offset) {
                copy_cstr(err_out, err_cap, "Artwork blob out of bounds");
                return ZLAF_ERR_CORRUPT;
            }
            ArtBlobRecord rec;
            rec.id = a.id;
            rec.mime = a.mime;
            rec.role = a.role;
            rec.has_width = a.has_width != 0; rec.width = a.width;
            rec.has_height = a.has_height != 0; rec.height = a.height;
            rec.byte_offset = a.byte_offset;
            rec.byte_length = a.byte_length;
            rec.bytes.resize(static_cast<size_t>(a.byte_length));
            f.seekg(static_cast<std::streamoff>(hdr.artwork_offset + a.byte_offset), std::ios::beg);
            f.read(reinterpret_cast<char *>(rec.bytes.data()), static_cast<std::streamsize>(rec.bytes.size()));
            if (!f || static_cast<uint64_t>(f.gcount()) != a.byte_length) {
                copy_cstr(err_out, err_cap, "Failed reading artwork blob");
                return ZLAF_ERR_IO;
            }
            arts.push_back(std::move(rec));
        }
        // ifstream closed here before rewrite!
    }

    uint64_t sr = 0, ch = 0, bd = 0, ts = 0;
    root.find("audio")->find("sample_rate")->as_uint64(sr);
    root.find("audio")->find("channels")->as_uint64(ch);
    root.find("audio")->find("bit_depth")->as_uint64(bd);
    root.find("audio")->find("total_samples")->as_uint64(ts);
    std::string profile;
    if (const auto *ve = root.find("encoder"); ve && ve->find("profile") && ve->find("profile")->is_string()) {
        profile = ve->find("profile")->string_val;
    }
    /* Carry the optional v8 pcm_sha256 key through the in-place rewrite
     * (absent in legacy v6 manifests; readers tolerate absence). */
    std::string pcm_sha_carry;
    if (const auto *vps = root.find("pcm_sha256"); vps && vps->is_string()) {
        pcm_sha_carry = vps->string_val;
    }
    const bool is_album = root.find("container_mode")->string_val == "album";

    zlaf_album_metadata_t am{};
    populate_album_meta_from_json(root, am);
    std::vector<zlaf_album_track_info_t> tracks;
    std::vector<zlaf_album_artwork_info_t> unused_ai;
    populate_tracks_and_art_from_json(root, tracks, unused_ai);

    if (options->manifest_json_patch && options->manifest_json_patch[0]) {
        zlaf::json::Value patched;
        if (!zlaf::json::parse(options->manifest_json_patch, patched, err) ||
            !zlaf::json::validate_album_manifest(patched, err)) {
            copy_cstr(err_out, err_cap, err);
            return ZLAF_ERR_INVALID_ARG;
        }
        populate_album_meta_from_json(patched, am);
        populate_tracks_and_art_from_json(patched, tracks, unused_ai);
    }

    if (options->apply_album_meta && options->album_meta_override) {
        am = *options->album_meta_override;
    }
    if (options->apply_track_meta && options->track_meta_override && options->track_index >= 0) {
        for (auto &t : tracks) {
            if (static_cast<int32_t>(t.index) == options->track_index) {
                t.title[0] = '\0';
                copy_cstr(t.title, sizeof(t.title), options->track_meta_override->title);
                copy_cstr(t.artist, sizeof(t.artist), options->track_meta_override->artist);
                copy_cstr(t.isrc, sizeof(t.isrc), options->track_meta_override->isrc);
                if (options->track_meta_override->art_id[0]) {
                    copy_cstr(t.art_id, sizeof(t.art_id), options->track_meta_override->art_id);
                }
                if (options->track_meta_override->has_replaygain_track_db) {
                    t.has_replaygain_track_db = 1;
                    t.replaygain_track_db = options->track_meta_override->replaygain_track_db;
                }
                if (options->track_meta_override->has_replaygain_track_peak) {
                    t.has_replaygain_track_peak = 1;
                    t.replaygain_track_peak = options->track_meta_override->replaygain_track_peak;
                }
                break;
            }
        }
    }

    bool needs_gc = (options->force_gc != 0);
    if (options->remove_art_id && options->remove_art_id[0]) {
        needs_gc = true;
        for (auto &t : tracks) {
            if (std::strcmp(t.art_id, options->remove_art_id) == 0) t.art_id[0] = '\0';
        }
        arts.erase(std::remove_if(arts.begin(), arts.end(), [&](const ArtBlobRecord &a) {
            return a.id == options->remove_art_id;
        }), arts.end());
    }
    if (options->new_art_bytes && options->new_art_len > 0) {
        ArtBlobRecord rec;
        rec.id = (options->new_art_id && options->new_art_id[0])
            ? options->new_art_id
            : ("art_" + std::to_string(arts.size()));
        char mbuf[64]{};
        uint32_t w = 0, ht = 0;
        if (zlaf_sniff_image_info(options->new_art_bytes, options->new_art_len, mbuf, sizeof(mbuf), &w, &ht) == ZLAF_OK && mbuf[0]) {
            rec.mime = mbuf;
        } else {
            rec.mime = (options->new_art_mime && options->new_art_mime[0])
                ? options->new_art_mime
                : zlaf::detect_image_mime(options->new_art_bytes, options->new_art_len);
        }
        rec.role = (options->new_art_role && options->new_art_role[0]) ? options->new_art_role : "front_cover";
        if (w > 0) { rec.has_width = true; rec.width = w; }
        if (ht > 0) { rec.has_height = true; rec.height = ht; }
        rec.bytes.assign(options->new_art_bytes, options->new_art_bytes + options->new_art_len);
        rec.byte_length = rec.bytes.size();

        // Replace existing with same ID or append
        bool replaced = false;
        for (auto &existing : arts) {
            if (existing.id == rec.id) {
                existing = std::move(rec);
                replaced = true;
                needs_gc = true;
                break;
            }
        }
        if (!replaced) arts.push_back(std::move(rec));
    }

    if (needs_gc) {
        // Keep only artwork blobs referenced by at least one track
        std::set<std::string> live_ids;
        for (const auto &t : tracks) {
            if (t.art_id[0]) live_ids.insert(t.art_id);
        }
        arts.erase(std::remove_if(arts.begin(), arts.end(), [&](const ArtBlobRecord &a) {
            return live_ids.find(a.id) == live_ids.end();
        }), arts.end());
    }

    // Recompute artwork offsets sequentially
    uint64_t aoff = 0;
    for (auto &a : arts) {
        a.byte_offset = aoff;
        a.byte_length = a.bytes.size();
        aoff += a.byte_length;
    }

    if (has_heterogeneous_tracks(tracks, static_cast<uint32_t>(sr), static_cast<uint16_t>(ch), static_cast<uint16_t>(bd))) {
        hdr.flags |= ZLAF_V6_FLAG_HETEROGENEOUS_TRACKS;
    } else {
        hdr.flags &= static_cast<uint16_t>(~ZLAF_V6_FLAG_HETEROGENEOUS_TRACKS);
    }

    const auto new_manifest = build_manifest_json(
        is_album, profile, static_cast<uint32_t>(sr), static_cast<uint16_t>(ch),
        static_cast<uint16_t>(bd), ts, am, arts, tracks, pcm_sha_carry);
    const std::string new_man_str = zlaf::json::serialize(new_manifest, true);

    int rc = rewrite_tail_or_gc_inplace(path, hdr, table, arts, new_man_str, needs_gc, options->used_inplace_tail, err);
    if (rc != ZLAF_OK) copy_cstr(err_out, err_cap, err);
    return rc;
}

ZLAF_API int zlaf_album_rg_tag_inplace(
    const char *utf8_path,
    zlaf_album_metadata_t *out_album_rg,
    char *err_out,
    size_t err_cap
) {
    if (!utf8_path) return ZLAF_ERR_INVALID_ARG;
    zlaf_album_track_info_t *tracks = nullptr;
    uint32_t tcnt = 0;
    zlaf_album_metadata_t am{};
    int rc = zlaf_album_get_tracks_file(utf8_path, &tracks, &tcnt, nullptr, nullptr, &am, err_out, err_cap);
    if (rc != ZLAF_OK) return rc;

    zlaf_album_reader_t *reader = nullptr;
    rc = zlaf_album_open(utf8_path, &reader, err_out, err_cap);
    if (rc != ZLAF_OK) { std::free(tracks); return rc; }

    uint32_t init_sr = reader->sample_rate;
    uint16_t init_ch = reader->channels;
    if (tcnt > 0) {
        uint16_t init_bd = reader->bit_depth;
        resolve_track_format(tracks[0], reader->sample_rate, reader->channels, reader->bit_depth, init_sr, init_ch, init_bd);
    }
    zlaf::r128::Meter album_meter;
    album_meter.init(init_sr, init_ch);

    size_t max_fb = static_cast<size_t>(reader->channels) * (reader->bit_depth / 8);
    for (uint32_t i = 0; i < tcnt; ++i) {
        uint32_t tsr = 0;
        uint16_t tch = 0, tbd = 0;
        resolve_track_format(tracks[i], reader->sample_rate, reader->channels, reader->bit_depth, tsr, tch, tbd);
        max_fb = std::max(max_fb, static_cast<size_t>(tch) * (tbd / 8));
    }
    std::vector<uint8_t> chunk_buf(65536 * std::max<size_t>(1, max_fb));

    std::vector<zlaf_album_track_info_t> updated_tracks(tracks, tracks + tcnt);
    for (uint32_t i = 0; i < tcnt; ++i) {
        auto &t = updated_tracks[i];
        uint32_t tsr = 0;
        uint16_t tch = 0, tbd = 0;
        resolve_track_format(t, reader->sample_rate, reader->channels, reader->bit_depth, tsr, tch, tbd);
        zlaf::r128::Meter tm;
        tm.init(tsr, tch);
        zlaf_album_reader_seek(reader, t.start_sample);
        uint64_t rem = t.end_sample - t.start_sample;
        while (rem > 0) {
            const uint32_t ask = static_cast<uint32_t>(std::min<uint64_t>(65536, rem));
            uint32_t got = 0;
            rc = zlaf_album_reader_read(reader, chunk_buf.data(), ask, &got);
            if (rc != ZLAF_OK || got == 0) break;
            tm.feed_pcm(chunk_buf.data(), got, tbd);
            rem -= got;
        }
        const auto tr = tm.finalize();
        t.has_replaygain_track_db = 1;
        t.replaygain_track_db = tr.gain_db;
        t.has_replaygain_track_peak = 1;
        t.replaygain_track_peak = tr.true_peak_linear;
        album_meter.merge_from(tm);
    }

    zlaf_album_close(reader);
    std::free(tracks);
    if (rc != ZLAF_OK) return rc;

    const auto ar = album_meter.finalize();
    am.has_replaygain_album_db = 1;
    am.replaygain_album_db = ar.gain_db;
    am.has_replaygain_album_peak = 1;
    am.replaygain_album_peak = ar.true_peak_linear;
    if (out_album_rg) *out_album_rg = am;

    // Load current manifest + patch track & album RG in-place via Tier 1
    zlaf_album_probe_t probe{};
    rc = zlaf_album_probe_file(utf8_path, &probe, err_out, err_cap);
    if (rc != ZLAF_OK) return rc;
    zlaf::json::Value root;
    std::string err;
    zlaf::json::parse(std::string_view(probe.manifest_json, probe.manifest_json_len), root, err);
    zlaf_album_free_probe(&probe);

    if (auto *v_am = const_cast<zlaf::json::Value *>(root.find("album_metadata"))) {
        v_am->object_val["replaygain_album_db"] = zlaf::json::Value::make_double(am.replaygain_album_db);
        v_am->object_val["replaygain_album_peak"] = zlaf::json::Value::make_double(am.replaygain_album_peak);
    }
    if (auto *v_ts = const_cast<zlaf::json::Value *>(root.find("tracks"))) {
        for (size_t i = 0; i < v_ts->array_val.size() && i < updated_tracks.size(); ++i) {
            v_ts->array_val[i].object_val["replaygain_track_db"] = zlaf::json::Value::make_double(updated_tracks[i].replaygain_track_db);
            v_ts->array_val[i].object_val["replaygain_track_peak"] = zlaf::json::Value::make_double(updated_tracks[i].replaygain_track_peak);
        }
    }
    const std::string patched = zlaf::json::serialize(root, true);
    zlaf_album_edit_options_t eopts{};
    eopts.manifest_json_patch = patched.c_str();
    return zlaf_album_edit_inplace(utf8_path, &eopts, err_out, err_cap);
}

ZLAF_API int zlaf_album_rg_analyze_pcm(
    const uint8_t *pcm_interleaved,
    size_t pcm_len,
    uint32_t sample_rate,
    uint16_t channels,
    uint16_t bit_depth,
    zlaf_rg_result_t *out_result
) {
    if (!out_result) return ZLAF_ERR_INVALID_ARG;
    std::memset(out_result, 0, sizeof(*out_result));
    zlaf::r128::LoudnessResult r;
    int rc = zlaf::r128::analyze_pcm(pcm_interleaved, pcm_len, sample_rate, channels, bit_depth, r);
    if (rc != ZLAF_OK) return rc;
    out_result->integrated_lufs = r.integrated_lufs;
    out_result->gain_db = r.gain_db;
    out_result->true_peak_linear = r.true_peak_linear;
    out_result->true_peak_dbtp = r.true_peak_dbtp;
    out_result->sample_rate = r.sample_rate;
    out_result->channels = r.channels;
    out_result->total_frames = r.total_frames;
    return ZLAF_OK;
}

ZLAF_API int zlaf_album_rg_apply_limiter_f32(
    float *interleaved_samples,
    size_t frame_count,
    uint32_t sample_rate,
    uint16_t channels,
    double target_gain_db,
    double ceiling_dbtp
) {
    return zlaf::r128::apply_gain_and_limiter_f32(
        interleaved_samples, frame_count, sample_rate, channels, target_gain_db, ceiling_dbtp);
}

ZLAF_API int zlaf_album_open(
    const char *utf8_path,
    zlaf_album_reader_t **out_reader,
    char *err_out,
    size_t err_cap
) {
    if (!utf8_path || !out_reader) return ZLAF_ERR_INVALID_ARG;
    *out_reader = nullptr;

    if (zlaf_v7_is_file(utf8_path)) {
        zlaf_v7_reader_t *vr = nullptr;
        int vrc = zlaf_v7_open_file(utf8_path, 0, &vr, err_out, err_cap);
        if (vrc != ZLAF_OK) return vrc;
        auto r = std::make_unique<zlaf_album_reader_s>();
        r->v7_reader = vr;
        zlaf_v7_probe_t vp{};
        zlaf_v7_reader_get_probe(vr, &vp);
        r->sample_rate = vp.sample_rate;
        r->channels = vp.channels;
        r->bit_depth = vp.bit_depth;
        r->total_samples = vp.total_samples;
        *out_reader = r.release();
        return ZLAF_OK;
    }

    auto r = std::make_unique<zlaf_album_reader_s>();
    r->path = zlaf::path_from_utf8(utf8_path);
    std::error_code ec;
    const uint64_t fsz = std::filesystem::file_size(r->path, ec);
    if (ec) { copy_cstr(err_out, err_cap, "File not found"); return ZLAF_ERR_IO; }
    r->file.open(r->path, std::ios::binary);
    if (!r->file) { copy_cstr(err_out, err_cap, "Failed opening file"); return ZLAF_ERR_IO; }

    std::string man_s, err;
    zlaf::json::Value root;
    int rc = read_v6_metadata_from_stream(r->file, fsz, r->hdr, r->table, man_s, root, err, &r->magic_ver);
    if (rc != ZLAF_OK) { copy_cstr(err_out, err_cap, err); return rc; }

    uint64_t sr = 0, ch = 0, bd = 0, ts = 0;
    root.find("audio")->find("sample_rate")->as_uint64(sr);
    root.find("audio")->find("channels")->as_uint64(ch);
    root.find("audio")->find("bit_depth")->as_uint64(bd);
    root.find("audio")->find("total_samples")->as_uint64(ts);
    r->sample_rate = static_cast<uint32_t>(sr);
    r->channels = static_cast<uint16_t>(ch);
    r->bit_depth = static_cast<uint16_t>(bd);
    r->total_samples = ts;

    std::vector<zlaf_album_artwork_info_t> unused_arts;
    populate_tracks_and_art_from_json(root, r->tracks, unused_arts, r->sample_rate, r->channels, r->bit_depth);

    r->chunk_start_samples.resize(r->table.size());
    uint64_t acc = 0;
    for (size_t i = 0; i < r->table.size(); ++i) {
        r->chunk_start_samples[i] = acc;
        acc += r->table[i].frame_count;
    }
    *out_reader = r.release();
    return ZLAF_OK;
}

ZLAF_API void zlaf_album_close(zlaf_album_reader_t *reader) {
    if (reader && reader->v7_reader) {
        zlaf_v7_close(reader->v7_reader);
        reader->v7_reader = nullptr;
    }
    delete reader;
}

ZLAF_API int zlaf_album_reader_seek(zlaf_album_reader_t *reader, uint64_t sample_index) {
    if (!reader) return ZLAF_ERR_INVALID_ARG;
    if (reader->v7_reader) return zlaf_v7_reader_seek(reader->v7_reader, sample_index);
    reader->cur_sample = std::min(sample_index, reader->total_samples);
    return ZLAF_OK;
}

ZLAF_API int zlaf_album_reader_current_format(
    const zlaf_album_reader_t *reader,
    uint32_t *out_sample_rate,
    uint16_t *out_channels,
    uint16_t *out_bit_depth
) {
    if (!reader) return ZLAF_ERR_INVALID_ARG;
    if (reader->v7_reader) {
        return zlaf_v7_reader_current_format(reader->v7_reader, out_sample_rate, out_channels, out_bit_depth);
    }
    uint32_t sr = reader->sample_rate;
    uint16_t ch = reader->channels;
    uint16_t bd = reader->bit_depth;
    if (const auto *t = find_track_for_sample(reader, reader->cur_sample)) {
        resolve_track_format(*t, sr, ch, bd, sr, ch, bd);
    } else if (!reader->tracks.empty() && reader->cur_sample >= reader->total_samples) {
        resolve_track_format(reader->tracks.back(), sr, ch, bd, sr, ch, bd);
    }
    if (out_sample_rate) *out_sample_rate = sr;
    if (out_channels) *out_channels = ch;
    if (out_bit_depth) *out_bit_depth = bd;
    return ZLAF_OK;
}

ZLAF_API int zlaf_album_reader_read(
    zlaf_album_reader_t *reader,
    uint8_t *out_pcm,
    uint32_t max_frames,
    uint32_t *out_frames_read
) {
    if (!reader || !out_pcm || !out_frames_read) return ZLAF_ERR_INVALID_ARG;
    if (reader->v7_reader) {
        return zlaf_v7_reader_read(reader->v7_reader, out_pcm, max_frames, out_frames_read);
    }
    *out_frames_read = 0;
    if (max_frames == 0 || reader->cur_sample >= reader->total_samples) return ZLAF_OK;

    uint32_t cur_sr = 0;
    uint16_t cur_ch = 0, cur_bd = 0;
    size_t cur_fb = 0;
    uint32_t done = 0;

    while (done < max_frames && reader->cur_sample < reader->total_samples) {
        const auto *trk = find_track_for_sample(reader, reader->cur_sample);
        uint32_t trk_sr = reader->sample_rate;
        uint16_t trk_ch = reader->channels;
        uint16_t trk_bd = reader->bit_depth;
        if (trk) {
            resolve_track_format(*trk, reader->sample_rate, reader->channels, reader->bit_depth, trk_sr, trk_ch, trk_bd);
        }
        if (done > 0 && (trk_sr != cur_sr || trk_ch != cur_ch || trk_bd != cur_bd)) {
            break; // Never mix two track formats/frame strides in one read call
        }
        if (done == 0) {
            cur_sr = trk_sr;
            cur_ch = trk_ch;
            cur_bd = trk_bd;
            cur_fb = static_cast<size_t>(cur_ch) * (cur_bd / 8);
        }

        // Locate chunk containing reader->cur_sample
        auto it = std::upper_bound(reader->chunk_start_samples.begin(), reader->chunk_start_samples.end(), reader->cur_sample);
        if (it == reader->chunk_start_samples.begin()) break;
        const size_t ci = static_cast<size_t>(std::distance(reader->chunk_start_samples.begin(), it) - 1);

        if (reader->cached_chunk_idx != static_cast<int64_t>(ci)) {
            const auto &e = reader->table[ci];
            std::vector<uint8_t> cbuf(e.compressed_bytes);
            reader->file.seekg(static_cast<std::streamoff>(reader->hdr.audio_offset + e.relative_offset), std::ios::beg);
            reader->file.read(reinterpret_cast<char *>(cbuf.data()), static_cast<std::streamsize>(e.compressed_bytes));
            if (!reader->file || static_cast<uint32_t>(reader->file.gcount()) != e.compressed_bytes) {
                return ZLAF_ERR_IO;
            }
            if (zlaf_crc32_ieee(cbuf.data(), cbuf.size()) != e.chunk_crc32) {
                return ZLAF_ERR_VERIFY_FAILED;
            }
            uint32_t df = 0;
            int rc = decode_any_chunk_bytes(cbuf.data(), cbuf.size(), trk_ch, trk_bd, reader->cached_pcm, df, nullptr);
            if (rc != ZLAF_OK) return rc;
            reader->cached_chunk_idx = static_cast<int64_t>(ci);
            reader->cached_chunk_start = reader->chunk_start_samples[ci];
            reader->cached_chunk_frames = df;
        }

        const uint64_t in_chunk_off = reader->cur_sample - reader->cached_chunk_start;
        if (in_chunk_off >= reader->cached_chunk_frames) break;
        uint32_t avail = static_cast<uint32_t>(reader->cached_chunk_frames - in_chunk_off);
        if (trk && trk->end_sample > reader->cur_sample) {
            avail = std::min(avail, static_cast<uint32_t>(std::min<uint64_t>(avail, trk->end_sample - reader->cur_sample)));
        }
        const uint32_t take = std::min(avail, max_frames - done);
        std::memcpy(out_pcm + static_cast<size_t>(done) * cur_fb,
                    reader->cached_pcm.data() + static_cast<size_t>(in_chunk_off) * cur_fb,
                    static_cast<size_t>(take) * cur_fb);
        done += take;
        reader->cur_sample += take;
    }
    *out_frames_read = done;
    return ZLAF_OK;
}

ZLAF_API int zlaf_album_decode_track_to_pcm(
    const char *utf8_path,
    uint32_t track_index,
    int32_t n_threads,
    volatile int *cancel_flag,
    zlaf_decoded_audio_t *out_decoded,
    char *err_out,
    size_t err_cap
) {
    (void)n_threads;
    if (!utf8_path || !out_decoded) return ZLAF_ERR_INVALID_ARG;
    if (zlaf_v7_is_file(utf8_path)) {
        return zlaf_v7_decode_track_to_pcm(utf8_path, track_index, n_threads, cancel_flag, out_decoded, err_out, err_cap);
    }
    std::memset(out_decoded, 0, sizeof(*out_decoded));

    zlaf_album_track_info_t *tracks = nullptr;
    uint32_t tcnt = 0;
    zlaf_album_metadata_t am{};
    int rc = zlaf_album_get_tracks_file(utf8_path, &tracks, &tcnt, nullptr, nullptr, &am, err_out, err_cap);
    if (rc != ZLAF_OK) return rc;

    int found = -1;
    for (uint32_t i = 0; i < tcnt; ++i) {
        if (tracks[i].index == track_index) { found = static_cast<int>(i); break; }
    }
    if (found < 0) {
        std::free(tracks);
        copy_cstr(err_out, err_cap, "Track index not found");
        return ZLAF_ERR_INVALID_ARG;
    }
    const auto t = tracks[found];
    std::free(tracks);

    zlaf_album_reader_t *reader = nullptr;
    rc = zlaf_album_open(utf8_path, &reader, err_out, err_cap);
    if (rc != ZLAF_OK) return rc;

    uint32_t tsr = 0;
    uint16_t tch = 0, tbd = 0;
    resolve_track_format(t, reader->sample_rate, reader->channels, reader->bit_depth, tsr, tch, tbd);
    const uint64_t dur = t.end_sample - t.start_sample;
    const uint16_t sw = tbd / 8;
    const size_t fb = static_cast<size_t>(tch) * sw;
    const uint64_t total_bytes = dur * fb;
    rc = zlaf_decoder_check_ram_budget(total_bytes);
    if (rc != ZLAF_OK) {
        zlaf_album_close(reader);
        return rc;
    }

    uint8_t *buf = static_cast<uint8_t *>(std::malloc(std::max<size_t>(1, static_cast<size_t>(total_bytes))));
    if (!buf) { zlaf_album_close(reader); return ZLAF_ERR_OOM; }

    zlaf_album_reader_seek(reader, t.start_sample);
    uint64_t off = 0;
    while (off < dur) {
        if (cancel_flag && *cancel_flag) {
            std::free(buf);
            zlaf_album_close(reader);
            return ZLAF_ERR_CANCELLED;
        }
        const uint32_t ask = static_cast<uint32_t>(std::min<uint64_t>(65536, dur - off));
        uint32_t got = 0;
        rc = zlaf_album_reader_read(reader, buf + off * fb, ask, &got);
        if (rc != ZLAF_OK) {
            std::free(buf);
            zlaf_album_close(reader);
            return rc;
        }
        if (got == 0) break;
        off += got;
    }

    out_decoded->pcm_data = buf;
    out_decoded->pcm_len = static_cast<size_t>(off) * fb;
    out_decoded->info.version = reader->magic_ver; /* 6 (legacy) or 8 (v8) */
    out_decoded->info.channels = tch;
    out_decoded->info.sample_width = sw;
    out_decoded->info.sample_rate = tsr;
    out_decoded->info.num_frames = off;
    out_decoded->info.duration_sec = tsr > 0 ? (static_cast<double>(off) / static_cast<double>(tsr)) : 0.0;
    copy_cstr(out_decoded->info.encoder_generation, sizeof(out_decoded->info.encoder_generation),
              reader->magic_ver == 8 ? "V8" : "V6");
    copy_cstr(out_decoded->info.mode_label, sizeof(out_decoded->info.mode_label), "7ZLAF v6 Container");

    zlaf::TagMap tm;
    if (t.title[0]) tm["title"] = t.title;
    if (t.artist[0]) tm["artist"] = t.artist;
    if (am.album[0]) tm["album"] = am.album;
    if (am.release_date[0]) tm["date"] = am.release_date;
    if (am.genre[0]) tm["genre"] = am.genre;
    tm["tracknumber"] = std::to_string(t.index);
    std::string js = zlaf::serialize_flat_json_object(tm);
    if (!js.empty()) {
        out_decoded->info.tags_json = static_cast<char *>(std::malloc(js.size() + 1));
        if (out_decoded->info.tags_json) {
            std::memcpy(out_decoded->info.tags_json, js.data(), js.size() + 1);
            out_decoded->info.tags_json_len = js.size();
        }
    }
    if (t.art_id[0]) {
        uint8_t *ab = nullptr;
        size_t al = 0;
        char mime[64]{};
        if (zlaf_album_extract_artwork_file(utf8_path, t.art_id, &ab, &al, mime, sizeof(mime), nullptr, 0) == ZLAF_OK) {
            out_decoded->info.artwork_data = ab;
            out_decoded->info.artwork_len = al;
            copy_cstr(out_decoded->info.artwork_mime, sizeof(out_decoded->info.artwork_mime), mime);
            copy_cstr(out_decoded->info.artwork_source, sizeof(out_decoded->info.artwork_source), "Embedded 7ZLAF v6");
        }
    }

    zlaf_album_close(reader);
    auto hex = zlaf::Sha256::hex_of(out_decoded->pcm_data, out_decoded->pcm_len);
    copy_cstr(out_decoded->pcm_sha256, sizeof(out_decoded->pcm_sha256), hex);
    return ZLAF_OK;
}

} // extern "C"
