package com.github.tenpandabnm.zlafplayer.player

import android.os.Bundle
import androidx.media3.common.MediaItem
import androidx.media3.common.MediaMetadata
import androidx.media3.session.MediaConstants
import androidx.media3.session.MediaLibraryService
import com.github.tenpandabnm.zlafplayer.queue.QueueItem
import java.security.MessageDigest

/**
 * Pure-Kotlin + Media3 browse tree for Android Auto / automotive controllers.
 *
 * All exposed [MediaItem]s use opaque SAF-free IDs (`zlaf:track:<index>:<sha256_16>`) and NEVER
 * carry raw `content://` or `file://` URIs.
 */
object AndroidAutoBrowseTree {
    const val ROOT_ID = "zlaf:root"
    const val QUEUE_ID = "zlaf:queue"
    const val ALBUMS_ID = "zlaf:albums"
    const val ALBUM_PREFIX = "zlaf:album:"
    const val TRACK_PREFIX = "zlaf:track:"

    const val TAB_QUEUE_TITLE = "Queue"
    const val TAB_ALBUMS_TITLE = "Albums"
    const val UNKNOWN_ALBUM_TITLE = "Unknown album"
    const val MAX_BROWSE_ARTWORK_BYTES = 96 * 1024

    /** Pure-Kotlin projection of a [QueueItem] for JVM unit-testable browse/search/resolution. */
    data class TrackDescriptor(
        val index: Int,
        val uriKey: String,
        val title: String,
        val artist: String?,
        val albumTitle: String?,
        val trackNumber: Int?,
        val durationMs: Long = 0L,
    )

    data class AlbumGroup(
        val mediaId: String,
        val title: String,
        val artist: String?,
        val tracks: List<TrackDescriptor>,
    )

    data class BrowseNode(
        val mediaId: String,
        val title: String,
        val subtitle: String?,
        val albumTitle: String?,
        val trackNumber: Int?,
        val isBrowsable: Boolean,
        val isPlayable: Boolean,
        val mediaType: Int,
        val durationMs: Long = 0L,
    )

    fun trackId(index: Int, uriKey: String): String =
        "$TRACK_PREFIX$index:${sha256_16(uriKey)}"

    fun albumId(albumName: String): String =
        "$ALBUM_PREFIX${sha256_16(albumName.trim().lowercase())}"

    fun isOpaqueTrackId(mediaId: String?): Boolean {
        if (mediaId.isNullOrBlank() || !mediaId.startsWith(TRACK_PREFIX)) return false
        val rest = mediaId.removePrefix(TRACK_PREFIX)
        val sep = rest.indexOf(':')
        if (sep <= 0 || sep >= rest.lastIndex) return false
        val indexPart = rest.substring(0, sep)
        val hashPart = rest.substring(sep + 1)
        return indexPart.toIntOrNull() != null &&
            indexPart.toInt() >= 0 &&
            hashPart.length == 16 &&
            hashPart.all { it in '0'..'9' || it in 'a'..'f' }
    }

    fun sha256_16(value: String): String {
        val digest = MessageDigest.getInstance("SHA-256").digest(value.toByteArray(Charsets.UTF_8))
        val out = CharArray(16)
        for (i in 0 until 8) {
            val b = digest[i].toInt() and 0xFF
            out[i * 2] = HEX_LOWER[b ushr 4]
            out[i * 2 + 1] = HEX_LOWER[b and 0x0F]
        }
        return String(out)
    }

    fun toDescriptors(items: List<QueueItem>): List<TrackDescriptor> =
        items.mapIndexed { index, item ->
            TrackDescriptor(
                index = index,
                uriKey = item.uri.toString(),
                title = item.displayTitle,
                artist = item.trackArtist?.takeIf(String::isNotBlank),
                albumTitle = item.albumTitle?.takeIf(String::isNotBlank),
                trackNumber = item.trackIndex ?: (index + 1),
                durationMs = item.effectiveDurationMs,
            )
        }

    fun rootNodes(
        queueTitle: String = TAB_QUEUE_TITLE,
        albumsTitle: String = TAB_ALBUMS_TITLE,
    ): List<BrowseNode> = listOf(
        BrowseNode(
            mediaId = QUEUE_ID,
            title = queueTitle,
            subtitle = null,
            albumTitle = null,
            trackNumber = null,
            isBrowsable = true,
            isPlayable = false,
            mediaType = MediaMetadata.MEDIA_TYPE_FOLDER_PLAYLISTS,
        ),
        BrowseNode(
            mediaId = ALBUMS_ID,
            title = albumsTitle,
            subtitle = null,
            albumTitle = null,
            trackNumber = null,
            isBrowsable = true,
            isPlayable = false,
            mediaType = MediaMetadata.MEDIA_TYPE_FOLDER_ALBUMS,
        ),
    )

