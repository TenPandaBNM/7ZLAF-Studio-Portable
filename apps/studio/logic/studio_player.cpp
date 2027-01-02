#include "logic/studio_player.hpp"
#include "logic/studio_json.hpp"
#include "logic/studio_track_readout.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>

namespace zlaf::studio {

namespace {

struct BiquadFilter {
    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
    std::array<double, 8> z1{};
    std::array<double, 8> z2{};

    void configure_peaking(double sample_rate, double freq_hz, double q, double gain_db) noexcept {
        if (sample_rate <= 0.0 || freq_hz <= 10.0 || freq_hz >= sample_rate * 0.49 || std::fabs(gain_db) < 0.01) {
            b0 = 1.0; b1 = 0.0; b2 = 0.0; a1 = 0.0; a2 = 0.0;
            return;
        }
        const double A = std::pow(10.0, gain_db / 40.0);
        const double w0 = 2.0 * 3.14159265358979323846 * freq_hz / sample_rate;
        const double alpha = std::sin(w0) / (2.0 * q);
        const double cw = std::cos(w0);
        const double a0 = 1.0 + alpha / A;
        b0 = (1.0 + alpha * A) / a0;
        b1 = (-2.0 * cw) / a0;
        b2 = (1.0 - alpha * A) / a0;
        a1 = (-2.0 * cw) / a0;
        a2 = (1.0 - alpha / A) / a0;
    }

    inline double process(int ch, double x) noexcept {
        const size_t c = static_cast<size_t>(ch & 7);
        const double y = b0 * x + z1[c];
        z1[c] = b1 * x - a1 * y + z2[c];
        z2[c] = b2 * x - a2 * y;
        return y;
    }

    void reset_state() noexcept {
        z1.fill(0.0);
        z2.fill(0.0);
    }
};

double read_pcm_norm(const uint8_t *p, uint16_t sw) noexcept {
    if (sw == 2) {
        const int16_t s = static_cast<int16_t>(static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8));
        return static_cast<double>(s) / 32768.0;
    }
    if (sw == 3) {
        int32_t v = static_cast<int32_t>(static_cast<uint32_t>(p[0]) |
                                         (static_cast<uint32_t>(p[1]) << 8) |
                                         (static_cast<uint32_t>(p[2]) << 16));
        if (v & 0x800000) v |= ~0xFFFFFF;
        return static_cast<double>(v) / 8388608.0;
    }
    if (sw == 4) {
        const int32_t v = static_cast<int32_t>(static_cast<uint32_t>(p[0]) |
                                               (static_cast<uint32_t>(p[1]) << 8) |
                                               (static_cast<uint32_t>(p[2]) << 16) |
                                               (static_cast<uint32_t>(p[3]) << 24));
        return static_cast<double>(v) / 2147483648.0;
    }
    const int8_t s8 = static_cast<int8_t>(p[0]);
    return static_cast<double>(s8) / 128.0;
}

void write_pcm_norm(uint8_t *dst, uint16_t sw, double v) noexcept {
    const double cl = std::clamp(v, -1.0, 0.99999988);
    if (sw == 2) {
        const int32_t q = std::clamp(static_cast<int32_t>(std::lround(cl * 32768.0)), -32768, 32767);
        const uint16_t u = static_cast<uint16_t>(static_cast<int16_t>(q));
        dst[0] = static_cast<uint8_t>(u & 0xFFu);
        dst[1] = static_cast<uint8_t>((u >> 8) & 0xFFu);
    } else if (sw == 3) {
        const int32_t q = std::clamp(static_cast<int32_t>(std::lround(cl * 8388608.0)), -8388608, 8388607);
        const uint32_t u = static_cast<uint32_t>(q);
        dst[0] = static_cast<uint8_t>(u & 0xFFu);
        dst[1] = static_cast<uint8_t>((u >> 8) & 0xFFu);
        dst[2] = static_cast<uint8_t>((u >> 16) & 0xFFu);
    } else if (sw == 4) {
        const int64_t q = std::clamp<int64_t>(static_cast<int64_t>(std::llround(cl * 2147483648.0)), -2147483648LL, 2147483647LL);
        const uint32_t u = static_cast<uint32_t>(static_cast<int32_t>(q));
        dst[0] = static_cast<uint8_t>(u & 0xFFu);
        dst[1] = static_cast<uint8_t>((u >> 8) & 0xFFu);
        dst[2] = static_cast<uint8_t>((u >> 16) & 0xFFu);
        dst[3] = static_cast<uint8_t>((u >> 24) & 0xFFu);
    } else {
        const int32_t q = std::clamp(static_cast<int32_t>(std::lround(cl * 128.0)), -128, 127);
        dst[0] = static_cast<uint8_t>(static_cast<int8_t>(q));
    }
}

uint64_t steady_micros() noexcept {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(now).count());
}

/* Ring (~1 s) + device (~3 s) + FFT window headroom → ~8 s lookback for audible-synced spectrum. */
constexpr double kVizHistorySeconds = 8.0;
constexpr uint64_t kAudibleInterpClampMs = 40;

TrackAudioFormat meta_audio_format(const TrackMetadataInfo &meta) noexcept {
    return TrackAudioFormat{
        meta.sample_rate,
        meta.channels,
        meta.bits_per_sample > 0
            ? meta.bits_per_sample
            : static_cast<uint16_t>(meta.sample_width * 8u)
    };
}

} // namespace

AudiblePositionSnapshot compute_audible_position_snapshot(
    uint64_t audible_stream_frame,
    uint64_t active_track_stream_start_frame,
    uint32_t active_track_sample_rate,
    double active_track_duration_sec,
    double preceding_tracks_duration_sec,
    double album_total_duration_sec
) noexcept {
    AudiblePositionSnapshot snap;
    snap.audible_stream_frame = audible_stream_frame;
    snap.track_relative_frames = (audible_stream_frame > active_track_stream_start_frame)
                                     ? (audible_stream_frame - active_track_stream_start_frame)
                                     : 0ULL;
    snap.track_duration_seconds = std::max(0.0, active_track_duration_sec);
    snap.album_duration_seconds = (album_total_duration_sec > 0.0)
                                      ? album_total_duration_sec
                                      : std::max(0.0, preceding_tracks_duration_sec + snap.track_duration_seconds);

    if (active_track_sample_rate > 0) {
        const double raw_track_sec = static_cast<double>(snap.track_relative_frames) /
                                     static_cast<double>(active_track_sample_rate);
        snap.track_seconds = (snap.track_duration_seconds > 0.0)
                                 ? std::min(snap.track_duration_seconds, std::max(0.0, raw_track_sec))
                                 : std::max(0.0, raw_track_sec);
    }

    const double raw_album_sec = std::max(0.0, preceding_tracks_duration_sec) + snap.track_seconds;
    snap.album_seconds = (snap.album_duration_seconds > 0.0)
                             ? std::min(snap.album_duration_seconds, raw_album_sec)
                             : raw_album_sec;
    return snap;
}

void PlayerController::set_active_track_audible_state(
    bool is_v6,
    uint64_t stream_start_frame,
    uint64_t container_start_sample,
    uint64_t container_end_sample,
    uint32_t track_sample_rate,
    double track_duration_sec,
    double preceding_duration_sec,
    double album_duration_sec
) noexcept {
    std::lock_guard<std::mutex> lk(audible_meta_mutex_);
    audible_is_v6_stream_ = is_v6;
    audible_track_stream_start_frame_ = stream_start_frame;
    audible_track_container_start_sample_ = container_start_sample;
    audible_track_container_end_sample_ = container_end_sample;
    audible_track_sample_rate_ = track_sample_rate;
    audible_track_duration_sec_ = std::max(0.0, track_duration_sec);
    audible_preceding_duration_sec_ = std::max(0.0, preceding_duration_sec);
    audible_album_duration_sec_ = std::max(0.0, album_duration_sec);
    active_track_stream_start_frame_.store(stream_start_frame, std::memory_order_relaxed);
    active_track_container_start_sample_.store(container_start_sample, std::memory_order_relaxed);
    active_track_container_end_sample_.store(container_end_sample, std::memory_order_relaxed);
}

struct PlayerController::PrimedCdStream {
    std::string claimed_device;
    std::vector<uint8_t> prime_pcm;
    int32_t prime_sectors = 0;
    bool use_c2 = false;

    ~PrimedCdStream() {
        if (!claimed_device.empty()) {
            release_optical_drive(claimed_device, "direct CD playback");
        }
    }
};

struct PlayerController::V6SeekCommand {
    int queue_index = -1;
    QueueItem item;
    TrackMetadataInfo meta;
    uint64_t target_container_sample = 0;
    uint64_t seek_gen = 0;
};

struct PlayerController::JobHandle {
    std::shared_ptr<CancellationToken> token;
    std::atomic<bool> done{false};
    std::jthread thread;
};

PlayerController::PlayerController(AudioQueue *queue, UiDispatcher *dispatcher)
    : queue_(queue), dispatcher_(dispatcher) {
    eq_gains_db_.fill(0);
    last_spectrum_levels_.fill(0);
    spectrum_scratch_.reserve(8192);
}

PlayerController::~PlayerController() {
    shutdown();
}

void PlayerController::set_callbacks(PlayerCallbacks callbacks) {
    callbacks_ = std::move(callbacks);
}

void PlayerController::bind_settings_store(SettingsStore *store) {
    settings_store_ = store;
    if (store) {
        std::lock_guard<std::mutex> lk(dsp_mutex_);
        replaygain_mode_ = store->get_replaygain_mode("off");
        true_peak_limiter_ = store->get_true_peak_limiter(true);
    }
}

void PlayerController::sync_queue_snapshot() {
    std::lock_guard<std::mutex> lk(queue_snap_mutex_);
    if (queue_) {
        queue_snapshot_ = queue_->items;
    } else {
        queue_snapshot_.clear();
    }
}

void PlayerController::emit_changed() {
    if (callbacks_.on_changed) callbacks_.on_changed();
}

void PlayerController::emit_status(const std::string &msg) {
    if (callbacks_.on_status) callbacks_.on_status(msg);
}

void PlayerController::emit_job_failed(const std::string &msg) {
    if (callbacks_.on_job_failed) callbacks_.on_job_failed(msg);
}

void PlayerController::emit_track_loaded(const QueueItem &item, const TrackMetadataInfo &meta) {
    if (callbacks_.on_track_loaded) callbacks_.on_track_loaded(item, meta);
}

void PlayerController::reap_finished_jobs_unlocked() {
    for (auto it = retiring_jobs_.begin(); it != retiring_jobs_.end();) {
        if ((*it)->done.load(std::memory_order_acquire)) {
            if ((*it)->thread.joinable()) {
                (*it)->thread.join();
            }
            it = retiring_jobs_.erase(it);
        } else {
            ++it;
        }
    }
}

bool PlayerController::has_job(std::string_view name) const {
    std::lock_guard<std::mutex> lk(jobs_mutex_);
    return active_jobs_.find(std::string(name)) != active_jobs_.end();
}

bool PlayerController::has_any_jobs() const {
    std::lock_guard<std::mutex> lk(jobs_mutex_);
    if (!active_jobs_.empty()) return true;
    for (const auto &h : retiring_jobs_) {
        if (!h->done.load(std::memory_order_acquire)) return true;
    }
    return false;
}

void PlayerController::run_job(
    std::string name,
    std::function<void(
        CancellationToken &,
        const std::function<void(const std::string &)> &,
        std::string &err_out
    )> work,
    std::function<void()> on_success
) {
    if (closing_.load()) return;

    auto handle = std::make_shared<JobHandle>();
    handle->token = std::make_shared<CancellationToken>();

    {
        std::lock_guard<std::mutex> lk(jobs_mutex_);
        reap_finished_jobs_unlocked();
        auto prev = active_jobs_.find(name);
        if (prev != active_jobs_.end()) {
            prev->second->token->cancel();
            retiring_jobs_.push_back(prev->second);
            active_jobs_.erase(prev);
        }
        active_jobs_[name] = handle;
    }
    if (name != "DiscMonitor") {
        emit_changed();
    }

    const auto guard = lifetime_.weak();
    handle->thread = std::jthread([
        this,
        guard,
        name,
        handle,
        work = std::move(work),
        on_success = std::move(on_success)
    ]() mutable {
        std::string err_msg;
        bool cancelled = false;
        auto progress_fn = [this, guard, name, tok = handle->token](const std::string &msg) {
            if (tok->is_cancelled()) return;
            post_guarded(dispatcher_, guard, [this, name, msg]() {
                if (closing_.load()) return;
                if (name == "DecodeTrack" && stop_requested_.load()) return;
                emit_status(msg);
            });
        };

        try {
            if (handle->token->is_cancelled()) {
                cancelled = true;
            } else {
                work(*handle->token, progress_fn, err_msg);
                if (handle->token->is_cancelled()) {
                    cancelled = true;
                }
            }
        } catch (const std::exception &ex) {
            if (handle->token->is_cancelled()) {
                cancelled = true;
            } else {
                err_msg = ex.what();
            }
        }

        handle->done.store(true, std::memory_order_release);

        post_guarded(dispatcher_, guard, [
            this,
            name,
            handle,
            cancelled,
            err_msg = std::move(err_msg),
            on_success = std::move(on_success)
        ]() mutable {
            {
                std::lock_guard<std::mutex> lk(jobs_mutex_);
                auto it = active_jobs_.find(name);
                if (it != active_jobs_.end() && it->second == handle) {
                    retiring_jobs_.push_back(it->second);
                    active_jobs_.erase(it);
                }
                reap_finished_jobs_unlocked();
            }
            if (name != "DiscMonitor") {
                emit_changed();
            }
            if (closing_.load()) return;
            if (cancelled || handle->token->is_cancelled()) {
                if (name == "DecodeTrack" && stop_requested_.load()) return;
                if (name != "DiscMonitor" && name != "AutoCdLookup") {
                    emit_status("Operation cancelled. Previously completed output files are retained.");
                }
                return;
            }
            if (!err_msg.empty()) {
                if (name == "DecodeTrack") {
                    clear_current_track_state();
                }
                emit_job_failed(err_msg);
                if (name == "DecodeTrack") {
                    emit_changed();
                }
                return;
            }
            if (on_success) {
                on_success();
            }
        });
    });
}

void PlayerController::cancel_job(std::string_view name) {
    std::lock_guard<std::mutex> lk(jobs_mutex_);
    auto it = active_jobs_.find(std::string(name));
    if (it != active_jobs_.end() && it->second->token) {
        it->second->token->cancel();
    }
}

void PlayerController::cancel_jobs() {
    std::lock_guard<std::mutex> lk(jobs_mutex_);
    for (auto &[_, h] : active_jobs_) {
        if (h && h->token) h->token->cancel();
    }
    for (auto &h : retiring_jobs_) {
        if (h && h->token) h->token->cancel();
    }
}

void PlayerController::reset_audible_cursor(uint64_t frame) noexcept {
    track_start_frame_.store(frame, std::memory_order_relaxed);
    last_audible_frame_.store(frame, std::memory_order_relaxed);
    audible_interp_base_.store(frame, std::memory_order_relaxed);
    audible_interp_stamp_us_.store(steady_micros(), std::memory_order_relaxed);
    audible_interp_seek_gen_.store(seek_generation_.load(std::memory_order_relaxed), std::memory_order_relaxed);
}

void PlayerController::clear_viz_pcm_history_unlocked() noexcept {
    viz_pcm_history_.clear();
    viz_pcm_base_frame_ = 0;
    viz_pcm_capacity_frames_ = 0;
}

void PlayerController::ensure_viz_pcm_capacity_unlocked(
    uint32_t sample_rate,
    uint16_t channels,
    uint16_t sample_width
) {
    if (sample_rate == 0 || channels == 0 || sample_width == 0) return;
    const uint64_t want = static_cast<uint64_t>(
        std::llround(static_cast<double>(sample_rate) * kVizHistorySeconds)
    );
    if (want == viz_pcm_capacity_frames_ && !viz_pcm_history_.empty()) return;
    viz_pcm_capacity_frames_ = std::max<uint64_t>(want, 4096);
    const size_t frame_bytes = static_cast<size_t>(channels) * sample_width;
    viz_pcm_history_.clear();
    viz_pcm_history_.reserve(static_cast<size_t>(viz_pcm_capacity_frames_) * frame_bytes);
    viz_pcm_base_frame_ = 0;
}

