package com.github.tenpandabnm.zlafplayer.queue

import android.content.Context
import android.net.Uri
import org.json.JSONArray
import org.json.JSONObject

data class QueueItem(val uri: Uri, val name: String)

class QueueStore(context: Context) {
    private val prefs = context.getSharedPreferences("queue", Context.MODE_PRIVATE)

    fun load(defaultItems: List<QueueItem> = emptyList()): List<QueueItem> {
        val savedItems = prefs.getString("items", null)?.let(::parse).orEmpty()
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
                        val uri = Uri.parse(item.getString("uri"))
                        val name = item.optString("name")
                            .takeIf(String::isNotBlank)
                            ?: uri.lastPathSegment?.substringAfterLast('/')?.takeIf(String::isNotBlank)
                            ?: "Track"
                        add(QueueItem(uri, name))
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
            array.put(JSONObject().put("uri", item.uri.toString()).put("name", item.name))
        }
        prefs.edit()
            .putString("items", array.toString())
            .putBoolean("queue_initialized", true)
            .apply()
    }
}
