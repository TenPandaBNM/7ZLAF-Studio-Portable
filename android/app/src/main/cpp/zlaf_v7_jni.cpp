// SPDX-License-Identifier: MIT
// JNI bridge for MIT-licensed 7ZLAF\x07 (Cov-LPC-36) native decoder (API 26+).

#include "zlaf/zlaf_album.h"
#include "zlaf/zlaf_core.h"
#include "zlaf/zlaf_v7.h"
#include "zlaf_v7_codec.hpp"

#include <android/log.h>
#include <jni.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>

#define ZLAF_LOG_TAG "7zlaf_v7_jni"
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, ZLAF_LOG_TAG, __VA_ARGS__)

namespace {

/**
 * @brief Thread-local diagnostic string holding the most recent JNI failure on the calling thread.
 *
 * Cleared on successful open and queried via `NativeV7Bridge.nativeGetLastError()`.
 */
thread_local std::string g_last_error;

/**
 * @brief Records the calling thread's last native error message.
 * @param msg Nullable NUL-terminated UTF-8 message; `nullptr` clears the error string.
 */
void set_last_error(const char *msg) {
    g_last_error = msg ? msg : "";
}

/**
 * @brief Opaque heap-allocated session wrapper passed across JNI as a `jlong` handle.
 *
 * Thread safety & lifetime:
 * - Every JNI operation checks @ref closed (acquire) before locking @ref mtx to serialize access
 *   to @ref reader.
 * - `nativeClose` atomically exchanges @ref closed to `true`, closes @ref reader under @ref mtx,
 *   and deletes the `V7Handle` instance (callers in Kotlin enforce locking so no JNI call races
 *   with deletion).
 */
struct V7Handle {
    std::mutex mtx;
    zlaf_v7_reader_t *reader = nullptr;
    std::atomic<bool> closed{false};

