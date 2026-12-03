package com.github.tenpandabnm.zlafplayer.player

import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.content.ServiceConnection
import android.os.IBinder
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import java.io.File
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class ZlafMediaSessionServiceTest {
    @Test
    fun localBindingRegistersMediaSessionWithService() {
        val context = InstrumentationRegistry.getInstrumentation().targetContext
        val activeInput = File.createTempFile("zlaf-input-", ".audio", context.cacheDir)
        val connected = CountDownLatch(1)
        var service: ZlafMediaSessionService? = null
        val connection = object : ServiceConnection {
            override fun onServiceConnected(name: ComponentName, binder: IBinder) {
                service = (binder as ZlafMediaSessionService.LocalBinder).service
                connected.countDown()
            }

            override fun onServiceDisconnected(name: ComponentName) = Unit
        }
        var bound = false
        try {
            bound = context.bindService(Intent(context, ZlafMediaSessionService::class.java), connection, Context.BIND_AUTO_CREATE)
            assertTrue(bound)
            assertTrue("Service did not connect", connected.await(10, TimeUnit.SECONDS))
            assertEquals(1, requireNotNull(service).sessions.size)
            assertTrue("Service startup removed an active decoder input", activeInput.exists())
        } finally {
            if (bound) context.unbindService(connection)
            activeInput.delete()
        }
    }
}
