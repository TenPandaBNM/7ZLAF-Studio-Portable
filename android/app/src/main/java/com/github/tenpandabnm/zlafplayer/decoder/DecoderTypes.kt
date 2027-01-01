package com.github.tenpandabnm.zlafplayer.decoder

import java.io.File
import java.io.IOException
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.locks.ReentrantLock
import kotlin.concurrent.withLock

/**
 * Thread-safe coordination handle between a background progressive audio decoder worker and
 * playback consumers reading from a shared backing PCM file.
 *
 * Consumers call [awaitFrames] to block only when playback catches up to the decoder frontier,
 * and call [cancelAndDeleteFile] to request cancellation while deferring temporary PCM deletion
 * until the worker invokes [onWorkerCleanupFinished].
 *
 * @param totalFrames Expected total PCM frame count of the decoded stream.
 * @param cancelToken Shared atomic flag flipped to `true` when playback cancels decoding.
 */
class ProgressiveDecodeHandle(
    private val totalFrames: Int,
    private val cancelToken: AtomicBoolean,
) {
    private val lock = ReentrantLock()
    private val condition = lock.newCondition()

    /** Number of PCM frames flushed to the backing file and safe for consumers to read. */
    @Volatile
    var readyFrames: Int = 0
        private set

    /** `true` once the background worker has either finished decoding or terminated with a failure. */
    @Volatile
    var isCompleted: Boolean = false
        private set

    @Volatile
    private var failure: Throwable? = null

    private var deleteFileOnFinish: File? = null
    private var workerCleanedUp: Boolean = false

    /**
     * Monotonically advances [readyFrames] to [newReadyFrames] and wakes any blocked [awaitFrames] callers.
     */
    fun publishProgress(newReadyFrames: Int) {
        if (newReadyFrames <= readyFrames) return
        lock.withLock {
            if (newReadyFrames > readyFrames) {
                readyFrames = newReadyFrames
                condition.signalAll()
            }
        }
    }

    /** Marks decoding as successfully finished (`readyFrames = totalFrames`) and wakes waiters. */
    fun markCompleted() {
        lock.withLock {
            readyFrames = totalFrames
            isCompleted = true
            condition.signalAll()
        }
    }

    /**
     * Records the first fatal worker [error], marks decoding completed, and wakes waiters so
     * [awaitFrames] rethrows the failure on the consumer thread.
     */
    fun markFailed(error: Throwable) {
        lock.withLock {
            if (failure == null) {
                failure = error
            }
            isCompleted = true
            condition.signalAll()
        }
    }

    /**
     * Signals that the worker has closed all handles to its backing PCM file, deleting any
     * deferred file scheduled by [cancelAndDeleteFile].
     */
    fun onWorkerCleanupFinished() {
        val toDelete: File? = lock.withLock {
            workerCleanedUp = true
            val f = deleteFileOnFinish
            deleteFileOnFinish = null
            condition.signalAll()
            f
        }
        toDelete?.delete()
    }

    /**
     * Requests worker cancellation via [cancelToken] and deletes [pcmFile] immediately if the
     * worker has already finished cleanup, or defers deletion to [onWorkerCleanupFinished].
     */
    fun cancelAndDeleteFile(pcmFile: File?) {
        cancelToken.set(true)
        val deleteNow: Boolean = lock.withLock {
            val now = workerCleanedUp
            if (!now) {
                deleteFileOnFinish = pcmFile
            }
            condition.signalAll()
            now
        }
        if (deleteNow) {
            pcmFile?.delete()
        }
    }

    /**
     * Waits until at least [requiredEndFrame] frames (clamped to `totalFrames`) have been written
     * to the backing PCM file. Fast-paths via a single volatile read when the decoder is ahead of
     * playback.
     *
     * @param requiredEndFrame Exclusive end frame index required by the caller.
     * @param stopToken Optional per-consumer cancellation flag checked alongside [cancelToken].
     * @return `true` if the requested frame range is available, or `false` if cancelled/interrupted
     *   or if decoding ended short of [requiredEndFrame].
     * @throws IOException If the background worker failed with an [IOException] or checked exception.
     */
    fun awaitFrames(requiredEndFrame: Int, stopToken: AtomicBoolean? = null): Boolean {
        val target = requiredEndFrame.coerceAtMost(totalFrames)
        if (readyFrames >= target && failure == null) return true
        lock.withLock {
            while (readyFrames < target && !isCompleted) {
                if (cancelToken.get() || stopToken?.get() == true) return false
                try {
                    condition.await(20L, TimeUnit.MILLISECONDS)
                } catch (_: InterruptedException) {
                    Thread.currentThread().interrupt()
                    return false
                }
            }
            if (cancelToken.get() || stopToken?.get() == true) return false
            failure?.let { err ->
                if (err is IOException) throw err
                if (err is RuntimeException) throw err
                if (err is Error) throw err
                throw IOException(err.message ?: "Background audio decode failed", err)
            }
            return readyFrames >= target
        }
    }
}

/**
 * Decoded interleaved PCM audio stream and its associated metadata.
 *
 * Audio samples are stored either in-memory in [pcm] or spilled to a temporary disk file
 * referenced by [pcmFile] (optionally streamed progressively via [progressive]).
 *
 * @property metadata Parsed container/track tags and auxiliary properties (e.g., cover art bytes).
 * @property channels Number of interleaved audio channels.
 * @property sampleWidth Bytes per sample (`1` = 8-bit unsigned, `2`/`3`/`4` = 16/24/32-bit signed LE).
 * @property sampleRate Sample rate in Hz.
 * @property numFrames Total number of interleaved PCM frames.
 * @property pcm In-memory interleaved PCM buffer (empty when backed by [pcmFile]).
 * @property pcmFile Optional temporary file storing interleaved PCM when spilled to disk.
 * @property progressive Optional handle tracking background progressive decode progress into [pcmFile].
 * @property decoderBackend Human-readable identifier of the decoder backend that produced this stream.
 */
data class DecodedAudio(
    val metadata: Map<String, Any?>,
    val channels: Int,
    val sampleWidth: Int,
    val sampleRate: Int,
    val numFrames: Int,
    val pcm: ByteArray,
    val pcmFile: File? = null,
    val progressive: ProgressiveDecodeHandle? = null,
    val decoderBackend: String = "",
)

/**
 * Lightweight audio stream header summary produced without decoding full PCM samples.
 *
 * @property version Container format version (e.g., `5` or `6` for `.7ZLAF`).
 * @property channels Number of audio channels.
 * @property sampleWidth Bytes per sample (`1`, `2`, `3`, or `4`).
 * @property sampleRate Sample rate in Hz.
 * @property numFrames Total number of PCM frames.
 * @property duration Total stream duration in seconds.
 */
data class ProbeInfo(
    val version: Int,
    val channels: Int,
    val sampleWidth: Int,
    val sampleRate: Int,
    val numFrames: Int,
    val duration: Double,
)

/** Thrown by decoders when an active decode operation is aborted via a cancellation token. */
class DecodeCancelled : Exception("Decode cancelled")

/** Thrown when decoding would exceed the active JVM/system RAM budget. */
class DecodeOutOfMemory : Exception("Decoder RAM budget exceeded")

/** Shared user-facing diagnostic message constants for `.7ZLAF` decoding. */
object DecodeConstants {
    /** Error message reported when a file does not match any recognized `.7ZLAF` header signature. */
    const val INVALID_HEADER = "Invalid file: unrecognized .7ZLAF header."
}
