#pragma once

#include "logic/studio_types.hpp"
#include "zlaf/zlaf_album.h"
#include "zlaf/zlaf_v7.h"

#include <cstdint>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace zlaf::studio {

/**
 * Shared immutable 7ZLAF\x06 container handle (`std::shared_ptr<const ContainerHandle>`).
 * Caches probed container headers, manifest JSON, track table, artwork blob metadata,
 * and lazily extracted cover-art bytes keyed by `art_id` (extracted at most once per `art_id`).
 */
struct ContainerHandle {
    std::string file_path;
    std::string canonical_path;
    zlaf_album_probe_t probe{};
    zlaf_album_metadata_t album_meta{};
    std::string manifest_json;
    std::vector<zlaf_album_track_info_t> tracks;
    std::vector<zlaf_album_artwork_info_t> artworks;
    std::vector<zlaf_album_chunk_info_t> chunks;
    std::vector<zlaf_v7_seek_entry_t> v7_seek_entries;

    int find_track_vec_index_by_number(uint32_t track_number) const noexcept;
    const zlaf_album_artwork_info_t *find_artwork_info(std::string_view art_id) const noexcept;

    /** Thread-safe lazy extraction & per-art_id cache of cover bytes from the container. */
    const std::vector<uint8_t> &get_artwork_bytes(
        std::string_view art_id,
        std::string *mime_out = nullptr
    ) const;

    size_t cached_artwork_count() const;

private:
    struct CachedArtwork {
        std::vector<uint8_t> bytes;
        std::string mime;
        bool attempted = false;
    };
    mutable std::mutex art_mutex_;
    mutable std::map<std::string, CachedArtwork> art_cache_;
};

/** Canonical path key (forward slashes, weakly_canonical/lexically_normal, lowercase on Windows). */
std::string canonical_container_key(std::string_view utf8_path);

/** True when `utf8_path` points to a chunked 7ZLAF container (`7ZLAF\x06`,
 *  `7ZLAF\x07`, or the v8 ALBUM layout). Phase 2: the `\x08` magic alone is
 *  NOT sufficient — a v8 single-track frame carries the same magic with a
 *  v5-identical 40-byte header, while the album layout (v6-identical 64-byte
 *  header) stores audio_offset == 64 (u64 LE) at offset 8 and
 *  chunk_table_offset > 64 at offset 16 (mirrors is_v8_album_layout in
 *  src/zlaf_decoder.cpp). Without this disambiguation a v8 single frame is
 *  classified chunked, its 40-byte header fails the album probe, and the
 *  track is silently dropped from the queue — the b2 GUI self-test caught
 *  exactly that (sibling/queue shift by one track). */
inline bool is_chunked_container_file(const char *utf8_path) noexcept {
    if (utf8_path == nullptr || utf8_path[0] == '\0') return false;
    if (zlaf_v7_is_file(utf8_path) != 0) return true;
    if (zlaf_album_is_v6_file(utf8_path) == 0) return false;
    /* v6 or v8 magic: for v8 require the album layout before classing chunked. */
    std::ifstream ifs(u8_to_path(utf8_path), std::ios::binary);
    if (!ifs) return true; /* v6 verdict already made; unreadable -> keep it */
    uint8_t head[24]{};
    ifs.read(reinterpret_cast<char *>(head), sizeof(head));
    if (ifs.gcount() == static_cast<std::streamsize>(sizeof(head)) && head[5] == 0x08) {
        uint64_t off8 = 0, off16 = 0;
        for (int i = 7; i >= 0; --i) off8 = (off8 << 8) | head[8 + i];
        for (int i = 7; i >= 0; --i) off16 = (off16 << 8) | head[16 + i];
        return (off8 == 64ull && off16 > 64ull); /* album layout => chunked */
    }
    return true; /* v6 */
}

/** Shared options for packing a folder/list of WAV tracks into a 7ZLAF v6 or opt-in v7 Album container. */
struct AlbumPackOptions {
    bool use_v7 = false;
    uint32_t v7_chunk_ms = 0;            /* 0 -> 4000 ms (valid: 0/2000/4000/8000) */
    int32_t worker_threads = 0;          /* <= 0 -> auto (effective cores), or 1/2/4/8 */
    int32_t compression_level = 6;       /* V6 only */
    std::string profile_name = "Fast";   /* "Fast" | "Aggressive" | "Insane" */
    bool compute_replaygain = true;
    bool verify_after_encode = true;
    bool overwrite = false;
    volatile int *cancel_flag = nullptr;
    zlaf_progress_cb progress_cb = nullptr;
    void *progress_user_data = nullptr;
    zlaf_encode_progress_event_cb event_cb = nullptr;
    void *event_user_data = nullptr;
};

/**
 * Pack WAV inputs into a 7ZLAF v6 or (when `options.use_v7` is true) 7ZLAF v7 Album container.
 * Always honours `options.v7_chunk_ms` and `options.worker_threads` for V7 encodes.
 */
bool pack_album_files_with_options(
    const std::vector<std::string> &input_paths,
    std::string_view out_path,
    const zlaf_album_metadata_t *album_meta,
    const std::vector<zlaf_album_track_info_t> *track_overrides,
    const AlbumPackOptions &options,
    std::string *error_out = nullptr,
    zlaf_v7_encode_stats_t *v7_stats_out = nullptr
);

/** Load and parse a 7ZLAF\x06 or 7ZLAF\x07 container into an immutable shared ContainerHandle. */
std::shared_ptr<const ContainerHandle> load_container_handle(
    std::string_view utf8_path,
    std::string *error_out = nullptr,
    int *status_out = nullptr
);

struct ParsedTrackUri {
    std::string file_path;
    std::optional<uint32_t> track_number; /* 1-based positive int when trailing `#track=<positive_int>` is present */
};

