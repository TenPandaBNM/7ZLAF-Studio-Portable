package com.github.tenpandabnm.zlafplayer.queue

internal data class FolderFile(val id: String, val name: String, val size: Long)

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
