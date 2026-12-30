#ifndef ZLAF_V7_H
#define ZLAF_V7_H

#include "zlaf/zlaf_album.h"
#include "zlaf/zlaf_core.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * 7ZLAF v7 Unified Chunked Container Format Constants
 * ========================================================================= */
#define ZLAF_V7_VERSION                7u
#define ZLAF_V7_HEADER_SIZE            64u
#define ZLAF_V7_SEEK_ENTRY_SIZE        32u
#define ZLAF_V7_CHUNK_HEADER_SIZE      32u

#define ZLAF_V7_DEFAULT_CHUNK_MS       4000u
#define ZLAF_V7_MIN_CHUNK_MS           250u
#define ZLAF_V7_MAX_CHUNK_MS           16000u
#define ZLAF_V7_MAX_CHUNK_FRAMES       (768000u * 16u) /* safety bound */

/* Header flags (uint16_t at header offset 6) */
#define ZLAF_V7_FLAG_ALBUM_CONTAINER      0x0001u
#define ZLAF_V7_FLAG_HETEROGENEOUS_TRACKS 0x0002u
#define ZLAF_V7_FLAG_HAS_ARTWORK          0x0004u
#define ZLAF_V7_FLAG_HAS_REPLAYGAIN       0x0008u
#define ZLAF_V7_FLAG_CHUNK_ALIGNED_TRACKS 0x0010u

/* V7 Cov-LPC predictor profiles (stored in ZCK\x07 header byte 25) */
#define ZLAF_V7_PROFILE_FAST       0u /* Cov-LPC-36, cross_radius=6,  dict<=4 MiB */
#define ZLAF_V7_PROFILE_AGGRESSIVE 1u /* Cov-LPC-48, cross_radius=8,  dict<=6 MiB */
#define ZLAF_V7_PROFILE_INSANE     2u /* Cov-LPC-64, cross_radius=10, dict<=8 MiB */

/* Runtime SIMD override modes (primarily for verification tests) */
#define ZLAF_V7_SIMD_AUTO   0
#define ZLAF_V7_SIMD_SCALAR 1
#define ZLAF_V7_SIMD_SSE41  2
#define ZLAF_V7_SIMD_AVX2   3

/* =========================================================================
 * POD ABI Structs (Naturally aligned, UBSan-safe, /MT <-> /MD boundary safe)
 * ========================================================================= */

/* 32-byte naturally aligned O(1) seek table entry.
 * On-disk bytes are always decoded via std::memcpy / LE helpers (never cast). */
typedef struct {
    uint64_t start_sample;     /* Cumulative sample index across container */
    uint64_t file_offset;      /* Absolute byte offset of ZCK\x07 chunk */
    uint32_t compressed_bytes; /* Total byte length of ZCK\x07 chunk */
    uint32_t frame_count;      /* Number of PCM frames in this chunk */
    uint32_t chunk_crc32;      /* IEEE CRC-32 over the entire ZCK\x07 chunk */
    uint32_t track_index;      /* 0-based index into manifest tracks[] */
} zlaf_v7_seek_entry_t;

#ifdef __cplusplus
static_assert(sizeof(zlaf_v7_seek_entry_t) == 32u, "zlaf_v7_seek_entry_t must be 32 bytes");
#endif

typedef struct {
    int32_t  version;                /* Always 7 for 7ZLAF\x07 */
    uint16_t flags;
    int32_t  is_album;               /* 1 = "album", 0 = "single" */
    char     container_mode[16];     /* "single" or "album" */
    char     encoder_name[128];
    char     encoder_version[64];
    char     encoder_profile[64];
    uint32_t sample_rate;
    uint16_t channels;
    uint16_t bit_depth;              /* 8, 16, 24, 32 */
    uint64_t total_samples;
    uint32_t chunk_count;
    uint32_t chunk_duration_ms;      /* e.g. 2000, 4000, 8000 */
    uint32_t track_count;
    uint32_t artwork_count;
    uint64_t audio_section_offset;   /* Always 64 */
    uint64_t seek_table_offset;
    uint64_t artwork_section_offset;
    uint64_t manifest_offset;
    uint64_t manifest_length;
    uint32_t header_crc32;
    zlaf_album_metadata_t album_meta;
    char    *manifest_json;          /* Freed via zlaf_v7_free_probe */
    size_t   manifest_json_len;
} zlaf_v7_probe_t;

