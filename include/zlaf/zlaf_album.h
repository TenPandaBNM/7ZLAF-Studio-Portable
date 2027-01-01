#ifndef ZLAF_ALBUM_H
#define ZLAF_ALBUM_H

#include "zlaf/zlaf_core.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * 7ZLAF v6 Container Format Constants (Frozen Wire Format)
 * ========================================================================= */
#define ZLAF_V6_HEADER_SIZE          64u
#define ZLAF_V6_CHUNK_ENTRY_SIZE     20u
#define ZLAF_V6_CHUNK_HEADER_SIZE    16u
#define ZLAF_V6_DEFAULT_CHUNK_FRAMES 65536u
#define ZLAF_V6_MAX_CHUNK_FRAMES     262144u
#define ZLAF_V6_MAX_INNER_BYTES      (16u * 1024u * 1024u)

#define ZLAF_V6_FLAG_ALBUM_CONTAINER      0x0001u
#define ZLAF_V6_FLAG_CHUNK_ALIGNED_TRACKS 0x0002u
#define ZLAF_V6_FLAG_V5_TRACK_FRAMES      0x0004u
#define ZLAF_V6_FLAG_HETEROGENEOUS_TRACKS 0x0008u

/* Chunk decorrelation modes (when channels == 2) */
#define ZLAF_V6_DECORR_INDEPENDENT 0u
#define ZLAF_V6_DECORR_LEFT_SIDE   1u
#define ZLAF_V6_DECORR_RIGHT_SIDE  2u
#define ZLAF_V6_DECORR_MID_SIDE    3u

/* Chunk sub-modes */
#define ZLAF_V6_SUBMODE_CONSTANT    0u
#define ZLAF_V6_SUBMODE_BYTE_PLANES 1u
#define ZLAF_V6_SUBMODE_LPC_LMS     2u

/* Chunk compression flags */
#define ZLAF_V6_COMP_RAW 0x00u
#define ZLAF_V6_COMP_XZ  0x01u

/* =========================================================================
 * POD ABI Structs (Safe across /MT <-> /MD Windows DLL boundary)
 * ========================================================================= */

typedef struct {
    char     album[512];
    char     album_artist[512];
    char     release_date[64];
    char     genre[128];
    int32_t  has_disc_number;
    uint32_t disc_number;
    int32_t  has_disc_total;
    uint32_t disc_total;
    int32_t  has_replaygain_album_db;
    double   replaygain_album_db;
    int32_t  has_replaygain_album_peak;
    double   replaygain_album_peak;
} zlaf_album_metadata_t;

typedef struct {
    uint32_t index;
    char     title[512];
    char     artist[512];
    char     isrc[32];
    uint64_t start_sample;
    uint64_t end_sample;
    uint64_t pregap_samples;
    uint32_t first_chunk_index;
    uint32_t chunk_sample_offset;
    char     art_id[128];
    int32_t  has_replaygain_track_db;
    double   replaygain_track_db;
    int32_t  has_replaygain_track_peak;
    double   replaygain_track_peak;
    uint32_t sample_rate; /* 0 on pack input = use probed track format; always resolved non-zero on output */
    uint16_t channels;
    uint16_t bit_depth;
} zlaf_album_track_info_t;

typedef struct {
    char     id[128];
    char     mime[64];
    char     role[64];
    int32_t  has_width;
    uint32_t width;
    int32_t  has_height;
    uint32_t height;
    uint64_t byte_offset;
    uint64_t byte_length;
} zlaf_album_artwork_info_t;

typedef struct {
    int32_t  version;             /* Always 6 for 7ZLAF\x06 */
    uint16_t flags;
    int32_t  is_album;            /* 1 = "album", 0 = "single" */
    char     container_mode[16];  /* "single" or "album" */
    char     encoder_name[128];
    char     encoder_version[64];
    char     encoder_profile[64];
    uint32_t sample_rate;
    uint16_t channels;
    uint16_t bit_depth;           /* 8, 16, 24, 32 */
    uint64_t total_samples;
    uint32_t chunk_count;
    uint32_t track_count;
    uint32_t artwork_count;
    uint64_t audio_section_offset;
    uint64_t chunk_table_offset;
    uint64_t artwork_section_offset;
    uint64_t manifest_offset;
    uint64_t manifest_length;
    uint32_t header_crc32;
    zlaf_album_metadata_t album_meta;
    char    *manifest_json;       /* Freed via zlaf_album_free_probe */
    size_t   manifest_json_len;
} zlaf_album_probe_t;