    fun groupAlbums(
        tracks: List<TrackDescriptor>,
        unknownAlbumTitle: String = UNKNOWN_ALBUM_TITLE,
    ): List<AlbumGroup> {
        val grouped = LinkedHashMap<String, MutableList<TrackDescriptor>>()
        for (track in tracks) {
            val albumName = track.albumTitle?.trim()?.takeIf(String::isNotEmpty) ?: unknownAlbumTitle
            grouped.getOrPut(albumName) { mutableListOf() }.add(track)
        }
        return grouped.entries.map { (name, albumTracks) ->
            val firstArtist = albumTracks.firstNotNullOfOrNull { it.artist?.takeIf(String::isNotBlank) }
            AlbumGroup(
                mediaId = albumId(name),
                title = name,
                artist = firstArtist,
                tracks = albumTracks,
            )
        }
    }

    fun childrenNodes(
        parentId: String,
        tracks: List<TrackDescriptor>,
        queueTitle: String = TAB_QUEUE_TITLE,
        albumsTitle: String = TAB_ALBUMS_TITLE,
        unknownAlbumTitle: String = UNKNOWN_ALBUM_TITLE,
    ): List<BrowseNode>? = when {
        parentId == ROOT_ID -> rootNodes(queueTitle, albumsTitle)
        parentId == QUEUE_ID -> tracks.map(::trackToNode)
        parentId == ALBUMS_ID -> groupAlbums(tracks, unknownAlbumTitle).map(::albumToNode)
        parentId.startsWith(ALBUM_PREFIX) -> {
            val group = groupAlbums(tracks, unknownAlbumTitle).firstOrNull { it.mediaId == parentId }
            group?.tracks?.map(::trackToNode)
        }
        else -> null
    }

    fun resolveTrackIndex(mediaId: String?, tracks: List<TrackDescriptor>): Int {
        if (mediaId == null || !isOpaqueTrackId(mediaId)) return -1
        val rest = mediaId.removePrefix(TRACK_PREFIX)
        val sep = rest.indexOf(':')
        val hintIdx = rest.substring(0, sep).toIntOrNull() ?: return -1
        val targetHash = rest.substring(sep + 1)

        val hinted = tracks.getOrNull(hintIdx)
        if (hinted != null && sha256_16(hinted.uriKey) == targetHash) {
            return hintIdx
        }
        return tracks.indexOfFirst { sha256_16(it.uriKey) == targetHash }
    }

    fun searchTracks(query: String, tracks: List<TrackDescriptor>): List<TrackDescriptor> {
        val needle = query.trim().lowercase()
        if (needle.isEmpty()) return tracks
        return tracks.filter { track ->
            track.title.lowercase().contains(needle) ||
                (track.artist?.lowercase()?.contains(needle) == true) ||
                (track.albumTitle?.lowercase()?.contains(needle) == true)
        }
    }

    fun resolveItemNode(
        mediaId: String,
        tracks: List<TrackDescriptor>,
        queueTitle: String = TAB_QUEUE_TITLE,
        albumsTitle: String = TAB_ALBUMS_TITLE,
        unknownAlbumTitle: String = UNKNOWN_ALBUM_TITLE,
    ): BrowseNode? = when {
        mediaId == ROOT_ID -> BrowseNode(
            mediaId = ROOT_ID,
            title = "7ZLAF Player",
            subtitle = null,
            albumTitle = null,
            trackNumber = null,
            isBrowsable = true,
            isPlayable = false,
            mediaType = MediaMetadata.MEDIA_TYPE_FOLDER_MIXED,
        )
        mediaId == QUEUE_ID -> rootNodes(queueTitle, albumsTitle)[0]
        mediaId == ALBUMS_ID -> rootNodes(queueTitle, albumsTitle)[1]
        mediaId.startsWith(ALBUM_PREFIX) ->
            groupAlbums(tracks, unknownAlbumTitle).firstOrNull { it.mediaId == mediaId }?.let(::albumToNode)
        isOpaqueTrackId(mediaId) -> {
            val idx = resolveTrackIndex(mediaId, tracks)
            tracks.getOrNull(idx)?.let(::trackToNode)
        }
        else -> null
    }

    fun buildRootParams(baseParams: MediaLibraryService.LibraryParams? = null): MediaLibraryService.LibraryParams {
        val extras = Bundle(baseParams?.extras ?: Bundle()).apply {
            putInt(
                MediaConstants.EXTRAS_KEY_CONTENT_STYLE_BROWSABLE,
                MediaConstants.EXTRAS_VALUE_CONTENT_STYLE_LIST_ITEM,
            )
            putInt(
                MediaConstants.EXTRAS_KEY_CONTENT_STYLE_PLAYABLE,
                MediaConstants.EXTRAS_VALUE_CONTENT_STYLE_LIST_ITEM,
            )
        }
        return MediaLibraryService.LibraryParams.Builder()
            .setExtras(extras)
            .build()
    }

