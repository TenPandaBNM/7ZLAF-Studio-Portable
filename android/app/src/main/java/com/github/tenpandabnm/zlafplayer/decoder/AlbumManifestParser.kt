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
    /** Fixed size in bytes of the `7ZLAF\x06` binary container header. */
    const val HEADER_BYTES = 64

    /** Fixed size in bytes of each entry in the chunk seek table. */
    const val CHUNK_ENTRY_BYTES = 20

    /** Hard upper bound on chunk seek table entries to guard against corrupt headers. */
    const val MAX_CHUNKS = 1_000_000

    /** Maximum permitted UTF-8 JSON manifest payload size (16 MiB). */
    const val MAX_MANIFEST_BYTES = 16L * 1024L * 1024L

    /** Maximum permitted size of a single embedded artwork blob (32 MiB). */
    const val MAX_ARTWORK_BYTES = 32L * 1024L * 1024L

    /** Header flag indicating a multi-track album container. */
    const val FLAG_ALBUM_CONTAINER = 0x0001

    /** Header flag indicating each track begins on a chunk boundary. */
    const val FLAG_CHUNK_ALIGNED_TRACKS = 0x0002

    /** Header flag indicating audio chunks wrap `.7ZLAF` v5 track frames. */
    const val FLAG_V5_TRACK_FRAMES = 0x0004

    /** 6-byte container magic prefix: ASCII `"7ZLAF"` followed by version byte `0x06`. */
    val V6_MAGIC = byteArrayOf(0x37, 0x5A, 0x4C, 0x41, 0x46, 0x06)

    /**
     * Parsed 64-byte little-endian `7ZLAF\x06` container header.
     *
     * @property flags Bitmask of `FLAG_*` container capability flags (offset `6`, u16 LE).
     * @property audioSectionOffset Absolute byte offset where compressed audio chunks start (must be `64`).
     * @property chunkTableOffset Absolute byte offset of the 20-byte-per-entry chunk seek table.
     * @property artworkSectionOffset Absolute byte offset of the concatenated artwork blobs section.
     * @property manifestOffset Absolute byte offset of the UTF-8 JSON manifest payload.
     * @property manifestLength Length in bytes of the UTF-8 JSON manifest payload.
     * @property chunkCount Total number of entries in the chunk seek table.
     * @property headerCrc32 Unsigned 32-bit IEEE CRC-32 covering header bytes `0 until 60`.
     */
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
        /** `true` if [FLAG_ALBUM_CONTAINER] is set in [flags]. */
        val isAlbumContainer: Boolean get() = (flags and FLAG_ALBUM_CONTAINER) != 0

        /** `true` if [FLAG_CHUNK_ALIGNED_TRACKS] is set in [flags]. */
        val isChunkAlignedTracks: Boolean get() = (flags and FLAG_CHUNK_ALIGNED_TRACKS) != 0

        /** `true` if [FLAG_V5_TRACK_FRAMES] is set in [flags]. */
        val hasV5TrackFrames: Boolean get() = (flags and FLAG_V5_TRACK_FRAMES) != 0
    }

    /**
     * Single 20-byte entry from the `7ZLAF\x06` chunk seek table.
     *
     * @property index Zero-based chunk index in table order.
     * @property relativeOffset Byte offset of this chunk relative to [ContainerHeader.audioSectionOffset].
     * @property compressedBytes Compressed chunk payload size in bytes (> 0).
     * @property frameCount Number of PCM audio frames decoded from this chunk (> 0).
     * @property chunkCrc32 Unsigned 32-bit IEEE CRC-32 of the compressed chunk payload bytes.
     */
    data class ChunkEntry(
        val index: Int,
        val relativeOffset: Long,
        val compressedBytes: Int,
        val frameCount: Int,
        val chunkCrc32: Long,
    ) {
        /** Computes the absolute file byte offset of this chunk within [header]. */
        fun absoluteOffset(header: ContainerHeader): Long = header.audioSectionOffset + relativeOffset
    }

    /**
     * Encoder identification recorded in the manifest `"encoder"` object.
     *
     * @property name Encoder name, or empty string if omitted.
     * @property version Encoder version string, or empty string if omitted.
     * @property profile Optional encoding profile/preset identifier.
     */
    data class EncoderInfo(
        val name: String,
        val version: String,
        val profile: String?,
    )

    /**
     * Container-wide default PCM audio format from the manifest `"audio"` object.
     *
     * @property sampleRate Sample rate in Hz (> 0).
     * @property channels Channel count (`1..8`).
     * @property bitDepth Bits per sample (`8`, `16`, `24`, or `32`).
     * @property totalSamples Total audio frame count across the container (>= 0).
     */
    data class AudioInfo(
        val sampleRate: Int,
        val channels: Int,
        val bitDepth: Int,
        val totalSamples: Long,
    ) {
        /** Bytes per sample (`bitDepth / 8`). */
        val sampleWidth: Int get() = bitDepth / 8
    }

    /**
     * Album-level descriptive and ReplayGain metadata from the manifest `"album_metadata"` object.
     *
     * @property album Album title, or `null` if absent.
     * @property albumArtist Album artist name, or `null` if absent.
     * @property releaseDate Release date string (typically ISO-8601 or year), or `null` if absent.
     * @property genre Musical genre, or `null` if absent.
     * @property discNumber One-based disc index within a multi-disc set, or `null`.
     * @property discTotal Total discs in the set, or `null`.
     * @property replaygainAlbumDb Album ReplayGain adjustment in dB, or `null`.
     * @property replaygainAlbumPeak Album ReplayGain linear peak (`0.0..1.0+`), or `null`.
     */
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

    /**
     * Descriptor for an artwork slice stored in the container's artwork section.
     *
     * @property id Unique artwork identifier referenced by [TrackEntry.artId].
     * @property mime MIME type of the decoded image (e.g., `"image/jpeg"`, `"image/png"`).
     * @property role Optional semantic role (e.g., `"front_cover"`).
     * @property width Optional image width in pixels.
     * @property height Optional image height in pixels.
     * @property byteOffset Byte offset relative to [ContainerHeader.artworkSectionOffset].
     * @property byteLength Stored payload length in bytes (`0..MAX_ARTWORK_BYTES`).
     */
    data class ArtworkBlob(
        val id: String,
        val mime: String,
        val role: String?,
        val width: Int?,
        val height: Int?,
        val byteOffset: Long,
        val byteLength: Long,
    )

    /**
     * Per-track metadata, sample boundaries, chunk seek hint, and effective audio parameters.
     *
     * When per-track `sample_rate`, `channels`, or `bit_depth` fields are omitted in the manifest,
     * [parseManifestJson] populates them from the container-wide [AudioInfo].
     *
     * @property index Track index as declared in the manifest.
     * @property title Optional track title.
     * @property artist Optional track artist.
     * @property isrc Optional International Standard Recording Code.
     * @property startSample Inclusive start sample index in container timeline (`>= 0`).
     * @property endSample Exclusive end sample index in container timeline (`>= startSample`).
     * @property pregapSamples Leading pregap length in samples (`>= 0`).
     * @property firstChunkIndex Zero-based index into [ParsedContainer.chunks] containing [startSample].
     * @property chunkSampleOffset Sample offset within chunk [firstChunkIndex] where this track starts.
     * @property artId Optional [ArtworkBlob.id] override for this track.
     * @property replaygainTrackDb Optional track ReplayGain adjustment in dB.
     * @property replaygainTrackPeak Optional track ReplayGain linear peak.
     * @property sampleRate Effective sample rate in Hz.
     * @property channels Effective channel count (`1..8`).
     * @property bitDepth Effective bits per sample (`8`, `16`, `24`, or `32`).
     */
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
        /** Bytes per sample (`bitDepth / 8`). */
        val sampleWidth: Int get() = bitDepth / 8

        /** Non-negative track length in PCM frames (`endSample - startSample`). */
        val frameCount: Long get() = (endSample - startSample).coerceAtLeast(0L)
    }

    /**
     * Parsed `schema_version = 1` JSON manifest for a `7ZLAF\x06` container.
     *
     * @property schemaVersion Manifest schema version (currently validated as `1`).
     * @property containerMode Either `"single"` or `"album"`.
     * @property encoder Encoder metadata block.
     * @property audio Default container audio stream parameters.
     * @property albumMetadata Album-level tags and ReplayGain values.
     * @property artworkBlobs Declared artwork slices in manifest order.
     * @property tracks Track list in manifest order.
     */
    data class AlbumManifest(
        val schemaVersion: Int,
        val containerMode: String,
        val encoder: EncoderInfo,
        val audio: AudioInfo,
        val albumMetadata: AlbumMetadata,
        val artworkBlobs: List<ArtworkBlob>,
        val tracks: List<TrackEntry>,
    ) {
        /**
         * Looks up an [ArtworkBlob] by exact [artId], returning `null` if [artId] is null/blank
         * or not present in [artworkBlobs].
         */
        fun artworkById(artId: String?): ArtworkBlob? {
            if (artId.isNullOrBlank()) return null
            return artworkBlobs.firstOrNull { it.id == artId }
        }

        /**
         * Resolves the preferred cover artwork: exact match for [artId], else the first blob with
         * role `"front_cover"` (case-insensitive), else the first blob in [artworkBlobs], or `null`.
         */
        fun primaryArtwork(artId: String?): ArtworkBlob? =
            artworkById(artId)
                ?: artworkBlobs.firstOrNull { it.role.equals("front_cover", ignoreCase = true) }
                ?: artworkBlobs.firstOrNull()
    }

    /**
     * Complete parsed structural metadata of a `7ZLAF\x06` container without loading audio payloads.
     *
     * @property header Validated 64-byte container header.
     * @property chunks Validated chunk seek table entries.
     * @property manifest Validated JSON manifest.
     */
    data class ParsedContainer(
        val header: ContainerHeader,
        val chunks: List<ChunkEntry>,
        val manifest: AlbumManifest,
    )

    /**
     * Returns `true` if [bytes] starting at [offset] begins with the 6-byte [V6_MAGIC] signature.
     */
    fun isV6Magic(bytes: ByteArray, offset: Int = 0): Boolean =
        bytes.size - offset >= 6 &&
            bytes[offset] == V6_MAGIC[0] &&
            bytes[offset + 1] == V6_MAGIC[1] &&
            bytes[offset + 2] == V6_MAGIC[2] &&
            bytes[offset + 3] == V6_MAGIC[3] &&
            bytes[offset + 4] == V6_MAGIC[4] &&
            bytes[offset + 5] == V6_MAGIC[5]

    /**
     * Checks whether [channel] starts with [V6_MAGIC] using positional reads without altering
     * the channel's current position.
     */
    fun isV6Channel(channel: FileChannel): Boolean {
        val size = channel.size()
        if (size < 6L) return false
        val magic = readExact(channel, 0L, 6)
        return isV6Magic(magic)
    }

    /** Opens [file] read-only and checks whether it begins with [V6_MAGIC]. */
    fun isV6File(file: File): Boolean =
        RandomAccessFile(file, "r").use { raf ->
            isV6Channel(raf.channel)
        }

    /**
     * Checks whether caller-owned seekable [fd] starts with [V6_MAGIC] without closing [fd].
     */
    fun isV6FileDescriptor(fd: FileDescriptor): Boolean {
        val channel = FileInputStream(fd).channel
        return isV6Channel(channel)
    }

    /** Computes the unsigned 32-bit IEEE CRC-32 of [bytes] over `[offset, offset + length)`. */
    fun crc32(bytes: ByteArray, offset: Int = 0, length: Int = bytes.size - offset): Long {
        val crc = CRC32()
        crc.update(bytes, offset, length)
        return crc.value and 0xFFFF_FFFFL
    }

    /**
     * Parses header, chunk seek table, and JSON manifest from [file].
     *
     * @param verifyAllChunkCrcs If `true`, reads every compressed chunk and verifies its CRC-32.
     * @throws IllegalArgumentException If the header, seek table, manifest, or CRC is invalid.
     * @throws IOException On I/O errors or unexpected EOF.
     */
    fun parseFile(file: File, verifyAllChunkCrcs: Boolean = false): ParsedContainer =
        RandomAccessFile(file, "r").use { raf ->
            parseChannel(raf.channel, raf.length(), verifyAllChunkCrcs)
        }

    /**
     * Parses a `7ZLAF\x06` container from a caller-owned seekable [FileDescriptor]
     * without closing [fd].
     *
     * @param length Explicit container byte length, or `<= 0` to query `channel.size()`.
     * @param verifyAllChunkCrcs If `true`, validates every chunk's CRC-32 against the seek table.
     * @throws IllegalArgumentException If any structural check or CRC validation fails.
     * @throws IOException On I/O errors or unexpected EOF.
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

    /**
     * Parses header, chunk seek table, and JSON manifest from a positional [FileChannel].
     *
     * @param fileSize Total container size in bytes used to validate all section offsets and lengths.
     * @param verifyAllChunkCrcs If `true`, reads and validates CRC-32 for every chunk entry.
     * @throws IllegalArgumentException If the container is truncated, malformed, or fails CRC checks.
     * @throws IOException On I/O errors or unexpected EOF.
     */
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

    /**
     * Decodes and validates the 64-byte little-endian `7ZLAF\x06` header:
     * `[0..5]` magic, `[6..7]` flags, `[8..15]` audio offset (`64`), `[16..23]` chunk table offset,
     * `[24..31]` artwork section offset, `[32..39]` manifest offset, `[40..47]` manifest length,
     * `[48..51]` chunk count, `[52..59]` reserved, `[60..63]` CRC-32 of bytes `0 until 60`.
     *
     * @param headerBytes At least [HEADER_BYTES] bytes from offset 0 of the container.
     * @param fileSize Total container size in bytes used for monotonic section bounds validation.
     * @throws IllegalArgumentException On magic mismatch, CRC mismatch, or out-of-bounds offsets.
     */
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

    /**
     * Decodes the packed 20-byte-per-entry little-endian chunk seek table (`u64 relativeOffset`,
     * `u32 compressedBytes`, `u32 frameCount`, `u32 chunkCrc32`) and verifies every chunk fits
     * within `[ContainerHeader.audioSectionOffset, ContainerHeader.chunkTableOffset)`.
     *
     * @throws IllegalArgumentException If [tableBytes] length or any chunk span/count is invalid.
     */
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

    /**
     * Reads [entry] from [channel] and verifies its payload CRC-32 matches [ChunkEntry.chunkCrc32].
     *
     * @throws IllegalArgumentException On CRC-32 mismatch.
     * @throws IOException On I/O errors or unexpected EOF.
     */
    fun verifyChunkCrc32(channel: FileChannel, header: ContainerHeader, entry: ChunkEntry) {
        val raw = readChunkBytes(channel, header, entry, verifyCrc = false)
        val actual = crc32(raw)
        if (actual != entry.chunkCrc32) {
            throw IllegalArgumentException(
                "Chunk ${entry.index} CRC-32 mismatch: expected 0x${entry.chunkCrc32.toString(16)}, got 0x${actual.toString(16)}",
            )
        }
    }

    /**
     * Positionally reads the raw compressed payload for [entry] from [channel].
     *
     * @param verifyCrc If `true`, validates the payload's CRC-32 against [ChunkEntry.chunkCrc32].
     * @throws IllegalArgumentException If [verifyCrc] is `true` and the CRC-32 does not match.
     * @throws IOException On I/O errors or unexpected EOF.
     */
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

    /**
     * Positionally reads the stored bytes for [blob] from the container's artwork section after
     * verifying it fits within `[ContainerHeader.artworkSectionOffset, ContainerHeader.manifestOffset)`.
     *
     * @throws IllegalArgumentException If [blob] length or offset exceeds section/size limits.
     * @throws IOException On I/O errors or unexpected EOF.
     */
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

    /**
     * Parses and validates a `schema_version = 1` UTF-8 JSON manifest string.
     *
     * @param header Optional parsed container header used to cross-check artwork slice spans and chunk counts.
     * @param chunks Optional parsed chunk table used to cross-check each track's `first_chunk_index`.
     * @throws IllegalArgumentException If the JSON is malformed, uses an unsupported schema version,
     *   or contains out-of-range audio, artwork, or track parameters.
     */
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

    /**
     * Reads exactly [length] bytes from [channel] starting at absolute byte [position] without
     * mutating the channel's shared cursor position.
     *
     * @throws IllegalArgumentException If [position] or [length] is negative.
     * @throws IOException If EOF is reached before [length] bytes are read.
     */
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

    /** Reads an unsigned 16-bit little-endian integer at `[pos, pos + 2)`. */
    private fun readU16Le(data: ByteArray, pos: Int): Int =
        (data[pos].toInt() and 0xFF) or ((data[pos + 1].toInt() and 0xFF) shl 8)

    /** Reads an unsigned 32-bit little-endian integer at `[pos, pos + 4)` widened to [Long]. */
    private fun readU32Le(data: ByteArray, pos: Int): Long =
        (data[pos].toLong() and 0xFFL) or
            ((data[pos + 1].toLong() and 0xFFL) shl 8) or
            ((data[pos + 2].toLong() and 0xFFL) shl 16) or
            ((data[pos + 3].toLong() and 0xFFL) shl 24)

    /**
     * Reads an unsigned 64-bit little-endian integer at `[pos, pos + 8)` and rejects values
     * exceeding [Long.MAX_VALUE] (`< 0L` when interpreted as signed).
     */
    private fun readU64LeChecked(data: ByteArray, pos: Int, label: String): Long {
        var v = 0L
        for (b in 0 until 8) {
            v = v or ((data[pos + b].toLong() and 0xFFL) shl (b * 8))
        }
        if (v < 0L) throw IllegalArgumentException("$label exceeds signed 64-bit range")
        return v
    }
}
