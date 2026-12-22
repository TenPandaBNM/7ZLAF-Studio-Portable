package com.github.tenpandabnm.zlafplayer.queue

import android.content.Context
import android.net.Uri
import com.github.tenpandabnm.zlafplayer.decoder.AlbumManifestParser
import org.json.JSONArray
import org.json.JSONObject

data class QueueItem(
    val uri: Uri,
    val name: String,
    val artworkUri: Uri? = null,
    val treeUri: Uri? = null,
    val parentDocumentId: String? = null,
    val containerUri: String? = null,
    val trackIndex: Int? = null,
    val startSample: Long = 0L,
    val endSample: Long = 0L,
    val artId: String? = null,
    val replaygainTrackDb: Double? = null,
    val replaygainTrackPeak: Double? = null,
    val replaygainAlbumDb: Double? = null,
    val replaygainAlbumPeak: Double? = null,
    val albumTotalSamples: Long = 0L,
    val albumTitle: String? = null,
    val trackArtist: String? = null,
    val sampleRate: Int = 0,
    val durationFrames: Long = 0L,
    val trackTitle: String? = null,
    val durationMs: Long = 0L,
) {
    val isVirtualAlbumTrack: Boolean get() = trackIndex != null && containerUri != null
    val displayTitle: String get() = trackTitle?.takeIf(String::isNotBlank) ?: name
    val effectiveDurationMs: Long
        get() = when {
            durationMs > 0L -> durationMs
            sampleRate > 0 && durationFrames > 0L -> (durationFrames * 1_000L) / sampleRate.toLong()
            else -> 0L
        }

    /** Returns the container URI string suitable for SAF `openFileDescriptor` calls. */
    fun effectiveContainerUriString(): String =
        containerUri ?: VirtualTrackUri.stripVirtualSuffix(uri.toString())

    /** True when [other] belongs to the exact same `7ZLAF\x06` container. */
    fun sameContainerAs(other: QueueItem): Boolean =
        isVirtualAlbumTrack && other.isVirtualAlbumTrack && containerUri == other.containerUri
}

/** Pure-Kotlin virtual track expansion record (unit-testable without `android.net.Uri`). */
data class ExpandedTrackRecord(
    val virtualUriString: String,
    val containerUriString: String,
    val displayName: String,
    val trackIndex: Int,
    val startSample: Long,
    val endSample: Long,
    val artId: String?,
    val replaygainTrackDb: Double?,
    val replaygainTrackPeak: Double?,
    val replaygainAlbumDb: Double?,
    val replaygainAlbumPeak: Double?,
    val albumTotalSamples: Long,
    val albumTitle: String?,
    val trackArtist: String?,
    val sampleRate: Int = 0,
    val durationFrames: Long = 0L,
    val trackTitle: String? = null,
    val durationMs: Long = 0L,
)

object AlbumQueueExpander {
    /**
     * Expands a parsed `7ZLAF\x06` manifest into virtual `#track=N` entries.
     * Preserves literal `#` characters in [containerUriString] via [VirtualTrackUri].
     */
    fun expand(
        containerUriString: String,
        fallbackName: String,
        manifest: AlbumManifestParser.AlbumManifest,
    ): List<ExpandedTrackRecord> {
        val baseUri = VirtualTrackUri.stripVirtualSuffix(containerUriString)
        val stem = fallbackName.substringBeforeLast('.').ifBlank { fallbackName }
        val albumMeta = manifest.albumMetadata
        val totalSamples = manifest.audio.totalSamples
        val fallbackArtId = manifest.primaryArtwork(null)?.id
        return manifest.tracks.mapIndexed { pos, track ->
            val trackTitle = track.title?.takeIf(String::isNotBlank)
                ?: if (manifest.tracks.size == 1) stem else "$stem — Track ${track.index}"
            val virtualUri = VirtualTrackUri.format(baseUri, track.index)
            val resolvedArtId = track.artId?.takeIf(String::isNotBlank) ?: fallbackArtId
            val effectiveTrackIdx = if (manifest.tracks.isNotEmpty()) track.index else pos
            val trackSr = track.sampleRate.takeIf { it > 0 } ?: manifest.audio.sampleRate
            val trackFrames = (track.endSample - track.startSample).coerceAtLeast(0L)
            val trackDurMs = if (trackSr > 0 && trackFrames > 0L) (trackFrames * 1_000L) / trackSr.toLong() else 0L
            ExpandedTrackRecord(
                virtualUriString = virtualUri,
                containerUriString = baseUri,
                displayName = trackTitle,
                trackIndex = effectiveTrackIdx,
                startSample = track.startSample,
                endSample = track.endSample,
                artId = resolvedArtId,
                replaygainTrackDb = track.replaygainTrackDb,
                replaygainTrackPeak = track.replaygainTrackPeak,
                replaygainAlbumDb = albumMeta.replaygainAlbumDb,
                replaygainAlbumPeak = albumMeta.replaygainAlbumPeak,
                albumTotalSamples = totalSamples,
                albumTitle = albumMeta.album,
                trackArtist = track.artist ?: albumMeta.albumArtist,
                sampleRate = trackSr,
                durationFrames = trackFrames,
                trackTitle = track.title?.takeIf(String::isNotBlank),
                durationMs = trackDurMs,
            )
        }
    }

