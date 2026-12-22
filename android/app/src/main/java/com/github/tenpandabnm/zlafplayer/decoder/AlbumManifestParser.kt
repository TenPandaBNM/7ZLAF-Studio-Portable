package com.github.tenpandabnm.zlafplayer.decoder

import org.json.JSONObject
import java.io.File
import java.io.FileDescriptor
import java.io.FileInputStream
import java.io.IOException
import java.io.RandomAccessFile
import java.nio.ByteBuffer
import java.nio.channels.FileChannel
import java.util.zip.CRC32

/**
 * Positional parser for `7ZLAF\x06` container headers, 20-byte chunk seek tables,
 * CRC-32 validation, artwork slices, and `schema_version = 1` UTF-8 JSON manifests.
 *
 * Uses `FileChannel.read(ByteBuffer, position)` exclusively so multi-hundred-MiB album
 * containers are inspected and streamed without loading the file onto the JVM heap.
 */
object AlbumManifestParser {
    const val HEADER_BYTES = 64
    const val CHUNK_ENTRY_BYTES = 20
    const val MAX_CHUNKS = 1_000_000
    const val MAX_MANIFEST_BYTES = 16L * 1024L * 1024L
    const val MAX_ARTWORK_BYTES = 32L * 1024L * 1024L

    const val FLAG_ALBUM_CONTAINER = 0x0001
    const val FLAG_CHUNK_ALIGNED_TRACKS = 0x0002
    const val FLAG_V5_TRACK_FRAMES = 0x0004

    val V6_MAGIC = byteArrayOf(0x37, 0x5A, 0x4C, 0x41, 0x46, 0x06)

    data class ContainerHeader(
        val flags: Int,
        val audioSectionOffset: Long,
        val chunkTableOffset: Long,
        val artworkSectionOffset: Long,
        val manifestOffset: Long,
        val manifestLength: Long,
        val chunkCount: Int,
        val headerCrc32: Long,
    ) {
        val isAlbumContainer: Boolean get() = (flags and FLAG_ALBUM_CONTAINER) != 0
        val isChunkAlignedTracks: Boolean get() = (flags and FLAG_CHUNK_ALIGNED_TRACKS) != 0
        val hasV5TrackFrames: Boolean get() = (flags and FLAG_V5_TRACK_FRAMES) != 0
    }

    data class ChunkEntry(
        val index: Int,
        val relativeOffset: Long,
        val compressedBytes: Int,
        val frameCount: Int,
        val chunkCrc32: Long,
    ) {
        fun absoluteOffset(header: ContainerHeader): Long = header.audioSectionOffset + relativeOffset
    }

    data class EncoderInfo(
        val name: String,
        val version: String,
        val profile: String?,
    )

    data class AudioInfo(
        val sampleRate: Int,
        val channels: Int,
        val bitDepth: Int,
        val totalSamples: Long,
    ) {
        val sampleWidth: Int get() = bitDepth / 8
    }

    data class AlbumMetadata(
        val album: String?,
        val albumArtist: String?,
        val releaseDate: String?,
        val genre: String?,
        val discNumber: Int?,
        val discTotal: Int?,
        val replaygainAlbumDb: Double?,
        val replaygainAlbumPeak: Double?,
    )

    data class ArtworkBlob(
        val id: String,
        val mime: String,
        val role: String?,
        val width: Int?,
        val height: Int?,
        val byteOffset: Long,
        val byteLength: Long,
    )

    data class TrackEntry(
        val index: Int,
        val title: String?,
        val artist: String?,
        val isrc: String?,
        val startSample: Long,
        val endSample: Long,
        val pregapSamples: Long,
        val firstChunkIndex: Int,
        val chunkSampleOffset: Long,
        val artId: String?,
        val replaygainTrackDb: Double?,
        val replaygainTrackPeak: Double?,
        val sampleRate: Int = 0,
        val channels: Int = 0,
        val bitDepth: Int = 0,
    ) {
        val sampleWidth: Int get() = bitDepth / 8
        val frameCount: Long get() = (endSample - startSample).coerceAtLeast(0L)
    }

