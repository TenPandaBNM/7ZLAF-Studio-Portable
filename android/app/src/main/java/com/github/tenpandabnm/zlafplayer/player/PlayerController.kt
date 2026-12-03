package com.github.tenpandabnm.zlafplayer.player

import com.github.tenpandabnm.zlafplayer.decoder.DecodedAudio
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow

data class PlayerState(
    val title: String = "",
    val artist: String = "",
    val playing: Boolean = false,
    val positionFrames: Int = 0,
    val numFrames: Int = 0,
    val artwork: ByteArray? = null,
)

class PlayerController(private val engine: AudioEngine) {
    private val _state = MutableStateFlow(PlayerState())
    val state: StateFlow<PlayerState> = _state
    private var current: DecodedAudio? = null

    fun loaded(audio: DecodedAudio, title: String, artist: String) {
        current = audio
        _state.value = PlayerState(title, artist, false, 0, audio.numFrames, art(audio))
    }
    fun play() {
        current?.let {
            engine.play(it)
            _state.value = _state.value.copy(playing = true)
        }
    }
    fun pause() { engine.pause(); _state.value = _state.value.copy(playing = false) }
    fun stop() { engine.stop(); _state.value = _state.value.copy(playing = false) }
    fun setPosition(position: Int) { _state.value = _state.value.copy(positionFrames = position) }

    private fun art(audio: DecodedAudio): ByteArray? =
        (audio.metadata["art_bytes"] as? ByteArray)?.takeIf { it.isNotEmpty() }
}
