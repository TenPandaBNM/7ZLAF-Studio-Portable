package com.github.tenpandabnm.zlafplayer.decoder

data class DecodedAudio(
    val metadata: Map<String, Any?>,
    val channels: Int,
    val sampleWidth: Int,
    val sampleRate: Int,
    val numFrames: Int,
    val pcm: ByteArray,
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

object DecodeConstants {
    const val INVALID_HEADER = "Invalid file: unrecognized .7ZLAF header."
}
