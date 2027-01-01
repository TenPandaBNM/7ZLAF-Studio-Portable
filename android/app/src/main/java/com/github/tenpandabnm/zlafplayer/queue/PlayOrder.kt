package com.github.tenpandabnm.zlafplayer.queue

import androidx.media3.common.Player
import kotlin.random.Random

/**
 * Loop behaviour, mapped 1:1 to Media3 [Player] repeat modes.
 *
 * @property repeatMode Corresponding Media3 [Player.RepeatMode] constant.
 */
enum class LoopMode(val repeatMode: Int) {
    /** Stop playback after the last track in the active play order. */
    OFF(Player.REPEAT_MODE_OFF),
    /** Wrap around to the start (or reshuffle when shuffle is active) after the last track. */
    ALL(Player.REPEAT_MODE_ALL),
    /** Repeat the current track indefinitely. */
    ONE(Player.REPEAT_MODE_ONE);

    /**
     * Advances through loop modes in declaration order (`OFF` -> `ALL` -> `ONE` -> `OFF`).
     *
     * @return The next [LoopMode] in the cycle.
     */
    fun next(): LoopMode = entries[(ordinal + 1) % entries.size]

    companion object {
        /**
         * Resolves a Media3 [Player.RepeatMode] integer back to a [LoopMode].
         *
         * @param mode Media3 repeat mode constant.
         * @return Matching [LoopMode], defaulting to [OFF] for unrecognized values.
         */
        fun fromRepeatMode(mode: Int): LoopMode = entries.firstOrNull { it.repeatMode == mode } ?: OFF

        /**
         * Resolves a persisted enum name to a [LoopMode].
         *
         * @param name Serialized [LoopMode.name], or `null`.
         * @return Matching [LoopMode], defaulting to [OFF] when `null` or unknown.
         */
        fun fromName(name: String?): LoopMode = entries.firstOrNull { it.name == name } ?: OFF
    }
}

/**
 * Non-destructive play order. The canonical queue is never reordered; this class only keeps a
 * permutation of canonical indices. When shuffle is enabled the permutation is a Fisher-Yates
 * shuffle with the active item pinned at position 0.
 *
 * @param random Source of randomness used for Fisher-Yates shuffles (injectable for deterministic tests).
 */
class PlayOrder(private val random: Random = Random.Default) {
    /** Whether shuffled playback order is currently active. */
    var shuffled: Boolean = false
        private set
    private var order = IntArray(0)

    /** Snapshot copy of the current permutation of canonical queue indices. */
    val indices: IntArray get() = order.copyOf()

    /**
     * Enables or disables shuffle and rebuilds the permutation for a queue of [size] items.
     *
     * When [enabled] is `true` and [current] is in bounds, [current] is pinned at permutation index `0`.
     *
     * @param enabled `true` to enable shuffle; `false` to restore sequential identity order.
     * @param size Current number of items in the canonical queue.
     * @param current Canonical index of the currently playing item, or `-1` if none.
     */
    fun setShuffle(enabled: Boolean, size: Int, current: Int) {
        shuffled = enabled
        order = if (enabled) shuffledOrder(size, current) else identity(size)
    }

    /**
     * Keeps the permutation valid after the canonical queue was appended to, cleared, or replaced.
     *
     * When shuffled and items were strictly appended, existing order is preserved and only the newly
     * appended indices are Fisher-Yates shuffled and concatenated.
     *
     * @param size Current number of items in the canonical queue.
     * @param current Canonical index of the active item to pin if a full rebuild is required.
     */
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

    /**
     * Updates the play-order permutation in place after removing canonical index [removedIndex].
     *
     * Indices greater than [removedIndex] are decremented by 1; falls back to [sync] if the internal
     * permutation is out of sync with [newSize].
     *
     * @param removedIndex Canonical index that was removed from the queue.
     * @param newSize Canonical queue size after removal.
     */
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

    /**
     * Remaps the play-order permutation after moving a canonical queue item from [fromIndex] to [toIndex].
     *
     * Preserves relative play order while adjusting affected canonical index references.
     *
     * @param fromIndex Original canonical index of the moved item.
     * @param toIndex Destination canonical index of the moved item.
     * @param size Current canonical queue size.
     */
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

    /**
     * Returns the next canonical index for automatic or manual advance.
     *
     * When wrapping around at the end of a shuffled pass (`wrap == true`), generates a fresh full
     * shuffle and avoids repeating [current] immediately when the queue has more than one item.
     *
     * @param current Canonical index of the currently playing item.
     * @param wrap `true` to wrap to the start (or reshuffle) at the end of the order.
     * @return Next canonical index, or `null` if the order is empty or at the end with [wrap] `false`.
     */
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

    /**
     * Returns the upcoming canonical index without mutating shuffle state (safe for prefetching).
     *
     * Returns `null` at the wrap boundary when [shuffled] is `true`, because the next shuffled pass
     * has not been generated yet.
     *
     * @param current Canonical index of the currently playing item.
     * @param wrap `true` if sequential wrap-around should report `order[0]`.
     * @return Next canonical index if deterministically known, or `null`.
     */
    fun peekNext(current: Int, wrap: Boolean): Int? {
        if (order.isEmpty()) return null
        val position = order.indexOf(current)
        if (position < 0) return order[0]
        if (position + 1 < order.size) return order[position + 1]
        return if (wrap && !shuffled) order[0] else null
    }

    /**
     * Returns the previous canonical index in the current play order.
     *
     * @param current Canonical index of the currently playing item.
     * @param wrap `true` to wrap from position `0` to the last item in the order.
     * @return Previous canonical index, or `null` if the order is empty or at position `0` with [wrap] `false`.
     */
    fun previous(current: Int, wrap: Boolean): Int? {
        if (order.isEmpty()) return null
        val position = order.indexOf(current)
        if (position < 0) return order[0]
        if (position > 0) return order[position - 1]
        return if (wrap) order[order.size - 1] else null
    }

    /** Builds a shuffled permutation of `0 until size`, pinning [current] at index `0` when valid. */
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

    /** Returns `true` iff [values] contains every integer in `0 until values.size` exactly once. */
    private fun isPermutation(values: IntArray): Boolean {
        val seen = BooleanArray(values.size)
        for (v in values) {
            if (v !in values.indices || seen[v]) return false
            seen[v] = true
        }
        return true
    }
}
