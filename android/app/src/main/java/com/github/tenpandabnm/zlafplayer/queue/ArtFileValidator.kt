package com.github.tenpandabnm.zlafplayer.queue

import java.util.Locale

object ArtFileValidator {
    private val ALLOWED_EXTENSIONS = listOf(".7zart", ".jpg", ".jpeg", ".png", ".webp")
    private val WINDOWS_RESERVED_STEMS = setOf(
        "CON", "PRN", "AUX", "NUL",
        "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
        "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9",
        "COM\u00B9", "COM\u00B2", "COM\u00B3",
        "LPT\u00B9", "LPT\u00B2", "LPT\u00B3",
    )

    fun isValidBasename(basename: String): Boolean {
        if (basename.isEmpty()) return false
        if (basename.toByteArray(Charsets.UTF_8).size > 128) return false
        if (basename.first() == ' ' || basename.last() == ' ' || basename.last() == '.') return false
        if (basename == "." || basename == "..") return false
        if (basename.contains("..")) return false
        for (char in basename) {
            val code = char.code
            if (code < 0x20 || code == 0x7f ||
                char == '/' || char == '\\' || char == ':' ||
                char == '<' || char == '>' || char == '"' ||
                char == '|' || char == '?' || char == '*'
            ) {
                return false
            }
        }
        val lower = basename.lowercase(Locale.US)
        if (ALLOWED_EXTENSIONS.none { lower.endsWith(it) }) return false

        val lastDot = basename.lastIndexOf('.')
        if (lastDot <= 0) return false
        val stem = basename.substring(0, lastDot)
        if (stem.isEmpty() || stem.last() == ' ' || stem.last() == '.') return false
        if (stem.all { it == ' ' || it == '.' }) return false

        val firstDot = basename.indexOf('.')
        val deviceStem = basename.substring(0, firstDot).trimEnd(' ', '.').uppercase(Locale.US)
        if (deviceStem.isEmpty() || deviceStem in WINDOWS_RESERVED_STEMS) return false
        return true
    }
}