void PlayerController::append_viz_pcm_history_unlocked(
    uint64_t absolute_frame,
    const uint8_t *pcm,
    size_t frames,
    uint32_t sample_rate,
    uint16_t channels,
    uint16_t sample_width
) {
    if (pcm == nullptr || frames == 0 || channels == 0 || sample_width == 0) return;
    ensure_viz_pcm_capacity_unlocked(
        sample_rate ? sample_rate : 44100u,
        channels,
        sample_width
    );
    const size_t frame_bytes = static_cast<size_t>(channels) * sample_width;
    if (viz_pcm_history_.empty()) {
        viz_pcm_base_frame_ = absolute_frame;
    } else {
        const uint64_t end = viz_pcm_base_frame_ + (viz_pcm_history_.size() / frame_bytes);
        if (absolute_frame > end + 64 || absolute_frame + frames < viz_pcm_base_frame_) {
            /* Discontinuity (seek / gap): restart history at this chunk. */
            viz_pcm_history_.clear();
            viz_pcm_base_frame_ = absolute_frame;
        } else if (absolute_frame < end) {
            /* Overlap: drop the overlapping prefix of the new chunk. */
            const uint64_t skip = end - absolute_frame;
            if (skip >= frames) return;
            pcm += static_cast<size_t>(skip) * frame_bytes;
            frames -= static_cast<size_t>(skip);
            absolute_frame = end;
        } else if (absolute_frame > end) {
            /* Small gap: pad with silence so indexing stays contiguous. */
            const size_t gap = static_cast<size_t>(absolute_frame - end);
            viz_pcm_history_.insert(viz_pcm_history_.end(), gap * frame_bytes, 0);
        }
    }
    viz_pcm_history_.insert(viz_pcm_history_.end(), pcm, pcm + frames * frame_bytes);
    const size_t cap_bytes = static_cast<size_t>(viz_pcm_capacity_frames_) * frame_bytes;
    if (viz_pcm_history_.size() > cap_bytes) {
        const size_t drop = viz_pcm_history_.size() - cap_bytes;
        const size_t drop_frames = drop / frame_bytes;
        viz_pcm_history_.erase(viz_pcm_history_.begin(), viz_pcm_history_.begin() + static_cast<std::ptrdiff_t>(drop_frames * frame_bytes));
        viz_pcm_base_frame_ += drop_frames;
    }
}

uint64_t PlayerController::get_audible_frame_position() const noexcept {
    const uint64_t seek_gen = seek_generation_.load(std::memory_order_acquire);
    const uint64_t written = played_frames_.load(std::memory_order_acquire);
    const uint64_t track_start = track_start_frame_.load(std::memory_order_relaxed);

    uint64_t ring_queued = 0;
    uint64_t device_queued = 0;
    if (audio_stream_ != nullptr) {
        ring_queued = zlaf_audio_stream_get_queued_ring_frames(audio_stream_);
        device_queued = zlaf_audio_stream_get_buffered_output_frames(audio_stream_);
    }
    const uint64_t total_queued = ring_queued + device_queued;
    uint64_t base_audible = (written > total_queued) ? (written - total_queued) : track_start;
    if (base_audible < track_start) {
        base_audible = track_start;
    }
    if (base_audible > written) {
        base_audible = written;
    }

    const bool interpolate = playing_.load(std::memory_order_relaxed) &&
                             !paused_.load(std::memory_order_relaxed) &&
                             audio_stream_ != nullptr;

    uint64_t audible = base_audible;
    if (interpolate && current_meta_.sample_rate > 0) {
        const uint64_t prev_gen = audible_interp_seek_gen_.load(std::memory_order_relaxed);
        if (prev_gen != seek_gen) {
            audible_interp_seek_gen_.store(seek_gen, std::memory_order_relaxed);
            audible_interp_base_.store(base_audible, std::memory_order_relaxed);
            audible_interp_stamp_us_.store(steady_micros(), std::memory_order_relaxed);
        } else {
            const uint64_t prev_base = audible_interp_base_.load(std::memory_order_relaxed);
            if (base_audible != prev_base) {
                audible_interp_base_.store(base_audible, std::memory_order_relaxed);
                audible_interp_stamp_us_.store(steady_micros(), std::memory_order_relaxed);
            } else {
                const uint64_t stamp = audible_interp_stamp_us_.load(std::memory_order_relaxed);
                const uint64_t now = steady_micros();
                if (now > stamp) {
                    const uint64_t elapsed_us = now - stamp;
                    const uint64_t clamp_us = kAudibleInterpClampMs * 1000ull;
                    const uint64_t use_us = std::min(elapsed_us, clamp_us);
                    const uint64_t delta = (use_us * static_cast<uint64_t>(current_meta_.sample_rate)) / 1000000ull;
                    audible = base_audible + delta;
                    if (audible > written) {
                        audible = written;
                    }
                }
            }
        }
    }

    if (seek_gen == audible_interp_seek_gen_.load(std::memory_order_relaxed)) {
        const uint64_t last = last_audible_frame_.load(std::memory_order_relaxed);
        if (audible < last) {
            audible = last;
        }
    }
    if (audible > written) {
        audible = written;
    }
    last_audible_frame_.store(audible, std::memory_order_relaxed);
    return audible;
}

void PlayerController::schedule_handback_async(std::string hw_id) {
    if (closing_.load()) {
        zlaf_audio_handback_shared_device(hw_id.empty() ? nullptr : hw_id.c_str());
        return;
    }
    if (handback_thread_.joinable()) {
        handback_thread_.join();
    }
    handback_hw_id_ = hw_id;
    handback_thread_ = std::jthread([hw_id = std::move(hw_id)]() {
        zlaf_audio_handback_shared_device(hw_id.empty() ? nullptr : hw_id.c_str());
    });
}

void PlayerController::join_pending_handback(std::string_view only_if_hw_id) {
    if (!handback_thread_.joinable()) {
        return;
    }
    if (!only_if_hw_id.empty() && !handback_hw_id_.empty() && handback_hw_id_ != only_if_hw_id) {
        return;
    }
    handback_thread_.join();
    handback_hw_id_.clear();
}

void PlayerController::clear_current_track_state() noexcept {
    has_current_ = false;
    /* DEF-11(a): remember which track we just lost so Next can advance past
     * it (current_index_ alone would reset to -1 and restart at index 0). */
    if (current_index_ >= 0) last_failed_index_ = current_index_;
    current_index_ = -1;
    current_item_ = QueueItem{};
    current_meta_ = TrackMetadataInfo{};
    played_frames_.store(0, std::memory_order_release);
    seek_target_frame_.store(-1, std::memory_order_release);
    stream_eof_.store(false, std::memory_order_release);
    eof_ring_empty_us_ = 0;
    eof_initial_dev_q_ = 0;
    reset_audible_cursor(0);
    set_active_track_audible_state(false, 0, 0, 0, 0, 0.0, 0.0, 0.0);
    {
        std::lock_guard<std::mutex> lk(pcm_mutex_);
        active_pcm_.clear();
        active_pcm_base_frame_ = 0;
        clear_viz_pcm_history_unlocked();
        stream_fatal_error_.clear();
    }
    last_spectrum_levels_.fill(0);
    spectrum_snapshot_.clear();
}

void PlayerController::stop_playback_stream(bool handback_to_os, bool async_handback) {
    stream_abort_.store(true);
    playing_.store(false);
    paused_.store(false);
    if (feeder_thread_.joinable()) {
        feeder_thread_.join();
    }
    stream_eof_.store(false);
    bool was_exclusive = false;
    std::string excl_hw_id;
    if (audio_stream_) {
        zlaf_audio_stream_state_t st{};
        if (zlaf_audio_stream_get_state(audio_stream_, &st) == ZLAF_OK && st.active_exclusive != 0) {
            was_exclusive = true;
            excl_hw_id = st.active_device_hw_id;
        }
        zlaf_audio_stream_close(audio_stream_);
        audio_stream_ = nullptr;
    }
    if (handback_to_os) {
        std::string saved_hw_id;
        bool need_handback = was_exclusive;
        {
            std::lock_guard<std::mutex> lk(dsp_mutex_);
            if (!last_exclusive_hw_id_.empty()) {
                need_handback = true;
                saved_hw_id = std::move(last_exclusive_hw_id_);
                last_exclusive_hw_id_.clear();
            }
        }
        if (excl_hw_id.empty()) {
            excl_hw_id = std::move(saved_hw_id);
        }
        if (need_handback) {
            if (async_handback) {
                schedule_handback_async(std::move(excl_hw_id));
            } else {
                join_pending_handback();
                zlaf_audio_handback_shared_device(excl_hw_id.empty() ? nullptr : excl_hw_id.c_str());
            }
        }
    }
    if (!claimed_cd_device_.empty()) {
        release_optical_drive(claimed_cd_device_, "direct CD playback");
        claimed_cd_device_.clear();
    }
    active_supports_hw_volume_.store(false, std::memory_order_release);
    last_rendered_frames_ = 0;
    last_render_progress_us_ = 0;
    eof_ring_empty_us_ = 0;
    eof_initial_dev_q_ = 0;
    sink_stall_warned_ = false;
    is_v6_stream_ = false;
    active_v6_container_.reset();
    set_active_track_audible_state(false, 0, 0, 0, 0, 0.0, 0.0, 0.0);
    {
        std::lock_guard<std::mutex> lk(boundary_mutex_);
        pending_boundaries_.clear();
        pending_v6_seek_.reset();
    }
    {
        std::lock_guard<std::mutex> lk(pcm_mutex_);
        clear_viz_pcm_history_unlocked();
    }
    last_spectrum_levels_.fill(0);
    spectrum_snapshot_.clear();
}

