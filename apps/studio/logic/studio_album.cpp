#include "logic/studio_album.hpp"

#include "logic/studio_json.hpp"
#include "logic/studio_settings.hpp"
#include "logic/studio_track_readout.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <system_error>
#include <utility>

namespace zlaf::studio {

namespace {

const std::vector<uint8_t> kEmptyBytes{};

std::string normalize_slashes(std::string s) {
    for (char &c : s) {
        if (c == '\\') c = '/';
    }
    return s;
}

std::string clean_abs_u8(const std::filesystem::path &p) {
    std::error_code ec;
    const auto abs = std::filesystem::absolute(p, ec);
    return path_to_u8((ec ? p : abs).lexically_normal());
}

std::string extract_year_4(std::string_view date_str) {
    const std::string t = trim_ascii(date_str);
    if (t.size() >= 4 &&
        t[0] >= '0' && t[0] <= '9' &&
        t[1] >= '0' && t[1] <= '9' &&
        t[2] >= '0' && t[2] <= '9' &&
        t[3] >= '0' && t[3] <= '9') {
        return t.substr(0, 4);
    }
    return t;
}

std::optional<double> parse_rg_db_string(std::string_view raw) {
    const std::string s = trim_ascii(raw);
    if (s.empty()) return std::nullopt;
    char *ep = nullptr;
    const double v = std::strtod(s.c_str(), &ep);
    if (ep == s.c_str() || !std::isfinite(v)) return std::nullopt;
    return v;
}

std::optional<double> parse_rg_peak_string(std::string_view raw) {
    const std::string s = trim_ascii(raw);
    if (s.empty()) return std::nullopt;
    char *ep = nullptr;
    const double v = std::strtod(s.c_str(), &ep);
    if (ep == s.c_str() || !std::isfinite(v) || v <= 0.0) return std::nullopt;
    return v;
}

float read_pcm_f32(const uint8_t *p, uint16_t sw) noexcept {
    if (sw == 2) {
        const int16_t s = static_cast<int16_t>(
            static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8)
        );
        return static_cast<float>(static_cast<double>(s) / 32768.0);
    }
    if (sw == 3) {
        int32_t v = static_cast<int32_t>(
            static_cast<uint32_t>(p[0]) |
            (static_cast<uint32_t>(p[1]) << 8) |
            (static_cast<uint32_t>(p[2]) << 16)
        );
        if (v & 0x800000) v |= ~0xFFFFFF;
        return static_cast<float>(static_cast<double>(v) / 8388608.0);
    }
    if (sw == 4) {
        const int32_t v = static_cast<int32_t>(
            static_cast<uint32_t>(p[0]) |
            (static_cast<uint32_t>(p[1]) << 8) |
            (static_cast<uint32_t>(p[2]) << 16) |
            (static_cast<uint32_t>(p[3]) << 24)
        );
        return static_cast<float>(static_cast<double>(v) / 2147483648.0);
    }
    const int8_t s8 = static_cast<int8_t>(p[0]);
    return static_cast<float>(static_cast<double>(s8) / 128.0);
}

void write_pcm_f32(uint8_t *dst, uint16_t sw, float vf) noexcept {
    const double cl = std::clamp(static_cast<double>(vf), -1.0, 0.99999988);
    if (sw == 2) {
        const int32_t q = std::clamp(static_cast<int32_t>(std::lround(cl * 32768.0)), -32768, 32767);
        const uint16_t u = static_cast<uint16_t>(static_cast<int16_t>(q));
        dst[0] = static_cast<uint8_t>(u & 0xFFu);
        dst[1] = static_cast<uint8_t>((u >> 8) & 0xFFu);
    } else if (sw == 3) {
        const int32_t q = std::clamp(static_cast<int32_t>(std::lround(cl * 8388608.0)), -8388608, 8388607);
        const uint32_t u = static_cast<uint32_t>(q);
        dst[0] = static_cast<uint8_t>(u & 0xFFu);
        dst[1] = static_cast<uint8_t>((u >> 8) & 0xFFu);
        dst[2] = static_cast<uint8_t>((u >> 16) & 0xFFu);
    } else if (sw == 4) {
        const int64_t q = std::clamp<int64_t>(
            static_cast<int64_t>(std::llround(cl * 2147483648.0)), -2147483648LL, 2147483647LL
        );
        const uint32_t u = static_cast<uint32_t>(static_cast<int32_t>(q));
        dst[0] = static_cast<uint8_t>(u & 0xFFu);
        dst[1] = static_cast<uint8_t>((u >> 8) & 0xFFu);
        dst[2] = static_cast<uint8_t>((u >> 16) & 0xFFu);
        dst[3] = static_cast<uint8_t>((u >> 24) & 0xFFu);
    } else {
        const int32_t q = std::clamp(static_cast<int32_t>(std::lround(cl * 128.0)), -128, 127);
        dst[0] = static_cast<uint8_t>(static_cast<int8_t>(q));
    }
}

bool same_album_group(const QueueItem &a, const QueueItem &b) noexcept {
    if (a.unresolved || b.unresolved || a.is_cd_track || b.is_cd_track) return false;
    if (a.album_container && b.album_container) {
        return a.album_container.get() == b.album_container.get() ||
               (!a.album_container->canonical_path.empty() &&
                a.album_container->canonical_path == b.album_container->canonical_path);
    }
    if (!a.album.empty() && !b.album.empty() && ascii_iequals(a.album, b.album)) {
        std::error_code ec1, ec2;
        const auto p1 = u8_to_path(a.file_path).parent_path();
        const auto p2 = u8_to_path(b.file_path).parent_path();
        return canonical_container_key(path_to_u8(p1)) == canonical_container_key(path_to_u8(p2));
    }
    return false;
}

bool is_sequential_neighbor(const QueueItem &first, const QueueItem &second) noexcept {
    if (!same_album_group(first, second)) return false;
    if (first.track_number > 0 && second.track_number > 0) {
        return second.track_number == first.track_number + 1;
    }
    if (first.album_container && second.album_container) {
        return second.album_track_vec_index == first.album_track_vec_index + 1;
    }
    return true;
}

struct RawPlaylistRow {
    std::string relative_uri;
    std::string absolute_uri;
    bool is_album_track = false;
    int track_number = 0;
    std::string title;
    std::string artist;
    std::string album;
    double duration_sec = 0.0;
};

struct CachedContainerLoad {
    bool probed = false;
    bool is_v6 = false;
    bool corrupt = false;
    std::string error;
    std::shared_ptr<const ContainerHandle> handle;
};

bool is_regular_audio_candidate(const std::filesystem::path &p) {
    std::error_code ec;
    const auto st = std::filesystem::symlink_status(p, ec);
    if (ec || std::filesystem::is_symlink(st) || !std::filesystem::is_regular_file(st)) {
        return false;
    }
    return is_supported_audio_extension(path_to_u8(p));
}

bool verify_standalone_file_not_corrupt(const std::filesystem::path &p, std::string &err_out) {
    std::error_code ec;
    const auto fsz = std::filesystem::file_size(p, ec);
    if (ec || fsz < 12) {
        err_out = "Truncated or empty audio file";
        return false;
    }
    const std::string ext = ascii_to_lower(path_to_u8(p.extension()));
    const std::string u8 = path_to_u8(p);
    if (ext == ".7zlaf") {
        std::ifstream ifs(p, std::ios::binary);
        uint8_t magic[6]{};
        ifs.read(reinterpret_cast<char *>(magic), 6);
        if (!ifs || ifs.gcount() != 6 || std::memcmp(magic, "7ZLAF", 5) != 0) {
            err_out = "Invalid .7ZLAF header magic";
            return false;
        }
        if (magic[5] == 0x06) {
            zlaf_album_probe_t pr{};
            char perr[256]{};
            const int rc = zlaf_album_probe_file(u8.c_str(), &pr, perr, sizeof(perr));
            zlaf_album_free_probe(&pr);
            if (rc != ZLAF_OK) {
                err_out = perr[0] ? perr : "Corrupt 7ZLAF v6 container";
                return false;
            }
            return true;
        }
        if (magic[5] == 0x07) {
            /* v7 chunked container. */
            zlaf_v7_probe_t pr{};
            char perr[256]{};
            const int rc = zlaf_v7_probe_file(u8.c_str(), &pr, perr, sizeof(perr));
            zlaf_v7_free_probe(&pr);
            if (rc != ZLAF_OK) {
                err_out = perr[0] ? perr : "Corrupt 7ZLAF v7 container";
                return false;
            }
            return true;
        }
        if (magic[5] == 0x08) {
            /* Phase 2 v8: TWO layouts share the 7ZLAF\x08 magic. The album
             * layout (v6-identical 64-byte header: audio_offset == 64 at
             * offset 8, chunk_table_offset > 64 at offset 16) verifies via
             * the ALBUM probe; a single-track frame (v5-identical 40-byte
             * header) falls through to the single-track probe below.
             * Lead Phase 2 fix: routing every 0x08 to the v7 probe failed
             * verification for v8 singles, which came back unresolved from
             * the playlist reload in the v6-library self-test. */
            uint8_t head[24]{};
            std::ifstream ifs2(p, std::ios::binary);
            ifs2.read(reinterpret_cast<char *>(head), sizeof(head));
            if (ifs2.gcount() == static_cast<std::streamsize>(sizeof(head))) {
                uint64_t off8 = 0, off16 = 0;
                for (int i = 7; i >= 0; --i) off8 = (off8 << 8) | head[8 + i];
                for (int i = 7; i >= 0; --i) off16 = (off16 << 8) | head[16 + i];
                if (off8 == 64ull && off16 > 64ull) {
                    zlaf_album_probe_t pr{};
                    char perr[256]{};
                    const int rc = zlaf_album_probe_file(u8.c_str(), &pr, perr, sizeof(perr));
                    zlaf_album_free_probe(&pr);
                    if (rc != ZLAF_OK) {
                        err_out = perr[0] ? perr : "Corrupt 7ZLAF v8 container";
                        return false;
                    }
                    return true;
                }
            }
            /* v8 single-track frame: fall through to the single probe. */
        }
        zlaf_probe_info_t pi{};
        const int rc = zlaf_probe_file(u8.c_str(), 0, &pi);
        zlaf_free_probe_info(&pi);
        if (rc != ZLAF_OK) {
            err_out = zlaf_status_message(rc);
            return false;
        }
    }
    return true;
}

class LazySearchRootIndex {
public:
    explicit LazySearchRootIndex(const std::vector<std::string> &roots) : roots_(roots) {}

    bool was_scanned() const noexcept { return scanned_; }

    std::filesystem::path find_match(
        std::string_view wanted_filename,
        std::string_view wanted_album,
        bool want_v6_album,
        std::map<std::string, CachedContainerLoad> &container_cache
    ) {
        if (roots_.empty() || wanted_filename.empty()) return {};
        ensure_scanned();

        const std::string key = ascii_to_lower(wanted_filename);
        auto it = by_filename_.find(key);
        if (it == by_filename_.end() || it->second.empty()) return {};

        const std::string want_alb = trim_ascii(wanted_album);
        std::filesystem::path fallback_match_single;
        int valid_candidates = 0;

        for (const auto &cand : it->second) {
            const std::string cand_u8 = clean_abs_u8(cand);
            const std::string ckey = canonical_container_key(cand_u8);
            std::string cand_album;

            if (is_chunked_container_file(cand_u8.c_str())) {
                auto &ce = container_cache[ckey];
                if (!ce.probed) {
                    ce.probed = true;
                    ce.is_v6 = true;
                    ce.handle = load_container_handle(cand_u8, &ce.error);
                    ce.corrupt = (ce.handle == nullptr);
                }
                if (ce.corrupt || !ce.handle) continue;
                cand_album = trim_ascii(ce.handle->album_meta.album);
            } else {
                if (want_v6_album) continue;
                zlaf_media_tags_t mt{};
                if (zlaf_read_media_tags(cand_u8.c_str(), &mt) == ZLAF_OK) {
                    cand_album = trim_ascii(mt.album);
                    zlaf_free_media_tags(&mt);
                }
            }

            if (!want_alb.empty()) {
                if (!cand_album.empty() && ascii_iequals(cand_album, want_alb)) {
                    return cand;
                }
                if (cand_album.empty()) {
                    /* Folder name fallback when standalone WAV lacks embedded album tag */
                    const std::string parent_name = trim_ascii(path_to_u8(cand.parent_path().filename()));
                    if (!parent_name.empty() && ascii_iequals(parent_name, want_alb)) {
                        return cand;
                    }
                }
            } else {
                fallback_match_single = cand;
                ++valid_candidates;
            }
        }

        if (want_alb.empty() && valid_candidates == 1) {
            return fallback_match_single;
        }
        return {};
    }

private:
    void ensure_scanned() {
        if (scanned_) return;
        scanned_ = true;
        std::error_code ec;
        for (const auto &raw_root : roots_) {
            const auto root = u8_to_path(trim_ascii(raw_root));
            if (root.empty() || !std::filesystem::is_directory(root, ec)) {
                ec.clear();
                continue;
            }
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
                if (!is_regular_audio_candidate(it->path())) continue;
                const std::string fname = ascii_to_lower(path_to_u8(it->path().filename()));
                by_filename_[fname].push_back(it->path());
            }
            ec.clear();
        }
    }

