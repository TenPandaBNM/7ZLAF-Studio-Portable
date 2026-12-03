package com.github.tenpandabnm.zlafplayer.decoder

import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class AudioFormatsTest {
    @Test
    fun recognizesDesktopFormatsWithoutMatchingUnrelatedFiles() {
        for (extension in listOf("7zlaf", "wav", "flac", "mp3", "m4a", "aac", "ogg",
            "opus", "aiff", "aif", "wv", "ape", "wma", "caf")) {
            assertTrue(extension, isSupportedAudioFile("track.${extension.uppercase()}"))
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