void PlayerController::play_index(int index) {
    if (!queue_ || index < 0 || index >= static_cast<int>(queue_->items.size())) {
        return;
    }
    last_failed_index_ = -1; /* DEF-11(a): a fresh play attempt clears the
                              * failure anchor; clear_current_track_state()
                              * re-anchors it if this track fails. */
    sync_queue_snapshot();
    const QueueItem item = queue_->items[static_cast<size_t>(index)];
    if (item.unresolved) {
        stop_playback_stream();
        cancel_job("DecodeTrack");
        clear_current_track_state();
        emit_job_failed(
            "Cannot play unresolved track '" + item.display_name() + "' (" +
            unresolved_reason_label(item.unresolved_reason) + ")."
        );
        emit_changed();
        return;
    }

    /* Zero-reopen instant seek when switching same-format tracks inside the already-open 7ZLAF\x06 container */
    if (!item.is_cd_track &&
        audio_stream_ != nullptr &&
        is_v6_stream_ &&
        active_v6_container_ != nullptr &&
        item.album_container != nullptr &&
        (active_v6_container_.get() == item.album_container.get() ||
         (!active_v6_container_->canonical_path.empty() &&
          active_v6_container_->canonical_path == item.album_container->canonical_path)) &&
        resolve_container_track_format(*item.album_container, item.album_track_vec_index) ==
            meta_audio_format(current_meta_)) {
        cancel_job("DecodeTrack");
        stop_requested_.store(false);
        playback_generation_.fetch_add(1);
        TrackMetadataInfo v6_meta = build_container_track_metadata(
            *item.album_container, item.album_track_vec_index, true
        );
        if (perform_in_stream_v6_seek(index, item, v6_meta, item.start_sample, true)) {
            if (paused_.load()) {
                paused_.store(false);
                playing_.store(true);
                zlaf_audio_stream_set_paused(audio_stream_, 0);
            }
            emit_status("Playing " + current_item_.display_name());
            emit_changed();
            return;
        }
    }

    stop_playback_stream();
    cancel_job("DecodeTrack");
    stop_requested_.store(false);
    const uint64_t play_gen = playback_generation_.fetch_add(1) + 1;

    current_index_ = index;

    if (!item.is_cd_track &&
        (item.album_container != nullptr ||
         (!item.file_path.empty() && is_chunked_container_file(item.file_path.c_str())))) {
        auto prepared_handle = std::make_shared<std::shared_ptr<const ContainerHandle>>(item.album_container);
        auto prepared_item = std::make_shared<QueueItem>(item);
        auto prepared_meta = std::make_shared<TrackMetadataInfo>();

        run_job(
            "DecodeTrack",
            [item, prepared_handle, prepared_item, prepared_meta](
                CancellationToken &cancel,
                const std::function<void(const std::string &)> &progress,
                std::string &err_out
            ) {
                if (cancel.is_cancelled()) return;
                progress("Opening " + item.display_name() + "...");
                if (!*prepared_handle) {
                    *prepared_handle = load_container_handle(item.file_path, &err_out);
                    if (!*prepared_handle) {
                        if (err_out.empty()) err_out = "Failed probing 7ZLAF container.";
                        return;
                    }
                    uint32_t vec_idx = 0;
                    if (item.track_number > 0) {
                        const int found = (*prepared_handle)->find_track_vec_index_by_number(
                            static_cast<uint32_t>(item.track_number)
                        );
                        if (found >= 0) vec_idx = static_cast<uint32_t>(found);
                    }
                    *prepared_item = build_container_queue_item(
                        *prepared_handle,
                        vec_idx,
                        (*prepared_handle)->probe.is_album != 0 || (*prepared_handle)->tracks.size() > 1
                    );
                }
                if (cancel.is_cancelled()) return;
                const auto &h = *prepared_handle;
                if (!h || h->tracks.empty()) {
                    err_out = "7ZLAF container contains no playable tracks.";
                    return;
                }
                const uint32_t vec_idx = std::min<uint32_t>(
                    prepared_item->album_track_vec_index,
                    static_cast<uint32_t>(h->tracks.size() - 1)
                );
                *prepared_meta = build_container_track_metadata(*h, vec_idx, true);
                if (prepared_meta->art_bytes.empty()) {
                    resolve_sidecar_7zart_artwork(h->file_path, *prepared_meta, true);
                }
                if (prepared_meta->art_bytes.empty()) {
                    uint8_t *fart = nullptr;
                    size_t flen = 0;
                    char fsrc[64]{};
                    char fmime[32]{};
                    if (zlaf_find_folder_artwork(h->file_path.c_str(), &fart, &flen, fsrc, sizeof(fsrc), fmime, sizeof(fmime)) == ZLAF_OK &&
                        fart && flen > 0) {
                        prepared_meta->art_bytes.assign(fart, fart + flen);
                        prepared_meta->art_source = fsrc;
                        zlaf_free_buffer(fart);
                    }
                }
            },
            [this, index, prepared_handle, prepared_item, prepared_meta, play_gen]() {
                if (closing_.load() || stop_requested_.load() || playback_generation_.load() != play_gen || !*prepared_handle) {
                    return;
                }
                if (!start_v6_container_stream(
                        index,
                        *prepared_item,
                        *prepared_meta,
                        *prepared_handle,
                        prepared_item->start_sample
                    )) {
                    return;
                }
                if (stop_requested_.load() || playback_generation_.load() != play_gen) {
                    stop_playback_stream();
                    return;
                }
                has_current_ = true;
                current_index_ = index;
                current_item_ = *prepared_item;
                current_meta_ = *prepared_meta;
                emit_track_loaded(current_item_, current_meta_);
                emit_status("Playing " + current_item_.display_name());
                emit_changed();
            }
        );
        return;
    }

    if (item.is_cd_track) {
        const bool use_c2 = cd_use_c2();
        auto primed = std::make_shared<PrimedCdStream>();
        primed->use_c2 = use_c2;

        run_job(
            "DecodeTrack",
            [item, use_c2, primed](
                CancellationToken &cancel,
                const std::function<void(const std::string &)> &progress,
                std::string &err_out
            ) {
                std::string busy_by;
                if (!try_claim_optical_drive(item.cd_device, "direct CD playback", &busy_by)) {
                    err_out = "Optical drive " + item.cd_device + " is busy (" + busy_by +
                              "). Stop or finish that operation first.";
                    return;
                }
                primed->claimed_device = item.cd_device;
                auto fail_release = [&](const std::string &msg) {
                    if (!primed->claimed_device.empty()) {
                        release_optical_drive(primed->claimed_device, "direct CD playback");
                        primed->claimed_device.clear();
                    }
                    err_out = msg;
                };

                if (cancel.is_cancelled()) { fail_release({}); return; }
                progress("Preparing audio CD " + item.display_name() + "...");

                int32_t drive_st = 0;
                char derr[512]{};
                if (zlaf_cd_drive_status(item.cd_device.c_str(), &drive_st, derr, sizeof(derr)) != ZLAF_OK ||
                    drive_st != ZLAF_CD_STATUS_DISC_READY) {
                    fail_release("No ready audio CD in " + item.cd_device + ".");
                    return;
                }
                if (cancel.is_cancelled()) { fail_release({}); return; }

                zlaf_cd_toc_t live_toc{};
                if (zlaf_cd_read_toc(item.cd_device.c_str(), &live_toc, derr, sizeof(derr)) != ZLAF_OK) {
                    fail_release(derr[0] ? std::string(derr) : "Failed reading audio CD TOC.");
                    return;
                }

                CdDiscToc check_toc;
                check_toc.device = item.cd_device;
                check_toc.audio_leadout_lba = live_toc.audio_leadout_lba;
                for (int i = 0; i < live_toc.track_count; ++i) {
                    if (live_toc.tracks[i].is_data) continue;
                    check_toc.tracks.push_back(CdTrackEntry{
                        live_toc.tracks[i].track_number,
                        live_toc.tracks[i].start_lba,
                        live_toc.tracks[i].sectors,
                        live_toc.tracks[i].duration_sec,
                        {}
                    });
                }
                if (!item.disc_signature.empty() && check_toc.signature() != item.disc_signature) {
                    fail_release("The audio CD changed since scanning; rescan the disc before playing.");
                    return;
                }
                if (cancel.is_cancelled()) { fail_release({}); return; }

                if (use_c2) {
                    zlaf_cd_c2_probe_t c2p{};
                    if (zlaf_cd_probe_c2(item.cd_device.c_str(), item.start_lba, &c2p) != ZLAF_OK || !c2p.supported) {
                        const std::string detail = c2p.detail[0] ? c2p.detail : "drive rejected the probe";
                        fail_release(
                            "Direct CD C2 reads unavailable: " + detail +
                            ". No silent fallback or error concealment was used; "
                            "disable 'C2 error pointers' in Settings > Playback > CD playback if your drive or USB bridge rejects C2 reads."
                        );
                        return;
                    }
                }
                if (cancel.is_cancelled()) { fail_release({}); return; }

                const int32_t prime_cnt = std::min<int32_t>(16, std::max<int32_t>(1, item.sectors));
                std::vector<uint8_t> prime_pcm(static_cast<size_t>(prime_cnt) * ZLAF_CD_SECTOR_BYTES);
                std::vector<uint8_t> prime_c2(static_cast<size_t>(prime_cnt) * ZLAF_CD_C2_BYTES, 0);
                int rrc = zlaf_cd_read_sectors_raw(
                    item.cd_device.c_str(),
                    item.start_lba,
                    prime_cnt,
                    use_c2 ? 1 : 0,
                    prime_pcm.data(),
                    use_c2 ? prime_c2.data() : nullptr,
                    derr,
                    sizeof(derr)
                );
                if (rrc == ZLAF_OK && use_c2) {
                    for (size_t bi = 0; bi < prime_c2.size(); ++bi) {
                        if (prime_c2[bi] != 0) {
                            rrc = ZLAF_ERR_IO;
                            const int32_t flag_lba = item.start_lba + static_cast<int32_t>(bi / ZLAF_CD_C2_BYTES);
                            std::snprintf(derr, sizeof(derr), "Unresolved hardware C2 error pointer at LBA %d", static_cast<int>(flag_lba));
                            break;
                        }
                    }
                }
                if (rrc != ZLAF_OK) {
                    fail_release(
                        "Unrecoverable CD read error near LBA " + std::to_string(item.start_lba) +
                        " (" + derr + "); direct CD playback stopped without error concealment."
                    );
                    return;
                }
                if (cancel.is_cancelled()) { fail_release({}); return; }
                primed->prime_pcm = std::move(prime_pcm);
                primed->prime_sectors = prime_cnt;
            },
            [this, item, index, primed, play_gen]() {
                if (closing_.load() || stop_requested_.load() || playback_generation_.load() != play_gen) {
                    if (!primed->claimed_device.empty()) {
                        release_optical_drive(primed->claimed_device, "direct CD playback");
                        primed->claimed_device.clear();
                    }
                    return;
                }
                TrackMetadataInfo cd_meta;
                std::string err;
                if (!start_primed_cd_stream(item, *primed, cd_meta, err)) {
                    clear_current_track_state();
                    emit_job_failed(err);
                    emit_changed();
                    return;
                }
                if (stop_requested_.load() || playback_generation_.load() != play_gen) {
                    stop_playback_stream();
                    return;
                }
                has_current_ = true;
                current_index_ = index;
                current_item_ = item;
                current_meta_ = cd_meta;
                emit_track_loaded(current_item_, current_meta_);
                emit_status("Playing " + current_item_.display_name());
                emit_changed();
            }
        );
        return;
    }

    auto decoded_pcm = std::make_shared<std::vector<uint8_t>>();
    auto decoded_meta = std::make_shared<TrackMetadataInfo>();

    run_job(
        "DecodeTrack",
        [item, decoded_pcm, decoded_meta](
            CancellationToken &cancel,
            const std::function<void(const std::string &)> &progress,
            std::string &err_out
        ) {
            progress("Decoding " + item.display_name() + "...");
            zlaf_decoded_audio_t dec{};
            char err[512]{};
            const int rc = zlaf_decode_any_audio_file(item.file_path.c_str(), 0, &cancel.c_flag, &dec, err, sizeof(err));
            if (rc != ZLAF_OK) {
                if (rc == ZLAF_ERR_CANCELLED || cancel.is_cancelled()) return;
                err_out = err[0] ? std::string(err) : (std::string("Decode failed: ") + zlaf_status_message(rc));
                return;
            }
            if (dec.pcm_data == nullptr || dec.pcm_len == 0 ||
                dec.info.sample_rate == 0 || dec.info.channels == 0 ||
                dec.info.sample_width < 1 || dec.info.sample_width > 4) {
                zlaf_free_decoded_audio(&dec);
                err_out = "Audio file '" + item.display_name() + "' contains no playable PCM frames.";
                return;
            }
            const size_t dec_fb = static_cast<size_t>(dec.info.channels) * static_cast<size_t>(dec.info.sample_width);
            if (dec.pcm_len < dec_fb) {
                zlaf_free_decoded_audio(&dec);
                err_out = "Audio file '" + item.display_name() + "' contains zero complete audio frames.";
                return;
            }
            decoded_meta->sample_rate = dec.info.sample_rate;
            decoded_meta->channels = dec.info.channels;
            decoded_meta->sample_width = dec.info.sample_width;
            decoded_meta->duration_sec = dec.info.duration_sec;
            decoded_meta->mode_label = dec.info.mode_label[0] ? dec.info.mode_label : "Audio";
            decoded_meta->encoder_generation = trim_ascii(dec.info.encoder_generation);
            decoded_meta->encoder_backend = trim_ascii(dec.info.encoder_backend);
            decoded_meta->encoder_mode = trim_ascii(dec.info.encoder_mode);
            decoded_meta->num_frames = dec.info.num_frames;
            decoded_meta->container_version_num = dec.info.version > 0 ? static_cast<uint32_t>(dec.info.version) : 0;
            if (dec.info.version > 0) decoded_meta->container_version = "v" + std::to_string(dec.info.version);
            if (ascii_iequals(decoded_meta->encoder_generation, "V6")) decoded_meta->container_version = "v6";
            if (dec.info.sample_width > 0) decoded_meta->bits_per_sample = static_cast<uint16_t>(dec.info.sample_width * 8);
            decoded_meta->raw_pcm_bytes = dec.pcm_len;
            decoded_meta->tags["title"] = path_to_u8(u8_to_path(item.file_path).stem());
            if (dec.info.tags_json && dec.info.tags_json_len > 0) {
                JsonValue doc;
                if (parse_json(std::string_view(dec.info.tags_json, dec.info.tags_json_len), doc) && doc.is_object()) {
                    for (const auto &[k, v] : doc.as_object()) {
                        const std::string val = trim_ascii(v.as_string());
                        if (!val.empty()) decoded_meta->tags[k] = val;
                    }
                }
            }
            if (decoded_meta->encoder_generation.empty()) decoded_meta->encoder_generation = trim_ascii(decoded_meta->tag_value("encoder_generation"));
            if (decoded_meta->encoder_backend.empty()) decoded_meta->encoder_backend = trim_ascii(decoded_meta->tag_value("encoder_backend"));
            if (decoded_meta->encoder_mode.empty()) decoded_meta->encoder_mode = trim_ascii(decoded_meta->tag_value("encoder_mode"));
            if (dec.info.artwork_data && dec.info.artwork_len > 0) {
                decoded_meta->art_bytes.assign(dec.info.artwork_data, dec.info.artwork_data + dec.info.artwork_len);
                decoded_meta->art_source = dec.info.artwork_source;
            }
            if (decoded_meta->art_bytes.empty()) {
                resolve_sidecar_7zart_artwork(item.file_path, *decoded_meta, true);
            }
            if (decoded_meta->art_bytes.empty()) {
                uint8_t *fart = nullptr;
                size_t flen = 0;
                char fsrc[64]{};
                char fmime[32]{};
                if (zlaf_find_folder_artwork(item.file_path.c_str(), &fart, &flen, fsrc, sizeof(fsrc), fmime, sizeof(fmime)) == ZLAF_OK &&
                    fart && flen > 0) {
                    decoded_meta->art_bytes.assign(fart, fart + flen);
                    decoded_meta->art_source = fsrc;
                    zlaf_free_buffer(fart);
                }
            }
            if (decoded_meta->art_bytes.empty()) {
                resolve_sibling_album_artwork(item.file_path, *decoded_meta);
            }
            decoded_pcm->assign(dec.pcm_data, dec.pcm_data + dec.pcm_len);
            enrich_track_file_metrics(*decoded_meta, item.file_path);
            zlaf_free_decoded_audio(&dec);
        },
        [this, item, index, decoded_pcm, decoded_meta, play_gen]() {
            if (closing_.load() || stop_requested_.load() || playback_generation_.load() != play_gen) {
                return;
            }
            if (!start_pcm_stream(item, *decoded_meta, std::move(*decoded_pcm))) {
                return;
            }
            if (stop_requested_.load() || playback_generation_.load() != play_gen) {
                stop_playback_stream();
                return;
            }
            has_current_ = true;
            current_index_ = index;
            current_item_ = item;
            current_meta_ = *decoded_meta;
            emit_track_loaded(current_item_, current_meta_);
            emit_status("Playing " + current_item_.display_name());
            emit_changed();
        }
    );
}

bool PlayerController::start_pcm_stream(
    const QueueItem &item,
    const TrackMetadataInfo &meta,
    std::vector<uint8_t> &&pcm
) {
    stop_playback_stream();

    const size_t frame_bytes_chk = static_cast<size_t>(meta.channels) * static_cast<size_t>(meta.sample_width);
    if (meta.sample_rate == 0 || meta.channels == 0 ||
        meta.sample_width < 1 || meta.sample_width > 4 ||
        frame_bytes_chk == 0 || pcm.size() < frame_bytes_chk) {
        clear_current_track_state();
        last_output_status_ = "Output error: audio file contains no playable PCM frames.";
        emit_job_failed("Audio file '" + item.display_name() + "' contains no playable PCM frames.");
        emit_changed();
        return false;
    }

    std::string dev_key_snap;
    bool excl_snap = false;
    bool cd_bypass_snap = true;
    double vol_snap = 0.70;
    {
        std::lock_guard<std::mutex> lk(dsp_mutex_);
        dev_key_snap = trim_ascii(device_key_);
        excl_snap = exclusive_;
        cd_bypass_snap = cd_dsp_bypass_;
        vol_snap = volume_;
    }

    join_pending_handback(dev_key_snap);

    zlaf_audio_stream_config_t cfg{};
    cfg.device_hw_id = dev_key_snap.empty() ? nullptr : dev_key_snap.c_str();
    cfg.sample_rate = meta.sample_rate;
    cfg.channels = meta.channels;
    cfg.sample_width = meta.sample_width;
    cfg.exclusive_bitperfect = excl_snap ? 1 : 0;
    cfg.buffer_ms = 240;

    zlaf_audio_stream_state_t st_info{};
    char err[512]{};
    const int rc = zlaf_audio_stream_open(&cfg, &audio_stream_, &st_info, err, sizeof(err));
    if (rc != ZLAF_OK || !audio_stream_) {
        const std::string msg = err[0] ? std::string(err) : ("Audio output open failed (" + std::string(zlaf_status_message(rc)) + ")");
        clear_current_track_state();
        last_output_status_ = "Output error: " + msg;
        emit_job_failed(msg);
        emit_changed();
        return false;
    }

    const std::string active_dev = st_info.active_device_name[0] ? st_info.active_device_name : "System default output";
    if (st_info.active_exclusive != 0) {
        std::lock_guard<std::mutex> lk(dsp_mutex_);
        last_exclusive_hw_id_ = st_info.active_device_hw_id[0] ? st_info.active_device_hw_id : dev_key_snap;
    }
    active_supports_hw_volume_.store(st_info.supports_hardware_volume != 0, std::memory_order_release);
    last_rendered_frames_ = 0;
    last_render_progress_us_ = steady_micros();
    sink_stall_warned_ = false;
    const bool bypass_dsp = excl_snap || (item.is_cd_track && cd_bypass_snap);
    const bool hw_vol_ok = st_info.active_bitperfect != 0 && st_info.supports_hardware_volume != 0;
    if (st_info.active_bitperfect) {
        last_output_status_ = "Exclusive (bit-perfect): " + std::to_string(st_info.stream_sample_rate) + " Hz / " +
                              std::to_string(st_info.stream_valid_bits) + "-bit -> " + active_dev + " (" + st_info.backend_label +
                              (hw_vol_ok ? "; hardware DAC volume active" : "; fixed 1:1 PCM, no hardware volume") + ")";
    } else {
        last_output_status_ = "Shared: " + std::to_string(st_info.stream_sample_rate) + " Hz -> " + active_dev +
                              " (" + st_info.backend_label + "; OS mixer active; not bit-perfect)";
    }
    zlaf_audio_stream_set_volume(audio_stream_, (bypass_dsp && !hw_vol_ok) ? 1.0f : static_cast<float>(vol_snap));

    {
        std::lock_guard<std::mutex> lk(pcm_mutex_);
        active_pcm_ = std::move(pcm);
        active_pcm_base_frame_ = 0;
        /* Full-file PCM is already retained in active_pcm_; rolling viz history is for CD/streaming. */
        clear_viz_pcm_history_unlocked();
        stream_fatal_error_.clear();
    }

    seek_generation_.fetch_add(1, std::memory_order_acq_rel);
    set_active_track_audible_state(false, 0, 0, 0, meta.sample_rate, meta.duration_sec, 0.0, meta.duration_sec);
    played_frames_.store(0);
    seek_target_frame_.store(-1);
    reset_audible_cursor(0);
    stream_abort_.store(false);
    stream_eof_.store(false);
    playing_.store(true);
    paused_.store(false);

    const uint32_t sr = meta.sample_rate;
    const uint16_t ch = meta.channels;
    const uint16_t sw = meta.sample_width;
    const bool is_cd = item.is_cd_track;
    const QueueItem item_copy = item;
    const TrackMetadataInfo meta_copy = meta;
    const int queue_idx_copy = current_index_;

    feeder_thread_ = std::jthread([this, sr, ch, sw, is_cd, item_copy, meta_copy, queue_idx_copy]() {
        const size_t frame_bytes = static_cast<size_t>(ch) * sw;
        if (frame_bytes == 0) return;

        static constexpr std::array<double, 10> kEqFreqs = {
            31.0, 62.0, 125.0, 250.0, 500.0, 1000.0, 2000.0, 4000.0, 8000.0, 16000.0
        };
        std::array<BiquadFilter, 10> filters;
        std::array<int, 10> last_gains{};
        last_gains.fill(999);

        uint64_t total_frames = 0;
        {
            std::lock_guard<std::mutex> lk(pcm_mutex_);
            total_frames = active_pcm_.size() / frame_bytes;
        }

        uint64_t cursor = 0;
        uint32_t microfade_cursor = 64; /* Active (0..63) only immediately after an explicit seek */
        std::vector<uint8_t> dsp_buf(2048 * frame_bytes);

        while (!stream_abort_.load(std::memory_order_relaxed)) {
            const int64_t seek_req = seek_target_frame_.exchange(-1);
            if (seek_req >= 0) {
                cursor = std::min<uint64_t>(static_cast<uint64_t>(seek_req), total_frames);
                played_frames_.store(cursor, std::memory_order_relaxed);
                for (auto &f : filters) f.reset_state();
                microfade_cursor = 0;
            }
            const uint64_t chunk_seek_gen = seek_generation_.load(std::memory_order_acquire);
            if (paused_.load(std::memory_order_relaxed)) {
                std::this_thread::sleep_for(std::chrono::milliseconds(15));
                continue;
            }
            if (cursor >= total_frames) {
                bool loop_one = false;
                {
                    std::lock_guard<std::mutex> lk(dsp_mutex_);
                    loop_one = (loop_mode_ == "one");
                }
                if (loop_one && total_frames > 0) {
                    cursor = 0;
                    seek_generation_.fetch_add(1, std::memory_order_acq_rel);
                    played_frames_.store(0, std::memory_order_relaxed);
                    reset_audible_cursor(0);
                    for (auto &f : filters) f.reset_state();
                    continue;
                }
                stream_eof_.store(true);
                break;
            }

            const size_t chunk_frames = static_cast<size_t>(std::min<uint64_t>(2048, total_frames - cursor));
            bool excl_snap = false;
            bool cd_bypass_snap = true;
            bool eq_en = false;
            bool shuf_snap = false;
            std::string rg_mode_snap;
            bool limiter_snap = true;
            std::array<int, 10> gains_snap{};
            {
                std::lock_guard<std::mutex> lk(dsp_mutex_);
                excl_snap = exclusive_;
                cd_bypass_snap = cd_dsp_bypass_;
                eq_en = eq_enabled_;
                shuf_snap = shuffle_;
                rg_mode_snap = replaygain_mode_;
                limiter_snap = true_peak_limiter_;
                gains_snap = eq_gains_db_;
            }
            const bool bypass = should_bypass_all_dsp(excl_snap, is_cd, cd_bypass_snap);
            bool use_eq = !bypass && eq_en;
            if (use_eq) {
                bool any_nz = false;
                for (int g : gains_snap) {
                    if (g != 0) { any_nz = true; break; }
                }
                use_eq = any_nz;
            }

            ReplayGainResolution rg_res;
            if (!bypass && rg_mode_snap != "off") {
                AudioQueue snap_q;
                {
                    std::lock_guard<std::mutex> lk(queue_snap_mutex_);
                    snap_q.items = queue_snapshot_;
                }
                rg_res = resolve_replaygain_for_queue_item(
                    rg_mode_snap, excl_snap, cd_bypass_snap, shuf_snap,
                    &snap_q, queue_idx_copy, item_copy, &meta_copy
                );
            }
            const bool need_post_dsp = !bypass && (rg_res.active || microfade_cursor < 64u);

            const uint8_t *src_ptr = nullptr;
            bool used_dsp_buf = false;
            {
                std::lock_guard<std::mutex> lk(pcm_mutex_);
                if (cursor * frame_bytes + chunk_frames * frame_bytes > active_pcm_.size()) break;
                src_ptr = active_pcm_.data() + cursor * frame_bytes;
                if (use_eq) {
                    if (gains_snap != last_gains) {
                        last_gains = gains_snap;
                        for (size_t b = 0; b < 10; ++b) {
                            filters[b].configure_peaking(sr, kEqFreqs[b], 1.41, static_cast<double>(last_gains[b]));
                        }
                    }
                    dsp_buf.resize(chunk_frames * frame_bytes);
                    for (size_t f = 0; f < chunk_frames; ++f) {
                        for (uint16_t c = 0; c < ch; ++c) {
                            const size_t off = (f * ch + c) * sw;
                            double v = read_pcm_norm(src_ptr + off, sw);
                            for (size_t b = 0; b < 10; ++b) {
                                if (last_gains[b] != 0) v = filters[b].process(c, v);
                            }
                            write_pcm_norm(dsp_buf.data() + off, sw, v);
                        }
                    }
                    used_dsp_buf = true;
                } else if (need_post_dsp) {
                    dsp_buf.assign(src_ptr, src_ptr + chunk_frames * frame_bytes);
                    used_dsp_buf = true;
                }
            }

            if (used_dsp_buf && need_post_dsp) {
                apply_shared_replaygain_and_microfade_pcm(
                    dsp_buf.data(),
                    chunk_frames,
                    sr,
                    ch,
                    sw,
                    excl_snap,
                    is_cd,
                    cd_bypass_snap,
                    rg_res.active,
                    rg_res.gain_db,
                    limiter_snap,
                    microfade_cursor,
                    64u
                );
            }

            const uint8_t *write_ptr = used_dsp_buf ? dsp_buf.data() : src_ptr;
            const size_t total_chunk_bytes = chunk_frames * frame_bytes;
            size_t written_bytes = 0;
            while (written_bytes < total_chunk_bytes &&
                   !stream_abort_.load(std::memory_order_relaxed) &&
                   !paused_.load(std::memory_order_relaxed)) {
                size_t wb = 0;
                const int wrc = zlaf_audio_stream_write_pcm(
                    audio_stream_,
                    write_ptr + written_bytes,
                    total_chunk_bytes - written_bytes,
                    &wb
                );
                if (wrc != ZLAF_OK && wrc != ZLAF_ERR_CANCELLED) {
                    zlaf_audio_stream_state_t st{};
                    const bool has_detail = (zlaf_audio_stream_get_state(audio_stream_, &st) == ZLAF_OK && st.last_error[0] != '\0');
                    std::lock_guard<std::mutex> lk(pcm_mutex_);
                    stream_fatal_error_ = has_detail
                        ? (std::string(st.last_error) + " Playback stopped without silent device fallback.")
                        : "Hardware audio stream reported a device error; playback stopped without fallback.";
                    stream_abort_.store(true);
                    break;
                }
                if (wb == 0) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(8));
                    continue;
                }
                written_bytes += wb;
                if (seek_generation_.load(std::memory_order_acquire) == chunk_seek_gen) {
                    played_frames_.store(cursor + (written_bytes / frame_bytes), std::memory_order_relaxed);
                }
                if (seek_target_frame_.load(std::memory_order_relaxed) >= 0) break;
            }
            cursor += (written_bytes / frame_bytes);
            if (seek_generation_.load(std::memory_order_acquire) == chunk_seek_gen) {
                played_frames_.store(cursor, std::memory_order_relaxed);
            }
        }
    });

    return true;
}

