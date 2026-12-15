package com.github.tenpandabnm.zlafplayer.ui

import java.io.File
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class AboutLicensesTest {
    @Test
    fun summaryDisclosesEveryShippedLicence() {
        val text = AboutLicenses.summary()
        assertTrue(text.contains("MIT License"))
        assertTrue(text.contains("TenPandaBNM, AceHercules1196 and 7ZLAF Studio contributors"))
        assertTrue(text.contains("Caveat"))
        assertTrue(text.contains("0BSD"))
        assertTrue(text.contains("Apache License 2.0"))
        assertTrue(text.contains("MediaCodec"))
        assertFalse(text.contains("not been published yet"))
        assertEquals("Licences", AboutLicenses.SUMMARY_LINES.first())
    }

    @Test
    fun bundledLicenseAssetCoversEveryRuntimeDependency() {
        val asset = File("src/main/assets/${AboutLicenses.ASSET_NAME}")
        assertTrue("Bundled licence asset is missing", asset.exists())
        val body = asset.readText()
        for (needle in listOf("MIT License", "TenPandaBNM, AceHercules1196", "Caveat", "XZ for Java", "0BSD", "Apache License", "AndroidX", "Kotlin", "Media3")) {
            assertTrue("Asset must mention $needle", body.contains(needle))
        }
    }
}
