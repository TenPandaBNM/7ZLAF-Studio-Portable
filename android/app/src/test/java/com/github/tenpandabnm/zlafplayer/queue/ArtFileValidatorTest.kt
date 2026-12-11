package com.github.tenpandabnm.zlafplayer.queue

import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class ArtFileValidatorTest {
    @Test
    fun acceptsValidSidecarNames() {
        assertTrue(ArtFileValidator.isValidBasename("cover.7zart"))
        assertTrue(ArtFileValidator.isValidBasename("Cover.7ZART"))
        assertTrue(ArtFileValidator.isValidBasename("album_cover.jpeg"))
    }

    @Test
    fun rejectsPathTraversalAndControlCharacters() {
        assertFalse(ArtFileValidator.isValidBasename(""))
        assertFalse(ArtFileValidator.isValidBasename("."))
        assertFalse(ArtFileValidator.isValidBasename(".."))
        assertFalse(ArtFileValidator.isValidBasename("../cover.7zart"))
        assertFalse(ArtFileValidator.isValidBasename("sub/cover.7zart"))
        assertFalse(ArtFileValidator.isValidBasename("C:cover.7zart"))
        assertFalse(ArtFileValidator.isValidBasename("cover\u0000.7zart"))
        assertFalse(ArtFileValidator.isValidBasename("cover.txt"))
    }
}