    fun buildRootMediaItem(): MediaItem =
        buildBrowsableMediaItem(
            mediaId = ROOT_ID,
            title = "7ZLAF Player",
            subtitle = null,
            mediaType = MediaMetadata.MEDIA_TYPE_FOLDER_MIXED,
        )

    fun buildMediaItem(
        node: BrowseNode,
        artworkData: ByteArray? = null,
    ): MediaItem =
        if (node.isBrowsable) {
            buildBrowsableMediaItem(
                mediaId = node.mediaId,
                title = node.title,
                subtitle = node.subtitle,
                mediaType = node.mediaType,
                artworkData = artworkData,
            )
        } else {
            buildPlayableMediaItem(
                mediaId = node.mediaId,
                title = node.title,
                artist = node.subtitle,
                albumTitle = node.albumTitle,
                trackNumber = node.trackNumber,
                artworkData = artworkData,
            )
        }

    fun buildTrackMediaItem(
        index: Int,
        item: QueueItem,
        artworkData: ByteArray? = null,
    ): MediaItem = buildPlayableMediaItem(
        mediaId = trackId(index, item.uri.toString()),
        title = item.displayTitle,
        artist = item.trackArtist?.takeIf(String::isNotBlank),
        albumTitle = item.albumTitle?.takeIf(String::isNotBlank),
        trackNumber = item.trackIndex ?: (index + 1),
        artworkData = artworkData,
    )

    private fun buildBrowsableMediaItem(
        mediaId: String,
        title: String,
        subtitle: String?,
        mediaType: Int,
        artworkData: ByteArray? = null,
    ): MediaItem {
        val styleExtras = Bundle().apply {
            putInt(
                MediaConstants.EXTRAS_KEY_CONTENT_STYLE_BROWSABLE,
                MediaConstants.EXTRAS_VALUE_CONTENT_STYLE_LIST_ITEM,
            )
            putInt(
                MediaConstants.EXTRAS_KEY_CONTENT_STYLE_PLAYABLE,
                MediaConstants.EXTRAS_VALUE_CONTENT_STYLE_LIST_ITEM,
            )
        }
        val metadata = MediaMetadata.Builder()
            .setTitle(title)
            .setArtist(subtitle)
            .setIsBrowsable(true)
            .setIsPlayable(false)
            .setMediaType(mediaType)
            .setExtras(styleExtras)
            .apply {
                val safeArt = artworkData?.takeIf { it.isNotEmpty() && it.size <= MAX_BROWSE_ARTWORK_BYTES }
                if (safeArt != null) {
                    setArtworkData(safeArt, MediaMetadata.PICTURE_TYPE_FRONT_COVER)
                }
            }
            .build()
        return MediaItem.Builder()
            .setMediaId(mediaId)
            .setMediaMetadata(metadata)
            .build()
    }

    private fun buildPlayableMediaItem(
        mediaId: String,
        title: String,
        artist: String?,
        albumTitle: String?,
        trackNumber: Int?,
        artworkData: ByteArray? = null,
    ): MediaItem {
        val metadata = MediaMetadata.Builder()
            .setTitle(title)
            .setArtist(artist)
            .setAlbumTitle(albumTitle)
            .apply {
                if (trackNumber != null && trackNumber > 0) setTrackNumber(trackNumber)
                val safeArt = artworkData?.takeIf { it.isNotEmpty() && it.size <= MAX_BROWSE_ARTWORK_BYTES }
                if (safeArt != null) {
                    setArtworkData(safeArt, MediaMetadata.PICTURE_TYPE_FRONT_COVER)
                }
            }
            .setIsBrowsable(false)
            .setIsPlayable(true)
            .setMediaType(MediaMetadata.MEDIA_TYPE_MUSIC)
            .build()
        return MediaItem.Builder()
            .setMediaId(mediaId)
            .setMediaMetadata(metadata)
            .build()
    }

    private fun trackToNode(track: TrackDescriptor): BrowseNode = BrowseNode(
        mediaId = trackId(track.index, track.uriKey),
        title = track.title,
        subtitle = track.artist,
        albumTitle = track.albumTitle,
        trackNumber = track.trackNumber,
        isBrowsable = false,
        isPlayable = true,
        mediaType = MediaMetadata.MEDIA_TYPE_MUSIC,
        durationMs = track.durationMs,
    )

    private fun albumToNode(album: AlbumGroup): BrowseNode = BrowseNode(
        mediaId = album.mediaId,
        title = album.title,
        subtitle = album.artist,
        albumTitle = album.title,
        trackNumber = null,
        isBrowsable = true,
        isPlayable = false,
        mediaType = MediaMetadata.MEDIA_TYPE_ALBUM,
    )

    private val HEX_LOWER = "0123456789abcdef".toCharArray()
}
