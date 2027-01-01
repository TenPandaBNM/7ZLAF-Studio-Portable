package com.github.tenpandabnm.zlafplayer.ui

import android.content.Context

/**
 * Offline licence summary and bundled asset reader shown on the About page and in the
 * open-source licences viewer of every 7ZLAF Player build.
 */
internal object AboutLicenses {
    /** File name of the unabridged licence notice document packaged under `assets/`. */
    const val ASSET_NAME = "OPEN_SOURCE_LICENSES.txt"

    /** High-level licence disclosure paragraphs rendered on the About screen. */
    val SUMMARY_LINES: List<String> = listOf(
        "Licences",
        "7ZLAF Player first-party source code, Native V7 Codec (lib7zlaf_v7_jni.so), and original vector artwork: MIT License " +
            "(Copyright (c) 2026 TenPandaBNM, AceHercules1196 and 7ZLAF Studio contributors). Caveat: bundled third-party " +
            "libraries, Android OS runtimes, and third-party media/online content remain under their own terms below.",
        "Symphonia 0.5.5 (commit 6d533f26150953a882a6a111ebd13f0abf7129d5) & zlaf_symphonia_jni (libzlaf_symphonia_jni.so) - " +
            "Mozilla Public License Version 2.0 (MPL-2.0), file-level isolated dynamic library. Complete verbatim MPL-2.0 text " +
            "and §§3.1–3.2 source retrieval instructions are bundled offline in $ASSET_NAME.",
        "Transitive Rust crates (56 audited packages in Cargo.lock: 1 local + 13 Symphonia MPL-2.0 + 42 permissive MIT / " +
            "Apache-2.0 / BSD-3-Clause / Zlib / Unlicense / Unicode-3.0; 0 GPL, 0 LGPL, 0 AGPL).",
        "libbamboozmr (PandaCo, vendored in lib7zlaf_v7_jni.so) - MIT; XZ for Java 1.12 (org.tukaani:xz, legacy Kotlin decode paths) - 0BSD (Zero-Clause BSD) / public domain.",
        "AndroidX, Jetpack Compose, Media3 and Kotlin libraries - Apache License 2.0.",
        "Standard audio decoding uses Android 17+ OS in-process software decoders (c2.android.inproc.*), the isolated " +
            "MPL-2.0 Symphonia 0.5.5 engine, or Android's built-in MediaCodec; no FFmpeg or GPL/LGPL native libraries are bundled.",
        "Optional online metadata and artwork (where enabled) come from third-party services under their own terms " +
            "and are not licensed by 7ZLAF Player.",
    )

    /**
     * Joins [SUMMARY_LINES] into a single displayable multi-paragraph disclosure string.
     *
     * @return All summary lines separated by blank lines.
     */
    fun summary(): String = SUMMARY_LINES.joinToString("\n\n")

    /**
     * Reads the complete UTF-8 licence text bundled in [ASSET_NAME].
     *
     * @param context Android context used to open the bundled asset.
     * @return Full verbatim text of [ASSET_NAME], or a fallback notice if the asset cannot be read.
     */
    fun readFullText(context: Context): String =
        try {
            context.assets.open(ASSET_NAME).bufferedReader(Charsets.UTF_8).use { it.readText() }
        } catch (_: Exception) {
            "Licence text is unavailable in this build."
        }
}
