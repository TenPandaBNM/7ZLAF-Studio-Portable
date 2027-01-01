package com.github.tenpandabnm.zlafplayer.decoder

import java.io.ByteArrayOutputStream
import java.util.zip.CRC32
import java.util.zip.Deflater

/**
 * Minimal pure-JVM 8-bit PNG encoder used by [ArtworkDecoder] to reconstruct `7ZART\x02` planar
 * cover art into standard PNG byte streams.
 */
object PngEncoder {
    /**
     * Encodes planar 8-bit channel data into an unfiltered (PNG filter type `0`) 8-bit PNG image
     * with zlib level-1 `IDAT` compression.
     *
     * @param w Image width in pixels (`> 0`).
     * @param h Image height in pixels (`> 0`).
     * @param channels Channel count: `1` (Grayscale), `2` (Grayscale+Alpha), `3` (RGB), or `4` (RGBA).
     * @param planes Array of [channels] pixel planes, each containing at least `w * h` bytes in row-major order.
     * @param subtractGreen If `true` and `channels >= 3`, applies the inverse subtract-green color
     *   transform assuming planes are ordered `(G, R - G, B - G[, A])` modulo 256.
     * @return Complete PNG file bytes (`signature + IHDR + IDAT + IEND`).
     * @throws IllegalArgumentException If dimensions, channel count, or plane sizes are invalid.
     */
    fun encode(w: Int, h: Int, channels: Int, planes: Array<ByteArray>, subtractGreen: Boolean): ByteArray {
        require(w > 0 && h > 0) { "Invalid PNG dimensions: ${w}x${h}" }
        val colorType = when (channels) {
            1 -> 0
            2 -> 4
            3 -> 2
            4 -> 6
            else -> throw IllegalArgumentException("Unsupported PNG channel count: $channels")
        }
        require(planes.size == channels) { "Expected $channels plane(s), got ${planes.size}" }
        val planePixels = w * h
        for (c in 0 until channels) {
            require(planes[c].size >= planePixels) { "Plane $c length (${planes[c].size}) is smaller than ${w}x${h}" }
        }
        val rowPixelBytes = w * channels
        val scanlines = ByteArray((rowPixelBytes + 1) * h)
        val useSubtractGreen = subtractGreen && channels >= 3
        var p = 0
        for (y in 0 until h) {
            val rowStart = p
            scanlines[p++] = 0
            for (x in 0 until w) {
                val i = y * w + x
                if (useSubtractGreen) {
                    val g = planes[0][i].toInt() and 0xff
                    val r = ((planes[1][i].toInt() and 0xff) + g) and 0xff
                    val b = ((planes[2][i].toInt() and 0xff) + g) and 0xff
                    scanlines[p++] = r.toByte()
                    scanlines[p++] = g.toByte()
                    scanlines[p++] = b.toByte()
                    if (channels == 4) scanlines[p++] = planes[3][i]
                } else {
                    for (c in 0 until channels) scanlines[p++] = planes[c][i]
                }
            }
            check((p - rowStart - 1) == rowPixelBytes) {
                "PNG scanline $y byte length (${p - rowStart - 1}) did not match width * channels ($rowPixelBytes)"
            }
        }
        check(p == scanlines.size) { "PNG scanlines buffer length mismatch ($p != ${scanlines.size})" }
        val output = ByteArrayOutputStream()
        output.write(byteArrayOf(137.toByte(),80.toByte(),78.toByte(),71.toByte(),13.toByte(),10.toByte(),26.toByte(),10.toByte()))
        chunk(output, "IHDR".toByteArray(), byteArrayOf(
            (w ushr 24).toByte(), (w ushr 16).toByte(), (w ushr 8).toByte(), w.toByte(),
            (h ushr 24).toByte(), (h ushr 16).toByte(), (h ushr 8).toByte(), h.toByte(),
            8.toByte(), colorType.toByte(), 0.toByte(), 0.toByte(), 0.toByte()
        ))
        val deflated = Deflater(1).let { d -> d.setInput(scanlines); d.finish(); d.compress() }
        chunk(output, "IDAT".toByteArray(), deflated)
        chunk(output, "IEND".toByteArray(), ByteArray(0))
        return output.toByteArray()
    }

    /** Drains all deflated bytes from this [Deflater] and calls [Deflater.end]. */
    private fun Deflater.compress(): ByteArray {
        val out = ByteArrayOutputStream()
        val buf = ByteArray(32768)
        while (!finished()) {
            val n = deflate(buf)
            if (n > 0) out.write(buf, 0, n)
        }
        end()
        return out.toByteArray()
    }

    /** Writes a single PNG chunk: big-endian u32 length, 4-byte [type], [data], and big-endian CRC-32. */
    private fun chunk(out: ByteArrayOutputStream, type: ByteArray, data: ByteArray) {
        val len = data.size
        out.write(byteArrayOf((len ushr 24).toByte(), (len ushr 16).toByte(), (len ushr 8).toByte(), len.toByte()))
        out.write(type)
        out.write(data)
        val crc = CRC32()
        crc.update(type)
        crc.update(data)
        val v = crc.value
        out.write(byteArrayOf((v ushr 24).toByte(), (v ushr 16).toByte(), (v ushr 8).toByte(), v.toByte()))
    }
}
