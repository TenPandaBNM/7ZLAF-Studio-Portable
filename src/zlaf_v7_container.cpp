#include "zlaf/zlaf_v7.h"
#include "zlaf/zlaf_album.h"
#include "zlaf/zlaf_core.h"

#include "r128_replaygain.hpp"
#include "sha256.hpp"
#include "thread_pool.hpp"
#include "wav_io.hpp"
#include "zlaf_json.hpp"
#include "zlaf_v7_codec.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <io.h>
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace {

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

uint64_t fnv1a_64(const uint8_t *data, size_t len) noexcept {
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < len; ++i) {
        h ^= static_cast<uint64_t>(data[i]);
        h *= 1099511628211ULL;
    }
    return h;
}

bool is_valid_audio_fmt(uint32_t sr, uint16_t ch, uint16_t bd) noexcept {
    return sr >= 1u && sr <= 768000u &&
           ch >= 1u && ch <= 8u &&
           (bd == 8u || bd == 16u || bd == 24u || bd == 32u);
}

void resolve_track_fmt(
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

/* =========================================================================
 * Header & Seek Table Wire Serialization (UBSan-safe via LE byte helpers)
 * ========================================================================= */
struct V7Header {
    uint16_t flags = 0;
    uint64_t audio_offset = ZLAF_V7_HEADER_SIZE;
    uint64_t seek_table_offset = 0;
    uint64_t artwork_offset = 0;
    uint64_t manifest_offset = 0;
    uint64_t manifest_length = 0;
    uint32_t chunk_count = 0;
    uint32_t chunk_duration_ms = ZLAF_V7_DEFAULT_CHUNK_MS;
    uint32_t track_count = 0;
    uint32_t header_crc32 = 0;
};

void encode_v7_header(const V7Header &h, uint8_t out[ZLAF_V7_HEADER_SIZE]) noexcept {
    std::memset(out, 0, ZLAF_V7_HEADER_SIZE);
    std::memcpy(out, zlaf::v7::kFileMagic, 6);
    put_u16_le(out + 6, h.flags);
    put_u64_le(out + 8, h.audio_offset);
    put_u64_le(out + 16, h.seek_table_offset);
    put_u64_le(out + 24, h.artwork_offset);
    put_u64_le(out + 32, h.manifest_offset);
    put_u64_le(out + 40, h.manifest_length);
    put_u32_le(out + 48, h.chunk_count);
    put_u32_le(out + 52, h.chunk_duration_ms);
    put_u32_le(out + 56, h.track_count);
    const uint32_t crc = zlaf::v7::crc32(out, 60);
    put_u32_le(out + 60, crc);
}

bool decode_v7_header(const uint8_t *in, size_t len, V7Header &out, uint32_t *calc_crc = nullptr) noexcept {
    if (!in || len < ZLAF_V7_HEADER_SIZE) return false;
    if (std::memcmp(in, zlaf::v7::kFileMagic, 6) != 0) return false;
    out.flags = rd_u16_le(in + 6);
    out.audio_offset = rd_u64_le(in + 8);
    out.seek_table_offset = rd_u64_le(in + 16);
    out.artwork_offset = rd_u64_le(in + 24);
    out.manifest_offset = rd_u64_le(in + 32);
    out.manifest_length = rd_u64_le(in + 40);
    out.chunk_count = rd_u32_le(in + 48);
    out.chunk_duration_ms = rd_u32_le(in + 52);
    out.track_count = rd_u32_le(in + 56);
    out.header_crc32 = rd_u32_le(in + 60);
    const uint32_t c = zlaf::v7::crc32(in, 60);
    if (calc_crc) *calc_crc = c;
    return c == out.header_crc32;
}

void encode_seek_entry(const zlaf_v7_seek_entry_t &e, uint8_t out[ZLAF_V7_SEEK_ENTRY_SIZE]) noexcept {
    put_u64_le(out + 0, e.start_sample);
    put_u64_le(out + 8, e.file_offset);
    put_u32_le(out + 16, e.compressed_bytes);
    put_u32_le(out + 20, e.frame_count);
    put_u32_le(out + 24, e.chunk_crc32);
    put_u32_le(out + 28, e.track_index);
}

zlaf_v7_seek_entry_t decode_seek_entry(const uint8_t *in) noexcept {
    // Explicit LE decoding; never reinterpret_cast potentially misaligned bytes.
    uint8_t tmp[ZLAF_V7_SEEK_ENTRY_SIZE];
    std::memcpy(tmp, in, ZLAF_V7_SEEK_ENTRY_SIZE);
    zlaf_v7_seek_entry_t e{};
    e.start_sample = rd_u64_le(tmp + 0);
    e.file_offset = rd_u64_le(tmp + 8);
    e.compressed_bytes = rd_u32_le(tmp + 16);
    e.frame_count = rd_u32_le(tmp + 20);
    e.chunk_crc32 = rd_u32_le(tmp + 24);
    e.track_index = rd_u32_le(tmp + 28);
    return e;
}

bool validate_v7_header_bounds(const V7Header &h, uint64_t total_size, std::string &err) {
    if (h.audio_offset != ZLAF_V7_HEADER_SIZE) {
        err = "Invalid V7 audio_section_offset (expected 64)";
        return false;
    }
    if (h.seek_table_offset < h.audio_offset || h.seek_table_offset > total_size) {
        err = "V7 seek_table_offset out of bounds";
        return false;
    }
    if (static_cast<uint64_t>(h.chunk_count) > (total_size - h.seek_table_offset) / ZLAF_V7_SEEK_ENTRY_SIZE) {
        err = "V7 seek table extends beyond end of file";
        return false;
    }
    const uint64_t tbl_bytes = static_cast<uint64_t>(h.chunk_count) * ZLAF_V7_SEEK_ENTRY_SIZE;
    if (h.artwork_offset < h.seek_table_offset + tbl_bytes || h.artwork_offset > total_size) {
        err = "V7 artwork_section_offset out of bounds";
        return false;
    }
    if (h.manifest_offset < h.artwork_offset || h.manifest_offset > total_size) {
        err = "V7 manifest_offset out of bounds";
        return false;
    }
    if (h.manifest_length == 0 || h.manifest_length > 64ULL * 1024ULL * 1024ULL ||
        h.manifest_length > total_size - h.manifest_offset) {
        err = "V7 manifest_length out of bounds";
        return false;
    }
    return true;
}

/* =========================================================================
 * Memory-Mapped / Fallback Random-Access Read View
 * ========================================================================= */
class MappedSource {
public:
    MappedSource() = default;
    ~MappedSource() { close(); }

    MappedSource(const MappedSource &) = delete;
    MappedSource &operator=(const MappedSource &) = delete;

    bool open_memory(const uint8_t *ptr, size_t len) noexcept {
        close();
        mem_ptr_ = ptr;
        size_ = len;
        return ptr != nullptr;
    }

    bool open_file_path(const char *utf8_path, std::string &err) {
        close();
        if (!utf8_path || !utf8_path[0]) { err = "Empty path"; return false; }
#ifdef _WIN32
        const int wlen = MultiByteToWideChar(CP_UTF8, 0, utf8_path, -1, nullptr, 0);
        if (wlen <= 0) { err = "Invalid UTF-8 path"; return false; }
        std::wstring wpath(static_cast<size_t>(wlen), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, utf8_path, -1, wpath.data(), wlen);

        HANDLE h = CreateFileW(
            wpath.c_str(),
            GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr,
            OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL | FILE_FLAG_RANDOM_ACCESS,
            nullptr
        );
        if (h == INVALID_HANDLE_VALUE) { err = "Failed to open file"; return false; }
        if (!init_from_win_handle(h, 0, 0, true, err)) {
            CloseHandle(h);
            return false;
        }
        return true;
#else
        const int fd = ::open(utf8_path, O_RDONLY);
        if (fd < 0) { err = "Failed to open file"; return false; }
        if (!init_from_posix_fd(fd, 0, 0, true, err)) {
            ::close(fd);
            return false;
        }
        return true;
#endif
    }

    bool open_posix_fd(int posix_fd, uint64_t offset, uint64_t length, std::string &err) {
        close();
        if (posix_fd < 0) { err = "Invalid file descriptor"; return false; }
#ifdef _WIN32
        const intptr_t raw = _get_osfhandle(posix_fd);
        if (raw == -1 || raw == -2) { err = "Invalid Windows OS handle for fd"; return false; }
        HANDLE dup_h = INVALID_HANDLE_VALUE;
        if (!DuplicateHandle(GetCurrentProcess(), reinterpret_cast<HANDLE>(raw),
                             GetCurrentProcess(), &dup_h, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
            err = "DuplicateHandle failed";
            return false;
        }
        if (!init_from_win_handle(dup_h, offset, length, true, err)) {
            CloseHandle(dup_h);
            return false;
        }
        return true;
#else
        const int dup_fd = ::dup(posix_fd);
        if (dup_fd < 0) { err = "dup() failed on file descriptor"; return false; }
        if (!init_from_posix_fd(dup_fd, offset, length, true, err)) {
            ::close(dup_fd);
            return false;
        }
        return true;
#endif
    }

    uint64_t size() const noexcept { return size_; }

    const uint8_t *mapped_span(uint64_t off, uint64_t len) const noexcept {
        if (off > size_ || len > size_ - off) return nullptr;
        if (mem_ptr_) return mem_ptr_ + off;
        if (map_view_) return map_view_ + off;
        return nullptr;
    }

    bool read_at(uint64_t off, uint8_t *dst, size_t len) const noexcept {
        if (len == 0) return true;
        if (off > size_ || len > size_ - off) return false;
        if (const uint8_t *p = mapped_span(off, len)) {
            std::memcpy(dst, p, len);
            return true;
        }
#ifdef _WIN32
        if (file_handle_ == INVALID_HANDLE_VALUE) return false;
        size_t done = 0;
        while (done < len) {
            const uint64_t abs_off = base_offset_ + off + done;
            OVERLAPPED ov{};
            ov.Offset = static_cast<DWORD>(abs_off & 0xFFFFFFFFULL);
            ov.OffsetHigh = static_cast<DWORD>((abs_off >> 32) & 0xFFFFFFFFULL);
            const DWORD ask = static_cast<DWORD>(std::min<size_t>(len - done, 64u * 1024u * 1024u));
            DWORD got = 0;
            if (!ReadFile(file_handle_, dst + done, ask, &got, &ov) || got == 0) return false;
            done += got;
        }
        return true;
#else
        if (fd_ < 0) return false;
        size_t done = 0;
        while (done < len) {
            const uint64_t abs_off = base_offset_ + off + done;
#if defined(__linux__) || defined(__ANDROID__)
            const ssize_t got = ::pread64(fd_, dst + done, len - done, static_cast<off64_t>(abs_off));
#else
            const ssize_t got = ::pread(fd_, dst + done, len - done, static_cast<off_t>(abs_off));
#endif
            if (got < 0) {
                if (errno == EINTR) continue;
                return false;
            }
            if (got == 0) return false;
            done += static_cast<size_t>(got);
        }
        return true;
#endif
    }

    bool read_vec(uint64_t off, size_t len, std::vector<uint8_t> &out) const {
        if (off > size_ || len > size_ - off) return false;
        out.resize(len);
        return read_at(off, out.data(), len);
    }

    void close() noexcept {
        mem_ptr_ = nullptr;
        size_ = 0;
        base_offset_ = 0;
#ifdef _WIN32
        if (map_base_) {
            UnmapViewOfFile(map_base_);
            map_base_ = nullptr;
            map_view_ = nullptr;
        }
        if (map_handle_ != nullptr) {
            CloseHandle(map_handle_);
            map_handle_ = nullptr;
        }
        if (file_handle_ != INVALID_HANDLE_VALUE) {
            CloseHandle(file_handle_);
            file_handle_ = INVALID_HANDLE_VALUE;
        }
#else
        if (map_base_ != nullptr && map_base_ != MAP_FAILED) {
            ::munmap(map_base_, map_len_);
        }
        map_base_ = nullptr;
        map_view_ = nullptr;
        map_len_ = 0;
        if (fd_ >= 0) {
            ::close(fd_);
            fd_ = -1;
        }
#endif
    }

private:
#ifdef _WIN32
    bool init_from_win_handle(HANDLE h, uint64_t offset, uint64_t length, bool /*take_ownership*/, std::string &err) {
        LARGE_INTEGER fsz{};
        if (!GetFileSizeEx(h, &fsz) || fsz.QuadPart < 0) {
            err = "GetFileSizeEx failed";
            return false;
        }
        const uint64_t total_file = static_cast<uint64_t>(fsz.QuadPart);
        if (offset > total_file) { err = "FD offset past EOF"; return false; }
        const uint64_t eff_len = (length == 0) ? (total_file - offset) : length;
        if (eff_len > total_file - offset) { err = "FD length past EOF"; return false; }

        file_handle_ = h;
        base_offset_ = offset;
        size_ = eff_len;

        if (eff_len > 0) {
            SYSTEM_INFO si{};
            GetSystemInfo(&si);
            const uint64_t gran = (si.dwAllocationGranularity > 0) ? static_cast<uint64_t>(si.dwAllocationGranularity) : 65536ULL;
            const uint64_t aligned_off = (offset / gran) * gran;
            const uint64_t delta = offset - aligned_off;
            const uint64_t map_len64 = eff_len + delta;
            if (map_len64 <= static_cast<uint64_t>(std::numeric_limits<size_t>::max())) {
                HANDLE mh = CreateFileMappingW(h, nullptr, PAGE_READONLY, 0, 0, nullptr);
                if (mh != nullptr) {
                    const DWORD hi = static_cast<DWORD>((aligned_off >> 32) & 0xFFFFFFFFULL);
                    const DWORD lo = static_cast<DWORD>(aligned_off & 0xFFFFFFFFULL);
                    void *base = MapViewOfFile(mh, FILE_MAP_READ, hi, lo, static_cast<SIZE_T>(map_len64));
                    if (base != nullptr) {
                        map_handle_ = mh;
                        map_base_ = base;
                        map_view_ = static_cast<const uint8_t *>(base) + delta;
                    } else {
                        CloseHandle(mh);
                    }
                }
            }
        }
        return true;
    }
    HANDLE file_handle_ = INVALID_HANDLE_VALUE;
    HANDLE map_handle_ = nullptr;
    void *map_base_ = nullptr;
#else
    bool init_from_posix_fd(int fd, uint64_t offset, uint64_t length, bool /*take_ownership*/, std::string &err) {
        struct stat st{};
        if (::fstat(fd, &st) != 0 || st.st_size < 0) {
            err = "fstat failed";
            return false;
        }
        const uint64_t total_file = static_cast<uint64_t>(st.st_size);
        if (offset > total_file) { err = "FD offset past EOF"; return false; }
        const uint64_t eff_len = (length == 0) ? (total_file - offset) : length;
        if (eff_len > total_file - offset) { err = "FD length past EOF"; return false; }

        fd_ = fd;
        base_offset_ = offset;
        size_ = eff_len;

        if (eff_len > 0) {
            const long pg = ::sysconf(_SC_PAGESIZE);
            const uint64_t page_sz = (pg > 0) ? static_cast<uint64_t>(pg) : 4096ULL;
            const uint64_t aligned_off = (offset / page_sz) * page_sz;
            const uint64_t delta = offset - aligned_off;
            const uint64_t map_len64 = eff_len + delta;
            if (map_len64 <= static_cast<uint64_t>(std::numeric_limits<size_t>::max())) {
                void *base = ::mmap(nullptr, static_cast<size_t>(map_len64), PROT_READ, MAP_PRIVATE,
                                    fd, static_cast<off_t>(aligned_off));
                if (base != MAP_FAILED && base != nullptr) {
                    map_base_ = base;
                    map_len_ = static_cast<size_t>(map_len64);
                    map_view_ = static_cast<const uint8_t *>(base) + delta;
                }
            }
        }
        return true;
    }
    int fd_ = -1;
    void *map_base_ = nullptr;
    size_t map_len_ = 0;
#endif
    const uint8_t *mem_ptr_ = nullptr;
    const uint8_t *map_view_ = nullptr;
    uint64_t base_offset_ = 0;
    uint64_t size_ = 0;
};

/* =========================================================================
 * Artwork Deduplication & Manifest JSON Helpers (Schema v1 Compatible)
 * ========================================================================= */
struct ArtBlobRec {
    std::string id;
    std::string mime;
    std::string role;
    bool has_width = false;
    uint32_t width = 0;
    bool has_height = false;
    uint32_t height = 0;
    uint64_t byte_offset = 0;
    uint64_t byte_length = 0;
    std::vector<uint8_t> stored_bytes; // 7ZART-LZMA2 or Raw
    size_t orig_bytes = 0;
};

class V7ArtworkDedup {
public:
    std::string add_or_reuse(
        const uint8_t *raw_data,
        size_t raw_len,
        std::string_view mime_hint = {},
        std::string_view role = "front_cover",
        std::string_view preferred_id = {},
        bool compress_7zart = true,
        uint32_t art_max_dict = 1024u * 1024u
    ) {
        if (!raw_data || raw_len == 0) return {};
        const uint64_t h = fnv1a_64(raw_data, raw_len);
        auto it = raw_buckets_.find(h);
        if (it != raw_buckets_.end()) {
            for (const auto &[idx, orig_bytes_copy] : it->second) {
                if (orig_bytes_copy.size() == raw_len &&
                    std::memcmp(orig_bytes_copy.data(), raw_data, raw_len) == 0) {
                    return blobs_[idx].id;
                }
            }
        }

        ArtBlobRec rec;
        rec.id = preferred_id.empty() ? ("art_" + std::to_string(blobs_.size())) : std::string(preferred_id);
        std::string base_id = rec.id;
        int suffix = 1;
        for (;;) {
            bool clash = false;
            for (const auto &b : blobs_) if (b.id == rec.id) { clash = true; break; }
            if (!clash) break;
            rec.id = base_id + "_" + std::to_string(suffix++);
        }

        char mime_buf[64]{};
        uint32_t w = 0, ht = 0;
        if (zlaf_sniff_image_info(raw_data, raw_len, mime_buf, sizeof(mime_buf), &w, &ht) == ZLAF_OK && mime_buf[0]) {
            rec.mime = mime_buf;
        } else if (!mime_hint.empty()) {
            rec.mime = std::string(mime_hint);
        } else {
            rec.mime = zlaf::detect_image_mime(raw_data, raw_len);
        }
        rec.role = role.empty() ? "front_cover" : std::string(role);
        if (w > 0) { rec.has_width = true; rec.width = w; }
        if (ht > 0) { rec.has_height = true; rec.height = ht; }
        rec.orig_bytes = raw_len;

        if (compress_7zart) {
            std::string codec;
            if (zlaf::v5_kernel::encode_7zart_payload(raw_data, raw_len, art_max_dict, rec.stored_bytes, codec, nullptr) != ZLAF_OK ||
                rec.stored_bytes.empty()) {
                rec.stored_bytes.assign(raw_data, raw_data + raw_len);
            }
        } else {
            rec.stored_bytes.assign(raw_data, raw_data + raw_len);
        }

        rec.byte_offset = total_stored_;
        rec.byte_length = rec.stored_bytes.size();
        total_stored_ += rec.byte_length;
        total_orig_ += raw_len;

        const size_t idx = blobs_.size();
        blobs_.push_back(std::move(rec));
        raw_buckets_[h].emplace_back(idx, std::vector<uint8_t>(raw_data, raw_data + raw_len));
        return blobs_[idx].id;
    }

    const std::vector<ArtBlobRec> &blobs() const noexcept { return blobs_; }
    uint64_t total_stored_bytes() const noexcept { return total_stored_; }
    uint64_t total_orig_bytes() const noexcept { return total_orig_; }

private:
    std::vector<ArtBlobRec> blobs_;
    std::map<uint64_t, std::vector<std::pair<size_t, std::vector<uint8_t>>>> raw_buckets_;
    uint64_t total_stored_ = 0;
    uint64_t total_orig_ = 0;
};

zlaf::json::Value str_or_null(std::string_view s) {
    return s.empty() ? zlaf::json::Value::make_null() : zlaf::json::Value::make_string(std::string(s));
}

std::string build_v7_manifest(
    bool is_album,
    std::string_view profile_label,
    uint32_t sample_rate,
    uint16_t channels,
    uint16_t bit_depth,
    uint64_t total_samples,
    const zlaf_album_metadata_t &am,
    const std::vector<ArtBlobRec> &arts,
    const std::vector<zlaf_album_track_info_t> &tracks,
    std::string_view pcm_sha256 = {}
) {
    using namespace zlaf::json;
    Value root = Value::make_object();
    root.object_val["schema_version"] = Value::make_uint(1);
    root.object_val["container_mode"] = Value::make_string(is_album ? "album" : "single");
    /* Optional v8 manifest key (SHA-256 of concatenated track PCM); the v7
     * encode path always provides it, readers tolerate absence. */
    if (!pcm_sha256.empty()) {
        root.object_val["pcm_sha256"] = Value::make_string(std::string(pcm_sha256));
    }

    Value enc = Value::make_object();
    enc.object_val["name"] = Value::make_string("7ZLAF-V7");
    enc.object_val["version"] = Value::make_string(zlaf_version_string());
    if (!profile_label.empty()) enc.object_val["profile"] = Value::make_string(std::string(profile_label));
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
        resolve_track_fmt(t, sample_rate, channels, bit_depth, tsr, tch, tbd);
        if (tsr != sample_rate || tch != channels || tbd != bit_depth) {
            to.object_val["sample_rate"] = Value::make_uint(tsr);
            to.object_val["channels"] = Value::make_uint(tch);
            to.object_val["bit_depth"] = Value::make_uint(tbd);
        }
        trk_arr.array_val.push_back(std::move(to));
    }
    root.object_val["tracks"] = std::move(trk_arr);
    return serialize(root, true);
}

void parse_album_meta_json(const zlaf::json::Value &root, zlaf_album_metadata_t &am) {
    std::memset(&am, 0, sizeof(am));
    const auto *v_am = root.find("album_metadata");
    if (!v_am || !v_am->is_object()) return;
    auto cs = [&](const char *k, char *dst, size_t cap) {
        if (const auto *v = v_am->find(k); v && v->is_string()) copy_cstr(dst, cap, v->string_val);
    };
    cs("album", am.album, sizeof(am.album));
    cs("album_artist", am.album_artist, sizeof(am.album_artist));
    cs("release_date", am.release_date, sizeof(am.release_date));
    cs("genre", am.genre, sizeof(am.genre));
    uint64_t u = 0;
    double d = 0.0;
    if (const auto *v = v_am->find("disc_number"); v && v->as_uint64(u)) { am.has_disc_number = 1; am.disc_number = static_cast<uint32_t>(u); }
    if (const auto *v = v_am->find("disc_total"); v && v->as_uint64(u)) { am.has_disc_total = 1; am.disc_total = static_cast<uint32_t>(u); }
    if (const auto *v = v_am->find("replaygain_album_db"); v && v->as_double(d)) { am.has_replaygain_album_db = 1; am.replaygain_album_db = d; }
    if (const auto *v = v_am->find("replaygain_album_peak"); v && v->as_double(d)) { am.has_replaygain_album_peak = 1; am.replaygain_album_peak = d; }
}

void parse_tracks_and_art_json(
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
            if (const auto *v = t.find("replaygain_track_db"); v && v->as_double(d)) { ti.has_replaygain_track_db = 1; ti.replaygain_track_db = d; }
            if (const auto *v = t.find("replaygain_track_peak"); v && v->as_double(d)) { ti.has_replaygain_track_peak = 1; ti.replaygain_track_peak = d; }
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

void fill_probe_struct(
    const V7Header &hdr,
    const std::string &manifest_str,
    const zlaf::json::Value &root,
    zlaf_v7_probe_t *out,
    bool copy_manifest
) {
    std::memset(out, 0, sizeof(*out));
    out->version = static_cast<int32_t>(ZLAF_V7_VERSION);
    out->flags = hdr.flags;
    out->audio_section_offset = hdr.audio_offset;
    out->seek_table_offset = hdr.seek_table_offset;
    out->artwork_section_offset = hdr.artwork_offset;
    out->manifest_offset = hdr.manifest_offset;
    out->manifest_length = hdr.manifest_length;
    out->chunk_count = hdr.chunk_count;
    out->chunk_duration_ms = hdr.chunk_duration_ms;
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
    parse_album_meta_json(root, out->album_meta);

    if (copy_manifest) {
        out->manifest_json = static_cast<char *>(std::malloc(manifest_str.size() + 1));
        if (out->manifest_json) {
            std::memcpy(out->manifest_json, manifest_str.data(), manifest_str.size() + 1);
            out->manifest_json_len = manifest_str.size();
        }
    } else {
        out->manifest_json = const_cast<char *>(manifest_str.c_str());
        out->manifest_json_len = manifest_str.size();
    }
}

int read_metadata_from_source(
    const MappedSource &src,
    V7Header &hdr,
    std::vector<zlaf_v7_seek_entry_t> &seek_table,
    std::string &manifest_str,
    zlaf::json::Value &root,
    std::string &err
) {
    if (src.size() < ZLAF_V7_HEADER_SIZE) {
        err = "Truncated 7ZLAF v7 header";
        return ZLAF_ERR_CORRUPT;
    }
    uint8_t hbuf[ZLAF_V7_HEADER_SIZE]{};
    if (!src.read_at(0, hbuf, ZLAF_V7_HEADER_SIZE)) {
        err = "Failed reading 7ZLAF v7 header";
        return ZLAF_ERR_IO;
    }
    if (std::memcmp(hbuf, zlaf::v7::kFileMagic, 6) != 0) {
        err = "Not a 7ZLAF v7 container";
        return ZLAF_ERR_UNSUPPORTED;
    }
    if (!decode_v7_header(hbuf, ZLAF_V7_HEADER_SIZE, hdr)) {
        err = "7ZLAF v7 header CRC-32 mismatch";
        return ZLAF_ERR_CORRUPT;
    }
    if (!validate_v7_header_bounds(hdr, src.size(), err)) {
        return ZLAF_ERR_CORRUPT;
    }

    seek_table.resize(hdr.chunk_count);
    if (hdr.chunk_count > 0) {
        const size_t tbl_bytes = static_cast<size_t>(hdr.chunk_count) * ZLAF_V7_SEEK_ENTRY_SIZE;
        if (const uint8_t *mapped = src.mapped_span(hdr.seek_table_offset, tbl_bytes)) {
            for (uint32_t i = 0; i < hdr.chunk_count; ++i) {
                seek_table[i] = decode_seek_entry(mapped + static_cast<size_t>(i) * ZLAF_V7_SEEK_ENTRY_SIZE);
            }
        } else {
            std::vector<uint8_t> tbuf;
            if (!src.read_vec(hdr.seek_table_offset, tbl_bytes, tbuf)) {
                err = "Failed reading V7 seek table";
                return ZLAF_ERR_IO;
            }
            for (uint32_t i = 0; i < hdr.chunk_count; ++i) {
                seek_table[i] = decode_seek_entry(tbuf.data() + static_cast<size_t>(i) * ZLAF_V7_SEEK_ENTRY_SIZE);
            }
        }
    }

    manifest_str.resize(static_cast<size_t>(hdr.manifest_length));
    if (!src.read_at(hdr.manifest_offset, reinterpret_cast<uint8_t *>(manifest_str.data()), static_cast<size_t>(hdr.manifest_length))) {
        err = "Failed reading V7 manifest JSON";
        return ZLAF_ERR_IO;
    }
    if (!zlaf::json::parse(manifest_str, root, err) || !zlaf::json::validate_album_manifest(root, err)) {
        return ZLAF_ERR_CORRUPT;
    }
    return ZLAF_OK;
}

int32_t resolve_v7_profile_id(const zlaf_v7_encode_options_t *opts) noexcept {
    if (!opts) return ZLAF_V7_PROFILE_FAST;
    if (opts->profile_name && opts->profile_name[0]) {
        return zlaf::v5_kernel::get_profile_spec_by_name(opts->profile_name).profile_id;
    }
    if (opts->profile_id == ZLAF_V7_PROFILE_INSANE) return ZLAF_V7_PROFILE_INSANE;
    if (opts->profile_id == ZLAF_V7_PROFILE_AGGRESSIVE) return ZLAF_V7_PROFILE_AGGRESSIVE;
    return ZLAF_V7_PROFILE_FAST;
}

uint32_t resolve_v7_chunk_ms(const zlaf_v7_encode_options_t *opts) noexcept {
    if (!opts || opts->chunk_duration_ms == 0) return ZLAF_V7_DEFAULT_CHUNK_MS;
    return std::clamp<uint32_t>(opts->chunk_duration_ms, ZLAF_V7_MIN_CHUNK_MS, ZLAF_V7_MAX_CHUNK_MS);
}

int32_t resolve_v7_workers(int32_t requested) noexcept {
    const int32_t cores = zlaf::v7::detect_effective_cores();
    if (requested <= 0) return cores;
    return std::max<int32_t>(1, std::min<int32_t>(requested, 64));
}

struct V7TrackSource {
    const uint8_t *pcm_data = nullptr;
    size_t         pcm_len = 0;
    std::filesystem::path wav_path;
    uint32_t       sample_rate = 0;
    uint16_t       channels = 0;
    uint16_t       bit_depth = 0;
    const uint8_t *artwork_data = nullptr;
    size_t         artwork_len = 0;
    const char    *artwork_mime = nullptr;
    zlaf_album_track_info_t meta{};
};

int assemble_v7_container_impl(
    const std::vector<V7TrackSource> &track_sources,
    const zlaf_album_metadata_t *in_album_meta,
    const zlaf_v7_encode_options_t *opts,
    std::vector<uint8_t> *out_bytes,
    const char *out_file_path,
    zlaf_v7_encode_stats_t *out_stats,
    char *err_out,
    size_t err_cap
) {
    const size_t track_count = track_sources.size();
    if (track_count == 0) {
        copy_cstr(err_out, err_cap, "No input tracks provided");
        return ZLAF_ERR_INVALID_ARG;
    }
    const auto t0 = std::chrono::steady_clock::now();
    auto elapsed_ms_now = [&]() -> uint64_t {
        return static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count()
        );
    };
    volatile int *cancel_flag = opts ? opts->cancel_flag : nullptr;
    if (cancel_flag && *cancel_flag) return ZLAF_ERR_CANCELLED;

    const int32_t profile_id = resolve_v7_profile_id(opts);
    const auto &prof = zlaf::v5_kernel::get_profile_spec(profile_id);
    const uint32_t chunk_ms = resolve_v7_chunk_ms(opts);
    const int32_t workers = resolve_v7_workers(opts ? opts->worker_threads : 0);
    const bool is_album = opts ? (opts->is_album != 0) : (track_count > 1);
    const bool compute_rg = opts && (opts->compute_replaygain != 0);
    const bool overwrite = !opts || (opts->overwrite != 0);
    const bool verify_after = !opts || (opts->verify_after_encode != 0);
    const zlaf_progress_cb prog_cb = opts ? opts->progress_cb : nullptr;
    void *prog_ud = opts ? opts->progress_user_data : nullptr;
    const zlaf_encode_progress_event_cb ev_cb = opts ? opts->event_cb : nullptr;
    void *ev_ud = opts ? opts->event_user_data : nullptr;

    auto emit_v7 = [&](zlaf_encode_progress_event_t &ev) {
        ev.struct_size = static_cast<uint32_t>(sizeof(zlaf_encode_progress_event_t));
        ev.cumulative_elapsed_ms = elapsed_ms_now();
        copy_cstr(ev.container_version, sizeof(ev.container_version), "V7");
        if (ev_cb) ev_cb(&ev, ev_ud);
        if (prog_cb && ev.message[0]) prog_cb(ev.message, prog_ud);
    };

    // Validate all tracks and plan chunk slices (every track starts on a fresh ZCK\x07 boundary).
    // WAV-backed tracks only probe their header here so peak RAM stays bounded to one track at a time.
    struct ChunkJob {
        size_t track_idx = 0;
        uint64_t track_frame_off = 0;
        uint32_t frame_count = 0;
        uint32_t sample_rate = 0;
        uint16_t channels = 0;
        uint16_t sample_width = 0;
        size_t pcm_bytes = 0;
        uint64_t start_sample = 0;
    };

    struct ResolvedTrackMeta {
        uint32_t sample_rate = 0;
        uint16_t channels = 0;
        uint16_t bit_depth = 0;
        uint64_t n_frames = 0;
        size_t first_job = 0;
        size_t end_job = 0;
    };

    bool heterogeneous = false;
    uint32_t base_sr = 0;
    uint16_t base_ch = 0;
    uint16_t base_bd = 0;
    uint64_t total_samples = 0;
    uint64_t total_pcm_bytes = 0;
    double total_audio_sec = 0.0;
    std::vector<ChunkJob> jobs;
    std::vector<ResolvedTrackMeta> track_meta(track_count);
    std::vector<zlaf_album_track_info_t> track_infos(track_count);

    for (size_t ti = 0; ti < track_count; ++ti) {
        if (cancel_flag && *cancel_flag) return ZLAF_ERR_CANCELLED;
        const auto &ts = track_sources[ti];
        uint32_t t_sr = ts.sample_rate;
        uint16_t t_ch = ts.channels;
        uint16_t t_bd = ts.bit_depth;
        uint64_t n_frames = 0;
        uint64_t t_pcm_bytes = 0;

        if (!ts.wav_path.empty()) {
            zlaf::WavPcmData probed;
            int prc = zlaf::probe_riff_wav_pcm(ts.wav_path, probed);
            if (prc != ZLAF_OK) {
                copy_cstr(err_out, err_cap, std::string("Failed probing WAV: ") + zlaf::path_to_utf8(ts.wav_path));
                return prc;
            }
            t_sr = probed.sample_rate;
            t_ch = probed.channels;
            t_bd = static_cast<uint16_t>(probed.sample_width * 8u);
            if (!is_valid_audio_fmt(t_sr, t_ch, t_bd) || probed.num_frames == 0) {
                copy_cstr(err_out, err_cap, "Invalid audio format or empty WAV track");
                return ZLAF_ERR_INVALID_ARG;
            }
            n_frames = probed.num_frames;
            t_pcm_bytes = n_frames * static_cast<uint64_t>(t_ch) * static_cast<uint64_t>(t_bd / 8u);
        } else {
            if (!ts.pcm_data || ts.pcm_len == 0 || !is_valid_audio_fmt(t_sr, t_ch, t_bd)) {
                copy_cstr(err_out, err_cap, "Invalid PCM or format in input track");
                return ZLAF_ERR_INVALID_ARG;
            }
            const size_t fb = static_cast<size_t>(t_ch) * (t_bd / 8u);
            if (ts.pcm_len % fb != 0) {
                copy_cstr(err_out, err_cap, "Track PCM byte length not aligned to frame size");
                return ZLAF_ERR_INVALID_ARG;
            }
            n_frames = ts.pcm_len / fb;
            t_pcm_bytes = ts.pcm_len;
        }

        if (ti == 0) {
            base_sr = t_sr;
            base_ch = t_ch;
            base_bd = t_bd;
        } else if (t_sr != base_sr || t_ch != base_ch || t_bd != base_bd) {
            heterogeneous = true;
        }

        const uint16_t sw = static_cast<uint16_t>(t_bd / 8u);
        const size_t fb = static_cast<size_t>(t_ch) * sw;
        const size_t first_job = jobs.size();

        zlaf_album_track_info_t info = ts.meta;
        if (info.index == 0) info.index = static_cast<uint32_t>(ti + 1);
        info.start_sample = total_samples;
        info.end_sample = total_samples + n_frames;
        info.first_chunk_index = static_cast<uint32_t>(first_job);
        info.chunk_sample_offset = 0;
        info.sample_rate = t_sr;
        info.channels = t_ch;
        info.bit_depth = t_bd;

        const uint32_t cframes = zlaf::v7::chunk_frames_for_ms(t_sr, chunk_ms);
        uint64_t off = 0;
        while (off < n_frames) {
            const uint32_t take = static_cast<uint32_t>(std::min<uint64_t>(cframes, n_frames - off));
            ChunkJob job;
            job.track_idx = ti;
            job.track_frame_off = off;
            job.frame_count = take;
            job.sample_rate = t_sr;
            job.channels = t_ch;
            job.sample_width = sw;
            job.pcm_bytes = static_cast<size_t>(take) * fb;
            job.start_sample = total_samples + off;
            jobs.push_back(job);
            off += take;
        }

        track_meta[ti].sample_rate = t_sr;
        track_meta[ti].channels = t_ch;
        track_meta[ti].bit_depth = t_bd;
        track_meta[ti].n_frames = n_frames;
        track_meta[ti].first_job = first_job;
        track_meta[ti].end_job = jobs.size();

        total_samples += n_frames;
        total_pcm_bytes += t_pcm_bytes;
        total_audio_sec += static_cast<double>(n_frames) / static_cast<double>(t_sr);
        track_infos[ti] = info;

        if (ev_cb || prog_cb) {
            zlaf_encode_progress_event_t ev{};
            ev.phase = ZLAF_PHASE_PROBE;
            ev.progress_01 = 0.16f * (static_cast<float>(ti + 1) / static_cast<float>(track_count));
            ev.sample_rate = t_sr;
            ev.bits_per_sample = t_bd;
            ev.channels = t_ch;
            ev.total_pcm_frames = n_frames;
            if (!ts.wav_path.empty()) {
                copy_cstr(ev.source_path, sizeof(ev.source_path), zlaf::path_to_utf8(ts.wav_path));
            }
            char msg[256];
            std::snprintf(msg, sizeof(msg), "Stage 1/6 Probing PCM track %zu/%zu (%u Hz, %u-bit, %u ch)...",
                          ti + 1, track_count, t_sr, t_bd, t_ch);
            copy_cstr(ev.message, sizeof(ev.message), msg);
            emit_v7(ev);
        }
    }

    // Stage 2: Art & Metadata deduplication
    V7ArtworkDedup art_dedup;
    std::string default_art_id;
    if (opts && opts->artwork_data && opts->artwork_len > 0) {
        default_art_id = art_dedup.add_or_reuse(opts->artwork_data, opts->artwork_len, {}, "front_cover", "art_0", true, prof.art_max_dict);
    }
    for (size_t ti = 0; ti < track_count; ++ti) {
        const auto &ts = track_sources[ti];
        if (ts.artwork_data && ts.artwork_len > 0) {
            const std::string aid = art_dedup.add_or_reuse(
                ts.artwork_data,
                ts.artwork_len,
                ts.artwork_mime ? std::string_view(ts.artwork_mime) : std::string_view{},
                "front_cover",
                {},
                true,
                prof.art_max_dict
            );
            copy_cstr(track_infos[ti].art_id, sizeof(track_infos[ti].art_id), aid);
        } else if (!default_art_id.empty() && track_infos[ti].art_id[0] == '\0') {
            copy_cstr(track_infos[ti].art_id, sizeof(track_infos[ti].art_id), default_art_id);
        }
    }

    zlaf_album_metadata_t am{};
    if (in_album_meta) am = *in_album_meta;
    if (track_count == 1 && opts && opts->tags_json && opts->tags_json[0]) {
        zlaf::TagMap tm;
        if (zlaf::parse_flat_json_object(opts->tags_json, tm)) {
            if (!track_infos[0].title[0] && tm.count("title")) copy_cstr(track_infos[0].title, sizeof(track_infos[0].title), tm["title"]);
            if (!track_infos[0].artist[0] && tm.count("artist")) copy_cstr(track_infos[0].artist, sizeof(track_infos[0].artist), tm["artist"]);
            if (!am.album[0] && tm.count("album")) copy_cstr(am.album, sizeof(am.album), tm["album"]);
            if (!am.album_artist[0] && tm.count("album_artist")) copy_cstr(am.album_artist, sizeof(am.album_artist), tm["album_artist"]);
            if (!am.release_date[0] && tm.count("date")) copy_cstr(am.release_date, sizeof(am.release_date), tm["date"]);
            if (!am.release_date[0] && tm.count("year")) copy_cstr(am.release_date, sizeof(am.release_date), tm["year"]);
            if (!am.genre[0] && tm.count("genre")) copy_cstr(am.genre, sizeof(am.genre), tm["genre"]);
        }
    }

    if (ev_cb || prog_cb) {
        zlaf_encode_progress_event_t ev{};
        ev.phase = ZLAF_PHASE_METADATA_ART;
        ev.progress_01 = 0.22f;
        ev.art_encoded_bytes = art_dedup.total_stored_bytes();
        ev.tag_count = static_cast<int32_t>(track_count);
        copy_cstr(ev.artwork_mode, sizeof(ev.artwork_mode),
                  art_dedup.blobs().empty() ? "none" : "deduplicated_v7");
        char msg[256];
        std::snprintf(msg, sizeof(msg), "Stage 2/6 Art & Metadata (%zu track(s), %zu art blob(s), %llu B stored)...",
                      track_count, art_dedup.blobs().size(),
                      static_cast<unsigned long long>(art_dedup.total_stored_bytes()));
        copy_cstr(ev.message, sizeof(ev.message), msg);
        emit_v7(ev);
    }

    // Prepare output sink (.tmp file on disk or memory buffer), reserving the 64-byte header slot.
    std::filesystem::path out_p;
    std::filesystem::path tmp_p;
    std::ofstream out_file;
    const bool to_file = (out_bytes == nullptr && out_file_path != nullptr);
    if (to_file) {
        out_p = zlaf::path_from_utf8(out_file_path);
        std::error_code ec;
        if (!overwrite && std::filesystem::exists(out_p, ec)) {
            copy_cstr(err_out, err_cap, "Destination file already exists");
            return ZLAF_ERR_FILE_EXISTS;
        }
        tmp_p = out_p;
        tmp_p += ".tmp";
        /* DEF-11(b): clear a stale/locked tmp; fall back to a unique name
         * rather than failing the whole encode at publish time. */
        {
            std::error_code rm_ec;
            std::filesystem::remove(tmp_p, rm_ec);
            if (std::filesystem::exists(tmp_p, rm_ec)) {
                /* Portable unique-name fallback: pid (Win32 / unistd) ×
                 * monotonic steady_clock. Entropy unit does not matter;
                 * only per-process uniqueness × time variance. */
                tmp_p += "." + std::to_string(
#ifdef _WIN32
                    ::GetCurrentProcessId()
#else
                    ::getpid()
#endif
                ) + "." + std::to_string(static_cast<long long>(
                    std::chrono::steady_clock::now().time_since_epoch().count()));
            }
        }
        out_file.open(tmp_p, std::ios::binary | std::ios::trunc);
        if (!out_file) {
            copy_cstr(err_out, err_cap, "Failed opening temporary output file");
            return ZLAF_ERR_IO;
        }
        uint8_t zero_hdr[ZLAF_V7_HEADER_SIZE]{};
        out_file.write(reinterpret_cast<const char *>(zero_hdr), ZLAF_V7_HEADER_SIZE);
        if (!out_file.good()) {
            out_file.close();
            std::filesystem::remove(tmp_p, ec);
            copy_cstr(err_out, err_cap, "Failed reserving V7 container header");
            return ZLAF_ERR_IO;
        }
    } else if (out_bytes) {
        out_bytes->assign(ZLAF_V7_HEADER_SIZE, 0);
    }

    auto cleanup_tmp = [&]() {
        if (to_file) {
            if (out_file.is_open()) out_file.close();
            std::error_code ec;
            std::filesystem::remove(tmp_p, ec);
        }
    };

    // Never multiply outer chunk workers by encode_pcm_core's 6 PilotCand threads.
    const int32_t outer_workers = std::min<int32_t>(workers, static_cast<int32_t>(std::max<size_t>(1, jobs.size())));
    const int32_t inner_workers = (jobs.size() == 1) ? workers : 1;
    const size_t batch_size = std::max<size_t>(1, std::min<size_t>(static_cast<size_t>(outer_workers) * 2, 16));

    // Stage 3 config notice
    if (ev_cb || prog_cb) {
        zlaf_encode_progress_event_t ev{};
        ev.phase = ZLAF_PHASE_CONFIG;
        ev.progress_01 = 0.26f;
        ev.worker_threads = outer_workers;
        ev.chunk_bytes = static_cast<uint32_t>(
            zlaf::v7::chunk_frames_for_ms(base_sr, chunk_ms) * static_cast<uint64_t>(base_ch) * (base_bd / 8u)
        );
        copy_cstr(ev.profile_generation, sizeof(ev.profile_generation), prof.name);
        char msg[256];
        std::snprintf(msg, sizeof(msg),
                      "Stage 3/6 V7 Cov-LPC-%d + Rice/LZMA2 (%s, %u ms, %zu chunk(s), %d worker(s), batch %zu)",
                      prof.max_order, prof.name, chunk_ms, jobs.size(), outer_workers, batch_size);
        copy_cstr(ev.message, sizeof(ev.message), msg);
        emit_v7(ev);
    }

    // Batch-stream encoded chunks directly to .tmp (or buffer), verifying inline before freeing each batch.
    std::vector<zlaf_v7_seek_entry_t> seek_table(jobs.size());
    zlaf::Sha256 orig_sha;
    zlaf::r128::Meter album_meter;
    const bool can_album_rg = compute_rg && !heterogeneous && album_meter.init(base_sr, base_ch);

    uint64_t cur_off = ZLAF_V7_HEADER_SIZE;
    double order_sum = 0.0;
    size_t num_orders = 0, cross_cnt = 0, lms_cnt = 0, num_blocks = 0;
    size_t chunks_done = 0;
    uint64_t pcm_bytes_done = 0;
    uint64_t comp_bytes_done = 0;
    uint64_t frames_done = 0;
    float last_progress_01 = 0.28f;
    auto last_stream_emit = std::chrono::steady_clock::now() - std::chrono::milliseconds(200);

    for (size_t ti = 0; ti < track_count; ++ti) {
        if (cancel_flag && *cancel_flag) {
            cleanup_tmp();
            return ZLAF_ERR_CANCELLED;
        }
        const auto &ts = track_sources[ti];
        const auto &tm = track_meta[ti];

        zlaf::WavPcmData active_wav;
        const uint8_t *track_pcm_ptr = ts.pcm_data;
        if (!ts.wav_path.empty()) {
            int rrc = zlaf::read_riff_wav_pcm(ts.wav_path, active_wav);
            if (rrc != ZLAF_OK) {
                cleanup_tmp();
                copy_cstr(err_out, err_cap, std::string("Failed reading WAV: ") + zlaf::path_to_utf8(ts.wav_path));
                return rrc;
            }
            const uint16_t aw_bd = static_cast<uint16_t>(active_wav.sample_width * 8u);
            const size_t expected_bytes = static_cast<size_t>(tm.n_frames) * static_cast<size_t>(tm.channels) * static_cast<size_t>(tm.bit_depth / 8u);
            if (active_wav.sample_rate != tm.sample_rate || active_wav.channels != tm.channels ||
                aw_bd != tm.bit_depth || active_wav.pcm.size() != expected_bytes) {
                cleanup_tmp();
                copy_cstr(err_out, err_cap, "WAV PCM size or format changed during streaming read");
                return ZLAF_ERR_CORRUPT;
            }
            track_pcm_ptr = active_wav.pcm.data();
        }

        // Compute ReplayGain 2.0 while this single track's PCM is resident
        if (compute_rg) {
            zlaf::r128::Meter tr_meter;
            if (tr_meter.init(tm.sample_rate, tm.channels)) {
                tr_meter.feed_pcm(track_pcm_ptr, static_cast<size_t>(tm.n_frames), tm.bit_depth);
                const auto lr = tr_meter.finalize();
                track_infos[ti].has_replaygain_track_db = 1;
                track_infos[ti].replaygain_track_db = lr.gain_db;
                track_infos[ti].has_replaygain_track_peak = 1;
                track_infos[ti].replaygain_track_peak = lr.true_peak_linear;
                if (can_album_rg) {
                    album_meter.merge_from(tr_meter);
                }
            }
        }

        const size_t fb = static_cast<size_t>(tm.channels) * static_cast<size_t>(tm.bit_depth / 8u);
        for (size_t b_start = tm.first_job; b_start < tm.end_job; b_start += batch_size) {
            if (cancel_flag && *cancel_flag) {
                cleanup_tmp();
                return ZLAF_ERR_CANCELLED;
            }
            const size_t b_end = std::min(tm.end_job, b_start + batch_size);
            const size_t b_count = b_end - b_start;

            std::vector<std::vector<uint8_t>> batch_chunks(b_count);
            std::vector<zlaf::v7::ChunkEncodeStats> batch_stats(b_count);
            std::atomic<int> enc_err{ZLAF_OK};
            const int32_t batch_workers = std::min<int32_t>(outer_workers, static_cast<int32_t>(b_count));

            zlaf::parallel_for_items(b_count, batch_workers, [&](size_t bi) {
                if (enc_err.load(std::memory_order_relaxed) != ZLAF_OK) return;
                if (cancel_flag && *cancel_flag) {
                    enc_err.store(ZLAF_ERR_CANCELLED, std::memory_order_relaxed);
                    return;
                }
                const auto &j = jobs[b_start + bi];
                const uint8_t *pcm_ptr = track_pcm_ptr + static_cast<size_t>(j.track_frame_off) * fb;
                int rc = zlaf::v7::encode_chunk(
                    pcm_ptr,
                    j.pcm_bytes,
                    j.sample_rate,
                    j.channels,
                    j.sample_width,
                    profile_id,
                    inner_workers,
                    batch_chunks[bi],
                    &batch_stats[bi],
                    cancel_flag
                );
                if (rc != ZLAF_OK) {
                    enc_err.store(rc, std::memory_order_relaxed);
                }
            });
            if (enc_err.load() != ZLAF_OK) {
                cleanup_tmp();
                copy_cstr(err_out, err_cap, zlaf_status_message(enc_err.load()));
                return enc_err.load();
            }

            if (verify_after) {
                std::atomic<int> ver_err{ZLAF_OK};
                zlaf::parallel_for_items(b_count, batch_workers, [&](size_t bi) {
                    if (ver_err.load(std::memory_order_relaxed) != ZLAF_OK) return;
                    const auto &j = jobs[b_start + bi];
                    const uint8_t *pcm_ptr = track_pcm_ptr + static_cast<size_t>(j.track_frame_off) * fb;
                    zlaf::v7::DecodedChunk dc;
                    int rc = zlaf::v7::decode_chunk(batch_chunks[bi].data(), batch_chunks[bi].size(), dc, cancel_flag);
                    if (rc != ZLAF_OK) {
                        ver_err.store(rc, std::memory_order_relaxed);
                        return;
                    }
                    if (dc.pcm.size() != j.pcm_bytes ||
                        std::memcmp(dc.pcm.data(), pcm_ptr, j.pcm_bytes) != 0) {
                        ver_err.store(ZLAF_ERR_VERIFY_FAILED, std::memory_order_relaxed);
                    }
                });
                if (ver_err.load() != ZLAF_OK) {
                    cleanup_tmp();
                    copy_cstr(err_out, err_cap, "Lossless chunk verification failed");
                    return ver_err.load();
                }
                for (size_t bi = 0; bi < b_count; ++bi) {
                    const auto &j = jobs[b_start + bi];
                    orig_sha.update(track_pcm_ptr + static_cast<size_t>(j.track_frame_off) * fb, j.pcm_bytes);
                }
            }
            /* Feed the PCM SHA-256 unconditionally (not only under
             * verify_after): the v8-era manifest carries pcm_sha256. */
            if (!verify_after) {
                for (size_t bi = 0; bi < b_count; ++bi) {
                    const auto &j = jobs[b_start + bi];
                    orig_sha.update(track_pcm_ptr + static_cast<size_t>(j.track_frame_off) * fb, j.pcm_bytes);
                }
            }

            // Stream batch chunks sequentially to disk/buffer, record seek entries, and free immediately.
            for (size_t bi = 0; bi < b_count; ++bi) {
                const size_t ci = b_start + bi;
                const auto &j = jobs[ci];
                auto &cbytes = batch_chunks[bi];
                if (cbytes.empty()) {
                    cleanup_tmp();
                    copy_cstr(err_out, err_cap, "Internal error: zero-length encoded V7 chunk");
                    return ZLAF_ERR_CORRUPT;
                }
                auto &se = seek_table[ci];
                se.start_sample = j.start_sample;
                se.file_offset = cur_off;
                se.compressed_bytes = static_cast<uint32_t>(cbytes.size());
                se.frame_count = j.frame_count;
                se.chunk_crc32 = zlaf::v7::crc32(cbytes.data(), cbytes.size());
                se.track_index = static_cast<uint32_t>(j.track_idx);

                if (to_file) {
                    out_file.write(reinterpret_cast<const char *>(cbytes.data()), static_cast<std::streamsize>(cbytes.size()));
                    if (!out_file.good()) {
                        cleanup_tmp();
                        copy_cstr(err_out, err_cap, "I/O error writing V7 chunk stream");
                        return ZLAF_ERR_IO;
                    }
                } else if (out_bytes) {
                    out_bytes->insert(out_bytes->end(), cbytes.begin(), cbytes.end());
                }

                cur_off += cbytes.size();
                order_sum += batch_stats[bi].order_sum;
                num_orders += batch_stats[bi].num_orders;
                cross_cnt += batch_stats[bi].cross_cnt;
                lms_cnt += batch_stats[bi].lms_cnt;
                num_blocks += batch_stats[bi].num_blocks;
                ++chunks_done;
                pcm_bytes_done += j.pcm_bytes;
                comp_bytes_done += cbytes.size();
                frames_done += j.frame_count;

                std::vector<uint8_t>().swap(cbytes); // Free compressed chunk immediately
            }

            if (ev_cb || prog_cb) {
                const auto now = std::chrono::steady_clock::now();
                const bool is_final = (chunks_done == jobs.size());
                if (is_final || now - last_stream_emit >= std::chrono::milliseconds(75)) {
                    last_stream_emit = now;
                    const float frac = jobs.empty() ? 1.0f : (static_cast<float>(chunks_done) / static_cast<float>(jobs.size()));
                    float p01 = std::min(0.86f, 0.28f + 0.58f * frac);
                    if (p01 < last_progress_01) p01 = last_progress_01;
                    else last_progress_01 = p01;

                    const double secs = std::max(1e-6, std::chrono::duration<double>(now - t0).count());
                    const double mib_s = (static_cast<double>(pcm_bytes_done) / (1024.0 * 1024.0)) / secs;
                    const double ratio = (pcm_bytes_done > 0)
                        ? (static_cast<double>(comp_bytes_done) / static_cast<double>(pcm_bytes_done))
                        : 0.0;
                    const double audio_done_sec = (total_samples > 0)
                        ? (total_audio_sec * (static_cast<double>(frames_done) / static_cast<double>(total_samples)))
                        : 0.0;

                    zlaf_encode_progress_event_t ev{};
                    ev.phase = ZLAF_PHASE_STREAM;
                    ev.progress_01 = p01;
                    ev.worker_threads = outer_workers;
                    ev.pcm_frames_done = frames_done;
                    ev.pcm_bytes_read = pcm_bytes_done;
                    ev.compressed_bytes_written = comp_bytes_done;
                    ev.compression_ratio = ratio;
                    ev.throughput_mb_s = mib_s;
                    ev.realtime_x = audio_done_sec > 0.0 ? (audio_done_sec / secs) : 0.0;
                    ev.bitrate_kbps = audio_done_sec > 0.0 ? (static_cast<double>(comp_bytes_done) * 8.0 / 1000.0) / audio_done_sec : 0.0;
                    char msg[256];
                    std::snprintf(msg, sizeof(msg),
                                  "Stage 3/6 V7 Cov-LPC-%d + Rice/LZMA2 · chunk %zu/%zu · ratio %.3f · %.1f MiB/s · %d worker(s)",
                                  prof.max_order, chunks_done, jobs.size(), ratio, mib_s, outer_workers);
                    copy_cstr(ev.message, sizeof(ev.message), msg);
                    emit_v7(ev);
                }
            }
        }
        // active_wav goes out of scope here, releasing this track's PCM before loading the next track.
    }

    if (can_album_rg) {
        const auto alr = album_meter.finalize();
        am.has_replaygain_album_db = 1;
        am.replaygain_album_db = alr.gain_db;
        am.has_replaygain_album_peak = 1;
        am.replaygain_album_peak = alr.true_peak_linear;
    }

    // Stage 4: Chunk Table & Seek Index + manifest build
    const uint64_t seek_table_off = cur_off;
    const uint64_t seek_table_bytes = static_cast<uint64_t>(seek_table.size()) * ZLAF_V7_SEEK_ENTRY_SIZE;
    const uint64_t artwork_off = seek_table_off + seek_table_bytes;
    const uint64_t artwork_bytes = art_dedup.total_stored_bytes();
    const uint64_t manifest_off = artwork_off + artwork_bytes;

    const std::string profile_label = std::string("V7-CovLPC-") + std::to_string(prof.max_order) +
                                      "-" + prof.name + "/" + std::to_string(chunk_ms) + "ms";
    /* Finalize the PCM SHA-256 before the manifest build so the v8 manifest
     * can carry pcm_sha256 (was: verify_after-only, computed after Stage 4). */
    const std::string full_sha = orig_sha.finalize_hex();
    const std::string manifest_str = build_v7_manifest(
        is_album,
        profile_label,
        base_sr,
        base_ch,
        base_bd,
        total_samples,
        am,
        art_dedup.blobs(),
        track_infos,
        full_sha
    );

    if (ev_cb || prog_cb) {
        zlaf_encode_progress_event_t ev{};
        ev.phase = ZLAF_PHASE_METADATA_ART;
        ev.progress_01 = 0.89f;
        ev.pcm_frames_done = total_samples;
        ev.pcm_bytes_read = total_pcm_bytes;
        ev.compressed_bytes_written = comp_bytes_done;
        ev.header_bytes = ZLAF_V7_HEADER_SIZE + seek_table_bytes;
        ev.metadata_bytes = manifest_str.size();
        ev.art_offset = artwork_off;
        ev.art_encoded_bytes = artwork_bytes;
        char msg[256];
        std::snprintf(msg, sizeof(msg), "Stage 4/6 Chunk Table & Seek Index (%zu entries, %llu B manifest)...",
                      seek_table.size(), static_cast<unsigned long long>(manifest_str.size()));
        copy_cstr(ev.message, sizeof(ev.message), msg);
        emit_v7(ev);
    }

    uint16_t flags = ZLAF_V7_FLAG_CHUNK_ALIGNED_TRACKS;
    if (is_album) flags |= ZLAF_V7_FLAG_ALBUM_CONTAINER;
    if (heterogeneous) flags |= ZLAF_V7_FLAG_HETEROGENEOUS_TRACKS;
    if (!art_dedup.blobs().empty()) flags |= ZLAF_V7_FLAG_HAS_ARTWORK;
    if (compute_rg || am.has_replaygain_album_db) flags |= ZLAF_V7_FLAG_HAS_REPLAYGAIN;

    V7Header hdr;
    hdr.flags = flags;
    hdr.audio_offset = ZLAF_V7_HEADER_SIZE;
    hdr.seek_table_offset = seek_table_off;
    hdr.artwork_offset = artwork_off;
    hdr.manifest_offset = manifest_off;
    hdr.manifest_length = manifest_str.size();
    hdr.chunk_count = static_cast<uint32_t>(seek_table.size());
    hdr.chunk_duration_ms = chunk_ms;
    hdr.track_count = static_cast<uint32_t>(track_infos.size());

    uint8_t hbuf[ZLAF_V7_HEADER_SIZE];
    encode_v7_header(hdr, hbuf);

    // Stage 5: Integrity SHA-256 & Decode Verify summary
    // (full_sha already finalized above, before the manifest build)
    if (ev_cb || prog_cb) {
        zlaf_encode_progress_event_t ev{};
        ev.phase = ZLAF_PHASE_VERIFY;
        ev.progress_01 = 0.94f;
        ev.pcm_frames_done = total_samples;
        ev.pcm_bytes_read = total_pcm_bytes;
        ev.compressed_bytes_written = comp_bytes_done;
        ev.compression_ratio = total_pcm_bytes > 0
            ? (static_cast<double>(comp_bytes_done) / static_cast<double>(total_pcm_bytes)) : 0.0;
        copy_cstr(ev.payload_sha256_hex, sizeof(ev.payload_sha256_hex), full_sha);
        char msg[256];
        std::snprintf(msg, sizeof(msg),
                      verify_after
                          ? "Stage 5/6 Integrity SHA-256 & Decode Verify passed (%zu chunks)"
                          : "Stage 5/6 Seek table CRC-32 finalized (%zu chunks, decode verify skipped)",
                      seek_table.size());
        copy_cstr(ev.message, sizeof(ev.message), msg);
        emit_v7(ev);
    }

    const uint64_t final_size = manifest_off + manifest_str.size();
    if (out_bytes) {
        std::memcpy(out_bytes->data(), hbuf, ZLAF_V7_HEADER_SIZE);
        uint8_t sb[ZLAF_V7_SEEK_ENTRY_SIZE];
        for (const auto &se : seek_table) {
            encode_seek_entry(se, sb);
            out_bytes->insert(out_bytes->end(), sb, sb + ZLAF_V7_SEEK_ENTRY_SIZE);
        }
        for (const auto &a : art_dedup.blobs()) {
            out_bytes->insert(out_bytes->end(), a.stored_bytes.begin(), a.stored_bytes.end());
        }
        out_bytes->insert(out_bytes->end(), manifest_str.begin(), manifest_str.end());
    } else if (to_file) {
        uint8_t sb[ZLAF_V7_SEEK_ENTRY_SIZE];
        for (const auto &se : seek_table) {
            encode_seek_entry(se, sb);
            out_file.write(reinterpret_cast<const char *>(sb), ZLAF_V7_SEEK_ENTRY_SIZE);
        }
        for (const auto &a : art_dedup.blobs()) {
            if (!a.stored_bytes.empty()) {
                out_file.write(reinterpret_cast<const char *>(a.stored_bytes.data()), static_cast<std::streamsize>(a.stored_bytes.size()));
            }
        }
        out_file.write(manifest_str.data(), static_cast<std::streamsize>(manifest_str.size()));

        // Seek back to offset 0 and write finalized header with CRC-32
        out_file.seekp(0, std::ios::beg);
        out_file.write(reinterpret_cast<const char *>(hbuf), ZLAF_V7_HEADER_SIZE);
        out_file.flush();
        const bool ok_io = out_file.good();
        out_file.close();
        std::error_code ec;
        if (!ok_io) {
            std::filesystem::remove(tmp_p, ec);
            copy_cstr(err_out, err_cap, "I/O error writing V7 container");
            return ZLAF_ERR_IO;
        }
        if (overwrite && std::filesystem::exists(out_p, ec)) {
            std::filesystem::remove(out_p, ec);
        }
#ifdef _WIN32
        /* DEF-13(c): keep the replaced target's read-only attribute across commit. */
        bool target_was_readonly = false;
        {
            const DWORD attrs = GetFileAttributesW(out_p.c_str());
            if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_READONLY)) {
                target_was_readonly = true;
            }
        }
#endif
        std::filesystem::rename(tmp_p, out_p, ec);
        if (ec) {
            std::filesystem::remove(tmp_p, ec);
            copy_cstr(err_out, err_cap, "Failed committing V7 container");
            return ZLAF_ERR_IO;
        }
#ifdef _WIN32
        if (target_was_readonly) {
            DWORD attrs = GetFileAttributesW(out_p.c_str());
            if (attrs != INVALID_FILE_ATTRIBUTES) {
                SetFileAttributesW(out_p.c_str(), attrs | FILE_ATTRIBUTE_READONLY);
            }
        }
#endif
    }

    const double total_elapsed_sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();

    // Stage 6: Atomic Finalise
    if (ev_cb || prog_cb) {
        const double secs = std::max(1e-6, total_elapsed_sec);
        zlaf_encode_progress_event_t ev{};
        ev.phase = ZLAF_PHASE_PUBLISH;
        ev.progress_01 = 1.00f;
        ev.temp_flush_ok = 1;
        ev.atomic_rename_ok = 1;
        ev.worker_threads = outer_workers;
        ev.pcm_frames_done = total_samples;
        ev.pcm_bytes_read = total_pcm_bytes;
        ev.compressed_bytes_written = comp_bytes_done;
        ev.compression_ratio = total_pcm_bytes > 0
            ? (static_cast<double>(comp_bytes_done) / static_cast<double>(total_pcm_bytes)) : 0.0;
        ev.throughput_mb_s = (static_cast<double>(total_pcm_bytes) / (1024.0 * 1024.0)) / secs;
        ev.realtime_x = total_audio_sec > 0.0 ? (total_audio_sec / secs) : 0.0;
        ev.bitrate_kbps = total_audio_sec > 0.0 ? (static_cast<double>(comp_bytes_done) * 8.0 / 1000.0) / total_audio_sec : 0.0;
        copy_cstr(ev.payload_sha256_hex, sizeof(ev.payload_sha256_hex), full_sha);
        copy_cstr(ev.message, sizeof(ev.message), "Stage 6/6 Atomic Finalise complete — published 7ZLAF v7 container");
        emit_v7(ev);
    }

    if (out_stats) {
        std::memset(out_stats, 0, sizeof(*out_stats));
        copy_cstr(out_stats->effective_profile, sizeof(out_stats->effective_profile), prof.name);
        copy_cstr(out_stats->simd_isa, sizeof(out_stats->simd_isa), zlaf_v7_simd_isa());
        out_stats->chunk_duration_ms = chunk_ms;
        out_stats->chunk_count = static_cast<uint32_t>(seek_table.size());
        out_stats->pcm_bytes = total_pcm_bytes;
        out_stats->output_bytes = final_size;
        out_stats->audio_only_bytes = final_size - artwork_bytes - manifest_str.size();
        out_stats->artwork_orig_bytes = art_dedup.total_orig_bytes();
        out_stats->artwork_stored_bytes = artwork_bytes;
        const uint64_t wav_equiv = total_pcm_bytes + 44ULL * track_count;
        out_stats->savings_pct = (wav_equiv > 0)
            ? (1.0 - static_cast<double>(out_stats->audio_only_bytes) / static_cast<double>(wav_equiv)) * 100.0
            : 0.0;
        out_stats->avg_lpc_order = (num_orders == 0) ? 0.0 : (order_sum / static_cast<double>(num_orders));
        out_stats->cross_channel_pct = (base_ch == 2 && num_blocks > 0)
            ? (static_cast<double>(cross_cnt) * 100.0 / static_cast<double>(num_blocks))
            : 0.0;
        out_stats->lms_pct = (num_orders == 0) ? 0.0 : (static_cast<double>(lms_cnt) * 100.0 / static_cast<double>(num_orders));
        out_stats->elapsed_sec = total_elapsed_sec;
        out_stats->lossless_verified = verify_after ? 1 : 0;
        copy_cstr(out_stats->pcm_sha256, sizeof(out_stats->pcm_sha256), full_sha);
    }
    return ZLAF_OK;
}

