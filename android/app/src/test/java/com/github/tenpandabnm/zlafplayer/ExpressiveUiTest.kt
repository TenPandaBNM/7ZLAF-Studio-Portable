package com.github.tenpandabnm.zlafplayer

import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class ExpressiveUiTest {
    @Test
    fun expressiveRequiresAndroid16OrNewer() {
        assertFalse(supportsExpressiveUi(35))
        assertTrue(supportsExpressiveUi(36))
        assertTrue(supportsExpressiveUi(37))
    }
}
