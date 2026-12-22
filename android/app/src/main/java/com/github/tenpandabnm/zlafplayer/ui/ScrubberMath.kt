package com.github.tenpandabnm.zlafplayer.ui

/** Scrubber rail scope when playing a multi-track `7ZLAF\x06` Album container. */
enum class ScrubberMode(val label: String) {
    TRACK("Track"),
    ALBUM("Album"),
}

data class AlbumTrackBoundary(
    val queueIndex: Int,
    val title: String,
    val startSample: Long,
    val endSample: Long,
) {
    val lengthSamples: Long get() = (endSample - startSample).coerceAtLeast(0L)
}

data class AlbumScrubberSpan(
    val containerKey: String,
    val totalSamples: Long,
    val tracks: List<AlbumTrackBoundary>,
)

data class ScrubberSeekTarget(
    val queueIndex: Int,
    val localFrame: Int,
)

/** Pure-Kotlin progress & tick math for compact-touch `Track | Album` scrubbing. */
object ScrubberMath {
    fun progressFraction(
        mode: ScrubberMode,
        trackPositionFrames: Int,
        trackDurationFrames: Int,
        currentTrackStartSample: Long,
        albumTotalSamples: Long,
    ): Float = when (mode) {
        ScrubberMode.TRACK -> {
            if (trackDurationFrames <= 0) 0f
            else (trackPositionFrames.toDouble() / trackDurationFrames.toDouble()).toFloat().coerceIn(0f, 1f)
        }
        ScrubberMode.ALBUM -> {
            if (albumTotalSamples <= 0L) 0f
            else {
                val absSample = (currentTrackStartSample + trackPositionFrames.coerceAtLeast(0).toLong())
                    .coerceIn(0L, albumTotalSamples)
                (absSample.toDouble() / albumTotalSamples.toDouble()).toFloat().coerceIn(0f, 1f)
            }
        }
    }

    /**
     * Normalized positions `(0f, 1f)` of interior track boundaries along the Album rail.
     * Used for visual tick marks only (individual marker hitboxes stay disabled on compact touch).
     */
    fun interiorTickFractions(span: AlbumScrubberSpan): List<Float> {
        val total = span.totalSamples
        if (total <= 0L || span.tracks.size < 2) return emptyList()
        return span.tracks
            .drop(1)
            .mapNotNull { boundary ->
                if (boundary.startSample <= 0L || boundary.startSample >= total) {
                    null
                } else {
                    (boundary.startSample.toDouble() / total.toDouble()).toFloat().coerceIn(0f, 1f)
                }
            }
    }

    /** Resolves a normalized scrubber fraction back to a `(queueIndex, localFrame)` target. */
    fun resolveSeek(
        mode: ScrubberMode,
        fraction: Float,
        currentQueueIndex: Int,
        trackDurationFrames: Int,
        albumSpan: AlbumScrubberSpan?,
    ): ScrubberSeekTarget {
        val f = fraction.coerceIn(0f, 1f)
        if (mode == ScrubberMode.TRACK || albumSpan == null || albumSpan.totalSamples <= 0L || albumSpan.tracks.isEmpty()) {
            val frame = if (trackDurationFrames > 0) {
                (f.toDouble() * trackDurationFrames.toDouble()).toLong().coerceIn(0L, trackDurationFrames.toLong()).toInt()
            } else {
                0
            }
            return ScrubberSeekTarget(currentQueueIndex, frame)
        }
        val targetSample = (f.toDouble() * albumSpan.totalSamples.toDouble())
            .toLong()
            .coerceIn(0L, albumSpan.totalSamples)
        val match = albumSpan.tracks.firstOrNull { targetSample >= it.startSample && targetSample < it.endSample }
            ?: albumSpan.tracks.last()
        val local = (targetSample - match.startSample)
            .coerceIn(0L, match.lengthSamples.coerceAtMost(Int.MAX_VALUE.toLong()))
            .toInt()
        return ScrubberSeekTarget(match.queueIndex, local)
    }

    fun displayedPositionFrames(
        mode: ScrubberMode,
        trackPositionFrames: Int,
        currentTrackStartSample: Long,
    ): Long = when (mode) {
        ScrubberMode.TRACK -> trackPositionFrames.coerceAtLeast(0).toLong()
        ScrubberMode.ALBUM -> (currentTrackStartSample + trackPositionFrames.coerceAtLeast(0).toLong()).coerceAtLeast(0L)
    }

    fun displayedDurationFrames(
        mode: ScrubberMode,
        trackDurationFrames: Int,
        albumSpan: AlbumScrubberSpan?,
    ): Long = when (mode) {
        ScrubberMode.TRACK -> trackDurationFrames.coerceAtLeast(0).toLong()
        ScrubberMode.ALBUM -> albumSpan?.totalSamples?.coerceAtLeast(0L) ?: trackDurationFrames.coerceAtLeast(0).toLong()
    }
}
