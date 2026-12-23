#pragma once

#include "zlaf/zlaf_core.h"

#include <QByteArray>
#include <QMap>
#include <QObject>
#include <QSet>
#include <QSettings>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace zlaf::qt {

class EncoderLogSink;

QString default_music_folder();
QString default_output_folder(QSettings *settings = nullptr);
bool has_configured_default_output_folder(QSettings *settings = nullptr);
QSettings *active_studio_settings();
void set_active_studio_settings(QSettings *settings);
void apply_windows_installer_initial_defaults(QSettings &settings);
void apply_windows_installer_initial_defaults(QSettings &settings, const QMap<QString, QString> &installer_values);
bool is_supported_audio_extension(const QString &path);
QStringList supported_audio_extensions();

struct EncoderBackendSpec {
    QString id;
    QString label;
    QString short_label;
    QString description;
    bool supports_profile_selection = false;
};

const std::vector<EncoderBackendSpec> &encoder_backend_specs();
EncoderBackendSpec get_encoder_backend_spec(const QString &id_or_alias);
QString normalize_encoder_backend_id(const QString &raw, bool *was_invalid = nullptr, QString *warning_out = nullptr);
QString resolve_effective_encoder_profile(const QString &backend_id, const QString &ui_profile);
QString format_encoder_budget_notice(const QString &backend_id);
/** True when the selected encoder is a V6 provenance backend (container remains .7ZLAF v5 on disk). */
bool is_v6_encoder_backend(const QString &backend_id);
/** Marketing / settings label for the active encoder generation (V5 vs V6). */
QString encoder_generation_ui_label(const QString &backend_id);
/** Container format string for encoder-target copy (.7ZLAF v5 container; V6 is provenance only). */
QString encoder_container_ui_label(const QString &backend_id);

struct CdTrackEntry {
    int track_number = 1;
    int32_t start_lba = 0;
    int32_t sectors = 0;
    double duration_sec = 0.0;
    QString title;
};

struct CdDiscToc {
    QString device;
    int32_t audio_leadout_lba = 0;
    int32_t raw_leadout_lba = 0;
    QString musicbrainz_disc_id;
    QString cddb_disc_id;
    QString ctdb_toc;
    std::vector<CdTrackEntry> tracks;

    QString signature() const;
};

struct OnlineMetadataCandidate {
    QString source;
    QString title;
    QString artist;
    QString album;
    QString year;
    QStringList art_urls;
    QByteArray art_bytes;
    std::vector<CdTrackEntry> tracks;
    double score = 0.0;
    int32_t duration_ms = -1;
    int32_t track_number = 0;
    QString release_status;
    QString release_primary_type;
};

/** Optional hints for deterministic ranking (duration, tags stronger than parsed query text). */
struct OnlineMetadataSearchHints {
    QString title;
    QString artist;
    QString album;
    int track_number = 0;
    int32_t duration_ms = -1;
};

struct TrackMetadataInfo {
    uint32_t sample_rate = 0;
    uint16_t channels = 0;
    uint16_t sample_width = 0;
    uint16_t bits_per_sample = 0;
    uint64_t num_frames = 0;
    double duration_sec = 0.0;
    QString mode_label;
    QString encoder_generation;
    QString encoder_backend;
    QString encoder_mode;
    QString container_version;
    uint32_t container_version_num = 0;
    QMap<QString, QString> tags;
    QByteArray art_bytes;
    QString art_source;
    QString art_codec;
    QString art_provenance;
    uint64_t raw_pcm_bytes = 0;
    uint64_t file_total_bytes = 0;
    uint64_t compressed_audio_bytes = 0;
    uint64_t metadata_art_bytes = 0;
    uint64_t art_stored_bytes = 0;
    uint64_t art_orig_bytes = 0;
    double effective_kbps = 0.0;
    double compression_ratio_pct = 0.0;
    QString source_path;
};

struct QueueItem {
    bool is_cd_track = false;
    QString file_path;
    QString cd_device;
    QString disc_signature;
    int track_number = 0;
    int32_t start_lba = 0;
    int32_t sectors = 0;
    double duration_sec = 0.0;
    QString title;
    QString artist;
    QString album;
    QString year;
    QByteArray art_bytes;

    QString identity() const;
    QString display_name() const;
    QString tooltip_text() const;
};

class AudioQueue {
public:
    std::vector<QueueItem> items;

    int add_files(const QStringList &paths);
    int add_folder(const QString &folder_path, bool recursive = false);

