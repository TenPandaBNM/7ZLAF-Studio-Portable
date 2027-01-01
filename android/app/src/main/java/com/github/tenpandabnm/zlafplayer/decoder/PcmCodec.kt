package com.github.tenpandabnm.zlafplayer.decoder

/**
 * PCM sample packer/unpacker converting between signed 64-bit integer sample arrays and
 * interleaved little-endian PCM byte buffers.
 *
 * Sample conventions by `sampleWidth` (bytes per sample):
 * - `1`: 8-bit unsigned PCM centered at `128` (mapped to signed `-128..127`).
 * - `2`: 16-bit signed two's-complement little-endian (`-32768..32767`).
 * - `3`: 24-bit signed two's-complement little-endian (`-8388608..8388607`).
 * - `4`: 32-bit signed two's-complement little-endian (`Int.MIN_VALUE..Int.MAX_VALUE`).
 */
object PcmCodec {
    /**
     * Unpacks interleaved PCM bytes into frame-major signed 64-bit samples (`result[frame][channel]`).
     *
     * @param pcm Interleaved PCM byte buffer; any trailing partial frame is ignored.
     * @param sampleWidth Bytes per sample (`1`, `2`, `3`, or `4`).
     * @param channels Number of interleaved channels per frame.
     * @throws IllegalArgumentException If [sampleWidth] is not in `1..4`.
     */
    fun pcmToInt64(pcm: ByteArray, sampleWidth: Int, channels: Int): Array<LongArray> {
        val frameCount = pcm.size / (sampleWidth * channels)
        val frames = Array(frameCount) { LongArray(channels) }
        var p = 0
        for (i in 0 until frameCount) {
            repeat(channels) { c ->
                frames[i][c] = when (sampleWidth) {
                    1 -> (pcm[p++].toInt() and 0xff).toLong() - 128
                    2 -> {
                        val v = (pcm[p++].toInt() and 0xff) or ((pcm[p++].toInt() and 0xff) shl 8)
                        val s = if (v and 0x8000 != 0) v or -0x10000 else v
                        s.toLong()
                    }
                    3 -> {
                        val u = (pcm[p++].toInt() and 0xff) or
                            ((pcm[p++].toInt() and 0xff) shl 8) or
                            ((pcm[p++].toInt() and 0xff) shl 16)
                        val s = if (u and 0x800000 != 0) u or -0x1000000 else u
                        s.toLong()
                    }
                    4 -> {
                        val v = (pcm[p++].toInt() and 0xff) or
                            ((pcm[p++].toInt() and 0xff) shl 8) or
                            ((pcm[p++].toInt() and 0xff) shl 16) or
                            ((pcm[p++].toInt() and 0xff) shl 24)
                        v.toLong()
                    }
                    else -> throw IllegalArgumentException("Unsupported sample width: ${sampleWidth * 8}-bit")
                }
            }
        }
        return frames
    }

    /**
     * Packs frame-major signed 64-bit samples (`frames[frame][channel]`) into a newly allocated
     * interleaved little-endian PCM byte array, saturating samples to the [sampleWidth] range.
     */
    fun int64ToPcm(frames: Array<LongArray>, sampleWidth: Int): ByteArray {
        val channels = frames.firstOrNull()?.size ?: 0
        val out = ByteArray(frames.size * channels * sampleWidth)
        var p = 0
        for (frame in frames) {
            for (v0 in frame) {
                p = writeSample(out, p, v0, sampleWidth)
            }
        }
        return out
    }

    /**
     * Interleaves planar channel arrays (`channels[channel][frame]`) into [output] starting at
     * [startFrame], writing all frames present in `channels[0]`.
     */
    fun writeInterleavedPcm(
        channels: Array<LongArray>,
        sampleWidth: Int,
        output: ByteArray,
        startFrame: Int,
    ) {
        writeInterleavedPcm(
            channels = channels,
            frameCount = channels.firstOrNull()?.size ?: 0,
            sampleWidth = sampleWidth,
            output = output,
            startFrame = startFrame,
        )
    }