/**
 * Safe trailing `#track=<positive_int>` URI parser.
 * Handles filenames containing `#` (e.g. `No. #1 Hit.7zlaf#track=3` -> `No. #1 Hit.7zlaf` + track 3).
 */
ParsedTrackUri parse_track_uri(std::string_view uri);
std::string format_track_uri(std::string_view file_path, uint32_t track_number);

struct TrackAudioFormat {
    uint32_t sample_rate = 0;
    uint16_t channels = 0;
    uint16_t bit_depth = 0;

    bool operator==(const TrackAudioFormat &) const noexcept = default;
};

/** Resolve per-track (sample_rate, channels, bit_depth), falling back to handle.probe.* if 0. */
TrackAudioFormat resolve_container_track_format(
    const ContainerHandle &handle,
    const zlaf_album_track_info_t &track
) noexcept;

TrackAudioFormat resolve_container_track_format(
    const ContainerHandle &handle,
    uint32_t track_vec_index
) noexcept;

/** True if two or more tracks in `handle` have differing resolved (sample_rate, channels, bit_depth). */
bool container_has_heterogeneous_tracks(const ContainerHandle &handle) noexcept;

/** Total wall-clock duration in seconds summed across each virtual track at its native sample rate. */
double compute_container_duration_seconds(const ContainerHandle &handle) noexcept;

/** Wall-clock duration in seconds preceding `track_vec_index` at each track's native sample rate. */
double compute_track_preceding_duration_seconds(
    const ContainerHandle &handle,
    uint32_t track_vec_index
) noexcept;

QueueItem build_container_queue_item(
    const std::shared_ptr<const ContainerHandle> &handle,
    uint32_t track_vec_index,
    bool force_virtual_album_flag = false
);

TrackMetadataInfo build_container_track_metadata(
    const ContainerHandle &handle,
    uint32_t track_vec_index,
    bool include_artwork_bytes = true
);

struct AlbumMarker {
    uint32_t track_vec_index = 0;
    uint32_t track_number = 0;
    std::string title;
    uint64_t start_sample = 0;
    uint64_t end_sample = 0;
    double start_norm = 0.0;
    double end_norm = 0.0;
    double duration_sec = 0.0;
};

std::vector<AlbumMarker> build_album_markers(const ContainerHandle &handle);
std::vector<AlbumMarker> build_album_markers(const std::shared_ptr<const ContainerHandle> &handle);

struct AlbumBarClickTarget {
    uint32_t track_vec_index = 0;
    uint32_t track_number = 0;
    uint64_t target_container_sample = 0;
    uint64_t track_relative_sample = 0;
    double track_relative_seconds = 0.0;
};

/** O(log N) binary-search resolver mapping a [0.0, 1.0] album scrubber click to track + sample offset. */
std::optional<AlbumBarClickTarget> resolve_album_bar_click(const ContainerHandle &handle, double norm_pos);
std::optional<AlbumBarClickTarget> resolve_album_bar_click(
    const std::shared_ptr<const ContainerHandle> &handle,
    double norm_pos
);

enum class TrackTransitionKind : uint8_t {
    ContiguousSameContainer = 0,
    SeekSameContainer = 1,
    SwitchContainer = 2
};

TrackTransitionKind classify_transition(const QueueItem &current, const QueueItem &next) noexcept;

const char *unresolved_reason_label(UnresolvedReason reason) noexcept;

/** Mixed-mode `.zlafpl` (JSON) and `.m3u8` (`#EXTZLAF:` + `#EXTINF:`) playlist serializer / loader. */
bool save_playlist_zlafpl(
    std::string_view playlist_path,
    const std::vector<QueueItem> &items,
    std::string_view playlist_name = {},
    std::string *error_out = nullptr
);

bool save_playlist_m3u8(
    std::string_view playlist_path,
    const std::vector<QueueItem> &items,
    std::string *error_out = nullptr
);

bool save_playlist_file(
    std::string_view playlist_path,
    const std::vector<QueueItem> &items,
    std::string_view playlist_name = {},
    std::string *error_out = nullptr
);

bool load_playlist_file(
    std::string_view playlist_path,
    std::vector<QueueItem> &out_items,
    const std::vector<std::string> &search_roots = {},
    std::string *error_out = nullptr
);

/** ReplayGain 2.0 mode resolution & strict Exclusive/CD-DSP-bypass checks. */
struct ReplayGainResolution {
    bool active = false;
    bool used_album_gain = false;
    double gain_db = 0.0;
    double peak_linear = 1.0;
};

inline bool should_bypass_all_dsp(bool exclusive_mode, bool is_cd_track, bool cd_dsp_bypass) noexcept {
    return exclusive_mode || (is_cd_track && cd_dsp_bypass);
}

ReplayGainResolution resolve_replaygain_for_queue_item(
    std::string_view rg_mode,
    bool exclusive_mode,
    bool cd_dsp_bypass,
    bool shuffle_enabled,
    const AudioQueue *queue,
    int queue_index,
    const QueueItem &item,
    const TrackMetadataInfo *optional_meta = nullptr
);

/**
 * Shared-mode PCM chunk DSP processor (ReplayGain 2.0 + -0.3 dBFS 4x true-peak limiter +
 * 64-frame seek micro-fade), with strict zero-modification bypass when `exclusive_mode` or
 * `(is_cd_track && cd_dsp_bypass)` is active.
 * `microfade_frame_cursor` tracks `[0..64)` post-seek fade progress and is advanced in-place.
 * Returns true if `pcm_inout` was modified, false if strictly bypassed / pass-through.
 */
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
    uint32_t microfade_total_frames = 64
);

} // namespace zlaf::studio
