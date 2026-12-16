package com.github.tenpandabnm.zlafplayer.ui

import android.content.Context

/** Licence disclosure shown on the About page of every 7ZLAF Player build. */
internal object AboutLicenses {
    const val ASSET_NAME = "OPEN_SOURCE_LICENSES.txt"

    val SUMMARY_LINES: List<String> = listOf(
        "Licences",
        "7ZLAF Player first-party source code and original vector artwork: MIT License " +
            "(Copyright (c) 2026 TenPandaBNM, AceHercules1196 and 7ZLAF Studio contributors). Caveat: bundled third-party " +
            "libraries, Android OS runtimes, and third-party media/online content remain under their own terms below.",
        "XZ for Java 1.12 (org.tukaani:xz) - 0BSD (Zero-Clause BSD) / public domain.",
        "AndroidX, Jetpack Compose, Media3 and Kotlin libraries - Apache License 2.0.",
        "Audio is decoded with Android's built-in MediaCodec; no FFmpeg or other GPL/LGPL native libraries are bundled.",
        "Optional online metadata and artwork (where enabled) come from third-party services under their own terms " +
            "and are not licensed by 7ZLAF Player.",
    )

    fun summary(): String = SUMMARY_LINES.joinToString("\n\n")

    fun readFullText(context: Context): String =
        try {
            context.assets.open(ASSET_NAME).bufferedReader(Charsets.UTF_8).use { it.readText() }
        } catch (_: Exception) {
            "Licence text is unavailable in this build."
        }
}
