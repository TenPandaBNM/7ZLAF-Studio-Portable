package com.github.tenpandabnm.zlafplayer.decoder

/**
 * Decoder for delta- and ZigZag-encoded Golomb-Rice partition parameter (`k`) tables.
 */
object RiceK {
    /**
     * Decodes a stream of ZigZag-encoded 8-bit deltas into per-partition Rice `k` parameters.
     *
     * Each unsigned byte `z` maps to signed delta `(z ushr 1) xor -(z and 1)`, accumulated into a
     * running sum masked to `0..255` and validated to lie within `0..32`.
     *
     * @param raw Delta-encoded Rice parameter bytes (one byte per partition).
     * @return Array of Rice `k` bit-widths in `0..32` with the same length as [raw].
     * @throws IllegalArgumentException If any decoded parameter exceeds `32`.
     */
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
