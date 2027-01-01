package com.github.tenpandabnm.zlafplayer.player

import android.os.Build
import com.github.tenpandabnm.zlafplayer.decoder.HardwareCapabilities
import java.time.LocalTime
import java.time.format.DateTimeFormatter
import java.util.ArrayDeque
import java.util.concurrent.atomic.AtomicInteger

/**
 * In-memory session diagnostics ring buffer and local hardware inventory report,
 * matching desktop 7ZLAF Studio's Settings > Diagnostics and System Info panels.
 */
object StudioDiagnosticsLog {
    private const val MAX_ENTRIES = 120
    private val TIME_FMT = DateTimeFormatter.ofPattern("HH:mm:ss.SSS")
    private val entries = ArrayDeque<String>(MAX_ENTRIES)
    private val seq = AtomicInteger(0)

    /** When `true`, messages logged with `verboseOnly = true` are retained in the ring buffer. */
    @Volatile
    var verbose: Boolean = false

    /**
     * Returns a monotonically increasing sequence number incremented on every [log] append and
     * [clear] call so UI observers can detect buffer mutations without string diffing.
     */
    fun revision(): Int = seq.get()

    /**
     * Appends a timestamped log line to the bounded in-memory ring buffer (thread-safe).
     * Evicts the oldest entry once capacity (`120` entries) is reached.
     *
     * @param tag Short subsystem label rendered in brackets (e.g., `"AudioEngine"`).
     * @param message Human-readable diagnostic message.
     * @param verboseOnly If `true`, the entry is dropped unless [verbose] is enabled.
     */
    fun log(tag: String, message: String, verboseOnly: Boolean = false) {
        if (verboseOnly && !verbose) return
        val stamp = runCatching { LocalTime.now().format(TIME_FMT) }.getOrDefault("--:--:--.---")
        val line = "$stamp [$tag] $message"
        synchronized(entries) {
            if (entries.size >= MAX_ENTRIES) entries.removeFirst()
            entries.addLast(line)
            seq.incrementAndGet()
        }
    }

    /** Clears all buffered diagnostic entries and advances [revision] (thread-safe). */
    fun clear() {
        synchronized(entries) {
            entries.clear()
            seq.incrementAndGet()
        }
    }

    /**
     * Returns a point-in-time newline-joined snapshot of all buffered diagnostic lines in
     * chronological order (thread-safe).
     */
    fun snapshotText(): String = synchronized(entries) {
        entries.joinToString("\n")
    }

    /**
     * Formats a multi-line device, CPU topology, memory, and audio-pipeline summary using
     * [HardwareCapabilities.snapshot].
     *
     * @param dspBypass Whether the bit-exact DSP bypass mode is currently enabled.
     * @param verifyV6Crc Whether v6 container CRC verification is enabled during decoding.
     * @param uiScalePercent Current UI density/scale setting as a percentage.
     * @param oledBlack Whether pure-black OLED theme mode is active.
     * @return Formatted plain-text hardware and pipeline inventory report.
     */
    fun buildHardwareInventoryReport(
        dspBypass: Boolean,
        verifyV6Crc: Boolean,
        uiScalePercent: Int,
        oledBlack: Boolean,
    ): String {
        val hw = HardwareCapabilities.snapshot()
        val mib = 1024L * 1024L
        val abis = Build.SUPPORTED_ABIS?.joinToString(", ").orEmpty().ifBlank { "unknown" }
        val manufacturer = Build.MANUFACTURER.orEmpty().ifBlank { "unknown" }
        val model = Build.MODEL.orEmpty().ifBlank { "unknown" }
        val release = Build.VERSION.RELEASE.orEmpty().ifBlank { "?" }
        return buildString {
            appendLine("Device: $manufacturer $model")
            appendLine("Android: $release (API ${Build.VERSION.SDK_INT}) | ABI: $abis")
            appendLine(
                "CPU: ${hw.usableLogicalCores} cores " +
                    "(${hw.performanceCores}P+${hw.efficiencyCores}E, " +
                    "hetero=${hw.isHeterogeneous}, units=${"%.2f".format(hw.normalizedComputeUnits)})",
            )
            appendLine(
                "JVM Heap: max ${hw.maxJvmHeapBytes / mib} MiB | " +
                    "free ${hw.freeJvmHeapBytes / mib} MiB | " +
                    "safe ${hw.safeWorkingHeapBytes / mib} MiB",
            )
            appendLine(
                "System RAM: total ${hw.totalSystemRamBytes / mib} MiB | " +
                    "avail ${hw.availSystemRamBytes / mib} MiB | " +
                    "prefetch=${hw.canBackgroundPrefetch()}",
            )
            append(
                "Pipeline: dspBypass=$dspBypass | v6Crc=$verifyV6Crc | " +
                    "uiScale=${uiScalePercent}% | oledBlack=$oledBlack",
            )
        }
    }
}
