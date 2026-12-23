package com.github.tenpandabnm.zlafplayer.ui

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class AboutChangelogTest {
    @Test
    fun latestReleaseMatchesCurrent0007aPlusAndPreservesFullAndroidHistory() {
        assertEquals("0.0.0.7-a+", AboutChangelog.latest().version)
        val versions = AboutChangelog.RELEASES.map { it.version }
        assertEquals(
            listOf("0.0.0.7-a+", "0.0.0.7-a", "0.0.0.6-a+", "0.0.0.6-a", "0.0.0.5-a", "0.0.0.4-a", "0.0.0.3-a", "0.0.0.2-a", "0.0.0.1-a"),
            versions,
        )
        val body = AboutChangelog.fullText()
        for (needle in listOf(
            "v0.0.0.7-a+",
            "v0.0.0.7-a",
            "Android Auto",
            "v0.0.0.6-a+",
            "OLED Black",
            "TPDF IGN",
            "v0.0.0.6-a",
            "ReplayGain 2.0",
            "v0.0.0.5-a",
            "1..128+",
            "big.LITTLE",
            "96 kHz / 24-bit",
            "AudioFlinger",
            "Material 3 Expressive",
            "Material You",
            "Google Material 2",
            "Android 9 Pie",
            "Quantum Paper",
            "Holo Classic",
            "pause jump-to-end",
            "v0.0.0.4-a",
            "10-band RBJ peaking EQ",
            "v0.0.0.3-a",
            "MediaCodec",
            "v0.0.0.2-a",
            "v0.0.0.1-a",
        )) {
            assertTrue("Expected Android changelog to mention $needle", body.contains(needle))
        }
    }
}