    /**
     * Interleaves the first [frameCount] samples from planar [channels] (`channels[channel][frame]`)
     * into [output] starting at byte offset `startFrame * channels.size * sampleWidth`.
     *
     * Uses specialized tight loops with inline saturation for stereo (16/24/32-bit) and mono
     * (16/24-bit), falling back to [writeSample] for 8-bit or multi-channel layouts.
     */
    fun writeInterleavedPcm(
        channels: Array<LongArray>,
        frameCount: Int,
        sampleWidth: Int,
        output: ByteArray,
        startFrame: Int,
    ) {
        val chCount = channels.size
        var p = startFrame * chCount * sampleWidth
        if (chCount == 2) {
            val c0 = channels[0]
            val c1 = channels[1]
            when (sampleWidth) {
                2 -> {
                    for (t in 0 until frameCount) {
                        var v0 = c0[t]
                        if (v0 > 32767L) v0 = 32767L else if (v0 < -32768L) v0 = -32768L
                        val i0 = v0.toInt()
                        output[p] = i0.toByte()
                        output[p + 1] = (i0 ushr 8).toByte()

                        var v1 = c1[t]
                        if (v1 > 32767L) v1 = 32767L else if (v1 < -32768L) v1 = -32768L
                        val i1 = v1.toInt()
                        output[p + 2] = i1.toByte()
                        output[p + 3] = (i1 ushr 8).toByte()
                        p += 4
                    }
                    return
                }
                3 -> {
                    for (t in 0 until frameCount) {
                        var v0 = c0[t]
                        if (v0 > 8388607L) v0 = 8388607L else if (v0 < -8388608L) v0 = -8388608L
                        val i0 = v0.toInt()
                        output[p] = i0.toByte()
                        output[p + 1] = (i0 ushr 8).toByte()
                        output[p + 2] = (i0 ushr 16).toByte()

                        var v1 = c1[t]
                        if (v1 > 8388607L) v1 = 8388607L else if (v1 < -8388608L) v1 = -8388608L
                        val i1 = v1.toInt()
                        output[p + 3] = i1.toByte()
                        output[p + 4] = (i1 ushr 8).toByte()
                        output[p + 5] = (i1 ushr 16).toByte()
                        p += 6
                    }
                    return
                }
                4 -> {
                    for (t in 0 until frameCount) {
                        var v0 = c0[t]
                        if (v0 > 2147483647L) v0 = 2147483647L else if (v0 < -2147483648L) v0 = -2147483648L
                        val i0 = v0.toInt()
                        output[p] = i0.toByte()
                        output[p + 1] = (i0 ushr 8).toByte()
                        output[p + 2] = (i0 ushr 16).toByte()
                        output[p + 3] = (i0 ushr 24).toByte()

                        var v1 = c1[t]
                        if (v1 > 2147483647L) v1 = 2147483647L else if (v1 < -2147483648L) v1 = -2147483648L
                        val i1 = v1.toInt()
                        output[p + 4] = i1.toByte()
                        output[p + 5] = (i1 ushr 8).toByte()
                        output[p + 6] = (i1 ushr 16).toByte()
                        output[p + 7] = (i1 ushr 24).toByte()
                        p += 8
                    }
                    return
                }
            }
        } else if (chCount == 1) {
            val c0 = channels[0]
            when (sampleWidth) {
                2 -> {
                    for (t in 0 until frameCount) {
                        var v0 = c0[t]
                        if (v0 > 32767L) v0 = 32767L else if (v0 < -32768L) v0 = -32768L
                        val i0 = v0.toInt()
                        output[p] = i0.toByte()
                        output[p + 1] = (i0 ushr 8).toByte()
                        p += 2
                    }
                    return
                }
                3 -> {
                    for (t in 0 until frameCount) {
                        var v0 = c0[t]
                        if (v0 > 8388607L) v0 = 8388607L else if (v0 < -8388608L) v0 = -8388608L
                        val i0 = v0.toInt()
                        output[p] = i0.toByte()
                        output[p + 1] = (i0 ushr 8).toByte()
                        output[p + 2] = (i0 ushr 16).toByte()
                        p += 3
                    }
                    return
                }
            }
        }

        for (frame in 0 until frameCount) {
            for (c in 0 until chCount) {
                p = writeSample(output, p, channels[c][frame], sampleWidth)
            }
        }
    }

    /**
     * Saturates signed sample [value] to the valid range for [sampleWidth] and writes it in
     * little-endian PCM order at [offset], returning `offset + sampleWidth`.
     */
    private fun writeSample(output: ByteArray, offset: Int, value: Long, sampleWidth: Int): Int {
        val clipped = value.coerceIn(
            if (sampleWidth == 1) -128 else -(1L shl (sampleWidth * 8 - 1)),
            if (sampleWidth == 1) 127 else (1L shl (sampleWidth * 8 - 1)) - 1,
        )
        when (sampleWidth) {
            1 -> output[offset] = (clipped + 128).toInt().toByte()
            2 -> {
                val value16 = clipped.toInt()
                output[offset] = value16.toByte()
                output[offset + 1] = (value16 ushr 8).toByte()
            }
            3 -> {
                val value24 = clipped.toInt()
                output[offset] = value24.toByte()
                output[offset + 1] = (value24 ushr 8).toByte()
                output[offset + 2] = (value24 ushr 16).toByte()
            }
            4 -> {
                val value32 = clipped.toInt()
                output[offset] = value32.toByte()
                output[offset + 1] = (value32 ushr 8).toByte()
                output[offset + 2] = (value32 ushr 16).toByte()
                output[offset + 3] = (value32 ushr 24).toByte()
            }
        }
        return offset + sampleWidth
    }
}
