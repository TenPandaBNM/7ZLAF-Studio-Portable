package org.json

/**
 * Pure-Kotlin test-only implementation of the minimal `org.json` API used by `AlbumManifestParser`
 * during JVM `testDebugUnitTest` runs (Android's `android.jar` stubs `org.json` on the host JVM).
 *
 * This file lives strictly under `src/test/` and is NEVER packaged into the APK.
 */
class JSONException(message: String) : Exception(message)

class JSONObject internal constructor(
    private val map: LinkedHashMap<String, Any?>,
) {
    constructor(source: String) : this(parseObject(source))

    fun has(name: String): Boolean = map.containsKey(name)

    fun isNull(name: String): Boolean = !map.containsKey(name) || map[name] == null || map[name] === NULL

    fun opt(name: String): Any? = map[name]

    fun getString(name: String): String {
        val v = requirePresent(name)
        return v as? String ?: throw JSONException("Value for '$name' is not a string")
    }

    fun optString(name: String): String = optString(name, "")

    fun optString(name: String, fallback: String): String {
        val v = map[name] ?: return fallback
        if (v === NULL) return fallback
        return v.toString()
    }

    fun getInt(name: String): Int {
        val v = requirePresent(name)
        return when (v) {
            is Number -> {
                val d = v.toDouble()
                if (!d.isFinite() || d != kotlin.math.floor(d) || d < Int.MIN_VALUE || d > Int.MAX_VALUE) {
                    throw JSONException("Value for '$name' is not an int: $v")
                }
                d.toInt()
            }
            else -> throw JSONException("Value for '$name' is not an int")
        }
    }

    fun optInt(name: String): Int = optInt(name, 0)

    fun optInt(name: String, fallback: Int): Int =
        try {
            if (isNull(name)) fallback else getInt(name)
        } catch (_: JSONException) {
            fallback
        }

    fun getLong(name: String): Long {
        val v = requirePresent(name)
        return when (v) {
            is Long -> v
            is Int -> v.toLong()
            is Double -> {
                if (!v.isFinite() || v != kotlin.math.floor(v)) {
                    throw JSONException("Value for '$name' is not a long: $v")
                }
                v.toLong()
            }
            else -> throw JSONException("Value for '$name' is not a long")
        }
    }

    fun optLong(name: String): Long = optLong(name, 0L)

    fun optLong(name: String, fallback: Long): Long =
        try {
            if (isNull(name)) fallback else getLong(name)
        } catch (_: JSONException) {
            fallback
        }

    fun getDouble(name: String): Double {
        val v = requirePresent(name)
        return when (v) {
            is Number -> v.toDouble()
            else -> throw JSONException("Value for '$name' is not a number")
        }
    }

    fun optDouble(name: String): Double = optDouble(name, Double.NaN)

    fun optDouble(name: String, fallback: Double): Double =
        try {
            if (isNull(name)) fallback else getDouble(name)
        } catch (_: JSONException) {
            fallback
        }

    fun getJSONObject(name: String): JSONObject {
        val v = requirePresent(name)
        return v as? JSONObject ?: throw JSONException("Value for '$name' is not a JSONObject")
    }

    fun optJSONObject(name: String): JSONObject? = map[name] as? JSONObject

    fun getJSONArray(name: String): JSONArray {
        val v = requirePresent(name)
        return v as? JSONArray ?: throw JSONException("Value for '$name' is not a JSONArray")
    }

    fun optJSONArray(name: String): JSONArray? = map[name] as? JSONArray

    fun keys(): Iterator<String> = map.keys.iterator()

    private fun requirePresent(name: String): Any {
        if (!map.containsKey(name)) throw JSONException("No value for '$name'")
        val v = map[name]
        if (v == null || v === NULL) throw JSONException("Null value for '$name'")
        return v
    }

    companion object {
        @JvmField
        val NULL: Any = object {
            override fun equals(other: Any?): Boolean = other == null || other === this
            override fun hashCode(): Int = 0
            override fun toString(): String = "null"
        }

        private fun parseObject(source: String): LinkedHashMap<String, Any?> {
            val parser = SimpleJsonParser(source)
            val obj = parser.parseValue()
            parser.skipWs()
            if (!parser.eof()) throw JSONException("Trailing characters at ${parser.pos}")
            @Suppress("UNCHECKED_CAST")
            return obj as? LinkedHashMap<String, Any?> ?: throw JSONException("Root value must be a JSON object")
        }
    }
}

class JSONArray internal constructor(
    private val list: ArrayList<Any?>,
) {
    fun length(): Int = list.size

    fun getJSONObject(index: Int): JSONObject {
        if (index !in list.indices) throw JSONException("Index $index out of range")
        return list[index] as? JSONObject ?: throw JSONException("Value at $index is not a JSONObject")
    }

    fun opt(index: Int): Any? = list.getOrNull(index)
}

private class SimpleJsonParser(private val s: String) {
    var pos: Int = 0

    fun eof(): Boolean = pos >= s.length

    fun skipWs() {
        while (pos < s.length) {
            when (s[pos]) {
                ' ', '\t', '\r', '\n' -> pos++
                else -> return
            }
        }
    }