bool PlayerController::perform_in_stream_v6_seek(
    int new_queue_index,
    const QueueItem &new_item,
    const TrackMetadataInfo &new_meta,
    uint64_t target_container_sample,
    bool emit_loaded_if_track_changed
) {
    if (!audio_stream_ || !is_v6_stream_ || !active_v6_container_) {
        return false;
    }
    const uint64_t track_len = (new_item.end_sample > new_item.start_sample)
                                   ? (new_item.end_sample - new_item.start_sample)
                                   : 0ULL;
    uint64_t clamped_sample = std::max(target_container_sample, new_item.start_sample);
    if (track_len > 0 && clamped_sample > new_item.end_sample) {
        clamped_sample = new_item.end_sample;
    }
    const uint64_t rel_frames = clamped_sample - new_item.start_sample;

    auto cmd = std::make_shared<V6SeekCommand>();
    cmd->queue_index = new_queue_index;
    cmd->item = new_item;
    cmd->meta = new_meta;
    cmd->target_container_sample = clamped_sample;

    const double preceding_sec = active_v6_container_
                                     ? compute_track_preceding_duration_seconds(*active_v6_container_, new_item.album_track_vec_index)
                                     : 0.0;
    const double album_dur_sec = active_v6_container_
                                     ? compute_container_duration_seconds(*active_v6_container_)
                                     : new_meta.duration_sec;

    set_active_track_audible_state(
        true,
        0,
        new_item.start_sample,
        new_item.end_sample,
        new_meta.sample_rate,
        new_meta.duration_sec,
        preceding_sec,
        album_dur_sec
    );
    {
        std::lock_guard<std::mutex> lk(boundary_mutex_);
        const uint64_t new_gen = seek_generation_.fetch_add(1, std::memory_order_acq_rel) + 1;
        cmd->seek_gen = new_gen;
        pending_boundaries_.clear();
        pending_v6_seek_ = std::move(cmd);
        played_frames_.store(rel_frames, std::memory_order_release);
        reset_audible_cursor(rel_frames);
    }

    zlaf_audio_stream_flush(audio_stream_);
    {
        std::lock_guard<std::mutex> lk(pcm_mutex_);
        clear_viz_pcm_history_unlocked();
        ensure_viz_pcm_capacity_unlocked(new_meta.sample_rate, new_meta.channels, new_meta.sample_width);
        active_pcm_.clear();
        active_pcm_base_frame_ = rel_frames;
    }

    const bool track_changed = !has_current_ ||
                               current_index_ != new_queue_index ||
                               current_item_.identity() != new_item.identity();
    has_current_ = true;
    current_index_ = new_queue_index;
    current_item_ = new_item;
    current_meta_ = new_meta;
    if (emit_loaded_if_track_changed && track_changed) {
        emit_track_loaded(current_item_, current_meta_);
    }
    return true;
}