    data class AlbumManifest(
        val schemaVersion: Int,
        val containerMode: String,
        val encoder: EncoderInfo,
        val audio: AudioInfo,
        val albumMetadata: AlbumMetadata,
        val artworkBlobs: List<ArtworkBlob>,
        val tracks: List<TrackEntry>,
    ) {
        fun artworkById(artId: String?): ArtworkBlob? {
            if (artId.isNullOrBlank()) return null
            return artworkBlobs.firstOrNull { it.id == artId }
        }

        fun primaryArtwork(artId: String?): ArtworkBlob? =
            artworkById(artId)
                ?: artworkBlobs.firstOrNull { it.role.equals("front_cover", ignoreCase = true) }
                ?: artworkBlobs.firstOrNull()
    }

    data class ParsedContainer(
        val header: ContainerHeader,
        val chunks: List<ChunkEntry>,
        val manifest: AlbumManifest,
    )

    fun isV6Magic(bytes: ByteArray, offset: Int = 0): Boolean =
        bytes.size - offset >= 6 &&
            bytes[offset] == V6_MAGIC[0] &&
            bytes[offset + 1] == V6_MAGIC[1] &&
            bytes[offset + 2] == V6_MAGIC[2] &&
            bytes[offset + 3] == V6_MAGIC[3] &&
            bytes[offset + 4] == V6_MAGIC[4] &&
            bytes[offset + 5] == V6_MAGIC[5]

    fun isV6Channel(channel: FileChannel): Boolean {
        val size = channel.size()
        if (size < 6L) return false
        val magic = readExact(channel, 0L, 6)
        return isV6Magic(magic)
    }

    fun isV6File(file: File): Boolean =
        RandomAccessFile(file, "r").use { raf ->
            isV6Channel(raf.channel)
        }

    fun isV6FileDescriptor(fd: FileDescriptor): Boolean {
        val channel = FileInputStream(fd).channel
        return isV6Channel(channel)
    }

    fun crc32(bytes: ByteArray, offset: Int = 0, length: Int = bytes.size - offset): Long {
        val crc = CRC32()
        crc.update(bytes, offset, length)
        return crc.value and 0xFFFF_FFFFL
    }

    fun parseFile(file: File, verifyAllChunkCrcs: Boolean = false): ParsedContainer =
        RandomAccessFile(file, "r").use { raf ->
            parseChannel(raf.channel, raf.length(), verifyAllChunkCrcs)
        }

    /**
     * Parses a `7ZLAF\x06` container from a caller-owned seekable [FileDescriptor]
     * without closing [fd].
     */
    fun parseFileDescriptor(
        fd: FileDescriptor,
        length: Long = -1L,
        verifyAllChunkCrcs: Boolean = false,
    ): ParsedContainer {
        val channel = FileInputStream(fd).channel
        val effectiveLen = if (length > 0L) length else channel.size()
        return parseChannel(channel, effectiveLen, verifyAllChunkCrcs)
    }

    fun parseChannel(
        channel: FileChannel,
        fileSize: Long = channel.size(),
        verifyAllChunkCrcs: Boolean = false,
    ): ParsedContainer {
        if (fileSize < HEADER_BYTES.toLong()) {
            throw IllegalArgumentException("Truncated 7ZLAF v6 container: $fileSize bytes")
        }
        val headerBytes = readExact(channel, 0L, HEADER_BYTES)
        val header = parseHeader(headerBytes, fileSize)
        val tableBytesLen = header.chunkCount.toLong() * CHUNK_ENTRY_BYTES.toLong()
        val tableBytes = if (tableBytesLen == 0L) {
            ByteArray(0)
        } else {
            readExact(channel, header.chunkTableOffset, tableBytesLen.toInt())
        }
        val chunks = parseChunkTable(tableBytes, header, fileSize)
        val manifestBytes = readExact(channel, header.manifestOffset, header.manifestLength.toInt())
        val manifest = parseManifestJson(manifestBytes.toString(Charsets.UTF_8), header, chunks)
        if (verifyAllChunkCrcs) {
            for (chunk in chunks) {
                verifyChunkCrc32(channel, header, chunk)
            }
        }
        return ParsedContainer(header, chunks, manifest)
    }