typedef struct {
    uint64_t relative_offset;
    uint32_t byte_length;
    uint32_t frame_count;
    uint32_t chunk_crc32;
    uint64_t start_sample;
    uint8_t  is_v5_frame;   /* 1 = wrapped 7ZLAF\x05 track frame, 0 = ZCK\x06 chunk */
    uint8_t  sub_mode;      /* ZLAF_V6_SUBMODE_* when raw ZCK\x06, 0xFE when XZ-compressed ZCK\x06, 0xFF when wrapped v5 */
    uint8_t  decorr_mode;   /* ZLAF_V6_DECORR_* (byte 10 of ZCK\x06 header) */
    uint8_t  comp_flags;    /* ZLAF_V6_COMP_RAW (0) or ZLAF_V6_COMP_XZ (1) (byte 11 of ZCK\x06 header) */
} zlaf_album_chunk_info_t;

typedef struct {
    uint32_t         chunk_frames;      /* 0 -> ZLAF_V6_DEFAULT_CHUNK_FRAMES (65536) */
    int32_t          worker_threads;    /* <= 0 -> auto */
    int32_t          compression_level; /* 0..9 (default 6) */
    int32_t          use_lms;           /* 0 or 1 (default 1) */
    int32_t          use_xz;            /* 0 or 1 (default 1). Phase 2: selects
                                           compressed vs raw ZCK chunk payloads
                                           (comp_flags); the payload codec is
                                           now native BZMR via pandaco_encode
                                           (v8) or legacy XZ (v6 read path).
                                           Field name kept for ABI/caller
                                           stability; "xz" = "compressed". */
    int32_t          keep_htoa;         /* 0 or 1 (keep track 1 INDEX 00 HTOA) */
    int32_t          compute_replaygain;/* 0 or 1 */
    int32_t          overwrite;         /* 0 or 1 */
    int32_t          force_comp_flags;  /* -1 = auto, 0 = force raw, 1 = force XZ */
    int32_t          force_submode;     /* -1 = auto, 0/1/2 force sub_mode */
    const char      *profile_name;      /* Optional encoder.profile */
    volatile int    *cancel_flag;
    zlaf_progress_cb progress_cb;
    void            *progress_user_data;
    zlaf_encode_progress_event_cb event_cb;
    void                         *event_user_data;
} zlaf_album_pack_options_t;

typedef struct {
    int32_t  ok;
    int32_t  quick_mode;
    int32_t  failed_chunk_index;  /* -1 if none / header error */
    int32_t  failed_track_index;  /* -1 if none / header error */
    uint32_t header_crc_expected;
    uint32_t header_crc_actual;
    uint32_t chunk_crc_expected;
    uint32_t chunk_crc_actual;
    uint32_t chunks_checked;
    uint32_t tracks_checked;
    char     error_message[256];
} zlaf_album_verify_report_t;

typedef struct {
    double   integrated_lufs;
    double   gain_db;             /* -18.0 - integrated_lufs */
    double   true_peak_linear;
    double   true_peak_dbtp;
    uint32_t sample_rate;
    uint16_t channels;
    uint64_t total_frames;
} zlaf_rg_result_t;

typedef struct {
    const char                  *manifest_json_patch; /* Optional full JSON manifest override */
    const zlaf_album_metadata_t *album_meta_override;
    int32_t                      apply_album_meta;
    int32_t                      track_index;         /* -1 if not editing a specific track */
    const zlaf_album_track_info_t *track_meta_override;
    int32_t                      apply_track_meta;
    const char                  *new_art_id;          /* Optional art ID to add/replace */
    const char                  *new_art_mime;        /* Optional mime override (auto-sniffed if NULL/empty) */
    const char                  *new_art_role;        /* Default "front_cover" */
    const uint8_t               *new_art_bytes;
    size_t                       new_art_len;
    const char                  *remove_art_id;       /* Optional art ID to remove */
    int32_t                      force_gc;            /* 1 = force artwork GC compaction */
    int32_t                      used_inplace_tail;   /* Output: 1 if Tier 1 tail rewrite, 0 if Tier 2 GC */
} zlaf_album_edit_options_t;

typedef struct {
    int32_t          split_tracks;     /* 1 = separate file per track, 0 = single WAV/RF64 + optional CUE */
    int32_t          write_cue;        /* 1 = write UTF-8 .cue alongside single file */
    int32_t          force_rf64;       /* 1 = always write RF64 header even < 4 GiB */
    int32_t          overwrite;
    volatile int    *cancel_flag;
    zlaf_progress_cb progress_cb;
    void            *progress_user_data;
} zlaf_album_export_options_t;

typedef struct {
    int32_t          overwrite;
    int32_t          verify_crc;
    volatile int    *cancel_flag;
    zlaf_progress_cb progress_cb;
    void            *progress_user_data;
} zlaf_album_unpack_options_t;