bool PlayerController::start_v6_container_stream(
    int queue_index,
    const QueueItem &item,
    const TrackMetadataInfo &meta,
    std::shared_ptr<const ContainerHandle> container,
    uint64_t initial_container_sample
) {
    stop_playback_stream();
    if (!container) {
        clear_current_track_state();
        emit_job_failed("Invalid 7ZLAF container handle.");
        emit_changed();
        return false;
    }
    const bool is_v7 = (container->probe.version == 7);
    const char *ver_tag = is_v7 ? "7ZLAF v7" : "7ZLAF v6";
    if (meta.sample_rate == 0 || meta.channels == 0 || meta.sample_width < 1 || meta.sample_width > 4) {
        clear_current_track_state();
        emit_job_failed(std::string("Invalid ") + ver_tag + " audio stream format.");
        emit_changed();
        return false;
    }
    if (item.end_sample <= item.start_sample) {
        clear_current_track_state();
        emit_job_failed(std::string(ver_tag) + " track '" + item.display_name() + "' has zero playable duration.");
        emit_changed();
        return false;
    }

    struct UnifiedContainerReader {
        zlaf_album_reader_t *v6 = nullptr;
        zlaf_v7_reader_t *v7 = nullptr;
        bool is_v7 = false;

        int seek(uint64_t sample_index) const {
            return v7 ? zlaf_v7_reader_seek(v7, sample_index)
                      : zlaf_album_reader_seek(v6, sample_index);
        }
        int read(uint8_t *out_pcm, uint32_t max_frames, uint32_t *out_frames_read) const {
            return v7 ? zlaf_v7_reader_read(v7, out_pcm, max_frames, out_frames_read)
                      : zlaf_album_reader_read(v6, out_pcm, max_frames, out_frames_read);
        }
        void close() {
            if (v7) {
                zlaf_v7_close(v7);
                v7 = nullptr;
            }
            if (v6) {
                zlaf_album_close(v6);
                v6 = nullptr;
            }
        }
    };

    auto raw_reader = std::make_shared<UnifiedContainerReader>();
    raw_reader->is_v7 = is_v7;
    char rerr[512]{};
    int orc = ZLAF_OK;
    if (is_v7) {
        /* Universal V7 playback is always enabled regardless of Developer Mode;
         * honour developer/v7_decode_workers whenever configured (0 = auto cores). */
        const int32_t v7_workers = settings_store_
                                       ? static_cast<int32_t>(settings_store_->get_v7_decode_workers())
                                       : 0;
        orc = zlaf_v7_open_file(container->file_path.c_str(), v7_workers, &raw_reader->v7, rerr, sizeof(rerr));
    } else {
        orc = zlaf_album_open(container->file_path.c_str(), &raw_reader->v6, rerr, sizeof(rerr));
    }
    if (orc != ZLAF_OK || (!raw_reader->v6 && !raw_reader->v7)) {
        const std::string msg = rerr[0]
            ? std::string(rerr)
            : (std::string("Failed opening ") + ver_tag + " container stream (" +
               std::string(zlaf_status_message(orc)) + ")");
        clear_current_track_state();
        emit_job_failed(msg);
        emit_changed();
        return false;
    }

    std::string dev_key_snap;
    bool excl_snap = false;
    double vol_snap = 0.70;
    {
        std::lock_guard<std::mutex> lk(dsp_mutex_);
        dev_key_snap = trim_ascii(device_key_);
        excl_snap = exclusive_;
        vol_snap = volume_;
    }

    join_pending_handback(dev_key_snap);

    zlaf_audio_stream_config_t cfg{};
    cfg.device_hw_id = dev_key_snap.empty() ? nullptr : dev_key_snap.c_str();
    cfg.sample_rate = meta.sample_rate;
    cfg.channels = meta.channels;
    cfg.sample_width = meta.sample_width;
    cfg.exclusive_bitperfect = excl_snap ? 1 : 0;
    cfg.buffer_ms = 240;

    zlaf_audio_stream_state_t st_info{};
    char err[512]{};
    const int rc = zlaf_audio_stream_open(&cfg, &audio_stream_, &st_info, err, sizeof(err));
    if (rc != ZLAF_OK || !audio_stream_) {
        raw_reader->close();
        const std::string msg = err[0]
            ? std::string(err)
            : ("Audio output open failed (" + std::string(zlaf_status_message(rc)) + ")");
        clear_current_track_state();
        last_output_status_ = "Output error: " + msg;
        emit_job_failed(msg);
        emit_changed();
        return false;
    }

    const std::string active_dev = st_info.active_device_name[0] ? st_info.active_device_name : "System default output";
    if (st_info.active_exclusive != 0) {
        std::lock_guard<std::mutex> lk(dsp_mutex_);
        last_exclusive_hw_id_ = st_info.active_device_hw_id[0] ? st_info.active_device_hw_id : dev_key_snap;
    }
    active_supports_hw_volume_.store(st_info.supports_hardware_volume != 0, std::memory_order_release);
    last_rendered_frames_ = 0;
    last_render_progress_us_ = steady_micros();
    sink_stall_warned_ = false;
    const bool bypass_dsp = should_bypass_all_dsp(excl_snap, false, false);
    const bool hw_vol_ok = st_info.active_bitperfect != 0 && st_info.supports_hardware_volume != 0;
    if (st_info.active_bitperfect) {
        last_output_status_ = "Exclusive (bit-perfect): " + std::to_string(st_info.stream_sample_rate) + " Hz / " +
                              std::to_string(st_info.stream_valid_bits) + "-bit -> " + active_dev + " (" + st_info.backend_label +
                              (hw_vol_ok ? "; hardware DAC volume active" : "; fixed 1:1 PCM, no hardware volume") + ")";
    } else {
        last_output_status_ = "Shared: " + std::to_string(st_info.stream_sample_rate) + " Hz -> " + active_dev +
                              " (" + st_info.backend_label + "; OS mixer active; not bit-perfect)";
    }
    zlaf_audio_stream_set_volume(audio_stream_, (bypass_dsp && !hw_vol_ok) ? 1.0f : static_cast<float>(vol_snap));
    if (is_v7) {
        const int32_t v7_workers = settings_store_ ? static_cast<int32_t>(settings_store_->get_v7_decode_workers()) : 0;
        const std::string prof_str = meta.encoder_mode.empty() ? std::string("Cov-LPC") : meta.encoder_mode;
        emit_status(
            "[V7 DECODER] Opened " + container->file_path + ": 7ZLAF v7 (" +
            std::to_string(container->tracks.size()) + " track(s), " +
            std::to_string(container->probe.chunk_count) + " ZCK v7 chunks, " +
            prof_str + ", SIMD " + zlaf_v7_simd_isa() + ", workers=" +
            (v7_workers <= 0 ? std::string("auto") : std::to_string(v7_workers)) +
            ", header CRC-32 OK)"
        );
    }

    const uint64_t clamped_init = std::clamp(
        initial_container_sample,
        item.start_sample,
        std::max(item.start_sample, item.end_sample)
    );
    raw_reader->seek(clamped_init);
    const uint64_t init_rel = clamped_init - item.start_sample;

    const double preceding_sec = compute_track_preceding_duration_seconds(*container, item.album_track_vec_index);
    const double album_dur_sec = compute_container_duration_seconds(*container);

    is_v6_stream_ = true;
    active_v6_container_ = container;
    set_active_track_audible_state(
        true,
        0,
        item.start_sample,
        item.end_sample,
        meta.sample_rate,
        meta.duration_sec,
        preceding_sec,
        album_dur_sec
    );

    {
        std::lock_guard<std::mutex> lk(boundary_mutex_);
        pending_boundaries_.clear();
        pending_v6_seek_.reset();
    }
    {
        std::lock_guard<std::mutex> lk(pcm_mutex_);
        active_pcm_.clear();
        active_pcm_base_frame_ = init_rel;
        clear_viz_pcm_history_unlocked();
        ensure_viz_pcm_capacity_unlocked(meta.sample_rate, meta.channels, meta.sample_width);
        stream_fatal_error_.clear();
    }

    seek_generation_.fetch_add(1, std::memory_order_acq_rel);
    played_frames_.store(init_rel, std::memory_order_release);
    seek_target_frame_.store(-1);
    reset_audible_cursor(init_rel);
    stream_abort_.store(false);
    stream_eof_.store(false);
    playing_.store(true);
    paused_.store(false);

    const uint32_t sr = meta.sample_rate;
    const uint16_t ch = meta.channels;
    const uint16_t sw = meta.sample_width;

    feeder_thread_ = std::jthread([
        this,
        raw_reader,
        sr,
        ch,
        sw,
        init_q_idx = queue_index,
        init_item = item,
        init_meta = meta,
        clamped_init,
        init_rel
    ]() mutable {
        struct ScopedReader {
            std::shared_ptr<UnifiedContainerReader> ptr;
            ~ScopedReader() {
                if (ptr) ptr->close();
            }
        } reader{raw_reader};

        const size_t frame_bytes = static_cast<size_t>(ch) * sw;
        if (frame_bytes == 0) return;

        static constexpr std::array<double, 10> kEqFreqs = {
            31.0, 62.0, 125.0, 250.0, 500.0, 1000.0, 2000.0, 4000.0, 8000.0, 16000.0
        };
        std::array<BiquadFilter, 10> filters;
        std::array<int, 10> last_gains{};
        last_gains.fill(999);

        int feeder_q_idx = init_q_idx;
        QueueItem feeder_item = init_item;
        TrackMetadataInfo feeder_meta = init_meta;
        uint64_t track_end_sample = feeder_item.end_sample;
        uint64_t container_cursor = clamped_init;
        uint64_t stream_cursor = init_rel;
        uint32_t microfade_cursor = 64u;

        constexpr uint32_t kChunkFrames = 2048u;
        std::vector<uint8_t> read_buf(kChunkFrames * frame_bytes);
        std::vector<uint8_t> dsp_buf(kChunkFrames * frame_bytes);

        while (!stream_abort_.load(std::memory_order_relaxed)) {
            /* 1. Check pending explicit v6 seek command */
            std::shared_ptr<V6SeekCommand> seek_cmd;
            {
                std::lock_guard<std::mutex> lk(boundary_mutex_);
                if (pending_v6_seek_) {
                    seek_cmd = std::move(pending_v6_seek_);
                    pending_v6_seek_.reset();
                }
            }
            if (seek_cmd) {
                feeder_q_idx = seek_cmd->queue_index;
                feeder_item = std::move(seek_cmd->item);
                feeder_meta = std::move(seek_cmd->meta);
                track_end_sample = feeder_item.end_sample;
                container_cursor = seek_cmd->target_container_sample;
                stream_cursor = (container_cursor > feeder_item.start_sample)
                                    ? (container_cursor - feeder_item.start_sample)
                                    : 0ULL;
                // #84: Flush on the feeder thread after exiting the previous chunk write loop
                // so zero stale pre-seek frames can sneak into the SPSC ring.
                if (audio_stream_) {
                    zlaf_audio_stream_flush(audio_stream_);
                }
                reader.ptr->seek(container_cursor);
                for (auto &f : filters) f.reset_state();
                microfade_cursor = 0u;
                if (reader.ptr->is_v7) {
                    emit_status(
                        "[V7 DECODER] Seek -> track " + std::to_string(feeder_item.track_number) +
                        " sample " + std::to_string(container_cursor) + " (O(log N) seek table + CRC-32 verified)"
                    );
                }
                bool superseded = false;
                {
                    std::lock_guard<std::mutex> lk(boundary_mutex_);
                    if (pending_v6_seek_ ||
                        seek_generation_.load(std::memory_order_acquire) != seek_cmd->seek_gen) {
                        superseded = true;
                    } else {
                        played_frames_.store(stream_cursor, std::memory_order_release);
                    }
                }
                if (superseded) {
                    continue;
                }
            }
            const uint64_t chunk_seek_gen = seek_cmd
                                                ? seek_cmd->seek_gen
                                                : seek_generation_.load(std::memory_order_acquire);

            if (paused_.load(std::memory_order_relaxed)) {
                std::this_thread::sleep_for(std::chrono::milliseconds(15));
                continue;
            }

            /* 2. Virtual track boundary handling (zero-seek gapless ContiguousSameContainer!) */
            if (container_cursor >= track_end_sample) {
                bool loop_one = false;
                bool shuf_snap = false;
                std::string lmode_snap;
                {
                    std::lock_guard<std::mutex> lk(dsp_mutex_);
                    loop_one = (loop_mode_ == "one");
                    shuf_snap = shuffle_;
                    lmode_snap = loop_mode_;
                }

                if (loop_one && track_end_sample > feeder_item.start_sample) {
                    reader.ptr->seek(feeder_item.start_sample);
                    container_cursor = feeder_item.start_sample;
                    TrackBoundaryEvent ev;
                    ev.boundary_stream_frame = stream_cursor;
                    ev.queue_index = feeder_q_idx;
                    ev.item = feeder_item;
                    ev.meta = feeder_meta;
                    ev.container_start_sample = feeder_item.start_sample;
                    ev.container_end_sample = feeder_item.end_sample;
                    ev.is_loop_wrap = true;
                    {
                        std::lock_guard<std::mutex> lk(boundary_mutex_);
                        pending_boundaries_.push_back(std::move(ev));
                    }
                    continue;
                }

                int next_idx = -1;
                QueueItem next_item;
                {
                    std::lock_guard<std::mutex> lk(queue_snap_mutex_);
                    next_idx = choose_next_index_from_snapshot(
                        queue_snapshot_, feeder_q_idx, 1, true, shuf_snap, lmode_snap
                    );
                    if (next_idx >= 0 && next_idx < static_cast<int>(queue_snapshot_.size())) {
                        next_item = queue_snapshot_[static_cast<size_t>(next_idx)];
                    } else {
                        next_idx = -1;
                    }
                }

                if (next_idx >= 0 && !next_item.unresolved) {
                    const TrackTransitionKind tkind = classify_transition(feeder_item, next_item);
                    if (tkind == TrackTransitionKind::ContiguousSameContainer ||
                        tkind == TrackTransitionKind::SeekSameContainer) {
                        if (tkind == TrackTransitionKind::SeekSameContainer) {
                            /* Non-contiguous jump in same container: seek reader without closing audio stream */
                            reader.ptr->seek(next_item.start_sample);
                            microfade_cursor = 0u;
                        }
                        /* For ContiguousSameContainer: ZERO seek, ZERO flush, ZERO stream reopen! */
                        container_cursor = next_item.start_sample;
                        track_end_sample = next_item.end_sample;
                        feeder_q_idx = next_idx;
                        feeder_item = next_item;
                        feeder_meta = build_container_track_metadata(
                            *feeder_item.album_container,
                            feeder_item.album_track_vec_index,
                            true
                        );

                        TrackBoundaryEvent ev;
                        ev.boundary_stream_frame = stream_cursor;
                        ev.queue_index = feeder_q_idx;
                        ev.item = feeder_item;
                        ev.meta = feeder_meta;
                        ev.container_start_sample = feeder_item.start_sample;
                        ev.container_end_sample = feeder_item.end_sample;
                        ev.is_loop_wrap = false;
                        {
                            std::lock_guard<std::mutex> lk(boundary_mutex_);
                            pending_boundaries_.push_back(std::move(ev));
                        }
                        continue;
                    }
                }

                stream_eof_.store(true);
                break;
            }

            /* 3. Stream next bounded PCM chunk from 7ZLAF v6/v7 reader */
            const uint32_t ask_frames = static_cast<uint32_t>(
                std::min<uint64_t>(kChunkFrames, track_end_sample - container_cursor)
            );
            uint32_t got_frames = 0;
            const int rrc = reader.ptr->read(read_buf.data(), ask_frames, &got_frames);
            if (rrc != ZLAF_OK) {
                std::lock_guard<std::mutex> lk(pcm_mutex_);
                stream_fatal_error_ = std::string(reader.ptr->is_v7 ? "7ZLAF v7" : "7ZLAF v6") +
                                      " container decode/CRC error (" +
                                      zlaf_status_message(rrc) + "); playback stopped.";
                stream_abort_.store(true);
                break;
            }
            if (got_frames == 0) {
                container_cursor = track_end_sample;
                continue;
            }

            const size_t chunk_bytes = static_cast<size_t>(got_frames) * frame_bytes;
            if (sw == 1) {
                /* Convert 8-bit unsigned [0..255] container PCM to signed int8 [-128..127] playback contract */
                for (size_t bi = 0; bi < chunk_bytes; ++bi) {
                    read_buf[bi] ^= 0x80u;
                }
            }

            {
                std::lock_guard<std::mutex> lk(pcm_mutex_);
                active_pcm_.assign(read_buf.data(), read_buf.data() + chunk_bytes);
                active_pcm_base_frame_ = stream_cursor;
                append_viz_pcm_history_unlocked(stream_cursor, read_buf.data(), got_frames, sr, ch, sw);
            }

            /* 4. Shared-mode DSP (EQ + ReplayGain 2.0 + -0.3 dBFS 4x limiter + 64-frame micro-fade) vs strict Exclusive bypass */
            bool excl_snap = false;
            bool eq_en = false;
            bool shuf_snap = false;
            std::string rg_mode_snap;
            bool limiter_snap = true;
            std::array<int, 10> gains_snap{};
            {
                std::lock_guard<std::mutex> lk(dsp_mutex_);
                excl_snap = exclusive_;
                eq_en = eq_enabled_;
                shuf_snap = shuffle_;
                rg_mode_snap = replaygain_mode_;
                limiter_snap = true_peak_limiter_;
                gains_snap = eq_gains_db_;
            }
            const bool bypass = should_bypass_all_dsp(excl_snap, false, false);
            bool use_eq = !bypass && eq_en;
            if (use_eq) {
                bool any_nz = false;
                for (int g : gains_snap) {
                    if (g != 0) { any_nz = true; break; }
                }
                use_eq = any_nz;
            }

            ReplayGainResolution rg_res;
            if (!bypass && rg_mode_snap != "off") {
                AudioQueue snap_q;
                {
                    std::lock_guard<std::mutex> lk(queue_snap_mutex_);
                    snap_q.items = queue_snapshot_;
                }
                rg_res = resolve_replaygain_for_queue_item(
                    rg_mode_snap, excl_snap, false, shuf_snap,
                    &snap_q, feeder_q_idx, feeder_item, &feeder_meta
                );
            }
            const bool need_post_dsp = !bypass && (rg_res.active || microfade_cursor < 64u);

            const uint8_t *write_ptr = read_buf.data();
            if (use_eq || need_post_dsp) {
                if (dsp_buf.size() < chunk_bytes) dsp_buf.resize(chunk_bytes);
                if (use_eq) {
                    if (gains_snap != last_gains) {
                        last_gains = gains_snap;
                        for (size_t b = 0; b < 10; ++b) {
                            filters[b].configure_peaking(sr, kEqFreqs[b], 1.41, static_cast<double>(last_gains[b]));
                        }
                    }
                    for (size_t f = 0; f < got_frames; ++f) {
                        for (uint16_t c = 0; c < ch; ++c) {
                            const size_t off = (f * ch + c) * sw;
                            double v = read_pcm_norm(read_buf.data() + off, sw);
                            for (size_t b = 0; b < 10; ++b) {
                                if (last_gains[b] != 0) v = filters[b].process(c, v);
                            }
                            write_pcm_norm(dsp_buf.data() + off, sw, v);
                        }
                    }
                } else {
                    std::memcpy(dsp_buf.data(), read_buf.data(), chunk_bytes);
                }

                if (need_post_dsp) {
                    apply_shared_replaygain_and_microfade_pcm(
                        dsp_buf.data(),
                        got_frames,
                        sr,
                        ch,
                        sw,
                        excl_snap,
                        false,
                        false,
                        rg_res.active,
                        rg_res.gain_db,
                        limiter_snap,
                        microfade_cursor,
                        64u
                    );
                }
                write_ptr = dsp_buf.data();
            }

            /* 5. Push PCM frames to hardware audio stream */
            size_t written_bytes = 0;
            bool interrupted_by_seek = false;
            while (written_bytes < chunk_bytes &&
                   !stream_abort_.load(std::memory_order_relaxed) &&
                   !paused_.load(std::memory_order_relaxed)) {
                {
                    std::lock_guard<std::mutex> lk(boundary_mutex_);
                    if (pending_v6_seek_) {
                        interrupted_by_seek = true;
                        break;
                    }
                }
                size_t wb = 0;
                const int wrc = zlaf_audio_stream_write_pcm(
                    audio_stream_,
                    write_ptr + written_bytes,
                    chunk_bytes - written_bytes,
                    &wb
                );
                if (wrc != ZLAF_OK && wrc != ZLAF_ERR_CANCELLED) {
                    zlaf_audio_stream_state_t st{};
                    const bool has_detail = (zlaf_audio_stream_get_state(audio_stream_, &st) == ZLAF_OK && st.last_error[0] != '\0');
                    std::lock_guard<std::mutex> lk(pcm_mutex_);
                    stream_fatal_error_ = has_detail
                        ? (std::string(st.last_error) + " Playback stopped without silent device fallback.")
                        : "Hardware audio stream reported a device error; playback stopped without fallback.";
                    stream_abort_.store(true);
                    break;
                }
                if (wb == 0) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(8));
                    continue;
                }
                written_bytes += wb;
                {
                    std::lock_guard<std::mutex> lk(boundary_mutex_);
                    if (!pending_v6_seek_ &&
                        seek_generation_.load(std::memory_order_acquire) == chunk_seek_gen) {
                        played_frames_.store(stream_cursor + (written_bytes / frame_bytes), std::memory_order_release);
                    }
                }
            }
            const uint64_t advanced = written_bytes / frame_bytes;
            stream_cursor += advanced;
            container_cursor += advanced;
            if (!interrupted_by_seek) {
                std::lock_guard<std::mutex> lk(boundary_mutex_);
                if (!pending_v6_seek_ &&
                    seek_generation_.load(std::memory_order_acquire) == chunk_seek_gen) {
                    played_frames_.store(stream_cursor, std::memory_order_release);
                }
            }
        }
    });

    return true;
}

