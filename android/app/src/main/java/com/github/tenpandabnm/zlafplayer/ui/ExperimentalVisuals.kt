package com.github.tenpandabnm.zlafplayer.ui

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import kotlin.math.abs
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt

internal data class DualHuePair(
    val lowArgb: Int,
    val highArgb: Int,
)

/**
 * Pure-Kotlin separable box blur and 24-bin dual-hue artwork colour extraction,
 * matching the desktop 7ZLAF Studio visual pipeline across all Android 8.0+ devices.
 */
internal object ExperimentalVisuals {
    fun blurArgbSeparable(
        pixels: IntArray,
        width: Int,
        height: Int,
        radius: Int,
        passes: Int = 3,
    ): IntArray {
        val r = radius.coerceIn(0, 24)
        if (r == 0 || width <= 1 || height <= 1 || pixels.size < width * height) {
            return pixels.copyOf()
        }
        val count = width * height
        var src = IntArray(count)
        var dst = IntArray(count)
        for (i in 0 until count) {
            src[i] = pixels[i] or 0xFF000000.toInt()
        }
        val safePasses = passes.coerceIn(1, 5)
        repeat(safePasses) {
            // Horizontal pass (clamped edge sampling)
            for (y in 0 until height) {
                val rowOff = y * width
                for (x in 0 until width) {
                    var sumR = 0
                    var sumG = 0
                    var sumB = 0
                    var samples = 0
                    val x0 = (x - r).coerceAtLeast(0)
                    val x1 = (x + r).coerceAtMost(width - 1)
                    for (kx in x0..x1) {
                        val c = src[rowOff + kx]
                        sumR += (c ushr 16) and 0xFF
                        sumG += (c ushr 8) and 0xFF
                        sumB += c and 0xFF
                        samples++
                    }
                    dst[rowOff + x] = 0xFF000000.toInt() or
                        ((sumR / samples) shl 16) or
                        ((sumG / samples) shl 8) or
                        (sumB / samples)
                }
            }
            // Vertical pass (clamped edge sampling)
            for (x in 0 until width) {
                for (y in 0 until height) {
                    var sumR = 0
                    var sumG = 0
                    var sumB = 0
                    var samples = 0
                    val y0 = (y - r).coerceAtLeast(0)
                    val y1 = (y + r).coerceAtMost(height - 1)
                    for (ky in y0..y1) {
                        val c = dst[ky * width + x]
                        sumR += (c ushr 16) and 0xFF
                        sumG += (c ushr 8) and 0xFF
                        sumB += c and 0xFF
                        samples++
                    }
                    src[y * width + x] = 0xFF000000.toInt() or
                        ((sumR / samples) shl 16) or
                        ((sumG / samples) shl 8) or
                        (sumB / samples)
                }
            }
        }
        return src
    }

