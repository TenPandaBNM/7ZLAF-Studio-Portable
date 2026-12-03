package com.github.tenpandabnm.zlafplayer.decoder

object Leb128 {
    fun decode(raw: ByteArray, count: Int): LongArray {
        val out = LongArray(count)
        var pos = 0
        for (i in 0 until count) {
            var value = 0L
            var shift = 0
            while (true) {
                if (pos >= raw.size) throw IllegalArgumentException("Truncated LEB128 data")
                val b = raw[pos++].toInt() and 0xff
                value = value or ((b and 0x7f).toLong() shl shift)
                if (b and 0x80 == 0) break
                shift += 7
                if (shift >= 64) throw IllegalArgumentException("LEB128 value exceeds 64 bits")
            }
            out[i] = value
        }
        return out
    }
}
