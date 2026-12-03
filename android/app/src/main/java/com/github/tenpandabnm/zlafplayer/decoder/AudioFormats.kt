package com.github.tenpandabnm.zlafplayer.decoder

private val audioExtensions = setOf(
    "7zlaf", "wav", "flac", "mp3", "m4a", "aac", "ogg",
    "opus", "aiff", "aif", "wv", "ape", "wma", "caf",
)
private val sevenZlafMagic = "7ZLAF".toByteArray(Charsets.US_ASCII)

internal fun isSupportedAudioFile(name: String): Boolean =
    name.substringAfterLast('.', "").lowercase() in audioExtensions

internal fun isSevenZlafHeader(header: ByteArray): Boolean =
    header.size >= sevenZlafMagic.size &&
        sevenZlafMagic.indices.all { header[it] == sevenZlafMagic[it] }

internal fun isProtectedCodecTag(tag: String?): Boolean =
    tag?.lowercase() in setOf("drms", "drmi", "enca")
