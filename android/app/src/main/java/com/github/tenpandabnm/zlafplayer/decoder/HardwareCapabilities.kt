package com.github.tenpandabnm.zlafplayer.decoder

import java.io.File
import kotlin.math.roundToInt

/**
 * Point-in-time snapshot of CPU topology and live JVM + OS memory headroom used to size decoder
 * worker pools, in-memory buffers, and progressive prebuffers.
 *
 * Produced by [HardwareCapabilities.snapshot] after inspecting Linux/Android cpuset affinity
 * (`/proc/self/status` `Cpus_allowed_list`), online CPU mask (`/sys/devices/system/cpu/online`),
 * per-core EAS capacity (`cpu_capacity`), max clock frequency (`cpufreq/cpuinfo_max_freq`),
 * ART JVM heap limits, and kernel `MemAvailable` (`/proc/meminfo`).
 *
 * @property usableLogicalCores Number of online logical CPUs permitted by process affinity (`>= 1`).
 * @property performanceCores Count of top-tier (Prime/Big/P) logical cores (`>= 1`).
 * @property efficiencyCores Count of lower-tier (LITTLE/E) logical cores (`>= 0`).
 * @property isHeterogeneous `true` if the fastest core scores at least 1.35x the slowest core.
 * @property normalizedComputeUnits Sum of each core's performance relative to the fastest core (`>= 0.5`).
 * @property maxJvmHeapBytes Maximum JVM/ART heap size in bytes (`Runtime.maxMemory()`).
 * @property freeJvmHeapBytes Estimated remaining JVM heap before OOM in bytes.
 * @property availSystemRamBytes Kernel `MemAvailable` (or `MemFree + Buffers + Cached`) in bytes, or `0` if unreadable.
 * @property totalSystemRamBytes Kernel `MemTotal` in bytes, or `0` if unreadable.
 */
