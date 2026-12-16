package com.github.tenpandabnm.zlafplayer.player

import java.io.IOException
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.locks.ReentrantLock
import kotlin.concurrent.withLock
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Test

class AudioEngineWriteLoopTest {
    @Test
    fun pauseReturningZeroAndPartialWritesPreservesExactSamplesWithoutAdvancingPrematurely() {
        val totalSamples = 8192
        val source = FloatArray(totalSamples) { i -> (i - 4096) / 4096f }
        val sink = FloatArray(totalSamples)
        var sinkCursor = 0

        val lock = ReentrantLock()
        val condition = lock.newCondition()
        val shouldPlay = AtomicBoolean(true)
        val cancelled = AtomicBoolean(false)

        val pausedZeroHit = CountDownLatch(1)
        var callCount = 0

        val writerDone = AtomicBoolean(false)
        val writerResult = AtomicBoolean(false)
        val worker = Thread {
            val ok = AudioEngine.writeAllLoop(
                totalUnits = totalSamples,
                cancelled = cancelled,
                awaitPlayable = { cancel ->
                    if (cancel.get()) false
                    else if (shouldPlay.get()) true
                    else lock.withLock {
                        while (!shouldPlay.get() && !cancel.get()) {
                            condition.await(50L, TimeUnit.MILLISECONDS)
                        }
                        !cancel.get()
                    }
                },
            ) { done, remaining ->
                callCount++
                when (callCount) {
                    // 1. First write completes partially (1500 of 8192 samples)
                    1 -> {
                        val n = 1500
                        source.copyInto(sink, sinkCursor, done, done + n)
                        sinkCursor += n
                        n
                    }
                    // 2. Simulates UI calling AudioTrack.pause() while AudioTrack.write(WRITE_BLOCKING)
                    // is blocked: write() unblocks and returns 0 while state transitions to paused.
                    2 -> {
                        lock.withLock { shouldPlay.set(false) }
                        pausedZeroHit.countDown()
                        0
                    }
                    // 3. Subsequent writes after resume complete in variable HAL slice sizes
                    else -> {
                        if (!shouldPlay.get()) {
                            pausedZeroHit.countDown()
                            0
                        } else {
                            val n = minOf(remaining, 2048)
                            source.copyInto(sink, sinkCursor, done, done + n)
                            sinkCursor += n
                            n
                        }
                    }
                }
            }
            writerResult.set(ok)
            writerDone.set(true)
        }
        worker.start()

        // Force a simulated AudioTrack.write() returning 0 on pause by letting call 1 flip shouldPlay=false;
        // verify worker parks cleanly inside awaitPlayable without racing to completion!
        assertTrue("Expected call 2 zero-write when AudioTrack pauses mid-write", pausedZeroHit.await(2, TimeUnit.SECONDS))
        Thread.sleep(60)
        assertFalse("Writer must NOT complete or skip samples while paused", writerDone.get())
        assertEquals(1500, sinkCursor)

        // Resume playback
        lock.withLock {
            shouldPlay.set(true)
            condition.signalAll()
        }
        worker.join(2_000)
        assertTrue("Writer should finish cleanly after resume", writerDone.get())
        assertTrue(writerResult.get())
        assertEquals(totalSamples, sinkCursor)
        assertArrayEquals(source, sink, 0f)
    }

    @Test
    fun midPauseCancellationExitsImmediatelyWithoutCompleting() {
        val lock = ReentrantLock()
        val condition = lock.newCondition()
        val shouldPlay = AtomicBoolean(false)
        val cancelled = AtomicBoolean(false)
        val enteredWait = CountDownLatch(1)

        val result = AtomicBoolean(true)
        val worker = Thread {
            val ok = AudioEngine.writeAllLoop(
                totalUnits = 4096,
                cancelled = cancelled,
                awaitPlayable = { cancel ->
                    lock.withLock {
                        enteredWait.countDown()
                        while (!shouldPlay.get() && !cancel.get()) {
                            condition.await(50L, TimeUnit.MILLISECONDS)
                        }
                        !cancel.get()
                    }
                },
            ) { _, remaining -> remaining }
            result.set(ok)
        }
        worker.start()
        assertTrue(enteredWait.await(2, TimeUnit.SECONDS))

        lock.withLock {
            cancelled.set(true)
            condition.signalAll()
        }
        worker.join(2_000)
        assertFalse(worker.isAlive)
        assertFalse("Cancelled write loop must return false so writtenFrames never advances to EOF", result.get())
    }

    @Test
    fun negativeAudioTrackErrorPropagatesIOException() {
        try {
            AudioEngine.writeAllLoop(
                totalUnits = 1024,
                cancelled = AtomicBoolean(false),
                awaitPlayable = { true },
            ) { _, _ -> -32 }
            fail("Expected IOException on negative AudioTrack error code")
        } catch (_: IOException) {
        }
    }
}