    fun parseValue(): Any? {
        skipWs()
        if (eof()) throw JSONException("Unexpected end of JSON at $pos")
        return when (s[pos]) {
            '{' -> parseObject()
            '[' -> parseArray()
            '"' -> parseString()
            't' -> parseLiteral("true", true)
            'f' -> parseLiteral("false", false)
            'n' -> parseLiteral("null", JSONObject.NULL)
            '-', in '0'..'9' -> parseNumber()
            else -> throw JSONException("Unexpected char '${s[pos]}' at $pos")
        }
    }

    private fun parseLiteral(expected: String, result: Any): Any {
        if (!s.startsWith(expected, pos)) throw JSONException("Expected '$expected' at $pos")
        pos += expected.length
        return result
    }

    private fun parseObject(): LinkedHashMap<String, Any?> {
        pos++ // '{'
        val map = LinkedHashMap<String, Any?>()
        skipWs()
        if (!eof() && s[pos] == '}') {
            pos++
            return map
        }
        while (true) {
            skipWs()
            if (eof() || s[pos] != '"') throw JSONException("Expected string key at $pos")
            val key = parseString()
            skipWs()
            if (eof() || s[pos] != ':') throw JSONException("Expected ':' at $pos")
            pos++
            val raw = parseValue()
            map[key] = when (raw) {
                is LinkedHashMap<*, *> -> {
                    @Suppress("UNCHECKED_CAST")
                    JSONObject(raw as LinkedHashMap<String, Any?>).also { }
                }
                else -> raw
            }
            skipWs()
            if (eof()) throw JSONException("Unterminated object")
            when (s[pos]) {
                ',' -> pos++
                '}' -> {
                    pos++
                    return map
                }
                else -> throw JSONException("Expected ',' or '}' at $pos")
            }
        }
    }

    private fun parseArray(): JSONArray {
        pos++ // '['
        val list = ArrayList<Any?>()
        skipWs()
        if (!eof() && s[pos] == ']') {
            pos++
            return JSONArray(list)
        }
        while (true) {
            val raw = parseValue()
            list += when (raw) {
                is LinkedHashMap<*, *> -> {
                    @Suppress("UNCHECKED_CAST")
                    JSONObject(raw as LinkedHashMap<String, Any?>)
                }
                else -> raw
            }
            skipWs()
            if (eof()) throw JSONException("Unterminated array")
            when (s[pos]) {
                ',' -> pos++
                ']' -> {
                    pos++
                    return JSONArray(list)
                }
                else -> throw JSONException("Expected ',' or ']' at $pos")
            }
        }
    }

    private fun parseString(): String {
        pos++ // '"'
        val sb = StringBuilder()
        while (!eof()) {
            val c = s[pos++]
            when (c) {
                '"' -> return sb.toString()
                '\\' -> {
                    if (eof()) throw JSONException("Unterminated escape")
                    when (val e = s[pos++]) {
                        '"' -> sb.append('"')
                        '\\' -> sb.append('\\')
                        '/' -> sb.append('/')
                        'b' -> sb.append('\b')
                        'f' -> sb.append('\u000C')
                        'n' -> sb.append('\n')
                        'r' -> sb.append('\r')
                        't' -> sb.append('\t')
                        'u' -> {
                            if (pos + 4 > s.length) throw JSONException("Truncated unicode escape")
                            val code = s.substring(pos, pos + 4).toIntOrNull(16)
                                ?: throw JSONException("Invalid unicode escape")
                            sb.append(code.toChar())
                            pos += 4
                        }
                        else -> throw JSONException("Invalid escape '\\$e'")
                    }
                }
                else -> {
                    if (c.code < 0x20) throw JSONException("Unescaped control char at ${pos - 1}")
                    sb.append(c)
                }
            }
        }
        throw JSONException("Unterminated string")
    }

    private fun parseNumber(): Number {
        val start = pos
        if (s[pos] == '-') pos++
        if (eof()) throw JSONException("Invalid number at $start")
        if (s[pos] == '0') {
            pos++
        } else if (s[pos] in '1'..'9') {
            while (!eof() && s[pos] in '0'..'9') pos++
        } else {
            throw JSONException("Invalid number at $start")
        }
        var isFloat = false
        if (!eof() && s[pos] == '.') {
            isFloat = true
            pos++
            if (eof() || s[pos] !in '0'..'9') throw JSONException("Invalid fraction at $pos")
            while (!eof() && s[pos] in '0'..'9') pos++
        }
        if (!eof() && (s[pos] == 'e' || s[pos] == 'E')) {
            isFloat = true
            pos++
            if (!eof() && (s[pos] == '+' || s[pos] == '-')) pos++
            if (eof() || s[pos] !in '0'..'9') throw JSONException("Invalid exponent at $pos")
            while (!eof() && s[pos] in '0'..'9') pos++
        }
        val token = s.substring(start, pos)
        return if (isFloat) {
            token.toDoubleOrNull() ?: throw JSONException("Invalid float: $token")
        } else {
            token.toLongOrNull() ?: token.toDoubleOrNull() ?: throw JSONException("Invalid int: $token")
        }
    }
}
