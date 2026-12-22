package com.github.tenpandabnm.zlafplayer.player

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class AndroidAutoBrowseTreeTest {
    private val sampleTracks = listOf(
        AndroidAutoBrowseTree.TrackDescriptor(
            index = 0,
            uriKey = "content://com.android.externalstorage.documents/tree/primary%3AMusic/document/01.7zlaf#track=1",
            title = "Opening Theme",
            artist = "Artist A",
            albumTitle = "Album One",
            trackNumber = 1,
            durationMs = 123_000L,
        ),
        AndroidAutoBrowseTree.TrackDescriptor(
            index = 1,
            uriKey = "content://com.android.externalstorage.documents/tree/primary%3AMusic/document/02.flac",
            title = "Night Drive",
            artist = "Artist B",
            albumTitle = "Album One",
            trackNumber = 2,
            durationMs = 240_000L,
        ),
        AndroidAutoBrowseTree.TrackDescriptor(
            index = 2,
            uriKey = "file:///storage/emulated/0/Music/single.mp3",
            title = "Loose Single",
            artist = "Artist C",
            albumTitle = null,
            trackNumber = 1,
            durationMs = 180_000L,
        ),
    )

    @Test
    fun rootReturnsQueueFirstAndAlbumsSecond() {
        val root = AndroidAutoBrowseTree.rootNodes()
        assertEquals(2, root.size)
        assertEquals(AndroidAutoBrowseTree.QUEUE_ID, root[0].mediaId)
        assertEquals("Queue", root[0].title)
        assertTrue(root[0].isBrowsable)
        assertFalse(root[0].isPlayable)

        assertEquals(AndroidAutoBrowseTree.ALBUMS_ID, root[1].mediaId)
        assertEquals("Albums", root[1].title)
        assertTrue(root[1].isBrowsable)
        assertFalse(root[1].isPlayable)
    }

    @Test
    fun trackIdsAreOpaqueAndSafFree() {
        for (track in sampleTracks) {
            val id = AndroidAutoBrowseTree.trackId(track.index, track.uriKey)
            assertTrue("Expected opaque track ID, got $id", AndroidAutoBrowseTree.isOpaqueTrackId(id))
            assertFalse("Track ID leaked content:// scheme: $id", id.contains("content:"))
            assertFalse("Track ID leaked file:// scheme: $id", id.contains("file:"))
            assertFalse("Track ID leaked SAF path: $id", id.contains("externalstorage"))
            assertFalse("Track ID leaked #track fragment: $id", id.contains("#track"))
            val parts = id.removePrefix(AndroidAutoBrowseTree.TRACK_PREFIX).split(':')
            assertEquals(2, parts.size)
            assertEquals(track.index, parts[0].toInt())
            assertEquals(16, parts[1].length)
        }
        assertFalse(AndroidAutoBrowseTree.isOpaqueTrackId("content://foo/bar"))
        assertFalse(AndroidAutoBrowseTree.isOpaqueTrackId("zlaf:track:-1:0123456789abcdef"))
        assertFalse(AndroidAutoBrowseTree.isOpaqueTrackId("zlaf:track:0:short"))
        assertFalse(AndroidAutoBrowseTree.isOpaqueTrackId("zlaf:track:0:ZZZZZZZZZZZZZZZZ"))
    }

    @Test
    fun albumsGroupingAndChildrenMatchTracks() {
        val albums = AndroidAutoBrowseTree.childrenNodes(AndroidAutoBrowseTree.ALBUMS_ID, sampleTracks)
        assertNotNull(albums)
        assertEquals(2, albums!!.size)
        assertEquals("Album One", albums[0].title)
        assertEquals("Artist A", albums[0].subtitle)
        assertTrue(albums[0].isBrowsable)
        assertEquals(AndroidAutoBrowseTree.UNKNOWN_ALBUM_TITLE, albums[1].title)

        val albumOneTracks = AndroidAutoBrowseTree.childrenNodes(albums[0].mediaId, sampleTracks)
        assertNotNull(albumOneTracks)
        assertEquals(2, albumOneTracks!!.size)
        assertEquals("Opening Theme", albumOneTracks[0].title)
        assertEquals("Night Drive", albumOneTracks[1].title)
        assertTrue(albumOneTracks.all { !it.isBrowsable && it.isPlayable })

        assertNull(AndroidAutoBrowseTree.childrenNodes("zlaf:unknown:id", sampleTracks))
    }

    @Test
    fun resolveTrackIndexHandlesExactReorderedAndInvalidIds() {
        val track1Id = AndroidAutoBrowseTree.trackId(1, sampleTracks[1].uriKey)
        assertEquals(1, AndroidAutoBrowseTree.resolveTrackIndex(track1Id, sampleTracks))

        // Simulate reordered queue where original track 1 moved to index 0.
        val reordered = listOf(sampleTracks[1], sampleTracks[0], sampleTracks[2])
        assertEquals(0, AndroidAutoBrowseTree.resolveTrackIndex(track1Id, reordered))

        assertEquals(-1, AndroidAutoBrowseTree.resolveTrackIndex("zlaf:track:99:deadbeef01234567", sampleTracks))
        assertEquals(-1, AndroidAutoBrowseTree.resolveTrackIndex("content://raw/uri", sampleTracks))
        assertEquals(-1, AndroidAutoBrowseTree.resolveTrackIndex(null, sampleTracks))
    }

    @Test
    fun searchMatchesTitleArtistAndAlbumCaseInsensitively() {
        assertEquals(1, AndroidAutoBrowseTree.searchTracks("night", sampleTracks).size)
        assertEquals(1, AndroidAutoBrowseTree.searchTracks("artist c", sampleTracks).size)
        assertEquals(2, AndroidAutoBrowseTree.searchTracks("album one", sampleTracks).size)
        assertEquals(3, AndroidAutoBrowseTree.searchTracks("   ", sampleTracks).size)
        assertEquals(0, AndroidAutoBrowseTree.searchTracks("nonexistent", sampleTracks).size)
    }

    @Test
    fun automotiveCallerVerifierDigestChecksFailClosed() {
        assertTrue(
            AutomotiveCallerVerifier.isAllowedDigest(
                AutomotiveCallerVerifier.PKG_ANDROID_AUTO,
                setOf("FDB00C43DBDE8B51CB312AA81D3B5FA17713ADB94B28F598D77F8EB89DACEEDF"),
            ),
        )
        assertTrue(
            AutomotiveCallerVerifier.isAllowedDigest(
                AutomotiveCallerVerifier.PKG_GMS,
                setOf("f0fd6c5b410f25cb25c3b53346c8972fae30f8ee7411df910480ad6b2d60db83"),
            ),
        )
        assertFalse(
            AutomotiveCallerVerifier.isAllowedDigest(
                AutomotiveCallerVerifier.PKG_ANDROID_AUTO,
                setOf("0000000000000000000000000000000000000000000000000000000000000000"),
            ),
        )
        assertFalse(
            AutomotiveCallerVerifier.isAllowedDigest(
                "com.example.spoofed",
                setOf("FDB00C43DBDE8B51CB312AA81D3B5FA17713ADB94B28F598D77F8EB89DACEEDF"),
            ),
        )
        assertFalse(
            AutomotiveCallerVerifier.isAllowedDigest(
                AutomotiveCallerVerifier.PKG_CAR_ASSISTANT,
                emptySet(),
            ),
        )
    }
}
