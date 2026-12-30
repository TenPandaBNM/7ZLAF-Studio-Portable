#ifndef ZLAF_CORE_H
#define ZLAF_CORE_H

#include <stddef.h>
#include <stdint.h>

#ifdef _WIN32
  #if defined(ZLAF_BUILD_SHARED)
    #define ZLAF_API __declspec(dllexport)
  #elif defined(ZLAF_USE_SHARED)
    #define ZLAF_API __declspec(dllimport)
  #else
    #define ZLAF_API
  #endif
#else
  #if defined(ZLAF_BUILD_SHARED)
    #define ZLAF_API __attribute__((visibility("default")))
  #else
    #define ZLAF_API
  #endif
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* Status codes */
enum {
    ZLAF_OK                 =  0,
    ZLAF_ERR_INVALID_ARG    = -1,
    ZLAF_ERR_CORRUPT        = -2,
    ZLAF_ERR_IO             = -3,
    ZLAF_ERR_UNSUPPORTED    = -4,
    ZLAF_ERR_VERIFY_FAILED  = -5,
    ZLAF_ERR_FILE_EXISTS    = -6,
    ZLAF_ERR_OOM            = -10,
    ZLAF_ERR_CANCELLED      = -99
};

/* Canonical encoder backend IDs */
#define ZLAF_BACKEND_V6_STANDARD      "v6_standard"
#define ZLAF_BACKEND_V6_POTATO        "v6_potato"
#define ZLAF_BACKEND_V6_HIGH          "v6_high"
#define ZLAF_BACKEND_V6_EXPERIMENTAL  "v6_experimental"
#define ZLAF_BACKEND_CLASSIC          "classic"
#define ZLAF_BACKEND_V7_CHUNKED       "v7_chunked"

/* Mandatory exact V6 labels (per repository AI RULES) */
#define ZLAF_LABEL_V6_STANDARD        "V6 - Standard (8 Threads mode)"
#define ZLAF_LABEL_V6_POTATO          "V6 - Potato (1 Thread Mode)"
#define ZLAF_LABEL_V6_HIGH            "V6 - High (1/2 CPU Mode)"
#define ZLAF_LABEL_V6_EXPERIMENTAL    "V6 - Experimental (ALL THE THREADS)"
#define ZLAF_LABEL_CLASSIC            "Standard v5 (multi-core)"
#define ZLAF_LABEL_V7_CHUNKED         "V7 - Chunked (Cov-LPC-36, experimental)"

typedef void (*zlaf_progress_cb)(const char *message, void *user_data);

/* Exhaustive real-time encoder telemetry (ABI-safe; keep zlaf_progress_cb intact). */
typedef enum {
    ZLAF_PHASE_PROBE = 0,
    ZLAF_PHASE_CONFIG = 1,
    ZLAF_PHASE_METADATA_ART = 2,
    ZLAF_PHASE_STREAM = 3,
    ZLAF_PHASE_VERIFY = 4,
    ZLAF_PHASE_PUBLISH = 5,
    ZLAF_PHASE_WARN = 6
} zlaf_encode_phase_t;

typedef struct zlaf_encode_progress_event {
    uint32_t struct_size; /* Always sizeof(zlaf_encode_progress_event_t) at emit time */
    zlaf_encode_phase_t phase;
    float progress_01; /* 0..1 within job; STREAM updates throttled >= 75 ms + 100% */
    char message[256]; /* Human-readable stage line (owned by callee for callback duration) */

    /* Probe */
    char source_path[512];
    int32_t cd_track_number; /* 0 if N/A */
    char container_codec[64];
    char source_codec[64];
    uint64_t input_file_size;
    uint32_t sample_rate;
    uint16_t bits_per_sample;
    uint16_t channels;
    char channel_layout[32];
    uint64_t total_pcm_frames;
    uint64_t duration_ms;
    char decode_backend[64];

    /* Config */
    char container_version[16]; /* "V5" / "V6" */
    char provenance_mode[96];
    char profile_generation[64]; /* Potato/Standard/High/Experimental/classic */
    int32_t worker_threads;
    int32_t lzma_level;
    uint32_t dict_size_bytes;
    int32_t lzma_lc;
    int32_t lzma_lp;
    int32_t lzma_pb;
    char match_finder[32];
    char filter_chain[96];
    uint32_t chunk_bytes;
    char staging_tmp_path[512];

    /* Metadata & artwork */
    int32_t tag_count;
    char tags_summary[512]; /* Compact key=value;… summary */
    char artwork_mode[32]; /* embedded_7zart | sidecar_7zart_file | none */
    char artwork_source[48]; /* embedded | folder | online | user */
    char art_codec[32];
    int32_t art_width;
    int32_t art_height;
    uint64_t art_encoded_bytes;
    char sidecar_filename[160];
    uint64_t header_bytes;
    uint64_t metadata_bytes;
    uint64_t art_offset;

    /* Live stream / verify / publish */
    uint64_t pcm_frames_done;
    uint64_t pcm_bytes_read;
    uint64_t compressed_bytes_written;
    double compression_ratio; /* compressed / raw_pcm */
    double bitrate_kbps;
    double throughput_mb_s;
    double realtime_x;
    uint64_t stage_elapsed_ms;
    uint64_t cumulative_elapsed_ms;
    uint32_t pcm_crc32;
    char payload_sha256_hex[65];
    int32_t temp_flush_ok;
    int32_t atomic_rename_ok;
} zlaf_encode_progress_event_t;

