#include "logic/studio_encoder_log.hpp"

#include <cstdio>
#include <cstring>

namespace zlaf::studio {

namespace {

const char *phase_name(zlaf_encode_phase_t p) noexcept {
    switch (p) {
    case ZLAF_PHASE_PROBE: return "PROBE";
    case ZLAF_PHASE_CONFIG: return "CONFIG";
    case ZLAF_PHASE_METADATA_ART: return "METADATA_ART";
    case ZLAF_PHASE_STREAM: return "STREAM";
    case ZLAF_PHASE_VERIFY: return "VERIFY";
    case ZLAF_PHASE_PUBLISH: return "PUBLISH";
    case ZLAF_PHASE_WARN: return "WARN";
    default: return "PHASE";
    }
}

} // namespace

void EncoderLogBuffer::event_trampoline(const zlaf_encode_progress_event_t *event, void *user_data) {
    if (!user_data) return;
    static_cast<EncoderLogBuffer *>(user_data)->push_event(event);
}

void EncoderLogBuffer::push_event(const zlaf_encode_progress_event_t *event) {
    if (!event || event->struct_size < sizeof(zlaf_encode_progress_event_t)) return;
    EncoderLogEntry e;
    e.phase = event->phase;
    e.progress_01 = event->progress_01;
    e.message = event->message;

    std::string detail;
    auto add_part = [&](const std::string &s) {
        if (s.empty()) return;
        if (!detail.empty()) detail.push_back(' ');
        detail += s;
    };

    if (event->phase == ZLAF_PHASE_STREAM || event->phase == ZLAF_PHASE_PUBLISH) {
        if (event->pcm_bytes_read > 0) {
            add_part("pcm=" + std::to_string(event->pcm_bytes_read));
        }
        if (event->compressed_bytes_written > 0) {
            add_part("out=" + std::to_string(event->compressed_bytes_written));
        }
        if (event->compression_ratio > 0.0) {
            char buf[32]{};
            std::snprintf(buf, sizeof(buf), "ratio=%.3f", event->compression_ratio);
            add_part(buf);
        }
        if (event->bitrate_kbps > 0.0) {
            char buf[32]{};
            std::snprintf(buf, sizeof(buf), "%.1f kbps", event->bitrate_kbps);
            add_part(buf);
        }
        if (event->realtime_x > 0.0) {
            char buf[32]{};
            std::snprintf(buf, sizeof(buf), "%.2fx", event->realtime_x);
            add_part(buf);
        }
        if (event->payload_sha256_hex[0]) {
            std::string sha(event->payload_sha256_hex);
            if (sha.size() > 12) sha.resize(12);
            add_part("sha=" + sha);
        }
    } else if (event->phase == ZLAF_PHASE_CONFIG) {
        add_part(event->profile_generation);
        add_part("workers=" + std::to_string(event->worker_threads));
        add_part("dict=" + std::to_string(event->dict_size_bytes));
    } else if (event->phase == ZLAF_PHASE_METADATA_ART) {
        add_part(event->artwork_mode);
        if (event->sidecar_filename[0]) {
            add_part(event->sidecar_filename);
        }
    } else if (event->phase == ZLAF_PHASE_PROBE) {
        add_part(std::to_string(event->sample_rate) + " Hz");
        add_part(std::to_string(event->bits_per_sample) + "-bit");
        add_part(std::to_string(event->channels) + "ch");
    }
    e.detail = std::move(detail);

    std::lock_guard<std::mutex> lk(mutex_);
    if (queue_.size() >= kMaxQueued) {
        const size_t drop = queue_.size() - (kMaxQueued / 2);
        queue_.erase(queue_.begin(), queue_.begin() + static_cast<std::ptrdiff_t>(drop));
    }
    queue_.push_back(std::move(e));
}

void EncoderLogBuffer::clear() {
    std::lock_guard<std::mutex> lk(mutex_);
    queue_.clear();
}

bool EncoderLogBuffer::has_pending() const {
    std::lock_guard<std::mutex> lk(mutex_);
    return !queue_.empty();
}

std::vector<EncoderLogEntry> EncoderLogBuffer::drain() {
    std::lock_guard<std::mutex> lk(mutex_);
    std::vector<EncoderLogEntry> batch;
    batch.swap(queue_);
    return batch;
}

std::vector<std::string> EncoderLogBuffer::drain_formatted() {
    const auto batch = drain();
    std::vector<std::string> lines;
    lines.reserve(batch.size());
    for (const auto &e : batch) {
        lines.push_back(format_entry(e));
    }
    return lines;
}

std::string EncoderLogBuffer::format_entry(const EncoderLogEntry &e) {
    const int pct = static_cast<int>(e.progress_01 * 100.0f + 0.5f);
    char prefix[64]{};
    std::snprintf(prefix, sizeof(prefix), "[%s %3d%%] ", phase_name(e.phase), pct);
    std::string line = std::string(prefix) + e.message;
    if (!e.detail.empty()) {
        line += " | ";
        line += e.detail;
    }
    return line;
}

} // namespace zlaf::studio