data class HardwareSnapshot(
    val usableLogicalCores: Int,
    val performanceCores: Int,
    val efficiencyCores: Int,
    val isHeterogeneous: Boolean,
    val normalizedComputeUnits: Double,
    val maxJvmHeapBytes: Long,
    val freeJvmHeapBytes: Long,
    val availSystemRamBytes: Long,
    val totalSystemRamBytes: Long,
) {
    /**
     * Safe working heap budget leaving >= 25% (or >= 24 MiB) headroom for UI, AudioTrack, and GC.
     */
    val safeWorkingHeapBytes: Long
        get() {
            val reserve = maxOf(24L * 1024L * 1024L, maxJvmHeapBytes / 4L)
            return (freeJvmHeapBytes - reserve / 2L)
                .coerceAtMost((maxJvmHeapBytes - reserve).coerceAtLeast(8L * 1024L * 1024L))
                .coerceAtLeast(8L * 1024L * 1024L)
        }

    /**
     * Maximum uncompressed Rice blob bytes safe to hold directly in a transient JVM [ByteArray]
     * (avoiding flash write + mmap page faults) after accounting for active LZMA2 dictionary memory.
     * Automatically returns 0 or small caps on 128 MiB low-heap devices so large Hi-Res blobs spill cleanly to disk.
     */
    fun inMemoryBlobAllowanceBytes(activeXzDictBytes: Long): Long {
        val afterDict = (safeWorkingHeapBytes - activeXzDictBytes - 8L * 1024L * 1024L).coerceAtLeast(0L)
        val byHeap = afterDict / 2L
        val bySys = if (availSystemRamBytes > 0L) availSystemRamBytes / 10L else Long.MAX_VALUE
        return minOf(byHeap, bySys, 64L * 1024L * 1024L).coerceAtLeast(0L)
    }

    /**
     * Conservative residue-buffer RAM allowance to avoid writing/reading 40–90 MB `zlaf-res-*.tmp`
     * files on devices with ample JVM heap and OS RAM headroom. Returns 0 on low-heap devices.
     */
    fun inMemoryResidueAllowanceBytes(activeXzDictBytes: Long): Long {
        if (maxJvmHeapBytes <= 256L * 1024L * 1024L || freeJvmHeapBytes < 160L * 1024L * 1024L) {
            return 0L
        }
        val afterDict = (safeWorkingHeapBytes - activeXzDictBytes - 32L * 1024L * 1024L).coerceAtLeast(0L)
        val byHeap = afterDict / 3L
        val bySys = if (availSystemRamBytes > 0L) availSystemRamBytes / 12L else Long.MAX_VALUE
        return minOf(byHeap, bySys, 48L * 1024L * 1024L).coerceAtLeast(0L)
    }

    /**
     * Computes concurrent LZMA2 decompression workers for [streamCount] streams given each stream's
     * dictionary byte requirement ([dictBytesList]), bounded by both usable logical cores and live
     * JVM + system RAM headroom.
     */
    fun xzInflationWorkers(streamCount: Int, dictBytesList: LongArray): Int {
        if (streamCount <= 1 || usableLogicalCores <= 1) return 1
        val worstDict = dictBytesList.maxOrNull()?.coerceAtLeast(1L * 1024L * 1024L) ?: (16L * 1024L * 1024L)
        // Account for XZInputStream dictionary + 256 KiB I/O buffers + safety factor.
        val perStreamCost = worstDict + (2L * 1024L * 1024L)
        val byJvmHeap = (safeWorkingHeapBytes / perStreamCost).toInt().coerceAtLeast(1)
        val bySysRam = if (availSystemRamBytes > 0L) {
            ((availSystemRamBytes / 3L) / perStreamCost).toInt().coerceAtLeast(1)
        } else {
            Int.MAX_VALUE
        }
        return minOf(streamCount, usableLogicalCores, byJvmHeap, bySysRam).coerceAtLeast(1)
    }

    /**
     * Computes parallel worker threads and dynamic work-stealing tile count for Rice + LEB128 unpacking.
     * Dynamic tiling (`workers * tilesPerWorker`) ensures fast Prime/Big cores naturally consume more
     * tiles than slower LITTLE/efficiency cores without straggler stalls on heterogeneous SoCs.
     */
    fun riceUnpackPlan(totalPartitions: Int): Pair<Int, Int> {
        if (totalPartitions <= 0) return 1 to 1
        val minPartsPerTile = 64
        val maxWorkersByWork = ((totalPartitions + minPartsPerTile - 1) / minPartsPerTile).coerceAtLeast(1)
        // Each Rice worker holds 3 x 64 KiB ByteSourceWindows + 32 KiB flush buffer (~256 KiB).
        val perWorkerBytes = 384L * 1024L
        val maxWorkersByHeap = (safeWorkingHeapBytes / perWorkerBytes).toInt().coerceAtLeast(1)
        val workers = minOf(usableLogicalCores, maxWorkersByWork, maxWorkersByHeap).coerceAtLeast(1)
        if (workers == 1) return 1 to 1
        val tilesMultiplier = if (isHeterogeneous) 8 else 4
        val tiles = minOf(maxWorkersByWork, workers * tilesMultiplier).coerceAtLeast(workers)
        return workers to tiles
    }

    /**
     * Computes worker thread count for fused LMS + LPC + Cross-FIR + Stereo + PCM reconstruction
     * across ANY core count (1..N), factoring per-worker workspace footprint and reserving audio/UI
     * cores when running progressively alongside active playback.
     */
    fun fusedBlockWorkers(
        numBatches: Int,
        perWorkerWorkspaceBytes: Long,
        progressive: Boolean,
    ): Int {
        if (numBatches <= 1 || usableLogicalCores <= 1) return 1
        val safePerWorker = perWorkerWorkspaceBytes.coerceAtLeast(256L * 1024L)
        val byJvmHeap = (safeWorkingHeapBytes / (safePerWorker * 2L)).toInt().coerceAtLeast(1)
        val bySysRam = if (availSystemRamBytes > 0L) {
            ((availSystemRamBytes / 4L) / safePerWorker).toInt().coerceAtLeast(1)
        } else {
            Int.MAX_VALUE
        }
        val cpuBudget = if (!progressive) {
            // Synchronous decode (no active AudioTrack competing): use all usable hardware threads.
            usableLogicalCores
        } else {
            // Progressive background decode alongside ZlafUrgentAudio + AudioFlinger + Compose UI:
            // reserve audio/UI headroom smoothly across 2, 3, 4, 6, 8, 10, 12, 16, 32+ cores.
            val reserved = when {
                usableLogicalCores <= 2 -> 1
                usableLogicalCores <= 5 -> 1
                isHeterogeneous && efficiencyCores >= 2 -> maxOf(2, usableLogicalCores / 5)
                else -> maxOf(2, usableLogicalCores / 6)
            }
            (usableLogicalCores - reserved).coerceAtLeast(1)
        }
        return minOf(numBatches, cpuBudget, byJvmHeap, bySysRam).coerceAtLeast(1)
    }

    /**
     * Nice delta above THREAD_PRIORITY_DEFAULT for progressive background decode workers:
     * keeps threads inside Android's foreground app cgroup (< THREAD_PRIORITY_BACKGROUND = 10)
     * while guaranteeing ZlafUrgentAudio (-19) and UI/RenderThread (0/-4) preempt immediately,
     * with a gentler +6 delta on 1-2 core devices.
     */
    fun progressiveNiceDelta(): Int = if (usableLogicalCores <= 2) 6 else 4

    /**
     * Continuous compute-aware initial prebuffer target (in frames) before starting AudioTrack
     * during progressive decoding: scales smoothly from 2.0 s on 1-2 core devices, ~1.4 s on
     * 4-core devices, down to 0.85 s on high-core-count devices.
     */
    fun progressivePrebufferFrames(sampleRate: Int, minBatchFrames: Int, totalFrames: Int): Int {
        if (sampleRate <= 0 || totalFrames <= 0) return 0
        val seconds = when {
            normalizedComputeUnits >= 7.0 -> 0.85
            normalizedComputeUnits >= 3.0 -> {
                // Smooth linear interpolation: 3.0 units -> 1.45 s, 7.0 units -> 0.85 s
                1.45 - ((normalizedComputeUnits - 3.0) / 4.0) * 0.60
            }
            normalizedComputeUnits >= 1.5 -> 1.75
            else -> 2.0
        }
        val target = (sampleRate.toDouble() * seconds).roundToInt()
        return minOf(totalFrames, maxOf(target, minBatchFrames))
    }

    /**
     * Allows background next-track prefetch only when hardware has ample spare cores, ART heap, and OS RAM.
     */
    fun canBackgroundPrefetch(): Boolean {
        if (usableLogicalCores < 6 || normalizedComputeUnits < 4.5) return false
        if (maxJvmHeapBytes <= 256L * 1024L * 1024L) return false
        if (freeJvmHeapBytes < 160L * 1024L * 1024L) return false
        if (availSystemRamBytes in 1L until (768L * 1024L * 1024L)) return false
        return true
    }
}