typedef void (*zlaf_encode_progress_event_cb)(
    const zlaf_encode_progress_event_t *event,
    void *user_data
);

typedef struct {
    char     backend_id[32];
    char     mode_label[64];
    int32_t  logical_cpus;
    int32_t  affinity_cpus;
    uint64_t avail_memory_bytes;
    uint64_t total_memory_bytes;
    int32_t  target_workers;
    int32_t  cpu_cap;
    int32_t  memory_cap;
    int32_t  effective_workers;
    int32_t  clamped;
    char     logical_source[16]; /* "hwi" or "os_fallback" */
    char     clamp_reason[96];
} zlaf_worker_budget_t;

typedef struct {
    int32_t  version;
    uint16_t channels;
    uint16_t sample_width;
    uint32_t sample_rate;
    uint64_t num_frames;
    double   duration_sec;
    uint32_t num_blocks;
    uint16_t part_size;
    uint8_t  entropy_mode;
    uint8_t  cross_radius;
    uint8_t  flags_byte;
    char     encoder_generation[16];
    char     encoder_backend[32];
    char     encoder_mode[64];
    char    *tags_json;      /* UTF-8 JSON object; freed via zlaf_free_probe_info */
    size_t   tags_json_len;
    uint8_t *artwork_data;   /* Decompressed raw image bytes; freed via zlaf_free_probe_info */
    size_t   artwork_len;
    char     artwork_mime[32];
    char     mode_label[160];
    char     artwork_source[64];
} zlaf_probe_info_t;

/*
 * 8-Bit PCM Signedness Contract (sample_width == 1):
 * - Raw .7ZLAF / RIFF WAV codec functions (zlaf_encode_pcm_to_v5_buffer,
 *   zlaf_decode_to_pcm_buffer, zlaf_decode_file_to_pcm) use unsigned uint8_t
 *   [0..255] (RIFF WAV convention, midpoint silence = 128).
 * - Universal decode, DSP, and playback functions (zlaf_decode_any_audio_file,
 *   zlaf_compute_spectrum_pcm_levels, zlaf_stage_bitperfect_pcm,
 *   zlaf_audio_stream_write_pcm) use signed int8_t [-128..127] (silence = 0).
 * - Sample widths 2, 3, and 4 always use signed little-endian two's-complement integers.
 */
typedef struct {
    zlaf_probe_info_t info;
    uint8_t          *pcm_data; /* Interleaved LE integer PCM (see 8-bit signedness contract above); freed via zlaf_free_decoded_audio */
    size_t            pcm_len;
    char              pcm_sha256[65];
} zlaf_decoded_audio_t;

typedef struct {
    const char      *backend;              /* Default: "v6_standard" */
    const char      *classic_profile;      /* "Fast", "Aggressive", "Insane" (used only for "classic") */
    int32_t          max_workers_override; /* <= 0 for automatic budget */
    int32_t          hwi_logical_cpus;     /* <= 0 to auto-detect via OS */
    const char      *tags_json;            /* Optional UTF-8 JSON object {"title":..., "artist":...} */
    const uint8_t   *artwork_data;         /* Optional raw JPEG/PNG/WebP/GIF/BMP bytes */
    size_t           artwork_len;
    volatile int    *cancel_flag;          /* Optional cancellation flag (*cancel_flag != 0 aborts) */
    zlaf_progress_cb progress_cb;          /* Legacy free-text stages; keep ABI intact */
    void            *progress_user_data;
    /* Optional structured telemetry (may be NULL). Independent of progress_cb. */
    zlaf_encode_progress_event_cb event_cb;
    void            *event_user_data;
    /* Sidecar cover art (#7): when non-NULL basename, omit embedded 7ZART and record art_file. */
    const char      *art_file;             /* Validated basename e.g. "cover.7zart"; NULL = embed */
    const char      *source_path;          /* Optional probe context for telemetry */
    int32_t          cd_track_number;      /* Optional; 0 = N/A */
} zlaf_encode_options_t;

/* Path / art_file helpers (#7 / #8) */
ZLAF_API int zlaf_validate_art_filename(const char *basename);
ZLAF_API int zlaf_sanitize_path_component(
    const char *utf8_in,
    char *utf8_out,
    size_t out_cap
);
ZLAF_API int zlaf_decode_7zart_buffer(
    const uint8_t *data,
    size_t len,
    uint8_t **out_pixels,
    size_t *out_len,
    char *mime_out,
    size_t mime_cap,
    int32_t *width_out,
    int32_t *height_out
);
ZLAF_API int zlaf_decode_7zart_file(
    const char *utf8_path,
    uint8_t **out_pixels,
    size_t *out_len,
    char *mime_out,
    size_t mime_cap,
    int32_t *width_out,
    int32_t *height_out
);