bool PlayerController::start_primed_cd_stream(
    const QueueItem &item,
    PrimedCdStream &primed,
    TrackMetadataInfo &meta_out,
    std::string &err_out
) {
    stop_playback_stream();

    if (item.sectors <= 0 || primed.prime_pcm.empty()) {
        clear_current_track_state();
        err_out = "CD track contains no playable audio sectors.";
        return false;
    }

    std::string dev_key_snap;
    bool excl_snap = false;
    bool cd_bypass_snap = true;
    double vol_snap = 0.70;
    {
        std::lock_guard<std::mutex> lk(dsp_mutex_);
        dev_key_snap = trim_ascii(device_key_);
        excl_snap = exclusive_;
        cd_bypass_snap = cd_dsp_bypass_;
        vol_snap = volume_;
    }

    join_pending_handback(dev_key_snap);

    zlaf_audio_stream_config_t cfg{};
    cfg.device_hw_id = dev_key_snap.empty() ? nullptr : dev_key_snap.c_str();
    cfg.sample_rate = 44100;
    cfg.channels = 2;
    cfg.sample_width = 2;
    cfg.exclusive_bitperfect = excl_snap ? 1 : 0;
    cfg.buffer_ms = 320;

    zlaf_audio_stream_state_t st_info{};
    char aerr[512]{};
    if (zlaf_audio_stream_open(&cfg, &audio_stream_, &st_info, aerr, sizeof(aerr)) != ZLAF_OK || !audio_stream_) {
        clear_current_track_state();
        err_out = aerr[0] ? std::string(aerr) : "Failed opening audio endpoint for CD playback.";
        return false;
    }

    claimed_cd_device_ = primed.claimed_device;
    primed.claimed_device.clear();

    const std::string active_dev = st_info.active_device_name[0] ? st_info.active_device_name : "System default output";
    if (st_info.active_exclusive != 0) {
        std::lock_guard<std::mutex> lk(dsp_mutex_);
        last_exclusive_hw_id_ = st_info.active_device_hw_id[0] ? st_info.active_device_hw_id : dev_key_snap;
    }
    active_supports_hw_volume_.store(st_info.supports_hardware_volume != 0, std::memory_order_release);
    last_rendered_frames_ = 0;
    last_render_progress_us_ = steady_micros();
    sink_stall_warned_ = false;
    const bool bypass_dsp = excl_snap || cd_bypass_snap;
    const bool hw_vol_ok = st_info.active_bitperfect != 0 && st_info.supports_hardware_volume != 0;
    if (st_info.active_bitperfect) {
        last_output_status_ = "Exclusive (bit-perfect): 44100 Hz / 16-bit -> " + active_dev + " (" + st_info.backend_label +
                              (hw_vol_ok ? "; hardware DAC volume active" : "; fixed 1:1 PCM, no hardware volume") + ")";
    } else {
        last_output_status_ = "Shared: 44100 Hz -> " + active_dev + " (" + st_info.backend_label + "; OS mixer active; not bit-perfect)";
    }
    zlaf_audio_stream_set_volume(audio_stream_, (bypass_dsp && !hw_vol_ok) ? 1.0f : static_cast<float>(vol_snap));

    const bool use_c2 = primed.use_c2;
    meta_out.sample_rate = 44100;
    meta_out.channels = 2;
    meta_out.sample_width = 2;
    meta_out.duration_sec = static_cast<double>(item.sectors) / 75.0;
    meta_out.mode_label = use_c2 ? "Audio CD (16-bit C2)" : "Audio CD (16-bit)";
    if (item.title.empty()) {
        char tbuf[32]{};
        std::snprintf(tbuf, sizeof(tbuf), "Track %02d", item.track_number);
        meta_out.tags["title"] = tbuf;
    } else {
        meta_out.tags["title"] = item.title;
    }
    meta_out.tags["artist"] = item.artist;
    meta_out.tags["album"] = item.album;
    meta_out.tags["year"] = item.year;
    meta_out.art_bytes = item.art_bytes;

    std::vector<uint8_t> initial_pcm = std::move(primed.prime_pcm);
    const int32_t initial_sectors = primed.prime_sectors;
    {
        std::lock_guard<std::mutex> lk(pcm_mutex_);
        active_pcm_ = initial_pcm;
        active_pcm_base_frame_ = 0;
        clear_viz_pcm_history_unlocked();
        ensure_viz_pcm_capacity_unlocked(44100, 2, 2);
        if (!initial_pcm.empty()) {
            append_viz_pcm_history_unlocked(
                0,
                initial_pcm.data(),
                initial_pcm.size() / 4,
                44100,
                2,
                2
            );
        }
        stream_fatal_error_.clear();
    }

    seek_generation_.fetch_add(1, std::memory_order_acq_rel);
    set_active_track_audible_state(false, 0, 0, 0, 44100u, meta_out.duration_sec, 0.0, meta_out.duration_sec);
    played_frames_.store(0);
    seek_target_frame_.store(-1);
    reset_audible_cursor(0);
    stream_abort_.store(false);
    stream_eof_.store(false);
    playing_.store(true);
    paused_.store(false);

    const std::string dev_u8 = item.cd_device;
    const int32_t start_lba = item.start_lba;
    const int32_t total_sectors = item.sectors;

    feeder_thread_ = std::jthread([
        this, dev_u8, start_lba, total_sectors, use_c2, initial_pcm = std::move(initial_pcm), initial_sectors
    ]() mutable {
        constexpr uint64_t kFramesPerSector = 588;
        const uint64_t total_frames = static_cast<uint64_t>(total_sectors) * kFramesPerSector;
        uint64_t cursor_frame = 0;
        bool has_primed_chunk = !initial_pcm.empty() && initial_sectors > 0;
        std::vector<uint8_t> sec_buf(16 * ZLAF_CD_SECTOR_BYTES);
        std::vector<uint8_t> dsp_buf(16 * ZLAF_CD_SECTOR_BYTES);
        std::vector<uint8_t> c2_buf(16 * ZLAF_CD_C2_BYTES);

        static constexpr std::array<double, 10> kEqFreqs = {
            31.0, 62.0, 125.0, 250.0, 500.0, 1000.0, 2000.0, 4000.0, 8000.0, 16000.0
        };
        std::array<BiquadFilter, 10> filters;
        std::array<int, 10> last_gains{};
        last_gains.fill(999);

        while (!stream_abort_.load(std::memory_order_relaxed)) {
            const int64_t seek_req = seek_target_frame_.exchange(-1);
            if (seek_req >= 0) {
                has_primed_chunk = false;
                cursor_frame = std::min<uint64_t>(static_cast<uint64_t>(seek_req), total_frames);
                cursor_frame = (cursor_frame / kFramesPerSector) * kFramesPerSector;
                played_frames_.store(cursor_frame, std::memory_order_relaxed);
                {
                    std::lock_guard<std::mutex> lk(pcm_mutex_);
                    clear_viz_pcm_history_unlocked();
                    ensure_viz_pcm_capacity_unlocked(44100, 2, 2);
                    active_pcm_.clear();
                    active_pcm_base_frame_ = cursor_frame;
                }
                for (auto &f : filters) f.reset_state();
            }
            if (paused_.load(std::memory_order_relaxed)) {
                std::this_thread::sleep_for(std::chrono::milliseconds(15));
                continue;
            }
            const int32_t rel_sec = static_cast<int32_t>(cursor_frame / kFramesPerSector);
            if (rel_sec >= total_sectors) {
                bool loop_one = false;
                {
                    std::lock_guard<std::mutex> lk(dsp_mutex_);
                    loop_one = (loop_mode_ == "one");
                }
                if (loop_one && total_sectors > 0) {
                    cursor_frame = 0;
                    seek_generation_.fetch_add(1, std::memory_order_acq_rel);
                    played_frames_.store(0, std::memory_order_relaxed);
                    reset_audible_cursor(0);
                    {
                        std::lock_guard<std::mutex> lk(pcm_mutex_);
                        clear_viz_pcm_history_unlocked();
                        ensure_viz_pcm_capacity_unlocked(44100, 2, 2);
                    }
                    for (auto &f : filters) f.reset_state();
                    continue;
                }
                stream_eof_.store(true);
                break;
            }

            int32_t take_sec = 0;
            if (has_primed_chunk && rel_sec == 0) {
                take_sec = std::min<int32_t>(initial_sectors, total_sectors);
                const size_t copy_bytes = static_cast<size_t>(take_sec) * ZLAF_CD_SECTOR_BYTES;
                if (sec_buf.size() < copy_bytes) sec_buf.resize(copy_bytes);
                std::memcpy(sec_buf.data(), initial_pcm.data(), copy_bytes);
                has_primed_chunk = false;
                initial_pcm.clear();
            } else {
                has_primed_chunk = false;
                take_sec = std::min<int32_t>(16, total_sectors - rel_sec);
                char rerr[512]{};
                std::fill(
                    c2_buf.begin(),
                    c2_buf.begin() + static_cast<size_t>(take_sec) * ZLAF_CD_C2_BYTES,
                    static_cast<uint8_t>(0)
                );
                int rc = zlaf_cd_read_sectors_raw(
                    dev_u8.c_str(),
                    start_lba + rel_sec,
                    take_sec,
                    use_c2 ? 1 : 0,
                    sec_buf.data(),
                    use_c2 ? c2_buf.data() : nullptr,
                    rerr,
                    sizeof(rerr)
                );
                if (rc == ZLAF_OK && use_c2) {
                    for (size_t bi = 0; bi < static_cast<size_t>(take_sec) * ZLAF_CD_C2_BYTES; ++bi) {
                        if (c2_buf[bi] != 0) {
                            rc = ZLAF_ERR_IO;
                            const int32_t flag_lba = start_lba + rel_sec + static_cast<int32_t>(bi / ZLAF_CD_C2_BYTES);
                            std::snprintf(rerr, sizeof(rerr), "Unresolved hardware C2 error pointer at LBA %d", static_cast<int>(flag_lba));
                            break;
                        }
                    }
                }
                if (rc != ZLAF_OK) {
                    std::lock_guard<std::mutex> lk(pcm_mutex_);
                    stream_fatal_error_ = std::string("Unrecoverable CD sector read error near LBA ") +
                                          std::to_string(start_lba + rel_sec) +
                                          (rerr[0] ? (std::string(" (") + rerr + ")") : std::string()) +
                                          "; direct CD playback stopped without concealment.";
                    stream_abort_.store(true);
                    break;
                }
            }

            const size_t chunk_bytes = static_cast<size_t>(take_sec) * ZLAF_CD_SECTOR_BYTES;
            const size_t chunk_frames = chunk_bytes / 4;
            {
                std::lock_guard<std::mutex> lk(pcm_mutex_);
                active_pcm_.assign(sec_buf.data(), sec_buf.data() + chunk_bytes);
                active_pcm_base_frame_ = cursor_frame;
                append_viz_pcm_history_unlocked(cursor_frame, sec_buf.data(), chunk_frames, 44100, 2, 2);
            }

            bool bypass = true;
            bool eq_en = false;
            std::array<int, 10> gains_snap{};
            {
                std::lock_guard<std::mutex> lk(dsp_mutex_);
                bypass = exclusive_ || cd_dsp_bypass_;
                eq_en = eq_enabled_;
                gains_snap = eq_gains_db_;
            }
            bool use_eq = !bypass && eq_en;
            if (use_eq) {
                bool any_nz = false;
                for (int g : gains_snap) {
                    if (g != 0) { any_nz = true; break; }
                }
                use_eq = any_nz;
            }
            const uint8_t *write_ptr = sec_buf.data();
            if (use_eq) {
                if (gains_snap != last_gains) {
                    last_gains = gains_snap;
                    for (size_t b = 0; b < 10; ++b) {
                        filters[b].configure_peaking(44100.0, kEqFreqs[b], 1.41, static_cast<double>(last_gains[b]));
                    }
                }
                if (dsp_buf.size() < chunk_bytes) dsp_buf.resize(chunk_bytes);
                for (size_t f = 0; f < chunk_frames; ++f) {
                    for (uint16_t c = 0; c < 2; ++c) {
                        const size_t off = (f * 2 + c) * 2;
                        double v = read_pcm_norm(sec_buf.data() + off, 2);
                        for (size_t b = 0; b < 10; ++b) {
                            if (last_gains[b] != 0) v = filters[b].process(c, v);
                        }
                        write_pcm_norm(dsp_buf.data() + off, 2, v);
                    }
                }
                write_ptr = dsp_buf.data();
            }

            size_t written_bytes = 0;
            while (written_bytes < chunk_bytes &&
                   !stream_abort_.load(std::memory_order_relaxed) &&
                   !paused_.load(std::memory_order_relaxed)) {
                size_t wb = 0;
                const int wrc = zlaf_audio_stream_write_pcm(
                    audio_stream_,
                    write_ptr + written_bytes,
                    chunk_bytes - written_bytes,
                    &wb
                );
                if (wrc != ZLAF_OK && wrc != ZLAF_ERR_CANCELLED) {
                    zlaf_audio_stream_state_t st{};
                    const bool has_detail = (zlaf_audio_stream_get_state(audio_stream_, &st) == ZLAF_OK && st.last_error[0] != '\0');
                    std::lock_guard<std::mutex> lk(pcm_mutex_);
                    stream_fatal_error_ = has_detail
                        ? (std::string(st.last_error) + " Direct CD playback stopped without silent device fallback.")
                        : "Hardware audio stream reported a device error; direct CD playback stopped without fallback.";
                    stream_abort_.store(true);
                    break;
                }
                if (wb == 0) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(8));
                    continue;
                }
                written_bytes += wb;
                played_frames_.store(cursor_frame + (written_bytes / 4), std::memory_order_relaxed);
                if (seek_target_frame_.load(std::memory_order_relaxed) >= 0) break;
            }
            cursor_frame += (written_bytes / 4);
            played_frames_.store(cursor_frame, std::memory_order_relaxed);
        }
    });

    return true;
}

void PlayerController::toggle_play_pause() {
    if (!audio_stream_) {
        if (has_current_ && current_index_ >= 0 && queue_ && current_index_ < static_cast<int>(queue_->items.size())) {
            play_index(current_index_);
        } else if (queue_ && !queue_->items.empty()) {
            play_index(0);
        }
        return;
    }
    if (paused_.load()) {
        paused_.store(false);
        playing_.store(true);
        /* Resume interpolation from the frozen audible cursor. */
        audible_interp_base_.store(last_audible_frame_.load(std::memory_order_relaxed), std::memory_order_relaxed);
        audible_interp_stamp_us_.store(steady_micros(), std::memory_order_relaxed);
        last_render_progress_us_ = steady_micros();
        sink_stall_warned_ = false;
        zlaf_audio_stream_set_paused(audio_stream_, 0);
        emit_status("Resumed " + current_item_.display_name());
    } else {
        /* Freeze interpolation immediately so the visualiser does not drift while paused. */
        const uint64_t frozen = get_audible_frame_position();
        paused_.store(true);
        playing_.store(false);
        last_audible_frame_.store(frozen, std::memory_order_relaxed);
        audible_interp_base_.store(frozen, std::memory_order_relaxed);
        audible_interp_stamp_us_.store(steady_micros(), std::memory_order_relaxed);
        zlaf_audio_stream_set_paused(audio_stream_, 1);
        emit_status("Paused " + current_item_.display_name());
    }
    emit_changed();
}

void PlayerController::stop() {
    const bool was_active = (audio_stream_ != nullptr) || has_job("DecodeTrack");
    stop_requested_.store(true);
    playback_generation_.fetch_add(1);
    seek_generation_.fetch_add(1, std::memory_order_acq_rel);
    cancel_job("DecodeTrack");
    stop_playback_stream(true, true);
    played_frames_.store(0);
    reset_audible_cursor(0);
    if (was_active) {
        emit_status("Playback stopped.");
    }
    emit_changed();
}

int PlayerController::choose_next_index_from_snapshot(
    const std::vector<QueueItem> &items,
    int base_index,
    int delta,
    bool auto_advance,
    bool shuf,
    std::string_view lmode
) const {
    if (items.empty()) return -1;
    const int n = static_cast<int>(items.size());
    if (shuf && n > 1) {
        thread_local std::mt19937 rng{std::random_device{}()};
        std::uniform_int_distribution<int> dist(0, n - 1);
        int pick = base_index;
        for (int tries = 0; tries < 8 && pick == base_index; ++tries) {
            pick = dist(rng);
        }
        return pick;
    }
    const int next = (base_index < 0) ? 0 : (base_index + delta);
    if (next >= 0 && next < n) return next;
    if (lmode == "all" || !auto_advance) {
        if (lmode == "all") {
            return ((next % n) + n) % n;
        }
    }
    return -1;
}

int PlayerController::choose_next_index(int delta, bool auto_advance) const {
    if (!queue_ || queue_->items.empty()) return -1;
    bool shuf = false;
    std::string lmode;
    {
        std::lock_guard<std::mutex> lk(dsp_mutex_);
        shuf = shuffle_;
        lmode = loop_mode_;
    }
    return choose_next_index_from_snapshot(
        queue_->items,
        /* DEF-11(a): after a failed track current_index_ is -1; advance from
         * the failed track's index so later tracks stay reachable. */
        (current_index_ >= 0) ? current_index_ : last_failed_index_,
        delta, auto_advance, shuf, lmode);
}

void PlayerController::skip(int delta) {
    const int next = choose_next_index(delta, false);
    if (next >= 0) {
        play_index(next);
    }
}

void PlayerController::seek_seconds(int seconds) {
    if (!audio_stream_ || current_meta_.sample_rate == 0) return;
    if (is_v6_stream_ && active_v6_container_) {
        const uint64_t track_len = (current_item_.end_sample > current_item_.start_sample)
                                       ? (current_item_.end_sample - current_item_.start_sample)
                                       : current_meta_.num_frames;
        const uint64_t rel = std::min<uint64_t>(
            static_cast<uint64_t>(std::max(0, seconds)) * current_meta_.sample_rate,
            track_len
        );
        perform_in_stream_v6_seek(
            current_index_,
            current_item_,
            current_meta_,
            current_item_.start_sample + rel,
            false
        );
        emit_changed();
        return;
    }

    const uint64_t target = static_cast<uint64_t>(std::max(0, seconds)) * current_meta_.sample_rate;
    seek_generation_.fetch_add(1, std::memory_order_acq_rel);
    seek_target_frame_.store(static_cast<int64_t>(target));
    played_frames_.store(target);
    reset_audible_cursor(target);
    if (audio_stream_) {
        zlaf_audio_stream_flush(audio_stream_);
    }
    {
        std::lock_guard<std::mutex> lk(pcm_mutex_);
        if (current_item_.is_cd_track) {
            clear_viz_pcm_history_unlocked();
            ensure_viz_pcm_capacity_unlocked(44100, 2, 2);
            active_pcm_.clear();
            active_pcm_base_frame_ = target;
        }
        /* File PCM stays in active_pcm_; audible index simply moves. */
    }
    emit_changed();
}

