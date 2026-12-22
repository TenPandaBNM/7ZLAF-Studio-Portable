package com.github.tenpandabnm.zlafplayer.ui

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import kotlin.math.abs
import kotlin.math.floor
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt

internal data class DualHuePair(
    val lowArgb: Int,
    val highArgb: Int,
)

/**
 * High-precision 32-bit float separable 4-pass B-spline Gaussian blur with optional
 * pre-composited vertical scrim, monochromatic TPDF Interleaved Gradient Noise (IGN)
 * dithering, and 24-bin dual-hue artwork colour extraction.
 */
internal object ExperimentalVisuals {
    fun blurArgbSeparable(
        pixels: IntArray,
        width: Int,
        height: Int,
        radius: Int,
        passes: Int = 4,
        scrimArgb: Int? = null,
        scrimTopAlpha: Float = 0f,
        scrimBottomAlpha: Float = 0f,
        ditherAmplitude: Float = 0.95f,
    ): IntArray {
        val r = radius.coerceIn(0, 96)
        if (r == 0 || width <= 1 || height <= 1 || pixels.size < width * height) {
            return pixels.copyOf()
        }
        val count = width * height
        val srcR = FloatArray(count)
        val srcG = FloatArray(count)
        val srcB = FloatArray(count)
        val dstR = FloatArray(count)
        val dstG = FloatArray(count)
        val dstB = FloatArray(count)

        for (i in 0 until count) {
            val c = pixels[i]
            srcR[i] = ((c ushr 16) and 0xFF).toFloat()
            srcG[i] = ((c ushr 8) and 0xFF).toFloat()
            srcB[i] = (c and 0xFF).toFloat()
        }

        val safePasses = passes.coerceIn(1, 6)
        val invWin = 1f / (2 * r + 1).toFloat()
        val maxX = width - 1
        val maxY = height - 1

        repeat(safePasses) {
            // Horizontal O(1)-per-pixel clamped-border sliding window pass
            for (y in 0 until height) {
                val rowOff = y * width
                var sumR = 0f
                var sumG = 0f
                var sumB = 0f
                for (k in -r..r) {
                    val idx = rowOff + k.coerceIn(0, maxX)
                    sumR += srcR[idx]
                    sumG += srcG[idx]
                    sumB += srcB[idx]
                }
                for (x in 0 until width) {
                    val cur = rowOff + x
                    dstR[cur] = sumR * invWin
                    dstG[cur] = sumG * invWin
                    dstB[cur] = sumB * invWin
                    val outIdx = rowOff + (x - r).coerceIn(0, maxX)
                    val inIdx = rowOff + (x + 1 + r).coerceIn(0, maxX)
                    sumR += srcR[inIdx] - srcR[outIdx]
                    sumG += srcG[inIdx] - srcG[outIdx]
                    sumB += srcB[inIdx] - srcB[outIdx]
                }
            }
            // Vertical O(1)-per-pixel clamped-border sliding window pass
            for (x in 0 until width) {
                var sumR = 0f
                var sumG = 0f
                var sumB = 0f
                for (k in -r..r) {
                    val idx = k.coerceIn(0, maxY) * width + x
                    sumR += dstR[idx]
                    sumG += dstG[idx]
                    sumB += dstB[idx]
                }
                for (y in 0 until height) {
                    val cur = y * width + x
                    srcR[cur] = sumR * invWin
                    srcG[cur] = sumG * invWin
                    srcB[cur] = sumB * invWin
                    val outIdx = (y - r).coerceIn(0, maxY) * width + x
                    val inIdx = (y + 1 + r).coerceIn(0, maxY) * width + x
                    sumR += dstR[inIdx] - dstR[outIdx]
                    sumG += dstG[inIdx] - dstG[outIdx]
                    sumB += dstB[inIdx] - dstB[outIdx]
                }
            }
        }

        val hasScrim = scrimArgb != null
        val sR = if (hasScrim) ((scrimArgb!! ushr 16) and 0xFF).toFloat() else 0f
        val sG = if (hasScrim) ((scrimArgb!! ushr 8) and 0xFF).toFloat() else 0f
        val sB = if (hasScrim) (scrimArgb!! and 0xFF).toFloat() else 0f
        val yDenom = maxY.coerceAtLeast(1).toFloat()
        val applyDither = ditherAmplitude > 0f
        val out = IntArray(count)

        for (y in 0 until height) {
            val rowOff = y * width
            val alpha = if (hasScrim) {
                val tY = y.toFloat() / yDenom
                (scrimTopAlpha + (scrimBottomAlpha - scrimTopAlpha) * tY).coerceIn(0f, 1f)
            } else {
                0f
            }
            val keep = 1f - alpha
            for (x in 0 until width) {
                val idx = rowOff + x
                var rF = srcR[idx]
                var gF = srcG[idx]
                var bF = srcB[idx]
                if (hasScrim) {
                    rF = rF * keep + sR * alpha
                    gF = gF * keep + sG * alpha
                    bF = bF * keep + sB * alpha
                }
                if (applyDither) {
                    val tpdf = (ign(x, y) - ign(x + 17, y + 29)) * ditherAmplitude
                    rF += tpdf
                    gF += tpdf
                    bF += tpdf
                }
                val rI = rF.roundToInt().coerceIn(0, 255)
                val gI = gF.roundToInt().coerceIn(0, 255)
                val bI = bF.roundToInt().coerceIn(0, 255)
                out[idx] = 0xFF000000.toInt() or (rI shl 16) or (gI shl 8) or bI
            }
        }
        return out
    }

