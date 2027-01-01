// SPDX-License-Identifier: MIT
package com.github.tenpandabnm.zlafplayer.decoder

import android.os.ParcelFileDescriptor
import java.io.Closeable
import java.nio.Buffer
import java.nio.ByteBuffer
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.locks.ReentrantLock
import kotlin.concurrent.withLock

/**
 * Clean MIT-licensed JNI bridge to the isolated MPL-2.0 `libzlaf_symphonia_jni.so` library.
 *
 * Contains zero MPL-2.0 code; communicates strictly across the JNI ABI boundary.
 * All `ByteBuffer` cursor calls are explicitly cast to [java.nio.Buffer] for Android 8.0
 * (API 26) ART bytecode compatibility.
 */
object SymphoniaJniBridge {
    /** Native shared library name loaded via `System.loadLibrary` (`libzlaf_symphonia_jni.so`). */
    const val LIBRARY_NAME = "zlaf_symphonia_jni"

    /** Android `AudioFormat.ENCODING_PCM_16BIT` output encoding (signed 16-bit LE PCM). */
    const val ENCODING_PCM_16BIT = 2

    /** Android `AudioFormat.ENCODING_PCM_FLOAT` output encoding (32-bit IEEE float LE PCM). */
    const val ENCODING_PCM_FLOAT = 4

    /** Native error code indicating a null, invalid, or already-closed session handle. */
    const val ERR_INVALID_HANDLE = -1

    /** Native error code indicating an out-of-range argument or invalid buffer parameter. */
    const val ERR_INVALID_ARG = -2

    /** Native error code indicating an underlying codec decode or I/O failure. */
    const val ERR_DECODE_OR_IO = -3

    /** Native error code indicating a failed or unsupported stream seek. */
    const val ERR_SEEK = -4

    /** Native error code returned when a Rust panic is caught at the FFI boundary. */
    const val ERR_PANIC = -5

    private val loadAttempted = AtomicBoolean(false)
    @Volatile
    private var loaded: Boolean = false

    /**
     * Attempts to load `libzlaf_symphonia_jni.so` once per process.
     * Safe on JVM unit tests or builds without native libraries.
     *
     * @return `true` if the native library is loaded, `false` otherwise.
     */
    @JvmStatic
    fun tryLoad(): Boolean {
        if (loadAttempted.compareAndSet(false, true)) {
            loaded = try {
                System.loadLibrary(LIBRARY_NAME)
                true
            } catch (_: UnsatisfiedLinkError) {
                false
            } catch (_: SecurityException) {
                false
            }
        }
        return loaded
    }

    /**
     * Returns whether `libzlaf_symphonia_jni.so` has been successfully loaded.
     *
     * Does not attempt loading; call [tryLoad] first.
     */
    @JvmStatic
    fun isLoaded(): Boolean = loaded

    /**
     * Metadata returned for an opened audio stream.
     *
     * @property sampleRate Sample rate in Hz (e.g. 44100, 48000, 96000).
     * @property channels Interleaved channel count.
     * @property bitsPerSample Decoded source bit depth.
     * @property totalFrames Total frame count when known, or `-1L` if unknown.
     * @property encodingType [ENCODING_PCM_16BIT] (`2`) for <=16-bit, [ENCODING_PCM_FLOAT] (`4`) for >16-bit.
     */
    data class StreamInfo(
        val sampleRate: Int,
        val channels: Int,
        val bitsPerSample: Int,
        val totalFrames: Long,
        val encodingType: Int,
    ) {
        /** Bytes per output PCM sample (`4` for [ENCODING_PCM_FLOAT], `2` for [ENCODING_PCM_16BIT]). */
        val bytesPerSample: Int
            get() = if (encodingType == ENCODING_PCM_FLOAT) 4 else 2

        /** Bytes per interleaved multi-channel PCM frame. */
        val bytesPerFrame: Int
            get() = channels.coerceAtLeast(1) * bytesPerSample
    }

    /**
     * Internal adapter enabling deterministic JVM unit testing of [Session] without loading `.so`.
     */
    internal interface NativeApi {
        /** Opens a native decoder on duplicated POSIX [fd] starting at [offset]/[length]; returns `0L` on failure. */
        fun openFd(fd: Int, offset: Long, length: Long, mimeHint: String?): Long

