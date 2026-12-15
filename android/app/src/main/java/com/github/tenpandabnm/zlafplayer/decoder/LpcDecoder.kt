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
}

object LmsDecoder {
    fun lmsDecodeStage(input: LongArray, taps: Int, shift: Int): LongArray =
        input.copyOf().also { lmsDecodeStageInPlace(it, taps, shift) }

    fun lmsDecodeStageInPlace(input: LongArray, taps: Int, shift: Int) {
        val weights = IntArray(taps)
        val history = LongArray(taps + input.size)
        val signs = ByteArray(taps + input.size)
        for (t in input.indices) {
            var pred = 0L
            for (k in 0 until taps) pred += weights[k].toLong() * history[t + k]
            val error = input[t]
            val decoded = error + (pred shr shift)
            input[t] = decoded
            val sign = error.compareTo(0)
            if (sign != 0) {
                for (k in 0 until taps) {
                    val delta = signs[t + k].toInt() * sign
                    val updated = weights[k] + delta
                    weights[k] = when {
                        updated > 8192 -> 8192
                        updated < -8192 -> -8192
                        else -> updated
                    }
                }
            }
            history[taps + t] = decoded
            signs[taps + t] = decoded.compareTo(0).toByte()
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
                for (k in 0 until taps) pred += weights[k][c] * history[taps + t - taps + k][c]
                val e = input[t][c]
                val r = e + (pred shr shift)
                out[t][c] = r
                val sign = if (e > 0) 1L else if (e < 0) -1L else 0L
                if (sign != 0L) {
                    for (k in 0 until taps) {
                        val nw = weights[k][c] + sign * signs[taps + t - taps + k][c]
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