    fun toQueueItems(
        containerUri: Uri,
        fallbackName: String,
        manifest: AlbumManifestParser.AlbumManifest,
        artworkUri: Uri? = null,
        treeUri: Uri? = null,
        parentDocumentId: String? = null,
    ): List<QueueItem> =
        expand(containerUri.toString(), fallbackName, manifest).map { rec ->
            // Encode any literal '#' in the container path ONLY when building the Android Uri so
            // Uri.parse() preserves the path and places only `#track=N` in fragment.
            val androidSafeVirtual = VirtualTrackUri.format(
                VirtualTrackUri.encodeHashesForAndroidUri(rec.containerUriString),
                rec.trackIndex,
            )
            QueueItem(
                uri = Uri.parse(androidSafeVirtual),
                name = rec.displayName,
                artworkUri = artworkUri,
                treeUri = treeUri,
                parentDocumentId = parentDocumentId,
                containerUri = rec.containerUriString,
                trackIndex = rec.trackIndex,
                startSample = rec.startSample,
                endSample = rec.endSample,
                artId = rec.artId,
                replaygainTrackDb = rec.replaygainTrackDb,
                replaygainTrackPeak = rec.replaygainTrackPeak,
                replaygainAlbumDb = rec.replaygainAlbumDb,
                replaygainAlbumPeak = rec.replaygainAlbumPeak,
                albumTotalSamples = rec.albumTotalSamples,
                albumTitle = rec.albumTitle,
                trackArtist = rec.trackArtist,
                sampleRate = rec.sampleRate,
                durationFrames = rec.durationFrames,
                trackTitle = rec.trackTitle,
                durationMs = rec.durationMs,
            )
        }
}

class QueueStore(context: Context) {
    private val prefs = context.getSharedPreferences("queue", Context.MODE_PRIVATE)

    fun load(defaultItems: List<QueueItem> = emptyList()): List<QueueItem> {
        val raw = prefs.getString("items", null)
        val savedItems = if (raw != null) {
            try {
                parse(raw)
            } catch (_: Exception) {
                prefs.edit().remove("items").apply()
                emptyList()
            }
        } else {
            emptyList()
        }
        if (prefs.getBoolean("queue_initialized", false)) return savedItems

        val initialItems = savedItems.ifEmpty { defaultItems }
        save(initialItems)
        return initialItems
    }

