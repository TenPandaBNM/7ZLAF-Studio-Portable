package com.github.tenpandabnm.zlafplayer

import android.app.Application
import com.github.tenpandabnm.zlafplayer.decoder.StandardAudioDecoder

/**
 * Application entry point for 7ZLAF Player.
 *
 * Performs one-time process startup maintenance before activities or media services initialize.
 */
class ZlafApplication : Application() {
    /** Removes leftover temporary files from [StandardAudioDecoder]'s cache on process startup. */
    override fun onCreate() {
        super.onCreate()
        StandardAudioDecoder.clearStaleCache(this)
    }
}
