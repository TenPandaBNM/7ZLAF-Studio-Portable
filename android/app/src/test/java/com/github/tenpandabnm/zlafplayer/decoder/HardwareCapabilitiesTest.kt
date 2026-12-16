package com.github.tenpandabnm.zlafplayer.decoder

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.tukaani.xz.LZMA2Options
import org.tukaani.xz.XZOutputStream
import java.io.ByteArrayOutputStream

class HardwareCapabilitiesTest {
    @Test
    fun parsesLinuxCpuAffinityRangeSpecs() {
        assertArrayEquals(intArrayOf(0), HardwareCapabilities.parseCpuListSpec("0"))
        assertArrayEquals(intArrayOf(0, 1, 2, 3), HardwareCapabilities.parseCpuListSpec("0-3\n"))
        assertArrayEquals(intArrayOf(0, 1, 2, 3, 6, 7), HardwareCapabilities.parseCpuListSpec(" 0-3, 6-7 "))
        assertArrayEquals(intArrayOf(0, 2, 4, 5, 6, 11), HardwareCapabilities.parseCpuListSpec("0,2,4-6,11"))
    }

    @Test
    fun classifiesHomogeneousAndBigLittleTopologiesAcrossArbitraryCoreCounts() {
        // 4-core homogeneous (e.g. 4x Cortex-A53)
        val (quadInfo, quadUnits) = HardwareCapabilities.analyzeCoreScores(
            longArrayOf(1024, 1024, 1024, 1024),
        )
        assertEquals(4, quadInfo.first)
        assertEquals(0, quadInfo.second)
        assertFalse(quadInfo.third)
        assertEquals(4.0, quadUnits, 0.01)

        // 8-core heterogeneous big.LITTLE (e.g. 4x A53 @ 1.9 GHz/446 + 4x A73 @ 2.4 GHz/1024)
        val (octaInfo, octaUnits) = HardwareCapabilities.analyzeCoreScores(
            longArrayOf(446 * 1900L, 446 * 1900L, 446 * 1900L, 446 * 1900L, 1024 * 2400L, 1024 * 2400L, 1024 * 2400L, 1024 * 2400L),
        )
        assertEquals(4, octaInfo.first) // 4 performance cores
        assertEquals(4, octaInfo.second) // 4 efficiency cores
        assertTrue(octaInfo.third)
        assertTrue(octaUnits in 5.2..5.6)

        // 9-core tri-cluster (1 Prime + 3 Big + 5 Little)
        val (nonaInfo, _) = HardwareCapabilities.analyzeCoreScores(
            longArrayOf(300, 300, 300, 300, 300, 750, 750, 750, 1024),
        )
        assertEquals(4, nonaInfo.first) // 1 Prime + 3 Big >= 65% of max
        assertEquals(5, nonaInfo.second)
        assertTrue(nonaInfo.third)
    }

    @Test
    fun scalesWorkersSmoothlyFromSingleCoreToManyCoreAndRespectsHeapBudgets() {
        val singleCore = HardwareSnapshot(
            usableLogicalCores = 1,
            performanceCores = 1,
            efficiencyCores = 0,
            isHeterogeneous = false,
            normalizedComputeUnits = 1.0,
            maxJvmHeapBytes = 128L * 1024 * 1024,
            freeJvmHeapBytes = 96L * 1024 * 1024,
            availSystemRamBytes = 512L * 1024 * 1024,
            totalSystemRamBytes = 2048L * 1024 * 1024,
        )
        assertEquals(1, singleCore.fusedBlockWorkers(200, 512 * 1024L, progressive = true))
        assertEquals(1, singleCore.fusedBlockWorkers(200, 512 * 1024L, progressive = false))

        val quadCoreLowHeap = HardwareSnapshot(
            usableLogicalCores = 4,
            performanceCores = 4,
            efficiencyCores = 0,
            isHeterogeneous = false,
            normalizedComputeUnits = 4.0,
            maxJvmHeapBytes = 128L * 1024 * 1024,
            freeJvmHeapBytes = 90L * 1024 * 1024,
            availSystemRamBytes = 600L * 1024 * 1024,
            totalSystemRamBytes = 2048L * 1024 * 1024,
        )
        // Reserves 1 core during progressive playback -> 3 workers; uses all 4 when synchronous
        assertEquals(3, quadCoreLowHeap.fusedBlockWorkers(200, 512 * 1024L, progressive = true))
        assertEquals(4, quadCoreLowHeap.fusedBlockWorkers(200, 512 * 1024L, progressive = false))
        // V6 8 MiB dictionaries fit in parallel on 4-core 128 MiB heap, whereas 64 MiB Insane dictionary drops to 1
        assertEquals(3, quadCoreLowHeap.xzInflationWorkers(3, longArrayOf(8L * 1024 * 1024, 8L * 1024 * 1024, 8L * 1024 * 1024)))
        assertEquals(1, quadCoreLowHeap.xzInflationWorkers(3, longArrayOf(64L * 1024 * 1024, 64L * 1024 * 1024)))
        assertFalse(quadCoreLowHeap.canBackgroundPrefetch())

        val sixteenThread = HardwareSnapshot(
            usableLogicalCores = 16,
            performanceCores = 16,
            efficiencyCores = 0,
            isHeterogeneous = false,
            normalizedComputeUnits = 16.0,
            maxJvmHeapBytes = 512L * 1024 * 1024,
            freeJvmHeapBytes = 420L * 1024 * 1024,
            availSystemRamBytes = 4096L * 1024 * 1024,
            totalSystemRamBytes = 8192L * 1024 * 1024,
        )
        assertEquals(16, sixteenThread.fusedBlockWorkers(500, 512 * 1024L, progressive = false))
        assertEquals(14, sixteenThread.fusedBlockWorkers(500, 512 * 1024L, progressive = true))
        assertTrue(sixteenThread.canBackgroundPrefetch())
    }

    @Test
    fun peeksExactLzma2DictionaryBytesFromRealXzHeaders() {
        for (dictMb in listOf(4, 8, 32)) {
            val expectedBytes = dictMb.toLong() * 1024L * 1024L
            val opts = LZMA2Options().apply { dictSize = expectedBytes.toInt() }
            val xzBytes = ByteArrayOutputStream().use { baos ->
                XZOutputStream(baos, opts).use { xz ->
                    xz.write(ByteArray(1024) { (it and 0xff).toByte() })
                }
                baos.toByteArray()
            }
            val peeked = HardwareCapabilities.peekXzDictionaryBytes(
                readByte = { xzBytes[it].toInt() and 0xff },
                availableLength = xzBytes.size,
            )
            assertEquals(expectedBytes, peeked)
        }
    }
}
