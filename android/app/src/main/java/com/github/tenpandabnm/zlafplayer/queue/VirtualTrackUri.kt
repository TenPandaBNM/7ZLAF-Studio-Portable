package com.github.tenpandabnm.zlafplayer.queue

/**
 * Pure-Kotlin helper for virtual Album-track URIs (`<containerUri>#track=<N>`).
 *
 * Uses strict trailing `#track=<digits>` parsing so filenames containing literal `#`
 * (e.g. `Track #1.7zlaf`) are never misclassified as virtual tracks or truncated.
 */
object VirtualTrackUri {
    private const val MARKER = "#track="

    data class Parsed(
        val containerUri: String,
        val trackIndex: Int,
    )

    /** Builds a virtual track URI string for [containerUri] and zero/one-based [trackIndex]. */
    fun format(containerUri: String, trackIndex: Int): String {
        require(trackIndex >= 0) { "trackIndex must be non-negative: $trackIndex" }
        val base = stripVirtualSuffix(containerUri)
        return "$base$MARKER$trackIndex"
    }

    /**
     * Parses a trailing `#track=<digits>` suffix if present.
     * Returns null for ordinary URIs, including URIs whose filename contains `#` (e.g. `Song #2.7zlaf`).
     */
    fun parse(uriString: String): Parsed? {
        val markerPos = uriString.lastIndexOf(MARKER)
        if (markerPos <= 0) return null
        val digits = uriString.substring(markerPos + MARKER.length)
        if (digits.isEmpty() || !digits.all { it in '0'..'9' }) return null
        val index = digits.toIntOrNull() ?: return null
        if (index < 0) return null
        return Parsed(
            containerUri = uriString.substring(0, markerPos),
            trackIndex = index,
        )
    }

    /** Removes a trailing `#track=<digits>` suffix if present, preserving any other `#` characters. */
    fun stripVirtualSuffix(uriString: String): String =
        parse(uriString)?.containerUri ?: uriString

    /**
     * Encodes literal `#` characters inside a URI path/query (excluding a trailing `#track=<digits>`
     * virtual fragment) so `android.net.Uri.parse` preserves the full container URI in its path/query.
     */
    fun encodeHashesForAndroidUri(containerUri: String): String =
        containerUri.replace("#", "%23")
}