    fun parseHeader(headerBytes: ByteArray, fileSize: Long): ContainerHeader {
        if (headerBytes.size < HEADER_BYTES) {
            throw IllegalArgumentException("Truncated 7ZLAF v6 header")
        }
        if (!isV6Magic(headerBytes, 0)) {
            throw IllegalArgumentException("Invalid 7ZLAF v6 magic")
        }
        val storedCrc = readU32Le(headerBytes, 60)
        val computedCrc = crc32(headerBytes, 0, 60)
        if (storedCrc != computedCrc) {
            throw IllegalArgumentException(
                "7ZLAF v6 header CRC-32 mismatch: expected 0x${storedCrc.toString(16)}, got 0x${computedCrc.toString(16)}",
            )
        }
        val flags = readU16Le(headerBytes, 6)
        val audioOffset = readU64LeChecked(headerBytes, 8, "audio_section_offset")
        val chunkTableOffset = readU64LeChecked(headerBytes, 16, "chunk_table_offset")
        val artworkOffset = readU64LeChecked(headerBytes, 24, "artwork_section_offset")
        val manifestOffset = readU64LeChecked(headerBytes, 32, "manifest_offset")
        val manifestLength = readU64LeChecked(headerBytes, 40, "manifest_length")
        val chunkCountLong = readU32Le(headerBytes, 48)

        if (audioOffset != HEADER_BYTES.toLong()) {
            throw IllegalArgumentException("Invalid audio_section_offset: $audioOffset (expected 64)")
        }
        if (chunkCountLong > MAX_CHUNKS.toLong()) {
            throw IllegalArgumentException("chunk_count exceeds limit: $chunkCountLong")
        }
        val chunkCount = chunkCountLong.toInt()
        val chunkTableBytes = chunkCount.toLong() * CHUNK_ENTRY_BYTES.toLong()

        if (chunkTableOffset < audioOffset || chunkTableOffset > fileSize - chunkTableBytes) {
            throw IllegalArgumentException("chunk_table_offset out of bounds: $chunkTableOffset")
        }
        val chunkTableEnd = chunkTableOffset + chunkTableBytes
        if (artworkOffset < chunkTableEnd || artworkOffset > fileSize) {
            throw IllegalArgumentException("artwork_section_offset out of bounds: $artworkOffset")
        }
        if (manifestLength < 2L || manifestLength > MAX_MANIFEST_BYTES) {
            throw IllegalArgumentException("Invalid manifest_length: $manifestLength")
        }
        if (manifestOffset < artworkOffset || manifestOffset > fileSize - manifestLength) {
            throw IllegalArgumentException("manifest_offset out of bounds: $manifestOffset")
        }
        return ContainerHeader(
            flags = flags,
            audioSectionOffset = audioOffset,
            chunkTableOffset = chunkTableOffset,
            artworkSectionOffset = artworkOffset,
            manifestOffset = manifestOffset,
            manifestLength = manifestLength,
            chunkCount = chunkCount,
            headerCrc32 = storedCrc,
        )
    }