/**
 * Runtime hardware topology and memory telemetry detector for Android and JVM hosts.
 *
 * Caches sysfs/procfs CPU topology probes for 5 seconds while sampling JVM heap and
 * `/proc/meminfo` live on each [snapshot] call.
 */
object HardwareCapabilities {
    private const val TOPOLOGY_CACHE_TTL_MS = 5_000L

    private data class CpuTopology(
        val usableLogicalCores: Int,
        val performanceCores: Int,
        val efficiencyCores: Int,
        val isHeterogeneous: Boolean,
        val normalizedComputeUnits: Double,
    )

    @Volatile
    private var cachedTopology: Pair<Long, CpuTopology>? = null

    /**
     * Captures a [HardwareSnapshot] combining cached CPU topology with live JVM heap and
     * Linux `/proc/meminfo` memory availability.
     */
    fun snapshot(): HardwareSnapshot {
        val topo = readTopologyCached()
        val rt = Runtime.getRuntime()
        val rawMax = rt.maxMemory()
        val maxJvm = if (rawMax > 0L && rawMax < Long.MAX_VALUE) rawMax else (512L * 1024L * 1024L)
        val usedJvm = (rt.totalMemory() - rt.freeMemory()).coerceAtLeast(0L)
        val freeJvm = (maxJvm - usedJvm).coerceAtLeast(8L * 1024L * 1024L)
        val (availSys, totalSys) = readLinuxMemInfo()
        return HardwareSnapshot(
            usableLogicalCores = topo.usableLogicalCores,
            performanceCores = topo.performanceCores,
            efficiencyCores = topo.efficiencyCores,
            isHeterogeneous = topo.isHeterogeneous,
            normalizedComputeUnits = topo.normalizedComputeUnits,
            maxJvmHeapBytes = maxJvm,
            freeJvmHeapBytes = freeJvm,
            availSystemRamBytes = availSys,
            totalSystemRamBytes = totalSys,
        )
    }