typedef struct {
    uint32_t         chunk_duration_ms; /* 0 -> 4000 ms (typically 2000, 4000, or 8000) */
    int32_t          worker_threads;    /* <= 0 -> auto (effective cores) */
    int32_t          profile_id;        /* ZLAF_V7_PROFILE_FAST/AGGRESSIVE/INSANE */
    int32_t          is_album;          /* 1 = album container, 0 = single track */
    int32_t          compute_replaygain;/* 0 or 1 */
    int32_t          overwrite;         /* 0 or 1 */
    int32_t          verify_after_encode;/* 1 (default when options==NULL) = SHA-256 verify */
    const char      *backend;           /* Optional canonical backend ID for provenance */
    const char      *profile_name;      /* Optional "Fast" / "Aggressive" / "Insane" */
    const char      *tags_json;         /* Optional flat JSON tags for single-track encode */
    const uint8_t   *artwork_data;      /* Optional raw artwork image bytes */
    size_t           artwork_len;
    volatile int    *cancel_flag;
    zlaf_progress_cb progress_cb;
    void            *progress_user_data;
    zlaf_encode_progress_event_cb event_cb;
    void                         *event_user_data;
} zlaf_v7_encode_options_t;

ZLAF_API void zlaf_v7_default_encode_options(zlaf_v7_encode_options_t *out_opts);

typedef struct {
    char     effective_profile[32];
    char     simd_isa[16];
    uint32_t chunk_duration_ms;
    uint32_t chunk_count;
    uint64_t pcm_bytes;
    uint64_t output_bytes;
    uint64_t audio_only_bytes;
    uint64_t artwork_orig_bytes;
    uint64_t artwork_stored_bytes;
    double   savings_pct;
    double   avg_lpc_order;
    double   cross_channel_pct;
    double   lms_pct;
    double   elapsed_sec;
    int32_t  lossless_verified;
    char     pcm_sha256[65];
} zlaf_v7_encode_stats_t;

typedef struct {
    uint32_t sample_rate;
    uint16_t channels;
    uint16_t bit_depth;        /* 8, 16, 24, 32 */
    int32_t  profile_id;       /* ZLAF_V7_PROFILE_* */
    int32_t  worker_threads;   /* inner threads for single chunk (default 1) */
} zlaf_v7_chunk_params_t;

typedef struct zlaf_v7_reader_s zlaf_v7_reader_t;

/* =========================================================================
 * Runtime SIMD Dispatch Introspection & Test Hook
 * ========================================================================= */
ZLAF_API const char *zlaf_v7_simd_isa(void);
ZLAF_API int zlaf_v7_set_simd_override(int mode); /* Returns previous mode */

/* =========================================================================
 * Container Detection, Probing & Verification
 * ========================================================================= */
ZLAF_API int zlaf_v7_is_buffer(const uint8_t *data, size_t len);
ZLAF_API int zlaf_v7_is_file(const char *utf8_path);

ZLAF_API int zlaf_v7_probe_buffer(
    const uint8_t *data,
    size_t len,
    zlaf_v7_probe_t *out_probe,
    char *err_out,
    size_t err_cap
);

ZLAF_API int zlaf_v7_probe_file(
    const char *utf8_path,
    zlaf_v7_probe_t *out_probe,
    char *err_out,
    size_t err_cap
);

ZLAF_API void zlaf_v7_free_probe(zlaf_v7_probe_t *probe);

ZLAF_API int zlaf_v7_get_tracks_file(
    const char *utf8_path,
    zlaf_album_track_info_t **out_tracks,
    uint32_t *out_track_count,
    zlaf_album_artwork_info_t **out_artworks,
    uint32_t *out_artwork_count,
    zlaf_album_metadata_t *out_album_meta,
    char *err_out,
    size_t err_cap
);

