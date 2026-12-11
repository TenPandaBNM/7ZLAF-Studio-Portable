package com.github.tenpandabnm.zlafplayer.decoder

import org.tukaani.xz.LZMA2Options
import org.tukaani.xz.XZOutputStream
import java.io.ByteArrayOutputStream

/**
 * Zero-reencode `.7ZLAF` v5 metadata / `7ZART` artwork updater. The compressed audio payload after
 * the tag and artwork blocks is copied verbatim.
 */
object SevenZlafV5TagWriter {
    private val MAGIC_V5 = byteArrayOf(0x37, 0x5A, 0x4C, 0x41, 0x46, 0x05)
    private val ART_MAGIC_LZMA = byteArrayOf(0x37, 0x5A, 0x41, 0x52, 0x54, 0x01)
    const val MAX_COVER_BYTES = 4 * 1024 * 1024

    data class ArtworkChange(
        val keepExisting: Boolean = true,
        val remove: Boolean = false,
        val newBytes: ByteArray? = null,
    )

    fun update(
        source: ByteArray,
        tagUpdates: Map<String, String>,
        artwork: ArtworkChange = ArtworkChange(),
    ): ByteArray {
        require(source.size >= 40 + 24) { "Truncated .7ZLAF container" }
        require(source.copyOfRange(0, 6).contentEquals(MAGIC_V5)) { "Only .7ZLAF v5 is writable" }
        val oldTlen = u32(source, 32)
        val oldAlen = u32(source, 36)
        val headerEnd = 40L + oldTlen + oldAlen
        require(headerEnd + 24 <= source.size) { "Corrupt v5 header lengths" }

        val existing = if (oldTlen > 0) {
            FlatTagJson.parse(source.copyOfRange(40, 40 + oldTlen))
        } else {
            emptyMap()
        }
        val merged = FlatTagJson.preserveV6Provenance(
            existing,
            existing + tagUpdates.filterValues { it.isNotBlank() },
        ).toMutableMap()

        val storedArt = when {
            artwork.remove -> {
                merged.remove("art_mime")
                merged.remove("art_codec")
                merged.remove("art_orig_bytes")
                ByteArray(0)
            }
            artwork.newBytes != null -> packArtwork(artwork.newBytes, merged)
            else -> source.copyOfRange(40 + oldTlen, 40 + oldTlen + oldAlen)
        }

        val tagJson = FlatTagJson.serialize(merged)
        val tagBytes = tagJson.toByteArray(Charsets.UTF_8)
        val audioPayload = source.copyOfRange((40 + oldTlen + oldAlen).toInt(), source.size)
        val out = ByteArray(40 + tagBytes.size + storedArt.size + audioPayload.size)
        source.copyInto(out, 0, 0, 32)
        putU32(out, 32, tagBytes.size)
        putU32(out, 36, storedArt.size)
        tagBytes.copyInto(out, 40)
        storedArt.copyInto(out, 40 + tagBytes.size)
        audioPayload.copyInto(out, 40 + tagBytes.size + storedArt.size)
        return out
    }

    fun compressedAudioSlice(source: ByteArray): ByteArray {
        val oldTlen = u32(source, 32)
        val oldAlen = u32(source, 36)
        return source.copyOfRange(40 + oldTlen + oldAlen, source.size)
    }

    private fun packArtwork(raw: ByteArray, tags: MutableMap<String, String>): ByteArray {
        require(raw.size in 1..MAX_COVER_BYTES) { "Cover art size out of range" }
        require(ImageMime.isSupportedCover(raw)) { "Cover art must be JPEG or PNG" }
        val mime = ImageMime.detect(raw)
        val xz = xzCompress(raw)
        val stored = if (6 + xz.size < raw.size) {
            ByteArray(6 + xz.size).also {
                ART_MAGIC_LZMA.copyInto(it)
                xz.copyInto(it, 6)
            }.also {
                tags["art_codec"] = "7ZART-LZMA2"
            }
        } else {
            raw.also { tags["art_codec"] = "Raw" }
        }
        tags["art_mime"] = mime
        tags["art_orig_bytes"] = raw.size.toString()
        return stored
    }

    private fun xzCompress(payload: ByteArray): ByteArray {
        val bos = ByteArrayOutputStream(payload.size / 2)
        XZOutputStream(bos, LZMA2Options(6)).use { it.write(payload) }
        return bos.toByteArray()
    }

    private fun u32(data: ByteArray, pos: Int): Int =
        (data[pos].toInt() and 0xff) or
            ((data[pos + 1].toInt() and 0xff) shl 8) or
            ((data[pos + 2].toInt() and 0xff) shl 16) or
            ((data[pos + 3].toInt() and 0xff) shl 24)

    private fun putU32(out: ByteArray, pos: Int, value: Int) {
        out[pos] = (value and 0xff).toByte()
        out[pos + 1] = ((value shr 8) and 0xff).toByte()
        out[pos + 2] = ((value shr 16) and 0xff).toByte()
        out[pos + 3] = ((value shr 24) and 0xff).toByte()
    }
}