int assemble_v7_container(
    const zlaf_v7_track_pcm_input_t *tracks,
    size_t track_count,
    const zlaf_album_metadata_t *in_album_meta,
    const zlaf_v7_encode_options_t *opts,
    std::vector<uint8_t> *out_bytes,
    const char *out_file_path,
    zlaf_v7_encode_stats_t *out_stats,
    char *err_out,
    size_t err_cap
) {
    if (!tracks || track_count == 0) {
        copy_cstr(err_out, err_cap, "No input tracks provided");
        return ZLAF_ERR_INVALID_ARG;
    }
    std::vector<V7TrackSource> sources(track_count);
    for (size_t i = 0; i < track_count; ++i) {
        sources[i].pcm_data = tracks[i].pcm_data;
        sources[i].pcm_len = tracks[i].pcm_len;
        sources[i].sample_rate = tracks[i].sample_rate;
        sources[i].channels = tracks[i].channels;
        sources[i].bit_depth = tracks[i].bit_depth;
        sources[i].artwork_data = tracks[i].artwork_data;
        sources[i].artwork_len = tracks[i].artwork_len;
        sources[i].artwork_mime = tracks[i].artwork_mime;
        sources[i].meta = tracks[i].meta;
    }
    return assemble_v7_container_impl(sources, in_album_meta, opts, out_bytes, out_file_path, out_stats, err_out, err_cap);
}

} // namespace

