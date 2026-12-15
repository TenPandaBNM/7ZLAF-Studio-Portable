package com.github.tenpandabnm.zlafplayer.decoder

import org.tukaani.xz.LZMA2Options
import org.tukaani.xz.XZOutputStream
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.EOFException
import java.io.InputStream
import java.io.OutputStream

/**
 * Zero-reencode `.7ZLAF` v5 metadata / `7ZART` artwork updater. The compressed audio payload after
 * the tag and artwork blocks is streamed verbatim with bounded (< 6 MiB) heap overhead.
 */
object SevenZlafV5TagWriter {
    private val MAGIC_V5 = byteArrayOf(0x37, 0x5A, 0x4C, 0x41, 0x46, 0x05)
    private val ART_MAGIC_LZMA = byteArrayOf(0x37, 0x5A, 0x41, 0x52, 0x54, 0x01)
    const val MAX_COVER_BYTES = 4 * 1024 * 1024
    private const val MAX_HEADER_TAG_BYTES = 2 * 1024 * 1024L
    private const val MAX_HEADER_ART_BYTES = 32 * 1024 * 1024L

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
        val out = ByteArrayOutputStream(source.size + 512)
        updateStream(
            input = ByteArrayInputStream(source),
            sourceLength = source.size.toLong(),
            output = out,
            tagUpdates = tagUpdates,
            artwork = artwork,
        )
        return out.toByteArray()
    }

    fun updateStream(
        input: InputStream,
        sourceLength: Long,
        output: OutputStream,
        tagUpdates: Map<String, String>,
        artwork: ArtworkChange = ArtworkChange(),
        checkCancelled: (() -> Unit)? = null,
    ) {
        require(sourceLength < 0L || sourceLength >= 64L) { "Truncated .7ZLAF container" }
        val fixedHeader = readExact(input, 40)
        require(fixedHeader.copyOfRange(0, 6).contentEquals(MAGIC_V5)) { "Only .7ZLAF v5 is writable" }

        val oldTlenLong = u32Long(fixedHeader, 32)
        val oldAlenLong = u32Long(fixedHeader, 36)
        require(oldTlenLong in 0L..MAX_HEADER_TAG_BYTES && oldAlenLong in 0L..MAX_HEADER_ART_BYTES) {
            "Corrupt v5 header lengths"
        }
        if (sourceLength >= 0L) {
            require(40L + oldTlenLong + oldAlenLong + 24L <= sourceLength) { "Corrupt v5 header lengths" }
        }
        val oldTlen = oldTlenLong.toInt()
        val oldAlen = oldAlenLong.toInt()

        val oldTagBytes = if (oldTlen > 0) readExact(input, oldTlen) else ByteArray(0)
        val existing = if (oldTlen > 0) FlatTagJson.parseStrict(oldTagBytes) else emptyMap()

        val candidateTags = existing.toMutableMap()
        for ((k, v) in tagUpdates) {
            val key = k.trim()
            if (key.isEmpty()) continue
            val trimmed = v.trim()
            if (trimmed.isEmpty()) {
                candidateTags.remove(key)
            } else {
                candidateTags[key] = trimmed
            }
        }
        val merged = FlatTagJson.preserveV6Provenance(existing, candidateTags).toMutableMap()

        val keepExistingArt = !artwork.remove && artwork.newBytes == null
        val oldArtBytes = if (oldAlen > 0) {
            if (keepExistingArt) {
                readExact(input, oldAlen)
            } else {
                skipExact(input, oldAlenLong)
                ByteArray(0)
            }
        } else {
            ByteArray(0)
        }

        val storedArt = when {
            artwork.remove -> {
                merged.remove("art_mime")
                merged.remove("art_codec")
                merged.remove("art_orig_bytes")
                merged.remove("art_file")
                ByteArray(0)
            }
            artwork.newBytes != null -> {
                merged.remove("art_file")
                packArtwork(artwork.newBytes, merged)
            }
            else -> oldArtBytes
        }

        val tagJson = FlatTagJson.serialize(merged)
        val tagBytes = tagJson.toByteArray(Charsets.UTF_8)
        val outHeader = ByteArray(40)
        fixedHeader.copyInto(outHeader, 0, 0, 32)
        putU32(outHeader, 32, tagBytes.size)
        putU32(outHeader, 36, storedArt.size)

        output.write(outHeader)
        if (tagBytes.isNotEmpty()) output.write(tagBytes)
        if (storedArt.isNotEmpty()) output.write(storedArt)

        val copyBuf = ByteArray(64 * 1024)
        var audioBytesCopied = 0L
        while (true) {
            checkCancelled?.invoke()
            val n = input.read(copyBuf)
            if (n < 0) break
            output.write(copyBuf, 0, n)
            audioBytesCopied += n.toLong()
        }
        require(audioBytesCopied >= 24L) { "Truncated .7ZLAF v5 audio stream" }
    }

    fun compressedAudioSlice(source: ByteArray): ByteArray {
        require(source.size >= 64) { "Truncated .7ZLAF container" }
        val oldTlen = u32Long(source, 32)
        val oldAlen = u32Long(source, 36)
        val start = 40L + oldTlen + oldAlen
        require(start in 40L..source.size.toLong()) { "Corrupt v5 header lengths" }
        return source.copyOfRange(start.toInt(), source.size)
    }

    private fun packArtwork(raw: ByteArray, tags: MutableMap<String, String>): ByteArray {
        require(raw.size in 1..MAX_COVER_BYTES) { "Cover art size out of range (max 4 MiB)" }
        require(ImageMime.isSupportedCover(raw)) { "Cover art must be JPEG or PNG" }
        val mime = ImageMime.detect(raw)
        val xz = xzCompressLowHeap(raw)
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

    private fun xzCompressLowHeap(payload: ByteArray): ByteArray {
        val bos = ByteArrayOutputStream(payload.size / 2)
        // Preset 3 uses a 1 MiB dictionary (~6 MiB encoder footprint, safe on 128 MiB ART heap devices).
        val opts = LZMA2Options(3)
        XZOutputStream(bos, opts).use { it.write(payload) }
        return bos.toByteArray()
    }

    private fun readExact(input: InputStream, count: Int): ByteArray {
        val buf = ByteArray(count)
        var off = 0
        while (off < count) {
            val n = input.read(buf, off, count - off)
            if (n < 0) throw IllegalArgumentException("Truncated .7ZLAF container")
            off += n
        }
        return buf
    }

    private fun skipExact(input: InputStream, count: Long) {
        var rem = count
        val scratch = ByteArray(16 * 1024)
        while (rem > 0L) {
            val skipped = input.skip(rem)
            if (skipped > 0L) {
                rem -= skipped
                continue
            }
            val n = input.read(scratch, 0, minOf(scratch.size.toLong(), rem).toInt())
            if (n < 0) throw EOFException("Truncated .7ZLAF artwork block")
            rem -= n.toLong()
        }
    }

    private fun u32Long(data: ByteArray, pos: Int): Long =
        ((data[pos].toLong() and 0xffL) or
            ((data[pos + 1].toLong() and 0xffL) shl 8) or
            ((data[pos + 2].toLong() and 0xffL) shl 16) or
            ((data[pos + 3].toLong() and 0xffL) shl 24)) and 0xffffffffL

    private fun putU32(out: ByteArray, pos: Int, value: Int) {
        out[pos] = (value and 0xff).toByte()
        out[pos + 1] = ((value ushr 8) and 0xff).toByte()
        out[pos + 2] = ((value ushr 16) and 0xff).toByte()
        out[pos + 3] = ((value ushr 24) and 0xff).toByte()
    }
}
