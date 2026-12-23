// SPDX-License-Identifier: MIT
package com.github.tenpandabnm.zlafplayer.decoder

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.nio.Buffer
import java.nio.ByteBuffer

class SymphoniaJniBridgeTest {

    private class FakeNativeApi(
        private val openHandle: Long = 42L,
        private val streamInfo: LongArray? = longArrayOf(48_000L, 2L, 24L, 96_000L, SymphoniaJniBridge.ENCODING_PCM_FLOAT.toLong()),
        private val codecName: String? = "flac",
        private val decodeResult: Int = 128,
        private val seekResult: Long = 4096L,
    ) : SymphoniaJniBridge.NativeApi {
        var openCalls = 0
        var closeCalls = 0
        var lastClosedHandle = 0L
        var lastMaxBytes = -1

        override fun openFd(fd: Int, offset: Long, length: Long, mimeHint: String?): Long {
            openCalls++
            return openHandle
        }

        override fun getStreamInfo(handle: Long): LongArray? = streamInfo

        override fun getCodecName(handle: Long): String? = codecName

        override fun decodeInto(handle: Long, directOut: ByteBuffer, maxBytes: Int): Int {
            lastMaxBytes = maxBytes
            if (decodeResult > 0) {
                for (i in 0 until decodeResult.coerceAtMost(maxBytes)) {
                    directOut.put(i, (i and 0x7F).toByte())
                }
            }
            return decodeResult
        }

        override fun seekFrame(handle: Long, targetFrame: Long): Long = seekResult

        override fun close(handle: Long) {
            closeCalls++
            lastClosedHandle = handle
        }
    }

    @Test
    fun tryLoadReturnsBooleanWithoutThrowingOnJvm() {
        // On desktop JVM unit tests the Android .so is not present; must fail gracefully.
        val loaded = SymphoniaJniBridge.tryLoad()
        assertFalse(loaded)
        assertFalse(SymphoniaJniBridge.isLoaded())
        assertNull(SymphoniaJniBridge.openFd(3))
    }

    @Test
    fun openWithApiPopulatesStreamInfoAndFloatEncoding() {
        val fake = FakeNativeApi()
        val session = SymphoniaJniBridge.openWithApi(fake, fd = 7, offset = 0L, length = 1024L, mimeHint = "audio/flac")
        assertNotNull(session)
        session!!.use {
            assertEquals(48_000, it.streamInfo.sampleRate)
            assertEquals(2, it.streamInfo.channels)
            assertEquals(24, it.streamInfo.bitsPerSample)
            assertEquals(96_000L, it.streamInfo.totalFrames)
            assertEquals(SymphoniaJniBridge.ENCODING_PCM_FLOAT, it.streamInfo.encodingType)
            assertEquals(4, it.streamInfo.bytesPerSample)
            assertEquals(8, it.streamInfo.bytesPerFrame)
            assertEquals("flac", it.codecName)
        }
        assertEquals(1, fake.closeCalls)
        assertEquals(42L, fake.lastClosedHandle)
    }

    @Test
    fun openWithApiClosesHandleIfStreamInfoMissing() {
        val fake = FakeNativeApi(streamInfo = null)
        val session = SymphoniaJniBridge.openWithApi(fake, fd = 5, offset = 0L, length = -1L, mimeHint = null)
        assertNull(session)
        assertEquals(1, fake.closeCalls)
        assertEquals(42L, fake.lastClosedHandle)
    }

    @Test
    fun decodeIntoUpdatesDirectBufferBoundsAndCloseIsIdempotent() {
        val fake = FakeNativeApi(decodeResult = 64)
        val session = SymphoniaJniBridge.openWithApi(fake, fd = 3, offset = 0L, length = 0L, mimeHint = "audio/wav")!!
        val direct = ByteBuffer.allocateDirect(256)

        val n = session.decodeInto(direct, 192)
        assertEquals(64, n)
        assertEquals(192, fake.lastMaxBytes)
        val asBuf = direct as Buffer
        assertEquals(0, asBuf.position())
        assertEquals(64, asBuf.limit())

        assertEquals(4096L, session.seekFrame(4096L))
        assertEquals(SymphoniaJniBridge.ERR_INVALID_ARG.toLong(), session.seekFrame(-1L))

        session.close()
        session.close()
        assertTrue(session.isClosed)
        assertEquals(1, fake.closeCalls)
        assertEquals(SymphoniaJniBridge.ERR_INVALID_HANDLE, session.decodeInto(direct))
        assertEquals(SymphoniaJniBridge.ERR_INVALID_HANDLE.toLong(), session.seekFrame(0L))
    }

    @Test(expected = IllegalArgumentException::class)
    fun decodeIntoRejectsHeapByteBuffer() {
        val fake = FakeNativeApi()
        val session = SymphoniaJniBridge.openWithApi(fake, fd = 3, offset = 0L, length = 0L, mimeHint = null)!!
        session.use {
            it.decodeInto(ByteBuffer.allocate(64))
        }
    }

    @Test
    fun openWithApiRejectsNegativeFdOrOffset() {
        val fake = FakeNativeApi()
        assertNull(SymphoniaJniBridge.openWithApi(fake, fd = -1, offset = 0L, length = 0L, mimeHint = null))
        assertNull(SymphoniaJniBridge.openWithApi(fake, fd = 3, offset = -10L, length = 0L, mimeHint = null))
        assertEquals(0, fake.openCalls)
    }

    @Test
    fun streamInfoPcm16BitBytesPerFrame() {
        val info = SymphoniaJniBridge.StreamInfo(
            sampleRate = 44_100,
            channels = 2,
            bitsPerSample = 16,
            totalFrames = 44_100L,
            encodingType = SymphoniaJniBridge.ENCODING_PCM_16BIT,
        )
        assertEquals(2, info.bytesPerSample)
        assertEquals(4, info.bytesPerFrame)
    }
}
