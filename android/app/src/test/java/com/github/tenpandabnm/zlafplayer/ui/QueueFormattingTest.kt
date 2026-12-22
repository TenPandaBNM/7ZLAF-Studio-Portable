package com.github.tenpandabnm.zlafplayer.ui

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class QueueFormattingTest {
    @Test
    fun cleansTrackNumberPrefixesAndAudioExtensionsWithoutDamagingSongTitles() {
        assertEquals("Orbital Prelude", cleanQueueTrackTitle("01 - Orbital Prelude", albumTrackNumber = 1))
        assertEquals("Meridian Drift", cleanQueueTrackTitle("02. Meridian Drift.7zlaf", albumTrackNumber = 2))
        assertEquals("Harbour Echoes", cleanQueueTrackTitle("03_Harbour Echoes.flac", albumTrackNumber = 3))
        assertEquals("Intro", cleanQueueTrackTitle("1 – Intro.wav", albumTrackNumber = 1))
        // Do not strip bare space-separated numbers or mismatched track numbers.
        assertEquals("7 Rings", cleanQueueTrackTitle("7 Rings.flac", albumTrackNumber = 7))
        assertEquals("1979", cleanQueueTrackTitle("1979.7zlaf", albumTrackNumber = 1))
        assertEquals("02 - Wrong Index", cleanQueueTrackTitle("02 - Wrong Index", albumTrackNumber = 1))
        // Standalone file strips extension only.
        assertEquals("03_Single_V6", cleanQueueTrackTitle("03_Single_V6.7zlaf", albumTrackNumber = null))
        assertEquals("Untitled track", cleanQueueTrackTitle("   ", albumTrackNumber = null))
    }

    @Test
    fun formatsConciseSubtitlesWithoutRedundantTrackNumbers() {
        assertEquals(
            "TenPanda Ensemble",
            formatQueueTrackSubtitle(
                isVirtualAlbumTrack = true,
                rawName = "01 - Orbital Prelude",
                artist = "TenPanda Ensemble",
                album = "7ZLAF Virtual Phone Suite",
            ),
        )
        assertEquals(
            "7ZLAF Virtual Phone Suite",
            formatQueueTrackSubtitle(
                isVirtualAlbumTrack = true,
                rawName = "01 - Orbital Prelude",
                artist = "",
                album = "7ZLAF Virtual Phone Suite",
            ),
        )
        assertEquals(
            "Gapless album track",
            formatQueueTrackSubtitle(
                isVirtualAlbumTrack = true,
                rawName = "01 - Orbital Prelude",
                artist = "",
                album = "",
            ),
        )
        assertEquals(
            "Aurora Signal",
            formatQueueTrackSubtitle(
                isVirtualAlbumTrack = false,
                rawName = "Single_Track_V6_Demo.7zlaf",
                artist = "Aurora Signal",
                album = "Portable Verification",
            ),
        )
        assertEquals(
            "7ZLAF",
            formatQueueTrackSubtitle(
                isVirtualAlbumTrack = false,
                rawName = "Single_Track_V6_Demo.7zlaf",
                artist = "",
                album = "",
            ),
        )
    }

    @Test
    fun partitionsQueueIntoNowPlayingUpNextAndEarlierSections() {
        // Empty queue
        val empty = partitionQueueSections(queueSize = 0, currentIndex = -1, showHeroNowPlaying = true)
        assertFalse(empty.showNowPlayingCard)
        assertTrue(empty.primaryIndices.isEmpty())
        assertNull(empty.secondaryHeader)

        // Expanded 4-song queue at index 1 -> Hero = 1, UP NEXT = [2, 3], EARLIER = [0]
        val midExpanded = partitionQueueSections(queueSize = 4, currentIndex = 1, showHeroNowPlaying = true)
        assertTrue(midExpanded.showNowPlayingCard)
        assertEquals("UP NEXT", midExpanded.primaryHeader)
        assertEquals(listOf(2, 3), midExpanded.primaryIndices)
        assertEquals("EARLIER", midExpanded.secondaryHeader)
        assertEquals(listOf(0), midExpanded.secondaryIndices)

        // Expanded 3-song queue at last track (index 2) -> Hero = 2, EARLIER = [0, 1]
        val lastExpanded = partitionQueueSections(queueSize = 3, currentIndex = 2, showHeroNowPlaying = true)
        assertTrue(lastExpanded.showNowPlayingCard)
        assertEquals("EARLIER", lastExpanded.primaryHeader)
        assertEquals(listOf(0, 1), lastExpanded.primaryIndices)
        assertNull(lastExpanded.secondaryHeader)

        // Expanded 1-song queue at index 0 -> Hero = 0, empty up next
        val singleExpanded = partitionQueueSections(queueSize = 1, currentIndex = 0, showHeroNowPlaying = true)
        assertTrue(singleExpanded.showNowPlayingCard)
        assertTrue(singleExpanded.primaryIndices.isEmpty())

        // Split 1-song queue at index 0 -> show the row under IN QUEUE so it never looks blank
        val singleSplit = partitionQueueSections(queueSize = 1, currentIndex = 0, showHeroNowPlaying = false)
        assertFalse(singleSplit.showNowPlayingCard)
        assertEquals("IN QUEUE", singleSplit.primaryHeader)
        assertEquals(listOf(0), singleSplit.primaryIndices)

        // Split 4-song queue at index 0 -> UP NEXT = [1, 2, 3]
        val startSplit = partitionQueueSections(queueSize = 4, currentIndex = 0, showHeroNowPlaying = false)
        assertFalse(startSplit.showNowPlayingCard)
        assertEquals("UP NEXT", startSplit.primaryHeader)
        assertEquals(listOf(1, 2, 3), startSplit.primaryIndices)
        assertNull(startSplit.secondaryHeader)

        // Unselected queue (currentIndex = -1) -> IN QUEUE = [0, 1, 2]
        val idle = partitionQueueSections(queueSize = 3, currentIndex = -1, showHeroNowPlaying = true)
        assertFalse(idle.showNowPlayingCard)
        assertEquals("IN QUEUE", idle.primaryHeader)
        assertEquals(listOf(0, 1, 2), idle.primaryIndices)
    }
}
