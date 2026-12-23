package com.github.tenpandabnm.zlafplayer.player

import android.annotation.SuppressLint
import android.app.NotificationManager
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.content.ServiceConnection
import android.graphics.Bitmap
import android.media.browse.MediaBrowser
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.os.IBinder
import androidx.media3.common.MediaItem
import androidx.media3.session.MediaBrowser as Media3Browser
import androidx.media3.session.SessionToken
import androidx.media3.session.legacy.MediaBrowserCompat
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import com.github.tenpandabnm.zlafplayer.decoder.StandardAudioDecoder
import com.github.tenpandabnm.zlafplayer.queue.QueueItem
import java.io.ByteArrayOutputStream
import java.io.File
import java.util.Random
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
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

    @SuppressLint("RestrictedApi")
    @Test
    fun legacyMediaBrowserConnectsAndReceivesOpaqueQueueAndAlbumsTabs() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val context = instrumentation.targetContext
        val connected = CountDownLatch(1)
        val rootChildrenLoaded = CountDownLatch(1)
        val queueChildrenLoaded = CountDownLatch(1)
        var rootChildren: List<MediaBrowserCompat.MediaItem> = emptyList()
        var queueChildren: List<MediaBrowserCompat.MediaItem> = emptyList()
        var compatBrowser: MediaBrowserCompat? = null

        // Real legacy/Android Auto clients connect via MediaBrowserCompat (extra_client_version=1 Messenger).
        // In Media3 1.11.1, MediaBrowserServiceImplApi26 returns connectionFromFwk (uid=-1) for raw framework
        // MediaBrowser.subscribe because MediaBrowserService.getCurrentBrowserInfo() was added in API 28.
        instrumentation.runOnMainSync {
            val component = ComponentName(context, ZlafMediaSessionService::class.java)
            lateinit var created: MediaBrowserCompat
            created = MediaBrowserCompat(
                context,
                component,
                object : MediaBrowserCompat.ConnectionCallback() {
                    override fun onConnected() {
                        connected.countDown()
                    }
                },
                null,
            )
            compatBrowser = created
            created.connect()
        }
        try {
            assertTrue("MediaBrowserCompat did not connect", connected.await(10, TimeUnit.SECONDS))
            val b = requireNotNull(compatBrowser)
            assertEquals(AndroidAutoBrowseTree.ROOT_ID, b.root)

            instrumentation.runOnMainSync {
                b.subscribe(
                    AndroidAutoBrowseTree.ROOT_ID,
                    Bundle(),
                    object : MediaBrowserCompat.SubscriptionCallback() {
                        override fun onChildrenLoaded(
                            parentId: String?,
                            children: MutableList<MediaBrowserCompat.MediaItem>?,
                            options: Bundle?,
                        ) {
                            rootChildren = children?.toList().orEmpty()
                            rootChildrenLoaded.countDown()
                        }

                        override fun onChildrenLoaded(
                            parentId: String?,
                            children: MutableList<MediaBrowserCompat.MediaItem>?,
                        ) {
                            rootChildren = children?.toList().orEmpty()
                            rootChildrenLoaded.countDown()
                        }

                        override fun onError(parentId: String?, options: Bundle?) {
                            rootChildrenLoaded.countDown()
                        }

                        override fun onError(parentId: String?) {
                            rootChildrenLoaded.countDown()
                        }
                    },
                )
            }
            assertTrue("Root browse children not loaded", rootChildrenLoaded.await(10, TimeUnit.SECONDS))
            assertEquals(2, rootChildren.size)
            assertEquals(AndroidAutoBrowseTree.QUEUE_ID, rootChildren[0].mediaId)
            assertEquals(AndroidAutoBrowseTree.ALBUMS_ID, rootChildren[1].mediaId)

            instrumentation.runOnMainSync {
                b.subscribe(
                    AndroidAutoBrowseTree.QUEUE_ID,
                    Bundle(),
                    object : MediaBrowserCompat.SubscriptionCallback() {
                        override fun onChildrenLoaded(
                            parentId: String?,
                            children: MutableList<MediaBrowserCompat.MediaItem>?,
                            options: Bundle?,
                        ) {
                            queueChildren = children?.toList().orEmpty()
                            queueChildrenLoaded.countDown()
                        }

                        override fun onChildrenLoaded(
                            parentId: String?,
                            children: MutableList<MediaBrowserCompat.MediaItem>?,
                        ) {
                            queueChildren = children?.toList().orEmpty()
                            queueChildrenLoaded.countDown()
                        }

                        override fun onError(parentId: String?, options: Bundle?) {
                            queueChildrenLoaded.countDown()
                        }

                        override fun onError(parentId: String?) {
                            queueChildrenLoaded.countDown()
                        }
                    },
                )
            }
            assertTrue("Queue children not loaded", queueChildrenLoaded.await(10, TimeUnit.SECONDS))
            assertTrue("Expected non-empty Queue tab", queueChildren.isNotEmpty())
            for (item in queueChildren) {
                val mediaId = requireNotNull(item.mediaId)
                assertTrue("Expected opaque ID, got $mediaId", AndroidAutoBrowseTree.isOpaqueTrackId(mediaId))
                assertNull("Raw URI must not be leaked to external controllers", item.description.mediaUri)
            }
        } finally {
            instrumentation.runOnMainSync { compatBrowser?.disconnect() }
        }

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            val fwkConnected = CountDownLatch(1)
            val fwkRootLoaded = CountDownLatch(1)
            val fwkQueueLoaded = CountDownLatch(1)
            var fwkRootChildren: List<MediaBrowser.MediaItem> = emptyList()
            var fwkQueueChildren: List<MediaBrowser.MediaItem> = emptyList()
            var browser: MediaBrowser? = null

            instrumentation.runOnMainSync {
                val component = ComponentName(context, ZlafMediaSessionService::class.java)
                val created = MediaBrowser(
                    context,
                    component,
                    object : MediaBrowser.ConnectionCallback() {
                        override fun onConnected() {
                            fwkConnected.countDown()
                        }
                    },
                    null,
                )
                browser = created
                created.connect()
            }
            try {
                assertTrue("Framework MediaBrowser did not connect", fwkConnected.await(10, TimeUnit.SECONDS))
                val b = requireNotNull(browser)
                assertEquals(AndroidAutoBrowseTree.ROOT_ID, b.root)

                instrumentation.runOnMainSync {
                    b.subscribe(
                        AndroidAutoBrowseTree.ROOT_ID,
                        object : MediaBrowser.SubscriptionCallback() {
                            override fun onChildrenLoaded(parentId: String, children: MutableList<MediaBrowser.MediaItem>) {
                                fwkRootChildren = children.toList()
                                fwkRootLoaded.countDown()
                            }
                        },
                    )
                }
                assertTrue("Framework root browse children not loaded", fwkRootLoaded.await(10, TimeUnit.SECONDS))
                assertEquals(2, fwkRootChildren.size)
                assertEquals(AndroidAutoBrowseTree.QUEUE_ID, fwkRootChildren[0].mediaId)
                assertEquals(AndroidAutoBrowseTree.ALBUMS_ID, fwkRootChildren[1].mediaId)

                instrumentation.runOnMainSync {
                    b.subscribe(
                        AndroidAutoBrowseTree.QUEUE_ID,
                        object : MediaBrowser.SubscriptionCallback() {
                            override fun onChildrenLoaded(parentId: String, children: MutableList<MediaBrowser.MediaItem>) {
                                fwkQueueChildren = children.toList()
                                fwkQueueLoaded.countDown()
                            }
                        },
                    )
                }
                assertTrue("Framework queue children not loaded", fwkQueueLoaded.await(10, TimeUnit.SECONDS))
                assertTrue("Expected non-empty Queue tab", fwkQueueChildren.isNotEmpty())
                for (item in fwkQueueChildren) {
                    assertTrue("Expected opaque ID, got ${item.mediaId}", AndroidAutoBrowseTree.isOpaqueTrackId(item.mediaId))
                    assertNull("Raw URI must not be leaked to external controllers", item.description.mediaUri)
                }
            } finally {
                instrumentation.runOnMainSync { browser?.disconnect() }
            }
        }
    }

    @Test
    fun playingOpaqueMediaIdPreservesFullQueueAndPostsNotification() {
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
        var browser: Media3Browser? = null
        try {
            bound = context.bindService(Intent(context, ZlafMediaSessionService::class.java), connection, Context.BIND_AUTO_CREATE)
            assertTrue(bound)
            assertTrue("Service did not connect", connected.await(10, TimeUnit.SECONDS))
            val svc = requireNotNull(service)
            val demoUri = Uri.parse("android.resource://${context.packageName}/raw/demo_track")
            val items = listOf(
                QueueItem(demoUri, "Demo A", albumTitle = "Test Album", trackArtist = "Test Artist"),
                QueueItem(demoUri, "Demo B", albumTitle = "Test Album", trackArtist = "Test Artist"),
            )
            instrumentation.runOnMainSync { svc.setQueue(items) }

            val token = SessionToken(context, ComponentName(context, ZlafMediaSessionService::class.java))
            browser = Media3Browser.Builder(context, token).buildAsync().get(10, TimeUnit.SECONDS)
            val opaqueId = AndroidAutoBrowseTree.trackId(1, demoUri.toString())
            val reqItem = MediaItem.Builder().setMediaId(opaqueId).build()
            instrumentation.runOnMainSync {
                val activeBrowser = requireNotNull(browser)
                activeBrowser.setMediaItem(reqItem)
                activeBrowser.prepare()
                activeBrowser.play()
            }
            Thread.sleep(1500)
            assertEquals("Opaque ID playback must preserve full queue", 2, svc.currentQueue().size)

            val nm = context.getSystemService(NotificationManager::class.java)
            val hasMediaNotification = nm.activeNotifications.any { it.packageName == context.packageName }
            assertTrue("Expected active playback StatusBarNotification", hasMediaNotification)
        } finally {
            instrumentation.runOnMainSync { browser?.release() }
            if (bound) context.unbindService(connection)
        }
    }

    @Test
    fun standardAudioDecoderProgressiveDecodesSyntheticAudio() = runBlocking {
        val context = InstrumentationRegistry.getInstrumentation().targetContext
        val sampleRate = 44100
        val channels = 2
        val frames = 22050
        val pcm = java.nio.ByteBuffer.allocate(frames * channels * 2)
            .order(java.nio.ByteOrder.LITTLE_ENDIAN)
        for (i in 0 until frames) {
            val s = (kotlin.math.sin(2.0 * kotlin.math.PI * 440.0 * i / sampleRate) * 16000.0).toInt().toShort()
            repeat(channels) { pcm.putShort(s) }
        }
        val pcmBytes = pcm.array()
        val m4aFile = File.createTempFile("zlaf-prog-test-", ".m4a", context.cacheDir)
        val mime = android.media.MediaFormat.MIMETYPE_AUDIO_AAC
        val format = android.media.MediaFormat.createAudioFormat(mime, sampleRate, channels).apply {
            setInteger(android.media.MediaFormat.KEY_AAC_PROFILE, android.media.MediaCodecInfo.CodecProfileLevel.AACObjectLC)
            setInteger(android.media.MediaFormat.KEY_BIT_RATE, 128_000)
        }
        val encoder = android.media.MediaCodec.createEncoderByType(mime)
        val muxer = android.media.MediaMuxer(m4aFile.absolutePath, android.media.MediaMuxer.OutputFormat.MUXER_OUTPUT_MPEG_4)
        var trackIdx = -1
        var started = false
        try {
            encoder.configure(format, null, null, android.media.MediaCodec.CONFIGURE_FLAG_ENCODE)
            encoder.start()
            val info = android.media.MediaCodec.BufferInfo()
            var readPos = 0
            var inputDone = false
            var outputDone = false
            val frameBytes = channels * 2
            while (!outputDone) {
                if (!inputDone) {
                    val inIdx = encoder.dequeueInputBuffer(10_000L)
                    if (inIdx >= 0) {
                        val inBuf = encoder.getInputBuffer(inIdx)!!
                        inBuf.clear()
                        val rem = pcmBytes.size - readPos
                        if (rem <= 0) {
                            encoder.queueInputBuffer(inIdx, 0, 0, 0L, android.media.MediaCodec.BUFFER_FLAG_END_OF_STREAM)
                            inputDone = true
                        } else {
                            val take = minOf(rem, inBuf.remaining())
                            inBuf.put(pcmBytes, readPos, take)
                            val ptsUs = (readPos / frameBytes) * 1_000_000L / sampleRate
                            encoder.queueInputBuffer(inIdx, 0, take, ptsUs, 0)
                            readPos += take
                        }
                    }
                }
                val outIdx = encoder.dequeueOutputBuffer(info, 10_000L)
                when {
                    outIdx == android.media.MediaCodec.INFO_OUTPUT_FORMAT_CHANGED -> {
                        trackIdx = muxer.addTrack(encoder.outputFormat)
                        muxer.start()
                        started = true
                    }
                    outIdx >= 0 -> {
                        val outBuf = encoder.getOutputBuffer(outIdx)!!
                        if ((info.flags and android.media.MediaCodec.BUFFER_FLAG_CODEC_CONFIG) == 0 && info.size > 0 && started) {
                            outBuf.position(info.offset)
                            outBuf.limit(info.offset + info.size)
                            muxer.writeSampleData(trackIdx, outBuf, info)
                        }
                        if ((info.flags and android.media.MediaCodec.BUFFER_FLAG_END_OF_STREAM) != 0) outputDone = true
                        encoder.releaseOutputBuffer(outIdx, false)
                    }
                }
            }
        } finally {
            runCatching { encoder.stop() }
            encoder.release()
            if (started) runCatching { muxer.stop() }
            muxer.release()
        }

        val decoded = try {
            StandardAudioDecoder(context).decodeProgressive(
                Uri.fromFile(m4aFile),
                progressive = true,
                includeArtwork = false,
            )
        } finally {
            // Delay deletion until after progressive worker finishes if progressive handle returned.
        }
        try {
            assertEquals(sampleRate, decoded.sampleRate)
            assertEquals(channels, decoded.channels)
            assertTrue(decoded.numFrames > 0)
            decoded.progressive?.awaitFrames(decoded.numFrames)
            assertNotNull(decoded.pcmFile)
            assertTrue(decoded.pcmFile!!.length() > 0L)
        } finally {
            decoded.progressive?.cancelAndDeleteFile(decoded.pcmFile) ?: decoded.pcmFile?.delete()
            m4aFile.delete()
        }
    }
}