ZLAF_API int zlaf_v7_get_seek_table_file(
    const char *utf8_path,
    zlaf_v7_seek_entry_t **out_entries, /* Freed via zlaf_free_buffer */
    uint32_t *out_count,
    char *err_out,
    size_t err_cap
);

ZLAF_API int zlaf_v7_extract_artwork_file(
    const char *utf8_path,
    const char *art_id,
    uint8_t **out_bytes, /* Freed via zlaf_free_buffer */
    size_t *out_len,
    char *mime_out,
    size_t mime_cap,
    char *err_out,
    size_t err_cap
);

ZLAF_API int zlaf_v7_verify_file(
    const char *utf8_path,
    int quick_mode,
    volatile int *cancel_flag,
    zlaf_album_verify_report_t *out_report
);

/* =========================================================================
 * Low-Level ZCK\x07 Chunk Codec (Full Cov-LPC-36/48/64 + Cross-FIR + LMS)
 * ========================================================================= */
ZLAF_API int zlaf_v7_chunk_encode(
    const uint8_t *pcm_interleaved,
    size_t pcm_len,
    const zlaf_v7_chunk_params_t *params,
    uint8_t **out_chunk,   /* Freed via zlaf_free_buffer */
    size_t *out_chunk_len,
    volatile int *cancel_flag
);

ZLAF_API int zlaf_v7_chunk_decode(
    const uint8_t *chunk_data,
    size_t chunk_len,
    uint32_t *out_frames,
    uint32_t *out_sample_rate,
    uint16_t *out_channels,
    uint16_t *out_bit_depth,
    uint8_t **out_pcm,     /* Freed via zlaf_free_buffer; 8-bit is unsigned [0..255] */
    size_t *out_pcm_len,
    volatile int *cancel_flag
);

/* =========================================================================
 * High-Level Encoding (Single-Track & Multi-Track Album)
 * ========================================================================= */
ZLAF_API int zlaf_v7_encode_pcm_to_buffer(
    const uint8_t *pcm_data, /* 8-bit unsigned [0..255], 16/24/32 signed LE */
    size_t pcm_len,
    uint16_t channels,
    uint16_t sample_width,
    uint32_t sample_rate,
    const zlaf_v7_encode_options_t *options,
    uint8_t **out_file_bytes, /* Freed via zlaf_free_buffer */
    size_t *out_file_len,
    zlaf_v7_encode_stats_t *out_stats
);

ZLAF_API int zlaf_v7_encode_pcm_to_file(
    const uint8_t *pcm_data, /* 8-bit unsigned [0..255], 16/24/32 signed LE */
    size_t pcm_len,
    uint16_t channels,
    uint16_t sample_width,
    uint32_t sample_rate,
    const zlaf_v7_encode_options_t *options,
    const char *utf8_out_7zlaf_path,
    zlaf_v7_encode_stats_t *out_stats,
    char *err_out,
    size_t err_cap
);

ZLAF_API int zlaf_v7_encode_wav_to_file(
    const char *utf8_in_wav_path,
    const char *utf8_out_7zlaf_path,
    const zlaf_v7_encode_options_t *options,
    zlaf_v7_encode_stats_t *out_stats,
    char *err_out,
    size_t err_cap
);

typedef struct {
    const uint8_t *pcm_data;     /* 8-bit unsigned [0..255], 16/24/32 signed LE */
    size_t         pcm_len;
    uint32_t       sample_rate;
    uint16_t       channels;
    uint16_t       bit_depth;    /* 8, 16, 24, 32 */
    const uint8_t *artwork_data; /* Optional raw image bytes */
    size_t         artwork_len;
    const char    *artwork_mime; /* Optional */
    zlaf_album_track_info_t meta;
} zlaf_v7_track_pcm_input_t;

ZLAF_API int zlaf_v7_pack_pcm_tracks_to_file(
    const zlaf_v7_track_pcm_input_t *tracks,
    size_t track_count,
    const char *utf8_out_path,
    const zlaf_album_metadata_t *album_meta,
    const zlaf_v7_encode_options_t *options,
    zlaf_v7_encode_stats_t *out_stats,
    char *err_out,
    size_t err_cap
);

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
);

