package com.github.tenpandabnm.zlafplayer.decoder

object RiceK {
    fun decodeKDelta(raw: ByteArray): IntArray {
        if (raw.isEmpty()) return IntArray(0)
        val out = IntArray(raw.size)
        var value = 0
        for (i in raw.indices) {
            val z = raw[i].toInt() and 0xff
            val delta = (z ushr 1) xor (-(z and 1))
            value += delta
            val k = value and 0xff
            if (k > 32) {
                throw IllegalArgumentException("Corrupt Rice k parameter ($k > 32)")
            }
            out[i] = k
        }
        return out
    }
}
