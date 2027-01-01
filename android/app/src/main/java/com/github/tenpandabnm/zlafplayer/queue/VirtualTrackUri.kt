package com.github.tenpandabnm.zlafplayer.queue

/**
 * Pure-Kotlin helper for virtual Album-track URIs (`<containerUri>#track=<N>`).
 *
 * Uses strict trailing `#track=<digits>` parsing so filenames containing literal `#`
 * (e.g. `Track #1.7zlaf`) are never misclassified as virtual tracks or truncated.
 */
object VirtualTrackUri {
    private const val MARKER = "#track="

    /**
     * Parsed components of a virtual track URI (`<containerUri>#track=<trackIndex>`).
     *
     * @property containerUri Underlying container URI with the trailing `#track=` suffix stripped.
     * @property trackIndex Non-negative track index extracted from the trailing `#track=` fragment.
     */
    data class Parsed(
        val containerUri: String,
        val trackIndex: Int,
    )

    /**
     * Builds a virtual track URI string for [containerUri] and [trackIndex].
     *
     * Any existing trailing `#track=<digits>` suffix on [containerUri] is stripped first.
     *
     * @param containerUri Container URI string (may contain literal `#` characters in the filename).
     * @param trackIndex Non-negative track index (zero- or one-based per manifest convention).
     * @return Virtual track URI formatted as `<baseUri>#track=<trackIndex>`.
     * @throws IllegalArgumentException if [trackIndex] is negative.
     */
    fun format(containerUri: String, trackIndex: Int): String {
        require(trackIndex >= 0) { "trackIndex must be non-negative: $trackIndex" }
        val base = stripVirtualSuffix(containerUri)
        return "$base$MARKER$trackIndex"
    }

    /**
     * Parses a trailing `#track=<digits>` suffix if present.
     *
     * @param uriString Candidate URI string to inspect.
     * @return [Parsed] container URI and track index, or `null` for ordinary URIs including ones
     *   whose filename contains literal `#` characters (e.g. `Song #2.7zlaf`).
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

    /**
     * Removes a trailing `#track=<digits>` suffix if present, preserving any other `#` characters.
     *
     * @param uriString Virtual or plain URI string.
     * @return The underlying container URI string without the virtual track suffix.
     */
    fun stripVirtualSuffix(uriString: String): String =
        parse(uriString)?.containerUri ?: uriString

    /**
     * Percent-encodes literal `#` characters inside [containerUri] so `android.net.Uri.parse`
     * preserves the full container path/query before appending a `#track=<digits>` fragment.
     *
     * @param containerUri Container URI string (without a trailing virtual track fragment).
     * @return URI string with every `#` replaced by `%23`.
     */
    fun encodeHashesForAndroidUri(containerUri: String): String =
        containerUri.replace("#", "%23")
}
