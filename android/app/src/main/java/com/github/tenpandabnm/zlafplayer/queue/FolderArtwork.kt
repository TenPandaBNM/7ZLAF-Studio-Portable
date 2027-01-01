package com.github.tenpandabnm.zlafplayer.queue

/**
 * Lightweight descriptor of a file discovered while scanning a SAF document folder.
 *
 * @property id Provider-specific SAF document ID within the scanned tree.
 * @property name Display filename including extension.
 * @property size File size in bytes, or `0` if unavailable from the provider.
 */
internal data class FolderFile(val id: String, val name: String, val size: Long)

/**
 * Resolves the best matching companion artwork file for [audioName] from sibling folder entries.
 *
 * Selection priority among supported image extensions (`7zart`, `jpg`, `jpeg`, `png`, `webp`,
 * `gif`, `bmp`):
 * 1. Case-insensitive stem match with [audioName].
 * 2. Highest-priority common cover keyword (`cover`, `folder`, `front`, `album`, `artwork`, `thumb`).
 * 3. Largest image file by [FolderFile.size].
 *
 * @param audioName Display filename of the audio track whose artwork is being resolved.
 * @param files Non-directory entries in the same folder as the audio track.
 * @return The selected artwork [FolderFile], or `null` if no supported image file is present.
 */
internal fun findFolderArtwork(audioName: String, files: List<FolderFile>): FolderFile? {
    val imageExtensions = setOf("7zart", "jpg", "jpeg", "png", "webp", "gif", "bmp")
    val coverNames = listOf("cover", "folder", "front", "album", "artwork", "thumb")
    val images = files.filter { it.name.substringAfterLast('.', "").lowercase() in imageExtensions }
        .sortedBy { it.name.lowercase() }
    val stem = audioName.substringBeforeLast('.', audioName)
    images.firstOrNull { it.name.substringBeforeLast('.').equals(stem, ignoreCase = true) }?.let { return it }
    val named = images.mapNotNull { image ->
        val name = image.name.substringBeforeLast('.').lowercase()
        val rank = coverNames.indexOfFirst { name.contains(it) }
        if (rank >= 0) rank to image else null
    }.minByOrNull { it.first }
    return named?.second ?: images.maxByOrNull { it.size }
}
