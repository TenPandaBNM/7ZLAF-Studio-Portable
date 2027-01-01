package com.github.tenpandabnm.zlafplayer.decoder

/**
 * Fixed-point Linear Predictive Coding (LPC) synthesis kernels for 7ZLAF v1–v5 audio blocks.
 */
object LpcDecoder {
    /**
     * Reconstructs multiple LPC-coded blocks in lockstep across time.
     *
     * For each block `b` and sample `t >= orders[b]`, computes
     * `out[t][b] = residual[t][b] + ((sum_j coeffs[b][j] * out[t - 1 - j][b] + cross[t][b]) >> shifts[b])`.
     * Leading warm-up samples (`t < orders[b]`) are copied verbatim from [residual].
     *
     * @param residual Per-frame residual matrix shaped `[frameCount][blockCount]`.
     * @param orders LPC prediction order for each block (`>= 0`).
     * @param shifts Arithmetic right-shift quantization exponents for each block.
     * @param coeffs Quantized LPC coefficients per block, ordered from lag 1 to `orders[b]`.
     * @param cross Optional pre-shift cross-channel predictor contributions shaped `[frameCount][blockCount]`.
     * @return Newly allocated reconstructed sample matrix shaped `[frameCount][blockCount]`, or [residual] if empty.
     */
    fun decodeLpcBatch(
        residual: Array<LongArray>,
        orders: IntArray,
        shifts: IntArray,
        coeffs: Array<IntArray>,
        cross: Array<LongArray>? = null,
    ): Array<LongArray> {
        val frameCount = residual.size
        val blockCount = residual.firstOrNull()?.size ?: 0
        if (frameCount == 0 || blockCount == 0) return residual
        val maxOrder = orders.maxOrNull() ?: 0
        val out = Array(frameCount) { LongArray(blockCount) }
        if (maxOrder == 0) {
            for (t in 0 until frameCount) {
                for (b in 0 until blockCount) {
                    out[t][b] = residual[t][b] + ((cross?.get(t)?.get(b) ?: 0L) shr shifts[b])
                }
            }
            return out
        }
        val reversedCoeffs = Array(blockCount) { coeffs[it].reversedArray() }
        val history = Array(maxOrder + frameCount) { LongArray(blockCount) }
        for (t in 0 until frameCount) {
            for (b in 0 until blockCount) {
                val order = orders[b]
                if (t < order) {
                    out[t][b] = residual[t][b]
                } else {
                    var acc = 0L
                    val coeff = reversedCoeffs[b]
                    for (j in 0 until order) {
                        val historyIndex = t + (maxOrder - order) + j
                        acc += coeff[j].toLong() * history[historyIndex][b]
                    }
                    acc += cross?.get(t)?.get(b) ?: 0L
                    out[t][b] = residual[t][b] + (acc shr shifts[b])
                }
                history[maxOrder + t][b] = out[t][b]
            }
        }
        return out
    }

    /**
     * Reconstructs a single LPC-coded channel or block into a newly allocated array.
     *
     * Warm-up samples (`0 until order`) are copied directly from [residual]; subsequent samples
     * add `(dot(coeffs, recentSamples) + cross[t]) >> shift` to `residual[t]`.
     *
     * @param residual Input warm-up samples followed by prediction residuals.
     * @param order LPC prediction order (`0` disables autoregressive prediction).
     * @param shift Arithmetic right-shift applied to the accumulated prediction sum.
     * @param coeffs Quantized LPC coefficients ordered from lag 1 to [order].
     * @param cross Optional pre-shift cross-channel prediction terms of length `>= residual.size`.
     * @return Reconstructed signed PCM samples of length `residual.size`.
     */
    fun decodeLpcSingle(
        residual: LongArray,
        order: Int,
        shift: Int,
        coeffs: IntArray,
        cross: LongArray? = null,
    ): LongArray {
        val out = LongArray(residual.size)
        if (order == 0) {
            for (t in residual.indices) {
                out[t] = residual[t] + ((cross?.get(t) ?: 0L) shr shift)
            }
            return out
        }

        val reversedCoeffs = coeffs.reversedArray()
        val history = LongArray(order + residual.size)
        for (t in residual.indices) {
            if (t < order) {
                out[t] = residual[t]
            } else {
                var acc = 0L
                for (j in 0 until order) {
                    acc += reversedCoeffs[j].toLong() * history[t + j]
                }
                acc += cross?.get(t) ?: 0L
                out[t] = residual[t] + (acc shr shift)
            }
            history[order + t] = out[t]
        }
        return out
    }

