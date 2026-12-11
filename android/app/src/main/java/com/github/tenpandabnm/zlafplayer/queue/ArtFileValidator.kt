package com.github.tenpandabnm.zlafplayer.queue

import java.util.Locale

object ArtFileValidator {
    private val ALLOWED_EXTENSIONS = listOf(".7zart", ".jpg", ".jpeg", ".png", ".webp")

    fun isValidBasename(basename: String): Boolean {
        if (basename.isEmpty()) return false
        if (basename.toByteArray(Charsets.UTF_8).size > 128) return false
        if (basename == "." || basename == "..") return false
        if (basename.contains("..")) return false
        for (char in basename) {
            val code = char.code
            if (code < 0x20 || char == '/' || char == '\\' || char == ':') return false
        }
        val lower = basename.lowercase(Locale.US)
        return ALLOWED_EXTENSIONS.any { lower.endsWith(it) }
    }
}