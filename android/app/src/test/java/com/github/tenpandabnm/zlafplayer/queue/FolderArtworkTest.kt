package com.github.tenpandabnm.zlafplayer.queue

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class FolderArtworkTest {
    @Test
    fun prefersMatchingImageThenNamedCoverThenLargestImage() {
        val exact = FolderFile("1", "IM NAYEON.png", 20)
        val cover7z = FolderFile("5", "cover.7zart", 25)
        val cover = FolderFile("2", "cover.jpg", 30)
        val other = FolderFile("3", "other.jpg", 100)
        assertEquals(exact, findFolderArtwork("IM NAYEON.ogg", listOf(other, cover, exact)))
        assertEquals(cover7z, findFolderArtwork("track.ogg", listOf(other, cover, cover7z)))
        assertEquals(cover, findFolderArtwork("track.ogg", listOf(other, cover)))
        assertEquals(other, findFolderArtwork("track.ogg", listOf(other, exact)))
        assertNull(findFolderArtwork("track.ogg", listOf(FolderFile("4", "track.txt", 1))))
    }
}
