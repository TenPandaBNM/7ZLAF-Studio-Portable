#pragma once

#include "zlaf_qt_hydrator.hpp"
#include "zlaf_qt_media.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QTableWidget>
#include <QTimer>
#include <QWidget>

#include <functional>
#include <optional>
#include <vector>

namespace zlaf::qt {

QLineEdit *add_path_field(QFormLayout *layout, QWidget *label_widget, const std::function<void()> &on_browse, bool read_only = true);
QLineEdit *add_path_field(QFormLayout *layout, const QString &label_text, const std::function<void()> &on_browse, bool read_only = true);

class PlaybackOutputSettingsWidget : public QWidget {
    Q_OBJECT
public:
    PlaybackOutputSettingsWidget(
        MediaController *media,
        QSettings *settings,
        QCheckBox *exclusive_toggle,
        QWidget *parent = nullptr
    );

    int set_device_inventory(const std::vector<AudioEndpointChoice> &devices);
    void refresh_devices();
    void apply();
    void reset();
    void select_device_key(const QString &key);

    QComboBox *devices_combo() const { return devices_; }

private:
    void update_controls();

    MediaController *media_ = nullptr;
    QSettings *settings_ = nullptr;
    QCheckBox *exclusive_ = nullptr;
    QComboBox *devices_ = nullptr;
    QPushButton *refresh_ = nullptr;
    QLabel *output_ = nullptr;
    QString settings_device_key_;
    std::vector<AudioEndpointChoice> inventory_;
};

class ManualMetadataSearchWidget : public QWidget {
    Q_OBJECT
public:
    ManualMetadataSearchWidget(
        MediaController *media,
        const QString &mode,
        const QString &prefix,
        std::function<void(const OnlineMetadataCandidate &, const QByteArray &)> on_apply,
        std::function<QString()> default_query_fn,
        std::function<const CdDiscToc *()> toc_fn = {},
        std::function<bool()> embed_art_fn = {},
        QWidget *parent = nullptr
    );

    void seed_default_query_if_empty();
    void clear_results(const QString &message = QStringLiteral("No result selected."));
    void update_buttons();

protected:
    void showEvent(QShowEvent *event) override;

private:
    void run_search();
    void on_selection_changed(int row);
    void apply_selected();
    static QString format_candidate_row(const OnlineMetadataCandidate &c, const QString &mode);

    MediaController *media_ = nullptr;
    QString mode_;
    std::function<void(const OnlineMetadataCandidate &, const QByteArray &)> on_apply_;
    std::function<QString()> default_query_fn_;
    std::function<const CdDiscToc *()> toc_fn_;
    std::function<bool()> embed_art_fn_;

    QLineEdit *query_edit_ = nullptr;
    QComboBox *provider_combo_ = nullptr;
    QPushButton *search_button_ = nullptr;
    QListWidget *results_list_ = nullptr;
    QLabel *preview_art_ = nullptr;
    QLabel *preview_text_ = nullptr;
    QPushButton *apply_button_ = nullptr;

    std::vector<OnlineMetadataCandidate> candidates_;
    QByteArray current_preview_art_;
    int preview_token_ = 0;
};

class DiscPage : public QWidget {
    Q_OBJECT
public:
    DiscPage(
        MediaController *media,
        QSettings *settings,
        QComboBox *encoder_backend_combo,
        QCheckBox *save_log,
        QCheckBox *autoload,
        QCheckBox *use_c2,
        QCheckBox *auto_eject,
        QCheckBox *auto_detect,
        QCheckBox *auto_metadata,
        QCheckBox *embed_art,
        QCheckBox *use_ctdb,
        std::function<void(const QStringList &)> add_files_to_queue,
        std::function<void(const CdDiscToc &, const OnlineMetadataCandidate *, const QByteArray &)> play_cd_tracks,
        std::function<void(const CdDiscToc &, const OnlineMetadataCandidate *, const QByteArray &, bool)> sync_cd_queue,
        std::function<void(const QString &)> remove_cd_queue,
        std::function<void()> on_disc_state_changed,
        QWidget *parent = nullptr
    );

    QComboBox *drives_combo() const { return drives_; }
    const std::optional<CdDiscToc> &current_toc() const { return toc_; }
    const std::optional<OnlineMetadataCandidate> &disc_meta_result() const { return disc_meta_result_; }
    const QByteArray &disc_artwork() const { return disc_artwork_; }
    QTimer *monitor_timer() const { return monitor_timer_; }

