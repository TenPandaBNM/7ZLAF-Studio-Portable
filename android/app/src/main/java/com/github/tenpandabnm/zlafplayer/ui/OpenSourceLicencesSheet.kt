package com.github.tenpandabnm.zlafplayer.ui

import androidx.compose.animation.AnimatedVisibility
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Close
import androidx.compose.material.icons.outlined.Description
import androidx.compose.material.icons.outlined.ExpandLess
import androidx.compose.material.icons.outlined.ExpandMore
import androidx.compose.material.icons.outlined.Search
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.rememberModalBottomSheetState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp

/**
 * Structured offline licence card metadata displayed in [OpenSourceLicencesContent].
 *
 * @property id Stable identifier used to track expanded/collapsed state across recompositions.
 * @property title Component and licence headline shown at the top of the card.
 * @property licenceBadge Compact badge label (e.g. `"MIT"`, `"MPL-2.0"`, `"56 Audited"`).
 * @property summary Short description of the covered library or native module.
 * @property attributionDetails Copyright, pinned commit/version, and source-retrieval notices.
 * @property verbatimSectionTitle Heading displayed above the expandable monospace licence text.
 * @property verbatimText Full verbatim licence or crate-inventory text sliced from [AboutLicenses.ASSET_NAME].
 * @property searchKeywords Lowercase keyword string augmenting live search filtering.
 */
internal data class LicenceComponentCard(
    val id: String,
    val title: String,
    val licenceBadge: String,
    val summary: String,
    val attributionDetails: String,
    val verbatimSectionTitle: String,
    val verbatimText: String,
    val searchKeywords: String,
)

private const val MIT_MARKER = "MIT License\n"
private const val ZERO_BSD_MARKER = "1. XZ for Java"
private const val APACHE_SUMMARY_MARKER = "2. AndroidX, Jetpack Compose"
private const val SYMPHONIA_SECTION_MARKER = "3. Symphonia 0.5.5"
private const val CRATES_SECTION_MARKER = "4. Transitive Cargo Crates"
private const val APACHE_FULL_MARKER = "Full Text — Apache License, Version 2.0"
private const val MPL_FULL_MARKER = "Full Text — Mozilla Public License Version 2.0"

/**
 * Extracts the trimmed section of [fullText] starting at [startMarker] and ending just before
 * [endMarker] (or EOF when [endMarker] is `null`), stripping trailing horizontal divider dashes.
 *
 * @param fullText Normalized (`\n`-delimited) text of [AboutLicenses.ASSET_NAME].
 * @param startMarker Heading substring marking the beginning of the section.
 * @param endMarker Heading substring marking the start of the following section, or `null` to read to EOF.
 * @return Sliced section text, or [fullText] unmodified if [startMarker] is not found.
 */
private fun sliceBetween(fullText: String, startMarker: String, endMarker: String?): String {
    val startIdx = fullText.indexOf(startMarker)
    if (startIdx < 0) return fullText
    val endIdx = if (endMarker != null) fullText.indexOf(endMarker, startIdx + startMarker.length) else -1
    val raw = if (endIdx > startIdx) fullText.substring(startIdx, endIdx) else fullText.substring(startIdx)
    return raw.trim().trimEnd('-').trim()
}

/**
 * Parses the bundled offline notice document into structured [LicenceComponentCard] entries
 * covering first-party MIT code, isolated MPL-2.0 Symphonia/JNI, transitive Rust crates,
 * 0BSD liblzma/XZ, and Apache-2.0 AndroidX/Compose/Media3/Kotlin dependencies.
 *
 * @param fullText Raw text loaded from [AboutLicenses.ASSET_NAME].
 * @return Ordered list of component cards ready for display and search filtering.
 */