    fun parseChunkTable(
        tableBytes: ByteArray,
        header: ContainerHeader,
        fileSize: Long,
    ): List<ChunkEntry> {
        val expectedLen = header.chunkCount.toLong() * CHUNK_ENTRY_BYTES.toLong()
        if (tableBytes.size.toLong() != expectedLen) {
            throw IllegalArgumentException("Chunk seek table length mismatch: got ${tableBytes.size}, expected $expectedLen")
        }
        val audioEnd = header.chunkTableOffset.coerceAtMost(fileSize)
        val audioSpan = audioEnd - header.audioSectionOffset
        val out = ArrayList<ChunkEntry>(header.chunkCount)
        for (i in 0 until header.chunkCount) {
            val base = i * CHUNK_ENTRY_BYTES
            val relOffset = readU64LeChecked(tableBytes, base, "chunk[$i].relative_offset")
            val compBytesLong = readU32Le(tableBytes, base + 8)
            val frameCountLong = readU32Le(tableBytes, base + 12)
            val chunkCrc = readU32Le(tableBytes, base + 16)
            if (compBytesLong <= 0L || compBytesLong > Int.MAX_VALUE.toLong()) {
                throw IllegalArgumentException("Invalid chunk[$i].compressed_bytes: $compBytesLong")
            }
            if (frameCountLong <= 0L || frameCountLong > Int.MAX_VALUE.toLong()) {
                throw IllegalArgumentException("Invalid chunk[$i].frame_count: $frameCountLong")
            }
            if (compBytesLong > audioSpan || relOffset > audioSpan - compBytesLong) {
                throw IllegalArgumentException(
                    "chunk[$i] out of audio section bounds (rel=$relOffset, len=$compBytesLong, span=$audioSpan)",
                )
            }
            out += ChunkEntry(
                index = i,
                relativeOffset = relOffset,
                compressedBytes = compBytesLong.toInt(),
                frameCount = frameCountLong.toInt(),
                chunkCrc32 = chunkCrc,
            )
        }
        return out
    }

    fun verifyChunkCrc32(channel: FileChannel, header: ContainerHeader, entry: ChunkEntry) {
        val raw = readChunkBytes(channel, header, entry, verifyCrc = false)
        val actual = crc32(raw)
        if (actual != entry.chunkCrc32) {
            throw IllegalArgumentException(
                "Chunk ${entry.index} CRC-32 mismatch: expected 0x${entry.chunkCrc32.toString(16)}, got 0x${actual.toString(16)}",
            )
        }
    }

    fun readChunkBytes(
        channel: FileChannel,
        header: ContainerHeader,
        entry: ChunkEntry,
        verifyCrc: Boolean = true,
    ): ByteArray {
        val absPos = entry.absoluteOffset(header)
        val data = readExact(channel, absPos, entry.compressedBytes)
        if (verifyCrc) {
            val actual = crc32(data)
            if (actual != entry.chunkCrc32) {
                throw IllegalArgumentException(
                    "Chunk ${entry.index} CRC-32 mismatch: expected 0x${entry.chunkCrc32.toString(16)}, got 0x${actual.toString(16)}",
                )
            }
        }
        return data
    }

    fun readArtworkBytes(
        channel: FileChannel,
        header: ContainerHeader,
        blob: ArtworkBlob,
    ): ByteArray {
        if (blob.byteLength < 0L || blob.byteLength > MAX_ARTWORK_BYTES) {
            throw IllegalArgumentException("Artwork blob '${blob.id}' length out of bounds: ${blob.byteLength}")
        }
        val artworkSpan = header.manifestOffset - header.artworkSectionOffset
        if (blob.byteOffset < 0L || blob.byteLength > artworkSpan || blob.byteOffset > artworkSpan - blob.byteLength) {
            throw IllegalArgumentException("Artwork blob '${blob.id}' exceeds artwork section bounds")
        }
        return readExact(channel, header.artworkSectionOffset + blob.byteOffset, blob.byteLength.toInt())
    }

