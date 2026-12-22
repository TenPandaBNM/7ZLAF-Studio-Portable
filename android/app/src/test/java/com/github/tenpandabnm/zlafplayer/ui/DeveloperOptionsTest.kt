package com.github.tenpandabnm.zlafplayer.ui

import androidx.compose.ui.graphics.Color
import com.github.tenpandabnm.zlafplayer.player.StudioDiagnosticsLog
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class DeveloperOptionsTest {
    @Test
    fun versionQuadTapUnlocksOnFourthRapidTapAndResetsAfterPause() {
        val unlocker = VersionTapUnlocker(requiredTaps = 4, tapWindowMs = 2_500L)

        // Rapid quad-tap unlocks on tap 4.
        assertEquals(VersionTapUnlocker.TapResult.FirstTap, unlocker.onTap(1_000L, alreadyUnlocked = false))
        assertEquals(VersionTapUnlocker.TapResult.Countdown(2), unlocker.onTap(1_300L, alreadyUnlocked = false))
        assertEquals(VersionTapUnlocker.TapResult.Countdown(1), unlocker.onTap(1_600L, alreadyUnlocked = false))
        assertEquals(VersionTapUnlocker.TapResult.UnlockedNow, unlocker.onTap(1_900L, alreadyUnlocked = false))

        // Pause exceeding tapWindowMs resets streak back to 1.
        assertEquals(VersionTapUnlocker.TapResult.FirstTap, unlocker.onTap(5_000L, alreadyUnlocked = false))
        assertEquals(VersionTapUnlocker.TapResult.Countdown(2), unlocker.onTap(5_400L, alreadyUnlocked = false))
        assertEquals(VersionTapUnlocker.TapResult.FirstTap, unlocker.onTap(9_000L, alreadyUnlocked = false))
        assertEquals(VersionTapUnlocker.TapResult.Countdown(2), unlocker.onTap(9_200L, alreadyUnlocked = false))

        // Quad-tapping when already unlocked reports AlreadyUnlocked on tap 4.
        assertEquals(VersionTapUnlocker.TapResult.FirstTap, unlocker.onTap(20_000L, alreadyUnlocked = true))
        assertEquals(VersionTapUnlocker.TapResult.FirstTap, unlocker.onTap(20_200L, alreadyUnlocked = true))
        assertEquals(VersionTapUnlocker.TapResult.FirstTap, unlocker.onTap(20_400L, alreadyUnlocked = true))
        assertEquals(VersionTapUnlocker.TapResult.AlreadyUnlocked, unlocker.onTap(20_600L, alreadyUnlocked = true))
    }

    @Test
    fun oledBlackOverridesDarkSurfacesAcrossEveryDesignSchemeAndPreservesLightMode() {
        for (scheme in AndroidDesignScheme.entries.filter { it != AndroidDesignScheme.AUTO }) {
            val oledDark = AndroidDesignPalettes.colorSchemeFor(
                scheme = scheme,
                isDark = true,
                context = null,
                sdkInt = 28,
                oledBlack = true,
            )
            assertEquals("background must be #000000 for $scheme", Color.Black, oledDark.background)
            assertEquals("surface must be #000000 for $scheme", Color.Black, oledDark.surface)
            assertEquals("surfaceContainerLow must be #000000 for $scheme", Color.Black, oledDark.surfaceContainerLow)

            val lightWithOledFlag = AndroidDesignPalettes.colorSchemeFor(
                scheme = scheme,
                isDark = false,
                context = null,
                sdkInt = 28,
                oledBlack = true,
            )
            assertNotEquals("Light background must not turn black for $scheme", Color.Black, lightWithOledFlag.background)
            assertNotEquals("Light surface must not turn black for $scheme", Color.Black, lightWithOledFlag.surface)
        }
    }

    @Test
    fun separableBlurSoftensStepEdgeAndPreservesIdentityAtZeroRadius() {
        val w = 16
        val h = 16
        val step = IntArray(w * h) { i ->
            if ((i % w) < 8) 0xFF000000.toInt() else 0xFFFFFFFF.toInt()
        }
        val unchanged = ExperimentalVisuals.blurArgbSeparable(step, w, h, radius = 0)
        assertEquals(step.toList(), unchanged.toList())

        val blurred = ExperimentalVisuals.blurArgbSeparable(step, w, h, radius = 3, passes = 3)
        val leftEdge = blurred[8 * w + 7]
        val rightEdge = blurred[8 * w + 8]
        val leftR = (leftEdge ushr 16) and 0xFF
        val rightR = (rightEdge ushr 16) and 0xFF
        assertTrue("Expected opaque alpha", (leftEdge ushr 24) == 0xFF)
        assertTrue("Expected left edge softened above 0, got $leftR", leftR in 20..200)
        assertTrue("Expected right edge softened below 255, got $rightR", rightR in 55..235)
    }

    @Test
    fun dualHueExtractionIgnoresGreyscaleAndExtractsTwoDistinctHues() {
        val grey = IntArray(16) { 0xFF808080.toInt() }
        assertNull(ExperimentalVisuals.extractArtworkDualHues(grey, isDarkTheme = true))

        val cyan = 0xFF00E5FF.toInt()
        val magenta = 0xFFFF00C8.toInt()
        val pixels = IntArray(20) { i -> if (i < 12) cyan else magenta }
        val darkPair = ExperimentalVisuals.extractArtworkDualHues(pixels, isDarkTheme = true)
        val lightPair = ExperimentalVisuals.extractArtworkDualHues(pixels, isDarkTheme = false)
        assertNotNull(darkPair)
        assertNotNull(lightPair)
        assertNotEquals(darkPair!!.lowArgb, darkPair.highArgb)
        assertEquals(0xFF, darkPair.lowArgb ushr 24)
        assertEquals(0xFF, darkPair.highArgb ushr 24)
    }

    @Test
    fun studioDiagnosticsLogFiltersVerboseAndBuildsHardwareReport() {
        StudioDiagnosticsLog.clear()
        StudioDiagnosticsLog.verbose = false
        StudioDiagnosticsLog.log("Test", "always-visible")
        StudioDiagnosticsLog.log("Test", "hidden-verbose", verboseOnly = true)
        val brief = StudioDiagnosticsLog.snapshotText()
        assertTrue(brief.contains("always-visible"))
        assertFalse(brief.contains("hidden-verbose"))

        StudioDiagnosticsLog.verbose = true
        StudioDiagnosticsLog.log("Test", "shown-verbose", verboseOnly = true)
        assertTrue(StudioDiagnosticsLog.snapshotText().contains("shown-verbose"))

        val report = StudioDiagnosticsLog.buildHardwareInventoryReport(
            dspBypass = true,
            verifyV6Crc = true,
            uiScalePercent = 110,
            oledBlack = true,
        )
        assertTrue(report.contains("dspBypass=true"))
        assertTrue(report.contains("uiScale=110%"))
        assertTrue(report.contains("oledBlack=true"))

        StudioDiagnosticsLog.verbose = false
        StudioDiagnosticsLog.clear()
        assertEquals("", StudioDiagnosticsLog.snapshotText())
    }
}