typedef struct {
    char                 backend_id[32];
    char                 backend_label[64];
    char                 effective_profile[16];
    char                 winner_entropy[48];
    zlaf_worker_budget_t budget;
    uint64_t             pcm_bytes;
    uint64_t             output_bytes;
    uint64_t             audio_only_bytes;
    uint64_t             artwork_orig_bytes;
    uint64_t             artwork_stored_bytes;
    char                 artwork_codec[24];
    double               savings_pct;
    double               avg_lpc_order;
    double               cross_channel_pct;
    double               lms_pct;
    double               elapsed_sec;
    int32_t              lossless_verified;
    char                 pcm_sha256[65];
} zlaf_encode_stats_t;

typedef struct {
    char     title[512];
    char     artist[512];
    char     album[512];
    char     year[32];
    char     genre[128];
    char     track_number[32];
    double   duration_sec;
    uint32_t sample_rate;
    uint16_t channels;
    uint16_t bits_per_sample;
    char     artwork_mime[32];
    char     artwork_source[48];
    uint8_t *artwork_data; /* Freed via zlaf_free_media_tags */
    size_t   artwork_len;
} zlaf_media_tags_t;

/* Library metadata & memory management */
ZLAF_API const char *zlaf_version_string(void);
/** Runtime string from the statically linked liblzma (e.g. "5.8.5"). */
ZLAF_API const char *zlaf_lzma_version_string(void);
/* UTF-8 summary of the open-source licences that apply to this build (shown in every About page / CLI). */
ZLAF_API const char *zlaf_license_notice(void);
ZLAF_API const char *zlaf_status_message(int status);
ZLAF_API void zlaf_free_buffer(void *ptr);
ZLAF_API void zlaf_free_probe_info(zlaf_probe_info_t *info);
ZLAF_API void zlaf_free_decoded_audio(zlaf_decoded_audio_t *decoded);
ZLAF_API void zlaf_free_media_tags(zlaf_media_tags_t *tags);

/* V6 Hardware & Concurrency Budget Resolver */
ZLAF_API int zlaf_normalize_backend(
    const char *backend,
    char *canonical_id_out,
    size_t canonical_id_cap,
    char *label_out,
    size_t label_cap
);

ZLAF_API int zlaf_resolve_worker_budget(
    const char *backend,
    int32_t hwi_logical_cpus,
    int32_t affinity_cpus_override,
    uint64_t avail_mem_override,
    uint64_t total_mem_override,
    int32_t max_workers_override,
    zlaf_worker_budget_t *out_budget
);

/* Decoder RAM budget: refuse full PCM decodes above 80% of total physical RAM. */
#define ZLAF_DECODER_RAM_CAP_NUMERATOR   4u
#define ZLAF_DECODER_RAM_CAP_DENOMINATOR 5u /* 4/5 = 80% */

ZLAF_API void zlaf_detect_os_memory(uint64_t *avail_bytes_out, uint64_t *total_bytes_out);
ZLAF_API uint64_t zlaf_decoder_ram_cap_bytes(void);
ZLAF_API uint64_t zlaf_decoder_estimated_pcm_bytes(
    uint16_t channels,
    uint16_t sample_width,
    uint64_t num_frames
);
ZLAF_API int zlaf_decoder_check_ram_budget(uint64_t estimated_pcm_bytes);
ZLAF_API void zlaf_decoder_format_budget_exceeded(
    char *msg_out,
    size_t msg_cap,
    uint64_t estimated_pcm_bytes,
    uint64_t ram_cap_bytes
);
/** Unit-test hook: pass avail_bytes=0 and total_bytes=0 to clear overrides. */
ZLAF_API void zlaf_test_override_os_memory(uint64_t avail_bytes, uint64_t total_bytes);

/* .7ZLAF Container Probe & Multi-Threaded Native Decoder (v1..v5) */
ZLAF_API int zlaf_probe_buffer(
    const uint8_t *data,
    size_t len,
    int include_artwork,
    zlaf_probe_info_t *out_info
);

ZLAF_API int zlaf_probe_file(
    const char *utf8_path,
    int include_artwork,
    zlaf_probe_info_t *out_info
);

/* Raw .7ZLAF decode (sample_width == 1 outputs unsigned [0..255] RIFF WAV convention) */
ZLAF_API int zlaf_decode_to_pcm_buffer(
    const uint8_t *data,
    size_t len,
    int32_t n_threads,
    volatile int *cancel_flag,
    zlaf_decoded_audio_t *out_decoded
);

/* Raw .7ZLAF file decode (sample_width == 1 outputs unsigned [0..255] RIFF WAV convention) */
ZLAF_API int zlaf_decode_file_to_pcm(
    const char *utf8_path,
    int32_t n_threads,
    volatile int *cancel_flag,
    zlaf_decoded_audio_t *out_decoded
);

ZLAF_API int zlaf_decode_file_to_wav(
    const char *utf8_in_path,
    const char *utf8_out_wav_path,
    int32_t n_threads,
    volatile int *cancel_flag
);

/* .7ZLAF v5 / V6 Multi-Threaded Lossless Native Encoder (with mandatory SHA-256 verification).
 * Note: For sample_width == 1, pcm_data expects unsigned [0..255] (RIFF WAV convention). */
ZLAF_API int zlaf_encode_pcm_to_v5_buffer(
    const uint8_t *pcm_data,
    size_t pcm_len,
    uint16_t channels,
    uint16_t sample_width,
    uint32_t sample_rate,
    const zlaf_encode_options_t *options,
    uint8_t **out_file_bytes,
    size_t *out_file_len,
    zlaf_encode_stats_t *out_stats
);

