package com.github.tenpandabnm.zlafplayer.ui

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.ColorSpace
import android.graphics.Paint
import android.graphics.Rect
import android.graphics.RenderEffect
import android.graphics.RuntimeShader
import android.os.Build
import android.util.Half
import androidx.annotation.RequiresApi
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.math.abs
import kotlin.math.floor
import kotlin.math.max
import kotlin.math.min
import kotlin.math.pow
import kotlin.math.roundToInt

/**
 * Dominant pair of visually distinct artwork hues extracted for spectrum visualiser and accent gradients.
 *
 * @property lowArgb Opaque ARGB (`0xFFRRGGBB`) colour for the primary (low-band) accent.
 * @property highArgb Opaque ARGB (`0xFFRRGGBB`) colour for the secondary (high-band) accent.
 */
internal data class DualHuePair(
    val lowArgb: Int,
    val highArgb: Int,
)

/**
 * High-precision linear float RGB separable 4-pass B-spline Gaussian blur with soft highlight
 * knee compression, chroma preservation/boost, pre-composited vertical scrim, 16-bit half-float
 * (`RGBA_F16`) backdrop output, API 33+ AGSL screen-pixel TPDF dithering, API 26-32 IGN tile
 * fallback, and 24-bin dual-hue artwork colour extraction.
 */
internal object ExperimentalVisuals {
    /** Default portrait backdrop output width in pixels. */
    const val DEFAULT_BACKDROP_WIDTH = 360
    /** Default portrait backdrop output height in pixels. */
    const val DEFAULT_BACKDROP_HEIGHT = 640

    /** Precomputed 256-entry IEC 61966-2-1 sRGB byte (`0..255`) to linear-light `[0f, 1f]` LUT. */
    private val SRGB_TO_LINEAR_LUT: FloatArray = FloatArray(256) { i ->
        val c = i / 255f
        if (c <= 0.04045f) c / 12.92f else ((c + 0.055f) / 1.055f).pow(2.4f)
    }

    /**
     * AGSL fragment shader that adds screen-space monochromatic triangular-PDF Interleaved Gradient
     * Noise (`±0.75 / 255.0`, scaled by premultiplied alpha) to prevent 8-bit gradient banding.
     */
    private const val AGSL_TPDF_DITHER_SHADER = """
        uniform shader content;
        float ign(float2 p) {
            return fract(52.9829189 * fract(dot(p, float2(0.06711056, 0.00583715))));
        }
        half4 main(float2 fragCoord) {
            half4 c = content.eval(fragCoord);
            float tpdf = ign(fragCoord) - ign(fragCoord + float2(17.0, 29.0));
            float d = tpdf * (0.75 / 255.0);
            half3 rgb = clamp(c.rgb + half3(d * c.a), half3(0.0), half3(c.a));
            return half4(rgb, c.a);
        }
    """

    /**
     * Builds an API 33+ AGSL [RenderEffect] applying screen-pixel triangular-PDF
     * (`±0.75 / 255.0`) dithering over the backdrop layer.
     *
     * @return Configured [RenderEffect], or `null` if runtime shader creation fails.
     */
    @RequiresApi(Build.VERSION_CODES.TIRAMISU)
    fun createAgslDitherRenderEffect(): RenderEffect? = runCatching {
        val shader = RuntimeShader(AGSL_TPDF_DITHER_SHADER)
        RenderEffect.createRuntimeShaderEffect(shader, "content")
    }.getOrNull()

    /**
     * Applies a multi-pass separable clamped-border sliding-window box blur in 32-bit float sRGB
     * channels, with optional linear vertical scrim compositing and monochromatic TPDF IGN dithering.
     *
     * @param pixels Source packed ARGB (`0xAARRGGBB`) pixel array of length at least `width * height`.
     * @param width Image width in pixels.
     * @param height Image height in pixels.
     * @param radius Half-window blur radius in pixels (clamped to `0..96`; `0` returns a copy unchanged).
     * @param passes Number of separable horizontal+vertical passes (clamped to `1..6`; 4 approximates a cubic B-spline/Gaussian kernel).
     * @param scrimArgb Optional packed RGB scrim colour blended vertically across rows, or `null` for no scrim.
     * @param scrimTopAlpha Scrim opacity (`0f..1f`) at row `y = 0`.
     * @param scrimBottomAlpha Scrim opacity (`0f..1f`) at row `y = height - 1`.
     * @param ditherAmplitude Peak triangular-PDF dither amplitude in 8-bit LSB units (`<= 0f` disables dithering).
     * @return Newly allocated opaque ARGB (`0xFFRRGGBB`) blurred pixel buffer.
     */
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