    fun blurArtworkBytes(
        bytes: ByteArray,
        radiusPx: Int,
        maxSampleDim: Int = 384,
        scrimArgb: Int? = null,
        scrimTopAlpha: Float = 0f,
        scrimBottomAlpha: Float = 0f,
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

        val dimScale = max(w, h).toFloat() / 96f
        val effectiveRadius = (radiusPx.coerceIn(1, 24) * 0.42f * dimScale).roundToInt().coerceIn(2, 64)
        val blurred = blurArgbSeparable(
            pixels = pixels,
            width = w,
            height = h,
            radius = effectiveRadius,
            passes = 4,
            scrimArgb = scrimArgb,
            scrimTopAlpha = scrimTopAlpha,
            scrimBottomAlpha = scrimBottomAlpha,
            ditherAmplitude = 0.95f,
        )
        val outBmp = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888)
        outBmp.setPixels(blurred, 0, w, 0, 0, w, h)
        outBmp.asImageBitmap()
    }.getOrNull()

    /**
     * Generates a repeatable 1:1 physical-pixel screen-space monochromatic TPDF IGN dither tile
     * (at most ±1.5% alpha) to break up 8-bit framebuffer banding after backdrop upsampling.
     */
    fun createScreenSpaceDitherTile(size: Int = 128): ImageBitmap {
        val safeSize = size.coerceIn(32, 256)
        val pixels = IntArray(safeSize * safeSize)
        for (y in 0 until safeSize) {
            val rowOff = y * safeSize
            for (x in 0 until safeSize) {
                val tpdf = ign(x, y) - ign(x + 31, y + 47)
                pixels[rowOff + x] = if (tpdf >= 0f) {
                    val alpha = (tpdf * 3.2f).roundToInt().coerceIn(0, 4)
                    (alpha shl 24) or 0x00FFFFFF
                } else {
                    val alpha = ((-tpdf) * 3.2f).roundToInt().coerceIn(0, 4)
                    alpha shl 24
                }
            }
        }
        val bmp = Bitmap.createBitmap(safeSize, safeSize, Bitmap.Config.ARGB_8888)
        bmp.setPixels(pixels, 0, safeSize, 0, 0, safeSize, safeSize)
        return bmp.asImageBitmap()
    }

    private fun ign(x: Int, y: Int): Float {
        val a = 0.06711056f * x.toFloat() + 0.00583715f * y.toFloat()
        val fa = a - floor(a)
        val b = 52.9829189f * fa
        return b - floor(b)
    }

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