        /** Returns `[sampleRate, channels, bitsPerSample, totalFrames, encodingType]` for [handle], or `null`. */
        fun getStreamInfo(handle: Long): LongArray?

        /** Returns the probed Symphonia codec name for [handle], or `null`. */
        fun getCodecName(handle: Long): String?

        /** Decodes up to [maxBytes] interleaved LE PCM bytes into [directOut]; returns bytes written, `0` on EOF, or negative `ERR_*`. */
        fun decodeInto(handle: Long, directOut: ByteBuffer, maxBytes: Int): Int

        /** Seeks [handle] to [targetFrame]; returns actual frame position (`>= 0`) or negative `ERR_*`. */
        fun seekFrame(handle: Long, targetFrame: Long): Long

        /** Destroys and frees the native decoder associated with [handle]. */
        fun close(handle: Long)
    }

    private val jniApi: NativeApi = object : NativeApi {
        override fun openFd(fd: Int, offset: Long, length: Long, mimeHint: String?): Long =
            nativeOpenFd(fd, offset, length, mimeHint)

        override fun getStreamInfo(handle: Long): LongArray? =
            nativeGetStreamInfo(handle)

        override fun getCodecName(handle: Long): String? =
            nativeGetCodecName(handle)

        override fun decodeInto(handle: Long, directOut: ByteBuffer, maxBytes: Int): Int =
            nativeDecodeInto(handle, directOut, maxBytes)

        override fun seekFrame(handle: Long, targetFrame: Long): Long =
            nativeSeekFrame(handle, targetFrame)

        override fun close(handle: Long) {
            nativeClose(handle)
        }
    }

    /** JNI entry point opening a Symphonia stream from duplicated POSIX [fd]; returns opaque handle or `0L`. */
    @JvmStatic
    private external fun nativeOpenFd(fd: Int, offset: Long, length: Long, mimeHint: String?): Long

    /** JNI entry point returning `[sampleRate, channels, bitsPerSample, totalFrames, encodingType]` or `null`. */
    @JvmStatic
    private external fun nativeGetStreamInfo(handle: Long): LongArray?

    /** JNI entry point returning the probed Symphonia codec identifier string, or `null`. */
    @JvmStatic
    private external fun nativeGetCodecName(handle: Long): String?

    /** JNI entry point decoding up to [maxBytes] interleaved LE PCM bytes into [directOut]. */
    @JvmStatic
    private external fun nativeDecodeInto(handle: Long, directOut: ByteBuffer, maxBytes: Int): Int

    /** JNI entry point seeking to [targetFrame]; returns actual frame (`>= 0`) or negative `ERR_*`. */
    @JvmStatic
    private external fun nativeSeekFrame(handle: Long, targetFrame: Long): Long

    /** JNI entry point releasing the native Symphonia decoder handle. */
    @JvmStatic
    private external fun nativeClose(handle: Long)

    /**
     * Opens a seekable decoder session from a raw file descriptor (duplicated internally via `dup`).
     * Returns `null` if the native library is unavailable or the format is unsupported.
     *
     * @param fd Readable POSIX file descriptor; caller retains ownership.
     * @param offset Byte offset where the media stream begins (`>= 0`).
     * @param length Stream length in bytes, or `-1L` to read until EOF.
     * @param mimeHint Optional MIME type or extension hint to assist Symphonia probing.
     * @return Open [Session], or `null` if loading or probing failed.
     */
    fun openFd(
        fd: Int,
        offset: Long = 0L,
        length: Long = -1L,
        mimeHint: String? = null,
    ): Session? {
        if (!tryLoad()) return null
        return openWithApi(jniApi, fd, offset, length, mimeHint)
    }

    /**
     * Opens a seekable decoder session from a [ParcelFileDescriptor].
     * Caller retains ownership of [pfd] because native code duplicates the descriptor.
     *
     * @param pfd Open readable [ParcelFileDescriptor].
     * @param offset Byte offset where the media stream begins (`>= 0`).
     * @param length Stream length in bytes, or `-1L` to read until EOF.
     * @param mimeHint Optional MIME type or extension hint for format probing.
     * @return Open [Session], or `null` if loading or probing failed.
     */
    fun openParcelFileDescriptor(
        pfd: ParcelFileDescriptor,
        offset: Long = 0L,
        length: Long = -1L,
        mimeHint: String? = null,
    ): Session? = openFd(pfd.fd, offset, length, mimeHint)