    void select_drive(const QString &device);
    void refresh_drives();
    void scan();
    void eject();
    void poll_disc();
    void load_or_play_from_player(bool play_immediately);
    void update_format_ui();
    void update_buttons();

protected:
    void showEvent(QShowEvent *event) override;

private:
    void clear_disc(const QString &device = {});
    void disc_loaded(const CdDiscToc &toc, bool auto_queue);
    void start_auto_lookup_for_toc(const CdDiscToc &toc, int expected_gen);
    void display_metadata(const CdDiscToc &toc, const OnlineMetadataCandidate &res, const QString &source_kind);
    void lookup_metadata();
    void rip();
    void apply_inline_manual_edits();
    void apply_manual_metadata(const OnlineMetadataCandidate &cand, const QByteArray &artwork);
    void sync_queue_for_current_disc(bool only_if_present);

    QString selected_read_mode() const;
    QString selected_output_format() const;
    QString selected_encoder_backend() const;
    bool profile_should_be_enabled(bool busy) const;

    MediaController *media_ = nullptr;
    QSettings *settings_ = nullptr;
    QComboBox *encoder_backend_combo_ = nullptr;
    QCheckBox *save_log_ = nullptr;
    QCheckBox *autoload_ = nullptr;
    QCheckBox *use_c2_ = nullptr;
    QCheckBox *auto_eject_ = nullptr;
    QCheckBox *auto_detect_ = nullptr;
    QCheckBox *auto_metadata_ = nullptr;
    QCheckBox *embed_art_ = nullptr;
    QCheckBox *use_ctdb_ = nullptr;

    std::function<void(const QStringList &)> add_files_to_queue_;
    std::function<void(const CdDiscToc &, const OnlineMetadataCandidate *, const QByteArray &)> play_cd_tracks_;
    std::function<void(const CdDiscToc &, const OnlineMetadataCandidate *, const QByteArray &, bool)> sync_cd_queue_;
    std::function<void(const QString &)> remove_cd_queue_;
    std::function<void()> on_disc_state_changed_;

    QComboBox *drives_ = nullptr;
    QComboBox *read_mode_ = nullptr;
    QComboBox *output_format_ = nullptr;
    QLabel *profile_label_ = nullptr;
    QComboBox *profile_ = nullptr;
    QLabel *output_label_ = nullptr;
    QLineEdit *output_ = nullptr;
    QSpinBox *read_offset_spin_ = nullptr;
    QLabel *format_notice_ = nullptr;

    std::vector<QPushButton *> buttons_;
    QPushButton *rip_button_ = nullptr;
    QPushButton *manual_search_toggle_ = nullptr;
    ManualMetadataSearchWidget *manual_search_ = nullptr;

    QLineEdit *artist_entry_ = nullptr;
    QLineEdit *album_entry_ = nullptr;
    QLineEdit *year_entry_ = nullptr;
    QLabel *disc_metadata_ = nullptr;
    QTableWidget *table_ = nullptr;
    QPushButton *cancel_button_ = nullptr;
    QTimer *monitor_timer_ = nullptr;

    std::optional<CdDiscToc> toc_;
    std::optional<OnlineMetadataCandidate> disc_meta_result_;
    QByteArray disc_artwork_;
    QString detected_signature_;
    QString last_toc_signature_;
    QString monitor_error_;
    bool artist_user_dirty_ = false;
    bool album_user_dirty_ = false;
    bool year_user_dirty_ = false;
    std::vector<bool> track_title_user_dirty_;
    int disc_epoch_ = 0;
    int metadata_generation_ = 0;
    QString metadata_source_ = QStringLiteral("none");
    bool updating_metadata_ui_ = false;
    MetadataHydrator *hydrator_ = nullptr;
    HydratedTrackMeta hydrated_;
};

class ConversionPage : public QWidget {
    Q_OBJECT
public:
    ConversionPage(
        MediaController *media,
        bool batch,
        QComboBox *encoder_backend_combo,
        QCheckBox *embed_art,
        QCheckBox *override_tags = nullptr,
        QCheckBox *autoload = nullptr,
        QCheckBox *online_missing = nullptr,
        std::function<void(const QStringList &)> add_files_to_queue = {},
        QWidget *parent = nullptr
    );

    QComboBox *profile_combo() const { return profile_; }
    QLineEdit *artist_edit() const { return artist_edit_; }
    QLineEdit *album_edit() const { return album_edit_; }
    QLineEdit *year_edit() const { return year_edit_; }
    void refresh_encoder_notice();
    void update_buttons();

protected:
    void showEvent(QShowEvent *event) override;

private:
    void browse_source();
    void browse_output();
    void browse_artwork();
    void lookup_missing_online();
    void apply_manual_metadata(const OnlineMetadataCandidate &cand, const QByteArray &artwork);
    void start_encode();
    QString selected_encoder_backend() const;

