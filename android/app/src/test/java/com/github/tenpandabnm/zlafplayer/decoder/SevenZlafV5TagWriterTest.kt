package com.github.tenpandabnm.zlafplayer.decoder

import java.io.File
import java.util.concurrent.atomic.AtomicBoolean
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class SevenZlafV5TagWriterTest {
    @Test
    fun tagUpdatePreservesCompressedAudioPayload() {
        val file = File("src/main/res/raw/demo_track.7zlaf")
        assertTrue("Bundled demo track is missing", file.exists())
        val source = file.readBytes()
        val beforeAudio = SevenZlafV5TagWriter.compressedAudioSlice(source)
        val updated = SevenZlafV5TagWriter.update(
            source,
            mapOf("title" to "Tagged Copy", "artist" to "JUnit"),
        )
        val afterAudio = SevenZlafV5TagWriter.compressedAudioSlice(updated)
        assertArrayEquals(beforeAudio, afterAudio)

        val tlen = (updated[32].toInt() and 0xff) or
            ((updated[33].toInt() and 0xff) shl 8) or
            ((updated[34].toInt() and 0xff) shl 16) or
            ((updated[35].toInt() and 0xff) shl 24)
        val tagJson = updated.copyOfRange(40, 40 + tlen).toString(Charsets.UTF_8)
        assertEquals("Tagged Copy", FlatTagJson.parse(tagJson)["title"])

        val decoded = SevenZlafDecoder.decode(updated, AtomicBoolean(false))
        val tags = decoded.metadata["tags"] as Map<*, *>
        assertEquals("Tagged Copy", tags["title"]?.toString())
        assertEquals("JUnit", tags["artist"])
    }
}