    /**
     * Opens a [Session] using an injected [NativeApi] implementation (production JNI or unit-test fake).
     *
     * Validates `fd >= 0` and `offset >= 0L`, probes stream metadata, and closes the native handle
     * automatically if metadata retrieval fails.
     *
     * @return Open [Session], or `null` on invalid arguments or probe failure.
     */
    internal fun openWithApi(
        api: NativeApi,
        fd: Int,
        offset: Long,
        length: Long,
        mimeHint: String?,
    ): Session? {
        if (fd < 0 || offset < 0L) return null
        val handle = api.openFd(fd, offset, length, mimeHint)
        if (handle == 0L) return null
        val rawInfo = api.getStreamInfo(handle)
        if (rawInfo == null || rawInfo.size < 5) {
            api.close(handle)
            return null
        }
        val info = StreamInfo(
            sampleRate = rawInfo[0].toInt(),
            channels = rawInfo[1].toInt(),
            bitsPerSample = rawInfo[2].toInt(),
            totalFrames = rawInfo[3],
            encodingType = rawInfo[4].toInt(),
        )
        val codec = api.getCodecName(handle).orEmpty()
        return Session(api, handle, info, codec)
    }

    /**
     * Thread-safe, [Closeable] Symphonia decode session backed by an opaque native handle.
     *
     * Serializes native calls with a [ReentrantLock] and guards teardown with an [AtomicBoolean]
     * to prevent use-after-free across concurrent decode, seek, and close calls.
     *
     * @property streamInfo Probed audio stream format and duration metadata.
     * @property codecName Probed Symphonia codec name (may be empty if unknown).
     */
    class Session internal constructor(
        private val api: NativeApi,
        handle: Long,
        val streamInfo: StreamInfo,
        val codecName: String,
    ) : Closeable {
        private val lock = ReentrantLock()
        private var nativeHandle: Long = handle
        private val closed = AtomicBoolean(false)

        /** `true` once [close] has been called on this session. */
        val isClosed: Boolean
            get() = closed.get()

        /**
         * Decodes up to [maxBytes] interleaved little-endian PCM bytes into the start of
         * [directOut] and updates its `position` to `0` and `limit` to the bytes written
         * (or `0` on EOF/error).
         *
         * @param directOut Direct [ByteBuffer] receiving decoded PCM bytes.
         * @param maxBytes Maximum bytes to write (`0..directOut.capacity()`).
         * @return Bytes written (`> 0`), `0` on EOF, or a negative `ERR_*` constant on error.
         * @throws IllegalArgumentException If [directOut] is not a direct [ByteBuffer].
         */
        fun decodeInto(directOut: ByteBuffer, maxBytes: Int = (directOut as Buffer).capacity()): Int {
            require(directOut.isDirect) { "directOut must be a direct ByteBuffer" }
            val buf = directOut as Buffer
            if (maxBytes < 0 || maxBytes > buf.capacity()) {
                return ERR_INVALID_ARG
            }
            lock.withLock {
                val h = nativeHandle
                if (closed.get() || h == 0L) {
                    return ERR_INVALID_HANDLE
                }
                buf.clear()
                val written = api.decodeInto(h, directOut, maxBytes)
                if (written >= 0) {
                    buf.position(0)
                    buf.limit(written.coerceAtMost(buf.capacity()))
                } else {
                    buf.position(0)
                    buf.limit(0)
                }
                return written
            }
        }

        /**
         * Seeks to [targetFrame].
         *
         * @param targetFrame Non-negative 0-based target sample frame.
         * @return Actual landed frame position (`>= 0`), [ERR_INVALID_ARG] if negative,
         * [ERR_INVALID_HANDLE] if closed, or another negative `ERR_*` code.
         */
        fun seekFrame(targetFrame: Long): Long {
            if (targetFrame < 0L) return ERR_INVALID_ARG.toLong()
            lock.withLock {
                val h = nativeHandle
                if (closed.get() || h == 0L) {
                    return ERR_INVALID_HANDLE.toLong()
                }
                return api.seekFrame(h, targetFrame)
            }
        }

        /**
         * Idempotently closes the session and releases the underlying native decoder handle.
         */
        override fun close() {
            if (!closed.compareAndSet(false, true)) return
            lock.withLock {
                val h = nativeHandle
                nativeHandle = 0L
                if (h != 0L) {
                    api.close(h)
                }
            }
        }
    }
}