/* =========================================================================
 * Reader State (Memory-Mapped / FD + LRU Chunk Cache)
 * ========================================================================= */
struct zlaf_v7_reader_s {
    MappedSource source;
    V7Header hdr;
    std::vector<zlaf_v7_seek_entry_t> seek_table;
    std::string manifest_str;
    zlaf::json::Value manifest_root;
    std::vector<zlaf_album_track_info_t> tracks;
    std::vector<zlaf_album_artwork_info_t> artworks;
    zlaf_v7_probe_t probe{};
    int32_t workers = 1;

    uint64_t cur_sample = 0;

    struct CachedChunk {
        size_t chunk_idx = SIZE_MAX;
        uint64_t start_sample = 0;
        uint32_t frame_count = 0;
        std::vector<uint8_t> pcm;
    };
    static constexpr size_t kMaxCacheChunks = 6;
    std::deque<CachedChunk> cache;

    int init_reader(int32_t max_workers, char *err_out, size_t err_cap) {
        std::string err;
        int rc = read_metadata_from_source(source, hdr, seek_table, manifest_str, manifest_root, err);
        if (rc != ZLAF_OK) {
            copy_cstr(err_out, err_cap, err);
            return rc;
        }
        fill_probe_struct(hdr, manifest_str, manifest_root, &probe, false);
        parse_tracks_and_art_json(manifest_root, tracks, artworks, probe.sample_rate, probe.channels, probe.bit_depth);
        workers = resolve_v7_workers(max_workers);
        return ZLAF_OK;
    }

