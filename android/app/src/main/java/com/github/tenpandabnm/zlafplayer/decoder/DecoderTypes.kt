package com.github.tenpandabnm.zlafplayer.decoder

import java.io.File

data class DecodedAudio(
    val metadata: Map<String, Any?>,
    val channels: Int,
    val sampleWidth: Int,
    val sampleRate: Int,
    val numFrames: Int,
    val pcm: ByteArray,
    val pcmFile: File? = null,
)

data class ProbeInfo(
    val version: Int,
    val channels: Int,
    val sampleWidth: Int,
    val sampleRate: Int,
    val numFrames: Int,
    val duration: Double,
)

class DecodeCancelled : Exception("Decode cancelled")

class DecodeOutOfMemory : Exception("Decoder RAM budget exceeded")

object DecodeConstants {
    const val INVALID_HEADER = "Invalid file: unrecognized .7ZLAF header."
}