    /**
     * Zero-allocation LPC synthesis writing [frameCount] reconstructed samples into [out].
     *
     * @param residual Input warm-up samples (`0 until order`) and residuals (`order until frameCount`).
     * @param frameCount Number of samples to reconstruct.
     * @param order LPC prediction order (`0` copies [residual] or applies [cross] only).
     * @param shift Arithmetic right-shift exponent for the fixed-point prediction accumulator.
     * @param scfs Flat coefficient array containing this block's coefficients starting at [scfOffset].
     * @param scfOffset Start index in [scfs] of the [order] coefficients (lag 1 to [order]).
     * @param cross Optional pre-shift cross-channel predictor terms of length `>= frameCount`.
     * @param reversedCoeffsScratch Caller-owned scratch buffer of length `>= order` for reversed coefficients.
     * @param historyScratch Caller-owned scratch buffer of length `>= order + frameCount`.
     * @param out Destination buffer receiving reconstructed samples in `0 until frameCount`.
     */
    fun decodeLpcInto(
        residual: LongArray,
        frameCount: Int,
        order: Int,
        shift: Int,
        scfs: IntArray,
        scfOffset: Int,
        cross: LongArray?,
        reversedCoeffsScratch: IntArray,
        historyScratch: LongArray,
        out: LongArray,
    ) {
        if (order == 0) {
            if (cross != null) {
                for (t in 0 until frameCount) {
                    out[t] = residual[t] + (cross[t] shr shift)
                }
            } else {
                residual.copyInto(out, 0, 0, frameCount)
            }
            return
        }

        for (j in 0 until order) {
            reversedCoeffsScratch[j] = scfs[scfOffset + order - 1 - j]
        }
        historyScratch.fill(0L, 0, order)
        for (t in 0 until frameCount) {
            val sample = if (t < order) {
                residual[t]
            } else {
                var acc = 0L
                for (j in 0 until order) {
                    acc += reversedCoeffsScratch[j].toLong() * historyScratch[t + j]
                }
                if (cross != null) acc += cross[t]
                residual[t] + (acc shr shift)
            }
            out[t] = sample
            historyScratch[order + t] = sample
        }
    }

