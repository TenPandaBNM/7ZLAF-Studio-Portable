package com.github.tenpandabnm.zlafplayer.ui

/**
 * Scrubber rail scope when playing a multi-track `7ZLAF\x06` Album container.
 *
 * @property label Compact segmented-toggle label displayed beside the scrubber.
 */
enum class ScrubberMode(val label: String) {
    /** Scrub and display time within the currently playing track only. */
    TRACK("Track"),
    /** Scrub and display cumulative time across the entire multi-track album container. */
    ALBUM("Album"),
}

/**
 * Sample-frame span of a single track inside a multi-track album container.
 *
 * @property queueIndex Zero-based index of this track in the playback queue.
 * @property title Track display title.
 * @property startSample Inclusive album-relative starting sample frame.
 * @property endSample Exclusive album-relative ending sample frame.
 */
data class AlbumTrackBoundary(
    val queueIndex: Int,
    val title: String,
    val startSample: Long,
    val endSample: Long,
) {
    /** Non-negative duration of this track in sample frames (`endSample - startSample`). */
    val lengthSamples: Long get() = (endSample - startSample).coerceAtLeast(0L)
}

/**
 * Aggregate timeline descriptor for a contiguous multi-track album container.
 *
 * @property containerKey Stable key identifying the source album container.
 * @property totalSamples Total cumulative duration across all tracks in sample frames.
 * @property tracks Ordered list of per-track boundaries spanning `[0, totalSamples)`.
 */
data class AlbumScrubberSpan(
    val containerKey: String,
    val totalSamples: Long,
    val tracks: List<AlbumTrackBoundary>,
)

/**
 * Concrete playback target produced by resolving a normalized scrubber position.
 *
 * @property queueIndex Zero-based target queue index to seek or switch to.
 * @property localFrame Track-local target frame offset within [queueIndex].
 */
data class ScrubberSeekTarget(
    val queueIndex: Int,
    val localFrame: Int,
)

/** Pure-Kotlin progress, tick-mark, and seek-resolution math for compact-touch `Track | Album` scrubbing. */
object ScrubberMath {
    /**
     * Computes the normalized scrubber progress fraction in `[0f, 1f]` for the active [mode].
     *
     * @param mode Active scrubber scope ([ScrubberMode.TRACK] or [ScrubberMode.ALBUM]).
     * @param trackPositionFrames Current playback position within the active track, in sample frames.
     * @param trackDurationFrames Total duration of the active track, in sample frames.
     * @param currentTrackStartSample Starting sample offset of the active track within the album span.
     * @param albumTotalSamples Total album duration in sample frames.
     * @return Normalized fraction in `0f..1f`, or `0f` if the active denominator is non-positive.
     */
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
     *
     * @param span Album timeline descriptor containing ordered track boundaries.
     * @return Strictly interior boundary fractions in `(0f, 1f)`, or empty if fewer than 2 tracks exist.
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

    /**
     * Resolves a normalized scrubber [fraction] back to a `(queueIndex, localFrame)` seek target.
     * Falls back to track-local seeking when [mode] is [ScrubberMode.TRACK] or [albumSpan] is empty/null.
     *
     * @param mode Active scrubber scope.
     * @param fraction Normalized rail position (clamped to `0f..1f`).
     * @param currentQueueIndex Queue index of the currently playing track.
     * @param trackDurationFrames Duration of the currently playing track in sample frames.
     * @param albumSpan Optional multi-track album timeline used in [ScrubberMode.ALBUM].
     * @return Resolved [ScrubberSeekTarget] with clamped track-local frame offset.
     */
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

    /**
     * Computes the elapsed sample-frame count to display on the scrubber time readout.
     *
     * @param mode Active scrubber scope.
     * @param trackPositionFrames Current track-local position in sample frames.
     * @param currentTrackStartSample Album-relative starting sample frame of the active track.
     * @return Non-negative elapsed position in sample frames for the selected [mode].
     */
    fun displayedPositionFrames(
        mode: ScrubberMode,
        trackPositionFrames: Int,
        currentTrackStartSample: Long,
    ): Long = when (mode) {
        ScrubberMode.TRACK -> trackPositionFrames.coerceAtLeast(0).toLong()
        ScrubberMode.ALBUM -> (currentTrackStartSample + trackPositionFrames.coerceAtLeast(0).toLong()).coerceAtLeast(0L)
    }

    /**
     * Computes the total duration sample-frame count to display on the scrubber time readout.
     *
     * @param mode Active scrubber scope.
     * @param trackDurationFrames Current track duration in sample frames.
     * @param albumSpan Optional multi-track album timeline; falls back to [trackDurationFrames] if `null`.
     * @return Non-negative total duration in sample frames for the selected [mode].
     */
    fun displayedDurationFrames(
        mode: ScrubberMode,
        trackDurationFrames: Int,
        albumSpan: AlbumScrubberSpan?,
    ): Long = when (mode) {
        ScrubberMode.TRACK -> trackDurationFrames.coerceAtLeast(0).toLong()
        ScrubberMode.ALBUM -> albumSpan?.totalSamples?.coerceAtLeast(0L) ?: trackDurationFrames.coerceAtLeast(0).toLong()
    }
}
