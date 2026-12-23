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
    const val LIBRARY_NAME = "zlaf_symphonia_jni"

    const val ENCODING_PCM_16BIT = 2
    const val ENCODING_PCM_FLOAT = 4

    const val ERR_INVALID_HANDLE = -1
    const val ERR_INVALID_ARG = -2
    const val ERR_DECODE_OR_IO = -3
    const val ERR_SEEK = -4
    const val ERR_PANIC = -5

    private val loadAttempted = AtomicBoolean(false)
    @Volatile
    private var loaded: Boolean = false

    /**
     * Attempts to load `libzlaf_symphonia_jni.so` once per process.
     * Safe on JVM unit tests or builds without native libraries.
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
        val bytesPerSample: Int
            get() = if (encodingType == ENCODING_PCM_FLOAT) 4 else 2

        val bytesPerFrame: Int
            get() = channels.coerceAtLeast(1) * bytesPerSample
    }

    /**
     * Internal adapter enabling deterministic JVM unit testing of [Session] without loading `.so`.
     */
    internal interface NativeApi {
        fun openFd(fd: Int, offset: Long, length: Long, mimeHint: String?): Long
        fun getStreamInfo(handle: Long): LongArray?
        fun getCodecName(handle: Long): String?
        fun decodeInto(handle: Long, directOut: ByteBuffer, maxBytes: Int): Int
        fun seekFrame(handle: Long, targetFrame: Long): Long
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

    @JvmStatic
    private external fun nativeOpenFd(fd: Int, offset: Long, length: Long, mimeHint: String?): Long

    @JvmStatic
    private external fun nativeGetStreamInfo(handle: Long): LongArray?

    @JvmStatic
    private external fun nativeGetCodecName(handle: Long): String?

    @JvmStatic
    private external fun nativeDecodeInto(handle: Long, directOut: ByteBuffer, maxBytes: Int): Int

    @JvmStatic
    private external fun nativeSeekFrame(handle: Long, targetFrame: Long): Long

    @JvmStatic
    private external fun nativeClose(handle: Long)

    /**
     * Opens a seekable decoder session from a raw file descriptor (duplicated internally via `dup`).
     * Returns `null` if the native library is unavailable or the format is unsupported.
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
     */
    fun openParcelFileDescriptor(
        pfd: ParcelFileDescriptor,
        offset: Long = 0L,
        length: Long = -1L,
        mimeHint: String? = null,
    ): Session? = openFd(pfd.fd, offset, length, mimeHint)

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

        val isClosed: Boolean
            get() = closed.get()

        /**
         * Decodes up to [maxBytes] interleaved little-endian PCM bytes into the start of
         * [directOut] and updates its `position` to `0` and `limit` to the bytes written.
         *
         * Returns bytes written (`> 0`), `0` on EOF, or negative `ERR_*` on error.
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
         * Seeks to [targetFrame]. Returns the actual frame position (`>= 0`) or negative `ERR_*`.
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