    /**
     * Parses a Linux kernel CPU list specification (e.g. `"0-3,6,7"`) into a sorted, deduplicated
     * array of CPU IDs in `0..1023`. Returns an empty array if [spec] is null or blank.
     */
    internal fun parseCpuListSpec(spec: String?): IntArray {
        if (spec.isNullOrBlank()) return IntArray(0)
        val result = sortedSetOf<Int>()
        for (token in spec.trim().split(',')) {
            val part = token.trim()
            if (part.isEmpty()) continue
            val dash = part.indexOf('-')
            if (dash < 0) {
                part.toIntOrNull()?.takeIf { it in 0..1023 }?.let(result::add)
            } else {
                val lo = part.substring(0, dash).trim().toIntOrNull()
                val hi = part.substring(dash + 1).trim().toIntOrNull()
                if (lo != null && hi != null && lo in 0..1023 && hi in lo..1023) {
                    for (cpu in lo..hi) result.add(cpu)
                }
            }
        }
        return result.toIntArray()
    }

    /**
     * Classifies per-core relative performance [scores] into homogeneous vs heterogeneous tiers.
     *
     * Marks the topology heterogeneous when `maxScore >= 1.35 * minScore` across multiple cores,
     * counting cores at `>= 65%` of `maxScore` as performance cores and summing normalized core
     * weights (clamped to `[0.2, 1.0]`).
     *
     * @return `Triple(performanceCores, efficiencyCores, isHeterogeneous) to normalizedComputeUnits`.
     */
    internal fun analyzeCoreScores(scores: LongArray): Pair<Triple<Int, Int, Boolean>, Double> {
        if (scores.isEmpty()) return Triple(1, 0, false) to 1.0
        val count = scores.size
        var maxScore = 0L
        var minScore = Long.MAX_VALUE
        for (s in scores) {
            val clean = s.coerceAtLeast(1L)
            if (clean > maxScore) maxScore = clean
            if (clean < minScore) minScore = clean
        }
        if (maxScore <= 0L) return Triple(count, 0, false) to count.toDouble()
        val heterogeneous = count > 1 && maxScore * 100L >= minScore * 135L
        var perf = 0
        var units = 0.0
        for (s in scores) {
            val clean = s.coerceAtLeast(1L)
            if (!heterogeneous || clean * 100L >= maxScore * 65L) {
                perf++
            }
            units += (clean.toDouble() / maxScore.toDouble()).coerceIn(0.2, 1.0)
        }
        val eff = (count - perf).coerceAtLeast(0)
        return Triple(perf.coerceAtLeast(1), eff, heterogeneous) to units.coerceAtLeast(0.5)
    }

