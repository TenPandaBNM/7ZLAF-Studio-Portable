#pragma once

#include "logic/studio_album.hpp"
#include "logic/studio_dispatcher.hpp"
#include "logic/studio_encoder_log.hpp"
#include "logic/studio_settings.hpp"
#include "logic/studio_types.hpp"

#include <array>
#include <atomic>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace zlaf::studio {

/**
 * Audible boundary notification queued by the 7ZLAF\x06 gapless streaming feeder when
 * crossing from virtual track `k` to `k+1` without closing or flushing `zlaf_audio_stream_t`.
 */
struct TrackBoundaryEvent {
    uint64_t boundary_stream_frame = 0;
    int queue_index = -1;
    QueueItem item;
    TrackMetadataInfo meta;
    uint64_t container_start_sample = 0;
    uint64_t container_end_sample = 0;
    bool is_loop_wrap = false;
};

/** Consistent snapshot of track-relative and album-cumulative audible playback position. */
struct AudiblePositionSnapshot {
    uint64_t audible_stream_frame = 0;
    uint64_t track_relative_frames = 0;
    double track_seconds = 0.0;
    double album_seconds = 0.0;
    double track_duration_seconds = 0.0;
    double album_duration_seconds = 0.0;
};

/**
 * Pure helper computing track-relative and album-cumulative audible seconds across gapless
 * (and mixed-sample-rate) virtual album tracks without clamping album time to Track 1's duration.
 */
AudiblePositionSnapshot compute_audible_position_snapshot(
    uint64_t audible_stream_frame,
    uint64_t active_track_stream_start_frame,
    uint32_t active_track_sample_rate,
    double active_track_duration_sec,
    double preceding_tracks_duration_sec,
    double album_total_duration_sec
) noexcept;

struct PlayerCallbacks {
    std::function<void()> on_changed;
    std::function<void(const std::string &)> on_status;
    std::function<void(const std::string &)> on_job_failed;
    std::function<void(const QueueItem &, const TrackMetadataInfo &)> on_track_loaded;
};

/**
 * Toolkit-free C++23 Playback, 10-Band EQ, Direct CD Stream & Cooperative Job Controller.
 * Zero UI headers; communicates with any frontend (Ultimate++, Qt 6, Win32, or headless tests)
 * exclusively through `UiDispatcher` and `AtomicSpectrumSnapshot`.
 */
class PlayerController {
public:
    PlayerController(AudioQueue *queue, UiDispatcher *dispatcher);
    ~PlayerController();

    PlayerController(const PlayerController &) = delete;
    PlayerController &operator=(const PlayerController &) = delete;

    void set_callbacks(PlayerCallbacks callbacks);
    void bind_settings_store(SettingsStore *store);

    /* Cooperative std::jthread JobRunner */
    bool has_job(std::string_view name) const;
    bool has_any_jobs() const;
    bool is_closing() const noexcept { return closing_.load(); }

    void run_job(
        std::string name,
        std::function<void(
            CancellationToken &,
            const std::function<void(const std::string &)> &,
            std::string &err_out
        )> work,
        std::function<void()> on_success = {}
    );
    void cancel_job(std::string_view name);
    void cancel_jobs();

    /* Playback transport & queue integration */
    void play_index(int index);
    void toggle_play_pause();
    void stop();
    void skip(int delta);
    void seek_seconds(int seconds);
    void seek_album_normalized(float norm_01);
    void jump_to_album_track(uint32_t track_vec_idx);
    void set_volume_percent(int pct);
    void toggle_shuffle();
    void cycle_loop_mode();

    /* Output routing, 10-band EQ, ReplayGain 2.0 & CD options */
    void set_output_routing(std::string_view device_key, std::string_view device_label, bool exclusive);
    void set_equalizer(bool enabled, const std::array<int, 10> &gains_db);
    void set_replaygain_options(std::string_view mode /* off|auto|track|album */, bool limiter_enabled);
    void set_cd_playback_options(bool use_c2, bool dsp_bypass);

