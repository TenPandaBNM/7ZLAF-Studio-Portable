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

/* Mandatory exact V6 labels (per repository AI RULES) */
#define ZLAF_LABEL_V6_STANDARD        "V6 - Standard (8 Threads mode)"
#define ZLAF_LABEL_V6_POTATO          "V6 - Potato (1 Thread Mode)"
#define ZLAF_LABEL_V6_HIGH            "V6 - High (1/2 CPU Mode)"
#define ZLAF_LABEL_V6_EXPERIMENTAL    "V6 - Experimental (ALL THE THREADS)"
#define ZLAF_LABEL_CLASSIC            "Standard v5 (multi-core)"

typedef void (*zlaf_progress_cb)(const char *message, void *user_data);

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
} zlaf_probe_info_t;

typedef struct {
    zlaf_probe_info_t info;
    uint8_t          *pcm_data; /* Interleaved LE integer PCM; freed via zlaf_free_decoded_audio */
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
    zlaf_progress_cb progress_cb;
    void            *progress_user_data;
} zlaf_encode_options_t;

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

ZLAF_API int zlaf_decode_to_pcm_buffer(
    const uint8_t *data,
    size_t len,
    int32_t n_threads,
    volatile int *cancel_flag,
    zlaf_decoded_audio_t *out_decoded
);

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

/* .7ZLAF v5 / V6 Multi-Threaded Lossless Native Encoder (with mandatory SHA-256 verification) */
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

#ifdef __cplusplus
}
#endif

#endif /* ZLAF_CORE_H */