ZLAF_API int zlaf_encode_wav_to_v5_file(
    const char *utf8_in_wav_path,
    const char *utf8_out_7zlaf_path,
    int overwrite,
    const zlaf_encode_options_t *options,
    zlaf_encode_stats_t *out_stats
);

/* Zero-re-encode .7ZLAF v5 metadata & artwork update (preserving V6 provenance) */
ZLAF_API int zlaf_update_v5_metadata_buffer(
    const uint8_t *in_bytes,
    size_t in_len,
    const char *new_tags_json,      /* NULL to keep existing tags */
    const uint8_t *new_artwork,     /* NULL to keep existing artwork; non-NULL & len==0 removes artwork */
    size_t new_artwork_len,
    int remove_artwork,
    uint8_t **out_bytes,
    size_t *out_len
);

ZLAF_API int zlaf_update_v5_metadata_file(
    const char *utf8_in_path,
    const char *utf8_out_path,
    int overwrite,
    const char *new_tags_json,
    const uint8_t *new_artwork,
    size_t new_artwork_len,
    int remove_artwork
);

/* First-party GPL-free Multi-Format Audio Tagger (.7zlaf, .flac, .mp3, .m4a, .ogg, .opus, .wav) */
ZLAF_API int zlaf_read_media_tags(
    const char *utf8_path,
    zlaf_media_tags_t *out_tags
);

ZLAF_API int zlaf_write_media_tags(
    const char *utf8_path,
    const zlaf_media_tags_t *new_tags,
    int apply_text_tags,
    int apply_artwork,
    int remove_artwork
);

/* Backward-compatible _7zlaf_fast C ABI exports */
ZLAF_API int fast_decode_leb128(
    const uint8_t *data,
    size_t data_len,
    uint64_t *out,
    size_t count
);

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
);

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
);

/* =========================================================================
 * Phase 2: Native C++23 Real-Time Spectrum DSP, Lock-Free Ring Buffer,
 *          Bit-Perfect WASAPI / ALSA Audio Engine, and Optical CD Engine
 * ========================================================================= */

#define ZLAF_SPECTRUM_BANDS 15
#define ZLAF_CD_SECTOR_BYTES 2352
#define ZLAF_CD_C2_BYTES     294

/* 1. Real-Time 15-Band dBFS FFT Spectrum Analyzer (replaces NumPy rfft) */
ZLAF_API int zlaf_compute_spectrum_db(
    const float *interleaved_samples,
    size_t frames,
    uint32_t channels,
    uint32_t sample_rate,
    double floor_db,
    double out_db[ZLAF_SPECTRUM_BANDS]
);

ZLAF_API int zlaf_compute_spectrum_levels(
    const float *interleaved_samples,
    size_t frames,
    uint32_t channels,
    uint32_t sample_rate,
    double floor_db,
    int32_t out_levels[ZLAF_SPECTRUM_BANDS]
);

/* Integer PCM spectrum analyzer (for sample_width == 1, pcm_data expects signed int8_t [-128..127]) */
ZLAF_API int zlaf_compute_spectrum_pcm_levels(
    const uint8_t *pcm_data,
    size_t pcm_len,
    uint16_t channels,
    uint16_t sample_width,
    uint32_t sample_rate,
    double floor_db,
    int32_t out_levels[ZLAF_SPECTRUM_BANDS]
);

/* 2. Lock-Free SPSC Playback Ring Buffer & Bit-Perfect Integer Framing */
typedef struct zlaf_audio_ring_s zlaf_audio_ring_t;

ZLAF_API int zlaf_audio_ring_create(size_t capacity_bytes, zlaf_audio_ring_t **out_ring);
ZLAF_API void zlaf_audio_ring_destroy(zlaf_audio_ring_t *ring);
ZLAF_API void zlaf_audio_ring_clear(zlaf_audio_ring_t *ring);
ZLAF_API size_t zlaf_audio_ring_available_read(const zlaf_audio_ring_t *ring);
ZLAF_API size_t zlaf_audio_ring_available_write(const zlaf_audio_ring_t *ring);
ZLAF_API size_t zlaf_audio_ring_write(zlaf_audio_ring_t *ring, const uint8_t *data, size_t len);
ZLAF_API size_t zlaf_audio_ring_read(zlaf_audio_ring_t *ring, uint8_t *out_data, size_t max_len);

/* Lossless bit-perfect integer framing (for in_sample_width == 1, in_pcm expects signed int8_t [-128..127]) */
ZLAF_API int zlaf_stage_bitperfect_pcm(
    const uint8_t *in_pcm,
    size_t in_frames,
    uint16_t in_channels,
    uint16_t in_sample_width,
    uint16_t out_channels,
    uint16_t out_container_bytes,
    uint16_t out_valid_bits,
    uint8_t *out_pcm,
    size_t out_cap_bytes,
    size_t *out_written_bytes
);

/* 3. Hardware Audio Device Inventory & WASAPI Exclusive / ALSA hw: Output Engine */
typedef struct {
    int32_t  index;
    char     hw_id[256];
    char     name[256];
    char     host_api[64];
    uint32_t default_sample_rate;
    uint16_t max_output_channels;
    int32_t  is_default_output;
    int32_t  is_wasapi;
    int32_t  supports_exclusive_bitperfect;
} zlaf_audio_device_info_t;