typedef struct {
    uint32_t num_frames;
    uint8_t  channels;
    uint8_t  bit_depth;     /* 8, 16, 24, 32 */
    uint8_t  decorr_mode;   /* 0..3 */
    uint8_t  comp_flags;    /* 0 or 1 */
    uint8_t  sub_mode_hint; /* 0..2 or 0xFF for auto */
    uint8_t  use_lms;       /* 0 or 1 */
    uint16_t part_size;     /* 0 -> 256 */
    int32_t  compression_level;
} zlaf_v6_chunk_encode_params_t;

typedef struct {
    uint32_t track_count;
    uint32_t sample_rate;
    uint16_t channels;
    uint16_t bit_depth;
    char     audio_file_utf8[512];
    char     album[512];
    char     performer[512];
    char     date[64];
    char     genre[128];
    uint32_t disc_number;
    uint32_t disc_total;
    zlaf_album_track_info_t *tracks; /* Freed via zlaf_album_free_cue */
} zlaf_cue_sheet_t;

typedef struct zlaf_album_reader_s zlaf_album_reader_t;

/* =========================================================================
 * IEEE CRC-32 (poly=0xEDB88320, init=0xFFFFFFFF, xorout=0xFFFFFFFF)
 * ========================================================================= */
ZLAF_API uint32_t zlaf_crc32_update(uint32_t crc_state, const uint8_t *data, size_t len);
ZLAF_API uint32_t zlaf_crc32_ieee(const uint8_t *data, size_t len);

/* =========================================================================
 * 7ZLAF v6 Container Inspection & Verification
 * ========================================================================= */
ZLAF_API int zlaf_album_is_v6_buffer(const uint8_t *data, size_t len);
ZLAF_API int zlaf_album_is_v6_file(const char *utf8_path);

ZLAF_API int zlaf_album_probe_buffer(
    const uint8_t *data,
    size_t len,
    zlaf_album_probe_t *out_probe,
    char *err_out,
    size_t err_cap
);

ZLAF_API int zlaf_album_probe_file(
    const char *utf8_path,
    zlaf_album_probe_t *out_probe,
    char *err_out,
    size_t err_cap
);

ZLAF_API void zlaf_album_free_probe(zlaf_album_probe_t *probe);

ZLAF_API int zlaf_album_get_tracks_file(
    const char *utf8_path,
    zlaf_album_track_info_t **out_tracks,
    uint32_t *out_track_count,
    zlaf_album_artwork_info_t **out_artworks,
    uint32_t *out_artwork_count,
    zlaf_album_metadata_t *out_album_meta,
    char *err_out,
    size_t err_cap
);

ZLAF_API int zlaf_album_get_chunks_file(
    const char *utf8_path,
    zlaf_album_chunk_info_t **out_chunks,   /* Freed via zlaf_free_buffer */
    uint32_t *out_chunk_count,
    char *err_out,
    size_t err_cap
);

ZLAF_API int zlaf_album_extract_artwork_file(
    const char *utf8_path,
    const char *art_id,
    uint8_t **out_bytes,   /* Freed via zlaf_free_buffer */
    size_t *out_len,
    char *mime_out,
    size_t mime_cap,
    char *err_out,
    size_t err_cap
);

ZLAF_API int zlaf_album_verify_file(
    const char *utf8_path,
    int quick_mode,
    volatile int *cancel_flag,
    zlaf_album_verify_report_t *out_report
);

/* =========================================================================
 * 7ZLAF v6 Chunk Codec (Low-level / Interop / Testing)
 * ========================================================================= */
ZLAF_API int zlaf_v6_chunk_encode(
    const uint8_t *pcm_interleaved,
    size_t pcm_len,
    const zlaf_v6_chunk_encode_params_t *params,
    uint8_t **out_chunk,   /* Freed via zlaf_free_buffer */
    size_t *out_chunk_len
);

ZLAF_API int zlaf_v6_chunk_decode(
    const uint8_t *chunk_data,
    size_t chunk_len,
    uint32_t *out_frames,
    uint8_t *out_channels,
    uint8_t *out_bit_depth,
    uint8_t **out_pcm,     /* Freed via zlaf_free_buffer; 8-bit is unsigned [0..255] */
    size_t *out_pcm_len
);

/* =========================================================================
 * Pack / Merge / Unpack / Export / In-Place Edit & ReplayGain
 * ========================================================================= */
ZLAF_API int zlaf_album_pack_files(
    const char *const *input_paths,
    size_t input_count,
    const char *utf8_out_path,
    const zlaf_album_metadata_t *album_meta,
    const zlaf_album_track_info_t *track_overrides, /* Optional array[input_count] */
    const zlaf_album_pack_options_t *options,
    char *err_out,
    size_t err_cap
);

