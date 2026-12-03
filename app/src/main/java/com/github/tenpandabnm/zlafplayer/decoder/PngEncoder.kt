package com.github.tenpandabnm.zlafplayer.decoder

import java.io.ByteArrayOutputStream
import java.util.zip.CRC32
import java.util.zip.Deflater

object PngEncoder {
    fun encode(w: Int, h: Int, channels: Int, planes: Array<ByteArray>, subtractGreen: Boolean): ByteArray {
        val scanlines = ByteArray((w * channels + 1) * h)
        var p = 0
        for (y in 0 until h) {
            scanlines[p++] = 0
            for (x in 0 until w) {
                val i = y * w + x
                if (subtractGreen) {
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
        }
        val output = ByteArrayOutputStream()
        output.write(byteArrayOf(137.toByte(),80.toByte(),78.toByte(),71.toByte(),13.toByte(),10.toByte(),26.toByte(),10.toByte()))
        chunk(output, "IHDR".toByteArray(), byteArrayOf(
            (w ushr 24).toByte(), (w ushr 16).toByte(), (w ushr 8).toByte(), w.toByte(),
            (h ushr 24).toByte(), (h ushr 16).toByte(), (h ushr 8).toByte(), h.toByte(),
            8.toByte(), (if (channels == 4) 6 else 2).toByte(), 0.toByte(), 0.toByte(), 0.toByte()
        ))
        val deflated = Deflater(1).let { d -> d.setInput(scanlines); d.finish(); d.compress() }
        chunk(output, "IDAT".toByteArray(), deflated)
        chunk(output, "IEND".toByteArray(), ByteArray(0))
        return output.toByteArray()
    }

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