typedef struct {
    const char *device_hw_id;         /* NULL or "" for system default; explicit ID never falls back to other device */
    uint32_t    sample_rate;
    uint16_t    channels;
    uint16_t    sample_width;         /* 1, 2, 3, or 4 bytes per sample */
    int32_t     exclusive_bitperfect; /* 1 = strict Exclusive/hw: (no silent fallback to shared); 0 = OS Shared mixer */
    uint32_t    buffer_ms;            /* 0 = default (40 ms exclusive, 60 ms shared) */
} zlaf_audio_stream_config_t;

typedef struct {
    char     active_device_hw_id[256];
    char     active_device_name[256];
    char     backend_label[96];
    uint32_t stream_sample_rate;
    uint16_t stream_channels;
    uint16_t stream_container_bytes;
    uint16_t stream_valid_bits;
    int32_t  active_exclusive;
    int32_t  active_bitperfect; /* Strictly 0 in Shared mode; 1 ONLY on verified Exclusive / ALSA hw: no-resample */
    int32_t  paused;
    uint64_t frames_rendered;
    uint64_t underrun_count;
    char     last_error[256];
    int32_t  supports_hardware_volume; /* 1 ONLY when exclusive endpoint exposes real hardware volume */
} zlaf_audio_stream_state_t;

typedef struct zlaf_audio_stream_s zlaf_audio_stream_t;

ZLAF_API int zlaf_list_audio_output_devices(
    zlaf_audio_device_info_t **out_devices,
    size_t *out_count
);

ZLAF_API void zlaf_free_audio_devices(zlaf_audio_device_info_t *devices);

ZLAF_API int zlaf_check_bitperfect_format(
    const char *device_hw_id,
    uint32_t sample_rate,
    uint16_t channels,
    uint16_t sample_width,
    uint16_t *out_container_bytes,
    uint16_t *out_valid_bits,
    char *detail_out,
    size_t detail_cap
);

ZLAF_API int zlaf_audio_stream_open(
    const zlaf_audio_stream_config_t *cfg,
    zlaf_audio_stream_t **out_stream,
    zlaf_audio_stream_state_t *out_state,
    char *err_out,
    size_t err_cap
);

/* Write interleaved integer PCM frames (for sample_width == 1, pcm_data expects signed int8_t [-128..127]) */
ZLAF_API int zlaf_audio_stream_write_pcm(
    zlaf_audio_stream_t *stream,
    const uint8_t *pcm_data,
    size_t pcm_len,
    size_t *out_written
);

ZLAF_API size_t zlaf_audio_stream_available_write(const zlaf_audio_stream_t *stream);

/**
 * Frames still queued in the stream's lock-free SPSC ring (not yet consumed by the
 * device render thread), expressed in source/stream sample-rate frames.
 * Lock-free; safe to call from the UI thread.
 */
ZLAF_API uint64_t zlaf_audio_stream_get_queued_ring_frames(const zlaf_audio_stream_t *stream);

/**
 * Frames still inside the device/OS pipeline that have left the SPSC ring but are
 * not yet audible (WASAPI padding + stream latency, ALSA snd_pcm_delay, Pulse/PipeWire
 * pa_simple_get_latency), converted to source/stream sample-rate frames.
 * Value is published atomically from the realtime render thread; this query is lock-free.
 */
ZLAF_API uint64_t zlaf_audio_stream_get_buffered_output_frames(const zlaf_audio_stream_t *stream);

ZLAF_API int zlaf_audio_stream_set_paused(zlaf_audio_stream_t *stream, int paused);
ZLAF_API int zlaf_audio_stream_set_volume(zlaf_audio_stream_t *stream, float linear_gain);
ZLAF_API int zlaf_audio_stream_flush(zlaf_audio_stream_t *stream);
ZLAF_API int zlaf_audio_stream_get_state(const zlaf_audio_stream_t *stream, zlaf_audio_stream_state_t *out_state);
ZLAF_API void zlaf_audio_stream_close(zlaf_audio_stream_t *stream);

/**
 * Hands an audio output endpoint back to the desktop OS shared mixer after an exclusive
 * bit-perfect session finishes (explicit Stop, end of queue, disabling exclusive mode,
 * or application exit). Do NOT call between consecutive bit-perfect tracks.
 * Safe to pass NULL or an unknown/disconnected device ID (bounded, non-throwing).
 */
ZLAF_API void zlaf_audio_handback_shared_device(const char *device_hw_id);

/**
 * Queries whether an explicit audio output endpoint exposes true hardware-domain volume
 * attenuation (Windows WASAPI ENDPOINT_HARDWARE_SUPPORT_VOLUME or Linux ALSA hw:CARD=...
 * playback mixer control) without modifying PCM samples. Safe for NULL/unknown IDs.
 */
ZLAF_API int zlaf_audio_device_supports_hardware_volume(
    const char *device_hw_id,
    int *out_supported,
    char *detail_out,
    size_t detail_cap
);

/* 4. Native Optical CD TOC, DiscID, Hardware C2 Error Pointers & Multi-Pass Ripper */
enum {
    ZLAF_CD_READ_SECURE   = 0,
    ZLAF_CD_READ_FAST     = 1,
    ZLAF_CD_READ_PARANOID = 2
};

