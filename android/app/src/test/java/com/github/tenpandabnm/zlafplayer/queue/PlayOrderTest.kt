package com.github.tenpandabnm.zlafplayer.queue

import kotlin.random.Random
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class PlayOrderTest {
    @Test
    fun shufflePinsCurrentTrackAtFront() {
        val order = PlayOrder(Random(42))
        order.setShuffle(true, 6, 3)
        assertEquals(3, order.indices[0])
        assertTrue(order.indices.toSet() == (0 until 6).toSet())
    }

    @Test
    fun linearNextStopsAtEndWhenNotWrapping() {
        val order = PlayOrder()
        order.setShuffle(false, 3, 1)
        assertEquals(2, order.next(1, wrap = false))
        assertNull(order.next(2, wrap = false))
    }

    @Test
    fun disablingShuffleRestoresCanonicalOrder() {
        val order = PlayOrder(Random(1))
        order.setShuffle(true, 5, 2)
        val shuffledFirst = order.indices[0]
        order.setShuffle(false, 5, shuffledFirst)
        assertEquals(intArrayOf(0, 1, 2, 3, 4).toList(), order.indices.toList())
    }

    @Test
    fun peekNextDoesNotReshuffleAtQueueEnd() {
        val order = PlayOrder(Random(7))
        order.setShuffle(true, 4, 0)
        val before = order.indices.copyOf()
        assertNull(order.peekNext(3, wrap = false))
        assertTrue(before.contentEquals(order.indices))
        assertNotEquals(before[0], order.next(3, wrap = true))
    }

    @Test
    fun onItemRemovedUpdatesLinearAndShuffledPermutations() {
        val linear = PlayOrder()
        linear.setShuffle(false, 5, 2)
        linear.onItemRemoved(1, 4)
        assertEquals(listOf(0, 1, 2, 3), linear.indices.toList())
        linear.onItemRemoved(3, 3)
        assertEquals(listOf(0, 1, 2), linear.indices.toList())
        linear.onItemRemoved(0, 0)
        assertTrue(linear.indices.isEmpty())

        val shuffled = PlayOrder(Random(123))
        shuffled.setShuffle(true, 5, 3)
        val before = shuffled.indices.toList()
        val expected = before.filter { it != 2 }.map { if (it > 2) it - 1 else it }
        shuffled.onItemRemoved(2, 4)
        assertEquals(expected, shuffled.indices.toList())
        assertEquals((0 until 4).toSet(), shuffled.indices.toSet())
    }

    @Test
    fun onItemMovedRemapsIndicesAndPreservesPermutation() {
        val linear = PlayOrder()
        linear.setShuffle(false, 4, 0)
        linear.onItemMoved(0, 3, 4)
        assertEquals(listOf(3, 0, 1, 2), linear.indices.toList())
        assertEquals((0 until 4).toSet(), linear.indices.toSet())

        val shuffled = PlayOrder(Random(99))
        shuffled.setShuffle(true, 5, 1)
        val before = shuffled.indices.toList()
        shuffled.onItemMoved(4, 1, 5)
        val expected = before.map { v ->
            when {
                v == 4 -> 1
                v in 1 until 4 -> v + 1
                else -> v
            }
        }
        assertEquals(expected, shuffled.indices.toList())
        assertEquals((0 until 5).toSet(), shuffled.indices.toSet())
    }
}