    /**
     * Peeks the actual LZMA2 dictionary size in bytes from an `.xz` stream header (12 bytes, magic
     * `FD 37 7A 58 5A 00`) plus its first block header (filter ID `0x21`, 1-byte encoded dictionary
     * property) without decompressing any payload.
     *
     * @param readByte Random-access unsigned byte reader (`0..255`) for offsets in `0 until availableLength`.
     * @param availableLength Total readable prefix length in bytes.
     * @param fallbackBytes Value returned when the stream is not XZ or uses an unreadable/non-LZMA2 header.
     * @param capBytes Upper clamp on the reported dictionary size in bytes.
     * @return Estimated LZMA2 dictionary size in bytes (`4096..capBytes`), or `64 KiB` for tiny/empty streams.
     */
    internal fun peekXzDictionaryBytes(
        readByte: (Int) -> Int,
        availableLength: Int,
        fallbackBytes: Long = 16L * 1024L * 1024L,
        capBytes: Long = 64L * 1024L * 1024L,
    ): Long {
        if (availableLength < 20) return 64L * 1024L
        // Verify 6-byte XZ magic: FD 37 7A 58 5A 00
        if (readByte(0) != 0xFD || readByte(1) != 0x37 || readByte(2) != 0x7A ||
            readByte(3) != 0x58 || readByte(4) != 0x5A || readByte(5) != 0x00
        ) {
            return fallbackBytes
        }
        val encodedHdrSize = readByte(12)
        if (encodedHdrSize == 0) return 64L * 1024L // Empty stream (index immediately follows)
        val blockHdrBytes = (encodedHdrSize + 1) * 4
        if (12 + blockHdrBytes > availableLength) return fallbackBytes
        val blockFlags = readByte(13)
        val numFilters = (blockFlags and 0x03) + 1
        if (numFilters !in 1..4) return fallbackBytes
        var pos = 14
        val hdrEnd = 12 + blockHdrBytes - 4 // exclude 4-byte block header CRC32

        fun skipMultibyteInt(): Boolean {
            var bytes = 0
            while (pos < hdrEnd) {
                val b = readByte(pos++)
                bytes++
                if ((b and 0x80) == 0) return true
                if (bytes >= 9) return false
            }
            return false
        }

        fun readMultibyteInt(): Long {
            var value = 0L
            var shift = 0
            var bytes = 0
            while (pos < hdrEnd) {
                val b = readByte(pos++)
                value = value or ((b.toLong() and 0x7FL) shl shift)
                if ((b and 0x80) == 0) return value
                shift += 7
                bytes++
                if (bytes >= 9) return -1L
            }
            return -1L
        }

        if ((blockFlags and 0x40) != 0 && !skipMultibyteInt()) return fallbackBytes
        if ((blockFlags and 0x80) != 0 && !skipMultibyteInt()) return fallbackBytes

        var maxDict = 0L
        for (f in 0 until numFilters) {
            val filterId = readMultibyteInt()
            val propsSize = readMultibyteInt()
            if (filterId < 0L || propsSize < 0L || pos + propsSize > hdrEnd) return fallbackBytes
            if (filterId == 0x21L && propsSize == 1L) {
                val props = readByte(pos)
                val dict = when {
                    props > 40 -> fallbackBytes
                    props == 40 -> capBytes
                    else -> ((2L or (props.toLong() and 1L)) shl (props / 2 + 11))
                }
                if (dict > maxDict) maxDict = dict
            }
            pos += propsSize.toInt()
        }
        return if (maxDict > 0L) maxDict.coerceIn(4096L, capBytes) else fallbackBytes
    }

    private fun readTopologyCached(): CpuTopology {
        val now = System.currentTimeMillis()
        cachedTopology?.let { (ts, topo) ->
            if (now - ts in 0L..TOPOLOGY_CACHE_TTL_MS) return topo
        }
        val detected = detectCpuTopology()
        cachedTopology = now to detected
        return detected
    }