    /** @brief Closes any still-open native reader on destruction as a safety fallback. */
    ~V7Handle() {
        if (reader) {
            zlaf_v7_close(reader);
            reader = nullptr;
        }
    }
};

/**
 * @brief Converts an opaque JNI `jlong` handle back to a `V7Handle*` (`0` maps to `nullptr`).
 */
V7Handle *as_handle(jlong raw) noexcept {
    if (raw == 0) return nullptr;
    return reinterpret_cast<V7Handle *>(static_cast<uintptr_t>(raw));
}

/**
 * @brief Allocates a JNI `jstring` from a nullable UTF-8 C string (returning `""` for `nullptr`).
 */
jstring to_jstring(JNIEnv *env, const char *utf8) {
    return env->NewStringUTF(utf8 ? utf8 : "");
}

/**
 * @brief Copies up to `cap - 1` bytes of @p src into @p dst and always NUL-terminates when `cap > 0`.
 */
void copy_cstr_buf(char *dst, size_t cap, const char *src) {
    if (!dst || cap == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    const size_t n = std::min(cap - 1, std::strlen(src));
    if (n > 0) std::memcpy(dst, src, n);
    dst[n] = '\0';
}

/**
 * @brief Reads an unaligned 32-bit unsigned big-endian integer from @p p.
 */
uint32_t read_be32(const uint8_t *p) noexcept {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}

} // namespace

// =========================================================================
// Minimal V6/image stubs required by shared src/zlaf_decoder.cpp &
// src/zlaf_v7_container.cpp without pulling desktop-only modules.
// V5 and V6 decoding on Android remain pure Kotlin in SevenZlafDecoder.kt.
// =========================================================================
extern "C" {

/**
 * @brief Desktop `hwinfo` CPU-detection stub for Android builds.
 * @return Always `0`, instructing `budget.cpp` to fall back to OS logical CPU count.
 */
ZLAF_API int32_t zlaf_detect_hwi_logical_cpus(void) {
    // hwinfo is desktop-only; return 0 so budget.cpp falls back to OS CPU count.
    return 0;
}

/**
 * @brief Computes standard IEEE 802.3 CRC-32 (reflected polynomial `0xEDB88320`).
 * @param data Pointer to input bytes (may be `nullptr` when @p len is `0`).
 * @param len Number of bytes to checksum.
 * @return 32-bit CRC checksum, or `0` for null/empty input.
 */
ZLAF_API uint32_t zlaf_crc32_ieee(const uint8_t *data, size_t len) {
    if (!data || len == 0) return 0u;
    static const struct Crc32Table {
        uint32_t v[256];
        Crc32Table() {
            for (uint32_t i = 0; i < 256; ++i) {
                uint32_t c = i;
                for (int b = 0; b < 8; ++b) {
                    c = (c & 1u) ? (0xEDB88320u ^ (c >> 1u)) : (c >> 1u);
                }
                v[i] = c;
            }
        }
    } tbl;
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        c = tbl.v[(c ^ data[i]) & 0xFFu] ^ (c >> 8u);
    }
    return c ^ 0xFFFFFFFFu;
}

/**
 * @brief Stub for v6 album probing; v6 containers are decoded in Kotlin on Android.
 * @return Always `ZLAF_ERR_UNSUPPORTED` after zeroing @p out_probe and populating @p err_out.
 */
ZLAF_API int zlaf_album_probe_buffer(
    const uint8_t *,
    size_t,
    zlaf_album_probe_t *out_probe,
    char *err_out,
    size_t err_cap
) {
    if (out_probe) std::memset(out_probe, 0, sizeof(*out_probe));
    copy_cstr_buf(err_out, err_cap, "7ZLAF v6 is handled by Kotlin decoder on Android");
    return ZLAF_ERR_UNSUPPORTED;
}

/**
 * @brief Stub for releasing v6 probe structs; zeros @p probe if non-null.
 */
ZLAF_API void zlaf_album_free_probe(zlaf_album_probe_t *probe) {
    if (probe) std::memset(probe, 0, sizeof(*probe));
}

/**
 * @brief Stub for v6 chunk decoding; v6 chunks are decoded in Kotlin (`ZckV6ChunkDecoder.kt`).
 * @return Always `ZLAF_ERR_UNSUPPORTED` with `@p out_pcm` cleared to `nullptr`.
 */
ZLAF_API int zlaf_v6_chunk_decode(
    const uint8_t *,
    size_t,
    uint32_t *,
    uint8_t *,
    uint8_t *,
    uint8_t **out_pcm,
    size_t *out_pcm_len
) {
    if (out_pcm) *out_pcm = nullptr;
    if (out_pcm_len) *out_pcm_len = 0;
    return ZLAF_ERR_UNSUPPORTED;
}

/**
 * @brief Sniffs MIME type (and dimensions for PNG) from embedded artwork bytes.
 *
 * Recognizes PNG (extracting IHDR width/height from bytes 16..23), JPEG, RIFF/WEBP, and GIF87a/GIF89a.
 *
 * @param data Encoded image buffer (at least 12 bytes required).
 * @param len Buffer length in bytes.
 * @param mime_out Optional output buffer receiving the NUL-terminated MIME string.
 * @param mime_cap Capacity of @p mime_out in bytes.
 * @param out_width Optional output receiving pixel width (populated for PNG; `0` otherwise).
 * @param out_height Optional output receiving pixel height (populated for PNG; `0` otherwise).
 * @return `ZLAF_OK` on recognized format, `ZLAF_ERR_INVALID_ARG` if null/short, or `ZLAF_ERR_UNSUPPORTED`.
 */
ZLAF_API int zlaf_sniff_image_info(
    const uint8_t *data,
    size_t len,
    char *mime_out,
    size_t mime_cap,
    uint32_t *out_width,
    uint32_t *out_height
) {
    if (mime_out && mime_cap > 0) mime_out[0] = '\0';
    if (out_width) *out_width = 0;
    if (out_height) *out_height = 0;
    if (!data || len < 12) return ZLAF_ERR_INVALID_ARG;

    // PNG
    static constexpr uint8_t kPngMagic[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (len >= 24 && std::memcmp(data, kPngMagic, 8) == 0) {
        copy_cstr_buf(mime_out, mime_cap, "image/png");
        if (out_width) *out_width = read_be32(data + 16);
        if (out_height) *out_height = read_be32(data + 20);
        return ZLAF_OK;
    }
    // JPEG
    if (data[0] == 0xFF && data[1] == 0xD8 && data[2] == 0xFF) {
        copy_cstr_buf(mime_out, mime_cap, "image/jpeg");
        return ZLAF_OK;
    }
    // WebP
    if (std::memcmp(data, "RIFF", 4) == 0 && std::memcmp(data + 8, "WEBP", 4) == 0) {
        copy_cstr_buf(mime_out, mime_cap, "image/webp");
        return ZLAF_OK;
    }
    // GIF
    if (std::memcmp(data, "GIF87a", 6) == 0 || std::memcmp(data, "GIF89a", 6) == 0) {
        copy_cstr_buf(mime_out, mime_cap, "image/gif");
        return ZLAF_OK;
    }
    return ZLAF_ERR_UNSUPPORTED;
}

} // extern "C"

// =========================================================================
// JNI Exports for com.github.tenpandabnm.zlafplayer.decoder.NativeV7Bridge
// =========================================================================
extern "C" {

/**
 * @brief JNI entry point returning the active SIMD ISA string reported by `zlaf_v7_simd_isa()`.
 * @return Java `String` (falls back to `"scalar"` if an unexpected C++ exception occurs).
 */
JNIEXPORT jstring JNICALL
Java_com_github_tenpandabnm_zlafplayer_decoder_NativeV7Bridge_nativeGetSimdIsa(
    JNIEnv *env,
    jclass
) {
    try {
        return to_jstring(env, zlaf_v7_simd_isa());
    } catch (...) {
        return to_jstring(env, "scalar");
    }
}

/**
 * @brief JNI entry point returning the calling thread's last error message from @ref g_last_error.
 */
JNIEXPORT jstring JNICALL
Java_com_github_tenpandabnm_zlafplayer_decoder_NativeV7Bridge_nativeGetLastError(
    JNIEnv *env,
    jclass
) {
    try {
        return to_jstring(env, g_last_error.c_str());
    } catch (...) {
        return to_jstring(env, "");
    }
}

/**
 * @brief JNI entry point opening a 7ZLAF v7 container from a POSIX file descriptor.
 *
 * Duplicates @p fd inside `zlaf_v7_open_fd` (caller retains fd ownership) and clamps @p maxWorkers
 * to `[1, 4]`. On failure, stores diagnostics in @ref g_last_error and returns `0`.
 *
 * @param fd Readable POSIX file descriptor (`>= 0`).
 * @param offset Byte offset where the container starts (`>= 0`).
 * @param length Container length in bytes, or `<= 0` to read through EOF.
 * @param maxWorkers Requested decoder worker thread count (clamped to `1..4`).
 * @return Opaque `V7Handle*` cast to `jlong` (caller must release via `nativeClose`), or `0` on failure.
 */
JNIEXPORT jlong JNICALL
Java_com_github_tenpandabnm_zlafplayer_decoder_NativeV7Bridge_nativeOpenFd(
    JNIEnv *,
    jclass,
    jint fd,
    jlong offset,
    jlong length,
    jint maxWorkers
) {
    try {
        if (fd < 0 || offset < 0) {
            set_last_error("Invalid file descriptor or offset");
            return 0;
        }
        const int32_t workers = std::clamp<int32_t>(maxWorkers, 1, 4);
        const uint64_t len = (length > 0) ? static_cast<uint64_t>(length) : 0ULL;
        char err[256]{};
        zlaf_v7_reader_t *reader = nullptr;
        const int rc = zlaf_v7_open_fd(
            static_cast<int>(fd),
            static_cast<uint64_t>(offset),
            len,
            workers,
            &reader,
            err,
            sizeof(err)
        );
        if (rc != ZLAF_OK || !reader) {
            set_last_error(err[0] ? err : "zlaf_v7_open_fd failed");
            LOGE("open_fd failed rc=%d err=%s", rc, g_last_error.c_str());
            return 0;
        }
        auto *h = new V7Handle();
        h->reader = reader;
        set_last_error("");
        return static_cast<jlong>(reinterpret_cast<uintptr_t>(h));
    } catch (const std::exception &e) {
        set_last_error(e.what());
        LOGE("open_fd exception: %s", e.what());
        return 0;
    } catch (...) {
        set_last_error("Unknown native error in nativeOpenFd");
        return 0;
    }
}

/**
 * @brief JNI entry point returning an 11-element `jlongArray` of container probe metadata.
 *
 * Layout: `[version, flags, is_album, sample_rate, channels, bit_depth, total_samples,
 * chunk_count, chunk_duration_ms, track_count, artwork_count]`.
 *
 * @param handleRaw Opaque `V7Handle*` from `nativeOpenFd`.
 * @return New `jlongArray` of length 11, or `nullptr` if the handle is invalid/closed or probe fails.
 */
JNIEXPORT jlongArray JNICALL
Java_com_github_tenpandabnm_zlafplayer_decoder_NativeV7Bridge_nativeGetProbeInfo(
    JNIEnv *env,
    jclass,
    jlong handleRaw
) {
    try {
        V7Handle *h = as_handle(handleRaw);
        if (!h || h->closed.load(std::memory_order_acquire)) return nullptr;
        std::lock_guard<std::mutex> lk(h->mtx);
        if (!h->reader) return nullptr;
        zlaf_v7_probe_t probe{};
        if (zlaf_v7_reader_get_probe(h->reader, &probe) != ZLAF_OK) return nullptr;
        // NOTE: probe.manifest_json is reader-owned; do NOT call zlaf_v7_free_probe(&probe).
        jlong vals[11]{
            static_cast<jlong>(probe.version),
            static_cast<jlong>(probe.flags),
            static_cast<jlong>(probe.is_album),
            static_cast<jlong>(probe.sample_rate),
            static_cast<jlong>(probe.channels),
            static_cast<jlong>(probe.bit_depth),
            static_cast<jlong>(probe.total_samples),
            static_cast<jlong>(probe.chunk_count),
            static_cast<jlong>(probe.chunk_duration_ms),
            static_cast<jlong>(probe.track_count),
            static_cast<jlong>(probe.artwork_count),
        };
        jlongArray out = env->NewLongArray(11);
        if (!out) return nullptr;
        env->SetLongArrayRegion(out, 0, 11, vals);
        return out;
    } catch (...) {
        return nullptr;
    }
}

/**
 * @brief JNI entry point returning a copy of the container's UTF-8 album manifest JSON string.
 * @param handleRaw Opaque `V7Handle*` from `nativeOpenFd`.
 * @return Java `String` (empty if absent), or `nullptr` if the handle is invalid/closed.
 */
JNIEXPORT jstring JNICALL
Java_com_github_tenpandabnm_zlafplayer_decoder_NativeV7Bridge_nativeGetManifestJson(
    JNIEnv *env,
    jclass,
    jlong handleRaw
) {
    try {
        V7Handle *h = as_handle(handleRaw);
        if (!h || h->closed.load(std::memory_order_acquire)) return nullptr;
        std::lock_guard<std::mutex> lk(h->mtx);
        if (!h->reader) return nullptr;
        zlaf_v7_probe_t probe{};
        if (zlaf_v7_reader_get_probe(h->reader, &probe) != ZLAF_OK) return nullptr;
        // NOTE: probe.manifest_json is reader-owned; copy into Java String without freeing.
        return to_jstring(env, probe.manifest_json);
    } catch (...) {
        return nullptr;
    }
}

/**
 * @brief JNI entry point returning a 6-element `jlongArray` of numeric metadata for a single track.
 *
 * Layout: `[index, start_sample, end_sample, sample_rate, channels, bit_depth]`.
 *
 * @param handleRaw Opaque `V7Handle*` from `nativeOpenFd`.
 * @param trackIndex 0-based track index.
 * @return New `jlongArray` of length 6, or `nullptr` if invalid/closed or out of range.
 */
JNIEXPORT jlongArray JNICALL
Java_com_github_tenpandabnm_zlafplayer_decoder_NativeV7Bridge_nativeGetTrackInfo(
    JNIEnv *env,
    jclass,
    jlong handleRaw,
    jint trackIndex
) {
    try {
        V7Handle *h = as_handle(handleRaw);
        if (!h || h->closed.load(std::memory_order_acquire) || trackIndex < 0) return nullptr;
        std::lock_guard<std::mutex> lk(h->mtx);
        if (!h->reader) return nullptr;
        const zlaf_album_track_info_t *tracks = nullptr;
        uint32_t count = 0;
        if (zlaf_v7_reader_get_tracks(h->reader, &tracks, &count) != ZLAF_OK || !tracks) return nullptr;
        const auto idx = static_cast<uint32_t>(trackIndex);
        if (idx >= count) return nullptr;
        const auto &t = tracks[idx];
        jlong vals[6]{
            static_cast<jlong>(t.index),
            static_cast<jlong>(t.start_sample),
            static_cast<jlong>(t.end_sample),
            static_cast<jlong>(t.sample_rate),
            static_cast<jlong>(t.channels),
            static_cast<jlong>(t.bit_depth),
        };
        jlongArray out = env->NewLongArray(6);
        if (!out) return nullptr;
        env->SetLongArrayRegion(out, 0, 6, vals);
        return out;
    } catch (...) {
        return nullptr;
    }
}

/**
 * @brief JNI entry point returning a 4-element `String[]` (`[title, artist, isrc, art_id]`) for a track.
 * @param handleRaw Opaque `V7Handle*` from `nativeOpenFd`.
 * @param trackIndex 0-based track index.
 * @return New `String[4]`, or `nullptr` if invalid/closed or out of range.
 */
JNIEXPORT jobjectArray JNICALL
Java_com_github_tenpandabnm_zlafplayer_decoder_NativeV7Bridge_nativeGetTrackStrings(
    JNIEnv *env,
    jclass,
    jlong handleRaw,
    jint trackIndex
) {
    try {
        V7Handle *h = as_handle(handleRaw);
        if (!h || h->closed.load(std::memory_order_acquire) || trackIndex < 0) return nullptr;
        std::lock_guard<std::mutex> lk(h->mtx);
        if (!h->reader) return nullptr;
        const zlaf_album_track_info_t *tracks = nullptr;
        uint32_t count = 0;
        if (zlaf_v7_reader_get_tracks(h->reader, &tracks, &count) != ZLAF_OK || !tracks) return nullptr;
        const auto idx = static_cast<uint32_t>(trackIndex);
        if (idx >= count) return nullptr;
        const auto &t = tracks[idx];
        jclass strClass = env->FindClass("java/lang/String");
        if (!strClass) return nullptr;
        jobjectArray out = env->NewObjectArray(4, strClass, nullptr);
        if (!out) return nullptr;
        env->SetObjectArrayElement(out, 0, to_jstring(env, t.title));
        env->SetObjectArrayElement(out, 1, to_jstring(env, t.artist));
        env->SetObjectArrayElement(out, 2, to_jstring(env, t.isrc));
        env->SetObjectArrayElement(out, 3, to_jstring(env, t.art_id));
        return out;
    } catch (...) {
        return nullptr;
    }
}

/**
 * @brief JNI entry point returning all embedded artwork ID strings in container order.
 * @param handleRaw Opaque `V7Handle*` from `nativeOpenFd`.
 * @return New `String[]` of artwork IDs, or `nullptr` if invalid/closed or query fails.
 */
JNIEXPORT jobjectArray JNICALL
Java_com_github_tenpandabnm_zlafplayer_decoder_NativeV7Bridge_nativeGetArtworkIds(
    JNIEnv *env,
    jclass,
    jlong handleRaw
) {
    try {
        V7Handle *h = as_handle(handleRaw);
        if (!h || h->closed.load(std::memory_order_acquire)) return nullptr;
        std::lock_guard<std::mutex> lk(h->mtx);
        if (!h->reader) return nullptr;
        const zlaf_album_artwork_info_t *arts = nullptr;
        uint32_t count = 0;
        if (zlaf_v7_reader_get_artworks(h->reader, &arts, &count) != ZLAF_OK) return nullptr;
        jclass strClass = env->FindClass("java/lang/String");
        if (!strClass) return nullptr;
        jobjectArray out = env->NewObjectArray(static_cast<jsize>(count), strClass, nullptr);
        if (!out) return nullptr;
        for (uint32_t i = 0; i < count; ++i) {
            env->SetObjectArrayElement(out, static_cast<jsize>(i), to_jstring(env, arts[i].id));
        }
        return out;
    } catch (...) {
        return nullptr;
    }
}

/**
 * @brief JNI entry point extracting raw encoded artwork bytes for @p artIdJava into a new `jbyteArray`.
 *
 * Frees the native buffer returned by `zlaf_v7_reader_extract_artwork` via `zlaf_free_buffer`
 * before returning to Java.
 *
 * @param handleRaw Opaque `V7Handle*` from `nativeOpenFd`.
 * @param artIdJava Non-null artwork identifier string.
 * @return Newly allocated `jbyteArray` containing the image payload, or `nullptr` if not found/error.
 */
JNIEXPORT jbyteArray JNICALL
Java_com_github_tenpandabnm_zlafplayer_decoder_NativeV7Bridge_nativeExtractArtwork(
    JNIEnv *env,
    jclass,
    jlong handleRaw,
    jstring artIdJava
) {
    try {
        V7Handle *h = as_handle(handleRaw);
        if (!h || h->closed.load(std::memory_order_acquire) || !artIdJava) return nullptr;
        const char *artId = env->GetStringUTFChars(artIdJava, nullptr);
        if (!artId) return nullptr;
        std::string id(artId);
        env->ReleaseStringUTFChars(artIdJava, artId);

        std::lock_guard<std::mutex> lk(h->mtx);
        if (!h->reader) return nullptr;
        uint8_t *bytes = nullptr;
        size_t len = 0;
        char mime[64]{};
        const int rc = zlaf_v7_reader_extract_artwork(h->reader, id.c_str(), &bytes, &len, mime, sizeof(mime));
        if (rc != ZLAF_OK || !bytes || len == 0) {
            if (bytes) zlaf_free_buffer(bytes);
            return nullptr;
        }
        jbyteArray out = env->NewByteArray(static_cast<jsize>(len));
        if (out) {
            env->SetByteArrayRegion(out, 0, static_cast<jsize>(len), reinterpret_cast<const jbyte *>(bytes));
        }
        zlaf_free_buffer(bytes);
        return out;
    } catch (...) {
        return nullptr;
    }
}

/**
 * @brief JNI entry point seeking the native v7 reader to a 0-based sample frame index.
 * @param handleRaw Opaque `V7Handle*` from `nativeOpenFd`.
 * @param sampleIndex Target non-negative sample frame offset.
 * @return `ZLAF_OK` (`0`) on success, or a negative `ZLAF_ERR_*` status code.
 */
JNIEXPORT jint JNICALL
Java_com_github_tenpandabnm_zlafplayer_decoder_NativeV7Bridge_nativeSeek(
    JNIEnv *,
    jclass,
    jlong handleRaw,
    jlong sampleIndex
) {
    try {
        V7Handle *h = as_handle(handleRaw);
        if (!h || h->closed.load(std::memory_order_acquire)) return ZLAF_ERR_INVALID_ARG;
        if (sampleIndex < 0) return ZLAF_ERR_INVALID_ARG;
        std::lock_guard<std::mutex> lk(h->mtx);
        if (!h->reader) return ZLAF_ERR_INVALID_ARG;
        return zlaf_v7_reader_seek(h->reader, static_cast<uint64_t>(sampleIndex));
    } catch (...) {
        return ZLAF_ERR_CORRUPT;
    }
}

/**
 * @brief JNI entry point returning `[sample_rate, channels, bit_depth]` at the current read position.
 * @param handleRaw Opaque `V7Handle*` from `nativeOpenFd`.
 * @return New `jintArray` of length 3, or `nullptr` if invalid/closed or query fails.
 */
JNIEXPORT jintArray JNICALL
Java_com_github_tenpandabnm_zlafplayer_decoder_NativeV7Bridge_nativeCurrentFormat(
    JNIEnv *env,
    jclass,
    jlong handleRaw
) {
    try {
        V7Handle *h = as_handle(handleRaw);
        if (!h || h->closed.load(std::memory_order_acquire)) return nullptr;
        std::lock_guard<std::mutex> lk(h->mtx);
        if (!h->reader) return nullptr;
        uint32_t sr = 0;
        uint16_t ch = 0;
        uint16_t bd = 0;
        if (zlaf_v7_reader_current_format(h->reader, &sr, &ch, &bd) != ZLAF_OK) return nullptr;
        jint vals[3]{static_cast<jint>(sr), static_cast<jint>(ch), static_cast<jint>(bd)};
        jintArray out = env->NewIntArray(3);
        if (!out) return nullptr;
        env->SetIntArrayRegion(out, 0, 3, vals);
        return out;
    } catch (...) {
        return nullptr;
    }
}

/**
 * @brief JNI entry point decoding interleaved little-endian PCM frames directly into a `ByteBuffer`.
 *
 * Clamps @p maxFrames to the number of whole frames that fit in @p directOut's direct capacity
 * based on `zlaf_v7_reader_current_format`. Updates @ref g_last_error on read or exception failure.
 *
 * @param handleRaw Opaque `V7Handle*` from `nativeOpenFd`.
 * @param directOut Direct `java.nio.ByteBuffer` receiving interleaved PCM bytes starting at offset 0.
 * @param maxFrames Maximum number of frames requested (`<= 0` returns `0`).
 * @return Number of frames read (`>= 0`, `0` on EOF), or a negative `ZLAF_ERR_*` code.
 */
JNIEXPORT jint JNICALL
Java_com_github_tenpandabnm_zlafplayer_decoder_NativeV7Bridge_nativeReadInto(
    JNIEnv *env,
    jclass,
    jlong handleRaw,
    jobject directOut,
    jint maxFrames
) {
    try {
        V7Handle *h = as_handle(handleRaw);
        if (!h || h->closed.load(std::memory_order_acquire)) return ZLAF_ERR_INVALID_ARG;
        if (!directOut || maxFrames <= 0) return 0;
        void *ptr = env->GetDirectBufferAddress(directOut);
        const jlong cap = env->GetDirectBufferCapacity(directOut);
        if (!ptr || cap <= 0) return ZLAF_ERR_INVALID_ARG;

        std::lock_guard<std::mutex> lk(h->mtx);
        if (!h->reader) return ZLAF_ERR_INVALID_ARG;

        uint32_t sr = 0;
        uint16_t ch = 0;
        uint16_t bd = 0;
        if (zlaf_v7_reader_current_format(h->reader, &sr, &ch, &bd) != ZLAF_OK) return ZLAF_ERR_CORRUPT;
        const size_t frameBytes = static_cast<size_t>(ch) * static_cast<size_t>(bd / 8u);
        if (frameBytes == 0) return ZLAF_ERR_CORRUPT;
        const uint64_t capFrames = static_cast<uint64_t>(cap) / static_cast<uint64_t>(frameBytes);
        if (capFrames == 0) return ZLAF_ERR_INVALID_ARG;
        const uint32_t wantFrames = static_cast<uint32_t>(std::min<uint64_t>(static_cast<uint64_t>(maxFrames), capFrames));

        uint32_t framesRead = 0;
        const int rc = zlaf_v7_reader_read(
            h->reader,
            static_cast<uint8_t *>(ptr),
            wantFrames,
            &framesRead
        );
        if (rc != ZLAF_OK) {
            set_last_error("zlaf_v7_reader_read failed");
            return rc;
        }
        return static_cast<jint>(framesRead);
    } catch (const std::exception &e) {
        set_last_error(e.what());
        return ZLAF_ERR_CORRUPT;
    } catch (...) {
        set_last_error("Unknown native error in nativeReadInto");
        return ZLAF_ERR_CORRUPT;
    }
}

/**
 * @brief JNI entry point closing the underlying `zlaf_v7_reader_t` and deleting the `V7Handle`.
 *
 * Uses an atomic exchange on `V7Handle::closed` and locks `V7Handle::mtx` before closing the
 * reader; never allows C++ exceptions to cross the JNI boundary.
 *
 * @param handleRaw Opaque `V7Handle*` from `nativeOpenFd` (`0` is a no-op).
 */
JNIEXPORT void JNICALL
Java_com_github_tenpandabnm_zlafplayer_decoder_NativeV7Bridge_nativeClose(
    JNIEnv *,
    jclass,
    jlong handleRaw
) {
    try {
        V7Handle *h = as_handle(handleRaw);
        if (!h) return;
        if (!h->closed.exchange(true, std::memory_order_acq_rel)) {
            std::lock_guard<std::mutex> lk(h->mtx);
            if (h->reader) {
                zlaf_v7_close(h->reader);
                h->reader = nullptr;
            }
        }
        delete h;
    } catch (...) {
        // Never allow C++ exceptions across JNI boundary.
    }
}

} // extern "C"