ZLAF_API int zlaf_album_merge_fast(
    const char *const *input_7zlaf_paths,
    size_t input_count,
    const char *utf8_out_path,
    const zlaf_album_metadata_t *album_meta,
    int overwrite,
    volatile int *cancel_flag,
    char *err_out,
    size_t err_cap
);

ZLAF_API int zlaf_album_unpack_fast(
    const char *utf8_in_album_path,
    const char *utf8_out_dir,
    const zlaf_album_unpack_options_t *options,
    uint32_t *out_tracks_written,
    char *err_out,
    size_t err_cap
);

ZLAF_API int zlaf_album_export_wav(
    const char *utf8_in_album_path,
    const char *utf8_out_path_or_dir,
    const zlaf_album_export_options_t *options,
    char *err_out,
    size_t err_cap
);

ZLAF_API int zlaf_album_edit_inplace(
    const char *utf8_path,
    zlaf_album_edit_options_t *options,
    char *err_out,
    size_t err_cap
);

ZLAF_API int zlaf_album_rg_tag_inplace(
    const char *utf8_path,
    zlaf_album_metadata_t *out_album_rg,
    char *err_out,
    size_t err_cap
);

/* =========================================================================
 * ITU-R BS.1770-4 / EBU R128 ReplayGain 2.0 & True-Peak Limiter
 * ========================================================================= */
ZLAF_API int zlaf_album_rg_analyze_pcm(
    const uint8_t *pcm_interleaved, /* 8-bit unsigned [0..255], 16/24/32 signed LE */
    size_t pcm_len,
    uint32_t sample_rate,
    uint16_t channels,
    uint16_t bit_depth,
    zlaf_rg_result_t *out_result
);

ZLAF_API int zlaf_album_rg_apply_limiter_f32(
    float *interleaved_samples,
    size_t frame_count,
    uint32_t sample_rate,
    uint16_t channels,
    double target_gain_db,
    double ceiling_dbtp /* e.g. -0.3 */
);

/* =========================================================================
 * Virtual Track Decoding & Streaming Positional Reader
 * ========================================================================= */
ZLAF_API int zlaf_album_decode_track_to_pcm(
    const char *utf8_path,
    uint32_t track_index,
    int32_t n_threads,
    volatile int *cancel_flag,
    zlaf_decoded_audio_t *out_decoded,
    char *err_out,
    size_t err_cap
);

ZLAF_API int zlaf_album_open(
    const char *utf8_path,
    zlaf_album_reader_t **out_reader,
    char *err_out,
    size_t err_cap
);

ZLAF_API void zlaf_album_close(zlaf_album_reader_t *reader);

ZLAF_API int zlaf_album_reader_seek(zlaf_album_reader_t *reader, uint64_t sample_index);

/* Returns the resolved audio format of the track owning reader->cur_sample */
ZLAF_API int zlaf_album_reader_current_format(
    const zlaf_album_reader_t *reader,
    uint32_t *out_sample_rate,
    uint16_t *out_channels,
    uint16_t *out_bit_depth
);

/* Reads up to max_frames interleaved PCM frames (8-bit unsigned [0..255], 16/24/32 signed LE) */
ZLAF_API int zlaf_album_reader_read(
    zlaf_album_reader_t *reader,
    uint8_t *out_pcm,
    uint32_t max_frames,
    uint32_t *out_frames_read
);

/* =========================================================================
 * First-Party MIT RFC 9639 FLAC Decoder & Red Book CUE Sheet Parser
 * ========================================================================= */
ZLAF_API int zlaf_flac_decode_file_to_pcm(
    const char *utf8_path,
    uint64_t start_frame,
    uint64_t frame_count, /* 0 = through end of stream */
    volatile int *cancel_flag,
    zlaf_decoded_audio_t *out_decoded,
    char *err_out,
    size_t err_cap
);

ZLAF_API int zlaf_cue_parse_file(
    const char *utf8_cue_path,
    int keep_htoa,
    zlaf_cue_sheet_t *out_sheet,
    char *err_out,
    size_t err_cap
);

ZLAF_API void zlaf_album_free_cue(zlaf_cue_sheet_t *sheet);

/* =========================================================================
 * Image Header Sniffer (PNG / JPEG / WebP)
 * ========================================================================= */
ZLAF_API int zlaf_sniff_image_info(
    const uint8_t *data,
    size_t len,
    char *mime_out,
    size_t mime_cap,
    uint32_t *out_width,
    uint32_t *out_height
);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* ZLAF_ALBUM_H */