    bool uses_cd_device(std::string_view device) const;
    void release_cd_device(std::string_view device);
    void queue_changed();

    /** UI timer hook (~100 ms): checks audible gapless boundaries, EOF auto-advance, and hardware stream errors. */
    void poll_playback_tick();

    /**
     * Drain any queued gapless `TrackBoundaryEvent`s whose `boundary_stream_frame` has been
     * reached by `get_audible_frame_position()`. Returns the number of track transitions fired.
     */
    int poll_audible_track_changes();

    /**
     * 60 FPS spectrum sampler hook (~16 ms, called ONLY when Playing & visible):
     * computes 15-band rate-scaled FFT + ballistics and publishes into `spectrum_snapshot()`.
     * Returns true if levels changed since the previous sample.
     */
    bool sample_spectrum_frame();

    /**
     * Audible playhead in source-rate frames: played_frames minus (SPSC ring + device
     * pipeline), with underflow guards, steady-clock interpolation while Playing, and
     * monotonic clamp within the current seek_generation_. Prefer this over
     * played_frames_ for visualiser FFT/waveform selection (#54).
     */
    uint64_t get_audible_frame_position() const noexcept;

    /** Atomic/locked snapshot of track-relative and album-cumulative audible seconds. */
    AudiblePositionSnapshot audible_position_snapshot() const noexcept;

    /** Container-wide audible sample index `[0 .. container_total_samples]` for `Track | Album` scrubber. */
    uint64_t audible_container_sample() const noexcept;
    uint64_t container_total_samples() const noexcept;
    double album_position_seconds() const noexcept;
    double album_duration_seconds() const noexcept;
    bool is_playing_album_container() const noexcept;
    std::vector<AlbumMarker> current_album_markers() const;

    const AtomicSpectrumSnapshot &spectrum_snapshot() const noexcept { return spectrum_snapshot_; }
    void set_spectrum_visualizer_wanted(bool wanted) noexcept { spectrum_wanted_.store(wanted); }
    bool spectrum_visualizer_wanted() const noexcept { return spectrum_wanted_.load(); }

    EncoderLogBuffer &encoder_log() noexcept { return encoder_log_; }
    const EncoderLogBuffer &encoder_log() const noexcept { return encoder_log_; }

    bool shutdown();

    /* Observable state */
    bool is_playing() const noexcept { return playing_.load(); }
    bool is_paused() const noexcept { return paused_.load(); }
    bool has_loaded_track() const noexcept { return has_current_; }
    bool has_queued_tracks() const noexcept { return queue_ != nullptr && !queue_->items.empty(); }
    const QueueItem &current_item() const noexcept { return current_item_; }
    const TrackMetadataInfo &current_meta() const noexcept { return current_meta_; }
    int current_index() const noexcept { return current_index_; }
    double position_seconds() const noexcept;
    double duration_seconds() const noexcept { return current_meta_.duration_sec; }

    bool shuffle_enabled() const;
    std::string loop_mode() const;
    double volume() const;
    int volume_percent() const;
    bool exclusive_enabled() const;
    bool hardware_volume_available() const noexcept { return active_supports_hw_volume_.load(std::memory_order_acquire); }
    bool eq_enabled() const;
    std::array<int, 10> eq_gains_db() const;
    std::string replaygain_mode() const;
    bool true_peak_limiter_enabled() const;
    bool cd_dsp_bypass() const;
    bool cd_use_c2() const;
    std::string selected_device_key() const;
    std::string last_output_status() const { return last_output_status_; }

private:
    struct PrimedCdStream;
    struct V6SeekCommand;
    struct JobHandle;

