package com.github.tenpandabnm.zlafplayer.ui

import androidx.compose.ui.graphics.Color
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotEquals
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
}
