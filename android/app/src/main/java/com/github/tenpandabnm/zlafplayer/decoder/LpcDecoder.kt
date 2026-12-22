package com.github.tenpandabnm.zlafplayer.decoder

object LpcDecoder {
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
     * Fused in-place V5 LPC + optional padded Cross-Channel FIR kernel matching C++23 fast_decode_v5_all:
     * [x] already holds warm samples in `0 until order`, [residuals] holds `frameCount - order` residuals,
     * and [c0Padded] (when [ctaps] > 0) holds channel 0 padded with `crad` leading and trailing zeros so the
     * inner FIR loop executes with zero bounds-check branches.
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

class LmsScratch(maxLength: Int) {
    val weights = IntArray(64)
    val history = LongArray(64 + maxLength)
    val signs = ByteArray(64 + maxLength)
}

object LmsDecoder {
    fun lmsDecodeStage(input: LongArray, taps: Int, shift: Int): LongArray =
        input.copyOf().also { lmsDecodeStageInPlace(it, taps, shift) }

    fun lmsDecodeStageInPlace(input: LongArray, taps: Int, shift: Int) {
        val scratch = LmsScratch(input.size)
        lmsDecodeStageWithScratch(input, input.size, taps, shift, scratch)
    }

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

object StereoInverse {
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
