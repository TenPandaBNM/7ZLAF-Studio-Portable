#pragma once

#include "logic/studio_types.hpp"

#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace zlaf::studio {

class EncoderLogBuffer {
public:
    static constexpr size_t kMaxQueued = 512;

    EncoderLogBuffer() = default;

    static void event_trampoline(const zlaf_encode_progress_event_t *event, void *user_data);
    void push_event(const zlaf_encode_progress_event_t *event);
    void clear();

    bool has_pending() const;
    std::vector<EncoderLogEntry> drain();
    std::vector<std::string> drain_formatted();

    static std::string format_entry(const EncoderLogEntry &e);

private:
    mutable std::mutex mutex_;
    std::vector<EncoderLogEntry> queue_;
};

} // namespace zlaf::studio