    /**
     * Fused in-place V5 LPC + optional padded Cross-Channel FIR kernel matching C++23 `fast_decode_v5_all`.
     *
     * [x] already holds warm samples in `0 until order`, [residuals] holds `frameCount - order` residuals,
     * and [c0Padded] (when [ctaps] > 0) holds channel 0 padded with `crad` leading and trailing zeros so the
     * inner FIR loop executes with zero bounds-check branches. Includes unrolled specializations for
     * common LPC orders 4, 8, and 12 when cross-channel prediction is disabled.
     *
     * @param x In/out sample buffer pre-populated with warm-up samples in `0 until order`; written in `order until frameCount`.
     * @param residuals Prediction residuals for `order until frameCount` (indexed from `0`).
     * @param frameCount Total samples in the block (including warm-up).
     * @param order LPC prediction order (`>= 0`).
     * @param shift Arithmetic right-shift applied to the combined LPC + cross-channel accumulator.
     * @param scfs Flat self-prediction LPC coefficient array.
     * @param scfOffset Offset in [scfs] for this block's [order] coefficients.
     * @param reversedCoeffsScratch Caller-owned scratch array of length `>= order`.
     * @param ccfs Optional flat cross-channel FIR coefficient array, or `null` to disable cross-channel prediction.
     * @param ccfOffset Offset in [ccfs] for this block's [ctaps] coefficients.
     * @param ctaps Number of cross-channel FIR taps (`<= 0` disables cross-channel prediction).
     * @param c0Padded Zero-padded reference channel 0 samples of length `>= frameCount + ctaps - 1`, or `null`.
     */
    fun decodeV5ChannelFused(
        x: LongArray,
        residuals: LongArray,
        frameCount: Int,
        order: Int,
        shift: Int,
        scfs: IntArray,
        scfOffset: Int,
        reversedCoeffsScratch: IntArray,
        ccfs: IntArray?,
        ccfOffset: Int,
        ctaps: Int,
        c0Padded: LongArray?,
    ) {
        for (k in 0 until order) {
            reversedCoeffsScratch[k] = scfs[scfOffset + order - 1 - k]
        }
        if (ccfs != null && c0Padded != null && ctaps > 0) {
            if (order > 0) {
                for (ti in order until frameCount) {
                    var acc = 0L
                    val baseX = ti - order
                    var j = 0
                    while (j <= order - 4) {
                        acc += reversedCoeffsScratch[j].toLong() * x[baseX + j] +
                            reversedCoeffsScratch[j + 1].toLong() * x[baseX + j + 1] +
                            reversedCoeffsScratch[j + 2].toLong() * x[baseX + j + 2] +
                            reversedCoeffsScratch[j + 3].toLong() * x[baseX + j + 3]
                        j += 4
                    }
                    while (j < order) {
                        acc += reversedCoeffsScratch[j].toLong() * x[baseX + j]
                        j++
                    }
                    var k = 0
                    while (k <= ctaps - 4) {
                        acc += ccfs[ccfOffset + k].toLong() * c0Padded[ti + k] +
                            ccfs[ccfOffset + k + 1].toLong() * c0Padded[ti + k + 1] +
                            ccfs[ccfOffset + k + 2].toLong() * c0Padded[ti + k + 2] +
                            ccfs[ccfOffset + k + 3].toLong() * c0Padded[ti + k + 3]
                        k += 4
                    }
                    while (k < ctaps) {
                        acc += ccfs[ccfOffset + k].toLong() * c0Padded[ti + k]
                        k++
                    }
                    x[ti] = residuals[baseX] + (acc shr shift)
                }
            } else {
                for (ti in 0 until frameCount) {
                    var acc = 0L
                    var k = 0
                    while (k <= ctaps - 4) {
                        acc += ccfs[ccfOffset + k].toLong() * c0Padded[ti + k] +
                            ccfs[ccfOffset + k + 1].toLong() * c0Padded[ti + k + 1] +
                            ccfs[ccfOffset + k + 2].toLong() * c0Padded[ti + k + 2] +
                            ccfs[ccfOffset + k + 3].toLong() * c0Padded[ti + k + 3]
                        k += 4
                    }
                    while (k < ctaps) {
                        acc += ccfs[ccfOffset + k].toLong() * c0Padded[ti + k]
                        k++
                    }
                    x[ti] = residuals[ti] + (acc shr shift)
                }
            }
        } else if (order == 4) {
            val r0 = reversedCoeffsScratch[0].toLong()
            val r1 = reversedCoeffsScratch[1].toLong()
            val r2 = reversedCoeffsScratch[2].toLong()
            val r3 = reversedCoeffsScratch[3].toLong()
            for (ti in 4 until frameCount) {
                val baseX = ti - 4
                val acc = r0 * x[baseX] + r1 * x[baseX + 1] + r2 * x[baseX + 2] + r3 * x[baseX + 3]
                x[ti] = residuals[baseX] + (acc shr shift)
            }
        } else if (order == 8) {
            val r0 = reversedCoeffsScratch[0].toLong()
            val r1 = reversedCoeffsScratch[1].toLong()
            val r2 = reversedCoeffsScratch[2].toLong()
            val r3 = reversedCoeffsScratch[3].toLong()
            val r4 = reversedCoeffsScratch[4].toLong()
            val r5 = reversedCoeffsScratch[5].toLong()
            val r6 = reversedCoeffsScratch[6].toLong()
            val r7 = reversedCoeffsScratch[7].toLong()
            for (ti in 8 until frameCount) {
                val baseX = ti - 8
                val acc = r0 * x[baseX] + r1 * x[baseX + 1] + r2 * x[baseX + 2] + r3 * x[baseX + 3] +
                    r4 * x[baseX + 4] + r5 * x[baseX + 5] + r6 * x[baseX + 6] + r7 * x[baseX + 7]
                x[ti] = residuals[baseX] + (acc shr shift)
            }
        } else if (order == 12) {
            val r0 = reversedCoeffsScratch[0].toLong()
            val r1 = reversedCoeffsScratch[1].toLong()
            val r2 = reversedCoeffsScratch[2].toLong()
            val r3 = reversedCoeffsScratch[3].toLong()
            val r4 = reversedCoeffsScratch[4].toLong()
            val r5 = reversedCoeffsScratch[5].toLong()
            val r6 = reversedCoeffsScratch[6].toLong()
            val r7 = reversedCoeffsScratch[7].toLong()
            val r8 = reversedCoeffsScratch[8].toLong()
            val r9 = reversedCoeffsScratch[9].toLong()
            val r10 = reversedCoeffsScratch[10].toLong()
            val r11 = reversedCoeffsScratch[11].toLong()
            for (ti in 12 until frameCount) {
                val baseX = ti - 12
                val acc = r0 * x[baseX] + r1 * x[baseX + 1] + r2 * x[baseX + 2] + r3 * x[baseX + 3] +
                    r4 * x[baseX + 4] + r5 * x[baseX + 5] + r6 * x[baseX + 6] + r7 * x[baseX + 7] +
                    r8 * x[baseX + 8] + r9 * x[baseX + 9] + r10 * x[baseX + 10] + r11 * x[baseX + 11]
                x[ti] = residuals[baseX] + (acc shr shift)
            }
        } else if (order > 0) {
            for (ti in order until frameCount) {
                var acc = 0L
                val baseX = ti - order
                var j = 0
                while (j <= order - 4) {
                    acc += reversedCoeffsScratch[j].toLong() * x[baseX + j] +
                        reversedCoeffsScratch[j + 1].toLong() * x[baseX + j + 1] +
                        reversedCoeffsScratch[j + 2].toLong() * x[baseX + j + 2] +
                        reversedCoeffsScratch[j + 3].toLong() * x[baseX + j + 3]
                    j += 4
                }
                while (j < order) {
                    acc += reversedCoeffsScratch[j].toLong() * x[baseX + j]
                    j++
                }
                x[ti] = residuals[baseX] + (acc shr shift)
            }
        } else if (frameCount > 0) {
            residuals.copyInto(x, 0, 0, frameCount)
        }
    }
}

