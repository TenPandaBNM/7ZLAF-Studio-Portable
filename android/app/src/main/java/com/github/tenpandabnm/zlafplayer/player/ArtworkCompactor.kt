package com.github.tenpandabnm.zlafplayer.player

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import java.io.ByteArrayOutputStream

/**
 * Dual-budget compacted album artwork produced by [ArtworkCompactor.compact].
 *
 * @property displayBytes Encoded image bytes bounded for in-app UI rendering
 * (`<=` [ArtworkCompactor.MAX_DISPLAY_ART_BYTES]), or `null` if unavailable or uncompactable.
 * @property mediaSessionBytes Encoded JPEG bytes bounded for MediaSession / Android Auto Binder
 * metadata (`<=` [ArtworkCompactor.MAX_MEDIA_SESSION_ART_BYTES]), or `null` if unavailable or
 * uncompactable.
 */
data class CompactedArtwork(
    val displayBytes: ByteArray?,
    val mediaSessionBytes: ByteArray?,
)

/**
 * Downscales and re-encodes embedded cover artwork into bounded byte payloads for both in-app
 * display and IPC-constrained MediaSession / Android Auto metadata, safely recycling intermediate
 * [Bitmap] instances and failing open to size-checked raw bytes on decode errors.
 */
object ArtworkCompactor {
    /** Maximum width or height in pixels for in-app display artwork. */
    const val MAX_DISPLAY_ART_DIM_PX = 640

    /** Maximum byte size for in-app display artwork (`384 KiB`). */
    const val MAX_DISPLAY_ART_BYTES = 384 * 1024

    /** Maximum width or height in pixels for MediaSession / Android Auto artwork. */
    const val MAX_MEDIA_SESSION_ART_DIM_PX = 320

    /** Maximum byte size for MediaSession / Android Auto artwork (`96 KiB`) to protect Binder IPC. */
    const val MAX_MEDIA_SESSION_ART_BYTES = 96 * 1024
    private const val OPAQUE_BG_COLOR = 0xFF12161F.toInt()

    /**
     * Computes the largest power-of-two `inSampleSize` that keeps decoded dimensions at or above
     * `2 * maxDimPx` where possible, limiting peak decode memory without over-subsampling before
     * bilinear scaling.
     *
     * @param srcW Source image width in pixels.
     * @param srcH Source image height in pixels.
     * @param maxDimPx Target maximum edge length in pixels.
     * @return Power-of-two sample factor (`>= 1`), or `1` if any input dimension is non-positive.
     */
    fun selectInSampleSize(srcW: Int, srcH: Int, maxDimPx: Int): Int {
        if (srcW <= 0 || srcH <= 0 || maxDimPx <= 0) return 1
        var sample = 1
        while (srcW / sample > maxDimPx * 2 || srcH / sample > maxDimPx * 2) {
            sample *= 2
        }
        return sample
    }

    /**
     * Computes aspect-ratio-preserving target dimensions bounded by [maxDimPx] on the longest edge.
     * Does not upscale images already within [maxDimPx].
     *
     * @param srcW Source width in pixels.
     * @param srcH Source height in pixels.
     * @param maxDimPx Maximum allowed width or height in pixels.
     * @return Pair of `(width, height)` in pixels, each at least `1`.
     */
    fun computeScaledDimensions(srcW: Int, srcH: Int, maxDimPx: Int): Pair<Int, Int> {
        if (srcW <= 0 || srcH <= 0 || maxDimPx <= 0) return 1 to 1
        val maxSide = maxOf(srcW, srcH)
        if (maxSide <= maxDimPx) return srcW to srcH
        val ratio = maxDimPx.toFloat() / maxSide.toFloat()
        val dstW = (srcW * ratio).toInt().coerceAtLeast(1)
        val dstH = (srcH * ratio).toInt().coerceAtLeast(1)
        return dstW to dstH
    }

    /**
     * Compacts raw encoded cover artwork into display-sized and MediaSession-sized byte arrays.
     *
     * If [raw] already fits within both [MAX_DISPLAY_ART_DIM_PX] and [MAX_DISPLAY_ART_BYTES], it
     * is reused directly for [CompactedArtwork.displayBytes] without recompression. On any decode
     * or OOM failure, returns [raw] for whichever budget(s) it already satisfies, or `null`.
     *
     * @param raw Raw encoded image bytes (JPEG, PNG, WebP, etc.), or `null`.
     * @return [CompactedArtwork] with nullable payloads respecting each size cap.
     */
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

    /**
     * Composites a transparent bitmap onto [OPAQUE_BG_COLOR] in `RGB_565` so JPEG compression does
     * not turn transparent regions black. Returns [source] unchanged if it has no alpha channel.
     */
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

    /**
     * Encodes [bitmap] within [MAX_DISPLAY_ART_BYTES], preferring lossless PNG when alpha is
     * present and fits the budget, then falling back to progressively lower JPEG quality levels
     * and a `480px` downscale.
     */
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

    /**
     * Scales [source] to [MAX_MEDIA_SESSION_ART_DIM_PX] and encodes an opaque JPEG within
     * [MAX_MEDIA_SESSION_ART_BYTES] using descending quality steps and a `256px` fallback.
     */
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