/* =========================================================================
 * Full & Memory-Mapped Random-Access Decoding (incl. Android FD API)
 * ========================================================================= */
ZLAF_API int zlaf_v7_decode_buffer_to_pcm(
    const uint8_t *data,
    size_t len,
    int32_t n_threads,
    volatile int *cancel_flag,
    zlaf_decoded_audio_t *out_decoded
);

ZLAF_API int zlaf_v7_decode_file_to_pcm(
    const char *utf8_path,
    int32_t n_threads,
    volatile int *cancel_flag,
    zlaf_decoded_audio_t *out_decoded
);

ZLAF_API int zlaf_v7_open_file(
    const char *utf8_path,
    int32_t max_workers,
    zlaf_v7_reader_t **out_reader,
    char *err_out,
    size_t err_cap
);

ZLAF_API int zlaf_v7_open_buffer(
    const uint8_t *data,
    size_t len,
    int32_t max_workers,
    zlaf_v7_reader_t **out_reader,
    char *err_out,
    size_t err_cap
);

/* Open a 7ZLAF\x07 container from a POSIX file descriptor (Android SAF / JNI).
 * Caller retains ownership of posix_fd; the reader duplicates it internally. */
ZLAF_API int zlaf_v7_open_fd(
    int posix_fd,
    uint64_t offset,
    uint64_t length,
    int32_t max_workers,
    zlaf_v7_reader_t **out_reader,
    char *err_out,
    size_t err_cap
);

ZLAF_API void zlaf_v7_close(zlaf_v7_reader_t *reader);

ZLAF_API int zlaf_v7_reader_get_probe(
    const zlaf_v7_reader_t *reader,
    zlaf_v7_probe_t *out_probe /* Note: manifest_json points to reader-owned memory; do NOT call zlaf_v7_free_probe on it unless copied */
);

ZLAF_API int zlaf_v7_reader_get_tracks(
    const zlaf_v7_reader_t *reader,
    const zlaf_album_track_info_t **out_tracks,
    uint32_t *out_track_count
);

ZLAF_API int zlaf_v7_reader_get_artworks(
    const zlaf_v7_reader_t *reader,
    const zlaf_album_artwork_info_t **out_artworks,
    uint32_t *out_artwork_count
);

ZLAF_API int zlaf_v7_reader_extract_artwork(
    const zlaf_v7_reader_t *reader,
    const char *art_id,
    uint8_t **out_bytes, /* Freed via zlaf_free_buffer */
    size_t *out_len,
    char *mime_out,
    size_t mime_cap
);

ZLAF_API int zlaf_v7_reader_seek(zlaf_v7_reader_t *reader, uint64_t sample_index);

ZLAF_API int zlaf_v7_reader_current_format(
    const zlaf_v7_reader_t *reader,
    uint32_t *out_sample_rate,
    uint16_t *out_channels,
    uint16_t *out_bit_depth
);

ZLAF_API int zlaf_v7_reader_read(
    zlaf_v7_reader_t *reader,
    uint8_t *out_pcm,
    uint32_t max_frames,
    uint32_t *out_frames_read
);

ZLAF_API int zlaf_v7_decode_track_to_pcm(
    const char *utf8_path,
    uint32_t track_index,
    int32_t n_threads,
    volatile int *cancel_flag,
    zlaf_decoded_audio_t *out_decoded,
    char *err_out,
    size_t err_cap
);

/* Unpack a multi-track 7ZLAF\x07 container into standalone single-track 7ZLAF\x07
 * files with ZERO audio re-encoding. */
ZLAF_API int zlaf_v7_unpack_fast(
    const char *utf8_in_path,
    const char *utf8_out_dir,
    const zlaf_album_unpack_options_t *options,
    uint32_t *out_tracks_written,
    char *err_out,
    size_t err_cap
);

/* In-place two-tier metadata & deduplicated artwork editor for 7ZLAF\x07. */
ZLAF_API int zlaf_v7_edit_inplace(
    const char *utf8_path,
    zlaf_album_edit_options_t *options,
    char *err_out,
    size_t err_cap
);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* ZLAF_V7_H */
