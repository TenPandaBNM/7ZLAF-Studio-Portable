package com.github.tenpandabnm.zlafplayer.decoder

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Test

class FlatTagJsonTest {
    @Test
    fun parsesSimpleFlatObject() {
        val parsed = FlatTagJson.parse("""{"artist": "JUnit", "title": "Tagged Copy"}""")
        assertFalse(parsed.isEmpty())
        assertEquals("Tagged Copy", parsed["title"])
    }
}