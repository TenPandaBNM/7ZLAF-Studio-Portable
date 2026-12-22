package com.github.tenpandabnm.zlafplayer.player

import org.junit.Assert.assertEquals
import org.junit.Test

class ArtworkCompactorTest {
    @Test
    fun selectInSampleSizeUsesPowerOfTwoDownsampling() {
        assertEquals(1, ArtworkCompactor.selectInSampleSize(640, 640, 640))
        assertEquals(1, ArtworkCompactor.selectInSampleSize(1280, 1000, 640))
        assertEquals(2, ArtworkCompactor.selectInSampleSize(1600, 1600, 640))
        assertEquals(4, ArtworkCompactor.selectInSampleSize(3200, 2400, 640))
        assertEquals(1, ArtworkCompactor.selectInSampleSize(0, 0, 640))
    }

    @Test
    fun computeScaledDimensionsPreservesAspectRatioWithinBounds() {
        assertEquals(500 to 400, ArtworkCompactor.computeScaledDimensions(500, 400, 640))
        val (w1, h1) = ArtworkCompactor.computeScaledDimensions(1600, 800, 640)
        assertEquals(640, w1)
        assertEquals(320, h1)
        val (w2, h2) = ArtworkCompactor.computeScaledDimensions(320, 1600, 320)
        assertEquals(64, w2)
        assertEquals(320, h2)
        assertEquals(1 to 1, ArtworkCompactor.computeScaledDimensions(-10, 0, 320))
    }
}