void PlayerController::seek_album_normalized(float norm_01) {
    std::shared_ptr<const ContainerHandle> container = active_v6_container_;
    if (!container && has_current_) {
        container = current_item_.album_container;
    }
    if (!container) {
        if (audio_stream_ && current_meta_.duration_sec > 0.0) {
            const float cl = std::clamp(norm_01, 0.0f, 1.0f);
            seek_seconds(static_cast<int>(std::llround(static_cast<double>(cl) * current_meta_.duration_sec)));
        }
        return;
    }

    const auto hit = resolve_album_bar_click(*container, static_cast<double>(norm_01));
    if (!hit.has_value()) return;

    int target_q_idx = current_index_;
    QueueItem target_item;
    bool found_in_queue = false;
    if (queue_) {
        if (current_index_ >= 0 &&
            current_index_ < static_cast<int>(queue_->items.size()) &&
            queue_->items[static_cast<size_t>(current_index_)].album_container &&
            queue_->items[static_cast<size_t>(current_index_)].album_container->canonical_path == container->canonical_path &&
            queue_->items[static_cast<size_t>(current_index_)].album_track_vec_index == hit->track_vec_index) {
            target_item = queue_->items[static_cast<size_t>(current_index_)];
            found_in_queue = true;
        } else {
            for (size_t i = 0; i < queue_->items.size(); ++i) {
                const auto &qi = queue_->items[i];
                if (!qi.unresolved &&
                    qi.album_container &&
                    qi.album_container->canonical_path == container->canonical_path &&
                    qi.album_track_vec_index == hit->track_vec_index) {
                    target_q_idx = static_cast<int>(i);
                    target_item = qi;
                    found_in_queue = true;
                    break;
                }
            }
        }
    }
    if (!found_in_queue) {
        target_item = build_container_queue_item(
            container,
            hit->track_vec_index,
            container->probe.is_album != 0 || container->tracks.size() > 1
        );
    }

    TrackMetadataInfo target_meta = build_container_track_metadata(*container, hit->track_vec_index, true);
    if (audio_stream_ && is_v6_stream_ && active_v6_container_ &&
        active_v6_container_->canonical_path == container->canonical_path &&
        meta_audio_format(target_meta) == meta_audio_format(current_meta_)) {
        perform_in_stream_v6_seek(target_q_idx, target_item, target_meta, hit->target_container_sample, true);
        // #85: Keep Activity status line aligned with the new virtual track after album scrub.
        emit_status((paused_.load() ? "Paused " : "Playing ") + current_item_.display_name());
        emit_changed();
        return;
    }

    sync_queue_snapshot();
    if (start_v6_container_stream(target_q_idx, target_item, target_meta, container, hit->target_container_sample)) {
        has_current_ = true;
        current_index_ = target_q_idx;
        current_item_ = std::move(target_item);
        current_meta_ = std::move(target_meta);
        emit_track_loaded(current_item_, current_meta_);
        emit_status("Playing " + current_item_.display_name());
        emit_changed();
    }
}

void PlayerController::jump_to_album_track(uint32_t track_vec_idx) {
    std::shared_ptr<const ContainerHandle> container = active_v6_container_;
    if (!container && has_current_) {
        container = current_item_.album_container;
    }
    if (!container || track_vec_idx >= container->tracks.size()) {
        return;
    }

    int target_q_idx = current_index_;
    QueueItem target_item;
    bool found_in_queue = false;
    if (queue_) {
        for (size_t i = 0; i < queue_->items.size(); ++i) {
            const auto &qi = queue_->items[i];
            if (!qi.unresolved &&
                qi.album_container &&
                qi.album_container->canonical_path == container->canonical_path &&
                qi.album_track_vec_index == track_vec_idx) {
                target_q_idx = static_cast<int>(i);
                target_item = qi;
                found_in_queue = true;
                break;
            }
        }
    }
    if (!found_in_queue) {
        target_item = build_container_queue_item(
            container,
            track_vec_idx,
            container->probe.is_album != 0 || container->tracks.size() > 1
        );
    }

    TrackMetadataInfo target_meta = build_container_track_metadata(*container, track_vec_idx, true);
    if (audio_stream_ && is_v6_stream_ && active_v6_container_ &&
        active_v6_container_->canonical_path == container->canonical_path &&
        meta_audio_format(target_meta) == meta_audio_format(current_meta_)) {
        perform_in_stream_v6_seek(target_q_idx, target_item, target_meta, target_item.start_sample, true);
        if (paused_.load()) {
            paused_.store(false);
            playing_.store(true);
            zlaf_audio_stream_set_paused(audio_stream_, 0);
        }
        emit_status((paused_.load() ? "Paused " : "Playing ") + current_item_.display_name());
        emit_changed();
        return;
    }

    sync_queue_snapshot();
    if (start_v6_container_stream(target_q_idx, target_item, target_meta, container, target_item.start_sample)) {
        has_current_ = true;
        current_index_ = target_q_idx;
        current_item_ = std::move(target_item);
        current_meta_ = std::move(target_meta);
        emit_track_loaded(current_item_, current_meta_);
        emit_status("Playing " + current_item_.display_name());
        emit_changed();
    }
}

void PlayerController::set_volume_percent(int pct) {
    double vol_snap = 0.70;
    bool bypass = false;
    {
        std::lock_guard<std::mutex> lk(dsp_mutex_);
        volume_ = std::clamp(pct, 0, 100) / 100.0;
        vol_snap = volume_;
        bypass = exclusive_ || (current_item_.is_cd_track && cd_dsp_bypass_);
    }
    if (audio_stream_) {
        const bool hw_vol_ok = active_supports_hw_volume_.load(std::memory_order_acquire);
        zlaf_audio_stream_set_volume(audio_stream_, (bypass && !hw_vol_ok) ? 1.0f : static_cast<float>(vol_snap));
    }
    emit_changed();
}

void PlayerController::toggle_shuffle() {
    bool shuf = false;
    {
        std::lock_guard<std::mutex> lk(dsp_mutex_);
        shuffle_ = !shuffle_;
        shuf = shuffle_;
    }
    emit_status(shuf ? "Shuffle enabled." : "Shuffle disabled.");
    emit_changed();
}

void PlayerController::cycle_loop_mode() {
    std::string lmode;
    {
        std::lock_guard<std::mutex> lk(dsp_mutex_);
        if (loop_mode_ == "off") loop_mode_ = "all";
        else if (loop_mode_ == "all") loop_mode_ = "one";
        else loop_mode_ = "off";
        lmode = loop_mode_;
    }
    emit_status("Loop mode: " + lmode);
    emit_changed();
}

void PlayerController::set_output_routing(
    std::string_view device_key,
    std::string_view device_label,
    bool exclusive
) {
    bool changed_route = false;
    std::string disp;
    {
        std::lock_guard<std::mutex> lk(dsp_mutex_);
        changed_route = (device_key_ != device_key) || (exclusive_ != exclusive);
        device_key_ = std::string(device_key);
        device_label_ = std::string(device_label);
        exclusive_ = exclusive;
        const std::string t = trim_ascii(device_label_);
        disp = t.empty() ? "System default output" : t;
    }

    if (!audio_stream_) {
        std::string handback_hw_id;
        if (changed_route) {
            std::lock_guard<std::mutex> lk(dsp_mutex_);
            if (!last_exclusive_hw_id_.empty()) {
                handback_hw_id = std::move(last_exclusive_hw_id_);
                last_exclusive_hw_id_.clear();
            }
        }
        if (!handback_hw_id.empty()) {
            schedule_handback_async(std::move(handback_hw_id));
        }
        if (exclusive) {
            last_output_status_ = "Configured exclusive bit-perfect -> " + disp + " (opens on playback; no shared fallback)";
        } else {
            last_output_status_ = "Shared: " + disp + " (OS mixer active; not bit-perfect)";
        }
    }
    if (changed_route && audio_stream_ && has_current_ && current_index_ >= 0) {
        play_index(current_index_);
    } else if (changed_route && !exclusive && audio_stream_) {
        stop_playback_stream(true, true);
        emit_changed();
    } else {
        emit_changed();
    }
}

void PlayerController::set_equalizer(bool enabled, const std::array<int, 10> &gains_db) {
    std::lock_guard<std::mutex> lk(dsp_mutex_);
    eq_enabled_ = enabled;
    eq_gains_db_ = gains_db;
}

void PlayerController::set_replaygain_options(std::string_view mode, bool limiter_enabled) {
    const std::string norm = normalize_replaygain_mode(mode);
    {
        std::lock_guard<std::mutex> lk(dsp_mutex_);
        replaygain_mode_ = norm;
        true_peak_limiter_ = limiter_enabled;
    }
    if (settings_store_) {
        settings_store_->set_replaygain_mode(norm);
        settings_store_->set_true_peak_limiter(limiter_enabled);
        settings_store_->save();
    }
    emit_changed();
}

void PlayerController::set_cd_playback_options(bool use_c2, bool dsp_bypass) {
    bool bypass = false;
    double vol_snap = 0.70;
    {
        std::lock_guard<std::mutex> lk(dsp_mutex_);
        cd_use_c2_ = use_c2;
        cd_dsp_bypass_ = dsp_bypass;
        bypass = exclusive_ || cd_dsp_bypass_;
        vol_snap = volume_;
    }
    if (audio_stream_ && current_item_.is_cd_track) {
        zlaf_audio_stream_set_volume(audio_stream_, bypass ? 1.0f : static_cast<float>(vol_snap));
    }
    emit_changed();
}

bool PlayerController::uses_cd_device(std::string_view device) const {
    if (device.empty()) return false;
    const std::string norm = normalize_optical_device_id(device);
    if (!claimed_cd_device_.empty() && normalize_optical_device_id(claimed_cd_device_) == norm) {
        return true;
    }
    return audio_stream_ != nullptr &&
           current_item_.is_cd_track &&
           normalize_optical_device_id(current_item_.cd_device) == norm;
}

void PlayerController::release_cd_device(std::string_view device) {
    if (uses_cd_device(device)) {
        stop();
    }
}

void PlayerController::queue_changed() {
    sync_queue_snapshot();
    if (!queue_ || queue_->items.empty()) {
        if (audio_stream_) stop();
        has_current_ = false;
        current_index_ = -1;
    } else if (has_current_) {
        current_index_ = queue_->index_of_identity(current_item_.identity());
        if (current_index_ >= 0 && current_item_.is_cd_track) {
            const auto &updated = queue_->items[static_cast<size_t>(current_index_)];
            current_item_ = updated;
            if (!updated.title.empty()) {
                current_meta_.tags["title"] = updated.title;
            }
            if (!updated.artist.empty()) {
                current_meta_.tags["artist"] = updated.artist;
            }
            if (!updated.album.empty()) {
                current_meta_.tags["album"] = updated.album;
            }
            if (!updated.year.empty()) {
                current_meta_.tags["year"] = updated.year;
            }
            if (!updated.art_bytes.empty()) {
                current_meta_.art_bytes = updated.art_bytes;
            }
        } else if (current_index_ >= 0 && queue_->items[static_cast<size_t>(current_index_)].album_container) {
            /* Refresh live metadata/artwork after hot_swap_container_handle in-place edit */
            const auto &updated = queue_->items[static_cast<size_t>(current_index_)];
            const bool swapped = (updated.album_container.get() != current_item_.album_container.get());
            current_item_ = updated;
            if (is_v6_stream_) {
                active_v6_container_ = updated.album_container;
            }
            if (swapped) {
                current_meta_ = build_container_track_metadata(
                    *updated.album_container, updated.album_track_vec_index, true
                );
                if (is_v6_stream_) {
                    std::lock_guard<std::mutex> lk(audible_meta_mutex_);
                    audible_track_sample_rate_ = current_meta_.sample_rate;
                    audible_track_duration_sec_ = std::max(0.0, current_meta_.duration_sec);
                    audible_preceding_duration_sec_ = compute_track_preceding_duration_seconds(
                        *updated.album_container, updated.album_track_vec_index
                    );
                    audible_album_duration_sec_ = compute_container_duration_seconds(*updated.album_container);
                }
                emit_track_loaded(current_item_, current_meta_);
            }
        }
    }
    emit_changed();
}

AudiblePositionSnapshot PlayerController::audible_position_snapshot() const noexcept {
    if (!has_current_) {
        return AudiblePositionSnapshot{};
    }
    const uint64_t audible_frame = get_audible_frame_position();

    bool is_v6 = false;
    uint64_t t_start = 0;
    uint32_t sr = 0;
    double track_dur = 0.0;
    double preceding_dur = 0.0;
    double album_dur = 0.0;
    {
        std::lock_guard<std::mutex> lk(audible_meta_mutex_);
        is_v6 = audible_is_v6_stream_;
        t_start = audible_track_stream_start_frame_;
        sr = audible_track_sample_rate_;
        track_dur = audible_track_duration_sec_;
        preceding_dur = audible_preceding_duration_sec_;
        album_dur = audible_album_duration_sec_;
    }

    if (sr == 0) {
        sr = current_meta_.sample_rate;
    }
    if (track_dur <= 0.0) {
        track_dur = current_meta_.duration_sec;
    }
    if (!is_v6) {
        t_start = 0;
        if (current_item_.album_container) {
            preceding_dur = compute_track_preceding_duration_seconds(
                *current_item_.album_container, current_item_.album_track_vec_index
            );
            album_dur = compute_container_duration_seconds(*current_item_.album_container);
        } else {
            preceding_dur = 0.0;
            album_dur = track_dur;
        }
    }
    return compute_audible_position_snapshot(
        audible_frame, t_start, sr, track_dur, preceding_dur, album_dur
    );
}

uint64_t PlayerController::audible_container_sample() const noexcept {
    if (!has_current_) return 0;
    if (is_v6_stream_ && audio_stream_ != nullptr) {
        const uint64_t aud = get_audible_frame_position();
        uint64_t t_start = 0;
        uint64_t c_start = 0;
        uint64_t c_end = 0;
        {
            std::lock_guard<std::mutex> lk(audible_meta_mutex_);
            t_start = audible_track_stream_start_frame_;
            c_start = audible_track_container_start_sample_;
            c_end = audible_track_container_end_sample_;
        }
        const uint64_t rel = (aud > t_start) ? (aud - t_start) : 0ULL;
        const uint64_t max_rel = (c_end > c_start) ? (c_end - c_start) : rel;
        return c_start + std::min(rel, max_rel);
    }
    if (current_item_.album_container) {
        return current_item_.start_sample;
    }
    return get_audible_frame_position();
}

uint64_t PlayerController::container_total_samples() const noexcept {
    if (active_v6_container_) {
        return active_v6_container_->probe.total_samples;
    }
    if (has_current_ && current_item_.album_container) {
        return current_item_.album_container->probe.total_samples;
    }
    return current_meta_.num_frames;
}

double PlayerController::album_position_seconds() const noexcept {
    return audible_position_snapshot().album_seconds;
}

double PlayerController::album_duration_seconds() const noexcept {
    const auto *h = active_v6_container_
                        ? active_v6_container_.get()
                        : (has_current_ ? current_item_.album_container.get() : nullptr);
    if (h) {
        const double total_sec = compute_container_duration_seconds(*h);
        if (total_sec > 0.0) {
            return total_sec;
        }
    }
    return current_meta_.duration_sec;
}

bool PlayerController::is_playing_album_container() const noexcept {
    const auto *h = active_v6_container_
                        ? active_v6_container_.get()
                        : (has_current_ ? current_item_.album_container.get() : nullptr);
    return h != nullptr && (h->probe.is_album != 0 || h->tracks.size() > 1);
}

std::vector<AlbumMarker> PlayerController::current_album_markers() const {
    if (active_v6_container_) {
        return build_album_markers(*active_v6_container_);
    }
    if (has_current_ && current_item_.album_container) {
        return build_album_markers(*current_item_.album_container);
    }
    return {};
}

double PlayerController::position_seconds() const noexcept {
    if (current_meta_.sample_rate == 0) return 0.0;
    if (is_v6_stream_) {
        return audible_position_snapshot().track_seconds;
    }
    return std::min(
        current_meta_.duration_sec,
        static_cast<double>(played_frames_.load()) / static_cast<double>(current_meta_.sample_rate)
    );
}

bool PlayerController::shuffle_enabled() const {
    std::lock_guard<std::mutex> lk(dsp_mutex_);
    return shuffle_;
}

std::string PlayerController::loop_mode() const {
    std::lock_guard<std::mutex> lk(dsp_mutex_);
    return loop_mode_;
}

double PlayerController::volume() const {
    std::lock_guard<std::mutex> lk(dsp_mutex_);
    return volume_;
}

int PlayerController::volume_percent() const {
    return static_cast<int>(std::lround(volume() * 100.0));
}

bool PlayerController::exclusive_enabled() const {
    std::lock_guard<std::mutex> lk(dsp_mutex_);
    return exclusive_;
}

bool PlayerController::eq_enabled() const {
    std::lock_guard<std::mutex> lk(dsp_mutex_);
    return eq_enabled_;
}

std::array<int, 10> PlayerController::eq_gains_db() const {
    std::lock_guard<std::mutex> lk(dsp_mutex_);
    return eq_gains_db_;
}

std::string PlayerController::replaygain_mode() const {
    std::lock_guard<std::mutex> lk(dsp_mutex_);
    return replaygain_mode_;
}

bool PlayerController::true_peak_limiter_enabled() const {
    std::lock_guard<std::mutex> lk(dsp_mutex_);
    return true_peak_limiter_;
}