enum {
    ZLAF_CD_OUT_WAV   = 0,
    ZLAF_CD_OUT_7ZLAF = 1
};

enum {
    ZLAF_CD_STATUS_NO_MEDIA   = 0,
    ZLAF_CD_STATUS_PENDING    = 1,
    ZLAF_CD_STATUS_DISC_READY = 2
};

typedef struct {
    int32_t track_number;
    int32_t start_lba;
    int32_t end_lba;
    int32_t sectors;
    int32_t is_data;
    double  duration_sec;
} zlaf_cd_track_t;

typedef struct {
    char            device[128];
    int32_t         first_track;
    int32_t         last_track;
    int32_t         track_count;
    int32_t         audio_track_count;
    int32_t         audio_leadout_lba;
    int32_t         raw_leadout_lba;
    char            musicbrainz_disc_id[40];
    char            cddb_disc_id[16];
    char            ctdb_toc[1024];
    zlaf_cd_track_t tracks[99];
} zlaf_cd_toc_t;

typedef struct {
    int32_t  supported;
    uint8_t  byte1;
    uint8_t  byte9;
    uint16_t sector_stride;
    uint16_t c2_offset;
    char     mode_label[48];
    char     detail[256];
} zlaf_cd_c2_probe_t;

typedef struct {
    int32_t               read_mode;           /* ZLAF_CD_READ_SECURE (0), FAST (1), PARANOID (2) */
    int32_t               use_c2;              /* 1 = require SCSI 0xBE C2 (fail closed if unsupported); 0 = raw CDDA */
    int32_t               read_offset_samples; /* Drive read offset in stereo frames */
    int32_t               allow_concealment;   /* 0 = fail closed on unreadable sector; 1 = interpolate + disclose */
    int32_t               output_format;       /* ZLAF_CD_OUT_WAV (0) or ZLAF_CD_OUT_7ZLAF (1) */
    int32_t               overwrite;
    zlaf_encode_options_t encode_opts;         /* Used when output_format == ZLAF_CD_OUT_7ZLAF */
    volatile int         *cancel_flag;
    zlaf_progress_cb      progress_cb;
    void                 *progress_user_data;
} zlaf_cd_rip_options_t;

typedef struct {
    uint32_t            crc32;
    char                crc32_hex[16];
    char                pcm_sha256[65];
    int32_t             sectors_ripped;
    int32_t             total_sector_reads;
    int32_t             retries;
    int32_t             jitter_fixes;
    int32_t             consensus_fixes;
    int32_t             c2_flagged_sectors;
    int32_t             c2_stitched_sectors;
    int32_t             c2_unresolved_sectors;
    int32_t             concealed_sectors;
    int32_t             verified_clean;
    char                engine_label[96];
    char                disclosure[256];
    zlaf_encode_stats_t encode_stats;
} zlaf_cd_rip_result_t;

ZLAF_API int zlaf_cd_list_drives(
    char out_drives[][64],
    size_t max_drives,
    size_t *out_count
);

ZLAF_API int zlaf_cd_drive_status(
    const char *device,
    int32_t *out_status,
    char *err_out,
    size_t err_cap
);

ZLAF_API int zlaf_cd_tray_control(
    const char *device,
    int32_t eject_tray, /* 1 = eject/open tray, 0 = close/load motorized tray */
    char *err_out,
    size_t err_cap
);

ZLAF_API int zlaf_cd_compute_musicbrainz_discid(
    int32_t first_track,
    int32_t last_track,
    int32_t leadout_lba,
    const int32_t track_lbas_100[100], /* 1-indexed [1..99]; -1 for absent tracks */
    char out_disc_id[40]
);

ZLAF_API int zlaf_cd_build_toc_ids(zlaf_cd_toc_t *toc);

ZLAF_API int zlaf_cd_read_toc(
    const char *device,
    zlaf_cd_toc_t *out_toc,
    char *err_out,
    size_t err_cap
);

ZLAF_API int zlaf_cd_probe_c2(
    const char *device,
    int32_t test_lba,
    zlaf_cd_c2_probe_t *out_probe
);

ZLAF_API int zlaf_cd_assemble_sector_c2(
    const uint8_t *audio_passes, /* pass_count * 2352 bytes */
    const uint8_t *c2_passes,    /* pass_count * 294 bytes (MSB-first error bitmap) */
    size_t pass_count,
    uint8_t out_sector[ZLAF_CD_SECTOR_BYTES],
    int32_t *out_unresolved_bytes,
    int32_t *out_used_stitch
);

ZLAF_API int zlaf_cd_consensus_sector(
    const uint8_t *audio_passes, /* pass_count * 2352 bytes */
    size_t pass_count,
    uint8_t out_sector[ZLAF_CD_SECTOR_BYTES]
);

ZLAF_API int zlaf_cd_read_sectors_raw(
    const char *device,
    int32_t start_lba,
    int32_t sector_count,
    int32_t use_c2,
    uint8_t *out_pcm,         /* sector_count * 2352 bytes */
    uint8_t *out_c2_optional, /* optional: sector_count * 294 bytes when use_c2 != 0 */
    char *err_out,
    size_t err_cap
);

