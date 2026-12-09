package com.github.tenpandabnm.zlafplayer.decoder

import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class AudioFormatsTest {
    @Test
    fun recognizesDesktopFormatsWithoutMatchingUnrelatedFiles() {
        for (extension in listOf("7zlaf", "wav", "flac", "mp3", "m4a", "aac", "ogg",
            "opus", "aiff", "aif", "caf")) {
            assertTrue(extension, isSupportedAudioFile("track.${extension.uppercase()}"))
        }
        for (unsupported in listOf("wv", "ape", "wma")) {
            assertFalse(unsupported, isSupportedAudioFile("track.$unsupported"))
        }
        assertFalse(isSupportedAudioFile("track.flac.txt"))
        assertFalse(isSupportedAudioFile("flac"))
        assertFalse(isSupportedAudioFile("cover.jpg"))
    }

    @Test
    fun recognizesSevenZlafRegardlessOfFilename() {
        assertTrue(isSevenZlafHeader("7ZLAF".toByteArray()))
        assertFalse(isSevenZlafHeader("7ZLA".toByteArray()))
        assertFalse(isSevenZlafHeader("fLaC".toByteArray()))
    }

    @Test
    fun recognizesProtectedAudioTags() {
        assertTrue(isProtectedCodecTag("drms"))
        assertTrue(isProtectedCodecTag("enca"))
        assertFalse(isProtectedCodecTag("mp4a"))
        assertFalse(isProtectedCodecTag(null))
    }
}
