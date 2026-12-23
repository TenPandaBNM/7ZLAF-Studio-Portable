package com.github.tenpandabnm.zlafplayer.decoder

import java.io.File
import java.io.IOException
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.locks.ReentrantLock
import kotlin.concurrent.withLock

class ProgressiveDecodeHandle(
    private val totalFrames: Int,
    private val cancelToken: AtomicBoolean,
) {
    private val lock = ReentrantLock()
    private val condition = lock.newCondition()

    @Volatile
    var readyFrames: Int = 0
        private set

    @Volatile
    var isCompleted: Boolean = false
        private set

    @Volatile
    private var failure: Throwable? = null

    private var deleteFileOnFinish: File? = null
    private var workerCleanedUp: Boolean = false

    fun publishProgress(newReadyFrames: Int) {
        if (newReadyFrames <= readyFrames) return
        lock.withLock {
            if (newReadyFrames > readyFrames) {
                readyFrames = newReadyFrames
                condition.signalAll()
            }
        }
    }

    fun markCompleted() {
        lock.withLock {
            readyFrames = totalFrames
            isCompleted = true
            condition.signalAll()
        }
    }

    fun markFailed(error: Throwable) {
        lock.withLock {
            if (failure == null) {
                failure = error
            }
            isCompleted = true
            condition.signalAll()
        }
    }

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
     * Waits until at least [requiredEndFrame] frames have been written to the backing PCM file.
     * Fast-paths via a single volatile read when the decoder is ahead of playback.
     * Returns false if cancelled via [stopToken] or [cancelToken].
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

data class ProbeInfo(
    val version: Int,
    val channels: Int,
    val sampleWidth: Int,
    val sampleRate: Int,
    val numFrames: Int,
    val duration: Double,
)

class DecodeCancelled : Exception("Decode cancelled")

class DecodeOutOfMemory : Exception("Decoder RAM budget exceeded")

object DecodeConstants {
    const val INVALID_HEADER = "Invalid file: unrecognized .7ZLAF header."
}
