package com.github.tenpandabnm.zlafplayer

import com.github.tenpandabnm.zlafplayer.ui.AndroidDesignPalettes
import com.github.tenpandabnm.zlafplayer.ui.AndroidDesignScheme
import com.github.tenpandabnm.zlafplayer.ui.AndroidThemeMode
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class ExpressiveUiTest {
    @Test
    fun expressiveRequiresAndroid16OrNewer() {
        assertFalse(supportsExpressiveUi(35))
        assertTrue(supportsExpressiveUi(36))
        assertTrue(supportsExpressiveUi(37))
    }

    @Test
    fun autoSchemeMapsEverySupportedAndroid8PlusApiLevelToAuthenticEra() {
        assertEquals(AndroidDesignScheme.ANDROID_8_OREO_MATERIAL_1, AndroidDesignScheme.AUTO.resolve(26))
        assertEquals(AndroidDesignScheme.ANDROID_8_OREO_MATERIAL_1, AndroidDesignScheme.AUTO.resolve(27))
        assertEquals(AndroidDesignScheme.ANDROID_9_PIE, AndroidDesignScheme.AUTO.resolve(28))
        assertEquals(AndroidDesignScheme.ANDROID_10_MATERIAL_2, AndroidDesignScheme.AUTO.resolve(29))
        assertEquals(AndroidDesignScheme.ANDROID_10_MATERIAL_2, AndroidDesignScheme.AUTO.resolve(30))
        assertEquals(AndroidDesignScheme.ANDROID_12_MATERIAL_YOU, AndroidDesignScheme.AUTO.resolve(31))
        assertEquals(AndroidDesignScheme.ANDROID_12_MATERIAL_YOU, AndroidDesignScheme.AUTO.resolve(34))
        assertEquals(AndroidDesignScheme.ANDROID_12_MATERIAL_YOU, AndroidDesignScheme.AUTO.resolve(35))
        assertEquals(AndroidDesignScheme.ANDROID_16_EXPRESSIVE, AndroidDesignScheme.AUTO.resolve(36))
    }

    @Test
    fun everyDesignSchemeProvidesDistinctDarkAndLightPalettesAndEraGeometry() {
        assertTrue(AndroidThemeMode.DARK.resolveIsDark(false))
        assertFalse(AndroidThemeMode.LIGHT.resolveIsDark(true))
        assertTrue(AndroidThemeMode.SYSTEM.resolveIsDark(true))
        assertFalse(AndroidThemeMode.SYSTEM.resolveIsDark(false))

        for (scheme in AndroidDesignScheme.entries.filter { it != AndroidDesignScheme.AUTO }) {
            val dark = AndroidDesignPalettes.colorSchemeFor(scheme, isDark = true, context = null, sdkInt = 28)
            val light = AndroidDesignPalettes.colorSchemeFor(scheme, isDark = false, context = null, sdkInt = 28)
            assertNotEquals("Dark and Light backgrounds must differ for $scheme", dark.background, light.background)
            assertNotEquals("Dark and Light onBackground must differ for $scheme", dark.onBackground, light.onBackground)

            val metrics = AndroidDesignPalettes.metricsFor(scheme, sdkInt = 28)
            assertTrue(metrics.groupOuterRadiusDp >= 2)
            assertTrue(metrics.buttonRadiusDp >= 2)
        }

        assertTrue(AndroidDesignPalettes.metricsFor(AndroidDesignScheme.ANDROID_16_EXPRESSIVE, 36).useSegmentedGroups)
        assertEquals(4, AndroidDesignPalettes.metricsFor(AndroidDesignScheme.ANDROID_8_OREO_MATERIAL_1, 26).groupOuterRadiusDp)
        assertEquals(2, AndroidDesignPalettes.metricsFor(AndroidDesignScheme.ANDROID_4_HOLO, 26).groupOuterRadiusDp)
    }
}