    bool has_cd_tracks(const QString &device) const;
    std::vector<QueueItem> sync_cd_disc_tracks(
        const CdDiscToc &toc,
        const OnlineMetadataCandidate *meta,
        const QByteArray &artwork,
        bool only_if_present = false
    );
    bool remove_cd_tracks(const QString &device);

    void remove_rows(std::vector<int> rows);
    void clear();
    int index_of_identity(const QString &id) const;
};

struct AudioEndpointChoice {
    QString key;         /* "" = System default shared, otherwise zlaf hw_id */
    QString name;
    QString host_api;
    bool supports_exclusive = false;
    bool is_default = false;
    uint32_t default_sample_rate = 48000;
    uint16_t max_channels = 2;
};

std::vector<AudioEndpointChoice> enumerate_audio_endpoints();

struct CancellationToken {
    std::atomic<int> flag{0};
    volatile int c_flag = 0;

    void cancel() noexcept {
        c_flag = 1;
        flag.store(1, std::memory_order_relaxed);
    }
    bool is_cancelled() const noexcept {
        return flag.load(std::memory_order_relaxed) != 0 || c_flag != 0;
    }
};

/* Optical drive ownership lock to prevent concurrent Player + Ripper / Poller contention */
QString normalize_optical_device_id(const QString &device);
QString optical_drive_owner(const QString &device);
bool try_claim_optical_drive(const QString &device, const QString &owner, QString *busy_owner_out = nullptr);
void release_optical_drive(const QString &device, const QString &owner);

/* Online HTTPS searches & artwork download via strict TLS zlaf_https_get */
std::vector<OnlineMetadataCandidate> search_online_metadata(
    const QString &query,
    const QString &mode,
    const QString &provider,
    const CdDiscToc *toc,
    CancellationToken &cancel,
    const std::function<void(const QString &)> &progress,
    const OnlineMetadataSearchHints *hints = nullptr
);
QByteArray download_first_available_artwork(const QStringList &urls, CancellationToken &cancel);
OnlineMetadataCandidate lookup_cd_disc_online(
    const CdDiscToc &toc,
    CancellationToken &cancel,
    const std::function<void(const QString &)> &progress
);
TrackMetadataInfo inspect_audio_tags_and_art(const QString &path);
bool resolve_sidecar_7zart_artwork(const QString &track_path, TrackMetadataInfo &info, bool decode_pixels = true);

class MediaController : public QObject {
    Q_OBJECT
public:
    explicit MediaController(AudioQueue *queue, QObject *parent = nullptr);
    ~MediaController() override;

    using JobWorkFn = std::function<void(CancellationToken &, const std::function<void(const QString &)> &)>;

    bool has_job(const QString &name) const;
    bool has_any_jobs() const;
    bool is_closing() const { return closing_; }

    void run_job(
        const QString &name,
        std::function<void(CancellationToken &, const std::function<void(const QString &)> &, QString &err_out)> work,
        std::function<void()> on_success
    );
    void cancel_job(const QString &name);
    void cancel_jobs();

    void play_index(int index);
    void toggle_play_pause();
    void toggle_play() { toggle_play_pause(); }
    void stop();
    void skip(int delta);
    void seek_seconds(int seconds);
    void set_volume_percent(int pct);
    void toggle_shuffle();
    void cycle_loop_mode();

    void set_output_Routing(const QString &device_key, const QString &device_label, bool exclusive);
    void set_equalizer(bool enabled, const std::array<int, 10> &gains_db);
    void set_cd_playback_options(bool use_c2, bool dsp_bypass);

    bool uses_cd_device(const QString &device) const;
    void release_cd_device(const QString &device);
    void queue_changed();
    bool shutdown();

    /* Observable playback state */
    bool is_playing() const { return playing_.load(); }
    bool is_paused() const { return paused_.load(); }
    bool has_loaded_track() const { return has_current_; }
    bool has_queued_tracks() const { return queue_ != nullptr && !queue_->items.empty(); }
    const QueueItem &current_item() const { return current_item_; }
    const TrackMetadataInfo &current_meta() const { return current_meta_; }
    int current_index() const { return current_index_; }
    double position_seconds() const;
    double duration_seconds() const { return current_meta_.duration_sec; }

    bool shuffle_enabled() const { std::lock_guard<std::mutex> lk(dsp_mutex_); return shuffle_; }
    QString loop_mode() const { std::lock_guard<std::mutex> lk(dsp_mutex_); return loop_mode_; } /* "off", "all", "one" */
    double volume() const { std::lock_guard<std::mutex> lk(dsp_mutex_); return volume_; }
    bool exclusive_enabled() const { std::lock_guard<std::mutex> lk(dsp_mutex_); return exclusive_; }
    bool cd_dsp_bypass() const { std::lock_guard<std::mutex> lk(dsp_mutex_); return cd_dsp_bypass_; }
    bool cd_use_c2() const { std::lock_guard<std::mutex> lk(dsp_mutex_); return cd_use_c2_; }
    QString selected_device_key() const { std::lock_guard<std::mutex> lk(dsp_mutex_); return device_key_; }
    QString last_output_status() const { return last_output_status_; }