    fun parseManifestJson(
        jsonText: String,
        header: ContainerHeader? = null,
        chunks: List<ChunkEntry>? = null,
    ): AlbumManifest {
        val root = try {
            JSONObject(jsonText)
        } catch (e: Exception) {
            throw IllegalArgumentException("Malformed 7ZLAF v6 JSON manifest: ${e.message}", e)
        }
        val schemaVersion = root.optInt("schema_version", -1)
        if (schemaVersion != 1) {
            throw IllegalArgumentException("Unsupported 7ZLAF v6 manifest schema_version: $schemaVersion")
        }
        val containerMode = root.optString("container_mode", "single")
        if (containerMode != "single" && containerMode != "album") {
            throw IllegalArgumentException("Invalid container_mode: $containerMode")
        }

        val encObj = root.optJSONObject("encoder")
        val encoder = EncoderInfo(
            name = encObj?.optString("name").orEmpty(),
            version = encObj?.optString("version").orEmpty(),
            profile = encObj?.optNullableString("profile"),
        )

        val audioObj = root.getJSONObject("audio")
        val sampleRate = audioObj.getInt("sample_rate")
        val channels = audioObj.getInt("channels")
        val bitDepth = audioObj.getInt("bit_depth")
        val totalSamples = audioObj.getLong("total_samples")
        if (sampleRate <= 0 || channels !in 1..8 || (bitDepth != 8 && bitDepth != 16 && bitDepth != 24 && bitDepth != 32) || totalSamples < 0L) {
            throw IllegalArgumentException(
                "Invalid manifest audio params: sr=$sampleRate ch=$channels bits=$bitDepth total=$totalSamples",
            )
        }
        val audio = AudioInfo(sampleRate, channels, bitDepth, totalSamples)

        val metaObj = root.optJSONObject("album_metadata")
        val albumMetadata = AlbumMetadata(
            album = metaObj?.optNullableString("album"),
            albumArtist = metaObj?.optNullableString("album_artist"),
            releaseDate = metaObj?.optNullableString("release_date"),
            genre = metaObj?.optNullableString("genre"),
            discNumber = metaObj?.optNullableInt("disc_number"),
            discTotal = metaObj?.optNullableInt("disc_total"),
            replaygainAlbumDb = metaObj?.optNullableDouble("replaygain_album_db"),
            replaygainAlbumPeak = metaObj?.optNullableDouble("replaygain_album_peak"),
        )

        val artworkArr = root.optJSONArray("artwork_blobs")
        val artworkSpan = if (header != null) header.manifestOffset - header.artworkSectionOffset else null
        val artworkBlobs = buildList {
            if (artworkArr != null) {
                for (i in 0 until artworkArr.length()) {
                    val obj = artworkArr.getJSONObject(i)
                    val id = obj.getString("id")
                    val mime = obj.getString("mime")
                    val byteOffset = obj.getLong("byte_offset")
                    val byteLength = obj.getLong("byte_length")
                    if (byteOffset < 0L || byteLength < 0L || byteLength > MAX_ARTWORK_BYTES) {
                        throw IllegalArgumentException("Invalid artwork_blobs[$i] range")
                    }
                    if (artworkSpan != null && (byteLength > artworkSpan || byteOffset > artworkSpan - byteLength)) {
                        throw IllegalArgumentException("artwork_blobs[$i] exceeds artwork section")
                    }
                    add(
                        ArtworkBlob(
                            id = id,
                            mime = mime,
                            role = obj.optNullableString("role"),
                            width = obj.optNullableInt("width"),
                            height = obj.optNullableInt("height"),
                            byteOffset = byteOffset,
                            byteLength = byteLength,
                        ),
                    )
                }
            }
        }

        val tracksArr = root.getJSONArray("tracks")
        val chunkCount = chunks?.size ?: header?.chunkCount
        val tracks = buildList {
            for (i in 0 until tracksArr.length()) {
                val obj = tracksArr.getJSONObject(i)
                val index = obj.getInt("index")
                val startSample = obj.getLong("start_sample")
                val endSample = obj.getLong("end_sample")
                val pregapSamples = obj.optLong("pregap_samples", 0L)
                val firstChunkIndex = obj.getInt("first_chunk_index")
                val chunkSampleOffset = obj.optLong("chunk_sample_offset", 0L)
                if (startSample < 0L || endSample < startSample || pregapSamples < 0L || chunkSampleOffset < 0L) {
                    throw IllegalArgumentException("Invalid tracks[$i] sample bounds")
                }
                if (firstChunkIndex < 0 || (chunkCount != null && chunkCount > 0 && firstChunkIndex >= chunkCount)) {
                    throw IllegalArgumentException("Invalid tracks[$i].first_chunk_index: $firstChunkIndex")
                }
                val trackSampleRate = obj.optNullableInt("sample_rate") ?: audio.sampleRate
                val trackChannels = obj.optNullableInt("channels") ?: audio.channels
                val trackBitDepth = obj.optNullableInt("bit_depth") ?: audio.bitDepth
                if (trackSampleRate <= 0 ||
                    trackChannels !in 1..8 ||
                    (trackBitDepth != 8 && trackBitDepth != 16 && trackBitDepth != 24 && trackBitDepth != 32)
                ) {
                    throw IllegalArgumentException(
                        "Invalid tracks[$i] audio params: sr=$trackSampleRate ch=$trackChannels bits=$trackBitDepth",
                    )
                }
                add(
                    TrackEntry(
                        index = index,
                        title = obj.optNullableString("title"),
                        artist = obj.optNullableString("artist"),
                        isrc = obj.optNullableString("isrc"),
                        startSample = startSample,
                        endSample = endSample,
                        pregapSamples = pregapSamples,
                        firstChunkIndex = firstChunkIndex,
                        chunkSampleOffset = chunkSampleOffset,
                        artId = obj.optNullableString("art_id"),
                        replaygainTrackDb = obj.optNullableDouble("replaygain_track_db"),
                        replaygainTrackPeak = obj.optNullableDouble("replaygain_track_peak"),
                        sampleRate = trackSampleRate,
                        channels = trackChannels,
                        bitDepth = trackBitDepth,
                    ),
                )
            }
        }

        return AlbumManifest(
            schemaVersion = schemaVersion,
            containerMode = containerMode,
            encoder = encoder,
            audio = audio,
            albumMetadata = albumMetadata,
            artworkBlobs = artworkBlobs,
            tracks = tracks,
        )
    }

