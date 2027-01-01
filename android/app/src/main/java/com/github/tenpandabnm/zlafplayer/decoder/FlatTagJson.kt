package com.github.tenpandabnm.zlafplayer.decoder

/**
 * Parser and canonical serializer for flat string-only JSON tag objects matching the desktop
 * `.7ZLAF` v5 metadata header (`{"key": "value", ...}`).
 */
object FlatTagJson {
    /**
     * Leniently decodes UTF-8 JSON bytes into a flat tag map, returning an empty map if [raw]
     * is empty or malformed.
     */
    fun parse(raw: ByteArray): Map<String, String> =
        if (raw.isEmpty()) emptyMap() else parse(raw.toString(Charsets.UTF_8))

    /**
     * Leniently parses [json] via [parseStrict], returning an empty map on syntax or type errors.
     */
    fun parse(json: String): Map<String, String> =
        try {
            parseStrict(json)
        } catch (_: IllegalArgumentException) {
            emptyMap()
        }

    /**
     * Strictly decodes UTF-8 JSON bytes into a flat string-only tag map.
     *
     * @throws IllegalArgumentException If the JSON object is malformed or contains non-string values.
     */
    fun parseStrict(raw: ByteArray): Map<String, String> =
        if (raw.isEmpty()) emptyMap() else parseStrict(raw.toString(Charsets.UTF_8))

    /**
     * Strictly parses a flat JSON object whose keys and values are all JSON strings, omitting
     * entries with blank keys or blank values.
     *
     * @return Parsed tag map (empty if [json] is blank or `{}`).
     * @throws IllegalArgumentException On syntax errors, non-string values, trailing commas, or trailing bytes.
     */
    fun parseStrict(json: String): Map<String, String> {
        if (json.isBlank()) return emptyMap()
        val result = mutableMapOf<String, String>()
        var pos = skipWs(json, 0)
        if (pos >= json.length || json[pos] != '{') {
            throw IllegalArgumentException("Malformed v5 tag JSON: expected '{'")
        }
        pos++
        pos = skipWs(json, pos)
        if (pos < json.length && json[pos] == '}') {
            val tail = skipWs(json, pos + 1)
            if (tail != json.length) throw IllegalArgumentException("Trailing bytes after v5 tag JSON object")
            return result
        }
        while (pos < json.length) {
            val key = readString(json, pos)
                ?: throw IllegalArgumentException("Malformed v5 tag JSON key at offset $pos")
            pos = skipWs(json, key.second)
            if (pos >= json.length || json[pos] != ':') {
                throw IllegalArgumentException("Malformed v5 tag JSON: expected ':' at offset $pos")
            }
            pos = skipWs(json, pos + 1)
            val value = readString(json, pos)
                ?: throw IllegalArgumentException("Unsupported or malformed non-string v5 tag JSON value at offset $pos")
            pos = skipWs(json, value.second)
            if (key.first.isNotBlank() && value.first.isNotBlank()) {
                result[key.first] = value.first
            }
            if (pos < json.length && json[pos] == ',') {
                pos = skipWs(json, pos + 1)
                if (pos < json.length && json[pos] == '}') {
                    throw IllegalArgumentException("Trailing comma in v5 tag JSON")
                }
                continue
            }
            if (pos < json.length && json[pos] == '}') {
                val tail = skipWs(json, pos + 1)
                if (tail != json.length) throw IllegalArgumentException("Trailing bytes after v5 tag JSON object")
                return result
            }
            throw IllegalArgumentException("Malformed v5 tag JSON delimiter at offset $pos")
        }
        throw IllegalArgumentException("Unterminated v5 tag JSON object")
    }

    /**
     * Serializes [tags] into a deterministic sorted JSON object string (`{"a": "1", "b": "2"}`),
     * trimming keys/values and dropping blank entries. Returns an empty string when no non-blank
     * entries remain.
     */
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

    /**
     * Produces a cleaned copy of [updated] (trimmed, non-empty values) while protecting reserved
     * V6 encoder provenance tags (`encoder_generation`, `encoder_backend`, `encoder_mode`) from
     * user modification: any caller-supplied values are stripped, and valid V6 non-classic
     * provenance from [existing] is carried forward verbatim.
     */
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

    private fun isHexDigit(c: Char): Boolean =
        c in '0'..'9' || c in 'a'..'f' || c in 'A'..'F'

    /**
     * Parses a single RFC 8259 JSON string literal starting at [start] (after optional whitespace),
     * handling standard escapes and `\uXXXX` code units while rejecting unescaped control chars.
     *
     * @return `(decodedString, nextOffset)` or `null` if malformed.
     */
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
                    val esc = json[++pos]
                    val decoded = when (esc) {
                        '"' -> '"'
                        '\\' -> '\\'
                        '/' -> '/'
                        'b' -> '\b'
                        'f' -> '\u000C'
                        'n' -> '\n'
                        'r' -> '\r'
                        't' -> '\t'
                        'u' -> {
                            if (pos + 4 >= json.length) return null
                            val hex = json.substring(pos + 1, pos + 5)
                            if (!hex.all(::isHexDigit)) return null
                            pos += 4
                            hex.toInt(16).toChar()
                        }
                        else -> return null
                    }
                    out.append(decoded)
                }
                else -> {
                    if (ch.code < 0x20) return null
                    out.append(ch)
                }
            }
            pos++
        }
        return null
    }

    /** Escapes quotes, backslashes, and control characters (`< 0x20`) for JSON string output. */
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