/**
 * Reusable working buffers for [LmsDecoder.lmsDecodeStageWithScratch] to avoid per-block heap allocations.
 *
 * Sized to support up to 64 adaptive filter taps across [maxLength] samples.
 *
 * @param maxLength Maximum number of samples processed in a single LMS decode call.
 * @property weights Adaptive filter tap weights (clamped to `[-8192, 8192]` during decoding).
 * @property history Zero-prefixed ring/sliding sample history of length `64 + maxLength`.
 * @property signs Signum (`-1`, `0`, `+1`) of each corresponding entry in [history].
 */
class LmsScratch(maxLength: Int) {
    val weights = IntArray(64)
    val history = LongArray(64 + maxLength)
    val signs = ByteArray(64 + maxLength)
}

/**
 * Fixed-point sign-sign Least Mean Squares (LMS) adaptive predictor decoders for 7ZLAF residual stages.
 *
 * Tap weights start at zero for each block, predict via `dot(weights, history) >> shift`, and update
 * by `±1` per tap based on `sign(error) * sign(history)` clamped to `[-8192, 8192]`.
 */
object LmsDecoder {
    /**
     * Decodes a single sign-sign LMS stage into a newly allocated array.
     *
     * @param input Input LMS error residuals.
     * @param taps Number of adaptive filter taps (`0..64`).
     * @param shift Arithmetic right-shift scaling factor for the predicted value.
     * @return Reconstructed samples of length `input.size`.
     */
    fun lmsDecodeStage(input: LongArray, taps: Int, shift: Int): LongArray =
        input.copyOf().also { lmsDecodeStageInPlace(it, taps, shift) }

    /**
     * Decodes a single sign-sign LMS stage in place using a freshly allocated [LmsScratch].
     *
     * @param input In/out array holding LMS residuals on entry and reconstructed samples on exit.
     * @param taps Number of adaptive filter taps (`0..64`).
     * @param shift Arithmetic right-shift scaling factor for the predicted value.
     */
    fun lmsDecodeStageInPlace(input: LongArray, taps: Int, shift: Int) {
        val scratch = LmsScratch(input.size)
        lmsDecodeStageWithScratch(input, input.size, taps, shift, scratch)
    }

