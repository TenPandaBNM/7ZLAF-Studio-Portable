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
    /** Root container media ID returned by `onGetLibraryRoot`. */
    const val ROOT_ID = "zlaf:root"

    /** Top-level tab media ID listing the active playback queue. */
    const val QUEUE_ID = "zlaf:queue"

    /** Top-level tab media ID listing tracks grouped by album. */
    const val ALBUMS_ID = "zlaf:albums"

    /** Media ID prefix for browsable album containers (`zlaf:album:<sha256_16>`). */
    const val ALBUM_PREFIX = "zlaf:album:"

    /** Media ID prefix for playable track leaves (`zlaf:track:<index>:<sha256_16>`). */
    const val TRACK_PREFIX = "zlaf:track:"

    /** Default display title for the [QUEUE_ID] browse tab. */
    const val TAB_QUEUE_TITLE = "Queue"

    /** Default display title for the [ALBUMS_ID] browse tab. */
    const val TAB_ALBUMS_TITLE = "Albums"

    /** Fallback album name used when a track has no blank-free album metadata. */
    const val UNKNOWN_ALBUM_TITLE = "Unknown album"

    /** Maximum embedded artwork payload size in bytes attached to browse/track [MediaItem]s. */
    const val MAX_BROWSE_ARTWORK_BYTES = 96 * 1024

    /**
     * Pure-Kotlin projection of a [QueueItem] for JVM unit-testable browse, search, and ID
     * resolution without Android framework dependencies.
     *
     * @property index Zero-based position of the track in the playback queue.
     * @property uriKey Canonical string form of the source URI, used only to derive the opaque hash.
     * @property title Display title shown to automotive controllers.
     * @property artist Optional track artist; `null` if unavailable or blank.
     * @property albumTitle Optional album title; `null` if unavailable or blank.
     * @property trackNumber 1-based track number within the album or queue, if known.
     * @property durationMs Effective track duration in milliseconds, or `0` if unknown.
     */
    data class TrackDescriptor(
        val index: Int,
        val uriKey: String,
        val title: String,
        val artist: String?,
        val albumTitle: String?,
        val trackNumber: Int?,
        val durationMs: Long = 0L,
    )

    /**
     * Album container grouping queue tracks that share the same normalized album title.
     *
     * @property mediaId Opaque album container ID ([ALBUM_PREFIX] + 16-char SHA-256 prefix).
     * @property title Album display title (or [UNKNOWN_ALBUM_TITLE] when untagged).
     * @property artist First non-blank artist found among [tracks], or `null` if none.
     * @property tracks Ordered list of tracks belonging to this album in queue appearance order.
     */
    data class AlbumGroup(
        val mediaId: String,
        val title: String,
        val artist: String?,
        val tracks: List<TrackDescriptor>,
    )

    /**
     * Framework-agnostic representation of a node in the Android Auto browse hierarchy.
     *
     * @property mediaId Opaque Media3 identifier (`zlaf:*`).
     * @property title Primary display label.
     * @property subtitle Optional secondary label (artist for tracks/albums; `null` for tabs).
     * @property albumTitle Album title associated with track or album nodes, if applicable.
     * @property trackNumber 1-based track number for playable tracks; `null` for folders.
     * @property isBrowsable Whether the node can be expanded via `getChildren`.
     * @property isPlayable Whether the node can be directly played.
     * @property mediaType [MediaMetadata] media type constant describing this node.
     * @property durationMs Effective duration in milliseconds (`0` for non-playable containers).
     */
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

    /**
     * Builds an opaque track media ID of the form `zlaf:track:<index>:<sha256_16>`.
     *
     * @param index Zero-based queue index embedded as a fast-path lookup hint.
     * @param uriKey Raw source URI string to hash so SAF/file URIs are never leaked over Binder.
     * @return Opaque track media ID safe to expose to external controllers.
     */
    fun trackId(index: Int, uriKey: String): String =
        "$TRACK_PREFIX$index:${sha256_16(uriKey)}"

    /**
     * Builds an opaque album container ID of the form `zlaf:album:<sha256_16>` from the
     * trimmed, lowercased [albumName].
     *
     * @param albumName Album display title to normalize and hash.
     * @return Opaque album media ID.
     */
    fun albumId(albumName: String): String =
        "$ALBUM_PREFIX${sha256_16(albumName.trim().lowercase())}"

    /**
     * Validates whether [mediaId] strictly conforms to `zlaf:track:<nonNegInt>:<16 lower-hex>`.
     *
     * @param mediaId Candidate media ID from an external controller.
     * @return `true` if [mediaId] is a well-formed opaque track ID, `false` otherwise.
     */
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

    /**
     * Computes the lowercase hexadecimal encoding of the first 8 bytes (64 bits / 16 hex chars)
     * of the UTF-8 SHA-256 digest of [value].
     *
     * @param value Arbitrary string to hash.
     * @return 16-character lowercase hex digest prefix.
     */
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

    /**
     * Converts live [QueueItem] entries into pure-Kotlin [TrackDescriptor] snapshots.
     *
     * @param items Current playback queue items in display order.
     * @return Descriptors preserving queue indices and defaulting missing track numbers to `index + 1`.
     */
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

    /**
     * Builds the top-level browse tabs directly under [ROOT_ID] (Queue and Albums).
     *
     * @param queueTitle Localized title for the queue folder tab.
     * @param albumsTitle Localized title for the albums folder tab.
     * @return Two browsable folder nodes in tab order.
     */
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

    /**
     * Groups [tracks] into [AlbumGroup]s in first-seen insertion order by trimmed album title.
     *
     * @param tracks Queue track descriptors to group.
     * @param unknownAlbumTitle Fallback title for tracks with a null or blank album title.
     * @return Ordered list of album groups, each carrying its constituent tracks in queue order.
     */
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

    /**
     * Resolves the child [BrowseNode]s for [parentId] (`ROOT_ID`, `QUEUE_ID`, `ALBUMS_ID`, or a
     * specific `zlaf:album:*` container).
     *
     * @param parentId Parent container media ID requested by a controller.
     * @param tracks Current queue descriptors backing the tree.
     * @param queueTitle Localized title for the queue tab.
     * @param albumsTitle Localized title for the albums tab.
     * @param unknownAlbumTitle Fallback title for untagged albums.
     * @return Ordered child nodes, or `null` if [parentId] does not match a known container.
     */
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

    /**
     * Resolves an opaque track [mediaId] back to its current zero-based index in [tracks].
     *
     * Checks the embedded index hint in O(1) first (verifying its SHA-256 URI hash), and falls
     * back to a linear hash scan if the queue was reordered or edited after the ID was issued.
     *
     * @param mediaId Opaque track media ID (`zlaf:track:<index>:<hash>`).
     * @param tracks Current queue descriptors to search.
     * @return Matching zero-based index in [tracks], or `-1` if invalid or not found.
     */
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

    /**
     * Performs a case-insensitive substring search across track title, artist, and album title.
     *
     * @param query User or voice-assistant search query; blank queries return all [tracks].
     * @param tracks Queue descriptors to filter.
     * @return Matching descriptors in their original queue order.
     */
    fun searchTracks(query: String, tracks: List<TrackDescriptor>): List<TrackDescriptor> {
        val needle = query.trim().lowercase()
        if (needle.isEmpty()) return tracks
        return tracks.filter { track ->
            track.title.lowercase().contains(needle) ||
                (track.artist?.lowercase()?.contains(needle) == true) ||
                (track.albumTitle?.lowercase()?.contains(needle) == true)
        }
    }

    /**
     * Resolves a single [BrowseNode] for any valid browse container or opaque track [mediaId].
     *
     * @param mediaId Target node ID (`ROOT_ID`, `QUEUE_ID`, `ALBUMS_ID`, `zlaf:album:*`, or `zlaf:track:*`).
     * @param tracks Current queue descriptors.
     * @param queueTitle Localized title for the queue tab.
     * @param albumsTitle Localized title for the albums tab.
     * @param unknownAlbumTitle Fallback title for untagged albums.
     * @return Matching [BrowseNode], or `null` if [mediaId] is unknown.
     */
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

    /**
     * Creates Media3 [MediaLibraryService.LibraryParams] advertising list-item presentation for
     * both browsable and playable items, preserving any extras in [baseParams].
     *
     * @param baseParams Optional caller-supplied params whose extras are copied into the result.
     * @return Library params configured with Android Auto list content-style hints.
     */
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

    /**
     * Builds the browsable root [MediaItem] ([ROOT_ID]) returned by `onGetLibraryRoot`.
     *
     * @return Root container [MediaItem] with list-style content hints.
     */
    fun buildRootMediaItem(): MediaItem =
        buildBrowsableMediaItem(
            mediaId = ROOT_ID,
            title = "7ZLAF Player",
            subtitle = null,
            mediaType = MediaMetadata.MEDIA_TYPE_FOLDER_MIXED,
        )

    /**
     * Converts a [BrowseNode] into a Media3 [MediaItem] suitable for automotive controllers.
     *
     * @param node Logical browse tree node to materialize.
     * @param artworkData Optional encoded front-cover bytes; silently omitted if empty or larger
     * than [MAX_BROWSE_ARTWORK_BYTES].
     * @return Browsable or playable [MediaItem] carrying no raw filesystem or SAF URIs.
     */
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

    /**
     * Convenience factory that creates a playable [MediaItem] directly from a [QueueItem] at
     * queue position [index], using an opaque [trackId].
     *
     * @param index Zero-based queue position.
     * @param item Backing queue entry.
     * @param artworkData Optional encoded front-cover bytes (omitted if empty or exceeding
     * [MAX_BROWSE_ARTWORK_BYTES]).
     * @return Playable [MediaItem] with populated music metadata and no raw URI.
     */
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

    /**
     * Builds a browsable folder/album [MediaItem] with list-item style extras and an artwork
     * payload capped at [MAX_BROWSE_ARTWORK_BYTES] to stay within Binder transaction budgets.
     */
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

    /**
     * Builds a playable music [MediaItem] with positive-only track numbering and an artwork
     * payload capped at [MAX_BROWSE_ARTWORK_BYTES].
     */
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