private fun buildLicenceCards(fullText: String): List<LicenceComponentCard> {
    val normalised = fullText.replace("\r\n", "\n")
    val mitText = sliceBetween(normalised, MIT_MARKER, ZERO_BSD_MARKER)
    val zeroBsdText = sliceBetween(normalised, ZERO_BSD_MARKER, APACHE_SUMMARY_MARKER)
    val symphoniaNotice = sliceBetween(normalised, SYMPHONIA_SECTION_MARKER, CRATES_SECTION_MARKER)
    val cratesSection = sliceBetween(normalised, CRATES_SECTION_MARKER, APACHE_FULL_MARKER)
    val apacheFullText = sliceBetween(normalised, APACHE_FULL_MARKER, MPL_FULL_MARKER)
    val mplFullText = sliceBetween(normalised, MPL_FULL_MARKER, null)

    return listOf(
        LicenceComponentCard(
            id = "first-party-mit",
            title = "7ZLAF Player & Native V7 Codec — MIT",
            licenceBadge = "MIT",
            summary = "First-party Kotlin/Compose player, Native C++23 7ZLAF v7 chunked (Cov-LPC-36) JNI decoder (lib7zlaf_v7_jni.so), and original vector artwork.",
            attributionDetails = "Copyright (c) 2026 TenPandaBNM, AceHercules1196 and 7ZLAF Studio contributors. Caveat: third-party runtime libraries, Android platform decoders, and user media/online metadata remain under their own terms.",
            verbatimSectionTitle = "Full MIT License text",
            verbatimText = mitText,
            searchKeywords = "7zlaf player native v7 codec lib7zlaf_v7_jni cov-lpc-36 mit tenpandabnm acehercules1196 first-party",
        ),
        LicenceComponentCard(
            id = "symphonia-mpl2",
            title = "Symphonia & zlaf_symphonia_jni — MPL-2.0",
            licenceBadge = "MPL-2.0",
            summary = "File-level isolated dynamic shared library (libzlaf_symphonia_jni.so) providing pure-Rust FLAC, MP3, AAC, MP4/M4A, Ogg/Vorbis, ALAC, WAV, and AIFF decoding down to Android 8.0 AOSP (API 26).",
            attributionDetails = buildString {
                appendLine("Pinned upstream: symphonia = \"=0.5.5\" (tag v0.5.5, commit 6d533f26150953a882a6a111ebd13f0abf7129d5).")
                appendLine("Copyright: Philip Deljanov, Kostya Shishkov, dedobbin (Symphonia); TenPandaBNM, AceHercules1196 and 7ZLAF Studio contributors (zlaf_symphonia_jni).")
                append("Source retrieval (MPL-2.0 §§3.1–3.2): android/rust/zlaf_symphonia_jni/ in repo tag v0.0.6.2-b5 " +
                    "(https://github.com/TenPandaBNM/7ZLAF-Studio-Portable/tree/v0.0.6.2-b5/android/rust/zlaf_symphonia_jni) " +
                    "and upstream https://github.com/pdeljanov/Symphonia (v0.5.5).")
            },
            verbatimSectionTitle = "Full Mozilla Public License Version 2.0 (incl. Exhibits A & B)",
            verbatimText = "$symphoniaNotice\n\n$mplFullText",
            searchKeywords = "symphonia 0.5.5 6d533f26150953a882a6a111ebd13f0abf7129d5 zlaf_symphonia_jni libzlaf_symphonia_jni mpl-2.0 mozilla public license v0.0.6.2-b5 source retrieval 3.1 3.2 flac mp3 aac alac ogg vorbis wav aiff",
        ),
        LicenceComponentCard(
            id = "rust-crates",
            title = "Transitive Rust crates",
            licenceBadge = "56 Audited",
            summary = "Complete Cargo.lock inventory for libzlaf_symphonia_jni.so: 1 local MPL-2.0 crate + 13 Symphonia MPL-2.0 crates + 42 permissive crates (MIT, Apache-2.0, BSD-3-Clause, Zlib, Unlicense, Unicode-3.0). Hard gate: 0 GPL, 0 LGPL, 0 AGPL.",
            attributionDetails = "Notable permissive crates include jni 0.21.1, libc 0.2.192, encoding_rs 0.8.44 (BSD-3-Clause), bytemuck 1.25.2 (Zlib/Apache-2.0/MIT), memchr 2.8.4 (Unlicense/MIT), arrayvec 0.7.9, bytes 1.12.2, combine 4.6.10, and thiserror 1.0.69.",
            verbatimSectionTitle = "Full 56-crate Cargo.lock attribution & permissive notices",
            verbatimText = cratesSection,
            searchKeywords = "transitive rust cargo lock crates jni libc encoding_rs bytemuck memchr arrayvec bytes combine thiserror zlib unlicense bsd-3-clause unicode-3.0 zero gpl lgpl agpl",
        ),
        LicenceComponentCard(
            id = "tukaani-0bsd",
            title = "XZ for Java 1.12 & libbamboozmr — 0BSD / MIT",
            licenceBadge = "0BSD / MIT",
            summary = "libbamboozmr (PandaCo, vendored, statically linked in lib7zlaf_v7_jni.so for native BZMR + legacy XZ decode-only; MIT per the first-party text above) and XZ for Java 1.12 (org.tukaani:xz:1.12 for legacy Kotlin v1–v6 and 7ZART LZMA2 decoding).",
            attributionDetails = "Copyright (C) Lasse Collin and contributors. Zero-Clause BSD (0BSD) / Public Domain. libbamboozmr: Copyright (c) 2026 Benjamin Nicholas Miller (PandaCo), MIT.",
            verbatimSectionTitle = "Full 0BSD licence text",
            verbatimText = zeroBsdText,
            searchKeywords = "libbamboozmr bamboozmr pandaco xz for java 1.12 org.tukaani:xz tukaani lasse collin 0bsd zero-clause bsd public domain lzma2 bzmr",
        ),
        LicenceComponentCard(
            id = "androidx-apache",
            title = "AndroidX/Compose/Media3/Kotlin — Apache-2.0",
            licenceBadge = "Apache-2.0",
            summary = "Jetpack Compose UI/Material 3, Activity Compose, Lifecycle, Graphics Path (libandroidx.graphics.path.so), Media3 Session/Common, Kotlin stdlib, and kotlinx-coroutines-android.",
            attributionDetails = "Copyright (C) The Android Open Source Project; Copyright (C) JetBrains s.r.o. and Kotlin Programming Language contributors.",
            verbatimSectionTitle = "Full Apache License, Version 2.0 text",
            verbatimText = apacheFullText,
            searchKeywords = "androidx jetpack compose material3 media3 kotlin coroutines graphics path libandroidx.graphics.path apache-2.0 apache 2.0 jetbrains android open source project",
        ),
    )
}