ZLAF_API int zlaf_cd_rip_track(
    const char *device,
    int32_t start_lba,
    int32_t end_lba,
    int32_t leadout_lba,
    const char *utf8_out_path,
    const zlaf_cd_rip_options_t *options,
    zlaf_cd_rip_result_t *out_result,
    char *err_out,
    size_t err_cap
);

/* 5. Native CUETools DB (CTDB) Whole-Disc CRC32 Verification & GF(2^16) Reed-Solomon Repair */
typedef struct {
    int32_t verified;          /* 1 if disc + all per-track CRC32s verified (directly or post-RS-repair), 0 otherwise */
    int32_t repaired;          /* 1 if GF(2^16) RS repair modified and verified staged WAVs, 0 otherwise */
    int32_t detected_offset;   /* Detected CTDB sample offset relative to ripped WAVs */
    int32_t fixed_samples;     /* Number of 16-bit words repaired when repaired == 1 */
    int32_t confidence;        /* Matching entry confidence */
    int32_t total_confidence;  /* Sum of confidence across matching TOC entries */
    char    disc_crc[16];      /* 8-char uppercase hex disc CRC32 + NUL */
    char    status[256];       /* Human-readable CTDB summary, e.g. "CTDB Verified (12/12, offset +6)" */
    char    detail[256];       /* Repair or failure detail message */
} zlaf_ctdb_result_t;

/* Returns ZLAF_OK when out_result->verified == 1 (direct or post-RS-repair),
 * ZLAF_ERR_VERIFY_FAILED when unverified/unrecoverable (with out_result populated),
 * or ZLAF_ERR_* on invalid arguments, I/O failure, or cancellation. */
ZLAF_API int zlaf_ctdb_verify_and_repair_disc(
    const char *ctdb_toc,
    const char *const *staged_wav_paths,
    const char *const *repaired_wav_paths, /* optional; NULL updates staged_wav_paths atomically in-place on repair */
    size_t track_count,
    const int32_t *track_start_lbas,       /* optional array[track_count]; may be NULL */
    const int32_t *bad_lbas,               /* optional C2/read-error disc LBAs; may be NULL */
    size_t bad_lba_count,
    int32_t read_offset_samples,
    int32_t fuzzy,
    zlaf_progress_cb progress_cb,
    void *progress_user,
    volatile int *cancel_flag,
    zlaf_ctdb_result_t *out_result
);

ZLAF_API int zlaf_ctdb_verify_and_repair_offline(
    const char *ctdb_xml,
    size_t ctdb_xml_len,
    const uint8_t *parity_bytes,
    size_t parity_len,
    const char *const *staged_wav_paths,
    const char *const *repaired_wav_paths,
    size_t track_count,
    const int32_t *track_start_lbas,
    const int32_t *bad_lbas,
    size_t bad_lba_count,
    int32_t read_offset_samples,
    zlaf_progress_cb progress_cb,
    void *progress_user,
    volatile int *cancel_flag,
    zlaf_ctdb_result_t *out_result
);

/* =========================================================================
 * Phase 3: Native C++23 In-Process Hardware Inventory (lfreist/hwinfo),
 *          Universal Audio Decoder, Scored V6 Encoder Benchmark, and
 *          TLS-Verified HTTPS / MusicBrainz Lookup Services
 * ========================================================================= */

/* 1. In-Process Hardware Inventory (MIT lfreist/hwinfo + OS fallback + CPUID ISA report) */
ZLAF_API int32_t zlaf_detect_hwi_logical_cpus(void);

ZLAF_API int zlaf_collect_system_info(
    char *report_out,
    size_t report_cap
);

/* 2. Universal Audio File Decoder & Any-Format -> .7ZLAF V6 Converter
 * Note: For sample_width == 1, out_decoded->pcm_data is normalized to signed int8_t [-128..127]
 * across all container formats (.7zlaf, .wav, and OS codecs). */
ZLAF_API int zlaf_decode_any_audio_file(
    const char *utf8_path,
    int32_t n_threads,
    volatile int *cancel_flag,
    zlaf_decoded_audio_t *out_decoded,
    char *err_out,
    size_t err_cap
);

ZLAF_API int zlaf_convert_any_audio_to_v5_file(
    const char *utf8_in_path,
    const char *utf8_out_7zlaf_path,
    int overwrite,
    const zlaf_encode_options_t *options,
    zlaf_encode_stats_t *out_stats,
    char *err_out,
    size_t err_cap
);

/* 3. Deterministic 1-10 V6 / Classic Encoder Benchmark (local only; never uploads) */
typedef struct {
    int32_t              passed;
    double               score;              /* Bounded [1.00, 10.00] rounded to 2 decimals; 0.0 if failed */
    double               score_unrounded;
    double               speed_subscore;     /* [0.0, 1.0] */
    double               compression_subscore; /* [0.0, 1.0] */
    double               throughput_mib_s;
    double               realtime_factor;
    double               compression_ratio;
    double               space_savings_pct;
    double               elapsed_sec;
    double               audio_duration_sec;
    uint32_t             sample_rate;
    uint16_t             channels;
    uint16_t             sample_width;
    uint64_t             num_frames;
    uint64_t             pcm_bytes;
    uint64_t             input_bytes;
    uint64_t             output_bytes;
    int32_t              lossless_verified;
    char                 pcm_sha256[65];
    char                 decoded_pcm_sha256[65];
    char                 backend_id[32];
    char                 backend_label[64];
    char                 effective_profile[16];
    zlaf_worker_budget_t budget;
    char                 input_source_label[256];
    char                 disclosure[512];
    char                 raw_log[4096];
    char                 error_message[256];
} zlaf_benchmark_result_t;

