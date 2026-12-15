#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <utility>

namespace zlaf::studio {

struct UiDispatcher {
    virtual ~UiDispatcher() = default;
    virtual void post(std::move_only_function<void()> task) = 0;
};

/**
 * Synchronous / immediate dispatcher useful for headless unit tests or inline callbacks.
 */
struct InlineUiDispatcher final : UiDispatcher {
    void post(std::move_only_function<void()> task) override {
        if (task) {
            task();
        }
    }
};

/**
 * View/dialog lifetime token replacing zlaf_qt_ui_guard.hpp without QObject dependencies.
 * Destroy or reset() the owner token when a dialog/page tears down so queued tasks no-op safely.
 */
class UiLifetimeToken {
public:
    UiLifetimeToken() : anchor_(std::make_shared<int>(1)) {}

    std::weak_ptr<int> weak() const noexcept { return anchor_; }

    void reset() { anchor_ = std::make_shared<int>(1); }
    void invalidate() noexcept { anchor_.reset(); }

private:
    std::shared_ptr<int> anchor_;
};

template <typename Fn>
inline void post_guarded(UiDispatcher *dispatcher, std::weak_ptr<int> guard, Fn &&fn) {
    if (!dispatcher) return;
    dispatcher->post([g = std::move(guard), f = std::forward<Fn>(fn)]() mutable {
        if (g.expired()) return;
        f();
    });
}

/**
 * Cache-line-aligned 60 FPS spectrum + RMS snapshot frame.
 * Published lock-free via AtomicSpectrumSnapshot without heap allocations on the audio/FFT path.
 */
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4324)
#endif
struct alignas(64) SpectrumFrame {
    std::array<int, 15> bands{};
    float rms_l = 0.0f;
    float rms_r = 0.0f;
    uint64_t pts_us = 0;

    bool operator==(const SpectrumFrame &other) const noexcept {
        return bands == other.bands && rms_l == other.rms_l && rms_r == other.rms_r && pts_us == other.pts_us;
    }
};
#ifdef _MSC_VER
#pragma warning(pop)
#endif

class AtomicSpectrumSnapshot {
public:
    AtomicSpectrumSnapshot() = default;

    void publish(const SpectrumFrame &frame) noexcept {
        const uint32_t next_slot = (active_slot_.load(std::memory_order_relaxed) + 1u) & 1u;
        slots_[next_slot] = frame;
        active_slot_.store(next_slot, std::memory_order_release);
        generation_.fetch_add(1u, std::memory_order_release);
    }

    void clear() noexcept {
        SpectrumFrame zero{};
        publish(zero);
    }

    uint64_t generation() const noexcept {
        return generation_.load(std::memory_order_acquire);
    }

    SpectrumFrame read() const noexcept {
        const uint32_t slot = active_slot_.load(std::memory_order_acquire) & 1u;
        return slots_[slot];
    }

private:
    std::array<SpectrumFrame, 2> slots_{};
    std::atomic<uint32_t> active_slot_{0};
    std::atomic<uint64_t> generation_{0};
};

} // namespace zlaf::studio