    /**
     * Zero-allocation, 4x-unrolled in-place sign-sign LMS decoding stage.
     *
     * @param input In/out buffer holding residuals in `0 until length`, overwritten with decoded samples.
     * @param length Number of samples to decode (`<= scratch.history.size - taps`).
     * @param taps Number of adaptive filter taps (`<= 64`).
     * @param shift Arithmetic right-shift scaling factor for the predicted value.
     * @param scratch Reusable scratch buffers; their prefix `0 until taps` is zeroed on entry.
     */
    fun lmsDecodeStageWithScratch(
        input: LongArray,
        length: Int,
        taps: Int,
        shift: Int,
        scratch: LmsScratch,
    ) {
        val weights = scratch.weights
        val history = scratch.history
        val signs = scratch.signs
        weights.fill(0, 0, taps)
        history.fill(0L, 0, taps)
        signs.fill(0, 0, taps)

        for (t in 0 until length) {
            var pred = 0L
            var k = 0
            while (k <= taps - 4) {
                pred += weights[k].toLong() * history[t + k] +
                    weights[k + 1].toLong() * history[t + k + 1] +
                    weights[k + 2].toLong() * history[t + k + 2] +
                    weights[k + 3].toLong() * history[t + k + 3]
                k += 4
            }
            while (k < taps) {
                pred += weights[k].toLong() * history[t + k]
                k++
            }
            val error = input[t]
            val decoded = error + (pred shr shift)
            input[t] = decoded
            if (error > 0L) {
                var u = 0
                while (u <= taps - 4) {
                    val w0 = weights[u] + signs[t + u].toInt()
                    weights[u] = if (w0 > 8192) 8192 else if (w0 < -8192) -8192 else w0
                    val w1 = weights[u + 1] + signs[t + u + 1].toInt()
                    weights[u + 1] = if (w1 > 8192) 8192 else if (w1 < -8192) -8192 else w1
                    val w2 = weights[u + 2] + signs[t + u + 2].toInt()
                    weights[u + 2] = if (w2 > 8192) 8192 else if (w2 < -8192) -8192 else w2
                    val w3 = weights[u + 3] + signs[t + u + 3].toInt()
                    weights[u + 3] = if (w3 > 8192) 8192 else if (w3 < -8192) -8192 else w3
                    u += 4
                }
                while (u < taps) {
                    val updated = weights[u] + signs[t + u].toInt()
                    weights[u] = if (updated > 8192) 8192 else if (updated < -8192) -8192 else updated
                    u++
                }
            } else if (error < 0L) {
                var u = 0
                while (u <= taps - 4) {
                    val w0 = weights[u] - signs[t + u].toInt()
                    weights[u] = if (w0 > 8192) 8192 else if (w0 < -8192) -8192 else w0
                    val w1 = weights[u + 1] - signs[t + u + 1].toInt()
                    weights[u + 1] = if (w1 > 8192) 8192 else if (w1 < -8192) -8192 else w1
                    val w2 = weights[u + 2] - signs[t + u + 2].toInt()
                    weights[u + 2] = if (w2 > 8192) 8192 else if (w2 < -8192) -8192 else w2
                    val w3 = weights[u + 3] - signs[t + u + 3].toInt()
                    weights[u + 3] = if (w3 > 8192) 8192 else if (w3 < -8192) -8192 else w3
                    u += 4
                }
                while (u < taps) {
                    val updated = weights[u] - signs[t + u].toInt()
                    weights[u] = if (updated > 8192) 8192 else if (updated < -8192) -8192 else updated
                    u++
                }
            }
            history[taps + t] = decoded
            signs[taps + t] = if (decoded > 0L) 1 else if (decoded < 0L) -1 else 0
        }
    }

    /**
     * Decodes a multi-column sign-sign LMS stage across a `[frameCount][columns]` residual matrix.
     *
     * Each column maintains independent filter weights, sample history, and sign history.
     *
     * @param input Residual matrix shaped `[frameCount][columns]`.
     * @param taps Number of adaptive filter taps per column.
     * @param shift Arithmetic right-shift scaling factor for the predicted value.
     * @return Reconstructed sample matrix shaped `[frameCount][columns]`, or [input] if empty.
     */
    fun lmsDecodeStage(input: Array<LongArray>, taps: Int, shift: Int): Array<LongArray> {
        val frameCount = input.size
        val columns = input.firstOrNull()?.size ?: 0
        if (frameCount == 0 || columns == 0) return input
        val weights = Array(taps) { LongArray(columns) }
        val history = Array(taps + frameCount) { LongArray(columns) }
        val signs = Array(taps + frameCount) { LongArray(columns) }
        val out = Array(frameCount) { LongArray(columns) }
        for (t in 0 until frameCount) {
            for (c in 0 until columns) {
                var pred = 0L
                for (k in 0 until taps) pred += weights[k][c] * history[t + k][c]
                val e = input[t][c]
                val r = e + (pred shr shift)
                out[t][c] = r
                val sign = if (e > 0) 1L else if (e < 0) -1L else 0L
                if (sign != 0L) {
                    for (k in 0 until taps) {
                        val nw = weights[k][c] + sign * signs[t + k][c]
                        weights[k][c] = nw.coerceIn(-8192, 8192)
                    }
                }
                history[taps + t][c] = r
                signs[taps + t][c] = if (r > 0) 1 else if (r < 0) -1 else 0
            }
        }
        return out
    }
}