    const zlaf_album_track_info_t *find_track_for_sample(uint64_t s) const noexcept {
        for (const auto &t : tracks) {
            if (s >= t.start_sample && s < t.end_sample) return &t;
        }
        return nullptr;
    }

    int load_chunk_cached(size_t ci, const CachedChunk *&out_ptr) {
        for (size_t i = 0; i < cache.size(); ++i) {
            if (cache[i].chunk_idx == ci) {
                if (i != 0) {
                    CachedChunk tmp = std::move(cache[i]);
                    cache.erase(cache.begin() + static_cast<std::ptrdiff_t>(i));
                    cache.push_front(std::move(tmp));
                }
                out_ptr = &cache.front();
                return ZLAF_OK;
            }
        }
        if (ci >= seek_table.size()) return ZLAF_ERR_CORRUPT;
        const auto &se = seek_table[ci];
        if (se.file_offset < hdr.audio_offset || se.file_offset > hdr.seek_table_offset ||
            se.compressed_bytes > hdr.seek_table_offset - se.file_offset) {
            return ZLAF_ERR_CORRUPT;
        }

        const uint8_t *cptr = source.mapped_span(se.file_offset, se.compressed_bytes);
        std::vector<uint8_t> cbuf;
        if (!cptr) {
            if (!source.read_vec(se.file_offset, se.compressed_bytes, cbuf)) return ZLAF_ERR_IO;
            cptr = cbuf.data();
        }
        if (zlaf::v7::crc32(cptr, se.compressed_bytes) != se.chunk_crc32) {
            return ZLAF_ERR_VERIFY_FAILED;
        }

        zlaf::v7::DecodedChunk dc;
        int rc = zlaf::v7::decode_chunk(cptr, se.compressed_bytes, dc, nullptr);
        if (rc != ZLAF_OK) return rc;
        if (dc.frame_count != se.frame_count) return ZLAF_ERR_CORRUPT;

        CachedChunk entry;
        entry.chunk_idx = ci;
        entry.start_sample = se.start_sample;
        entry.frame_count = dc.frame_count;
        entry.pcm = std::move(dc.pcm);
        cache.push_front(std::move(entry));
        if (cache.size() > kMaxCacheChunks) cache.pop_back();
        out_ptr = &cache.front();
        return ZLAF_OK;
    }
};