    /** When false, spectrum FFT work and timer are paused (e.g. visualizer not on screen). */
    void set_spectrum_visualizer_wanted(bool wanted);

    /** GUI-thread 25 Hz encoder telemetry sink shared by Single/Batch/CD encode jobs. */
    EncoderLogSink *encoder_log_sink() const { return encoder_log_; }

signals:
    void changed();
    void status(const QString &message);
    void job_failed(const QString &message);
    void track_loaded(const QueueItem &item, const TrackMetadataInfo &meta);
    void spectrum_updated(const std::array<int, 15> &levels);

private:
    struct PrimedCdStream;
    void stop_playback_stream(bool handback_to_os = false);
    bool start_pcm_stream(const QueueItem &item, const TrackMetadataInfo &meta, std::vector<uint8_t> &&pcm);
    bool start_primed_cd_stream(const QueueItem &item, PrimedCdStream &primed, TrackMetadataInfo &meta_out, QString &err_out);
    void on_tick();
    void on_spectrum_tick();
    int choose_next_index(int delta, bool auto_advance) const;

    struct ActiveJob {
        std::shared_ptr<CancellationToken> token;
        QThread *thread = nullptr;
    };

    AudioQueue *queue_ = nullptr;
    EncoderLogSink *encoder_log_ = nullptr;
    QMap<QString, ActiveJob> jobs_;
    QSet<QThread *> active_threads_;
    QMap<QThread *, std::shared_ptr<CancellationToken>> thread_tokens_;
    bool closing_ = false;

    /* Current track & stream state */
    bool has_current_ = false;
    int current_index_ = -1;
    QueueItem current_item_;
    TrackMetadataInfo current_meta_;

    std::atomic<bool> playing_{false};
    std::atomic<bool> paused_{false};
    std::atomic<bool> stream_abort_{false};
    std::atomic<bool> stream_eof_{false};
    std::atomic<bool> stop_requested_{false};
    std::atomic<uint64_t> playback_generation_{0};
    std::atomic<uint64_t> played_frames_{0};
    std::atomic<int64_t> seek_target_frame_{-1};

    mutable std::mutex pcm_mutex_;
    std::vector<uint8_t> active_pcm_;
    uint64_t active_pcm_base_frame_ = 0;
    std::string stream_fatal_error_;

    zlaf_audio_stream_t *audio_stream_ = nullptr;
    std::string last_exclusive_hw_id_;
    std::jthread feeder_thread_;
    QString claimed_cd_device_;

    QTimer *tick_timer_ = nullptr;
    QTimer *spectrum_timer_ = nullptr;
    std::atomic<bool> spectrum_visualizer_wanted_{false};
    std::vector<float> spectrum_scratch_;
    std::array<int, 15> last_spectrum_levels_{};
    void sync_spectrum_timer_running();

    /* Routing & DSP options (guarded by dsp_mutex_ across GUI and feeder threads) */
    mutable std::mutex dsp_mutex_;
    QString device_key_;
    QString device_label_;
    bool exclusive_ = false;
    double volume_ = 0.70;
    bool shuffle_ = false;
    QString loop_mode_ = QStringLiteral("off");
    bool eq_enabled_ = true;
    std::array<int, 10> eq_gains_db_{};
    bool cd_use_c2_ = false;
    bool cd_dsp_bypass_ = true;
    QString last_output_status_ = QStringLiteral("Shared: System default output (idle; OS mixer active; not bit-perfect)");
};

class AudioDeviceMonitor : public QObject {
    Q_OBJECT
public:
    explicit AudioDeviceMonitor(QSettings *settings, QObject *parent = nullptr);
    ~AudioDeviceMonitor() override;

    void start();
    void rescan_now();
    bool stop();

signals:
    void inventory_changed(const std::vector<AudioEndpointChoice> &devices);
    void device_added(const AudioEndpointChoice &device);
    void failed(const QString &message);
    void stopped();

private:
    QSettings *settings_ = nullptr;
    QTimer *timer_ = nullptr;
    QThread *worker_ = nullptr;
    bool initialized_baseline_ = false;
    bool stopping_ = false;
    QStringList known_keys_;
};

} // namespace zlaf::qt
