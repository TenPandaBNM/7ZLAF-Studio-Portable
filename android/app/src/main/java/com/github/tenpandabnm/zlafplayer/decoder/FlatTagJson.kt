package com.github.tenpandabnm.zlafplayer.decoder

/** Flat string-only tag maps matching the desktop `.7ZLAF` v5 JSON header. */
object FlatTagJson {
    fun parse(raw: ByteArray): Map<String, String> =
        if (raw.isEmpty()) emptyMap() else parse(raw.toString(Charsets.UTF_8))

    fun parse(json: String): Map<String, String> {
        if (json.isBlank()) return emptyMap()
        val result = mutableMapOf<String, String>()
        var pos = 0
        skipWs(json, pos).also { pos = it }
        if (pos >= json.length || json[pos] != '{') return emptyMap()
        pos++
        while (pos < json.length) {
            pos = skipWs(json, pos)
            if (pos < json.length && json[pos] == '}') return result
            val key = readString(json, pos) ?: return emptyMap()
            pos = key.second
            pos = skipWs(json, pos)
            if (pos >= json.length || json[pos] != ':') return emptyMap()
            pos++
            val value = readString(json, pos) ?: return emptyMap()
            pos = value.second
            if (key.first.isNotBlank() && value.first.isNotBlank()) result[key.first] = value.first
            pos = skipWs(json, pos)
            if (pos < json.length && json[pos] == ',') {
                pos++
                continue
            }
            if (pos < json.length && json[pos] == '}') return result
            return emptyMap()
        }
        return result
    }

    fun serialize(tags: Map<String, String>): String {
        if (tags.isEmpty()) return ""
        val entries = tags.entries
            .mapNotNull { (k, v) ->
                val key = k.trim()
                val value = v.trim()
                if (key.isEmpty() || value.isEmpty()) null else key to value
            }
            .sortedBy { it.first }
        if (entries.isEmpty()) return ""
        return buildString {
            append('{')
            entries.forEachIndexed { index, (key, value) ->
                if (index > 0) append(", ")
                append('"').append(escape(key)).append("\": ")
                append('"').append(escape(value)).append('"')
            }
            append('}')
        }
    }

    fun preserveV6Provenance(existing: Map<String, String>, updated: Map<String, String>): Map<String, String> {
        val clean = updated.mapValues { it.value.trim() }
            .filterValues { it.isNotEmpty() }
            .toMutableMap()
        clean.remove("encoder_generation")
        clean.remove("encoder_backend")
        clean.remove("encoder_mode")
        val gen = existing["encoder_generation"]?.trim().orEmpty()
        if (gen.equals("V6", ignoreCase = true)) {
            val backend = existing["encoder_backend"]?.trim().orEmpty()
            val mode = existing["encoder_mode"]?.trim().orEmpty()
            if (backend.isNotEmpty() && !backend.equals("classic", ignoreCase = true)) {
                clean["encoder_generation"] = "V6"
                clean["encoder_backend"] = backend
                if (mode.isNotEmpty()) clean["encoder_mode"] = mode
            }
        }
        return clean
    }

    private fun skipWs(json: String, start: Int): Int {
        var pos = start
        while (pos < json.length && json[pos].isWhitespace()) pos++
        return pos
    }

  private fun readString(json: String, start: Int): Pair<String, Int>? {
        var pos = skipWs(json, start)
        if (pos >= json.length || json[pos] != '"') return null
        pos++
        val out = StringBuilder()
        while (pos < json.length) {
            when (val ch = json[pos]) {
                '"' -> return out.toString() to (pos + 1)
                '\\' -> {
                    if (pos + 1 >= json.length) return null
                    out.append(
                        when (json[pos + 1]) {
                            '"', '\\', '/' -> json[++pos]
                            'b' -> '\b'
                            'f' -> '\u000C'
                            'n' -> '\n'
                            'r' -> '\r'
                            't' -> '\t'
                            'u' -> {
                                if (pos + 5 >= json.length) return null
                                val hex = json.substring(pos + 2, pos + 6)
                                pos += 5
                                hex.toInt(16).toChar()
                            }
                            else -> return null
                        },
                    )
                }
                else -> out.append(ch)
            }
            pos++
        }
        return null
    }

    private fun escape(text: String): String = buildString(text.length + 8) {
        text.forEach { c ->
            when (c) {
                '"' -> append("\\\"")
                '\\' -> append("\\\\")
                '\b' -> append("\\b")
                '\u000C' -> append("\\f")
                '\n' -> append("\\n")
                '\r' -> append("\\r")
                '\t' -> append("\\t")
                else -> if (c.code < 0x20) append(String.format("\\u%04x", c.code)) else append(c)
            }
        }
    }
}