ZLAF_API int zlaf_compute_benchmark_score(
    uint64_t input_bytes,
    uint64_t output_bytes,
    uint64_t pcm_bytes,
    double elapsed_sec,
    int lossless_verified,
    double *out_score,
    double *out_score_unrounded,
    double *out_speed_subscore,
    double *out_compression_subscore,
    double *out_throughput_mib_s,
    double *out_compression_ratio
);

ZLAF_API int zlaf_run_encoder_benchmark(
    const char *optional_utf8_source_path, /* NULL or "" uses built-in 14.0 s stereo reference fixture */
    const char *backend,
    const char *classic_profile,
    double max_excerpt_sec,
    volatile int *cancel_flag,
    zlaf_progress_cb progress_cb,
    void *progress_user_data,
    zlaf_benchmark_result_t *out_result
);

/* 4. Strict TLS-Verified HTTPS Client & MusicBrainz DiscID / Cover Art Lookup */
typedef struct {
    int32_t found;
    char    release_id[64];
    char    release_group_id[64];
    char    album[512];
    char    artist[512];
    char    year[16];
    char    cover_art_url[512];
    int32_t track_count;
    char    track_titles[99][256];
} zlaf_musicbrainz_release_t;

/* Online metadata sanitizer / Lucene escape / deterministic ranking (#5) */
typedef struct {
    char title[512];
    char artist[512];
    char album[512];
    char featuring[256];
    int32_t wants_live; /* 1 when query/title hints request a live recording */
} zlaf_metadata_query_t;

typedef struct {
    const char *title;
    const char *artist;
    const char *album;
    int32_t duration_ms;              /* <0 if unknown */
    int32_t track_number;             /* <=0 if unknown */
    const char *release_status;       /* e.g. Official */
    const char *release_primary_type; /* Album, Single, Compilation, … */
    const char *secondary_types;      /* space-separated secondary types */
} zlaf_metadata_candidate_fields_t;

ZLAF_API const char *zlaf_studio_user_agent(void);
ZLAF_API int zlaf_metadata_sanitize_label(const char *raw_utf8, int treat_as_filename, char *out, size_t out_cap);
ZLAF_API int zlaf_metadata_lucene_escape(const char *plain_utf8, char *out, size_t out_cap);
ZLAF_API int zlaf_metadata_parse_search_query(
    const char *query_utf8,
    int is_album_entity,
    zlaf_metadata_query_t *out
);
ZLAF_API double zlaf_metadata_similarity(const char *a_utf8, const char *b_utf8);
ZLAF_API double zlaf_metadata_score_candidate(
    const zlaf_metadata_query_t *query,
    int32_t query_duration_ms,
    int32_t query_track_number,
    const zlaf_metadata_candidate_fields_t *candidate,
    int any_official_album_candidate
);

ZLAF_API int zlaf_https_get(
    const char *https_url,
    uint32_t timeout_ms,
    uint8_t **out_body,      /* Freed via zlaf_free_buffer */
    size_t *out_len,
    uint32_t *out_http_status,
    char *err_out,
    size_t err_cap
);

/** MusicBrainz / Cover Art Archive: 1100 ms spacing + HTTP 503 backoff (jittered 1.5 s / 3.0 s). */
ZLAF_API int zlaf_https_get_mb_caa(
    const char *https_url,
    uint32_t timeout_ms,
    uint8_t **out_body,
    size_t *out_len,
    uint32_t *out_http_status,
    char *err_out,
    size_t err_cap
);

/** HTTPS GET sending `Authorization: <authorization>` (e.g. "Discogs token=...") to `pinned_host`
    only. Redirects are refused so the credential never reaches another host, and the value is
    never echoed into err_out. Values containing control characters are rejected. */
ZLAF_API int zlaf_https_get_authorized(
    const char *https_url,
    const char *pinned_host,
    const char *authorization,
    uint32_t timeout_ms,
    uint8_t **out_body,      /* Freed via zlaf_free_buffer */
    size_t *out_len,
    uint32_t *out_http_status,
    char *err_out,
    size_t err_cap
);

ZLAF_API int zlaf_lookup_musicbrainz_discid(
    const char *disc_id,
    int32_t expected_track_count,
    zlaf_musicbrainz_release_t *out_release,
    char *err_out,
    size_t err_cap
);

/* 5. Sibling Folder Cover Artwork Discovery (cover/folder/front/album/artwork/thumb) */
ZLAF_API int zlaf_find_folder_artwork(
    const char *utf8_path_or_dir,
    uint8_t **out_artwork,   /* Freed via zlaf_free_buffer */
    size_t *out_artwork_len,
    char *source_out,
    size_t source_cap,
    char *mime_out,
    size_t mime_cap
);

#ifdef __cplusplus
}
#endif

#include "zlaf/zlaf_album.h"

#endif /* ZLAF_CORE_H */