    MediaController *media_ = nullptr;
    bool batch_ = false;
    QComboBox *encoder_backend_combo_ = nullptr;
    QCheckBox *embed_art_ = nullptr;
    QCheckBox *override_tags_ = nullptr;
    QCheckBox *autoload_ = nullptr;
    QCheckBox *online_missing_ = nullptr;
    std::function<void(const QStringList &)> add_files_to_queue_;

    QLabel *encoder_notice_ = nullptr;
    QLineEdit *source_ = nullptr;
    QLineEdit *output_ = nullptr;
    QLabel *profile_label_ = nullptr;
    QComboBox *profile_ = nullptr;
    QLineEdit *title_edit_ = nullptr;
    QLineEdit *artist_edit_ = nullptr;
    QLineEdit *album_edit_ = nullptr;
    QLineEdit *year_edit_ = nullptr;
    QLineEdit *artwork_edit_ = nullptr;
    QCheckBox *recursive_ = nullptr;
    QLabel *artwork_status_ = nullptr;
    QPushButton *lookup_button_ = nullptr;
    QPushButton *manual_search_toggle_ = nullptr;
    ManualMetadataSearchWidget *manual_search_ = nullptr;
    QPushButton *start_button_ = nullptr;
    QPushButton *cancel_button_ = nullptr;

    QByteArray manual_artwork_bytes_;
    bool title_user_dirty_ = false;
    bool artist_user_dirty_ = false;
    bool album_user_dirty_ = false;
    bool year_user_dirty_ = false;
    std::vector<bool> track_title_user_dirty_;
    MetadataHydrator *hydrator_ = nullptr;
    HydratedTrackMeta hydrated_;
};

class MetadataPage : public QWidget {
    Q_OBJECT
public:
    MetadataPage(
        MediaController *media,
        QCheckBox *apply_tags,
        QCheckBox *apply_art,
        QWidget *parent = nullptr
    );

    void load_source(const QString &path);
    void update_buttons();
    /** Refresh editor chrome for the active Settings encoder generation (does not rewrite loaded-file provenance). */
    void refresh_encoder_version_labels(const QString &backend_id);

protected:
    void showEvent(QShowEvent *event) override;

private:
    void browse_source();
    void browse_output();
    void browse_artwork();
    void save_copy();

    MediaController *media_ = nullptr;
    QCheckBox *apply_tags_ = nullptr;
    QCheckBox *apply_art_ = nullptr;

    QLabel *editor_title_ = nullptr;
    QLineEdit *source_ = nullptr;
    QLineEdit *output_ = nullptr;
    QLineEdit *title_ = nullptr;
    QLineEdit *artist_ = nullptr;
    QLineEdit *album_ = nullptr;
    QLineEdit *year_ = nullptr;
    QLabel *provenance_ = nullptr;
    QLineEdit *artwork_ = nullptr;
    QCheckBox *remove_art_ = nullptr;
    QLabel *art_status_ = nullptr;
    QPushButton *save_button_ = nullptr;
    QPushButton *cancel_button_ = nullptr;
};

class EncoderBenchmarkPanel : public QWidget {
    Q_OBJECT
public:
    EncoderBenchmarkPanel(
        MediaController *media,
        std::function<QString()> get_backend_fn,
        std::function<QString()> get_profile_fn,
        QWidget *parent = nullptr
    );

    void update_buttons();
    void refresh_encoder_version_labels(const QString &backend_id);

protected:
    void showEvent(QShowEvent *event) override;

private:
    void browse_audio();
    void browse_output_dir();
    void run_benchmark();

    MediaController *media_ = nullptr;
    std::function<QString()> get_backend_fn_;
    std::function<QString()> get_profile_fn_;

    QLineEdit *audio_source_ = nullptr;
    QPushButton *browse_audio_btn_ = nullptr;
    QPushButton *clear_audio_btn_ = nullptr;
    QLineEdit *output_dir_ = nullptr;
    QPushButton *browse_dir_btn_ = nullptr;
    QPushButton *run_btn_ = nullptr;
    QPushButton *cancel_btn_ = nullptr;
    QLabel *desc_label_ = nullptr;
    QLabel *status_label_ = nullptr;
    QPlainTextEdit *report_view_ = nullptr;
};

} // namespace zlaf::qt
