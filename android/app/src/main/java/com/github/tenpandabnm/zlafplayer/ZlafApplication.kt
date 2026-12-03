package com.github.tenpandabnm.zlafplayer

import android.app.Application
import com.github.tenpandabnm.zlafplayer.decoder.StandardAudioDecoder

class ZlafApplication : Application() {
    override fun onCreate() {
        super.onCreate()
        StandardAudioDecoder.clearStaleCache(this)
    }
}
