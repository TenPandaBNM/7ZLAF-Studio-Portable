package com.github.tenpandabnm.zlafplayer.ui

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class AudioInfoTest {
    @Test
    fun formatsSampleRateAndBitDepth() {
        assertEquals("44.1 kHz • 16-bit", formatAudioInfo(44100, 16))
        assertEquals("48 kHz • 24-bit", formatAudioInfo(48000, 24))
        assertEquals("11.025 kHz • 8-bit", formatAudioInfo(11025, 8))
    }

    @Test
    fun hidesUnavailableFormat() {
        assertNull(formatAudioInfo(0, 16))
        assertNull(formatAudioInfo(44100, 0))
    }
}