bool PlayerController::cd_dsp_bypass() const {
    std::lock_guard<std::mutex> lk(dsp_mutex_);
    return cd_dsp_bypass_;
}

bool PlayerController::cd_use_c2() const {
    std::lock_guard<std::mutex> lk(dsp_mutex_);
    return cd_use_c2_;
}

std::string PlayerController::selected_device_key() const {
    std::lock_guard<std::mutex> lk(dsp_mutex_);
    return device_key_;
}

int PlayerController::poll_audible_track_changes() {
    if (!audio_stream_ || !is_v6_stream_) return 0;
    const uint64_t audible_frame = get_audible_frame_position();
    std::vector<TrackBoundaryEvent> matured;
    {
        std::lock_guard<std::mutex> lk(boundary_mutex_);
        while (!pending_boundaries_.empty() &&
               audible_frame >= pending_boundaries_.front().boundary_stream_frame) {
            matured.push_back(std::move(pending_boundaries_.front()));
            pending_boundaries_.pop_front();
        }
    }
    if (matured.empty()) return 0;

    int fired = 0;
    for (auto &ev : matured) {
        has_current_ = true;
        if (queue_ && ev.queue_index >= 0 && ev.queue_index < static_cast<int>(queue_->items.size()) &&
            queue_->items[static_cast<size_t>(ev.queue_index)].identity() == ev.item.identity()) {
            current_index_ = ev.queue_index;
        } else if (queue_) {
            const int resolved = queue_->index_of_identity(ev.item.identity());
            current_index_ = (resolved >= 0) ? resolved : ev.queue_index;
        } else {
            current_index_ = ev.queue_index;
        }
        current_item_ = std::move(ev.item);
        current_meta_ = std::move(ev.meta);
        const auto *hc = active_v6_container_
                             ? active_v6_container_.get()
                             : current_item_.album_container.get();
        const double preceding_sec = hc
                                         ? compute_track_preceding_duration_seconds(*hc, current_item_.album_track_vec_index)
                                         : 0.0;
        const double album_dur_sec = hc
                                         ? compute_container_duration_seconds(*hc)
                                         : current_meta_.duration_sec;
        set_active_track_audible_state(
            true,
            ev.boundary_stream_frame,
            ev.container_start_sample,
            ev.container_end_sample,
            current_meta_.sample_rate,
            current_meta_.duration_sec,
            preceding_sec,
            album_dur_sec
        );
        if (!ev.is_loop_wrap) {
            emit_track_loaded(current_item_, current_meta_);
            emit_status("Playing " + current_item_.display_name());
        }
        ++fired;
    }
    emit_changed();
    return fired;
}

void PlayerController::poll_playback_tick() {
    if (!audio_stream_) return;
    std::string fatal;
    {
        std::lock_guard<std::mutex> lk(pcm_mutex_);
        if (!stream_fatal_error_.empty()) {
            fatal = std::move(stream_fatal_error_);
            stream_fatal_error_.clear();
        }
    }
    if (fatal.empty() && audio_stream_ != nullptr) {
        zlaf_audio_stream_state_t st{};
        if (zlaf_audio_stream_get_state(audio_stream_, &st) == ZLAF_OK) {
            if (st.last_error[0] != '\0') {
                fatal = std::string(st.last_error) + " Playback stopped without silent device fallback.";
            } else if (playing_.load() && !paused_.load() && !stream_eof_.load()) {
                const uint64_t now_us = steady_micros();
                if (st.frames_rendered != last_rendered_frames_) {
                    last_rendered_frames_ = st.frames_rendered;
                    last_render_progress_us_ = now_us;
                    sink_stall_warned_ = false;
                } else if (last_render_progress_us_ == 0) {
                    last_render_progress_us_ = now_us;
                } else if (now_us > last_render_progress_us_ &&
                           (now_us - last_render_progress_us_) >= 3000000ULL &&
                           zlaf_audio_stream_get_queued_ring_frames(audio_stream_) > 0 &&
                           !sink_stall_warned_) {
                    // #84: Surface OS audio server stalls honestly instead of silently showing Playing with a frozen clock.
                    sink_stall_warned_ = true;
                    emit_status("Audio output sink stalled (OS audio server is not consuming frames — check system audio output).");
                }
            }
        }
    }
    if (!fatal.empty()) {
        stop_playback_stream();
        clear_current_track_state();
        emit_job_failed(fatal);
        emit_changed();
        return;
    }

    poll_audible_track_changes();

    if (stream_eof_.load()) {
        if (paused_.load()) {
            return;
        }
        /* Drain ring + device pipeline so audible cursor can reach the final samples.
         * IMPORTANT: On real WASAPI hardware, GetCurrentPadding() stays near buffer_frames
         * (plus GetStreamLatency()) forever because the render loop writes silent frames once
         * the ring empties. Waiting purely for `ring_q + dev_q <= 64` hangs EOF forever!
         * Once `ring_q == 0`, wait only the real-time drain duration of `dev_q` (bounded). */
        const uint64_t ring_q = audio_stream_ ? zlaf_audio_stream_get_queued_ring_frames(audio_stream_) : 0;
        const uint64_t dev_q = audio_stream_ ? zlaf_audio_stream_get_buffered_output_frames(audio_stream_) : 0;
        const uint64_t now_us = steady_micros();
        if (ring_q > 0) {
            eof_ring_empty_us_ = 0;
            eof_initial_dev_q_ = 0;
            if (last_render_progress_us_ == 0) {
                last_render_progress_us_ = now_us;
            }
            if (now_us <= last_render_progress_us_ || (now_us - last_render_progress_us_) < 3000000ULL) {
                emit_changed();
                return;
            }
        } else if (dev_q > 64) {
            if (eof_ring_empty_us_ == 0) {
                eof_ring_empty_us_ = now_us;
                eof_initial_dev_q_ = dev_q;
            }
            const uint32_t sr = current_meta_.sample_rate > 0 ? current_meta_.sample_rate : 44100u;
            const uint64_t expected_drain_us = std::min<uint64_t>(
                1500000ULL,
                (eof_initial_dev_q_ * 1000000ULL) / static_cast<uint64_t>(sr)
            );
            if (now_us >= eof_ring_empty_us_ && (now_us - eof_ring_empty_us_) < expected_drain_us) {
                emit_changed();
                return;
            }
        }
        /* Flush any final boundary event right at the last sample before closing stream */
        poll_audible_track_changes();
        {
            std::vector<TrackBoundaryEvent> tail_events;
            {
                std::lock_guard<std::mutex> lk(boundary_mutex_);
                while (!pending_boundaries_.empty()) {
                    tail_events.push_back(std::move(pending_boundaries_.front()));
                    pending_boundaries_.pop_front();
                }
            }
            for (auto &ev : tail_events) {
                has_current_ = true;
                current_index_ = (queue_ && queue_->index_of_identity(ev.item.identity()) >= 0)
                                     ? queue_->index_of_identity(ev.item.identity())
                                     : ev.queue_index;
                current_item_ = std::move(ev.item);
                current_meta_ = std::move(ev.meta);
                const auto *hc = active_v6_container_
                                     ? active_v6_container_.get()
                                     : current_item_.album_container.get();
                const double preceding_sec = hc
                                                 ? compute_track_preceding_duration_seconds(*hc, current_item_.album_track_vec_index)
                                                 : 0.0;
                const double album_dur_sec = hc
                                                 ? compute_container_duration_seconds(*hc)
                                                 : current_meta_.duration_sec;
                set_active_track_audible_state(
                    true,
                    ev.boundary_stream_frame,
                    ev.container_start_sample,
                    ev.container_end_sample,
                    current_meta_.sample_rate,
                    current_meta_.duration_sec,
                    preceding_sec,
                    album_dur_sec
                );
                if (!ev.is_loop_wrap) {
                    emit_track_loaded(current_item_, current_meta_);
                }
            }
        }
        const int next = choose_next_index(1, true);
        stop_playback_stream(next < 0, true);
        if (next >= 0) {
            play_index(next);
        } else {
            played_frames_.store(0);
            reset_audible_cursor(0);
            emit_status("Playback finished.");
            emit_changed();
        }
        return;
    }
}

bool PlayerController::sample_spectrum_frame() {
    /* Allow spectrum during EOF drain (playing_ still true) and while audible catches up. */
    if (!spectrum_wanted_.load() || (!playing_.load() && !stream_eof_.load()) || paused_.load()) return false;
    if (current_meta_.sample_rate < 40 || current_meta_.channels == 0 || current_meta_.sample_width == 0) return false;

    const uint16_t ch = current_meta_.channels;
    const uint16_t sw = current_meta_.sample_width;
    const size_t frame_bytes = static_cast<size_t>(ch) * sw;
    size_t win_frames = 0;
    uint32_t sample_rate = current_meta_.sample_rate;
    double sum_sq_l = 0.0;
    double sum_sq_r = 0.0;
    size_t rms_count = 0;

    const uint64_t global_playhead = get_audible_frame_position();

    {
        std::lock_guard<std::mutex> lk(pcm_mutex_);
        sample_rate = current_meta_.sample_rate;
        const int sr_scale = std::max(1, static_cast<int>(std::lround(static_cast<double>(sample_rate) / 48000.0)));
        win_frames = static_cast<size_t>(4096) * static_cast<size_t>(sr_scale);
        const size_t half_n = win_frames / 2;
        const size_t scratch_samples = win_frames * ch;
        if (spectrum_scratch_.size() < scratch_samples) {
            spectrum_scratch_.resize(scratch_samples);
        }
        std::fill(spectrum_scratch_.begin(), spectrum_scratch_.begin() + scratch_samples, 0.0f);

        const uint8_t *src = nullptr;
        uint64_t src_base = 0;
        size_t src_frames = 0;
        if (!viz_pcm_history_.empty()) {
            src = viz_pcm_history_.data();
            src_base = viz_pcm_base_frame_;
            src_frames = viz_pcm_history_.size() / frame_bytes;
        } else {
            src = active_pcm_.data();
            src_base = active_pcm_base_frame_;
            src_frames = frame_bytes ? active_pcm_.size() / frame_bytes : 0;
        }
        if (src_frames < 64 || src == nullptr) return false;

        const size_t playhead_f = (global_playhead > src_base)
            ? static_cast<size_t>(global_playhead - src_base)
            : 0;
        const ptrdiff_t ideal_start = static_cast<ptrdiff_t>(playhead_f) - static_cast<ptrdiff_t>(half_n);

        const size_t file_start = ideal_start < 0 ? 0 : std::min(static_cast<size_t>(ideal_start), src_frames);
        const size_t scratch_off = ideal_start < 0 ? static_cast<size_t>(-ideal_start) : 0;
        const size_t max_copy = (scratch_off < win_frames) ? (win_frames - scratch_off) : 0;
        const size_t available = src_frames - file_start;
        const size_t file_frames = std::min(max_copy, available);
        if (file_frames > 0) {
            const uint8_t *base = src + file_start * frame_bytes;
            for (size_t t = 0; t < file_frames; ++t) {
                const uint8_t *row = base + t * frame_bytes;
                float *dst = spectrum_scratch_.data() + (scratch_off + t) * ch;
                for (uint16_t c = 0; c < ch; ++c) {
                    const float s = static_cast<float>(read_pcm_norm(row + static_cast<size_t>(c) * sw, sw));
                    dst[c] = s;
                    if (c == 0) sum_sq_l += static_cast<double>(s) * s;
                    else if (c == 1) sum_sq_r += static_cast<double>(s) * s;
                }
            }
            rms_count = file_frames;
        }
    }

    int32_t raw_levels[ZLAF_SPECTRUM_BANDS]{};
    if (zlaf_compute_spectrum_levels(spectrum_scratch_.data(), win_frames, ch, sample_rate, -72.0, raw_levels) != ZLAF_OK) {
        return false;
    }
    SpectrumFrame frame{};
    bool changed_levels = false;
    for (size_t i = 0; i < 15; ++i) {
        const int v = std::clamp<int>(raw_levels[i], 0, 100);
        const int prev = last_spectrum_levels_[i];
        const int next = (v >= prev) ? v : prev - std::max(1, (prev - v + 2) / 3);
        frame.bands[i] = next;
        if (next != prev) changed_levels = true;
    }
    if (rms_count > 0) {
        frame.rms_l = static_cast<float>(std::sqrt(sum_sq_l / static_cast<double>(rms_count)));
        frame.rms_r = (ch >= 2)
                          ? static_cast<float>(std::sqrt(sum_sq_r / static_cast<double>(rms_count)))
                          : frame.rms_l;
    }
    frame.pts_us = steady_micros();
    if (!changed_levels) return false;
    last_spectrum_levels_ = frame.bands;
    spectrum_snapshot_.publish(frame);
    return true;
}

bool PlayerController::shutdown() {
    closing_.store(true);
    stop_requested_.store(true);
    playback_generation_.fetch_add(1);
    lifetime_.invalidate();
    stop_playback_stream(true, false);
    join_pending_handback();
    cancel_jobs();

    std::vector<std::shared_ptr<JobHandle>> all_handles;
    {
        std::lock_guard<std::mutex> lk(jobs_mutex_);
        for (auto &[_, h] : active_jobs_) all_handles.push_back(h);
        for (auto &h : retiring_jobs_) all_handles.push_back(h);
        active_jobs_.clear();
        retiring_jobs_.clear();
    }
    for (auto &h : all_handles) {
        if (h && h->thread.joinable()) {
            h->thread.join();
        }
    }
    return true;
}

AudioDevicePoller::AudioDevicePoller(SettingsStore *store, UiDispatcher *dispatcher)
    : store_(store), dispatcher_(dispatcher) {
    if (store_) {
        const std::string saved = store_->get_string("playback/known_output_devices");
        if (!saved.empty()) {
            JsonValue doc;
            if (parse_json(saved, doc) && doc.is_array()) {
                for (const auto &v : doc.as_array()) {
                    const std::string k = v.as_string();
                    if (!k.empty()) known_keys_.push_back(k);
                }
                initialized_baseline_ = !known_keys_.empty();
            }
        }
    }
}

AudioDevicePoller::~AudioDevicePoller() {
    stop();
}

void AudioDevicePoller::set_callbacks(
    std::function<void(const std::vector<AudioEndpointChoice> &)> on_inventory,
    std::function<void(const AudioEndpointChoice &)> on_added
) {
    on_inventory_ = std::move(on_inventory);
    on_added_ = std::move(on_added);
}

void AudioDevicePoller::rescan_async() {
    if (stopping_.load() || busy_.exchange(true)) return;
    if (worker_.joinable()) {
        worker_.join();
    }
    const auto guard = lifetime_.weak();
    worker_ = std::jthread([this, guard]() {
        auto devs = enumerate_audio_endpoints();
        busy_.store(false);
        if (stopping_.load()) return;
        post_guarded(dispatcher_, guard, [this, devs = std::move(devs)]() {
            if (stopping_.load()) return;

            auto same_endpoints = [](
                const std::vector<AudioEndpointChoice> &a,
                const std::vector<AudioEndpointChoice> &b
            ) {
                if (a.size() != b.size()) return false;
                for (size_t i = 0; i < a.size(); ++i) {
                    if (a[i].key != b[i].key ||
                        a[i].name != b[i].name ||
                        a[i].host_api != b[i].host_api ||
                        a[i].is_default != b[i].is_default ||
                        a[i].supports_exclusive != b[i].supports_exclusive) {
                        return false;
                    }
                }
                return true;
            };

            if (has_reported_inventory_ && same_endpoints(devs, last_inventory_)) {
                return;
            }
            last_inventory_ = devs;
            has_reported_inventory_ = true;

            if (on_inventory_) on_inventory_(devs);

            std::vector<std::string> current_keys;
            std::vector<AudioEndpointChoice> newly_added;
            for (const auto &d : devs) {
                if (d.key.empty()) continue;
                current_keys.push_back(d.key);
                if (initialized_baseline_ &&
                    std::find(known_keys_.begin(), known_keys_.end(), d.key) == known_keys_.end()) {
                    newly_added.push_back(d);
                }
            }
            const bool keys_changed = !initialized_baseline_ || (current_keys != known_keys_);
            known_keys_ = std::move(current_keys);
            initialized_baseline_ = true;
            if (store_ && keys_changed) {
                JsonArray arr;
                for (const auto &k : known_keys_) arr.emplace_back(k);
                store_->set_string("playback/known_output_devices", serialize_json(JsonValue(std::move(arr)), false));
                store_->save();
            }
            if (on_added_) {
                for (const auto &added : newly_added) {
                    on_added_(added);
                }
            }
        });
    });
}

void AudioDevicePoller::stop() {
    stopping_.store(true);
    lifetime_.invalidate();
    if (worker_.joinable()) {
        worker_.join();
    }
    busy_.store(false);
}

} // namespace zlaf::studio
