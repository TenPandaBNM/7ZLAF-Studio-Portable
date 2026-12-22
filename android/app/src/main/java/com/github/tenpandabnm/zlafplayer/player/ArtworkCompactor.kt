package com.github.tenpandabnm.zlafplayer.player

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import java.io.ByteArrayOutputStream

data class CompactedArtwork(
    val displayBytes: ByteArray?,
    val mediaSessionBytes: ByteArray?,
)

object ArtworkCompactor {
    const val MAX_DISPLAY_ART_DIM_PX = 640
    const val MAX_DISPLAY_ART_BYTES = 384 * 1024
    const val MAX_MEDIA_SESSION_ART_DIM_PX = 320
    const val MAX_MEDIA_SESSION_ART_BYTES = 96 * 1024
    private const val OPAQUE_BG_COLOR = 0xFF12161F.toInt()

    fun selectInSampleSize(srcW: Int, srcH: Int, maxDimPx: Int): Int {
        if (srcW <= 0 || srcH <= 0 || maxDimPx <= 0) return 1
        var sample = 1
        while (srcW / sample > maxDimPx * 2 || srcH / sample > maxDimPx * 2) {
            sample *= 2
        }
        return sample
    }

    fun computeScaledDimensions(srcW: Int, srcH: Int, maxDimPx: Int): Pair<Int, Int> {
        if (srcW <= 0 || srcH <= 0 || maxDimPx <= 0) return 1 to 1
        val maxSide = maxOf(srcW, srcH)
        if (maxSide <= maxDimPx) return srcW to srcH
        val ratio = maxDimPx.toFloat() / maxSide.toFloat()
        val dstW = (srcW * ratio).toInt().coerceAtLeast(1)
        val dstH = (srcH * ratio).toInt().coerceAtLeast(1)
        return dstW to dstH
    }

    fun compact(raw: ByteArray?): CompactedArtwork {
        if (raw == null || raw.isEmpty()) return CompactedArtwork(null, null)
        return try {
            val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
            BitmapFactory.decodeByteArray(raw, 0, raw.size, bounds)
            val srcW = bounds.outWidth
            val srcH = bounds.outHeight
            if (srcW <= 0 || srcH <= 0) {
                val safeDisplay = if (raw.size <= MAX_DISPLAY_ART_BYTES) raw else null
                val safeSession = if (raw.size <= MAX_MEDIA_SESSION_ART_BYTES) raw else null
                return CompactedArtwork(safeDisplay, safeSession)
            }
            val sample = selectInSampleSize(srcW, srcH, MAX_DISPLAY_ART_DIM_PX)
            val decoded = BitmapFactory.decodeByteArray(
                raw,
                0,
                raw.size,
                BitmapFactory.Options().apply { inSampleSize = sample },
            ) ?: run {
                val safeDisplay = if (raw.size <= MAX_DISPLAY_ART_BYTES) raw else null
                val safeSession = if (raw.size <= MAX_MEDIA_SESSION_ART_BYTES) raw else null
                return CompactedArtwork(safeDisplay, safeSession)
            }
            try {
                val displayBitmap = scaleDown(decoded, MAX_DISPLAY_ART_DIM_PX)
                try {
                    val displayBytes = if (
                        raw.size <= MAX_DISPLAY_ART_BYTES &&
                        srcW <= MAX_DISPLAY_ART_DIM_PX &&
                        srcH <= MAX_DISPLAY_ART_DIM_PX
                    ) {
                        raw
                    } else {
                        encodeDisplayBytes(displayBitmap)
                    }
                    val mediaSessionBytes = encodeMediaSessionBytes(displayBitmap)
                    CompactedArtwork(displayBytes, mediaSessionBytes)
                } finally {
                    if (displayBitmap !== decoded) displayBitmap.recycle()
                }
            } finally {
                decoded.recycle()
            }
        } catch (_: Throwable) {
            val safeDisplay = if (raw.size <= MAX_DISPLAY_ART_BYTES) raw else null
            val safeSession = if (raw.size <= MAX_MEDIA_SESSION_ART_BYTES) raw else null
            CompactedArtwork(safeDisplay, safeSession)
        }
    }

    private fun scaleDown(source: Bitmap, maxDimPx: Int): Bitmap {
        val (dstW, dstH) = computeScaledDimensions(source.width, source.height, maxDimPx)
        if (dstW == source.width && dstH == source.height) return source
        return Bitmap.createScaledBitmap(source, dstW, dstH, true)
    }

    private fun flattenIfAlpha(source: Bitmap): Bitmap {
        if (!source.hasAlpha()) return source
        val flat = Bitmap.createBitmap(source.width, source.height, Bitmap.Config.RGB_565)
        val canvas = Canvas(flat)
        canvas.drawColor(OPAQUE_BG_COLOR)
        canvas.drawBitmap(source, 0f, 0f, null)
        return flat
    }

    private fun compressJpeg(bitmap: Bitmap, quality: Int): ByteArray {
        val out = ByteArrayOutputStream(32 * 1024)
        bitmap.compress(Bitmap.CompressFormat.JPEG, quality, out)
        return out.toByteArray()
    }

    private fun encodeDisplayBytes(bitmap: Bitmap): ByteArray? {
        if (bitmap.hasAlpha()) {
            val pngOut = ByteArrayOutputStream(64 * 1024)
            bitmap.compress(Bitmap.CompressFormat.PNG, 100, pngOut)
            val png = pngOut.toByteArray()
            if (png.size <= MAX_DISPLAY_ART_BYTES) return png
        }
        val flat = flattenIfAlpha(bitmap)
        try {
            for (quality in intArrayOf(86, 70, 55, 40)) {
                val bytes = compressJpeg(flat, quality)
                if (bytes.size <= MAX_DISPLAY_ART_BYTES) return bytes
            }
            val smaller = scaleDown(flat, 480)
            try {
                val bytes = compressJpeg(smaller, 55)
                if (bytes.size <= MAX_DISPLAY_ART_BYTES) return bytes
            } finally {
                if (smaller !== flat) smaller.recycle()
            }
            return null
        } finally {
            if (flat !== bitmap) flat.recycle()
        }
    }

    private fun encodeMediaSessionBytes(source: Bitmap): ByteArray? {
        val sessionBitmap = scaleDown(source, MAX_MEDIA_SESSION_ART_DIM_PX)
        try {
            val flat = flattenIfAlpha(sessionBitmap)
            try {
                for (quality in intArrayOf(80, 60, 45)) {
                    val bytes = compressJpeg(flat, quality)
                    if (bytes.size <= MAX_MEDIA_SESSION_ART_BYTES) return bytes
                }
                val smaller = scaleDown(flat, 256)
                try {
                    for (quality in intArrayOf(55, 40)) {
                        val bytes = compressJpeg(smaller, quality)
                        if (bytes.size <= MAX_MEDIA_SESSION_ART_BYTES) return bytes
                    }
                } finally {
                    if (smaller !== flat) smaller.recycle()
                }
                return null
            } finally {
                if (flat !== sessionBitmap) flat.recycle()
            }
        } finally {
            if (sessionBitmap !== source) sessionBitmap.recycle()
        }
    }
}
