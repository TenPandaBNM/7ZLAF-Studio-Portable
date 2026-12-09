#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <thread>
#include <vector>

namespace zlaf {

/* Execute fn(index) for index in [0, count) across at most n_threads in-process C++23 worker threads.
 * When n_threads <= 1 or count <= 1 (e.g. V6 - Potato 1 Thread Mode), runs inline on the caller thread
 * with zero OS thread creation overhead.
 */
template <typename Fn>
void parallel_for_items(size_t count, int32_t n_threads, Fn &&fn) {
    if (count == 0) return;
    int32_t workers = std::max<int32_t>(1, n_threads);
    if (static_cast<size_t>(workers) > count) {
        workers = static_cast<int32_t>(count);
    }
    if (workers <= 1) {
        for (size_t i = 0; i < count; ++i) {
            fn(i);
        }
        return;
    }

    std::atomic<size_t> next_idx{0};
    std::vector<std::jthread> pool;
    pool.reserve(static_cast<size_t>(workers - 1));
    for (int32_t w = 0; w < workers - 1; ++w) {
        pool.emplace_back([&]() {
            for (;;) {
                size_t i = next_idx.fetch_add(1, std::memory_order_relaxed);
                if (i >= count) break;
                fn(i);
            }
        });
    }
    for (;;) {
        size_t i = next_idx.fetch_add(1, std::memory_order_relaxed);
        if (i >= count) break;
        fn(i);
    }
}

} // namespace zlaf
