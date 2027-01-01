package com.github.tenpandabnm.zlafplayer.decoder

private val audioExtensions = setOf(
    "7zlaf", "wav", "flac", "mp3", "m4a", "aac", "ogg",
    "opus", "aiff", "aif", "caf",
)
private val sevenZlafMagic = "7ZLAF".toByteArray(Charsets.US_ASCII)

/**
 * Returns `true` if [name] has a supported audio filename extension (case-insensitive),
 * including `.7zlaf` and common lossless/lossy formats.
 */
internal fun isSupportedAudioFile(name: String): Boolean =
    name.substringAfterLast('.', "").lowercase() in audioExtensions

/**
 * Returns `true` if [header] begins with the 5-byte ASCII `"7ZLAF"` container magic prefix
 * (independent of container version byte).
 */
internal fun isSevenZlafHeader(header: ByteArray): Boolean =
    header.size >= sevenZlafMagic.size &&
        sevenZlafMagic.indices.all { header[it] == sevenZlafMagic[it] }

/**
 * Returns `true` if an MP4/QuickTime sample-entry fourCC [tag] denotes DRM-encrypted audio
 * (`"drms"`, `"drmi"`, or `"enca"`, case-insensitive).
 */
internal fun isProtectedCodecTag(tag: String?): Boolean =
    tag?.lowercase() in setOf("drms", "drmi", "enca")