    private fun parse(raw: String): List<QueueItem> {
        val array = JSONArray(raw)
        return buildList {
            for (i in 0 until array.length()) {
                when (val item = array.get(i)) {
                    is JSONObject -> {
                        val rawUri = item.optString("uri").takeIf(String::isNotBlank) ?: continue
                        val uri = Uri.parse(rawUri)
                        val name = item.optString("name")
                            .takeIf(String::isNotBlank)
                            ?: uri.lastPathSegment?.substringAfterLast('/')?.takeIf(String::isNotBlank)
                            ?: "Track"
                        val artworkUri = item.optString("artworkUri").takeIf(String::isNotBlank)?.let(Uri::parse)
                        val treeUri = item.optString("treeUri").takeIf(String::isNotBlank)?.let(Uri::parse)
                        val parentDocumentId = item.optString("parentDocumentId").takeIf(String::isNotBlank)
                        val containerUri = item.optNullableString("containerUri")
                        val trackIndex = item.optNullableInt("trackIndex")
                        val startSample = item.optLong("startSample", 0L)
                        val endSample = item.optLong("endSample", 0L)
                        val artId = item.optNullableString("artId")
                        val rgTrackDb = item.optNullableDouble("replaygainTrackDb")
                        val rgTrackPeak = item.optNullableDouble("replaygainTrackPeak")
                        val rgAlbumDb = item.optNullableDouble("replaygainAlbumDb")
                        val rgAlbumPeak = item.optNullableDouble("replaygainAlbumPeak")
                        val albumTotalSamples = item.optLong("albumTotalSamples", 0L)
                        val albumTitle = item.optNullableString("albumTitle")
                        val trackArtist = item.optNullableString("trackArtist")
                        val trackTitle = item.optNullableString("trackTitle")
                        val sampleRate = item.optInt("sampleRate", 0).coerceAtLeast(0)
                        val durationFrames = item.optLong("durationFrames", 0L).coerceAtLeast(0L)
                        val durationMs = item.optLong("durationMs", 0L).coerceAtLeast(0L)
                        add(
                            QueueItem(
                                uri = uri,
                                name = name,
                                artworkUri = artworkUri,
                                treeUri = treeUri,
                                parentDocumentId = parentDocumentId,
                                containerUri = containerUri,
                                trackIndex = trackIndex,
                                startSample = startSample,
                                endSample = endSample,
                                artId = artId,
                                replaygainTrackDb = rgTrackDb,
                                replaygainTrackPeak = rgTrackPeak,
                                replaygainAlbumDb = rgAlbumDb,
                                replaygainAlbumPeak = rgAlbumPeak,
                                albumTotalSamples = albumTotalSamples,
                                albumTitle = albumTitle,
                                trackArtist = trackArtist,
                                sampleRate = sampleRate,
                                durationFrames = durationFrames,
                                trackTitle = trackTitle,
                                durationMs = durationMs,
                            ),
                        )
                    }
                    is String -> {
                        val uri = Uri.parse(item)
                        add(QueueItem(uri, uri.lastPathSegment?.substringAfterLast('/') ?: "Track"))
                    }
                    else -> throw IllegalStateException("Invalid saved queue item at position $i")
                }
            }
        }
    }

    fun save(items: List<QueueItem>) {
        val array = JSONArray()
        items.forEach { item ->
            val entry = JSONObject().put("uri", item.uri.toString()).put("name", item.name)
            item.artworkUri?.let { entry.put("artworkUri", it.toString()) }
            item.treeUri?.let { entry.put("treeUri", it.toString()) }
            item.parentDocumentId?.let { entry.put("parentDocumentId", it) }
            item.containerUri?.let { entry.put("containerUri", it) }
            item.trackIndex?.let { entry.put("trackIndex", it) }
            if (item.startSample != 0L) entry.put("startSample", item.startSample)
            if (item.endSample != 0L) entry.put("endSample", item.endSample)
            item.artId?.let { entry.put("artId", it) }
            item.replaygainTrackDb?.takeIf(Double::isFinite)?.let { entry.put("replaygainTrackDb", it) }
            item.replaygainTrackPeak?.takeIf(Double::isFinite)?.let { entry.put("replaygainTrackPeak", it) }
            item.replaygainAlbumDb?.takeIf(Double::isFinite)?.let { entry.put("replaygainAlbumDb", it) }
            item.replaygainAlbumPeak?.takeIf(Double::isFinite)?.let { entry.put("replaygainAlbumPeak", it) }
            if (item.albumTotalSamples != 0L) entry.put("albumTotalSamples", item.albumTotalSamples)
            item.albumTitle?.let { entry.put("albumTitle", it) }
            item.trackArtist?.let { entry.put("trackArtist", it) }
            item.trackTitle?.takeIf(String::isNotBlank)?.let { entry.put("trackTitle", it) }
            if (item.sampleRate > 0) entry.put("sampleRate", item.sampleRate)
            if (item.durationFrames > 0L) entry.put("durationFrames", item.durationFrames)
            if (item.durationMs > 0L) entry.put("durationMs", item.durationMs)
            array.put(entry)
        }
        prefs.edit()
            .putString("items", array.toString())
            .putBoolean("queue_initialized", true)
            .apply()
    }

    private fun JSONObject.optNullableString(key: String): String? =
        if (!has(key) || isNull(key)) null else optString(key).takeIf(String::isNotBlank)

    private fun JSONObject.optNullableInt(key: String): Int? =
        if (!has(key) || isNull(key)) null else optInt(key)

    private fun JSONObject.optNullableDouble(key: String): Double? =
        if (!has(key) || isNull(key)) null else optDouble(key).takeIf(Double::isFinite)
}
