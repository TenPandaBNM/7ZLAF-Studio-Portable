package com.github.tenpandabnm.zlafplayer.player

import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.content.ServiceConnection
import android.graphics.Bitmap
import android.net.Uri
import android.os.IBinder
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import com.github.tenpandabnm.zlafplayer.queue.QueueItem
import java.io.ByteArrayOutputStream
import java.io.File
import java.util.Random
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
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

    @Test
    fun artworkCompactorCapsHugeRgbaPngForDisplayAndBinderMetadata() {
        val w = 1600
        val h = 1600
        val pixels = IntArray(w * h)
        val rng = Random(42L)
        for (i in pixels.indices) {
            val a = if (i % 17 == 0) 200 else 255
            val r = rng.nextInt(256)
            val g = rng.nextInt(256)
            val b = rng.nextInt(256)
            pixels[i] = (a shl 24) or (r shl 16) or (g shl 8) or b
        }
        val bmp = Bitmap.createBitmap(pixels, w, h, Bitmap.Config.ARGB_8888)
        val rawPng = ByteArrayOutputStream().use { out ->
            bmp.compress(Bitmap.CompressFormat.PNG, 100, out)
            bmp.recycle()
            out.toByteArray()
        }
        assertTrue("Expected noisy 1600x1600 RGBA PNG > 2 MiB, got ${rawPng.size}", rawPng.size > 2 * 1024 * 1024)

        val compacted = ArtworkCompactor.compact(rawPng)
        val display = compacted.displayBytes
        val session = compacted.mediaSessionBytes
        assertNotNull("Expected compacted display artwork", display)
        assertNotNull("Expected compacted media session artwork", session)
        assertTrue(
            "Display artwork exceeded cap: ${display!!.size} > ${ArtworkCompactor.MAX_DISPLAY_ART_BYTES}",
            display.size <= ArtworkCompactor.MAX_DISPLAY_ART_BYTES,
        )
        assertTrue(
            "MediaSession artwork exceeded Binder-safe cap: ${session!!.size} > ${ArtworkCompactor.MAX_MEDIA_SESSION_ART_BYTES}",
            session.size <= ArtworkCompactor.MAX_MEDIA_SESSION_ART_BYTES,
        )
    }

    @Test
    fun queueMoveAndRemoveMaintainConsistentServiceQueue() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val context = instrumentation.targetContext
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
            val svc = requireNotNull(service)
            val items = (0 until 5).map { idx ->
                QueueItem(Uri.parse("file:///tmp/t$idx.7zlaf"), "Track $idx")
            }
            instrumentation.runOnMainSync {
                svc.setQueue(items)
                svc.moveQueueItem(4, 1)
            }
            val afterMove = svc.currentQueue().map { it.name }
            assertEquals(listOf("Track 0", "Track 4", "Track 1", "Track 2", "Track 3"), afterMove)
            instrumentation.runOnMainSync {
                svc.removeQueueItem(2)
            }
            val afterRemove = svc.currentQueue().map { it.name }
            assertEquals(listOf("Track 0", "Track 4", "Track 2", "Track 3"), afterRemove)
            instrumentation.runOnMainSync {
                svc.setQueue(emptyList())
            }
            assertTrue(svc.currentQueue().isEmpty())
        } finally {
            if (bound) context.unbindService(connection)
        }
    }
}