extern "C" {

ZLAF_API int zlaf_v7_is_buffer(const uint8_t *data, size_t len) {
    return (data && len >= 6 && std::memcmp(data, zlaf::v7::kFileMagic, 6) == 0) ? 1 : 0;
}

ZLAF_API int zlaf_v7_is_file(const char *utf8_path) {
    if (!utf8_path || !utf8_path[0]) return 0;
    std::ifstream f(zlaf::path_from_utf8(utf8_path), std::ios::binary);
    if (!f) return 0;
    uint8_t m[6]{};
    f.read(reinterpret_cast<char *>(m), 6);
    return (f && f.gcount() == 6 && std::memcmp(m, zlaf::v7::kFileMagic, 6) == 0) ? 1 : 0;
}

ZLAF_API int zlaf_v7_probe_buffer(
    const uint8_t *data,
    size_t len,
    zlaf_v7_probe_t *out_probe,
    char *err_out,
    size_t err_cap
) {
    if (!data || !out_probe) { copy_cstr(err_out, err_cap, "Invalid probe arguments"); return ZLAF_ERR_INVALID_ARG; }
    std::memset(out_probe, 0, sizeof(*out_probe));
    MappedSource src;
    if (!src.open_memory(data, len)) return ZLAF_ERR_INVALID_ARG;
    V7Header hdr;
    std::vector<zlaf_v7_seek_entry_t> tbl;
    std::string man_s, err;
    zlaf::json::Value root;
    int rc = read_metadata_from_source(src, hdr, tbl, man_s, root, err);
    if (rc != ZLAF_OK) { copy_cstr(err_out, err_cap, err); return rc; }
    fill_probe_struct(hdr, man_s, root, out_probe, true);
    return ZLAF_OK;
}

ZLAF_API int zlaf_v7_probe_file(
    const char *utf8_path,
    zlaf_v7_probe_t *out_probe,
    char *err_out,
    size_t err_cap
) {
    if (!utf8_path || !out_probe) { copy_cstr(err_out, err_cap, "Invalid probe arguments"); return ZLAF_ERR_INVALID_ARG; }
    std::memset(out_probe, 0, sizeof(*out_probe));
    MappedSource src;
    std::string err;
    if (!src.open_file_path(utf8_path, err)) { copy_cstr(err_out, err_cap, err); return ZLAF_ERR_IO; }
    V7Header hdr;
    std::vector<zlaf_v7_seek_entry_t> tbl;
    std::string man_s;
    zlaf::json::Value root;
    int rc = read_metadata_from_source(src, hdr, tbl, man_s, root, err);
    if (rc != ZLAF_OK) { copy_cstr(err_out, err_cap, err); return rc; }
    fill_probe_struct(hdr, man_s, root, out_probe, true);
    return ZLAF_OK;
}

ZLAF_API void zlaf_v7_free_probe(zlaf_v7_probe_t *probe) {
    if (!probe) return;
    std::free(probe->manifest_json);
    std::memset(probe, 0, sizeof(*probe));
}

ZLAF_API int zlaf_v7_get_tracks_file(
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

    zlaf_v7_reader_t *r = nullptr;
    int rc = zlaf_v7_open_file(utf8_path, 1, &r, err_out, err_cap);
    if (rc != ZLAF_OK) return rc;

    if (out_album_meta) *out_album_meta = r->probe.album_meta;
    if (out_tracks && !r->tracks.empty()) {
        *out_tracks = static_cast<zlaf_album_track_info_t *>(std::malloc(r->tracks.size() * sizeof(zlaf_album_track_info_t)));
        if (!*out_tracks) { zlaf_v7_close(r); return ZLAF_ERR_OOM; }
        std::memcpy(*out_tracks, r->tracks.data(), r->tracks.size() * sizeof(zlaf_album_track_info_t));
    }
    if (out_track_count) *out_track_count = static_cast<uint32_t>(r->tracks.size());
    if (out_artworks && !r->artworks.empty()) {
        *out_artworks = static_cast<zlaf_album_artwork_info_t *>(std::malloc(r->artworks.size() * sizeof(zlaf_album_artwork_info_t)));
        if (!*out_artworks) {
            if (out_tracks) { std::free(*out_tracks); *out_tracks = nullptr; }
            zlaf_v7_close(r);
            return ZLAF_ERR_OOM;
        }
        std::memcpy(*out_artworks, r->artworks.data(), r->artworks.size() * sizeof(zlaf_album_artwork_info_t));
    }
    if (out_artwork_count) *out_artwork_count = static_cast<uint32_t>(r->artworks.size());
    zlaf_v7_close(r);
    return ZLAF_OK;
}

ZLAF_API int zlaf_v7_get_seek_table_file(
    const char *utf8_path,
    zlaf_v7_seek_entry_t **out_entries,
    uint32_t *out_count,
    char *err_out,
    size_t err_cap
) {
    if (out_entries) *out_entries = nullptr;
    if (out_count) *out_count = 0;
    if (!utf8_path || !out_entries || !out_count) return ZLAF_ERR_INVALID_ARG;

    zlaf_v7_reader_t *r = nullptr;
    int rc = zlaf_v7_open_file(utf8_path, 1, &r, err_out, err_cap);
    if (rc != ZLAF_OK) return rc;

    if (!r->seek_table.empty()) {
        *out_entries = static_cast<zlaf_v7_seek_entry_t *>(std::malloc(r->seek_table.size() * sizeof(zlaf_v7_seek_entry_t)));
        if (!*out_entries) { zlaf_v7_close(r); return ZLAF_ERR_OOM; }
        std::memcpy(*out_entries, r->seek_table.data(), r->seek_table.size() * sizeof(zlaf_v7_seek_entry_t));
    }
    *out_count = static_cast<uint32_t>(r->seek_table.size());
    zlaf_v7_close(r);
    return ZLAF_OK;
}

ZLAF_API int zlaf_v7_extract_artwork_file(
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

    zlaf_v7_reader_t *r = nullptr;
    int rc = zlaf_v7_open_file(utf8_path, 1, &r, err_out, err_cap);
    if (rc != ZLAF_OK) return rc;
    rc = zlaf_v7_reader_extract_artwork(r, art_id, out_bytes, out_len, mime_out, mime_cap);
    if (rc != ZLAF_OK) copy_cstr(err_out, err_cap, "Artwork ID not found or corrupt");
    zlaf_v7_close(r);
    return rc;
}

ZLAF_API int zlaf_v7_verify_file(
    const char *utf8_path,
    int quick_mode,
    volatile int *cancel_flag,
    zlaf_album_verify_report_t *out_report
) {
    if (!utf8_path || !out_report) return ZLAF_ERR_INVALID_ARG;
    std::memset(out_report, 0, sizeof(*out_report));
    out_report->quick_mode = quick_mode ? 1 : 0;
    out_report->failed_chunk_index = -1;
    out_report->failed_track_index = -1;

    MappedSource src;
    std::string err;
    if (!src.open_file_path(utf8_path, err)) {
        copy_cstr(out_report->error_message, sizeof(out_report->error_message), err);
        return ZLAF_ERR_IO;
    }
    uint8_t hbuf[ZLAF_V7_HEADER_SIZE]{};
    if (!src.read_at(0, hbuf, ZLAF_V7_HEADER_SIZE) || std::memcmp(hbuf, zlaf::v7::kFileMagic, 6) != 0) {
        copy_cstr(out_report->error_message, sizeof(out_report->error_message), "Invalid 7ZLAF v7 magic or truncated header");
        return ZLAF_ERR_CORRUPT;
    }

    V7Header hdr;
    uint32_t calc_crc = 0;
    const bool hcrc_ok = decode_v7_header(hbuf, ZLAF_V7_HEADER_SIZE, hdr, &calc_crc);
    out_report->header_crc_expected = hdr.header_crc32;
    out_report->header_crc_actual = calc_crc;
    if (!hcrc_ok) {
        copy_cstr(out_report->error_message, sizeof(out_report->error_message), "Header CRC-32 mismatch");
        return ZLAF_ERR_VERIFY_FAILED;
    }

    std::vector<zlaf_v7_seek_entry_t> tbl;
    std::string man_s;
    zlaf::json::Value root;
    int rc = read_metadata_from_source(src, hdr, tbl, man_s, root, err);
    if (rc != ZLAF_OK) {
        copy_cstr(out_report->error_message, sizeof(out_report->error_message), err);
        return rc;
    }

    std::vector<zlaf_album_track_info_t> tracks;
    std::vector<zlaf_album_artwork_info_t> arts;
    parse_tracks_and_art_json(root, tracks, arts);
    out_report->tracks_checked = static_cast<uint32_t>(tracks.size());

    if (quick_mode) {
        out_report->ok = 1;
        return ZLAF_OK;
    }

    for (uint32_t i = 0; i < hdr.chunk_count; ++i) {
        if (cancel_flag && *cancel_flag) return ZLAF_ERR_CANCELLED;
        const auto &se = tbl[i];
        if (se.file_offset < hdr.audio_offset || se.file_offset > hdr.seek_table_offset ||
            se.compressed_bytes > hdr.seek_table_offset - se.file_offset) {
            out_report->failed_chunk_index = static_cast<int32_t>(i);
            out_report->failed_track_index = static_cast<int32_t>(se.track_index);
            copy_cstr(out_report->error_message, sizeof(out_report->error_message), "Chunk extends beyond audio section");
            return ZLAF_ERR_CORRUPT;
        }
        const uint8_t *cptr = src.mapped_span(se.file_offset, se.compressed_bytes);
        std::vector<uint8_t> cbuf;
        if (!cptr) {
            if (!src.read_vec(se.file_offset, se.compressed_bytes, cbuf)) {
                out_report->failed_chunk_index = static_cast<int32_t>(i);
                out_report->failed_track_index = static_cast<int32_t>(se.track_index);
                copy_cstr(out_report->error_message, sizeof(out_report->error_message), "I/O error reading chunk");
                return ZLAF_ERR_IO;
            }
            cptr = cbuf.data();
        }
        const uint32_t crc = zlaf::v7::crc32(cptr, se.compressed_bytes);
        ++out_report->chunks_checked;
        if (crc != se.chunk_crc32) {
            out_report->failed_chunk_index = static_cast<int32_t>(i);
            out_report->failed_track_index = static_cast<int32_t>(se.track_index);
            out_report->chunk_crc_expected = se.chunk_crc32;
            out_report->chunk_crc_actual = crc;
            char msg[160];
            std::snprintf(msg, sizeof(msg), "Chunk %u (track %u) CRC-32 mismatch: expected 0x%08X, got 0x%08X",
                          i, se.track_index, se.chunk_crc32, crc);
            copy_cstr(out_report->error_message, sizeof(out_report->error_message), msg);
            return ZLAF_ERR_VERIFY_FAILED;
        }
    }

    out_report->ok = 1;
    return ZLAF_OK;
}

ZLAF_API void zlaf_v7_default_encode_options(zlaf_v7_encode_options_t *out_opts) {
    if (!out_opts) return;
    std::memset(out_opts, 0, sizeof(*out_opts));
    out_opts->chunk_duration_ms = ZLAF_V7_DEFAULT_CHUNK_MS;
    out_opts->worker_threads = 0;
    out_opts->profile_id = ZLAF_V7_PROFILE_FAST;
    out_opts->is_album = 0;
    out_opts->compute_replaygain = 0;
    out_opts->overwrite = 1;
    out_opts->verify_after_encode = 1;
    out_opts->event_cb = nullptr;
    out_opts->event_user_data = nullptr;
}

ZLAF_API int zlaf_v7_encode_pcm_to_buffer(
    const uint8_t *pcm_data,
    size_t pcm_len,
    uint16_t channels,
    uint16_t sample_width,
    uint32_t sample_rate,
    const zlaf_v7_encode_options_t *options,
    uint8_t **out_file_bytes,
    size_t *out_file_len,
    zlaf_v7_encode_stats_t *out_stats
) {
    if (!pcm_data || pcm_len == 0 || !out_file_bytes || !out_file_len) return ZLAF_ERR_INVALID_ARG;
    *out_file_bytes = nullptr;
    *out_file_len = 0;

    zlaf_v7_track_pcm_input_t trk{};
    trk.pcm_data = pcm_data;
    trk.pcm_len = pcm_len;
    trk.sample_rate = sample_rate;
    trk.channels = channels;
    trk.bit_depth = static_cast<uint16_t>(sample_width * 8u);
    trk.meta.index = 1;

    zlaf_v7_encode_options_t eff_opts{};
    if (options) eff_opts = *options;
    else zlaf_v7_default_encode_options(&eff_opts);
    eff_opts.is_album = options ? options->is_album : 0;

    try {
        std::vector<uint8_t> container;
        int rc = assemble_v7_container(&trk, 1, nullptr, &eff_opts, &container, nullptr, out_stats, nullptr, 0);
        if (rc != ZLAF_OK) return rc;
        uint8_t *buf = static_cast<uint8_t *>(std::malloc(container.size()));
        if (!buf) return ZLAF_ERR_OOM;
        std::memcpy(buf, container.data(), container.size());
        *out_file_bytes = buf;
        *out_file_len = container.size();
        return ZLAF_OK;
    } catch (const std::bad_alloc &) {
        return ZLAF_ERR_OOM;
    }
}

ZLAF_API int zlaf_v7_encode_pcm_to_file(
    const uint8_t *pcm_data,
    size_t pcm_len,
    uint16_t channels,
    uint16_t sample_width,
    uint32_t sample_rate,
    const zlaf_v7_encode_options_t *options,
    const char *utf8_out_7zlaf_path,
    zlaf_v7_encode_stats_t *out_stats,
    char *err_out,
    size_t err_cap
) {
    if (!pcm_data || pcm_len == 0 || !utf8_out_7zlaf_path || !utf8_out_7zlaf_path[0]) {
        copy_cstr(err_out, err_cap, "Invalid PCM or output path");
        return ZLAF_ERR_INVALID_ARG;
    }
    if (sample_width != 1u && sample_width != 2u && sample_width != 3u && sample_width != 4u) {
        copy_cstr(err_out, err_cap, "Unsupported sample width");
        return ZLAF_ERR_INVALID_ARG;
    }

    zlaf_v7_track_pcm_input_t trk{};
    trk.pcm_data = pcm_data;
    trk.pcm_len = pcm_len;
    trk.sample_rate = sample_rate;
    trk.channels = channels;
    trk.bit_depth = static_cast<uint16_t>(sample_width * 8u);
    trk.meta.index = 1;

    zlaf_v7_encode_options_t eff_opts{};
    if (options) eff_opts = *options;
    else zlaf_v7_default_encode_options(&eff_opts);
    eff_opts.is_album = options ? options->is_album : 0;

    try {
        return assemble_v7_container(&trk, 1, nullptr, &eff_opts, nullptr, utf8_out_7zlaf_path, out_stats, err_out, err_cap);
    } catch (const std::bad_alloc &) {
        copy_cstr(err_out, err_cap, "Out of memory during V7 encode");
        return ZLAF_ERR_OOM;
    }
}

ZLAF_API int zlaf_v7_encode_wav_to_file(
    const char *utf8_in_wav_path,
    const char *utf8_out_7zlaf_path,
    const zlaf_v7_encode_options_t *options,
    zlaf_v7_encode_stats_t *out_stats,
    char *err_out,
    size_t err_cap
) {
    if (!utf8_in_wav_path || !utf8_out_7zlaf_path) return ZLAF_ERR_INVALID_ARG;
    try {
        std::vector<V7TrackSource> sources(1);
        sources[0].wav_path = zlaf::path_from_utf8(utf8_in_wav_path);
        sources[0].meta.index = 1;
        return assemble_v7_container_impl(sources, nullptr, options, nullptr, utf8_out_7zlaf_path, out_stats, err_out, err_cap);
    } catch (const std::bad_alloc &) {
        return ZLAF_ERR_OOM;
    }
}

ZLAF_API int zlaf_v7_pack_pcm_tracks_to_file(
    const zlaf_v7_track_pcm_input_t *tracks,
    size_t track_count,
    const char *utf8_out_path,
    const zlaf_album_metadata_t *album_meta,
    const zlaf_v7_encode_options_t *options,
    zlaf_v7_encode_stats_t *out_stats,
    char *err_out,
    size_t err_cap
) {
    if (!tracks || track_count == 0 || !utf8_out_path) return ZLAF_ERR_INVALID_ARG;
    zlaf_v7_encode_options_t eff_opts{};
    if (options) eff_opts = *options;
    else zlaf_v7_default_encode_options(&eff_opts);
    eff_opts.is_album = 1;
    try {
        return assemble_v7_container(tracks, track_count, album_meta, &eff_opts, nullptr, utf8_out_path, out_stats, err_out, err_cap);
    } catch (const std::bad_alloc &) {
        return ZLAF_ERR_OOM;
    }
}

ZLAF_API int zlaf_v7_pack_wav_files(
    const char *const *input_paths,
    size_t input_count,
    const char *utf8_out_path,
    const zlaf_album_metadata_t *album_meta,
    const zlaf_album_track_info_t *track_overrides,
    const zlaf_v7_encode_options_t *options,
    zlaf_v7_encode_stats_t *out_stats,
    char *err_out,
    size_t err_cap
) {
    if (!input_paths || input_count == 0 || !utf8_out_path) return ZLAF_ERR_INVALID_ARG;
    zlaf_v7_encode_options_t eff_opts{};
    if (options) eff_opts = *options;
    else zlaf_v7_default_encode_options(&eff_opts);
    eff_opts.is_album = 1;
    try {
        std::vector<V7TrackSource> sources(input_count);
        for (size_t i = 0; i < input_count; ++i) {
            if (!input_paths[i] || !input_paths[i][0]) return ZLAF_ERR_INVALID_ARG;
            sources[i].wav_path = zlaf::path_from_utf8(input_paths[i]);
            if (track_overrides) {
                sources[i].meta = track_overrides[i];
            } else {
                sources[i].meta.index = static_cast<uint32_t>(i + 1);
                const auto stem = sources[i].wav_path.stem();
                copy_cstr(sources[i].meta.title, sizeof(sources[i].meta.title), zlaf::path_to_utf8(stem));
            }
        }
        // Streams one WAV file at a time (probe headers up front, decode+encode+release per track)
        return assemble_v7_container_impl(sources, album_meta, &eff_opts, nullptr, utf8_out_path, out_stats, err_out, err_cap);
    } catch (const std::bad_alloc &) {
        return ZLAF_ERR_OOM;
    }
}

ZLAF_API int zlaf_v7_open_file(
    const char *utf8_path,
    int32_t max_workers,
    zlaf_v7_reader_t **out_reader,
    char *err_out,
    size_t err_cap
) {
    if (!utf8_path || !out_reader) return ZLAF_ERR_INVALID_ARG;
    *out_reader = nullptr;
    try {
        auto r = std::make_unique<zlaf_v7_reader_s>();
        std::string err;
        if (!r->source.open_file_path(utf8_path, err)) {
            copy_cstr(err_out, err_cap, err);
            return ZLAF_ERR_IO;
        }
        int rc = r->init_reader(max_workers, err_out, err_cap);
        if (rc != ZLAF_OK) return rc;
        *out_reader = r.release();
        return ZLAF_OK;
    } catch (const std::bad_alloc &) {
        return ZLAF_ERR_OOM;
    }
}

ZLAF_API int zlaf_v7_open_buffer(
    const uint8_t *data,
    size_t len,
    int32_t max_workers,
    zlaf_v7_reader_t **out_reader,
    char *err_out,
    size_t err_cap
) {
    if (!data || !out_reader) return ZLAF_ERR_INVALID_ARG;
    *out_reader = nullptr;
    try {
        auto r = std::make_unique<zlaf_v7_reader_s>();
        if (!r->source.open_memory(data, len)) return ZLAF_ERR_INVALID_ARG;
        int rc = r->init_reader(max_workers, err_out, err_cap);
        if (rc != ZLAF_OK) return rc;
        *out_reader = r.release();
        return ZLAF_OK;
    } catch (const std::bad_alloc &) {
        return ZLAF_ERR_OOM;
    }
}

ZLAF_API int zlaf_v7_open_fd(
    int posix_fd,
    uint64_t offset,
    uint64_t length,
    int32_t max_workers,
    zlaf_v7_reader_t **out_reader,
    char *err_out,
    size_t err_cap
) {
    if (posix_fd < 0 || !out_reader) return ZLAF_ERR_INVALID_ARG;
    *out_reader = nullptr;
    try {
        auto r = std::make_unique<zlaf_v7_reader_s>();
        std::string err;
        if (!r->source.open_posix_fd(posix_fd, offset, length, err)) {
            copy_cstr(err_out, err_cap, err);
            return ZLAF_ERR_IO;
        }
        int rc = r->init_reader(max_workers, err_out, err_cap);
        if (rc != ZLAF_OK) return rc;
        *out_reader = r.release();
        return ZLAF_OK;
    } catch (const std::bad_alloc &) {
        return ZLAF_ERR_OOM;
    }
}

ZLAF_API void zlaf_v7_close(zlaf_v7_reader_t *reader) {
    delete reader;
}

ZLAF_API int zlaf_v7_reader_get_probe(const zlaf_v7_reader_t *reader, zlaf_v7_probe_t *out_probe) {
    if (!reader || !out_probe) return ZLAF_ERR_INVALID_ARG;
    *out_probe = reader->probe;
    return ZLAF_OK;
}

ZLAF_API int zlaf_v7_reader_get_tracks(
    const zlaf_v7_reader_t *reader,
    const zlaf_album_track_info_t **out_tracks,
    uint32_t *out_track_count
) {
    if (!reader || !out_tracks || !out_track_count) return ZLAF_ERR_INVALID_ARG;
    *out_tracks = reader->tracks.empty() ? nullptr : reader->tracks.data();
    *out_track_count = static_cast<uint32_t>(reader->tracks.size());
    return ZLAF_OK;
}

ZLAF_API int zlaf_v7_reader_get_artworks(
    const zlaf_v7_reader_t *reader,
    const zlaf_album_artwork_info_t **out_artworks,
    uint32_t *out_artwork_count
) {
    if (!reader || !out_artworks || !out_artwork_count) return ZLAF_ERR_INVALID_ARG;
    *out_artworks = reader->artworks.empty() ? nullptr : reader->artworks.data();
    *out_artwork_count = static_cast<uint32_t>(reader->artworks.size());
    return ZLAF_OK;
}

ZLAF_API int zlaf_v7_reader_extract_artwork(
    const zlaf_v7_reader_t *reader,
    const char *art_id,
    uint8_t **out_bytes,
    size_t *out_len,
    char *mime_out,
    size_t mime_cap
) {
    if (!reader || !art_id || !out_bytes || !out_len) return ZLAF_ERR_INVALID_ARG;
    *out_bytes = nullptr;
    *out_len = 0;
    if (mime_out && mime_cap > 0) mime_out[0] = '\0';

    for (const auto &a : reader->artworks) {
        if (std::strcmp(a.id, art_id) == 0) {
            const uint64_t art_span = reader->hdr.manifest_offset - reader->hdr.artwork_offset;
            if (a.byte_offset > art_span || a.byte_length > art_span - a.byte_offset) return ZLAF_ERR_CORRUPT;
            const uint64_t abs_off = reader->hdr.artwork_offset + a.byte_offset;
            std::vector<uint8_t> stored;
            if (!reader->source.read_vec(abs_off, static_cast<size_t>(a.byte_length), stored)) return ZLAF_ERR_IO;
            std::vector<uint8_t> raw;
            if (zlaf::v5_kernel::decompress_7zart_payload(stored.data(), stored.size(), raw, nullptr) != ZLAF_OK) {
                raw = std::move(stored);
            }
            uint8_t *buf = static_cast<uint8_t *>(std::malloc(std::max<size_t>(1, raw.size())));
            if (!buf) return ZLAF_ERR_OOM;
            if (!raw.empty()) std::memcpy(buf, raw.data(), raw.size());
            *out_bytes = buf;
            *out_len = raw.size();
            copy_cstr(mime_out, mime_cap, a.mime);
            return ZLAF_OK;
        }
    }
    return ZLAF_ERR_INVALID_ARG;
}

ZLAF_API int zlaf_v7_reader_seek(zlaf_v7_reader_t *reader, uint64_t sample_index) {
    if (!reader) return ZLAF_ERR_INVALID_ARG;
    reader->cur_sample = std::min(sample_index, reader->probe.total_samples);
    return ZLAF_OK;
}

ZLAF_API int zlaf_v7_reader_current_format(
    const zlaf_v7_reader_t *reader,
    uint32_t *out_sample_rate,
    uint16_t *out_channels,
    uint16_t *out_bit_depth
) {
    if (!reader) return ZLAF_ERR_INVALID_ARG;
    uint32_t sr = reader->probe.sample_rate;
    uint16_t ch = reader->probe.channels;
    uint16_t bd = reader->probe.bit_depth;
    if (const auto *t = reader->find_track_for_sample(reader->cur_sample)) {
        resolve_track_fmt(*t, sr, ch, bd, sr, ch, bd);
    } else if (!reader->tracks.empty() && reader->cur_sample >= reader->probe.total_samples) {
        resolve_track_fmt(reader->tracks.back(), sr, ch, bd, sr, ch, bd);
    }
    if (out_sample_rate) *out_sample_rate = sr;
    if (out_channels) *out_channels = ch;
    if (out_bit_depth) *out_bit_depth = bd;
    return ZLAF_OK;
}

ZLAF_API int zlaf_v7_reader_read(
    zlaf_v7_reader_t *reader,
    uint8_t *out_pcm,
    uint32_t max_frames,
    uint32_t *out_frames_read
) {
    if (!reader || !out_pcm || !out_frames_read) return ZLAF_ERR_INVALID_ARG;
    *out_frames_read = 0;
    if (max_frames == 0 || reader->cur_sample >= reader->probe.total_samples) return ZLAF_OK;

    uint32_t cur_sr = 0;
    uint16_t cur_ch = 0, cur_bd = 0;
    size_t cur_fb = 0;
    uint32_t done = 0;

    while (done < max_frames && reader->cur_sample < reader->probe.total_samples) {
        const auto *trk = reader->find_track_for_sample(reader->cur_sample);
        uint32_t trk_sr = reader->probe.sample_rate;
        uint16_t trk_ch = reader->probe.channels;
        uint16_t trk_bd = reader->probe.bit_depth;
        if (trk) {
            resolve_track_fmt(*trk, reader->probe.sample_rate, reader->probe.channels, reader->probe.bit_depth, trk_sr, trk_ch, trk_bd);
        }
        if (done > 0 && (trk_sr != cur_sr || trk_ch != cur_ch || trk_bd != cur_bd)) {
            break; // Never mix two track formats in one read call
        }
        if (done == 0) {
            cur_sr = trk_sr;
            cur_ch = trk_ch;
            cur_bd = trk_bd;
            cur_fb = static_cast<size_t>(cur_ch) * (cur_bd / 8u);
        }

        // O(log N) binary search over seek table
        auto it = std::upper_bound(
            reader->seek_table.begin(),
            reader->seek_table.end(),
            reader->cur_sample,
            [](uint64_t val, const zlaf_v7_seek_entry_t &e) { return val < e.start_sample; }
        );
        if (it == reader->seek_table.begin()) break;
        const size_t ci = static_cast<size_t>(std::distance(reader->seek_table.begin(), it) - 1);

        const zlaf_v7_reader_s::CachedChunk *cached = nullptr;
        int rc = reader->load_chunk_cached(ci, cached);
        if (rc != ZLAF_OK) return rc;

        const uint64_t in_off = reader->cur_sample - cached->start_sample;
        if (in_off >= cached->frame_count) break;
        uint32_t avail = static_cast<uint32_t>(cached->frame_count - in_off);
        if (trk && trk->end_sample > reader->cur_sample) {
            avail = std::min(avail, static_cast<uint32_t>(std::min<uint64_t>(avail, trk->end_sample - reader->cur_sample)));
        }
        const uint32_t take = std::min(avail, max_frames - done);
        std::memcpy(
            out_pcm + static_cast<size_t>(done) * cur_fb,
            cached->pcm.data() + static_cast<size_t>(in_off) * cur_fb,
            static_cast<size_t>(take) * cur_fb
        );
        done += take;
        reader->cur_sample += take;
    }
    *out_frames_read = done;
    return ZLAF_OK;
}

static int decode_reader_range_parallel(
    zlaf_v7_reader_s *r,
    size_t first_chunk,
    size_t end_chunk,
    uint64_t expected_pcm_bytes,
    int32_t n_threads,
    volatile int *cancel_flag,
    uint8_t **out_buf,
    size_t *out_len
) {
    if (first_chunk >= end_chunk || end_chunk > r->seek_table.size()) return ZLAF_ERR_CORRUPT;
    const int brc = zlaf_decoder_check_ram_budget(expected_pcm_bytes);
    if (brc != ZLAF_OK) return brc;

    const size_t n_chunks = end_chunk - first_chunk;
    std::vector<size_t> dst_offsets(n_chunks, 0);
    std::vector<size_t> chunk_bytes(n_chunks, 0);
    size_t total_out = 0;

    for (size_t i = 0; i < n_chunks; ++i) {
        const auto &se = r->seek_table[first_chunk + i];
        if (se.file_offset < r->hdr.audio_offset || se.file_offset > r->hdr.seek_table_offset ||
            se.compressed_bytes > r->hdr.seek_table_offset - se.file_offset) {
            return ZLAF_ERR_CORRUPT;
        }
        uint32_t sr = 0, fr = 0;
        uint16_t ch = 0, bd = 0;
        uint8_t pid = 0;
        uint8_t chdr[ZLAF_V7_CHUNK_HEADER_SIZE]{};
        if (!r->source.read_at(se.file_offset, chdr, ZLAF_V7_CHUNK_HEADER_SIZE)) return ZLAF_ERR_IO;
        if (!zlaf::v7::peek_chunk_header(chdr, ZLAF_V7_CHUNK_HEADER_SIZE, sr, ch, bd, fr, pid)) {
            return ZLAF_ERR_CORRUPT;
        }
        if (fr != se.frame_count) return ZLAF_ERR_CORRUPT;
        const size_t cb = static_cast<size_t>(fr) * static_cast<size_t>(ch) * static_cast<size_t>(bd / 8u);
        dst_offsets[i] = total_out;
        chunk_bytes[i] = cb;
        total_out += cb;
    }

    uint8_t *buf = static_cast<uint8_t *>(std::malloc(std::max<size_t>(1, total_out)));
    if (!buf) return ZLAF_ERR_OOM;

    const int32_t workers = resolve_v7_workers(n_threads);
    std::atomic<int> err{ZLAF_OK};
    std::mutex io_mtx;

    zlaf::parallel_for_items(n_chunks, workers, [&](size_t i) {
        if (err.load(std::memory_order_relaxed) != ZLAF_OK) return;
        if (cancel_flag && *cancel_flag) {
            err.store(ZLAF_ERR_CANCELLED, std::memory_order_relaxed);
            return;
        }
        const auto &se = r->seek_table[first_chunk + i];
        const uint8_t *cptr = r->source.mapped_span(se.file_offset, se.compressed_bytes);
        std::vector<uint8_t> cbuf;
        if (!cptr) {
            std::lock_guard<std::mutex> lk(io_mtx);
            if (!r->source.read_vec(se.file_offset, se.compressed_bytes, cbuf)) {
                err.store(ZLAF_ERR_IO, std::memory_order_relaxed);
                return;
            }
            cptr = cbuf.data();
        }
        if (zlaf::v7::crc32(cptr, se.compressed_bytes) != se.chunk_crc32) {
            err.store(ZLAF_ERR_VERIFY_FAILED, std::memory_order_relaxed);
            return;
        }
        zlaf::v7::DecodedChunk dc;
        int rc = zlaf::v7::decode_chunk(cptr, se.compressed_bytes, dc, cancel_flag);
        if (rc != ZLAF_OK) {
            err.store(rc, std::memory_order_relaxed);
            return;
        }
        if (dc.pcm.size() != chunk_bytes[i]) {
            err.store(ZLAF_ERR_CORRUPT, std::memory_order_relaxed);
            return;
        }
        std::memcpy(buf + dst_offsets[i], dc.pcm.data(), dc.pcm.size());
    });

    if (err.load() != ZLAF_OK) {
        std::free(buf);
        return err.load();
    }
    *out_buf = buf;
    *out_len = total_out;
    return ZLAF_OK;
}

ZLAF_API int zlaf_v7_decode_buffer_to_pcm(
    const uint8_t *data,
    size_t len,
    int32_t n_threads,
    volatile int *cancel_flag,
    zlaf_decoded_audio_t *out_decoded
) {
    if (!data || !out_decoded) return ZLAF_ERR_INVALID_ARG;
    std::memset(out_decoded, 0, sizeof(*out_decoded));
    try {
        zlaf_v7_reader_t *r = nullptr;
        int rc = zlaf_v7_open_buffer(data, len, n_threads, &r, nullptr, 0);
        if (rc != ZLAF_OK) return rc;

        uint64_t est_bytes = 0;
        for (const auto &t : r->tracks) {
            uint32_t tsr = 0; uint16_t tch = 0, tbd = 0;
            resolve_track_fmt(t, r->probe.sample_rate, r->probe.channels, r->probe.bit_depth, tsr, tch, tbd);
            est_bytes += (t.end_sample - t.start_sample) * static_cast<uint64_t>(tch) * (tbd / 8u);
        }

        uint8_t *buf = nullptr;
        size_t buf_len = 0;
        rc = decode_reader_range_parallel(r, 0, r->seek_table.size(), est_bytes, n_threads, cancel_flag, &buf, &buf_len);
        if (rc != ZLAF_OK) {
            zlaf_v7_close(r);
            return rc;
        }

        out_decoded->pcm_data = buf;
        out_decoded->pcm_len = buf_len;
        out_decoded->info.version = 7;
        out_decoded->info.channels = r->probe.channels;
        out_decoded->info.sample_width = static_cast<uint16_t>(r->probe.bit_depth / 8u);
        out_decoded->info.sample_rate = r->probe.sample_rate;
        out_decoded->info.num_frames = r->probe.total_samples;
        out_decoded->info.duration_sec = (r->probe.sample_rate > 0)
            ? (static_cast<double>(r->probe.total_samples) / static_cast<double>(r->probe.sample_rate))
            : 0.0;
        out_decoded->info.num_blocks = r->probe.chunk_count;
        copy_cstr(out_decoded->info.encoder_generation, sizeof(out_decoded->info.encoder_generation), "V7");
        copy_cstr(out_decoded->info.encoder_backend, sizeof(out_decoded->info.encoder_backend), "v7_chunked");
        copy_cstr(out_decoded->info.encoder_mode, sizeof(out_decoded->info.encoder_mode), r->probe.encoder_profile);
        copy_cstr(out_decoded->info.mode_label, sizeof(out_decoded->info.mode_label),
                  r->probe.is_album ? ".7ZLAF v7 Album Container (Cov-LPC)" : ".7ZLAF v7 Single-Track (Cov-LPC)");
        if (!r->manifest_str.empty()) {
            out_decoded->info.tags_json = static_cast<char *>(std::malloc(r->manifest_str.size() + 1));
            if (out_decoded->info.tags_json) {
                std::memcpy(out_decoded->info.tags_json, r->manifest_str.data(), r->manifest_str.size() + 1);
                out_decoded->info.tags_json_len = r->manifest_str.size();
            }
        }
        if (!r->artworks.empty()) {
            uint8_t *ab = nullptr; size_t al = 0; char mime[64]{};
            if (zlaf_v7_reader_extract_artwork(r, r->artworks[0].id, &ab, &al, mime, sizeof(mime)) == ZLAF_OK) {
                out_decoded->info.artwork_data = ab;
                out_decoded->info.artwork_len = al;
                copy_cstr(out_decoded->info.artwork_mime, sizeof(out_decoded->info.artwork_mime), mime);
                copy_cstr(out_decoded->info.artwork_source, sizeof(out_decoded->info.artwork_source), "Embedded 7ZLAF v7");
            }
        }
        zlaf_v7_close(r);

        const std::string hex = zlaf::Sha256::hex_of(out_decoded->pcm_data, out_decoded->pcm_len);
        copy_cstr(out_decoded->pcm_sha256, sizeof(out_decoded->pcm_sha256), hex);
        return ZLAF_OK;
    } catch (const std::bad_alloc &) {
        zlaf_free_decoded_audio(out_decoded);
        return ZLAF_ERR_OOM;
    }
}

ZLAF_API int zlaf_v7_decode_file_to_pcm(
    const char *utf8_path,
    int32_t n_threads,
    volatile int *cancel_flag,
    zlaf_decoded_audio_t *out_decoded
) {
    if (!utf8_path || !out_decoded) return ZLAF_ERR_INVALID_ARG;
    std::memset(out_decoded, 0, sizeof(*out_decoded));
    try {
        zlaf_v7_reader_t *r = nullptr;
        int rc = zlaf_v7_open_file(utf8_path, n_threads, &r, nullptr, 0);
        if (rc != ZLAF_OK) return rc;

        uint64_t est_bytes = 0;
        for (const auto &t : r->tracks) {
            uint32_t tsr = 0; uint16_t tch = 0, tbd = 0;
            resolve_track_fmt(t, r->probe.sample_rate, r->probe.channels, r->probe.bit_depth, tsr, tch, tbd);
            est_bytes += (t.end_sample - t.start_sample) * static_cast<uint64_t>(tch) * (tbd / 8u);
        }

        uint8_t *buf = nullptr;
        size_t buf_len = 0;
        rc = decode_reader_range_parallel(r, 0, r->seek_table.size(), est_bytes, n_threads, cancel_flag, &buf, &buf_len);
        if (rc != ZLAF_OK) {
            zlaf_v7_close(r);
            return rc;
        }

        out_decoded->pcm_data = buf;
        out_decoded->pcm_len = buf_len;
        out_decoded->info.version = 7;
        out_decoded->info.channels = r->probe.channels;
        out_decoded->info.sample_width = static_cast<uint16_t>(r->probe.bit_depth / 8u);
        out_decoded->info.sample_rate = r->probe.sample_rate;
        out_decoded->info.num_frames = r->probe.total_samples;
        out_decoded->info.duration_sec = (r->probe.sample_rate > 0)
            ? (static_cast<double>(r->probe.total_samples) / static_cast<double>(r->probe.sample_rate))
            : 0.0;
        out_decoded->info.num_blocks = r->probe.chunk_count;
        copy_cstr(out_decoded->info.encoder_generation, sizeof(out_decoded->info.encoder_generation), "V7");
        copy_cstr(out_decoded->info.encoder_backend, sizeof(out_decoded->info.encoder_backend), "v7_chunked");
        copy_cstr(out_decoded->info.encoder_mode, sizeof(out_decoded->info.encoder_mode), r->probe.encoder_profile);
        copy_cstr(out_decoded->info.mode_label, sizeof(out_decoded->info.mode_label),
                  r->probe.is_album ? ".7ZLAF v7 Album Container (Cov-LPC)" : ".7ZLAF v7 Single-Track (Cov-LPC)");
        if (!r->manifest_str.empty()) {
            out_decoded->info.tags_json = static_cast<char *>(std::malloc(r->manifest_str.size() + 1));
            if (out_decoded->info.tags_json) {
                std::memcpy(out_decoded->info.tags_json, r->manifest_str.data(), r->manifest_str.size() + 1);
                out_decoded->info.tags_json_len = r->manifest_str.size();
            }
        }
        zlaf_v7_close(r);

        const std::string hex = zlaf::Sha256::hex_of(out_decoded->pcm_data, out_decoded->pcm_len);
        copy_cstr(out_decoded->pcm_sha256, sizeof(out_decoded->pcm_sha256), hex);
        return ZLAF_OK;
    } catch (const std::bad_alloc &) {
        zlaf_free_decoded_audio(out_decoded);
        return ZLAF_ERR_OOM;
    }
}

ZLAF_API int zlaf_v7_decode_track_to_pcm(
    const char *utf8_path,
    uint32_t track_index,
    int32_t n_threads,
    volatile int *cancel_flag,
    zlaf_decoded_audio_t *out_decoded,
    char *err_out,
    size_t err_cap
) {
    if (!utf8_path || !out_decoded) return ZLAF_ERR_INVALID_ARG;
    std::memset(out_decoded, 0, sizeof(*out_decoded));
    zlaf_v7_reader_t *r = nullptr;
    int rc = zlaf_v7_open_file(utf8_path, n_threads, &r, err_out, err_cap);
    if (rc != ZLAF_OK) return rc;

    int found = -1;
    for (size_t i = 0; i < r->tracks.size(); ++i) {
        if (r->tracks[i].index == track_index) { found = static_cast<int>(i); break; }
    }
    if (found < 0) {
        zlaf_v7_close(r);
        copy_cstr(err_out, err_cap, "Track index not found");
        return ZLAF_ERR_INVALID_ARG;
    }

    const auto &t = r->tracks[static_cast<size_t>(found)];
    size_t first_c = t.first_chunk_index;
    size_t end_c = (static_cast<size_t>(found) + 1 < r->tracks.size())
        ? static_cast<size_t>(r->tracks[static_cast<size_t>(found) + 1].first_chunk_index)
        : r->seek_table.size();
    uint32_t tsr = 0; uint16_t tch = 0, tbd = 0;
    resolve_track_fmt(t, r->probe.sample_rate, r->probe.channels, r->probe.bit_depth, tsr, tch, tbd);
    const uint64_t dur = t.end_sample - t.start_sample;
    const uint64_t est = dur * static_cast<uint64_t>(tch) * (tbd / 8u);

    uint8_t *buf = nullptr;
    size_t buf_len = 0;
    rc = decode_reader_range_parallel(r, first_c, end_c, est, n_threads, cancel_flag, &buf, &buf_len);
    if (rc != ZLAF_OK) {
        zlaf_v7_close(r);
        copy_cstr(err_out, err_cap, zlaf_status_message(rc));
        return rc;
    }

    out_decoded->pcm_data = buf;
    out_decoded->pcm_len = buf_len;
    out_decoded->info.version = 7;
    out_decoded->info.channels = tch;
    out_decoded->info.sample_width = static_cast<uint16_t>(tbd / 8u);
    out_decoded->info.sample_rate = tsr;
    out_decoded->info.num_frames = dur;
    out_decoded->info.duration_sec = tsr > 0 ? (static_cast<double>(dur) / static_cast<double>(tsr)) : 0.0;
    copy_cstr(out_decoded->info.encoder_generation, sizeof(out_decoded->info.encoder_generation), "V7");
    copy_cstr(out_decoded->info.mode_label, sizeof(out_decoded->info.mode_label), "7ZLAF v7 Container (Cov-LPC)");

    zlaf::TagMap tm;
    if (t.title[0]) tm["title"] = t.title;
    if (t.artist[0]) tm["artist"] = t.artist;
    if (r->probe.album_meta.album[0]) tm["album"] = r->probe.album_meta.album;
    if (r->probe.album_meta.release_date[0]) tm["date"] = r->probe.album_meta.release_date;
    if (r->probe.album_meta.genre[0]) tm["genre"] = r->probe.album_meta.genre;
    tm["tracknumber"] = std::to_string(t.index);
    const std::string js = zlaf::serialize_flat_json_object(tm);
    if (!js.empty()) {
        out_decoded->info.tags_json = static_cast<char *>(std::malloc(js.size() + 1));
        if (out_decoded->info.tags_json) {
            std::memcpy(out_decoded->info.tags_json, js.data(), js.size() + 1);
            out_decoded->info.tags_json_len = js.size();
        }
    }
    if (t.art_id[0]) {
        uint8_t *ab = nullptr; size_t al = 0; char mime[64]{};
        if (zlaf_v7_reader_extract_artwork(r, t.art_id, &ab, &al, mime, sizeof(mime)) == ZLAF_OK) {
            out_decoded->info.artwork_data = ab;
            out_decoded->info.artwork_len = al;
            copy_cstr(out_decoded->info.artwork_mime, sizeof(out_decoded->info.artwork_mime), mime);
            copy_cstr(out_decoded->info.artwork_source, sizeof(out_decoded->info.artwork_source), "Embedded 7ZLAF v7");
        }
    }
    zlaf_v7_close(r);

    const std::string hex = zlaf::Sha256::hex_of(out_decoded->pcm_data, out_decoded->pcm_len);
    copy_cstr(out_decoded->pcm_sha256, sizeof(out_decoded->pcm_sha256), hex);
    return ZLAF_OK;
}

ZLAF_API int zlaf_v7_unpack_fast(
    const char *utf8_in_path,
    const char *utf8_out_dir,
    const zlaf_album_unpack_options_t *options,
    uint32_t *out_tracks_written,
    char *err_out,
    size_t err_cap
) {
    if (out_tracks_written) *out_tracks_written = 0;
    if (!utf8_in_path || !utf8_out_dir) return ZLAF_ERR_INVALID_ARG;
    zlaf_album_unpack_options_t opts{};
    if (options) opts = *options;
    else { opts.overwrite = 1; opts.verify_crc = 1; }

    zlaf_v7_reader_t *r = nullptr;
    int rc = zlaf_v7_open_file(utf8_in_path, 1, &r, err_out, err_cap);
    if (rc != ZLAF_OK) return rc;

    const auto out_dir = zlaf::path_from_utf8(utf8_out_dir);
    std::error_code ec;
    std::filesystem::create_directories(out_dir, ec);

    /* Carry the optional pcm_sha256 manifest key through the zero-reencode
     * unpack (present in v8-era containers; absent in legacy ones). */
    std::string pcm_sha_carry;
    {
        zlaf::json::Value mroot;
        std::string jerr;
        if (!r->manifest_str.empty() &&
            zlaf::json::parse(std::string_view(r->manifest_str), mroot, jerr)) {
            if (const auto *vps = mroot.find("pcm_sha256"); vps && vps->is_string()) {
                pcm_sha_carry = vps->string_val;
            }
        }
    }

    uint32_t written = 0;
    for (size_t ti = 0; ti < r->tracks.size(); ++ti) {
        if (opts.cancel_flag && *opts.cancel_flag) { zlaf_v7_close(r); return ZLAF_ERR_CANCELLED; }
        const auto &t = r->tracks[ti];
        const size_t first_c = t.first_chunk_index;
        const size_t end_c = (ti + 1 < r->tracks.size()) ? static_cast<size_t>(r->tracks[ti + 1].first_chunk_index) : r->seek_table.size();
        if (first_c >= end_c || end_c > r->seek_table.size()) {
            zlaf_v7_close(r);
            copy_cstr(err_out, err_cap, "Invalid track chunk boundaries in V7 manifest");
            return ZLAF_ERR_CORRUPT;
        }

        char safe_title[256]{};
        if (t.title[0]) {
            zlaf_sanitize_path_component(t.title, safe_title, sizeof(safe_title));
        }
        char fname[320];
        if (safe_title[0]) {
            std::snprintf(fname, sizeof(fname), "%02u - %s.7zlaf", t.index, safe_title);
        } else {
            std::snprintf(fname, sizeof(fname), "%02u.7zlaf", t.index);
        }
        if (opts.progress_cb) {
            char pmsg[384];
            const char *tlabel = t.title[0] ? t.title : fname;
            std::snprintf(pmsg, sizeof(pmsg), "Unpacking V7 track %zu/%zu: %s (%zu chunks)",
                          ti + 1, r->tracks.size(), tlabel, end_c - first_c);
            opts.progress_cb(pmsg, opts.progress_user_data);
        }
        const auto out_p = out_dir / zlaf::path_from_utf8(fname);
        if (!opts.overwrite && std::filesystem::exists(out_p, ec)) {
            zlaf_v7_close(r);
            copy_cstr(err_out, err_cap, "Output track file already exists");
            return ZLAF_ERR_FILE_EXISTS;
        }

        uint32_t tsr = 0; uint16_t tch = 0, tbd = 0;
        resolve_track_fmt(t, r->probe.sample_rate, r->probe.channels, r->probe.bit_depth, tsr, tch, tbd);

        std::vector<std::vector<uint8_t>> chunks(end_c - first_c);
        std::vector<zlaf_v7_seek_entry_t> st(end_c - first_c);
        uint64_t rel_sample = 0;
        uint64_t rel_off = ZLAF_V7_HEADER_SIZE;
        for (size_t i = 0; i < chunks.size(); ++i) {
            const auto &src_se = r->seek_table[first_c + i];
            if (!r->source.read_vec(src_se.file_offset, src_se.compressed_bytes, chunks[i])) {
                zlaf_v7_close(r);
                return ZLAF_ERR_IO;
            }
            const uint32_t crc = zlaf::v7::crc32(chunks[i].data(), chunks[i].size());
            if (opts.verify_crc && crc != src_se.chunk_crc32) {
                zlaf_v7_close(r);
                copy_cstr(err_out, err_cap, "Chunk CRC-32 mismatch during V7 unpack");
                return ZLAF_ERR_VERIFY_FAILED;
            }
            st[i].start_sample = rel_sample;
            st[i].file_offset = rel_off;
            st[i].compressed_bytes = static_cast<uint32_t>(chunks[i].size());
            st[i].frame_count = src_se.frame_count;
            st[i].chunk_crc32 = crc;
            st[i].track_index = 0;
            rel_sample += src_se.frame_count;
            rel_off += chunks[i].size();
        }

        std::vector<ArtBlobRec> trk_arts;
        zlaf_album_track_info_t st_trk = t;
        st_trk.start_sample = 0;
        st_trk.end_sample = rel_sample;
        st_trk.first_chunk_index = 0;
        st_trk.chunk_sample_offset = 0;
        st_trk.sample_rate = tsr;
        st_trk.channels = tch;
        st_trk.bit_depth = tbd;
        if (t.art_id[0]) {
            for (const auto &a : r->artworks) {
                if (std::strcmp(a.id, t.art_id) == 0) {
                    ArtBlobRec ab;
                    ab.id = a.id;
                    ab.mime = a.mime;
                    ab.role = a.role;
                    ab.has_width = a.has_width != 0;
                    ab.width = a.width;
                    ab.has_height = a.has_height != 0;
                    ab.height = a.height;
                    ab.byte_offset = 0;
                    ab.byte_length = a.byte_length;
                    r->source.read_vec(r->hdr.artwork_offset + a.byte_offset, static_cast<size_t>(a.byte_length), ab.stored_bytes);
                    trk_arts.push_back(std::move(ab));
                    break;
                }
            }
        }
        if (trk_arts.empty()) st_trk.art_id[0] = '\0';

        const std::string man = build_v7_manifest(
            false,
            r->probe.encoder_profile,
            tsr,
            tch,
            tbd,
            rel_sample,
            r->probe.album_meta,
            trk_arts,
            {st_trk},
            pcm_sha_carry
        );

        V7Header oh;
        oh.flags = ZLAF_V7_FLAG_CHUNK_ALIGNED_TRACKS | (trk_arts.empty() ? 0u : ZLAF_V7_FLAG_HAS_ARTWORK);
        oh.audio_offset = ZLAF_V7_HEADER_SIZE;
        oh.seek_table_offset = rel_off;
        oh.artwork_offset = rel_off + static_cast<uint64_t>(st.size()) * ZLAF_V7_SEEK_ENTRY_SIZE;
        oh.manifest_offset = oh.artwork_offset + (trk_arts.empty() ? 0ULL : trk_arts[0].byte_length);
        oh.manifest_length = man.size();
        oh.chunk_count = static_cast<uint32_t>(st.size());
        oh.chunk_duration_ms = r->hdr.chunk_duration_ms;
        oh.track_count = 1;

        uint8_t hbuf[ZLAF_V7_HEADER_SIZE];
        encode_v7_header(oh, hbuf);

        std::filesystem::path tmp = out_p;
        tmp += ".tmp";
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) { zlaf_v7_close(r); return ZLAF_ERR_IO; }
        out.write(reinterpret_cast<const char *>(hbuf), ZLAF_V7_HEADER_SIZE);
        for (const auto &c : chunks) out.write(reinterpret_cast<const char *>(c.data()), static_cast<std::streamsize>(c.size()));
        uint8_t sb[ZLAF_V7_SEEK_ENTRY_SIZE];
        for (const auto &se : st) {
            encode_seek_entry(se, sb);
            out.write(reinterpret_cast<const char *>(sb), ZLAF_V7_SEEK_ENTRY_SIZE);
        }
        for (const auto &a : trk_arts) {
            if (!a.stored_bytes.empty()) out.write(reinterpret_cast<const char *>(a.stored_bytes.data()), static_cast<std::streamsize>(a.stored_bytes.size()));
        }
        out.write(man.data(), static_cast<std::streamsize>(man.size()));
        out.flush();
        const bool ok_w = out.good();
        out.close();
        if (!ok_w) { std::filesystem::remove(tmp, ec); zlaf_v7_close(r); return ZLAF_ERR_IO; }
        if (opts.overwrite && std::filesystem::exists(out_p, ec)) std::filesystem::remove(out_p, ec);
        std::filesystem::rename(tmp, out_p, ec);
        if (ec) { std::filesystem::remove(tmp, ec); zlaf_v7_close(r); return ZLAF_ERR_IO; }
        ++written;
    }

    zlaf_v7_close(r);
    if (out_tracks_written) *out_tracks_written = written;
    return ZLAF_OK;
}

