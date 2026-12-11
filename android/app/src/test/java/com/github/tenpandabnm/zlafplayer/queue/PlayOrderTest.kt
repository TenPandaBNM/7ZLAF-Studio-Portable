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
}