package com.github.tenpandabnm.zlafplayer.decoder

import org.tukaani.xz.XZInputStream
import java.io.ByteArrayInputStream

object ArtworkDecoder {
    fun decompressArtwork(stored: ByteArray): ByteArray {
        if (stored.isEmpty()) return stored
        if (stored.size >= 6 &&
            stored.copyOfRange(0, 6).contentEquals("7ZART\u0001".toByteArray(Charsets.UTF_8))
        ) {
            return xzDecompress(stored.copyOfRange(6, stored.size))
        }
        if (stored.size >= 6 &&
            stored.copyOfRange(0, 6).contentEquals("7ZART\u0002".toByteArray(Charsets.UTF_8))
        ) {
            return decodePlanarPng(stored)
        }
        return stored
    }

    private fun xzDecompress(data: ByteArray): ByteArray =
        XZInputStream(ByteArrayInputStream(data), -1).use { it.readBytes() }

    private fun decodePlanarPng(stored: ByteArray): ByteArray {
        if (stored.size < 16) throw IllegalArgumentException("Truncated 7ZART planar artwork")
        val w = readU32Le(stored, 6)
        val h = readU32Le(stored, 10)
        val ch = stored[14].toInt() and 0xff
        val flags = stored[15].toInt() and 0xff
        val raw = xzDecompress(stored.copyOfRange(16, stored.size))
        val planeSize = w * h
        if (raw.size < planeSize * ch) throw IllegalArgumentException("Truncated 7ZART planar pixels")
        val planes = Array(ch) { ByteArray(planeSize) }
        for (i in 0 until ch) raw.copyInto(planes[i], 0, i * planeSize, (i + 1) * planeSize)
        val fid = (flags ushr 1) and 3
        for (i in 0 until ch) {
            val p = planes[i]
            if (fid == 1) for (y in 0 until h) for (x in 1 until w) p[y * w + x] =
                ((p[y * w + x].toInt() and 0xff) + (p[y * w + x - 1].toInt() and 0xff)).toByte()
            if (fid == 2) for (y in 1 until h) for (x in 0 until w) p[y * w + x] =
                ((p[y * w + x].toInt() and 0xff) + (p[(y - 1) * w + x].toInt() and 0xff)).toByte()
            if (fid == 3) {
                for (y in 0 until h) for (x in 1 until w) p[y * w + x] =
                    ((p[y * w + x].toInt() and 0xff) + (p[y * w + x - 1].toInt() and 0xff)).toByte()
                for (y in 1 until h) for (x in 0 until w) p[y * w + x] =
                    ((p[y * w + x].toInt() and 0xff) + (p[(y - 1) * w + x].toInt() and 0xff)).toByte()
            }
        }
        return PngEncoder.encode(w, h, ch, planes, flags and 1 != 0)
    }

    private fun readU32Le(data: ByteArray, pos: Int): Int =
        (data[pos].toInt() and 0xff) or ((data[pos + 1].toInt() and 0xff) shl 8) or
            ((data[pos + 2].toInt() and 0xff) shl 16) or ((data[pos + 3].toInt() and 0xff) shl 24)
}