    /**
     * Blurs linear float RGB buffers in-place using a multi-pass clamped-border sliding window,
     * applies soft highlight knee compression with chroma preservation/boost so bright white
     * covers stay rich and colourful behind dark/OLED scrims, and composites an optional vertical
     * scrim in linear light.
     *
     * @param srcR In-place linear red channel buffer (`0f..1f`) of size `width * height`.
     * @param srcG In-place linear green channel buffer (`0f..1f`) of size `width * height`.
     * @param srcB In-place linear blue channel buffer (`0f..1f`) of size `width * height`.
     * @param width Buffer width in pixels.
     * @param height Buffer height in pixels.
     * @param radius Half-window blur radius in pixels (clamped to `0..96`).
     * @param passes Number of separable horizontal+vertical passes (clamped to `1..6`).
     * @param scrimArgb Optional sRGB scrim colour (converted via [SRGB_TO_LINEAR_LUT]), or `null`.
     * @param scrimTopAlpha Scrim blend factor (`0f..1f`) at the top row.
     * @param scrimBottomAlpha Scrim blend factor (`0f..1f`) at the bottom row.
     * @param highlightKnee Linear Rec. 709 luminance threshold above which soft roll-off begins.
     * @param highlightSlope Compression slope applied to luminance above [highlightKnee].
     * @param baseChromaBoost Baseline saturation multiplier before high-key chroma recovery.
     */
    private fun blurLinearRgbInPlace(
        srcR: FloatArray,
        srcG: FloatArray,
        srcB: FloatArray,
        width: Int,
        height: Int,
        radius: Int,
        passes: Int = 4,
        scrimArgb: Int? = null,
        scrimTopAlpha: Float = 0f,
        scrimBottomAlpha: Float = 0f,
        highlightKnee: Float = 0.20f,
        highlightSlope: Float = 2.2f,
        baseChromaBoost: Float = 1.25f,
    ) {
        val count = width * height
        val r = radius.coerceIn(0, 96)
        val maxX = width - 1
        val maxY = height - 1
        if (r > 0 && width > 1 && height > 1) {
            val dstR = FloatArray(count)
            val dstG = FloatArray(count)
            val dstB = FloatArray(count)
            val safePasses = passes.coerceIn(1, 6)
            val invWin = 1f / (2 * r + 1).toFloat()

            repeat(safePasses) {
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
        }

        val hasScrim = scrimArgb != null
        val sR = if (hasScrim) SRGB_TO_LINEAR_LUT[(scrimArgb!! ushr 16) and 0xFF] else 0f
        val sG = if (hasScrim) SRGB_TO_LINEAR_LUT[(scrimArgb!! ushr 8) and 0xFF] else 0f
        val sB = if (hasScrim) SRGB_TO_LINEAR_LUT[scrimArgb!! and 0xFF] else 0f
        val yDenom = maxY.coerceAtLeast(1).toFloat()
        val kneeInvSpan = 1f / (1f - highlightKnee).coerceAtLeast(1e-4f)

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
                val rLin = max(0f, srcR[idx])
                val gLin = max(0f, srcG[idx])
                val bLin = max(0f, srcB[idx])

                // Soft highlight knee compression prevents white covers from washing out.
                val lum = 0.2126f * rLin + 0.7152f * gLin + 0.0722f * bLin
                val compressedLum = if (lum > highlightKnee) {
                    val excess = lum - highlightKnee
                    highlightKnee + excess / (1f + excess * highlightSlope)
                } else {
                    lum
                }
                val lumScale = if (lum > 1e-5f) compressedLum / lum else 1f
                var lr = rLin * lumScale
                var lg = gLin * lumScale
                var lb = bLin * lumScale

                // Chroma preservation and high-key boost keep pastel/white-ground covers vivid.
                val maxC = max(lr, max(lg, lb))
                val minC = min(lr, min(lg, lb))
                val sat = if (maxC > 1e-5f) (maxC - minC) / maxC else 0f
                val highKeyFactor = ((lum - highlightKnee) * kneeInvSpan).coerceIn(0f, 1f)
                val boost = baseChromaBoost + 0.65f * highKeyFactor * (1f - sat * 0.50f)
                lr = max(0f, compressedLum + (lr - compressedLum) * boost)
                lg = max(0f, compressedLum + (lg - compressedLum) * boost)
                lb = max(0f, compressedLum + (lb - compressedLum) * boost)
                val peak = max(lr, max(lg, lb))
                if (peak > 1f) {
                    val invPeak = 1f / peak
                    lr *= invPeak
                    lg *= invPeak
                    lb *= invPeak
                }

                if (hasScrim) {
                    lr = (lr * keep + sR * alpha).coerceIn(0f, 1f)
                    lg = (lg * keep + sG * alpha).coerceIn(0f, 1f)
                    lb = (lb * keep + sB * alpha).coerceIn(0f, 1f)
                }
                srcR[idx] = lr
                srcG[idx] = lg
                srcB[idx] = lb
            }
        }
    }

    /**
     * Center-crops and scales [src] to exact `[targetW] x [targetH]` `ARGB_8888` dimensions while
     * preserving aspect ratio. Returns [src] directly when its dimensions and config already match.
     *
     * @param src Decoded source artwork bitmap.
     * @param targetW Desired output width in pixels.
     * @param targetH Desired output height in pixels.
     * @return `ARGB_8888` bitmap of size `[targetW] x [targetH]` (may be [src] itself).
     */
    private fun centerCropToSize(src: Bitmap, targetW: Int, targetH: Int): Bitmap {
        val srcW = src.width
        val srcH = src.height
        if (srcW == targetW && srcH == targetH && src.config == Bitmap.Config.ARGB_8888) {
            return src
        }
        val out = Bitmap.createBitmap(targetW, targetH, Bitmap.Config.ARGB_8888)
        val canvas = Canvas(out)
        val targetAspect = targetW.toFloat() / targetH.toFloat()
        val srcAspect = srcW.toFloat() / srcH.toFloat()
        val cropRect = if (srcAspect > targetAspect) {
            val cropW = (srcH * targetAspect).roundToInt().coerceIn(1, srcW)
            val left = (srcW - cropW) / 2
            Rect(left, 0, left + cropW, srcH)
        } else {
            val cropH = (srcW / targetAspect).roundToInt().coerceIn(1, srcH)
            val top = (srcH - cropH) / 2
            Rect(0, top, srcW, top + cropH)
        }
        val dstRect = Rect(0, 0, targetW, targetH)
        val paint = Paint(Paint.FILTER_BITMAP_FLAG or Paint.DITHER_FLAG)
        canvas.drawBitmap(src, cropRect, dstRect, paint)
        return out
    }

    /**
     * Decodes encoded artwork [bytes], center-crops to `[targetWidth] x [targetHeight]`, runs the
     * 4-pass linear-light blur with highlight knee compression, chroma boost, and optional vertical
     * scrim, and packs the result into a 16-bit half-float (`RGBA_F16` / `LINEAR_EXTENDED_SRGB`)
     * [ImageBitmap] suitable for smooth backdrop rendering.
     *
     * @param bytes Encoded image bytes (JPEG/PNG/WebP/etc.).
     * @param radiusPx User-facing blur strength setting (`1..24`, scaled relative to output dimensions).
     * @param maxSampleDim Minimum decode dimension target used when selecting power-of-two `inSampleSize`.
     * @param scrimArgb Optional packed sRGB scrim colour pre-composited in linear light, or `null`.
     * @param scrimTopAlpha Scrim alpha (`0f..1f`) at the top of the backdrop.
     * @param scrimBottomAlpha Scrim alpha (`0f..1f`) at the bottom of the backdrop.
     * @param targetWidth Output backdrop width in pixels (clamped to `64..720`).
     * @param targetHeight Output backdrop height in pixels (clamped to `64..1280`).
     * @return Blurred half-float [ImageBitmap], or `null` if [bytes] is empty or cannot be decoded.
     */
    fun blurArtworkBytes(
        bytes: ByteArray,
        radiusPx: Int,
        maxSampleDim: Int = DEFAULT_BACKDROP_HEIGHT,
        scrimArgb: Int? = null,
        scrimTopAlpha: Float = 0f,
        scrimBottomAlpha: Float = 0f,
        targetWidth: Int = DEFAULT_BACKDROP_WIDTH,
        targetHeight: Int = DEFAULT_BACKDROP_HEIGHT,
    ): ImageBitmap? = runCatching {
        if (bytes.isEmpty()) return@runCatching null
        val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
        BitmapFactory.decodeByteArray(bytes, 0, bytes.size, bounds)
        if (bounds.outWidth <= 0 || bounds.outHeight <= 0) return@runCatching null

        val targetW = targetWidth.coerceIn(64, 720)
        val targetH = targetHeight.coerceIn(64, 1280)
        val decodeTarget = max(maxSampleDim, max(targetW, targetH))
        var sample = 1
        while (bounds.outWidth / (sample * 2) >= decodeTarget && bounds.outHeight / (sample * 2) >= decodeTarget) {
            sample *= 2
        }
        val raw = BitmapFactory.decodeByteArray(
            bytes,
            0,
            bytes.size,
            BitmapFactory.Options().apply { inSampleSize = sample },
        ) ?: return@runCatching null

        val cropped = centerCropToSize(raw, targetW, targetH)
        if (cropped !== raw) raw.recycle()

        val count = targetW * targetH
        val pixels = IntArray(count)
        cropped.getPixels(pixels, 0, targetW, 0, 0, targetW, targetH)
        cropped.recycle()

        val linR = FloatArray(count)
        val linG = FloatArray(count)
        val linB = FloatArray(count)
        for (i in 0 until count) {
            val c = pixels[i]
            linR[i] = SRGB_TO_LINEAR_LUT[(c ushr 16) and 0xFF]
            linG[i] = SRGB_TO_LINEAR_LUT[(c ushr 8) and 0xFF]
            linB[i] = SRGB_TO_LINEAR_LUT[c and 0xFF]
        }

        val dimScale = max(targetW, targetH).toFloat() / 96f
        val effectiveRadius = (radiusPx.coerceIn(1, 24) * 0.42f * dimScale).roundToInt().coerceIn(2, 64)
        blurLinearRgbInPlace(
            srcR = linR,
            srcG = linG,
            srcB = linB,
            width = targetW,
            height = targetH,
            radius = effectiveRadius,
            passes = 4,
            scrimArgb = scrimArgb,
            scrimTopAlpha = scrimTopAlpha,
            scrimBottomAlpha = scrimBottomAlpha,
        )

        val linearSpace = ColorSpace.get(ColorSpace.Named.LINEAR_EXTENDED_SRGB)
        val outBmp = Bitmap.createBitmap(
            null,
            targetW,
            targetH,
            Bitmap.Config.RGBA_F16,
            true,
            linearSpace,
        )
        val buffer = ByteBuffer.allocateDirect(count * 8).order(ByteOrder.nativeOrder())
        val shorts = buffer.asShortBuffer()
        val oneHalf = Half.toHalf(1f)
        for (i in 0 until count) {
            shorts.put(Half.toHalf(linR[i]))
            shorts.put(Half.toHalf(linG[i]))
            shorts.put(Half.toHalf(linB[i]))
            shorts.put(oneHalf)
        }
        buffer.rewind()
        outBmp.copyPixelsFromBuffer(buffer)
        outBmp.asImageBitmap()
    }.getOrNull()

    /**
     * Generates a repeatable 1:1 physical-pixel screen-space monochromatic TPDF IGN dither tile
     * (at most ±1.5% alpha) to break up 8-bit framebuffer banding after backdrop upsampling on
     * devices without API 33+ AGSL shaders.
     *
     * @param size Tile width and height in pixels (clamped to `32..256`).
     * @return Repeatable `ARGB_8888` [ImageBitmap] dither overlay tile.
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

    /**
     * Evaluates Jimenez's Interleaved Gradient Noise (IGN) spatial hash at pixel coordinates `(x, y)`.
     *
     * @param x Horizontal pixel coordinate.
     * @param y Vertical pixel coordinate.
     * @return Pseudo-random value in `[0f, 1f)` with blue-noise-like high-frequency distribution.
     */
    private fun ign(x: Int, y: Int): Float {
        val a = 0.06711056f * x.toFloat() + 0.00583715f * y.toFloat()
        val fa = a - floor(a)
        val b = 52.9829189f * fa
        return b - floor(b)
    }

    /**
     * Extracts two visually separated vibrant accent hues from packed ARGB [pixels] using a 24-bin
     * (`15°`-per-bin) HSV histogram weighted by `saturation * value`.
     *
     * Near-black, near-white, and low-saturation pixels are discarded. The secondary hue is chosen
     * from the highest-weight bin at least `45°` (3 bins) away from the dominant bin, or shifted
     * `+36°` when the image is monochromatic. Both hues enforce a `0.62` minimum saturation and
     * theme-appropriate brightness (`0.92` dark / `0.72` light).
     *
     * @param pixels Packed ARGB (`0xAARRGGBB`) artwork pixels.
     * @param isDarkTheme Whether the target UI is dark (controls output HSV value).
     * @return Extracted [DualHuePair], or `null` if no sufficiently colourful pixels exist.
     */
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

    /**
     * Decodes encoded artwork [bytes] downsampled to at most `64 px` on the longest edge and
     * delegates to [extractArtworkDualHues].
     *
     * @param bytes Encoded image bytes.
     * @param isDarkTheme Whether the target UI is dark.
     * @return Extracted [DualHuePair], or `null` on empty/invalid image data or achromatic artwork.
     */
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

    /**
     * Linearly interpolates between the RGB channels of [argbA] and [argbB] into an opaque Compose [Color].
     *
     * @param argbA Start packed ARGB colour (returned at `fraction = 0f`).
     * @param argbB End packed ARGB colour (returned at `fraction = 1f`).
     * @param fraction Interpolation factor clamped to `0f..1f`.
     * @return Opaque interpolated [Color].
     */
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

    /**
     * Converts HSV components into an opaque packed ARGB (`0xFFRRGGBB`) integer.
     *
     * @param hDeg Hue angle in degrees (wrapped modulo `360`).
     * @param s Saturation in `0f..1f`.
     * @param v Value (brightness) in `0f..1f`.
     * @return Opaque packed ARGB colour integer.
     */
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