    fun blurArtworkBytes(
        bytes: ByteArray,
        radiusPx: Int,
        maxSampleDim: Int = 96,
    ): ImageBitmap? = runCatching {
        if (bytes.isEmpty()) return@runCatching null
        val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
        BitmapFactory.decodeByteArray(bytes, 0, bytes.size, bounds)
        if (bounds.outWidth <= 0 || bounds.outHeight <= 0) return@runCatching null
        var sample = 1
        while (bounds.outWidth / sample > maxSampleDim * 2 || bounds.outHeight / sample > maxSampleDim * 2) {
            sample *= 2
        }
        val raw = BitmapFactory.decodeByteArray(
            bytes,
            0,
            bytes.size,
            BitmapFactory.Options().apply { inSampleSize = sample },
        ) ?: return@runCatching null
        val scaled = if (raw.width > maxSampleDim || raw.height > maxSampleDim) {
            val scale = maxSampleDim.toFloat() / max(raw.width, raw.height).toFloat()
            val nw = (raw.width * scale).roundToInt().coerceAtLeast(2)
            val nh = (raw.height * scale).roundToInt().coerceAtLeast(2)
            Bitmap.createScaledBitmap(raw, nw, nh, true).also {
                if (it !== raw) raw.recycle()
            }
        } else {
            raw
        }
        val w = scaled.width
        val h = scaled.height
        val pixels = IntArray(w * h)
        scaled.getPixels(pixels, 0, w, 0, 0, w, h)
        scaled.recycle()

        val effectiveRadius = (radiusPx.coerceIn(1, 24) * 0.45f).roundToInt().coerceIn(1, 14)
        val blurred = blurArgbSeparable(pixels, w, h, radius = effectiveRadius, passes = 3)
        val outBmp = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888)
        outBmp.setPixels(blurred, 0, w, 0, 0, w, h)
        outBmp.asImageBitmap()
    }.getOrNull()

    fun extractArtworkDualHues(pixels: IntArray, isDarkTheme: Boolean): DualHuePair? {
        val bins = 24
        val weights = FloatArray(bins)
        val satSums = FloatArray(bins)
        var totalWeight = 0f

        for (argb in pixels) {
            val r = ((argb ushr 16) and 0xFF) / 255f
            val g = ((argb ushr 8) and 0xFF) / 255f
            val b = (argb and 0xFF) / 255f
            val cMax = max(r, max(g, b))
            val cMin = min(r, min(g, b))
            val delta = cMax - cMin
            val v = cMax
            val s = if (cMax <= 0f) 0f else delta / cMax
            if (v < 0.12f || (v > 0.96f && s < 0.12f) || s < 0.15f) continue
            val hue = when {
                delta <= 1e-6f -> 0f
                cMax == r -> 60f * (((g - b) / delta) % 6f)
                cMax == g -> 60f * (((b - r) / delta) + 2f)
                else -> 60f * (((r - g) / delta) + 4f)
            }.let { if (it < 0f) it + 360f else it }
            val bin = ((hue / 15f).toInt()).coerceIn(0, bins - 1)
            val w = s * v
            weights[bin] += w
            satSums[bin] += s * w
            totalWeight += w
        }
        if (totalWeight <= 0f) return null

        var b1 = 0
        for (i in 1 until bins) {
            if (weights[i] > weights[b1]) b1 = i
        }
        var b2 = -1
        for (i in 0 until bins) {
            val dist = min(abs(i - b1), bins - abs(i - b1))
            if (dist >= 3 && weights[i] > 0f && (b2 < 0 || weights[i] > weights[b2])) {
                b2 = i
            }
        }
        val hue1 = b1 * 15f + 7.5f
        val sat1 = max((satSums[b1] / weights[b1]).coerceIn(0f, 1f), 0.62f)
        val hue2 = if (b2 >= 0) b2 * 15f + 7.5f else (hue1 + 36f) % 360f
        val sat2 = if (b2 >= 0) max((satSums[b2] / weights[b2]).coerceIn(0f, 1f), 0.62f) else sat1
        val valTarget = if (isDarkTheme) 0.92f else 0.72f
        return DualHuePair(
            lowArgb = hsvToArgb(hue1, sat1, valTarget),
            highArgb = hsvToArgb(hue2, sat2, valTarget),
        )
    }

    fun extractDualHuesFromBytes(bytes: ByteArray, isDarkTheme: Boolean): DualHuePair? = runCatching {
        if (bytes.isEmpty()) return@runCatching null
        val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
        BitmapFactory.decodeByteArray(bytes, 0, bytes.size, bounds)
        if (bounds.outWidth <= 0 || bounds.outHeight <= 0) return@runCatching null
        var sample = 1
        while (bounds.outWidth / sample > 128 || bounds.outHeight / sample > 128) {
            sample *= 2
        }
        val raw = BitmapFactory.decodeByteArray(
            bytes,
            0,
            bytes.size,
            BitmapFactory.Options().apply { inSampleSize = sample },
        ) ?: return@runCatching null
        val scaled = if (raw.width > 64 || raw.height > 64) {
            val scale = 64f / max(raw.width, raw.height).toFloat()
            val nw = (raw.width * scale).roundToInt().coerceAtLeast(1)
            val nh = (raw.height * scale).roundToInt().coerceAtLeast(1)
            Bitmap.createScaledBitmap(raw, nw, nh, true).also {
                if (it !== raw) raw.recycle()
            }
        } else {
            raw
        }
        val pixels = IntArray(scaled.width * scaled.height)
        scaled.getPixels(pixels, 0, scaled.width, 0, 0, scaled.width, scaled.height)
        scaled.recycle()
        extractArtworkDualHues(pixels, isDarkTheme)
    }.getOrNull()

    fun interpolateArgb(argbA: Int, argbB: Int, fraction: Float): Color {
        val t = fraction.coerceIn(0f, 1f)
        val aR = (argbA ushr 16) and 0xFF
        val aG = (argbA ushr 8) and 0xFF
        val aB = argbA and 0xFF
        val bR = (argbB ushr 16) and 0xFF
        val bG = (argbB ushr 8) and 0xFF
        val bB = argbB and 0xFF
        val r = (aR + (bR - aR) * t).roundToInt().coerceIn(0, 255)
        val g = (aG + (bG - aG) * t).roundToInt().coerceIn(0, 255)
        val b = (aB + (bB - aB) * t).roundToInt().coerceIn(0, 255)
        return Color(red = r, green = g, blue = b)
    }

    private fun hsvToArgb(hDeg: Float, s: Float, v: Float): Int {
        val h = ((hDeg % 360f) + 360f) % 360f
        val c = v * s
        val x = c * (1f - abs(((h / 60f) % 2f) - 1f))
        val m = v - c
        val (r1, g1, b1) = when {
            h < 60f -> Triple(c, x, 0f)
            h < 120f -> Triple(x, c, 0f)
            h < 180f -> Triple(0f, c, x)
            h < 240f -> Triple(0f, x, c)
            h < 300f -> Triple(x, 0f, c)
            else -> Triple(c, 0f, x)
        }
        val r = ((r1 + m) * 255f).roundToInt().coerceIn(0, 255)
        val g = ((g1 + m) * 255f).roundToInt().coerceIn(0, 255)
        val b = ((b1 + m) * 255f).roundToInt().coerceIn(0, 255)
        return 0xFF000000.toInt() or (r shl 16) or (g shl 8) or b
    }
}
