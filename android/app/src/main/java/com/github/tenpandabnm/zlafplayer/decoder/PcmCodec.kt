package com.github.tenpandabnm.zlafplayer.decoder

object PcmCodec {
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

    fun writeInterleavedPcm(
        channels: Array<LongArray>,
        frameCount: Int,
        sampleWidth: Int,
        output: ByteArray,
        startFrame: Int,
    ) {
        var p = startFrame * channels.size * sampleWidth
        for (frame in 0 until frameCount) {
            for (channel in channels) {
                p = writeSample(output, p, channel[frame], sampleWidth)
            }
        }
    }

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
                val value24 = if (clipped < 0) clipped + 0x1000000 else clipped
                output[offset] = value24.toByte()
                output[offset + 1] = (value24.toInt() ushr 8).toByte()
                output[offset + 2] = (value24.toInt() ushr 16).toByte()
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