ZLAF_API int zlaf_v7_edit_inplace(
    const char *utf8_path,
    zlaf_album_edit_options_t *options,
    char *err_out,
    size_t err_cap
) {
    if (!utf8_path || !options) return ZLAF_ERR_INVALID_ARG;
    V7Header hdr;
    std::vector<zlaf_album_track_info_t> tracks;
    std::vector<ArtBlobRec> art_recs;
    zlaf_album_metadata_t am{};
    uint32_t sr = 0; uint16_t ch = 0, bd = 0; uint64_t ts = 0;
    std::string profile_str;
    bool is_album = false;
    /* Carry the optional pcm_sha256 manifest key through the in-place edit
     * (present in v8-era containers; absent in legacy ones). */
    std::string pcm_sha_carry;

    {
        zlaf_v7_reader_t *r = nullptr;
        int rc = zlaf_v7_open_file(utf8_path, 1, &r, err_out, err_cap);
        if (rc != ZLAF_OK) return rc;
        hdr = r->hdr;
        tracks = r->tracks;
        am = r->probe.album_meta;
        sr = r->probe.sample_rate;
        ch = r->probe.channels;
        bd = r->probe.bit_depth;
        ts = r->probe.total_samples;
        profile_str = r->probe.encoder_profile;
        is_album = r->probe.is_album != 0;
        if (!r->manifest_str.empty()) {
            zlaf::json::Value mroot;
            std::string jerr;
            if (zlaf::json::parse(std::string_view(r->manifest_str), mroot, jerr)) {
                if (const auto *vps = mroot.find("pcm_sha256"); vps && vps->is_string()) {
                    pcm_sha_carry = vps->string_val;
                }
            }
        }
        for (const auto &a : r->artworks) {
            ArtBlobRec rec;
            rec.id = a.id; rec.mime = a.mime; rec.role = a.role;
            rec.has_width = a.has_width != 0; rec.width = a.width;
            rec.has_height = a.has_height != 0; rec.height = a.height;
            rec.byte_offset = a.byte_offset; rec.byte_length = a.byte_length;
            r->source.read_vec(r->hdr.artwork_offset + a.byte_offset, static_cast<size_t>(a.byte_length), rec.stored_bytes);
            art_recs.push_back(std::move(rec));
        }
        zlaf_v7_close(r);
    }

    if (options->apply_album_meta && options->album_meta_override) {
        am = *options->album_meta_override;
    }
    if (options->apply_track_meta && options->track_meta_override && options->track_index >= 0) {
        for (auto &t : tracks) {
            if (static_cast<int32_t>(t.index) == options->track_index) {
                const auto keep_start = t.start_sample, keep_end = t.end_sample;
                const auto keep_fc = t.first_chunk_index, keep_co = t.chunk_sample_offset;
                const auto keep_sr = t.sample_rate; const auto keep_ch = t.channels; const auto keep_bd = t.bit_depth;
                t = *options->track_meta_override;
                t.start_sample = keep_start; t.end_sample = keep_end;
                t.first_chunk_index = keep_fc; t.chunk_sample_offset = keep_co;
                t.sample_rate = keep_sr; t.channels = keep_ch; t.bit_depth = keep_bd;
                break;
            }
        }
    }

    bool gc = options->force_gc != 0;
    if (options->remove_art_id && options->remove_art_id[0]) {
        art_recs.erase(std::remove_if(art_recs.begin(), art_recs.end(), [&](const ArtBlobRec &a) {
            return a.id == options->remove_art_id;
        }), art_recs.end());
        for (auto &t : tracks) if (std::strcmp(t.art_id, options->remove_art_id) == 0) t.art_id[0] = '\0';
        gc = true;
    }
    if (options->new_art_bytes && options->new_art_len > 0) {
        ArtBlobRec rec;
        rec.id = (options->new_art_id && options->new_art_id[0]) ? options->new_art_id : ("art_" + std::to_string(art_recs.size()));
        rec.role = (options->new_art_role && options->new_art_role[0]) ? options->new_art_role : "front_cover";
        char mb[64]{}; uint32_t w = 0, ht = 0;
        if (zlaf_sniff_image_info(options->new_art_bytes, options->new_art_len, mb, sizeof(mb), &w, &ht) == ZLAF_OK && mb[0]) {
            rec.mime = mb;
        } else if (options->new_art_mime && options->new_art_mime[0]) {
            rec.mime = options->new_art_mime;
        } else {
            rec.mime = zlaf::detect_image_mime(options->new_art_bytes, options->new_art_len);
        }
        if (w > 0) { rec.has_width = true; rec.width = w; }
        if (ht > 0) { rec.has_height = true; rec.height = ht; }
        std::string codec;
        if (zlaf::v5_kernel::encode_7zart_payload(options->new_art_bytes, options->new_art_len, 1024u * 1024u, rec.stored_bytes, codec, nullptr) != ZLAF_OK) {
            rec.stored_bytes.assign(options->new_art_bytes, options->new_art_bytes + options->new_art_len);
        }
        rec.byte_length = rec.stored_bytes.size();
        art_recs.erase(std::remove_if(art_recs.begin(), art_recs.end(), [&](const ArtBlobRec &a) { return a.id == rec.id; }), art_recs.end());
        art_recs.push_back(std::move(rec));
        gc = true;
    }

    uint64_t aoff = 0;
    for (auto &a : art_recs) {
        a.byte_offset = aoff;
        a.byte_length = a.stored_bytes.size();
        aoff += a.byte_length;
    }

    const std::string man_str = options->manifest_json_patch
        ? std::string(options->manifest_json_patch)
        : build_v7_manifest(is_album, profile_str, sr, ch, bd, ts, am, art_recs, tracks, pcm_sha_carry);

    uint64_t final_size = 0;
    const auto fpath = zlaf::path_from_utf8(utf8_path);
    {
        std::fstream fs(fpath, std::ios::binary | std::ios::in | std::ios::out);
        if (!fs) { copy_cstr(err_out, err_cap, "Failed opening file for V7 in-place edit"); return ZLAF_ERR_IO; }
        fs.seekp(static_cast<std::streamoff>(hdr.artwork_offset), std::ios::beg);
        uint64_t cur = hdr.artwork_offset;
        for (const auto &a : art_recs) {
            if (!a.stored_bytes.empty()) {
                fs.write(reinterpret_cast<const char *>(a.stored_bytes.data()), static_cast<std::streamsize>(a.stored_bytes.size()));
                cur += a.stored_bytes.size();
            }
        }
        fs.write(man_str.data(), static_cast<std::streamsize>(man_str.size()));
        final_size = cur + man_str.size();

        hdr.manifest_offset = cur;
        hdr.manifest_length = man_str.size();
        if (art_recs.empty()) hdr.flags &= static_cast<uint16_t>(~ZLAF_V7_FLAG_HAS_ARTWORK);
        else hdr.flags |= ZLAF_V7_FLAG_HAS_ARTWORK;
        uint8_t hbuf[ZLAF_V7_HEADER_SIZE];
        encode_v7_header(hdr, hbuf);
        fs.seekp(0, std::ios::beg);
        fs.write(reinterpret_cast<const char *>(hbuf), ZLAF_V7_HEADER_SIZE);
        fs.flush();
        if (!fs.good()) { copy_cstr(err_out, err_cap, "Failed writing V7 in-place update"); return ZLAF_ERR_IO; }
    } // Closed before resize_file (Windows NTFS requirement)

    std::error_code ec;
    const uint64_t cur_sz = std::filesystem::file_size(fpath, ec);
    if (!ec && cur_sz != final_size) {
        std::filesystem::resize_file(fpath, final_size, ec);
        if (ec) { copy_cstr(err_out, err_cap, "Failed resizing V7 container"); return ZLAF_ERR_IO; }
    }
    options->used_inplace_tail = gc ? 0 : 1;
    return ZLAF_OK;
}

} // extern "C"