    internal fun readExact(channel: FileChannel, position: Long, length: Int): ByteArray {
        if (length == 0) return ByteArray(0)
        if (position < 0L || length < 0) {
            throw IllegalArgumentException("Invalid read range: pos=$position len=$length")
        }
        val out = ByteArray(length)
        val bb = ByteBuffer.wrap(out)
        var offset = 0L
        while (bb.hasRemaining()) {
            val read = channel.read(bb, position + offset)
            if (read < 0) {
                throw IOException("Unexpected EOF reading 7ZLAF v6 container at offset ${position + offset}")
            }
            if (read == 0) continue
            offset += read.toLong()
        }
        return out
    }

    private fun JSONObject.optNullableString(key: String): String? =
        if (!has(key) || isNull(key)) null else optString(key).takeIf { it.isNotEmpty() }

    private fun JSONObject.optNullableInt(key: String): Int? =
        if (!has(key) || isNull(key)) null else optInt(key)

    private fun JSONObject.optNullableDouble(key: String): Double? =
        if (!has(key) || isNull(key)) null else optDouble(key).takeIf { it.isFinite() }

    private fun readU16Le(data: ByteArray, pos: Int): Int =
        (data[pos].toInt() and 0xFF) or ((data[pos + 1].toInt() and 0xFF) shl 8)

    private fun readU32Le(data: ByteArray, pos: Int): Long =
        (data[pos].toLong() and 0xFFL) or
            ((data[pos + 1].toLong() and 0xFFL) shl 8) or
            ((data[pos + 2].toLong() and 0xFFL) shl 16) or
            ((data[pos + 3].toLong() and 0xFFL) shl 24)

    private fun readU64LeChecked(data: ByteArray, pos: Int, label: String): Long {
        var v = 0L
        for (b in 0 until 8) {
            v = v or ((data[pos + b].toLong() and 0xFFL) shl (b * 8))
        }
        if (v < 0L) throw IllegalArgumentException("$label exceeds signed 64-bit range")
        return v
    }
}