    const std::vector<std::string> &roots_;
    bool scanned_ = false;
    std::map<std::string, std::vector<std::filesystem::path>> by_filename_;
};

} // namespace

int ContainerHandle::find_track_vec_index_by_number(uint32_t track_number) const noexcept {
    for (size_t i = 0; i < tracks.size(); ++i) {
        if (tracks[i].index == track_number) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

const zlaf_album_artwork_info_t *ContainerHandle::find_artwork_info(std::string_view art_id) const noexcept {
    if (art_id.empty()) return nullptr;
    for (const auto &a : artworks) {
        if (art_id == a.id) return &a;
    }
    return nullptr;
}

const std::vector<uint8_t> &ContainerHandle::get_artwork_bytes(
    std::string_view art_id,
    std::string *mime_out
) const {
    if (mime_out) mime_out->clear();
    const std::string key = trim_ascii(art_id);
    if (key.empty() || file_path.empty()) return kEmptyBytes;

    std::lock_guard<std::mutex> lk(art_mutex_);
    auto it = art_cache_.find(key);
    if (it != art_cache_.end() && it->second.attempted) {
        if (mime_out) *mime_out = it->second.mime;
        return it->second.bytes;
    }

    CachedArtwork entry;
    entry.attempted = true;
    uint8_t *raw_bytes = nullptr;
    size_t raw_len = 0;
    char mime_buf[64]{};
    char err_buf[256]{};
    const int rc = zlaf_album_extract_artwork_file(
        file_path.c_str(),
        key.c_str(),
        &raw_bytes,
        &raw_len,
        mime_buf,
        sizeof(mime_buf),
        err_buf,
        sizeof(err_buf)
    );
    if (rc == ZLAF_OK && raw_bytes && raw_len > 0) {
        entry.bytes.assign(raw_bytes, raw_bytes + raw_len);
        entry.mime = mime_buf;
    }
    if (raw_bytes) {
        zlaf_free_buffer(raw_bytes);
    }
    if (mime_out) *mime_out = entry.mime;
    auto [ins_it, _] = art_cache_.insert_or_assign(key, std::move(entry));
    return ins_it->second.bytes;
}

size_t ContainerHandle::cached_artwork_count() const {
    std::lock_guard<std::mutex> lk(art_mutex_);
    size_t count = 0;
    for (const auto &[_, v] : art_cache_) {
        if (!v.bytes.empty()) ++count;
    }
    return count;
}

std::string canonical_container_key(std::string_view utf8_path) {
    const ParsedTrackUri parsed = parse_track_uri(trim_ascii(utf8_path));
    if (parsed.file_path.empty()) return {};

    std::error_code ec;
    const auto p = u8_to_path(parsed.file_path);
    std::filesystem::path resolved;
    if (std::filesystem::exists(p, ec) && !ec) {
        resolved = std::filesystem::weakly_canonical(p, ec);
    }
    if (resolved.empty() || ec) {
        ec.clear();
        const auto abs = std::filesystem::absolute(p, ec);
        resolved = (ec ? p : abs).lexically_normal();
    }
    std::string u8 = normalize_slashes(path_to_u8(resolved));
    while (u8.size() > 1 && u8.back() == '/') {
#ifdef _WIN32
        if (u8.size() == 3 && u8[1] == ':') break;
#endif
        u8.pop_back();
    }
#ifdef _WIN32
    return ascii_to_lower(u8);
#else
    return u8;
#endif
}

std::shared_ptr<const ContainerHandle> load_container_handle(
    std::string_view utf8_path,
    std::string *error_out,
    int *status_out
) {
    if (error_out) error_out->clear();
    if (status_out) *status_out = ZLAF_OK;

    const ParsedTrackUri parsed = parse_track_uri(trim_ascii(utf8_path));
    if (parsed.file_path.empty()) {
        if (error_out) *error_out = "Empty container file path";
        if (status_out) *status_out = ZLAF_ERR_INVALID_ARG;
        return nullptr;
    }

    const auto fs_path = u8_to_path(parsed.file_path);
    std::error_code ec;
    if (!std::filesystem::exists(fs_path, ec) || ec) {
        if (error_out) *error_out = "Container file not found";
        if (status_out) *status_out = ZLAF_ERR_IO;
        return nullptr;
    }

    const std::string norm_u8 = clean_abs_u8(fs_path);
    zlaf_album_probe_t raw_probe{};
    char err_buf[512]{};
    int rc = zlaf_album_probe_file(norm_u8.c_str(), &raw_probe, err_buf, sizeof(err_buf));
    if (rc != ZLAF_OK) {
        zlaf_album_free_probe(&raw_probe);
        if (error_out) *error_out = err_buf[0] ? std::string(err_buf) : std::string(zlaf_status_message(rc));
        if (status_out) *status_out = rc;
        return nullptr;
    }

    zlaf_album_track_info_t *raw_tracks = nullptr;
    uint32_t track_count = 0;
    zlaf_album_artwork_info_t *raw_arts = nullptr;
    uint32_t art_count = 0;
    zlaf_album_metadata_t album_meta{};
    rc = zlaf_album_get_tracks_file(
        norm_u8.c_str(),
        &raw_tracks,
        &track_count,
        &raw_arts,
        &art_count,
        &album_meta,
        err_buf,
        sizeof(err_buf)
    );
    if (rc != ZLAF_OK || track_count == 0 || !raw_tracks) {
        if (raw_tracks) zlaf_free_buffer(raw_tracks);
        if (raw_arts) zlaf_free_buffer(raw_arts);
        zlaf_album_free_probe(&raw_probe);
        if (error_out) {
            *error_out = err_buf[0] ? std::string(err_buf) : "Failed reading 7ZLAF v6 track manifest";
        }
        if (status_out) *status_out = (rc != ZLAF_OK) ? rc : ZLAF_ERR_CORRUPT;
        return nullptr;
    }

    auto handle = std::make_shared<ContainerHandle>();
    handle->file_path = norm_u8;
    handle->canonical_path = canonical_container_key(norm_u8);
    if (raw_probe.manifest_json && raw_probe.manifest_json_len > 0) {
        handle->manifest_json.assign(raw_probe.manifest_json, raw_probe.manifest_json_len);
    }
    handle->probe = raw_probe;
    handle->probe.manifest_json = nullptr;
    handle->probe.manifest_json_len = handle->manifest_json.size();
    zlaf_album_free_probe(&raw_probe);

    handle->album_meta = album_meta;
    handle->tracks.assign(raw_tracks, raw_tracks + track_count);
    if (raw_arts && art_count > 0) {
        handle->artworks.assign(raw_arts, raw_arts + art_count);
    }
    zlaf_free_buffer(raw_tracks);
    if (raw_arts) zlaf_free_buffer(raw_arts);

    zlaf_album_chunk_info_t *raw_chunks = nullptr;
    uint32_t chunk_count = 0;
    char chunk_err[256]{};
    const int chunk_rc = zlaf_album_get_chunks_file(
        norm_u8.c_str(),
        &raw_chunks,
        &chunk_count,
        chunk_err,
        sizeof(chunk_err)
    );
    if (chunk_rc == ZLAF_OK && raw_chunks && chunk_count > 0) {
        handle->chunks.assign(raw_chunks, raw_chunks + chunk_count);
    }
    if (raw_chunks) {
        zlaf_free_buffer(raw_chunks);
    }

    if (handle->probe.version == 7) {
        zlaf_v7_seek_entry_t *raw_v7_entries = nullptr;
        uint32_t v7_count = 0;
        char v7_err[256]{};
        const int v7_rc = zlaf_v7_get_seek_table_file(
            norm_u8.c_str(),
            &raw_v7_entries,
            &v7_count,
            v7_err,
            sizeof(v7_err)
        );
        if (v7_rc == ZLAF_OK && raw_v7_entries && v7_count > 0) {
            handle->v7_seek_entries.assign(raw_v7_entries, raw_v7_entries + v7_count);
        }
        if (raw_v7_entries) {
            zlaf_free_buffer(raw_v7_entries);
        }
    }

    return handle;
}

ParsedTrackUri parse_track_uri(std::string_view uri) {
    ParsedTrackUri out;
    const std::string_view trimmed = uri;
    static constexpr std::string_view kTag = "#track=";
    const size_t pos = trimmed.rfind(kTag);
    if (pos == std::string_view::npos || pos == 0) {
        out.file_path = std::string(trimmed);
        return out;
    }

    const std::string_view num_part = trimmed.substr(pos + kTag.size());
    if (num_part.empty()) {
        out.file_path = std::string(trimmed);
        return out;
    }
    uint64_t acc = 0;
    for (char c : num_part) {
        if (c < '0' || c > '9') {
            out.file_path = std::string(trimmed);
            return out;
        }
        const uint64_t d = static_cast<uint64_t>(c - '0');
        if (acc > (static_cast<uint64_t>(UINT32_MAX) - d) / 10ULL) {
            out.file_path = std::string(trimmed);
            return out;
        }
        acc = acc * 10ULL + d;
    }
    if (acc == 0) {
        /* Strictly <positive_int>: #track=0 is not a positive track selector. */
        out.file_path = std::string(trimmed);
        return out;
    }

    out.file_path = std::string(trimmed.substr(0, pos));
    out.track_number = static_cast<uint32_t>(acc);
    return out;
}

std::string format_track_uri(std::string_view file_path, uint32_t track_number) {
    if (track_number == 0) return std::string(file_path);
    return std::string(file_path) + "#track=" + std::to_string(track_number);
}

TrackAudioFormat resolve_container_track_format(
    const ContainerHandle &handle,
    const zlaf_album_track_info_t &track
) noexcept {
    TrackAudioFormat fmt;
    fmt.sample_rate = (track.sample_rate > 0) ? track.sample_rate : handle.probe.sample_rate;
    fmt.channels = (track.channels > 0) ? track.channels : handle.probe.channels;
    fmt.bit_depth = (track.bit_depth > 0) ? track.bit_depth : handle.probe.bit_depth;
    return fmt;
}

TrackAudioFormat resolve_container_track_format(
    const ContainerHandle &handle,
    uint32_t track_vec_index
) noexcept {
    if (track_vec_index < handle.tracks.size()) {
        return resolve_container_track_format(handle, handle.tracks[track_vec_index]);
    }
    return TrackAudioFormat{
        handle.probe.sample_rate,
        handle.probe.channels,
        handle.probe.bit_depth
    };
}

bool container_has_heterogeneous_tracks(const ContainerHandle &handle) noexcept {
    if (handle.tracks.size() <= 1) {
        return false;
    }
    const TrackAudioFormat first = resolve_container_track_format(handle, handle.tracks[0]);
    for (size_t i = 1; i < handle.tracks.size(); ++i) {
        if (resolve_container_track_format(handle, handle.tracks[i]) != first) {
            return true;
        }
    }
    return false;
}

double compute_container_duration_seconds(const ContainerHandle &handle) noexcept {
    if (handle.tracks.empty()) {
        return (handle.probe.sample_rate > 0)
                   ? (static_cast<double>(handle.probe.total_samples) /
                      static_cast<double>(handle.probe.sample_rate))
                   : 0.0;
    }
    double total = 0.0;
    for (const auto &tr : handle.tracks) {
        if (tr.end_sample <= tr.start_sample) continue;
        const auto fmt = resolve_container_track_format(handle, tr);
        if (fmt.sample_rate > 0) {
            total += static_cast<double>(tr.end_sample - tr.start_sample) /
                     static_cast<double>(fmt.sample_rate);
        }
    }
    return total;
}

double compute_track_preceding_duration_seconds(
    const ContainerHandle &handle,
    uint32_t track_vec_index
) noexcept {
    const size_t limit = std::min<size_t>(track_vec_index, handle.tracks.size());
    double preceding = 0.0;
    for (size_t i = 0; i < limit; ++i) {
        const auto &tr = handle.tracks[i];
        if (tr.end_sample <= tr.start_sample) continue;
        const auto fmt = resolve_container_track_format(handle, tr);
        if (fmt.sample_rate > 0) {
            preceding += static_cast<double>(tr.end_sample - tr.start_sample) /
                         static_cast<double>(fmt.sample_rate);
        }
    }
    return preceding;
}

QueueItem build_container_queue_item(
    const std::shared_ptr<const ContainerHandle> &handle,
    uint32_t track_vec_index,
    bool force_virtual_album_flag
) {
    QueueItem qi;
    if (!handle || track_vec_index >= handle->tracks.size()) return qi;

    const auto &tr = handle->tracks[track_vec_index];
    const TrackAudioFormat fmt = resolve_container_track_format(*handle, tr);
    const bool multi_or_album = force_virtual_album_flag ||
                                handle->probe.is_album != 0 ||
                                handle->tracks.size() > 1;

    qi.is_cd_track = false;
    qi.is_album_track = multi_or_album;
    qi.unresolved = false;
    qi.unresolved_reason = UnresolvedReason::None;
    qi.file_path = handle->file_path;
    qi.album_container = handle;
    qi.album_track_vec_index = track_vec_index;
    qi.track_number = static_cast<int>(tr.index > 0 ? tr.index : (track_vec_index + 1));
    qi.start_sample = tr.start_sample;
    qi.end_sample = tr.end_sample;
    if (fmt.sample_rate > 0 && tr.end_sample >= tr.start_sample) {
        qi.duration_sec = static_cast<double>(tr.end_sample - tr.start_sample) /
                          static_cast<double>(fmt.sample_rate);
    }
    qi.title = trim_ascii(tr.title);
    if (qi.title.empty()) {
        if (multi_or_album) {
            char tbuf[32]{};
            std::snprintf(tbuf, sizeof(tbuf), "Track %02d", qi.track_number);
            qi.title = tbuf;
        } else {
            qi.title = path_to_u8(u8_to_path(handle->file_path).stem());
        }
    }
    qi.artist = trim_ascii(tr.artist);
    if (qi.artist.empty()) {
        qi.artist = trim_ascii(handle->album_meta.album_artist);
    }
    qi.album = trim_ascii(handle->album_meta.album);
    qi.year = extract_year_4(handle->album_meta.release_date);
    qi.art_id = trim_ascii(tr.art_id);

    if (tr.has_replaygain_track_db) {
        qi.replaygain_track_db = tr.replaygain_track_db;
    }
    if (tr.has_replaygain_track_peak) {
        qi.replaygain_track_peak = tr.replaygain_track_peak;
    }
    if (handle->album_meta.has_replaygain_album_db) {
        qi.replaygain_album_db = handle->album_meta.replaygain_album_db;
    }
    if (handle->album_meta.has_replaygain_album_peak) {
        qi.replaygain_album_peak = handle->album_meta.replaygain_album_peak;
    }
    return qi;
}

TrackMetadataInfo build_container_track_metadata(
    const ContainerHandle &handle,
    uint32_t track_vec_index,
    bool include_artwork_bytes
) {
    TrackMetadataInfo meta;
    if (track_vec_index >= handle.tracks.size()) return meta;

    const auto &tr = handle.tracks[track_vec_index];
    const TrackAudioFormat fmt = resolve_container_track_format(handle, tr);
    const uint16_t sw = static_cast<uint16_t>(std::max<uint16_t>(1, fmt.bit_depth / 8));
    const uint64_t frames = (tr.end_sample >= tr.start_sample) ? (tr.end_sample - tr.start_sample) : 0;

    meta.sample_rate = fmt.sample_rate;
    meta.channels = fmt.channels;
    meta.sample_width = sw;
    meta.bits_per_sample = fmt.bit_depth;
    meta.num_frames = frames;
    meta.duration_sec = (fmt.sample_rate > 0)
                            ? (static_cast<double>(frames) / static_cast<double>(fmt.sample_rate))
                            : 0.0;
    const bool is_v7 = (handle.probe.version == 7);
    meta.container_version = is_v7 ? "v7" : "v6";
    meta.container_version_num = is_v7 ? 7u : 6u;
    meta.encoder_generation = is_v7 ? "V7" : "V6";
    meta.encoder_backend = trim_ascii(handle.probe.encoder_profile);
    meta.encoder_mode = (handle.probe.is_album != 0 || handle.tracks.size() > 1)
                            ? ("Album (" + std::to_string(handle.tracks.size()) + " tracks)")
                            : (is_v7 ? "Single v7" : "Single v6");
    meta.mode_label = (handle.probe.is_album != 0 || handle.tracks.size() > 1)
                          ? ("Album Container (" + std::to_string(handle.tracks.size()) + " tracks)")
                          : (is_v7 ? "V7 Container" : "V6 Container");
    meta.source_path = handle.file_path;

    std::string title = trim_ascii(tr.title);
    if (title.empty()) {
        if (handle.probe.is_album != 0 || handle.tracks.size() > 1) {
            char tbuf[32]{};
            std::snprintf(tbuf, sizeof(tbuf), "Track %02u", static_cast<unsigned>(tr.index));
            title = tbuf;
        } else {
            title = path_to_u8(u8_to_path(handle.file_path).stem());
        }
    }
    meta.tags["title"] = title;

    std::string artist = trim_ascii(tr.artist);
    if (artist.empty()) artist = trim_ascii(handle.album_meta.album_artist);
    if (!artist.empty()) meta.tags["artist"] = artist;
    if (handle.album_meta.album_artist[0]) {
        meta.tags["album_artist"] = trim_ascii(handle.album_meta.album_artist);
    }
    if (handle.album_meta.album[0]) {
        meta.tags["album"] = trim_ascii(handle.album_meta.album);
    }
    if (handle.album_meta.release_date[0]) {
        meta.tags["date"] = trim_ascii(handle.album_meta.release_date);
        meta.tags["year"] = extract_year_4(handle.album_meta.release_date);
    }
    if (handle.album_meta.genre[0]) {
        meta.tags["genre"] = trim_ascii(handle.album_meta.genre);
    }
    if (tr.index > 0) {
        meta.tags["tracknumber"] = std::to_string(tr.index);
    }
    if (tr.isrc[0]) {
        meta.tags["isrc"] = trim_ascii(tr.isrc);
    }
    if (tr.has_replaygain_track_db) {
        char rg_buf[48]{};
        std::snprintf(rg_buf, sizeof(rg_buf), "%+.2f dB", tr.replaygain_track_db);
        meta.tags["replaygain_track_gain"] = rg_buf;
    }
    if (tr.has_replaygain_track_peak) {
        char pk_buf[48]{};
        std::snprintf(pk_buf, sizeof(pk_buf), "%.6f", tr.replaygain_track_peak);
        meta.tags["replaygain_track_peak"] = pk_buf;
    }
    if (handle.album_meta.has_replaygain_album_db) {
        char rg_buf[48]{};
        std::snprintf(rg_buf, sizeof(rg_buf), "%+.2f dB", handle.album_meta.replaygain_album_db);
        meta.tags["replaygain_album_gain"] = rg_buf;
    }
    if (handle.album_meta.has_replaygain_album_peak) {
        char pk_buf[48]{};
        std::snprintf(pk_buf, sizeof(pk_buf), "%.6f", handle.album_meta.replaygain_album_peak);
        meta.tags["replaygain_album_peak"] = pk_buf;
    }

    if (tr.art_id[0]) {
        if (const auto *ainfo = handle.find_artwork_info(tr.art_id)) {
            meta.art_stored_bytes = ainfo->byte_length;
            meta.art_orig_bytes = ainfo->byte_length;
            meta.art_codec = ainfo->mime;
            meta.art_source = std::string(is_v7 ? "Embedded 7ZLAF v7 (" : "Embedded 7ZLAF v6 (") +
                              std::string(tr.art_id) + ")";
        }
        if (include_artwork_bytes) {
            std::string mime;
            const auto &bytes = handle.get_artwork_bytes(tr.art_id, &mime);
            if (!bytes.empty()) {
                meta.art_bytes = bytes;
                if (meta.art_codec.empty()) meta.art_codec = mime;
                if (meta.art_source.empty()) meta.art_source = is_v7 ? "Embedded 7ZLAF v7" : "Embedded 7ZLAF v6";
                if (meta.art_stored_bytes == 0) meta.art_stored_bytes = bytes.size();
                if (meta.art_orig_bytes == 0) meta.art_orig_bytes = bytes.size();
            }
        }
    }

    meta.raw_pcm_bytes = frames * static_cast<uint64_t>(meta.channels) * static_cast<uint64_t>(sw);
    std::error_code ec;
    const uint64_t fsz = std::filesystem::file_size(u8_to_path(handle.file_path), ec);
    if (!ec) {
        meta.file_total_bytes = fsz;
    }
    const uint64_t total_container_audio =
        (handle.probe.chunk_table_offset > handle.probe.audio_section_offset)
            ? (handle.probe.chunk_table_offset - handle.probe.audio_section_offset)
            : 0;

    size_t ov_chunks = 0;
    size_t v5_chunks = 0;
    bool has_xz = false;
    bool has_xz_no_raw = false;
    bool has_lpc_lms = false;
    bool has_byte_planes = false;
    bool has_constant = false;

    size_t v7_track_chunks = 0;
    if (is_v7 && !handle.v7_seek_entries.empty()) {
        uint64_t exact_audio_bytes = 0;
        for (const auto &se : handle.v7_seek_entries) {
            if (se.track_index == track_vec_index) {
                exact_audio_bytes += static_cast<uint64_t>(se.compressed_bytes);
                ++v7_track_chunks;
            }
        }
        meta.compressed_audio_bytes = exact_audio_bytes;
        ov_chunks = v7_track_chunks;
    } else if (!handle.chunks.empty()) {
        uint64_t exact_audio_bytes = 0;
        const uint64_t tr_start = tr.start_sample;
        const uint64_t tr_end = tr.end_sample;
        for (const auto &ck : handle.chunks) {
            const uint64_t ck_start = ck.start_sample;
            const uint64_t ck_end = ck.start_sample + static_cast<uint64_t>(ck.frame_count);
            const uint64_t ov_start = std::max(tr_start, ck_start);
            const uint64_t ov_end = std::min(tr_end, ck_end);
            if (ov_end <= ov_start) continue;

            const uint64_t ov_frames = ov_end - ov_start;
            if (ck_start >= tr_start && ck_end <= tr_end) {
                exact_audio_bytes += static_cast<uint64_t>(ck.byte_length);
            } else {
                exact_audio_bytes += static_cast<uint64_t>(std::llround(
                    static_cast<double>(ck.byte_length) *
                    static_cast<double>(ov_frames) /
                    static_cast<double>(std::max<uint32_t>(1, ck.frame_count))
                ));
            }

            ++ov_chunks;
            if (ck.is_v5_frame != 0 || ck.sub_mode == 0xFFu) {
                ++v5_chunks;
            } else if (ck.comp_flags == ZLAF_V6_COMP_XZ) {
                has_xz = true;
                if (ck.sub_mode == 0xFEu) {
                    has_xz_no_raw = true;
                } else if (ck.sub_mode == ZLAF_V6_SUBMODE_LPC_LMS) {
                    has_lpc_lms = true;
                } else if (ck.sub_mode == ZLAF_V6_SUBMODE_BYTE_PLANES) {
                    has_byte_planes = true;
                } else if (ck.sub_mode == ZLAF_V6_SUBMODE_CONSTANT) {
                    has_constant = true;
                } else {
                    has_xz_no_raw = true;
                }
            } else {
                if (ck.sub_mode == ZLAF_V6_SUBMODE_LPC_LMS) {
                    has_lpc_lms = true;
                } else if (ck.sub_mode == ZLAF_V6_SUBMODE_BYTE_PLANES) {
                    has_byte_planes = true;
                } else if (ck.sub_mode == ZLAF_V6_SUBMODE_CONSTANT) {
                    has_constant = true;
                }
            }
        }
        meta.compressed_audio_bytes = exact_audio_bytes;
        if (is_v7) {
            v7_track_chunks = ov_chunks;
        }
    } else if (handle.probe.total_samples > 0 && total_container_audio > 0) {
        /* Fallback proportional track audio bytes estimate when chunk table is unavailable */
        meta.compressed_audio_bytes = static_cast<uint64_t>(std::llround(
            static_cast<double>(total_container_audio) *
            (static_cast<double>(frames) / static_cast<double>(handle.probe.total_samples))
        ));
    }

    const std::string enc_profile = trim_ascii(handle.probe.encoder_profile);
    std::string codec_token;
    if (is_v7) {
        const char *cov_label = "Cov-LPC-36";
        if (ascii_icontains(enc_profile, "insane")) {
            cov_label = "Cov-LPC-64";
        } else if (ascii_icontains(enc_profile, "aggressive")) {
            cov_label = "Cov-LPC-48";
        }
        codec_token = std::string("ZCK v7 (") + cov_label + ")";
        if (!enc_profile.empty()) {
            codec_token += " [" + enc_profile + "]";
        }
        if (v7_track_chunks > 0) {
            codec_token += " \xC2\xB7 " + std::to_string(v7_track_chunks) +
                           (v7_track_chunks == 1 ? " chunk" : " chunks");
        }
        codec_token += " \xC2\xB7 Rice + LZMA2";
        const char *simd_isa = zlaf_v7_simd_isa();
        if (simd_isa && simd_isa[0]) {
            codec_token += std::string(" \xC2\xB7 ") + simd_isa;
        }
    } else {
        codec_token = "ZCK v6";
        if (ov_chunks > 0) {
            if (v5_chunks == ov_chunks) {
                codec_token = "V5 Frame";
            } else if (v5_chunks > 0) {
                codec_token = "ZCK v6 (Mixed)";
            } else {
                const int distinct_raw = (has_lpc_lms ? 1 : 0) +
                                         (has_byte_planes ? 1 : 0) +
                                         (has_constant ? 1 : 0);
                const int distinct_total = distinct_raw + (has_xz_no_raw ? 1 : 0);
                if (distinct_total > 1) {
                    codec_token = "ZCK v6 (Mixed)";
                } else if (has_xz_no_raw) {
                    codec_token = "ZCK v6 (LPC-LMS + LZMA2)";
                } else if (has_lpc_lms) {
                    codec_token = has_xz ? "ZCK v6 (LPC-LMS + LZMA2)" : "ZCK v6 (LPC-LMS)";
                } else if (has_byte_planes) {
                    codec_token = "ZCK v6 (Byte-Planes)";
                } else if (has_constant) {
                    codec_token = "ZCK v6 (Constant)";
                } else if (has_xz) {
                    codec_token = "ZCK v6 (LPC-LMS + LZMA2)";
                }
            }
        }
        if (!enc_profile.empty()) {
            codec_token += " [" + enc_profile + "]";
        }
    }
    const bool is_album_mode = (handle.probe.is_album != 0 || handle.tracks.size() > 1);
    if (is_album_mode) {
        const uint32_t display_track_num = tr.index > 0 ? tr.index : (track_vec_index + 1u);
        codec_token += " \xC2\xB7 Album " + std::to_string(display_track_num) + "/" +
                       std::to_string(handle.tracks.size());
    } else {
        codec_token += is_v7 ? " \xC2\xB7 Single v7" : " \xC2\xB7 Single v6";
    }
    meta.mode_label = std::move(codec_token);

    if (tr.art_id[0]) {
        const std::string raw_art_mime = trim_ascii(meta.art_codec);
        const std::string mime_lower = ascii_to_lower(raw_art_mime);
        std::string fmt_art_codec;
        if (mime_lower == "image/png" || mime_lower == "png") {
            fmt_art_codec = "PNG";
        } else if (mime_lower == "image/jpeg" || mime_lower == "image/jpg" ||
                   mime_lower == "jpeg" || mime_lower == "jpg") {
            fmt_art_codec = "JPEG";
        } else if (mime_lower == "image/webp" || mime_lower == "webp") {
            fmt_art_codec = "WebP";
        } else if (!raw_art_mime.empty()) {
            const size_t slash = raw_art_mime.find('/');
            fmt_art_codec = (slash != std::string::npos && slash + 1 < raw_art_mime.size())
                                ? ascii_to_upper(raw_art_mime.substr(slash + 1))
                                : raw_art_mime;
        }
        if (handle.tracks.size() > 1) {
            const std::string this_art_id = trim_ascii(tr.art_id);
            size_t share_count = 0;
            for (const auto &other : handle.tracks) {
                if (trim_ascii(other.art_id) == this_art_id) {
                    ++share_count;
                }
            }
            const std::string share_suffix = (share_count > 1) ? "shared" : "track";
            if (!fmt_art_codec.empty()) {
                fmt_art_codec += ", " + share_suffix;
            } else {
                fmt_art_codec = share_suffix;
            }
        }
        meta.art_codec = std::move(fmt_art_codec);
    }

    meta.metadata_art_bytes = handle.probe.manifest_length;
    finalize_track_derived_metrics(meta);
    return meta;
}

std::vector<AlbumMarker> build_album_markers(const ContainerHandle &handle) {
    std::vector<AlbumMarker> out;
    if (handle.tracks.empty()) return out;
    out.reserve(handle.tracks.size());

    std::vector<double> durations;
    durations.reserve(handle.tracks.size());
    double total_sec = 0.0;
    for (const auto &tr : handle.tracks) {
        const auto fmt = resolve_container_track_format(handle, tr);
        const double sr_d = (fmt.sample_rate > 0) ? static_cast<double>(fmt.sample_rate) : 0.0;
        const double dur = (sr_d > 0.0 && tr.end_sample >= tr.start_sample)
                               ? (static_cast<double>(tr.end_sample - tr.start_sample) / sr_d)
                               : 0.0;
        durations.push_back(dur);
        total_sec += dur;
    }

    uint64_t total_samples = handle.probe.total_samples;
    if (total_samples == 0) {
        total_samples = handle.tracks.back().end_sample;
    }
    const double total_samples_d = (total_samples > 0) ? static_cast<double>(total_samples) : 1.0;

    double cum_sec = 0.0;
    for (size_t i = 0; i < handle.tracks.size(); ++i) {
        const auto &tr = handle.tracks[i];
        const double dur = durations[i];
        AlbumMarker m;
        m.track_vec_index = static_cast<uint32_t>(i);
        m.track_number = tr.index > 0 ? tr.index : static_cast<uint32_t>(i + 1);
        m.title = trim_ascii(tr.title);
        if (m.title.empty()) {
            char tbuf[32]{};
            std::snprintf(tbuf, sizeof(tbuf), "Track %02u", static_cast<unsigned>(m.track_number));
            m.title = tbuf;
        }
        m.start_sample = tr.start_sample;
        m.end_sample = tr.end_sample;
        if (total_sec > 0.0) {
            m.start_norm = std::clamp(cum_sec / total_sec, 0.0, 1.0);
            cum_sec += dur;
            m.end_norm = (i + 1 == handle.tracks.size())
                             ? 1.0
                             : std::clamp(cum_sec / total_sec, m.start_norm, 1.0);
        } else {
            m.start_norm = std::clamp(static_cast<double>(tr.start_sample) / total_samples_d, 0.0, 1.0);
            m.end_norm = std::clamp(static_cast<double>(tr.end_sample) / total_samples_d, m.start_norm, 1.0);
        }
        m.duration_sec = dur;
        out.push_back(std::move(m));
    }
    return out;
}

std::vector<AlbumMarker> build_album_markers(const std::shared_ptr<const ContainerHandle> &handle) {
    if (!handle) return {};
    return build_album_markers(*handle);
}

std::optional<AlbumBarClickTarget> resolve_album_bar_click(const ContainerHandle &handle, double norm_pos) {
    if (handle.tracks.empty()) return std::nullopt;

    const double clamped = std::clamp(std::isfinite(norm_pos) ? norm_pos : 0.0, 0.0, 1.0);

    std::vector<double> cum_ends;
    cum_ends.reserve(handle.tracks.size());
    double total_sec = 0.0;
    for (const auto &tr : handle.tracks) {
        const auto fmt = resolve_container_track_format(handle, tr);
        const double sr_d = (fmt.sample_rate > 0) ? static_cast<double>(fmt.sample_rate) : 0.0;
        const double dur = (sr_d > 0.0 && tr.end_sample >= tr.start_sample)
                               ? (static_cast<double>(tr.end_sample - tr.start_sample) / sr_d)
                               : 0.0;
        total_sec += dur;
        cum_ends.push_back(total_sec);
    }

    size_t idx = 0;
    uint64_t rel_sample = 0;
    if (total_sec > 0.0) {
        const double target_sec = clamped * total_sec;
        auto it = std::upper_bound(cum_ends.begin(), cum_ends.end(), target_sec);
        idx = (it == cum_ends.end())
                  ? (handle.tracks.size() - 1)
                  : static_cast<size_t>(std::distance(cum_ends.begin(), it));
        const auto &chosen = handle.tracks[idx];
        const auto fmt = resolve_container_track_format(handle, chosen);
        const uint64_t frames = (chosen.end_sample >= chosen.start_sample)
                                    ? (chosen.end_sample - chosen.start_sample)
                                    : 0ULL;
        const double track_start_sec = (idx > 0) ? cum_ends[idx - 1] : 0.0;
        const double track_dur_sec = std::max(0.0, cum_ends[idx] - track_start_sec);
        const double rel_sec = std::clamp(target_sec - track_start_sec, 0.0, track_dur_sec);

        if (frames == 0) {
            rel_sample = 0;
        } else if (clamped >= 1.0) {
            rel_sample = frames - 1;
        } else if (fmt.sample_rate > 0) {
            rel_sample = std::min<uint64_t>(
                frames - 1,
                static_cast<uint64_t>(std::floor(rel_sec * static_cast<double>(fmt.sample_rate)))
            );
        }
    } else {
        uint64_t total_samples = handle.probe.total_samples;
        if (total_samples == 0) {
            total_samples = handle.tracks.back().end_sample;
        }
        uint64_t target_sample = 0;
        if (total_samples > 0) {
            target_sample = (clamped >= 1.0)
                                ? (total_samples - 1)
                                : std::min<uint64_t>(
                                      total_samples - 1,
                                      static_cast<uint64_t>(std::floor(clamped * static_cast<double>(total_samples)))
                                  );
        }
        auto it = std::upper_bound(
            handle.tracks.begin(),
            handle.tracks.end(),
            target_sample,
            [](uint64_t sample, const zlaf_album_track_info_t &tr) {
                return sample < tr.start_sample;
            }
        );
        if (it == handle.tracks.begin()) {
            idx = 0;
            target_sample = std::max(target_sample, handle.tracks[0].start_sample);
        } else {
            idx = static_cast<size_t>(std::distance(handle.tracks.begin(), it) - 1);
        }
        const auto &chosen = handle.tracks[idx];
        const uint64_t clamped_in_track = (chosen.end_sample > chosen.start_sample)
                                              ? std::clamp(target_sample, chosen.start_sample, chosen.end_sample - 1)
                                              : chosen.start_sample;
        rel_sample = clamped_in_track - chosen.start_sample;
    }

    const auto &chosen = handle.tracks[idx];
    const auto chosen_fmt = resolve_container_track_format(handle, chosen);

    AlbumBarClickTarget res;
    res.track_vec_index = static_cast<uint32_t>(idx);
    res.track_number = chosen.index > 0 ? chosen.index : static_cast<uint32_t>(idx + 1);
    res.target_container_sample = chosen.start_sample + rel_sample;
    res.track_relative_sample = rel_sample;
    res.track_relative_seconds = (chosen_fmt.sample_rate > 0)
                                     ? (static_cast<double>(rel_sample) /
                                        static_cast<double>(chosen_fmt.sample_rate))
                                     : 0.0;
    return res;
}

std::optional<AlbumBarClickTarget> resolve_album_bar_click(
    const std::shared_ptr<const ContainerHandle> &handle,
    double norm_pos
) {
    if (!handle) return std::nullopt;
    return resolve_album_bar_click(*handle, norm_pos);
}

TrackTransitionKind classify_transition(const QueueItem &current, const QueueItem &next) noexcept {
    if (current.unresolved || next.unresolved || current.is_cd_track || next.is_cd_track) {
        return TrackTransitionKind::SwitchContainer;
    }
    if (!current.album_container || !next.album_container) {
        return TrackTransitionKind::SwitchContainer;
    }
    const bool same_container =
        (current.album_container.get() == next.album_container.get()) ||
        (!current.album_container->canonical_path.empty() &&
         current.album_container->canonical_path == next.album_container->canonical_path);
    if (!same_container) {
        return TrackTransitionKind::SwitchContainer;
    }
    /* Strict native-format hardware reopen across heterogeneous v6 tracks (never silently resample). */
    const TrackAudioFormat cur_fmt = resolve_container_track_format(*current.album_container, current.album_track_vec_index);
    const TrackAudioFormat next_fmt = resolve_container_track_format(*next.album_container, next.album_track_vec_index);
    if (cur_fmt != next_fmt) {
        return TrackTransitionKind::SwitchContainer;
    }
    if (current.end_sample == next.start_sample && next.end_sample > next.start_sample) {
        return TrackTransitionKind::ContiguousSameContainer;
    }
    return TrackTransitionKind::SeekSameContainer;
}

const char *unresolved_reason_label(UnresolvedReason reason) noexcept {
    switch (reason) {
    case UnresolvedReason::None: return "OK";
    case UnresolvedReason::FileMissing: return "File missing";
    case UnresolvedReason::CorruptFile: return "Corrupt file";
    case UnresolvedReason::TrackMissing: return "Track missing in container";
    }
    return "Unresolved";
}

namespace {

std::string build_relative_playlist_uri(
    const std::filesystem::path &base_dir,
    const QueueItem &item
) {
    if (item.file_path.empty()) return {};
    std::error_code ec;
    const auto target_p = u8_to_path(item.file_path);
    std::filesystem::path rel;
    if (!base_dir.empty()) {
        rel = std::filesystem::proximate(target_p, base_dir, ec);
    }
    std::string rel_u8 = (!ec && !rel.empty()) ? normalize_slashes(path_to_u8(rel))
                                               : normalize_slashes(item.file_path);
    if (item.is_album_track && item.track_number > 0) {
        rel_u8 = format_track_uri(rel_u8, static_cast<uint32_t>(item.track_number));
    }
    return rel_u8;
}

std::string build_absolute_playlist_uri(const QueueItem &item) {
    if (item.file_path.empty()) return {};
    const std::string abs_u8 = normalize_slashes(clean_abs_u8(u8_to_path(item.file_path)));
    if (item.is_album_track && item.track_number > 0) {
        return format_track_uri(abs_u8, static_cast<uint32_t>(item.track_number));
    }
    return abs_u8;
}

bool write_text_file_atomic(
    const std::filesystem::path &dst,
    std::string_view content,
    std::string *error_out
) {
    std::error_code ec;
    if (dst.has_parent_path()) {
        std::filesystem::create_directories(dst.parent_path(), ec);
    }
    auto tmp = dst;
    tmp += ".tmp";
    {
        std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
        if (!ofs) {
            if (error_out) *error_out = "Failed opening playlist file for writing: " + path_to_u8(dst);
            return false;
        }
        ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
        ofs.flush();
        if (!ofs) {
            if (error_out) *error_out = "I/O error writing playlist file: " + path_to_u8(dst);
            return false;
        }
    }
    std::filesystem::rename(tmp, dst, ec);
    if (ec) {
        std::filesystem::remove(dst, ec);
        ec.clear();
        std::filesystem::rename(tmp, dst, ec);
        if (ec) {
            std::filesystem::remove(tmp, ec);
            if (error_out) *error_out = "Failed committing playlist file: " + path_to_u8(dst);
            return false;
        }
    }
    return true;
}

QueueItem resolve_playlist_row(
    const RawPlaylistRow &row,
    const std::filesystem::path &playlist_dir,
    std::map<std::string, CachedContainerLoad> &container_cache,
    std::map<std::string, std::filesystem::path> &relocated_cache,
    LazySearchRootIndex &lazy_search
) {
    const ParsedTrackUri rel_parsed = parse_track_uri(trim_ascii(row.relative_uri));
    const ParsedTrackUri abs_parsed = parse_track_uri(trim_ascii(row.absolute_uri));

    std::optional<uint32_t> wanted_track;
    if (rel_parsed.track_number.has_value()) {
        wanted_track = rel_parsed.track_number;
    } else if (abs_parsed.track_number.has_value()) {
        wanted_track = abs_parsed.track_number;
    } else if (row.is_album_track && row.track_number > 0) {
        wanted_track = static_cast<uint32_t>(row.track_number);
    }
    const bool want_album_track = row.is_album_track || wanted_track.has_value();

    std::filesystem::path rel_candidate;
    if (!rel_parsed.file_path.empty()) {
        const auto rp = u8_to_path(rel_parsed.file_path);
        rel_candidate = rp.is_absolute() ? rp.lexically_normal() : (playlist_dir / rp).lexically_normal();
    }
    std::filesystem::path abs_candidate;
    if (!abs_parsed.file_path.empty()) {
        abs_candidate = u8_to_path(abs_parsed.file_path).lexically_normal();
    }

    const std::filesystem::path nominal_missing_path =
        !abs_candidate.empty() ? abs_candidate : rel_candidate;
    const std::string missing_origin_key =
        nominal_missing_path.empty() ? std::string{} : canonical_container_key(path_to_u8(nominal_missing_path));

    /* 3-tier missing-file resolution:
       Tier 1: relative_uri
       Tier 2: absolute_uri
       Tier 3: lazy search_roots filename + album match (cached per moved container) */
    std::filesystem::path found_path;
    std::error_code ec;
    if (!rel_candidate.empty() && std::filesystem::exists(rel_candidate, ec) && !ec) {
        found_path = rel_candidate;
    } else {
        ec.clear();
        if (!abs_candidate.empty() && std::filesystem::exists(abs_candidate, ec) && !ec) {
            found_path = abs_candidate;
        } else {
            ec.clear();
            if (!missing_origin_key.empty()) {
                auto reloc_it = relocated_cache.find(missing_origin_key);
                if (reloc_it != relocated_cache.end()) {
                    found_path = reloc_it->second;
                }
            }
            if (found_path.empty() && !nominal_missing_path.empty()) {
                const std::string wanted_fname = path_to_u8(nominal_missing_path.filename());
                found_path = lazy_search.find_match(wanted_fname, row.album, want_album_track, container_cache);
                if (!found_path.empty() && !missing_origin_key.empty()) {
                    relocated_cache[missing_origin_key] = found_path;
                }
            }
        }
    }

    auto make_unresolved = [&](const std::filesystem::path &keep_path, UnresolvedReason reason, std::string detail) {
        QueueItem qi;
        qi.is_cd_track = false;
        qi.is_album_track = want_album_track;
        qi.unresolved = true;
        qi.unresolved_reason = reason;
        qi.unresolved_detail = std::move(detail);
        qi.file_path = keep_path.empty() ? std::string{} : clean_abs_u8(keep_path);
        qi.track_number = wanted_track.has_value() ? static_cast<int>(*wanted_track) : row.track_number;
        qi.title = row.title;
        qi.artist = row.artist;
        qi.album = row.album;
        qi.duration_sec = row.duration_sec;
        return qi;
    };

    if (found_path.empty()) {
        return make_unresolved(
            nominal_missing_path,
            UnresolvedReason::FileMissing,
            "Audio file not found on disk"
        );
    }

    const std::string found_u8 = clean_abs_u8(found_path);
    const std::string ckey = canonical_container_key(found_u8);
    auto &ce = container_cache[ckey];
    if (!ce.probed) {
        ce.probed = true;
        const std::string ext = ascii_to_lower(path_to_u8(found_path.extension()));
        if (is_chunked_container_file(found_u8.c_str())) {
            ce.is_v6 = true;
            ce.handle = load_container_handle(found_u8, &ce.error);
            ce.corrupt = (ce.handle == nullptr);
        } else if (want_album_track && ext == ".7zlaf") {
            /* A #track=N reference pointing at a corrupt/truncated .7zlaf file */
            std::string verr;
            if (!verify_standalone_file_not_corrupt(found_path, verr)) {
                ce.corrupt = true;
                ce.error = std::move(verr);
            }
        } else {
            std::string verr;
            if (!verify_standalone_file_not_corrupt(found_path, verr)) {
                ce.corrupt = true;
                ce.error = std::move(verr);
            }
        }
    }

    if (ce.corrupt) {
        return make_unresolved(found_path, UnresolvedReason::CorruptFile, ce.error);
    }

    if (ce.is_v6 && ce.handle) {
        const uint32_t target_trk = wanted_track.value_or(1u);
        const int vec_idx = ce.handle->find_track_vec_index_by_number(target_trk);
        if (vec_idx < 0) {
            return make_unresolved(
                found_path,
                UnresolvedReason::TrackMissing,
                "Track " + std::to_string(target_trk) + " does not exist in 7ZLAF v6 container"
            );
        }
        return build_container_queue_item(ce.handle, static_cast<uint32_t>(vec_idx), want_album_track);
    }

    if (wanted_track.has_value()) {
        /* Requested #track=N against a non-v6 single-track file */
        if (*wanted_track != 1u) {
            return make_unresolved(
                found_path,
                UnresolvedReason::TrackMissing,
                "Requested #track=" + std::to_string(*wanted_track) + " on a single-track non-v6 file"
            );
        }
    }

    QueueItem qi;
    qi.is_cd_track = false;
    qi.is_album_track = false;
    qi.unresolved = false;
    qi.unresolved_reason = UnresolvedReason::None;
    qi.file_path = found_u8;
    qi.track_number = row.track_number;
    qi.title = row.title;
    qi.artist = row.artist;
    qi.album = row.album;
    qi.duration_sec = row.duration_sec;
    return qi;
}

bool resolve_raw_playlist_rows(
    const std::vector<RawPlaylistRow> &rows,
    const std::filesystem::path &playlist_dir,
    const std::vector<std::string> &search_roots,
    std::vector<QueueItem> &out_items
) {
    out_items.clear();
    out_items.reserve(rows.size());
    std::map<std::string, CachedContainerLoad> container_cache;
    std::map<std::string, std::filesystem::path> relocated_cache;
    LazySearchRootIndex lazy_search(search_roots);

    for (const auto &r : rows) {
        out_items.push_back(resolve_playlist_row(r, playlist_dir, container_cache, relocated_cache, lazy_search));
    }
    return true;
}

} // namespace

bool save_playlist_zlafpl(
    std::string_view playlist_path,
    const std::vector<QueueItem> &items,
    std::string_view playlist_name,
    std::string *error_out
) {
    const auto dst = u8_to_path(trim_ascii(playlist_path));
    if (dst.empty()) {
        if (error_out) *error_out = "Empty .zlafpl playlist path";
        return false;
    }
    std::error_code ec;
    const auto base_dir = std::filesystem::absolute(dst, ec).parent_path();

    JsonArray arr;
    arr.reserve(items.size());
    for (const auto &item : items) {
        if (item.is_cd_track) continue;
        JsonObject row;
        row["relative_uri"] = JsonValue(build_relative_playlist_uri(base_dir, item));
        row["absolute_uri"] = JsonValue(build_absolute_playlist_uri(item));
        row["is_album_track"] = JsonValue(item.is_album_track);
        if (item.track_number > 0) row["track_number"] = JsonValue(item.track_number);
        if (!item.title.empty()) row["title"] = JsonValue(item.title);
        if (!item.artist.empty()) row["artist"] = JsonValue(item.artist);
        if (!item.album.empty()) row["album"] = JsonValue(item.album);
        if (item.duration_sec > 0.0) row["duration_sec"] = JsonValue(item.duration_sec);
        arr.emplace_back(std::move(row));
    }

    JsonObject root;
    root["format"] = JsonValue("zlafpl");
    root["schema_version"] = JsonValue(1);
    const std::string nm = trim_ascii(playlist_name).empty()
                               ? path_to_u8(dst.stem())
                               : trim_ascii(playlist_name);
    root["name"] = JsonValue(nm);
    root["items"] = JsonValue(std::move(arr));

    const std::string json_text = serialize_json(JsonValue(std::move(root)), true);
    return write_text_file_atomic(dst, json_text, error_out);
}

bool save_playlist_m3u8(
    std::string_view playlist_path,
    const std::vector<QueueItem> &items,
    std::string *error_out
) {
    const auto dst = u8_to_path(trim_ascii(playlist_path));
    if (dst.empty()) {
        if (error_out) *error_out = "Empty .m3u8 playlist path";
        return false;
    }
    std::error_code ec;
    const auto base_dir = std::filesystem::absolute(dst, ec).parent_path();

    std::string out = "#EXTM3U\n";
    for (const auto &item : items) {
        if (item.is_cd_track) continue;
        const std::string rel_uri = build_relative_playlist_uri(base_dir, item);
        const std::string abs_uri = build_absolute_playlist_uri(item);
        if (rel_uri.empty() && abs_uri.empty()) continue;

        JsonObject meta;
        meta["abs"] = JsonValue(abs_uri);
        meta["is_album"] = JsonValue(item.is_album_track);
        if (item.track_number > 0) meta["track"] = JsonValue(item.track_number);
        if (!item.title.empty()) meta["title"] = JsonValue(item.title);
        if (!item.artist.empty()) meta["artist"] = JsonValue(item.artist);
        if (!item.album.empty()) meta["album"] = JsonValue(item.album);
        if (item.duration_sec > 0.0) meta["dur"] = JsonValue(item.duration_sec);
        out += "#EXTZLAF:" + serialize_json(JsonValue(std::move(meta)), false) + "\n";

        const int dur_sec = item.duration_sec > 0.0 ? static_cast<int>(std::llround(item.duration_sec)) : -1;
        std::string disp = trim_ascii(item.title);
        if (disp.empty()) disp = path_to_u8(u8_to_path(item.file_path).stem());
        if (!trim_ascii(item.artist).empty()) {
            disp = trim_ascii(item.artist) + " - " + disp;
        }
        /* Strip newlines so #EXTINF stays strictly single-line */
        for (char &c : disp) {
            if (c == '\r' || c == '\n') c = ' ';
        }
        out += "#EXTINF:" + std::to_string(dur_sec) + "," + disp + "\n";
        out += (rel_uri.empty() ? abs_uri : rel_uri) + "\n";
    }
    return write_text_file_atomic(dst, out, error_out);
}

bool save_playlist_file(
    std::string_view playlist_path,
    const std::vector<QueueItem> &items,
    std::string_view playlist_name,
    std::string *error_out
) {
    const std::string ext = ascii_to_lower(path_to_u8(u8_to_path(trim_ascii(playlist_path)).extension()));
    if (ext == ".m3u8" || ext == ".m3u") {
        return save_playlist_m3u8(playlist_path, items, error_out);
    }
    return save_playlist_zlafpl(playlist_path, items, playlist_name, error_out);
}

bool load_playlist_file(
    std::string_view playlist_path,
    std::vector<QueueItem> &out_items,
    const std::vector<std::string> &search_roots,
    std::string *error_out
) {
    out_items.clear();
    if (error_out) error_out->clear();

    const auto src_path = u8_to_path(trim_ascii(playlist_path));
    std::error_code ec;
    if (src_path.empty() || !std::filesystem::exists(src_path, ec) || ec) {
        if (error_out) *error_out = "Playlist file not found";
        return false;
    }

    std::ifstream ifs(src_path, std::ios::binary);
    if (!ifs) {
        if (error_out) *error_out = "Failed opening playlist file";
        return false;
    }
    std::string raw((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    /* Strip UTF-8 BOM if present */
    if (raw.size() >= 3 &&
        static_cast<uint8_t>(raw[0]) == 0xEF &&
        static_cast<uint8_t>(raw[1]) == 0xBB &&
        static_cast<uint8_t>(raw[2]) == 0xBF) {
        raw.erase(0, 3);
    }

    const auto playlist_dir = std::filesystem::absolute(src_path, ec).parent_path();
    const std::string ext = ascii_to_lower(path_to_u8(src_path.extension()));
    const std::string trimmed = trim_ascii(raw);

    const bool is_json = (ext == ".zlafpl") || (!trimmed.empty() && trimmed.front() == '{');
    std::vector<RawPlaylistRow> rows;

    if (is_json) {
        JsonValue doc;
        std::string jerr;
        if (!parse_json(trimmed, doc, &jerr) || !doc.is_object()) {
            if (error_out) *error_out = jerr.empty() ? "Invalid .zlafpl JSON object" : jerr;
            return false;
        }
        const JsonValue &fmt = doc.field("format");
        if (!fmt.is_null() && (!fmt.is_string() || fmt.as_string() != "zlafpl")) {
            if (error_out) *error_out = "Unsupported JSON playlist format";
            return false;
        }
        const JsonValue &sv = doc.field("schema_version");
        if (!sv.is_null() && sv.as_int(0) != 1) {
            if (error_out) *error_out = "Unsupported .zlafpl schema_version";
            return false;
        }
        const JsonValue &items_val = doc.field("items");
        if (!items_val.is_array()) {
            if (error_out) *error_out = "Missing 'items' array in .zlafpl playlist";
            return false;
        }
        for (const auto &v : items_val.as_array()) {
            if (!v.is_object()) continue;
            RawPlaylistRow r;
            r.relative_uri = trim_ascii(v.field("relative_uri").as_string());
            r.absolute_uri = trim_ascii(v.field("absolute_uri").as_string());
            if (r.relative_uri.empty() && r.absolute_uri.empty()) {
                r.relative_uri = trim_ascii(v.field("uri").as_string());
            }
            if (r.relative_uri.empty() && r.absolute_uri.empty()) continue;
            r.is_album_track = v.field("is_album_track").as_bool(false);
            r.track_number = v.field("track_number").as_int(0);
            r.title = trim_ascii(v.field("title").as_string());
            r.artist = trim_ascii(v.field("artist").as_string());
            r.album = trim_ascii(v.field("album").as_string());
            r.duration_sec = std::max(0.0, v.field("duration_sec").as_double(0.0));
            rows.push_back(std::move(r));
        }
    } else {
        std::istringstream iss(raw);
        std::string line;
        std::optional<JsonValue> pending_extzlaf;
        double pending_extinf_dur = 0.0;
        std::string pending_extinf_title;
        std::string pending_extinf_artist;

        while (std::getline(iss, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            const std::string t = trim_ascii(line);
            if (t.empty()) continue;
            if (ascii_istarts_with(t, "#EXTM3U")) {
                continue;
            }
            if (ascii_istarts_with(t, "#EXTZLAF:")) {
                JsonValue meta_doc;
                if (parse_json(t.substr(9), meta_doc) && meta_doc.is_object()) {
                    pending_extzlaf = std::move(meta_doc);
                }
                continue;
            }
            if (ascii_istarts_with(t, "#EXTINF:")) {
                const std::string_view rest = std::string_view(t).substr(8);
                const size_t comma = rest.find(',');
                if (comma != std::string_view::npos) {
                    const std::string dur_s = trim_ascii(rest.substr(0, comma));
                    const double d = std::strtod(dur_s.c_str(), nullptr);
                    pending_extinf_dur = (std::isfinite(d) && d > 0.0) ? d : 0.0;
                    const std::string label = trim_ascii(rest.substr(comma + 1));
                    const size_t dash = label.find(" - ");
                    if (dash != std::string::npos) {
                        pending_extinf_artist = trim_ascii(label.substr(0, dash));
                        pending_extinf_title = trim_ascii(label.substr(dash + 3));
                    } else {
                        pending_extinf_title = label;
                    }
                }
                continue;
            }
            if (t.front() == '#') {
                continue;
            }

            RawPlaylistRow r;
            const auto parsed_line = parse_track_uri(t);
            const auto lp = u8_to_path(parsed_line.file_path);
            if (lp.is_absolute()) {
                r.absolute_uri = t;
            } else {
                r.relative_uri = t;
            }
            r.duration_sec = pending_extinf_dur;
            r.title = pending_extinf_title;
            r.artist = pending_extinf_artist;

            if (pending_extzlaf.has_value()) {
                const JsonValue &m = *pending_extzlaf;
                const std::string abs_s = trim_ascii(m.field("abs").as_string());
                if (!abs_s.empty() && r.absolute_uri.empty()) r.absolute_uri = abs_s;
                r.is_album_track = m.field("is_album").as_bool(false);
                r.track_number = m.field("track").as_int(0);
                const std::string mt = trim_ascii(m.field("title").as_string());
                const std::string ma = trim_ascii(m.field("artist").as_string());
                const std::string mal = trim_ascii(m.field("album").as_string());
                if (!mt.empty()) r.title = mt;
                if (!ma.empty()) r.artist = ma;
                if (!mal.empty()) r.album = mal;
                const double md = m.field("dur").as_double(0.0);
                if (md > 0.0) r.duration_sec = md;
            }

            rows.push_back(std::move(r));
            pending_extzlaf.reset();
            pending_extinf_dur = 0.0;
            pending_extinf_title.clear();
            pending_extinf_artist.clear();
        }
    }

    return resolve_raw_playlist_rows(rows, playlist_dir, search_roots, out_items);
}

ReplayGainResolution resolve_replaygain_for_queue_item(
    std::string_view rg_mode,
    bool exclusive_mode,
    bool cd_dsp_bypass,
    bool shuffle_enabled,
    const AudioQueue *queue,
    int queue_index,
    const QueueItem &item,
    const TrackMetadataInfo *optional_meta
) {
    ReplayGainResolution res;
    if (should_bypass_all_dsp(exclusive_mode, item.is_cd_track, cd_dsp_bypass)) {
        return res;
    }

    const std::string mode = normalize_replaygain_mode(rg_mode);
    if (mode == "off") {
        return res;
    }

    std::optional<double> track_db = item.replaygain_track_db;
    std::optional<double> track_peak = item.replaygain_track_peak;
    std::optional<double> album_db = item.replaygain_album_db;
    std::optional<double> album_peak = item.replaygain_album_peak;

    if (item.album_container) {
        if (!album_db.has_value() && item.album_container->album_meta.has_replaygain_album_db) {
            album_db = item.album_container->album_meta.replaygain_album_db;
        }
        if (!album_peak.has_value() && item.album_container->album_meta.has_replaygain_album_peak) {
            album_peak = item.album_container->album_meta.replaygain_album_peak;
        }
        if (item.album_track_vec_index < item.album_container->tracks.size()) {
            const auto &tr = item.album_container->tracks[item.album_track_vec_index];
            if (!track_db.has_value() && tr.has_replaygain_track_db) {
                track_db = tr.replaygain_track_db;
            }
            if (!track_peak.has_value() && tr.has_replaygain_track_peak) {
                track_peak = tr.replaygain_track_peak;
            }
        }
    }

    if (optional_meta) {
        if (!track_db.has_value()) {
            track_db = parse_rg_db_string(optional_meta->tag_value("replaygain_track_gain"));
        }
        if (!track_peak.has_value()) {
            track_peak = parse_rg_peak_string(optional_meta->tag_value("replaygain_track_peak"));
        }
        if (!album_db.has_value()) {
            album_db = parse_rg_db_string(optional_meta->tag_value("replaygain_album_gain"));
        }
        if (!album_peak.has_value()) {
            album_peak = parse_rg_peak_string(optional_meta->tag_value("replaygain_album_peak"));
        }
    }

    bool prefer_album = false;
    if (mode == "album") {
        prefer_album = true;
    } else if (mode == "track") {
        prefer_album = false;
    } else if (mode == "auto") {
        if (shuffle_enabled) {
            prefer_album = false;
        } else if (queue && queue_index >= 0 && queue_index < static_cast<int>(queue->items.size())) {
            const auto &cur = queue->items[static_cast<size_t>(queue_index)];
            const bool next_seq =
                (queue_index + 1 < static_cast<int>(queue->items.size())) &&
                is_sequential_neighbor(cur, queue->items[static_cast<size_t>(queue_index + 1)]);
            const bool prev_seq =
                (queue_index > 0) &&
                is_sequential_neighbor(queue->items[static_cast<size_t>(queue_index - 1)], cur);
            prefer_album = (next_seq || prev_seq);
        }
    }

    if (prefer_album) {
        if (album_db.has_value()) {
            res.active = true;
            res.used_album_gain = true;
            res.gain_db = *album_db;
            res.peak_linear = album_peak.value_or(track_peak.value_or(1.0));
            return res;
        }
        if (track_db.has_value()) {
            res.active = true;
            res.used_album_gain = false;
            res.gain_db = *track_db;
            res.peak_linear = track_peak.value_or(1.0);
            return res;
        }
    } else {
        if (track_db.has_value()) {
            res.active = true;
            res.used_album_gain = false;
            res.gain_db = *track_db;
            res.peak_linear = track_peak.value_or(1.0);
            return res;
        }
        if (album_db.has_value()) {
            res.active = true;
            res.used_album_gain = true;
            res.gain_db = *album_db;
            res.peak_linear = album_peak.value_or(1.0);
            return res;
        }
    }
    return res;
}

bool apply_shared_replaygain_and_microfade_pcm(
    uint8_t *pcm_inout,
    size_t frame_count,
    uint32_t sample_rate,
    uint16_t channels,
    uint16_t sample_width,
    bool exclusive_mode,
    bool is_cd_track,
    bool cd_dsp_bypass,
    bool rg_active,
    double rg_gain_db,
    bool limiter_enabled,
    uint32_t &microfade_frame_cursor,
    uint32_t microfade_total_frames
) {
    if (!pcm_inout || frame_count == 0 || channels == 0 || sample_width == 0) {
        return false;
    }
    /* CRITICAL (docs/AI_RULES.md): strict zero-DSP bit-perfect bypass in Exclusive or CD DSP-bypass mode! */
    if (should_bypass_all_dsp(exclusive_mode, is_cd_track, cd_dsp_bypass)) {
        return false;
    }

    const bool need_fade = (microfade_total_frames > 0 && microfade_frame_cursor < microfade_total_frames);
    const bool need_rg = rg_active && (std::fabs(rg_gain_db) > 1e-6 || limiter_enabled);
    if (!need_rg && !need_fade) {
        return false;
    }

    std::vector<float> f32(frame_count * static_cast<size_t>(channels));
    for (size_t f = 0; f < frame_count; ++f) {
        for (uint16_t c = 0; c < channels; ++c) {
            const size_t idx = f * static_cast<size_t>(channels) + c;
            f32[idx] = read_pcm_f32(pcm_inout + idx * sample_width, sample_width);
        }
    }

    if (need_rg) {
        if (limiter_enabled) {
            zlaf_album_rg_apply_limiter_f32(
                f32.data(),
                frame_count,
                sample_rate > 0 ? sample_rate : 44100u,
                channels,
                rg_gain_db,
                -0.3
            );
        } else {
            const float lin = static_cast<float>(std::pow(10.0, rg_gain_db / 20.0));
            for (float &s : f32) {
                s *= lin;
            }
        }
    }

    if (need_fade) {
        const float inv_n = 1.0f / static_cast<float>(microfade_total_frames);
        for (size_t f = 0; f < frame_count && microfade_frame_cursor < microfade_total_frames; ++f) {
            const float ramp = static_cast<float>(microfade_frame_cursor + 1u) * inv_n;
            for (uint16_t c = 0; c < channels; ++c) {
                f32[f * static_cast<size_t>(channels) + c] *= ramp;
            }
            ++microfade_frame_cursor;
        }
    }

    for (size_t f = 0; f < frame_count; ++f) {
        for (uint16_t c = 0; c < channels; ++c) {
            const size_t idx = f * static_cast<size_t>(channels) + c;
            write_pcm_f32(pcm_inout + idx * sample_width, sample_width, f32[idx]);
        }
    }
    return true;
}

bool pack_album_files_with_options(
    const std::vector<std::string> &input_paths,
    std::string_view out_path,
    const zlaf_album_metadata_t *album_meta,
    const std::vector<zlaf_album_track_info_t> *track_overrides,
    const AlbumPackOptions &options,
    std::string *error_out,
    zlaf_v7_encode_stats_t *v7_stats_out
) {
    if (error_out) error_out->clear();
    if (v7_stats_out) std::memset(v7_stats_out, 0, sizeof(*v7_stats_out));
    if (input_paths.empty() || out_path.empty()) {
        if (error_out) *error_out = "No input files or output path supplied for album pack.";
        return false;
    }

    const std::string out_u8(out_path);
    std::vector<const char *> ptrs;
    ptrs.reserve(input_paths.size());
    for (const auto &p : input_paths) {
        ptrs.push_back(p.c_str());
    }
    const zlaf_album_track_info_t *ovr_ptr =
        (track_overrides && track_overrides->size() == input_paths.size())
            ? track_overrides->data()
            : nullptr;

    char err_buf[512]{};
    if (options.use_v7) {
        struct DecodedV7Track {
            std::vector<uint8_t> pcm;
            std::vector<uint8_t> artwork;
            std::string artwork_mime;
            uint32_t sample_rate = 0;
            uint16_t channels = 0;
            uint16_t bit_depth = 0;
            zlaf_album_track_info_t meta{};
        };

        auto copy_cstr_buf = [](char *dst, size_t cap, std::string_view src) {
            if (!dst || cap == 0) return;
            const size_t n = std::min(cap - 1, src.size());
            if (n > 0) std::memcpy(dst, src.data(), n);
            dst[n] = '\0';
        };

        auto apply_tags_json_to_v7_meta = [&](const char *tags_json, size_t tags_len, zlaf_album_track_info_t &tmeta, zlaf_album_metadata_t &am) {
            if (!tags_json || tags_len == 0) return;
            JsonValue doc;
            if (!parse_json(std::string_view(tags_json, tags_len), doc) || !doc.is_object()) return;
            auto get_ci = [&](std::string_view key) -> std::string {
                for (const auto &[k, v] : doc.as_object()) {
                    if (ascii_iequals(k, key)) return trim_ascii(v.as_string());
                }
                return {};
            };
            if (!tmeta.title[0]) {
                const std::string s = get_ci("title");
                if (!s.empty()) copy_cstr_buf(tmeta.title, sizeof(tmeta.title), s);
            }
            if (!tmeta.artist[0]) {
                const std::string s = get_ci("artist");
                if (!s.empty()) copy_cstr_buf(tmeta.artist, sizeof(tmeta.artist), s);
            }
            if (!tmeta.isrc[0]) {
                const std::string s = get_ci("isrc");
                if (!s.empty()) copy_cstr_buf(tmeta.isrc, sizeof(tmeta.isrc), s);
            }
            if (tmeta.index == 0) {
                const std::string trk_s = get_ci("tracknumber");
                if (!trk_s.empty()) {
                    const long tv = std::strtol(trk_s.c_str(), nullptr, 10);
                    if (tv > 0) tmeta.index = static_cast<uint32_t>(tv);
                }
            }
            if (!tmeta.has_replaygain_track_db) {
                if (const auto rg = parse_rg_db_string(get_ci("replaygain_track_gain"))) {
                    tmeta.has_replaygain_track_db = 1;
                    tmeta.replaygain_track_db = *rg;
                }
            }
            if (!tmeta.has_replaygain_track_peak) {
                if (const auto pk = parse_rg_peak_string(get_ci("replaygain_track_peak"))) {
                    tmeta.has_replaygain_track_peak = 1;
                    tmeta.replaygain_track_peak = *pk;
                }
            }
            if (!am.album[0]) {
                const std::string s = get_ci("album");
                if (!s.empty()) copy_cstr_buf(am.album, sizeof(am.album), s);
            }
            if (!am.album_artist[0]) {
                std::string s = get_ci("album_artist");
                if (s.empty()) s = get_ci("albumartist");
                if (!s.empty()) copy_cstr_buf(am.album_artist, sizeof(am.album_artist), s);
            }
            if (!am.release_date[0]) {
                std::string s = get_ci("date");
                if (s.empty()) s = get_ci("year");
                if (!s.empty()) copy_cstr_buf(am.release_date, sizeof(am.release_date), s);
            }
            if (!am.genre[0]) {
                const std::string s = get_ci("genre");
                if (!s.empty()) copy_cstr_buf(am.genre, sizeof(am.genre), s);
            }
            if (!am.has_replaygain_album_db) {
                if (const auto rg = parse_rg_db_string(get_ci("replaygain_album_gain"))) {
                    am.has_replaygain_album_db = 1;
                    am.replaygain_album_db = *rg;
                }
            }
            if (!am.has_replaygain_album_peak) {
                if (const auto pk = parse_rg_peak_string(get_ci("replaygain_album_peak"))) {
                    am.has_replaygain_album_peak = 1;
                    am.replaygain_album_peak = *pk;
                }
            }
        };

        const auto t0 = std::chrono::steady_clock::now();
        auto elapsed_ms_now = [&]() -> uint64_t {
            return static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - t0
                ).count()
            );
        };
        float last_p = 0.0f;
        auto emit_v7 = [&](zlaf_encode_progress_event_t &ev) {
            if (ev.progress_01 < last_p) ev.progress_01 = last_p;
            else last_p = ev.progress_01;
            ev.struct_size = static_cast<uint32_t>(sizeof(zlaf_encode_progress_event_t));
            if (ev.cumulative_elapsed_ms == 0) ev.cumulative_elapsed_ms = elapsed_ms_now();
            if (options.progress_cb && ev.message[0]) {
                options.progress_cb(ev.message, options.progress_user_data);
            }
            if (options.event_cb) {
                options.event_cb(&ev, options.event_user_data);
            }
        };

        zlaf_album_metadata_t am{};
        if (album_meta) am = *album_meta;
        std::vector<DecodedV7Track> decoded_tracks;
        uint32_t uniform_sr = 0;
        uint16_t uniform_ch = 0;
        uint16_t uniform_bd = 0;
        uint64_t total_frames = 0;
        uint64_t total_pcm_bytes = 0;
        size_t art_track_count = 0;

        auto ensure_uniform_format = [&](size_t ti_1based, uint32_t sr, uint16_t ch, uint16_t bd) -> bool {
            if (sr == 0 || ch == 0 || (bd != 8u && bd != 16u && bd != 24u && bd != 32u)) {
                if (error_out) {
                    *error_out = "Unsupported audio format in track " + std::to_string(ti_1based) +
                                 " (" + std::to_string(sr) + " Hz, " + std::to_string(bd) +
                                 "-bit, " + std::to_string(ch) + " ch).";
                }
                return false;
            }
            if (uniform_sr == 0) {
                uniform_sr = sr;
                uniform_ch = ch;
                uniform_bd = bd;
                return true;
            }
            if (sr != uniform_sr || ch != uniform_ch || bd != uniform_bd) {
                if (error_out) {
                    *error_out = "V7 album pack requires uniform audio format across tracks: track " +
                                 std::to_string(ti_1based) + " is " + std::to_string(sr) + " Hz / " +
                                 std::to_string(bd) + "-bit / " + std::to_string(ch) +
                                 " ch, expected " + std::to_string(uniform_sr) + " Hz / " +
                                 std::to_string(uniform_bd) + "-bit / " + std::to_string(uniform_ch) + " ch.";
                }
                return false;
            }
            return true;
        };

        auto convert_signed_i8_to_u8 = [](uint8_t *pcm, size_t len, uint16_t sw) {
            if (sw == 1u && pcm) {
                for (size_t k = 0; k < len; ++k) pcm[k] ^= 0x80u;
            }
        };

        const std::string first_ext = ascii_to_lower(path_to_u8(u8_to_path(input_paths[0]).extension()));
        if (input_paths.size() == 1 && first_ext == ".cue") {
            if (options.cancel_flag && *options.cancel_flag) {
                if (error_out) *error_out = "Operation cancelled.";
                return false;
            }
            zlaf_cue_sheet_t cue{};
            const int crc = zlaf_cue_parse_file(input_paths[0].c_str(), 0, &cue, err_buf, sizeof(err_buf));
            if (crc != ZLAF_OK) {
                if (error_out) *error_out = err_buf[0] ? std::string(err_buf) : ("Failed parsing CUE sheet: " + std::string(zlaf_status_message(crc)));
                return false;
            }
            if (!am.album[0] && cue.album[0]) copy_cstr_buf(am.album, sizeof(am.album), cue.album);
            if (!am.album_artist[0] && cue.performer[0]) copy_cstr_buf(am.album_artist, sizeof(am.album_artist), cue.performer);
            if (!am.release_date[0] && cue.date[0]) copy_cstr_buf(am.release_date, sizeof(am.release_date), cue.date);
            if (!am.genre[0] && cue.genre[0]) copy_cstr_buf(am.genre, sizeof(am.genre), cue.genre);
            if (!am.has_disc_number && cue.disc_number > 0) { am.has_disc_number = 1; am.disc_number = cue.disc_number; }
            if (!am.has_disc_total && cue.disc_total > 0) { am.has_disc_total = 1; am.disc_total = cue.disc_total; }

            if (cue.track_count == 0 || !cue.tracks || !cue.audio_file_utf8[0]) {
                zlaf_album_free_cue(&cue);
                if (error_out) *error_out = "CUE sheet contains no audio tracks or backing file.";
                return false;
            }

            {
                zlaf_encode_progress_event_t ev{};
                ev.phase = ZLAF_PHASE_PROBE;
                ev.progress_01 = 0.05f;
                copy_cstr_buf(ev.source_path, sizeof(ev.source_path), cue.audio_file_utf8);
                copy_cstr_buf(ev.container_version, sizeof(ev.container_version), "V7");
                copy_cstr_buf(ev.message, sizeof(ev.message),
                              "Stage 1/6 Decoding CUE backing audio (" + std::to_string(cue.track_count) + " tracks)...");
                emit_v7(ev);
            }

            zlaf_decoded_audio_t dec{};
            const int drc = zlaf_decode_any_audio_file(
                cue.audio_file_utf8, 0, options.cancel_flag, &dec, err_buf, sizeof(err_buf)
            );
            if (drc != ZLAF_OK) {
                zlaf_album_free_cue(&cue);
                if (error_out) *error_out = err_buf[0] ? std::string(err_buf) : ("Failed decoding CUE backing audio: " + std::string(zlaf_status_message(drc)));
                return false;
            }
            const uint16_t sw = dec.info.sample_width;
            const uint16_t bd = static_cast<uint16_t>(sw * 8u);
            if (!ensure_uniform_format(1, dec.info.sample_rate, dec.info.channels, bd)) {
                zlaf_free_decoded_audio(&dec);
                zlaf_album_free_cue(&cue);
                return false;
            }
            convert_signed_i8_to_u8(dec.pcm_data, dec.pcm_len, sw);
            const size_t fb = static_cast<size_t>(dec.info.channels) * sw;
            const uint64_t avail_frames = (fb > 0) ? (dec.pcm_len / fb) : 0;

            zlaf_album_track_info_t dummy_meta{};
            apply_tags_json_to_v7_meta(dec.info.tags_json, dec.info.tags_json_len, dummy_meta, am);
            std::vector<uint8_t> shared_art;
            std::string shared_art_mime = dec.info.artwork_mime;
            if (dec.info.artwork_data && dec.info.artwork_len > 0) {
                shared_art.assign(dec.info.artwork_data, dec.info.artwork_data + dec.info.artwork_len);
            }

            decoded_tracks.reserve(cue.track_count);
            for (uint32_t i = 0; i < cue.track_count; ++i) {
                if (options.cancel_flag && *options.cancel_flag) {
                    zlaf_free_decoded_audio(&dec);
                    zlaf_album_free_cue(&cue);
                    if (error_out) *error_out = "Operation cancelled.";
                    return false;
                }
                const uint64_t s0 = std::min<uint64_t>(cue.tracks[i].start_sample, avail_frames);
                const uint64_t s1 = (cue.tracks[i].end_sample > cue.tracks[i].start_sample)
                                        ? std::min<uint64_t>(cue.tracks[i].end_sample, avail_frames)
                                        : avail_frames;
                if (s1 <= s0) continue;
                DecodedV7Track dt;
                dt.sample_rate = uniform_sr;
                dt.channels = uniform_ch;
                dt.bit_depth = uniform_bd;
                dt.meta = cue.tracks[i];
                if (dt.meta.index == 0) dt.meta.index = i + 1u;
                dt.pcm.assign(dec.pcm_data + static_cast<size_t>(s0) * fb,
                              dec.pcm_data + static_cast<size_t>(s1) * fb);
                if (!shared_art.empty()) {
                    dt.artwork = shared_art;
                    dt.artwork_mime = shared_art_mime;
                    ++art_track_count;
                }
                total_frames += (s1 - s0);
                total_pcm_bytes += dt.pcm.size();
                decoded_tracks.push_back(std::move(dt));

                zlaf_encode_progress_event_t ev{};
                ev.phase = ZLAF_PHASE_PROBE;
                ev.progress_01 = 0.05f + 0.13f * (static_cast<float>(i + 1u) / static_cast<float>(cue.track_count));
                ev.sample_rate = uniform_sr;
                ev.bits_per_sample = uniform_bd;
                ev.channels = uniform_ch;
                ev.total_pcm_frames = s1 - s0;
                copy_cstr_buf(ev.source_path, sizeof(ev.source_path), cue.audio_file_utf8);
                copy_cstr_buf(ev.container_version, sizeof(ev.container_version), "V7");
                copy_cstr_buf(ev.message, sizeof(ev.message),
                              "Stage 1/6 Slicing CUE track " + std::to_string(i + 1u) + "/" +
                              std::to_string(cue.track_count) + "...");
                emit_v7(ev);
            }
            zlaf_free_decoded_audio(&dec);
            zlaf_album_free_cue(&cue);
        } else {
            decoded_tracks.reserve(input_paths.size());
            for (size_t i = 0; i < input_paths.size(); ++i) {
                if (options.cancel_flag && *options.cancel_flag) {
                    if (error_out) *error_out = "Operation cancelled.";
                    return false;
                }
                zlaf_decoded_audio_t dec{};
                err_buf[0] = '\0';
                const int drc = zlaf_decode_any_audio_file(
                    input_paths[i].c_str(), 0, options.cancel_flag, &dec, err_buf, sizeof(err_buf)
                );
                if (drc != ZLAF_OK) {
                    if (error_out) {
                        *error_out = err_buf[0]
                                         ? std::string(err_buf)
                                         : ("Failed decoding track " + std::to_string(i + 1) +
                                            " (" + input_paths[i] + "): " + zlaf_status_message(drc));
                    }
                    return false;
                }
                const uint16_t sw = dec.info.sample_width;
                const uint16_t bd = static_cast<uint16_t>(sw * 8u);
                if (!ensure_uniform_format(i + 1, dec.info.sample_rate, dec.info.channels, bd)) {
                    zlaf_free_decoded_audio(&dec);
                    return false;
                }
                convert_signed_i8_to_u8(dec.pcm_data, dec.pcm_len, sw);

                DecodedV7Track dt;
                dt.sample_rate = dec.info.sample_rate;
                dt.channels = dec.info.channels;
                dt.bit_depth = bd;
                if (ovr_ptr) {
                    dt.meta = ovr_ptr[i];
                }
                apply_tags_json_to_v7_meta(dec.info.tags_json, dec.info.tags_json_len, dt.meta, am);
                if (dt.meta.index == 0) {
                    dt.meta.index = static_cast<uint32_t>(i + 1);
                }
                if (!dt.meta.title[0]) {
                    copy_cstr_buf(dt.meta.title, sizeof(dt.meta.title), path_to_u8(u8_to_path(input_paths[i]).stem()));
                }
                dt.pcm.assign(dec.pcm_data, dec.pcm_data + dec.pcm_len);
                if (dec.info.artwork_data && dec.info.artwork_len > 0) {
                    dt.artwork.assign(dec.info.artwork_data, dec.info.artwork_data + dec.info.artwork_len);
                    dt.artwork_mime = dec.info.artwork_mime;
                    ++art_track_count;
                }
                const size_t fb = static_cast<size_t>(dec.info.channels) * sw;
                const uint64_t tframes = (fb > 0) ? (dec.pcm_len / fb) : 0;
                zlaf_free_decoded_audio(&dec);

                if (tframes == 0) continue;
                total_frames += tframes;
                total_pcm_bytes += dt.pcm.size();
                decoded_tracks.push_back(std::move(dt));

                zlaf_encode_progress_event_t ev{};
                ev.phase = ZLAF_PHASE_PROBE;
                ev.progress_01 = 0.18f * (static_cast<float>(i + 1) / static_cast<float>(input_paths.size()));
                ev.sample_rate = uniform_sr;
                ev.bits_per_sample = uniform_bd;
                ev.channels = uniform_ch;
                ev.total_pcm_frames = tframes;
                copy_cstr_buf(ev.source_path, sizeof(ev.source_path), input_paths[i]);
                copy_cstr_buf(ev.container_version, sizeof(ev.container_version), "V7");
                copy_cstr_buf(ev.message, sizeof(ev.message),
                              "Stage 1/6 Probing & decoding track " + std::to_string(i + 1) + "/" +
                              std::to_string(input_paths.size()) + "...");
                emit_v7(ev);
            }
        }

        if (decoded_tracks.empty()) {
            if (error_out) *error_out = "No non-empty audio tracks to pack into 7ZLAF v7.";
            return false;
        }

        const uint32_t eff_chunk_ms = static_cast<uint32_t>(normalize_v7_chunk_ms(static_cast<int>(options.v7_chunk_ms)));
        const int32_t eff_workers = normalize_v7_decode_workers(static_cast<int>(options.worker_threads));
        const std::string eff_profile = resolve_effective_encoder_profile(ZLAF_BACKEND_V7_CHUNKED, options.profile_name);
        int32_t eff_profile_id = ZLAF_V7_PROFILE_FAST;
        if (ascii_iequals(eff_profile, "Insane")) {
            eff_profile_id = ZLAF_V7_PROFILE_INSANE;
        } else if (ascii_iequals(eff_profile, "Aggressive")) {
            eff_profile_id = ZLAF_V7_PROFILE_AGGRESSIVE;
        }
        const char *simd_isa = zlaf_v7_simd_isa();

        {
            zlaf_encode_progress_event_t ev{};
            ev.phase = ZLAF_PHASE_CONFIG;
            ev.progress_01 = 0.24f;
            ev.sample_rate = uniform_sr;
            ev.bits_per_sample = uniform_bd;
            ev.channels = uniform_ch;
            ev.total_pcm_frames = total_frames;
            ev.worker_threads = eff_workers;
            copy_cstr_buf(ev.container_version, sizeof(ev.container_version), "V7");
            copy_cstr_buf(ev.profile_generation, sizeof(ev.profile_generation), eff_profile);
            copy_cstr_buf(ev.provenance_mode, sizeof(ev.provenance_mode),
                          std::string("V7 Chunked (") + eff_profile + ", " +
                          (simd_isa && simd_isa[0] ? simd_isa : "scalar") + ")");
            copy_cstr_buf(ev.message, sizeof(ev.message),
                          "Stage 2/6 Configuring V7 (" + eff_profile + ", " +
                          std::to_string(eff_chunk_ms) + " ms chunks, " +
                          std::to_string(eff_workers) + " workers)...");
            emit_v7(ev);
        }

        {
            zlaf_encode_progress_event_t ev{};
            ev.phase = ZLAF_PHASE_METADATA_ART;
            ev.progress_01 = 0.32f;
            ev.tag_count = static_cast<int32_t>(decoded_tracks.size());
            copy_cstr_buf(ev.container_version, sizeof(ev.container_version), "V7");
            copy_cstr_buf(ev.artwork_mode, sizeof(ev.artwork_mode),
                          art_track_count > 0 ? "embedded_v7" : "none");
            copy_cstr_buf(ev.message, sizeof(ev.message),
                          "Stage 3/6 Preparing manifest, ReplayGain & deduplicated cover art (" +
                          std::to_string(decoded_tracks.size()) + " tracks)...");
            emit_v7(ev);
        }

        {
            zlaf_encode_progress_event_t ev{};
            ev.phase = ZLAF_PHASE_STREAM;
            ev.progress_01 = 0.40f;
            ev.total_pcm_frames = total_frames;
            copy_cstr_buf(ev.container_version, sizeof(ev.container_version), "V7");
            copy_cstr_buf(ev.message, sizeof(ev.message),
                          "Stage 4/6 Encoding V7 Cov-LPC chunks (Rice + LZMA2)...");
            emit_v7(ev);
        }

        std::vector<zlaf_v7_track_pcm_input_t> pcm_inputs(decoded_tracks.size());
        for (size_t i = 0; i < decoded_tracks.size(); ++i) {
            auto &dt = decoded_tracks[i];
            auto &pi = pcm_inputs[i];
            pi.pcm_data = dt.pcm.data();
            pi.pcm_len = dt.pcm.size();
            pi.sample_rate = dt.sample_rate;
            pi.channels = dt.channels;
            pi.bit_depth = dt.bit_depth;
            pi.artwork_data = dt.artwork.empty() ? nullptr : dt.artwork.data();
            pi.artwork_len = dt.artwork.size();
            pi.artwork_mime = dt.artwork_mime.empty() ? nullptr : dt.artwork_mime.c_str();
            pi.meta = dt.meta;
        }

        zlaf_v7_encode_options_t v7opts{};
        v7opts.chunk_duration_ms = eff_chunk_ms;
        v7opts.worker_threads = eff_workers;
        v7opts.profile_id = eff_profile_id;
        v7opts.is_album = 1;
        v7opts.compute_replaygain = options.compute_replaygain ? 1 : 0;
        v7opts.overwrite = options.overwrite ? 1 : 0;
        v7opts.verify_after_encode = options.verify_after_encode ? 1 : 0;
        v7opts.backend = ZLAF_BACKEND_V7_CHUNKED;
        v7opts.profile_name = eff_profile.c_str();
        v7opts.cancel_flag = options.cancel_flag;
        v7opts.progress_cb = options.progress_cb;
        v7opts.progress_user_data = options.progress_user_data;

        zlaf_v7_encode_stats_t local_stats{};
        err_buf[0] = '\0';
        const int rc = zlaf_v7_pack_pcm_tracks_to_file(
            pcm_inputs.data(),
            pcm_inputs.size(),
            out_u8.c_str(),
            &am,
            &v7opts,
            &local_stats,
            err_buf,
            sizeof(err_buf)
        );
        if (rc != ZLAF_OK) {
            if (error_out) {
                *error_out = err_buf[0] ? std::string(err_buf)
                                        : ("7ZLAF v7 album pack failed (" + std::string(zlaf_status_message(rc)) + ").");
            }
            return false;
        }
        if (v7_stats_out) {
            *v7_stats_out = local_stats;
        }

        {
            zlaf_encode_progress_event_t ev{};
            ev.phase = ZLAF_PHASE_STREAM;
            ev.progress_01 = 0.82f;
            ev.pcm_frames_done = total_frames;
            ev.total_pcm_frames = total_frames;
            ev.pcm_bytes_read = total_pcm_bytes;
            ev.compressed_bytes_written = local_stats.audio_only_bytes;
            ev.compression_ratio = (total_pcm_bytes > 0)
                                       ? (static_cast<double>(local_stats.audio_only_bytes) /
                                          static_cast<double>(total_pcm_bytes))
                                       : 0.0;
            copy_cstr_buf(ev.container_version, sizeof(ev.container_version), "V7");
            copy_cstr_buf(ev.message, sizeof(ev.message),
                          "Stage 4/6 Encoded " + std::to_string(local_stats.chunk_count) + " V7 chunks.");
            emit_v7(ev);
        }

        {
            zlaf_encode_progress_event_t ev{};
            ev.phase = ZLAF_PHASE_VERIFY;
            ev.progress_01 = 0.93f;
            ev.compressed_bytes_written = local_stats.output_bytes;
            copy_cstr_buf(ev.container_version, sizeof(ev.container_version), "V7");
            copy_cstr_buf(ev.payload_sha256_hex, sizeof(ev.payload_sha256_hex), local_stats.pcm_sha256);
            copy_cstr_buf(ev.message, sizeof(ev.message),
                          local_stats.lossless_verified
                              ? "Stage 5/6 SHA-256 lossless verification passed."
                              : "Stage 5/6 Verification skipped.");
            emit_v7(ev);
        }

        {
            zlaf_encode_progress_event_t ev{};
            ev.phase = ZLAF_PHASE_PUBLISH;
            ev.progress_01 = 1.0f;
            ev.pcm_frames_done = total_frames;
            ev.total_pcm_frames = total_frames;
            ev.compressed_bytes_written = local_stats.output_bytes;
            ev.temp_flush_ok = 1;
            ev.atomic_rename_ok = 1;
            copy_cstr_buf(ev.container_version, sizeof(ev.container_version), "V7");
            copy_cstr_buf(ev.payload_sha256_hex, sizeof(ev.payload_sha256_hex), local_stats.pcm_sha256);
            copy_cstr_buf(ev.message, sizeof(ev.message), "Stage 6/6 Published 7ZLAF v7 album container.");
            emit_v7(ev);
        }
        return true;
    }

    zlaf_album_pack_options_t popts{};
    popts.chunk_frames = ZLAF_V6_DEFAULT_CHUNK_FRAMES;
    popts.worker_threads = options.worker_threads;
    popts.compression_level = options.compression_level;
    popts.use_lms = 1;
    popts.use_xz = 1;
    popts.keep_htoa = 0;
    popts.compute_replaygain = options.compute_replaygain ? 1 : 0;
    popts.overwrite = options.overwrite ? 1 : 0;
    popts.force_comp_flags = -1;
    popts.force_submode = -1;
    popts.profile_name = options.profile_name.empty() ? nullptr : options.profile_name.c_str();
    popts.cancel_flag = options.cancel_flag;
    popts.progress_cb = options.progress_cb;
    popts.progress_user_data = options.progress_user_data;
    popts.event_cb = options.event_cb;
    popts.event_user_data = options.event_user_data;

    const int rc = zlaf_album_pack_files(
        ptrs.data(),
        ptrs.size(),
        out_u8.c_str(),
        album_meta,
        ovr_ptr,
        &popts,
        err_buf,
        sizeof(err_buf)
    );
    if (rc != ZLAF_OK) {
        if (error_out) {
            *error_out = err_buf[0] ? std::string(err_buf)
                                    : ("7ZLAF v6 album pack failed (" + std::string(zlaf_status_message(rc)) + ").");
        }
        return false;
    }
    return true;
}

} // namespace zlaf::studio
