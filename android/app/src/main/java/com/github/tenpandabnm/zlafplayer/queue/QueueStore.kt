package com.github.tenpandabnm.zlafplayer.queue

import android.content.Context
import android.net.Uri
import org.json.JSONArray
import org.json.JSONObject

data class QueueItem(
    val uri: Uri,
    val name: String,
    val artworkUri: Uri? = null,
    val treeUri: Uri? = null,
    val parentDocumentId: String? = null,
)

class QueueStore(context: Context) {
    private val prefs = context.getSharedPreferences("queue", Context.MODE_PRIVATE)

    fun load(defaultItems: List<QueueItem> = emptyList()): List<QueueItem> {
        val raw = prefs.getString("items", null)
        val savedItems = if (raw != null) {
            try {
                parse(raw)
            } catch (_: Exception) {
                prefs.edit().remove("items").apply()
                emptyList()
            }
        } else {
            emptyList()
        }
        if (prefs.getBoolean("queue_initialized", false)) return savedItems

        val initialItems = savedItems.ifEmpty { defaultItems }
        save(initialItems)
        return initialItems
    }

    private fun parse(raw: String): List<QueueItem> {
        val array = JSONArray(raw)
        return buildList {
            for (i in 0 until array.length()) {
                when (val item = array.get(i)) {
                    is JSONObject -> {
                        val rawUri = item.optString("uri").takeIf(String::isNotBlank) ?: continue
                        val uri = Uri.parse(rawUri)
                        val name = item.optString("name")
                            .takeIf(String::isNotBlank)
                            ?: uri.lastPathSegment?.substringAfterLast('/')?.takeIf(String::isNotBlank)
                            ?: "Track"
                        val artworkUri = item.optString("artworkUri").takeIf(String::isNotBlank)?.let(Uri::parse)
                        val treeUri = item.optString("treeUri").takeIf(String::isNotBlank)?.let(Uri::parse)
                        val parentDocumentId = item.optString("parentDocumentId").takeIf(String::isNotBlank)
                        add(QueueItem(uri, name, artworkUri, treeUri, parentDocumentId))
                    }
                    is String -> {
                        val uri = Uri.parse(item)
                        add(QueueItem(uri, uri.lastPathSegment?.substringAfterLast('/') ?: "Track"))
                    }
                    else -> throw IllegalStateException("Invalid saved queue item at position $i")
                }
            }
        }
    }

    fun save(items: List<QueueItem>) {
        val array = JSONArray()
        items.forEach { item ->
            val entry = JSONObject().put("uri", item.uri.toString()).put("name", item.name)
            item.artworkUri?.let { entry.put("artworkUri", it.toString()) }
            item.treeUri?.let { entry.put("treeUri", it.toString()) }
            item.parentDocumentId?.let { entry.put("parentDocumentId", it) }
            array.put(entry)
        }
        prefs.edit()
            .putString("items", array.toString())
            .putBoolean("queue_initialized", true)
            .apply()
    }
}