    void stop_playback_stream(bool handback_to_os = false, bool async_handback = false);
    void clear_current_track_state() noexcept;
    void schedule_handback_async(std::string hw_id);
    void join_pending_handback(std::string_view only_if_hw_id = {});
    bool start_pcm_stream(const QueueItem &item, const TrackMetadataInfo &meta, std::vector<uint8_t> &&pcm);
    bool start_v6_container_stream(
        int queue_index,
        const QueueItem &item,
        const TrackMetadataInfo &meta,
        std::shared_ptr<const ContainerHandle> container,
        uint64_t initial_container_sample
    );
    bool perform_in_stream_v6_seek(
        int new_queue_index,
        const QueueItem &new_item,
        const TrackMetadataInfo &new_meta,
        uint64_t target_container_sample,
        bool emit_loaded_if_track_changed
    );
    bool start_primed_cd_stream(
        const QueueItem &item,
        PrimedCdStream &primed,
        TrackMetadataInfo &meta_out,
        std::string &err_out
    );
    int choose_next_index(int delta, bool auto_advance) const;
    int choose_next_index_from_snapshot(
        const std::vector<QueueItem> &items,
        int base_index,
        int delta,
        bool auto_advance,
        bool shuf,
        std::string_view lmode
    ) const;
    void sync_queue_snapshot();
    void reap_finished_jobs_unlocked();

    void emit_changed();
    void emit_status(const std::string &msg);
    void emit_job_failed(const std::string &msg);
    void emit_track_loaded(const QueueItem &item, const TrackMetadataInfo &meta);

    AudioQueue *queue_ = nullptr;
    UiDispatcher *dispatcher_ = nullptr;
    SettingsStore *settings_store_ = nullptr;
    UiLifetimeToken lifetime_;
    PlayerCallbacks callbacks_{};
    EncoderLogBuffer encoder_log_{};

    mutable std::mutex jobs_mutex_;
    std::map<std::string, std::shared_ptr<JobHandle>> active_jobs_;
    std::vector<std::shared_ptr<JobHandle>> retiring_jobs_;
    std::atomic<bool> closing_{false};

    bool has_current_ = false;
    int current_index_ = -1;
    /* DEF-11(a): queue index of the last track whose state was cleared
     * (failed load / unresolvable). Next after a failure advances past the
     * failed track instead of restarting at index 0. */
    int last_failed_index_ = -1;
    QueueItem current_item_{};
    TrackMetadataInfo current_meta_{};

    std::atomic<bool> playing_{false};
    std::atomic<bool> paused_{false};
    std::atomic<bool> stream_abort_{false};
    std::atomic<bool> stream_eof_{false};
    std::atomic<bool> stop_requested_{false};
    std::atomic<uint64_t> playback_generation_{0};
    std::atomic<uint64_t> played_frames_{0};
    std::atomic<int64_t> seek_target_frame_{-1};
    std::atomic<uint64_t> seek_generation_{0};
    std::atomic<uint64_t> track_start_frame_{0};
    mutable std::atomic<uint64_t> last_audible_frame_{0};
    mutable std::atomic<uint64_t> audible_interp_base_{0};
    mutable std::atomic<uint64_t> audible_interp_stamp_us_{0};
    mutable std::atomic<uint64_t> audible_interp_seek_gen_{0};
    std::atomic<bool> active_supports_hw_volume_{false};
    uint64_t last_rendered_frames_ = 0;
    uint64_t last_render_progress_us_ = 0;
    uint64_t eof_ring_empty_us_ = 0;
    uint64_t eof_initial_dev_q_ = 0;
    bool sink_stall_warned_ = false;

    mutable std::mutex pcm_mutex_;
    std::vector<uint8_t> active_pcm_;
    uint64_t active_pcm_base_frame_ = 0;
    /** Rolling visualiser lookback (CD / deep latency): retains ~8 s so audible indexing never hits overwritten samples. */
    std::vector<uint8_t> viz_pcm_history_;
    uint64_t viz_pcm_base_frame_ = 0;
    uint64_t viz_pcm_capacity_frames_ = 0;
    std::string stream_fatal_error_;

    zlaf_audio_stream_t *audio_stream_ = nullptr;
    std::jthread feeder_thread_;
    std::jthread handback_thread_;
    std::string handback_hw_id_;
    std::string claimed_cd_device_;

