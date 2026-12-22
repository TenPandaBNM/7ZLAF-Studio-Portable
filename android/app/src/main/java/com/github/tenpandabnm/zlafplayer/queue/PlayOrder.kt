package com.github.tenpandabnm.zlafplayer.queue

import androidx.media3.common.Player
import kotlin.random.Random

/** Loop behaviour, mapped 1:1 to Media3 repeat modes. */
enum class LoopMode(val repeatMode: Int) {
    OFF(Player.REPEAT_MODE_OFF),
    ALL(Player.REPEAT_MODE_ALL),
    ONE(Player.REPEAT_MODE_ONE);

    fun next(): LoopMode = entries[(ordinal + 1) % entries.size]

    companion object {
        fun fromRepeatMode(mode: Int): LoopMode = entries.firstOrNull { it.repeatMode == mode } ?: OFF
        fun fromName(name: String?): LoopMode = entries.firstOrNull { it.name == name } ?: OFF
    }
}

/**
 * Non-destructive play order. The canonical queue is never reordered; this class only keeps a
 * permutation of canonical indices. When shuffle is enabled the permutation is a Fisher-Yates
 * shuffle with the active item pinned at position 0.
 */
class PlayOrder(private val random: Random = Random.Default) {
    var shuffled: Boolean = false
        private set
    private var order = IntArray(0)

    /** Snapshot of the current permutation (canonical indices). */
    val indices: IntArray get() = order.copyOf()

    fun setShuffle(enabled: Boolean, size: Int, current: Int) {
        shuffled = enabled
        order = if (enabled) shuffledOrder(size, current) else identity(size)
    }

    /** Keeps the permutation valid after the canonical queue was appended to, cleared or replaced. */
    fun sync(size: Int, current: Int) {
        if (order.size == size && isPermutation(order)) return
        if (!shuffled) {
            order = identity(size)
            return
        }
        if (size > order.size && isPermutation(order)) {
            val added = IntArray(size - order.size) { order.size + it }
            fisherYates(added, 0)
            order += added
        } else {
            order = shuffledOrder(size, current)
        }
    }

    /** Updates the play-order permutation in place after removing canonical index [removedIndex]. */
    fun onItemRemoved(removedIndex: Int, newSize: Int) {
        if (newSize <= 0) {
            order = IntArray(0)
            return
        }
        val filtered = IntArray(newSize)
        var out = 0
        for (idx in order) {
            if (idx == removedIndex) continue
            if (out >= newSize) {
                sync(newSize, -1)
                return
            }
            filtered[out++] = if (idx > removedIndex) idx - 1 else idx
        }
        if (out == newSize && isPermutation(filtered)) {
            order = filtered
        } else {
            sync(newSize, -1)
        }
    }

    /** Remaps the play-order permutation after moving a canonical queue item from [fromIndex] to [toIndex]. */
    fun onItemMoved(fromIndex: Int, toIndex: Int, size: Int) {
        if (size <= 0) {
            order = IntArray(0)
            return
        }
        if (fromIndex !in 0 until size || toIndex !in 0 until size || fromIndex == toIndex) return
        if (order.size != size || !isPermutation(order)) {
            sync(size, toIndex)
            return
        }
        for (i in order.indices) {
            val v = order[i]
            order[i] = when {
                v == fromIndex -> toIndex
                fromIndex < toIndex && v in (fromIndex + 1)..toIndex -> v - 1
                toIndex < fromIndex && v in toIndex until fromIndex -> v + 1
                else -> v
            }
        }
    }

    /** Next canonical index for automatic advance, or null at the end of the queue when [wrap] is false. */
    fun next(current: Int, wrap: Boolean): Int? {
        if (order.isEmpty()) return null
        val position = order.indexOf(current)
        if (position < 0) return order[0]
        if (position + 1 < order.size) return order[position + 1]
        if (!wrap) return null
        if (shuffled) {
            order = fullShuffle(order.size)
            if (order.size > 1 && order[0] == current) swap(order, 0, 1)
        }
        return order[0]
    }

    /** Like [next] but never mutates state (used for prefetching). */
    fun peekNext(current: Int, wrap: Boolean): Int? {
        if (order.isEmpty()) return null
        val position = order.indexOf(current)
        if (position < 0) return order[0]
        if (position + 1 < order.size) return order[position + 1]
        return if (wrap && !shuffled) order[0] else null
    }

    fun previous(current: Int, wrap: Boolean): Int? {
        if (order.isEmpty()) return null
        val position = order.indexOf(current)
        if (position < 0) return order[0]
        if (position > 0) return order[position - 1]
        return if (wrap) order[order.size - 1] else null
    }

    private fun shuffledOrder(size: Int, current: Int): IntArray {
        val result = identity(size)
        if (current in 0 until size) {
            swap(result, 0, current)
            fisherYates(result, 1)
        } else {
            fisherYates(result, 0)
        }
        return result
    }

    private fun fullShuffle(size: Int): IntArray = identity(size).also { fisherYates(it, 0) }

    /** Unbiased in-place Fisher-Yates over `array[from until size]`. */
    private fun fisherYates(array: IntArray, from: Int) {
        for (i in array.size - 1 downTo from + 1) {
            val j = from + random.nextInt(i - from + 1)
            swap(array, i, j)
        }
    }

    private fun swap(array: IntArray, a: Int, b: Int) {
        val t = array[a]; array[a] = array[b]; array[b] = t
    }

    private fun identity(size: Int) = IntArray(size) { it }

    private fun isPermutation(values: IntArray): Boolean {
        val seen = BooleanArray(values.size)
        for (v in values) {
            if (v !in values.indices || seen[v]) return false
            seen[v] = true
        }
        return true
    }
}