    /**
     * Probes usable logical CPU IDs by intersecting `/proc/self/status` `Cpus_allowed_list` with
     * `/sys/devices/system/cpu/online`, falling back to `Runtime.availableProcessors()`.
     */
    private fun detectCpuTopology(): CpuTopology {
        val fallbackCount = Runtime.getRuntime().availableProcessors().coerceAtLeast(1)
        val allowed = runCatching { readProcAllowedCpus() }.getOrNull() ?: IntArray(0)
        val online = runCatching {
            val file = File("/sys/devices/system/cpu/online")
            if (file.canRead()) parseCpuListSpec(file.readText()) else IntArray(0)
        }.getOrNull() ?: IntArray(0)

        val usableIds: IntArray = when {
            allowed.isNotEmpty() && online.isNotEmpty() -> {
                val onlineSet = online.toHashSet()
                val inter = allowed.filter { it in onlineSet }.toIntArray()
                if (inter.isNotEmpty()) inter else online
            }
            allowed.isNotEmpty() -> allowed
            online.isNotEmpty() -> online
            else -> IntArray(fallbackCount) { it }
        }

        val count = usableIds.size.coerceAtLeast(1)
        val scores = LongArray(count) { idx ->
            val cpuId = usableIds.getOrElse(idx) { idx }
            readCorePerformanceScore(cpuId)
        }
        val (triple, units) = analyzeCoreScores(scores)
        return CpuTopology(
            usableLogicalCores = count,
            performanceCores = triple.first,
            efficiencyCores = triple.second,
            isHeterogeneous = triple.third,
            normalizedComputeUnits = units,
        )
    }

    private fun readProcAllowedCpus(): IntArray {
        val status = File("/proc/self/status")
        if (!status.canRead()) return IntArray(0)
        status.useLines { lines ->
            for (line in lines) {
                if (line.startsWith("Cpus_allowed_list:")) {
                    return parseCpuListSpec(line.substringAfter(':'))
                }
            }
        }
        return IntArray(0)
    }

    /**
     * Estimates a single core's relative performance score from sysfs `cpu_capacity` and
     * `cpufreq/cpuinfo_max_freq`, defaulting to a uniform baseline (`1_024_000L`) when inaccessible.
     */
    private fun readCorePerformanceScore(cpuId: Int): Long {
        val cap = runCatching {
            val f = File("/sys/devices/system/cpu/cpu$cpuId/cpu_capacity")
            if (f.canRead()) f.readText().trim().toLongOrNull() else null
        }.getOrNull()?.takeIf { it > 0L }

        val maxFreqKhz = runCatching {
            val f = File("/sys/devices/system/cpu/cpu$cpuId/cpufreq/cpuinfo_max_freq")
            if (f.canRead()) f.readText().trim().toLongOrNull() else null
        }.getOrNull()?.takeIf { it > 0L }

        return when {
            cap != null && maxFreqKhz != null -> cap * (maxFreqKhz / 1000L).coerceAtLeast(1L)
            cap != null -> cap * 1000L
            maxFreqKhz != null -> maxFreqKhz
            else -> 1_024_000L
        }
    }

    /**
     * Reads `(availableBytes, totalBytes)` from `/proc/meminfo`, preferring `MemAvailable` and
     * falling back to `MemFree + Buffers + Cached` (or `0L to 0L` if unreadable).
     */
    private fun readLinuxMemInfo(): Pair<Long, Long> {
        return runCatching {
            val meminfo = File("/proc/meminfo")
            if (!meminfo.canRead()) return 0L to 0L
            var availKb = 0L
            var totalKb = 0L
            var freePlusCachedKb = 0L
            meminfo.useLines { lines ->
                for (line in lines) {
                    when {
                        line.startsWith("MemTotal:") -> {
                            totalKb = extractMemInfoKb(line)
                        }
                        line.startsWith("MemAvailable:") -> {
                            availKb = extractMemInfoKb(line)
                        }
                        line.startsWith("MemFree:") || line.startsWith("Buffers:") || line.startsWith("Cached:") -> {
                            freePlusCachedKb += extractMemInfoKb(line)
                        }
                    }
                    if (totalKb > 0L && availKb > 0L) break
                }
            }
            val effectiveAvail = if (availKb > 0L) availKb else freePlusCachedKb
            (effectiveAvail * 1024L) to (totalKb * 1024L)
        }.getOrDefault(0L to 0L)
    }

    private fun extractMemInfoKb(line: String): Long {
        var i = line.indexOf(':') + 1
        while (i < line.length && line[i] <= ' ') i++
        val start = i
        while (i < line.length && line[i] in '0'..'9') i++
        return if (i > start) line.substring(start, i).toLongOrNull() ?: 0L else 0L
    }
}