    mutable std::mutex audible_meta_mutex_;
    bool audible_is_v6_stream_ = false;
    uint64_t audible_track_stream_start_frame_ = 0;
    uint64_t audible_track_container_start_sample_ = 0;
    uint64_t audible_track_container_end_sample_ = 0;
    uint32_t audible_track_sample_rate_ = 0;
    double audible_track_duration_sec_ = 0.0;
    double audible_preceding_duration_sec_ = 0.0;
    double audible_album_duration_sec_ = 0.0;

    bool is_v6_stream_ = false;
    std::shared_ptr<const ContainerHandle> active_v6_container_;
    std::atomic<uint64_t> active_track_stream_start_frame_{0};
    std::atomic<uint64_t> active_track_container_start_sample_{0};
    std::atomic<uint64_t> active_track_container_end_sample_{0};

    void set_active_track_audible_state(
        bool is_v6,
        uint64_t stream_start_frame,
        uint64_t container_start_sample,
        uint64_t container_end_sample,
        uint32_t track_sample_rate,
        double track_duration_sec,
        double preceding_duration_sec,
        double album_duration_sec
    ) noexcept;

    mutable std::mutex queue_snap_mutex_;
    std::vector<QueueItem> queue_snapshot_;

    mutable std::mutex boundary_mutex_;
    std::deque<TrackBoundaryEvent> pending_boundaries_;
    std::shared_ptr<V6SeekCommand> pending_v6_seek_;

    std::atomic<bool> spectrum_wanted_{false};
    std::vector<float> spectrum_scratch_;
    std::array<int, 15> last_spectrum_levels_{};
    AtomicSpectrumSnapshot spectrum_snapshot_{};

    void reset_audible_cursor(uint64_t frame) noexcept;
    void clear_viz_pcm_history_unlocked() noexcept;
    void ensure_viz_pcm_capacity_unlocked(uint32_t sample_rate, uint16_t channels, uint16_t sample_width);
    void append_viz_pcm_history_unlocked(
        uint64_t absolute_frame,
        const uint8_t *pcm,
        size_t frames,
        uint32_t sample_rate,
        uint16_t channels,
        uint16_t sample_width
    );

    mutable std::mutex dsp_mutex_;
    std::string device_key_;
    std::string device_label_;
    std::string last_exclusive_hw_id_;
    bool exclusive_ = false;
    bool eq_enabled_ = true;
    std::array<int, 10> eq_gains_db_{};
    std::string replaygain_mode_ = "off";
    bool true_peak_limiter_ = true;
    bool cd_use_c2_ = false;
    bool cd_dsp_bypass_ = true;
    double volume_ = 0.70;
    bool shuffle_ = false;
    std::string loop_mode_ = "off";
    std::string last_output_status_ = "Shared: System default output (OS mixer active; not bit-perfect)";
};

/**
 * Toolkit-free audio endpoint hot-plug inventory poller backed by SettingsStore.
 */
class AudioDevicePoller {
public:
    AudioDevicePoller(SettingsStore *store, UiDispatcher *dispatcher);
    ~AudioDevicePoller();

    void set_callbacks(
        std::function<void(const std::vector<AudioEndpointChoice> &)> on_inventory,
        std::function<void(const AudioEndpointChoice &)> on_added
    );

    void rescan_async();
    void stop();

private:
    SettingsStore *store_ = nullptr;
    UiDispatcher *dispatcher_ = nullptr;
    UiLifetimeToken lifetime_;
    std::function<void(const std::vector<AudioEndpointChoice> &)> on_inventory_;
    std::function<void(const AudioEndpointChoice &)> on_added_;
    std::vector<std::string> known_keys_;
    std::vector<AudioEndpointChoice> last_inventory_;
    bool has_reported_inventory_ = false;
    bool initialized_baseline_ = false;
    std::atomic<bool> busy_{false};
    std::atomic<bool> stopping_{false};
    std::jthread worker_;
};

} // namespace zlaf::studio
