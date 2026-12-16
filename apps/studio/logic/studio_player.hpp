#pragma once

#include "logic/studio_dispatcher.hpp"
#include "logic/studio_encoder_log.hpp"
#include "logic/studio_settings.hpp"
#include "logic/studio_types.hpp"

#include <array>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace zlaf::studio {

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
    void set_volume_percent(int pct);
    void toggle_shuffle();
    void cycle_loop_mode();

    /* Output routing, 10-band EQ & CD options */
    void set_output_routing(std::string_view device_key, std::string_view device_label, bool exclusive);
    void set_equalizer(bool enabled, const std::array<int, 10> &gains_db);
    void set_cd_playback_options(bool use_c2, bool dsp_bypass);

    bool uses_cd_device(std::string_view device) const;
    void release_cd_device(std::string_view device);
    void queue_changed();

    /** UI timer hook (~100 ms): checks EOF auto-advance and hardware stream errors on the UI thread. */
    void poll_playback_tick();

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
    bool eq_enabled() const;
    std::array<int, 10> eq_gains_db() const;
    bool cd_dsp_bypass() const;
    bool cd_use_c2() const;
    std::string selected_device_key() const;
    std::string last_output_status() const { return last_output_status_; }

private:
    struct PrimedCdStream;
    struct JobHandle;

    void stop_playback_stream();
    bool start_pcm_stream(const QueueItem &item, const TrackMetadataInfo &meta, std::vector<uint8_t> &&pcm);
    bool start_primed_cd_stream(
        const QueueItem &item,
        PrimedCdStream &primed,
        TrackMetadataInfo &meta_out,
        std::string &err_out
    );
    int choose_next_index(int delta, bool auto_advance) const;
    void reap_finished_jobs_unlocked();

    void emit_changed();
    void emit_status(const std::string &msg);
    void emit_job_failed(const std::string &msg);
    void emit_track_loaded(const QueueItem &item, const TrackMetadataInfo &meta);

    AudioQueue *queue_ = nullptr;
    UiDispatcher *dispatcher_ = nullptr;
    UiLifetimeToken lifetime_;
    PlayerCallbacks callbacks_{};
    EncoderLogBuffer encoder_log_{};

    mutable std::mutex jobs_mutex_;
    std::map<std::string, std::shared_ptr<JobHandle>> active_jobs_;
    std::vector<std::shared_ptr<JobHandle>> retiring_jobs_;
    std::atomic<bool> closing_{false};

    bool has_current_ = false;
    int current_index_ = -1;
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
    std::string claimed_cd_device_;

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
    bool exclusive_ = false;
    bool eq_enabled_ = true;
    std::array<int, 10> eq_gains_db_{};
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
