package com.github.tenpandabnm.zlafplayer.decoder

/**
 * Decoder for unsigned Little-Endian Base 128 (ULEB128) variable-length integers used in `.7ZLAF`
 * compressed metadata and Rice escape streams.
 */
object Leb128 {
    /**
     * Decodes exactly [count] consecutive unsigned 64-bit LEB128 integers from [raw].
     *
     * Each byte contributes its lower 7 bits in little-endian group order; bit 7 (`0x80`) marks
     * continuation to the next byte.
     *
     * @param raw Byte array containing packed ULEB128 values starting at index 0.
     * @param count Number of values to decode.
     * @return Array of length [count] containing the decoded 64-bit integer bit patterns.
     * @throws IllegalArgumentException If [raw] ends mid-value or a value overflows 64 bits.
     */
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