/**
 * Searchable, 100% offline open-source licences viewer with structured component cards,
 * expandable verbatim licence text panels, and an unabridged raw [AboutLicenses.ASSET_NAME] viewer.
 *
 * @param cardColor Background colour applied to the search bar and licence cards.
 * @param cardBorder Optional border stroke matching the active [AndroidDesignScheme].
 * @param singleCardShape Corner shape used for standalone licence cards.
 * @param pillShape Corner shape used for the search input bar.
 * @param modifier Modifier applied to the outer scrollable column.
 */
@Composable
internal fun OpenSourceLicencesContent(
    cardColor: Color,
    cardBorder: BorderStroke?,
    singleCardShape: RoundedCornerShape,
    pillShape: RoundedCornerShape,
    modifier: Modifier = Modifier,
) {
    val context = LocalContext.current
    val fullText = remember(context) { AboutLicenses.readFullText(context) }
    val allCards = remember(fullText) { buildLicenceCards(fullText) }
    var searchQuery by remember { mutableStateOf("") }
    var expandedIds by remember { mutableStateOf(setOf<String>()) }
    var showCompleteDocument by remember { mutableStateOf(false) }

    val needle = searchQuery.trim().lowercase()
    val filteredCards = remember(allCards, needle) {
        if (needle.isEmpty()) {
            allCards
        } else {
            allCards.filter { card ->
                card.title.lowercase().contains(needle) ||
                    card.licenceBadge.lowercase().contains(needle) ||
                    card.summary.lowercase().contains(needle) ||
                    card.attributionDetails.lowercase().contains(needle) ||
                    card.searchKeywords.contains(needle) ||
                    card.verbatimText.lowercase().contains(needle)
            }
        }
    }

    Column(
        modifier = modifier
            .fillMaxSize()
            .padding(horizontal = 16.dp)
            .verticalScroll(rememberScrollState()),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        Spacer(Modifier.height(2.dp))
        Text(
            "100% offline licence disclosures and verbatim texts bundled in ${AboutLicenses.ASSET_NAME}. Zero FFmpeg, GPL, LGPL, or AGPL native libraries are shipped.",
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            modifier = Modifier.padding(horizontal = 4.dp),
        )

        // Search bar
        Surface(
            shape = pillShape,
            color = cardColor,
            border = cardBorder,
            modifier = Modifier.fillMaxWidth(),
        ) {
            Row(
                Modifier
                    .fillMaxWidth()
                    .padding(horizontal = 16.dp, vertical = 12.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Icon(
                    Icons.Outlined.Search,
                    contentDescription = "Search licences",
                    tint = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.size(20.dp),
                )
                Spacer(Modifier.width(12.dp))
                Box(Modifier.weight(1f)) {
                    if (searchQuery.isEmpty()) {
                        Text(
                            "Search components, crates or licences",
                            style = MaterialTheme.typography.bodyMedium,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                    }
                    BasicTextField(
                        value = searchQuery,
                        onValueChange = { searchQuery = it },
                        singleLine = true,
                        textStyle = MaterialTheme.typography.bodyMedium.copy(
                            color = MaterialTheme.colorScheme.onSurface,
                        ),
                        cursorBrush = SolidColor(MaterialTheme.colorScheme.primary),
                        modifier = Modifier.fillMaxWidth(),
                    )
                }
                if (searchQuery.isNotEmpty()) {
                    IconButton(
                        onClick = { searchQuery = "" },
                        modifier = Modifier.size(24.dp),
                    ) {
                        Icon(
                            Icons.Outlined.Close,
                            contentDescription = "Clear search",
                            modifier = Modifier.size(18.dp),
                        )
                    }
                }
            }
        }

        if (filteredCards.isEmpty()) {
            Surface(
                shape = singleCardShape,
                color = cardColor,
                border = cardBorder,
                modifier = Modifier.fillMaxWidth(),
            ) {
                Text(
                    "No matching licence entries found for \"$searchQuery\".",
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.padding(18.dp),
                )
            }
        } else {
            filteredCards.forEach { card ->
                val isExpanded = card.id in expandedIds
                Surface(
                    shape = singleCardShape,
                    color = cardColor,
                    border = cardBorder,
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    Column(Modifier.fillMaxWidth()) {
                        Column(
                            Modifier
                                .fillMaxWidth()
                                .clickable {
                                    expandedIds = if (isExpanded) {
                                        expandedIds - card.id
                                    } else {
                                        expandedIds + card.id
                                    }
                                }
                                .padding(16.dp),
                        ) {
                            Row(
                                Modifier.fillMaxWidth(),
                                verticalAlignment = Alignment.CenterVertically,
                            ) {
                                Text(
                                    text = card.title,
                                    style = MaterialTheme.typography.titleSmall,
                                    fontWeight = FontWeight.Bold,
                                    modifier = Modifier.weight(1f),
                                )
                                Spacer(Modifier.width(8.dp))
                                Surface(
                                    shape = RoundedCornerShape(8.dp),
                                    color = MaterialTheme.colorScheme.primaryContainer,
                                ) {
                                    Text(
                                        text = card.licenceBadge,
                                        style = MaterialTheme.typography.labelSmall,
                                        fontWeight = FontWeight.SemiBold,
                                        color = MaterialTheme.colorScheme.onPrimaryContainer,
                                        maxLines = 1,
                                        modifier = Modifier.padding(horizontal = 8.dp, vertical = 3.dp),
                                    )
                                }
                            }
                            Spacer(Modifier.height(6.dp))
                            Text(
                                text = card.summary,
                                style = MaterialTheme.typography.bodySmall,
                                color = MaterialTheme.colorScheme.onSurface,
                            )
                            Spacer(Modifier.height(6.dp))
                            Text(
                                text = card.attributionDetails,
                                style = MaterialTheme.typography.bodySmall,
                                color = MaterialTheme.colorScheme.onSurfaceVariant,
                            )
                            Spacer(Modifier.height(10.dp))
                            Row(
                                verticalAlignment = Alignment.CenterVertically,
                                horizontalArrangement = Arrangement.spacedBy(4.dp),
                            ) {
                                Icon(
                                    imageVector = if (isExpanded) Icons.Outlined.ExpandLess else Icons.Outlined.ExpandMore,
                                    contentDescription = null,
                                    tint = MaterialTheme.colorScheme.primary,
                                    modifier = Modifier.size(18.dp),
                                )
                                Text(
                                    text = if (isExpanded) "Hide verbatim licence text" else "View verbatim licence text",
                                    style = MaterialTheme.typography.labelMedium,
                                    fontWeight = FontWeight.SemiBold,
                                    color = MaterialTheme.colorScheme.primary,
                                    maxLines = 1,
                                    overflow = TextOverflow.Ellipsis,
                                )
                            }
                        }

                        AnimatedVisibility(visible = isExpanded) {
                            Column(Modifier.fillMaxWidth()) {
                                HorizontalDivider(
                                    color = MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.55f),
                                )
                                Column(
                                    Modifier
                                        .fillMaxWidth()
                                        .padding(horizontal = 16.dp, vertical = 12.dp),
                                    verticalArrangement = Arrangement.spacedBy(8.dp),
                                ) {
                                    Text(
                                        text = card.verbatimSectionTitle,
                                        style = MaterialTheme.typography.labelMedium,
                                        fontWeight = FontWeight.SemiBold,
                                        color = MaterialTheme.colorScheme.primary,
                                    )
                                    Surface(
                                        shape = RoundedCornerShape(10.dp),
                                        color = MaterialTheme.colorScheme.background,
                                        border = cardBorder,
                                        modifier = Modifier.fillMaxWidth(),
                                    ) {
                                        Text(
                                            text = card.verbatimText,
                                            style = MaterialTheme.typography.labelSmall.copy(
                                                fontFamily = FontFamily.Monospace,
                                            ),
                                            color = MaterialTheme.colorScheme.onBackground,
                                            modifier = Modifier.padding(12.dp),
                                        )
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }

        // Complete raw bundled asset viewer
        Surface(
            shape = singleCardShape,
            color = cardColor,
            border = cardBorder,
            modifier = Modifier.fillMaxWidth(),
        ) {
            Column(Modifier.fillMaxWidth()) {
                Row(
                    Modifier
                        .fillMaxWidth()
                        .clickable { showCompleteDocument = !showCompleteDocument }
                        .padding(16.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Icon(
                        Icons.Outlined.Description,
                        contentDescription = null,
                        tint = MaterialTheme.colorScheme.onSurfaceVariant,
                        modifier = Modifier.size(20.dp),
                    )
                    Spacer(Modifier.width(12.dp))
                    Column(Modifier.weight(1f)) {
                        Text(
                            "Full bundled ${AboutLicenses.ASSET_NAME}",
                            style = MaterialTheme.typography.bodyMedium,
                            fontWeight = FontWeight.SemiBold,
                        )
                        Text(
                            "Unabridged offline licence notice document",
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                    }
                    Icon(
                        if (showCompleteDocument) Icons.Outlined.ExpandLess else Icons.Outlined.ExpandMore,
                        contentDescription = null,
                        tint = MaterialTheme.colorScheme.primary,
                    )
                }
                AnimatedVisibility(visible = showCompleteDocument) {
                    Column(Modifier.fillMaxWidth()) {
                        HorizontalDivider(
                            color = MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.55f),
                        )
                        Text(
                            text = fullText,
                            style = MaterialTheme.typography.labelSmall.copy(
                                fontFamily = FontFamily.Monospace,
                            ),
                            modifier = Modifier.padding(14.dp),
                        )
                    }
                }
            }
        }

        Spacer(Modifier.height(20.dp))
    }
}

/**
 * Optional modal bottom-sheet wrapper presenting [OpenSourceLicencesContent] offline.
 *
 * @param onDismissRequest Callback invoked when the user dismisses the sheet or taps the close icon.
 */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
internal fun OpenSourceLicencesSheet(
    onDismissRequest: () -> Unit,
) {
    val sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true)
    ModalBottomSheet(
        onDismissRequest = onDismissRequest,
        sheetState = sheetState,
    ) {
        Column(
            Modifier
                .fillMaxWidth()
                .height(620.dp),
        ) {
            Row(
                Modifier
                    .fillMaxWidth()
                    .padding(horizontal = 20.dp, vertical = 8.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Text(
                    "Open-source licences",
                    style = MaterialTheme.typography.titleLarge,
                    fontWeight = FontWeight.SemiBold,
                    modifier = Modifier.weight(1f),
                )
                IconButton(onClick = onDismissRequest) {
                    Icon(Icons.Outlined.Close, contentDescription = "Close")
                }
            }
            OpenSourceLicencesContent(
                cardColor = MaterialTheme.colorScheme.surfaceVariant,
                cardBorder = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.45f)),
                singleCardShape = RoundedCornerShape(16.dp),
                pillShape = RoundedCornerShape(24.dp),
                modifier = Modifier.weight(1f),
            )
        }
    }
}
