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

} // namespace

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
                emit_job_failed(err_msg);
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

void PlayerController::stop_playback_stream() {
    stream_abort_.store(true);
    playing_.store(false);
    paused_.store(false);
    if (audio_stream_) {
        zlaf_audio_stream_flush(audio_stream_);
    }
    if (feeder_thread_.joinable()) {
        feeder_thread_.join();
    }
    if (audio_stream_) {
        zlaf_audio_stream_close(audio_stream_);
        audio_stream_ = nullptr;
    }
    if (!claimed_cd_device_.empty()) {
        release_optical_drive(claimed_cd_device_, "direct CD playback");
        claimed_cd_device_.clear();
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
    stop_playback_stream();
    cancel_job("DecodeTrack");
    stop_requested_.store(false);
    const uint64_t play_gen = playback_generation_.fetch_add(1) + 1;

    const QueueItem item = queue_->items[static_cast<size_t>(index)];
    current_index_ = index;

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
                if (stop_requested_.load() || playback_generation_.load() != play_gen) {
                    if (!primed->claimed_device.empty()) {
                        release_optical_drive(primed->claimed_device, "direct CD playback");
                        primed->claimed_device.clear();
                    }
                    return;
                }
                TrackMetadataInfo cd_meta;
                std::string err;
                if (!start_primed_cd_stream(item, *primed, cd_meta, err)) {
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
            if (stop_requested_.load() || playback_generation_.load() != play_gen) {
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
        last_output_status_ = "Output error: " + msg;
        emit_job_failed(msg);
        emit_changed();
        return false;
    }

    const std::string active_dev = st_info.active_device_name[0] ? st_info.active_device_name : "System default output";
    if (st_info.active_bitperfect) {
        last_output_status_ = "Exclusive (bit-perfect): " + std::to_string(st_info.stream_sample_rate) + " Hz / " +
                              std::to_string(st_info.stream_valid_bits) + "-bit -> " + active_dev + " (" + st_info.backend_label + ")";
    } else {
        last_output_status_ = "Shared: " + std::to_string(st_info.stream_sample_rate) + " Hz -> " + active_dev +
                              " (" + st_info.backend_label + "; OS mixer active; not bit-perfect)";
    }
    const bool bypass_dsp = excl_snap || (item.is_cd_track && cd_bypass_snap);
    zlaf_audio_stream_set_volume(audio_stream_, bypass_dsp ? 1.0f : static_cast<float>(vol_snap));

    {
        std::lock_guard<std::mutex> lk(pcm_mutex_);
        active_pcm_ = std::move(pcm);
        active_pcm_base_frame_ = 0;
        /* Full-file PCM is already retained in active_pcm_; rolling viz history is for CD/streaming. */
        clear_viz_pcm_history_unlocked();
        stream_fatal_error_.clear();
    }

    seek_generation_.fetch_add(1, std::memory_order_acq_rel);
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

    feeder_thread_ = std::jthread([this, sr, ch, sw, is_cd]() {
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
        std::vector<uint8_t> dsp_buf(2048 * frame_bytes);

        while (!stream_abort_.load(std::memory_order_relaxed)) {
            const int64_t seek_req = seek_target_frame_.exchange(-1);
            if (seek_req >= 0) {
                cursor = std::min<uint64_t>(static_cast<uint64_t>(seek_req), total_frames);
                played_frames_.store(cursor, std::memory_order_relaxed);
                for (auto &f : filters) f.reset_state();
            }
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
            bool bypass = false;
            bool eq_en = false;
            std::array<int, 10> gains_snap{};
            {
                std::lock_guard<std::mutex> lk(dsp_mutex_);
                bypass = exclusive_ || (is_cd && cd_dsp_bypass_);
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

            const uint8_t *src_ptr = nullptr;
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
                }
            }

            const uint8_t *write_ptr = use_eq ? dsp_buf.data() : src_ptr;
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
                played_frames_.store(cursor + (written_bytes / frame_bytes), std::memory_order_relaxed);
                if (seek_target_frame_.load(std::memory_order_relaxed) >= 0) break;
            }
            cursor += (written_bytes / frame_bytes);
            played_frames_.store(cursor, std::memory_order_relaxed);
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
        err_out = aerr[0] ? std::string(aerr) : "Failed opening audio endpoint for CD playback.";
        return false;
    }

    claimed_cd_device_ = primed.claimed_device;
    primed.claimed_device.clear();

    const std::string active_dev = st_info.active_device_name[0] ? st_info.active_device_name : "System default output";
    if (st_info.active_bitperfect) {
        last_output_status_ = "Exclusive (bit-perfect): 44100 Hz / 16-bit -> " + active_dev + " (" + st_info.backend_label + ")";
    } else {
        last_output_status_ = "Shared: 44100 Hz -> " + active_dev + " (" + st_info.backend_label + "; OS mixer active; not bit-perfect)";
    }
    const bool bypass_dsp = excl_snap || cd_bypass_snap;
    zlaf_audio_stream_set_volume(audio_stream_, bypass_dsp ? 1.0f : static_cast<float>(vol_snap));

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
    stop_playback_stream();
    played_frames_.store(0);
    reset_audible_cursor(0);
    if (was_active) {
        emit_status("Playback stopped.");
    }
    emit_changed();
}

int PlayerController::choose_next_index(int delta, bool auto_advance) const {
    if (!queue_ || queue_->items.empty()) return -1;
    const int n = static_cast<int>(queue_->items.size());
    bool shuf = false;
    std::string lmode;
    {
        std::lock_guard<std::mutex> lk(dsp_mutex_);
        shuf = shuffle_;
        lmode = loop_mode_;
    }
    if (shuf && n > 1) {
        thread_local std::mt19937 rng{std::random_device{}()};
        std::uniform_int_distribution<int> dist(0, n - 1);
        int pick = current_index_;
        for (int tries = 0; tries < 8 && pick == current_index_; ++tries) {
            pick = dist(rng);
        }
        return pick;
    }
    const int next = (current_index_ < 0) ? 0 : (current_index_ + delta);
    if (next >= 0 && next < n) return next;
    if (lmode == "all" || !auto_advance) {
        if (lmode == "all") {
            return ((next % n) + n) % n;
        }
    }
    return -1;
}

void PlayerController::skip(int delta) {
    const int next = choose_next_index(delta, false);
    if (next >= 0) {
        play_index(next);
    }
}

void PlayerController::seek_seconds(int seconds) {
    if (!audio_stream_ || current_meta_.sample_rate == 0) return;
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
        zlaf_audio_stream_set_volume(audio_stream_, bypass ? 1.0f : static_cast<float>(vol_snap));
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
        if (exclusive) {
            last_output_status_ = "Configured exclusive bit-perfect -> " + disp + " (opens on playback; no shared fallback)";
        } else {
            last_output_status_ = "Shared: " + disp + " (OS mixer active; not bit-perfect)";
        }
    }
    if (changed_route && audio_stream_ && has_current_ && current_index_ >= 0) {
        play_index(current_index_);
    } else {
        emit_changed();
    }
}

void PlayerController::set_equalizer(bool enabled, const std::array<int, 10> &gains_db) {
    std::lock_guard<std::mutex> lk(dsp_mutex_);
    eq_enabled_ = enabled;
    eq_gains_db_ = gains_db;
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
        }
    }
    emit_changed();
}

double PlayerController::position_seconds() const noexcept {
    if (current_meta_.sample_rate == 0) return 0.0;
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
        if (zlaf_audio_stream_get_state(audio_stream_, &st) == ZLAF_OK && st.last_error[0] != '\0') {
            fatal = std::string(st.last_error) + " Playback stopped without silent device fallback.";
        }
    }
    if (!fatal.empty()) {
        stop_playback_stream();
        emit_job_failed(fatal);
        emit_changed();
        return;
    }

    if (stream_eof_.load()) {
        /* Drain ring + device pipeline so audible cursor can reach the final samples. */
        const uint64_t ring_q = audio_stream_ ? zlaf_audio_stream_get_queued_ring_frames(audio_stream_) : 0;
        const uint64_t dev_q = audio_stream_ ? zlaf_audio_stream_get_buffered_output_frames(audio_stream_) : 0;
        if (ring_q + dev_q > 64) {
            emit_changed();
            return;
        }
        stop_playback_stream();
        const int next = choose_next_index(1, true);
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
    lifetime_.invalidate();
    stop_playback_stream();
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