/**
 * Inverse stereo channel decorrelation transforms for 7ZLAF legacy (v1–v3) and v4/v5 streams.
 */
object StereoInverse {
    /**
     * Reconstructs interleaved `[frame][2]` `(L, R)` samples from legacy stereo decorrelation modes.
     *
     * Supported [mode] values:
     * - `0` (or unknown): Independent `(L, R)` pass-through.
     * - `1`: Left-Side `(L, L - R) -> (L, R)`.
     * - `2`: Right-Side `(L - R, R) -> (L, R)`.
     * - `3`: Mid-Side `(M, S)` where `R = M - (S >> 1)` and `L = R + S`.
     * - `4`: Q8-scaled L-to-R prediction `R = c1 + ((scale * c0) >> 8)`.
     * - `5`: Q8-scaled R-to-L prediction `L = c0 + ((scale * c1) >> 8)`.
     *
     * @param c0 Decoded primary channel samples.
     * @param c1 Decoded secondary channel samples (same length as [c0]).
     * @param mode Stereo decorrelation mode identifier.
     * @param scale Signed Q8 cross-channel scale factor used by modes `4` and `5`.
     * @return Reconstructed `[c0.size][2]` array with `[i][0] = L` and `[i][1] = R`.
     */
    fun inverseLegacy(c0: LongArray, c1: LongArray, mode: Int, scale: Int = 0): Array<LongArray> {
        val out = Array(c0.size) { LongArray(2) }
        for (i in c0.indices) {
            when (mode) {
                1 -> { out[i][0] = c0[i]; out[i][1] = c0[i] - c1[i] }
                2 -> { out[i][0] = c1[i] + c0[i]; out[i][1] = c1[i] }
                3 -> { val r = c0[i] - (c1[i] shr 1); out[i][0] = r + c1[i]; out[i][1] = r }
                4 -> { out[i][0] = c0[i]; out[i][1] = c1[i] + ((scale.toLong() * c0[i]) shr 8) }
                5 -> { out[i][0] = c0[i] + ((scale.toLong() * c1[i]) shr 8); out[i][1] = c1[i] }
                else -> { out[i][0] = c0[i]; out[i][1] = c1[i] }
            }
        }
        return out
    }

    /**
     * Reconstructs `[frame][2]` `(L, R)` samples for 7ZLAF v4/v5 stereo modes.
     *
     * Supported [mode] values:
     * - `2`: Swapped channels `(R, L) -> (L, R)`.
     * - `3`: Mid-Side `(M, S)` where `R = M - (S >> 1)` and `L = R + S`.
     * - Any other value: Direct `(L, R)` pass-through.
     *
     * @param c0 Decoded channel 0 samples.
     * @param c1 Decoded channel 1 samples (same length as [c0]).
     * @param mode V4/V5 stereo decorrelation mode identifier.
     * @return Reconstructed `[c0.size][2]` array with `[i][0] = L` and `[i][1] = R`.
     */
    fun inverseV45(c0: LongArray, c1: LongArray, mode: Int): Array<LongArray> {
        val out = Array(c0.size) { LongArray(2) }
        for (i in c0.indices) {
            if (mode == 2) {
                out[i][0] = c1[i]
                out[i][1] = c0[i]
            } else if (mode == 3) {
                val r = c0[i] - (c1[i] shr 1)
                out[i][0] = r + c1[i]
                out[i][1] = r
            } else {
                out[i][0] = c0[i]
                out[i][1] = c1[i]
            }
        }
        return out
    }
}
